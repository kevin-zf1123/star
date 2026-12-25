#include "retas/color_preferences.hpp"
#include "retas/capacity.hpp"
#include "retas/color_replace_transaction.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
long fail_after = -1;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char* message) {
    bool failed{};
    try {
        action();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
using namespace retas;
struct TempDirectory {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("paintman-color-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDirectory() {
        if (!std::filesystem::create_directory(path))
            throw std::runtime_error("Cannot create temporary directory");
    }
    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
void leaf(const std::filesystem::path& root, const std::string& key, const PrefArchive& records) {
    auto host = NativePreferenceHost::open(root, key, 2);
    for (const auto& record : records)
        host->append(record);
    host->close();
}
std::shared_ptr<Document> red_document() {
    auto d = make_document(2, 1);
    d.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    return std::make_shared<Document>(std::move(d));
}
Pixel pixel(const Document& d) {
    return d.data.active_plane()->raster->pixel(0, 0);
}
void colors() {
    const Pixel mixed{0x1234, 0x5678, 0x9abc, 0xdef0};
    check(color_state_word(mixed) == 0xdef09abc56781234ull && color_state_pixel(0xdef09abc56781234ull) == mixed,
          "native ABGR words independent from raster layout");
    CurrentColorService s;
    check(s.state() == CurrentColorState{}, "native black/white/alpha-off defaults");
    check(s.set(CurrentColorSlot::Foreground, {0, 0, 0, 17}).count == 0,
          "64bit foreground suppresses equal after alpha normalization");
    check(s.set(CurrentColorSlot::Background, {65535, 65535, 65535, 0}) == CurrentColorEvents{{3, 0}, 1},
          "64bit background always event3");
    check(s.set32(CurrentColorSlot::Foreground, 0xff000000) == CurrentColorEvents{{3, 0}, 1},
          "32bit equal foreground still event3");
    check(s.set32(CurrentColorSlot::Background, 0x21436587) == CurrentColorEvents{{3, 0}, 1} &&
              s.state().background == Pixel::rgba8(0x87, 0x65, 0x43),
          "32bit AABBGGRR expands and clamps disabled alpha");
    check(s.set_use_alpha(-7) == CurrentColorEvents{{4, 0}, 1}, "nonzero raw alpha flag emits only event4");
    s.set(CurrentColorSlot::Foreground, mixed);
    check(s.state().foreground == mixed, "enabled alpha preserves every lane");
    check(s.set_use_alpha(0) == CurrentColorEvents{{3, 4}, 2} && s.state().foreground.a == 65535,
          "disable publishes3 then4 and loses alpha");
    check(s.set_use_alpha(0).count == 2 && s.set_use_alpha(1).count == 1 && s.state().foreground.a == 65535,
          "equal flag still publishes and enable does not restore old alpha");
    auto palette = default_palette();
    palette.current_sample = 6;
    palette.color_mode = 0xf234;
    palette.entries[79] = mixed;
    s.pick(palette, 79, CurrentColorSlot::Background);
    s.assign(palette, 0, CurrentColorSlot::Background);
    check(palette.entries[0] == mixed && palette.current_sample == 6 && palette.color_mode == 0xf234,
          "palette value copies preserve palette view state");
    ColorChartDocument chart;
    chart.data.at({0, 0}).name = ascii("unchanged name");
    check(s.assign(chart, {0, 0}, CurrentColorSlot::Background) && chart.modified_count() == 1 && chart.can_undo(),
          "current to Chart owns typed history");
    check(s.assign(chart, {0, 0}, CurrentColorSlot::Background) && chart.modified_count() == 2,
          "equal current-color copy still adds native history");
    chart.undo();
    check(chart.modified_count() == 1 && chart.data.at({0, 0}).color == mixed,
          "equal edit undo decrements count but keeps value");
    chart.undo();
    check(chart.modified_count() == 0 && chart.data.at({0, 0}).name == ascii("unchanged name"),
          "color history preserves names");
    chart.redo();
    chart.redo();
    const auto generation = chart.state_generation();
    chart.data.mode |= 4;
    check(!s.assign(chart, {0, 0}, CurrentColorSlot::Foreground) && chart.modified_count() == 2 &&
              chart.state_generation() == generation,
          "mode4 blocks assignment without history");
    const auto before = s.state();
    s.pick(chart.data, {0, 0}, CurrentColorSlot::Foreground);
    check(s.state().foreground == mixed && chart.modified_count() == 2 && palette.entries[0] == mixed &&
              before.background == s.state().background,
          "Chart pick copies value without editing its document or palette");
    rejects([&] { s.pick(palette, 80, CurrentColorSlot::Foreground); }, "palette index admission");
    rejects([&] { s.pick(chart.data, {10, 0}, CurrentColorSlot::Foreground); }, "Chart index admission");
}
void profiles(const std::filesystem::path& root) {
    const Pixel mixed{0x1234, 0x5678, 0x9abc, 0xdef0};
    auto prefs = ColorPreferences{};
    prefs.palette.entries[0] = mixed;
    prefs.current = {mixed, {1, 2, 3, 4}, 0};
    prefs.palette.current_sample = -3;
    prefs.palette.color_mode = 0x9876;
    save_color_preferences(root, prefs);
    const auto bytes = read_file(root / "Data/ColorPalette/pref.pff");
    const auto records = decode_preference_archive(bytes);
    check(bytes.size() == 1565 && records.size() == 83, "native Palette80 canonical83 records/1565 bytes");
    check(records[0] == PrefRecord{ascii("CurrentSample"), Bytes{255, 255, 255, 253}} &&
              records[1] == PrefRecord{ascii("ColorMode"), Bytes{0x98, 0x76}},
          "independent signed sample/u16 mode byte literals");
    check(records[3] == PrefRecord{ascii("Color1"), Bytes{0xde, 0xf0, 0x9a, 0xbc, 0x56, 0x78, 0x12, 0x34}},
          "independent ABGR big-endian color payload");
    auto loaded = load_color_preferences(root);
    check(loaded.palette == prefs.palette && loaded.current == prefs.current,
          "native profile load does not normalize latent alpha through setter");
    const auto chart_leaf =
        decode_preference_archive(read_file(root / "ColorChartPalette/ColorChartPaletteA/pref.pff"));
    check(chart_leaf[0] == PrefRecord{ascii("ColorChartPath"), Bytes{' '}} &&
              chart_leaf[1].label == ascii("ColorChartPaletteVisivle"),
          "native Chart path empty sentinel and exact misspelled label");
    const auto partial = root / "partial";
    leaf(partial, "Data\\ColorPalette",
         {{ascii("CurrentSample"), Bytes{0, 1}},
          {ascii("ColorMode"), Bytes{0x12, 0x34}},
          {ascii("ColorCount"), pref_i32_payload(80)},
          {ascii("Color1"), pref_u64_payload(color_state_word(mixed))},
          {ascii("Color2"), Bytes{0}},
          {ascii("Color3"), pref_u64_payload(123)},
          {ascii("Unknown"), Bytes{1, 2, 3}}});
    loaded = load_color_preferences(partial);
    check(loaded.palette.current_sample == 0 && loaded.palette.color_mode == 0x1234 &&
              loaded.palette.entries[0] == mixed && loaded.palette.entries[1] == default_palette().entries[1] &&
              loaded.palette.entries[2] == default_palette().entries[2],
          "wrong width preserves scalar and stops palette at first invalid color");
    save_color_preferences(partial, loaded);
    auto reader = NativePreferenceHost::open(partial, "Data\\ColorPalette", 1);
    check(reader->lookup(ascii("Unknown"), 3).status == PrefLookupStatus::Found,
          "typed Close preserves unknown unshadowed records");
    leaf(root / "app-partial", "Data\\AppColor",
         {{ascii("ForegroundColor"), Bytes{0, 0}}, {ascii("UseAlpha"), pref_i32_payload(-11)}});
    reader = NativePreferenceHost::open(root / "app-partial", "Data\\AppColor", 1);
    const CurrentColorState initial{mixed, {1, 2, 3, 4}, 7};
    auto state = load_current_color_preferences(*reader, initial);
    check(state.foreground == mixed && state.background == initial.background && state.use_alpha == -11,
          "missing and wrong-width AppColor fields retain caller state; raw nonzero preserved");
    const std::string subkey = "BatchSet\\BatchList3\\BatchItem8";
    leaf(root, subkey,
         {{ascii("Type"), pref_i32_payload(22)},
          {ascii("UnknownCommon"), Bytes{9}},
          {ascii("AddColumns"), pref_i32_payload(-4)},
          {ascii("DelColumns"), pref_i32_payload(99)},
          {ascii("ListSize"), pref_i32_payload(1)},
          {ascii("ColorSrc-0"), pref_u64_payload(color_state_word(mixed))},
          {ascii("ColorDst-0"), pref_u64_payload(0x04000300020001ull)},
          {ascii("Done-0"), pref_i32_payload(-17)}});
    reader = NativePreferenceHost::open(root, subkey, 1);
    auto replace = load_color_replace_preferences(*reader);
    check(replace.add_columns == -4 && replace.del_columns == 99 && replace.rules.size() == 7 &&
              replace.rules[0] == ColorReplaceRule{mixed, {1, 2, 3, 4}, -17} && !replace.rules[1].done,
          "BatchItem typed fields preserve raw integers and pad disabled white rows");
    auto writer = NativePreferenceHost::open(root, subkey, 2);
    append_color_replace_preferences(*writer, replace);
    writer->close();
    reader = NativePreferenceHost::open(root, subkey, 1);
    check(reader->lookup(ascii("UnknownCommon"), 1).status == PrefLookupStatus::Found &&
              read_pref_i32(reader->lookup(ascii("Type"), 4).payload) == 22,
          "ColorReplace leaf Close preserves base/common fields");
    const auto extra = root / "extra";
    leaf(extra, subkey, {{ascii("ListSize"), pref_i32_payload(8)}});
    reader = NativePreferenceHost::open(extra, subkey, 1);
    rejects([&] { load_color_replace_preferences(*reader); },
            "new uninitialized native POD row must have complete fields");
    ColorReplacePreferences initialized;
    initialized.rules.resize(8);
    initialized.rules[7] = {mixed, mixed, 123};
    check(load_color_replace_preferences(*reader, initialized).rules[7] == initialized.rules[7],
          "known retained eighth row survives missing getters");
    leaf(extra, subkey, {{ascii("ListSize"), pref_i32_payload(-1)}});
    reader = NativePreferenceHost::open(extra, subkey, 1);
    rejects([&] { load_color_replace_preferences(*reader); }, "negative unsafe native count rejects");
    ColorChartDocument chart;
    chart.set_color({0, 0}, mixed);
    const auto rcc = root / "chart.rcc";
    chart.save(rcc, ColorChartFormat::Rcc);
    prefs.charts[0] = {ascii(rcc.string()), -7};
    prefs.charts[1] = prefs.charts[0];
    prefs.charts[2] = {ascii((root / "missing.rcc").string()), 9};
    save_color_preferences(root, prefs);
    loaded = load_color_preferences(root);
    check(loaded.charts[2].path.empty() && loaded.charts[2].visible == 9,
          "save clears missing reference without hiding owner");
    auto a = restore_color_chart_palette(root, 0), b = restore_color_chart_palette(root, 1);
    a.document.set_color({0, 0}, {1, 2, 3, 4});
    check(b.document.data.at({0, 0}).color == mixed && !b.document.modified() && a.reference.visible == -7,
          "A/B restore independent documents even with same file path");
    const auto chart_generation = a.document.state_generation();
    const auto chart_modified = a.document.modified_count();
    const auto chart_items = a.document.data.pages;
    const auto chart_undo = a.document.can_undo(), chart_redo = a.document.can_redo();
    a.document.path = root / "disappeared.rcc";
    save_color_chart_palette(root, 0, a);
    check(a.document.path.empty() && a.reference.path.empty() && a.reference.visible == -7 &&
              load_color_preferences(root).charts[0].path.empty(),
          "Chart writer follows attached document path, clears missing path in both runtime and profile");
    check(a.document.data.pages == chart_items && a.document.modified_count() == chart_modified &&
              a.document.state_generation() == chart_generation && a.document.can_undo() == chart_undo &&
              a.document.can_redo() == chart_redo,
          "reference save preserves Chart content dirty history and generation");
    auto missing = restore_color_chart_palette(root, 2);
    check(missing.document.path.empty() && !missing.document.modified() && missing.reference.visible == 9,
          "missing file restores blank independent Chart retaining visibility");
    for (const auto ext : {".rcc", ".ccf", ".other"}) {
        const auto bad = root / (std::string("bad") + ext);
        write_file_atomic(bad, Bytes{1, 2, 3});
        leaf(
            root, "ColorChartPalette\\ColorChartPaletteD",
            {{ascii("ColorChartPath"), ascii(bad.string())}, {ascii("ColorChartPaletteVisivle"), pref_i32_payload(5)}});
        rejects([&] { restore_color_chart_palette(root, 3); }, "corrupt Chart must propagate load failure");
        loaded = load_color_preferences(root);
        check(loaded.charts[3].path == (std::string(ext) == ".ccf" ? ascii(bad.string()) : Bytes{}) &&
                  loaded.charts[3].visible == 5,
              "CCF failure retains existing path; generic RCC including unknown extension clears it");
    }
    const auto bad = root / "bad.rcc";
    const auto profile = root / "ColorChartPalette/ColorChartPaletteE/pref.pff";
    leaf(root, "ColorChartPalette\\ColorChartPaletteE",
         {{ascii("ColorChartPath"), ascii(bad.string())}, {ascii("ColorChartPaletteVisivle"), pref_i32_payload(2)}});
    auto malformed = read_file(profile);
    malformed.push_back(0xff);
    write_file_atomic(profile, malformed);
    std::string original_error;
    try {
        decode_rcc(Bytes{1, 2, 3});
    } catch (const std::exception& e) {
        original_error = e.what();
    }
    std::string restored_error;
    try {
        restore_color_chart_palette(root, 4);
    } catch (const std::exception& e) {
        restored_error = e.what();
    }
    check(!original_error.empty() && restored_error == original_error && read_file(profile) == malformed,
          "native unwind Close failure cannot mask the original RCC open error");
}
Bytes encoded_path(const std::filesystem::path& path, NativePreferenceEncoding encoding) {
    const auto text = path.u8string();
    return encode_native_preference_text(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()),
                                         encoding);
}
void locale_profiles(const std::filesystem::path& parent) {
    for (const auto cp : {932u, 936u}) {
        const NativePreferenceEncoding encoding{cp};
        const auto root = parent / std::to_string(cp);
        std::filesystem::create_directory(root);
        const auto name = cp == 932 ? std::filesystem::path(u8"ソ") : std::filesystem::path(u8"中文");
        const auto rcc = root / (name.native() + std::filesystem::path(".rcc").native());
        ColorChartDocument chart;
        chart.set_color({0, 0}, {1, 2, 3, 65535});
        chart.save(rcc, ColorChartFormat::Rcc);
        const auto raw = encoded_path(rcc, encoding);
        check(encoded_path(name, encoding) == (cp == 932 ? Bytes{0x83, 0x5c} : Bytes{0xd6, 0xd0, 0xce, 0xc4}),
              "independent ACP filename bytes including CP932 trail backslash");
        ColorPreferences prefs;
        prefs.current.use_alpha = -3;
        for (std::size_t i = 0; i < 5; ++i)
            prefs.charts[i] = {raw, std::int32_t(i) - 2};
        save_color_preferences(root, prefs, encoding);
        std::vector<std::string> keys{"Data\\ColorPalette", "Data\\AppColor"};
        for (char c = 'A'; c <= 'E'; ++c)
            keys.push_back("ColorChartPalette\\ColorChartPalette" + std::string(1, c));
        const auto unknown = encoded_path(name, encoding);
        for (const auto& key : keys) {
            auto h = NativePreferenceHost::open(root, key, 2, encoding);
            h->append({unknown, Bytes{9, 8, 7}});
            h->close();
        }
        auto loaded = load_color_preferences(root, encoding);
        check(loaded.charts == prefs.charts && loaded.current == prefs.current,
              "all five ACP references and current state load with the chosen encoding");
        save_color_preferences(root, loaded, encoding);
        for (const auto& key : keys) {
            auto h = NativePreferenceHost::open(root, key, 1, encoding);
            const auto value = h->lookup(unknown, 3);
            check(value.status == PrefLookupStatus::Found &&
                      Bytes(value.payload.begin(), value.payload.end()) == Bytes{9, 8, 7},
                  "all seven leaf Close paths retain nonASCII unknown labels");
        }
        auto a = restore_color_chart_palette(root, 0, encoding), b = restore_color_chart_palette(root, 1, encoding);
        a.document.set_color({0, 0}, {8, 7, 6, 65535});
        check(a.document.path == rcc && b.document.data.at({0, 0}).color == Pixel{1, 2, 3, 65535} &&
                  !b.document.modified(),
              "ACP path opens real file and A/B retain independent history");
        const auto pages = a.document.data.pages;
        const auto generation = a.document.state_generation();
        const auto modified = a.document.modified_count();
        const bool undo = a.document.can_undo(), redo = a.document.can_redo();
        const auto moved = root / (name.native() + std::filesystem::path("-other.rcc").native());
        write_file_atomic(moved, read_file(rcc));
        a.document.path = moved;
        save_color_chart_palette(root, 0, a, encoding);
        check(a.reference.path == encoded_path(moved, encoding) &&
                  load_color_preferences(root, encoding).charts[0] == a.reference,
              "attached Unicode path encodes to ACP on save");
        check(a.document.data.pages == pages && a.document.state_generation() == generation &&
                  a.document.modified_count() == modified && a.document.can_undo() == undo &&
                  a.document.can_redo() == redo,
              "ACP reference save retains contents and exact history state");
        const auto saved = read_file(root / "ColorChartPalette/ColorChartPaletteA/pref.pff");
        const auto old_reference = a.reference;
        a.document.path = root / std::filesystem::path(u8"😀.rcc");
        rejects([&] { save_color_chart_palette(root, 0, a, encoding); },
                "unrepresentable document filename rejects before missing-file handling");
        check(a.document.path == root / std::filesystem::path(u8"😀.rcc") && a.reference == old_reference &&
                  read_file(root / "ColorChartPalette/ColorChartPaletteA/pref.pff") == saved &&
                  a.document.state_generation() == generation,
              "encoding failure retains runtime path/reference/history and persisted bytes");
        for (const auto invalid_path :
             {std::filesystem::path(std::string("a\0b", 3)), std::filesystem::path(std::string(262141, 'x'))}) {
            a.document.path = invalid_path;
            rejects([&] { save_color_chart_palette(root, 0, a, encoding); },
                    "NUL or excessive host path rejects before filesystem access");
            check(a.document.path == invalid_path && a.reference == old_reference &&
                      read_file(root / "ColorChartPalette/ColorChartPaletteA/pref.pff") == saved &&
                      a.document.state_generation() == generation,
                  "invalid host path preserves runtime and persisted owner");
        }
        a.document.path = moved;
        std::filesystem::remove(moved);
        save_color_chart_palette(root, 0, a, encoding);
        check(a.document.path.empty() && a.reference.path.empty() && a.reference.visible == -2 &&
                  a.document.state_generation() == generation,
              "disappeared ACP file clears both paths without history mutation");
        for (const auto ext : {".rcc", ".CCF", ".other"}) {
            const auto bad = root / (name.native() + std::filesystem::path(std::string("-bad") + ext).native());
            write_file_atomic(bad, Bytes{1, 2, 3});
            auto h = NativePreferenceHost::open(root, keys[5], 2, encoding);
            append_chart_reference_preferences(*h, {encoded_path(bad, encoding), 17});
            h->close();
            rejects([&] { restore_color_chart_palette(root, 3, encoding); },
                    "corrupt ACP chart propagates its load error");
            h = NativePreferenceHost::open(root, keys[5], 1, encoding);
            const auto ref = load_chart_reference_preferences(*h);
            check(ref.path == (std::string(ext) == ".CCF" ? encoded_path(bad, encoding) : Bytes{}) &&
                      ref.visible == 17 && h->lookup(unknown, 3).status == PrefLookupStatus::Found,
                  "RCC clears and CCF retains raw ACP reference using same-encoding Close");
        }
        const auto dotfile = root / ".ccf";
        write_file_atomic(dotfile, Bytes{1, 2, 3});
        auto dot_host = NativePreferenceHost::open(root, keys[5], 2, encoding);
        append_chart_reference_preferences(*dot_host, {encoded_path(dotfile, encoding), 23});
        dot_host->close();
        rejects([&] { restore_color_chart_palette(root, 3, encoding); },
                "dot-only CCF filename routes to legacy loader");
        check(load_color_preferences(root, encoding).charts[3] ==
                  ColorChartReference{encoded_path(dotfile, encoding), 23},
              "native last-dot CCF rule retains existing dotfile on failure");
        // A valid legacy CCF also opens through the Unicode filesystem bridge.
        const auto ccf = root / (name.native() + std::filesystem::path(".ccf").native());
        chart.save(ccf, ColorChartFormat::Ccf);
        auto h = NativePreferenceHost::open(root, keys[6], 2, encoding);
        append_chart_reference_preferences(*h, {encoded_path(ccf, encoding), 9});
        h->close();
        check(restore_color_chart_palette(root, 4, encoding).document.path == ccf, "valid ACP CCF restoration");
        std::filesystem::remove(ccf);
        const auto missing_bytes = read_file(root / "ColorChartPalette/ColorChartPaletteE/pref.pff");
        check(restore_color_chart_palette(root, 4, encoding).reference.path.empty() &&
                  read_file(root / "ColorChartPalette/ColorChartPaletteE/pref.pff") == missing_bytes,
              "missing ACP file returns blank without immediate persistence");
        // The path is relative to process CWD, not the preferences directory.
        prefs.charts[0].path = encoded_path(std::filesystem::relative(rcc, std::filesystem::current_path()), encoding);
        prefs.charts[0].path.push_back(0);
        prefs.charts[0].path.insert(prefs.charts[0].path.end(), 40000, 0xff);
        save_color_preferences(root, prefs, encoding);
        check(restore_color_chart_palette(root, 0, encoding).document.data.at({0, 0}).color == Pixel{1, 2, 3, 65535},
              "C-prefix relative parent path uses process CWD and ignores opaque NUL suffix");
        const auto palette = read_file(root / "Data/ColorPalette/pref.pff");
        prefs.palette.current_sample = 123;
        for (const auto invalid : {Bytes{0x81}, Bytes(32768, 'x'), Bytes{'a', '\n', 'b'}}) {
            prefs.charts[4].path = invalid;
            rejects([&] { save_color_preferences(root, prefs, encoding); },
                    "last-slot invalid path rejects before first leaf write");
            check(read_file(root / "Data/ColorPalette/pref.pff") == palette,
                  "path preflight preserves previously saved Palette");
            const auto fresh = root / "rejected";
            rejects([&] { save_color_preferences(fresh, prefs, encoding); }, "invalid path rejects new root");
            check(!std::filesystem::exists(fresh), "path rejection creates no output tree");
        }
#ifndef _WIN32
        for (const auto foreign :
             {"C:\\chart.rcc", "C:chart.rcc", "\\\\host\\share\\chart.ccf", "//host/share/chart.ccf"}) {
            auto writer = NativePreferenceHost::open(root, keys[6], 2, encoding);
            append_chart_reference_preferences(*writer, {ascii(foreign), 1});
            writer->close();
            const auto original = read_file(root / "ColorChartPalette/ColorChartPaletteE/pref.pff");
            rejects([&] { restore_color_chart_palette(root, 4, encoding); }, "foreign Windows path requires mapping");
            check(read_file(root / "ColorChartPalette/ColorChartPaletteE/pref.pff") == original,
                  "unmapped path never becomes a persisted missing reference");
        }
#endif
        const auto before = read_file(root / "Data/ColorPalette/pref.pff");
        rejects([&] { load_color_preferences(root); }, "legacy overload remains strict ASCII");
        rejects([&] { save_color_preferences(root, prefs, {0}); }, "unspecified machine ACP is rejected");
        check(read_file(root / "Data/ColorPalette/pref.pff") == before, "unsupported encoding does not write any leaf");
    }
}
void transactions() {
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
    const ColorReplaceRules rules{{red, blue, 1}};
    auto a = red_document(), b = red_document();
    std::vector<std::shared_ptr<Document>> owners{a, b, a};
    ColorReplaceTransaction job(owners, rules);
    job.execute();
    check(pixel(*a) == red && pixel(*b) == red && !a->can_undo(),
          "private execute leaves all live targets and history untouched");
    a->grid.origin = {17, 23};
    a->guide.records.push_back({{12, 2, 144}, 0, 0});
    a->set_region_selection(rectangle_selection({0, 0, 1, 1}));
    job.publish();
    check(job.results().size() == 2 && job.results()[0].changed_pixels == 1 && pixel(*a) == blue && pixel(*b) == blue,
          "deduplicated targets publish once after complete execution");
    check(a->grid.origin == std::array<int, 2>{17, 23} && a->guide.records.size() == 1 &&
              a->region_selection.bounds == Rect{0, 0, 1, 1},
          "latest runtime grid guide and region selection survive publication");
    a->undo();
    b->undo();
    check(pixel(*a) == red && pixel(*b) == red && !a->can_undo() && a->can_redo(),
          "each target has exactly one independent undo");
    const auto generation = a->state_generation();
    const bool was_modified = a->modified();
    ColorReplaceTransaction noop(std::span(owners).first(1), ColorReplaceRules{{blue, red, 1}});
    noop.execute();
    noop.publish();
    check(a->state_generation() == generation && a->modified() == was_modified && a->can_redo(),
          "no-op keeps redo and dirty state");
    rejects([&] { job.publish(); }, "published transaction cannot publish twice");
    for (int kind = 0; kind < 5; ++kind) {
        a = red_document();
        b = red_document();
        owners = {a, b};
        ColorReplaceTransaction stale(owners, rules);
        stale.execute();
        if (kind == 0)
            b->set_visibility(0, 0, false);
        else if (kind == 1)
            (*b->data.active_plane()->raster->tiles.at({0, 0}))[0] = 17;
        else if (kind == 2)
            b->data.layers[0].planes[0].common.runtime_identity = next_element_identity();
        else if (kind == 3)
            b->data.layers[0].common.runtime_identity = next_element_identity();
        else
            b->path = "new-current-path.cel";
        const auto changed_pixel = pixel(*b);
        const auto identity = b->data.layers[0].planes[0].common.runtime_identity;
        rejects([&] { stale.publish(); }, "stale generation, raw bytes or owner identity must reject all targets");
        check(pixel(*a) == red && pixel(*b) == changed_pixel && !a->can_undo() && !b->can_undo() &&
                  b->data.layers[0].planes[0].common.runtime_identity == identity,
              "stale publication retains both documents and their current identity/history");
    }
    a = red_document();
    b = red_document();
    owners = {a, b};
    ColorReplaceTransaction cancelled(owners, rules);
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { cancelled.execute(stop.get_token()); }, "pre-cancelled execution rejects");
    check(pixel(*a) == red && !a->can_undo(), "cancellation leaves live state untouched");
    ColorReplaceTransaction cancelled_publish(owners, rules);
    cancelled_publish.execute();
    rejects([&] { cancelled_publish.publish(stop.get_token()); }, "pre-cancelled publication rejects");
    check(pixel(*a) == red && pixel(*b) == red, "cancelled publication is atomic across documents");
    b->data.active_plane()->raster->tiles.at({0, 0}) = std::make_shared<Bytes>(1);
    rejects([&] { ColorReplaceTransaction invalid(owners, rules); },
            "later malformed target rejects before processing any target");
    check(pixel(*a) == red && !a->can_undo(), "failed capture does not change earlier target");
    auto oversized = red_document();
    auto& surface = *oversized->data.active_plane()->raster;
    owners = {a, oversized};
    // Capture only. An otherwise sparse image may be very large on disk.
    surface.width = 100000;
    surface.height = 100000;
    if constexpr (capacity::bytes > UINT32_MAX) {
        ColorReplaceTransaction valid(owners, rules);
        check(surface.tiles.size() == 1, "capture materialized missing tiles");
    }
    surface.width = capacity::extent + 1;
    surface.height = 1;
    rejects([&] { ColorReplaceTransaction invalid(owners, rules); },
            "out-of-range raster width must be rejected before allocation");
    check(pixel(*a) == red && !a->can_undo(), "invalid raster size altered an earlier target");
}
void allocation_failures() {
    ColorChartDocument source;
    source.data.at({0, 0}).name = Bytes(256, 'x');
    const auto value = Pixel::rgba8(12, 34, 56);
    int failures{};
    bool success{};
    for (long n = 0; n < 200 && !success; ++n) {
        auto chart = source;
        try {
            fail_after = n;
            chart.copy_current_color({0, 0}, value);
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(chart.data.pages == source.data.pages && !chart.modified() && !chart.can_undo(),
                  "Chart allocation failure preserves live content/history/count");
        }
    }
    check(success && failures > 5, "Chart copy tested through every allocating preparation step");
    source.copy_current_color({0, 0}, value);
    success = false;
    failures = 0;
    for (long n = 0; n < 100 && !success; ++n) {
        auto chart = source;
        try {
            fail_after = n;
            chart.undo();
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(chart.data.pages == source.data.pages && chart.modified_count() == 1 && chart.can_undo() &&
                      !chart.can_redo(),
                  "Chart Undo allocation failure retains source and history");
        }
    }
    check(success && failures > 0, "Chart Undo allocation paths covered");
    source.undo();
    success = false;
    failures = 0;
    for (long n = 0; n < 100 && !success; ++n) {
        auto chart = source;
        try {
            fail_after = n;
            chart.redo();
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(chart.data.pages == source.data.pages && !chart.modified() && !chart.can_undo() && chart.can_redo(),
                  "Chart Redo allocation failure retains source and history");
        }
    }
    check(success && failures > 0, "Chart Redo allocation paths covered");
    success = false;
    failures = 0;
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
    for (long n = 0; n < 500 && !success; ++n) {
        auto a = red_document(), b = red_document();
        std::vector<std::shared_ptr<Document>> owners{a, b};
        ColorReplaceTransaction job(owners, ColorReplaceRules{{red, blue, 1}});
        job.execute();
        try {
            fail_after = n;
            job.publish();
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(pixel(*a) == red && pixel(*b) == red && !a->can_undo() && !b->can_undo(),
                  "publication allocation failure never publishes an earlier target");
        }
    }
    check(success && failures > 5, "multi-target publication allocation paths covered");
    auto original = red_document();
    original->transact("old edit", [&](DocumentData& d) { d.active_plane()->raster->set_pixel(1, 0, blue); });
    original->undo();
    for (bool capture : {true, false}) {
        success = false;
        failures = 0;
        for (long n = 0; n < 500 && !success; ++n) {
            auto a = std::make_shared<Document>(*original), b = std::make_shared<Document>(*original);
            std::vector<std::shared_ptr<Document>> owners{a, b};
            try {
                if (capture) {
                    fail_after = n;
                    ColorReplaceTransaction job(owners, ColorReplaceRules{{red, blue, 1}});
                    fail_after = -1;
                } else {
                    ColorReplaceTransaction job(owners, ColorReplaceRules{{red, blue, 1}});
                    fail_after = n;
                    job.execute();
                    fail_after = -1;
                }
                success = true;
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                ++failures;
                check(pixel(*a) == red && pixel(*b) == red && a->can_redo() && b->can_redo() && !a->can_undo() &&
                          !b->can_undo(),
                      "capture/execution allocation failure keeps both live redo histories");
            }
        }
        check(success && failures > 5, "capture/execution allocating paths including second target commit covered");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
int main() {
    try {
        TempDirectory temp;
        colors();
        profiles(temp.path);
        locale_profiles(temp.path);
        transactions();
        allocation_failures();
        std::cout << checks << " color workflow checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
