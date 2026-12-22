#include "sut_write.hpp"
#include "sut_columns.hpp"
#include "library_data.hpp"
#include "StudioBrushFields.hpp"
#include "retas/brush/archive.hpp"
#include <nlohmann/json.hpp>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace retas::brush::sut {
namespace {
using J = nlohmann::ordered_json;
using Row = J;
void check(bool valid) {
    if (!valid)
        throw std::invalid_argument("brush.sut_write");
}
J blob(const Bytes& data) {
    return J::binary({data.begin(), data.end()});
}
J uuid() {
    std::random_device rng;
    std::vector<std::uint8_t> bytes(16);
    for (auto& value : bytes)
        value = static_cast<std::uint8_t>(rng());
    bytes[6] = (bytes[6] & 15) | 64;
    bytes[8] = (bytes[8] & 63) | 128;
    return J::binary(std::move(bytes));
}
std::size_t size_limit(std::size_t n) {
    check(n <= static_cast<std::size_t>(std::numeric_limits<int>::max()));
    return n;
}
void write_table(sqlite3* db, std::string name, const std::vector<detail::Column>& fields,
                 std::span<const Row> entries) {
    // Column identifiers always come from the native format description.
    // Imported text, numeric fields and material payloads are bound values.
    std::string sql = "CREATE TABLE " + name + "(_PW_ID INTEGER PRIMARY KEY AUTOINCREMENT";
    std::string parameters;
    for (const auto& f : fields) {
        sql += ",\"" + std::string(f.name) + "\" " + std::string(f.type) + " DEFAULT NULL";
        parameters += ",?";
    }
    sql += ")";
    check(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK);
    auto insert = "INSERT INTO " + name + " VALUES(NULL" + parameters + ")";
    sqlite3_stmt* raw = nullptr;
    auto code = sqlite3_prepare_v2(db, insert.c_str(), -1, &raw, nullptr);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, sqlite3_finalize);
    check(code == SQLITE_OK && raw);
    for (const auto& entry : entries) {
        int index = 0;
        for (const auto& column : fields) {
            ++index;
            auto it = entry.find(std::string(column.name));
            if (it == entry.end() || it->is_null())
                continue;
            const auto& v = *it;
            if (v.is_binary()) {
                const auto& data = v.get_binary();
                check(sqlite3_bind_blob(raw, index, data.data(), static_cast<int>(size_limit(data.size())),
                                        SQLITE_TRANSIENT) == SQLITE_OK);
            } else if (v.is_string()) {
                const auto& str = v.get_ref<const std::string&>();
                check(str.find('\0') == str.npos &&
                      sqlite3_bind_text(raw, index, str.data(), static_cast<int>(size_limit(str.size())),
                                        SQLITE_TRANSIENT) == SQLITE_OK);
            } else if (v.is_boolean()) {
                check(sqlite3_bind_int(raw, index, v.get<bool>() ? 1 : 0) == SQLITE_OK);
            } else if (v.is_number_integer()) {
                check(sqlite3_bind_int64(raw, index, v.get<std::int64_t>()) == SQLITE_OK);
            } else {
                check(v.is_number_float());
                const auto n = v.get<double>();
                check(std::isfinite(n));
                if (column.type == "INTEGER") {
                    check(n >= INT_MIN && n <= INT_MAX);
                    check(sqlite3_bind_int(raw, index, static_cast<int>(std::round(n))) == SQLITE_OK);
                } else
                    check(sqlite3_bind_double(raw, index, n) == SQLITE_OK);
            }
        }
        check(sqlite3_step(raw) == SQLITE_DONE && sqlite3_reset(raw) == SQLITE_OK &&
              sqlite3_clear_bindings(raw) == SQLITE_OK);
    }
}
constexpr std::string_view integer = "INTEGER", binary = "BLOB", real = "REAL", text = "TEXT";
Bytes database(Row node, Row current, Row initial,
               const std::map<std::string, std::shared_ptr<const MaterialFile>>& files) {
    sqlite3* raw = nullptr;
    const auto result =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    check(result == SQLITE_OK && raw);
    check(sqlite3_exec(raw, "PRAGMA page_size=4096;BEGIN", nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto root = uuid(), zero = J::binary({0});
    const Row manager = {{"ToolType", 0},           {"Version", 146},    {"RootUuid", root},
                         {"CurrentNodeUuid", zero}, {"MaxVariantID", 2}, {"CommonVariantID", 0},
                         {"ObjectNodeUuid", zero},  {"SavedCount", 1},   {"PressureGraphInitialized", 0},
                         {"UsePressureFile", 0}};
    write_table(raw, "Manager",
                {{"ToolType", integer},
                 {"Version", integer},
                 {"RootUuid", binary},
                 {"CurrentNodeUuid", binary},
                 {"MaxVariantID", integer},
                 {"CommonVariantID", integer},
                 {"ObjectNodeUuid", binary},
                 {"PressureGraph", binary},
                 {"SavedCount", integer},
                 {"PressureGraphInitialized", integer},
                 {"UsePressureFile", integer}},
                std::span(&manager, 1));
    node.update(Row{{"NodeUuid", root},
                    {"NodeShortCutKey", 0},
                    {"NodeHidden", 0},
                    {"NodeInstalledState", 0},
                    {"NodeInstalledVersion", 0},
                    {"NodeHideByGrade", 0},
                    {"NodeDefaultIdentifier", 0},
                    {"NodeMaterialIDExists", 0},
                    {"NodeMaterialContentID", 0},
                    {"NodeMaterialUuid", ""},
                    {"NodeNextUuid", zero},
                    {"NodeFirstChildUuid", zero},
                    {"NodeSelectedUuid", zero},
                    {"NodeVariantID", 1},
                    {"NodeInitVariantID", 2}});
    write_table(raw, "Node",
                {{"NodeUuid", binary},
                 {"NodeName", text},
                 {"NodeShortCutKey", integer},
                 {"NodeLock", integer},
                 {"NodeInputOp", integer},
                 {"NodeOutputOp", integer},
                 {"NodeRangeOp", integer},
                 {"NodeIcon", integer},
                 {"NodeIconColor", integer},
                 {"NodeHidden", integer},
                 {"NodeInstalledState", integer},
                 {"NodeInstalledVersion", integer},
                 {"NodeHideByGrade", integer},
                 {"NodeDefaultIdentifier", integer},
                 {"NodeMaterialIDExists", integer},
                 {"NodeMaterialContentID", integer},
                 {"NodeMaterialUuid", text},
                 {"NodeNextUuid", binary},
                 {"NodeFirstChildUuid", binary},
                 {"NodeSelectedUuid", binary},
                 {"NodeVariantID", integer},
                 {"NodeInitVariantID", integer},
                 {"NodeCustomIcon", "NULL"}},
                std::span(&node, 1));
    current["VariantID"] = 1;
    initial["VariantID"] = 2;
    std::vector<detail::Column> schema{{"VariantID", integer}};
    for (const auto& c : detail::columns)
        if (current.contains(std::string(c.name)) || initial.contains(std::string(c.name)))
            schema.push_back(c);
    const std::array variants{std::move(current), std::move(initial)};
    write_table(raw, "Variant", schema, variants);
    if (!files.empty()) {
        std::vector<Row> materials;
        for (const auto& [path, f] : files) {
            check(f && !f->data.empty());
            materials.push_back({{"InstallFolder", f->folder},
                                 {"OriginalPath", path},
                                 {"OldMaterial", f->legacy},
                                 {"FileData", blob(f->data)},
                                 {"CatalogPath", f->catalog},
                                 {"MaterialUuid", f->uuid}});
        }
        write_table(raw, "MaterialFile",
                    {{"InstallFolder", integer},
                     {"OriginalPath", text},
                     {"OldMaterial", integer},
                     {"FileData", binary},
                     {"CatalogPath", text},
                     {"MaterialUuid", text}},
                    materials);
    }
    check(sqlite3_exec(raw, "COMMIT", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_int64 size{};
    std::unique_ptr<unsigned char, decltype(&sqlite3_free)> bytes(sqlite3_serialize(raw, "main", &size, 0),
                                                                  sqlite3_free);
    check(bytes && size > 0 && size <= INT_MAX);
    return {bytes.get(), bytes.get() + size};
}
J visible_rows(const std::vector<unsigned>& display) {
    check(display.size() <= 8192);
    Writer w;
    w.u32(12);
    w.u32(static_cast<unsigned>(display.size()));
    w.u32(4);
    for (auto value : display)
        w.u32(value);
    return blob(w.data);
}
void utf16(Writer& w, const std::string& text) {
    auto path = std::filesystem::path(std::u8string(text.begin(), text.end())).u16string();
    check(path.size() < 65536);
    w.u32(static_cast<unsigned>(path.size() * 2));
    for (auto point : path) {
        w.u8(static_cast<std::uint8_t>(point));
        w.u8(static_cast<std::uint8_t>(point >> 8));
    }
}
struct Packages {
    std::map<std::string, std::shared_ptr<const MaterialFile>> files;
    void images(Row& v, const std::string& key, std::span<const Image> images) {
        if (images.empty()) {
            v.erase(key);
            return;
        }
        Writer w;
        w.u32(8);
        w.u32(static_cast<unsigned>(images.size()));
        for (const auto& img : images) {
            if (!img || !img->material)
                throw std::invalid_argument("brush.sut_source");
            const auto& f = *img->material;
            check(f.path.starts_with(".:") && !f.catalog.empty() && f.path.ends_with(".layer") &&
                  f.path.find("..") == f.path.npos && f.path.find_first_of("/\\") == f.path.npos);
            auto [it, added] = files.emplace(f.path, img->material);
            check(added || it->second == img->material || it->second->data == f.data);
            Writer entry;
            utf16(entry, f.path);
            entry.u32(2);
            utf16(entry, "STAR");
            entry.u32(1);
            utf16(entry, f.catalog);
            entry.u32(0);
            w.u32(static_cast<unsigned>(entry.data.size() + 4));
            w.raw(entry.data);
        }
        v[key] = blob(w.data);
    }
};
}  // namespace
namespace detail {
Object point_data(std::span<const Point> points) {
    check(points.size() <= 65535);
    Writer w;
    w.u32(12);
    w.u32(static_cast<unsigned>(points.size()));
    w.u32(16);
    for (auto p : points) {
        check(std::isfinite(p.x) && std::isfinite(p.y));
        w.f64(p.x);
        w.f64(p.y);
    }
    return blob(w.data);
}
Object effect_data(const Dynamics& effect, unsigned supported) {
    Writer w;
    w.u32(48);
    w.u32(supported | effect.flags);
    w.u32(effect.flags);
    auto percentage = [&](double value) {
        check(std::isfinite(value) && value >= -1000 && value <= 1000);
        w.i32(static_cast<int>(std::round(value * 100)));
    };
    percentage(effect.minimum);
    percentage(effect.tilt_min);
    percentage(effect.speed_min);
    percentage(effect.random_min);
    w.u32(0);
    auto graph = [](const Graph& g) {
        if (g.points.empty())
            return Bytes{};
        const auto data = point_data(g.points);
        return Bytes(data.get_binary().begin(), data.get_binary().end());
    };
    const auto pressure = graph(effect.pressure), tilt = graph(effect.tilt), speed = graph(effect.speed);
    w.u32(static_cast<unsigned>(pressure.size()));
    w.u32(static_cast<unsigned>(tilt.size()));
    percentage(effect.tilt_max);
    w.u32(static_cast<unsigned>(speed.size()));
    w.raw(pressure);
    w.raw(tilt);
    w.raw(speed);
    return blob(w.data);
}
}  // namespace detail

namespace {
std::string field_name(std::string name, bool dual) {
    if (!dual)
        return name;
    if (name.starts_with("Brush"))
        name.erase(0, 5);
    if (name == "TextureScale2" || name == "PatternOrderType2")
        name.pop_back();
    return "Dual" + name;
}
void style_fields(const Style& brush, Row& v, Packages& resources, bool dual, double dpi) {
    brush.validate();
    static const auto schema = J::parse(fields.begin(), fields.end());
    const auto data = library_data::source_parameters(brush);
    static const std::set<std::string, std::less<>> allowed = [] {
        std::set<std::string, std::less<>> names;
        for (const auto& column : detail::columns)
            names.emplace(column.name);
        return names;
    }();
    for (const auto& [field, property] : schema.at("settings").items()) {
        if (dual && (field.starts_with("Dual") || field.starts_with("UseDual") || field.starts_with("ChangeRGB") ||
                     field.starts_with("SyncDual")))
            continue;
        auto target = field_name(field, dual);
        if (allowed.contains(target)) {
            const auto& value = data.at(property.get<std::string>());
            if (auto saved = v.find(target); saved != v.end() && value.is_number_float() && saved->is_number() &&
                                             std::abs(value.get<double>() - saved->get<double>()) <= 1e-12)
                continue;
            v[target] = value;
        }
    }
    constexpr std::array<std::string_view, 15> labels{"size", "flow",       "opacity", "thickness", "interval",
                                                      "ink",  "inkDensity", "texture", "blur",      "secondary",
                                                      "hue",  "saturation", "value",   "particle",  "particleCount"};
    for (const auto& [field, property] : schema.at("dynamics").items()) {
        const auto target = field_name(field, dual);
        if (!allowed.contains(target))
            continue;
        auto index = std::ranges::find(labels, property.get<std::string>());
        check(index != labels.end());
        v[target] = detail::effect_data(brush.dynamics.at(std::size_t(index - labels.begin())), dual ? 240 : 496);
    }
    resources.images(v, field_name("BrushPatternImageArray", dual), brush.tip_list());
    resources.images(v, field_name("TextureImage", dual),
                     brush.paper ? std::span(&brush.paper, 1) : std::span<const Image>{});
    v[field_name("BrushUsePatternImage", dual)] = int(!brush.tips.empty() || brush.missing_tip);
    if (!brush.points.empty())
        v[field_name("BrushSprayFixedPointArray", dual)] = detail::point_data(brush.points);
    else
        v.erase(field_name("BrushSprayFixedPointArray", dual));
    // CSP normalizes dormant zero values when a tool is registered.
    if (brush.texture_strength <= 0)
        v[field_name("TextureDensity", dual)] = 1;
    if (dual) {
        v["DualBlendPatternByDarken2"] = int(brush.darken_overlap);
        return;
    }
    v["BrushUseWaterColor2"] = int(brush.mix);
    if (brush.start_length <= 0)
        v["BrushInLength"] = 1.;
    if (brush.end_length <= 0)
        v["BrushOutLength"] = 1.;
    if (brush.start_ratio <= 0)
        v["BrushInRatio"] = .1;
    if (brush.end_ratio <= 0)
        v["BrushOutRatio"] = .1;
    if (!v.contains("BrushPatternOrderType"))
        v["BrushPatternOrderType"] = std::min(3u, brush.pattern_order);
    if (!v.contains("BrushPatternNameVersion"))
        v["BrushPatternNameVersion"] = 1;
    if (brush.dual) {
        style_fields(*brush.dual, v, resources, true, dpi);
        if (brush.dual_link && brush.link_size > 0) {
            Style saved;
            saved.unit = brush.link_unit;
            saved.size = brush.link_size;
            v["DualSize"] = brush.dual->size * brush.pixels(dpi) / saved.pixels(dpi);
        }
    }
    constexpr int primary[]{112, 1001, 1021, 1041, 1051, 1082, 1084, 1093, 1100, 1104, 1106, 1108, 1132, 1134};
    constexpr int second[]{112, 1001, 1021, 1041, 1051, 1132, 1134};
    Writer targets;
    std::set<int> ids(std::begin(primary), std::end(primary));
    for (int k : second)
        ids.insert(k + 50000);
    for (const auto& [k, _] : brush.taper)
        if (k > 0 && k < 50000)
            ids.insert(k);
    if (brush.dual)
        for (const auto& [k, _] : brush.dual->taper)
            if (k > 0 && k < 50000)
                ids.insert(k + 50000);
    targets.u32(12);
    targets.u32(static_cast<unsigned>(ids.size()));
    targets.u32(12);
    for (int key : ids) {
        auto* tip = key < 50000 ? &brush : brush.dual.get();
        const int n = key % 50000;
        bool set = tip && tip->taper.contains(n);
        targets.i32(key);
        targets.i32(set);
        targets.i32(set ? int(std::lround(std::clamp(tip->taper.at(n), 0., 1.) * 100)) : 0);
    }
    v["BrushInOutTarget"] = blob(targets.data);
}
}  // namespace
RegisteredTool drawing_tool(const Preset& preset) {
    auto* recipe = studio::direct_output(studio::Tool::Ink);
    RegisteredTool tool{preset.id, preset.title, recipe, studio::ProcessSettings::from(*recipe)};
    tool.settings.input = preset.initial_input;
    tool.source = preset.source;
    tool.style = preset.style;
    tool.initial_style = preset.initial_style;
    return tool;
}
namespace {
detail::Operation apply_fields(const RegisteredTool& tool, const Row& node, Row& active, Row& reset, Packages& files,
                               double dpi) {
    detail::Operation op;
    if (tool.style) {
        const auto& style = *tool.style;
        const auto source = node.value("Output", 0);
        const bool erase = style.blend == Composite::Erase || style.blend == Composite::CompareErase;
        const bool paint = source == 10 || (source == 0 && (style.mix || tool.recipe->tool == studio::Tool::Brush));
        const int mode = erase ? 12 : paint ? 10 : 11;
        op = {mode, mode, 0, erase ? 106 : mode == 10 ? 105 : 101, {1000, 10, 20, 1030, 40, 50, 1162}};
        if (tool.settings.input != studio::Form::Brush)
            detail::gesture(op, tool.settings.input, active);
        style_fields(style, active, files, false, dpi);
        if (tool.initial_style)
            style_fields(*tool.initial_style, reset, files, false, dpi);
    } else {
        auto apply_shape = [&](const RegisteredTool& target, Row& row) {
            if (target.settings.outline)
                style_fields(*target.settings.outline, row, files, false, dpi);
            return detail::operation(target, row, dpi);
        };
        op = apply_shape(tool, active);
        if (tool.initial && !tool.initial->style)
            apply_shape(*tool.initial, reset);
    }
    return op;
}
// CSP has multiple generations of pressure records, material names and unit
// conventions. Save only the conversions which would change on an unedited
// export. A later edit to any one of those fields supersedes its wire value.
Row converted(const Row& raw, const Row& normalized) {
    Row values = Row::object();
    for (const auto& [name, value] : normalized.items()) {
        if (name == "CompositeMode" && raw.contains(name) && raw.at(name) == 2 && value == 0)
            continue;
        if (!raw.contains(name) || raw.at(name) != value)
            values[name] = value;
    }
    return values;
}
void restore_wire_values(Row& row, const Row& packets, const char* kind) {
    const auto projected = packets.find("converted");
    if (projected == packets.end())
        return;
    const auto& raw = packets.at(kind);
    for (auto& [name, prior] : projected->at(kind).items()) {
        if (!row.contains(name) || row.at(name) != prior)
            continue;
        if (auto original = raw.find(name); original != raw.end())
            row[name] = *original;
        else
            row.erase(name);
    }
}
}  // namespace
std::shared_ptr<const ToolSource> detail::remember_conversion(const RegisteredTool& tool, double dpi) {
    check(tool.source && tool.recipe);
    const auto& saved = tool.source->records;
    auto data = J::from_msgpack(saved.begin(), saved.end());
    Row active = data.at("current"), reset = data.at("initial");
    Packages files;
    auto op = apply_fields(tool, data.at("node"), active, reset, files, dpi);
    auto current = converted(data.at("current"), active);
    auto initial = converted(data.at("initial"), reset);
    data["converted"] = {{"current", std::move(current)}, {"initial", std::move(initial)}};
    data["operation"] = {op.input, op.output, op.range};
    auto result = std::make_shared<ToolSource>(*tool.source);
    const auto bytes = J::to_msgpack(data);
    result->records.assign(bytes.begin(), bytes.end());
    return result;
}
Bytes encode(const RegisteredTool& tool, double dpi) {
    check(!tool.title.empty() && tool.title.size() <= 4096 && tool.title.find('\0') == std::string::npos &&
          std::isfinite(dpi) && dpi > 0 && tool.recipe);
    Row packets, node = Row::object(), active = Row::object(), reset = Row::object();
    if (tool.source) {
        auto& data = tool.source->records;
        packets = J::from_msgpack(data.begin(), data.end());
        node = packets.at("node");
        active = packets.at("current");
        reset = packets.at("initial");
    }
    Packages files;
    auto op = apply_fields(tool, node, active, reset, files, dpi);
    if (tool.source) {
        restore_wire_values(active, packets, "current");
        restore_wire_values(reset, packets, "initial");
        if (auto parsed = packets.find("operation");
            parsed != packets.end() && *parsed == J::array({op.input, op.output, op.range})) {
            op.input = node.value("Input", op.input);
            op.output = node.value("Output", op.output);
            op.range = node.value("Range", op.range);
        }
    }
    auto pins = [&](Row& row, const RegisteredTool& state, std::optional<std::vector<unsigned>> saved) {
        auto shown = state.visible.value_or(saved.value_or(op.pins));
        for (auto [id, on] : state.pin_changes) {
            if (!on)
                std::erase(shown, id);
            else if (std::ranges::find(shown, id) == shown.end())
                shown.push_back(id);
        }
        row["VariantShowParam"] = visible_rows(shown);
    };
    active["VariantShowSeparator"] = active.value("VariantShowSeparator", 0);
    pins(active, tool, tool.source ? tool.source->visible : std::nullopt);
    if (tool.initial) {
        pins(reset, *tool.initial, tool.source ? tool.source->initial_visible : std::nullopt);
    }
    if (reset.empty())
        reset = active;
    if (!reset.contains("VariantShowParam"))
        reset["VariantShowParam"] = active.at("VariantShowParam");
    reset["VariantShowSeparator"] = reset.value("VariantShowSeparator", 0);
    Row info = {{"NodeName", tool.title},
                {"NodeLock", node.value("Lock", 0)},
                {"NodeInputOp", op.input},
                {"NodeOutputOp", op.output},
                {"NodeRangeOp", op.range},
                {"NodeIcon", node.value("Icon", op.icon)},
                {"NodeIconColor", node.value("IconColor", 0)}};
    if (node.contains("CustomIcon"))
        info["NodeCustomIcon"] = node.at("CustomIcon");
    return database(std::move(info), std::move(active), std::move(reset), files.files);
}
}  // namespace retas::brush::sut
