#include "media/clip_media_write.hpp"
#include "media/clip_output.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <utility>

namespace retas::studio::media::clip_detail {
Bytes external_path(const fs::path& file) {
    Writer path;
    for (auto unit : file.u16string())
        path.u16(unit ^ 0xaaaa);
    return std::move(path.data);
}
Bytes image_placement(const Homography& transform, unsigned width, unsigned height) {
    const auto a = transform.map({0, 0}), b = transform.map({1, 0});
    const auto c = transform.map({0, 1}), d = transform.map({1, 1});
    const auto scale_x = std::hypot(b.x - a.x, b.y - a.y) / width;
    const auto scale_y = std::hypot(c.x - a.x, c.y - a.y) / height;
    Writer out;
    for (unsigned v : {120u, 16u, 4u, 0u, 0u, 0u, 2u, 2u, width, height})
        out.u32(v);
    for (double v : {scale_x, scale_y, std::atan2(b.y - a.y, b.x - a.x), a.x, a.y, 0., 0.})
        out.f64(v);
    for (int v : {3, 1, 0, 1, 0, 0})
        out.u32(v);
    for (const auto& point : {a, b, c, d}) {
        if (std::abs(point.x) > capacity::extent || std::abs(point.y) > capacity::extent)
            throw std::invalid_argument("transform.invalid");
        out.f64(point.x);
        out.f64(point.y);
    }
    return std::move(out.data);
}
namespace {
Bytes movie_info(double seconds, double fps) {
    Writer out;
    out.u16(1001);
    out.u32(0);
    out.u32(1);
    out.u32(34);
    out.u16(1000);
    out.u64(0);
    out.u64(0);
    out.f64(seconds);
    out.f64(fps);
    out.u32(0);
    return std::move(out.data);
}
Bytes render_settings(double dpi) {
    Writer out;
    out.u16(1000);
    out.u32(65535);
    out.u32(0);
    out.f64(dpi);
    out.u8(1);
    return std::move(out.data);
}
}  // namespace
MediaWriter::MediaWriter(const ImportedAnimation& book) : book_(book) {
    std::map<std::tuple<fs::path, bool, bool>, std::size_t> known;
    for (const auto& clip : book.media) {
        if (!clip.timeline || *clip.timeline >= book.timelines.size() || clip.info.audio == clip.info.video() ||
            !media_extension(clip.file) || clip.name.empty() || !std::isfinite(clip.info.seconds) ||
            clip.info.seconds <= 0 || clip.info.width > capacity::extent || clip.info.height > capacity::extent)
            throw std::invalid_argument("clip.externalMedia");
        auto [it, added] = known.emplace(std::tuple{clip.file, clip.embedded, clip.info.audio}, sources_.size());
        if (added)
            sources_.push_back({&clip, layer_uuid(make_uuid())});
        segments_.push_back({it->second, clip.info.audio ? layer_uuid(make_uuid()) : std::string{}});
    }
}
namespace {
void source_record(ClipStore& store, const MediaWriter::Source& source, Id bank, Id id, Id next, Id binary) {
    const auto& c = *source.clip;
    const auto extension = ascii_lower(utf8(c.file.extension())).substr(1);
    store.row("CanvasItem(MainId,BankId,ItemNextItemMainIndex,ItemBinaryMainIndex,ItemUuid,ItemType,ItemCaption,"
              "ItemDataHoldMethod,ItemFileExtension,ItemExternalFilePath,ItemExternalFilePathType,ItemImportIndex)",
              id, bank, next, binary, source.uuid, c.info.audio ? "Audio" : "Movie", c.name,
              c.embedded ? "InternalFilePath" : "ExternalFilePath", extension,
              c.embedded ? Bytes{} : external_path(c.file), c.embedded ? 0 : 3, id - 1);
}
Bytes embed(ClipStore& store, const MediaClip& clip) {
    if (!clip.file.is_absolute() || !fs::is_regular_file(clip.file))
        throw std::runtime_error("media.missing");
    if (!fs::file_size(clip.file) || fs::file_size(clip.file) > 512ull * 1024 * 1024)
        throw std::runtime_error("media.invalid");
    return store.external(read_file(clip.file));
}
}  // namespace
void MediaWriter::bank(ClipStore& store) const {
    std::map<fs::path, Bytes> embedded;
    store.row("CanvasItemBank(MainId,ModelBankMainIndex,BankRootItemMainIndex)", 1, 0, sources_.empty() ? 0 : 1);
    for (std::size_t i = 0; i < sources_.size(); ++i) {
        const auto& source = sources_[i];
        const auto& c = *source.clip;
        auto id = Id(i + 1);
        if (c.embedded) {
            auto [it, added] = embedded.try_emplace(c.file);
            if (added)
                it->second = embed(store, c);
            store.row("CanvasItemBinary(MainId,BankId,ItemId,ItemBinaryData)", id, 1, id, it->second);
        }
        source_record(store, source, 1, id, i + 1 == sources_.size() ? 0 : id + 1, c.embedded ? id : 0);
    }
}
Id MediaWriter::add_source(ClipStore& store, std::size_t index) const {
    const auto& source = sources_.at(segments_.at(index).source);
    store.ensure("CanvasItem", {"BankId", "ItemNextItemMainIndex", "ItemBinaryMainIndex", "ItemUuid", "ItemType",
                                "ItemCaption", "ItemDataHoldMethod", "ItemFileExtension", "ItemExternalFilePath",
                                "ItemExternalFilePathType", "ItemImportIndex"});
    Query q(store.db(), "SELECT b.MainId,b.BankRootItemMainIndex FROM Project p JOIN "
                        "CanvasItemBank b ON p.ProjectItemBank=b.MainId");
    if (!q.step())
        throw std::invalid_argument("clip.saveCopy");
    const auto bank = q.integer("MainId"), next = q.integer("BankRootItemMainIndex");
    if (q.step())
        throw std::invalid_argument("clip.saveCopy");
    auto id = store.allocate("CanvasItem");
    Id binary{};
    if (source.clip->embedded) {
        binary = store.allocate("CanvasItemBinary");
        store.row("CanvasItemBinary(MainId,BankId,ItemId,ItemBinaryData)", binary, bank, id,
                  embed(store, *source.clip));
    }
    source_record(store, source, bank, id, next, binary);
    if (store.change("UPDATE CanvasItemBank SET BankRootItemMainIndex=? WHERE MainId=?", id, bank) != 1)
        throw std::invalid_argument("clip.saveCopy");
    return id;
}
void MediaWriter::layer(ClipStore& store, ClipTiles& tiles, std::size_t index, int id, int next, const Bytes& uuid,
                        int mipmap, const BaseInfo& paper, Id object) const {
    const auto& entry = segments_.at(index);
    const auto& c = book_.media.at(index);
    const auto& source = sources_.at(entry.source);
    if (c.info.audio) {
        if (!object)
            object = Id(index) + 1;
        store.row("LayerObject(MainId,CanvasId,LayerId,ObjectUuid,BankItemUuid,ObjectName,ObjectVisibility,"
                  "ObjectNext,IsAudio)",
                  object, 1, id, entry.object, source.uuid, c.name, c.muted ? 0 : 1, 0, 1);
        store.row(
            "Layer(MainId,CanvasId,LayerName,LayerType,LayerLock,LayerOpacity,LayerVisibility,LayerNextIndex,LayerUuid,"
            "BankItemUuid,FirstLayerObject,AudioLayer,TimeLineLayerKeyFrameEnabled)",
            id, 1, c.name, 8720, int(c.locked), 256, 1, next, layer_uuid(uuid), source.uuid, object, 1, 1);
        return;
    }
    const auto& page = book_.timelines.at(*c.timeline);
    const auto sample = c.position(page.current, page.fps).value_or(0.);
    store.row(
        "Layer(MainId,CanvasId,LayerName,LayerType,LayerLock,LayerOpacity,LayerVisibility,LayerNextIndex,LayerUuid,"
        "LayerRenderMipmap,LayerRenderThumbnail,DrawToRenderOffscreenType,DrawToRenderMipmapType,"
        "MoveOffsetAndExpandType,FixOffsetAndExpandType,RenderBoundForLayerMoveType,SetRenderThumbnailInfoType,"
        "LayerColorTypeBlackChecked,LayerColorTypeWhiteChecked,BankItemUuid,ResizableImageInfo,"
        "ResizableOriginalMipmap,LinkLayerItemUUID,LinkLayerTime,LinkLayerTimeForTimeLine,LinkLayerInfo,"
        "LinkLayerRenderSettings)",
        id, 1, c.name, 0, int(c.locked), std::lround(c.opacity * 256), c.visible ? 1 : 0, next, layer_uuid(uuid), id,
        id, 20, 20, 10, 10, 10, 10, 1, 1, source.uuid,
        image_placement(c.placement(paper.width(), paper.height()), c.info.width, c.info.height), mipmap, source.uuid,
        sample, sample, movie_info(c.info.seconds, page.fps), render_settings(paper.dpi));
    if (auto n = page.stage.video(c.id))
        write_stage_layer(store, id, *n, page.current);
    tiles.layer(id, nullptr, 0);
    tiles.mipmap(mipmap, id, static_cast<int>(c.info.width), static_cast<int>(c.info.height), nullptr, 0);
}
void MediaWriter::track(ClipStore& store, std::size_t index, const Bytes& uuid, int id, int next, Id bank,
                        Id timeline) const {
    const auto& clip = book_.media.at(index);
    const auto& page = book_.timelines.at(*clip.timeline);
    const auto& object = segments_.at(index).object;
    auto old = encode_media_mixer(page, clip, object, true);
    auto current = encode_media_mixer(page, clip, object, false);
    store.row("Track(MainId,BankId,ItemId,TrackNextIndex,TrackActionMixerSize,TrackActionMixer,"
              "TrackActionMixer2Size,TrackActionMixer2,TrackValueMap,TrackOpen,TrackContentOpen,TrackUuid,"
              "LayerUuidWithTrack,TrackKind,TrackOptionFlag)",
              id, bank, timeline ? timeline : Id(*clip.timeline + 1), next, old.uncompressed, store.external(old.bytes),
              current.uncompressed, store.external(current.bytes), media_value_map(clip, page), 0, 0, make_uuid(), uuid,
              clip.info.audio ? 4001 : 4000, 792);
}
}  // namespace retas::studio::media::clip_detail
