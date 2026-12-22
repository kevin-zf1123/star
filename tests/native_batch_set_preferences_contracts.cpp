#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/batch_set_archive.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class E = std::exception, class F> void rejects(F action, const char* why) {
    bool rejected{};
    try {
        action();
    } catch (const E&) {
        rejected = true;
    }
    check(rejected, why);
}
Bytes hex(std::string_view text) {
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    Bytes out;
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(std::uint8_t(digit(text[i]) * 16 + digit(text.at(i + 1))));
    return out;
}
// Test-owned BE framing: payload literals are independent of production codecs.
using Fields = std::initializer_list<std::pair<std::string, Bytes>>;
Bytes wire(Fields fields) {
    Bytes out;
    for (const auto& [label, payload] : fields) {
        out.push_back(std::uint8_t(label.size() >> 8));
        out.push_back(std::uint8_t(label.size()));
        out.insert(out.end(), label.begin(), label.end());
        out.push_back(std::uint8_t(payload.size() >> 8));
        out.push_back(std::uint8_t(payload.size()));
        out.insert(out.end(), payload.begin(), payload.end());
    }
    return out;
}
Bytes txt(std::string_view text) {
    return {text.begin(), text.end()};
}
void write(const Path& path, const Bytes& bytes) {
    std::filesystem::create_directories(path.parent_path());
    write_file_atomic(path, bytes);
}
Path file(const Path& root, std::string_view relative = "") {
    return root / "BatchSet" / relative / "pref.pff";
}
void fixture(const Path& root) {
    write(file(root), wire({{"BatchSetCount", hex("00000003")},
                            {"BatchListKind1", hex("00000063")},
                            {"BatchListKind2", hex("00000000")},
                            {"BatchListKind3", hex("00000006")},
                            {"OpenFolder", txt("C:\\open\\\\")},
                            {"InputOnly", hex("33")}}));
    write(file(root, "BatchList2"), wire({{"BatchListCount", hex("00000003")},
                                          {std::string("BatchListName\0X", 15), {'\r', 'X'}},
                                          {"BatchListFocus", hex("0000004d")},
                                          {"BatchItemKind1", hex("00000001")},
                                          {"BatchItemKind2", hex("00000024")},
                                          {"BatchItemKind3", hex("00000002")}}));
    write(file(root, "BatchList2/BatchItem1"), wire({{"BatchItemSelect", hex("fffffffe")},
                                                     {"BatchItemShowDialog", hex("00000002")},
                                                     {"FocusFile", hex("0000004d")},
                                                     {"FocusFolder", hex("00000058")},
                                                     {"FocusFileTop", hex("00000063")},
                                                     {"FocusFolderTop", hex("0000006f")},
                                                     {"FileCount", hex("00000002")},
                                                     {"FilePath1", txt("A")},
                                                     {"FolderCount", hex("00000002")},
                                                     {"FolderPath2", txt("B")}}));
    write(file(root, "BatchList2/BatchItem3"), wire({{"SourceKind", hex("00000002")},
                                                     {"LayerName", txt("X")},
                                                     {"DivideFlag", hex("fffffffd")},
                                                     {"Path", txt("C:\\out\\\\")},
                                                     {"NumberKind", hex("fffffffe")},
                                                     {"WARN", hex("fffffffc")},
                                                     {"Number", hex("fffffff9")},
                                                     {"Extension", txt("DgA")},
                                                     {"CutFolderName", txt("cut\\")},
                                                     {"WaitTime", hex("fffffff8")}}));
    std::filesystem::create_directories(file(root, "BatchList3").parent_path());
    write(file(root, "BatchList4"), hex("ff"));
}
void projection(const Path& root) {
    fixture(root);
    const auto set = load_native_batch_set_preferences(root);
    check(set.lists.size() == 2 && set.lists[0].kind == 0 && set.lists[1].kind == 6,
          "native load skips missing list directories and compresses actual collection");
    const auto& list = *set.lists[0].list;
    check(list.items.size() == 2 && list.items[0].kind == 1 && list.items[1].kind == 2 && list.focus == 1,
          "native list skips missing unsupported child and applies actual append focus");
    check(list.name == "\r\n", "native list name matches NUL prefix and CR overwrite semantics");
    const auto& input = std::get<BatchInputItem>(list.items[0].value);
    check(input.files == std::vector<std::string>{"A", "A"} && input.folders == std::vector<std::string>{"A", "B"},
          "Input missing strings inherit across file and folder groups");
    check(input.focus_file == 1 && input.focus_folder == 1 && input.focus_file_top == 99 &&
              input.focus_folder_top == 111,
          "Input appends update group focus and retain focus-top fields");
    check(input.source_kind == 3 && input.common.selected == -2 && input.common.show_dialog == 0 &&
              input.common.layers[0] == ConsecutiveFillLayerRule{},
          "Input constructor/list-kind defaults and common normalization are distinct from BFIL");
    check(set.lists[1].list && set.lists[1].list->items.empty() && set.lists[1].list->focus == -1,
          "existing list directory without file loads empty defaults");
    check(set.open_folder == "C:\\open\\\\", "path loading preserves stored text before save conversion");
    const auto raw = load_batch_set_directory(root / "BatchSet");
    check(raw.set.lists.size() == 3 && !raw.set.lists[0].list && raw.set.lists[1].list->items.size() == 3 &&
              raw.set.lists[1].list->focus == 77,
          "archive projection independently preserves raw ordinal slots and focus");
    const auto& raw_input = std::get<BatchInputItem>(raw.set.lists[1].list->items[0].value);
    check(raw_input.files[1].empty() && raw_input.folders[0].empty() && raw_input.focus_file == 77,
          "raw archive keeps its deterministic empty-string and wire-focus policy");
    write(file(root, "BatchList2/BatchItem1"), wire({{"FileCount", hex("00000002")},
                                                     {"FilePath1", txt("A")},
                                                     {"FilePath2", txt(" ")},
                                                     {"FolderCount", hex("00000001")}}));
    const auto cleared = load_native_batch_set_preferences(root);
    const auto& c = std::get<BatchInputItem>(cleared.lists[0].list->items[0].value);
    check(c.files == std::vector<std::string>{"A", ""} && c.folders == std::vector<std::string>{""},
          "space sentinel clears the shared path carry before a missing folder");
}
void saving(const Path& source, const Path& target) {
    fixture(source);
    const auto set = load_native_batch_set_preferences(source);
    write(file(target), wire({{std::string("Unknown\0X", 9), hex("80ff")}, {"Zero", {}}, {"Tail", hex("12")}}));
    write(file(target, "BatchList1"), wire({{"ListUnknown", hex("55")}}));
    write(file(target, "BatchList1/BatchItem1"), wire({{"ItemUnknown", hex("66")}}));
    write(file(target, "BatchList9/BatchItem9"), hex("ff"));
    save_native_batch_set_preferences(target, set);
    const auto root = decode_preference_archive(read_file(file(target)));
    check(root.size() == 5 && root[0].label == txt("BatchSetCount") && root[0].payload == hex("00000002") &&
              root[1].label == txt("BatchListKind1") && root[2].label == txt("BatchListKind2") &&
              root[3] == PrefRecord{txt("OpenFolder"), txt("C:\\open")},
          "native save emits compacted root count/kinds then normalized OpenFolder");
    check(root.back() == PrefRecord{txt("Unknown"), hex("80ff")},
          "root Close reencodes output unknown NUL label and stops at zero payload");
    const auto list = decode_preference_archive(read_file(file(target, "BatchList1")));
    check(list[0].payload == hex("00000002") && list[1] == PrefRecord{txt("BatchListName"), {'\r'}} &&
              list[2].payload == hex("00000001") && list.back().label == txt("ListUnknown"),
          "list Close saves native text, append focus and destination-only unknown data");
    const auto input = decode_preference_archive(read_file(file(target, "BatchList1/BatchItem1")));
    check(input.size() == 54 && input[0].label == txt("BatchItemSelect") && input[41].label == txt("SourceKind") &&
              input[47].label == txt("FileCount") && input[48] == PrefRecord{txt("FilePath1"), txt("A")} &&
              input[51] == PrefRecord{txt("FolderPath1"), txt("A")},
          "native Input writes common41 then ordered subtype/path fields");
    const auto output = decode_preference_archive(read_file(file(target, "BatchList1/BatchItem2")));
    check(output.size() == 51 && output[44] == PrefRecord{txt("Path"), txt("C:\\out")} &&
              output[49] == PrefRecord{txt("CutFolderName"), txt("cut\\")},
          "Output writes all ten fields, trimming Path but retaining ordinary CutFolderName");
    check(read_file(file(target, "BatchList9/BatchItem9")) == hex("ff"),
          "native tree save leaves stale directories and opaque orphan bytes untouched");
    const auto reopened = load_native_batch_set_preferences(target);
    check(reopened.lists.size() == 2 && reopened.lists[0].list->items.size() == 2,
          "compacted native save reopens through actual collection path");
    // A later parent Close fails after its children have published.
    write(file(target, "BatchList1"), hex("ff"));
    const auto old_root = read_file(file(target));
    auto changed = set;
    std::get<BatchInputItem>(changed.lists[0].list->items[0].value).files[0] = "Changed";
    rejects<FormatError>([&] { save_native_batch_set_preferences(target, changed); },
                         "malformed list old file fails after completed child Close");
    const auto child = decode_preference_archive(read_file(file(target, "BatchList1/BatchItem1")));
    check(child[48].payload == txt("Changed") && read_file(file(target, "BatchList1")) == hex("ff") &&
              read_file(file(target)) == old_root,
          "later list failure retains completed child writes and prior parent/root files");
}
void defaults_and_limits(const Path& root) {
    write(file(root), wire({{"BatchSetCount", hex("00000001")}, {"BatchListKind1", hex("00000001")}}));
    write(file(root, "BatchList1"), wire({{"BatchListCount", hex("00000001")},
                                          {"BatchListFocus", hex("0000004d")},
                                          {"BatchItemKind1", hex("00000002")}}));
    std::filesystem::create_directories(file(root, "BatchList1/BatchItem1").parent_path());
    NativeBatchSetDefaults defaults;
    defaults.open_folder = "\\";
    defaults.layer_name = "P";
    defaults.output_path = "C:\\";
    defaults.number = -3;
    defaults.number_kind = 1;
    auto set = load_native_batch_set_preferences(root, defaults);
    const auto& p = std::get<BatchOutputItem>(set.lists[0].list->items[0].value);
    check(p.extension == "cel" && p.cut_folder_name == "" && p.warn == 1 && p.layer_name == "P" && p.path == "C:\\" &&
              p.number == -3 && p.number_kind == 1,
          "explicit constructor defaults combine with known native list-kind defaults");
    const auto dest = root / "saved";
    save_native_batch_set_preferences(dest, set);
    const auto saved = decode_preference_archive(read_file(file(dest, "BatchList1/BatchItem1")));
    check(saved[44].payload == txt("C:\\") && decode_preference_archive(read_file(file(dest)))[2].payload == txt("\\"),
          "drive and single-backslash roots retain their final separator");
    auto oversized = defaults;
    oversized.open_folder = std::string(131071, 'X');
    rejects<std::length_error>([&] { load_native_batch_set_preferences(root, oversized); },
                               "oversized supplied default rejects before projection copy");
    BatchSet server;
    server.open_folder = "\\\\server\\";
    save_native_batch_set_preferences(root / "server", server);
    check(decode_preference_archive(read_file(file(root / "server")))[1].payload == txt("\\\\server"),
          "documented UNC server path is non-root and loses its trailing separator");
    auto unresolved = load_native_batch_set_preferences(root);
    rejects<std::invalid_argument>([&] { save_native_batch_set_preferences(root / "unresolved", unresolved); },
                                   "unresolved machine fields reject native save before writes");
    check(!std::filesystem::exists(root / "unresolved"), "unresolved state does not create output directories");
    set.open_folder = "bad\r";
    rejects<std::invalid_argument>([&] { save_native_batch_set_preferences(root / "invalid", set); },
                                   "unsafe trailing CR fails complete preflight");
    check(!std::filesystem::exists(root / "invalid"), "bad text fails before native directory creation");
    set.open_folder = "\\\\server\\share\\";
    rejects<std::invalid_argument>([&] { save_native_batch_set_preferences(root / "unc", set); },
                                   "unresolved legacy UNC root classification rejects explicitly");
    write(file(root, "BatchList1"), wire({{"BatchListCount", hex("00000001")},
                                          {"BatchListFocus", hex("0000004d")},
                                          {"BatchItemKind1", hex("00000024")}}));
    std::filesystem::remove_all(file(root, "BatchList1/BatchItem1").parent_path());
    check(load_native_batch_set_preferences(root).lists[0].list->focus == 77,
          "missing unsupported child skips factory and preserves empty-list focus");
    std::filesystem::create_directories(file(root, "BatchList1/BatchItem1").parent_path());
    rejects<std::invalid_argument>([&] { load_native_batch_set_preferences(root); },
                                   "present unsupported kind rejects instead of inert projection");
    write(file(root), wire({{"BatchSetCount", hex("ffffffff")}, {"OpenFolder", txt("X")}}));
    check(load_native_batch_set_preferences(root).lists.empty(),
          "signed nonpositive count skips all child directories");
    write(file(root), wire({{"BatchSetCount", hex("00002711")}}));
    rejects<std::invalid_argument>([&] { load_native_batch_set_preferences(root); },
                                   "a large declared count must still validate a present unsupported kind");
    std::filesystem::remove_all(file(root, "BatchList1/BatchItem1").parent_path());
    check(load_native_batch_set_preferences(root).lists.size() == 1,
          "sparse list directory under a large declared count");
    Bytes costly{0x20, 0};
    costly.insert(costly.end(), 8192, '\r');
    costly.insert(costly.end(), {0, 0});
    write(file(root), costly);
    check(load_native_batch_set_preferences(root).lists.empty(), "long unrecognized preference label can be scanned");
    auto host = NativePreferenceHost::open(root, "BatchSet", 1);
    std::uint64_t work{};
    check(!host->string_value(txt("X"), work), "shared string lookup can return a bounded miss");
    const auto first = work;
    check(!host->string_value(txt("X"), work) && work == 2 * first,
          "successive lookups account for the same scan cost");
    work = retas::capacity::counter;
    rejects<std::length_error>([&] { host->string_value(txt("X"), work); }, "query detects counter overflow");
    host->close();
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { load_native_batch_set_preferences(root, {}, stop.get_token()); },
            "cancelled native load rejects before filesystem access");
}
void operation_kinds(const Path& root) {
    BatchSet set;
    set.open_folder = "";
    BatchList list;
    for (int kind = 3; kind <= 35; ++kind)
        if (batch_operation_kind(kind))
            list.items.push_back({kind, true, 1, 0, default_batch_operation(kind)});
    set.lists.push_back({6, std::move(list)});
    save_native_batch_set_preferences(root, set);
    const auto loaded = load_native_batch_set_preferences(root);
    check(loaded.lists[0].list->items.size() == 29, "native host loads every generic factory kind");
    for (std::size_t i = 0; i < 29; ++i)
        check(loaded.lists[0].list->items[i].kind == set.lists[0].list->items[i].kind &&
                  std::get<BatchOperationItem>(loaded.lists[0].list->items[i].value) ==
                      std::get<BatchOperationItem>(set.lists[0].list->items[i].value),
              "native generic subtype writer/reader preserves its complete typed packet");
    std::get<BatchOperationItem>(set.lists[0].list->items[0].value).common.own_setting = 0;
    save_native_batch_set_preferences(root, set);
    write(root / "Filter/Contrast/pref.pff", wire({{"Contrast", hex("00000011")}}));
    const auto inherited = load_native_batch_set_preferences(root);
    const auto& contrast = std::get<BatchOperationItem>(inherited.lists[0].list->items[0].value);
    check(contrast.global_settings_resolved &&
              read_pref_i32(lookup_preference_record(contrast.parameters, ascii("Contrast"), 4).payload) == 17,
          "native OwnSetting0 resolves the actual global Filter host");
}
std::string qpath(const Path& p) {
    return std::string(p.string());
}
void cli(const Path& root, const std::string& executable) {
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto process = test_cli::invoke(executable, args);
        check((process.code == 0) == success, process.error.c_str());
        return process.out;
    };
    const auto source = root / "source", copy = root / "copy", cel = root / "one.cel";
    run({"-", qpath(source), "batch-set-prefs-native", "--batch-input", qpath(cel), "--name", "Native", "--fill-row",
         "ffff00000000ffff", "0", "0", "1", "--fill-family", "1"});
    const auto set = load_native_batch_set_preferences(source);
    check(set.open_folder == "" && set.lists.size() == 1 && set.lists[0].list->items.size() == 3 &&
              std::get<ConsecutiveFillItem>(set.lists[0].list->items[1].value).rows.size() == 7,
          "native creation CLI writes a real Input/BFIL/Output tree");
    write(file(copy), wire({{"Unknown", hex("55")}}));
    run({qpath(source), qpath(copy), "batch-set-copy-native"});
    check(decode_preference_archive(read_file(file(copy))).back() == PrefRecord{txt("Unknown"), hex("55")},
          "native copy CLI merges the existing destination instead of raw tree replacement");
    run({qpath(copy), qpath(copy), "batch-set-copy-native"});
    check(load_native_batch_set_preferences(copy).lists[0].list->focus == 2,
          "same-root native copy closes all readers before publishing");
    run({qpath(copy), "-", "batch-set-run-native", "--batch-documents", qpath(root)}, false);
    check(!std::filesystem::exists(cel),
          "native runner reaches actual missing-file admission without synthesizing input");
    const auto original = make_document(3, 3, 32);
    write_file_atomic(cel, encode_cel(original));
    const auto result =
        nlohmann::json::parse(run({qpath(copy), "-", "batch-set-run-native", "--batch-documents", qpath(root)}));
    const auto reopened = decode_cel(read_file(cel));
    check(result.at("operation").get<std::string>() == "batch-set-run-native" && result.at("completed").get<bool>() &&
              result.at("saved_files").get<int>() == 1 && result.at("changed_pixels").get<int>() == 9,
          "native run CLI executes a real BFIL recipe and publishes one changed file");
    check(reopened.layers[0].planes[0].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0),
          "native-loaded recipe reaches actual raster mutation and CEL reopen");
    const auto inactive = root / "inactive-signed-gap";
    run({"-", qpath(inactive), "batch-set-prefs-native", "--batch-input", qpath(cel), "--fill-row", "ffff00000000ffff",
         "0", "0", "0", "--fill-family", "1"});
    const auto inactive_leaf = read_file(file(inactive, "BatchList1/BatchItem2"));
    for (const auto& gap : std::vector<test_cli::Arguments>{{"--close-gap-px", "-1"},
                                                            {"--close-gap-px", "-2147483648"},
                                                            {"--close-gap-mm", "-1"},
                                                            {"--close-gap-mm", "-1e300"}}) {
        write_file_atomic(cel, encode_cel(original));
        const auto result = nlohmann::json::parse(run(
            test_cli::Arguments{qpath(inactive), "-", "batch-set-run-native", "--batch-documents", qpath(root)} + gap));
        check(
            result.at("completed").get<bool>() && result.at("saved_files").get<int>() == 1 &&
                result.at("changed_pixels").get<int>() == 0 &&
                decode_cel(read_file(cel)).layers[0].planes[0].raster->tiles.empty() &&
                read_file(file(inactive, "BatchList1/BatchItem2")) == inactive_leaf,
            "native BatchSet runtime admits finite signed inactive settings, force-saves unchanged pixels and preserves its raw BFIL leaf");
    }
    write(file(source), wire({{"BatchSetCount", hex("00000001")}, {"BatchListKind1", hex("00000006")}}));
    write(file(source, "BatchList1/BatchItem3"), wire({{"SourceKind", hex("00000002")}}));
    const auto defaults_target = root / "defaults-copy";
    run({qpath(source), qpath(defaults_target), "batch-set-copy-native"}, false);
    check(!std::filesystem::exists(defaults_target),
          "native copy CLI rejects unresolved machine fields before output creation");
    run({qpath(source), qpath(defaults_target), "batch-set-copy-native", "--batch-open-folder", "", "--batch-output",
         "C:\\", "--batch-prefix", "A", "--batch-number", "7", "--batch-number-kind", "0"});
    const auto resolved = load_native_batch_set_preferences(defaults_target);
    const auto& output = std::get<BatchOutputItem>(resolved.lists[0].list->items[2].value);
    check(resolved.open_folder == "" && output.path == "C:\\" && output.layer_name == "A" && output.number == 7 &&
              output.number_kind == 0,
          "native copy CLI supplies explicit defaults for missing fields");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const auto root = Path(temp.path());
        projection(root / "projection");
        saving(root / "source", root / "target");
        defaults_and_limits(root / "defaults");
        operation_kinds(root / "operations");
        if (argc > 1)
            cli(root / "cli", test_cli::executable(argv[1]));
        std::cout << checks << " native BatchSet checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
