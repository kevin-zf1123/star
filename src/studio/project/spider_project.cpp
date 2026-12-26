#include "retas/studio/project.hpp"
#include "../media/spider.hpp"
#include "../media/spider_plugins.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "package.hpp"
#include "labels.hpp"
#include "../paths.hpp"
#include <algorithm>

namespace retas::studio {
bool Project::supports_plugin_objects() const {
    if (!spider_)
        return false;
    auto it = spider_->extensions.find(media::spider::object_table);
    return it == spider_->extensions.end() || media::spider::supported_objects(it->second);
}
bool Project::can_attach_spider() const {
    return active_ && !sheet() && !folder_project() && !production_ && !media_.incomplete() &&
           media_.all_tracks().empty() && sheet_images_.empty() && !active().pinned &&
           std::ranges::count_if(drawings_, [](const Drawing& d) { return !d.pinned; }) == 1;
}
std::future<CutDelivery> Project::publish_spider(const fs::path& file, bool working, std::optional<ColorProfile> colors,
                                                 bool replace, bool force,
                                                 std::shared_ptr<const Thumbnail> thumbnail) const {
    const auto path = fs::absolute(file).lexically_normal();
    if (!active_ || ascii_lower(utf8(path.extension())) != ".spider" || path.stem().empty() ||
        fs::is_symlink(fs::symlink_status(path)) || (working && !can_attach_spider()))
        throw std::invalid_argument("save.invalidTarget");
    const auto& film = active();
    const auto& doc = *film.document;
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
        doc.has_vanishing_point_move() || doc.has_text_preview())
        throw std::logic_error("session.finish_tool");
    if (film.ink_mismatch)
        throw std::invalid_argument("brush.stale");
    const bool existing = fs::exists(path);
    const bool original = spider_ && !source_.empty() &&
                          (path == source_ || (existing && fs::exists(source_) && fs::equivalent(path, source_)));
    if ((original && !working) || (force && (!original || !working || path != source_)))
        throw std::invalid_argument("save.invalidTarget");
    if (existing && !original && (!replace || !fs::is_regular_file(path)))
        throw std::invalid_argument("spider.exists");
    // Taking the expected revision precedes the asynchronous encoding. An
    // outside change during the job must never be accepted as its baseline.
    auto expected = original && !force ? spider_->bytes
                    : existing         ? std::make_shared<const Bytes>(read_file(path))
                                       : nullptr;
    media::SpiderInfo info;
    info.name = utf8(path.stem());
    info.thumbnail = std::move(thumbnail);
    info.encoding = encoding();
    info.profile = colors ? std::move(*colors) : metadata_.color();
    info.paper = clip_paper_;
    info.frames = frames_on_paper_;
    info.expression = expression_;
    info.work_time_ms = work_time_ms_;
    if (!sheet() && can_attach_spider() &&
        (has_light_tables() || !working_.empty() || light_modified() || table_opacity_ != 100 ||
         display_ != LightDisplay{})) {
        info.light = capture_light({{film.id, "still"}});
    }
    CutDelivery result;
    result.project_file = path;
    result.working = working;
    result.drawing_count = 1;
    if (working) {
        result.metadata.color_ = info.profile;
        result.timelines = timeline_revision();
        result.mapping_generation = mapping_generation_;
        result.light = light_version();
        result.clip_paper = info.paper;
        result.media = media_.clip_snapshot();
        auto& one = result.saved.emplace_back();
        one.key = key(film.id);
        one.preview = film.saved_preview.value_or(NativePreviewOptions{});
    }
    return std::async(std::launch::async, [result = std::move(result), expected = std::move(expected),
                                           member = member_package_, data = doc.data, info = std::move(info),
                                           last = spider_]() mutable {
        auto file = std::make_shared<const media::SpiderFile>(media::encode_spider(data, info, last.get()));
        if (member && member->contains(result.project_file))
            member->put_matching(result.project_file, *file->bytes, expected.get());
        else
            storage_detail::write_matching(result.project_file, *file->bytes, expected.get());
        result.spider = std::move(file);
        return std::move(result);
    });
}
}  // namespace retas::studio
