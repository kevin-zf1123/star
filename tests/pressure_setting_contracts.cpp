#include "retas/pressure_setting.hpp"
#include "retas/raster_stroke_session.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F action, const char* why) {
    bool failed{};
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
void same_pixels(const Raster& a, const Raster& b) {
    check(a.width == b.width && a.height == b.height && a.depth == b.depth, "stroke dimensions remain equal");
    for (int y = 0; y < a.height; ++y)
        for (int x = 0; x < a.width; ++x)
            check(a.pixel(x, y) == b.pixel(x, y),
                  "complete pressure-driven stroke pixels match explicit native samples");
}
void defaults_and_files() {
    PressureSetting s;
    check(s.count == 2 && s.points == std::array<PressureControlPoint, 4>{{{0, 0}, {255, 255}, {0, 0}, {0, 0}}},
          "native four-slot defaults");
    for (unsigned i = 0; i < 256; ++i)
        check(s.table[i] == i, "default LUT is identity");
    const auto bytes = encode_pressure_setting(s);
    check(bytes.size() == 292 && bytes[8] == 255 && bytes[9] == 0 && bytes[12] == 255 && bytes[288] == 2 &&
              bytes[289] == 0,
          "external fixed prefix uses little endian and has no magic");
    for (std::size_t n = 0; n < 292; ++n)
        rejects([&] { decode_pressure_setting(std::span(bytes).first(n)); }, "short external pressure file rejects");
    s.count = INT32_MIN;
    s.points[3] = {INT32_MIN, INT32_MAX};
    for (unsigned i = 0; i < 256; ++i)
        s.table[i] = std::uint8_t(255 - i);
    auto raw = encode_pressure_setting(s);
    raw.push_back(0xee);
    check(decode_pressure_setting(raw) == s && encode_pressure_setting(decode_pressure_setting(raw)).size() == 292,
          "external import keeps every inactive/raw field and stored LUT, ignores trailing bytes");
    check(remap_pressure(s, 0, PressureInputSource::Tablet) == 1 &&
              remap_pressure(s, 1, PressureInputSource::Tablet) == 0,
          "raw import consumes LUT without validating dormant point metadata");
    rejects([&] { rebuild_pressure_setting(s); }, "unsafe imported count cannot rebuild");
}
void numerical() {
    {
        PressureSetting s;
        s.count = 3;
        s.points = {{{0, 0}, {32, 255}, {255, 80}, {0, 0}}};
        // Independently evaluated exact rational Bernstein samples, rounded
        // to the native thousandth/tie rule before discrete table writes.
        constexpr std::array<std::uint8_t, 256> expected{
            3,   11,  17,  23,  29,  34,  39,  43,  47,  51,  55,  59,  62,  65,  68,  71,  74,  77,  80,  82,
            85,  87,  89,  92,  94,  96,  98,  100, 101, 103, 105, 107, 108, 110, 111, 113, 114, 116, 117, 118,
            120, 121, 122, 123, 124, 125, 127, 128, 129, 129, 130, 131, 132, 133, 134, 135, 135, 136, 137, 138,
            138, 139, 139, 140, 141, 141, 142, 142, 143, 143, 144, 144, 145, 145, 146, 146, 146, 147, 147, 147,
            148, 148, 148, 149, 149, 149, 149, 149, 150, 150, 150, 150, 150, 150, 151, 151, 151, 151, 151, 151,
            151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 151, 150, 150,
            150, 150, 150, 150, 150, 149, 149, 149, 149, 149, 148, 148, 148, 148, 147, 147, 147, 147, 146, 146,
            146, 145, 145, 145, 145, 144, 144, 144, 143, 143, 143, 142, 142, 141, 141, 141, 140, 140, 140, 139,
            139, 138, 138, 137, 137, 137, 136, 136, 135, 135, 134, 134, 133, 133, 132, 132, 131, 131, 130, 130,
            129, 129, 128, 128, 127, 127, 126, 126, 125, 125, 124, 123, 123, 122, 122, 121, 120, 120, 119, 119,
            118, 118, 117, 116, 116, 115, 115, 114, 113, 113, 112, 111, 111, 110, 109, 109, 108, 107, 107, 106,
            106, 105, 104, 103, 103, 102, 101, 100, 100, 99,  98,  98,  97,  96,  96,  95,  94,  93,  93,  92,
            91,  91,  90,  89,  88,  88,  87,  86,  85,  84,  84,  83,  82,  81,  81,  80};
        check(rebuild_pressure_setting(s).table == expected,
              "complete non-linear pressure LUT matches independent rational literals");
    }
    {
        PressureSetting s;
        s.count = 4;
        s.points = {{{20, 5}, {250, 250}, {0, 60}, {235, 240}}};
        // Independently evaluated exact rational Bernstein samples, rounded
        // to the native thousandth/tie rule before discrete table writes.
        constexpr std::array<std::uint8_t, 256> expected{
            5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,   5,
            5,   6,   7,   9,   9,   11,  11,  13,  13,  15,  16,  17,  18,  19,  20,  22,  22,  23,  25,  25,
            27,  28,  29,  30,  31,  32,  33,  34,  35,  37,  38,  39,  40,  41,  42,  43,  44,  45,  47,  48,
            49,  50,  51,  52,  53,  54,  55,  57,  58,  59,  60,  61,  63,  64,  65,  66,  67,  68,  69,  70,
            72,  73,  74,  75,  76,  78,  79,  80,  81,  82,  84,  85,  86,  87,  89,  90,  91,  92,  94,  95,
            96,  98,  99,  100, 101, 103, 104, 105, 107, 108, 109, 111, 112, 114, 115, 116, 118, 120, 121, 123,
            124, 126, 128, 130, 132, 134, 137, 155, 156, 157, 158, 159, 160, 161, 162, 162, 163, 164, 165, 166,
            167, 167, 168, 169, 170, 171, 171, 172, 173, 174, 175, 175, 176, 177, 178, 179, 179, 180, 181, 182,
            182, 183, 184, 185, 186, 187, 187, 188, 189, 189, 190, 191, 192, 193, 193, 194, 195, 196, 196, 197,
            198, 199, 200, 200, 201, 202, 203, 203, 204, 205, 206, 206, 207, 208, 209, 210, 210, 211, 212, 212,
            213, 214, 215, 216, 217, 217, 218, 219, 220, 220, 221, 222, 222, 223, 224, 225, 226, 227, 227, 228,
            228, 229, 230, 231, 232, 232, 233, 234, 235, 235, 236, 237, 238, 238, 239, 240, 240, 240, 240, 240,
            240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 240};
        check(rebuild_pressure_setting(s).table == expected,
              "complete non-linear pressure LUT matches independent rational literals");
    }
    PressureSetting s;
    check(rebuild_pressure_setting(s) == s, "two-point default remains identity");
    s.points[0] = {100, 0};
    s.points[1] = {200, 255};
    s = rebuild_pressure_setting(s);
    check(s.table[99] == 0 && s.table[100] == 2 && s.table[101] == 5 && s.table[150] == 129 && s.table[199] == 254 &&
              s.table[200] == 255,
          "binary64 slope2.55 yields negative near-integer intercept -253 through native rounding");
    s.points[1].y = 250;
    s = rebuild_pressure_setting(s);
    check(s.table[101] == 2 && s.table[103] == 7 && s.table[199] == 247, "exact two-point half ties round toward zero");
    s.points[0] = {77, 40};
    s.points[1] = {77, 210};
    s = rebuild_pressure_setting(s);
    check(s.table[76] == 40 && s.table[77] == 210, "equal endpoint x uses prefix and final tail");
    s.points[0] = {200, 11};
    s.points[1] = {50, 99};
    s = rebuild_pressure_setting(s);
    check(s.table[49] == 11 && s.table[50] == 99 && s.table[255] == 99,
          "reversed endpoint branch order retains native overlap overwrite");
    s = PressureSetting{};
    s.points[2] = {INT32_MIN, INT32_MAX};
    check(rebuild_pressure_setting(s) == s, "inactive coordinates do not constrain curve generation");
    for (int value : {-1, 256}) {
        auto invalid = s;
        invalid.points[0].x = value;
        rejects([&] { rebuild_pressure_setting(invalid); }, "active coordinates outside table reject before writes");
    }
    PressureSetting identity;
    check(remap_pressure(identity, .5, PressureInputSource::Tablet) == 127.0 / 255 &&
              remap_pressure(identity, 1, PressureInputSource::Tablet) == 1,
          "native pressure index truncates before LUT normalization");
    const auto edge = 128.0 / 255;
    check(remap_pressure(identity, edge, PressureInputSource::Tablet) == 128.0 / 255 &&
              remap_pressure(identity, std::nextafter(edge, 0.0), PressureInputSource::Tablet) == 127.0 / 255,
          "pressure quantization boundary retains binary64 multiplication");
    for (double invalid :
         {-1.0, 2.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        rejects([&] { remap_pressure(identity, invalid, PressureInputSource::Tablet); },
                "unsafe tablet sample rejects");
    check(remap_pressure(identity, std::numeric_limits<double>::quiet_NaN(), PressureInputSource::Mouse) == 1,
          "mouse literal bypass does not inspect raw pressure");
}

void preferences() {
    PressureSetting s;
    s.points[0] = {30, 17};
    s.points[1] = {230, 211};
    s.points[2] = {INT32_MIN, INT32_MAX};
    s.table.fill(9);
    const auto records = store_pressure_setting_preferences(s);
    check(records.size() == 3 && records[1].label == ascii("CtrlPoint%d1") && records[2].label == ascii("CtrlPoint%d2"),
          "native literal percent-d key spelling");
    check(records[1].payload == Bytes{0, 0, 0, 30, 0, 0, 0, 17} && records[0].payload == Bytes{0, 0, 0, 2},
          "PFF POINT and count are big endian");
    const auto loaded = load_pressure_setting_preferences(records, s);
    check(loaded == rebuild_pressure_setting(s) && loaded.points[2] == s.points[2],
          "PFF load rebuilds rather than importing LUT and preserves inactive points");
    auto no_count = records;
    no_count.erase(no_count.begin());
    check(load_pressure_setting_preferences(no_count, s) == loaded,
          "missing count retains current count then reads points");
    auto missing = records;
    missing.erase(missing.begin() + 2);
    check(load_pressure_setting_preferences(missing, s) == PressureSetting{},
          "any missing active point resets complete object");
    auto bad = records;
    bad.insert(bad.begin() + 1, {ascii("CtrlPoint%d1"), Bytes{1}});
    check(load_pressure_setting_preferences(bad, s) == PressureSetting{},
          "wrong-width first point resets despite later valid duplicate");
    auto count_bad = records;
    count_bad.insert(count_bad.begin(), {ascii("CtrlCount"), Bytes{0}});
    check(load_pressure_setting_preferences(count_bad, s) == loaded,
          "wrong-width first count retains current rather than searching duplicate");
    auto stale = records;
    stale.push_back({ascii("CtrlPoint%d3"), Bytes{0xee}});
    stale.push_back({ascii("opaque"), Bytes{4, 5}});
    const auto merged = store_pressure_setting_preferences(s, stale);
    check(merged.size() == 5 && merged[3] == stale[3] && merged[4] == stale[4],
          "inactive keys and unknown records stay unshadowed");
    for (int n : {-1, 0, 1, 5}) {
        auto v = records;
        v[0].payload = pref_i32_payload(n);
        rejects([&] { load_pressure_setting_preferences(v); }, "unsafe active preference count rejects");
    }
    for (int count : {INT32_MIN, -1, 0}) {
        auto raw = s;
        raw.count = count;
        const auto saved = store_pressure_setting_preferences(raw);
        check(saved.size() == 1 && saved[0].payload == pref_i32_payload(count),
              "raw nonpositive preference count stores no point records");
    }
    {
        auto raw = s;
        raw.count = 1;
        raw.points[0] = {INT32_MIN, INT32_MAX};
        const auto saved = store_pressure_setting_preferences(raw);
        check(saved.size() == 2 && saved[1].payload == Bytes{128, 0, 0, 0, 127, 255, 255, 255},
              "single raw PFF point retains coordinates independently of active curve admission");
    }
    auto unsafe = s;
    unsafe.count = 5;
    rejects([&] { store_pressure_setting_preferences(unsafe); }, "PFF save never indexes beyond four points");
    const auto dir = std::filesystem::temp_directory_path() /
                     ("retas-pressure-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(path, e);
        }
    } cleanup{dir};
    check(load_native_pressure_setting(dir, s) == s, "failed native Open retains current table and points");
    save_native_pressure_setting(dir, s, {1252});
    check(std::filesystem::exists(dir / "Data" / "PressureSetting" / "pref.pff"),
          "native owner is rooted at Data/PressureSetting");
    check(load_native_pressure_setting(dir, s, {1252}) == loaded,
          "actual native Open/read/Close reaches same rebuilt curve");
    auto host = NativePreferenceHost::open(dir, "Data\\PressureSetting", 2, {1252});
    host->append({ascii("unknown"), Bytes{7}});
    host->close();
    save_native_pressure_setting(dir, s, {1252});
    auto read = NativePreferenceHost::open(dir, "Data\\PressureSetting", 1, {1252});
    check(read->lookup(ascii("unknown"), 1).status == PrefLookupStatus::Found, "native Close retains unknown fields");
    read->close();
    std::filesystem::remove(dir / "Data" / "PressureSetting" / "pref.pff");
    check(load_native_pressure_setting(dir, s) == PressureSetting{},
          "successful Open with absent leaf resets on missing active point");
}
void strokes() {
    for (int depth : {32, 64})
        for (bool airbrush : {false, true}) {
            RasterStrokeSettings settings = airbrush ? static_cast<RasterStrokeSettings>(AirbrushToolSettings{})
                                                     : static_cast<RasterStrokeSettings>(BrushToolSettings{});
            settings.width_px = 5;
            settings.pressure_on = settings.pressure_on_opacity = true;
            settings.stationary_repeat = true;
            RasterStrokeTargetContext target;
            target.owner_dpi = 144;
            const auto runtime = configure_raster_stroke(settings, target);
            Raster source(16, 10, depth, 144);
            const auto color = Pixel::rgba8(230, 40, 90);
            RasterStrokeSession actual(source, runtime, color), expected(source, runtime, color);
            PressureSetting curve;
            curve.table.fill(64);
            check(actual.begin_raw_pressure({2, 5}, .8, curve, PressureInputSource::Tablet).handled &&
                      expected.begin({2, 5}, 64.0 / 255).handled,
                  "raw adapter begins actual raster renderer");
            check(actual.append_raw_pressure({7, 5}, .1, curve, PressureInputSource::Tablet).handled &&
                      expected.append({7, 5}, 64.0 / 255).handled,
                  "raw adapter consumes imported LUT");
            curve.table.fill(192);
            check(actual.append_raw_pressure({12, 5}, .1, curve, PressureInputSource::Tablet).handled &&
                      expected.append({12, 5}, 192.0 / 255).handled,
                  "later event observes explicitly supplied current global curve");
            const auto count = actual.progress().input_samples;
            const auto prior = actual.raster();
            check(!actual.append_raw_pressure({13, 5}, 2, curve, PressureInputSource::Tablet).handled &&
                      actual.progress().input_samples == count,
                  "invalid raw pressure rejects without advancing gesture");
            same_pixels(actual.raster(), prior);
            const auto repeat = actual.repeat_raw_pressure({12, 5}, 1000, .1, curve, PressureInputSource::Tablet),
                       reference = expected.repeat({12, 5}, 1000, 192.0 / 255);
            check(repeat.handled == reference.handled && repeat.dabs_emitted == reference.dabs_emitted,
                  "stationary input follows same remapped stream");
            check(actual.finish_raw_pressure({13, 5}, 1, curve, PressureInputSource::Tablet).handled &&
                      expected.finish({13, 5}, 192.0 / 255).handled,
                  "release retains existing literal pressure semantics");
            same_pixels(actual.raster(), expected.raster());
            check(actual.changed(), "pressure input produces actual raster content");
            auto data = make_document(16, 10, depth, 144);
            Document document(data);
            document.transact("Pressure stroke", [&](auto& d) {
                d.active_plane()->raster = actual.raster();
                d.active_plane()->pixels_changed = true;
            });
            const auto saved = encode_cel(document.data);
            same_pixels(*decode_cel(saved).active_plane()->raster, actual.raster());
            document.undo();
            check(document.data.active_plane()->raster->tiles.empty(), "pressure-driven pixels undo through Document");
            document.redo();
            same_pixels(*document.data.active_plane()->raster, actual.raster());
            RasterStrokeSession mouse(source, runtime, color), full(source, runtime, color);
            curve.table.fill(0);
            mouse.begin_raw_pressure({2, 5}, 0, curve, PressureInputSource::Mouse);
            full.begin({2, 5}, 1);
            mouse.append_raw_pressure({12, 5}, 0, curve, PressureInputSource::Mouse);
            full.append({12, 5}, 1);
            mouse.finish_raw_pressure({13, 5}, 0, curve, PressureInputSource::Mouse);
            full.finish({13, 5}, 1);
            same_pixels(mouse.raster(), full.raster());
            check(mouse.changed(), "mouse bypass remains full pressure even with a zero LUT");
        }
}
}  // namespace
int main() {
    try {
        defaults_and_files();
        numerical();
        preferences();
        strokes();
        std::cout << checks << " pressure setting checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "pressure check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
