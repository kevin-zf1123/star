#include "retas/brush/archive.hpp"
#include "../render/lettering.hpp"
#include "retas/studio/session.hpp"
#include "light_archive.hpp"
#include "save_location.hpp"
#include "clip_archive.hpp"
#include "../media/spider.hpp"
#include "../media/spider_plugins.hpp"
#include "../media/image_types.hpp"
#include "labels.hpp"
#include "package.hpp"
#include "cut_io.hpp"
#include "../strict_json.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../io/cel/edit_source.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace retas::studio {
namespace {
using exchange::Json;
Json binary(const Bytes& bytes) {
    return Json::binary(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
}
std::string path_value(const fs::path& file) {
#ifdef RETAS_MOBILE
    // Data container UUIDs can change during an App Store / developer update.
    if (const auto* home = std::getenv("HOME"); home && !file.empty()) {
        const auto relative = file.lexically_relative(home);
        if (!relative.empty() && !relative.is_absolute() && *relative.begin() != "..")
            return "~/" + utf8(relative);
    }
#endif
    return utf8(file);
}
fs::path local_path(const std::string& value) {
    if (value.empty())
        return {};
    if (value.find('\0') != value.npos)
        throw std::invalid_argument("Invalid session path");
    auto file = path_of(value);
#ifdef RETAS_MOBILE
    if (auto home = std::getenv("HOME"); home && value.starts_with("~/"))
        file = fs::path(home) / path_of(value.substr(2));
#endif
    if (!file.is_absolute() || file != file.lexically_normal())
        throw std::invalid_argument("Invalid session path");
    return file;
}
fs::path member_path(const fs::path& main, const std::string& key) {
    if (key.size() != 32 || key.find_first_not_of("0123456789abcdef") != key.npos)
        throw std::invalid_argument("session.unreadable");
    auto directory = main;
    directory += ".projects";
    if (fs::is_symlink(directory))
        throw std::invalid_argument("session.unreadable");
    return directory / (key + ".msgpack");
}
Json stamp(const fs::path& file) {
    std::error_code ec;
    if (file.empty() || !fs::is_regular_file(file, ec))
        return nullptr;
    const auto size = fs::file_size(file, ec);
    if (ec)
        return nullptr;
    const auto time = fs::last_write_time(file, ec);
    if (ec)
        return nullptr;
    return Json::array({size, time.time_since_epoch().count()});
}
struct Art {
    DrawingKey key;
    fs::path file;
    std::optional<DocumentData> data;
    std::optional<NativePreviewOptions> preview;
    std::size_t index{};
    std::shared_ptr<const Bytes> old_ink;
    bool dirty{}, picture{};
};
void report(Checkpoint& result, const std::exception& e, const fs::path& target = {}) {
    if (!result.error.empty())
        return;
    result.error = e.what();
    result.failed_path = target;
    if (auto system = dynamic_cast<const std::system_error*>(&e))
        result.failed_code = system->code();
    if (auto file = dynamic_cast<const fs::filesystem_error*>(&e); file && !file->path1().empty())
        result.failed_path = file->path1();
}
}  // namespace
void SessionHistory::replace(Project& old, Project& next) {
    auto member = [](const Project& project, const fs::path& path) {
        if (!project.package_ || !project.package_->contains(path))
            return path;
        return project.source_ / path.lexically_relative(project.root_);
    };
    for (auto& d : old.drawings_) {
        const auto& doc = *d.document;
        if (d.reference_only || doc.path.empty())
            continue;
        // A clean drawing with no history can be rebuilt from its file.
        // Holding it here would keep every decoded tile of every closed cut.
        if (doc.modified() || !doc.data.original || (!doc.can_undo() && !doc.can_redo()))
            documents_.erase(member(old, doc.path));
        else
            documents_[member(old, doc.path)] = {d.document, d.ink_source};
    }
    if (old.timeline_count() == 1 && !old.sheet_path_.empty()) {
        scores_.erase(member(old, old.sheet_path_));
        if (!old.sheet()->modified() && !old.sheet()->has_attachments() &&
            (old.sheet()->can_undo() || old.sheet()->can_redo()))
            scores_.emplace(member(old, old.sheet_path_),
                            SavedScore{std::move(old.original_sheet_), std::move(*old.sheet())});
    }
    for (auto& d : next.drawings_) {
        if (d.reference_only || d.document->path.empty() || !d.document->data.original || d.document->modified())
            continue;
        auto it = documents_.find(member(next, d.document->path));
        if (it == documents_.end())
            continue;
        auto& previous = *it->second.document;
        const auto& ink = it->second.ink_source;
        const bool same_ink = ink == d.ink_source || (ink && d.ink_source && *ink == *d.ink_source);
        if (same_ink && !d.ink_mismatch && !previous.modified() && previous.data.original &&
            *previous.data.original == *d.document->data.original) {
            previous.path = d.document->path;
            d.document = std::move(it->second.document);
        }
        documents_.erase(it);
    }
    if (next.timeline_count() == 1 && !next.sheet()->modified()) {
        auto it = scores_.find(member(next, next.sheet_path_));
        if (it != scores_.end()) {
            if (it->second.source == next.original_sheet_ && (!next.package_ || !it->second.sheet.sound_binding())) {
                if (next.package_)
                    it->second.sheet.accept_saved_copy(it->second.sheet.content_revision(), next.sheet_path_);
                it->second.sheet.protect(next.sheet()->protection());
                next.set_sheet(std::move(it->second.sheet));
            }
            scores_.erase(it);
        }
    }
}
std::future<GroupCheckpoint> SessionArchive::save_group(std::vector<SessionMember> projects, const fs::path& file,
                                                        bool write_named, std::optional<bool> minimum, bool discard) {
    if (projects.empty() || file.empty())
        throw std::invalid_argument("session.unreadable");
    Json index = {{"version", 2}, {"projects", Json::array()}};
    std::set<std::string> known;
    std::vector<std::pair<std::string, std::future<Checkpoint>>> jobs;
    for (auto& member : projects) {
        if (!member.project || !known.insert(member.key).second)
            throw std::invalid_argument("session.unreadable");
        (void)member_path(file, member.key);
    }
    for (auto& member : projects) {
        auto slot = member_path(file, member.key);
        index["projects"].push_back(member.key);
        jobs.emplace_back(member.key,
                          save(*member.project, std::move(member.view), slot, write_named, minimum, discard));
    }
    return std::async(std::launch::async, [jobs = std::move(jobs), index = std::move(index), file]() mutable {
        GroupCheckpoint result;
        bool all = true;
        for (auto& [key, job] : jobs) {
            try {
                auto part = job.get();
                all = all && part.published;
                if (!part.error.empty() && result.error.empty())
                    result.error = part.error;
                result.members.emplace_back(std::move(key), std::move(part));
            } catch (const std::exception& e) {
                all = false;
                result.error = e.what();
            }
        }
        if (all) {
            try {
                write_file_atomic(file, Json::to_msgpack(index));
                result.published = true;
            } catch (const std::exception& e) {
                result.error = e.what();
            }
        }
        return result;
    });
}
std::future<Checkpoint> SessionArchive::save(const Project& p, SessionView view, const fs::path& file, bool write_named,
                                             std::optional<bool> minimum, bool discard) {
    if (file.empty())
        throw std::invalid_argument("Missing session directory");
    auto source = p.source_;
    if (write_named && !discard) {
        const volume_detail::SaveLocations locations;
        // Do not publish any part of a project onto a network volume.
        // The local recovery checkpoint still includes all unsaved edits.
        if ((p.member_package_ && locations.remote(p.member_package_->path())) || locations.remote(source) ||
            locations.remote(p.sheet_path_) || locations.remote(p.metadata_.path()) ||
            std::ranges::any_of(p.drawings_, [&](const auto& item) {
                return !item.reference_only && item.document->modified() && locations.remote(item.document->path);
            }))
            write_named = false;
    }
    const bool embedded = p.clip_file() || p.spider_file();
    const bool clip_dirty = embedded && !discard && (source.empty() || p.modified() || p.light_modified());
    auto relative = [&](const fs::path& file) {
        if (!p.package_)
            return path_value(file);
        if (file.empty() || !p.package_->contains(file))
            return std::string{};
        return path_value(file.lexically_relative(p.root_));
    };
    Json j = {{"version", 1},
              {"source", path_value(source)},
              {"name", p.cut_name_},
              {"workTimeMs", p.work_time_ms_},
              {"encoding", p.options_.encoding.code_page},
              {"table", p.options_.xdts_table},
              {"track", view.track},
              {"frame", view.frame},
              {"primary", view.bank == ScoreBank::Primary},
              {"zoom", view.zoom},
              {"angle", view.angle},
              {"panX", view.x},
              {"panY", view.y},
              {"flipX", view.flip_x},
              {"flipY", view.flip_y},
              {"sheetView", view.sheet},
              {"hidden", view.hidden},
              {"unbound", view.unbound},
              {"tool", view.tool},
              {"subtool", view.subtool},
              {"sheetFile", relative(p.sheet_path_)},
              {"active", p.active_}};
    // Member documents have durable archive-relative addresses. Never write
    // a private extraction directory into the restore index.
    const bool picture = !p.picture_target().empty();
    if (p.member_package_ && (embedded || picture)) {
        const auto& file = picture ? p.imported_from_ : source;
        if (!p.member_package_->contains(file))
            throw std::runtime_error("session.unreadable");
        j["source"] = path_value(p.member_package_->path());
        j["archiveMember"] = cut_io::picture_member(file.lexically_relative(p.member_package_->root()));
    }
    if (picture) {
        j["pictureSource"] = p.member_package_ ? "" : path_value(p.imported_from_);
        if (p.psd_bytes_)
            j["psdRevision"] = content_id(*p.psd_bytes_);
    }
    if (source.empty() && !view.local_recording.empty())
        j["recording"] = view.local_recording;
    if (!p.production_path_.empty())
        j["workFile"] = relative(p.production_path_);
    for (std::size_t slot = 0; slot < view.playback.size(); ++slot) {
        if (!view.playback[slot])
            continue;
        const auto& preset = *view.playback[slot];
        Json tracks = Json::array();
        for (auto [bank, track] : preset.tracks)
            tracks.push_back({bank == ScoreBank::Primary, track});
        j["playback"].push_back({{"slot", slot},
                                 {"first", preset.first},
                                 {"last", preset.last},
                                 {"tracks", std::move(tracks)},
                                 {"loop", preset.loop}});
    }
    for (auto& window : view.windows)
        j["windows"].push_back({{"id", window.id},
                                {"drawing", window.drawing},
                                {"primary", window.bank == ScoreBank::Primary},
                                {"track", window.track},
                                {"frame", window.frame},
                                {"left", window.left},
                                {"top", window.top},
                                {"zoom", window.zoom},
                                {"angle", window.angle},
                                {"x", window.x},
                                {"y", window.y},
                                {"sheet", window.sheet},
                                {"unbound", window.unbound},
                                {"hidden", window.hidden},
                                {"flipX", window.flip_x},
                                {"flipY", window.flip_y},
                                {"active", window.active}});
    std::optional<LightSnapshot> session_light;
    std::optional<LightSnapshot> file_light;
    std::optional<ProjectMetadata> metadata;
    std::shared_ptr<ProjectMetadata> clock;
    if (!discard) {
        std::map<DrawingId, fs::path> keys;
        for (auto& d : p.drawings_)
            if (!d.pinned)
                keys.emplace(d.id, std::to_string(d.id));
        session_light = p.capture_light(keys);
        // The recovery index tracks an untitled drawing by its local id.
        // Only the cut sidecar can be exchanged, so it uses relative names.
        if (write_named && !p.package_ && !p.edited_pictures() && p.timeline_count() <= 1 && !p.pending_relocations() &&
            !embedded && !p.first_sheet_pending() && !p.changed_timeline_settings() && !p.metadata_.path().empty()) {
            if (p.light_modified()) {
                auto files = p.light_paths();
                if (files.size() == keys.size()) {
                    file_light = p.capture_light(files);
                    metadata = p.timed_metadata();
                }
            }
            // A clock-only checkpoint need not serialize pinned drawings or
            // depend on every unsaved drawing already having a file name.
            if (!file_light)
                clock = p.member_time(p.metadata_.path());
        }
    }
    auto& entries = j["art"] = Json::array();
    std::vector<Art> items;
    for (auto& d : p.drawings_) {
        if (d.pinned)
            continue;
        const auto& doc = *d.document;
        if (discard && doc.path.empty() && !embedded)
            continue;
        Art a{p.key(d.id),    doc.path,       {}, d.saved_preview, entries.size(), d.ink_source,
              doc.modified(), bool(d.picture)};
        if (!d.reference_only && !discard && (embedded ? clip_dirty : doc.path.empty() || a.dirty)) {
            if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
                doc.has_vanishing_point_move() || doc.has_text_preview())
                throw std::logic_error("session.finish_tool");
            a.data = doc.data;
        }
        entries.push_back({{"id", d.id},
                           {"name", d.name},
                           {"track", d.track},
                           {"number", d.number},
                           {"position", d.position},
                           {"clipName", d.clip_name},
                           {"clipTrack", d.clip_track},
                           {"stationary", d.stationary},
                           {"bank", d.bank ? int(*d.bank) : -1},
                           {"path", relative(doc.path)},
                           {"closed", view.closed.contains(d.id)},
                           {"registration", d.pending_registration},
                           {"dirty", a.dirty && !discard},
                           {"reference", d.reference_only}});
        if (d.picture)
            entries.back()["pictureEdit"] = true;
        if (d.root_picture())
            entries.back()["rootPicture"] = true;
        if (d.loose_parent)
            entries.back()["looseParent"] = *d.loose_parent;
        if (clip_dirty && p.clip_layout_ && a.data) {
            entries.back()["csp"] = p.clip_layout_->addresses(*a.data);
            auto planes = p.clip_layout_->plane_addresses(*a.data);
            if (!planes.empty())
                entries.back()["cspPlanes"] = planes;
            auto aliases = p.clip_layout_->duplicate_addresses(*a.data);
            if (!aliases.empty())
                entries.back()["cspExtra"] = aliases;
        }
        items.push_back(std::move(a));
    }
    auto& links = j["links"] = Json::array();
    if (!discard)
        for (auto& [b, id] : p.mappings_)
            links.push_back({b.bank == ScoreBank::Primary, b.track, b.name, b.label, id.value_or(0)});
    std::unique_ptr<ScoreDocument> score;
    j["standalone"] = !p.sheet();
    j["canvasExpression"] = unsigned(p.expression_);
    if (p.clip_paper_)
        j["clipPaper"] = clip_archive::paper(*p.clip_paper_);
    else
        j["clipPaper"] = nullptr;
    if (p.sheet() && !discard) {
        if (!p.clip_file() || clip_dirty)
            j["timelines"] = Json::binary(p.timeline_archive(true));
        j["page"] = p.current_timeline();
    }
    if (p.sheet() && !discard && (!p.clip_file() || clip_dirty) &&
        (clip_dirty || p.timelines_modified() || p.timeline_count() > 1 || p.source_.empty() ||
         p.mapping_generation_ != p.saved_mappings_))
        score = std::make_unique<ScoreDocument>(p.sheet()->snapshot_for_save());
    auto expected = score ? p.original_sheet_ : Bytes{};
    const auto& color = p.metadata_.color();
    if ((source.empty() || clip_dirty) && !discard) {
        j["icc"] = {{"working", Json::binary(color.working)},
                    {"proof", Json::binary(color.proof)},
                    {"preview", color.preview},
                    {"intent", unsigned(color.intent)},
                    {"compensation", color.compensate_black}};
    }
    std::optional<MediaTimeline> media;
    if (!discard && (p.media_.modified() || (clip_dirty && !p.media_.all_tracks().empty()))) {
        media = p.media_;
        j["mediaDirty"] = p.media_.modified();
    }
    std::future<CutDelivery> packed;
    if (p.spider_file()) {
        j["spider"] = true;
        if (clip_dirty && write_named && !source.empty() && p.can_attach_spider())
            packed = p.publish_spider(source, true);
        write_named = false;
    }
    if (p.clip_file()) {
        j["clip"] = true;
        j["clipCopy"] = p.requires_clip_copy();
        if (clip_dirty && p.clip_layout_)
            j["nativeClip"] = true;
        if (clip_dirty && write_named && !p.requires_clip_copy() &&
            std::ranges::all_of(p.media_.all_tracks(), [](const auto& t) { return bool(t.timeline); }))
            packed = p.publish_clip(source, view.bank, true);
        write_named = false;
    }
    if (!p.package_ && write_named && !discard &&
        (p.edited_pictures() || (p.first_sheet_pending() && p.timelines_modified()) ||
         ((p.pending_relocations() || p.timeline_count() > 1 || p.changed_timeline_settings()) &&
          !p.sheet_path_.empty()))) {
        packed = p.publish_cut(p.source_, view.bank, true, minimum);
        write_named = false;
    }
    if (p.package_) {
        j["package"] = true;
        if (p.package_->detached())
            j["packageConflict"] = true;
        else if (write_named && !discard && (p.modified() || p.light_modified()))
            packed = p.publish_cut(source, view.bank, true, minimum);
        write_named = false;
    }
    return std::async(std::launch::async, [file, media = std::move(media), packed = std::move(packed),
                                           package = p.package_, clip = p.clip_bytes_, spider = p.spider_,
                                           session_light = std::move(session_light), file_light = std::move(file_light),
                                           metadata = std::move(metadata), clock = std::move(clock),
                                           wire = std::move(j), art = std::move(items), write_named, minimum,
                                           sheet = std::move(score), expected = std::move(expected),
                                           production = p.production_, encoding = p.encoding(),
                                           sheet_file = p.sheet_path_]() mutable {
        Checkpoint result;
        result.drawings.reserve(art.size());
        try {
            if (session_light)
                light_archive::put(wire, *session_light);
            if (clock) {
                try {
                    clock->write_time(clock->path());
                    result.clock_metadata = std::move(clock);
                } catch (const std::exception& e) {
                    report(result, e);
                }
            }
            if (metadata && file_light) {
                try {
                    auto path = metadata->path();
                    metadata->write(path, metadata->color(), metadata->bindings(), &*file_light);
                    result.light = SavedLight{file_light->version, std::move(*metadata)};
                } catch (const std::exception& e) {
                    report(result, e);
                    result.recovered = true;
                }
            }
            if (packed.valid()) {
                try {
                    result.package = packed.get();
                    sheet.reset();
                    if (!result.package->sheet.empty()) {
                        sheet_file = result.package->sheet;
                        wire["sheetFile"] =
                            path_value(package ? sheet_file.lexically_relative(package->root()) : sheet_file);
                    }
                    for (auto& a : art) {
                        if (auto at = result.package->relocated.find(a.key.id); at != result.package->relocated.end()) {
                            a.file = at->second;
                            auto& row = wire.at("art").at(a.index);
                            row["path"] = path_value(package ? a.file.lexically_relative(package->root()) : a.file);
                            row["registration"] = false;
                        }
                        if (!a.data)
                            continue;
                        auto it =
                            std::ranges::find_if(result.package->saved, [&](auto& d) { return d.key.id == a.key.id; });
                        if (it == result.package->saved.end())
                            continue;
                        auto& row = wire.at("art").at(a.index);
                        row["path"] = path_value(package ? it->path.lexically_relative(package->root()) : it->path);
                        a.file = it->path;
                        row["dirty"] = false;
                        row["registration"] = false;
                        a.data.reset();
                    }
                } catch (const std::exception& e) {
                    report(result, e, package ? package->path() : sheet_file);
                    wire["sheetConflict"] = true;
                    for (auto& a : art)
                        if (a.data)
                            wire.at("art").at(a.index)["conflict"] = true;
                }
            }
            if (media && !result.package) {
                if (write_named && !sheet_file.empty()) {
                    try {
                        result.media = media->save(sheet_file);
                    } catch (const std::exception& e) {
                        report(result, e);
                    }
                }
                if (!result.media) {
                    wire["referenceMedia"] = binary(media->recovery());
                    result.recovered = true;
                }
            }
            if (package)
                wire["packageStamp"] = stamp(package->path());
            if (spider) {
                if (result.package && result.package->spider)
                    spider = result.package->spider;
                wire["spiderRevision"] = content_id(*spider->bytes);
            }
            if (clip) {
                if (result.package)
                    clip = result.package->clip_bytes;
                wire["clipRevision"] = content_id(*clip);
            }
            for (auto& a : art) {
                auto& node = wire.at("art").at(a.index);
                if (a.data) {
                    auto table = media::spider::object_bytes(*a.data);
                    if (!table.empty())
                        node["pluginObjects"] = binary(table);
                }
                // Recovery restores editable layers and ink directly. Repainting
                // two legacy file thumbnails per cel would stall a whole cut
                // after just one pen stroke. Ordinary CEL/DGA saves still emit
                // their native previews, including the configured minimum width.
                if ((spider || clip || a.picture) && a.data && !a.data->encoded_reference &&
                    !a.data->unrestored_external_content) {
                    a.data->original.reset();
                    a.data->original_content.reset();
                    storage_detail::optimize(*a.data);
                    a.data->original = std::make_shared<const Bytes>(storage_detail::encode_edit_source(*a.data));
                    auto ink = brush::encode_ink(*a.data);
                    if (!ink.empty())
                        node["ink"] = binary(ink);
                    node["native"] = binary(*a.data->original);
                    a.data.reset();
                    result.recovered = true;
                }
                if (a.data) {
                    auto original = a.data->original;
                    auto output = cut_io::native_snapshot(a.key, std::move(*a.data), a.file, a.preview, minimum);
                    a.data.reset();
                    bool saved = false;
                    if (write_named && !a.picture && a.dirty && !a.file.empty() && original) {
                        try {
                            if (fs::is_symlink(a.file))
                                throw std::runtime_error("session.changed");
                            cut_io::publish_native(output, original.get(), a.old_ink.get());
                            result.drawings.push_back(std::move(output));
                            saved = true;
                        } catch (const std::exception& e) {
                            node["conflict"] = true;
                            report(result, e, a.file);
                        }
                    }
                    if (!saved) {
                        if (output.ink)
                            node["ink"] = binary(*output.ink);
                        node["native"] = binary(*output.baseline->original);
                        result.recovered = true;
                    }
                }
                if (!package)
                    node["stamp"] = stamp(a.file);
            }
            if (sheet) {
                bool saved = false;
                if (write_named && sheet->modified() && ascii_lower(utf8(sheet_file.extension())) == ".sxf" &&
                    !expected.empty()) {
                    try {
                        if (fs::is_symlink(sheet_file))
                            throw std::runtime_error("session.changed");
                        if (production)
                            production->check_native_write(sheet->data(), encoding);
                        auto bytes = sheet->save_matching(sheet_file, &expected);
                        result.sheet = WrittenSheet{sheet_file, std::move(sheet), std::move(bytes)};
                        saved = true;
                    } catch (const std::exception& e) {
                        wire["sheetConflict"] = true;
                        report(result, e);
                    }
                }
                if (!saved) {
                    wire["sheetData"] = binary(encode_score(sheet->data()));
                    wire["sheetDirty"] = sheet->modified();
                    result.recovered = true;
                }
            }
            if (!package)
                wire["sheetStamp"] = stamp(sheet_file);
            if (!file.parent_path().empty())
                fs::create_directories(file.parent_path());
            auto bytes = Json::to_msgpack(wire);
            write_file_atomic(file, bytes);
            result.published = true;
        } catch (const std::exception& e) {
            report(result, e);
        }
        return result;
    });
}
bool SessionArchive::finish(Project& p, Checkpoint& result) {
    bool current = true;
    p.accept_time(std::move(result.clock_metadata));
    if (result.light) {
        p.metadata_ = std::move(result.light->metadata);
        p.stored_light_ = std::move(result.light->version);
        current = !p.light_modified();
    }
    if (result.package) {
        p.finish_cut(std::move(*result.package));
        current = !p.modified() && !p.light_modified();
    }
    for (auto& item : result.drawings)
        current = p.finish_save(std::move(item)) && current;
    if (result.media) {
        p.media_.finish(std::move(*result.media));
        current = !p.media_.modified() && current;
    }
    if (result.sheet)
        current = p.finish_sheet(std::move(*result.sheet)) && current;
    return current;
}
RestoredSession SessionArchive::read(const fs::path& file, OpenOptions opts) {
    Packages packages;
    return read_record(file, opts, true, packages);
}
RestoredSession SessionArchive::read_record(const fs::path& file, OpenOptions opts, bool allow_group,
                                            Packages& packages) {
    auto j = Json::from_msgpack(read_file(file));
    if (allow_group && j.at("version") == 2) {
        if (!j.at("projects").is_array())
            throw std::invalid_argument("session.unreadable");
        std::set<std::string> seen;
        std::optional<RestoredSession> first;
        bool partial = false;
        for (auto& item : j.at("projects")) {
            try {
                auto key = item.get<std::string>();
                if (!seen.insert(key).second)
                    throw std::invalid_argument("session.unreadable");
                auto path = member_path(file, key);
                if (!fs::is_regular_file(fs::symlink_status(path)))
                    throw std::runtime_error("session.missing");
                auto opened = read_record(path, opts, false, packages);
                opened.key = std::move(key);
                if (!first)
                    first = std::move(opened);
                else
                    first->others.push_back(std::move(opened));
            } catch (const std::exception&) {
                partial = true;
            }
        }
        if (!first)
            throw std::runtime_error("session.missing");
        first->partial = partial;
        return std::move(*first);
    }
    if (j.at("version") != 1 || !j.at("art").is_array())
        throw std::invalid_argument("session.unreadable");
    RestoredSession out;
    auto& p = out.project;
    auto& v = out.view;
    auto source = local_path(j.at("source").get<std::string>());
    opts.encoding.code_page = j.at("encoding").get<std::uint32_t>();
    opts.xdts_table = j.at("table").get<std::size_t>();
    const bool clip = j.value("clip", false);
    const bool spider = j.value("spider", false);
    const bool embedded = clip || spider;
    const bool package = j.value("package", false);
    auto archive = [&]() {
        if (source.empty() || !cut_io::project_archive(source))
            throw std::runtime_error("session.unreadable");
        auto& shared = packages[source];
        if (!shared)
            shared = StarPackage::open(source, {}, opts.encoding);
        return shared;
    };
    std::shared_ptr<StarPackage> owner;
    fs::path imported;
    if (j.contains("archiveMember")) {
        if (package || (!embedded && !j.contains("pictureSource")))
            throw std::runtime_error("session.unreadable");
        const auto name = j.at("archiveMember").get<std::string>();
        auto relative = path_of(name);
        if (name.empty() || name.find('\0') != name.npos || relative.has_root_path() ||
            relative != relative.lexically_normal() || *relative.begin() == ".." || relative == "." ||
            !(embedded ? ascii_lower(utf8(relative.extension())) == (spider ? ".spider" : ".clip")
                       : media::editable_image(relative)))
            throw std::runtime_error("session.unreadable");
        if (fs::is_regular_file(source)) {
            owner = archive();
            source = owner->root() / relative;
        } else {
            source.clear();
            out.external_change = true;
        }
        if (!embedded)
            imported = std::exchange(source, {});
    } else if (j.contains("pictureSource") && source.empty() && !embedded)
        imported = local_path(j.at("pictureSource").get<std::string>());
    const auto expression = j.value("canvasExpression", 0u);
    if (expression > unsigned(ExpressionColor::Monochrome))
        throw std::invalid_argument("session.unreadable");
    p.expression_ = ExpressionColor(expression);
    if (j.contains("clipPaper") && !j.at("clipPaper").is_null())
        p.clip_paper_ = clip_archive::read_paper(j.at("clipPaper"));
    else if (clip || j.contains("clipPaper"))
        p.clip_paper_.reset();
    std::shared_ptr<media::ClipLayout> rebound;
    std::map<media::ClipAddress, media::ClipLayout::Entry> published;
    const bool recover_clip =
        clip && std::ranges::any_of(j.at("art"), [](const Json& row) { return row.contains("native"); });
    if (!source.empty()) {
        if (!fs::exists(source)) {
            out.external_change = true;
            if (!j.contains("sheetData") &&
                !std::ranges::any_of(j.at("art"), [](const Json& row) { return row.contains("native"); }))
                throw std::runtime_error("session.missing");
        } else if (spider) {
            auto disk = Project::open(source, opts);
            if (!disk.spider_file())
                throw std::runtime_error("session.unreadable");
            const bool changed = content_id(*disk.spider_->bytes) != j.at("spiderRevision").get<ContentId>();
            out.external_change |= changed;
            const bool recovered =
                std::ranges::any_of(j.at("art"), [](const Json& row) { return row.contains("native"); });
            if (!recovered)
                p = std::move(disk);
            else if (!changed) {
                p.source_ = source;
                p.spider_ = std::move(disk.spider_);
                p.metadata_ = std::move(disk.metadata_);
            }
        } else if (recover_clip) {
            auto bytes = std::make_shared<const Bytes>(read_file(source));
            if (content_id(*bytes) == j.at("clipRevision").get<ContentId>()) {
                p.clip_bytes_ = std::move(bytes);
                p.source_ = source;
                p.clip_copy_required_ = j.value("clipCopy", false);
                // Rebind recovered edits to the disk revision. Treating the
                // recovered pixels as already published would skip the edit.
                if (j.value("nativeClip", false)) {
                    auto previous = Project::open(source, opts);
                    if (!previous.clip_layout_ || !previous.clip_file() || *previous.clip_bytes_ != *p.clip_bytes_)
                        p.clip_copy_required_ = true;
                    else {
                        rebound = std::make_shared<media::ClipLayout>();
                        rebound->pages = previous.clip_layout_->pages;
                        rebound->folders = previous.clip_layout_->folders;
                        rebound->unassigned = previous.clip_layout_->unassigned;
                        rebound->stages = previous.clip_layout_->stages;
                        rebound->media = previous.clip_layout_->media;
                        rebound->sources = previous.clip_layout_->sources;
                        rebound->pen = previous.clip_layout_->pen;
                        for (const auto& [_, entry] : previous.clip_layout_->art)
                            published.emplace(entry.address, entry);
                        p.clip_layout_ = rebound;
                    }
                }
            } else
                out.external_change = true;
        } else if (package)
            p = Project::open_archive(archive(), opts, {});
        else
            p = Project::open(source, opts);
    }
    if (media::editable_image(imported) && fs::is_regular_file(fs::symlink_status(imported))) {
        p.imported_from_ = imported;
        if (j.contains("psdRevision")) {
            auto bytes = std::make_shared<const Bytes>(read_file(imported));
            if (content_id(*bytes) == j.at("psdRevision").get<ContentId>())
                p.psd_bytes_ = std::move(bytes);
            else {
                out.external_change = true;
                p.simplified_picture_ = true;
            }
        }
    }
    if (owner && (!p.imported_from_.empty() || p.clip_file() || p.spider_file()))
        p.bind_member(std::move(owner));
    p.work_time_ms_ = std::max(p.work_time_ms_, j.value("workTimeMs", std::int64_t{}));
    if (j.contains("referenceMedia")) {
        p.media_.restore(j.at("referenceMedia").get_binary(), j.value("mediaDirty", true));
        out.recovered = true;
    }
    p.options_ = opts;
    if (source.empty() || p.cut_name_.empty())
        p.cut_name_ = j.at("name").get<std::string>();
    const bool package_changed =
        package && (j.value("packageConflict", false) || !p.package_ || j.at("packageStamp") != stamp(source));
    auto resolve_path = [&](const std::string& name) {
        if (!package || name.empty())
            return local_path(name);
        if (name.find('\0') != name.npos)
            throw std::runtime_error("session.unreadable");
        auto path = path_of(name);
        if (path.has_root_path() || path != path.lexically_normal() || *path.begin() == ".." || path == ".")
            throw std::runtime_error("session.unreadable");
        if (!p.package_)
            return fs::path{};
        return (p.root_ / path).lexically_normal();
    };
    std::map<DrawingId, DrawingId> ids;
    std::size_t clip_index = 0;
    for (const auto& row : j.at("art")) {
        const auto path = resolve_path(row.at("path").get<std::string>());
        const bool changed = row.value("conflict", false) ||
                             (package ? package_changed : (!path.empty() && row.at("stamp") != stamp(path)));
        out.external_change |= changed;
        auto it = path.empty()
                      ? p.drawings_.end()
                      : std::ranges::find_if(p.drawings_, [&](const Drawing& d) { return d.document->path == path; });
        if (embedded && !recover_clip && clip_index < p.drawings_.size())
            it = p.drawings_.begin() + clip_index++;
        if (row.value("rootPicture", false) && (!changed || !row.contains("native"))) {
            if (auto item = p.root_picture(path)) {
                auto single = Project::read_root_picture(*item, p.options_);
                if (!single.sheet()) {
                    auto id = p.attach_root_picture(std::move(single));
                    it = std::ranges::find(p.drawings_, id, &Drawing::id);
                } else
                    continue;
            } else if (!row.contains("native"))
                continue;
        }
        if (row.contains("native")) {
            auto data = decode_cel(row.at("native").get_binary());
            Project::prepare_drawing(data);
            if (row.contains("pluginObjects")) {
                const auto& table = row.at("pluginObjects").get_binary();
                if (table.size() > media::spider::object_table_limit)
                    throw std::invalid_argument("session.unreadable");
                media::spider::restore_objects(data, {table.begin(), table.end()});
            }
            if (row.contains("ink") && !brush::attach_ink(data, row.at("ink").get_binary()))
                throw std::runtime_error("brush.stale");
            lettering::prepare(data, p.encoding());
            out.recovered = true;
            // A local recovery is not the on-disk save baseline. A newer
            // external change must never be replaced on the next autosave.
            if (it != p.drawings_.end() && !changed) {
                if (row.value("pictureEdit", false) && it->reference_only && !p.edit_picture(it->id))
                    throw std::runtime_error("session.unreadable");
                data.original = it->document->data.original;
                data.original_content = it->document->data.original_content;
                it->document = std::make_shared<Document>(std::move(data));
                it->document->path = path;
                it->document->mark_recovered();
            } else {
                p.append(std::move(data), {}, row.at("name").get<std::string>());
                it = std::prev(p.drawings_.end());
                if (row.at("dirty").get<bool>() || !path.empty())
                    it->document->mark_recovered();
                it->pending_registration = row.at("registration").get<bool>();
                if (changed)
                    it->name = "Recovered-" + it->name;
            }
        } else if (it == p.drawings_.end() && !path.empty() && fs::is_regular_file(path) &&
                   !row.at("reference").get<bool>()) {
            p.append(decode_cel(read_file(path)), path, utf8(path.filename()));
            cut_io::load_ink(p.drawings_.back(), p.encoding());
            it = std::prev(p.drawings_.end());
        }
        if (it == p.drawings_.end())
            continue;
        if (row.contains("native") || p.source_.empty()) {
            it->track = row.at("track").get<std::string>();
            it->number = row.at("number").get<std::string>();
            it->position = row.at("position").get<std::int32_t>();
            it->clip_name = row.value("clipName", "");
            it->clip_track = row.value("clipTrack", "");
            it->stationary = row.value("stationary", false);
            if (row.contains("looseParent"))
                it->loose_parent = row.at("looseParent").get<StageId>();
            auto b = row.at("bank").get<int>();
            if (b == 0 || b == 1)
                it->bank = ScoreBank(b);
        }
        if (rebound && row.contains("csp")) {
            const auto links = row.at("csp").get<std::vector<media::ClipAddress>>();
            const auto& layers = it->document->data.layers;
            if (links.size() != layers.size())
                throw std::runtime_error("session.unreadable");
            for (std::size_t i = 0; i < links.size(); ++i) {
                if (!links[i][0])
                    continue;
                auto entry = published.extract(links[i]);
                if (entry.empty())
                    throw std::runtime_error("session.unreadable");
                rebound->art.emplace(layers[i].common.runtime_identity, std::move(entry.mapped()));
            }
            if (row.contains("cspPlanes"))
                for (auto& binding : row.at("cspPlanes")) {
                    auto [i, j, where] = binding.get<std::tuple<std::size_t, std::size_t, media::ClipAddress>>();
                    auto entry = published.extract(where);
                    if (entry.empty() || i >= layers.size() || j >= layers[i].planes.size())
                        throw std::runtime_error("session.unreadable");
                    auto& l = layers[i];
                    auto& p = l.planes[j];
                    // Raster linework is decoded from the CSP layer as ordinary pixels.
                    // Re-encode the live DGA source instead of treating those pixels as the live baseline.
                    if (entry.mapped().saved.family != l.family) {
                        entry.mapped().saved.family = l.family;
                        entry.mapped().saved.planes.clear();
                    }
                    rebound->art.emplace(p.common.runtime_identity, std::move(entry.mapped()));
                }
            if (row.contains("cspExtra"))
                for (auto& binding : row.at("cspExtra")) {
                    auto [i, j, n, where] = binding.get<media::ClipLayout::DuplicateAddress>();
                    auto entry = published.extract(where);
                    if (entry.empty() || i >= layers.size() || j > layers[i].planes.size() || !n)
                        throw std::runtime_error("session.unreadable");
                    const auto& owner = layers[i];
                    const auto source =
                        j ? owner.planes.at(j - 1).common.runtime_identity : owner.common.runtime_identity;
                    const auto alias = next_element_identity();
                    rebound->duplicates.emplace(std::pair{source, n}, alias);
                    rebound->art.emplace(alias, std::move(entry.mapped()));
                }
        }
        auto old = row.at("id").get<DrawingId>();
        ids.emplace(old, it->id);
        if (row.at("closed").get<bool>())
            v.closed.insert(it->id);
        if (old == j.at("active").get<DrawingId>())
            out.active = it->id;
    }
    if (!published.empty())
        p.clip_copy_required_ = true;
    auto path = resolve_path(j.at("sheetFile").get<std::string>());
    const bool moved = j.value("sheetConflict", false) ||
                       (package ? package_changed : (!path.empty() && j.at("sheetStamp") != stamp(path)));
    out.external_change |= moved;
    if (j.contains("sheetData")) {
        auto bytes = j.at("sheetData").get_binary();
        out.recovered = true;
        if (!moved && !path.empty())
            p.set_sheet(ScoreDocument::open_bytes(path, bytes));
        else {
            p.set_sheet(decode_score(bytes));
            if (moved) {
                p.sheet_path_.clear();
                p.original_sheet_.clear();
                p.working_cut_ = false;
            }
        }
        if (j.at("sheetDirty").get<bool>())
            p.sheet()->mark_recovered();
        if (opts.history_depth)
            p.sheet()->set_history_limit(*opts.history_depth);
    }
    if (p.package_ && out.external_change && out.recovered)
        p.package_->detach();
    if (p.sheet() && j.contains("timelines") && j.contains("sheetData"))
        p.restore_timelines(j.at("timelines").get_binary(), true);
    else if (const auto index = j.value("page", std::size_t{}); index < p.timeline_count())
        p.select_timeline(index);
    if (!p.sheet() && !p.drawings_.empty() && !j.value("standalone", false))
        p.build_sequence_sheet();
    if (p.drawings_.empty() && !p.sheet())
        throw std::runtime_error("session.missing");
    if (auto it = j.find("icc"); it != j.end()) {
        auto& c = out.profile;
        c.working = it->at("working").get_binary();
        c.proof = it->at("proof").get_binary();
        c.intent = RenderingIntent(std::clamp(it->at("intent").get<int>(), 0, 3));
        c.preview = it->at("preview").get<bool>();
        c.compensate_black = it->at("compensation").get<bool>();
        validate_profile(c);
        if (recover_clip)
            p.metadata_.color_ = c;
    } else
        out.profile = p.metadata_.color();
    for (auto& link : j.at("links")) {
        const auto linked = link.at(4).get<DrawingId>();
        auto found = ids.find(linked);
        if (linked && found == ids.end())
            continue;
        Project::Binding b{link.at(0).get<bool>() ? ScoreBank::Primary : ScoreBank::Derived,
                           link.at(1).get<std::size_t>(), link.at(2).get<std::string>(), link.at(3).get<std::string>()};
        p.mappings_[std::move(b)] = linked ? std::optional{found->second} : std::nullopt;
    }
    if (auto w = j.find("workFile"); w != j.end()) {
        try {
            auto linked = resolve_path(w->get<std::string>());
            if (!linked.empty() && linked != p.production_path_) {
                if (!fs::is_regular_file(fs::symlink_status(linked)))
                    throw std::runtime_error("session.missing");
                p.attach_production(linked);
            }
        } catch (const std::exception& e) {
            p.production_notice_ = e.what();
        }
    }
    if (j.contains("lightTable")) {
        std::map<std::string, DrawingId> lookup;
        for (auto [old, current] : ids)
            lookup.emplace("film/" + std::to_string(old), current);
        auto light = light_archive::read(j);
        p.restore_light(light, std::move(lookup));
    } else if (j.contains("tableOpacity") || j.contains("light")) {
        p.manual_.clear();
        p.local_.clear();
        p.table_opacity_ = std::min(100u, j.value("tableOpacity", 100u));
        p.follow_ = j.value("followOriginal", false);
        if (auto it = j.find("light"); it != j.end())
            for (auto& raw : *it) {
                auto owner = raw.at("owner").get<DrawingId>(), ref = raw.at("ref").get<DrawingId>();
                if (!ids.contains(ref) || (owner && !ids.contains(owner)))
                    continue;
                auto& list = owner ? p.local_[ids.at(owner)] : p.manual_;
                auto opacity = raw.at("opacity").get<unsigned>();
                if (opacity > 100 || owner == ref)
                    continue;
                list.push_back({ids.at(ref), opacity, owner && p.follow_ && raw.value("tracked", false),
                                raw.value("visible", true), owner ? ReferenceScope::Drawing : ReferenceScope::Shared});
                auto& r = list.back();
                r.registration = p.allocate_registration();
                // Older sessions registered automatic originals at 100%. Keep
                // non-default values as deliberate edits when upgrading.
                r.follow_opacity_override = r.tracked && raw.value("opacityOverride", opacity != 100);
                if (auto value = raw.find("transform"); value != raw.end()) {
                    r.pose = {value->at(0).get<double>(), value->at(1).get<double>(), value->at(2).get<double>(),
                              value->at(3).get<double>()};
                    (void)r.pose.inverse();
                }
                if (auto matrix = raw.find("projection"); matrix != raw.end()) {
                    if (!matrix->is_array() || matrix->size() != 9)
                        throw std::invalid_argument("transform.invalid");
                    r.warp.m = matrix->get<std::array<double, 9>>();
                    (void)r.matrix().inverse();
                }
                r.flip_x = raw.value("flipX", false);
                r.flip_y = raw.value("flipY", false);
                r.mode = PreviewReferenceMode(std::clamp(raw.value("mode", 0), 0, 2));
                r.tint = raw.value("tint", 0u) & 0xffffffu;
            }
    }
    if (auto it = j.find("playback"); it != j.end() && p.sheet()) {
        auto& sheet = p.sheet()->data();
        for (auto& item : *it) {
            auto slot = item.at("slot").get<std::size_t>();
            PlaybackPreset preset;
            preset.first = item.at("first").get<std::size_t>();
            preset.last = item.at("last").get<std::size_t>();
            preset.loop = item.at("loop").get<bool>();
            if (slot >= v.playback.size() || preset.first > preset.last ||
                preset.last >= std::size_t(sheet.general.frame_count))
                continue;
            for (auto& row : item.at("tracks")) {
                auto bank = row.at(0).get<bool>() ? ScoreBank::Primary : ScoreBank::Derived;
                auto index = row.at(1).get<std::size_t>();
                if (index >= layers(sheet, bank).size()) {
                    preset.tracks.clear();
                    break;
                }
                preset.tracks.emplace_back(bank, index);
            }
            if (!preset.tracks.empty())
                v.playback[slot] = std::move(preset);
        }
    }
    if (auto it = j.find("windows"); it != j.end()) {
        for (auto& item : *it) {
            StoredView window;
            window.id = item.at("id").get<std::uint64_t>();
            if (auto found = ids.find(item.at("drawing").get<DrawingId>()); found != ids.end())
                window.drawing = found->second;
            window.bank = item.at("primary").get<bool>() ? ScoreBank::Primary : ScoreBank::Derived;
            window.track = item.at("track").get<std::size_t>();
            window.frame = item.at("frame").get<std::size_t>();
            window.left = item.at("left").get<std::size_t>();
            window.top = item.at("top").get<std::size_t>();
            window.zoom = item.at("zoom").get<double>();
            window.angle = item.at("angle").get<double>();
            window.x = item.at("x").get<float>();
            window.y = item.at("y").get<float>();
            if (!std::isfinite(window.zoom) || window.zoom <= 0 || !std::isfinite(window.angle) ||
                !std::isfinite(window.x) || !std::isfinite(window.y))
                throw std::invalid_argument("session.unreadable");
            window.flip_x = item.at("flipX").get<bool>();
            window.flip_y = item.at("flipY").get<bool>();
            window.hidden = item.at("hidden").get<bool>();
            window.active = item.at("active").get<bool>();
            window.unbound = item.at("unbound").get<bool>();
            window.sheet = item.at("sheet").get<bool>();
            v.windows.push_back(window);
        }
    }
    v.bank = j.at("primary").get<bool>() ? ScoreBank::Primary : ScoreBank::Derived;
    v.track = j.at("track").get<std::size_t>();
    v.frame = j.at("frame").get<std::size_t>();
    v.zoom = j.at("zoom").get<double>();
    v.angle = j.at("angle").get<double>();
    v.x = j.at("panX").get<float>();
    v.y = j.at("panY").get<float>();
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.angle) || !std::isfinite(v.zoom) || v.zoom <= 0)
        throw std::invalid_argument("session.unreadable");
    v.flip_x = j.at("flipX").get<bool>();
    v.flip_y = j.at("flipY").get<bool>();
    v.unbound = j.at("unbound").get<bool>();
    v.sheet = j.at("sheetView").get<bool>();
    v.hidden = j.at("hidden").get<bool>();
    v.tool = j.at("tool").get<std::string>();
    v.subtool = j.at("subtool").get<std::string>();
    if (const auto id = j.value("recording", std::string{});
        id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos)
        v.local_recording = id;
    return out;
}
}  // namespace retas::studio
