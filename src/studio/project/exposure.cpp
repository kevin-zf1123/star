#include "retas/studio/exposure.hpp"
#include "retas/score_workflow.hpp"
#include <algorithm>
#include <charconv>
#include "../strict_json.hpp"
#include <set>

namespace retas::studio {
namespace {
using Json = nlohmann::ordered_json;
constexpr std::string_view signature = "exchangeDigitalTimeSheet Save Data";
constexpr std::string_view hold = "SYMBOL_HYPHEN", empty = "SYMBOL_NULL_CELL", between = "SYMBOL_TICK_1",
                           reverse = "SYMBOL_TICK_2";
[[noreturn]] void bad(std::string_view what) {
    throw std::invalid_argument("XDTS: " + std::string(what));
}
std::size_t index(const Json& obj, const char* field) {
    const auto& n = obj.at(field);
    if (!n.is_number_integer() || (!n.is_number_unsigned() && n.get<std::int64_t>() < 0) ||
        n.get<std::uint64_t>() > SIZE_MAX)
        bad(field);
    return n.get<std::size_t>();
}
Json& array(Json& obj, const char* key) {
    auto& a = obj.at(key);
    if (!a.is_array())
        bad(key);
    return a;
}
Json& cel_field(Json& list) {
    Json* found = nullptr;
    for (auto& field : list)
        if (index(field, "fieldId") == 0) {
            if (found)
                bad("duplicate cell field");
            found = &field;
        }
    if (!found)
        bad("missing cell field");
    return *found;
}
void check_label(std::string_view label) {
    if (label.empty() || label.find('\0') != label.npos || label.starts_with("SYMBOL_"))
        bad("invalid drawing number or unsupported symbol");
}
Exposure parse_symbol(std::string value) {
    if (value == hold)
        return {};
    if (value == empty)
        return {Mark::Blank, {}};
    if (value == between)
        return {Mark::Inbetween, {}};
    if (value == reverse)
        return {Mark::Reverse, {}};
    check_label(value);
    return {Mark::Drawing, std::move(value)};
}
std::string symbol(const Exposure& e) {
    switch (e.mark) {
    case Mark::Hold:
        return std::string(hold);
    case Mark::Blank:
        return std::string(empty);
    case Mark::Inbetween:
        return std::string(between);
    case Mark::Reverse:
        return std::string(reverse);
    case Mark::Drawing:
        check_label(e.label);
        return e.label;
    }
    bad("invalid marker");
}
void write(ScoreCell& cell, const Exposure& e, NativePreferenceEncoding encoding) {
    ScoreCell next = cell;
    next.marker = std::uint16_t((cell.marker & 0xfff0) | int(e.mark));
    if (e.mark == Mark::Drawing) {
        check_label(e.label);
        const auto bytes = encode_native_preference_text(e.label, encoding);
        if (bytes.size() > next.label.size())
            bad("number cannot fit the eight SXF bytes");
        next.label.fill(0);
        std::copy(bytes.begin(), bytes.end(), next.label.begin());
    } else if (!e.label.empty() || !(e.mark == Mark::Hold || e.mark == Mark::Blank || e.mark == Mark::Inbetween ||
                                     e.mark == Mark::Reverse)) {
        bad("invalid marker or unexpected number");
    }
    cell = std::move(next);
}
std::vector<ScoreLayer>& editable(ScoreData& s, ScoreBank b) {
    return b == ScoreBank::Primary ? s.primary_layers : s.derived_layers;
}
void admit_name(const std::string& name, std::set<std::string>& used) {
    auto folded = name;
    for (auto& ch : folded)
        if (ch >= 'A' && ch <= 'Z')
            ch += ('a' - 'A');
    if (name.empty() || name.find('\0') != name.npos || !used.insert(folded).second)
        bad("empty or ambiguous track name");
}
struct Parsed {
    Json root;
    bool explicit_exposures{};
    std::size_t table{}, duration{};
    std::vector<std::string> names;
    std::vector<std::vector<Exposure>> cells;
    Json& sheet() { return root.at("timeTables").at(table); }
    Json& tracks() { return array(cel_field(array(sheet(), "fields")), "tracks"); }
};
Parsed parse(const XdtsSource& source) {
    if (source.bytes.empty())
        bad("empty input");
    std::string_view v(reinterpret_cast<const char*>(source.bytes.data()), source.bytes.size());
    if (v.starts_with("\xef\xbb\xbf"))
        v.remove_prefix(3);
    if (!v.starts_with(signature))
        bad("file signature");
    v.remove_prefix(signature.size());
    if (v.starts_with('\r'))
        v.remove_prefix(1);
    if (!v.starts_with('\n'))
        bad("missing line break");
    Parsed p;
    p.table = source.table;
    p.root = exchange::parse(v);
    if (!p.root.at("version").is_number_integer())
        bad("version");
    if (source.table >= array(p.root, "timeTables").size())
        bad("missing sheet");
    auto& sheet = p.sheet();
    p.duration = index(sheet, "duration");
    if (!p.duration || p.duration > std::size_t(score_max_frames))
        bad("duration outside native Score range");
    auto& labels = array(cel_field(array(sheet, "timeTableHeaders")), "names");
    if (labels.empty() || labels.size() > std::size_t(score_max_layers))
        bad("track count outside native Score range");
    std::set<std::string> distinct;
    for (auto& label : labels) {
        auto name = label.get<std::string>();
        admit_name(name, distinct);
        p.names.push_back(name);
        auto& cells = p.cells.emplace_back(std::max<std::size_t>(4, p.duration));
        if (p.duration < 4)
            cells[p.duration].mark = Mark::Blank;
    }
    if (!sheet.contains("fields"))
        sheet["fields"] = Json::array();
    auto& fields = array(sheet, "fields");
    if (std::ranges::none_of(fields, [](const auto& field) { return index(field, "fieldId") == 0; }))
        fields.push_back({{"fieldId", 0}, {"tracks", Json::array()}});
    else
        p.explicit_exposures = true;
    std::set<std::size_t> tracks;
    for (auto& track : p.tracks()) {
        const auto no = index(track, "trackNo");
        if (no >= p.names.size() || !tracks.insert(no).second)
            bad("out-of-range or duplicate track");
        std::set<std::size_t> seen;
        for (auto& frame : array(track, "frames")) {
            const auto f = index(frame, "frame");
            if (f > p.duration || !seen.insert(f).second)
                bad("out-of-range or duplicate frame");
            std::optional<Exposure> cell;
            for (auto& op : array(frame, "data")) {
                const auto id = index(op, "id");
                if (id == 1)
                    continue;
                if (id != 0 || cell)
                    bad("conflicting exposure instruction");
                auto& values = array(op, "values");
                if (values.size() != 1)
                    bad("expected one value");
                cell = parse_symbol(values.front().get<std::string>());
            }
            if (f == p.duration) {
                if (!cell || cell->mark != Mark::Blank)
                    bad("only an empty terminal frame is valid");
            } else if (cell)
                p.cells[no][f] = *cell;
        }
    }
    return p;
}
std::string track_name(const ScoreLayer& layer, NativePreferenceEncoding encoding) {
    return decode_native_preference_text(layer.name, encoding);
}
void check_layout(const Parsed& p, const std::vector<ScoreLayer>& bank, NativePreferenceEncoding encoding) {
    if (p.names.size() != bank.size())
        bad("track count changed");
    for (std::size_t i = 0; i < bank.size(); ++i)
        if (track_name(bank[i], encoding) != p.names[i] || p.cells[i].size() != bank[i].cells.size())
            bad("track name, order or duration changed");
}
void populate(const Parsed& p, std::vector<ScoreLayer>& bank, NativePreferenceEncoding encoding) {
    for (std::size_t i = 0; i < bank.size(); ++i)
        for (std::size_t f = 0; f < bank[i].cells.size(); ++f) {
            auto& target = bank[i].cells[f];
            const auto& value = p.cells[i][f];
            if (exposure(target, encoding) != value)
                write(target, value, encoding);
        }
}
ScoreNumber number(const Json& header, const char* key) {
    ScoreNumber result{};
    if (!header.contains(key))
        return result;
    if (!header.at(key).is_string())
        return result;
    const auto s = header.at(key).get<std::string>();
    if (s.size() > 7)
        return result;
    return score_cut_number(ascii(s));
}
unsigned decimal(const ScoreNumber& n) {
    return unsigned(n[0]) << 24 | unsigned(n[1]) << 16 | unsigned(n[2]) << 8 | n[3];
}
std::string score_text(const ScoreNumber& n) {
    std::string out = std::to_string(decimal(n));
    for (unsigned i = 4; i < 7 && n[i] >= 'A' && n[i] <= 'Z'; ++i)
        out.push_back(char(n[i]));
    return out;
}
} // namespace
const std::vector<ScoreLayer>& layers(const ScoreData& s, ScoreBank b) {
    return b == ScoreBank::Primary ? s.primary_layers : s.derived_layers;
}
Exposure exposure(const ScoreCell& cell, NativePreferenceEncoding encoding) {
    switch (cell.marker & 15) {
    case 0:
        return {};
    case 1: {
        const auto end = std::ranges::find(cell.label, 0);
        return {Mark::Drawing, decode_native_preference_text({cell.label.begin(), end}, encoding)};
    }
    case 2:
        return {Mark::Inbetween, {}};
    case 4:
        return {Mark::Reverse, {}};
    case 8:
        return {Mark::Blank, {}};
    default:
        bad("combined SXF marker cannot be represented");
    }
}
std::optional<std::string> held_label(const ScoreData& data,
                                      ScoreBank bank,
                                      std::size_t track,
                                      std::size_t frame,
                                      NativePreferenceEncoding encoding) {
    const auto& cells = layers(data, bank).at(track).cells;
    for (;;) {
        const auto& c = cells.at(frame);
        if (c.marker & 1) {
            auto end = std::ranges::find(c.label, 0);
            if (end == c.label.begin())
                return {};
            return decode_native_preference_text({c.label.begin(), end}, encoding);
        }
        if ((c.marker & 8) || !frame)
            return {};
        --frame;
    }
}
bool set_exposure(ScoreDocument& doc,
                  ScoreBank b,
                  std::size_t track,
                  std::size_t f,
                  const Exposure& value,
                  NativePreferenceEncoding encoding) {
    return write_exposures(doc, b, track, f, {{value}}, encoding);
}
ExposureBlock read_exposures(const ScoreData& data,
                             ScoreBank bank,
                             std::size_t track,
                             std::size_t frame,
                             std::size_t tracks,
                             std::size_t frames,
                             NativePreferenceEncoding encoding) {
    const auto& rows = layers(data, bank);
    if (track >= rows.size() || !tracks || tracks > rows.size() - track || !frames)
        throw std::out_of_range("Invalid exposure range");
    ExposureBlock result;
    for (std::size_t t = track; t < track + tracks; ++t) {
        const auto& cells = rows.at(t).cells;
        if (frame >= cells.size() || frames > cells.size() - frame)
            throw std::out_of_range("Invalid exposure frame");
        auto& out = result.emplace_back();
        out.reserve(frames);
        for (std::size_t f = frame; f < frame + frames; ++f)
            out.push_back(exposure(cells.at(f), encoding));
    }
    return result;
}
bool write_exposures(ScoreDocument& sheet,
                     ScoreBank bank,
                     std::size_t track,
                     std::size_t frame,
                     const ExposureBlock& block,
                     NativePreferenceEncoding encoding) {
    const auto& rows = layers(sheet.data(), bank);
    std::vector<std::vector<ScoreCell>> prepared;
    if (track >= rows.size() || block.size() > rows.size() - track)
        throw std::out_of_range("Invalid exposure tracks");
    for (std::size_t t = 0; t < block.size(); ++t) {
        const auto& cells = rows[track + t].cells;
        if (frame >= cells.size() || block[t].size() > cells.size() - frame)
            throw std::out_of_range("Invalid exposure frame");
        auto& out = prepared.emplace_back();
        out.reserve(block[t].size());
        for (std::size_t f = 0; f < block[t].size(); ++f) {
            auto& dest = out.emplace_back();
            auto& current = cells[frame + f];
            dest.marker = current.marker;
            dest.label = current.label;
            write(dest, block[t][f], encoding);
        }
    }
    return sheet.replace_exposures(bank, track, frame, prepared);
}
namespace {
void move_cell(ScoreCell& destination, const ScoreCell& source) {
    destination.marker = source.marker;
    destination.label = source.label;
}
std::optional<unsigned> numeric_label(std::string_view text) {
    if (text.empty())
        return {};
    unsigned n{};
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (error != std::errc{} || end != text.data() + text.size())
        return {};
    return n;
}
} // namespace
bool move_exposure(
    ScoreDocument& sheet, ScoreBank bank, std::size_t track, std::size_t source, std::size_t target) {
    if (source == target)
        return false;
    return sheet.transact("Move exposure start", [&](ScoreData& data) {
        auto& cells = editable(data, bank).at(track).cells;
        auto first = source;
        while (first && !(cells.at(first).marker & 9))
            --first;
        if (!(cells.at(first).marker & 1))
            throw std::invalid_argument("Drag from an existing exposure");
        if (first == target)
            return;
        if (cells.at(target).marker & 9)
            throw std::invalid_argument("The target frame already has an exposure or a blank");
        for (auto f = std::min(first, target) + 1; f < std::max(first, target); ++f)
            if (cells[f].marker & 9)
                throw std::invalid_argument("Cannot cross an exposure or blank");
        move_cell(cells[target], cells[first]);
        cells[first].marker = 0;
        cells[first].label = {};
    });
}
bool insert_exposure(
    ScoreDocument& sheet, ScoreBank bank, std::size_t track, std::size_t at, NativePreferenceEncoding encoding) {
    return sheet.transact("Insert numbered exposure", [&](ScoreData& data) {
        auto& cells = editable(data, bank).at(track).cells;
        const auto previous = at ? held_label(data, bank, track, at - 1, encoding) : std::optional<std::string>{};
        const auto number = numeric_label(previous.value_or("")).value_or(0) + 1;
        if (cells.at(at).marker & 9) {
            auto free = at + 1;
            while (free < cells.size() && cells[free].marker)
                ++free;
            if (free == cells.size())
                throw std::invalid_argument("No later hold cell is available");
            for (auto index = free; index > at; --index)
                move_cell(cells[index], cells[index - 1]);
        }
        for (auto i = at + 1; i < cells.size(); ++i) {
            auto& cell = cells[i];
            if (!(cell.marker & 1))
                continue;
            auto end = std::ranges::find(cell.label, 0);
            auto n = numeric_label(decode_native_preference_text({cell.label.begin(), end}, encoding));
            if (!n || *n < number)
                continue;
            auto marker = cell.marker;
            write(cell, {Mark::Drawing, std::to_string(*n + 1)}, encoding);
            cell.marker = marker;
        }
        write(cells[at], {Mark::Drawing, std::to_string(number)}, encoding);
    });
}
ScoreDocument import_xdts(const XdtsSource& source, NativePreferenceEncoding encoding, std::uint16_t fps) {
    const auto p = parse(source);
    ScoreGeneral g;
    g.frame_count = int(p.cells[0].size());
    g.layer_count = int(p.cells.size());
    g.fps = fps;
    g.settings.resize(6);
    g.visibility.resize(7);
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    if (p.root.contains("header")) {
        g.scene = number(p.root.at("header"), "scene");
        g.cut = number(p.root.at("header"), "cut");
    }
    auto data = ScoreDocument::create(g).data();
    for (std::size_t i = 0; i < p.names.size(); ++i)
        data.primary_layers[i].name = encode_native_preference_text(p.names[i], encoding);
    populate(p, data.primary_layers, encoding);
    data.derived_layers = data.primary_layers;
    return ScoreDocument::from_exchange(std::move(data), source);
}
bool apply_xdts(ScoreDocument& doc, ScoreBank bank, const XdtsSource& source, NativePreferenceEncoding encoding) {
    auto parsed = parse(source);
    check_layout(parsed, layers(doc.data(), bank), encoding);
    if (!parsed.explicit_exposures)
        bad("missing explicit exposure field for a bank import");
    if (parsed.duration != std::size_t(doc.data().general.frame_count))
        bad("duration differs from the open sheet");
    return doc.import_bank(
        bank, source, "Import XDTS", [&](ScoreData& data) { populate(parsed, editable(data, bank), encoding); });
}
Bytes export_xdts(const ScoreDocument& doc,
                  ScoreBank bank,
                  NativePreferenceEncoding encoding,
                  const XdtsSource* source,
                  std::string_view name) {
    const auto& native = layers(doc.data(), bank);
    Parsed p;
    if (source) {
        p = parse(*source);
        check_layout(p, native, encoding);
    } else {
        std::vector<std::string> names;
        std::set<std::string> distinct;
        for (auto& track : native) {
            names.push_back(track_name(track, encoding));
            admit_name(names.back(), distinct);
        }
        p.duration = std::size_t(doc.data().general.frame_count);
        Json sheet = {{"name", name},
                      {"duration", p.duration},
                      {"timeTableHeaders", Json::array({{{"fieldId", 0}, {"names", names}}})},
                      {"fields", Json::array({{{"fieldId", 0}, {"tracks", Json::array()}}})}};
        p.root = {{"version", 10}, {"timeTables", Json::array({sheet})}};
        const auto scene = decimal(doc.data().general.scene), cut = decimal(doc.data().general.cut);
        if ((scene || cut) && scene <= 9999 && cut <= 9999)
            p.root["header"] = {{"scene", score_text(doc.data().general.scene)},
                                {"cut", score_text(doc.data().general.cut)}};
    }
    auto& rows = p.tracks();
    for (std::size_t no = 0; no < native.size(); ++no) {
        auto it = std::ranges::find_if(rows, [&](const auto& t) { return index(t, "trackNo") == no; });
        if (it == rows.end()) {
            rows.push_back({{"trackNo", no}, {"frames", Json::array()}});
            it = std::prev(rows.end());
        }
        auto& frames = array(*it, "frames");
        std::vector<std::optional<std::size_t>> positions(p.duration + 1);
        for (std::size_t n = 0; n < frames.size(); ++n)
            positions[index(frames[n], "frame")] = n;
        for (std::size_t f = 0; f < native[no].cells.size(); ++f) {
            auto cell = exposure(native[no].cells[f], encoding);
            if (source && cell == p.cells[no][f])
                continue;
            if (f >= p.duration)
                bad("edited padding needs a new XDTS");
            if (!positions[f]) {
                if (cell.mark == Mark::Hold)
                    continue;
                positions[f] = frames.size();
                frames.push_back({{"frame", f}, {"data", Json::array()}});
            }
            auto& ops = array(frames[*positions[f]], "data");
            auto old = std::ranges::find_if(ops, [](auto& op) { return index(op, "id") == 0; });
            if (old == ops.end())
                ops.push_back({{"id", 0}, {"values", Json::array({symbol(cell)})}});
            else
                (*old)["values"] = Json::array({symbol(cell)});
        }
        std::sort(frames.begin(), frames.end(), [](const Json& a, const Json& b) {
            return index(a, "frame") < index(b, "frame");
        });
    }
    auto json = p.root.dump();
    Bytes out(signature.begin(), signature.end());
    out.push_back(10);
    out.insert(out.end(), json.begin(), json.end());
    out.push_back(10);
    return out;
}
} // namespace retas::studio
