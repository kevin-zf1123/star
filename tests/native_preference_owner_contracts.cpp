#include "command_support.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/tool_preferences.hpp"
#include "retas/line_tool_preferences.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include <algorithm>
#include "retas/gradation_tool_preferences.hpp"
#include "retas/stamp_tool_preferences.hpp"
#include "retas/consecutive_fill_archive.hpp"
#include "retas/document.hpp"
#include <bit>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class E = std::exception, class F> void rejects(F action, const char* message) {
    bool rejected{};
    try {
        action();
    } catch (const E&) {
        rejected = true;
    }
    check(rejected, message);
}
Bytes hex(std::string_view text) {
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("Invalid fixture hex");
    };
    Bytes out;
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text.at(i + 1))));
    return out;
}
void write(const std::filesystem::path& path, const Bytes& bytes) {
    std::filesystem::create_directories(path.parent_path());
    write_file_atomic(path, bytes);
}
// Independent BE literals from the existing field contracts. Noncanonical
// flags, raw colors, signaling/quiet NaNs and signed zero are intentional.
const auto shape_wire = hex("0009536861706554797065000400000003"
                            "000d506f6c79676f6e506f696e7473000400000007"
                            "000a4372656174654c696e650004fffffffe"
                            "000850656e436f6c6f7200080123456789abcdef"
                            "000a50656e57696474684d6d00087ff0000000000042"
                            "000a50656e576964746850780004fffffff7"
                            "000a43726561746546696c6c000400000005"
                            "000946696c6c436f6c6f720008fedcba9876543210"
                            "00084d61676e65744f6e0004fffffffc"
                            "000b4d61676e6574506f776572000400000063"
                            "000a4856526174654c6f636b0004fffffff8"
                            "000952617465576964746800088000000000000000"
                            "000a526174654865696768740008fff8000000000077"
                            "000b537461727443656e746572000400000003"
                            "0009557365526f746174650004fffffff9"
                            "0009416e676c654c6f636b00040000000c");
const auto polyline_wire = hex("000543757276650004ffffffff"
                               "000a436c6f73655368617065000400000002"
                               "000a4372656174654c696e650004fffffffd"
                               "000850656e436f6c6f7200081234567890abcdef"
                               "000a50656e57696474684d6d00087ff8000000000055"
                               "000a50656e57696474685078000400000011"
                               "000a43726561746546696c6c0004fffffffe"
                               "000946696c6c436f6c6f720008fedcba9876543210"
                               "00084d61676e65744f6e000400000009"
                               "000b4d61676e6574506f7765720004fffffff8"
                               "0009416e676c654c6f636b000400000004");
const auto line_wire = hex("000a50656e57696474684d6d00087ff0000000000042"
                           "000a50656e576964746850780004fffffff7"
                           "0004496e4f6e0004fffffffe"
                           "000a496e4c656e6774684d6d00088000000000000000"
                           "000a496e4c656e67746850780004ffffffce"
                           "00054f75744f6e000400000003"
                           "000b4f75744c656e6774684d6d0008fff8000000000077"
                           "000b4f75744c656e677468507800047fffffff"
                           "00084d61676e65744f6e0004fffffffc"
                           "000b4d61676e6574506f776572000400000063"
                           "0009416e676c654c6f636b0004fffffff8"
                           "000b5061747465726e52656374000400000007");
const auto gradation_wire = hex("00074e6f64654e756d000400000003"
                                "0006436f6c6f723000080123456789abcdef"
                                "0004506f733000043f4ccccd"
                                "0006436f6c6f72310008fedcba9876543210"
                                "0004506f733100043e4ccccd"
                                "0006436f6c6f723200087777111122223333"
                                "0004506f733200043e4ccccd"
                                "0004547970650004fedcba98"
                                "0009416e676c654c6f636b0004fffffffe"
                                "0003416464000400000007"
                                "000c44697468657243686f6963650004fffffff7");
const auto stamp_wire = hex("000a50656e57696474684d6d00087ff8000000001234"
                            "000a50656e576964746850780004ffffffef"
                            "0008486172646e6573730004ffffff9c"
                            "0008496e74657276616c000400000000"
                            "00084d61736b4d6f64650004fffffffd"
                            "00075061747465726e0004deadbeef"
                            "000a50726573737572654f6e0004ffffffff"
                            "001150726573737572654f6e4f706163697479000400000007");
const auto fill_wire = hex("00084c69737453697a65000400000001"
                           "0007436f6c6f722d3000087807560534031201"
                           "00085461726765582d300004ffffffff"
                           "00085461726765592d30000400000002"
                           "0006446f6e652d300004fffffff9"
                           "000753686f77506f730004ffffffed");

template <class S, class Load, class Append>
void owner_contracts(const std::filesystem::path& root, const char* name, const Bytes& wire, Load load, Append append) {
    const auto subkey = std::string("Tool\\") + name;
    const auto source = root / "input" / "Tool" / name / "pref.pff",
               target = root / "output" / "Tool" / name / "pref.pff";
    const auto emitted = [&](const S& settings) {
        std::filesystem::remove(target);
        auto writer = NativePreferenceHost::open(root / "output", subkey, 2);
        append(*writer, settings);
        const auto pending = Bytes(writer->pending_bytes().begin(), writer->pending_bytes().end());
        writer->close();
        check(read_file(target) == pending, "typed append publishes its ordered opaque payloads");
        return pending;
    };
    write(source, wire);
    auto reader = NativePreferenceHost::open(root / "input", subkey, 1);
    const auto current = load(*reader, S{});
    reader->close();
    check(emitted(current) == wire, "all native owner fields load and append independent literal order and raw bits");
    const auto label_size = std::size_t(wire[0]) * 256 + wire[1], payload_at = label_size + 4;
    const auto width = std::size_t(wire[label_size + 2]) * 256 + wire[label_size + 3], first_end = payload_at + width;
    auto nul = wire;
    nul[0] = std::uint8_t((label_size + 2) >> 8);
    nul[1] = std::uint8_t(label_size + 2);
    nul.insert(nul.begin() + std::ptrdiff_t(label_size + 2), {0, 0xfe});
    auto duplicate = Bytes(wire.begin(), wire.begin() + std::ptrdiff_t(first_end));
    std::fill(duplicate.begin() + std::ptrdiff_t(payload_at), duplicate.end(), 0);
    nul.insert(nul.end(), duplicate.begin(), duplicate.end());
    nul.insert(nul.end(), {0, 0, 0xff});
    write(source, nul);
    reader = NativePreferenceHost::open(root / "input", subkey, 1);
    const auto native = load(*reader, S{});
    reader->close();
    check(emitted(native) == wire,
          "NUL-prefix first match beats conflicting bare duplicate and ignores unreachable malformed tail");
    auto wrong = Bytes(nul.begin(), nul.begin() + std::ptrdiff_t(label_size + 4));
    wrong.push_back(0);
    wrong.push_back(1);
    wrong.push_back(0x55);
    auto later = wire;
    std::fill(later.begin() + std::ptrdiff_t(payload_at), later.begin() + std::ptrdiff_t(first_end), 0);
    wrong.insert(wrong.end(), later.begin(), later.end());
    write(source, wrong);
    reader = NativePreferenceHost::open(root / "input", subkey, 1);
    const auto retained = load(*reader, current);
    reader->close();
    check(emitted(retained) == wire,
          "first native wrong-width field retains supplied current and blocks later valid duplicate");
}
void dynamic_fields(const std::filesystem::path& root) {
    const auto grad = root / "Tool" / "GradationTool" / "pref.pff";
    write(grad, hex("00094e6f64654e756d005a0004000000030004506f733200047f8000420000ff"));
    auto reader = NativePreferenceHost::open(root, "Tool\\GradationTool", 1);
    auto current = GradationToolSettings{};
    current.stops.resize(1);
    current.stops[0] = {0x1234, 0.5f};
    const auto grown = load_gradation_tool_preferences(*reader, current);
    reader->close();
    check(grown.stops.size() == 3 && grown.stops[0].color == 0x1234 &&
              grown.stops[1] == GradationStop{0xffff000000000000ull, 0},
          "native NodeNum grows initialized opaque-black stops while retaining existing lanes");
    check(std::bit_cast<std::uint32_t>(grown.stops[2].position) == 0x7f800042u,
          "native float payload remains an unnormalized signaling NaN");
    write(grad, hex("00074e6f64654e756d00015500074e6f64654e756d0004000000000000ff"));
    reader = NativePreferenceHost::open(root, "Tool\\GradationTool", 1);
    check(load_gradation_tool_preferences(*reader, current).stops.size() == 1,
          "native wrong-width NodeNum retains current count despite later zero");
    reader->close();
    write(grad, hex("00074e6f64654e756d0004ffffffff"));
    reader = NativePreferenceHost::open(root, "Tool\\GradationTool", 1);
    rejects<FormatError>([&] { load_gradation_tool_preferences(*reader, current); },
                         "negative native NodeNum rejects before candidate publication");
    reader->close();
    const auto fill = root / "BatchList1" / "BatchItem2" / "pref.pff";
    write(fill, hex("000a4c69737453697a65005a000400000001"
                    "0007436f6c6f722d3000087807560534031201"
                    "000a5461726765582d30005a0004ffffffff"
                    "00085461726765592d30000400000002"
                    "0006446f6e652d300004fffffff9"
                    "000753686f77506f730004ffffffed"
                    "00084c69737453697a65000400000000"
                    "00085461726765582d30000400000000"
                    "0000ff"));
    reader = NativePreferenceHost::open(root, "BatchList1\\BatchItem2", 1);
    auto item = load_consecutive_fill_preferences(*reader);
    reader->close();
    check(item.rows.size() == 7 && item.rows[0] == ConsecutiveFillRow{0x7807560534031201ull, -1, 2, -7, 0} &&
              item.show_pos == -19,
          "native BFIL NUL-label first matches retain count, Color64 and signed coordinates before seven-row padding");
    item.rows[0].color = 0;
    item.show_dialog = -9;
    item.current_row = 5;
    write(fill, hex("000c4c69737453697a650078797a00015500084c69737453697a65000400000001"));
    reader = NativePreferenceHost::open(root, "BatchList1\\BatchItem2", 1);
    const auto reset = load_consecutive_fill_preferences(*reader, item);
    reader->close();
    check(reset.rows.size() == 7 && reset.rows[0].color == 0xffffffffffffffffull && reset.show_dialog == 0 &&
              reset.current_row == 5,
          "native BFIL wrong-width ListSize resets rows before padding and normalizes ShowDialog only");
    write(fill, hex("00084c69737453697a650004ffffffff"));
    reader = NativePreferenceHost::open(root, "BatchList1\\BatchItem2", 1);
    rejects<FormatError>([&] { load_consecutive_fill_preferences(*reader); }, "negative native ListSize rejects");
    reader->close();
}
void budgets(const std::filesystem::path& root) {
    const auto path = root / "Tool" / "GradationTool" / "pref.pff";
    write(path, hex("00014b000400000007"));
    auto reader = NativePreferenceHost::open(root, "Tool\\GradationTool", 1);
    std::uint64_t work{};
    check(read_pref_i32(reader->lookup(ascii("K"), 4, work).payload) == 7 && work > 0,
          "lookup updates shared work on success");
    const auto once = work;
    reader->lookup(ascii("K"), 4, work);
    check(work == 2 * once, "repeated field reads accumulate work");
    work = 128ull * 1024 * 1024;
    reader->lookup(ascii("K"), 4, work);
    check(work == 128ull * 1024 * 1024 + once, "large prior scan counts accumulate");
    work = UINT64_MAX - 2;
    rejects<std::length_error>([&] { reader->lookup(ascii("K"), 4, work); },
                               "shared budget can fail after consuming part of a scan");
    check(work == UINT64_MAX - 1, "exception writes back the scan work already consumed");
    work = std::numeric_limits<std::uint64_t>::max();
    rejects<std::length_error>([&] { reader->lookup(ascii("K"), 4, work); },
                               "hostile initial work rejects without unsigned underflow");
    check(reader->lookup(ascii("K"), 4).status == PrefLookupStatus::Found,
          "failed accumulated lookup leaves cached source usable");
    reader->close();
    Bytes costly{0x20, 0};
    costly.insert(costly.end(), 8192, '\r');
    costly.insert(costly.end(), {0, 0});
    write(path, costly);
    reader = NativePreferenceHost::open(root, "Tool\\GradationTool", 1);
    check(reader->lookup(ascii("Missing"), 4).status == PrefLookupStatus::Missing &&
              reader->lookup(ascii("Missing"), 4).status == PrefLookupStatus::Missing,
          "independent getters each admit the bounded CR conversion");
    load_shape_tool_preferences(*reader);
    load_polyline_tool_preferences(*reader);
    load_line_tool_preferences(*reader);
    load_line_smooth_tool_preferences(*reader);
    load_gradation_tool_preferences(*reader);
    load_stamp_tool_preferences(*reader);
    load_consecutive_fill_preferences(*reader);
    reader->close();
    check(read_file(path) == costly, "repeated typed loads leave the input bytes intact");
}
void staged_save(const std::filesystem::path& root) {
    const auto file = root / "Tool" / "LineSmoothTool" / "pref.pff";
    Bytes old;
    const auto record = hex("00014b000199");
    for (std::size_t i = 0; i < 99995; ++i)
        old.insert(old.end(), record.begin(), record.end());
    write(file, old);
    save_line_smooth_tool_preferences(root, {});
    const auto retained = decode_preference_archive(read_file(file));
    check(retained.size() > 100000 && retained.back().payload == Bytes{0x99},
          "derived stage retains unknown records after a large base save");
}
std::string qpath(const std::filesystem::path& path) {
    return std::string(path.string());
}
void cli(const std::filesystem::path& root, const std::string& executable) {
    const auto run = [&](test_cli::Arguments arguments, bool success = true) {
        const auto process = test_cli::invoke(executable, arguments);
        if ((process.code == 0) != success)
            throw std::runtime_error(process.error);
        check(true, "native owner CLI exit matches expected result");
        return process.error;
    };
    struct Case {
        const char* operation;
        const char* owner;
        const Bytes* wire;
        test_cli::Arguments options;
    };
    const Case cases[]{
        {"shape-prefs-native",
         "ShapeTool",
         &shape_wire,
         {"--start-center", "-8", "--pen-px", "-3", "--pen-mm", "0.25", "--create-line", "-2"}},
        {"polyline-prefs-native", "PolylineTool", &polyline_wire, {"--curve", "-6", "--close-shape", "7"}},
        {"line-prefs-native", "LineTool", &line_wire, {"--in-on", "-4", "--out-length-px", "-9"}},
        {"gradation-prefs-native", "GradationTool", &gradation_wire, {"--add", "-7", "--dither", "-8"}},
        {"stamp-prefs-native", "StampTool", &stamp_wire, {"--pattern", "4294967295", "--pressure-on", "-7"}}};
    for (const auto& item : cases) {
        const auto source = root / "input" / item.owner, target = root / "output" / item.owner;
        auto input = *item.wire;
        const auto size = std::size_t(input[0]) * 256 + input[1];
        input[0] = std::uint8_t((size + 2) >> 8);
        input[1] = std::uint8_t(size + 2);
        input.insert(input.begin() + std::ptrdiff_t(size + 2), {0, 0xfe});
        const auto input_only = hex("000149000111");
        input.insert(input.end(), input_only.begin(), input_only.end());
        input.insert(input.end(), {0, 0, 0xff});
        write(source / "Tool" / item.owner / "pref.pff", input);
        write(target / "Tool" / item.owner / "pref.pff", hex("0009556e6b6e6f776e0058000280ff"));
        test_cli::Arguments args{qpath(source), qpath(target), item.operation};
        args << item.options;
        run(args);
        const auto saved = decode_preference_archive(read_file(target / "Tool" / item.owner / "pref.pff"));
        check(saved.back() == PrefRecord{ascii("Unknown"), {0x80, 0xff}} &&
                  std::ranges::none_of(saved, [](const auto& r) { return r.label == ascii("I"); }),
              "native CLI Close merges only output unknown fields and recodes their labels");
        if (std::string_view(item.owner) == "ShapeTool") {
            const auto s = load_shape_tool_preferences(saved);
            check(s.start_center == -8 && s.pen_width_px == -3 && s.pen_width_mm == 0.25 && s.create_line == -2 &&
                      s.pen_color == 0x0123456789abcdefull,
                  "Shape CLI overlays raw values and retains loaded colors");
        } else if (std::string_view(item.owner) == "PolylineTool") {
            const auto s = load_polyline_tool_preferences(saved);
            check(s.curve == -6 && s.close_shape == 7 && s.pen_width_px == 17,
                  "Polyline CLI accepts raw flags and preserves other loaded fields");
        } else if (std::string_view(item.owner) == "LineTool") {
            const auto s = load_line_tool_preferences(saved);
            check(s.in_on == -4 && s.out_length_px == -9 &&
                      std::bit_cast<std::uint64_t>(s.pen_width_mm) == 0x7ff0000000000042ull,
                  "Line CLI preserves raw NaN while applying taper options");
        } else if (std::string_view(item.owner) == "GradationTool") {
            const auto s = load_gradation_tool_preferences(saved);
            check(s.add == -7 && s.dither_choice == -8 && s.stops.size() == 3 && s.type == 0xfedcba98u,
                  "Gradation CLI preserves dynamic stops and raw type");
        } else {
            const auto s = load_stamp_tool_preferences(saved);
            check(s.pattern == 0xffffffffu && s.pressure_on == -7 && s.width_px == -17,
                  "Stamp CLI retains full pattern and signed settings");
        }
        run({qpath(target), qpath(target), item.operation});
        check(decode_preference_archive(read_file(target / "Tool" / item.owner / "pref.pff")) == saved,
              "native CLI same-root save closes input before write and reopens all fields");
    }
    const auto raw_shape = root / "raw-shape.pff", raw_polyline = root / "raw-polyline.pff";
    run({"-", qpath(raw_shape), "shape-prefs", "--create-line", "-5", "--create-fill", "7", "--pen-px", "-3",
         "--pen-mm", "0.5"});
    const auto shape = load_shape_tool_preferences(decode_preference_archive(read_file(raw_shape)));
    check(shape.create_line == -5 && shape.create_fill == 7 && shape.pen_width_px == -3 && shape.pen_width_mm == 0.5,
          "file-based preference commands also preserve raw flags and both widths");
    run({"-", qpath(raw_polyline), "polyline-prefs", "--curve", "-7", "--close-shape", "3"});
    const auto polyline = load_polyline_tool_preferences(decode_preference_archive(read_file(raw_polyline)));
    check(polyline.curve == -7 && polyline.close_shape == 3,
          "raw Polyline preference flags stay separate from drawing admission");
    check(run({"missing.cel", qpath(root / "unused.cel"), "shape", "--create-line", "-1"}, false)
              .contains("Shape pass option requires 0 or 1"),
          "drawing commands still reject nonboolean pass flags before file access");
    const auto costly_source = root / "costly", costly_target = root / "costly-output";
    Bytes costly{0x20, 0};
    costly.insert(costly.end(), 8192, '\r');
    costly.insert(costly.end(), {0, 0});
    write(costly_source / "Tool" / "ShapeTool" / "pref.pff", costly);
    const auto costly_file = costly_target / "Tool" / "ShapeTool" / "pref.pff";
    write(costly_file, hex("ff"));
    run({qpath(costly_source), qpath(costly_target), "shape-prefs-native"}, false);
    check(read_file(costly_file) == hex("ff"), "malformed destination prevents Close after a valid large source scan");
    write(costly_file, {});
    run({qpath(costly_source), qpath(costly_target), "shape-prefs-native"});
    check(!decode_preference_archive(read_file(costly_file)).empty(),
          "long CR labels allow typed CLI preferences to be written");
    const auto smooth = root / "smooth";
    const auto smooth_file = smooth / "Tool" / "LineSmoothTool" / "pref.pff";
    write(smooth_file, hex("00030d0d0d000199"));
    run({"-", qpath(smooth), "line-smooth-prefs-native", "--smooth-level", "7"});
    const auto smooth_records = decode_preference_archive(read_file(smooth_file));
    const std::vector<Bytes> smooth_labels{ascii("SmoothLevel"), ascii("SmoothCorner"),  ascii("WholeLine"),
                                           ascii("PenType"),     ascii("PenWidthMm"),    ascii("PenWidthPx"),
                                           ascii("PressureOn"),  ascii("SyncViewScale"), Bytes{'\r'}};
    check(smooth_records.size() == smooth_labels.size(),
          "LineSmooth native save writes derived3 then base5 and retained tail");
    for (std::size_t i = 0; i < smooth_labels.size(); ++i)
        check(smooth_records[i].label == smooth_labels[i], "two native Close stages establish exact final label order");
    check(smooth_records.back().payload == Bytes{0x99}, "unknown CR label passes through both Close conversions");
    const auto batch = root / "BatchSet";
    const auto leaf = batch / "BatchList1" / "BatchItem2" / "pref.pff";
    const auto parent = batch / "BatchList1" / "pref.pff";
    write(parent, hex("000e42617463684974656d4b696e6432000400000017"));
    const auto parent_bytes = read_file(parent);
    write(leaf, fill_wire);
    write(batch / "pref.pff", hex("ff"));
    write(batch / "BatchList1" / "BatchItem1" / "pref.pff", hex("fe"));
    run({qpath(batch), qpath(batch), "consecutive-fill-prefs-native", "--pref-subkey", "BatchList1\\BatchItem2",
         "--fill-row", "0123456789abcdef", "-3", "5", "-9", "--fill-family", "18"});
    const auto filled = decode_consecutive_fill_archive(read_file(leaf));
    check(filled.item.rows[0] == ConsecutiveFillRow{0x0123456789abcdefull, -3, 5, -9, 0} &&
              filled.item.rows.size() == 7 && filled.item.layers[17].select == 1,
          "BFIL CLI writes real explicit leaf and reopens row/family overlays");
    check(read_file(parent) == parent_bytes && read_file(batch / "pref.pff") == hex("ff") &&
              read_file(batch / "BatchList1" / "BatchItem1" / "pref.pff") == hex("fe"),
          "BFIL leaf save leaves parent metadata, root and sibling files untouched");
    run({qpath(batch), qpath(batch), "consecutive-fill-prefs-native", "--pref-subkey", "BatchList1\\BatchItem2"});
    const auto padded = decode_consecutive_fill_archive(read_file(leaf));
    check(padded.item.rows[0] == filled.item.rows[0] && padded.item.rows.size() == 7 && padded.records.size() == 73 &&
              padded.item.rows[1] == ConsecutiveFillRow{},
          "BFIL same-root reopen persists seven padded rows while retaining row zero");
    const auto untouched = root / "rejected";
    run({"-", qpath(untouched), "consecutive-fill-prefs-native"}, false);
    run({"-", qpath(untouched), "shape-prefs-native", "--pref-subkey", "Tool\\StampTool"}, false);
    run({"-", qpath(untouched), "consecutive-fill-prefs-native", "--pref-subkey", "..\\escape"}, false);
    check(!std::filesystem::exists(untouched),
          "invalid native command options reject before output directories are created");
    write(leaf, hex("ff"));
    run({qpath(batch), "-", "pff-close-native", "--pref-subkey", "BatchList1\\BatchItem2"});
    check(read_file(leaf) == hex("ff"), "explicit Close CLI preserves damaged BFIL leaf with no pending values");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const auto root = std::filesystem::path(temp.path());
        owner_contracts<ShapeToolSettings>(
            root / "shape", "ShapeTool", shape_wire, [](auto& h, auto s) { return load_shape_tool_preferences(h, s); },
            append_shape_tool_preferences);
        owner_contracts<PolylineToolSettings>(
            root / "polyline", "PolylineTool", polyline_wire,
            [](auto& h, auto s) { return load_polyline_tool_preferences(h, s); }, append_polyline_tool_preferences);
        owner_contracts<LineToolSettings>(
            root / "line", "LineTool", line_wire, [](auto& h, auto s) { return load_line_tool_preferences(h, s); },
            append_line_tool_preferences);
        owner_contracts<GradationToolSettings>(
            root / "grad", "GradationTool", gradation_wire,
            [](auto& h, auto s) { return load_gradation_tool_preferences(h, s); }, append_gradation_tool_preferences);
        owner_contracts<StampToolSettings>(
            root / "stamp", "StampTool", stamp_wire, [](auto& h, auto s) { return load_stamp_tool_preferences(h, s); },
            append_stamp_tool_preferences);
        dynamic_fields(root / "dynamic");
        budgets(root / "budget");
        staged_save(root / "staged");
        if (argc > 1)
            cli(root / "cli", test_cli::executable(argv[1]));
        std::cout << checks << " native preference owner checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
