#include "clip_frames.hpp"
#include "clip_art.hpp"
#include "../../document/layer_groups.hpp"
#include <numbers>
#include <mutex>
#include "clip_vectors.hpp"
#include "clip_layout.hpp"
#include "clip_light.hpp"
#include "clip_look.hpp"
#include "clip_effects.hpp"
#include "clip_timing.hpp"
#include "media/clip_media.hpp"
#include "media/projected_image.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "../../vector/vector_byte_sink.hpp"

namespace retas::studio::media::clip_detail {
namespace {
struct Source {
    Chunks chunks;
    Db db;
    ReaderState state;
    explicit Source(const fs::path& path) : chunks(path), db(database(chunks)), state(chunks, db.get()) {
        state.load();
        read_layer_graphs(state);
    }
};
std::string uuid(const Bytes& bytes) {
    constexpr char hex[] = "0123456789abcdef";
    std::string value;
    for (auto c : bytes) {
        value += hex[c >> 4];
        value += hex[c & 15];
    }
    return value;
}
struct Lane {
    Id owner{};
    std::vector<std::string> frames;
};
struct Sheet {
    std::vector<Lane> columns;
    std::map<Id, MotionCurves> curves;
    int start{}, count{}, now{};
    unsigned scene{1}, cut{1}, guide{6};
    double fps{};
    std::string name;
};
struct Timelines {
    std::vector<Id> order;
    std::size_t selected{};
};
Timelines timelines(ReaderState& source) {
    Timelines list;
    Id first = 0, selected = 0;
    const bool animated = std::ranges::any_of(source.nodes, [](const auto& n) { return n.second.animation; });
    try {
        Query bank(source.db, "SELECT * FROM AnimationCutBank ORDER BY MainId LIMIT 1");
        if (bank.step()) {
            first = bank.integer("FirstTimeLine");
            selected = bank.integer("CurrentIndex");
        }
    } catch (const Unsupported&) {
        // Old files may have a timeline without an AnimationCutBank.
    }
    if (!first && !animated)
        return list;
    std::map<Id, Id> successors;
    try {
        Query rows(source.db, "SELECT * FROM TimeLine ORDER BY MainId");
        while (rows.step()) {
            const auto id = rows.integer("MainId");
            check(id > 0 && successors.emplace(id, rows.integer("NextTimeLine")).second);
            supports(successors.size() <= 256);
        }
    } catch (const Unsupported&) {
        if (!first)
            return list;
        throw;
    }
    if (!first && !successors.empty())
        first = successors.begin()->first;
    // MainId is an identity. Reordering timelines only changes this chain.
    for (auto id = first; id;) {
        auto node = successors.extract(id);
        check(!node.empty());
        list.order.push_back(id);
        id = node.mapped();
    }
    if (selected >= 0 && std::size_t(selected) < list.order.size())
        list.selected = std::size_t(selected);
    return list;
}
Sheet timing(ReaderState& source, Id id, std::vector<MediaTrack>* media = nullptr, std::size_t page = 0) {
    Sheet result;
    Query time(source.db, "SELECT * FROM TimeLine WHERE MainId=?");
    time.bind(1, id);
    check(time.step());
    const auto fps = time.real("FrameRate");
    const auto start = time.real("StartFrame"), end = time.real("EndFrame");
    const auto current = time.real("CurrentFrame", start);
    supports(fps >= 1 && fps <= UINT16_MAX);
    supports(start >= INT_MIN && end <= INT_MAX && end > start && end - start <= score_max_frames &&
             std::round(start) == start && std::round(end) == end);
    result.fps = fps;
    result.start = int(start);
    result.count = int(end - start);
    result.now = int(std::clamp(current - start, 0., double(result.count - 1)));
    result.name = time.text("TimeLineName");
    auto index = [&](std::string_view field, int fallback, int limit) {
        const auto value = time.integer(field, fallback);
        return static_cast<unsigned>(value >= 0 && value <= limit ? value : fallback);
    };
    result.scene = index("SceneIndexForName", 1, 9999);
    result.cut = index("CutIndexForName", 1, 9999);
    result.guide = index("GuidelineFrameRate", 6, UINT16_MAX);
    std::map<std::string, Id> owners;
    for (const auto& [layer_id, layer] : source.nodes)
        if (layer.animation || media || layer.keyframes || layer.type == 512) {
            auto value = ascii_lower(layer.uuid);
            std::erase(value, '-');
            if (!value.empty()) {
                auto [it, inserted] = owners.emplace(value, layer_id);
                if (!inserted) {
                    supports(!layer.animation && (!it->second || !source.nodes.at(it->second).animation));
                    it->second = 0;
                }
            }
        }
    std::set<Id> visited, linked;
    for (Id i = time.integer("FirstTrack"); i;) {
        check(visited.insert(i).second && visited.size() <= source.nodes.size() + 1024);
        Query q(source.db, "SELECT * FROM Track WHERE MainId=?");
        q.bind(1, i);
        check(q.step() && q.integer("ItemId", id) == id);
        i = q.integer("TrackNextIndex");
        const auto kind = q.integer("TrackKind");
        if (kind != 1000 && kind != 2001 && kind != 2005 && kind != 2000 && !(media && (kind == 4000 || kind == 4001)))
            continue;
        auto it = owners.find(uuid(q.data("LayerUuidWithTrack")));
        if (it == owners.end() || !it->second) {
            if (media && (kind == 4000 || kind == 4001))
                media->push_back({0, {}, kind == 4001, page});
            continue;
        }
        auto mixer = source.chunks.items.find(q.text("TrackActionMixer2"));
        if (mixer == source.chunks.items.end())
            mixer = source.chunks.items.find(q.text("TrackActionMixer"));
        auto& layer = source.nodes.at(it->second);
        if ((layer.keyframes || layer.keyframes_disabled || kind == 2005) && kind != 4001 &&
            mixer != source.chunks.items.end() && mixer->second.size <= 64 * 1024 * 1024) {
            try {
                MotionCurves curves;
                if (read_motion(source.chunks.read(mixer->second), fps, result.start, curves))
                    result.curves[it->second] = std::move(curves);
            } catch (const std::exception&) {
                // A nonvisual/unknown property never prevents reading the cel list.
            }
        }
        if (kind == 1000 || kind == 2001 || kind == 2005)
            continue;
        if (kind != 2000) {
            layer.movie |= kind == 4000;
            layer.audio |= kind == 4001;
            media->push_back({it->second, mixer == source.chunks.items.end() ? Extent{} : mixer->second, kind == 4001,
                              page, q.integer("MainId")});
            continue;
        }
        if (!layer.animation)
            continue;
        check(linked.insert(it->second).second);
        supports(mixer != source.chunks.items.end() && mixer->second.size <= 64 * 1024 * 1024);
        auto keys = cel_sequence(source.chunks.read(mixer->second), result.fps, result.start, result.count);
        result.columns.push_back({it->second, std::move(keys)});
        supports(result.columns.size() <= score_max_layers);
    }
    return result;
}
Sheet timing(ReaderState& source) {
    const auto list = timelines(source);
    return list.order.empty() ? Sheet{} : timing(source, list.order.at(list.selected));
}

std::vector<Id> children(const ReaderState& source, Id id) {
    std::vector<Id> out;
    for (auto child = source.nodes.at(id).first; child; child = source.nodes.at(child).next)
        out.push_back(child);
    return out;
}
TimelineStage composition(const ReaderState& source, const Sheet& sheet, const std::vector<Id>& owners,
                          const std::map<Id, std::vector<std::uint64_t>>& video = {}, bool keep_folders = false) {
    TimelineStage stage;
    std::map<Id, std::size_t> art;
    std::set<Id> include;
    auto retain = [&](Id key) {
        while (key != source.root && include.insert(key).second && source.parent.contains(key))
            key = source.parent.at(key);
    };
    for (std::size_t i = 0; i < owners.size(); ++i) {
        art[owners[i]] = i;
        retain(owners[i]);
    }
    for (auto& [id, streams] : video)
        retain(id);
    Id fresh = 1;
    for (auto& [id, layer] : source.nodes) {
        // Unused production folders are legitimate destinations for a
        // later track. Keep their names and order without inventing a cel.
        if (layer.unassigned && source.parent.contains(id)) {
            retain(source.parent.at(id));
        } else if (layer.type == 512 ||
                   (layer.folder && !layer.animation && !layer.auxiliary() && (keep_folders || !layer.first))) {
            // An empty layer group inside a cel belongs to that drawing, not
            // to the list of production tracks.
            bool nested = false;
            for (auto parent = id; source.parent.contains(parent);) {
                parent = source.parent.at(parent);
                if (source.nodes.at(parent).animation || art.contains(parent)) {
                    nested = true;
                    break;
                }
            }
            if (!nested)
                retain(id);
        }
        fresh = std::max(fresh, id);
    }
    auto add = [&](auto&& self, Id id, StageId parent, StageRole role, unsigned depth) -> void {
        check(depth < 128);
        if (!include.contains(id))
            return;
        const auto& layer = source.nodes.at(id);
        StageNode node;
        node.id = StageId(id);
        node.source = id;
        node.parent = parent;
        node.title = layer.name.empty() ? "#" + std::to_string(id) : layer.name;
        node.role = stage_role(node.title, role);
        if (layer.keyframes_disabled && (layer.type == 512 || sheet.curves.contains(id)))
            node.enabled = false;
        if (auto lane = art.find(id); lane != art.end()) {
            node.kind = StageKind::Artwork;
            node.row = lane->second;
            if (node.role == StageRole::Other && layer.animation)
                node.role = StageRole::Inbetween;
        } else if (auto streams = video.find(id); streams != video.end()) {
            node.kind = StageKind::Video;
            if (auto it = sheet.curves.find(id); it != sheet.curves.end())
                node.motion = it->second;
            for (auto item : streams->second) {
                node.media = item;
                stage.add(node);
                if (fresh < INT64_MAX)
                    node.id = ++fresh;
            }
            return;
        } else if (layer.type == 512) {
            node.kind = StageKind::Camera;
            node.width = int(source.w);
            node.height = int(source.h);
            node.motion[StageAxis::PositionX].base = layer.camera_center[0];
            node.motion[StageAxis::PositionY].base = layer.camera_center[1];
            if (layer.camera.size() >= 184) {
                Reader info(layer.camera);
                info.take(32);
                auto w = info.u32(), h = info.u32();
                if (w && h && w <= capacity::extent && h <= capacity::extent &&
                    std::uint64_t(w) * h <= capacity::pixels) {
                    node.width = int(w);
                    node.height = int(h);
                }
                auto sx = info.f64();
                info.f64();
                auto angle = info.f64();
                auto x = info.f64(), y = info.f64();
                if (std::isfinite(sx) && sx > 0 && sx <= 1000)
                    node.motion[StageAxis::Scale].base = sx * 100.;
                if (std::isfinite(angle))
                    node.motion[StageAxis::Angle].base = angle * 180 / std::numbers::pi;
                if (std::isfinite(x) && std::isfinite(y)) {
                    node.motion[StageAxis::PositionX].base = x;
                    node.motion[StageAxis::PositionY].base = y;
                }
            }
            node.motion[StageAxis::PivotX].base = node.width * .5;
            node.motion[StageAxis::PivotY].base = node.height * .5;
        } else
            node.kind = StageKind::Folder;
        if (auto it = sheet.curves.find(id); it != sheet.curves.end())
            node.motion = it->second;
        if (node.kind == StageKind::Camera)
            node.motion.uniform = true;
        const auto key = stage.add(node);
        if (node.group())
            for (auto child : children(source, id))
                self(self, child, key, node.role, depth + 1);
    };
    for (auto id : children(source, source.root))
        add(add, id, 0, StageRole::Other, 0);
    stage.validate();
    return stage;
}
std::optional<Id> current_cel(const ReaderState& source, const Sheet& sheet, Id owner) {
    auto it = std::ranges::find(sheet.columns, owner, &Lane::owner);
    if (it != sheet.columns.end()) {
        auto& tag = it->frames.at(sheet.now);
        for (auto child : children(source, owner))
            if (source.nodes.at(child).name == tag)
                return child;
        return {};
    }
    for (auto child : children(source, owner))
        if (source.active_path.contains(child))
            return child;
    return {};
}

struct Renderer {
    ReaderState& file;
    VectorBank bank;
    NativePreferenceEncoding code;
    explicit Renderer(ReaderState& file, NativePreferenceEncoding enc) : file(file), bank(file), code(enc) {}
    Bytes encoded(std::string_view title) {
        try {
            return encode_native_preference_text(title, code);
        } catch (const std::runtime_error&) {
            return {};
        } catch (const std::invalid_argument&) {
            return {};
        }
    }
    retas::Layer pixels(Id id, const BaseInfo& page, bool visible, unsigned opacity) {
        auto& l = file.nodes.at(id);
        LayerCreateOptions opt;
        opt.name = encoded(l.name);
        auto layer = make_layer(page, opt);
        layer.appearance.blend = std::uint8_t(l.mode);
        layer.appearance.clipped = l.clipped;
        // Keep the editable source independent of layer opacity. Otherwise
        // rewriting one pixel applies the native opacity to the rest twice.
        layer.common.opacity = int((opacity * 100 + 128) / 256);
        layer.common.flags[1] = visible;
        layer.common.flags[2] = 0;
        auto& dst = layer.planes[0];
        dst.common.name = opt.name;
        dst.pixels_changed = true;
        auto& target = *dst.raster;
        if (l.type == 4098)
            return layer;
        if (l.type == 1584) {
            layer.appearance.purpose = LayerAppearance::Purpose::SolidFill;
            auto c = Pixel::rgba8(l.color[0], l.color[1], l.color[2]);
            for (int y = 0; y < target.height; ++y)
                for (int x = 0; x < target.width; ++x)
                    target.set_pixel(x, y, c);
            return layer;
        }
        if (!l.raster && !l.embedded && !l.fill)
            return layer;
        if (l.embedded) {
            const auto grid = file.raster(l.embedded);
            supports(std::uint64_t(grid.width) * grid.height <= max_canvas_pixels);
            const auto placement = l.image_placement();
            spiderui::Image image(grid.width, grid.height);
            file.tiles(grid, 0, 0, 256, &image);
            auto material = std::make_shared<ImageMaterial>();
            material->source = material_raster(image, file.dpi);
            material->from_unit = placement.m;
            target = place_material(image, placement, target);
            material->rendered = target;
            layer.appearance.material = std::move(material);
            return layer;
        }
        read_pixels(file, l, target);
        if (l.type == 2) {
            layer.appearance.purpose = l.fill && solid_fill(*l.fill) ? LayerAppearance::Purpose::SolidFill
                                                                     : LayerAppearance::Purpose::Gradient;
            if (l.fill && target.tiles.empty())
                project_fill(*l.fill, target);
        }
        return layer;
    }
    DocumentData film(Id owner, bool select_visible = false, ClipLayout* layout = nullptr, Id track = 0,
                      bool raw_vector = false) {
        supports(file.dpi > 0);
        auto data = make_document(int(file.w), int(file.h), 32, file.dpi);
        if (file.unit == 2 || file.unit == 3) {
            auto measured = data.base;
            for (const auto offset : {0, 4, 14}) {
                measured.lengths[offset] = {file.page_width, int(file.unit), file.dpi};
                measured.lengths[offset + 1] = {file.page_height, int(file.unit), file.dpi};
            }
            // The stored raster grid wins if the physical size is rounded.
            if (measured.width() == int(file.w) && measured.height() == int(file.h))
                data.base = measured;
        }
        data.layers.clear();
        data.current_layer = 0;
        const auto art = read_art(file, owner, select_visible, &data);
        // Apply the external animation folder's opacity here. Nested artwork
        // folders are composited separately, exactly once per group.
        const auto outer_opacity = file.appearance(owner).opacity;
        int selected = -1, last_visible = 0;
        for (auto [id, visible, group] : art) {
            auto& node = file.nodes.at(id);
            const auto opacity = raw_vector    ? 256u
                                 : id == owner ? outer_opacity
                                               : (outer_opacity * node.opacity + 128) / 256;
            supports(raw_vector || node.mode <= 26 || node.mode == 36);
            const auto index = int(data.layers.size());
            if (visible)
                last_visible = index;
            if (file.active_path.contains(id))
                selected = index;
            if (!node.vector) {
                data.layers.push_back(pixels(id, data.base, visible, opacity));
                continue;
            }
            data.dga = true;
            const bool main = node.color == std::array<std::uint8_t, 3>{};
            const auto color = 0xffff000000000000ull | (std::uint64_t(node.color[0]) * 257) |
                               ((std::uint64_t(node.color[1]) * 257) << 16) |
                               ((std::uint64_t(node.color[2]) * 257) << 32);
            // Each CSP vector layer owns its own visibility, opacity and
            // stacking position. Only inks within that layer share a parent.
            data.current_layer = index;
            auto& target = data.layers.emplace_back(
                make_stylos_vector_drawing_layer(data.base, default_application_preferences()));
            target.planes.clear();
            target.common.name = encoded(node.name);
            target.common.flags[1] = visible;
            target.common.opacity = int((opacity * 100 + 128) / 256);
            target.appearance.blend = raw_vector ? 0 : std::uint8_t(node.mode);
            target.appearance.clipped = !raw_vector && node.clipped;
            auto child = make_plane(target, main ? 0x21210001 : 0x21220001, target.common.name, color);
            child.common.flags[1] = 1;
            child.common.flags[2] = 1;
            child.common.flags[4] = 1;
            child.common.opacity = 100;
            target.current_plane = 0;
            target.planes.push_back(std::move(child));
            bank.draw(data, id);
        }
        for (std::size_t i = 0; i < art.size(); ++i) {
            const auto& row = art[i];
            auto& layer = data.layers[i];
            const auto& node = file.nodes.at(row.id);
            layer.common.flags[0] = node.locked;
            auto& style = layer.appearance;
            style.group = row.parent;
            style.label = node.label;
            style.lock_alpha = node.alpha_lock;
            style.draft = node.draft;
            if (!raw_vector) {
                style.effects = node.effects;
                style.source_id = node.source_id;
            }
            if (!raw_vector && node.mask) {
                style.mask = read_mask(file, node);
                style.mask_enabled = node.use_mask;
                style.mask_source = node.mask_source;
                style.mask_inverted = node.inverted_mask;
            }
        }
        folders::rebuild_effects(data);
        if (layout) {
            for (std::size_t i = 0; i < art.size(); ++i)
                layout->remember(data.layers[i], {art[i].id, owner, track ? track : owner},
                                 file.nodes.at(art[i].id).fill, file.nodes.at(art[i].id).native);
            for (const auto& group : data.groups)
                layout->folders[{owner, group.id}] = {Id(group.id), group};
        }
        if (data.layers.empty()) {
            data.dga = true;
            data.layers.push_back(make_stylos_vector_drawing_layer(data.base, default_application_preferences()));
        }
        data.current_layer = selected >= 0 ? selected : last_visible;
        for (std::size_t i = 0; i < data.layers.size(); ++i)
            data.layers[i].common.flags[2] = int(i) == data.current_layer;
        return data;
    }
};

spiderui::Picture rgba(const DocumentData& data) {
    auto w = data.base.width(), h = data.base.height();
    PreviewOptions opts;
    opts.drawing_vector_antialias = true;
    opts.drawing_plane_inks = true;
    auto p = PreviewScene(data, nullptr, nullptr, opts).render_layers({0, 0, w, h});
    auto image = std::make_shared<spiderui::Image>(w, h);
    image->color_space = 1;
    auto* out = image->rgba.data();
    for (const auto s : p.pixels()) {
        auto pixel = vector_render_detail::byte_sink::straight(Pixel::rgba8(s.r, s.g, s.b, s.a));
        *out++ = std::uint8_t(pixel.r >> 8);
        *out++ = std::uint8_t(pixel.g >> 8);
        *out++ = std::uint8_t(pixel.b >> 8);
        *out++ = s.a;
    }
    return image;
}
}  // namespace
void select_exposures(ReaderState& source) {
    auto sheet = timing(source);
    for (const auto& [id, node] : source.nodes)
        if (node.animation)
            source.exposed.emplace(id, current_cel(source, sheet, id).value_or(0));
}
spiderui::Picture vector_preview(ReaderState& source, Id owner) {
    if (!source.nodes.contains(owner))
        throw Unsupported{};
    Renderer render(source, {65001});
    return rgba(render.film(owner, true, nullptr, 0, true));
}
}  // namespace retas::studio::media::clip_detail

namespace retas::studio::media {
namespace {
std::optional<ImportedAnimation> read_book(const fs::path& input, NativePreferenceEncoding code, bool document,
                                           bool still_only = false, BaseInfo* template_canvas = nullptr) {
    using namespace clip_detail;
    try {
        Source file(input);
        auto& state = file.state;
        const auto list = timelines(state);
        ImportedAnimation out;
        // The native editor preserves the source tables. An ordinary
        // vector, a paper layer or a supported movie does not require
        // converting the project to a new file.
        out.paper = state.paper;
        out.work_time_ms = state.work_time_ms;
        out.frames_on_paper = read_frames(state);
        out.expression = state.expression;
        if (template_canvas) {
            *template_canvas = make_document(int(state.w), int(state.h), 32, state.dpi).base;
        } else if (document) {
            out.source_layout = std::make_shared<ClipLayout>();
            out.source_layout->pages = list.order;
        }
        out.source = fs::absolute(input);
        out.name = utf8(input.stem());
        out.selected = list.selected;
        if (!state.profile.empty()) {
            try {
                if (inspect_icc(state.profile) == ProfileSpace::RGB)
                    out.color.working.assign(state.profile.begin(), state.profile.end());
            } catch (const std::invalid_argument&) {
            }
        }
        Renderer render(state, code);
        // An invisible animation folder with no Track record is a native
        // container for spare cels. It never supplies a held background.
        auto read_unassigned = [&](const std::set<Id>& bound) {
            if (!document)
                return;
            for (auto& [id, layer] : state.nodes) {
                if (!layer.animation || layer.visible || !layer.folder || !layer.first || bound.contains(id) ||
                    !state.parent.contains(id))
                    continue;
                const auto parent = state.parent.at(id);
                const auto key = parent == state.root ? StageId{} : StageId(parent);
                if (template_canvas) {
                    layer.unassigned = true;
                    continue;
                }
                if (!out.source_layout->unassigned.emplace(key, id).second)
                    continue;
                layer.unassigned = true;
                for (auto child : children(state, id)) {
                    const auto& cell = state.nodes.at(child);
                    if (cell.auxiliary() || cell.name.empty())
                        continue;
                    out.loose.push_back(
                        {key, {cell.name, render.film(child, true, out.source_layout.get(), id), false, cell.uuid}});
                }
            }
        };
        if (list.order.empty()) {
            if (!document)
                return {};
            read_unassigned({});
            if (template_canvas) {
                // A still has no exposures to copy. Keep its group tree
                // and paper, then supply one ordinary, empty animation track.
                auto& page = out.timelines.emplace_back();
                page.fps = 24;
                page.columns.emplace_back(24);
                page.stage = composition(state, {}, {}, {}, true);
                StageNode lane;
                lane.title = "A";
                page.stage.add(lane);
                out.tracks.push_back({"A"});
                return out;
            }
            supports(out.paper || !out.loose.empty() || !read_art(state, state.root, false).empty());
            out.still = render.film(state.root, false, out.source_layout.get());
            read_light_table(state, out);
            return out;
        }

        if (still_only)
            return {};
        auto looks = read_track_looks(state);
        // Discover all movie layers before collecting stationary art, even
        // when a movie is only used on a different timeline.
        std::vector<Sheet> sheets;
        std::vector<MediaTrack> media;
        std::size_t cells = 0;
        for (auto id : list.order) {
            auto& sheet = sheets.emplace_back(timing(state, id, document ? &media : nullptr, sheets.size()));
            cells += std::size_t(sheet.count) * sheet.columns.size();
            supports(cells <= 8'000'000);
        }
        std::vector<Id> owners;
        if (document) {
            std::set<Id> bound;
            for (const auto& sheet : sheets)
                for (const auto& column : sheet.columns)
                    bound.insert(column.owner);
            read_unassigned(bound);
            // A static folder containing animation folders is a grouping
            // node. Traverse it once and keep its independent siblings.
            std::set<Id> parents;
            for (const auto& [id, layer] : state.nodes) {
                if (!layer.animation && !layer.movie && !layer.audio && layer.type != 512)
                    continue;
                auto node = id;
                while (state.parent.contains(node)) {
                    node = state.parent.at(node);
                    if (!parents.insert(node).second)
                        break;
                }
            }
            std::vector<Id> stack{state.root};
            std::set<Id> visited;
            while (!stack.empty()) {
                const auto id = stack.back();
                stack.pop_back();
                check(visited.insert(id).second);
                const auto& layer = state.nodes.at(id);
                if (layer.unassigned)
                    continue;
                if (id == state.root || parents.contains(id) || layer.type == 512) {
                    auto entries = children(state, id);
                    stack.insert(stack.end(), entries.rbegin(), entries.rend());
                } else if (id == state.paper_id) {
                    // Paper is a project backdrop, never an exposure.
                    continue;
                } else if (layer.animation || !read_art(state, id, false).empty())
                    owners.push_back(id);
            }
        } else {
            for (const auto& lane : sheets.at(list.selected).columns)
                owners.push_back(lane.owner);
        }
        if (owners.empty() && media.empty())
            return {};
        supports(owners.size() <= score_max_layers);
        for (auto owner : owners) {
            const auto& folder = state.nodes.at(owner);
            ImportedTrack lane;
            lane.name = folder.name;
            lane.visible = state.appearance(owner).visible;
            lane.stationary = !folder.animation;
            if (lane.stationary) {
                lane.films.push_back({"1", render.film(owner, true, out.source_layout.get()),
                                      state.active_path.contains(owner), folder.uuid});
            } else {
                auto cels = children(state, owner);
                std::erase_if(cels, [&](Id id) {
                    const auto& l = state.nodes.at(id);
                    return l.name.empty() || l.auxiliary();
                });
                if (template_canvas) {
                    // Read one potential solid backing only if it spans
                    // the entire selected timeline. A long hold by itself
                    // is insufficient to classify a drawing as paper.
                    const auto& columns = sheets.at(out.selected).columns;
                    auto at = std::ranges::find(columns, owner, &Lane::owner);
                    if (cels.size() != 1 || at == columns.end() ||
                        !std::ranges::all_of(
                            at->frames, [&](const auto& name) { return name == state.nodes.at(cels.front()).name; }))
                        cels.clear();
                }
                for (auto id : cels) {
                    const auto& layer = state.nodes.at(id);
                    lane.films.push_back({layer.name, render.film(id, false, out.source_layout.get(), owner),
                                          state.active_path.contains(id), layer.uuid});
                }
            }
            out.tracks.push_back(std::move(lane));
        }
        std::size_t used = 0;
        const bool media_only = std::ranges::none_of(out.tracks, [](const auto& t) { return !t.films.empty(); });
        if (media_only && media.empty() && !out.tracks.empty())
            out.empty_canvas = make_document(int(state.w), int(state.h), 32, state.dpi).base;
        if (media_only && !media.empty()) {
            // Supply an editable, unexposed sheet surface for footage-only
            // documents. The movie poster must never become its first cel.
            if (out.tracks.empty())
                out.tracks.push_back({"A"});
            out.tracks.front().films.push_back({"1", make_document(int(state.w), int(state.h), 32, state.dpi)});
        }
        for (auto& sheet : sheets) {
            used += std::size_t(sheet.count) * owners.size();
            supports(used <= 8'000'000);
            auto& page = out.timelines.emplace_back();
            page.name = sheet.name.empty() ? std::to_string(out.timelines.size()) : sheet.name;
            page.fps = sheet.fps;
            page.first = sheet.start;
            page.scene = sheet.scene;
            page.cut = sheet.cut;
            page.guide = sheet.guide;
            page.current = sheet.now;
            if (owners.empty())
                page.columns.emplace_back(sheet.count);
            // CanvasCurrentLayer can name a group, a cel or a light-table
            // object. Prefer its visible animation lane, including a gap.
            std::tuple<bool, bool, bool, std::size_t, bool> best{};
            for (auto owner : owners) {
                auto track = std::ranges::find(sheet.columns, owner, &Lane::owner);
                if (track != sheet.columns.end())
                    page.columns.push_back(std::move(track->frames));
                else
                    page.columns.emplace_back(sheet.count, state.nodes.at(owner).animation ? "" : "1");
                const auto look = state.appearance(owner);
                const auto rank =
                    std::tuple{look.visible, track != sheet.columns.end(), state.active_path.contains(owner),
                               look.shared_ancestors, !page.columns.back().at(sheet.now).empty()};
                if (rank > best) {
                    page.track = int(page.columns.size() - 1);
                    best = rank;
                }
            }
        }
        const auto& active = out.timelines.at(out.selected);
        out.current = active.current;
        out.track = active.track;
        out.fps = int(std::lround(active.fps));
        if (!template_canvas && !media.empty()) {
            read_media(state, out, media);
            out.requires_copy = out.incomplete_media;
        }
        for (std::size_t p = 0; p < sheets.size(); ++p) {
            std::map<Id, std::vector<std::uint64_t>> video;
            if (out.source_layout)
                for (std::size_t i = 0; i < out.media.size(); ++i) {
                    auto& clip = out.media[i];
                    if (!clip.id)
                        clip.id = i + 1;
                    if (clip.timeline == p)
                        video[out.source_layout->media.at(i).layer].push_back(clip.id);
                }
            auto& tree = out.timelines[p].stage;
            tree = composition(state, sheets[p], owners, video);
            for (auto& node : tree.nodes)
                if (auto found = looks.find({list.order.at(p), node.source}); found != looks.end() && !node.group())
                    node.look = found->second;
            tree.validate();
            for (auto& clip : out.media)
                if (clip.timeline == p && clip.info.video()) {
                    auto* node = tree.video(clip.id);
                    if (!node || !sheets[p].curves.contains(node->source))
                        continue;
                    auto& bound = *tree.find(node->id);
                    const auto& layer = state.nodes.at(node->source);
                    if (clip.info.width <= capacity::extent && clip.info.height <= capacity::extent) {
                        bound.width = int(clip.info.width);
                        bound.height = int(clip.info.height);
                        // A placement can retain the uncropped input dimensions
                        // when the document has only a reduced movie poster.
                        if (layer.placement.size() >= 40) {
                            Reader r(layer.placement);
                            r.take(32);
                            auto w = r.u32(), h = r.u32();
                            if (w && h && w <= capacity::extent && h <= capacity::extent) {
                                bound.width = int(w);
                                bound.height = int(h);
                            }
                        }
                    }
                }
            if (out.source_layout)
                out.source_layout->stages.push_back(out.timelines[p].stage);
        }
        if (document && !template_canvas)
            read_light_table(state, out);
        if (!document) {
            out.name = active.name;
            for (std::size_t i = 0; i < out.tracks.size(); ++i)
                out.tracks[i].sequence = active.columns.at(i);
        }
        return out;
    } catch (const Unsupported&) {
        return {};
    }
}
}  // namespace
std::optional<ImportedAnimation> read_clip_animation(const fs::path& input, NativePreferenceEncoding code) {
    return read_book(input, code, false);
}
std::optional<ImportedAnimation> read_clip_still(const fs::path& input, NativePreferenceEncoding code) {
    return read_book(input, code, true, true);
}
std::optional<ImportedAnimation> read_clip_document(const fs::path& input, NativePreferenceEncoding code) {
    return read_book(input, code, true);
}
std::optional<ImportedAnimation> read_clip_template(const fs::path& input, NativePreferenceEncoding code,
                                                    BaseInfo& canvas) {
    return read_book(input, code, true, false, &canvas);
}
unsigned ClipPlayback::Page::exposure(unsigned frame, const std::set<StageId>& included, bool apply_camera) const {
    if (frame >= frames)
        throw std::invalid_argument("reference.clip_timing");
    unsigned start = 0;
    for (auto& n : tree.nodes)
        if (n.enabled && (n.kind != StageKind::Camera || apply_camera) && n.motion.keyed())
            return frame;
    for (auto& track : lanes)
        if (included.contains(StageId(track.id)))
            if (auto hold = track.at(frame))
                start = std::max(start, hold->first);
    return start;
}
LayerCatalog clip_catalog(const fs::path& input, bool playback, std::shared_ptr<void> lease) {
    using namespace clip_detail;
    try {
        const auto stamp = fs::last_write_time(input);
        auto src = std::make_shared<Source>(input);
        auto& file = src->state;
        LayerCatalog out;
        try {
            auto list = timelines(file);
            auto reader = std::make_shared<ClipPlayback>();
            reader->active = list.selected;
            std::size_t cells = 0;
            std::vector<MediaTrack> media;
            for (std::size_t p = 0; p < list.order.size(); ++p) {
                if (!playback && p != list.selected)
                    continue;
                auto sheet = timing(file, list.order[p], playback ? &media : nullptr, p);
                cells += std::size_t(sheet.count) * sheet.columns.size();
                supports(cells <= 8'000'000);
                auto& page = reader->pages.emplace_back();
                page.title = sheet.name;
                page.fps = sheet.fps;
                page.first = sheet.start;
                page.frames = unsigned(sheet.count);
                page.current = unsigned(sheet.now);
                for (const auto& track : sheet.columns) {
                    const auto& owner = file.nodes.at(track.owner);
                    ImageTrack lane{track.owner, owner.name, file.appearance(track.owner).visible};
                    std::map<std::string, Id> named;
                    for (auto id : children(file, track.owner)) {
                        const auto& node = file.nodes.at(id);
                        if (node.name.empty() || node.auxiliary())
                            continue;
                        auto [slot, unique] = named.emplace(node.name, id);
                        if (!unique)
                            slot->second = 0;
                    }
                    for (unsigned i = 0; i < track.frames.size(); ++i) {
                        const auto& name = track.frames[i];
                        if (i && track.frames[i - 1] == name)
                            continue;
                        auto match = named.find(name);
                        lane.holds.push_back({i, match == named.end() ? 0 : match->second, name});
                    }
                    page.lanes.push_back(std::move(lane));
                }
                if (p == list.selected) {
                    out.title = page.title;
                    out.fps = unsigned(std::lround(page.fps));
                    out.frames = page.frames;
                    out.tracks = unsigned(page.lanes.size());
                    out.timeline = page.lanes;
                }
                if (!playback)
                    continue;
                std::vector<Id> owners;
                auto visit = [&](auto&& self, Id id, unsigned depth) -> void {
                    check(depth < 128);
                    const auto& n = file.nodes.at(id);
                    if (n.auxiliary() || id == file.paper_id)
                        return;
                    if (n.animation || (!n.folder && !n.first)) {
                        owners.push_back(id);
                        if (file.appearance(id).visible)
                            page.visible.insert(StageId(id));
                        return;
                    }
                    for (auto child : children(file, id))
                        self(self, child, depth + 1);
                };
                visit(visit, file.root, 0);
                page.tree = composition(file, sheet, owners);
            }
            if (playback && !reader->pages.empty()) {
                // Serialise seek/decode on the retained stream. Passive scrubbing
                // never opens a CLIP's external movie, audio or artwork links.
                // The layer index stays resident while the picture is visible.
                // Drop the file handle between reads so a simultaneous Save
                // can publish a new revision on Windows and cloud providers.
                src->chunks.close_reader();
                reader->composite = [src, input, stamp, lock = std::make_shared<std::mutex>(),
                                     access = std::move(lease)](const ClipPlayback::Page& page, unsigned frame,
                                                                const std::set<StageId>& included, bool apply_camera) {
                    std::lock_guard guard(*lock);
                    struct Release {
                        Chunks& data;
                        ~Release() { data.close_reader(); }
                    } release{src->chunks};
                    if (stamp != fs::last_write_time(input))
                        throw std::runtime_error("files.changed");
                    src->chunks.open_reader(input);
                    if (stamp != fs::last_write_time(input))
                        throw std::runtime_error("files.changed");
                    auto& state = src->state;
                    check(frame < page.frames);
                    state.exposed.clear();
                    for (auto& lane : page.lanes)
                        if (auto hold = lane.at(frame))
                            state.exposed[lane.id] = hold->image;
                    for (auto& node : page.tree.nodes)
                        state.nodes.at(node.source).visible = node.group() || included.contains(node.id);
                    if (state.paper_id)
                        state.nodes.at(state.paper_id).visible = true;
                    try {
                        return native_preview(state, state.root, &page.tree, frame, apply_camera);
                    } catch (const Unsupported&) {
                        throw std::runtime_error("reference.unsupported");
                    }
                };
                out.playback = std::move(reader);
            }
        } catch (const Unsupported&) {
        }
        std::vector<std::pair<Id, unsigned>> todo{{file.root, 0}};
        std::set<Id> seen;
        while (!todo.empty()) {
            auto [id, level] = todo.back();
            todo.pop_back();
            check(seen.insert(id).second);
            auto& node = file.nodes.at(id);
            if (node.auxiliary())
                continue;
            if (id != file.root)
                out.items.push_back({id, node.name.empty() ? "#" + std::to_string(id) : node.name, level - 1,
                                     node.visible, node.folder || bool(node.first), node.animation});
            for (auto child : children(file, id))
                todo.emplace_back(child, level + 1);
        }
        return out;
    } catch (const Unsupported&) {
        return {};
    }
}
spiderui::Picture clip_layer(const fs::path& path, std::int64_t id) {
    using namespace clip_detail;
    try {
        Source source(path);
        auto& state = source.state;
        supports(state.nodes.contains(id));
        if (state.nodes.at(id).first)
            select_exposures(state);
        return native_preview(state, id);
    } catch (const Unsupported&) {
        throw std::runtime_error("reference.unsupported");
    }
}
}  // namespace retas::studio::media
