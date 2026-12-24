#include "clip_frames.hpp"
#include "../../document/layer_groups.hpp"
#include "clip_layout.hpp"
#include "clip_light.hpp"
#include "clip_look.hpp"
#include "clip_effects.hpp"
#include "clip_media_write.hpp"
#include "clip_output.hpp"
#include "clip_tiles.hpp"
#include "clip_timing.hpp"
#include "clip_vector_write.hpp"
#include "clip_vectors.hpp"
#include "retas/brush/engine.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace retas::studio::media {
namespace clip_detail {
bool same_contents(const retas::Layer& a, const retas::Layer& b) {
    if (a.family != b.family || a.opaque != b.opaque || a.common.x != b.common.x || a.common.y != b.common.y ||
        a.common.width != b.common.width || a.common.height != b.common.height ||
        a.common.resolution != b.common.resolution || a.specific != b.specific || a.planes.size() != b.planes.size() ||
        a.appearance.tone != b.appearance.tone || a.appearance.monochrome != b.appearance.monochrome ||
        a.appearance.tint != b.appearance.tint || a.appearance.material != b.appearance.material)
        return false;
    for (std::size_t i = 0; i < a.planes.size(); ++i) {
        const auto& l = a.planes[i];
        const auto& r = b.planes[i];
        if (l.family != r.family || l.common.color != r.common.color || l.common.flags[1] != r.common.flags[1] ||
            l.common.x != r.common.x || l.common.y != r.common.y || l.common.opacity != r.common.opacity ||
            l.common.opacity_mode != r.common.opacity_mode || l.specific != r.specific || l.arc != r.arc ||
            bool(l.raster) != bool(r.raster) || (l.raster && !l.raster->same_pixels(*r.raster)))
            return false;
        if (l.ink != r.ink && (!l.ink || !r.ink || l.ink->strokes != r.ink->strokes))
            return false;
    }
    return true;
}
namespace {
void retain(bool ok) {
    if (!ok)
        throw CopyRequired();
}
std::string uuid_key(std::string value) {
    value = ascii_lower(value);
    std::erase(value, '-');
    return value;
}
bool vector_layer(const retas::Layer& l) {
    return (l.family == 0x22100000 || l.family == 0x24400000) && !l.planes.empty() &&
           std::ranges::all_of(l.planes,
                               [](const auto& p) { return p.family == 0x21210001 || p.family == 0x21220001; });
}
struct SourceLines {
    Bytes bytes;
    std::map<int, std::span<const std::uint8_t>> by_line;
    // Preserve CSP's pressure packets, pen ids, and subpixel coordinates
    // on *untouched* strokes in a layer that also contains new or edited ink.
    void read(const retas::Layer& layer, Bytes input) {
        bytes = std::move(input);
        Reader r(bytes);
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            for (const auto& stroke : brush::drawing_strokes(layer, j)) {
                if (!r.remaining())
                    return;
                auto start = r.offset();
                auto header = r.u32();
                r.take(4);
                auto stride = r.u32();
                r.take(4);
                auto n = r.u32();
                retain(header >= 88 && stride >= 64 && n > 0 && header - 20 <= r.remaining());
                r.take(header - 20);
                retain(n <= r.remaining() / stride);
                r.take(std::size_t(n) * stride);
                by_line[stroke.line] = std::span<const std::uint8_t>(bytes).subspan(start, r.offset() - start);
            }
        }
        if (r.remaining())
            by_line.clear();
    }
    PreservedLines select(const retas::Layer& a, const retas::Layer& b, std::size_t plane) const {
        PreservedLines result;
        if (a.common.x != b.common.x || a.common.y != b.common.y || plane >= a.planes.size() ||
            a.planes[plane].common.color != b.planes[plane].common.color)
            return result;
        auto before = brush::drawing_strokes(a, plane);
        std::map<int, const brush::NativeStroke*> indices;
        for (auto& x : before)
            indices.emplace(x.line, &x);
        // Pressure, tip, angle and opacity can change without changing any
        // geometry. Only reuse packets for unchanged, immutable ink objects.
        auto attached = [](const Plane& p) {
            std::map<int, const brush::Stroke*> lines;
            if (p.ink)
                for (const auto& item : p.ink->strokes)
                    if (item->path)
                        lines.emplace(item->path->geometry.line, item.get());
            return lines;
        };
        auto old_ink = attached(a.planes[plane]);
        auto new_ink = attached(b.planes[plane]);
        for (auto& stroke : brush::drawing_strokes(b, plane)) {
            auto entry = indices.find(stroke.line);
            if (entry != indices.end() && by_line.contains(stroke.line) && *entry->second == stroke &&
                old_ink[stroke.line] == new_ink[stroke.line])
                result.emplace(stroke.line, by_line.at(stroke.line));
        }
        return result;
    }
};

class NativeWriter {
    const ImportedAnimation& book;
    NativePreferenceEncoding code;
    const ClipLayout& previous;
    ClipLayout& updated;
    Chunks chunks;
    ClipStore file;
    ReaderState input;
    std::optional<ClipTiles> tiles;
    LightTargets lights;
    Id active{}, first_cel{}, first_track{};
    bool refresh_preview{}, resized{};
    std::optional<AnimationPaper> previous_frames;
    std::set<Id> written;
    std::vector<Id> folders;
    std::map<std::string, Id> uuids;
    std::vector<std::map<Id, Id>> track_ids;
    std::string resource(Id index, Id layer) {
        Query q(file.db(), "SELECT VectorData FROM VectorObjectList WHERE MainId=? AND LayerId=?");
        q.bind(1, index);
        q.bind(2, layer);
        retain(q.step());
        auto name = q.text("VectorData");
        retain(!name.empty() && !q.step());
        return name;
    }
    unsigned pen() {
        if (!updated.pen) {
            file.ensure("Canvas", {"BrushStyleManager"});
            file.ensure("BrushStyleManager");
            Id manager{}, next{};
            Query q(file.db(), "SELECT MainId,FirstBrushStyle FROM BrushStyleManager WHERE CanvasId=1");
            if (q.step()) {
                manager = q.integer("MainId");
                next = q.integer("FirstBrushStyle");
                retain(!q.step());
            } else {
                manager = file.allocate("BrushStyleManager");
                file.row(
                    "BrushStyleManager(MainId,CanvasId,FirstGraphData,FirstPatternImage,FirstPattern,FirstFixedSpray,"
                    "FirstBrushStyle,FirstFillStyle)",
                    manager, 1, 0, 0, 0, 0, 0, 0);
                retain(file.change("UPDATE Canvas SET BrushStyleManager=? WHERE MainId=1", manager) == 1);
            }
            updated.pen = file.allocate("BrushStyle");
            brush_style(file, updated.pen, next);
            retain(file.change("UPDATE BrushStyleManager SET FirstBrushStyle=? WHERE MainId=?", updated.pen, manager) ==
                   1);
        }
        retain(updated.pen > 0 && updated.pen <= INT_MAX);
        return unsigned(updated.pen);
    }
    VectorBank brushes{input};
    ClipBrushes new_brushes{file};
    std::map<const brush::Style*, InkBinding> materials;
    static bool same_response(const brush::Style& a, const brush::Style& b) {
        auto graph = [](const brush::Graph& x, const brush::Graph& y) {
            return std::ranges::equal(x.points, y.points, [](auto p, auto q) { return p.x == q.x && p.y == q.y; });
        };
        auto near = [](double x, double y) { return std::abs(x - y) < .00001; };
        using enum brush::Channel;
        for (auto axis : {Size, Flow, Opacity, Thickness, Interval, Texture}) {
            const auto& x = a.control(axis);
            const auto& y = b.control(axis);
            if (((x.flags ^ y.flags) & 0xf0) ||
                ((x.flags & 16) && (!near(x.minimum, y.minimum) || !graph(x.pressure, y.pressure))) ||
                ((x.flags & 32) &&
                 (!near(x.tilt_min, y.tilt_min) || !near(x.tilt_max, y.tilt_max) || !graph(x.tilt, y.tilt))) ||
                ((x.flags & 64) && (!near(x.speed_min, y.speed_min) || !graph(x.speed, y.speed))) ||
                ((x.flags & 128) && !near(x.random_min, y.random_min)))
                return false;
        }
        return ((a.rotation_source ^ b.rotation_source) & 0xf0) == 0 && a.adjust_flow == b.adjust_flow &&
               near(a.angle, b.angle) && near(a.rotation_random, b.rotation_random) && near(a.interval, b.interval) &&
               near(a.texture_angle, b.texture_angle) && near(a.texture_contrast, b.texture_contrast) &&
               near(a.texture_brightness, b.texture_brightness);
    }
    InkBinding native_style(const brush::Style& style) {
        if (!style.paper || !style.tips.empty() || style.dual_enabled || style.spray || style.ribbon ||
            !file.has_table("BrushStyle") || !file.has_table("BrushPatternImage"))
            return {};
        auto [it, fresh] = materials.try_emplace(&style);
        if (!fresh)
            return it->second;
        Query q(file.db(),
                "SELECT * FROM BrushStyle WHERE CanvasId=1 AND TexturePattern>0 AND CompositeMode=0 ORDER BY MainId");
        while (q.step()) {
            auto id = q.integer("MainId");
            if (id <= 0 || id > INT_MAX || q.integer("AntiAlias") != style.aa || q.integer("PatternStyle") ||
                q.integer("SprayFlag"))
                continue;
            auto near = [](double a, double b) { return std::abs(a - b) < .00001; };
            if (!near(q.real("Hardness"), style.hardness) || !near(q.real("FlowBase"), style.flow) ||
                !near(q.real("ThicknessBase"), style.thickness) || !near(q.real("TextureScale"), style.texture_scale) ||
                !near(q.real("TextureDensityBase"), style.texture_strength) ||
                q.integer("TextureComposite") != style.texture_mode ||
                bool(q.integer("TextureFlag") & 16) != style.texture_each ||
                q.integer("AutoIntervalType") != style.spacing)
                continue;
            try {
                auto native = brushes.style(id);
                if (!native->paper || native->paper->width != style.paper->width ||
                    native->paper->height != style.paper->height || native->paper->pixels != style.paper->pixels)
                    continue;
                if (!same_response(style, *native))
                    continue;
                it->second = {unsigned(id), nullptr, std::move(native)};
                break;
            } catch (const Unsupported&) {
                continue;
            }
        }
        return it->second;
    }
    void vectors(Id id, const retas::Layer& layer, const retas::Layer* before) {
        auto& native = input.nodes.at(id);
        SourceLines source;
        std::string name;
        if (native.stroke) {
            name = resource(native.stroke, id);
            auto i = chunks.items.find(name);
            retain(i != chunks.items.end() && before);
            source.read(*before, chunks.read(i->second));
        }
        Writer out;
        retain(native.offset_x >= INT_MIN && native.offset_x <= INT_MAX && native.offset_y >= INT_MIN &&
               native.offset_y <= INT_MAX);
        // Distinct CSP stroke colors share a single vector owner. A source
        // layer color is only retained when every plane still agrees.
        const auto first = layer.planes.front().common.color;
        bool uniform = true;
        for (std::size_t j = 0; j < layer.planes.size(); ++j) {
            const auto& p = layer.planes[j];
            uniform &= first == p.common.color;
            if (!p.common.flags[1] || !p.common.opacity)
                continue;
            auto original = before ? source.select(*before, layer, j) : PreservedLines{};
            auto lines = brush::drawing_strokes(layer, j);
            if (lines.empty())
                continue;
            BoundInks inks;
            if (p.ink)
                for (const auto& s : p.ink->strokes) {
                    if (!s->style || !s->path || s->path->geometry.spans.size() + 1 != s->path->keys.size() ||
                        original.contains(s->path->geometry.line))
                        continue;
                    auto binding = native_style(*s->style);
                    if (!binding.style) {
                        pen();
                        binding = new_brushes.bind(*s);
                    }
                    binding.stroke = s.get();
                    inks.emplace(s->path->geometry.line, std::move(binding));
                }
            auto style = original.size() + inks.size() == lines.size() ? 1u : pen();
            auto data =
                vector_records(layer, j, input.dpi, style, int(native.offset_x), int(native.offset_y), original, inks);
            out.raw(data);
        }
        if (native.stroke) {
            file.replace_external(name, out.data);
            if (out.data.empty()) {
                retain(file.change("DELETE FROM VectorObjectList WHERE MainId=? AND LayerId=?", native.stroke, id) ==
                       1);
                native.stroke = 0;
            }
        } else if (!out.data.empty()) {
            native.stroke = file.allocate("VectorObjectList");
            file.row("VectorObjectList(MainId,CanvasId,LayerId,VectorData)", native.stroke, input.canvas_id, id,
                     file.external(out.data));
        }
        auto channel = [&](unsigned shift) { return unsigned((first >> shift) & 0xffff) * 0x10001u; };
        retain(file.change("UPDATE Layer SET VectorNormalStrokeIndex=? WHERE MainId=?", native.stroke, id) == 1);
        const bool recolored = !before || before->planes.empty() || first != before->planes.front().common.color;
        if (!before || (native.line_color && (recolored || !uniform))) {
            retain(file.change("UPDATE Layer SET DrawColorEnable=?,DrawColorMainRed=?,DrawColorMainGreen=?,"
                               "DrawColorMainBlue=? WHERE MainId=?",
                               int(uniform), channel(0), channel(16), channel(32), id) == 1);
        }
    }
    void save_layer(const DocumentData& d, std::size_t i, const ClipLayout::Entry& entry) {
        const auto [id, cel, owner] = entry.address;
        auto& native = input.nodes.at(id);
        const auto& layer = d.layers[i];
        const auto& old = entry.saved;
        retain(!native.auxiliary() && !native.folder && id != input.paper_id && written.insert(id).second &&
               !layer.opaque && layer.family == old.family);
        if (layer.common.name != old.common.name) {
            auto name = layer_name(layer.common.name, code);
            retain(!name.empty() && (id != cel || cel == input.root));
            retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", name, id) == 1);
        }
        if (layer.common.flags[1] != old.common.flags[1]) {
            retain(file.change("UPDATE Layer SET LayerVisibility=(LayerVisibility & ~1) | ? WHERE MainId=?",
                               int(bool(layer.common.flags[1])), id) == 1);
            refresh_preview = true;
        }
        if (layer.common.flags[0] != old.common.flags[0])
            retain(file.change("UPDATE Layer SET LayerLock=(LayerLock & ~1) | ? WHERE MainId=?",
                               int(bool(layer.common.flags[0])), id) == 1);
        if (layer.appearance.lock_alpha != old.appearance.lock_alpha)
            retain(
                file.change(
                    "UPDATE Layer SET LayerLock=((CASE WHEN LayerLock IS NULL THEN 0 ELSE LayerLock END)&~2) | ? WHERE MainId=?",
                    layer.appearance.lock_alpha ? 2 : 0, id) == 1);
        if (layer.appearance.draft != old.appearance.draft) {
            file.ensure("Layer", {"DraftLayer"});
            retain(file.change("UPDATE Layer SET DraftLayer=? WHERE MainId=?", int(layer.appearance.draft), id) == 1);
        }
        if (layer.appearance.label != old.appearance.label)
            tiles->label(id, layer.appearance.label);
        const bool mask_changed = layer.appearance.mask != old.appearance.mask ||
                                  layer.appearance.mask_inverted != old.appearance.mask_inverted ||
                                  layer.common.x != old.common.x || layer.common.y != old.common.y || resized;
        if ((native.mask || layer.appearance.mask) &&
            (mask_changed || layer.appearance.mask_enabled != old.appearance.mask_enabled)) {
            const auto& a = layer.appearance;
            tiles->mask(id, a.mask.get(), layer.common.x, layer.common.y, a.mask_inverted, a.mask_enabled, &native,
                        mask_changed);
            refresh_preview = true;
        }
        if (layer.common.opacity != old.common.opacity) {
            retain(file.change("UPDATE Layer SET LayerOpacity=? WHERE MainId=?",
                               (std::clamp(layer.common.opacity, 0, 100) * 256 + 50) / 100, id) == 1);
            refresh_preview = true;
        }
        if (layer.appearance.clipped != old.appearance.clipped) {
            retain(file.change("UPDATE Layer SET LayerClip=? WHERE MainId=?", int(layer.appearance.clipped), id) == 1);
            refresh_preview = true;
        }
        if (layer.appearance.blend != old.appearance.blend) {
            retain((layer.appearance.blend <= 26 || layer.appearance.blend == 36) &&
                   file.change("UPDATE Layer SET LayerComposite=? WHERE MainId=?", int(layer.appearance.blend), id) ==
                       1);
            refresh_preview = true;
        }
        const bool unchanged = same_contents(layer, old);
        if (!unchanged) {
            if (native.vector) {
                retain(vector_layer(layer));
                vectors(id, layer, &old);
            } else if (native.embedded) {
                const auto* material = layer.image_material();
                retain(material && old.image_material() &&
                       material->source->same_pixels(*old.image_material()->source));
                auto matrix = Homography::translate(-double(native.offset_x), -double(native.offset_y)) *
                              Homography{material->from_unit};
                auto pose = image_placement(matrix, material->source->width, material->source->height);
                retain(file.change("UPDATE Layer SET ResizableImageInfo=? WHERE MainId=?", pose, id) == 1);
            } else if (native.type == 2) {
                // Painting over the colour source makes it a pixel layer.
                // Changing just the mask keeps the CSP fill recipe intact.
                retain(file.change("UPDATE Layer SET LayerType=?,GradationFillInfo=NULL,"
                                   "DrawToRenderOffscreenType=0,DrawToRenderMipmapType=0 WHERE MainId=?",
                                   layer.appearance.mask ? 3 : 1, id) == 1);
            } else
                retain(native.type == 1 || native.type == 3);
            const auto surface = layer_source(d, i);
            tiles->rewrite(id, native.raster, native.thumbnail, surface);
            retain(file.change("UPDATE Layer SET LayerRenderOffscrOffsetX=?,"
                               "LayerRenderOffscrOffsetY=? WHERE MainId=?",
                               -native.offset_x, -native.offset_y, id) == 1);
            refresh_preview = true;
        }
        updated.remember(layer, entry.address, unchanged ? native.fill : nullptr, native.native);
    }
    bool under(Id child, Id parent) const {
        for (std::size_t depth = 0; depth < input.nodes.size(); ++depth) {
            if (child == parent)
                return true;
            auto above = input.parent.find(child);
            if (above == input.parent.end())
                return false;
            child = above->second;
        }
        return false;
    }
    std::vector<Bytes> introduced;
    std::set<Id> new_tracks;
    std::vector<Id> children(Id parent) const {
        std::vector<Id> result;
        for (auto child = input.nodes.at(parent).first; child; child = input.nodes.at(child).next) {
            retain(result.size() < input.nodes.size());
            result.push_back(child);
        }
        return result;
    }
    void connect(Id parent, std::vector<Id> order) {
        auto& folder = input.nodes.at(parent);
        retain(folder.folder);
        auto first = order.empty() ? 0 : order.front();
        if (folder.first != first) {
            retain(file.change("UPDATE Layer SET LayerFirstChildIndex=? WHERE MainId=?", first, parent) == 1);
            folder.first = first;
        }
        std::set<Id> unique;
        for (std::size_t i = 0; i < order.size(); ++i) {
            auto id = order[i];
            retain(id && id != parent && unique.insert(id).second);
            auto& layer = input.nodes.at(id);
            auto next = i + 1 < order.size() ? order[i + 1] : 0;
            if (layer.next != next) {
                retain(file.change("UPDATE Layer SET LayerNextIndex=? WHERE MainId=?", next, id) == 1);
                layer.next = next;
            }
            input.parent[id] = parent;
        }
    }
    void append(Id parent, Id layer) {
        auto entries = children(parent);
        auto place = std::ranges::find_if(entries, [&](Id id) {
            const auto& l = input.nodes.at(id);
            return l.light_table || l.type == 800 || l.type == 10016;
        });
        entries.insert(place, layer);
        connect(parent, std::move(entries));
    }
    Id create_layer(std::string_view title, int folder, bool animated, const DocumentData* d = nullptr,
                    std::size_t index = 0) {
        file.ensure("Layer", {"AnimationFolder", "DrawToRenderOffscreenType", "VectorNormalStrokeIndex",
                              "VectorNormalType", "MixSubColorForEveryPlot", "DrawColorEnable", "DrawColorMainRed",
                              "DrawColorMainGreen", "DrawColorMainBlue"});
        Id id = file.allocate("Layer");
        auto [it, inserted] = input.nodes.try_emplace(id);
        retain(inserted);
        auto& row = it->second;
        row.animation = animated;
        row.name = title;
        row.folder = folder != 0;
        const auto& uuid = introduced.emplace_back(make_uuid());
        row.uuid = layer_uuid(uuid);
        retain(uuids.emplace(uuid_key(row.uuid), id).second);
        row.visible = true;
        row.opacity = 256;
        int locked = 0;
        if (d) {
            const auto& l = d->layers.at(index);
            row.vector = vector_layer(l);
            row.type = row.vector ? 0 : 1;
            row.line_color = row.vector;
            row.visible = l.common.flags[1];
            row.opacity = unsigned((std::clamp(l.common.opacity, 0, 100) * 256 + 50) / 100);
            row.mode = l.appearance.blend;
            row.clipped = l.appearance.clipped;
            locked = int(bool(l.common.flags[0])) | (int(l.appearance.lock_alpha) << 1);
        }
        file.row("Layer(MainId,CanvasId,LayerName,LayerType,LayerLock,LayerClip,LayerMasking,LayerOffsetX,"
                 "LayerOffsetY,LayerRenderOffscrOffsetX,LayerRenderOffscrOffsetY,LayerOpacity,LayerComposite,"
                 "LayerFolder,LayerVisibility,LayerSelect,LayerNextIndex,LayerFirstChildIndex,LayerUuid,"
                 "AnimationFolder,DrawToRenderOffscreenType,VectorNormalStrokeIndex,VectorNormalType,"
                 "MixSubColorForEveryPlot,DrawColorEnable)",
                 id, input.canvas_id, title, row.type, locked, int(row.clipped), folder ? 32 : 0, 0, 0, 0, 0,
                 row.opacity, row.mode, folder, int(row.visible), 0, 0, 0, row.uuid, int(animated), row.vector ? 10 : 0,
                 0, 0, int(row.vector), int(row.vector));
        if (d) {
            const auto& l = d->layers.at(index);
            if (row.vector)
                vectors(id, l, nullptr);
            auto surface = layer_source(*d, index);
            tiles->layer(int(id), &surface, 0);
            if (l.appearance.label)
                tiles->label(id, l.appearance.label);
            if (l.appearance.draft) {
                file.ensure("Layer", {"DraftLayer"});
                retain(file.change("UPDATE Layer SET DraftLayer=1 WHERE MainId=?", id) == 1);
            }
            if (l.appearance.mask)
                tiles->mask(id, l.appearance.mask.get(), l.common.x, l.common.y, l.appearance.mask_inverted,
                            l.appearance.mask_enabled);
        } else
            tiles->layer(int(id), nullptr, 0);
        refresh_preview = true;
        return id;
    }
    std::set<Bytes> removed;
    void detach(Id id) {
        auto& layer = input.nodes.at(id);
        retain(id != input.paper_id && id != input.root && !layer.first && !layer.animation &&
               input.parent.contains(id));
        for (const auto& [_, other] : input.nodes)
            retain(other.link.empty() || uuid_key(other.link) != uuid_key(layer.uuid));
        auto uuid = layer_key(id);
        if (file.has_table("Track")) {
            Query refs(file.db(), "SELECT LayerUuidWithTrack FROM Track");
            while (refs.step())
                retain(refs.data("LayerUuidWithTrack") != uuid);
        }
        if (file.has_table("LayerObject")) {
            Query objects(file.db(), "SELECT MainId FROM LayerObject WHERE LayerId=? LIMIT 1");
            objects.bind(1, id);
            retain(!objects.step());
        }
        const auto parent = input.parent.at(id);
        auto order = children(parent);
        retain(std::erase(order, id) == 1);
        connect(parent, std::move(order));
        if (layer.stroke) {
            file.replace_external(resource(layer.stroke, id), {});
            retain(file.change("DELETE FROM VectorObjectList WHERE MainId=? AND LayerId=?", layer.stroke, id) == 1);
        }
        Query grids(file.db(), "SELECT BlockData FROM Offscreen WHERE LayerId=?");
        grids.bind(1, id);
        while (grids.step()) {
            auto key = grids.text("BlockData");
            if (chunks.items.contains(key))
                file.replace_external(key, {});
        }
        file.change("DELETE FROM Offscreen WHERE LayerId=?", id);
        file.change("DELETE FROM MipmapInfo WHERE LayerId=?", id);
        file.change("DELETE FROM Mipmap WHERE LayerId=?", id);
        file.change("DELETE FROM LayerThumbnail WHERE LayerId=?", id);
        retain(file.change("DELETE FROM Layer WHERE MainId=?", id) == 1);
        removed.insert(std::move(uuid));
        input.parent.erase(id);
        input.nodes.erase(id);
        refresh_preview = true;
    }
    void remove_art() {
        if (written.size() == previous.art.size())
            return;
        std::set<Id> owners;
        for (auto& [_, entry] : previous.art) {
            auto [id, cel, owner] = entry.address;
            if (written.contains(id))
                continue;
            retain(input.nodes.contains(id) && under(id, cel) && under(cel, owner) && !input.nodes.at(id).auxiliary() &&
                   !input.nodes.at(id).folder);
            detach(id);
            if (cel != owner && id != cel)
                owners.insert(cel);
        }
        for (auto id : owners) {
            const auto& cell = input.nodes.at(id);
            if (!cell.first && cell.folder)
                detach(id);
        }
    }
    void unlink_track(Id id) {
        Query q(file.db(), "SELECT * FROM Track WHERE MainId=?");
        q.bind(1, id);
        retain(q.step());
        const auto next = q.integer("TrackNextIndex"), page = q.integer("ItemId");
        const auto old = q.text("TrackActionMixer"), current = q.text("TrackActionMixer2");
        retain(!q.step());
        int links = file.change("UPDATE TimeLine SET FirstTrack=? WHERE MainId=? AND FirstTrack=?", next, page, id);
        links += file.change("UPDATE Track SET TrackNextIndex=? WHERE ItemId=? AND TrackNextIndex=?", next, page, id);
        retain(links == 1 && file.change("DELETE FROM Track WHERE MainId=?", id) == 1);
        if (chunks.items.contains(old))
            file.replace_external(old, {});
        if (chunks.items.contains(current) && current != old)
            file.replace_external(current, {});
    }
    void remove_medium(std::size_t index) {
        const auto& slot = previous.media.at(index);
        const auto& clip = previous.sources.at(index);
        retain(std::ranges::count(previous.media, slot.layer, &ClipLayout::Media::layer) == 1 &&
               std::ranges::count(previous.media, slot.track, &ClipLayout::Media::track) == 1 && clip.timeline);
        Query q(file.db(), "SELECT * FROM Track WHERE MainId=?");
        q.bind(1, slot.track);
        retain(q.step() && q.integer("ItemId") == previous.pages.at(*clip.timeline) &&
               q.data("LayerUuidWithTrack") == layer_key(slot.layer) &&
               q.integer("TrackKind") == (clip.info.audio ? 4001 : 4000));
        retain(!q.step());
        unlink_track(slot.track);
        if (clip.info.audio && !slot.object.empty())
            retain(file.change("DELETE FROM LayerObject WHERE LayerId=? AND ObjectUuid=?", slot.layer, slot.object) ==
                   1);
        detach(slot.layer);
        // Shared footage must remain available to every other segment.
        Query item(file.db(), "SELECT * FROM CanvasItem WHERE MainId=?");
        item.bind(1, slot.item);
        retain(item.step() && item.text("ItemType") == (clip.info.audio ? "Audio" : "Movie"));
        auto uuid = item.text("ItemUuid");
        const auto bank = item.integer("BankId"), binary = item.integer("ItemBinaryMainIndex"),
                   successor = item.integer("ItemNextItemMainIndex");
        retain(!uuid.empty() && !item.step());
        for (const auto& [_, layer] : input.nodes)
            if (uuid_key(layer.item) == uuid_key(uuid))
                return;
        if (file.has_table("LayerObject")) {
            Query extra(file.db(), "SELECT BankItemUuid FROM LayerObject");
            while (extra.step())
                if (uuid_key(extra.text("BankItemUuid")) == uuid_key(uuid))
                    return;
        }
        int references =
            file.change("UPDATE CanvasItemBank SET BankRootItemMainIndex=? WHERE MainId=? AND BankRootItemMainIndex=?",
                        successor, bank, slot.item);
        references +=
            file.change("UPDATE CanvasItem SET ItemNextItemMainIndex=? WHERE BankId=? AND ItemNextItemMainIndex=?",
                        successor, bank, slot.item);
        retain(references == 1 && file.change("DELETE FROM CanvasItem WHERE MainId=?", slot.item) == 1);
        if (binary) {
            Query raw(file.db(), "SELECT ItemBinaryData FROM CanvasItemBinary WHERE MainId=? AND ItemId=?");
            raw.bind(1, binary);
            raw.bind(2, slot.item);
            retain(raw.step());
            const auto blob = raw.text("ItemBinaryData");
            retain(!raw.step() && file.change("DELETE FROM CanvasItemBinary WHERE MainId=?", binary) == 1);
            Query remaining(file.db(), "SELECT ItemBinaryData FROM CanvasItemBinary");
            while (remaining.step())
                if (remaining.text("ItemBinaryData") == blob)
                    return;
            file.replace_external(blob, {});
        }
    }
    void extend_composition() {
        if ((introduced.empty() && removed.empty()) || !file.has_table("LayerCompManager") ||
            !file.has_table("LayerComp"))
            return;
        Query last(file.db(), "SELECT c.MainId,c.CompLayerInfo FROM LayerCompManager m "
                              "JOIN LayerComp c ON m.LastStateLayerCompIndex=c.MainId AND m.MainId=c.BankId LIMIT 1");
        if (!last.step())
            return;
        auto cells = last.data("CompLayerInfo");
        if (cells.empty())
            return;
        Reader r(cells);
        retain(r.u32() == 8);
        const auto count = r.u32();
        retain(count <= r.remaining() / 8 && introduced.size() <= UINT32_MAX - count);
        Writer saved;
        unsigned kept{};
        for (unsigned n = 0; n < count; ++n) {
            auto start = r.offset();
            auto size = r.u32();
            retain(size >= 8 && size - 4 <= r.remaining());
            Reader record(r.take(size - 4));
            if (size >= 24 && record.u32() == 16 && removed.contains(record.bytes(16)))
                continue;
            saved.raw(std::span(cells).subspan(start, size));
            ++kept;
        }
        retain(!r.remaining());
        Writer out;
        out.u32(8);
        out.u32(unsigned(kept + introduced.size()));
        out.raw(saved.data);
        for (auto& uuid : introduced) {
            out.u32(32);
            out.u32(16);
            out.raw(uuid);
            out.u32(0x661);
            out.u32(0);
        }
        retain(file.change("UPDATE LayerComp SET CompLayerInfo=? WHERE MainId=?", out.data, last.integer("MainId")) ==
               1);
    }
    auto prior_binding(const retas::Layer& layer) const {
        auto it = previous.art.find(layer.common.runtime_identity);
        if (it == previous.art.end())
            for (const auto& p : layer.planes)
                if ((it = previous.art.find(p.common.runtime_identity)) != previous.art.end())
                    break;
        return it;
    }
    Id source_track(const ImportedTrack& track) {
        // Never identify existing layers by a localized display name.
        // Several cels routinely contain identically named black planes.
        for (const auto& film : track.films)
            for (const auto& l : film.drawing.layers)
                if (auto it = prior_binding(l); it != previous.art.end()) {
                    if (it->second.address[2] != input.root)
                        return it->second.address[2];
                    const auto id = create_layer(track.name, 1, true);
                    append(input.root, id);
                    new_tracks.insert(id);
                    start_animation(id, film.name);
                    return id;
                }
        // An empty animation folder has no cel that could supply a native
        // binding. Its stage node still identifies it, even if a different
        // folder contains another track with exactly the same name.
        auto available = [this](Id key) {
            return std::ranges::find(folders, key) == folders.end() &&
                   std::ranges::none_of(previous.unassigned, [key](auto& item) { return item.second == key; });
        };
        if (!track.stationary && book.selected < book.timelines.size()) {
            const auto* row = book.timelines[book.selected].stage.track(ScoreBank::Derived, folders.size());
            if (row && row->source && available(row->source)) {
                auto item = input.nodes.find(row->source);
                if (item != input.nodes.end() && item->second.animation)
                    return item->first;
            }
        }
        Id id{};
        for (const auto& [key, l] : input.nodes)
            if (l.animation && !track.stationary && l.name == track.name && available(key)) {
                retain(!id);
                id = key;
            }
        if (!id) {
            id = create_layer(track.name, 1, !track.stationary);
            append(input.root, id);
            new_tracks.insert(id);
        }
        return id;
    }
    std::set<Id> written_groups;
    Id art_folder(Id cel, Id prior_cel, const LayerGroup& g) {
        auto original = previous.folders.find({prior_cel, g.id});
        if (first_cel == cel && original == previous.folders.end())
            original = previous.folders.find({input.root, g.id});
        Id id{};
        LayerGroup defaults;
        defaults.visible = true;
        defaults.blend = 0;
        if (original == previous.folders.end()) {
            id = create_layer(g.name, g.collapsed ? 17 : 1, false);
            defaults.collapsed = g.collapsed;
        } else {
            id = original->second.id;
            retain(id != input.root && id != cel && input.nodes.contains(id) && under(id, cel));
        }
        const auto& old = original == previous.folders.end() ? defaults : original->second.saved;
        auto& native = input.nodes.at(id);
        retain(native.folder && !native.animation && !native.auxiliary() && written_groups.insert(id).second);
        if (g.name != native.name)
            retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", g.name, id) == 1);
        if (g.visible != old.visible)
            retain(file.change("UPDATE Layer SET LayerVisibility=(LayerVisibility & ~1) | ? WHERE MainId=?",
                               int(g.visible), id) == 1);
        if (g.opacity != old.opacity)
            retain(file.change("UPDATE Layer SET LayerOpacity=? WHERE MainId=?", (int(g.opacity) * 256 + 50) / 100,
                               id) == 1);
        if (g.blend != old.blend)
            retain(file.change("UPDATE Layer SET LayerComposite=? WHERE MainId=?",
                               g.blend == LayerAppearance::pass_through ? 0 : int(g.blend), id) == 1);
        if (g.clipped != old.clipped)
            retain(file.change("UPDATE Layer SET LayerClip=? WHERE MainId=?", int(g.clipped), id) == 1);
        if (g.collapsed != old.collapsed)
            retain(file.change("UPDATE Layer SET LayerFolder=(LayerFolder & ~16) | ? WHERE MainId=?",
                               g.collapsed ? 16 : 0, id) == 1);
        if (g.locked != old.locked)
            retain(file.change("UPDATE Layer SET LayerLock=(LayerLock & ~1) | ? WHERE MainId=?", int(g.locked), id) ==
                   1);
        if (g.label != old.label)
            tiles->label(id, g.label);
        const bool redraw = g.mask != old.mask || g.mask_inverted != old.mask_inverted || resized;
        if ((g.mask || native.mask) && (redraw || g.mask_enabled != old.mask_enabled))
            tiles->mask(id, g.mask.get(), 0, 0, g.mask_inverted, g.mask_enabled, &native, redraw);
        refresh_preview |= g.visible != old.visible || g.opacity != old.opacity || g.blend != old.blend ||
                           g.clipped != old.clipped || redraw || g.mask_enabled != old.mask_enabled;
        updated.folders[{cel, g.id}] = {id, g};
        return id;
    }
    void order_art(Id cel, Id prior_cel, const DocumentData& d, const std::vector<std::vector<Id>>& entries) {
        if (entries.size() == 1 && entries[0] == std::vector<Id>{cel} && d.groups.empty())
            return;
        retain(input.nodes.at(cel).folder);
        const retas::folders::Tree tree(d);
        std::map<Id, std::vector<Id>> desired, before;
        std::set<Id> placed;
        auto visit = [&](auto&& self, Id parent, std::uint64_t folder) -> void {
            auto& order = desired[parent];
            for (auto item : tree.at(folder).children) {
                if (item.folder) {
                    const auto id = art_folder(cel, prior_cel, tree.at(item.folder).value);
                    retain(placed.insert(id).second);
                    order.push_back(id);
                    self(self, id, item.folder);
                } else
                    for (auto id : entries.at(item.layer)) {
                        retain(placed.insert(id).second);
                        order.push_back(id);
                    }
            }
        };
        visit(visit, cel, 0);
        // Snapshot every old sibling chain before rewriting the first one.
        // A reparented node's NextIndex belongs to its old parent until then.
        for (const auto& [parent, _] : desired)
            before[parent] = children(parent);
        for (auto id : placed)
            if (auto old = input.parent.find(id); old != input.parent.end() && !before.contains(old->second))
                before[old->second] = children(old->second);
        for (const auto& [parent, old] : before) {
            const auto& sequence = desired[parent];
            std::vector<Id> after;
            std::size_t next = 0;
            for (auto id : old) {
                // Keep unrecognized layers, paper, and light-table records
                // in their original slots. Only owned artwork can migrate.
                if (!placed.contains(id))
                    after.push_back(id);
                else if (next < sequence.size())
                    after.push_back(sequence.at(next++));
            }
            auto insert = std::ranges::find_if(after, [&](Id id) { return input.nodes.at(id).auxiliary(); });
            after.insert(insert, sequence.begin() + std::ptrdiff_t(next), sequence.end());
            if (after != old) {
                connect(parent, std::move(after));
                refresh_preview = true;
            }
        }
    }
    void remove_art_folders() {
        std::set<Id> pending;
        for (const auto& [_, g] : previous.folders)
            if (!written_groups.contains(g.id) && input.nodes.contains(g.id))
                pending.insert(g.id);
        while (!pending.empty()) {
            const auto size = pending.size();
            for (auto it = pending.begin(); it != pending.end();) {
                if (input.nodes.at(*it).first) {
                    ++it;
                    continue;
                }
                detach(*it);
                it = pending.erase(it);
            }
            retain(pending.size() < size);
        }
    }
    Id art(const DocumentData& d, bool current, Id owner, std::string_view label = {}) {
        retain(d.base.width() == int(input.w) && d.base.height() == int(input.h) && d.base.dpi == input.dpi);
        Id cel = input.nodes.at(owner).animation ? 0 : owner;
        for (const auto& layer : d.layers) {
            auto it = prior_binding(layer);
            if (it == previous.art.end())
                continue;
            auto [id, parent, track] = it->second.address;
            if (first_cel && track == input.root) {
                parent = first_cel;
                track = first_track;
            }
            retain(track == owner && (!cel || parent == cel) && input.nodes.contains(id) &&
                   input.nodes.contains(parent) && under(id, parent) && under(parent, track) &&
                   under(track, input.root));
            cel = parent;
        }
        if (!cel) {
            retain(!label.empty());
            for (auto id : children(owner))
                if (input.nodes.at(id).name == label && !input.nodes.at(id).auxiliary()) {
                    retain(!cel);
                    cel = id;
                }
            if (!cel) {
                cel = create_layer(label, 17, false);
                append(owner, cel);
            }
        }
        auto split = [&](const retas::Layer& l) {
            if (!drawing_planes(l))
                return false;
            auto prev = previous.art.find(l.common.runtime_identity);
            // Several consecutive ink colors in a native CSP vector layer
            // are a single original layer. Keep that binding on round-trip.
            if (prev != previous.art.end() && prev->second.saved.planes.size() > 1)
                return false;
            return l.planes.size() > 1 || (prev == previous.art.end() && prior_binding(l) != previous.art.end());
        };
        const auto prior_cel = cel;
        if (!input.nodes.at(cel).folder && (!d.groups.empty() || d.layers.size() > 1 || split(d.layers.front()))) {
            // A bare CSP cel must become a folder before inserting its siblings.
            retain(cel != owner && input.parent.at(cel) == owner && !label.empty());
            auto siblings = children(owner);
            auto slot = std::ranges::find(siblings, cel);
            retain(slot != siblings.end());
            *slot = cel = create_layer(label, 17, false);
            connect(owner, std::move(siblings));
            connect(cel, {prior_cel});
        }
        std::vector<std::vector<Id>> entries;
        auto write_one = [&](const DocumentData& source, std::size_t index, auto it, bool selected) {
            auto& l = source.layers[index];
            Id id{};
            if (it != previous.art.end()) {
                id = it->second.address[0];
                if (it->second.geometry || prior_cel != cel) {
                    auto entry = it->second;
                    if (entry.geometry)
                        entry.saved.specific = *entry.geometry;
                    entry.address[1] = cel;
                    save_layer(source, index, entry);
                } else
                    save_layer(source, index, it->second);
                if (first_cel && it->second.address[2] == input.root)
                    updated.art.at(l.common.runtime_identity).address = {id, cel, owner};
            } else {
                auto title = layer_name(l.common.name, code);
                if (title.empty())
                    title = "Layer " + std::to_string(index + 1);
                id = create_layer(title, 0, false, &source, index);
                updated.remember(l, {id, cel, owner});
            }
            entries.back().push_back(id);
            if (current && selected)
                active = id;
        };
        for (std::size_t i = 0; i < d.layers.size(); ++i) {
            const auto& l = d.layers[i];
            entries.emplace_back();
            auto it = previous.art.find(l.common.runtime_identity);
            if (!split(l)) {
                write_one(d, i, it, int(i) == d.current_layer);
                continue;
            }
            auto title = layer_name(l.common.name, code);
            if (title.empty())
                title = "Layer " + std::to_string(i + 1);
            DocumentData view;
            view.base = d.base;
            view.dga = d.dga;
            view.current_layer = 0;
            auto& one = view.layers.emplace_back(l);
            one.current_plane = 0;
            one.planes.resize(1);
            std::shared_ptr<const Bytes> geometry;
            for (std::size_t j = 0; j < l.planes.size(); ++j) {
                const auto& plane = l.planes[j];
                auto id = plane.common.runtime_identity;
                isolate_plane(one, l, j, plane_name(title, l, j, code), code);
                auto binding = previous.art.find(id);
                if (it != previous.art.end() && it->second.saved.planes.size() == 1 &&
                    it->second.saved.planes.front().common.runtime_identity == id)
                    binding = it;
                write_one(view, 0, binding, int(i) == d.current_layer && int(j) == l.current_plane);
                auto& entry = updated.art.at(id);
                if (!entry.saved.specific.empty()) {
                    if (!geometry)
                        geometry = std::make_shared<const Bytes>(std::move(entry.saved.specific));
                    Bytes{}.swap(entry.saved.specific);
                    entry.geometry = geometry;
                }
            }
        }
        order_art(cel, prior_cel, d, entries);
        if (cel != owner && input.nodes.at(cel).name != label) {
            retain(!label.empty());
            retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", label, cel) == 1);
        }
        return cel;
    }
    void artwork() {
        if (book.still) {
            art(*book.still, true, input.root);
        } else
            for (const auto& track : book.tracks) {
                const auto owner = source_track(track);
                retain(owner && input.nodes.contains(owner) && owner != input.root &&
                       std::ranges::find(folders, owner) == folders.end());
                for (const auto& film : track.films) {
                    auto id = art(film.drawing, film.current, owner, film.name);
                    if (!film.light_key.empty())
                        lights.try_emplace(film.light_key, id);
                }
                auto& layer = input.nodes.at(owner);
                retain(layer.animation != track.stationary);
                if (layer.name != track.name)
                    retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", track.name, owner) == 1);
                if (input.appearance(owner).visible != track.visible) {
                    retain(file.change("UPDATE Layer SET LayerVisibility=(LayerVisibility & ~1) | ? WHERE MainId=?",
                                       int(track.visible), owner) == 1);
                    refresh_preview = true;
                }
                folders.push_back(owner);
            }
        for (const auto& loose : book.loose) {
            auto& owner = updated.unassigned[loose.parent];
            if (!owner) {
                if (auto prior = previous.unassigned.find(loose.parent); prior != previous.unassigned.end())
                    owner = prior->second;
                else {
                    owner = create_layer("其他", 17, true);
                    input.nodes.at(owner).visible = false;
                    retain(file.change("UPDATE Layer SET LayerVisibility=0 WHERE MainId=?", owner) == 1);
                    append(input.root, owner);
                }
            }
            auto cell = art(loose.film.drawing, false, owner, loose.film.name);
            if (!loose.film.light_key.empty())
                lights.try_emplace(loose.film.light_key, cell);
        }
        remove_art();
        remove_art_folders();
        if (active && input.active != active) {
            file.change("UPDATE Layer SET LayerSelect=LayerSelect & ~1 WHERE CanvasId=1 AND (LayerSelect & 1)!=0");
            retain(
                file.change(
                    "UPDATE Layer SET LayerSelect=(CASE WHEN LayerSelect IS NULL THEN 0 ELSE LayerSelect END) | 1 WHERE MainId=?",
                    active) == 1);
            retain(file.change("UPDATE Canvas SET CanvasCurrentLayer=? WHERE MainId=?", active, input.canvas_id) == 1);
        }
    }
    void mixer(Id id, const Mixer& legacy, const Mixer& now, const Bytes& map) {
        Query q(file.db(), "SELECT TrackActionMixer,TrackActionMixer2 FROM Track WHERE MainId=?");
        q.bind(1, id);
        retain(q.step());
        auto old_key = q.text("TrackActionMixer"), key = q.text("TrackActionMixer2");
        retain(!q.step());
        auto put = [&](const std::string& name, const Mixer& data) {
            if (name.empty())
                return file.external(data.bytes);
            file.replace_external(name, data.bytes);
            return ascii(name);
        };
        const auto first = put(old_key, legacy);
        const auto second = put(key, now);
        retain(file.change("UPDATE Track SET TrackActionMixerSize=?,TrackActionMixer=?,TrackActionMixer2Size=?,"
                           "TrackActionMixer2=?,TrackValueMap=? WHERE MainId=?",
                           legacy.uncompressed, first, now.uncompressed, second, map, id) == 1);
    }
    Bytes layer_key(Id id) const {
        auto text = uuid_key(input.nodes.at(id).uuid);
        retain(text.size() == 32);
        Bytes result;
        auto digit = [](char c) -> int {
            if (c >= '0' && c <= '9')
                return c - '0';
            retain(c >= 'a' && c <= 'f');
            return 10 + c - 'a';
        };
        for (std::size_t i = 0; i < 32; i += 2)
            result.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text[i + 1])));
        return result;
    }
    void add_page(const ImportedTimeline& page, Id bank) {
        const auto id = file.allocate("TimeLine");
        const auto first = file.allocate("Track");
        auto last = first;
        if (updated.pages.empty())
            retain(file.change("UPDATE AnimationCutBank SET FirstTimeLine=?,Enable=1 WHERE MainId=?", id, bank) == 1);
        else
            retain(file.change("UPDATE TimeLine SET NextTimeLine=? WHERE MainId=?", id, updated.pages.back()) == 1);
        auto end = double(page.first) + page.columns.front().size();
        file.row("TimeLine(MainId,BankId,NextTimeLine,NextScenario,FirstTrack,TimeLineUuid,TimeLineName,"
                 "SceneIndexForName,CutIndexForName,CurrentFrame,FrameRate,StartFrame,EndFrame,GuidelineFrameRate,"
                 "LabelFirstIndex,SmallestStartFrame,BiggestEndFrame)",
                 id, bank, 0, 0, first, make_uuid(), page.name, page.scene, page.cut, double(page.first) + page.current,
                 page.fps, page.first, end, page.guide, 0, page.first, end);
        if (input.paper_id) {
            ImportedTrack paper;
            paper.stationary = true;
            last = file.allocate("Track");
            write_art_track(file, page, 0, paper, first, bank, id, last, layer_key(input.paper_id), 2003);
        }
        for (std::size_t j = 0; j < folders.size(); ++j) {
            const auto& t = book.tracks[j];
            auto next = j + 1 == folders.size() ? 0 : file.allocate("Track");
            write_art_track(file, page, j, t, last, bank, id, next, layer_key(folders[j]), t.stationary ? 1000 : 2000);
            last = next;
        }
        updated.pages.push_back(id);
        refresh_preview = true;
    }
    void start_animation(Id track, std::string_view label) {
        // Give an existing still a cel folder without recreating its native
        // children. Leave paper and CSP-only objects in the canvas root.
        retain(previous.pages.empty() && track != input.root && !first_cel);
        first_cel = create_layer(label, 17, false);
        first_track = track;
        std::vector<Id> root, artwork;
        for (auto child : children(input.root)) {
            if (child != track && std::ranges::any_of(previous.art, [&](const auto& pair) {
                    return under(pair.second.address[0], child);
                }))
                artwork.push_back(child);
            else
                root.push_back(child);
        }
        connect(input.root, std::move(root));
        connect(track, {first_cel});
        connect(first_cel, std::move(artwork));
    }
    const StageNode* published_node(std::size_t page, Id layer) const {
        if (page >= previous.stages.size() || !layer)
            return nullptr;
        const auto& nodes = previous.stages[page].nodes;
        auto it = std::ranges::find(nodes, layer, &StageNode::source);
        return it == nodes.end() ? nullptr : &*it;
    }
    bool pose_changed(std::size_t page, Id layer, const StageNode* node) const {
        auto prior = published_node(page, layer);
        if (!prior || !node) {
            auto only = prior ? prior : node;
            return only && (only->kind == StageKind::Camera || !only->motion.identity());
        }
        return prior->enabled != node->enabled || prior->motion != node->motion || prior->width != node->width ||
               prior->height != node->height;
    }
    void remove_group(Id layer) {
        // A folder owns only its transform. Keep the complete subtree, including
        // CSP-only siblings, and splice it into the slot the folder occupied.
        const auto uuid = layer_key(layer);
        std::vector<Id> tracks;
        {
            Query q(file.db(), "SELECT MainId,TrackKind FROM Track WHERE LayerUuidWithTrack=?");
            q.bind(1, uuid);
            while (q.step()) {
                retain(q.integer("TrackKind") == 1000 || q.integer("TrackKind") == 2005);
                tracks.push_back(q.integer("MainId"));
            }
        }
        for (auto t : tracks)
            unlink_track(t);
        auto parent = input.parent.at(layer);
        auto siblings = children(parent);
        auto content = children(layer);
        auto slot = std::ranges::find(siblings, layer);
        retain(slot != siblings.end());
        siblings.insert(slot, content.begin(), content.end());
        connect(layer, {});
        connect(parent, std::move(siblings));
        detach(layer);
    }
    void group_track(std::size_t page, const StageNode& node) {
        const auto timeline = updated.pages.at(page);
        const auto& data = book.timelines.at(page);
        const auto layer = node.source;
        const auto uuid = layer_key(layer);
        const auto kind = node.kind == StageKind::Camera ? 2005 : 1000;
        ImportedTrack group;
        group.stationary = true;
        Query ref(file.db(), "SELECT MainId,TrackKind FROM Track WHERE LayerUuidWithTrack=? AND ItemId=?");
        ref.bind(1, uuid);
        ref.bind(2, timeline);
        if (ref.step()) {
            auto id = ref.integer("MainId");
            retain(ref.integer("TrackKind") == kind && !ref.step());
            if (pose_changed(page, layer, &node)) {
                mixer(id, encode_mixer(data, 0, group, true, &node), encode_mixer(data, 0, group, false, &node),
                      track_value_map(data, 0, group, &node));
            } else if (node.kind == StageKind::Camera || node.motion.keyed())
                retain(file.change("UPDATE Track SET TrackValueMap=? WHERE MainId=?",
                                   track_value_map(data, 0, group, &node), id) == 1);
            return;
        }
        // Some imported folders intentionally have no track on this page.
        if (published_node(page, layer) && !pose_changed(page, layer, &node))
            return;
        Query q(file.db(), "SELECT BankId,FirstTrack FROM TimeLine WHERE MainId=?");
        q.bind(1, timeline);
        retain(q.step());
        auto id = file.allocate("Track");
        write_art_track(file, data, 0, group, id, q.integer("BankId"), timeline, q.integer("FirstTrack"), uuid, kind,
                        &node);
        retain(file.change("UPDATE TimeLine SET FirstTrack=? WHERE MainId=?", id, timeline) == 1);
    }
    void composition() {
        if (book.timelines.empty())
            return;
        updated.stages.reserve(book.timelines.size());
        for (auto& page : book.timelines) {
            page.stage.validate();
            updated.stages.push_back(page.stage);
        }
        auto& current = updated.stages[book.selected];
        if (current.nodes.empty())
            return;
        const TimelineStage empty;
        const auto& old = book.selected < previous.stages.size() ? previous.stages[book.selected] : empty;
        std::map<StageId, Id> bound;
        std::set<Id> pending;
        for (auto& node : old.nodes)
            if (node.group() && node.source)
                pending.insert(node.source);
        std::map<std::uint64_t, Id> movies;
        for (std::size_t i = 0; i < book.media.size(); ++i)
            movies.emplace(book.media[i].id, updated.media.at(i).layer);
        for (auto& n : current.nodes)
            if (n.group()) {
                auto prior = n.source ? published_node(book.selected, n.source) : nullptr;
                if (!prior || prior->kind != n.kind)
                    prior = old.find(n.id);
                auto layer = prior && prior->kind == n.kind ? prior->source : 0;
                if (!layer || !pending.erase(layer)) {
                    layer = create_layer(n.title, n.kind == StageKind::Camera ? 1 : 17, false);
                    append(input.root, layer);
                } else {
                    retain(input.nodes.contains(layer) && input.nodes.at(layer).folder && layer != input.root);
                    if (input.nodes.at(layer).name != n.title)
                        retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", n.title, layer) == 1);
                }
                bound[n.id] = layer;
            }
        for (auto layer : pending)
            remove_group(layer);
        for (std::size_t i = 0; i < updated.stages.size(); ++i) {
            auto& stage = updated.stages[i];
            for (auto& n : stage.nodes) {
                if (n.group()) {
                    if (!bound.contains(n.id)) {
                        n.source = 0;
                        continue;
                    }
                    n.source = bound.at(n.id);
                    group_track(i, n);
                } else if (n.kind == StageKind::Artwork)
                    n.source = folders.at(n.row);
                else
                    n.source = movies.contains(n.media) ? movies.at(n.media) : 0;
                if (!n.source)
                    continue;
                if (i == book.selected) {
                    bound[n.id] = n.source;
                    if (pose_changed(i, n.source, &n)) {
                        write_stage_layer(file, n.source, n, book.timelines[i].current, true);
                        refresh_preview = true;
                    }
                }
            }
        }
        // Native layer order is shared across timelines. Change only the slots
        // controlled by this tree. Preserve the order and placement of paper,
        // masks, light tables, sound and unsupported/foreign objects.
        std::map<Id, std::vector<Id>> wanted, snapshot;
        std::set<Id> managed;
        for (auto& n : current.nodes)
            if (n.source && managed.insert(n.source).second) {
                Id parent = n.parent ? bound.at(n.parent) : input.root;
                wanted[parent].push_back(n.source);
                if (input.parent.contains(n.source))
                    wanted.try_emplace(input.parent.at(n.source));
            }
        for (auto& [parent, _] : wanted)
            snapshot[parent] = children(parent);
        for (auto& [parent, items] : wanted) {
            std::vector<Id> result;
            auto it = items.begin();
            for (auto id : snapshot.at(parent)) {
                if (managed.contains(id)) {
                    if (it != items.end())
                        result.push_back(*it++);
                    continue;
                }
                const auto& n = input.nodes.at(id);
                if (n.light_table || n.type == 800 || n.type == 10016) {
                    result.insert(result.end(), it, items.end());
                    it = items.end();
                }
                result.push_back(id);
            }
            result.insert(result.end(), it, items.end());
            if (result != snapshot.at(parent)) {
                connect(parent, std::move(result));
                refresh_preview = true;
            }
        }
    }
    void paper_color() {
        if (input.paper == book.paper)
            return;
        retain(book.paper.has_value());
        const auto& paper = *book.paper;
        const auto& rgb = paper.color;
        file.ensure("Project",
                    {"DefaultPageUsePaper", "DefaultPagePaperRed", "DefaultPagePaperGreen", "DefaultPagePaperBlue"});
        retain(
            file.change(
                "UPDATE Project SET DefaultPageUsePaper=1,DefaultPagePaperRed=?,DefaultPagePaperGreen=?,DefaultPagePaperBlue=?",
                rgb[0], rgb[1], rgb[2]) == 1);
        file.ensure("Layer", {"DrawColorMainRed", "DrawColorMainGreen", "DrawColorMainBlue", "DrawColorEnable"});
        if (input.paper_id) {
            retain(file.change("UPDATE Layer SET DrawColorMainRed=?,DrawColorMainGreen=?,DrawColorMainBlue=?,"
                               "DrawColorEnable=1,LayerVisibility=?,LayerOpacity=? WHERE MainId=? AND LayerType=1584",
                               rgb[0], rgb[1], rgb[2], int(paper.visible), paper.opacity, input.paper_id) == 1);
        } else {
            // A transparent CLIP needs one native bottom paper and a
            // stationary paper track on every already published timeline.
            file.ensure("Layer", {"DrawToRenderOffscreenType", "SpecialRenderType", "DrawToRenderMipmapType",
                                  "MoveOffsetAndExpandType", "FixOffsetAndExpandType", "RenderBoundForLayerMoveType",
                                  "SetRenderThumbnailInfoType", "DrawRenderThumbnailType", "MonochromeFillInfo"});
            const auto id = file.allocate("Layer");
            const auto uuid = make_uuid();
            auto entries = children(input.root);
            const auto next = entries.empty() ? Id{} : entries.front();
            auto [it, inserted] = input.nodes.try_emplace(id);
            retain(inserted && id <= INT_MAX);
            auto& row = it->second;
            row.uuid = layer_uuid(uuid);
            row.next = next;
            row.name = paper.name;
            row.type = 1584;
            row.visible = paper.visible;
            row.opacity = paper.opacity;
            write_paper_layer(file, *tiles, int(id), next, uuid, paper);
            entries.insert(entries.begin(), id);
            connect(input.root, std::move(entries));
            input.paper_id = id;
            for (std::size_t p = 0; p < previous.pages.size(); ++p) {
                const auto timeline = previous.pages[p];
                Query q(file.db(), "SELECT BankId,FirstTrack FROM TimeLine WHERE MainId=?");
                q.bind(1, timeline);
                retain(q.step());
                ImportedTrack lane;
                lane.stationary = true;
                auto track = file.allocate("Track");
                write_art_track(file, book.timelines.at(p), 0, lane, track, q.integer("BankId"), timeline,
                                q.integer("FirstTrack"), uuid, 2003);
                retain(file.change("UPDATE TimeLine SET FirstTrack=? WHERE MainId=?", track, timeline) == 1);
            }
        }
        input.paper = paper;
        refresh_preview = true;
    }
    void prepare_timing() {
        if (book.timelines.empty())
            return;
        // A still may have no animation structures at all. Create only native
        // records and keep all of the original layer and resource identities.
        file.ensure("AnimationCutBank", {"FirstTimeLine", "CurrentIndex", "Enable"});
        file.ensure("TimeLine", {"SmallestStartFrame", "BiggestEndFrame"});
        file.ensure("Track", {"TrackActionMixer2", "TrackActionMixer2Size", "TrackOptionFlag"});
        Query bank(file.db(), "SELECT MainId FROM AnimationCutBank ORDER BY MainId LIMIT 1");
        if (bank.step())
            return;
        file.ensure("Project", {"ProjectCutBank"});
        Id id = 2;
        {
            Query project(file.db(), "SELECT ProjectCutBank FROM Project LIMIT 1");
            retain(project.step());
            if (auto prior = project.integer("ProjectCutBank"); prior > 0)
                id = prior;
        }
        if (!previous.pages.empty()) {
            Query old(file.db(), "SELECT BankId FROM TimeLine WHERE MainId=?");
            old.bind(1, previous.pages.front());
            retain(old.step() && old.integer("BankId") > 0);
            id = old.integer("BankId");
        }
        retain(id > 0 && id < INT_MAX);
        file.row("AnimationCutBank(MainId,FirstTimeLine,CurrentIndex,Enable)", id,
                 previous.pages.empty() ? Id(0) : previous.pages.front(), book.selected, 1);
        retain(file.change("UPDATE Project SET ProjectCutBank=?", id) == 1);
        file.change("UPDATE ElemScheme SET MaxIndex=? WHERE TableName='AnimationCutBank' AND MaxIndex<?", id, id);
    }
    void timing() {
        retain(previous.pages.size() <= book.timelines.size());
        if (book.timelines.empty())
            return;
        retain(book.selected < book.timelines.size());
        Query bank(file.db(), "SELECT MainId,CurrentIndex FROM AnimationCutBank ORDER BY MainId LIMIT 1");
        retain(bank.step());
        auto bank_id = bank.integer("MainId");
        if (bank.integer("CurrentIndex") != Id(book.selected)) {
            retain(file.change("UPDATE AnimationCutBank SET CurrentIndex=? WHERE MainId=?", book.selected, bank_id) ==
                   1);
            refresh_preview = true;
        }
        for (std::size_t i = 0; i < book.timelines.size(); ++i) {
            const auto& page = book.timelines[i];
            retain(!page.columns.empty() && page.columns.size() == folders.size());
            if (i >= previous.pages.size()) {
                add_page(page, bank_id);
                continue;
            }
            auto id = previous.pages[i];
            Query time(file.db(), "SELECT * FROM TimeLine WHERE MainId=?");
            time.bind(1, id);
            retain(time.step() && time.integer("BankId") == bank_id);
            const double start = page.first, end = start + double(page.columns.front().size()),
                         now = start + page.current;
            const bool changed =
                time.real("FrameRate") != page.fps || time.real("StartFrame") != start || time.real("EndFrame") != end;
            const bool cursor = time.real("CurrentFrame") != now;
            const auto first = time.integer("FirstTrack");
            if (changed || cursor || time.text("TimeLineName") != page.name ||
                time.integer("GuidelineFrameRate") != page.guide) {
                auto low = std::min(start, time.real("SmallestStartFrame", start));
                auto high = std::max(end, time.real("BiggestEndFrame", end));
                retain(file.change(
                           "UPDATE TimeLine SET TimeLineName=?,FrameRate=?,StartFrame=?,EndFrame=?,"
                           "CurrentFrame=?,GuidelineFrameRate=?,SmallestStartFrame=?,BiggestEndFrame=? WHERE MainId=?",
                           page.name, page.fps, start, end, now, page.guide, low, high, id) == 1);
                if (i == book.selected)
                    refresh_preview = true;
            }
            auto& tags = track_ids.emplace_back();
            std::set<Id> visited;
            Id tail{};
            for (auto t = first; t;) {
                tail = t;
                Query row(file.db(), "SELECT * FROM Track WHERE MainId=?");
                row.bind(1, t);
                retain(row.step() && row.integer("ItemId") == id && visited.insert(t).second);
                auto kind = row.integer("TrackKind");
                if (kind == 2000 || kind == 1000 || kind == 2001) {
                    auto uuid = row.data("LayerUuidWithTrack");
                    if (uuid.size() == 16) {
                        auto owner = uuids.find(uuid_key(layer_uuid(uuid)));
                        bool linked = owner != uuids.end() && owner->second && tags.emplace(owner->second, t).second;
                        if (kind == 2000)
                            retain(linked);
                    } else
                        retain(kind != 2000);
                }
                t = row.integer("TrackNextIndex");
            }
            for (std::size_t j = 0; j < folders.size(); ++j) {
                const auto& track = book.tracks[j];
                const auto& column = page.columns[j];
                auto found = tags.find(folders[j]);
                const auto* node = page.stage.track(ScoreBank::Derived, j);
                bool animated = pose_changed(i, folders[j], node);
                if (found == tags.end() &&
                    (animated || new_tracks.contains(folders[j]) ||
                     (!track.stationary && std::ranges::any_of(column, [](const auto& v) { return !v.empty(); })))) {
                    auto key = file.allocate("Track");
                    if (tail)
                        retain(file.change("UPDATE Track SET TrackNextIndex=? WHERE MainId=?", key, tail) == 1);
                    else
                        retain(file.change("UPDATE TimeLine SET FirstTrack=? WHERE MainId=?", key, id) == 1);
                    write_art_track(file, page, j, track, key, bank_id, id, 0, layer_key(folders[j]),
                                    track.stationary ? 1000 : 2000);
                    tail = key;
                    continue;
                }
                if (found == tags.end())
                    continue;
                if (track.stationary) {
                    if (animated) {
                        mixer(found->second, encode_mixer(page, j, track, true), encode_mixer(page, j, track, false),
                              track_value_map(page, j, track));
                        if (i == book.selected)
                            refresh_preview = true;
                    }
                    continue;
                }
                auto t = found->second;
                Query row(file.db(), "SELECT TrackActionMixer,TrackActionMixer2 FROM Track WHERE MainId=?");
                row.bind(1, t);
                retain(row.step());
                auto index = chunks.items.find(row.text("TrackActionMixer2"));
                if (index == chunks.items.end())
                    index = chunks.items.find(row.text("TrackActionMixer"));
                retain(index != chunks.items.end() && index->second.size <= 64u * 1024 * 1024);
                // Preserve the original curves and other mixer parameters
                // whenever only the playback cursor changed.
                if (changed || animated ||
                    cel_sequence(chunks.read(index->second), page.fps, page.first, int(column.size())) != column) {
                    mixer(t, encode_mixer(page, j, track, true), encode_mixer(page, j, track, false),
                          track_value_map(page, j, track));
                    if (i == book.selected)
                        refresh_preview = true;
                } else if (cursor)
                    retain(file.change("UPDATE Track SET TrackValueMap=? WHERE MainId=?",
                                       track_value_map(page, j, track), t) == 1);
            }
        }
    }
    std::optional<MediaWriter> extra_media;
    std::map<std::size_t, Id> extra_items;
    void add_medium(std::size_t index) {
        const auto& clip = book.media[index];
        retain(clip.timeline && *clip.timeline < updated.pages.size());
        if (!extra_media)
            extra_media.emplace(book);
        const auto& segment = extra_media->segments_.at(index);
        auto [item, fresh] = extra_items.try_emplace(segment.source);
        if (fresh)
            item->second = extra_media->add_source(file, index);
        file.ensure("Layer", {"BankItemUuid", "FirstLayerObject", "ResizableImageInfo", "ResizableOriginalMipmap",
                              "LinkLayerItemUUID", "LinkLayerTime", "LinkLayerTimeForTimeLine", "LinkLayerInfo",
                              "LinkLayerRenderSettings", "AudioLayer", "TimeLineLayerKeyFrameEnabled",
                              "DrawToRenderOffscreenType", "DrawToRenderMipmapType", "MoveOffsetAndExpandType",
                              "FixOffsetAndExpandType", "RenderBoundForLayerMoveType", "SetRenderThumbnailInfoType"});
        Id id = file.allocate("Layer");
        const auto& uuid = introduced.emplace_back(make_uuid());
        auto& layer = input.nodes[id];
        layer.uuid = layer_uuid(uuid);
        layer.audio = clip.info.audio;
        layer.movie = !layer.audio;
        auto object = layer.audio ? file.allocate("LayerObject") : 0;
        auto mip = layer.movie ? file.allocate("Mipmap") : 0;
        auto order = children(input.root);
        auto where = std::ranges::find_if(order, [&](auto entry) {
            const auto& existing = input.nodes.at(entry);
            return entry != input.paper_id && !existing.movie && !existing.audio;
        });
        auto film = std::ranges::find_if(book.tracks, [](const auto& t) { return !t.films.empty(); });
        retain(film != book.tracks.end());
        extra_media->layer(file, *tiles, index, int(id), 0, uuid, int(mip), film->films.front().drawing.base, object);
        order.insert(where, id);
        connect(input.root, std::move(order));
        auto timeline = updated.pages.at(*clip.timeline);
        Query page(file.db(), "SELECT BankId,FirstTrack FROM TimeLine WHERE MainId=?");
        page.bind(1, timeline);
        retain(page.step());
        const auto bank = page.integer("BankId");
        Id last{};
        std::set<Id> seen;
        for (auto n = page.integer("FirstTrack"); n;) {
            retain(seen.insert(n).second);
            Query row(file.db(), "SELECT TrackNextIndex FROM Track WHERE ItemId=? AND MainId=?");
            row.bind(1, timeline);
            row.bind(2, n);
            retain(row.step());
            last = n;
            n = row.integer("TrackNextIndex");
        }
        auto track = file.allocate("Track");
        if (last)
            retain(file.change("UPDATE Track SET TrackNextIndex=? WHERE MainId=?", track, last) == 1);
        else
            retain(file.change("UPDATE TimeLine SET FirstTrack=? WHERE MainId=?", track, timeline) == 1);
        extra_media->track(file, index, uuid, int(track), 0, bank, timeline);
        updated.media.push_back({id, track, item->second, segment.object});
    }
    void update_media(bool changed) {
        updated.sources = book.media;
        if (!changed && previous.media.size() == book.media.size()) {
            updated.media = previous.media;
            return;
        }
        retain(previous.sources.size() == previous.media.size());
        std::map<std::pair<std::uint64_t, bool>, std::size_t> saved;
        for (std::size_t i = 0; i < previous.sources.size(); ++i) {
            const auto& track = previous.sources[i];
            retain(saved.emplace(std::pair{track.id, track.info.audio}, i).second);
        }
        for (std::size_t i = 0; i < book.media.size(); ++i) {
            const auto& clip = book.media[i];
            auto key = saved.extract({clip.id, clip.info.audio});
            if (key.empty()) {
                add_medium(i);
                continue;
            }
            const auto& old = previous.sources[key.mapped()];
            const auto& slot = previous.media[key.mapped()];
            updated.media.push_back(slot);
            retain(old.id == clip.id && old.timeline == clip.timeline && clip.timeline &&
                   *clip.timeline < book.timelines.size() && old.info.audio == clip.info.audio &&
                   old.embedded == clip.embedded);
            const auto& page = book.timelines.at(*clip.timeline);
            auto visual = !clip.info.audio && pose_changed(*clip.timeline, slot.layer, page.stage.video(clip.id));
            if (old == clip && !visual)
                continue;
            auto& layer = input.nodes.at(slot.layer);
            const bool audio = clip.info.audio;
            Query track(file.db(), "SELECT * FROM Track WHERE MainId=?");
            track.bind(1, slot.track);
            retain(track.step() && track.integer("ItemId") == previous.pages.at(*clip.timeline) &&
                   track.integer("TrackKind") == (audio ? 4001 : 4000));
            auto uuid = track.data("LayerUuidWithTrack");
            retain(uuid.size() == 16 && uuid_key(layer_uuid(uuid)) == uuid_key(layer.uuid));
            if (clip.locked != old.locked) {
                file.ensure("Layer", {"LayerLock"});
                retain(file.change(
                           "UPDATE Layer SET LayerLock=(CASE WHEN LayerLock IS NULL THEN 0 ELSE LayerLock END & ~1) "
                           "| ? WHERE MainId=?",
                           int(clip.locked), slot.layer) == 1);
            }
            if (clip.file != old.file) {
                if (clip.embedded) {
                    retain(clip.resource && old.resource && read_file(clip.file) == read_file(old.file));
                } else {
                    // A bank item can feed several different tracks. Never
                    // silently relink the other tracks along with this one.
                    retain(std::ranges::count(previous.media, slot.item, &ClipLayout::Media::item) == 1);
                    retain(file.change("UPDATE CanvasItem SET ItemExternalFilePath=?,ItemFileExtension=? "
                                       "WHERE MainId=? AND ItemDataHoldMethod='ExternalFilePath'",
                                       external_path(clip.file), ascii_lower(utf8(clip.file.extension())).substr(1),
                                       slot.item) == 1);
                }
            }
            const bool retime = clip.start != old.start || clip.trim != old.trim ||
                                clip.trim_fraction != old.trim_fraction || clip.duration != old.duration ||
                                clip.info.seconds != old.info.seconds || clip.gain != old.gain;
            if (retime || visual) {
                retain(std::ranges::count(previous.media, slot.track, &ClipLayout::Media::track) == 1);
                auto entry = chunks.items.find(track.text("TrackActionMixer2"));
                if (entry == chunks.items.end())
                    entry = chunks.items.find(track.text("TrackActionMixer"));
                retain(entry != chunks.items.end() && media_spans(chunks.read(entry->second)).size() == 1);
                mixer(slot.track, encode_media_mixer(page, clip, slot.object, true),
                      encode_media_mixer(page, clip, slot.object, false), media_value_map(clip, page));
                if (!audio) {
                    auto tick = clip.position(page.current, page.fps).value_or(0.);
                    retain(file.change("UPDATE Layer SET LinkLayerTime=?,LinkLayerTimeForTimeLine=? WHERE MainId=?",
                                       tick, tick, slot.layer) == 1);
                }
            }
            if (old.name != clip.name) {
                retain(file.change("UPDATE Layer SET LayerName=? WHERE MainId=?", clip.name, slot.layer) == 1);
                if (audio && !slot.object.empty())
                    retain(file.change("UPDATE LayerObject SET ObjectName=? WHERE LayerId=? AND ObjectUuid=?",
                                       clip.name, slot.layer, slot.object) == 1);
            }
            if (clip.visible != old.visible || clip.muted != old.muted) {
                if (audio && !slot.object.empty())
                    retain(file.change("UPDATE LayerObject SET ObjectVisibility=? WHERE LayerId=? AND ObjectUuid=?",
                                       int(!clip.muted), slot.layer, slot.object) == 1);
                bool visible = clip.visible;
                if (audio && slot.object.empty())
                    visible &= !clip.muted;
                retain(file.change("UPDATE Layer SET LayerVisibility=(LayerVisibility & ~1) | ? WHERE MainId=?",
                                   int(visible), slot.layer) == 1);
            }
            if (audio)
                continue;
            if (clip.opacity != old.opacity) {
                unsigned inherited = 256;
                if (auto parent = input.parent.find(slot.layer); parent != input.parent.end())
                    inherited = input.appearance(parent->second).opacity;
                retain(inherited > 0);
                auto value = std::clamp(std::lround(clip.opacity * 65536 / inherited), 0L, 256L);
                retain(file.change("UPDATE Layer SET LayerOpacity=? WHERE MainId=?", value, slot.layer) == 1);
            }
            if (old.placement(input.w, input.h) != clip.placement(input.w, input.h)) {
                const auto placement = Homography::translate(-double(layer.offset_x), -double(layer.offset_y)) *
                                       clip.placement(input.w, input.h);
                auto pose = image_placement(placement, clip.info.width, clip.info.height);
                if (layer.placement.size() > pose.size())
                    pose.insert(pose.end(), layer.placement.begin() + std::ptrdiff_t(pose.size()),
                                layer.placement.end());
                retain(file.change("UPDATE Layer SET ResizableImageInfo=? WHERE MainId=?", pose, slot.layer) == 1);
            }
        }
        for (const auto& [_, i] : saved)
            remove_medium(i);
    }
    void preview() {
        if (!refresh_preview)
            return;
        if (book.paper)
            tiles->background(*book.paper);
        tiles->preview_art(book);
        tiles->preview();
    }

public:
    NativeWriter(std::span<const std::uint8_t> original, const ImportedAnimation& source, NativePreferenceEncoding enc,
                 const ClipLayout& before, ClipLayout& after)
        : book(source), code(enc), previous(before), updated(after), chunks(original), file(original, chunks),
          input(chunks, file.db()) {
        input.load();
        retain(input.canvas_id == 1);
        if (book.work_time_ms != input.work_time_ms) {
            file.ensure("Canvas", {"CanvasWorkTime"});
            retain(file.change("UPDATE Canvas SET CanvasWorkTime=? WHERE MainId=?", book.work_time_ms,
                               input.canvas_id) == 1);
        }
        for (const auto& [id, layer] : input.nodes)
            if (!layer.uuid.empty()) {
                auto [it, ok] = uuids.emplace(uuid_key(layer.uuid), id);
                if (!ok)
                    it->second = 0;
            }
        updated.light_pins = before.light_pins;
        std::erase_if(updated.light_pins, [](const auto& pair) { return pair.first.expired(); });
        updated.pages = before.pages;
        updated.pen = before.pen;
        previous_frames = read_frames(input);
        const BaseInfo* page = book.still ? &book.still->base : nullptr;
        for (const auto& track : book.tracks)
            if (!page && !track.films.empty())
                page = &track.films.front().drawing.base;
        if (page && (page->width() != int(input.w) || page->height() != int(input.h))) {
            retain(page->width() > 0 && page->height() > 0 && page->dpi == input.dpi);
            input.w = unsigned(page->width());
            input.h = unsigned(page->height());
            retain(std::uint64_t(input.w) * input.h <= max_canvas_pixels);
            retain(file.change("UPDATE Canvas SET CanvasUnit=0, CanvasWidth=?, CanvasHeight=? WHERE MainId=1", input.w,
                               input.h) == 1);
            refresh_preview = resized = true;
        }
        tiles.emplace(file, int(input.w), int(input.h));
    }
    Bytes publish(bool media_changed) {
        prepare_timing();
        artwork();
        paper_color();
        timing();
        if (book.frames_on_paper != previous_frames || (resized && book.frames_on_paper))
            write_frames(file, book.frames_on_paper, input.w, input.h);
        bool media_pose = false;
        for (auto& c : book.media)
            if (!c.info.audio && c.timeline && *c.timeline < book.timelines.size()) {
                auto page = *c.timeline;
                auto now = book.timelines[page].stage.video(c.id);
                auto prior = page < previous.stages.size() ? previous.stages[page].video(c.id) : nullptr;
                if ((prior && now && (prior->motion != now->motion || prior->enabled != now->enabled)) ||
                    (!prior && now && !now->motion.identity()) || (prior && !now && !prior->motion.identity())) {
                    media_pose = true;
                    break;
                }
            }
        update_media(media_changed || media_pose);
        composition();
        // Group identities created by the current edit are now bound to
        // their actual CLIP layer ids. There is no timing track for spares.
        for (const auto& [key, id] : updated.unassigned) {
            Id parent = input.root;
            if (key && book.still) {
                if (auto found = updated.folders.find({input.root, key}); found != updated.folders.end())
                    parent = found->second.id;
            } else if (key && book.selected < updated.stages.size()) {
                auto* n = updated.stages[book.selected].find(key);
                if (n && n->group() && n->source)
                    parent = n->source;
            }
            const auto prior = input.parent.at(id);
            if (parent != prior) {
                auto old = children(prior);
                retain(std::erase(old, id) == 1);
                connect(prior, std::move(old));
                append(parent, id);
            }
        }
        extend_composition();
        refresh_preview |= write_track_looks(file, updated, &chunks);
        write_layer_graphs(file, updated, &chunks);
        preview();
        new_brushes.finish();
        if (book.light_table && (book.light_changed || first_cel || resized))
            write_light_table(file, *tiles, book, lights, input.w, input.h, &updated);
        return file.finish();
    }
};
}  // namespace
}  // namespace clip_detail
Bytes update_clip(std::span<const std::uint8_t> original, const ImportedAnimation& book, NativePreferenceEncoding enc,
                  const ClipLayout& before, ClipLayout& after, bool media_changed) {
    try {
        return clip_detail::NativeWriter(original, book, enc, before, after).publish(media_changed);
    } catch (const clip_detail::Unsupported&) {
        throw CopyRequired();
    }
}
}  // namespace retas::studio::media
