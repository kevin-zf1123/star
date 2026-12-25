#include "light_archive.hpp"
#include "../paths.hpp"
#include <cmath>
#include <algorithm>
#include <limits>

namespace retas::studio {
using exchange::Json;
namespace light_archive {
namespace {
constexpr std::array<std::string_view, film_stage_count> roles{"layout",    "key",       "supervisor", "chief",
                                                               "direction", "animation", "cover"};
Json track_key(const FilmTrack& track) {
    return {{"bank", !track.bank                         ? "folder"
                     : *track.bank == ScoreBank::Primary ? "key"
                                                         : "animation"},
            {"name", track.name}};
}
std::optional<FilmTrack> read_track_key(const Json& value) {
    auto bank = value.at("bank").get<std::string>();
    auto name = value.at("name").get<std::string>();
    if (name.empty() || name.size() > 1024 || name.find_first_of("\0\r\n", 0, 3) != name.npos ||
        (bank != "key" && bank != "animation" && bank != "folder"))
        return {};
    return FilmTrack{bank == "folder" ? std::nullopt
                                      : std::optional(bank == "key" ? ScoreBank::Primary : ScoreBank::Derived),
                     std::move(name)};
}
bool relocate(FilmTrack& key, std::optional<FilmTrack>& column, const std::map<FilmTrack, FilmTrack>& moves) {
    auto dest = moves.find(key);
    if (dest == moves.end())
        return false;
    if (!column && key.bank)
        column = key;
    key = dest->second;
    if (column == key)
        column.reset();
    return true;
}
}  // namespace
bool move_tracks(TrackRoles& roles, const std::map<FilmTrack, FilmTrack>& moves) {
    TrackRoles updated;
    bool changed = false;
    for (const auto& [source, prior] : roles) {
        auto key = source;
        auto role = prior;
        changed |= relocate(key, role.source_column, moves);
        if (role.target)
            changed |= relocate(*role.target, role.target_column, moves);
        if (role.target == key || !updated.emplace(key, std::move(role)).second)
            throw std::invalid_argument("files.roleConflict");
    }
    if (changed)
        roles.swap(updated);
    return changed;
}
bool move_tracks(Json& root, const std::map<FilmTrack, FilmTrack>& moves) {
    auto rows = root.find("trackRoles");
    if (moves.empty() || rows == root.end() || !rows->is_array())
        return false;
    bool changed = false;
    std::set<FilmTrack> seen;
    for (auto& row : *rows) {
        // Preserve unrelated fields and move the last saved version separately
        // from any unsaved stage choices in the editor.
        auto move = [&](const char* key, const char* binding) -> std::optional<FilmTrack> {
            if (!row.contains(key))
                return {};
            auto track = read_track_key(row.at(key));
            auto column = row.contains(binding) ? read_track_key(row.at(binding)) : std::nullopt;
            if (track && relocate(*track, column, moves)) {
                row[key] = track_key(*track);
                if (column)
                    row[binding] = track_key(*column);
                else
                    row.erase(binding);
                changed = true;
            }
            return track;
        };
        auto source = move("source", "sourceColumn"), target = move("target", "targetColumn");
        if (source && (source == target || !seen.insert(*source).second))
            throw std::invalid_argument("files.roleConflict");
    }
    return changed;
}
std::string key(const std::filesystem::path& file) {
    auto portable = file.lexically_normal();
    if (portable.empty() || portable.is_absolute() || portable.has_root_name() || *portable.begin() == ".." ||
        portable == ".")
        return {};
    const auto bytes = portable.generic_u8string();
    return "film/" + std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
namespace {
void write_tracks(Json& root, const auto& snapshot) {
    root.erase("editorTracks");
    if (snapshot.protection.sheet || !snapshot.protection.tracks.empty() || !snapshot.drafts.empty()) {
        auto& tracks = root["editorTracks"];
        tracks["locked"] = snapshot.protection.sheet;
        for (auto [bank, t] : snapshot.protection.tracks)
            tracks["protected"].push_back({bank == ScoreBank::Primary, t});
        for (const auto& lane : snapshot.drafts) {
            Json cells = Json::array();
            for (const auto& [at, file] : lane.keys)
                cells.push_back({at, file});
            tracks["drafts"].push_back(
                {{"name", lane.name}, {"visible", lane.visible}, {"locked", lane.locked}, {"cells", std::move(cells)}});
        }
    }
}
void read_tracks(const Json& root, auto& out) {
    if (auto it = root.find("editorTracks"); it != root.end() && it->is_object()) {
        out.protection.sheet = it->contains("locked") && it->at("locked") == true;
        if (auto rows = it->find("protected"); rows != it->end() && rows->is_array())
            for (const auto& value : *rows)
                if (value.is_array() && value.size() == 2 && value[0].is_boolean() && value[1].is_number_unsigned() &&
                    value[1].get<std::uint64_t>() < score_max_layers)
                    out.protection.tracks.emplace(value[0] == true ? ScoreBank::Primary : ScoreBank::Derived,
                                                  value[1].get<std::size_t>());
        if (auto rows = it->find("drafts"); rows != it->end() && rows->is_array())
            for (const auto& value : *rows)
                try {
                    if (out.drafts.size() >= score_max_layers)
                        break;
                    LightSnapshot::Draft lane;
                    lane.name = value.at("name").get<std::string>();
                    if (lane.name.empty() || lane.name.size() > 255 ||
                        lane.name.find_first_of("\0\n\r", 0, 3) != lane.name.npos)
                        continue;
                    lane.visible = value.value("visible", true);
                    lane.locked = value.value("locked", false);
                    const auto& cells = value.at("cells");
                    if (!cells.is_array() || cells.size() > score_max_frames)
                        continue;
                    for (auto& cell : cells) {
                        if (!cell.is_array() || cell.size() != 2 || !cell[0].is_number_unsigned() ||
                            cell[0].get<std::uint64_t>() >= score_max_frames || !cell[1].is_string())
                            continue;
                        auto name = cell[1].get<std::string>();
                        lane.keys.emplace(cell[0].get<std::size_t>(), name.starts_with("film/") ? name : "");
                    }
                    out.drafts.push_back(std::move(lane));
                } catch (const Json::exception&) {
                }
    }
}
}  // namespace
void put(Json& root, const LightSnapshot& snapshot) {
    root.erase("trackRoles");
    for (const auto& [source, role] : snapshot.track_roles) {
        Json row{{"source", track_key(source)},
                 {"stage", roles.at(unsigned(role.stage))},
                 {"match", role.by_number ? "number" : "frame"}};
        if (role.target)
            row["target"] = track_key(*role.target);
        if (role.source_column)
            row["sourceColumn"] = track_key(*role.source_column);
        if (role.target_column)
            row["targetColumn"] = track_key(*role.target_column);
        root["trackRoles"].push_back(std::move(row));
    }
    root.erase("filmVersions");
    for (const auto& binding : snapshot.versions) {
        const auto& record = binding.value;
        root["filmVersions"].push_back({{"id", record.id},
                                        {"owner", binding.owner},
                                        {"image", binding.image},
                                        {"stage", roles.at(unsigned(record.stage))},
                                        {"main", record.primary},
                                        {"done", record.complete},
                                        {"person", record.person},
                                        {"name", record.name}});
    }
    write_tracks(root, snapshot);
    root.erase("inactiveTracks");
    for (const auto& [index, state] : snapshot.inactive) {
        Json page = {{"page", index}};
        write_tracks(page, state);
        if (page.contains("editorTracks"))
            root["inactiveTracks"].push_back(std::move(page));
    }
    auto& v = root["lightTable"];
    if (!v.is_object())
        v = Json::object();
    auto& display = snapshot.version.display;
    v["hidden"] = display.hidden;
    v["throughOnFlip"] = display.show_all;
    v["opacity"] = snapshot.opacity;
    v["follow"] = snapshot.following;
    auto& onions = v["onionSkin"];
    if (!onions.is_object())
        onions = Json::object();
    onions["visible"] = display.onion;
    onions["tint"] = display.color_onion;
    onions["previous"] = display.earlier;
    onions["next"] = display.later;
    onions["offsets"] = display.steps;
    v.erase("workingSheets");
    for (const auto& [owner, page] : snapshot.working)
        v["workingSheets"].push_back({{"owner", owner},
                                      {"above", page.above},
                                      {"visible", page.visible},
                                      {"opacity", page.opacity},
                                      {"half", page.half}});
    auto& rows = v["registrations"] = Json::array();
    for (const auto& item : snapshot.items) {
        const auto& r = item.reference;
        Json row{{"owner", item.owner},
                 {"film", item.file},
                 {"registration", r.registration},
                 {"visible", r.visible},
                 {"opacity", r.opacity},
                 {"mode", unsigned(r.mode)},
                 {"tint", r.tint},
                 {"tracked", r.tracked},
                 {"customFollowOpacity", r.follow_opacity_override},
                 {"flipX", r.flip_x},
                 {"flipY", r.flip_y},
                 {"pose", {r.pose.a, r.pose.b, r.pose.x, r.pose.y}}};
        if (r.multiply)
            row["multiply"] = *r.multiply;
        if (r.warp != Homography{})
            row["warp"] = r.warp.m;
        rows.push_back(std::move(row));
    }
    v.erase("pinned");
    for (const auto& pin : snapshot.pinned)
        v["pinned"].push_back({{"id", pin.key},
                               {"title", pin.name},
                               {"revision", pin.frozen.revision},
                               {"content", Json::binary(std::vector<std::uint8_t>(pin.frozen.drawing->begin(),
                                                                                  pin.frozen.drawing->end()))}});
}

LightSnapshot read(const Json& root) {
    LightSnapshot out;
    const auto& v = root.at("lightTable");
    out.opacity = std::clamp(v.value("opacity", 100), 0, 100);
    out.following = v.value("follow", false);
    auto& display = out.version.display;
    display.hidden = v.value("hidden", false);
    display.show_all = v.value("throughOnFlip", false);
    if (auto p = v.find("onionSkin"); p != v.end() && p->is_object()) {
        display.onion = p->value("visible", true);
        display.color_onion = p->value("tint", true);
        display.earlier = p->value("previous", display.earlier) & 0xffffff;
        display.later = p->value("next", display.later) & 0xffffff;
        if (auto steps = p->find("offsets"); steps != p->end() && steps->is_array()) {
            display.steps.clear();
            int previous = 0, next = 0;
            for (const auto& value : *steps) {
                if (!value.is_number_integer())
                    continue;
                const auto offset = value.get<std::int64_t>();
                if (!offset || offset <= std::numeric_limits<int>::min() || offset > std::numeric_limits<int>::max() ||
                    display.steps.contains(int(offset)) || (offset < -5 && previous++ >= 5) ||
                    (offset > 5 && next++ >= 5))
                    continue;
                display.steps.insert(int(offset));
            }
        }
    }
    if (auto rows = v.find("workingSheets"); rows != v.end() && rows->is_array())
        for (const auto& row : *rows) {
            try {
                auto owner = row.at("owner").get<std::string>();
                auto n = row.at("above").get<std::int64_t>();
                auto opacity = row.at("opacity").get<std::int64_t>();
                if (owner.empty() || n < 0 || n > 1000000 || opacity < 0 || opacity > 100)
                    continue;
                out.working.emplace(std::move(owner),
                                    WorkingSheet{std::size_t(n), unsigned(opacity), row.value("visible", true),
                                                 row.value("half", false)});
            } catch (const Json::exception&) {
                // Keep independently valid sheets.
            }
        }
    if (auto rows = v.find("registrations"); rows != v.end() && rows->is_array()) {
        for (const auto& raw : *rows) {
            try {
                auto owner = raw.at("owner").get<std::string>();
                auto file = raw.at("film").get<std::string>();
                const auto opacity = raw.at("opacity").get<std::int64_t>();
                if (opacity < 0 || opacity > 100 || file.empty() || owner == file)
                    continue;
                Reference r;
                if (auto slot = raw.find("registration"); slot != raw.end() && slot->is_number_unsigned() &&
                    slot->get<std::uint64_t>() < 0x80000000u)
                    r.registration = slot->get<std::uint32_t>();
                r.scope = owner.empty() ? ReferenceScope::Shared : ReferenceScope::Drawing;
                r.tracked = !owner.empty() && out.following && raw.value("tracked", false);
                r.follow_opacity_override = r.tracked && raw.value("customFollowOpacity", false);
                r.opacity = unsigned(opacity);
                r.visible = raw.value("visible", true);
                if (auto it = raw.find("multiply"); it != raw.end() && it->is_boolean())
                    r.multiply = it->get<bool>();
                r.mode = PreviewReferenceMode(std::clamp(raw.value("mode", 0), 0, 2));
                r.tint = raw.value("tint", 0u) & 0xffffff;
                r.flip_x = raw.value("flipX", false);
                r.flip_y = raw.value("flipY", false);
                if (auto a = raw.find("pose"); a != raw.end()) {
                    if (!a->is_array() || a->size() != 4)
                        continue;
                    r.pose = {a->at(0).get<double>(), a->at(1).get<double>(), a->at(2).get<double>(),
                              a->at(3).get<double>()};
                    (void)r.pose.inverse();
                }
                if (auto warp = raw.find("warp"); warp != raw.end()) {
                    if (!warp->is_array() || warp->size() != 9)
                        continue;
                    r.warp.m = warp->get<std::array<double, 9>>();
                    if (!std::ranges::all_of(r.warp.m, [](double x) { return std::isfinite(x); }))
                        continue;
                    (void)r.matrix().inverse();
                }
                out.items.push_back({std::move(owner), std::move(file), r});
            } catch (const Json::exception&) {
                // Keep independent registrations if a row is malformed.
            } catch (const std::invalid_argument&) {
            }
        }
    }
    read_tracks(root, out);
    if (auto rows = root.find("trackRoles"); rows != root.end() && rows->is_array()) {
        for (const auto& row : *rows) {
            try {
                auto source = read_track_key(row.at("source"));
                auto stage = std::ranges::find(roles, row.at("stage").get<std::string>());
                auto match = row.value("match", "frame");
                if (!source || stage == roles.end() || (match != "frame" && match != "number"))
                    continue;
                TrackRole role{FilmStage(stage - roles.begin()), {}, match == "number"};
                if (row.contains("target")) {
                    role.target = read_track_key(row.at("target"));
                    if (!role.target || role.target == source)
                        continue;
                    if (row.contains("targetColumn"))
                        role.target_column = read_track_key(row.at("targetColumn"));
                }
                if (row.contains("sourceColumn"))
                    role.source_column = read_track_key(row.at("sourceColumn"));
                out.track_roles.try_emplace(*source, std::move(role));
            } catch (const Json::exception&) {
                // A malformed optional role must not discard the other tracks.
            }
        }
    }
    if (auto pages = root.find("inactiveTracks"); pages != root.end() && pages->is_array()) {
        for (const auto& page : *pages) {
            if (!page.is_object() || !page.contains("page") || !page.at("page").is_number_unsigned())
                continue;
            auto i = page.at("page").get<std::size_t>();
            if (i < 256 && !out.inactive.contains(i))
                read_tracks(page, out.inactive[i]);
        }
    }
    if (auto rows = root.find("filmVersions"); rows != root.end() && rows->is_array()) {
        for (const auto& row : *rows)
            try {
                LightSnapshot::Record link;
                link.owner = row.at("owner").get<std::string>();
                link.image = row.at("image").get<std::string>();
                auto& data = link.value;
                data.id = row.at("id").get<std::string>();
                auto stage = std::ranges::find(roles, row.at("stage").get<std::string>());
                if (!link.owner.starts_with("film/") || link.owner == link.image ||
                    (!link.image.starts_with("film/") && !link.image.starts_with("pin/")) || data.id.size() != 32 ||
                    data.id.find_first_not_of("0123456789abcdef") != data.id.npos || stage == roles.end())
                    continue;
                data.stage = FilmStage(stage - roles.begin());
                data.primary = row.value("main", false);
                data.complete = row.value("done", false);
                data.person = row.value("person", "");
                data.name = row.value("name", "");
                if (data.person.size() > 1024 || data.name.size() > 1024 ||
                    data.person.find_first_of("\0\r\n", 0, 3) != std::string::npos ||
                    data.name.find_first_of("\0\r\n", 0, 3) != std::string::npos)
                    continue;
                out.versions.push_back(std::move(link));
            } catch (const Json::exception&) {
            }
    }
    if (auto assets = v.find("pinned"); assets != v.end() && assets->is_array()) {
        std::set<std::string> used;
        for (const auto& item : out.items)
            used.insert(item.file);
        for (const auto& link : out.versions)
            used.insert(link.image);
        for (const auto& raw : *assets) {
            try {
                auto id = raw.at("id").get<std::string>();
                if (!id.starts_with("pin/") || !used.erase(id))
                    continue;
                const auto& data = raw.at("content").get_binary();
                if (data.empty() || !raw.at("revision").is_number_unsigned())
                    continue;
                auto name = utf8(path_of(raw.at("title").get<std::string>()).filename());
                auto revision = raw.at("revision").get<std::uint64_t>();
                if (!revision || name.empty())
                    continue;
                out.pinned.push_back(
                    {id, name, {id, revision, std::make_shared<const Bytes>(data.begin(), data.end())}});
            } catch (const Json::exception&) {
            }
        }
    }
    return out;
}
}  // namespace light_archive

void Project::preview_light_display(const LightDisplay& retained) {
    if (retained == display_)
        light_preview_.reset();
    else
        light_preview_ = LightPreview{retained, display_};
}
LightVersion Project::light_version() const {
    LightVersion result{light_revision_, display_};
    if (!light_preview_)
        return result;
    // Do not mask subsequent document edits to unrelated display controls.
    const auto& [before, preview] = *light_preview_;
    auto keep = [&](auto member) {
        if (before.*member != preview.*member && display_.*member == preview.*member)
            result.display.*member = before.*member;
    };
    keep(&LightDisplay::show_all);
    keep(&LightDisplay::onion);
    keep(&LightDisplay::color_onion);
    keep(&LightDisplay::earlier);
    keep(&LightDisplay::later);
    keep(&LightDisplay::steps);
    return result;
}
void Project::set_light_defaults(bool through, const std::set<int>& steps) {
    if (restored_light_)
        return;
    display_.steps = steps;
    display_.show_all = through;
    stored_light_.display = display_;
    restored_light_ = true;
}

std::map<DrawingId, fs::path> Project::light_paths() const {
    const auto parent = sheet_path_.empty() ? metadata_.path().parent_path() : sheet_path_.parent_path();
    std::map<DrawingId, fs::path> paths;
    for (const auto& d : drawings_)
        if (!d.pinned && !d.document->path.empty())
            paths.emplace(d.id, d.document->path.lexically_relative(parent));
    return paths;
}

LightSnapshot Project::capture_light(const std::map<DrawingId, fs::path>& files, bool selected) const {
    LightSnapshot out{light_version(), table_opacity_, follow_};
    if (!selected) {
        out.track_roles = track_roles_;
    } else {
        FilmSelection included;
        for (const auto& d : drawings_)
            if (files.contains(d.id))
                included.insert({d.bank, d.track});
        for (const auto& [source, role] : track_roles_)
            if (included.contains(source) && (!role.target || included.contains(*role.target)))
                out.track_roles.emplace(source, role);
    }
    std::map<DrawingId, std::string> pinned;
    auto key = [&](DrawingId id, bool include_version = false) -> std::string {
        if (auto file = files.find(id); file != files.end())
            return light_archive::key(file->second);
        if (selected && !include_version)
            return {};
        if (auto it = pinned.find(id); it != pinned.end())
            return it->second;
        const auto& d = drawing(id);
        if (!d.pinned || !d.pinned->drawing)
            return {};
        const auto name = "pin/" + std::to_string(pinned.size());
        // Carry the frozen revision with the cut. Never store a workstation
        // path, credentials or an externally dereferenceable locator.
        out.pinned.push_back({name, utf8(path_of(d.name).filename()), *d.pinned});
        return pinned.emplace(id, name).first->second;
    };
    auto add = [&](const std::string& owner, const std::vector<Reference>& list) {
        for (const auto& r : list)
            if (auto id = key(r.id); !id.empty())
                out.items.push_back({owner, std::move(id), r});
    };
    auto capture_tracks = [&](std::size_t i, auto& target) {
        target.protection = timeline_sheet(i).protection();
        for (const auto& draft : timeline_drafts(i)) {
            LightSnapshot::Draft lane{draft.name, draft.visible, draft.locked};
            for (auto [at, id] : draft.keys) {
                if (at >= std::size_t(timeline_sheet(i).data().general.frame_count))
                    continue;
                lane.keys.emplace(at, id ? key(id) : "");
            }
            target.drafts.push_back(std::move(lane));
        }
    };
    if (sheet()) {
        capture_tracks(current_page_, out);
        if (!selected)
            for (std::size_t i = 0; i < pages_.size(); ++i)
                if (i != current_page_)
                    capture_tracks(i, out.inactive[i]);
    }
    // Track-only copies keep explicit images for the selected owners,
    // never an unselected live film or an unrelated light-table pin.
    for (const auto& record : versions_) {
        auto owner = key(record.owner);
        if (owner.empty())
            continue;
        auto image = key(record.image, true);
        if (!image.empty())
            out.versions.push_back({std::move(owner), std::move(image), record});
    }
    for (const auto& [id, page] : working_) {
        if (!files.contains(id) && std::ranges::find(drawings_, id, &Drawing::id) == drawings_.end())
            continue;
        if (auto owner = key(id); !owner.empty())
            out.working.emplace(std::move(owner), page);
    }
    add({}, manual_);
    for (const auto& [id, list] : local_)
        if (!list.empty())
            if (auto owner = key(id); !owner.empty())
                add(owner, list);
    return out;
}

void Project::restore_light(const LightSnapshot& view, std::map<std::string, DrawingId> ids) {
    // Resolve only among the enumerated project files. An untrusted key
    // must never cause a filesystem read or an external download.
    std::set<DrawingId> matched;
    for (const auto& pin : view.pinned) {
        try {
            auto found = std::ranges::find_if(drawings_, [&](const auto& d) {
                return d.pinned && !matched.contains(d.id) && d.pinned->revision == pin.frozen.revision &&
                       d.pinned->drawing && *d.pinned->drawing == *pin.frozen.drawing && d.name == pin.name;
            });
            if (found != drawings_.end()) {
                ids.emplace(pin.key, found->id);
                matched.insert(found->id);
                continue;
            }
            auto data = decode_cel(*pin.frozen.drawing);
            append(std::move(data), {}, pin.name);
            auto& d = drawings_.back();
            d.reference_only = true;
            d.pinned = pin.frozen;
            ids.emplace(pin.key, d.id);
            matched.insert(d.id);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
            continue;
        }
    }
    std::vector<Reference> global;
    std::map<DrawingId, std::vector<Reference>> locals;
    std::set<std::uint32_t> assigned;
    std::set<DrawingId> following;
    for (const auto& item : view.items) {
        const auto src = ids.find(item.file);
        auto dest = ids.find(item.owner);
        if (src == ids.end() || (!item.owner.empty() && dest == ids.end()))
            continue;
        auto r = item.reference;
        r.id = src->second;
        const auto owner = dest == ids.end() ? 0 : dest->second;
        if (owner == r.id || (r.tracked && !following.insert(owner).second))
            continue;
        // Older files have no placement key. Keep every row and repair
        // collisions locally without ever dropping a repeated drawing.
        if (!r.registration || r.registration >= 0x40000000u || !assigned.insert(r.registration).second) {
            r.registration = allocate_registration();
            assigned.insert(r.registration);
        } else
            next_registration_ = std::max(next_registration_, r.registration + 1);
        (owner ? locals[owner] : global).push_back(r);
    }
    auto restore_tracks = [&](std::size_t i, const auto& snapshot, std::vector<DraftLane>& drafts) {
        auto* score = pages_[i].score.get();
        auto protection = snapshot.protection;
        std::erase_if(protection.tracks,
                      [&](const auto& item) { return item.second >= score->data().derived_layers.size(); });
        std::vector<DraftLane> lanes;
        for (const auto& draft : snapshot.drafts) {
            DraftLane row{draft.name, draft.visible, draft.locked};
            for (const auto& [at, file] : draft.keys) {
                if (at >= std::size_t(score->data().general.frame_count))
                    continue;
                auto film = ids.find(file);
                row.keys.emplace(at, film == ids.end() ? 0 : film->second);
            }
            lanes.push_back(std::move(row));
        }
        if (lanes != drafts || score->protection() != protection) {
            score->protect(std::move(protection));
            drafts.swap(lanes);
            changed_timing();
        }
    };
    if (sheet()) {
        restore_tracks(current_page_, view, drafts_);
        for (const auto& [index, state] : view.inactive)
            if (index < pages_.size() && index != current_page_)
                restore_tracks(index, state, pages_[index].drafts);
    }
    std::vector<FilmVersion> versions;
    std::set<std::string> keys;
    std::map<std::pair<DrawingId, FilmStage>, std::size_t> fallback;
    std::set<std::pair<DrawingId, FilmStage>> preferred;
    for (const auto& link : view.versions) {
        const auto owner = ids.find(link.owner), image = ids.find(link.image);
        if (owner == ids.end() || image == ids.end() || owner->second == image->second ||
            !keys.insert(link.value.id).second)
            continue;
        auto data = link.value;
        data.owner = owner->second;
        data.image = image->second;
        auto pair = std::pair{data.owner, data.stage};
        fallback.try_emplace(pair, versions.size());
        if (data.primary && !preferred.insert(pair).second)
            data.primary = false;
        versions.push_back(std::move(data));
    }
    for (auto [pair, i] : fallback)
        if (!preferred.contains(pair))
            versions[i].primary = true;
    if (versions_ != versions || track_roles_ != view.track_roles) {
        track_roles_ = view.track_roles;
        versions_.swap(versions);
        versions_changed();
    }
    std::map<DrawingId, WorkingSheet> working;
    for (auto& [name, stored] : view.working) {
        if (auto at = ids.find(name); at != ids.end()) {
            auto page = stored;
            auto list = locals.find(at->second);
            page.above = list != locals.end() ? std::min(page.above, list->second.size()) : 0;
            if (page != WorkingSheet{})
                working.emplace(at->second, page);
        }
    }
    if (manual_ != global || local_ != locals || working_ != working || table_opacity_ != view.opacity ||
        follow_ != view.following)
        ++light_revision_;
    manual_.swap(global);
    local_.swap(locals);
    working_.swap(working);
    light_preview_.reset();
    display_ = view.version.display;
    follow_ = view.following;
    table_opacity_ = view.opacity;
    restored_light_ = true;
}

void Project::load_light() {
    if (metadata_.original_.empty() || !metadata_.error().empty())
        return;
    try {
        const auto wire = Json::from_msgpack(metadata_.original_);
        if (!wire.contains("lightTable"))
            return;
        const auto view = light_archive::read(wire);
        std::map<std::string, DrawingId> lookup;
        for (const auto& [id, path] : light_paths())
            if (auto key = light_archive::key(path); !key.empty())
                lookup.emplace(std::move(key), id);
        restore_light(view, std::move(lookup));
        stored_light_ = light_version();
    } catch (const Json::exception&) {
        // Optional view data cannot make a readable cut impossible to open.
    }
}
}  // namespace retas::studio
