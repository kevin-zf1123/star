#include "retas/studio/project.hpp"
#include "../media/clip_layout.hpp"
#include "../media/spider.hpp"
#include "../media/psd_preview.hpp"
#include "../media/bake.hpp"
#include "../media/clip_source.hpp"
#include "package.hpp"
#include "cut_io.hpp"
#include "track_folders.hpp"
#include "plugin_objects.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
void check_path(const fs::path& file) {
    if (ascii_lower(utf8(file.extension())) != ".clip" || file.stem().empty() ||
        fs::is_symlink(fs::symlink_status(file)))
        throw std::invalid_argument("clip.invalidPath");
}
std::map<media::ClipLayout::DuplicateKey, std::uint64_t> separate_cels(ImportedAnimation& book,
                                                                       const media::ClipLayout* baseline) {
    std::map<std::uint64_t, std::size_t> known;
    std::map<media::ClipLayout::DuplicateKey, std::uint64_t> instances;
    auto rebind = [&](const auto key, std::size_t ordinal) {
        auto id = std::pair{key, ordinal};
        auto [it, fresh] = instances.try_emplace(id);
        if (fresh) {
            if (baseline && baseline->duplicates.contains(id))
                it->second = baseline->duplicates.at(id);
            else
                it->second = next_element_identity();
        }
        return it->second;
    };
    for (auto& track : book.tracks)
        for (auto& film : track.films)
            for (auto& l : film.drawing.layers) {
                auto n = known[l.common.runtime_identity]++;
                if (!n)
                    continue;
                l.common.runtime_identity = rebind(l.common.runtime_identity, n);
                for (auto& child : l.planes)
                    child.common.runtime_identity = rebind(child.common.runtime_identity, n);
            }
    return instances;
}
std::vector<MediaClip> native_media(const std::vector<MediaClip>& inputs) {
    std::vector<MediaClip> tracks;
    for (const auto& t : inputs) {
        // CSP gives a movie soundtrack its own object and start time.
        const bool paired = t.info.audio && t.info.video();
        tracks.push_back(t);
        tracks.back().local.reset();
        if (!paired)
            continue;
        auto& video = tracks.back();
        video.info.audio = false;
        video.sound_start.reset();
        auto& audio = tracks.emplace_back(t);
        audio.start = t.sound_start.value_or(t.start);
        audio.sound_start.reset();
        audio.info.width = audio.info.height = 0;
        audio.view = MediaView::Underlay;
    }
    return tracks;
}
}  // namespace

std::shared_ptr<const PictureEdit> cut_io::picture_snapshot(const PictureEdit& before, DocumentData data,
                                                            NativePreferenceEncoding code, const ColorProfile& color) {
    auto next = std::make_shared<PictureEdit>();
    next->file = before.file;
    next->still_properties = before.still_properties;
    const auto type = ascii_lower(utf8(before.file.extension()));
    if (type == ".psd" || type == ".psb") {
        if (!before.bytes)
            throw std::invalid_argument("picture.invalidEdit");
        next->bytes = std::make_shared<const Bytes>(media::write_psd(data, *before.bytes, code));
        return next;
    }
    if (type == ".spider") {
        media::SpiderInfo meta;
        meta.encoding = code;
        meta.name = utf8(before.file.stem());
        meta.profile = color;
        if (auto& props = before.still_properties) {
            meta.paper = props->paper;
            meta.expression = props->expression;
            meta.frames = props->frames_on_paper;
            meta.work_time_ms = props->work_time_ms;
            meta.light = props->light_table;
            if (before.spider)
                meta.profile = props->color;
        }
        next->spider = std::make_shared<const media::SpiderFile>(media::encode_spider(data, meta, before.spider.get()));
        next->bytes = next->spider->bytes;
        return next;
    }
    if (type != ".clip")
        throw std::invalid_argument("picture.invalidEdit");
    ImportedAnimation book;
    if (before.still_properties)
        book = *before.still_properties;
    else
        book.color = color;
    book.name = utf8(before.file.stem());
    book.still = std::move(data);
    auto layout = std::make_shared<media::ClipLayout>();
    auto bytes = before.bytes && before.layout
                     ? media::update_clip(*before.bytes, book, code, *before.layout, *layout, false)
                     : media::encode_clip(book, code, layout.get());
    next->bytes = std::make_shared<const Bytes>(std::move(bytes));
    next->layout = std::move(layout);
    return next;
}
std::optional<Project> Project::open_clip(const fs::path& input, const OpenOptions& options) {
    auto original = std::make_shared<const Bytes>(read_file(input));
    auto book = media::read_clip_document(input, options.encoding);
    if (!book)
        return {};
    const bool copy = book->requires_copy;
    auto layout = std::move(book->source_layout);
    auto out = from_animation(std::move(*book), options);
    for (auto& d : out.drawings_)
        d.document->mark_saved({}, {}, {});
    out.clip_copy_required_ = copy;
    if (layout)
        layout->sources = native_media(out.media_.all_tracks());
    out.clip_layout_ = std::move(layout);
    out.imported_from_.clear();
    out.clip_bytes_ = std::move(original);
    out.source_ = input;
    out.cut_name_ = utf8(input.stem());
    if (out.sheet()) {
        auto tasks = input;
        tasks.replace_extension(".ats.json");
        try {
            if (fs::is_regular_file(fs::symlink_status(tasks)))
                out.attach_production(tasks);
        } catch (const std::exception& e) {
            out.production_notice_ = e.what();
        }
    }
    return out;
}

std::future<CutDelivery> Project::publish_clip(const fs::path& file, ScoreBank bank, bool working,
                                               std::optional<ColorProfile> profile, bool replace,
                                               bool replace_current) const {
    const auto path = fs::absolute(file).lexically_normal();
    if (working)
        check_flattened_target(drawings_);
    check_path(path);
    const bool existing = fs::exists(path);
    const bool original =
        clip_file() && (path == source_ || (existing && fs::exists(source_) && fs::equivalent(path, source_)));
    if (replace_current && (!original || !working || path != source_))
        throw std::invalid_argument("clip.invalidPath");
    if (original && ((requires_clip_copy() && !replace_current) || !working))
        throw std::invalid_argument("clip.saveCopy");
    if (existing && !original && (!replace || !fs::is_regular_file(path)))
        throw std::invalid_argument("clip.exists");
    if (working &&
        (media_.incomplete() || std::ranges::any_of(media_.all_tracks(), [](const auto& t) { return !t.timeline; }) ||
         (production_ && !original) || !sheet_images_.empty() || std::ranges::any_of(pages_, [](const Page& p) {
             return p.score->sound_binding() || !p.score->data().sound_reference.empty();
         })))
        throw std::invalid_argument("clip.externalMedia");
    auto before = original && !replace_current ? clip_bytes_
                  : existing                   ? std::make_shared<const Bytes>(read_file(path))
                                               : nullptr;
    auto book = clip_book(bank);
    if (profile)
        book.color = *profile;
    validate_profile(book.color);
    CutDelivery result;
    result.project_file = path;
    result.working = working;
    result.timelines = timeline_revision();
    result.mapping_generation = mapping_generation_;
    result.light = light_version();
    result.metadata.color_ = book.color;
    result.drawing_count = drawings_.size();
    if (working) {
        result.clip_paper = book.paper;
        for (const auto& d : drawings_) {
            if (d.pinned)
                continue;
            auto& saved = result.saved.emplace_back();
            saved.key = key(d.id);
            saved.preview = d.saved_preview.value_or(NativePreviewOptions{});
            saved.preview.drawing_plane_inks = true;
        }
        for (const auto& [id, d] : withdrawn_)
            result.withdrawn.insert(id);
    }
    return std::async(std::launch::async, [result = std::move(result), before = std::move(before),
                                           book = std::move(book), references = media_, layout = clip_layout_,
                                           source_file = clip_bytes_, member = member_package_, original,
                                           replace_current, code = encoding(), ats = production_,
                                           prior_ats = published_production_, tasks = production_path_]() mutable {
        std::shared_ptr<const Bytes> output;
        if (!result.working)
            media::bake_clip(book, code);
        auto instances = separate_cels(book, layout.get());
        if (result.working) {
            result.media = references.clip_snapshot();
            book.media = native_media(result.media.tracks);
            if (layout && source_file) {
                auto next = std::make_shared<media::ClipLayout>();
                try {
                    output = std::make_shared<const Bytes>(
                        media::update_clip(*source_file, book, code, *layout, *next, references.modified()));
                    next->duplicates = std::move(instances);
                    result.clip_layout = std::move(next);
                } catch (const std::invalid_argument& e) {
                    // Only rebuild a native document after a confirmed replacement
                    // or when writing a different file. Other errors must propagate.
                    if (std::string_view(e.what()) != "clip.saveCopy" || (original && !replace_current))
                        throw;
                }
            }
        }
        if (!output) {
            // Keep the exact IDs just written. The next ordinary Save must
            // update the edited objects, even before a reopen of this file.
            auto next = result.working ? std::make_shared<media::ClipLayout>() : nullptr;
            output = std::make_shared<const Bytes>(media::encode_clip(book, code, next.get(), layout.get()));
            if (next)
                next->duplicates = std::move(instances);
            result.clip_layout = std::move(next);
        }
        if (replace_current)
            (void)media::clip_detail::Chunks{*output};
        if (result.working && original && prior_ats && ats)
            track_folders::publish_clip_and_tasks(result, before, output, tasks, *prior_ats, *ats, member);
        else if (member && member->contains(result.project_file))
            member->put_matching(result.project_file, *output, before.get());
        else
            storage_detail::write_matching(result.project_file, *output, before.get());
        result.clip_bytes = std::move(output);
        return std::move(result);
    });
}

void Project::finish_clip(CutDelivery result) {
    if (!result.working || (!result.clip_bytes && !result.spider))
        throw std::logic_error("clip.invalidDocument");
    for (const auto& film : result.saved)
        (void)drawing(film.key.id);
    accept_timelines(result.timelines, {});
    if (result.saved_production) {
        production_ = std::move(result.saved_production);
        published_production_.reset();
        production_path_ = std::move(result.saved_production_path);
        production_notice_.clear();
    }
    media_.finish(std::move(result.media));
    for (auto& saved : result.saved) {
        auto& film = *std::ranges::find(drawings_, saved.key.id, &Drawing::id);
        film.document->accept_saved_snapshot(saved.key.generation, {}, {});
        if (result.spider)
            film.name = utf8(result.project_file.filename());
        film.reference_only = film.relocating = film.pending_registration = false;
        film.registration.reset();
        film.saved_preview = saved.preview;
        film.ink_source.reset();
        film.source_image.reset();
    }
    for (auto id : result.withdrawn)
        withdrawn_.erase(id);
    source_ = std::move(result.project_file);
    cut_name_ = utf8(source_.stem());
    clip_bytes_ = std::move(result.clip_bytes);
    spider_ = std::move(result.spider);
    if (page_generation_ == result.timelines.structure)
        clip_paper_ = std::move(result.clip_paper);
    clip_layout_ = std::move(result.clip_layout);
    if (clip_layout_)
        for (std::size_t i = 0; i < pages_.size() && i < clip_layout_->stages.size(); ++i)
            for (auto& n : pages_[i].stage.nodes)
                if (auto published = clip_layout_->stages[i].find(n.id); published && published->kind == n.kind)
                    n.source = published->source;
    clip_copy_required_ = false;
    root_.clear();
    sheet_path_.clear();
    original_sheet_.clear();
    imported_from_.clear();
    catalogs_.clear();
    track_folders_.clear();
    native_root_.reset();
    package_.reset();
    if (member_package_ && !member_package_->contains(source_))
        member_package_.reset();
    psd_bytes_.reset();
    working_cut_ = false;
    metadata_ = std::move(result.metadata);
    stored_light_ = std::move(result.light);
    saved_mappings_ = result.mapping_generation;
}
}  // namespace retas::studio
