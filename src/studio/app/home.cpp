#include "app.hpp"
#include "studio_design.hpp"
#include "../strict_json.hpp"
#include "../project/save_location.hpp"
#include "../project/package.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace retas::studio {
namespace {
using exchange::Json;
using ui::Align;
using ui::Color;
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
// Read just the project identity at the start of a checkpoint. An unsaved
// session can have large native drawing blobs after these header fields.
struct Header final : nlohmann::json_sax<Json> {
    std::string current, source;
    std::vector<std::string> projects;
    bool key(string_t& value) override {
        current = value;
        return value != "art" && value != "sheetData";
    }
    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, const string_t&) override { return true; }
    bool string(string_t& value) override {
        if (current == "source") {
            source = value;
            return false;
        }
        if (current == "projects" && value.size() == 32 && value.find_first_not_of("0123456789abcdef") == value.npos)
            projects.push_back(value);
        return true;
    }
    bool binary(binary_t&) override { return false; }
    bool start_object(std::size_t) override { return true; }
    bool end_object() override { return true; }
    bool start_array(std::size_t) override { return true; }
    bool end_array() override { return true; }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }
    explicit Header(const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        if (input)
            Json::sax_parse(input, this, Json::input_format_t::msgpack);
    }
};
#ifdef __APPLE__
// A sandbox may be reported as /private/var/... by the file provider and
// /var/... by HOME. Never persist the container UUID for a local document.
fs::path apple_container_path(fs::path path) {
    auto value = utf8(path);
    return value.starts_with("/private/var/") ? path_of(value.substr(8)) : path;
}
#endif
template <class List> auto recent_entry(List& list, const fs::path& path) {
#ifdef __APPLE__
    const auto key = apple_container_path(path);
    return std::ranges::find_if(list,
                                [&](const RecentProject& item) { return apple_container_path(item.path) == key; });
#else
    return std::ranges::find(list, path, &RecentProject::path);
#endif
}
fs::path local_path(const std::string& s) {
    if (s.empty() || s.find('\0') != s.npos)
        return {};
#ifdef RETAS_MOBILE
    if (auto root = std::getenv("HOME"); root && s.starts_with("~/")) {
        const auto relative = path_of(s.substr(2));
        if (relative.empty() || relative.is_absolute() || relative.lexically_normal() != relative ||
            *relative.begin() == "..")
            return {};
        return fs::path(root) / relative;
    }
#endif
    auto f = path_of(s);
    if (!f.is_absolute() || f.lexically_normal() != f)
        return {};
    return f;
}
std::string portable_path(const fs::path& file) {
#ifdef RETAS_MOBILE
    if (auto root = std::getenv("HOME"); root) {
#ifdef __APPLE__
        auto relative = apple_container_path(file).lexically_relative(apple_container_path(root));
#else
        auto relative = file.lexically_relative(root);
#endif
        if (!relative.empty() && *relative.begin() != "..")
            return "~/" + utf8(relative);
    }
#endif
    return utf8(file);
}
std::string display_folder(const fs::path& file) {
#ifdef RETAS_MOBILE
    const auto name = portable_path(file.parent_path());
    if (name == "~/Documents")
        return tr("home.local");
    constexpr std::string_view prefix = "~/Documents/";
    if (name.starts_with(prefix))
        return tr("home.local") + " / " + name.substr(prefix.size());
    auto parent = file.parent_path();
    if (parent.filename() == "Documents")
        parent = parent.parent_path();
    return utf8(parent.filename());
#else
    return utf8(file.parent_path());
#endif
}
// Optional, local-only preview data. A malformed row must not hide the
// associated project, its file-provider grant or independent track settings.
TrackMix read_track_mix(const Json& values) {
    TrackMix result;
    for (const auto& item : values) {
        if (!item.is_object())
            continue;
        auto number = [&](std::string_view key, unsigned limit) {
            auto it = item.find(key);
            return it != item.end() && it->is_number_unsigned() && it->get<std::uint64_t>() <= limit;
        };
        auto name = item.find("track");
        if (name == item.end() || !name->is_binary() || !item.contains("primary") || !item.at("primary").is_boolean() ||
            !number("order", score_max_layers - 1) || !number("percent", 100) ||
            !number("mode", unsigned(PreviewReferenceMode::Halftone)))
            continue;
        const auto& bytes = name->get_binary();
        TrackKey key{item.at("primary").get<bool>() ? ScoreBank::Primary : ScoreBank::Derived,
                     Bytes(bytes.begin(), bytes.end()), item.at("order").get<std::size_t>()};
        if (number("timeline", 255))
            key.timeline = item.at("timeline").get<std::size_t>();
        if (auto video = item.find("media"); video != item.end() && video->is_number_unsigned())
            key.media = video->get<std::uint64_t>();
        if (auto stage = item.find("stage"); stage != item.end() && stage->is_number_unsigned())
            key.stage = stage->get<std::uint64_t>();
        TrackAppearance style;
        if (number("position", 1000000))
            style.position = item.at("position").get<unsigned>();
        style.opacity = item.at("percent").get<unsigned>();
        style.mode = PreviewReferenceMode(item.at("mode").get<unsigned>());
        if (auto flag = item.find("show"); flag != item.end() && flag->is_boolean())
            style.visible = flag->get<bool>();
        if (number("tint", 0xffffff))
            style.tint = item.at("tint").get<unsigned>();
        result.emplace(std::move(key), style);
    }
    return result;
}
Json write_track_mix(const TrackMix& settings) {
    Json items = Json::array();
    for (const auto& [key, style] : settings) {
        Json row = {{"primary", key.bank == ScoreBank::Primary},
                    {"track", Json::binary(std::vector<std::uint8_t>(key.name.begin(), key.name.end()))},
                    {"order", key.occurrence},
                    {"percent", style.opacity},
                    {"mode", unsigned(style.mode)}};
        if (key.timeline)
            row["timeline"] = key.timeline;
        if (key.media)
            row["media"] = *key.media;
        if (key.stage)
            row["stage"] = *key.stage;
        if (style.position)
            row["position"] = *style.position;
        if (style.visible)
            row["show"] = *style.visible;
        if (style.tint)
            row["tint"] = *style.tint;
        items.push_back(std::move(row));
    }
    return items;
}
const fs::path& recent_path(const Project& project) {
    return project.source_path().empty() ? project.import_origin() : project.source_path();
}
std::string member_name(const Project& project, const Drawing& drawing) {
    if (project.root().empty() || drawing.document->path.empty() || drawing.relocating)
        return {};
    const auto name = drawing.document->path.lexically_relative(project.root());
    return name.empty() || name.has_root_path() || *name.begin() == ".." ? std::string{} : utf8(name);
}
std::optional<RecentDrawing> current_drawing(const App& state) {
    const auto& p = state.project;
    if (!p.active_id() || p.blank() || state.motion || state.playing || state.in_light_page())
        return {};
    const auto& d = p.active();
    if (d.pinned || d.name.empty())
        return {};
    bool both = state.both_banks;
    if (state.temporary_timing && state.temporary_timing->project == state.project_serial)
        both = state.temporary_timing->both;
    else if (state.timing_edit_start && state.timing_edit_start->view.project == state.project_serial)
        both = state.timing_edit_start->view.both;
    return RecentDrawing{member_name(p, d),
                         d.name,
                         d.track,
                         d.bank ? int(*d.bank) : -1,
                         state.track,
                         state.frame,
                         state.bank == ScoreBank::Primary,
                         state.unbound || state.draft_row.has_value(),
                         state.draft_row,
                         p.timeline_count() > 1 ? std::optional{p.current_timeline()} : std::nullopt,
                         both};
}
std::optional<RecentDrawing> read_drawing(const Json& item) {
    try {
        const auto& row = item.at("lastDrawing");
        RecentDrawing d{row.at("member").get<std::string>(), row.at("name").get<std::string>(),
                        row.at("track").get<std::string>()};
        if (!row.at("bank").is_number_integer() || !row.at("frame").is_number_unsigned() ||
            !row.at("column").is_number_unsigned())
            return {};
        const auto bank = row.at("bank").get<std::int64_t>();
        if (bank < -1 || bank > 1 || d.name.empty() || d.name.find('\0') != d.name.npos ||
            d.member.find('\0') != d.member.npos)
            return {};
        d.bank = int(bank);
        d.column = row.at("column").get<std::size_t>();
        d.frame = row.at("frame").get<std::size_t>();
        d.primary = row.value("primary", false);
        d.unbound = row.value("unbound", false);
        d.both_banks = row.value("bothBanks", false);
        if (auto it = row.find("draft"); it != row.end() && it->is_number_unsigned())
            d.draft = it->get<std::size_t>();
        if (auto it = row.find("timeline"); it != row.end() && it->is_number_unsigned())
            d.timeline = it->get<std::size_t>();
        return d;
    } catch (const Json::exception&) {
        return {};
    }
}
// A pre-bookmark installation may already have an active film in its
// recovery index. Limit this optional import to small local indexes. Do
// not open the project or decode any drawing on the welcome screen.
void migrate_last_drawing(std::vector<RecentProject>& list, const fs::path& session) {
    if (list.empty() || session.empty() || std::ranges::all_of(list, [](const auto& e) { return bool(e.drawing); }))
        return;
    try {
        if (!fs::is_regular_file(fs::symlink_status(session)) || fs::file_size(session) > (8u << 20))
            return;
        const auto index = Json::from_msgpack(read_file(session));
        const auto path = local_path(index.at("source").get<std::string>());
        auto it = recent_entry(list, path);
        if (it == list.end() || it->drawing || index.value("hidden", false))
            return;
        const auto active = index.at("active").get<DrawingId>();
        for (const auto& art : index.at("art")) {
            if (art.at("id").get<DrawingId>() != active || art.value("closed", false))
                continue;
            RecentDrawing d;
            d.name = art.at("name").get<std::string>();
            d.track = art.at("track").get<std::string>();
            d.bank = art.at("bank").get<int>();
            d.column = index.at("track").get<std::size_t>();
            d.frame = index.at("frame").get<std::size_t>();
            d.primary = index.at("primary").get<bool>();
            d.unbound = index.at("unbound").get<bool>();
            if (!d.name.empty() && d.bank >= -1 && d.bank <= 1)
                it->drawing = std::move(d);
            break;
        }
    } catch (const std::exception&) {
        // A missing or partial recovery must not hide a recent project.
    }
}
std::vector<RecentProject> read_home(const fs::path& path, const fs::path& restore) {
    std::vector<RecentProject> recent;
    if (fs::is_regular_file(fs::symlink_status(path))) {
        auto root = Json::from_msgpack(read_file(path));
        for (const auto& item : root.at("recent")) {
            auto file = local_path(item.at("file").get<std::string>());
            if (file.empty())
                continue;
            RecentProject entry{file, item.value("name", ""), item.value("detail", "")};
            if (auto id = item.find("identity"); id != item.end() && id->is_array() && id->size() == 4 &&
                                                 (*id)[0].is_number_unsigned() && (*id)[1].is_number_unsigned() &&
                                                 (*id)[2].is_number_unsigned() && (*id)[3].is_boolean())
                entry.identity = {(*id)[0].get<std::uint64_t>(), (*id)[1].get<std::uint64_t>(),
                                  (*id)[2].get<std::uint64_t>(), (*id)[3].get<bool>()};
            if (item.contains("lastDrawing"))
                entry.drawing = read_drawing(item);
            if (auto rows = item.find("trackPreview"); rows != item.end() && rows->is_array())
                entry.preview = read_track_mix(*rows);
            if (auto row = item.find("playback"); row != item.end() && row->is_object()) {
                try {
                    PlaybackSettings play;
                    play.first = row->at("first").get<std::size_t>();
                    play.last = row->at("last").get<std::size_t>();
                    play.loop = row->at("loop").get<bool>();
                    play.visible = row->at("visible").get<bool>();
                    const auto mode = row->at("mode").get<unsigned>();
                    play.mode = MotionSelection::Mode(mode);
                    auto& tracks = row->at("tracks");
                    if (mode <= unsigned(MotionSelection::Mode::Custom) && play.first <= play.last &&
                        tracks.is_array() && tracks.size() <= 2 * score_max_layers) {
                        for (auto& track : tracks)
                            play.custom.emplace(track.at(0).get<bool>() ? ScoreBank::Primary : ScoreBank::Derived,
                                                track.at(1).get<std::size_t>());
                        entry.playback = std::move(play);
                    }
                } catch (const Json::exception&) {
                    // An invalid optional range does not invalidate the recent project.
                }
            }
            entry.frames = item.value("frames", 0u);
            if (item.contains("bookmark")) {
                const auto& saved = item.at("bookmark").get_binary();
                entry.bookmark.assign(saved.begin(), saved.end());
            }
            if (item.contains("image")) {
                const auto& b = item.at("image").get_binary();
                const auto w = item.at("width").get<unsigned>(), h = item.at("height").get<unsigned>();
                if (w && h && b.size() % 4 == 0 && std::uint64_t(w) * h == b.size() / 4) {
                    auto img = std::make_shared<ui::Image>(w, h);
                    img->color_space = 1;
                    std::ranges::copy(b, img->rgba.begin());
                    entry.image = std::move(img);
                }
            }
            recent.push_back(std::move(entry));
        }
    } else if (!restore.empty()) {
        auto add = [&](const Header& header) {
            auto path = local_path(header.source);
            if (!path.empty() && recent_entry(recent, path) == recent.end())
                recent.push_back({path, utf8(path.filename())});
        };
        Header index(restore);
        add(index);
        auto folder = restore;
        folder += ".projects";
        if (!fs::is_symlink(folder))
            for (auto& entry : index.projects)
                add(Header(folder / (entry + ".msgpack")));
    }
    migrate_last_drawing(recent, restore);
    // Upgrade path-only histories while their original files are still
    // reachable. A disconnected network share must not delay startup.
    const volume_detail::SaveLocations volumes;
    for (auto& item : recent)
        if (!item.identity && !volumes.remote(item.path)) {
            item.identity = recent_identity(item.path);
            if (item.identity && item.bookmark.empty())
                item.bookmark = media::bookmark(item.path);
            item.attached = bool(item.identity);
        }
    return recent;
}
void save_home(const fs::path& file, const std::vector<RecentProject>& list) {
    Json rows = Json::array();
    for (auto& recent : list) {
        Json item = {{"file", portable_path(recent.path)}, {"name", recent.name}, {"detail", recent.detail}};
        if (const auto& id = recent.identity)
            item["identity"] = {id.volume, id.file, id.created, id.directory};
        if (recent.preview && !recent.preview->empty())
            item["trackPreview"] = write_track_mix(*recent.preview);
        if (const auto& play = recent.playback) {
            auto tracks = Json::array();
            for (auto [bank, index] : play->custom)
                tracks.push_back({bank == ScoreBank::Primary, index});
            item["playback"] = {{"first", play->first}, {"last", play->last},           {"visible", play->visible},
                                {"loop", play->loop},   {"mode", unsigned(play->mode)}, {"tracks", std::move(tracks)}};
        }
        if (recent.drawing) {
            auto& d = *recent.drawing;
            item["lastDrawing"] = {{"member", d.member},   {"name", d.name},      {"track", d.track},
                                   {"bank", d.bank},       {"column", d.column},  {"frame", d.frame},
                                   {"primary", d.primary}, {"unbound", d.unbound}};
            if (d.draft)
                item["lastDrawing"]["draft"] = *d.draft;
            if (d.timeline)
                item["lastDrawing"]["timeline"] = *d.timeline;
            if (d.both_banks)
                item["lastDrawing"]["bothBanks"] = true;
        }
        if (recent.frames)
            item["frames"] = recent.frames;
        if (!recent.bookmark.empty())
            item["bookmark"] = Json::binary(std::vector<std::uint8_t>(recent.bookmark.begin(), recent.bookmark.end()));
        if (recent.image) {
            item["width"] = recent.image->width;
            item["height"] = recent.image->height;
            item["image"] = Json::binary(recent.image->rgba);
        }
        rows.push_back(std::move(item));
    }
    fs::create_directories(file.parent_path());
    if (fs::is_symlink(file))
        throw std::runtime_error("home.error");
    write_file_atomic(file, Json::to_msgpack({{"version", 1}, {"recent", std::move(rows)}}));
}
}  // namespace
void Home::start(const fs::path& settings, const fs::path& session_path) {
    if (settings.empty())
        return;
    location = settings;
    location.replace_extension(".recent.msgpack");
    session_file = session_path;
    std::error_code ec;
    session = !session_file.empty() && fs::is_regular_file(session_file, ec);
    reading = std::async(std::launch::async, read_home, location, session_file);
}
bool Home::poll() {
    bool changed = false;
    using namespace std::chrono_literals;
    if (reading.valid() && reading.wait_for(0s) == std::future_status::ready) {
        try {
            auto list = reading.get();
            for (auto& item : list) {
                if (std::exchange(item.attached, false))
                    dirty = true;
                auto existing = recent_entry(recent, item.path);
                if (existing == recent.end())
                    recent.push_back(std::move(item));
                else {
                    if (!existing->preview)
                        existing->preview = std::move(item.preview);
                    if (!existing->playback)
                        existing->playback = std::move(item.playback);
                    if (!existing->drawing)
                        existing->drawing = std::move(item.drawing);
                }
            }
        } catch (const std::exception&) {
            read_error = true;
        }
        ready = changed = true;
    }
    if (writing.valid() && writing.wait_for(0s) == std::future_status::ready) {
        try {
            writing.get();
        } catch (const std::exception&) {
            changed = read_error = true;
        }
    }
    if (ready && dirty && !writing.valid() && !read_error) {
        dirty = false;
        writing = std::async(std::launch::async, save_home, location, recent);
    }
    return changed;
}
void Home::flush() {
    if (reading.valid())
        reading.wait();
    if (writing.valid())
        writing.wait();
    poll();
    if (writing.valid())
        writing.wait();
    poll();
}
void Home::remember(RecentProject entry) {
    if (entry.path.empty() || location.empty())
        return;
    if (!entry.identity)
        entry.identity = recent_identity(entry.path);
    if (entry.identity && entry.bookmark.empty())
        entry.bookmark = media::bookmark(entry.path);
    auto found = recent_entry(recent, entry.path);
    if (found == recent.end() && entry.identity)
        found = std::ranges::find(recent, entry.identity, &RecentProject::identity);
    if (found != recent.end()) {
        if (!entry.identity)
            entry.identity = found->identity;
        if (!entry.image)
            entry.image = found->image;
        if (entry.bookmark.empty())
            entry.bookmark = found->bookmark;
        if (!entry.preview)
            entry.preview = std::move(found->preview);
        if (!entry.drawing)
            entry.drawing = std::move(found->drawing);
        if (!entry.playback)
            entry.playback = std::move(found->playback);
        recent.erase(found);
    }
    recent.insert(recent.begin(), std::move(entry));
    dirty = true;
}
const TrackMix& Home::preview(const fs::path& path) const {
    static const TrackMix empty;
    if (path.empty())
        return empty;
    auto found = recent_entry(recent, path);
    return found != recent.end() && found->preview ? *found->preview : empty;
}
void Home::save_preview(const fs::path& path, const TrackMix& mix) {
    if (path.empty() || location.empty())
        return;
    auto found = recent_entry(recent, path);
    if (found != recent.end()) {
        found->preview = mix;
        dirty = true;
    }
}
const PlaybackSettings* Home::playback(const Project& project) const {
    auto found = recent_entry(recent, recent_path(project));
    if (found == recent.end() || !found->playback || !project.sheet())
        return nullptr;
    auto& value = *found->playback;
    const auto& score = project.sheet()->data();
    if (value.last >= std::size_t(score.general.frame_count))
        return nullptr;
    for (auto [bank, index] : value.custom)
        if (index >= layers(score, bank).size())
            return nullptr;
    return &value;
}
void Home::save_playback(const Project& project, const PlaybackSettings& play) {
    if (location.empty() || recent_path(project).empty())
        return;
    auto found = recent_entry(recent, recent_path(project));
    if (found != recent.end()) {
        found->playback = play;
        dirty = true;
    }
}
void Home::remove(const fs::path& path) {
    std::erase_if(recent, [&](auto& e) { return e.path == path; });
    dirty = true;
}
void Home::remember_drawing(const App& state) {
    if (location.empty() || !state.project_serial)
        return;
    auto it = recent_entry(recent, recent_path(state.project));
    if (it == recent.end())
        return;
    auto next = current_drawing(state);
    if (!next || it->drawing == next)
        return;
    it->drawing = std::move(next);
    if (auto view = state.cache.find(state.project.active_id());
        view != state.cache.end() && view->second.thumb && state.project.current(view->second.key))
        it->image = view->second.thumb;
    dirty = true;
}
std::optional<RestoredDrawing> Home::restore_drawing(Project& p) const {
    const auto& path = recent_path(p);
    if (location.empty() || path.empty())
        return {};
    auto it = recent_entry(recent, path);
    if (it == recent.end() || !it->drawing)
        return {};
    const auto& saved = *it->drawing;
    const Drawing* match{};
    for (const auto& d : p.drawings()) {
        if (d.pinned || (d.bank ? int(*d.bank) : -1) != saved.bank)
            continue;
        if (!saved.member.empty()) {
            if (member_name(p, d) != saved.member)
                continue;
        } else if (d.name != saved.name || d.track != saved.track)
            continue;
        if (match)
            return {};
        match = &d;
    }
    if (!match)
        return {};
    if (saved.timeline && *saved.timeline < p.timeline_count())
        p.select_timeline(*saved.timeline);
    RestoredDrawing result{saved.primary ? ScoreBank::Primary : ScoreBank::Derived};
    result.both_banks = saved.both_banks && p.sheet();
    if (auto* sheet = p.sheet()) {
        const auto& rows = layers(sheet->data(), result.bank);
        const bool valid = saved.column < rows.size() && saved.frame < rows[saved.column].cells.size();
        if (valid) {
            result.column = saved.column;
            result.frame = saved.frame;
            if (saved.draft && *saved.draft >= sheet->data().derived_layers.size() &&
                *saved.draft < p.timeline_tracks() && p.displayed(result.bank, *saved.draft, saved.frame) == match->id)
                result.draft = saved.draft;
        }
        if (!saved.unbound && !result.draft) {
            if (valid && p.displayed(result.bank, saved.column, saved.frame) == match->id) {
                p.seek_display(result.bank, saved.column, saved.frame);
                return result;
            }
            // After retiming, find the drawing again instead of opening the
            // new occupant of its old frame.
            if (auto at = p.locate(match->id, result.bank);
                at && p.displayed(at->bank, at->track, at->frame) == match->id) {
                p.seek_display(at->bank, at->track, at->frame);
                return RestoredDrawing{at->bank, at->track, at->frame, false, {}, saved.both_banks};
            }
        }
        // Keep the playhead independent of an unexposed film. Never write
        // a cell or register a new exposure when restoring a view.
        if (!valid) {
            result.column = std::size_t(sheet->data().general.current_layer);
            result.frame = std::size_t(sheet->data().general.current_frame);
        }
        sheet->set_cursor(int(result.frame), int(result.column));
        result.unbound = true;
    }
    p.activate(match->id);
    return result;
}
void App::saved_artwork(ProjectSession& writer, const fs::path& file) {
    auto& p = writer.project;
    const auto& durable = p.member_package_ ? p.member_package_->path() : file;
    // Atomic replacement gives a successful save a new file ID. Refresh
    // only a confirmed write, never a same-name occupant on returning home.
    if (auto it = recent_entry(home.recent, durable); it != home.recent.end()) {
        if (auto now = recent_identity(durable); now && now != it->identity)
            home.relocate(*it, durable);
    }
    auto refresh = [&](ProjectSession& owner) {
        if (!owner.project.root().empty() && media::image_extension(file)) {
            auto rel = file.lexically_relative(owner.project.root());
            if (!rel.empty() && !rel.has_root_path() && *rel.begin() != "..")
                owner.project.note_file(file);
        }
        owner.file_view.dirty = owner.file_view.second.dirty = true;
    };
    refresh(*this);
    for (auto& [_, owner] : parked)
        refresh(owner);
    std::erase_if(browser_images.loaded, [&](const auto& entry) { return entry.first.file == file; });
    if (browser_images.pending.file == file)
        ++browser_images.serial;
    rebuild = true;
}
void App::saved_checkpoint(ProjectSession& writer, const Checkpoint& result) {
    if (result.package || !result.drawings.empty() || result.sheet)
        saved_artwork(writer, writer.project.source_path());
}
void App::remember_recent(bool update_identity) {
    const auto& path = project.source_path().empty() ? project.import_origin() : project.source_path();
    if (path.empty() || project.package_member() || opts.settings.empty() || !opts.capture.empty() || opts.demo)
        return;
    RecentProject item{path, project.cut_name()};
    if (!update_identity) {
        if (auto it = recent_entry(home.recent, path); it != home.recent.end()) {
            item.identity = it->identity;
            item.bookmark = it->bookmark;
        }
    }
    if (item.name.empty())
        item.name = utf8(path.filename());
    if (project.active_id()) {
        auto& base = project.active().document->data.base;
        item.detail = std::to_string(base.width()) + " × " + std::to_string(base.height()) + " px";
        if (auto it = cache.find(project.active_id()); it != cache.end())
            item.image = it->second.thumb;
    }
    if (project.sheet()) {
        item.detail += "    " + frame_rate_text() + " fps";
        item.frames = unsigned(project.frame_count());
    }
    item.preview = track_mix;
    item.drawing = current_drawing(*this);
    home.remember(std::move(item));
}
void Home::relocate(RecentProject& entry, const fs::path& to) {
    if (entry.name == utf8(entry.path.filename()))
        entry.name = utf8(to.filename());
    else if (entry.name == utf8(entry.path.stem()))
        entry.name = utf8(to.stem());
    if (missing == entry.path)
        missing.clear();
    entry.path = to;
    entry.identity = recent_identity(to);
    entry.bookmark = media::bookmark(to);
    dirty = true;
}
void App::open_recent(const fs::path& path) {
    auto it = recent_entry(home.recent, path);
    if (it == home.recent.end() || opening.valid() || home.locating.valid() || dialog || gesture || helper_drag)
        return;
    try {
        // Already open drawings keep their original history even if the
        // backing volume has gone offline. Never re-decode a resident cut.
        if (focus_existing(path, CanvasTarget::Current)) {
            home.visible = false;
            rebuild = true;
            if (project.source_path() == path)
                remember_recent();
            return;
        }
        if (home.missing == path) {
            locate_manually(path, it->identity ? it->identity.directory : !path.has_extension());
            return;
        }
        std::vector<fs::path> nearby;
        for (const auto& row : home.recent)
            if (row.path != path && nearby.size() < 12)
                nearby.push_back(row.path.parent_path());
        home.requested = path;
        home.locating = std::async(std::launch::async, locate_recent, *it, std::move(nearby));
        message(tr("home.locating"));
        rebuild = true;
    } catch (const std::exception&) {
        message(tr("home.unavailable"));
    }
}
void App::poll_recent() {
    if (!home.locating.valid() || home.locating.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    auto old = std::exchange(home.requested, {});
    rebuild = true;
    try {
        auto access = home.locating.get();
        auto it = recent_entry(home.recent, old);
        if (it == home.recent.end() || opening.valid() || dialog || gesture || helper_drag || autosave.quit)
            return;
        auto file = access.file;
        if (file.empty()) {
            home.missing = old;
            message(tr("home.missing"));
            return;
        }
        if (access.scope && std::ranges::find(home.grants, file, &media::Access::file) == home.grants.end())
            home.grants.push_back(std::move(access));
        if (file != old) {
            home.relocate(*it, file);
            std::set<fs::path> seen;
            std::erase_if(home.recent, [&](const auto& row) { return !seen.insert(row.path).second; });
        }
        open(file);
        if (!opening.valid() && !home.visible && project.source_path() == file)
            remember_recent();
    } catch (const std::exception&) {
        home.missing = old;
        message(tr("home.missing"));
    }
}
void App::locate_manually(const fs::path& old, bool directory) {
    dialog = true;
    auto selected = [this, old](std::string name) {
        dialog = false;
        home.missing.clear();
        rebuild = true;
        if (name.empty() || opening.valid() || recent_entry(home.recent, old) == home.recent.end())
            return;
        try {
            auto path = path_of(name);
            open(path);
            if (opening.valid())
                home.relinking = old;
            else if (project.source_path() == path || project.import_origin() == path) {
                home.remove(old);
                remember_recent();
            }
        } catch (const std::exception&) {
            message(tr("home.unavailable"));
        }
    };
    if (directory)
        window->open_folder(std::move(selected));
    else
        window->open_file(std::move(selected));
}
void HomeVersion::hover(bool over) {
    if (hovered == over)
        return;
    hovered = over;
    if (!over)
        dismissed = false;
    last = std::chrono::steady_clock::now();
}
void HomeVersion::toggle() {
    pinned = !pinned;
    // A second click must hide the label even while the mouse is still over it.
    dismissed = hovered && !pinned;
    last = std::chrono::steady_clock::now();
}
bool HomeVersion::advance(Time now, bool reduced_motion) {
    const float goal = visible() ? 1.f : 0.f;
    if (progress == goal)
        return false;
    const float step = reduced_motion ? 1.f : std::chrono::duration<float>(now - last).count() / .18f;
    last = now;
    progress = std::clamp(progress + (goal ? step : -step), 0.f, 1.f);
    return true;
}
void App::show_home() {
    if (gesture || helper_drag || opening.valid() || dialog)
        return;
    if (motion)
        motion_stop();
    clear_cursor();
    liquid.ring.reset();
    liquid.tap.reset();
    liquid.recalled = 0;
    liquid.reveal_contact.reset();
    liquid.menu = false;
    close_popup_panel();
    if (project_serial)
        remember_recent();
    liquid.modifiers = {};
    home.version = {};
    home.visible = true;
    status.clear();
    rebuild = true;
    window->panel_windows({});
    surface_colors.clear();
    if (!project_serial) {
        display = {};
        screen_profile.clear();
        window->set_output_profile({});
    }
    panels.detached.clear();
    window->show_decorations(true);
    liquid.borderless = false;
    last_caption.clear();
    update_caption();
}
void App::continue_project() {
    if (file_view.standalone) {
        show_files(false);
        return;
    }
    if (project_serial) {
        home.visible = false;
        rebuild = true;
        return;
    }
    if (home.session)
        restore_session();
}
void App::home_page(Box b) {
    using namespace ui;
    auto colors = palette(scene().theme());
    const auto layout = design::layout(b.w, b.h);
    const bool narrow = layout.width < design::Width::Expanded;
    const bool portrait = layout.width == design::Width::Compact && !layout.short_window;
    const bool low = layout.short_window;
    const float side = portrait ? b.w : narrow ? 184.f : 232.f;
    const float shelf = portrait ? 323.f : 0.f;
    Widget page{21000, 0, Kind::Canvas, b, -2};
    page.paint = [this, colors, side, shelf](Painter& p, Box r) {
        paint_background(p, scene().viewport(), .35f);
        p.box({r.x, r.y, side, shelf ? shelf : r.h}, colors.panel);
        p.box(shelf ? Box{r.x, r.y + shelf, side, 1} : Box{r.x + side, r.y, 1, r.h}, colors.edge);
    };
    put(std::move(page));
    Widget brand{HomeVersion::brand,
                 0,
                 Kind::Button,
                 {b.x + 15, b.y + (portrait || low ? 10.f : 29.f), std::min(153.f, side - 24), 58}};
    brand.plain = true;
    brand.radius = design::radius.dialog;
    brand.accessible_name = tr("home.version") + " " + studio_version();
    brand.on_event = [this](auto&, Id, const Event& e) {
        if (e.type == Input::Enter || e.type == Input::Leave)
            home.version.hover(e.type == Input::Enter);
        if (e.type == Input::Action)
            home.version.toggle();
    };
    brand.paint = [this, colors, version = "v" + studio_version()](Painter& p, Box r) {
        const Box mark{r.x + 6, r.y + 5, 46, 46};
        p.box(mark, Color::rgb(0x253466), 12, Color::rgb(0x7d92d2), 1);
        glyph(p, mark, Glyph::Pen, Color::rgb(0xd8eaff), 30);
        p.box({mark.x + 33, mark.y + 8, 6, 6}, Color::rgb(0x79e7dd), 3);
        const float t = home.version.progress;
        const float alpha = t * t * (3 - 2 * t);
        p.text({r.x + 63, r.y - 9 * alpha, r.w - 63, r.h}, tr("studio.product"), colors.ink, design::type.display);
        if (alpha > 0) {
            auto ink = colors.secondary;
            ink.a *= alpha;
            p.text({r.x + 64, r.y + 34, r.w - 64, 19}, version, ink, design::type.body.size);
        }
    };
    put(std::move(brand));
    bool idle = !opening.valid() && !home.locating.valid() && !dialog;
    const float top_actions = portrait || low ? 76.f : 112.f;
    const float action_height = (portrait ? shelf : b.h) - top_actions - design::space.small;
    const auto lower = low && chrome::density == design::Density::Regular ? chrome::dense : chrome::controls;
#ifdef RETAS_MOBILE
    constexpr float action_rows = 10;
#else
    constexpr float action_rows = 11;
#endif
    // Let the gaps shrink before the action shelf starts scrolling. A
    // separate system menu row can occupy most of the remaining margin.
    const float gap = low ? std::clamp(action_height / action_rows - lower.button, 0.f, design::space.tight)
                          : design::space.tight;
    const float pitch = portrait ? 48.f : std::clamp(action_height / action_rows, lower.button + gap, 48.f);
    const float action_width =
        side - (pitch * action_rows > action_height && !portrait ? chrome::controls.scroll_hit : 0);
    put({Home::actions, 0, Kind::Group, {b.x, b.y + top_actions, side, action_height}});
    float action_y = 0;
    int slot = 0;
    auto action = [&](Id id, Glyph mark, const char* key, auto run, bool main = false, bool enabled = true) {
        const float cell = (side - 2 * design::space.inset) * .5f;
        Box bounds = portrait ? Box{design::space.inset + slot % 2 * cell, (slot / 2) * pitch,
                                    cell - design::space.tight, chrome::touch.button}
                              : Box{design::space.inset, action_y, action_width - 2 * design::space.inset,
                                    pitch - gap};
        Widget button{id, Home::actions, Kind::Button, bounds};
        button.radius = design::radius.panel;
        button.plain = !main;
        button.selected = main;
        button.enabled = idle && enabled;
        button.tip = button.accessible_name = tr(key);
        button.paint = [colors, key, mark, main, enabled = button.enabled](Painter& p, Box r) {
            auto color = enabled ? (main ? colors.on_accent : colors.ink) : colors.secondary;
            glyph(p, {r.x + 8, r.y, 28, r.h}, mark, color, 19);
            const auto text = tr(key);
            const float width = r.w - 42;
            const float face = design::label_width(text, design::type.label.size) > width ? design::type.caption.size
                                                                                          : design::type.label.size;
            p.text({r.x + 38, r.y, width, r.h}, design::ellipsize(text, width, face), color, face);
        };
        button.on_event = [run](auto&, Id, const auto& e) {
            if (e.type == Input::Action)
                run();
        };
        put(button);
        if (portrait)
            ++slot;
        else
            action_y += pitch;
    };
    if (project_serial)
        action(21005, Glyph::Back, "home.back", [this] { continue_project(); }, true);
    action(21002, Glyph::New, "cut.new", [this] { new_dialog(); }, !project_serial);
    action(21013, Glyph::File, "cut.single", [this] { cut_page(CutPage::Single); });
    action(HomeClipboard, Glyph::PasteImage, "picture.fromClipboard", [this] { new_from_clipboard(); });
    action(21003, Glyph::File, "key_manager.open_file", [this] { pick_file(false); });
#ifdef __ANDROID__
    action(21004, Glyph::Folder, "cut.local", [this] { cut_page(CutPage::Local); });
#else
    action(21004, Glyph::Folder, "layout.open_project_folder", [this] { pick_file(true); });
#endif
    action(HomeFiles, Glyph::Layout, "files.browser", [this] { show_files(); }, false, file_view.pending.empty());
    if (!project_serial)
        action(21005, Glyph::History, "home.resume", [this] { continue_project(); }, false, home.session);
    action(21006, Glyph::Film, "cut.example", [this] { open_project(example_cut()); });
    if (!portrait)
        action_y = std::max(action_y, action_height - (action_rows - 8) * pitch);
#ifndef RETAS_MOBILE
    action(HomePlugins, Glyph::Plugin, "dialogs.extensions", [this] { dispatch_shortcut("EDIT_PLUGIN_MANAGER"); });
#endif
    action(21007, Glyph::Keyboard, "key_manager.shortcuts", [this] { open_shortcuts(); });
    action(21008, Glyph::Settings, "key_manager.settings", [this] { modal_settings = rebuild = true; });
    scene().set_vertical_scroll(Home::actions, portrait ? ((slot + 1) / 2) * pitch : action_y, home.action_scroll,
                                pitch);
    const float margin = narrow ? design::space.gutter : design::space.region;
    const float left = b.x + (portrait ? 0 : side) + margin, right = b.x + b.w - margin;
    float width = right - left;
    label(21009, 0, {left, b.y + (portrait ? shelf + 12 : 37), width, 38}, tr("home.recent"), design::type.title.size);
    if (!portrait)
        label(21010, 0, {left, b.y + 77, width, 22}, tr("home.hint"), design::type.caption.size);
    const float top = portrait ? shelf + 60 : 118;
    Box list{left, b.y + top, width, std::max(50.f, b.h - top - 48)};
    put({21011, 0, Kind::Group, list});
    if (home.recent.empty()) {
        Widget empty{21012, 21011, Kind::Canvas, {0, 0, width, list.h}};
        empty.paint = [this, colors](Painter& p, Box r) {
            auto center = r.y + r.h * .44f;
            glyph(p, {r.x + r.w / 2 - 38, center - 59, 76, 55}, Glyph::Film, colors.secondary, 39);
            p.text({r.x, center + 4, r.w, 30}, tr(home.read_error ? "home.error" : "home.none"), colors.secondary, 14,
                   Align::Center);
        };
        put(empty);
    }
    float y = 0;
    for (auto& item : home.recent) {
        auto path = item.path;
        Widget row{dynamic_id++, 21011, Kind::Button, {0, y, width - 13, 88}};
        row.enabled = idle;
        row.radius = design::radius.panel;
        auto title = item.name;
        const auto leaf = utf8(path.filename());
        const auto ext = ascii_lower(utf8(path.extension()));
        if (ext == ".zip" || ext == ".star" || ext == ".clip" || ext == ".spider")
            title = title == leaf || title == utf8(path.stem()) ? leaf : title + " [" + leaf + "]";
        else if (ext.empty())
            title += "  ·  " + tr("save.folder");
        if (home.missing == path)
            title = tr("home.locate") + "  ·  " + title;
        row.accessible_name = title;
        row.tip = portable_path(path);
#ifdef RETAS_MOBILE
        row.tip = display_folder(path) + " / " + utf8(path.filename());
#endif
        row.paint = [item, title, colors, narrow](Painter& p, Box r) {
            auto box = Box{r.x + 12, r.y + 10, narrow ? 64.f : 100.f, 68.f};
            p.box(box, colors.background, design::radius.control);
            if (item.image)
                p.image(fit(box.inset(1), item.image->width, item.image->height), item.image);
            else
                glyph(p, box, Glyph::Film, colors.accent, 27);
            auto x = box.x + box.w + 16, w = std::max(1.f, r.x + r.w - x - 35);
            p.text({x, r.y + 9, w, 25}, design::ellipsize(title, w, design::type.label.size), colors.ink,
                   design::type.label.size);
            // Show the film identity separately from the editable exposure label.
            auto detail = item.detail;
            if (item.drawing && (item.frames || utf8(item.path.filename()) != item.drawing->name))
                detail = item.drawing->name + (detail.empty() ? std::string{} : "   ·   " + detail);
            if (item.frames)
                detail += "   ·   " + std::to_string(item.frames) + " " + tr("xsheet.frames");
            p.text({x, r.y + 34, w, 20}, detail.empty() ? utf8(item.path.filename()) : detail, colors.secondary,
                   design::type.caption.size);
            p.text({x, r.y + 54, w, 21}, display_folder(item.path), colors.secondary, design::type.micro.size);
        };
        row.on_event = [this, path](auto&, Id, const Event& e) {
            if (e.type != Input::Action)
                return;
            open_recent(path);
        };
        put(std::move(row));
        icon(
            dynamic_id++, 21011, {width - 47, y + 30, 28, 28}, Glyph::Close, tr("home.forget"),
            [this, path] {
                home.remove(path);
                rebuild = true;
            },
            false, idle, 15);
        y += 96;
    }
    scene().set_vertical_scroll(21011, y, home.scroll, 44);
    label(Info, 0, {left, b.y + b.h - 40, width, 26}, status, 12);
}
}  // namespace retas::studio
