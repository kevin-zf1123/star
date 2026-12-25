#include "clip_frames.hpp"
#include "../../document/layer_groups.hpp"
#include "clip_layout.hpp"
#include "clip_light.hpp"
#include "clip_look.hpp"
#include "clip_effects.hpp"
#include "clip_output.hpp"
#include "media/clip_media_write.hpp"
#include "clip_tiles.hpp"
#include "clip_vector_write.hpp"
#include "retas/native_preference_host.hpp"
#include <set>
#include <numbers>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio::media {
namespace clip_detail {
std::string plane_name(std::string owner, const retas::Layer& layer, std::size_t j, NativePreferenceEncoding code) {
    if (layer.planes.size() <= 1)
        return owner;
    auto part = layer_name(layer.planes.at(j).common.name, code);
    return owner + " / " + (part.empty() ? std::to_string(j + 1) : part);
}
void isolate_plane(retas::Layer& one, const retas::Layer& l, std::size_t j, std::string_view name,
                   NativePreferenceEncoding code) {
    const auto& plane = l.planes.at(j);
    one.current_plane = 0;
    one.common.runtime_identity = plane.common.runtime_identity;
    try {
        one.common.name = encode_native_preference_text(name, code);
    } catch (const std::invalid_argument&) {
        // Factory CP936 names can be outside the current native code page.
        one.common.name = plane.common.name;
    }
    one.common.opacity = (std::clamp(l.common.opacity, 0, 100) * std::clamp(plane.common.opacity, 0, 100) + 50) / 100;
    one.common.flags[0] = l.common.flags[0] || plane.common.flags[0];
    one.common.flags[1] = l.common.flags[1] && plane.common.flags[1];
    one.planes.resize(1);
    auto& child = one.planes.front();
    child = plane;
    child.common.flags[1] = 1;
    child.common.opacity = 100;
}
std::string layer_name(const Bytes& name, NativePreferenceEncoding code) {
    // Factory layers may carry a CP932 resource name in a UTF-8 cut.
    for (auto encoding : {code, NativePreferenceEncoding{932}, NativePreferenceEncoding{936}}) {
        try {
            return decode_native_preference_text(name, encoding);
        } catch (const std::invalid_argument&) {
        } catch (const std::runtime_error&) {
        }
    }
    return {};
}
void write_stage_layer(ClipStore& file, Id id, const StageNode& node, double frame, bool disable) {
    if (node.kind != StageKind::Camera) {
        const bool enabled = node.enabled && (node.movie_pixels() || !node.motion.identity());
        if (!enabled && !disable && node.enabled)
            return;
        file.ensure("Layer", {"TimeLineLayerKeyFrameEnabled", "TimeLineRenderFixAspectRatio"});
        if (file.change("UPDATE Layer SET TimeLineLayerKeyFrameEnabled=?,TimeLineRenderFixAspectRatio=? WHERE MainId=?",
                        int(enabled), int(node.motion.uniform), id) != 1)
            throw std::invalid_argument("clip.saveCopy");
        return;
    }
    using enum StageAxis;
    file.ensure("Layer", {"TimeLineLayerKeyFrameEnabled", "TimeLineRenderFixAspectRatio", "Camera2DResizableImageInfo",
                          "Camera2DOriginalFrameCenterX", "Camera2DOriginalFrameCenterY", "Camera2DApplyTransform"});
    auto m = node.transform(frame);
    int w = node.width, h = node.height;
    const auto& c = node.motion;
    auto scale = std::clamp(c[Scale].at(frame) / 100., .0001, 1000.);
    Writer info;
    for (int v : {120, 16, 4, 0, 0, 0, 2, 2, w, h})
        info.u32(unsigned(v));
    for (double v : {scale, scale, c[Angle].at(frame) * std::numbers::pi / 180., c[PositionX].at(frame),
                     c[PositionY].at(frame), c[PivotX].at(frame), c[PivotY].at(frame)})
        info.f64(v);
    for (int v : {3, 1, 0, 1, 0, 0})
        info.u32(v);
    for (auto pt :
         std::array<ContinuousViewPoint, 4>{{{0, 0}, {double(w), 0}, {0, double(h)}, {double(w), double(h)}}}) {
        auto p = m.map(pt);
        info.f64(p.x);
        info.f64(p.y);
    }
    if (file.change("UPDATE Layer SET LayerType=512,LayerFolder=1,TimeLineLayerKeyFrameEnabled=?,"
                    "TimeLineRenderFixAspectRatio=1,Camera2DResizableImageInfo=?,Camera2DOriginalFrameCenterX=?,"
                    "Camera2DOriginalFrameCenterY=?,Camera2DApplyTransform=CASE WHEN Camera2DApplyTransform IS NULL "
                    "THEN 0 ELSE Camera2DApplyTransform END WHERE MainId=?",
                    int(node.enabled), info.data, c[PositionX].base, c[PositionY].base, id) != 1)
        throw std::invalid_argument("clip.saveCopy");
}
void write_paper_layer(ClipStore& store, ClipTiles& tiles, int owner, Id next, const Bytes& uuid,
                       const ClipPaper& paper) {
    Writer setting;
    setting.u32(62);
    setting.u32(1);
    write_name(setting, "MonochromeSetting");
    for (int value : {0, 0, 0, 1})
        setting.u32(value);
    store.row("Layer(MainId,CanvasId,LayerName,LayerType,LayerOpacity,LayerVisibility,LayerNextIndex,"
              "LayerUuid,LayerRenderMipmap,LayerRenderThumbnail,DrawColorMainRed,DrawColorMainGreen,"
              "DrawColorMainBlue,DrawColorEnable,DrawToRenderOffscreenType,SpecialRenderType,"
              "DrawToRenderMipmapType,MoveOffsetAndExpandType,FixOffsetAndExpandType,"
              "RenderBoundForLayerMoveType,SetRenderThumbnailInfoType,DrawRenderThumbnailType,"
              "MonochromeFillInfo)",
              owner, 1, paper.name, 1584, paper.opacity, int(paper.visible), next, layer_uuid(uuid), owner, owner,
              paper.color[0], paper.color[1], paper.color[2], 1, 61, 20, 31, 31, 31, 31, 31, 31, setting.data);
    tiles.paper(owner, paper);
}
void write_art_track(ClipStore& store, const ImportedTimeline& page, std::size_t column, const ImportedTrack& track,
                     Id id, Id bank, Id timeline, Id next, const Bytes& uuid, int kind, const StageNode* node) {
    StageNode unchanged;
    if (kind == 2003)
        node = &unchanged;
    auto a = encode_mixer(page, column, track, true, node);
    auto b = encode_mixer(page, column, track, false, node);
    store.row("Track(MainId,BankId,ItemId,TrackNextIndex,TrackActionMixerSize,TrackActionMixer,"
              "TrackActionMixer2Size,TrackActionMixer2,TrackValueMap,TrackOpen,TrackContentOpen,TrackUuid,"
              "LayerUuidWithTrack,TrackKind,TrackOptionFlag)",
              id, bank, timeline, next, a.uncompressed, store.external(a.bytes), b.uncompressed,
              store.external(b.bytes), track_value_map(page, column, track, node), 0, 0, make_uuid(), uuid, kind,
              track.stationary ? 256 : 768);
}
namespace {
struct Node {
    int id{}, first{}, last{}, next{};
    Bytes uuid{make_uuid()};
    std::string name;
    bool visible{true}, animation{}, exposed{true};
    int opacity{256};
    const DocumentData* film{};
    std::size_t layer{};
    std::optional<std::size_t> plane;
    std::optional<std::size_t> media;
    const StageNode* node{};
    std::optional<LayerGroup> folder_settings;
    std::shared_ptr<const ClipLayout::Fill> fill;
    std::shared_ptr<const ClipLayout::NativeEffects> native;
    bool vector{};
    int blend{};
};
void require(bool value) {
    if (!value)
        throw std::invalid_argument("clip.invalidDocument");
}
const BaseInfo& canvas(const ImportedAnimation& book) {
    if (book.still)
        return book.still->base;
    for (const auto& track : book.tracks)
        if (!track.films.empty())
            return track.films.front().drawing.base;
    if (!book.loose.empty())
        return book.loose.front().film.drawing.base;
    if (book.empty_canvas)
        return *book.empty_canvas;
    throw std::invalid_argument("clip.invalidDocument");
}
bool uses_placements(const ImportedAnimation& book) {
    auto contains = [](const DocumentData& d) {
        return std::ranges::any_of(d.layers, [](const auto& l) { return bool(l.appearance.material); });
    };
    if (std::ranges::any_of(book.timelines, [](const auto& p) { return p.stage.animated(); }))
        return true;
    if (!book.media.empty() || (book.still && contains(*book.still)))
        return true;
    for (const auto& track : book.tracks)
        for (const auto& film : track.films)
            if (contains(film.drawing))
                return true;
    return false;
}
class Publisher {
    const ImportedAnimation& book_;
    ClipLayout* written_{};
    const ClipLayout* original_{};
    const NativePreferenceEncoding code_;
    const BaseInfo& page_;
    ClipStore store_;
    ClipBrushes brushes_{store_};
    ClipTiles tiles_;
    MediaWriter media_;
    int active_{}, fallback_{}, paper_{};
    bool vectors_{}, composed_preview_{};
    std::vector<Node> nodes_;
    std::vector<int> tracks_;
    LightTargets lights_;
    std::map<StageId, int> groups_;
    std::vector<std::vector<int>> media_tracks_;
    int next_track_{1};

    Node& at(int id) { return nodes_.at(std::size_t(id - 2)); }
    int add(int parent, std::string name) {
        int id = static_cast<int>(nodes_.size()) + 2;
        if (parent) {
            auto& p = at(parent);
            if (!p.first)
                p.first = id;
            else
                at(p.last).next = id;
            p.last = id;
        }
        auto& n = nodes_.emplace_back();
        n.id = id;
        n.name = std::move(name);
        return id;
    }
    void art(int parent, const DocumentData& data, bool selected, bool exposed, int track) {
        require(data.base.width() == page_.width() && data.base.height() == page_.height() && !data.layers.empty());
        const folders::Tree tree(data);
        auto visit = [&](auto&& self, std::uint64_t group, int container) -> void {
            for (auto item : tree.at(group).children) {
                if (item.folder) {
                    const auto& value = tree.at(item.folder).value;
                    const int folder = add(container, value.name);
                    auto& row = at(folder);
                    row.folder_settings = value;
                    row.visible = value.visible;
                    row.opacity = (int(value.opacity) * 256 + 50) / 100;
                    row.blend = value.blend == LayerAppearance::pass_through ? 0 : int(value.blend);
                    if (written_)
                        written_->folders[{parent, value.id}] = {folder, value};
                    composed_preview_ = true;
                    self(self, item.folder, folder);
                    continue;
                }
                const auto i = item.layer;
                const auto& l = data.layers[i];
                auto title = layer_name(l.common.name, code_);
                if (title.empty())
                    title = "Layer " + std::to_string(i + 1);
                const bool planes = drawing_planes(l);
                std::shared_ptr<const Bytes> geometry;
                if (written_ && planes && l.planes.size() > 1 && !l.specific.empty())
                    geometry = std::make_shared<const Bytes>(l.specific);
                for (std::size_t j = 0; j < (planes ? l.planes.size() : 1u); ++j) {
                    const auto* plane = planes ? &l.planes[j] : nullptr;
                    auto id = add(container, plane ? plane_name(title, l, j, code_) : title);
                    auto& n = at(id);
                    n.layer = i;
                    n.film = &data;
                    n.visible = l.common.flags[1] && (!plane || plane->common.flags[1]);
                    n.opacity = (std::clamp(l.common.opacity, 0, 100) * 256 + 50) / 100;
                    n.blend = l.appearance.blend <= 26 || l.appearance.blend == 36 ? l.appearance.blend : 0;
                    if (plane) {
                        n.plane = j;
                        n.opacity = (n.opacity * std::clamp(plane->common.opacity, 0, 100) + 50) / 100;
                        n.vector = line_plane(l, j);
                        vectors_ |= n.vector;
                    }
                    // Retain the procedural CSP gradient on independent exports.
                    // It remains valid across mask, label and group edits. Once
                    // the pixels themselves change the painted surface wins.
                    if (!plane && original_) {
                        auto at = original_->art.find(l.common.runtime_identity);
                        if (at != original_->art.end() && at->second.fill && same_contents(l, at->second.saved))
                            n.fill = at->second.fill;
                        if (at != original_->art.end())
                            n.native = at->second.native;
                    }
                    n.exposed = exposed && n.visible && l.appearance.visible();
                    composed_preview_ |= l.appearance.blend || l.appearance.clipped || bool(l.appearance.mask);
                    if (written_) {
                        ClipAddress position{id, parent, track};
                        if (!planes || l.planes.size() == 1)
                            written_->remember(l, position, n.fill, n.native);
                        else {
                            auto& entry = written_->art[plane->common.runtime_identity];
                            entry.address = position;
                            entry.saved = l;
                            isolate_plane(entry.saved, l, j, n.name, code_);
                            entry.geometry = geometry;
                            Bytes{}.swap(entry.saved.specific);
                        }
                    }
                    if (!fallback_ || n.exposed)
                        fallback_ = id;
                    if (selected && static_cast<int>(i) == data.current_layer &&
                        (!plane || static_cast<int>(j) == l.current_plane))
                        active_ = id;
                }
            }
        };
        visit(visit, 0, parent);
    }
    void arrange(int root) {
        const auto& page = book_.timelines.at(book_.selected);
        const auto& stage = page.stage;
        stage.validate();
        std::map<StageId, int> bound;
        std::map<int, std::vector<int>> hierarchy;
        std::set<int> claimed;
        std::map<std::uint64_t, int> videos;
        for (auto& n : nodes_)
            if (n.media)
                videos.try_emplace(book_.media.at(*n.media).id, n.id);
        for (auto& node : stage.nodes) {
            int id = 0;
            if (node.group()) {
                id = add(0, node.title);
                groups_[node.id] = id;
            } else if (node.kind == StageKind::Artwork && node.row < tracks_.size())
                id = tracks_[node.row];
            else if (node.kind == StageKind::Video && videos.contains(node.media))
                id = videos.at(node.media);
            if (!id || !claimed.insert(id).second)
                continue;
            bound[node.id] = id;
            if (node.kind != StageKind::Video)
                at(id).node = &node;
        }
        auto& root_list = hierarchy[root];
        if (paper_)
            root_list.push_back(paper_);
        for (auto& rows : media_tracks_)
            for (auto id : rows)
                if (!claimed.contains(id))
                    root_list.push_back(id);
        for (auto& n : stage.nodes)
            if (auto it = bound.find(n.id); it != bound.end()) {
                auto parent = n.parent ? bound.at(n.parent) : root;
                hierarchy[parent].push_back(it->second);
            }
        for (auto id : tracks_)
            if (!claimed.contains(id))
                root_list.push_back(id);
        for (auto& [parent, rows] : hierarchy) {
            at(parent).first = rows.empty() ? 0 : rows.front();
            at(parent).last = rows.empty() ? 0 : rows.back();
            for (std::size_t i = 0; i < rows.size(); ++i)
                at(rows[i]).next = i + 1 < rows.size() ? rows[i + 1] : 0;
        }
        if (written_)
            for (auto& timeline : book_.timelines) {
                auto copy = timeline.stage;
                for (auto& n : copy.nodes) {
                    if (n.group() && groups_.contains(n.id))
                        n.source = groups_.at(n.id);
                    if (n.kind == StageKind::Artwork && n.row < tracks_.size())
                        n.source = tracks_[n.row];
                    if (n.kind == StageKind::Video && videos.contains(n.media))
                        n.source = videos.at(n.media);
                }
                written_->stages.push_back(std::move(copy));
            }
    }
    void layout() {
        const int root = add(0, {});
        if (book_.paper) {
            require(book_.paper->opacity <= 256);
            paper_ = add(root, book_.paper->name);
        }
        media_tracks_.resize(book_.timelines.size());
        if (written_) {
            written_->media.resize(book_.media.size());
            written_->sources = book_.media;
        }
        for (std::size_t i = 0; i < book_.media.size(); ++i) {
            const auto& clip = book_.media[i];
            const int id = add(root, clip.name);
            at(id).media = i;
            media_tracks_.at(*clip.timeline).push_back(id);
        }
        if (book_.still) {
            require(book_.timelines.empty());
            art(root, *book_.still, true, true, root);
        } else {
            require(!book_.tracks.empty() && book_.selected < book_.timelines.size());
            for (const auto& page : book_.timelines) {
                require(page.columns.size() == book_.tracks.size() && page.fps > 0 && page.fps <= UINT16_MAX &&
                        page.current >= 0 && std::size_t(page.current) < page.columns.front().size() &&
                        page.columns.front().size() <= score_max_frames);
                for (const auto& column : page.columns)
                    require(column.size() == page.columns.front().size());
            }
            const auto& selected = book_.timelines[book_.selected];
            for (std::size_t i = 0; i < book_.tracks.size(); ++i) {
                const auto& track = book_.tracks[i];
                int owner = add(root, track.name);
                tracks_.push_back(owner);
                at(owner).visible = track.visible;
                at(owner).animation = !track.stationary;
                const auto& label = selected.columns.at(i).at(selected.current);
                std::set<std::string> used;
                for (const auto& film : track.films) {
                    require(!film.name.empty() && used.insert(film.name).second);
                    int folder = track.stationary ? owner : add(owner, film.name);
                    const bool exposed = track.visible && (track.stationary || film.name == label);
                    art(folder, film.drawing, film.current, exposed, owner);
                    if (!film.light_key.empty())
                        lights_.try_emplace(film.light_key, folder);
                }
            }
        }
        if (!book_.timelines.empty())
            arrange(root);
        std::map<StageId, int> spare;
        for (const auto& loose : book_.loose) {
            auto& owner = spare[loose.parent];
            if (!owner) {
                int parent = root;
                if (auto group = groups_.find(loose.parent); group != groups_.end())
                    parent = group->second;
                else if (book_.still && loose.parent)
                    for (auto& n : nodes_)
                        if (n.folder_settings && n.folder_settings->id == loose.parent)
                            parent = n.id;
                owner = add(parent, "其他");
                at(owner).visible = false;
                at(owner).animation = true;
                if (written_)
                    written_->unassigned[loose.parent] = owner;
            }
            const auto& film = loose.film;
            const int cell = add(owner, film.name);
            art(cell, film.drawing, false, false, owner);
            if (!film.light_key.empty())
                lights_.try_emplace(film.light_key, cell);
        }
        if (!active_)
            active_ = fallback_;
        if (!active_ && !tracks_.empty())
            active_ = tracks_.at(book_.timelines.at(book_.selected).track);
        require(active_ != 0);
    }
    void document() {
        const int w = page_.width(), h = page_.height();
        // The pixel grid always uses w/h. Encode physical dimensions in the
        // millimetre or inch units used by CSP's Canvas and Project records.
        auto unit = page_.lengths[0].unit;
        double width = page_.lengths[0].value, height = page_.lengths[1].value;
        if (unit != page_.lengths[1].unit)
            unit = 0;
        if (unit == 1) {
            unit = 2;
            width *= 10;
            height *= 10;
        } else if (unit == 5) {
            unit = 3;
            width /= 72;
            height /= 72;
        } else if (unit != 2 && unit != 3) {
            unit = 0;
            width = w;
            height = h;
        }
        const auto expression = int(book_.expression);
        const bool animated = !book_.timelines.empty();
        const auto& profile = book_.color.working;
        store_.row(
            "Project(ProjectInternalVersion,ProjectName,ProjectCanvas,ProjectItemBank,ProjectCutBank,"
            "ProjectLayerCompManager,ProjectRootCanvasNode,DefaultPageUnit,DefaultPageWidth,DefaultPageHeight,"
            "DefaultPageResolution,DefaultPageChannelBytes,DefaultPageChannelOrder,DefaultPageColorType,"
            "DefaultPageBlackChecked,DefaultPageWhiteChecked,DefaultPageToneLine,DefaultPageUsePaper,"
            "DefaultPagePaperRed,DefaultPagePaperGreen,DefaultPagePaperBlue,DefaultPageSettingType,DefaultSrcPageColorProfile)",
            "1.1.0", "7", 1, 1, 2, 3, 0, unit, width, height, page_.dpi, 1, 33, expression, 1, 1, 60.,
            int(bool(paper_)), paper_ ? book_.paper->color[0] : 0, paper_ ? book_.paper->color[1] : 0,
            paper_ ? book_.paper->color[2] : 0, animated ? "Animation" : "Illust", profile);
        media_.bank(store_);
        store_.row("Canvas(MainId,CanvasUnit,CanvasWidth,CanvasHeight,CanvasResolution,CanvasChannelBytes,"
                   "CanvasDefaultChannelOrder,CanvasRootFolder,CanvasCurrentLayer,CanvasDefaultColorTypeIndex,"
                   "CanvasDefaultColorBlackChecked,CanvasDefaultColorWhiteChecked,CanvasDefaultToneLine,"
                   "CanvasSimulateRenderingIntent,CanvasSimulateUseLibraryType,CanvasSimulateSrcProfile,"
                   "GridDitch,GridDitchUnit,GridDivide,GridOriginType,TimeLineFrameDisplay,TimeLineEditMode,"
                   "TimeLineResizeQuality,BrushStyleManager,CanvasWorkTime)",
                   1, unit, width, height, page_.dpi, 1, 33, 2, active_, expression, 1, 1, 60., 1, 2, profile, 100., 0,
                   4, 2, 1, 1, 5, static_cast<int>(vectors_), book_.work_time_ms);
        if (vectors_) {
            brush_records(store_);
            if (written_)
                written_->pen = 1;
        }
        write_frames(store_, book_.frames_on_paper, w, h);
        store_.row("AnimationCutBank(MainId,FirstTimeLine,FirstScenario,CurrentIndex,Enable,FlagScenarioV155)", 2,
                   static_cast<int>(animated), 0, book_.selected, static_cast<int>(animated), 0);
    }
    void image(const Node& n) {
        if (n.id == paper_) {
            const auto& paper = *book_.paper;
            write_paper_layer(store_, tiles_, n.id, n.next, n.uuid, paper);
            return;
        }
        if (n.media) {
            media_.layer(store_, tiles_, *n.media, n.id, n.next, n.uuid, int(nodes_.size()) + n.id, page_);
            return;
        }
        const bool folder = !n.film;
        const auto* group = n.folder_settings ? &*n.folder_settings : nullptr;
        const auto* layer = n.film ? &n.film->layers.at(n.layer) : nullptr;
        const auto locked = layer ? (int(bool(layer->common.flags[0])) | int(layer->appearance.lock_alpha) << 1)
                                  : int(group && group->locked);
        int vector_index = 0;
        std::uint64_t color = 0;
        if (n.vector) {
            const auto& l = n.film->layers.at(n.layer);
            BoundInks inks;
            if (const auto& source = l.planes.at(*n.plane).ink)
                for (const auto& stroke : source->strokes)
                    if (stroke->style && stroke->path &&
                        stroke->path->geometry.spans.size() + 1 == stroke->path->keys.size())
                        inks.emplace(stroke->path->geometry.line, brushes_.bind(*stroke));
            const auto data = vector_records(l, *n.plane, page_.dpi, 1, 0, 0, {}, inks);
            color = l.planes.at(*n.plane).common.color;
            if (!data.empty()) {
                vector_index = n.id;
                store_.row("VectorObjectList(MainId,CanvasId,LayerId,VectorData)", n.id, 1, n.id,
                           store_.external(data));
            }
        }
        auto channel = [&](unsigned shift) { return unsigned((color >> shift) & 0xffff) * 0x10001u; };
        const auto* material = !folder && !n.plane ? n.film->layers.at(n.layer).image_material() : nullptr;
        if (material) {
            const auto& source = *material->source;
            const int mipmap = int(nodes_.size()) + n.id;
            store_.row(
                "Layer(MainId,CanvasId,LayerName,LayerType,LayerOpacity,LayerComposite,LayerVisibility,LayerSelect,"
                "LayerNextIndex,LayerUuid,LayerRenderMipmap,LayerRenderThumbnail,DrawToRenderOffscreenType,"
                "DrawToRenderMipmapType,MoveOffsetAndExpandType,FixOffsetAndExpandType,RenderBoundForLayerMoveType,"
                "SetRenderThumbnailInfoType,LayerColorTypeBlackChecked,LayerColorTypeWhiteChecked,ResizableImageInfo,"
                "ResizableOriginalMipmap)",
                n.id, 1, n.name, 0, n.opacity, n.blend, int(n.visible), int(active_ == n.id), n.next,
                layer_uuid(n.uuid), n.id, n.id, 20, 20, 10, 10, 10, 10, 1, 1,
                image_placement({material->from_unit}, source.width, source.height), mipmap);
            const TileSource texture = std::cref(source);
            tiles_.mipmap(mipmap, n.id, source.width, source.height, &texture, 0);
        } else
            store_.row(
                "Layer(MainId,CanvasId,LayerName,LayerType,LayerLock,LayerClip,LayerMasking,LayerOffsetX,"
                "LayerOffsetY,LayerRenderOffscrOffsetX,LayerRenderOffscrOffsetY,LayerOpacity,LayerComposite,"
                "LayerFolder,LayerVisibility,LayerSelect,LayerNextIndex,LayerFirstChildIndex,LayerUuid,"
                "LayerRenderMipmap,LayerRenderThumbnail,LayerLayerMaskMipmap,LayerLayerMaskThumbnail,"
                "LayerColorTypeIndex,LayerColorTypeBlackChecked,LayerColorTypeWhiteChecked,AnimationFolder,"
                "DrawToRenderOffscreenType,VectorNormalStrokeIndex,VectorNormalFillIndex,VectorNormalBalloonIndex,"
                "VectorNormalType,MixSubColorForEveryPlot,DrawColorEnable,DrawColorMainRed,DrawColorMainGreen,"
                "DrawColorMainBlue)",
                n.id, 1, n.name, n.id == 2 ? 256 : (folder || n.vector ? 0 : 1), locked,
                int(layer ? layer->appearance.clipped : group && group->clipped), folder ? 32 : 0, 0, 0, 0, 0,
                n.opacity, n.blend, group && group->collapsed ? 17 : static_cast<int>(folder),
                static_cast<int>(n.visible), static_cast<int>(active_ == n.id), n.next, n.first, layer_uuid(n.uuid),
                n.id, n.id, 0, 0, folder ? 0 : int(book_.expression), 1, 1, static_cast<int>(n.animation),
                n.vector ? 10 : 0, vector_index, 0, 0, 0, static_cast<int>(n.vector), static_cast<int>(n.vector),
                channel(0), channel(16), channel(32));
        if (n.fill) {
            const auto& f = *n.fill;
            const auto& h = f.handlers;
            require(
                store_.change("UPDATE Layer SET LayerType=2,GradationFillInfo=?,LayerOffsetX=?,LayerOffsetY=?,"
                              "LayerRenderOffscrOffsetX=?,LayerRenderOffscrOffsetY=?,DrawToRenderOffscreenType=?,"
                              "DrawToRenderMipmapType=?,MoveOffsetAndExpandType=?,FixOffsetAndExpandType=?,"
                              "RenderBoundForLayerMoveType=?,SetRenderThumbnailInfoType=?,DrawRenderThumbnailType=? "
                              "WHERE MainId=?",
                              f.recipe, f.x, f.y, -f.x, -f.y, h[0], h[1], h[2], h[3], h[4], h[5], h[6], n.id) == 1);
        }
        if (n.native)
            write_native_effects(store_, n.id, *n.native);
        if (material)
            require(store_.change("UPDATE Layer SET LayerLock=?,LayerClip=? WHERE MainId=?", locked,
                                  int(layer->appearance.clipped), n.id) == 1);
        const auto tag = group ? group->label : layer ? layer->appearance.label : std::nullopt;
        if (tag)
            tiles_.label(n.id, tag);
        if (layer && layer->appearance.draft)
            require(store_.change("UPDATE Layer SET DraftLayer=1 WHERE MainId=?", n.id) == 1);
        if (n.node)
            write_stage_layer(store_, n.id, *n.node, book_.timelines.at(book_.selected).current);
        if (folder || (n.vector && !vector_index)) {
            // Empty trace planes have no pixels. Preserve their CSP vector
            // type and color with the standard empty offscreen mipmap.
            tiles_.layer(n.id, nullptr, 0);
            return;
        }
        const auto surface = layer_source(*n.film, n.layer, n.plane);
        tiles_.layer(n.id, &surface, !composed_preview_ && n.exposed ? n.opacity : 0);
    }
    void composition() {
        Writer layers;
        layers.u32(8);
        layers.u32(static_cast<std::uint32_t>(nodes_.size() - 1));
        for (const auto& n : nodes_) {
            image(n);
            if (n.id == 2)
                continue;
            layers.u32(32);
            layers.u32(16);
            layers.raw(n.uuid);
            layers.u32(0x661);
            layers.u32(0);
        }
        // Ordinary layer ids double as their mipmap ids in a new file.
        // Allocate masks after the entire colour range has been reserved.
        for (const auto& n : nodes_) {
            if (n.folder_settings && n.folder_settings->mask) {
                const auto& group = *n.folder_settings;
                tiles_.mask(n.id, group.mask.get(), 0, 0, group.mask_inverted, group.mask_enabled);
            } else if (n.film) {
                const auto& layer = n.film->layers[n.layer];
                const auto& style = layer.appearance;
                if (style.mask)
                    tiles_.mask(n.id, style.mask.get(), layer.common.x, layer.common.y, style.mask_inverted,
                                style.mask_enabled);
            }
        }
        if (composed_preview_)
            tiles_.preview_art(book_);
        store_.row("LayerCompManager(MainId,FirstLayerCompIndex,LastStateLayerCompIndex,AppliedLayerCompIndex)", 3, 0,
                   1, -1);
        store_.row("LayerComp(MainId,BankId,CompNextIndex,CompName,CompUuid,CompLayerInfo)", 1, 3, 0, "", make_uuid(),
                   layers.data);
        tiles_.preview();
    }
    void timeline(std::size_t i) {
        const auto& page = book_.timelines.at(i);
        if (written_)
            written_->pages.push_back(i + 1);
        const int first = next_track_;
        const auto& media = media_tracks_.at(i);
        next_track_ += static_cast<int>(tracks_.size() + media.size() + groups_.size() + bool(paper_));
        const auto end = static_cast<double>(page.first) + page.columns.front().size();
        store_.row("TimeLine(MainId,BankId,NextTimeLine,NextScenario,FirstTrack,TimeLineUuid,TimeLineName,"
                   "SceneIndexForName,CutIndexForName,CurrentFrame,FrameRate,StartFrame,EndFrame,GuidelineFrameRate,"
                   "LabelFirstIndex,SmallestStartFrame,BiggestEndFrame)",
                   i + 1, 2, i + 1 == book_.timelines.size() ? 0 : i + 2, 0, first, make_uuid(), page.name, page.scene,
                   page.cut, static_cast<double>(page.first) + page.current, page.fps, page.first, end, page.guide, 0,
                   page.first, end);
        auto write_track = [&](const ImportedTrack& track, std::size_t t, int id, int layer, int kind) {
            write_art_track(store_, page, t, track, id, 2, i + 1, id + 1 == next_track_ ? 0 : id + 1, at(layer).uuid,
                            kind);
        };
        int id = first;
        if (paper_) {
            ImportedTrack backdrop;
            backdrop.stationary = true;
            write_track(backdrop, 0, id++, paper_, 2003);
        }
        for (auto& [key, layer] : groups_) {
            ImportedTrack group;
            group.stationary = true;
            auto node = page.stage.find(key);
            if (!node || !node->group())
                node = at(layer).node;
            write_art_track(store_, page, 0, group, id, 2, i + 1, id + 1 == next_track_ ? 0 : id + 1, at(layer).uuid,
                            node->kind == StageKind::Camera ? 2005 : 1000, node);
            ++id;
        }
        for (std::size_t t = 0; t < tracks_.size(); ++t) {
            const auto& track = book_.tracks.at(t);
            write_track(track, t, id++, tracks_[t], track.stationary ? 1000 : 2000);
        }
        for (auto layer : media) {
            const auto& n = at(layer);
            media_.track(store_, *n.media, n.uuid, id, id + 1 == next_track_ ? 0 : id + 1);
            if (written_) {
                auto& segment = media_.segments_.at(*n.media);
                written_->media.at(*n.media) = {layer, id, Id(segment.source + 1), segment.object};
            }
            ++id;
        }
    }

public:
    Publisher(const ImportedAnimation& book, NativePreferenceEncoding code, ClipLayout* written,
              const ClipLayout* original)
        : book_(book), written_(written), original_(original), code_(code), page_(canvas(book)),
          store_(uses_placements(book) || bool(book.light_table)), tiles_(store_, page_.width(), page_.height()),
          media_(book) {}
    Bytes publish() {
        layout();
        document();
        composition();
        for (std::size_t i = 0; i < book_.timelines.size(); ++i)
            timeline(i);
        if (written_) {
            write_track_looks(store_, *written_);
            write_layer_graphs(store_, *written_);
        }
        brushes_.finish();
        if (book_.light_table)
            write_light_table(store_, tiles_, book_, lights_, page_.width(), page_.height(), written_);
        return store_.finish();
    }
};
}  // namespace
}  // namespace clip_detail

Bytes encode_clip(const ImportedAnimation& book, NativePreferenceEncoding code, ClipLayout* written,
                  const ClipLayout* original) {
    ClipLayout temporary;
    if (!written && (clip_detail::has_layer_graphs(book) || std::ranges::any_of(book.timelines, [](const auto& page) {
                         return std::ranges::any_of(page.stage.nodes,
                                                    [](const auto& n) { return n.look != StageLook{}; });
                     })))
        written = &temporary;
    return clip_detail::Publisher(book, code, written, original ? original : book.source_layout.get()).publish();
}
}  // namespace retas::studio::media
