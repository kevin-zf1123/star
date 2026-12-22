#include "retas/batch_operation.hpp"
#include "retas/filters.hpp"
#include "retas/plane_operations.hpp"
#include "retas/batch_set_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_extension_archive.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/document/vector_paint_history.hpp"
#include <iostream>
#include <cmath>
#include <chrono>
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
template <class F> void rejects(F f, const char* text) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, text);
}
PrefRecord& field(BatchOperationItem& item, std::string_view label) {
    for (auto& r : item.parameters)
        if (r.label == ascii(label))
            return r;
    throw std::runtime_error("missing field");
}
void set(BatchOperationItem& item, std::string_view label, std::int32_t n) {
    field(item, label).payload = pref_i32_payload(n);
}
void real(BatchOperationItem& item, std::string_view label, double n) {
    field(item, label).payload = pref_f64_payload(n);
}
void color(BatchOperationItem& item, std::string_view label, Pixel n) {
    field(item, label).payload = pref_u64_payload(pack_plane_split_pff_color(n));
}
void preferences() {
    int kinds{};
    for (int k = 3; k <= 35; ++k) {
        if (!batch_operation_kind(k))
            continue;
        ++kinds;
        auto item = default_batch_operation(k);
        const auto p = store_batch_operation_preferences(k, item);
        const auto decoded = decode_preference_archive(encode_preference_archive(p));
        check(load_batch_operation_preferences(k, decoded) == item,
              "all native operation kinds roundtrip default exact payloads");
        check(!batch_operation_name(k).empty(), "factory name resolves");
        auto noisy = p;
        noisy.push_back({ascii("Unknown"), {1, 2, 3}});
        const auto saved = store_batch_operation_preferences(k, item, noisy);
        check(saved.back() == noisy.back(), "canonical parameter writes preserve unknown records");
    }
    check(kinds == 29, "29 middle kinds plus Input/Output/BFIL give32 valid native IDs");
    for (const auto k : {1, 2, 12, 13, 14, 23, 36})
        rejects([&] { default_batch_operation(k); }, "invalid or separately modeled factory kind rejects");
    auto tone = default_batch_operation(5);
    check(tone.parameters.size() == 133, "ToneCurve retains all133 subtype records");
    field(tone, "Ctrl432").payload = {0x80, 0, 0, 0, 0x7f, 0xff, 0xff, 0xff};
    set(tone, "CtrlCount4", -17);
    check(load_batch_operation_preferences(5, store_batch_operation_preferences(5, tone)) == tone,
          "inactive POINT and invalid active count roundtrip without narrowing");
    Document document(make_document(2, 2));
    const auto before = encode_cel(document.data);
    const auto result = execute_batch_operation(document, 5, tone);
    check(result.status == 2 && !result.error.empty() && encode_cel(document.data) == before,
          "invalid ToneCurve execution rejects before writes");
    auto contrast = default_batch_operation(3);
    auto records = store_batch_operation_preferences(3, contrast);
    records.insert(records.begin(), {ascii("Contrast"), {0}});
    records.push_back({ascii("Contrast"), pref_i32_payload(40)});
    check(load_batch_operation_preferences(3, records) == contrast,
          "first matching wrong width prevents later duplicates from taking effect");
    set(contrast, "Contrast", 17);
    contrast.common.own_setting = 0;
    const auto own = store_batch_operation_preferences(3, contrast);
    check(own.size() == 41, "OwnSetting0 omits subtype records");
    check(load_batch_operation_preferences(3, own, contrast.parameters) == contrast,
          "OwnSetting0 resolves explicitly supplied settings at load");
    const auto unresolved = load_batch_operation_preferences(3, own);
    check(!unresolved.global_settings_resolved && execute_batch_operation(document, 3, unresolved).status == 2,
          "raw OwnSetting0 refuses execution without a global snapshot");
    auto show = own;
    show.insert(show.begin(), {ascii("BatchItemShowDialog"), pref_i32_payload(2)});
    check(load_batch_operation_preferences(3, show).common.show_dialog == 0, "ShowDialog load accepts exactly1");
    auto balance = default_batch_operation(18);
    field(balance, "ColorBalanceBatchRed").payload = {0x7f, 0xf8, 0, 0, 0, 0, 0, 1};
    check(load_batch_operation_preferences(18, store_batch_operation_preferences(18, balance)) == balance,
          "nonfinite f64 raw payload roundtrip preserves exact bits");
    check(execute_batch_operation(document, 18, balance).status == 2, "nonfinite parameters fail execution safely");
    check(load_batch_operation_preferences(22, {}).parameters == default_batch_operation(22).parameters,
          "ColorReplace missing count pads seven fresh default rows");
    check(load_batch_operation_preferences(25, {}).parameters.size() == 7,
          "Split missing count has no seven-row padding");
    rejects([&] { load_batch_operation_preferences(24, {}); },
            "AirBrush missing count rejects native unsafe temporary");
    rejects([&] { load_batch_operation_preferences(24, PrefArchive{{ascii("ListSize"), pref_i32_payload(1)}}); },
            "AirBrush missing ColorNum rejects native unsafe temporary");
    for (const auto k : {26, 27, 33})
        rejects([&] { load_batch_operation_preferences(k, {}); },
                "geometry failed-output temporary requires explicit fields");
}
void archive_runtime_snapshot() {
    struct Directory {
        std::filesystem::path path;
        ~Directory() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } directory;
    for (int attempt = 0; attempt < 64; ++attempt) {
        const auto candidate =
            std::filesystem::temp_directory_path() /
            ("paintman-batch-operation-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(attempt));
        if (std::filesystem::create_directory(candidate)) {
            directory.path = std::filesystem::canonical(candidate);
            break;
        }
    }
    if (directory.path.empty())
        throw std::runtime_error("temporary Batch archive namespace exhausted");
    const auto child = directory.path / "BatchList1" / "BatchItem1";
    std::filesystem::create_directories(child);
    write_file_atomic(directory.path / "pref.pff",
                      encode_preference_archive(PrefArchive{{ascii("BatchSetCount"), pref_i32_payload(1)},
                                                            {ascii("BatchListKind1"), pref_i32_payload(0)}}));
    write_file_atomic(child.parent_path() / "pref.pff",
                      encode_preference_archive(PrefArchive{{ascii("BatchListCount"), pref_i32_payload(1)},
                                                            {ascii("BatchItemKind1"), pref_i32_payload(3)}}));
    const auto raw = encode_preference_archive(PrefArchive{{ascii("BatchItemOwnSetting"), pref_i32_payload(0)},
                                                           {ascii("BatchItemSelect"), pref_i32_payload(1)},
                                                           {ascii("BatchItemSelect"), pref_i32_payload(0)},
                                                           {ascii("Unknown"), {}}});
    write_file_atomic(child / "pref.pff", raw);
    auto archive = load_batch_set_directory(directory.path);
    auto& value = std::get<BatchOperationItem>(archive.set.lists[0].list->items[0].value);
    check(!value.global_settings_resolved, "raw archive does not invent a global settings owner");
    auto globals = default_batch_operation(3);
    set(globals, "Contrast", 17);
    value = load_batch_operation_preferences(3, decode_preference_archive(raw), globals.parameters);
    save_batch_set_directory(directory.path / "copy", archive, SavePolicy::ExactRaw);
    check(read_file(directory.path / "copy" / "BatchList1" / "BatchItem1" / "pref.pff") == raw,
          "resolving runtime globals leaves ExactRaw duplicates and zero records byte-identical");
}
void filter_execution() {
    for (const int depth : {32, 64}) {
        auto data = make_document(3, 1, depth);
        auto& owner = data.layers[0];
        owner.common.flags[2] = 0;
        owner.planes[0].common.flags[2] = 0;
        owner.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(20, 40, 80));
        owner.planes[0].raster->set_pixel(1, 0, Pixel::rgba8(1, 2, 3, 0));
        Document d(data);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        const auto selected = d.region_selection;
        auto item = default_batch_operation(11);
        const auto r = execute_batch_operation(d, 11, item);
        check(r.status == 1219 && r.error.empty(), "Batch Invert ignores owner/child marks");
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(235, 215, 175),
              "Batch Invert complements opaque RGB");
        check(d.data.layers[0].planes[0].raster->pixel(1, 0) == Pixel::rgba8(1, 2, 3, 0),
              "Batch Invert retains selection and transparent RGB");
        check(d.data.current_layer == data.current_layer && !d.data.layers[0].common.flags[2] &&
                  !d.data.layers[0].planes[0].common.flags[2],
              "raster Batch traversal preserves current/mark state");
        check(d.region_selection.bounds == selected.bounds && d.can_undo(),
              "Batch filter keeps selection and owns native raster history");
        d.undo();
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(20, 40, 80),
              "Batch filter Undo restores selected original");
        d.redo();
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(235, 215, 175),
              "Batch filter Redo restores output");
        auto alpha_data = data;
        alpha_data.layers[0].planes[0].common.opacity_mode = 4;
        Document alpha(alpha_data);
        const auto a = execute_batch_operation(alpha, 11, item);
        const auto p = alpha.data.layers[0].planes[0].raster->pixel(0, 0);
        check(a.status == 1219 && p.r == 20 * 257 && p.g == 40 * 257 && p.b == 80 * 257 && p.a == 0,
              "Batch Invert mode4 complements alpha alone");
        auto hidden_data = data;
        hidden_data.layers[0].common.flags[1] = 0;
        Document hidden(hidden_data);
        const auto h = execute_batch_operation(hidden, 11, item);
        check(h.status == 1 && !hidden.can_undo(), "hidden Invert owner skips before binding");
        auto adjust = default_batch_operation(3);
        adjust.common.make_adjust = 1;
        Document target(data);
        const auto m = execute_batch_operation(target, 3, adjust);
        check(m.status == 1 && m.error.empty() && target.data.layers.size() == 2 &&
                  target.data.layers.back().family == 0x40000200u && target.can_undo(),
              "MakeAdjust mutates and records AddLayer while returning native1");
        check(target.data.current_layer == 1 && target.data.layers[1].current_plane == 0 &&
                  target.data.layers[1].planes[0].common.flags[2],
              "MakeAdjust selects inserted owner/child");
        target.data.layers.back().common.runtime_operable = false;
        target.data.layers.back().common.field_14 = 37;
        const auto again = execute_batch_operation(target, 3, adjust);
        check(again.status == 1 && target.data.layers.back().planes.size() == 2 &&
                  target.data.layers.back().current_plane == 1 && !target.data.layers.back().planes[0].common.flags[2],
              "existing tail MakeAdjust appends and selects new child");
        check(target.data.layers.back().planes.back().common.runtime_operable &&
                  target.data.layers.back().planes.back().common.field_14 == -1,
              "Batch MakeAdjust resets fresh child constructor fields even on an existing owner");
    }
}
void line_color_geometry() {
    auto data = make_document(64, 64);
    data.layers[0].common.flags[2] = 0;
    data.layers[0].planes[0].common.flags[2] = 0;
    data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
    Document line(data);
    auto width = default_batch_operation(19);
    width.common.layers[0].check = 1;
    set(width, "AddPx", 2);
    BatchOperationRuntime runtime;
    runtime.use_millimeters = false;
    auto result = execute_batch_operation(line, 19, width, runtime);
    check(result.status == 1219 && result.error.empty() && line.can_undo(),
          "Batch LineVolume ignores owner and child marks and records performed work");
    check(line.data.layers[0].planes[0].raster->pixel(3, 2) == Pixel::rgba8(255, 0, 0),
          "Batch LineVolume applies native radius to unmarked visible raster");
    auto visibility = default_batch_operation(35);
    visibility.common.layers[0] = {1, 1};
    set(visibility, "ShowLayer", -7);
    check(execute_batch_operation(line, 35, visibility).status == 1219 && line.data.layers[0].common.flags[1] == -7,
          "Batch Visibility writes raw nonboolean values");
    line.undo();
    check(line.data.layers[0].common.flags[1] == -7 && line.data.layers[0].planes[0].raster->pixel(3, 2).a == 0,
          "selective Batch Undo preserves later nonhistorical visibility");
    Document zero(data);
    set(width, "AddPx", 0);
    result = execute_batch_operation(zero, 19, width, runtime);
    check(result.status == 1219 && !zero.can_undo(), "matched radius-zero LineVolume returns1219 without history");
    auto replacement = default_batch_operation(22);
    replacement.common.layers[0].check = 1;
    color(replacement, "ColorSrc-0", Pixel::rgba8(255, 0, 0));
    color(replacement, "ColorDst-0", Pixel::rgba8(0, 0, 255));
    set(replacement, "Done-0", 1);
    color(replacement, "ColorSrc-1", Pixel::rgba8(0, 0, 255));
    color(replacement, "ColorDst-1", Pixel::rgba8(0, 255, 0));
    set(replacement, "Done-1", 1);
    auto hidden_child = data;
    hidden_child.layers[0].planes[0].common.flags[1] = 0;
    Document colors(hidden_child);
    result = execute_batch_operation(colors, 22, replacement);
    check(result.status == 1219 && colors.data.layers[0].planes[0].raster->pixel(2, 2) == Pixel::rgba8(0, 0, 255),
          "ColorReplace sees hidden unmarked child and does not cascade rules");
    colors.undo();
    check(!colors.data.layers[0].planes[0].common.flags[1] &&
              colors.data.layers[0].planes[0].raster->pixel(2, 2) == Pixel::rgba8(255, 0, 0),
          "ColorReplace typed raster Undo restores storage and preserves child visibility");
    auto empty = default_batch_operation(22);
    Document no_target(data);
    result = execute_batch_operation(no_target, 22, empty);
    check(result.status == 2 && result.error.empty() && !no_target.can_undo(),
          "history Column with no matching owner returns2");
    runtime.history = false;
    result = execute_batch_operation(no_target, 22, empty, runtime);
    check(result.status == 1219 && !no_target.can_undo(), "cross-file Column with no matching owner returns1219");
    Document geometry(data);
    auto size = default_batch_operation(26);
    set(size, "CelWidth", 200);
    set(size, "CelHeight", 201);
    real(size, "CelResolution", 72);
    set(size, "ViewWidth", 65);
    set(size, "ViewHeight", 66);
    result = execute_batch_operation(geometry, 26, size);
    check(result.status == 1219 && geometry.data.base.width() == 65 && geometry.data.base.height() == 66 &&
              geometry.data.base.dpi == 144,
          "pixel-unit ChangeSize uses View dimensions at live DPI");
    result = execute_batch_operation(geometry, 26, size);
    check(result.status == 2 && result.error.empty(), "equal ChangeSize returns native2");
    auto resolution = default_batch_operation(27);
    set(resolution, "CelWidth", 12);
    set(resolution, "CelHeight", 34);
    real(resolution, "CelResolution", 72);
    set(resolution, "ViewWidth", 67);
    set(resolution, "ViewHeight", 68);
    real(resolution, "ViewResolutiont", 999);
    result = execute_batch_operation(geometry, 27, resolution);
    check(result.status == 1219 && geometry.data.base.width() == 67 && geometry.data.base.height() == 68 &&
              geometry.data.base.dpi == 144 && geometry.data.base.dialog_dpi == 72 &&
              geometry.data.base.lengths[14].value == 12 && geometry.data.base.lengths[15].value == 34,
          "nonresampling Batch resolution separates worker pixels/actual DPI/dialog values");
    Document blank(data);
    auto changed = blank.data;
    blank.data.layers[0].planes[0].raster->set_pixel(3, 3, Pixel::rgba8(2, 3, 4));
    blank.commit(changed, "prior");
    const auto origin = blank.data.base.lengths[2];
    auto margins = default_batch_operation(33);
    real(margins, "BlankLeft", 100);
    real(margins, "BlankRight", -100);
    result = execute_batch_operation(blank, 33, margins);
    check(result.status == 1219 && blank.data.base.width() == 64 && blank.data.base.lengths[6].value == 1 &&
              blank.data.base.lengths[8].value == -1 && blank.data.base.lengths[2] == origin && blank.can_undo(),
          "equal-extent blank margins update without origin shift or history clear");
    real(margins, "BlankLeft", 300);
    real(margins, "BlankRight", -100);
    result = execute_batch_operation(blank, 33, margins);
    check(result.status == 1219 && blank.data.base.width() == 66 && !blank.can_undo(),
          "changed blank extent invokes resize and clears prior history");
    real(margins, "BlankLeft", 155);
    const auto raw = store_batch_operation_preferences(33, margins);
    const auto native = store_batch_operation_preferences(33, margins, {}, true);
    check(read_pref_f64(lookup_preference_record(raw, ascii("BlankLeft"), 8).payload) == 155 &&
              read_pref_f64(lookup_preference_record(native, ascii("BlankLeft"), 8).payload) == 200,
          "wire-preserving and native-object blank writers distinguish fractional pixel quantization");
    set(margins, "BlankUnit", -2);
    real(margins, "BlankLeft", 160);
    auto normalized = store_batch_operation_preferences(33, margins, {}, true);
    check(read_pref_i32(lookup_preference_record(normalized, ascii("BlankUnit"), 4).payload) == 0 &&
              read_pref_f64(lookup_preference_record(normalized, ascii("BlankLeft"), 8).payload) == 200,
          "native blank writer saves RCLength's retained unit for sentinel-2");
    set(margins, "BlankUnit", 1);
    real(margins, "BlankLeft", 29);
    normalized = store_batch_operation_preferences(33, margins, {}, true);
    check(Bytes(lookup_preference_record(normalized, ascii("BlankLeft"), 8).payload.begin(),
                lookup_preference_record(normalized, ascii("BlankLeft"), 8).payload.end()) ==
              Bytes({0x40, 0x3c, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}),
          "native physical blank writer preserves load/save multiply rounding");
}
BatchOperationItem airbrush_item(std::initializer_list<Pixel> colors, int radius) {
    PrefArchive records{{ascii("ListSize"), pref_i32_payload(1)},
                        {ascii("ColorNum-0"), pref_i32_payload(int(colors.size()))},
                        {ascii("Done-0"), pref_i32_payload(1)},
                        {ascii("EffectSizePx-0"), pref_i32_payload(radius)}};
    int n{};
    for (auto p : colors)
        records.push_back({ascii("Color-0-" + std::to_string(n++)), pref_u64_payload(pack_plane_split_pff_color(p))});
    auto item = load_batch_operation_preferences(24, records);
    item.common.layers[0].check = 1;
    return item;
}
void columns() {
    for (int depth : {32, 64}) {
        auto source = make_document(3, 1, depth);
        auto& owner = source.layers[0];
        owner.common.flags[2] = 0;
        owner.planes[0].common.flags[2] = 0;
        auto& pixels = *owner.planes[0].raster;
        const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255), green = Pixel::rgba8(0, 255, 0);
        pixels.set_pixel(0, 0, red);
        pixels.set_pixel(1, 0, blue);
        pixels.set_pixel(2, 0, green);
        Document d(source);
        auto item = airbrush_item({red, blue}, 1);
        auto result = execute_batch_operation(d, 24, item);
        const auto mean = depth == 32 ? Pixel::rgba8(127, 0, 127) : Pixel{32767, 0, 32767, 65535};
        check(result.status == 1219 && result.error.empty() && d.can_undo(),
              "Batch AirBrush admits unmarked visible owner and appends column history");
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == mean &&
                  d.data.layers[0].planes[0].raster->pixel(1, 0) == mean &&
                  d.data.layers[0].planes[0].raster->pixel(2, 0) == green,
              "restricted mean excludes unlisted neighbors and centers without feedback");
        d.set_visibility(0, {}, false);
        d.undo();
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == red && !d.data.layers[0].common.flags[1],
              "AirBrush raster history preserves later visibility");
        d.redo();
        check(d.data.layers[0].planes[0].raster->pixel(0, 0) == mean, "AirBrush redo uses lazy typed opposite");
        auto transparent = make_document(1, 1, depth);
        transparent.layers[0].planes[0].raster->set_pixel(0, 0, Pixel{257, 514, 771, 0});
        Document t(transparent);
        item = airbrush_item({Pixel{257, 514, 771, 0}, red}, 0);
        result = execute_batch_operation(t, 24, item);
        check(result.status == 1219 && t.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel{},
              "zero-radius restricted mean normalizes transparent profile RGB to white");
        auto split = default_batch_operation(25);
        split.common.layers[0].check = 1;
        color(split, "Color-0", red);
        set(split, "Done-0", 1);
        Document s(source);
        result = execute_batch_operation(s, 25, split);
        check(result.status == 1219 && s.data.layers[0].planes[0].raster->pixel(0, 0) == red &&
                  !s.data.layers[0].planes[0].raster->pixel(1, 0).a,
              "Batch Split exact mask filters unmarked raster children");
        s.undo();
        check(s.data.layers[0].planes[0].raster->pixel(1, 0) == blue,
              "Batch Split raster history restores rejected sample");
    }
    auto source =
        decode_cel(retas_test::vector_paint_fixture(32, 0x21200000, 0, 0, 1, {}, retas_test::vector_material_nodes()));
    auto original = decode_vector_paint_archive(source.layers[0]);
    original.border.vertices = {0, 1, 2, 3};
    original.loops[0].value.region = 1;
    VectorArchiveRegion exterior;
    exterior.outer.region = 1;
    exterior.holes = {0};
    original.regions.push_back({1, exterior, {}});
    original.border.regions.push_back(1);
    original.face_high_water[1] = 1;
    source.layers[0].specific = encode_vector_paint_archive(original);
    const auto fill = unpack_plane_split_pff_color(original.faces[0].value.color);
    Document vector(source);
    auto item = airbrush_item({fill, Pixel{}}, 0);
    const auto result = execute_batch_operation(vector, 24, item);
    check(result.status == 1219 && result.error.empty(),
          ("Batch vector AirBrush processes solid Region adjacent to absent Face: " + result.error).c_str());
    const auto changed = decode_vector_paint_archive(vector.data.layers[0]);
    check((changed.faces[0].value.flags & 15) == 4 && changed.textures.size() == 1 &&
              changed.regions.size() == original.regions.size(),
          "vector AirBrush creates a shared texture without changing Region topology");
    const auto texture = decode_vector_texture(changed.textures[0].value);
    check(texture.flags == 0x12 && texture.scale_x_bits == 0x41800000 && texture.scale_y_bits == 0x41800000,
          "vector restricted brush freezes native texture flags and raw16 scale");
    vector.undo();
    check((decode_vector_paint_archive(vector.data.layers[0]).faces[0].value.flags & 15) == 1,
          "vector column history restores prior solid Face");
    vector.redo();
    check((decode_vector_paint_archive(vector.data.layers[0]).faces[0].value.flags & 15) == 4,
          "vector column redo restores texture closure");
    auto split = default_batch_operation(25);
    Document rejected(source);
    const auto separated = execute_batch_operation(rejected, 25, split);
    check(separated.status == 1219 && decode_vector_paint_archive(rejected.data.layers[0]).faces.empty(),
          ("vector Split erases rejected Face while retaining boundary topology: " + separated.error).c_str());
    rejected.undo();
    check(decode_vector_paint_archive(rejected.data.layers[0]).faces.size() == 1,
          "vector Split typed Undo restores Face");
}
void vector_line_history() {
    auto source = decode_cel(retas_test::vector_line_fixture());
    source.layers[0].planes[0].common.flags[2] = 0;
    source.layers[0].common.flags[2] = 0;
    Document d(source);
    auto volume = default_batch_operation(19);
    volume.common.layers[8] = {1, 1};
    set(volume, "AddPx", 1);
    BatchOperationRuntime runtime;
    runtime.use_millimeters = false;
    const auto original = decode_vector_line_archive(source.layers[0]);
    auto result = execute_batch_operation(d, 19, volume, runtime);
    check(result.status == 1219 && result.error.empty() && d.can_undo(),
          ("Batch vector width builds per-Vert ROI history: " + result.error).c_str());
    const auto changed = decode_vector_line_archive(d.data.layers[0]);
    check(changed.lines[0].value.half_width_bits != original.lines[0].value.half_width_bits,
          "Batch vector width edits unmarked Vert LC");
    d.data.layers[0].planes[0].common.color = 0xffff00000000ffffull;
    d.set_visibility(0, {}, false);
    d.undo();
    const auto undone = decode_vector_line_archive(d.data.layers[0]);
    check(undone.lines[0].value.half_width_bits == original.lines[0].value.half_width_bits &&
              !d.data.layers[0].common.flags[1] &&
              undone.lines[0].value.color == d.data.layers[0].planes[0].common.color,
          "VecDraw ROI Undo restores width and uses live plane color without reverting visibility");
    d.redo();
    check(decode_vector_line_archive(d.data.layers[0]).lines[0].value.half_width_bits ==
              changed.lines[0].value.half_width_bits,
          "VecDraw ROI redo restores lazy opposite");
    Document smooth(source);
    auto item = default_batch_operation(20);
    set(item, "SmoothLevel", 0);
    result = execute_batch_operation(smooth, 20, item);
    check(result.status == 1219 && result.error.empty() && smooth.can_undo(),
          ("Batch Smooth records positive raw damage as a full VecDraw stack: " + result.error).c_str());
    smooth.undo();
    check(decode_vector_line_archive(smooth.data.layers[0]).models[0].value.scalars == original.models[0].value.scalars,
          "full-stack VecDraw restores native pre-smooth model scalars");
    smooth.redo();
    check(smooth.can_undo(), "full-stack VecDraw redo publishes opposite atomically");
    Document normal(make_document(2, 2));
    item.common.layers[0] = {1, 1};
    result = execute_batch_operation(normal, 20, item);
    check(result.status == 1219 && !normal.can_undo() && result.error.empty(),
          "Batch Smooth without actual Vert children returns successful no-op");
    {
        using namespace vector_paint_history_detail;
        Budget budget;
        auto owner = source.layers[0];
        auto post = owner;
        auto a = decode_vector_line_archive(post);
        a.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(18.0f);
        post.specific = encode_vector_line_archive(a);
        auto manager = Manager::ensure({}, owner, budget);
        auto bound = manager->bind_draw(owner, post, {}, {}, budget);
        auto other = owner;
        other.common.runtime_identity = next_element_identity();
        auto switched = Manager::ensure(bound.manager, other, budget, true);
        const auto paired = switched->baseline_owner();
        auto unpaired = switched->replay(*bound.edit, post, budget);
        check(decode_vector_line_archive(unpaired.layer).lines[0].value.half_width_bits ==
                      original.lines[0].value.half_width_bits &&
                  unpaired.manager->baseline_owner() == paired,
              "VecDraw replay restores unpaired live owner without rebinding current cached peer");
    }
    auto shared = retas_test::vector_joined_width_fixture();
    shared.layers[0].planes[0].family = 0x21210001;
    Writer top, refs, specific;
    retas_test::vector_refs(top, {0, 1, 2});
    retas_test::vector_refs(top, {0, 1});
    retas_test::vector_refs(refs, {0, 1});
    specific.section(top.data);
    specific.section(refs.data);
    shared.layers[0].planes[0].specific = specific.data;
    Document partial(shared);
    auto local = shared;
    auto local_graph = decode_vector_line_archive(local.layers[0]);
    local_graph.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(17.0f);
    local.layers[0].specific = encode_vector_line_archive(local_graph);
    BatchContentTarget roi{0, true, {}, 0, std::array<std::int32_t, 4>{200, 200, 450, 350}};
    partial.publish_batch_content(std::move(local), std::span(&roi, 1), true, "Width ROI");
    check(partial.can_undo(), "shared-endpoint edit prepares explicit typed ROI");
    auto late = decode_vector_line_archive(partial.data.layers[0]);
    late.lines[1].value.half_width_bits = std::bit_cast<std::uint32_t>(99.0f);
    partial.data.layers[0].specific = encode_vector_line_archive(late);
    partial.data.layers[0].runtime_vector_high_water[5] = 7;
    partial.undo();
    const auto restored = decode_vector_line_archive(partial.data.layers[0]);
    const auto topology = vector_line_plane_topology(partial.data.layers[0].planes[0]);
    check(restored.lines[1].value.half_width_bits == std::bit_cast<std::uint32_t>(99.0f),
          ("ROI Undo keeps outside LC width, actual=" +
           std::to_string(std::bit_cast<float>(restored.lines[1].value.half_width_bits)))
              .c_str());
    check(std::ranges::count(topology.vertices, 0) == 1, "ROI Undo attaches shared Vertex exactly once");
    check(partial.data.layers[0].runtime_vector_high_water[5] == 7, "ROI Undo keeps live H");
    partial.redo();
    check(partial.can_undo(), "shared-endpoint ROI lazy opposite replays");
}
void extended_line_history() {
    for (bool shape : {false, true}) {
        auto source = retas_test::vector_paint_line_fixture(32, 0x21200000u, 0x21210001u);
        auto paint = decode_vector_paint_archive(source.layers[0]);
        paint.gradnodes.clear();
        paint.face_high_water[3] = -1;
        paint.border.vertices = {0, 1, 2, 3};
        VectorShapeArchive envelope;
        envelope.paint = paint;
        if (shape) {
            source.layers[0].family = 0x40002000u;
            VectorArchiveShape leaf;
            leaf.line = 0;
            leaf.region = -17;
            leaf.flags = 5;
            leaf.x = 19;
            envelope.shapes.push_back({7, leaf, {0x91}});
            envelope.high_water = 7;
            source.layers[0].specific = encode_vector_shape_archive(envelope);
        } else
            source.layers[0].specific = encode_vector_paint_archive(paint);
        const auto graph = [shape](const Layer& l) {
            return shape ? decode_vector_shape_archive(l).paint : decode_vector_paint_archive(l);
        };
        for (int kind : {19, 20}) {
            Document document(source);
            auto item = default_batch_operation(kind);
            for (auto& rule : item.common.layers)
                rule = {1, 1};
            if (kind == 19)
                set(item, "AddPx", 2);
            else
                set(item, "SmoothLevel", 0);
            BatchOperationRuntime runtime;
            runtime.use_millimeters = false;
            const auto result = execute_batch_operation(document, kind, item, runtime);
            check(result.status == 1219 && result.error.empty() && document.can_undo(),
                  ("extended owner typed history: " + result.error).c_str());
            const auto post = graph(document.data.layers[0]);
            const auto border = document.data.layers[0].planes[0].specific;
            document.data.layers[0].common.color = 0x1234;
            document.undo();
            const auto undone = graph(document.data.layers[0]);
            check(undone.base.lines[0].value.half_width_bits == paint.base.lines[0].value.half_width_bits &&
                      document.data.layers[0].common.color == 0x1234 &&
                      document.data.layers[0].planes[0].specific == border,
                  "extended Draw Undo preserves Border/Face lists and live Common");
            check(undone.faces.size() == paint.faces.size() &&
                      undone.faces[0].value.color == paint.faces[0].value.color &&
                      undone.regions.size() == paint.regions.size() &&
                      undone.regions[0].value.faces == paint.regions[0].value.faces,
                  "extended Draw keeps independent Face/Region closure");
            document.redo();
            check(graph(document.data.layers[0]).base.lines[0].value.half_width_bits ==
                      post.base.lines[0].value.half_width_bits,
                  "extended Draw Redo restores edited LC");
            if (shape) {
                const auto out = decode_vector_shape_archive(document.data.layers[0]);
                check(out.shapes[0].value.x == 19 && out.shapes[0].suffix == Bytes{0x91},
                      "Draw13 preserves Shape leaf value and receiver suffix");
            }
        }
    }
    auto skipped = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21220001));
    const auto before = skipped.layers[0].specific;
    Document document(skipped);
    auto item = default_batch_operation(19);
    for (auto& rule : item.common.layers)
        rule = {1, 1};
    BatchOperationRuntime runtime;
    runtime.use_millimeters = false;
    const auto result = execute_batch_operation(document, 19, item, runtime);
    check(result.status == 1219 && result.error.empty() && document.can_undo() &&
              document.data.layers[0].specific != before,
          "Batch19 processes21220001 through Vert ROI history");
}
void mixed_history() {
    for (bool shape : {false, true}) {
        auto source = retas_test::vector_paint_line_fixture(32, 0x21200000u, 0x21210001u);
        auto paint = decode_vector_paint_archive(source.layers[0]);
        paint.gradnodes.clear();
        paint.face_high_water[3] = -1;
        paint.border.vertices = {0, 1, 2, 3};
        const auto seed = decode_vector_line_archive(decode_cel(retas_test::vector_line_fixture()).layers[0]);
        for (auto r : seed.vertices) {
            r.index += 6;
            for (auto& id : r.value.subcurves)
                id += 5;
            paint.base.vertices.push_back(r);
        }
        for (auto r : seed.subcurves) {
            r.index += 5;
            r.value.vertex_a += 6;
            r.value.vertex_b += 6;
            r.value.model += 2;
            paint.base.subcurves.push_back(r);
        }
        for (auto r : seed.models) {
            r.index += 2;
            for (auto& id : r.value.subcurves)
                id += 5;
            r.value.line = 1;
            paint.base.models.push_back(r);
        }
        auto line = seed.lines[0];
        line.index = 1;
        for (auto& member : line.value.members)
            member.model += 2;
        paint.base.lines.push_back(line);
        paint.base.high_water[0] = 7;
        paint.base.high_water[2] = 5;
        paint.base.high_water[3] = 2;
        paint.base.high_water[5] = 1;
        auto pure = source.layers[0].planes.back();
        pure.family = 0x21120001u;
        pure.common.runtime_identity = next_element_identity();
        Writer refs;
        retas_test::vector_refs(refs, {1});
        pure.specific = refs.data;
        source.layers[0].planes.push_back(pure);
        if (shape) {
            source.layers[0].family = 0x40002000u;
            VectorShapeArchive envelope;
            envelope.paint = paint;
            VectorArchiveShape leaf;
            leaf.line = 1;
            leaf.region = 0;
            envelope.shapes.push_back({7, leaf, {0x91}});
            envelope.high_water = 7;
            source.layers[0].specific = encode_vector_shape_archive(envelope);
        } else
            source.layers[0].specific = encode_vector_paint_archive(paint);
        const auto graph = [shape](const Layer& owner) {
            return shape ? decode_vector_shape_archive(owner).paint : decode_vector_paint_archive(owner);
        };
        Document document(source);
        auto volume = default_batch_operation(19);
        for (auto& rule : volume.common.layers)
            rule = {1, 1};
        set(volume, "Type", 4);
        set(volume, "ConstPx", 8);
        BatchOperationRuntime runtime;
        runtime.use_millimeters = false;
        const auto result = execute_batch_operation(document, 19, volume, runtime);
        check(result.status == 1219 && result.error.empty() && document.can_undo(),
              ("mixed Vert/Pure native compound supports Shape/Paint: " + result.error).c_str());
        const auto after = graph(document.data.layers[0]);
        check((after.base.models[1].value.flags & 2) && (after.base.models[2].value.flags & 2),
              "Const width updates both independently owned models");
        {
            using namespace vector_paint_history_detail;
            Budget budget;
            const auto before = source.layers[0], post = document.data.layers[0];
            auto draw = Manager::ensure({}, before, budget, false, true);
            auto draw_edit = draw->bind_draw(before, post, {}, {}, budget);
            auto other = before;
            other.common.runtime_identity = next_element_identity();
            auto paint_peer = Manager::ensure(draw_edit.manager, other, budget, true, false);
            const auto* paint_baseline = paint_peer->paint_baseline();
            const auto unpaired_draw = paint_peer->replay(*draw_edit.edit, post, budget);
            check(paint_baseline && unpaired_draw.manager->paint_baseline() == paint_baseline,
                  "unpaired Draw replay retains another owner's Paint cache");
            auto paint_manager = Manager::ensure({}, before, budget);
            auto paint_edit = paint_manager->bind(post, {}, budget);
            auto draw_peer = Manager::ensure(paint_edit.manager, other, budget, true, true);
            const auto* draw_baseline = draw_peer->baseline_owner();
            const auto unpaired_paint = draw_peer->replay(*paint_edit.edit, post, budget);
            check(draw_baseline && unpaired_paint.manager->baseline_owner() == draw_baseline,
                  "unpaired Paint replay retains another owner's Draw cache");
        }

        if (!shape) {
            auto replacement = default_batch_operation(22);
            for (auto& rule : replacement.common.layers)
                rule = {1, 1};
            color(replacement, "ColorSrc-0", unpack_plane_split_pff_color(paint.faces[0].value.color));
            color(replacement, "ColorDst-0", Pixel::rgba8(255, 0, 0));
            set(replacement, "Done-0", 1);
            const auto replaced = execute_batch_operation(document, 22, replacement);
            check(replaced.status == 1219 && replaced.error.empty(), "Paint column follows mixed Draw/Paint compound");
            document.undo();
            const auto restored = graph(document.data.layers[0]);
            check(restored.base.models[1].value.flags == after.base.models[1].value.flags &&
                      restored.base.models[2].value.flags == after.base.models[2].value.flags &&
                      restored.border.models == paint.border.models && restored.border.regions == paint.border.regions,
                  "Undo column retains updated Vert model and complete Border ownership after manager switch");
        }
        document.undo();
        const auto undone = graph(document.data.layers[0]);
        check(undone.base.lines[0].value.half_width_bits == paint.base.lines[0].value.half_width_bits &&
                  undone.base.lines[1].value.half_width_bits == paint.base.lines[1].value.half_width_bits,
              "mixed compound Undo restores both LC widths");
        document.redo();
        check(graph(document.data.layers[0]).base.lines[1].value.half_width_bits ==
                  after.base.lines[1].value.half_width_bits,
              "Shape/Paint Pure history Redo restores width");
    }
    auto source = decode_cel(retas_test::vector_line_fixture());
    auto raster = make_document(64, 48, 32).layers[0].planes[0];
    raster.raster->set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
    source.layers[0].planes.push_back(raster);
    auto zero = raster;
    zero.common.runtime_identity = next_element_identity();
    zero.common.resolution = 1;
    zero.raster->resolution = 1;
    source.layers[0].planes.push_back(zero);
    Document document(source);
    auto volume = default_batch_operation(19);
    for (auto& rule : volume.common.layers)
        rule = {1, 1};
    set(volume, "AddPx", 2);
    BatchOperationRuntime runtime;
    runtime.use_millimeters = false;
    const auto result = execute_batch_operation(document, 19, volume, runtime);
    check(result.status == 1219 && result.error.empty() &&
              document.data.layers[0].planes[1].raster->pixel(3, 2) == Pixel::rgba8(255, 0, 0),
          "positive radius raster companion publishes with vector width");
    const auto newer = Pixel::rgba8(1, 2, 3);
    document.data.layers[0].planes[1].raster->set_pixel(60, 40, newer);
    document.data.layers[0].planes[2].raster->set_pixel(3, 3, newer);
    document.undo();
    check(document.data.layers[0].planes[1].raster->pixel(3, 2).a == 0 &&
              document.data.layers[0].planes[1].raster->pixel(60, 40) == newer &&
              document.data.layers[0].planes[2].raster->pixel(3, 3) == newer,
          "raster companion Undo restores only actual positive-radius ROI and leaves radius-zero child live");
}
void low_depth_restricted() {
    const auto black = Pixel::rgba8(0, 0, 0), white = Pixel::rgba8(255, 255, 255);
    for (int depth : {1, 2, 8, 16, 24}) {
        auto source = make_document(2, 1, depth);
        const std::uint64_t black_raw = depth == 1 ? 1 : depth == 2 ? 3 : depth == 8 ? 255 : depth == 16 ? 255 : 0;
        selection_detail::store_raw_pixel(*source.layers[0].planes[0].raster, 0, 0, black_raw);
        Document d(source);
        auto item = airbrush_item({black, white}, 0);
        auto result = execute_batch_operation(d, 24, item);
        check(result.status == 1219 && result.error.empty() && d.can_undo(),
              "restricted AirBrush uses native virtual Get32/Set64 for low depths");
        check(selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, 0, 0) == black_raw,
              "zero-radius opaque low-depth class retains native raw sample");
        d.undo();
        check(selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, 0, 0) == black_raw,
              "low-depth AirBrush typed history replays");
    }
    auto source = make_document(1, 1);
    source.layers[0].planes[0].common.opacity_mode = 5;
    source.layers[0].planes[0].raster->set_pixel(0, 0, white);
    Document d(source);
    auto item = airbrush_item({white, Pixel::rgba8(255, 255, 255, 10)}, 0);
    auto result = execute_batch_operation(d, 24, item);
    check(result.status == 1219 && d.data.layers[0].planes[0].raster->pixel(0, 0) == white,
          "mode5 profile normalization collapses white alpha classes before execution");
    for (bool reverse : {false, true}) {
        auto source = make_document(1, 1);
        source.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0x12, 0x34, 0x56, 0));
        Document d(source);
        const Pixel a{0x1200, 0x3400, 0x5600, 0}, b{0x12ff, 0x34ff, 0x56ff, 1};
        auto item = reverse ? airbrush_item({b, a}, 0) : airbrush_item({a, b}, 0);
        result = execute_batch_operation(d, 24, item);
        check(result.status == 1219 && d.data.layers[0].planes[0].raster->pixel(0, 0) ==
                                           (reverse ? Pixel::rgba8(0x12, 0x34, 0x56, 0) : Pixel{}),
              "distinct WORD profiles with equal packed32 keys use first match and original WORD mean");
    }
}
void split_raw_send() {
    auto source = make_document(2, 2, 64);
    const auto prepared = prepare_binary_color_layer(source);
    check(prepared.handled, "binary pair prepares64-bit raw Send fixture");
    auto& color_plane = *source.layers[0].planes[0].raster;
    constexpr auto raw = 0x56781234ff000102ull;
    selection_detail::store_raw_pixel(color_plane, 0, 0, raw);
    selection_detail::store_raw_pixel(color_plane, 0, 1, raw);
    selection_detail::store_raw_pixel(color_plane, 1, 0, 0xffff111122223333ull);
    auto item = default_batch_operation(25);
    set(item, "PlaneType", 0x01000000);
    set(item, "fSpecifyColor", 1);
    color(item, "SpecifyColor", Pixel::rgba8(255, 0, 0));
    color(item, "Color-0", Pixel::rgba8(0, 1, 2, 255));
    color(item, "Color-1", Pixel::rgba8(120, 18, 52, 86));
    set(item, "Done-0", 1);
    set(item, "Done-1", 1);
    Document d(source);
    const auto result = execute_batch_operation(d, 25, item);
    check(result.status == 1219 && result.error.empty() &&
              selection_detail::raw_pixel(*d.data.layers[0].planes[1].raster, 0, 0) == raw &&
              selection_detail::raw_pixel(*d.data.layers[0].planes[1].raster, 0, 1) == raw,
          "Batch64 Send copies two raw4 half-samples using the physical source64 row stride");
    check(selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, 0, 0) == 0x00ffffff00ffffffull &&
              selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, 1, 0) == 0xffff111122223333ull,
          "Batch64 Send clears consumed raw4 halves and leaves later logical pixel unchanged");
    d.undo();
    check(selection_detail::raw_pixel(*d.data.layers[0].planes[0].raster, 0, 0) == raw,
          "raw4 Send typed history restores64-bit backing");
    d.redo();
    check(selection_detail::raw_pixel(*d.data.layers[0].planes[1].raster, 0, 0) == raw,
          "raw4 Send redo restores transferred native bytes");
    auto empty = default_batch_operation(25);
    empty.common.layers[0].check = 1;
    auto tile_source = make_document(1, 1);
    tile_source.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
    Document cleared(tile_source);
    check(execute_batch_operation(cleared, 25, empty).status == 1219 &&
              cleared.data.layers[0].planes[0].raster->tiles.size() == 1,
          "Batch Split retains allocated clear blocks without Optimize");
}
}  // namespace
int main() {
    try {
        preferences();
        archive_runtime_snapshot();
        filter_execution();
        line_color_geometry();
        columns();
        vector_line_history();
        extended_line_history();
        mixed_history();
        low_depth_restricted();
        split_raw_send();
        std::cout << checks << " Batch operation checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Batch operation check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
