#include "retas/studio/media.hpp"
#include "../paths.hpp"
#include "labels.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <limits>

namespace retas::studio {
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
    check(t.opacity >= 0 && t.opacity <= 1);
    check(t.gain >= 0 && t.gain <= 1);
    check(!t.sound_start || (t.info.audio && t.info.video()));
    check(t.view == MediaView::Underlay || t.view == MediaView::Subview);
    for (auto f : {t.x, t.y, t.width, t.height})
        check(std::isfinite(f) && std::abs(f) <= std::numeric_limits<int>::max());
    check((t.width > 0 && t.height > 0) || (t.width == 0 && t.height == 0));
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
        if(t.replaces_sheet_audio)row["sheetAudio"]=true;
        if (t.sound_start)
            row["soundStart"] = *t.sound_start;
        if (recovery && t.embedded && !member_file)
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
        if (t.embedded && !(recovery && row.value("pending", false))) {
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
        if (row.contains("soundStart"))
            t.sound_start = integer(row.at("soundStart"));
        t.visible = row.at("visible").get<bool>();
        t.muted = row.at("muted").get<bool>();
        t.opacity = row.at("opacity").get<double>();
        t.replaces_sheet_audio=row.value("sheetAudio",false);
        t.gain = row.value("gain",1.);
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
} // namespace
bool media_extension(const fs::path& file) {
    auto ext = ascii_lower(utf8(file.extension()));
    constexpr std::string_view formats[] = {".mp4",
                                            ".m4v",
                                            ".mov",
                                            ".avi",
                                            ".webm",
                                            ".mkv",
                                            ".mp3",
                                            ".aac",
                                            ".m4a",
                                            ".wav",
                                            ".wave",
                                            ".aif",
                                            ".aiff",
                                            ".caf",
                                            ".flac",
                                            ".ogg",
                                            ".opus"};
    return std::ranges::find(formats, ext) != std::end(formats);
}
std::optional<double> MediaClip::at(std::size_t frame, unsigned fps, bool audio) const {
    if (!fps || (audio ? (!info.audio || muted) : (!info.video() || !visible)))
        return {};
    return position(frame,fps,audio);
}
std::optional<double> MediaClip::position(std::size_t frame,unsigned fps,bool audio) const {
    if(!fps||(audio?!info.audio:!info.video()))return {};
    auto offset = audio ? sound_start.value_or(start) : start;
    double pos = double(frame) - offset;
    if (pos < 0)
        return {};
    double seconds = (pos + trim) / fps;
    if (seconds >= info.seconds)
        return {};
    return seconds;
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
        for (const auto& t : m.tracks_)
            m.next_ = std::max(m.next_, t.id + 1);
    } catch (const std::exception&) {
        m.error_ = "media.invalid";
    }
    return m;
}
const MediaClip* MediaTimeline::find(std::uint64_t id) const {
    auto it = std::ranges::find(tracks_, id, &MediaClip::id);
    return it == tracks_.end() ? nullptr : &*it;
}
std::uint64_t MediaTimeline::add(MediaClip t) {
    check(error_.empty());
    t.id = next_;
    t.file = fs::absolute(t.file).lexically_normal();
    if (t.name.empty())
        t.name = utf8(t.file.filename());
    validate(t);
    tracks_.push_back(std::move(t));
    ++generation_;
    return next_++;
}
bool MediaTimeline::update(MediaClip t) {
    auto it = std::ranges::find(tracks_, t.id, &MediaClip::id);
    if (it == tracks_.end() || *it == t)
        return false;
    validate(t);
    check(error_.empty());
    *it = std::move(t);
    ++generation_;
    return true;
}
bool MediaTimeline::remove(std::uint64_t id) {
    if (!std::erase_if(tracks_, [&](auto& t) { return t.id == id; }))
        return false;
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
                auto current = find(t.id);
                if (!current || !current->embedded || member(*current) != member(t))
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
        }
    w.bytes = encode(w.tracks, base, false);
    const bool in_place = dir == base;
    storage_detail::write_matching(dir / w.file.filename(),
                                   w.bytes,
                                   in_place && manifest_ == w.file && !original_.empty() ? &original_ : nullptr);
    return w;
}
MediaWrite MediaTimeline::save(const fs::path& sheet) const {
    check(!sheet.empty());
    return stage(sheet.parent_path(), sheet, true);
}
void MediaTimeline::finish(MediaWrite w) {
    if (w.revision < acknowledged_ || w.revision > generation_)
        return;
    // A later drag can change offsets while the original media is being copied.
    // Rebase matching files without acknowledging those later edits.
    for (auto& track : tracks_)
        if (track.embedded) {
            auto it = std::ranges::find(w.tracks, track.id, &MediaClip::id);
            if (it != w.tracks.end() && it->embedded &&
                track.file == w.sources.at(std::size_t(it - w.tracks.begin())) && member(track) == member(*it))
                track.file = it->file;
        }
    acknowledged_ = w.revision;
    manifest_ = std::move(w.file);
    saved_ = std::move(w.tracks);
    original_ = std::move(w.bytes);
}
Bytes MediaTimeline::recovery() const {
    return encode(tracks_, manifest_.parent_path(), true);
}
void MediaTimeline::restore(std::span<const std::uint8_t> data) {
    check(error_.empty());
    tracks_ = decode(data, manifest_.parent_path(), true);
    for (const auto& t : tracks_)
        next_ = std::max(next_, t.id + 1);
    ++generation_;
}
} // namespace retas::studio
