#include "retas/studio/production.hpp"
#include "../strict_json.hpp"
#include "labels.hpp"
#include <climits>
#include <algorithm>
#include <map>
#include <random>
#include <string_view>

namespace retas::studio {
namespace {
using exchange::Json;
[[noreturn]] void reject(std::string_view why) {
    throw std::invalid_argument("ATS: " + std::string(why));
}
const Json& array(const Json& obj, const char* prop) {
    const auto& items = obj.at(prop);
    if (!items.is_array())
        reject(prop);
    return items;
}
std::size_t index(const Json& obj, const char* field) {
    const auto& item = obj.at(field);
    if (!item.is_number_integer() || (!item.is_number_unsigned() && item.get<std::int64_t>() < 0) ||
        item.get<std::uint64_t>() > SIZE_MAX)
        reject(field);
    return item.get<std::size_t>();
}
std::string text(const Json& obj, const char* prop) {
    auto s = obj.at(prop).get<std::string>();
    if (s.find_first_not_of(" \r\n\t") == s.npos || s.find('\0') != s.npos)
        reject(prop);
    return s;
}
// A cue containing only an ATS hold is equivalent to no cue.
Exposure symbol(const std::string& s) {
    if (s == "|" || s == "｜")
        return {};
    if (s == "×" || s == "*")
        return {Mark::Blank, {}};
    if (s == "○" || s == "/" || s == "\\" || s == "／" || s == "＼")
        return {Mark::Inbetween, {}};
    if (s == "●" || s == "-")
        return {Mark::Reverse, {}};
    return {Mark::Drawing, s};
}
using Cues = std::map<std::size_t, Exposure>;
Cues cues(const Json& row, const char* prop, std::size_t frames) {
    Cues map;
    for (auto& pair : array(row, prop)) {
        auto f = index(pair, "Key");
        if (f >= frames || !map.emplace(f, symbol(text(pair, "Value"))).second)
            reject("invalid or repeated frame");
    }
    return map;
}
struct Track {
    std::string name;
    Cues primary, derived;
    std::map<std::size_t, std::string> bindings;
    std::string native_name, folder;
    std::map<std::string, std::set<std::string>, std::less<>> original_keys;
    std::map<std::string, std::string, std::less<>> manual;
    std::map<std::string, std::vector<std::string>, std::less<>> original_sources, animation_sources;
};
std::string optional_text(const Json& entry, const char* key) {
    if (!entry.contains(key) || entry.at(key).is_null())
        return {};
    auto name = entry.at(key).get<std::string>();
    if (name.find('\0') != std::string::npos)
        reject(key);
    return name;
}
void links(const Json& layer, const char* key, auto& out) {
    if (!layer.contains(key) || layer.at(key).is_null())
        return;
    for (const auto& row : array(layer, key)) {
        const auto label = text(row, "Key");
        auto [it, created] = out.try_emplace(label);
        if (!created)
            reject("duplicate original binding");
        for (auto& source : array(row, "Value")) {
            auto name = source.get<std::string>();
            if (name.find_first_not_of(" \t\r\n") == name.npos || name.find('\0') != name.npos)
                reject("invalid original source");
            if (std::ranges::find(it->second, name) == it->second.end())
                it->second.push_back(std::move(name));
        }
    }
}
struct Stored {
    std::size_t layer, entry;
    Assignment work;
};
void write_track(ScoreLayer& row, const std::string& name, const Cues& cues, std::size_t frames,
                 NativePreferenceEncoding encoding) {
    row.name = encode_native_preference_text(name, encoding);
    for (const auto& [frame, value] : cues) {
        auto& cell = row.cells.at(frame);
        cell.marker = static_cast<std::uint16_t>(value.mark);
        if (value.mark != Mark::Drawing)
            continue;
        auto label = encode_native_preference_text(value.label, encoding);
        if (label.size() > cell.label.size())
            reject("drawing label cannot fit SXF");
        std::copy(label.begin(), label.end(), cell.label.begin());
    }
    if (frames < row.cells.size())
        row.cells.at(frames).marker = 8;
}
}  // namespace
struct Production::Data {
    Json original;
    Bytes source;
    bool ambiguous{}, renamed{};
    std::string note, author;
    std::size_t frames{}, fps{};
    std::vector<Person> people;
    std::vector<Track> tracks;
    std::map<std::string, Stored, std::less<>> drawings;
};
Production::Production(std::shared_ptr<const Data> data) : data_(std::move(data)) {
}
Production Production::read(std::span<const std::uint8_t> bytes) {
    if (bytes.empty())
        reject("empty sidecar");
    auto result = std::make_shared<Data>();
    result->original = exchange::parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    result->source.assign(bytes.begin(), bytes.end());
    const auto& root = result->original;
    if (index(root, "Version") != 1)
        reject("unsupported version");
    text(root, "Name");
    result->note = optional_text(root, "Note");
    result->author = optional_text(root, "Author");
    result->frames = index(root, "Frames");
    result->fps = index(root, "Fps");
    // ATS v1 limits are the patch's own Sheet and Storage.Validate fields.
    // Converting to native Score has separate format checks below.
    if (!result->frames || result->frames > 100000 || !result->fps || result->fps > 120)
        reject("invalid duration or fps");
    std::set<std::string> people;
    for (auto& item : array(root, "People")) {
        Person p{text(item, "Id"), text(item, "Name"), text(item, "Color")};
        if (!people.insert(p.id).second || p.color.size() != 7 || p.color.front() != '#' ||
            p.color.find_first_not_of("0123456789abcdefABCDEF", 1) != p.color.npos)
            reject("invalid person");
        result->people.push_back(std::move(p));
    }
    std::set<std::string> names;
    const auto& layers = array(root, "Layers");
    if (layers.empty() || layers.size() > 32)
        reject("invalid layer count");
    for (const auto& layer : layers) {
        auto name = text(layer, "Name");
        auto folded = name;
        for (auto& c : folded)
            if (c >= 'A' && c <= 'Z')
                c += ('a' - 'A');
        if (!names.insert(folded).second)
            reject("ambiguous layer name");
        Track row{name, cues(layer, "Genga", result->frames), cues(layer, "Douga", result->frames), {}};
        row.native_name = optional_text(layer, "NativeLayerName");
        if (row.native_name.empty())
            row.native_name = name;
        row.folder = optional_text(layer, "OriginalFolder");
        if (layer.contains("References") && !layer.at("References").is_null())
            for (const auto& ref : array(layer, "References"))
                if (!row.manual.try_emplace(text(ref, "Key"), text(ref, "Value")).second)
                    reject("duplicate manual reference");
        links(layer, "ReferenceByAnimationId", row.animation_sources);
        links(layer, "ReferenceByOriginalNumber", row.original_sources);
        const auto t = result->tracks.size();
        std::size_t n = 0;
        for (const auto& entry : array(layer, "Drawings")) {
            const auto& item = entry.at("Value");
            Assignment work;
            work.id = text(item, "Id");
            work.label = text(item, "Label");
            if (work.id != text(entry, "Key") || symbol(work.label).mark != Mark::Drawing)
                reject("invalid drawing");
            if (!item.at("Assignee").is_null()) {
                work.assignee = text(item, "Assignee");
                if (!people.contains(*work.assignee))
                    reject("unknown assignee");
            }
            work.complete = item.at("Complete").get<bool>();
            work.origin = optional_text(item, "Origin");
            work.native_label = optional_text(item, "NativeLabel");
            work.locked = item.value("Locked", false);
            const auto id = work.id;
            if (!result->drawings.emplace(id, Stored{t, n++, std::move(work)}).second)
                reject("duplicate drawing ID");
        }
        for (const auto& pair : array(layer, "DrawingAt")) {
            auto frame = index(pair, "Key");
            auto id = text(pair, "Value");
            auto it = result->drawings.find(id);
            if (frame >= result->frames || it == result->drawings.end() || it->second.layer != t ||
                !row.bindings.emplace(frame, id).second)
                reject("invalid drawing binding");
            if (auto k = row.primary.find(frame); k != row.primary.end() && k->second.mark == Mark::Drawing)
                row.original_keys[id].insert(k->second.label);
            auto& label = it->second.work.label;
            if (!row.derived.contains(frame) || row.derived.at(frame) != Exposure{Mark::Drawing, label})
                reject("animation number and ID disagree");
        }
        for (auto& [f, value] : row.derived)
            if (value.mark == Mark::Drawing && !row.bindings.contains(f))
                reject("missing drawing identity");
        std::map<std::string, Assignment*> labels;
        for (auto& [frame, id] : row.bindings) {
            auto& a = result->drawings.at(id).work;
            result->renamed |= a.locked && !a.native_label.empty() && a.native_label != a.label;
            auto [it, added] = labels.emplace(a.label, &a);
            if (!added && it->second != &a) {
                it->second->ambiguous = a.ambiguous = result->ambiguous = true;
            }
        }
        result->tracks.push_back(std::move(row));
    }
    return Production(std::move(result));
}
const Bytes& Production::original() const {
    return data_->source;
}
std::string Production::new_id() {
    std::random_device random;
    constexpr auto hex = "0123456789abcdef";
    std::string result;
    for (auto i = 0; i < 16; ++i) {
        auto byte = random() & 255u;
        if (i == 6)
            byte = (byte & 15u) | 64u;
        if (i == 8)
            byte = (byte & 63u) | 128u;
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}
namespace {
Bytes serialized(const Json& object) {
    auto data = object.dump();
    return {data.begin(), data.end()};
}
Json empty_track(const std::string& track) {
    const auto empty = Json::array();
    return {{"Name", track},
            {"LightOpacity", 50},
            {"Genga", empty},
            {"Douga", empty},
            {"DrawingAt", empty},
            {"Drawings", empty},
            {"SplitSegments", empty},
            {"References", empty},
            {"ManualFrames", empty},
            {"ReferenceByOriginalNumber", empty},
            {"ReferenceByAnimationId", empty}};
}
}  // namespace
Production::TrackNames Production::track_names() const {
    TrackNames result;
    for (const auto& lane : data_->tracks)
        result.push_back({lane.name, lane.native_name, lane.folder});
    return result;
}
Production Production::with_tracks(const TrackNames& before, const TrackNames& after) const {
    if (after.empty() || after.size() > 32)
        throw std::invalid_argument("work.outside_ats");
    auto current = track_names();
    if (current == after)
        return *this;
    if (current != before)
        throw std::invalid_argument("work.conflict");
    auto copy = data_->original;
    auto& layers = copy.at("Layers");
    // Undoing an append may remove only the exact empty row STAR created.
    // Another editor can already have assigned work or added annotations.
    while (layers.size() > after.size()) {
        if (layers.back() != empty_track(before[layers.size() - 1].name))
            throw std::invalid_argument("work.conflict");
        layers.erase(layers.end() - 1);
    }
    for (std::size_t i = 0; i < after.size(); ++i) {
        const auto& target = after[i];
        if (i == layers.size())
            layers.push_back(empty_track(target.name));
        if (i < before.size() && before[i] == target)
            continue;
        auto& item = layers.at(i);
        item["Name"] = target.name;
        if (item.contains("NativeLayerName") || target.native != target.name)
            item["NativeLayerName"] = target.native;
        if (i < before.size() && before[i].folder != target.folder)
            item["OriginalFolder"] = target.folder;
    }
    return read(serialized(copy));
}
Production Production::merge_tracks(const Production& before, const Production& after) const {
    // Accept task changes from another editor only for the same identified
    // project, duration and track layout. Preserve the latest JSON template.
    if (original() != before.original() && (before.project_id().empty() || project_id() != before.project_id() ||
                                            data_->frames != before.data_->frames || data_->fps != before.data_->fps))
        throw std::invalid_argument("work.conflict");
    return with_tracks(before.track_names(), after.track_names());
}
Production Production::from_sheet(const ScoreData& sheet, NativePreferenceEncoding enc, std::string name) {
    if (sheet.derived_layers.size() > 32 || sheet.general.fps > 120)
        throw std::invalid_argument("work.outside_ats");
    auto empty = Json::array();
    Json root = {{"Version", 1},
                 {"ProjectId", new_id()},
                 {"Name", name},
                 {"Fps", sheet.general.fps},
                 {"Frames", sheet.general.frame_count},
                 {"People", empty},
                 {"Layers", empty},
                 {"RetiredDrawings", empty},
                 {"MergeReceipts", empty}};
    for (std::size_t t = 0; t < sheet.derived_layers.size(); ++t) {
        const auto& row = sheet.derived_layers[t];
        const auto track = decode_native_preference_text(row.name, enc);
        if (sheet.primary_layers.at(t).name != row.name)
            throw std::invalid_argument("work.track_names");
        auto layer = empty_track(track);
        std::map<std::string, std::string> ids;
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
            const auto& cells = layers(sheet, bank)[t].cells;
            auto& cues = layer[bank == ScoreBank::Primary ? "Genga" : "Douga"];
            for (int f = 0; f < sheet.general.frame_count; ++f) {
                const auto exp = exposure(cells.at(f), enc);
                if (exp.mark == Mark::Hold)
                    continue;
                auto value = exp.mark == Mark::Blank       ? "×"
                             : exp.mark == Mark::Reverse   ? "●"
                             : exp.mark == Mark::Inbetween ? "○"
                                                           : exp.label;
                cues.push_back({{"Key", f}, {"Value", value}});
                if (exp.mark != Mark::Drawing)
                    continue;
                if (!portable_label(value))
                    throw std::invalid_argument("work.label");
                if (bank != ScoreBank::Derived)
                    continue;
                auto [it, first] = ids.try_emplace(value);
                if (first) {
                    it->second = new_id();
                    Json item = {{"Id", it->second},    {"Label", value},    {"NativeLabel", value},
                                 {"Assignee", nullptr}, {"Complete", false}, {"Locked", false}};
                    layer["Drawings"].push_back({{"Key", it->second}, {"Value", std::move(item)}});
                }
                layer["DrawingAt"].push_back({{"Key", f}, {"Value", it->second}});
            }
        }
        root["Layers"].push_back(std::move(layer));
    }
    return read(serialized(root));
}
AssignmentGrid Production::progress(const ScoreData& sheet, NativePreferenceEncoding enc) const {
    AssignmentGrid grid;
    if (!fits(sheet, enc))
        return grid;
    std::map<std::string, std::size_t> slots;
    for (const auto& [id, record] : data_->drawings) {
        grid.drawings.push_back(record.work);
        slots.emplace(id, grid.drawings.size());
    }
    for (std::size_t t = 0; t < data_->tracks.size(); ++t) {
        const auto& row = data_->tracks[t];
        const auto& cells = sheet.derived_layers.at(t).cells;
        auto& out = grid.cells.emplace_back(data_->frames, 0);
        std::string visible;
        std::size_t held = 0;
        for (std::size_t f = 0; f < out.size() && f < cells.size(); ++f) {
            const auto mark = Mark(cells[f].marker & 15);
            if (mark == Mark::Drawing)
                visible = exposure(cells[f], enc).label;
            else if (mark == Mark::Blank)
                visible.clear();
            if (auto cue = row.derived.find(f); cue != row.derived.end()) {
                if (cue->second.mark == Mark::Drawing)
                    held = slots.at(row.bindings.at(f));
                else if (cue->second.mark == Mark::Blank)
                    held = 0;
            }
            if (held && grid.drawings[held - 1].label == visible)
                out[f] = held;
        }
    }
    return grid;
}
std::vector<DrawingTask> Production::tasks(const ScoreData& sheet, NativePreferenceEncoding enc) const {
    const bool fits_sheet = fits(sheet, enc);
    std::vector<DrawingTask> rows;
    for (std::size_t t = 0; t < data_->tracks.size(); ++t) {
        const auto& track = data_->tracks[t];
        std::map<std::string, std::size_t> seen;
        const auto start = rows.size();
        std::string held;
        for (auto& [f, cue] : track.derived) {
            if (cue.mark == Mark::Hold)
                continue;
            auto slot = track.bindings.find(f);
            if (slot == track.bindings.end()) {
                held.clear();
                continue;
            }
            const auto& id = slot->second;
            auto [it, first] = seen.try_emplace(id, rows.size());
            const auto& a = data_->drawings.at(id).work;
            if (first) {
                auto& task = rows.emplace_back();
                task.track = t;
                task.first = f;
                task.name = track.name;
                task.drawing = a;
                task.redraw = a.label.ends_with('\'');
                if (a.origin.starts_with("genga:")) {
                    task.sources.insert(a.origin.substr(6));
                    task.role = DrawingRole::Key;
                } else if (a.origin == "mouth:2" || a.origin.starts_with("segment:") ||
                           a.origin.starts_with("split:") || a.origin.starts_with("inbetween:"))
                    task.role = DrawingRole::Inbetween;
            }
            auto& task = rows.at(it->second);
            if (auto found = track.primary.find(f); found != track.primary.end()) {
                auto& mark = found->second;
                if (mark.mark == Mark::Drawing) {
                    task.role = DrawingRole::Key;
                    task.sources.insert(mark.label);
                    task.redraw |= mark.label.ends_with('\'');
                } else if ((mark.mark == Mark::Inbetween || mark.mark == Mark::Reverse) &&
                           task.role == DrawingRole::Unclassified)
                    task.role = DrawingRole::Inbetween;
            }
            if (held == id)
                continue;
            held = id;
            ++task.uses;
            if (fits_sheet && held_label(sheet, ScoreBank::Derived, t, f, enc) == a.label) {
                task.starts.push_back(f);
                if (!task.matched)
                    task.first = f;
                task.matched = true;
            }
        }
        std::stable_sort(rows.begin() + start, rows.end(),
                         [](const auto& a, const auto& b) { return number_less(a.drawing.label, b.drawing.label); });
    }
    return rows;
}
std::string Production::note() const {
    return data_->note;
}
std::string Production::author() const {
    return data_->author;
}
bool Production::ambiguous() const {
    return data_->ambiguous;
}
void Production::check_native_write(const ScoreData& data, NativePreferenceEncoding enc) const {
    // SXF stores a number, not an assignment ID. Only active matching
    // bindings are at risk. Stale and unused drawings stay in the ATS.
    if ((!data_->ambiguous && !data_->renamed) || !fits(data, enc))
        return;
    for (std::size_t t = 0; t < data_->tracks.size(); ++t) {
        const auto& row = data_->tracks[t];
        const auto& cells = data.derived_layers[t].cells;
        std::map<std::string, std::string> seen;
        std::size_t cursor = 0;
        std::string held;
        for (auto& [frame, id] : row.bindings) {
            const auto& work = data_->drawings.at(id).work;
            const bool locked = work.locked && !work.native_label.empty() && work.native_label != work.label;
            if (!work.ambiguous && !locked)
                continue;
            while (cursor <= frame) {
                const auto& cell = cells.at(cursor++);
                if (cell.marker & 1)
                    held = held_label(data, ScoreBank::Derived, t, cursor - 1, enc).value_or("");
                else if (cell.marker & 8)
                    held.clear();
            }
            if (held != work.label)
                continue;
            if (locked)
                throw std::invalid_argument("work.locked_native_number");
            auto [it, new_number] = seen.try_emplace(work.label, id);
            if (!new_number && it->second != id)
                throw std::invalid_argument("work.conflicting_numbers");
        }
    }
}
std::string Production::native_track(std::size_t t) const {
    return data_->tracks.at(t).native_name;
}
std::string Production::catalog_track(std::size_t t, std::string_view shown) const {
    if (t < data_->tracks.size() && shown == data_->tracks[t].name)
        return data_->tracks[t].native_name;
    return std::string(shown);
}
std::string Production::original_folder(std::size_t t) const {
    return data_->tracks.at(t).folder;
}
std::vector<std::string> Production::original_numbers(std::size_t t, std::string_view id) const {
    const auto& row = data_->tracks.at(t);
    const auto it = data_->drawings.find(id);
    if (it == data_->drawings.end() || it->second.layer != t)
        return {};
    std::set<std::string> keys;
    auto& origin = it->second.work.origin;
    if (origin.starts_with("genga:") && origin.size() > 6)
        keys.insert(origin.substr(6));
    if (auto k = row.original_keys.find(id); k != row.original_keys.end())
        keys.insert(k->second.begin(), k->second.end());
    std::vector<std::string> result(keys.begin(), keys.end());
    std::ranges::sort(result, number_less);
    return result;
}
OriginalSource Production::original_source(std::size_t t, std::string_view id, std::string_view key) const {
    const auto& row = data_->tracks.at(t);
    auto manual = [&](std::string label) -> std::string {
        if (auto it = row.manual.find(label); it != row.manual.end())
            return it->second;
        while (label.ends_with('\''))
            label.pop_back();
        if (auto it = row.manual.find(label); it != row.manual.end())
            return it->second;
        return {};
    };
    OriginalSource result;
    result.number = key;
    result.folder = row.folder;
    if (!id.empty()) {
        const auto it = data_->drawings.find(id);
        if (it == data_->drawings.end() || it->second.layer != t)
            return {};
        result.conflict = it->second.work.ambiguous;
        const auto keys = original_numbers(t, id);
        if (result.number.empty() && keys.size() == 1)
            result.number = keys.front();
        const auto bound = row.animation_sources.find(id);
        if (bound != row.animation_sources.end()) {
            result.number = it->second.work.label;
            result.manual = manual("animation:" + std::string(id));
            if (result.manual.empty() && keys.size() == 1)
                result.manual = manual(keys.front());
            result.sources = bound->second;
            return result;
        }
    }
    if (!result.number.empty()) {
        result.manual = manual(result.number);
        if (auto bound = row.original_sources.find(result.number); bound != row.original_sources.end())
            result.sources = bound->second;
    }
    return result;
}
void WorkTotals::add(const DrawingTask& entry) {
    if (entry.role == DrawingRole::Key)
        ++keys;
    else if (entry.role == DrawingRole::Inbetween)
        ++between;
    else
        ++unknown;
    redraw += entry.redraw;
    finished += entry.drawing.complete;
    unassigned += !entry.drawing.assignee;
}
WorkReport WorkReport::make(std::span<const DrawingTask> tasks) {
    WorkReport report;
    std::set<std::string> seen;
    std::map<std::size_t, std::size_t> index;
    for (const auto& t : tasks) {
        if (!seen.insert(t.drawing.id).second)
            continue;
        auto [it, added] = index.try_emplace(t.track, report.tracks.size());
        if (added)
            report.tracks.push_back({t.name});
        auto& row = report.tracks.at(it->second);
        report.totals.add(t);
        row.totals.add(t);
        row.assignments[t.drawing.assignee.value_or("")].push_back(t.drawing.label);
    }
    return report;
}
std::string WorkReport::ranges(std::span<const std::string> unsorted) {
    std::vector<std::string> labels(unsorted.begin(), unsorted.end());
    std::ranges::sort(labels, number_less);
    std::string out;
    for (std::size_t i = 0; i < labels.size();) {
        auto n = drawing_number(labels[i]);
        auto end = i;
        if (n && std::to_string(*n) == labels[i]) {
            while (end + 1 < labels.size() && *n < UINT_MAX && labels[end + 1] == std::to_string(*n + 1)) {
                ++*n;
                ++end;
            }
        }
        if (!out.empty())
            out += ", ";
        out += labels[i];
        if (end != i)
            out += "–" + labels[end];
        i = end + 1;
    }
    return out;
}
TransferHints Production::transfer_hints(std::size_t track) const {
    TransferHints hints;
    auto& layer = data_->original.at("Layers").at(track);
    hints.mouth = layer.value("MouthLayer", false);
    if (layer.contains("SplitSegments"))
        for (auto& entry : array(layer, "SplitSegments"))
            hints.split.insert(entry.get<std::string>());
    if (layer.contains("ManualFrames"))
        for (auto& entry : array(layer, "ManualFrames"))
            hints.manual.insert(entry.get<std::size_t>());
    if (layer.contains("ManualTail") && !layer.at("ManualTail").is_null())
        hints.tail = index(layer, "ManualTail");
    for (auto& [frame, id] : data_->tracks[track].bindings) {
        auto& item = data_->drawings.at(id);
        if (!item.work.locked)
            continue;
        auto& raw = layer.at("Drawings").at(item.entry).at("Value");
        if (raw.contains("Origin") && raw.at("Origin").is_string())
            hints.fixed.emplace(raw.at("Origin").get<std::string>(), item.work.label);
        else
            hints.fixed_at.emplace(frame, item.work.label);
    }
    return hints;
}
std::string Production::project_id() const {
    const auto& root = data_->original;
    if (!root.contains("ProjectId") || !root.at("ProjectId").is_string())
        return {};
    return optional_text(root, "ProjectId");
}
Bytes Production::apply(const WorkEdits& edits) const {
    if (!edits.changes.empty() &&
        (!edits.drawings.empty() || edits.assignee || edits.complete || !edits.new_sheet_cells.empty()))
        throw std::invalid_argument("work.stale");
    if (edits.person && edits.remove_person)
        throw std::invalid_argument("work.bad_person");
    auto copy = data_->original;
    if (edits.initial_project_id) {
        if (edits.initial_project_id->empty() ||
            (copy.contains("ProjectId") && !copy.at("ProjectId").is_null() && copy.at("ProjectId") != ""))
            throw std::invalid_argument("work.conflict");
        copy["ProjectId"] = *edits.initial_project_id;
    }
    if (edits.note)
        copy["Note"] = *edits.note;
    for (auto [track, on] : edits.mouth_layers)
        copy.at("Layers").at(track)["MouthLayer"] = on;
    auto& people = copy.at("People");
    auto find_person = [&](std::string_view id) {
        return std::ranges::find_if(people, [&](const Json& p) { return p.at("Id").get<std::string>() == id; });
    };
    if (auto& person = edits.person) {
        if (person->id.empty() || person->name.find_first_not_of(" \t\n\r") == person->name.npos ||
            person->color.size() != 7 || person->color.front() != '#' ||
            person->color.find_first_not_of("abcdefABCDEF0123456789", 1) != person->color.npos)
            throw std::invalid_argument("work.bad_person");
        auto it = find_person(person->id);
        if (it == people.end()) {
            people.push_back({{"Id", person->id}, {"Name", person->name}, {"Color", person->color}});
        } else {
            (*it)["Name"] = person->name;
            (*it)["Color"] = person->color;
        }
    }
    if (edits.assignee && !edits.assignee->empty() && find_person(*edits.assignee) == people.end())
        throw std::invalid_argument("work.bad_person");
    const auto apply_task = [&](const std::string& id, const TaskChange& update) {
        if (update.assignee && !update.assignee->empty() && find_person(*update.assignee) == people.end())
            throw std::invalid_argument("work.bad_person");
        auto it = data_->drawings.find(id);
        if (it == data_->drawings.end())
            throw std::invalid_argument("work.stale");
        auto& old = it->second;
        // ATS Locked pins the drawing number during conversion. Production
        // assignments and completion remain editable in both viewing modes.
        auto& target = copy.at("Layers").at(old.layer).at("Drawings").at(old.entry).at("Value");
        if (update.assignee)
            target["Assignee"] = update.assignee->empty() ? Json(nullptr) : Json(*update.assignee);
        if (update.complete)
            target["Complete"] = *update.complete;
    };
    for (const auto& id : edits.drawings)
        apply_task(id, {edits.assignee, edits.complete});
    for (const auto& [id, update] : edits.changes)
        apply_task(id, update);
    if (auto& id = edits.remove_person) {
        auto it = find_person(*id);
        if (it == people.end())
            throw std::invalid_argument("work.bad_person");
        // Inactive and retired records are part of the source too. Never
        // orphan them or silently rewrite an archived assignment.
        for (auto& layer : copy.at("Layers"))
            for (auto& entry : layer.at("Drawings"))
                if (entry.at("Value").at("Assignee") == *id)
                    throw std::invalid_argument("work.in_use");
        if (copy.contains("RetiredDrawings"))
            for (auto& old : copy.at("RetiredDrawings"))
                if (old.at("Drawing").at("Assignee") == *id)
                    throw std::invalid_argument("work.in_use");
        people.erase(it);
    }
    return serialized(copy);
}
std::span<const Person> Production::people() const {
    return data_->people;
}
ScoreDocument Production::make_sheet(NativePreferenceEncoding encoding) const {
    if (data_->frames > std::size_t(score_max_frames))
        reject("duration exceeds native Score");
    ScoreGeneral g;
    g.frame_count = int(std::max<std::size_t>(4, data_->frames));
    g.layer_count = int(data_->tracks.size());
    g.fps = std::uint16_t(data_->fps);
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    g.settings.resize(6);
    g.visibility.resize(7);
    auto sheet = ScoreDocument::create(g).data();
    for (std::size_t t = 0; t < data_->tracks.size(); ++t) {
        const auto& row = data_->tracks[t];
        write_track(sheet.primary_layers[t], row.name, row.primary, data_->frames, encoding);
        write_track(sheet.derived_layers[t], row.name, row.derived, data_->frames, encoding);
    }
    return ScoreDocument(std::move(sheet));
}
bool Production::fits(const ScoreData& sheet, NativePreferenceEncoding encoding) const {
    if (std::size_t(sheet.general.frame_count) != std::max<std::size_t>(4, data_->frames) ||
        sheet.general.fps != data_->fps || sheet.derived_layers.size() != data_->tracks.size())
        return false;
    for (std::size_t t = 0; t < data_->tracks.size(); ++t)
        if (auto name = decode_native_preference_text(sheet.derived_layers[t].name, encoding);
            name != data_->tracks[t].name && name != data_->tracks[t].native_name)
            return false;
    return true;
}
std::optional<Assignment> Production::assignment(const ScoreData& sheet, NativePreferenceEncoding encoding,
                                                 std::size_t track, std::size_t frame) const {
    if (!fits(sheet, encoding) || track >= data_->tracks.size() || frame >= data_->frames)
        return {};
    const auto& row = data_->tracks[track];
    auto it = row.derived.upper_bound(frame);
    while (it != row.derived.begin()) {
        --it;
        // The workspace resolves original and animation holds in ScoreData.
        // Inbetween marks carry no independent drawing identity.
        if (it->second.mark == Mark::Hold || it->second.mark == Mark::Inbetween || it->second.mark == Mark::Reverse)
            continue;
        if (it->second.mark != Mark::Drawing)
            return {};
        const auto& work = data_->drawings.at(row.bindings.at(it->first)).work;
        if (held_label(sheet, ScoreBank::Derived, track, frame, encoding) != work.label)
            return {};
        return work;
    }
    return {};
}
Bytes Production::edited(std::string_view id, const std::optional<std::string>& assignee, bool complete) const {
    const auto entry = data_->drawings.find(id);
    if (entry == data_->drawings.end())
        reject("unknown drawing");
    if (assignee && std::ranges::find(data_->people, *assignee, &Person::id) == data_->people.end())
        reject("unknown person");
    auto copy = data_->original;
    auto& target = copy.at("Layers").at(entry->second.layer).at("Drawings").at(entry->second.entry).at("Value");
    target["Assignee"] = assignee ? Json(*assignee) : Json(nullptr);
    target["Complete"] = complete;
    auto json = copy.dump();
    return {json.begin(), json.end()};
}
}  // namespace retas::studio
