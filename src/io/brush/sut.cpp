#include "../../tools/brush/taper.hpp"
#include "sut_write.hpp"
#include "sut_catalog.hpp"
#include "tool_values.hpp"
#include <charconv>
#include <set>
#include "library_data.hpp"
#include "sut_material.hpp"
#include "StudioBrushFields.hpp"
#include <nlohmann/json.hpp>
#if defined(_WIN32) && defined(_MSC_VER)
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>

namespace retas::brush::sut {
namespace {
using J = nlohmann::ordered_json;
void check(bool v) {
    if (!v)
        throw std::invalid_argument("brush.sut_invalid");
}

class Statement {
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> ptr{nullptr, sqlite3_finalize};
    std::map<std::string, int, std::less<>> names;

public:
    Statement(sqlite3* db, const char* sql) {
        sqlite3_stmt* statement{};
        auto result = sqlite3_prepare_v2(db, sql, -1, &statement, nullptr);
        ptr.reset(statement);
        check(result == SQLITE_OK && ptr && sqlite3_stmt_readonly(ptr.get()));
        for (int i = 0; i < sqlite3_column_count(statement); ++i) {
            auto name = sqlite3_column_name(statement, i);
            check(name && names.emplace(name, i).second);
        }
    }
    void bind_id(std::int64_t id) { check(sqlite3_bind_int64(ptr.get(), 1, id) == SQLITE_OK); }
    std::string optional_text(std::string_view key) const {
        return type(key) == SQLITE_TEXT && sqlite3_column_bytes(ptr.get(), find(key)) ? text(key) : std::string{};
    }
    J values(bool node = false) const {
        J result = J::object();
        for (const auto& [key, i] : names) {
            if (key == "_PW_ID" || key == "VariantID" || key == "StarKey" || key == "StarTitle" || key == "StarInitial")
                continue;
            const bool attribute = key.starts_with("Star");
            if (node != attribute)
                continue;
            const auto name = attribute ? key.substr(4) : key;
            if (type(key) == SQLITE_BLOB) {
                auto bytes = blob(key);
                result[name] = J::binary({bytes.begin(), bytes.end()});
            } else if (type(key) == SQLITE_TEXT)
                result[name] = optional_text(key);
            else if (type(key) != SQLITE_NULL)
                result[name] = scalar(key);
        }
        return result;
    }
    bool next() {
        int step = sqlite3_step(ptr.get());
        check(step == SQLITE_ROW || step == SQLITE_DONE);
        return step == SQLITE_ROW;
    }
    int find(std::string_view key) const {
        auto it = names.find(key);
        return it == names.end() ? -1 : it->second;
    }
    int type(std::string_view key) const {
        auto i = find(key);
        return i < 0 ? SQLITE_NULL : sqlite3_column_type(ptr.get(), i);
    }
    View blob(std::string_view key) const {
        if (type(key) == SQLITE_NULL)
            return {};
        check(type(key) == SQLITE_BLOB);
        int i = find(key);
        auto* data = static_cast<const std::uint8_t*>(sqlite3_column_blob(ptr.get(), i));
        int size = sqlite3_column_bytes(ptr.get(), i);
        check(size >= 0 && (!size || data));
        return {data, std::size_t(size)};
    }
    J scalar(std::string_view key) const {
        auto i = find(key);
        if (type(key) == SQLITE_INTEGER)
            return sqlite3_column_int64(ptr.get(), i);
        check(type(key) == SQLITE_FLOAT);
        auto value = sqlite3_column_double(ptr.get(), i);
        check(std::isfinite(value));
        return value;
    }
    std::string text(std::string_view key) const {
        check(type(key) == SQLITE_TEXT);
        auto i = find(key);
        auto* p = reinterpret_cast<const char*>(sqlite3_column_text(ptr.get(), i));
        auto len = sqlite3_column_bytes(ptr.get(), i);
        check(p && len > 0);
        std::string name(p, std::size_t(len));
        check(name.find('\0') == std::string::npos);
        return name;
    }
    void bind_node(const Statement& row) {
        int i = row.find("StarKey");
        check(i >= 0 && sqlite3_bind_value(ptr.get(), 1, sqlite3_column_value(row.ptr.get(), i)) == SQLITE_OK);
    }
    void bind_uuid(std::string_view key) {
        check(key.starts_with("csp-") && key.size() == 36);
        key.remove_prefix(4);
        std::array<std::uint8_t, 16> data{};
        for (auto& value : data) {
            auto r = std::from_chars(key.data(), key.data() + 2, value, 16);
            check(r.ec == std::errc{} && r.ptr == key.data() + 2);
            key.remove_prefix(2);
        }
        check(sqlite3_bind_blob(ptr.get(), 1, data.data(), 16, SQLITE_TRANSIENT) == SQLITE_OK);
    }
    std::string id(std::string_view field = "StarKey") const {
        std::string key = "csp-";
        if (type(field) == SQLITE_TEXT)
            return key + text(field);
        auto raw = blob(field);
        check(!raw.empty());
        static constexpr char digits[] = "0123456789abcdef";
        for (auto byte : raw) {
            key.push_back(digits[byte >> 4]);
            key.push_back(digits[byte & 15]);
        }
        return key;
    }
};

template <class F> void records(View data, unsigned stride, F decode) {
    Reader in(data);
    auto offset = in.u32(), count = in.u32(), length = in.u32();
    check(offset >= in.offset() && offset <= data.size() && length == stride &&
          count <= (data.size() - offset) / length);
    in.take(offset - in.offset());
    for (std::uint32_t i = 0; i < count; ++i)
        decode(in);
}
J points(View data) {
    auto list = J::array();
    records(data, 16, [&](Reader& in) {
        const auto x = in.f64(), y = in.f64();
        check(std::isfinite(x) && std::isfinite(y));
        list.push_back(J::array({x, y}));
    });
    return list;
}
J dynamics(View data) {
    Reader in(data);
    auto offset = in.u32();
    check(offset == 40 || offset == 44 || offset == 48);
    const auto flags = in.u32(), enabled = in.u32();
    J effect = J::object();
    effect["flags"] = flags & enabled;
    for (auto key : {"minimum", "tiltMin", "speedMin", "randomMin"})
        effect[key] = in.i32();
    in.take(4);
    auto pressure = in.u32(), tilt = in.u32();
    effect["tiltMax"] = offset >= 44 ? in.i32() : 100;
    auto speed = offset == 48 ? in.u32() : 0;
    const std::pair<const char*, std::uint32_t> sections[] = {{"pressure", pressure}, {"tilt", tilt}, {"speed", speed}};
    for (auto [name, size] : sections)
        if (size)
            effect[name] = points(in.take(size));
    return effect;
}
std::string identifier(std::string path) {
    std::ranges::replace(path, ':', '/');
    auto end = path.size();
    for (unsigned part = 0; part < 3; ++part) {
        if (!end)
            throw MissingMaterial();
        auto before = path.rfind('/', end - 1);
        if (before == std::string::npos) {
            if (part != 2)
                throw MissingMaterial();
            return path;
        }
        end = before;
    }
    return path.substr(end + 1);
}

struct Materials {
    sqlite3* db;
    bool embedded{};
    const Catalog* installed{};
    J assets = J::array();
    std::map<std::pair<std::string, bool>, std::size_t> indices;
    std::size_t load(std::string path, bool tip) {
        auto key = identifier(path);
        if (auto it = indices.find({key, tip}); it != indices.end())
            return it->second;
        const auto member = key.substr(key.find('/') + 1);
        std::optional<J> asset;
        if (installed) {
            auto file = material_file(*installed, path);
            try {
                asset = unpack_material(file.data, member, tip);
            } catch (const FormatError&) {
                throw MissingMaterial();
            }
            (*asset)["material"] = {{"path", file.path},
                                    {"catalog", file.catalog},
                                    {"uuid", file.uuid},
                                    {"data", J::binary({file.data.begin(), file.data.end()})}};
        } else if (embedded) {
            Statement rows(db, "SELECT * FROM MaterialFile");
            while (rows.next()) {
                if (identifier(rows.text("OriginalPath")) != key)
                    continue;
                const auto raw = rows.blob("FileData");
                if (asset) {
                    // Install and Install2 can both refer to one shared resource.
                    // Refuse an ambiguous member, but accept an identical alias.
                    const auto& prior = asset->at("material").at("data").get_binary();
                    check(std::ranges::equal(prior, raw));
                    continue;
                }
                asset = unpack_material(raw, member, tip);
                auto path = rows.text("OriginalPath");
                auto catalog = rows.optional_text("CatalogPath");
                if (catalog.empty())
                    catalog = path.substr(0, path.rfind(":data:"));
                auto& file = (*asset)["material"];
                file = {{"path", path},
                        {"catalog", catalog},
                        {"uuid", rows.optional_text("MaterialUuid")},
                        {"data", J::binary({raw.begin(), raw.end()})}};
                if (rows.type("OldMaterial") == SQLITE_INTEGER)
                    file["legacy"] = rows.scalar("OldMaterial");
                if (rows.type("InstallFolder") == SQLITE_INTEGER)
                    file["folder"] = rows.scalar("InstallFolder");
            }
        }
        if (!asset)
            throw MissingMaterial();
        auto index = assets.size();
        assets.push_back(std::move(*asset));
        indices.emplace(std::pair{std::move(key), tip}, index);
        return index;
    }
};

const J& schema() {
    static const auto info = J::parse(fields.begin(), fields.end());
    return info;
}
J settings(const Statement& row, Materials& library, bool secondary, bool normalize) {
    auto key = [&](std::string name) {
        if (!secondary)
            return name;
        if (name.starts_with("Brush"))
            name.erase(0, 5);
        name = "Dual" + name;
        if ((name == "DualPatternOrderType2" || name == "DualTextureScale2") && row.find(name) < 0)
            name.pop_back();
        return name;
    };
    J cfg = J::object();
    for (auto& [from, to] : schema().at("settings").items()) {
        if (secondary && (from.starts_with("Dual") || from.starts_with("UseDual") || from.starts_with("ChangeRGB") ||
                          from.starts_with("SyncDual")))
            continue;
        auto source = key(from);
        if (row.type(source) != SQLITE_NULL)
            cfg[to.get_ref<const std::string&>()] = row.scalar(source);
    }
    if (row.type(key("BrushUseWaterColor2")) != SQLITE_NULL)
        cfg["mix"] = row.scalar(key("BrushUseWaterColor2"));
    check(cfg.contains("size"));
    if (!cfg.contains("adaptiveWindow"))
        cfg["adaptiveWindow"] = true;
    auto blend = cfg.value("blend", 0);
    cfg["sourceBlend"] = blend;
    if (!secondary && normalize && blend == int(Composite::Multiply))
        cfg["blend"] = int(Composite::Normal);
    J eff = J::object();
    for (auto& [from, to] : schema().at("dynamics").items()) {
        auto raw = row.blob(key(from));
        if (!raw.empty())
            eff[to.get_ref<const std::string&>()] = dynamics(raw);
    }
    cfg["dynamics"] = std::move(eff);
    if (auto raw = row.blob(key("BrushSprayFixedPointArray")); !raw.empty())
        cfg["particlesXY"] = points(raw);
    if (auto raw = row.blob("BrushInOutTarget"); !raw.empty()) {
        auto tap = J::object();
        records(raw, 12, [&](Reader& r) {
            const auto prop = r.i32(), on = r.i32(), amount = r.i32();
            if (on && (prop >= 50000) == secondary)
                tap[std::to_string(secondary ? prop - 50000 : prop)] = amount;
        });
        cfg["taper"] = std::move(tap);
    }
    auto images = [&](const char* column, const char* field) {
        auto indices = J::array();
        for (auto& link : links(row.blob(key(column))))
            indices.push_back(library.load(link, std::string_view(field) == "tips"));
        cfg[field] = std::move(indices);
    };
    images("BrushPatternImageArray", "tips");
    images("TextureImage", "paper");
    auto use = key("BrushUsePatternImage");
    if (cfg.at("tips").empty() && row.type(use) != SQLITE_NULL && row.scalar(use) != 0)
        cfg["missingTip"] = true;
    if (!cfg.at("tips").empty() && row.type(use) != SQLITE_NULL && row.scalar(use) == 0)
        cfg["roundTip"] = true;
    if (secondary && row.type("DualBlendPatternByDarken2") != SQLITE_NULL)
        cfg["darkenOverlap"] = row.scalar("DualBlendPatternByDarken2");
    if (!secondary && (cfg.value("dualEnabled", 0) != 0 ||
                       (row.type("DualSize") != SQLITE_NULL && row.scalar("DualSize").get<double>() > 0))) {
        J dual;
        try {
            dual = settings(row, library, true, false);
        } catch (const MissingMaterial&) {
            if (cfg.value("dualEnabled", 0) != 0)
                throw;
            return cfg;
        }
        for (auto field : {"start", "end", "startLength", "endLength", "startUnit", "endUnit", "taperType",
                           "taperSpeed", "startRatio", "endRatio"})
            if (cfg.contains(field))
                dual[field] = cfg.at(field);
        cfg["dual"] = std::move(dual);
    }
    return cfg;
}
std::vector<Point> read_points(Reader& in, std::size_t count) {
    check(count <= 256 && count <= in.remaining() / 16);
    std::vector<Point> values;
    values.reserve(count);
    for (std::size_t k = 0; k < count; ++k)
        values.push_back({in.f64(), in.f64()});
    return values;
}
void read_gradient(studio::RampSettings& ramp, View data) {
    Reader in(data);
    auto header = in.u32(), stride = in.u32(), count = in.u32(), step = in.u32();
    check(header >= 16 && header <= data.size() && (header == 16 || header == 24) && stride == 28 && step == 16 &&
          count >= 2 && count <= 1024 && count <= (data.size() - header) / stride);
    if (header == 24) {
        auto mode = in.u32();
        ramp.luminance = in.u32();
        check(mode <= 3 && ramp.luminance <= 4);
        ramp.mix = studio::RampMix(mode);
    }
    std::vector<unsigned> curves;
    ramp.stops.clear();
    // The point lists follow the complete node table, in node order. The
    // colour binding and the optional mixing curve occupy independent bits.
    for (unsigned i = 0; i < count; ++i) {
        auto& node = ramp.stops.emplace_back();
        for (auto& color : node.rgb)
            color = std::uint16_t(in.u32() >> 16);
        node.opacity = std::uint16_t(in.u32() >> 16);
        const auto flags = in.u32(), position = in.u32(), n = in.u32();
        check(!(flags & ~0x13u) && (flags & 3u) <= 2 && position <= 32768 && n <= 256 && (n == 0 || (flags & 16)));
        node.ink = studio::RampInk(flags & 3);
        node.at = position / 32768.;
        curves.push_back(n);
    }
    for (unsigned i = 0; i < count; ++i)
        ramp.stops[i].rate = read_points(in, curves[i]);
    check(!in.remaining());
    ramp.validate();
}
// A drawing material can have a shape gesture. The output code also
// identifies an eraser independently of the configured compositing mode.
studio::Form brush_form(const Statement& row) {
    using enum studio::Form;
    auto number = [&](const char* name) {
        if (row.type(name) == SQLITE_NULL)
            return 0;
        auto value = row.scalar(name).get<double>();
        check(value >= 0 && value <= INT_MAX && value == std::trunc(value));
        return int(value);
    };
    switch (number("StarInput")) {
    case 0:
    case 10:
    case 11:
    case 12:
        return Brush;
    case 30:
        switch (number("FixedShapeKind")) {
        case 0:
            return Box;
        case 1:
            return Ellipse;
        case 2:
            return Polygon;
        }
        break;
    case 31:
        return Lasso;
    case 32:
        return number("LineCurveKind") ? Curve : Line;
    case 33: {
        const int kind = number("PolylineCurveKind");
        return kind == 3 ? Cubic : kind ? Curve : Polyline;
    }
    }
    throw std::invalid_argument("brush.sut_processor");
}
// The node specifies the kind of gesture, what to produce and whether a
// bounded region pass is required. A lasso is not necessarily a selection.
RegisteredTool operation(const Statement& row, std::string name, double dpi, bool normalize) {
    using namespace studio;
    auto scalar = [&](const char* key, double value) {
        return row.type(key) == SQLITE_NULL ? value : row.scalar(key).get<double>();
    };
    auto integer = [&](const char* key, int fallback, int lo = 0, int hi = INT_MAX) {
        auto number = scalar(key, fallback);
        check(number >= lo && number <= hi && number == std::trunc(number));
        return int(number);
    };
    auto flag = [&](const char* key, bool fallback = false) { return bool(integer(key, fallback, 0, 1)); };
    using enum Form;
    const auto input = integer("StarInput", 0);
    const auto output = integer("StarOutput", 0);
    const auto range = integer("StarRange", 0);
    const auto shape = integer("FixedShapeKind", 0);
    auto figure = shape == 1 ? Ellipse : shape == 2 ? Polygon : Box;
    const auto multiple = flag("FillReferMultiLayer");
    const auto target = integer("CloseFillReferColorType", 0, 0, 9);
    const auto blend = integer("CompositeMode", 0);
    const auto erase = blend == 27 || blend == 35;
    auto form = [&] {
        switch (input) {
        case 1:
            return integer("ZoomDragType", 1, 0, 1) ? Drag : Box;
        case 2:
        case 3:
        case 40:
        case 45:
        case 100:
            return Drag;
        case 41:
        case 70:
            return Point;
        case 110:
            return Horizontal;
        case 10:
        case 13:
        case 14:
        case 82:
        case 84:
        case 85:
        case 120:
            return Brush;
        case 30:
            return figure;
        case 31:
            return Lasso;
        case 32:
            return integer("LineCurveKind", 0) ? Curve : Line;
        case 33:
            // A continuous spline or quadratic chain accepts more than three
            // anchors. Only input 32 is the stand-alone three-point curve.
            return integer("PolylineCurveKind", 0) == 3 ? Cubic : Polyline;
        case 34:
        case 80:
            return Point;
        case 50:
            return Flood;
        case 52:
        case 62:
        case 63:
        case 91:
        case 92:
        case 93:
            return Line;
        default:
            throw std::invalid_argument("brush.sut_processor");
        }
    }();
    auto choose = [&]() -> std::string_view {
        switch (output) {
        case 1:
            return flag("ZoomExpand", true) ? "view/zoom" : "view/out";
        case 2:
            return "view/hand";
        case 3:
            return "view/rotate";
        case 40: {
            int which = integer("LayerMoveTarget", 0, 0, 2);
            if (row.type("LayerMoveTarget") == SQLITE_NULL)
                which = flag("LayerMoveGrid") ? 2 : flag("LayerMoveTone") ? 1 : 0;
            return which == 2 ? "view/grid" : which == 1 ? "view/tone" : "view/layer";
        }
        case 41:
            if (integer("SpuitReferType", 2) == 0)
                return "view/colour";
            if (integer("SpuitReferType", 2) == 1)
                return "view/filtered";
            if (integer("SpuitReferType", 2) == 2)
                return "view/display";
            break;
        case 45:
            return "view/object";
        case 70:
            return flag("TextLayoutCircularEnabled") ? "view/circle" : "view/text";
        case 100:
            return "view/light";
        case 110:
            return integer("TimeLineDragType", 1, 0, 1) ? "view/frames" : "view/cels";
        case 13:
            return flag("StampAdjustPosition", true) ? "studio/clone/aligned" : "studio/clone/fixed";
        case 14:
            return "studio/dot/pixel";
        case 20:
            if (range == 51)
                return "studio/selectRegion/shrink";
            if (range == 53)
                return "studio/selectRegion/dust";
            if (form == Flood)
                return multiple ? "studio/selectRegion/refer" : "studio/selectRegion/wand";
            if (form == Brush)
                return integer("SelectCreateType", 0) == 2 ? "studio/selectRegion/remove" : "studio/selectRegion/brush";
            if (form == Lasso)
                return flag("SelectUseSnap") ? "studio/selectRegion/magnet" : "studio/selectRegion/lasso";
            if (form == Box)
                return "studio/selectRegion/box";
            if (form == Ellipse)
                return "studio/selectRegion/ellipse";
            return "studio/selectRegion/poly";
        case 30:
            return form == Ellipse   ? "studio/figures/ellipse"
                   : form == Polygon ? "studio/figures/polygon"
                                     : "studio/figures/box";
        case 31:
            return "studio/fillRegion/lasso";
        case 32:
            return form == Curve ? "studio/figures/curve" : "studio/figures/line";
        case 33:
            if (form == Cubic)
                return "studio/figures/bezier";
            return form == Curve ? "studio/figures/curve" : "studio/figures/poly";
        case 42:
            return "studio/pickLayer/pick";
        case 50:
            return multiple ? "studio/fillRegion/all" : "studio/fillRegion/active";
        case 51:
            if (erase)
                return "studio/fillRegion/eraseClosed";
            if (target == 9)
                return integer("FillReferLayerType", 0) == 2 ? "studio/fillRegion/checked"
                                                             : "studio/fillRegion/silhouette";
            return form == Brush ? "studio/fillRegion/leftover" : "studio/fillRegion/closed";
        case 52:
            return integer("GradationShapeKind", 0) == 0 ? "studio/gradient/linear" : "studio/gradient/radial";
        case 54:
            return "studio/fillRegion/tone";
        case 53:
            return form == Brush ? "studio/fillRegion/gap" : "studio/fillRegion/dust";
        case 60:
            return form == Brush ? "studio/comic/pen" : form == Box ? "studio/comic/rect" : "studio/comic/poly";
        case 61:
            return form == Ellipse ? "studio/comic/oval"
                   : form == Box   ? "studio/comic/box"
                   : form == Brush ? "studio/comic/custom"
                                   : "studio/comic/curved";
        case 62:
            return integer("BalloonTailType", 0) ? "studio/comic/thought" : "studio/comic/tail";
        case 63:
            return "studio/comic/divide";
        case 64:
            form = input == 30 ? Ellipse : form == Cubic ? Cubic : Polyline;
            return input == 30 ? "studio/effects/focus" : "studio/effects/curve";
        case 65:
            if (!curve_input(form))
                form = Polyline;
            return "studio/effects/speed";
        case 80: {
            static constexpr std::string_view actions[]{
                "studio/node/move",  "studio/node/add",     "studio/node/delete", "studio/node/corner",
                "studio/node/width", "studio/node/opacity", "studio/node/split"};
            return actions[integer("VectorPointOperation", 0, 0, 6)];
        }
        case 81:
            if (flag("VectorUseConnect"))
                return "native/join";
            if (flag("VectorUseSmooth", true) || flag("VectorUseDust") || flag("VectorChangeCurveKind"))
                return "native/smooth";
            break;
        case 82:
            return "native/push";
        case 83:
            return "native/width";
        case 84:
            return "studio/redraw/width";
        case 85:
            return "studio/redraw/line";
        case 90:
            return form == Brush                           ? "studio/ruler/pen"
                   : input == 30                           ? "studio/ruler/figure"
                   : curve_input(form) || form == Polyline ? "studio/ruler/curve"
                   : form == Line                          ? "studio/ruler/line"
                                                           : "studio/ruler/pen";
        case 91:
            switch (integer("SpecialRulerKind", 0)) {
            case 0:
                return "studio/ruler/parallel";
            case 1:
                return "studio/ruler/radial";
            case 2:
                form = Polyline;
                return "studio/ruler/radialCurve";
            case 3:
                form = Ellipse;
                return "studio/ruler/circle";
            case 4:
                return "studio/ruler/guide";
            case 5:
                form = Polyline;
                return "studio/ruler/parallelCurve";
            case 6:
                form = Polyline;
                return "studio/ruler/multipleCurve";
            }
            break;
        case 92:
            return "studio/ruler/perspective";
        case 93:
            return "studio/ruler/symmetry";
        case 120: {
            static constexpr std::string_view modes[]{"push",  "expand",    "pinch",  "left",
                                                      "right", "clockwise", "counter"};
            return recipe(std::string("studio/liquify/") + std::string(modes[integer("LiquifyOperation", 0, 0, 6)]))
                ->id;
        }
        }
        throw std::invalid_argument("brush.sut_processor");
    };
    auto* route = recipe(choose());
    if (!route || !accepts_input(*route, form) ||
        (range != 0 && !(range == 51 && route->area == AreaRule::Enclosed) &&
         !(range == 53 && route->area == AreaRule::Particles)))
        throw std::invalid_argument("brush.sut_processor");
    auto cfg = ProcessSettings::from(*route);
    cfg.input = form;
    cfg.working_dpi = dpi;
    parameters::read(row.values(), cfg.parameters);
    if ((route->output == Output::Divide && cfg.parameters.cut_curve) ||
        ((route->output == Output::Tail || route->output == Output::Thought) && cfg.parameters.tail_curve))
        cfg.input = Form::Polyline;
    auto to_px = [&](const char* key, const char* unit, double fallback) {
        auto length = pixels_in(scalar(key, fallback), integer(unit, 0, 0, 8), dpi);
        check(std::isfinite(length) && std::abs(length) <= INT_MAX);
        return length;
    };
    double diameter = to_px("BrushSize", "BrushSizeUnit", cfg.diameter);
    if (route->output == Output::Magnetic)
        diameter = 2 * to_px("SelectSnapSize", "SelectSnapSizeUnit", diameter * .5);
    if (route->area == AreaRule::Particles && form != Brush)
        diameter = to_px("DustSize", "DustSizeUnit", diameter);
    if (route->tool == Tool::Effects)
        diameter = to_px("StreamBrushSize", "StreamBrushSizeUnit", diameter);
    check(diameter >= 0 && diameter <= INT_MAX);
    cfg.diameter = std::max(1, int(std::round(diameter)));
    cfg.millimeters = 25.4 * (diameter > 0 ? diameter : 1) / dpi;
    cfg.opacity = integer("Opacity", 100, 0, 100);
    cfg.combine = integer("SelectCreateType", cfg.combine, 0, 3);
    cfg.select_move = flag("SelectMoveImage");
    cfg.stabilization = integer("FlickerReduction", 0, 0, 1000);
    cfg.antialias_level = integer("AntiAlias", 0, 0, 3);
    cfg.stabilize_speed = flag("FlickerReductionBySpeed");
    cfg.stabilize_adaptive = flag("FlickerReductionBySpeedType");
    cfg.snap_symmetry = flag("EnableSnapSymmetry");
    cfg.shape_snap = flag("ShapeEnableSnap", true);
    cfg.snap_lines = flag("SelectUseSnap", route->output == Output::Magnetic);
    cfg.snap_centers = flag("SelectSnapToVectorCenter");
    cfg.snap_off = integer("SelectSnapOffCondition", 0, 0, 3);
    cfg.lasso_mode = integer("SelectOperationMethod", 0, 0, 1);
    cfg.snap_radius =
        std::clamp(to_px("SelectSnapSize", "SelectSnapSizeUnit", cfg.snap_lines ? diameter / 2 : 100), .1, 4096.);
    cfg.use_copy_source = flag("StampSetReferPointMode", cfg.use_copy_source);
    if (route->output == Output::Symmetry)
        cfg.copies = integer("SymmetryRulerLineNumber", 2, 2, 32);
    if (form == Polygon)
        cfg.copies = integer("FixedShapeVertexNumber", 6, 3, 32);
    if (route->output == Output::Speed)
        cfg.copies = integer("ParallelStreamMaxLineNumber", cfg.copies, 1, 65535);
    if (route->tool == Tool::Liquify) {
        cfg.strength = integer("LiquifyStrength", cfg.strength, 0, 100);
        cfg.hardness = integer("LiquifyDensity", cfg.hardness, 0, 100);
        cfg.dragged_only = flag("LiquifyReferDraggedArea", cfg.dragged_only);
        cfg.anti_alias = flag("LiquifyAntiAlias", cfg.anti_alias);
        if (auto raw = row.blob("LiquifyStrengthEffector"); !raw.empty())
            cfg.pressure = (dynamics(raw).value("flags", 0) & 16) != 0;
    }
    if (output == 13)
        cfg.hardness = integer("BrushHardness", cfg.hardness, 0, 100);
    if (output == 84)
        if (auto data = row.blob("BrushSizeEffector"); !data.empty())
            cfg.pressure = (dynamics(data).value("flags", 0) & 16) != 0;
    if (output == 3) {
        cfg.view.snap = flag("RotateLockAngle");
        cfg.view.degrees = integer("RotateLockAngleStep", 45, 1, 180);
        cfg.view.reset_on_double = flag("RotateDoubleClick", true);
    }
    if (output == 40)
        cfg.view.pick_under_pointer = flag("LayerMoveClicked");
    if (output == 41) {
        if (route->output == Output::PickFiltered) {
            cfg.omit_paper = flag("SpuitNotReferPaper");
            cfg.omit_text = flag("SpuitNotReferText");
            cfg.omit_balloons = flag("SpuitNotReferBalloon");
            cfg.omit_draft = flag("SpuitNotReferDraft");
            cfg.omit_locked = flag("SpuitNotReferLocked");
        }
        cfg.view.preview = flag("SpuitShowColorCursorByPen");
        cfg.diameter = 1;
        if (flag("SpuitUseAroundPixel"))
            cfg.diameter =
                int(std::clamp(std::round(to_px("SpuitAroundPixel", "SpuitAroundPixelUnit", 1.)), 1., 1024.));
    }
    if (output == 42) {
        cfg.omit_paper = flag("SelectLayerNotSelectMonochromeFill", true);
        cfg.omit_text = flag("SelectLayerNotSelectText");
        cfg.omit_locked = flag("SelectLayerNotSelectLocked");
        cfg.omit_draft = flag("SelectLayerNotSelectDraft");
    }
    if (output == 70) {
        if (row.type("TextFontName") != SQLITE_NULL) {
            cfg.view.font = row.text("TextFontName");
            (void)J(cfg.view.font).dump();
            check(cfg.view.font.size() <= 1024);
        }
        if (route->output == Output::CircularText) {
            auto& arc = cfg.view.arc;
            const double r = scalar("TextLayoutCircularRadius", 100.);
            check(r > 0 && r <= 65535);
            arc.radius = unsigned(std::max(1., std::round(r)));
            arc.inward = flag("TextLayoutCircularDirection");
            arc.justify = flag("TextLayoutCircularJustify");
        }
        auto font_size = scalar("TextFontSize", 12.);
        check(font_size > 0 && font_size <= 2048);
        cfg.view.text_size = unsigned(std::max(1., std::round(font_size)));
    }
    if (output == 110)
        cfg.view.reverse = !flag("TimeLineNext", true);
    if (output == 52) {
        auto& ramp = cfg.ramp;
        ramp.shape = RampShape(integer("GradationShapeKind", 0, 0, 2));
        ramp.edge = RampEdge(integer("GradationRepeatType", 0, 0, 3));
        ramp.center = flag("ShapeStartCenter", true);
        ramp.dither = flag("GradationDither");
        ramp.new_layer = flag("GradationMakeLayer") && !erase;
        ramp.angle_step = flag("LineLockAngle") ? scalar("LineLockAngleStep", 45.) : 0.;
        read_gradient(ramp, row.blob("GradationData"));
    } else if (output == 54) {
        cfg.ramp.black = BoundaryInk(integer("ContourFillUseBlack", 0, 0, 2));
        cfg.ramp.clear = BoundaryInk(integer("ContourFillUseTrans", 0, 0, 2));
        if (auto bytes = row.blob("ContourFillBlendGraph"); !bytes.empty()) {
            Reader in(bytes);
            check(in.u32() == 12);
            unsigned count = in.u32();
            check(in.u32() == 16);
            cfg.ramp.density = read_points(in, count);
            check(!in.remaining());
            cfg.ramp.validate();
        }
    }
    if (route->tool == Tool::FillRegion || route->tool == Tool::SelectRegion) {
        cfg.all_layers = multiple;
        cfg.source = FillSource(integer("FillReferLayerType", 0, 0, 3));
        cfg.omit_self = flag("FillNotReferCurrent");
        cfg.omit_text = flag("FillNotReferText");
        cfg.omit_balloons = flag("FillNotReferBalloon");
        cfg.image_border = flag("FillReferFrame", true);
        cfg.include_centerline = flag("FillIncludeVectorCenter");
        cfg.omit_locked = flag("FillNotReferLocked");
        cfg.omit_paper = flag("FillNotReferPaper", true);
        cfg.omit_draft = flag("FillNotReferDraft");
        cfg.narrow = flag("FillSoakIntoNarrowArea", true);
        cfg.anti_alias = flag("FillAntiAlias", cfg.anti_alias);
        cfg.contiguous = flag("FillContinuousPixel", true);
        cfg.centerline = flag("FillReferVectorCenter");
        if (range == 51 || output == 51)
            cfg.closed = ClosedTarget(target);
        cfg.color_margin = std::clamp(scalar("FillColorMargin", 10), 0., 100.);
        cfg.tolerance = unsigned(std::lround(cfg.color_margin * 255. / 100));
        cfg.gap = unsigned(std::round(std::clamp(to_px("FillCloseGap", "FillCloseGapUnit", 5), 0., 64.)));
        cfg.grow = int(std::round(std::clamp(to_px("FillExpandLength", "FillExpandLengthUnit", 0), -64., 64.)));
        cfg.gap_zero = !cfg.gap;
        cfg.grow_zero = !cfg.grow;
        cfg.close_gaps(flag("FillUseCloseGap"));
        cfg.expand_region(flag("FillUseExpand"));
        cfg.corners = integer("FillExpandType", 2, 0, 2);
    }
    if (route->tool == Tool::FillRegion || route->tool == Tool::SelectRegion || route->tool == Tool::Gradient ||
        route->tool == Tool::Figure || route->tool == Tool::Comic || route->tool == Tool::Effects) {
        cfg.erase = erase;
        if (!erase && !(normalize && blend == int(Composite::Multiply))) {
            constexpr int ids[]{0, 2, 8, 14, 16, 15, 1, 7, 11, 5, 21, 22, 3, 9, 4, 18, 17, 19, 20};
            auto found = std::ranges::find(ids, blend);
            if (found != std::end(ids))
                cfg.blend = unsigned(found - std::begin(ids));
        }
    }
    RegisteredTool result{row.id(), std::move(name), route, std::move(cfg)};
    if (output == 81 || output == 82 || output == 83) {
        auto length = [&](const char* field, const char* unit, double fallback, int& px, double& mm,
                          double multiplier = 1., int max_px = 4096) {
            auto n = to_px(field, unit, fallback) * multiplier;
            check(n > 0 && n <= max_px);
            px = std::max(1, int(std::round(n)));
            mm = 25.4 * n / dpi;
            check(std::isfinite(mm) && mm > 0);
        };
        auto range_options = [&](auto& target) {
            length("BrushSize", "BrushSizeUnit", 30., target.pen_width_px, target.pen_width_mm);
            target.sync_view_scale = flag("BrushSizeSyncViewScale");
            if (auto raw = row.blob("BrushSizeEffector"); !raw.empty())
                target.pressure_on = (dynamics(raw).value("flags", 0) & 16) != 0;
            target.pen_type = form == Box ? 1 : form == Polyline ? 2 : form == Lasso ? 3 : 0;
        };
        if (route->tool == Tool::Join) {
            auto& v = result.correction.emplace<JointLineSettings>();
            range_options(v.range);
            v.pair_endpoints = true;
            v.gap_px = integer("VectorConnectLevel", 10, 1, 100);
            v.gap_mm = v.gap_px * 25.4 / dpi;
            v.allow_different = flag("VectorConnectDifferent");
            v.smooth_line = flag("VectorUseSmooth");
            v.simplify_level = integer("VectorSmoothLevel", 2, 1, 100);
            v.simplify_corner = flag("VectorSmoothCorner");
            v.simplify_whole = flag("VectorWholeForSmooth");
        } else if (route->tool == Tool::Smooth) {
            auto& v = result.correction.emplace<LineSmoothToolSettings>();
            range_options(v);
            v.smooth_level = integer("VectorSmoothLevel", 2, 1, 100);
            v.smooth_corner = flag("VectorSmoothCorner");
            v.whole_line = flag("VectorWholeForSmooth");
        } else if (route->tool == Tool::Push) {
            auto& v = result.correction.emplace<LinePushSettings>();
            // The stored effect area is a diameter. The native search
            // accepts a radius in document pixels or millimetres.
            length("VectorPinchArea", "VectorPinchAreaUnit", 30, v.area_px, v.area_mm, .5, 2896);
            v.sync_view_scale = true;
            v.pinch_level = integer("VectorPinchLevel", 10, 1, 100);
            v.mode = LinePushMode(integer("VectorPinchOperation", 0, 0, 2));
            v.pressure = flag("VectorPressureForPinchLevel", true);
            v.add_vertex = flag("VectorAddVeretexByPinch");
            v.connect = flag("VectorConnectByPinch");
        } else {
            auto& v = result.correction.emplace<LineVolumeSettings>();
            range_options(v.range);
            v.type = integer("LineWidthOperation", 0, 0, 4);
            v.whole_line = flag("VectorWhole");
            length("LineWidthAddValue", "LineWidthAddValueUnit", 1, v.add_px, v.add_mm);
            length("LineWidthSubtractValue", "LineWidthSubtractValueUnit", 1, v.sub_px, v.sub_mm);
            length("LineWidthConstantValue", "LineWidthConstantValueUnit", 5, v.const_px, v.const_mm);
            v.mult = scalar("LineWidthMultiplyValue", 1.1);
            v.div = scalar("LineWidthDivideValue", .9);
            check(v.mult >= 1 && v.mult <= 100 && v.div > 0 && v.div <= 1);
            v.keep_core = flag("LineWidthRemainCoreLine");
            v.sampling = flag("VectorAddVertexByLineWidth", true) ? LineVolumeSettings::Sampling::Transition
                                                                  : LineVolumeSettings::Sampling::Existing;
            auto n = to_px("LineWidthSmoothLengthValue", "LineWidthSmoothLengthUnit", 70);
            check(n >= 0 && n <= 4096);
            v.transition_px = int(std::round(n));
            v.transition_mm = n * 25.4 / dpi;
        }
    }
    return result;
}
auto snapshot(Bytes& bytes) {
    check(!bytes.empty() && bytes.size() <= std::size_t(INT64_MAX));
    sqlite3* raw{};
    const auto result =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    check(result == SQLITE_OK);
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    sqlite3_db_config(raw, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
#endif
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
#endif
    check(sqlite3_deserialize(raw, "main", bytes.data(), bytes.size(), bytes.size(), SQLITE_DESERIALIZE_READONLY) ==
          SQLITE_OK);
    check(sqlite3_set_authorizer(
              raw,
              [](void*, int action, const char* table, const char*, const char* schema, const char* context) {
                  if (context)
                      return SQLITE_DENY;
                  if (action == SQLITE_SELECT)
                      return SQLITE_OK;
                  if (action != SQLITE_READ || !schema || std::string_view(schema) != "main" || !table)
                      return SQLITE_DENY;
                  return std::string_view(table) == "Node" || std::string_view(table) == "Variant" ||
                                 std::string_view(table) == "MaterialFile" || std::string_view(table) == "Manager"
                             ? SQLITE_OK
                             : SQLITE_DENY;
              },
              nullptr) == SQLITE_OK);
    return db;
}
Collection read_db(const std::filesystem::path& file, bool multiply_to_normal, double dpi, const Catalog* installed,
                   std::string_view id) {
    check(std::isfinite(dpi) && dpi > 0);
    Collection resultSet;
    auto bytes = read_file(file);
    auto db = snapshot(bytes);
    auto* raw = db.get();
    Statement node(raw, "SELECT * FROM Node LIMIT 0");
    std::string query = "SELECT n.NodeUuid AS StarKey,n.NodeName AS StarTitle,";
    if (node.find("NodeInputOp") >= 0 && node.find("NodeOutputOp") >= 0)
        query += "n.NodeInputOp AS StarInput,n.NodeOutputOp AS StarOutput,";
    if (node.find("NodeRangeOp") >= 0)
        query += "n.NodeRangeOp AS StarRange,";
    if (node.find("NodeInitVariantID") >= 0)
        query += "n.NodeInitVariantID AS StarInitial,";
    for (const auto key : {"Icon", "IconColor", "CustomIcon", "Lock", "InstalledVersion"})
        if (node.find(std::string("Node") + key) >= 0)
            query += std::string("n.Node") + key + " AS Star" + key + ",";
    const auto reset_query =
        query + "v.* FROM Node n JOIN Variant v ON v.VariantID=n.NodeInitVariantID WHERE n.NodeUuid=?";
    query += "v.* FROM Node n JOIN Variant v ON v.VariantID=n.NodeVariantID";
    if (installed)
        query += " WHERE n.NodeUuid=?";
    Statement rows(raw, query.c_str());
    if (installed)
        rows.bind_uuid(id);
    sqlite3_stmt* tables{};
    int status = sqlite3_prepare_v2(raw, "SELECT * FROM MaterialFile LIMIT 0", -1, &tables, nullptr);
    sqlite3_finalize(tables);
    Materials library{raw, status == SQLITE_OK, installed};
    auto entries = J::array();
    while (rows.next()) {
        auto title = rows.text("StarTitle");
        const auto begin = title.find_first_not_of(" \r\n\t");
        check(begin != std::string::npos);
        title = title.substr(begin, title.find_last_not_of(" \r\n\t") - begin + 1);
        // Keep malformed text out of the UI and its persistent catalogs.
        (void)J(title).dump();
        std::unique_ptr<Statement> reset;
        J initial = J::object();
        if (rows.type("StarInitial") == SQLITE_INTEGER) {
            auto id = rows.scalar("StarInitial").get<std::int64_t>();
            if (id > 0) {
                reset = std::make_unique<Statement>(raw, reset_query.c_str());
                reset->bind_node(rows);
                if (reset->next())
                    initial = reset->values();
                else
                    reset.reset();
            }
        }
        const auto state =
            J::to_msgpack({{"node", rows.values(true)}, {"current", rows.values()}, {"initial", std::move(initial)}});
        if (rows.type("StarOutput") != SQLITE_NULL) {
            auto op = rows.scalar("StarOutput");
            if (op != 10 && op != 11 && op != 12 && op != 0) {
                resultSet.tools.push_back(operation(rows, std::move(title), dpi, multiply_to_normal));
                auto& tool = resultSet.tools.back();
                auto outline = [&](RegisteredTool& value, const Statement& row) {
                    auto kind = value.recipe->tool;
                    if ((kind != studio::Tool::Figure && kind != studio::Tool::Comic) ||
                        row.type("BrushSize") == SQLITE_NULL)
                        return;
                    Materials materials{raw, library.embedded, installed};
                    auto pen = settings(row, materials, false, multiply_to_normal);
                    J entry = {{"id", value.id}, {"title", value.title}, {"settings", std::move(pen)}};
                    auto brushes = library_data::decode({{"version", 2},
                                                         {"assets", std::move(materials.assets)},
                                                         {"presets", J::array({std::move(entry)})}});
                    value.settings.outline = brushes.front().style;
                };
                outline(tool, rows);
                if (reset) {
                    // Initial variants have no Node fields of their own.
                    // Resolve them with this node's gesture, target and range.
                    auto base = operation(*reset, tool.title, dpi, multiply_to_normal);
                    try {
                        outline(base, *reset);
                    } catch (const MissingMaterial&) {
                    }
                    tool.initial = std::make_shared<const RegisteredTool>(std::move(base));
                }
                tool.source = decode_source(state);
                tool.source = detail::remember_conversion(tool, dpi);
                continue;
            }
        }
        auto cfg = settings(rows, library, false, multiply_to_normal);
        entries.push_back({{"id", rows.id()}, {"title", std::move(title)}, {"settings", std::move(cfg)}});
        auto& entry = entries.back();
        entry["native"] = J::binary(state);
        if (reset && reset->type("BrushSize") != SQLITE_NULL) {
            try {
                entry["initial"] = settings(*reset, library, false, multiply_to_normal);
            } catch (const MissingMaterial&) {
                // Some source files ship the active material only. Preserve
                // the reset record without inventing a replacement texture.
            }
        }
        auto gesture = brush_form(rows);
        if (gesture != studio::Form::Brush)
            entries.back()["gesture"] = studio::input_name(gesture);
        if (rows.type("StarOutput") != SQLITE_NULL && rows.scalar("StarOutput") == 12) {
            entries.back()["eraserTool"] = true;
            if (rows.type("CompositeMode") == SQLITE_NULL)
                entries.back()["settings"]["blend"] = int(Composite::Erase);
        }
    }
    check(!entries.empty() || !resultSet.tools.empty());
    if (entries.empty())
        return resultSet;
    J root;
    root["version"] = 2;
    root["assets"] = std::move(library.assets);
    root["presets"] = std::move(entries);
    resultSet.brushes = library_data::decode(root);
    for (auto& preset : resultSet.brushes)
        preset.source = detail::remember_conversion(drawing_tool(preset), dpi);
    return resultSet;
}
}  // namespace
Collection read_collection(const std::filesystem::path& file, bool normalize, double dpi) {
    return read_db(file, normalize, dpi, nullptr, {});
}
Collection read_installed(const Catalog& catalog, std::string_view id, bool normalize, double dpi) {
    return read_db(catalog.database, normalize, dpi, &catalog, id);
}
std::vector<CatalogEntry> list(const Catalog& catalog) {
    auto bytes = read_file(catalog.database);
    auto db = snapshot(bytes);
    Statement manager(db.get(), "SELECT RootUuid FROM Manager");
    check(manager.next());
    struct Node {
        CatalogEntry entry;
        std::string child, next;
        bool preset;
    };
    std::map<std::string, Node> tree;
    Statement rows(
        db.get(),
        "SELECT NodeUuid,NodeName,NodeFirstChildUuid,NodeNextUuid,NodeVariantID,NodeInputOp,NodeOutputOp,NodeRangeOp FROM Node");
    while (rows.next()) {
        auto id = rows.id("NodeUuid");
        auto number = [&](std::string_view k) { return rows.type(k) == SQLITE_NULL ? 0 : rows.scalar(k).get<int>(); };
        auto title = rows.optional_text("NodeName");
        (void)J(title).dump();
        Node node{{id, title, {}, number("NodeInputOp"), number("NodeOutputOp"), number("NodeRangeOp")},
                  rows.id("NodeFirstChildUuid"),
                  rows.id("NodeNextUuid"),
                  number("NodeVariantID") > 0};
        check(tree.emplace(id, std::move(node)).second);
    }
    std::vector<CatalogEntry> result;
    struct Branch {
        std::string id, path, box;
    };
    std::vector<Branch> pending{{manager.id("RootUuid"), {}, {}}};
    while (!pending.empty()) {
        auto [id, parent, box] = std::move(pending.back());
        pending.pop_back();
        auto handle = tree.extract(id);
        check(!handle.empty());
        auto& n = handle.mapped();
        if (n.next != "csp-00")
            pending.push_back({n.next, parent, box});
        if (n.child != "csp-00") {
            check(parent.size() + n.entry.title.size() <= 16384);
            pending.push_back(
                {n.child, parent.empty() ? n.entry.title : parent + " / " + n.entry.title, n.entry.title});
        }
        if (n.preset) {
            n.entry.group = std::move(parent);
            n.entry.box = std::move(box);
            result.push_back(std::move(n.entry));
        }
    }
    return result;
}
Library read(const std::filesystem::path& file, bool normalize) {
    auto collection = read_collection(file, normalize, 200.);
    if (!collection.tools.empty())
        throw std::invalid_argument("brush.sut_processor");
    return std::move(collection.brushes);
}
}  // namespace retas::brush::sut
