#include "retas/studio/media.hpp"
#include "../paths.hpp"
#include "labels.hpp"
#include "publish_directory.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <map>
#include <limits>

namespace retas::studio {
struct MediaResource {
    cut_io::DirectoryStage directory{fs::temp_directory_path()};
    fs::path path;
};
namespace {
using Json = nlohmann::ordered_json;
void check(bool b) {
    if (!b)
        throw std::invalid_argument("media.invalid");
}
fs::path manifest(fs::path sheet) {
    sheet += ".media.msgpack";
    return sheet;
}
fs::path member(const MediaClip& t) {
    return fs::path("Media") / ("clip-" + std::to_string(t.id) + ascii_lower(utf8(t.file.extension())));
}
bool valid_path(const fs::path& path) {
    auto s = utf8(path);
    return !s.empty() && s.find('\0') == s.npos && !s.starts_with("//") && !s.starts_with("\\\\") &&
           media_extension(path);
}
void validate(const MediaClip& t) {
    check(t.id && t.id != UINT64_MAX && !t.name.empty() && t.name.find('\0') == t.name.npos && valid_path(t.file));
    check(t.info.video() || t.info.audio);
    check((t.info.width == 0) == (t.info.height == 0));
    check(std::isfinite(t.info.seconds) && t.info.seconds > 0 && t.trim >= 0);
    check(t.trim_fraction >= 0 && t.trim_fraction < 1 && std::isfinite(t.duration) && t.duration >= 0);
    check(!t.timeline || *t.timeline < 256);
    check(!t.resource || (t.embedded && t.resource->path == t.file));
    check(t.opacity >= 0 && t.opacity <= 1);
    check(t.gain >= 0 && t.gain <= 1);
    check(!t.sound_start || (t.info.audio && t.info.video()));
    check(t.view == MediaView::Underlay || t.view == MediaView::Subview);
    for (auto f : {t.x, t.y, t.width, t.height})
        check(std::isfinite(f) && std::abs(f) <= std::numeric_limits<int>::max());
    check((t.width > 0 && t.height > 0) || (t.width == 0 && t.height == 0));
    check(t.transform.finite());
    if (t.transform != Homography{})
        (void)t.transform.inverse();
}
Bytes encode(const std::vector<MediaClip>& tracks, const fs::path& root, bool recovery) {
    Json rows = Json::array();
    for (const auto& t : tracks) {
        bool member_file = t.embedded && (!recovery || (!root.empty() && t.file == root / member(t)));
        Json row = {{"id", t.id},
                    {"name", t.name},
                    {"file", utf8(member_file ? member(t).filename() : t.file)},
                    {"embed", t.embedded},
                    {"seconds", t.info.seconds},
                    {"width", t.info.width},
                    {"height", t.info.height},
                    {"audio", t.info.audio},
                    {"start", t.start},
                    {"trim", t.trim},
                    {"visible", t.visible},
                    {"muted", t.muted},
                    {"opacity", t.opacity},
                    {"gain", t.gain},
                    {"subview", t.view == MediaView::Subview},
                    {"rect", {t.x, t.y, t.width, t.height}}};
        if (t.locked)
            row["locked"] = true;
        if (t.replaces_sheet_audio)
            row["sheetAudio"] = true;
        if (t.sound_start)
            row["soundStart"] = *t.sound_start;
        if (t.timeline)
            row["timeline"] = *t.timeline;
        if (t.duration)
            row["duration"] = t.duration;
        if (t.trim_fraction)
            row["trimFraction"] = t.trim_fraction;
        if (t.transform != Homography{})
            row["transform"] = t.transform.m;
        if (recovery && t.resource) {
            row["file"] = utf8(member(t).filename());
            const auto payload = read_file(t.file);
            row["payload"] = Json::binary({payload.begin(), payload.end()});
        } else if (recovery && t.embedded && !member_file)
            row["pending"] = true;
        rows.push_back(std::move(row));
    }
    auto b = Json::to_msgpack({{"version", 1}, {"media", std::move(rows)}});
    return {b.begin(), b.end()};
}
int integer(const Json& value) {
    check(value.is_number_integer());
    if (value.is_number_unsigned())
        check(value.get<std::uint64_t>() <= INT_MAX);
    auto n = value.get<std::int64_t>();
    check(n >= INT_MIN && n <= INT_MAX);
    return int(n);
}
std::vector<MediaClip> decode(std::span<const std::uint8_t> bytes, const fs::path& root, bool recovery) {
    auto json = Json::from_msgpack(bytes.begin(), bytes.end());
    check(json.at("version") == 1 && json.at("media").is_array());
    std::set<std::uint64_t> ids;
    std::vector<MediaClip> tracks;
    for (const auto& row : json.at("media")) {
        MediaClip t;
        check(row.at("id").is_number_unsigned());
        t.id = row.at("id");
        check(ids.insert(t.id).second);
        t.name = row.at("name").get<std::string>();
        t.embedded = row.at("embed").get<bool>();
        t.file = path_of(row.at("file").get<std::string>());
        check(valid_path(t.file));
        if (recovery && row.contains("payload")) {
            check(t.embedded && t.file == member(t).filename());
            t.set_payload(utf8(t.file.extension()), row.at("payload").get_binary());
        } else if (t.embedded && !(recovery && row.value("pending", false))) {
            check(t.file == member(t).filename());
            t.file = root / member(t);
            check(!fs::is_symlink(root / "Media") && !fs::is_symlink(t.file));
        } else {
            // A foreign platform's absolute link is retained for relinking, never
            // interpreted relative to the process working directory.
            auto s = utf8(t.file);
            check(t.file.is_absolute() || s.starts_with('/') ||
                  (s.size() >= 3 && s[1] == ':' && (s[2] == '/' || s[2] == '\\')));
        }
        auto w = integer(row.at("width")), h = integer(row.at("height"));
        check(w >= 0 && h >= 0);
        t.info = {row.at("seconds").get<double>(), unsigned(w), unsigned(h), row.at("audio").get<bool>()};
        t.start = integer(row.at("start"));
        t.trim = integer(row.at("trim"));
        if (row.contains("timeline"))
            t.timeline = std::size_t(integer(row.at("timeline")));
        t.trim_fraction = row.value("trimFraction", 0.);
        t.duration = row.value("duration", 0.);
        if (row.contains("transform"))
            t.transform.m = row.at("transform").get<std::array<double, 9>>();
        if (row.contains("soundStart"))
            t.sound_start = integer(row.at("soundStart"));
        t.visible = row.at("visible").get<bool>();
        t.locked = row.value("locked", false);
        t.muted = row.at("muted").get<bool>();
        t.opacity = row.at("opacity").get<double>();
        t.replaces_sheet_audio = row.value("sheetAudio", false);
        t.gain = row.value("gain", 1.);
        t.view = row.at("subview").get<bool>() ? MediaView::Subview : MediaView::Underlay;
        auto& r = row.at("rect");
        check(r.is_array() && r.size() == 4);
        t.x = r[0];
        t.y = r[1];
        t.width = r[2];
        t.height = r[3];
        validate(t);
        tracks.push_back(std::move(t));
    }
    return tracks;
}
}  // namespace
bool media_extension(const fs::path& file) {
    auto ext = ascii_lower(utf8(file.extension()));
    constexpr std::string_view formats[] = {".mp4", ".m4v",  ".mov", ".avi",  ".webm", ".mkv",  ".mp3", ".aac", ".m4a",
                                            ".wav", ".wave", ".aif", ".aiff", ".caf",  ".flac", ".ogg", ".opus"};
    return std::ranges::find(formats, ext) != std::end(formats);
}
Homography MediaClip::placement(double paper_width, double paper_height) const {
    check(info.video() && paper_width > 0 && paper_height > 0);
    double w = width, h = height, left = x, top = y;
    if (!width) {
        const double scale = std::min(paper_width / info.width, paper_height / info.height);
        w = info.width * scale;
        h = info.height * scale;
        left = (paper_width - w) / 2;
        top = (paper_height - h) / 2;
    }
    return transform * Homography::translate(left, top) * Homography::scale(w, h);
}
void MediaClip::set_payload(std::string_view extension, std::span<const std::uint8_t> data) {
    check(!data.empty() && extension.size() <= 8 && extension.starts_with('.') &&
          extension.substr(1).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
              std::string_view::npos);
    auto name = path_of("source" + std::string(extension));
    check(media_extension(name));
    auto storage = std::make_shared<MediaResource>();
    storage->path = storage->directory.root() / name;
    write_file_atomic(storage->path, data);
    file = storage->path;
    local.reset();
    resource = std::move(storage);
    embedded = true;
}
std::optional<double> MediaClip::at(std::size_t frame, double fps, bool audio) const {
    if (!fps || (audio ? (!info.audio || muted) : (!info.video() || !visible)))
        return {};
    return position(frame, fps, audio);
}
std::optional<double> MediaClip::position(std::size_t frame, double fps, bool audio) const {
    if (!(fps > 0) || !std::isfinite(fps) || (audio ? !info.audio : !info.video()))
        return {};
    auto offset = audio ? sound_start.value_or(start) : start;
    double pos = double(frame) - offset;
    if (pos < 0 || (duration && pos + 1e-8 >= duration * fps))
        return {};
    double seconds = (pos + trim + trim_fraction) / fps;
    if (seconds >= info.seconds)
        return {};
    return seconds;
}
void MediaTimeline::refresh() {
    selected_.clear();
    for (const auto& track : tracks_)
        if (!track.timeline || *track.timeline == page_)
            selected_.push_back(track);
    ++view_revision_;
}
void MediaTimeline::select_timeline(std::size_t page) {
    if (page_ != page) {
        page_ = page;
        refresh();
    }
}
MediaTimeline MediaTimeline::imported(std::vector<MediaClip> tracks, std::size_t page, bool incomplete) {
    MediaTimeline m;
    m.page_ = page;
    m.incomplete_ = incomplete;
    std::set<std::uint64_t> ids;
    for (auto& t : tracks) {
        if (!t.id)
            t.id = m.next_;
        validate(t);
        check(ids.insert(t.id).second);
        m.next_ = std::max(m.next_, t.id + 1);
    }
    m.tracks_ = std::move(tracks);
    m.saved_ = m.tracks_;
    m.refresh();
    return m;
}
MediaTimeline MediaTimeline::read(const fs::path& sheet) {
    MediaTimeline m;
    if (sheet.empty())
        return m;
    m.manifest_ = manifest(sheet);
    try {
        check(!fs::is_symlink(m.manifest_));
        if (!fs::exists(m.manifest_))
            return m;
        check(fs::is_regular_file(m.manifest_));
        m.original_ = read_file(m.manifest_);
        m.tracks_ = decode(m.original_, sheet.parent_path(), false);
        m.saved_ = m.tracks_;
        m.refresh();
        for (const auto& t : m.tracks_)
            m.next_ = std::max(m.next_, t.id + 1);
    } catch (const std::exception&) {
        m.error_ = "media.invalid";
    }
    return m;
}
const MediaClip* MediaTimeline::find(std::uint64_t id) const {
    auto it = std::ranges::find(selected_, id, &MediaClip::id);
    return it == selected_.end() ? nullptr : &*it;
}
std::uint64_t MediaTimeline::add(MediaClip t) {
    check(error_.empty());
    t.id = next_;
    t.file = fs::absolute(t.file).lexically_normal();
    if (t.name.empty())
        t.name = utf8(t.file.filename());
    validate(t);
    tracks_.push_back(std::move(t));
    refresh();
    ++generation_;
    return next_++;
}
bool MediaTimeline::bind_local(const fs::path& source, std::shared_ptr<const PlaybackFile> resolved) {
    bool changed = false;
    for (auto& item : tracks_)
        if (!item.embedded && item.file == source && item.local != resolved) {
            item.local = resolved;
            changed = true;
        }
    if (changed)
        refresh();
    return changed;
}
bool MediaTimeline::update(MediaClip t) {
    auto it = std::ranges::find(tracks_, t.id, &MediaClip::id);
    if (it == tracks_.end() || *it == t)
        return false;
    validate(t);
    check(error_.empty());
    *it = std::move(t);
    refresh();
    ++generation_;
    return true;
}
bool MediaTimeline::remove(std::uint64_t id) {
    if (!std::erase_if(tracks_, [&](auto& t) { return t.id == id; }))
        return false;
    refresh();
    ++generation_;
    return true;
}
MediaWrite MediaTimeline::stage(const fs::path& dir, const fs::path& sheet, bool updating) const {
    check(error_.empty());
    MediaWrite w{generation_, manifest(sheet), tracks_};
    if (tracks_.empty() && saved_.empty() && original_.empty())
        return w;
    auto base = sheet.parent_path();
    for (const auto& track : tracks_)
        w.sources.push_back(track.file);
    if (updating) {
        for (const auto& t : saved_)
            if (t.embedded) {
                auto current = std::ranges::find(tracks_, t.id, &MediaClip::id);
                if (current == tracks_.end() || !current->embedded || member(*current) != member(t))
                    w.removed.push_back(member(t));
            }
    }
    for (auto& t : w.tracks)
        if (t.embedded) {
            auto name = member(t), to = dir / name;
            if (!updating || t.file != base / name) {
                if (!t.file.is_absolute() || !fs::is_regular_file(t.file))
                    throw std::runtime_error("media.missing");
                check(!fs::is_symlink(to.parent_path()));
                fs::create_directories(to.parent_path());
                const auto modified = fs::last_write_time(t.file);
                const auto length = fs::file_size(t.file);
                if (!fs::copy_file(t.file, to) || fs::file_size(to) != length ||
                    fs::last_write_time(t.file) != modified)
                    throw std::runtime_error("media.changed");
            }
            t.file = base / name;
            t.resource.reset();
        }
    w.bytes = encode(w.tracks, base, false);
    const bool in_place = dir == base;
    storage_detail::write_matching(dir / w.file.filename(), w.bytes,
                                   in_place && manifest_ == w.file && !original_.empty() ? &original_ : nullptr);
    return w;
}
MediaWrite MediaTimeline::save(const fs::path& sheet) const {
    check(!sheet.empty());
    return stage(sheet.parent_path(), sheet, true);
}
MediaWrite MediaTimeline::clip_snapshot() const {
    check(error_.empty() && !incomplete_);
    MediaWrite w{generation_, {}, tracks_};
    std::ranges::stable_sort(w.tracks, {}, &MediaClip::timeline);
    std::map<fs::path, MediaClip> copies;
    for (auto& t : w.tracks) {
        w.sources.push_back(t.file);
        if (t.embedded && !t.resource) {
            // Save As may release the STAR package that owned this file.
            // Retain a decoder source independent of that package.
            auto [it, inserted] = copies.try_emplace(t.file);
            if (inserted) {
                if (!t.file.is_absolute() || !fs::is_regular_file(t.file) ||
                    fs::file_size(t.file) > 512ull * 1024 * 1024)
                    throw std::runtime_error("media.missing");
                it->second.set_payload(utf8(t.file.extension()), read_file(t.file));
            }
            t.file = it->second.file;
            t.resource = it->second.resource;
        }
    }
    return w;
}
void MediaTimeline::finish(MediaWrite w) {
    if (w.revision < acknowledged_ || w.revision > generation_)
        return;
    // A later drag can change offsets while the original media is being copied.
    // Rebase matching files without acknowledging those later edits.
    bool changed = false;
    for (auto& track : tracks_)
        if (track.embedded) {
            auto it = std::ranges::find(w.tracks, track.id, &MediaClip::id);
            if (it != w.tracks.end() && it->embedded &&
                track.file == w.sources.at(std::size_t(it - w.tracks.begin())) && member(track) == member(*it)) {
                changed |= track.file != it->file || track.resource != it->resource;
                track.file = it->file;
                track.resource = it->resource;
            }
        }
    if (changed)
        refresh();
    acknowledged_ = w.revision;
    manifest_ = std::move(w.file);
    saved_ = std::move(w.tracks);
    original_ = std::move(w.bytes);
}
Bytes MediaTimeline::recovery() const {
    return encode(tracks_, manifest_.parent_path(), true);
}
void MediaTimeline::restore(std::span<const std::uint8_t> data, bool dirty) {
    check(error_.empty());
    tracks_ = decode(data, manifest_.parent_path(), true);
    for (const auto& t : tracks_)
        next_ = std::max(next_, t.id + 1);
    ++generation_;
    if (!dirty) {
        acknowledged_ = generation_;
        saved_ = tracks_;
    }
    refresh();
}
}  // namespace retas::studio
