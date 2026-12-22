#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/document.hpp"
#include "vector_paint_menu_cli_fixture.hpp"
#include <algorithm>
#include <iostream>
#include <map>
#include <set>
#ifdef _WIN32
#include "windows_batch_fixtures.hpp"
#else
#include <sys/stat.h>
#endif

namespace {
using namespace retas;
using Path = std::filesystem::path;
using Fields = std::vector<std::pair<Bytes, Bytes>>;
int checks{};
std::string context;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(context.empty() ? std::string(message) : context + ": " + message);
}
Path native(const std::string& s) {
    return test_cli::path(s);
}
std::string qpath(const Path& p) {
    return test_cli::utf8(p);
}
#ifdef _WIN32
void hide(const Path& p) {
    windows_batch_fixture::hidden(p);
}
auto inode(const Path& p) {
    return windows_batch_fixture::identity(p);
}
#else
void hide(const Path& p) {
#ifdef __APPLE__
    if (::chflags(p.c_str(), UF_HIDDEN) != 0)
        throw std::runtime_error("native hidden fixture failed");
#else
    std::filesystem::rename(p, p.parent_path() / ("." + p.filename().string()));
#endif
}
std::uint64_t inode(const Path& p) {
    struct stat st{};
    if (::lstat(p.c_str(), &st))
        throw std::runtime_error("stat test input");
    return std::uint64_t(st.st_ino);
}
#endif
Bytes text(std::string_view s) {
    return Bytes(s.begin(), s.end());
}
Bytes literal_hex(std::string_view s) {
    Bytes out;
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw std::runtime_error("invalid source hex");
    };
    if (s.size() % 2)
        throw std::runtime_error("odd source hex");
    for (std::size_t i = 0; i < s.size(); i += 2)
        out.push_back(std::uint8_t(16 * digit(s[i]) + digit(s[i + 1])));
    return out;
}
Bytes word(std::uint64_t value, unsigned width = 4) {
    Bytes out;
    for (int shift = int(width * 8) - 8; shift >= 0; shift -= 8)
        out.push_back(std::uint8_t(value >> shift));
    return out;
}
void integer(Fields& fields, std::string_view name, std::int32_t value) {
    fields.push_back({text(name), word(std::uint32_t(value))});
}
void string(Fields& fields, std::string_view name, std::string_view value) {
    fields.push_back({text(name), value.empty() ? Bytes{0x20} : text(value)});
}
// Source RCRegKeyFilePath leaves consist only of BE16 key/payload lengths and
// raw bytes. Neither the production PFF writer nor BatchSet adapter is used
// to prepare expected records or input directory trees.
Bytes wire(const Fields& fields) {
    Bytes out;
    for (const auto& [key, value] : fields) {
        for (const auto n : {key.size(), value.size()})
            if (n > 32767)
                throw std::runtime_error("oversized test leaf");
        auto n = word(key.size(), 2);
        out.insert(out.end(), n.begin(), n.end());
        out.insert(out.end(), key.begin(), key.end());
        n = word(value.size(), 2);
        out.insert(out.end(), n.begin(), n.end());
        out.insert(out.end(), value.begin(), value.end());
    }
    return out;
}
Fields records(const Bytes& bytes) {
    Fields out;
    std::size_t at{};
    const auto length = [&]() {
        if (bytes.size() - at < 2)
            throw std::runtime_error("short PFF length");
        const auto n = unsigned(bytes[at]) * 256 + bytes[at + 1];
        at += 2;
        return n;
    };
    const auto take = [&](unsigned n) {
        if (n > bytes.size() - at)
            throw std::runtime_error("short PFF field");
        Bytes result(bytes.begin() + at, bytes.begin() + at + n);
        at += n;
        return result;
    };
    while (at < bytes.size()) {
        const auto k = length();
        auto key = take(k);
        const auto v = length();
        if (v > 32767)
            throw std::runtime_error("negative PFF payload");
        out.push_back({std::move(key), take(v)});
    }
    return out;
}
Bytes field(const Fields& fields, std::string_view key) {
    const auto k = text(key);
    for (const auto& f : fields)
        if (f.first == k)
            return f.second;
    throw std::runtime_error("missing expected PFF key: " + std::string(key));
}
void replace(Fields& fields, std::string_view key, Bytes value) {
    for (auto& f : fields)
        if (f.first == text(key)) {
            f.second = std::move(value);
            return;
        }
    fields.push_back({text(key), std::move(value)});
}
Fields common(bool fill = false) {
    Fields f;
    integer(f, "BatchItemSelect", 1);
    integer(f, "BatchItemFocus", 0);
    integer(f, "BatchItemShowDialog", 0);
    integer(f, "BatchItemOwnSetting", 1);
    for (int i = 1; i <= 18; ++i) {
        const bool native_fill = fill && (i == 5 || i == 6 || i == 10);
        integer(f, "BatchItemMatLayerSelect" + std::to_string(i), native_fill || (fill && i == 1) ? 1 : 0);
        integer(f, "BatchItemMatLayerCheck" + std::to_string(i), native_fill ? 1 : 0);
    }
    integer(f, "BatchItemMakeAdjust", 0);
    return f;
}
struct Row {
    std::uint64_t color;
    std::int32_t x, y, done;
};
Fields fill_fields(const std::vector<Row>& rows = std::vector<Row>(7, Row{0xffffffffffffffffULL, 0, 0, 0}),
                   bool enabled = false) {
    auto f = common(!enabled);
    if (enabled) {
        replace(f, "BatchItemMatLayerSelect1", word(1));
        replace(f, "BatchItemMatLayerCheck1", word(1));
    }
    integer(f, "AddColumns", 1);
    integer(f, "DelColumns", 1);
    integer(f, "ListSize", std::int32_t(rows.size()));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto suffix = std::to_string(i);
        f.push_back({text("Color-" + suffix), word(rows[i].color, 8)});
        integer(f, "TargeX-" + suffix, rows[i].x);
        integer(f, "TargeY-" + suffix, rows[i].y);
        integer(f, "Done-" + suffix, rows[i].done);
    }
    integer(f, "ShowPos", 0);
    return f;
}
Fields input_fields(const std::vector<Path>& files, int source = 0) {
    auto f = common();
    integer(f, "SourceKind", source);
    for (const auto key : {"FocusFile", "FocusFolder", "FocusFileTop", "FocusFolderTop", "ADFFlag"})
        integer(f, key, 0);
    integer(f, "FileCount", std::int32_t(files.size()));
    for (std::size_t i = 0; i < files.size(); ++i)
        string(f, "FilePath" + std::to_string(i + 1), files[i].string());
    integer(f, "FolderCount", 0);
    return f;
}
Fields output_fields(int source = 2, int wait = 0) {
    auto f = common();
    integer(f, "SourceKind", source);
    integer(f, "DivideFlag", 0);
    integer(f, "WaitTime", wait);
    return f;
}
Fields root_fields(int count = 1) {
    Fields f;
    integer(f, "BatchSetCount", count);
    for (int i = 1; i <= std::max(count, 0) && i <= 8; ++i)
        integer(f, "BatchListKind" + std::to_string(i), 6);
    return f;
}
Fields list_fields(const std::vector<int>& kinds, std::string_view name = "Consecutive Fill") {
    Fields f;
    integer(f, "BatchListCount", std::int32_t(kinds.size()));
    string(f, "BatchListName", name);
    integer(f, "BatchListFocus", -1);
    for (std::size_t i = 0; i < kinds.size(); ++i)
        integer(f, "BatchItemKind" + std::to_string(i + 1), kinds[i]);
    return f;
}
void leaf(const Path& p, const Fields& f) {
    std::filesystem::create_directories(p.parent_path());
    write_file_atomic(p, wire(f));
}
void recipe(const Path& root, const std::vector<Path>& files, const Fields& fill = fill_fields({}, true),
            int input_source = 0, int output_source = 2) {
    leaf(root / "pref.pff", root_fields());
    leaf(root / "BatchList1/pref.pff", list_fields({1, 23, 2}));
    leaf(root / "BatchList1/BatchItem1/pref.pff", input_fields(files, input_source));
    leaf(root / "BatchList1/BatchItem2/pref.pff", fill);
    leaf(root / "BatchList1/BatchItem3/pref.pff", output_fields(output_source));
}
struct Tree {
    std::map<Path, Bytes> files;
    std::set<Path> directories;
    bool operator==(const Tree&) const = default;
};
Tree snapshot(const Path& root) {
    Tree result;
    for (const auto& e : std::filesystem::recursive_directory_iterator(root)) {
        const auto p = e.path().lexically_relative(root);
        if (e.is_directory())
            result.directories.insert(p);
        else if (e.is_regular_file())
            result.files[p] = read_file(e.path());
        else
            throw std::runtime_error("unexpected nonregular test tree");
    }
    return result;
}
struct Run {
    int code{};
    std::string out, error;
};
Run run(const std::string& executable, const test_cli::Arguments& arguments) {
    const auto p = test_cli::invoke(executable, arguments);
    return {p.code, p.out, p.error};
}
Run success(const std::string& executable, const Path& input, const Path& output, const char* operation,
            const test_cli::Arguments& options = {}) {
    auto r = run(executable, test_cli::Arguments{qpath(input), qpath(output), operation} + options);
    if (r.code)
        throw std::runtime_error("BatchSet CLI failed: " + r.error);
    check(r.error.empty(), "successful real CLI has no stderr diagnostic");
    return r;
}
nlohmann::json json(const Run& r) {
    const auto d = nlohmann::json::parse(r.out);
    check(d.is_object(), "real CLI returns one valid JSON object");
    return d;
}
void counts(const Run& r, bool completed, int saved, int items, int pixels) {
    const auto o = json(r);
    check(o.at("operation").get<std::string>() == "batch-set-run" && o.at("completed").get<bool>() == completed &&
              o.at("saved_files").get<int>() == saved && o.at("executed_items").get<int>() == items &&
              o.at("changed_pixels").get<int>() == pixels,
          "actual JSON reports traversal, published files, selected items and changed pixels");
}
void reject(const Run& r) {
    check(r.code != 0 && !r.error.empty(), "unsupported or invalid real CLI route fails with a diagnostic");
}
DocumentData drawing(int depth, bool dga = false) {
    auto d = make_document(3, 3, depth);
    d.dga = dga;
    d.layers.reserve(3);
    auto& owner = d.layers[0];
    owner.common.flags = {8, 1, 0, 0, 0};
    auto sibling = owner.planes[0];
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
            sibling.raster->set_pixel(x, y, Pixel::rgba8(0, 255, 0));
    owner.planes.insert(owner.planes.begin(), sibling);
    owner.planes[1].common.flags = {9, 0, 0, 0, 0};
    owner.current_plane = 0;
    d.layers.push_back(owner);
    d.layers.push_back(owner);
    d.layers[2].common.flags[1] = 0;
    d.current_layer = 1;
    d.preview = {0xda, 0x0a};
    d.trailing = {0xaa, 0x55};
    return d;
}
void expect_blue(const Path& file, const DocumentData& original) {
    const auto d = decode_cel(read_file(file));
    check(
        d.dga == original.dga && d.current_layer == 1 && d.layers.size() == 3 && !d.preview.empty() &&
            d.trailing == original.trailing,
        "published native CEL/DGA preserves envelope, active indices and raw source tails while generating its saved preview");
    for (int li = 0; li < 3; ++li) {
        check(d.layers[li].common.flags == original.layers[li].common.flags && d.layers[li].current_plane == 0 &&
                  d.layers[li].planes[1].common.flags == original.layers[li].planes[1].common.flags,
              "batch preserves owner and last target flags even when plane is hidden or busy");
        check(d.layers[li].planes[0].raster->same_pixels(*original.layers[li].planes[0].raster),
              "batch preserves visible sibling pixels");
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                check(d.layers[li].planes[1].raster->pixel(x, y) == (li < 2 ? Pixel::rgba8(0, 0, 255) : Pixel{}),
                      "ordered red then blue rows overwrite every eligible target and skip hidden owners");
    }
}
Fields folder_fields(const std::vector<Path>& folders) {
    auto f = input_fields({}, 1);
    replace(f, "FolderCount", word(folders.size()));
    for (std::size_t i = 0; i < folders.size(); ++i)
        string(f, "FolderPath" + std::to_string(i + 1), folders[i].string());
    return f;
}
Fields mirror_fields(const Path& output, const std::optional<std::string>& extension = {}) {
    auto f = common();
    integer(f, "SourceKind", 1);
    integer(f, "DivideFlag", 0);
    string(f, "Path", output.string());
    if (extension)
        string(f, "Extension", *extension);
    integer(f, "WaitTime", 0);
    return f;
}
void folder_recipe(
    const Path& root, const std::vector<Path>& folders, const Path& output,
    const std::optional<std::string>& extension = {},
    const Fields& fill = fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true)) {
    leaf(root / "pref.pff", root_fields());
    leaf(root / "BatchList1/pref.pff", list_fields({1, 23, 2}));
    leaf(root / "BatchList1/BatchItem1/pref.pff", folder_fields(folders));
    leaf(root / "BatchList1/BatchItem2/pref.pff", fill);
    leaf(root / "BatchList1/BatchItem3/pref.pff", mirror_fields(output, extension));
}
void expect_mirror(const Path& file, DocumentData original, bool dga) {
    original.dga = dga;
    expect_blue(file, original);
    const auto bytes = read_file(file);
    check(bytes.size() > 6 &&
              Bytes(bytes.begin(), bytes.begin() + 6) == literal_hex(dga ? "434447410100" : "4343454c0100"),
          "requested extension selects native CCEL/CDGA magic without flattening plane depth");
    check(decode_cel(bytes).layers[0].planes[1].raster->depth == original.layers[0].planes[1].raster->depth,
          "mirror conversion preserves source raster depth");
}
void folder_contracts(const std::string& executable, const Path& base, const DocumentData& doc32,
                      const DocumentData& doc64) {
    const auto p = [&](std::string_view name) { return base / Path(name); };
    const auto put = [&](const Path& path, const Bytes& bytes) {
        std::filesystem::create_directories(path.parent_path());
        write_file_atomic(path, bytes);
    };
    const auto bytes32 = encode_cel(doc32), bytes64 = encode_cel(doc64);
    const auto root = p("folder-input"), empty_root = p("zero-eligible-root");
    const std::vector<std::pair<Path, bool>> inputs{
        {"B10.cel", false}, {"sub/B2.CEL", true}, {"A2.dga", true}, {"_dir/X1.cel", false}, {"-dir/Y2.DGA", false}};
    for (const auto& [relative, is64] : inputs)
        put(root / relative, is64 ? bytes64 : bytes32);
    for (const auto& relative : {"sub/empty", "empty", "notes-only", ".hidden-dir"})
        std::filesystem::create_directories(root / relative);
    for (const auto& relative :
         {"_skip.cel", "-skip.dga", ".hidden.cel", "notes-only/readme.txt", ".hidden-dir/broken.cel", "UFHidden.cel"})
        put(root / relative, Bytes{0xff, 0x00, 0x13});
    hide(root / "UFHidden.cel");
    std::filesystem::create_directories(empty_root / "unused/empty");
    put(empty_root / "unused/notes.txt", Bytes{1, 2});
    check(Bytes(bytes32.begin(), bytes32.begin() + 6) == literal_hex("4343454c0100") &&
              Bytes(bytes64.begin(), bytes64.begin() + 6) == literal_hex("434447410100"),
          "mixed folder source fixtures carry actual CCEL/CDGA magic rather than only renamed extensions");
    const auto source = snapshot(root), zero_source = snapshot(empty_root);
    for (bool dga : {false, true}) {
        context = dga ? "folder mirror case-preserved DgA" : "folder mirror default cel";
        const auto output = p(dga ? "mirror-dga" : "mirror-cel"), set = p(dga ? "folder-dga-set" : "folder-cel-set");
        std::filesystem::create_directories(output);
        test_cli::Arguments options{"--batch-folder",
                                    qpath(root),
                                    "--batch-folder",
                                    qpath(empty_root),
                                    "--batch-output",
                                    qpath(output),
                                    "--fill-family",
                                    "1",
                                    "--fill-row",
                                    "ffff00000000ffff",
                                    "0",
                                    "0",
                                    "1",
                                    "--fill-row",
                                    "ffffffff00000000",
                                    "2",
                                    "2",
                                    "1"};
        if (dga)
            options << "--batch-extension" << "DgA";
        const auto created = success(executable, "-", set, "batch-set-prefs", options);
        const auto j = json(created);
        check(j.at("input_folders").get<int>() == 2 && j.at("input_files").get<int>() == 0,
              "creation JSON reports folder roots separately from explicit files");
        check(read_file(set / "BatchList1/BatchItem1/pref.pff") == wire(folder_fields({root, empty_root})),
              "new folder leaf uses Source1, empty FileCount and ordered native FolderPath records");
        check(read_file(set / "BatchList1/BatchItem3/pref.pff") ==
                  wire(mirror_fields(output, dga ? std::optional<std::string>("DgA") : std::nullopt)),
              "new mirror leaf uses Source1 and preserves extension presence and case");
        auto raw = records(read_file(set / "BatchList1/BatchItem2/pref.pff"));
        raw.push_back({Bytes{'o', 0, 'p'}, {0xff, 0, 13}});
        integer(raw, "Done-99", -4);
        leaf(set / "BatchList1/BatchItem2/pref.pff", raw);
        const auto before = snapshot(set);
        const auto r = success(executable, set, "-", "batch-set-run", {"--include-fill", "0"});
        counts(r, true, int(inputs.size()), int(inputs.size()), int(inputs.size()) * 36);
        std::set<Path> expected_files;
        for (const auto& [relative, is64] : inputs) {
            auto destination = relative;
            destination.replace_extension(dga ? ".DgA" : ".cel");
            expected_files.insert(destination);
            expect_mirror(output / destination, is64 ? doc64 : doc32, dga);
        }
        const auto saved = snapshot(output);
        std::set<Path> actual_files;
        for (const auto& [path, bytes] : saved.files) {
            (void)bytes;
            actual_files.insert(path);
        }
        check(actual_files == expected_files,
              "mirror keeps relative parent and basename, without an input-root wrapper or skipped files");
        check(saved.directories == std::set<Path>({"sub", "sub/empty", "empty", "notes-only", "_dir", "-dir"}),
              "first ready file creates all nonhidden recorded descendants, while zero-file root creates none");
        check(snapshot(root) == source && snapshot(empty_root) == zero_source && snapshot(set) == before,
              "mirror execution preserves input bytes and raw unknown recipe fields");
    }
    context = "literal native folder subset";
    const auto minimal = p("folder-literal-set");
    leaf(minimal / "pref.pff", root_fields());
    leaf(minimal / "BatchList1/pref.pff", list_fields({1, 23, 2}));
    put(minimal / "BatchList1/BatchItem1/pref.pff",
        literal_hex(
            "000a536f757263654b696e64000400000001000946696c65436f756e74000400000000000b466f6c646572436f756e74000400000001000b466f6c646572506174683100032f696e"));
    leaf(minimal / "BatchList1/BatchItem2/pref.pff", fill_fields());
    put(minimal / "BatchList1/BatchItem3/pref.pff",
        literal_hex(
            "000a536f757263654b696e6400040000000100045061746800042f6f75740009457874656e73696f6e000363656c000a446976696465466c6167000400000000000d437574466f6c6465724e616d6500012000085761697454696d65000400000000"));
    check(read_file(minimal / "BatchList1/BatchItem1/pref.pff").size() == 72 &&
              read_file(minimal / "BatchList1/BatchItem3/pref.pff").size() == 98,
          "independent source-only folder/output leaf literals retain72/98-byte framing");
    const auto copy = p("folder-literal-copy");
    success(executable, minimal, copy, "batch-set-copy");
    check(
        snapshot(copy) == snapshot(minimal),
        "raw directory copy accepts native minimal Source1/Output1 leaves without inserting common or machine fields");
    // Stored root order is deterministic. Within a root, observe the platform's
    // iterator once, then apply source DFS independently; no Windows sort oracle.
    context = "discovered DFS and later decode atomicity";
    const auto ordered = p("discovered-input");
    put(ordered / "B10.cel", bytes32);
    put(ordered / "sub/B2.cel", bytes32);
    put(ordered / "A2.cel", bytes64);
    std::filesystem::create_directories(ordered / "empty");
    std::vector<Path> discovered;
    const auto discover = [&](auto&& self, const Path& directory) -> void {
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (entry.is_directory())
                self(self, entry.path());
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (!entry.is_directory())
                discovered.push_back(entry.path());
    };
    discover(discover, ordered);
    check(discovered.size() == 3, "bounded independent DFS fixture discovers three native inputs");
    put(discovered[1], Bytes{0, 1, 2, 3});
    const auto original_ordered = snapshot(ordered);
    const auto out_ordered = p("discovered-output"), set_ordered = p("discovered-set");
    std::filesystem::create_directories(out_ordered);
    folder_recipe(set_ordered, {ordered}, out_ordered);
    auto r = run(executable, {qpath(set_ordered), "-", "batch-set-run", "--include-fill", "0"});
    reject(r);
    counts(r, false, 1, 1, 36);
    auto first = discovered[0].lexically_relative(ordered);
    first.replace_extension(".cel");
    expect_mirror(out_ordered / first, decode_cel(read_file(discovered[0])), false);
    check(snapshot(out_ordered).files.size() == 1 && snapshot(ordered) == original_ordered,
          "discovered DFS publishes only the earlier completed file and keeps malformed/later input bytes");
    context = "stored root order and bad first file";
    const auto good_root = p("first-root"), bad_root = p("second-root"), out_late = p("late-mirror"),
               set_late = p("late-mirror-set");
    put(good_root / "Good.cel", bytes32);
    put(bad_root / "Bad.dga", Bytes{1, 2, 3});
    std::filesystem::create_directories(bad_root / "never-created");
    std::filesystem::create_directories(out_late);
    folder_recipe(set_late, {good_root, bad_root}, out_late);
    r = run(executable, {qpath(set_late), "-", "batch-set-run", "--include-fill", "0"});
    reject(r);
    counts(r, false, 1, 1, 36);
    expect_mirror(out_late / "Good.cel", doc32, false);
    check(!std::filesystem::exists(out_late / "Bad.cel") && !std::filesystem::exists(out_late / "never-created") &&
              read_file(bad_root / "Bad.dga") == Bytes({1, 2, 3}),
          "failed current candidate creates neither its output nor its root directories and retains previous output");
    context = "empty folder traversal";
    const auto out_empty = p("zero-output"), set_empty = p("zero-set");
    std::filesystem::create_directories(out_empty);
    folder_recipe(set_empty, {empty_root}, out_empty);
    counts(success(executable, set_empty, "-", "batch-set-run"), true, 0, 0, 0);
    check(snapshot(out_empty) == Tree{}, "zero eligible files produce no descendant directories or published files");
    const auto guarded = [&](std::string_view name, const std::vector<Path>& roots, const Path& output,
                             const std::optional<std::string>& extension = {}) {
        context = std::string(name);
        const auto set = p(std::string(name) + "-set");
        folder_recipe(set, roots, output, extension);
        const auto before = snapshot(output);
        const auto result = run(executable, {qpath(set), "-", "batch-set-run"});
        reject(result);
        const bool prior = name == "cross-root-duplicate" || name == "case-alias-duplicate";
        counts(result, false, prior ? 1 : 0, prior ? 1 : 0, prior ? 36 : 0);
        if (prior)
            expect_mirror(output / "Twin.cel", doc32, false);
        else
            check(snapshot(output) == before,
                  "root destination manifest rejects before creating any directory or publishing any file");
    };
    for (const auto& name : {"cross-root-duplicate", "same-stem-duplicate", "case-alias-duplicate"}) {
        const auto left = p(std::string(name) + "-a"), right = p(std::string(name) + "-b"),
                   output = p(std::string(name) + "-out");
        std::filesystem::create_directories(output);
        put(left / "Twin.cel", bytes32);
        if (std::string(name) == "same-stem-duplicate") {
            put(left / "Twin.DGA", bytes64);
            guarded(name, {left}, output);
        } else {
            put(right / (std::string(name) == "case-alias-duplicate" ? "twin.dga" : "Twin.dga"), bytes64);
            guarded(name, {left, right}, output);
        }
        check(read_file(left / "Twin.cel") == bytes32, "duplicate output preflight preserves original input bytes");
    }
    for (const auto& name : {"existing-target", "existing-case-alias", "existing-directory-alias"}) {
        const auto input = p(std::string(name) + "-input"), output = p(std::string(name) + "-out");
        std::filesystem::create_directories(output);
        if (std::string(name) == "existing-directory-alias") {
            put(input / "sub/Frame.cel", bytes32);
            std::filesystem::create_directories(output / "SUB");
        } else {
            put(input / "Frame.cel", bytes32);
            put(output / (std::string(name) == "existing-case-alias" ? "frame.cel" : "Frame.cel"), Bytes{0xaa, 0xbb});
        }
        guarded(name, {input}, output);
    }
    context = "overlapping roots";
    const auto overlap = p("overlap-input");
    put(overlap / "Frame.cel", bytes32);
    std::filesystem::create_directories(overlap / "output");
    guarded("inside-output", {overlap}, overlap / "output");
    guarded("equal-output", {overlap}, overlap);
    for (const auto& extension : {".cel", "not-a-codec", "", "dga/escape"}) {
        const auto output = p("bad-ext-" + std::to_string(checks));
        std::filesystem::create_directories(output);
        guarded("invalid-extension-" + std::to_string(checks), {good_root}, output, std::string(extension));
    }
    context = "mirror ignores naming fields";
    for (bool divide : {false, true}) {
        const auto output = p(divide ? "divide-out" : "cut-out"), set = p(divide ? "divide-set" : "cut-set");
        std::filesystem::create_directories(output);
        folder_recipe(set, {good_root}, output);
        auto fields = mirror_fields(output);
        if (divide)
            replace(fields, "DivideFlag", word(1));
        else
            string(fields, "CutFolderName", "Cut");
        leaf(set / "BatchList1/BatchItem3/pref.pff", fields);
        r = success(executable, set, "-", "batch-set-run");
        counts(r, true, 1, 1, 36);
        expect_mirror(output / "Good.cel", doc32, false);
        check(snapshot(output).files.size() == 1,
              "mirror ignores Divide and noncatalog CutFolderName and publishes the original basename");
    }
    context = "folder member and root symlinks";
    const auto linked_root = p("folder-root-link"), link_out = p("folder-link-output");
    std::filesystem::create_directory_symlink(good_root, linked_root);
    std::filesystem::create_directories(link_out);
    guarded("symlink-root", {linked_root}, link_out);
    const auto member_root = p("folder-member-link");
    put(member_root / "Good.cel", bytes32);
    std::filesystem::create_symlink(good_root / "Good.cel", member_root / ".hidden-link.cel");
    guarded("symlink-member", {member_root}, link_out);
    check(read_file(good_root / "Good.cel") == bytes32, "symlink preflight cannot escape into original input bytes");
    const auto planned_input = p("planned-link-input"), planned_output = p("planned-link-output");
    put(planned_input / "sub/Frame.cel", bytes32);
    std::filesystem::create_directories(planned_output);
    std::filesystem::create_directory_symlink(good_root, planned_output / "sub");
    const auto planned_set = p("planned-link-set");
    folder_recipe(planned_set, {planned_input}, planned_output);
    r = run(executable, {qpath(planned_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(std::filesystem::is_symlink(std::filesystem::symlink_status(planned_output / "sub")) &&
              read_file(good_root / "Good.cel") == bytes32 &&
              std::distance(std::filesystem::directory_iterator(planned_output),
                            std::filesystem::directory_iterator{}) == 1,
          "planned output member symlink cannot create files in its referent or change destination topology");
    guarded("missing-folder-input", {p("missing-folder-input-root")}, link_out);
    const auto linked_output = p("folder-output-link"), link_set = p("folder-output-link-set");
    std::filesystem::create_directory_symlink(link_out, linked_output);
    folder_recipe(link_set, {good_root}, linked_output);
    r = run(executable, {qpath(link_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(snapshot(link_out) == Tree{}, "symlink output root rejects without modifying its referent");
    context = "unknown selected folder item";
    const auto unknown_out = p("folder-unknown-out"), unknown_set = p("folder-unknown-set");
    std::filesystem::create_directories(unknown_out);
    folder_recipe(unknown_set, {good_root}, unknown_out);
    leaf(unknown_set / "BatchList1/pref.pff", list_fields({1, 999, 2}));
    Fields unknown;
    integer(unknown, "BatchItemSelect", 1);
    leaf(unknown_set / "BatchList1/BatchItem2/pref.pff", unknown);
    r = run(executable, {qpath(unknown_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(snapshot(unknown_out) == Tree{}, "unknown selected item fails before folder discovery/output writes");
    context = "inactive folder rows still save";
    const auto inactive_out = p("folder-inactive-out"), inactive_set = p("folder-inactive-set");
    std::filesystem::create_directories(inactive_out);
    folder_recipe(inactive_set, {good_root}, inactive_out, {}, fill_fields({{0xffff00000000ffffULL, 0, 0, 0}}, true));
    counts(success(executable, inactive_set, "-", "batch-set-run"), true, 1, 1, 0);
    const auto inactive = decode_cel(read_file(inactive_out / "Good.cel"));
    check(inactive.layers[0].planes[1].raster->tiles.empty() && read_file(good_root / "Good.cel") == bytes32,
          "Source1 BFIL completion saves even when no Done row changes a pixel");
    context = "missing mirror destination";
    const auto missing = p("missing-mirror-output"), missing_set = p("missing-mirror-set");
    folder_recipe(missing_set, {good_root}, missing);
    r = run(executable, {qpath(missing_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(!std::filesystem::exists(missing) && read_file(good_root / "Good.cel") == bytes32,
          "execution requires an existing output directory and never creates its missing root");
    context = "folder CLI argument grammar";
    const std::vector<test_cli::Arguments> bad_create{
        {"--batch-folder"},
        {"--batch-folder", qpath(good_root), "--batch-extension", "cel"},
        {"--batch-folder", qpath(good_root), "--batch-output"},
        {"--batch-folder", qpath(good_root), "--batch-output", ""},
        {"--batch-folder", qpath(good_root), "--batch-output", " "},
        {"--batch-folder", qpath(good_root), "--batch-input", qpath(good_root / "Good.cel"), "--batch-output",
         qpath(link_out)},
        {"--batch-input", qpath(good_root / "Good.cel"), "--batch-output", ""},
        {"--batch-input", qpath(good_root / "Good.cel"), "--batch-output", " "},
        {"--batch-input", qpath(good_root / "Good.cel"), "--batch-extension", "cel"},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-extension", ".cel"},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-extension", "unknown"},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-extension", ""},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-extension", "dga/sub"},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-output", qpath(link_out)},
        {"--batch-folder", qpath(good_root), "--batch-output", qpath(link_out), "--batch-extension", "cel",
         "--batch-extension", "DGA"}};
    for (std::size_t i = 0; i < bad_create.size(); ++i) {
        const auto set = p("folder-invalid-create-" + std::to_string(i));
        r = run(executable, test_cli::Arguments{"-", qpath(set), "batch-set-prefs"} + bad_create[i]);
        reject(r);
        check(!std::filesystem::exists(set) && snapshot(link_out) == Tree{} &&
                  read_file(good_root / "Good.cel") == bytes32,
              "invalid folder creation flags cannot publish a recipe or change source/output bytes");
    }
    for (const auto& options : std::vector<test_cli::Arguments>{
             {"--batch-folder", qpath(good_root)}, {"--batch-output", qpath(link_out)}, {"--batch-extension", "cel"}}) {
        r = run(executable, test_cli::Arguments{qpath(inactive_set), "-", "batch-set-run"} + options);
        reject(r);
        check(snapshot(link_out) == Tree{} && read_file(good_root / "Good.cel") == bytes32,
              "creation-only folder options cannot alter execution routing");
    }
    context.clear();
}

Fields numbered_fields(const Path& output, std::string_view prefix, std::int32_t number, std::int32_t kind,
                       const std::optional<std::string>& extension = {}) {
    auto f = common();
    integer(f, "SourceKind", 0);
    string(f, "LayerName", prefix);
    integer(f, "DivideFlag", 0);
    string(f, "Path", output.string());
    integer(f, "NumberKind", kind);
    integer(f, "Number", number);
    if (extension)
        string(f, "Extension", *extension);
    integer(f, "WaitTime", 0);
    return f;
}
void numbered_recipe(const Path& root, const std::vector<Path>& files, const Path& output, std::string_view prefix,
                     std::int32_t number, std::int32_t kind, const std::optional<std::string>& extension = {},
                     const std::optional<Fields>& fill = fill_fields()) {
    leaf(root / "pref.pff", root_fields());
    leaf(root / "BatchList1/pref.pff", list_fields(fill ? std::vector<int>{1, 23, 2} : std::vector<int>{1, 2}));
    leaf(root / "BatchList1/BatchItem1/pref.pff", input_fields(files));
    if (fill)
        leaf(root / "BatchList1/BatchItem2/pref.pff", *fill);
    leaf(root / (fill ? "BatchList1/BatchItem3/pref.pff" : "BatchList1/BatchItem2/pref.pff"),
         numbered_fields(output, prefix, number, kind, extension));
}
void expect_unpainted(const Path& path, const DocumentData& original, bool dga) {
    const auto bytes = read_file(path);
    const auto actual = decode_cel(bytes);
    check(bytes.size() > 6 &&
              Bytes(bytes.begin(), bytes.begin() + 6) == literal_hex(dga ? "434447410100" : "4343454c0100") &&
              actual.dga == dga,
          "numbered output extension determines native magic independently of source format");
    check(actual.layers.size() == original.layers.size() && actual.current_layer == original.current_layer &&
              !actual.preview.empty() && actual.trailing == original.trailing,
          "numbered no-op save preserves native envelope, active owner and tail");
    for (std::size_t li = 0; li < original.layers.size(); ++li) {
        const auto& a = actual.layers[li];
        const auto& o = original.layers[li];
        check(a.common.flags == o.common.flags && a.current_plane == o.current_plane &&
                  a.planes.size() == o.planes.size(),
              "numbered no-op save preserves owner flags, active plane and siblings");
        for (std::size_t pi = 0; pi < o.planes.size(); ++pi)
            check(a.planes[pi].common.flags == o.planes[pi].common.flags &&
                      a.planes[pi].raster->depth == o.planes[pi].raster->depth &&
                      a.planes[pi].raster->same_pixels(*o.planes[pi].raster),
                  "numbered no-op save preserves every source plane pixel and original depth");
    }
}
void numbered_contracts(const std::string& executable, const Path& base, const DocumentData& doc32,
                        const DocumentData& doc64) {
    const auto p = [&](std::string_view name) { return base / Path(name); };
    const auto put = [&](const Path& path, const Bytes& bytes) {
        std::filesystem::create_directories(path.parent_path());
        write_file_atomic(path, bytes);
    };
    const auto a = p("numbered-input/A.cel"), b = p("numbered-input/B.DGA");
    const auto bytes_a = encode_cel(doc32), bytes_b = encode_cel(doc64);
    put(a, bytes_a);
    put(b, bytes_b);
    struct Case {
        const char* name;
        const char* prefix;
        std::int32_t number, kind;
        std::array<const char*, 3> stems;
    };
    // Literal filenames follow native sprintf %04d/%05d and OLD-value range
    // checking. No product formatter or test reimplementation computes them.
    const std::array<Case, 13> cases{
        {{"increment", "A", 7, 0, {"A0007", "A0008", "A0009"}},
         {"negative-increment", "A", -7, 0, {"A-0007", "A-0006", "A-0005"}},
         {"decrement", "A", 7, 1, {"A0007", "A0006", "A0005"}},
         {"nonzero-negative-kind", "A", 0, -17, {"A0000", "A-0001", "A-0002"}},
         {"upper-bound", "A", 9999, 0, {"A9999", "A10000", "A0000"}},
         {"lower-bound", "A", -9999, 2147483647, {"A-9999", "A-10000", "A0000"}},
         {"outside-positive", "A", 10000, 0, {"A10000", "A0000", "A0001"}},
         {"outside-negative", "A", -10000, 1, {"A-10000", "A0000", "A-0001"}},
         {"intmax", "A", 2147483647, 0, {"A2147483647", "A0000", "A0001"}},
         {"intmin", "A", (-2147483647 - 1), 0, {"A-2147483648", "A0000", "A0001"}},
         {"intmin-kind", "A", (-2147483647 - 1), (-2147483647 - 1), {"A-2147483648", "A0000", "A-0001"}},
         {"dot-prefix", ".", 7, 0, {".0007", ".0008", ".0009"}},
         {"parent-dot-prefix", "..", 7, 0, {"..0007", "..0008", "..0009"}}}};
    for (std::size_t index = 0; index < cases.size(); ++index) {
        const auto& c = cases[index];
        context = std::string("numbered ") + c.name;
        const auto output = p(std::string("numbered-") + c.name + "-out"),
                   set = p(std::string("numbered-") + c.name + "-set");
        std::filesystem::create_directories(output);
        const bool dga = index == 0;
        const bool paint = index < 2;
        const auto extension = dga ? std::optional<std::string>("DgA") : std::nullopt;
        test_cli::Arguments options{"--batch-input",       qpath(a),
                                    "--batch-input",       qpath(b),
                                    "--batch-input",       qpath(a),
                                    "--batch-output",      qpath(output),
                                    "--batch-prefix",      c.prefix,
                                    "--batch-number",      test_cli::number(c.number),
                                    "--batch-number-kind", test_cli::number(c.kind)};
        if (dga)
            options << "--batch-extension" << "DgA";
        if (paint)
            options << "--fill-family" << "1" << "--fill-row" << "ffff00000000ffff" << "0" << "0" << "1" << "--fill-row"
                    << "ffffffff00000000" << "2" << "2" << "1";
        const auto created = success(executable, "-", set, "batch-set-prefs", options);
        const auto j = json(created);
        check(j.at("input_files").get<int>() == 3 && j.at("input_folders").get<int>() == 0 &&
                  j.at("items").get<int>() == 3,
              "numbered creator retains duplicate explicit inputs and their stored order");
        check(read_file(set / "BatchList1/BatchItem1/pref.pff") == wire(input_fields({a, b, a})),
              "numbered Source0 input leaf retains literal duplicate FilePath records");
        check(
            read_file(set / "BatchList1/BatchItem3/pref.pff") ==
                wire(numbered_fields(output, c.prefix, c.number, c.kind, extension)),
            "numbered Output0 leaf stores LayerName/Path/NumberKind/Number in native order and retains absent extension");
        auto fields = records(read_file(set / "BatchList1/BatchItem3/pref.pff"));
        fields.push_back({Bytes{'n', 0, 'u'}, {13, 0, 255}});
        leaf(set / "BatchList1/BatchItem3/pref.pff", fields);
        const auto before = snapshot(set);
        const auto result = success(executable, set, "-", "batch-set-run", {"--include-fill", "0"});
        counts(result, true, 3, 3, paint ? 108 : 0);
        std::set<Path> names;
        for (std::size_t i = 0; i < c.stems.size(); ++i) {
            const auto name = Path(std::string(c.stems[i]) + (dga ? ".DgA" : ".cel"));
            names.insert(name);
            if (paint)
                expect_mirror(output / name, i == 1 ? doc64 : doc32, dga);
            else
                expect_unpainted(output / name, i == 1 ? doc64 : doc32, dga);
        }
        const auto tree = snapshot(output);
        std::set<Path> actual;
        for (const auto& [name, bytes] : tree.files) {
            (void)bytes;
            actual.insert(name);
        }
        check(actual == names && tree.directories.empty(),
              "all literal numbered names are flat outputs and repeated input receives a distinct destination");
        check(
            read_file(a) == bytes_a && read_file(b) == bytes_b && snapshot(set) == before,
            "numbered runtime advances privately without changing immutable input bytes, Number record or unknown records");
    }
    context = "literal punctuation prefix";
    const auto punctuation_out = p("numbered-punctuation-out"), punctuation_set = p("numbered-punctuation-set");
    std::filesystem::create_directories(punctuation_out);
    success(executable, "-", punctuation_set, "batch-set-prefs",
            {"--batch-input", qpath(a), "--batch-output", qpath(punctuation_out), "--batch-prefix", "Q; $(literal)",
             "--batch-number", "7", "--batch-number-kind", "0"});
    counts(success(executable, punctuation_set, "-", "batch-set-run"), true, 1, 1, 0);
    expect_unpainted(punctuation_out / "Q; $(literal)0007.cel", doc32, false);
    check(read_file(punctuation_set / "BatchList1/BatchItem3/pref.pff") ==
              wire(numbered_fields(punctuation_out, "Q; $(literal)", 7, 0)),
          "printable ASCII punctuation and spaces remain literal argv and PFF bytes");
    for (const auto& prefix : {"", "  ", " A "}) {
        context = "representable space prefix";
        const auto output = p("numbered-spaces-out-" + std::to_string(checks)),
                   set = p("numbered-spaces-set-" + std::to_string(checks));
        std::filesystem::create_directories(output);
        success(executable, "-", set, "batch-set-prefs",
                {"--batch-input", qpath(a), "--batch-output", qpath(output), "--batch-prefix", prefix, "--batch-number",
                 "7", "--batch-number-kind", "0"});
        check(read_file(set / "BatchList1/BatchItem3/pref.pff") == wire(numbered_fields(output, prefix, 7, 0)),
              "multiple or embedded spaces retain exact native payload without using the single-space empty sentinel");
        counts(success(executable, set, "-", "batch-set-run"), true, 1, 1, 0);
        expect_unpainted(output / (std::string(prefix) + "0007.cel"), doc32, false);
        check(read_file(a) == bytes_a && read_file(b) == bytes_b,
              "representable whitespace prefix produces a literal filename without changing inputs");
    }
    context = "numbered force-save without any middle item";
    const auto no_item_out = p("numbered-no-item-out"), no_item_set = p("numbered-no-item-set");
    std::filesystem::create_directories(no_item_out);
    numbered_recipe(no_item_set, {b, a, b}, no_item_out, "N", 7, 0, {}, std::nullopt);
    const auto no_item_before = snapshot(no_item_set);
    counts(success(executable, no_item_set, "-", "batch-set-run"), true, 3, 0, 0);
    expect_unpainted(no_item_out / "N0007.cel", doc64, false);
    expect_unpainted(no_item_out / "N0008.cel", doc32, false);
    expect_unpainted(no_item_out / "N0009.cel", doc64, false);
    check(snapshot(no_item_set) == no_item_before && read_file(a) == bytes_a && read_file(b) == bytes_b,
          "native Source0 force1 publishes every numbered candidate even with no BFIL dispatch");
    const auto guarded = [&](std::string_view name, const std::vector<Path>& inputs, const Path& output,
                             const Fields& fields) {
        context = std::string("numbered guarded ") + std::string(name);
        const auto set = p(std::string("numbered-guard-") + std::string(name));
        numbered_recipe(set, inputs, output, "N", 7, 0);
        leaf(set / "BatchList1/BatchItem3/pref.pff", fields);
        const auto old = snapshot(output), old_set = snapshot(set);
        std::map<Path, Bytes> old_input;
        for (const auto& input : inputs)
            old_input[input] = read_file(input);
        const auto result = run(executable, {qpath(set), "-", "batch-set-run"});
        reject(result);
        counts(result, false, 0, 0, 0);
        check(snapshot(output) == old && snapshot(set) == old_set,
              "numbered manifest rejects before any output or recipe mutation");
        for (const auto& [input, bytes] : old_input)
            check(read_file(input) == bytes, "numbered upfront rejection preserves every explicit input byte");
    };
    for (const auto& name : {"later-existing-target", "later-case-alias"}) {
        const auto output = p(std::string("numbered-") + name);
        std::filesystem::create_directories(output);
        put(output / (std::string(name) == "later-existing-target" ? "N0008.cel" : "n0008.CEL"), Bytes{1, 2, 3});
        guarded(name, {a, b, a}, output, numbered_fields(output, "N", 7, 0));
    }
    for (const auto& marker : {"film.mng", ".hidden.MNG", ".mng", "catalog.mng"}) {
        const auto output = p("numbered-mng-" + std::to_string(checks));
        std::filesystem::create_directories(output);
        if (std::string(marker) == "catalog.mng")
            std::filesystem::create_directories(output / marker);
        else
            put(output / marker, Bytes{1, 2, 3});
        if (std::string(marker) == "film.mng")
            guarded(marker, {a, b}, output, numbered_fields(output, "N", 7, 0));
        else {
            const auto set = p("permitted-mng-name-" + std::to_string(checks));
            numbered_recipe(set, {a, b}, output, "N", 7, 0);
            counts(success(executable, set, "-", "batch-set-run"), true, 2, 2, 0);
            check(std::filesystem::exists(output / "N0007.cel") && std::filesystem::exists(output / marker),
                  "hidden MNG files and MNG-named directories do not activate catalog routing");
        }
    }
    context = "nested mng is outside direct catalog scope";
    const auto nested_out = p("numbered-nested-mng-out"), nested_set = p("numbered-nested-mng-set");
    put(nested_out / "unrelated/film.mng", Bytes{1, 2, 3});
    numbered_recipe(nested_set, {a}, nested_out, "N", 7, 0);
    counts(success(executable, nested_set, "-", "batch-set-run"), true, 1, 1, 0);
    expect_unpainted(nested_out / "N0007.cel", doc32, false);
    check(read_file(nested_out / "unrelated/film.mng") == Bytes({1, 2, 3}),
          "unrelated nested catalog marker remains outside conservative direct-root guard");
    for (const auto& missing : {"LayerName", "Path", "NumberKind", "Number"}) {
        const auto output = p(std::string("numbered-missing-") + missing);
        std::filesystem::create_directories(output);
        auto fields = numbered_fields(output, "N", 7, 0);
        fields.erase(
            std::remove_if(fields.begin(), fields.end(), [&](const auto& item) { return item.first == text(missing); }),
            fields.end());
        guarded(std::string("missing-") + missing, {a, b}, output, fields);
    }
    for (const auto& prefix : std::vector<std::string>{"a/b", "a\\b", "a\r", "a\n", std::string(1, char(0x7f)),
                                                       std::string("a\0b", 3), "非ASCII"}) {
        const auto output = p("numbered-bad-prefix-" + std::to_string(checks));
        std::filesystem::create_directories(output);
        guarded("bad-prefix-" + std::to_string(checks), {a, b}, output, numbered_fields(output, prefix, 7, 0));
    }
    for (const auto& extension : {".cel", "unknown", "", "dga/sub"}) {
        const auto output = p("numbered-bad-extension-" + std::to_string(checks));
        std::filesystem::create_directories(output);
        guarded("bad-extension-" + std::to_string(checks), {a, b}, output,
                numbered_fields(output, "N", 7, 0, std::string(extension)));
    }
    for (bool divide : {false, true}) {
        const auto output = p(divide ? "numbered-divide-out" : "numbered-cut-out");
        std::filesystem::create_directories(output);
        auto fields = numbered_fields(output, "N", 7, 0);
        if (divide)
            replace(fields, "DivideFlag", word(1));
        else
            string(fields, "CutFolderName", "Cut");
        const auto set = p(divide ? "divide-set" : "cut-set");
        numbered_recipe(set, {a, b}, output, "N", 7, 0);
        leaf(set / "BatchList1/BatchItem3/pref.pff", fields);
        counts(success(executable, set, "-", "batch-set-run"), true, 2, 2, 0);
        check(std::filesystem::exists(output / (divide ? "N0007_01.cel" : "N0007.cel")) &&
                  std::filesystem::exists(output / (divide ? "N0007_02.cel" : "N0008.cel")),
              "Divide suffixes and noncatalog CutFolderName follow independent runtime rules");
    }
    context = "numbered component size boundary";
    const auto long_out = p("numbered-long-out"), long_set = p("numbered-long-set");
    std::filesystem::create_directories(long_out);
    const std::string prefix247(247, 'P');
    numbered_recipe(long_set, {a}, long_out, prefix247, 7, 0);
    counts(success(executable, long_set, "-", "batch-set-run"), true, 1, 1, 0);
    expect_unpainted(long_out / (prefix247 + "0007.cel"), doc32, false);
    const auto too_long = p("numbered-too-long-out");
    std::filesystem::create_directories(too_long);
    guarded("later-component-too-long", {a, b}, too_long, numbered_fields(too_long, prefix247, 9999, 0));
    context = "numbered later decode failure";
    const auto bad = p("numbered-input/bad.cel"), late_out = p("numbered-late-out"), late_set = p("numbered-late-set");
    put(bad, Bytes{0, 1, 2, 3});
    std::filesystem::create_directories(late_out);
    numbered_recipe(late_set, {a, bad, b}, late_out, "N", 7, 0, {},
                    fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true));
    auto result = run(executable, {qpath(late_set), "-", "batch-set-run", "--include-fill", "0"});
    reject(result);
    counts(result, false, 1, 1, 36);
    expect_mirror(late_out / "N0007.cel", doc32, false);
    check(snapshot(late_out).files.size() == 1 && read_file(bad) == Bytes({0, 1, 2, 3}) && read_file(a) == bytes_a &&
              read_file(b) == bytes_b,
          "numbered later decode failure retains only earlier completed output and all source bytes");
    context = "numbered late unsupported target";
    const auto unsupported = p("numbered-input/unsupported.DGA"), unsupported_out = p("numbered-unsupported-out"),
               unsupported_set = p("numbered-unsupported-set");
    auto unsupported_doc = doc64;
    unsupported_doc.layers[1].planes[1].common.opacity_mode = 4;
    const auto unsupported_bytes = encode_cel(unsupported_doc);
    put(unsupported, unsupported_bytes);
    std::filesystem::create_directories(unsupported_out);
    numbered_recipe(unsupported_set, {a, unsupported, b}, unsupported_out, "N", 7, 0, {},
                    fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true));
    result = run(executable, {qpath(unsupported_set), "-", "batch-set-run", "--include-fill", "0"});
    reject(result);
    counts(result, false, 1, 1, 36);
    expect_mirror(unsupported_out / "N0007.cel", doc32, false);
    check(snapshot(unsupported_out).files.size() == 1 && read_file(unsupported) == unsupported_bytes &&
              read_file(a) == bytes_a && read_file(b) == bytes_b,
          "numbered later unsupported BFIL target retains previous publication and exact current native source bytes");
    context = "numbered unknown selected item";
    const auto unknown_out = p("numbered-unknown-out"), unknown_set = p("numbered-unknown-set");
    std::filesystem::create_directories(unknown_out);
    numbered_recipe(unknown_set, {a, b}, unknown_out, "N", 7, 0);
    leaf(unknown_set / "BatchList1/pref.pff", list_fields({1, 999, 2}));
    Fields selected;
    integer(selected, "BatchItemSelect", -1);
    leaf(unknown_set / "BatchList1/BatchItem2/pref.pff", selected);
    const auto unknown_before = snapshot(unknown_set);
    result = run(executable, {qpath(unknown_set), "-", "batch-set-run"});
    reject(result);
    counts(result, false, 0, 0, 0);
    check(snapshot(unknown_out) == Tree{} && snapshot(unknown_set) == unknown_before && read_file(a) == bytes_a &&
              read_file(b) == bytes_b,
          "unknown selected operation fails before numbered inputs or output publication");
    context = "numbered output symlink";
    const auto linked = p("numbered-linked-out"), linked_set = p("numbered-linked-set");
    std::filesystem::create_directory_symlink(unknown_out, linked);
    numbered_recipe(linked_set, {a, b}, linked, "N", 7, 0);
    result = run(executable, {qpath(linked_set), "-", "batch-set-run"});
    reject(result);
    counts(result, false, 0, 0, 0);
    check(snapshot(unknown_out) == Tree{} && read_file(a) == bytes_a && read_file(b) == bytes_b,
          "numbered output root symlink cannot redirect publication to its referent");
    context = "numbered input symlink";
    const auto linked_input = p("numbered-input/linked.cel");
    std::filesystem::create_symlink(a, linked_input);
    guarded("input-symlink", {linked_input, b}, unknown_out, numbered_fields(unknown_out, "N", 7, 0));
    check(std::filesystem::is_symlink(std::filesystem::symlink_status(linked_input)),
          "numbered symlink input retains its original directory entry");
    context = "unsupported current-document input cannot select numbered mode";
    const auto mixed_out = p("numbered-folder-out"), mixed_set = p("numbered-folder-set");
    std::filesystem::create_directories(mixed_out);
    numbered_recipe(mixed_set, {a, b}, mixed_out, "N", 7, 0);
    leaf(mixed_set / "BatchList1/BatchItem1/pref.pff", input_fields({a, b}, 2));
    result = run(executable, {qpath(mixed_set), "-", "batch-set-run"});
    reject(result);
    counts(result, false, 0, 0, 0);
    check(snapshot(mixed_out) == Tree{} && read_file(a) == bytes_a && read_file(b) == bytes_b,
          "valid Output0 fields do not enable unsupported Source2 current-document input");
    context = "numbered missing output root";
    const auto missing_out = p("numbered-nonexistent-out"), missing_set = p("numbered-nonexistent-set");
    numbered_recipe(missing_set, {a, b}, missing_out, "N", 7, 0);
    result = run(executable, {qpath(missing_set), "-", "batch-set-run"});
    reject(result);
    counts(result, false, 0, 0, 0);
    check(!std::filesystem::exists(missing_out) && read_file(a) == bytes_a && read_file(b) == bytes_b,
          "numbered output requires an existing directory rather than creating its root");
    context = "numbered CLI option groups";
    const test_cli::Arguments valid{"--batch-input",       qpath(a), "--batch-output", qpath(punctuation_out),
                                    "--batch-prefix",      "N",      "--batch-number", "7",
                                    "--batch-number-kind", "0"};
    std::vector<test_cli::Arguments> bad_groups;
    for (const auto& flag : {"--batch-output", "--batch-prefix", "--batch-number", "--batch-number-kind"}) {
        auto options = valid;
        const auto at = options.index(flag);
        options.erase(options.begin() + at + 1);
        options.erase(options.begin() + at);
        bad_groups.push_back(options);
    }
    for (const auto& flag : {"--batch-prefix", "--batch-number", "--batch-number-kind"}) {
        auto options = valid;
        options << flag;
        bad_groups.push_back(options);
    }
    auto folders = valid;
    folders[0] = "--batch-folder";
    folders[1] = qpath(a.parent_path());
    folders << "--batch-input" << qpath(a);
    bad_groups.push_back(folders);
    for (const auto& prefix :
         test_cli::Arguments{" ", "a/b", "a\\b", std::string("非ASCII"), "a\r", "a\n", std::string(1, 0x7f)}) {
        auto options = valid;
        options[options.index("--batch-prefix") + 1] = prefix;
        bad_groups.push_back(options);
    }
    for (const auto& flag : {"--batch-number", "--batch-number-kind"})
        for (const auto& value : {"2147483648", "-2147483649", "nan", ""}) {
            auto options = valid;
            options[options.index(flag) + 1] = value;
            bad_groups.push_back(options);
        }
    auto repeated = valid;
    repeated << "--batch-number" << "8";
    bad_groups.push_back(repeated);
    for (std::size_t i = 0; i < bad_groups.size(); ++i) {
        const auto set = p("numbered-bad-create-" + std::to_string(i));
        result = run(executable, test_cli::Arguments{"-", qpath(set), "batch-set-prefs"} + bad_groups[i]);
        reject(result);
        check(!std::filesystem::exists(set) && read_file(a) == bytes_a && read_file(b) == bytes_b,
              "malformed/incomplete/misrouted numbering group cannot publish a recipe or change source bytes");
    }
    for (const auto& options : std::vector<test_cli::Arguments>{
             {"--batch-prefix", "N"}, {"--batch-number", "7"}, {"--batch-number-kind", "0"}}) {
        const auto before = snapshot(punctuation_out);
        result = run(executable, test_cli::Arguments{qpath(punctuation_set), "-", "batch-set-run"} + options);
        reject(result);
        check(snapshot(punctuation_out) == before && read_file(a) == bytes_a && read_file(b) == bytes_b,
              "creation-only numbering options cannot reroute or overwrite numbered execution");
    }
    context = "numbering options outside creation";
    const auto copy_out = p("numbered-option-copy"), pref_out = p("numbered-option.pff");
    put(pref_out, Bytes{0xab, 0xcd});
    for (const auto& options : std::vector<test_cli::Arguments>{
             {"--batch-prefix", "N"}, {"--batch-number", "7"}, {"--batch-number-kind", "0"}}) {
        result =
            run(executable, test_cli::Arguments{qpath(punctuation_set), qpath(copy_out), "batch-set-copy"} + options);
        reject(result);
        result = run(executable, test_cli::Arguments{"-", qpath(pref_out), "consecutive-fill-prefs"} + options);
        reject(result);
        check(!std::filesystem::exists(copy_out) && read_file(pref_out) == Bytes({0xab, 0xcd}) &&
                  read_file(a) == bytes_a && read_file(b) == bytes_b,
              "numbered creation flags cannot misroute directory copy or independent preference output");
    }
    context = "numbered execution positional output";
    const auto protected_out = p("numbered-positional-output");
    put(protected_out, Bytes{0x12, 0x34});
    const auto before_positional = snapshot(punctuation_out);
    result = run(executable, {qpath(punctuation_set), qpath(protected_out), "batch-set-run"});
    reject(result);
    check(read_file(protected_out) == Bytes({0x12, 0x34}) && snapshot(punctuation_out) == before_positional &&
              read_file(a) == bytes_a && read_file(b) == bytes_b,
          "numbered execution still requires positional '-' and protects supplied output and candidate inputs");
    context.clear();
}

void folder_numbered_recipe(const Path& root, const std::vector<Path>& folders, const Path& output,
                            std::string_view prefix = "N", std::int32_t number = 0, std::int32_t kind = 0,
                            const std::optional<std::string>& extension = {}, const Fields& fill = fill_fields()) {
    leaf(root / "pref.pff", root_fields());
    leaf(root / "BatchList1/pref.pff", list_fields({1, 23, 2}));
    leaf(root / "BatchList1/BatchItem1/pref.pff", folder_fields(folders));
    leaf(root / "BatchList1/BatchItem2/pref.pff", fill);
    leaf(root / "BatchList1/BatchItem3/pref.pff", numbered_fields(output, prefix, number, kind, extension));
}
void folder_numbered_contracts(const std::string& executable, const Path& base, const DocumentData& doc32,
                               const DocumentData& doc64) {
    const auto p = [&](std::string_view name) {
        return base / Path(std::string("folder-numbered-") + std::string(name));
    };
    const auto put = [&](const Path& path, const Bytes& bytes) {
        std::filesystem::create_directories(path.parent_path());
        write_file_atomic(path, bytes);
    };
    const auto root_a = p("input-a"), root_b = p("input-b"), empty_a = p("empty-a"), empty_b = p("empty-b");
    std::map<Path, DocumentData> originals;
    const auto add = [&](const Path& path, const DocumentData& source, std::uint8_t tag) {
        auto d = source;
        d.trailing.push_back(tag);
        put(path, encode_cel(d));
        originals.emplace(path, std::move(d));
    };
    add(root_a / "B10.CEL", doc32, 31);
    add(root_a / "sub/A2.DGA", doc64, 32);
    add(root_b / "B10.CEL", doc64, 33);
    add(root_b / "-dir/C2.cel", doc32, 34);
    for (const auto& directory : {"_dir/empty", "notes-only", "sub/empty", "emptyA"})
        std::filesystem::create_directories(root_a / directory);
    std::filesystem::create_directories(root_b / "emptyB");
    std::filesystem::create_directories(empty_a / "N9998.cel");
    std::filesystem::create_directories(empty_b / "never/empty");
    for (const auto& relative : {"_skip.cel", "-skip.dga", ".hidden.cel", "notes-only/readme.txt"})
        put(root_a / relative, Bytes{0, 1, 2});
    put(empty_a / "note.txt", Bytes{3});
    put(empty_b / "never/note.txt", Bytes{4});
    // The independent bounded fixture marks accepted files explicitly. Its
    // DFS reads platform enumeration order; it does not copy product filters,
    // sort entries or assert equivalence to Windows FindFirst/FindNext order.
    const auto discover = [&](const std::vector<Path>& roots) {
        std::vector<Path> result;
        const auto walk = [&](auto&& self, const Path& directory) -> void {
            for (const auto& entry : std::filesystem::directory_iterator(directory))
                if (entry.is_directory())
                    self(self, entry.path());
            for (const auto& entry : std::filesystem::directory_iterator(directory))
                if (!entry.is_directory() && originals.contains(entry.path()))
                    result.push_back(entry.path());
        };
        for (const auto& root : roots)
            walk(walk, root);
        return result;
    };
    const std::vector<Path> roots{empty_a, root_a, empty_b, root_b};
    const auto order = discover(roots);
    check(order.size() == 4, "independent discovered DFS records four known eligible files across stored roots");
    const std::map<Path, Tree> sources{{root_a, snapshot(root_a)},
                                       {root_b, snapshot(root_b)},
                                       {empty_a, snapshot(empty_a)},
                                       {empty_b, snapshot(empty_b)}};
    const auto sources_unchanged = [&]() {
        for (const auto& [root, tree] : sources)
            check(snapshot(root) == tree,
                  "folder numbering preserves all accepted, excluded and empty input tree bytes");
    };
    const std::set<Path> expected_dirs{"_dir",      "_dir/empty", "notes-only", "sub",
                                       "sub/empty", "emptyA",     "-dir",       "emptyB"};
    struct Case {
        const char* name;
        std::int32_t number, kind;
        bool dga, paint;
        std::array<const char*, 4> names;
    };
    const std::array<Case, 3> cases{
        {{"upper-bound", 9998, 0, true, true, {"N9998.DgA", "N9999.DgA", "N10000.DgA", "N0000.DgA"}},
         {"lower-bound", -9999, -17, false, false, {"N-9999.cel", "N-10000.cel", "N0000.cel", "N-0001.cel"}},
         {"zero", 0, 0, false, false, {"N0000.cel", "N0001.cel", "N0002.cel", "N0003.cel"}}}};
    for (const auto& c : cases) {
        context = std::string("folder numbered ") + c.name;
        const auto output = p(std::string(c.name) + "-out"), set = p(std::string(c.name) + "-set");
        std::filesystem::create_directories(output);
        test_cli::Arguments options;
        for (const auto& root : roots)
            options << "--batch-folder" << qpath(root);
        options << "--batch-output" << qpath(output) << "--batch-prefix" << "N" << "--batch-number"
                << test_cli::number(c.number) << "--batch-number-kind" << test_cli::number(c.kind);
        if (c.dga)
            options << "--batch-extension" << "DgA";
        if (c.paint)
            options << "--fill-family" << "1" << "--fill-row" << "ffff00000000ffff" << "0" << "0" << "1" << "--fill-row"
                    << "ffffffff00000000" << "2" << "2" << "1";
        const auto created = json(success(executable, "-", set, "batch-set-prefs", options));
        check(created.at("input_folders").get<int>() == 4 && created.at("input_files").get<int>() == 0 &&
                  created.at("items").get<int>() == 3,
              "folder numbered creation reports ordered folder roots and three native items");
        check(read_file(set / "BatchList1/BatchItem1/pref.pff") == wire(folder_fields(roots)),
              "Source1 folder numbered input uses literal native folder records without a new format");
        check(read_file(set / "BatchList1/BatchItem3/pref.pff") ==
                  wire(numbered_fields(output, "N", c.number, c.kind,
                                       c.dga ? std::optional<std::string>("DgA") : std::nullopt)),
              "Source1 numbered Output0 stores exact native prefix, starting number, direction and extension case");
        for (int item : {1, 2, 3}) {
            const auto path = set / ("BatchList1/BatchItem" + std::to_string(item) + "/pref.pff");
            auto fields = records(read_file(path));
            fields.push_back({Bytes{'f', 0, std::uint8_t(item)}, {0xff, 13, 0}});
            leaf(path, fields);
        }
        const auto recipe_before = snapshot(set);
        counts(success(executable, set, "-", "batch-set-run", {"--include-fill", "0"}), true, 4, 4, c.paint ? 144 : 0);
        std::set<Path> names;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const Path name(c.names[i]);
            names.insert(name);
            if (c.paint)
                expect_mirror(output / name, originals.at(order[i]), c.dga);
            else
                expect_unpainted(output / name, originals.at(order[i]), c.dga);
        }
        const auto tree = snapshot(output);
        std::set<Path> actual_names;
        for (const auto& [name, bytes] : tree.files) {
            (void)bytes;
            actual_names.insert(name);
        }
        check(
            actual_names == names && tree.directories == expected_dirs,
            "all files are flat numbered destinations while eligible roots contribute only recorded descendant directories");
        check(!std::filesystem::exists(output / "N9998.cel") && !std::filesystem::exists(output / "never"),
              "zero-file roots neither consume a number nor register colliding or empty directories");
        check(snapshot(set) == recipe_before,
              "execution preserves unknown Input, BFIL and Output records and the original Number field");
        sources_unchanged();
    }
    context = "folder numbered repeated and overlapping roots";
    const std::vector<Path> repeated{root_a, root_a / "sub", root_a};
    const auto repeated_order = discover(repeated);
    check(repeated_order.size() == 5, "independent root-order DFS includes repeated and overlapping source visits");
    const auto repeated_out = p("repeated-out"), repeated_set = p("repeated-set");
    std::filesystem::create_directories(repeated_out);
    test_cli::Arguments repeated_options;
    for (const auto& root : repeated)
        repeated_options << "--batch-folder" << qpath(root);
    repeated_options << "--batch-output" << qpath(repeated_out) << "--batch-prefix" << "N" << "--batch-number" << "0"
                     << "--batch-number-kind" << "0";
    success(executable, "-", repeated_set, "batch-set-prefs", repeated_options);
    const auto repeated_before = snapshot(repeated_set);
    counts(success(executable, repeated_set, "-", "batch-set-run"), true, 5, 5, 0);
    const std::array<const char*, 5> repeated_names{"N0000.cel", "N0001.cel", "N0002.cel", "N0003.cel", "N0004.cel"};
    for (std::size_t i = 0; i < repeated_names.size(); ++i)
        expect_unpainted(repeated_out / repeated_names[i], originals.at(repeated_order[i]), false);
    check(snapshot(repeated_out).files.size() == 5 &&
              snapshot(repeated_out).directories ==
                  std::set<Path>({"_dir", "_dir/empty", "notes-only", "sub", "sub/empty", "emptyA", "empty"}) &&
              snapshot(repeated_set) == repeated_before,
          "compatible repeated directory plans coexist with five distinct flat publications");
    sources_unchanged();
    const auto guarded = [&](std::string_view name, const std::vector<Path>& inputs, const Path& output) {
        context = std::string("folder numbered guard ") + std::string(name);
        const auto set = p(std::string(name) + "-set");
        folder_numbered_recipe(set, inputs, output);
        const auto before = snapshot(output), recipe_before = snapshot(set);
        std::map<Path, Tree> old_input;
        for (const auto& root : inputs)
            old_input.emplace(root, snapshot(root));
        const auto r = run(executable, {qpath(set), "-", "batch-set-run"});
        reject(r);
        const bool prior = name == "cross-root-directory-case";
        counts(r, false, prior ? 1 : 0, prior ? 1 : 0, 0);
        if (prior)
            expect_unpainted(output / "N0000.cel", doc32, false);
        else
            check(snapshot(output) == before, "root numbered manifest rejects before publication");
        check(snapshot(set) == recipe_before, "recipe remains unchanged");
        for (const auto& [root, tree] : old_input)
            check(snapshot(root) == tree, "rejected folder numbering preserves every input tree");
    };
    for (const auto& name : {"later-existing-file", "later-case-file"}) {
        const auto output = p(name);
        put(output / (std::string(name) == "later-existing-file" ? "N0001.cel" : "n0001.CEL"), Bytes{9, 8, 7});
        guarded(name, {root_a}, output);
    }
    for (const auto& name : {"planned-file-directory", "existing-directory-file", "existing-directory-case"}) {
        const auto root = p(std::string(name) + "-input"), output = p(std::string(name) + "-out");
        put(root / "Frame.cel", encode_cel(doc32));
        std::filesystem::create_directories(output);
        if (std::string(name) == "planned-file-directory")
            std::filesystem::create_directories(root / "N0000.cel/empty");
        else {
            std::filesystem::create_directories(root / "sub/empty");
            if (std::string(name) == "existing-directory-file")
                put(output / "sub", Bytes{6});
            else
                std::filesystem::create_directories(output / "SUB");
        }
        guarded(name, {root}, output);
    }
    context = "folder numbered cross-root directory aliases";
    const auto case_a = p("case-a"), case_b = p("case-b"), case_out = p("case-out");
    put(case_a / "Frame.cel", encode_cel(doc32));
    put(case_b / "Frame.cel", encode_cel(doc64));
    std::filesystem::create_directories(case_a / "sub");
    std::filesystem::create_directories(case_b / "SUB");
    std::filesystem::create_directories(case_out);
    guarded("cross-root-directory-case", {case_a, case_b}, case_out);
    const auto overlap = p("overlap"), overlap_out = overlap / "output";
    put(overlap / "Frame.cel", encode_cel(doc32));
    std::filesystem::create_directories(overlap_out);
    guarded("inside-root", {overlap}, overlap_out);
    guarded("equal-root", {overlap}, overlap);
    const auto zero_overlap = p("zero-overlap"), zero_out = zero_overlap / "output";
    std::filesystem::create_directories(zero_out);
    guarded("inside-empty-root", {root_a, zero_overlap}, zero_out);
    for (const auto& marker : {"catalog.mng", "CaTaLoG.MnG"}) {
        const auto root = p("planned-mng-input-" + std::to_string(checks)),
                   output = p("planned-mng-out-" + std::to_string(checks));
        put(root / "A.cel", encode_cel(doc32));
        put(root / "B.cel", encode_cel(doc64));
        std::filesystem::create_directories(root / marker / "empty");
        std::filesystem::create_directories(output);
        const auto set = p("planned-direct-mng-set-" + std::to_string(checks));
        folder_numbered_recipe(set, {root}, output);
        counts(success(executable, set, "-", "batch-set-run"), true, 2, 2, 0);
        check(std::filesystem::is_directory(output / marker / "empty") &&
                  std::filesystem::exists(output / "N0000.cel") && std::filesystem::exists(output / "N0001.cel"),
              "MNG-named planned directories coexist with flat numbered outputs");
    }
    context = "mirror permits planned direct catalog directories";
    const auto mirror_input = p("mng-mirror-input"), mirror_out = p("mng-mirror-out"), mirror_set = p("mng-mirror-set");
    put(mirror_input / "A.cel", encode_cel(doc32));
    put(mirror_input / "B.DGA", encode_cel(doc64));
    std::filesystem::create_directories(mirror_input / "catalog.mng/empty");
    std::filesystem::create_directories(mirror_out);
    folder_recipe(mirror_set, {mirror_input}, mirror_out);
    const auto mirror_before = snapshot(mirror_input);
    counts(success(executable, mirror_set, "-", "batch-set-run", {"--include-fill", "0"}), true, 2, 2, 72);
    expect_mirror(mirror_out / "A.cel", doc32, false);
    expect_mirror(mirror_out / "B.cel", doc64, false);
    check(snapshot(mirror_out).files.size() == 2 &&
              snapshot(mirror_out).directories == std::set<Path>({"catalog.mng", "catalog.mng/empty"}) &&
              snapshot(mirror_input) == mirror_before,
          "numbered-only planned MNG guard preserves mirror directory creation and both native saves");
    const auto marker_out = p("existing-exact-mng-out");
    put(marker_out / ".mng", Bytes{1});
    const auto marker_set = p("exact-mng-set");
    folder_numbered_recipe(marker_set, {root_a}, marker_out);
    counts(success(executable, marker_set, "-", "batch-set-run"), true, 2, 2, 0);
    check(read_file(marker_out / ".mng") == Bytes({1}) && std::filesystem::exists(marker_out / "N0000.cel"),
          "hidden exact .mng file remains unrelated to catalog routing");
    context = "folder numbered nested and hidden MNG descendants";
    const auto nested = p("nested-input"), nested_out = p("nested-out"), nested_set = p("nested-set");
    put(nested / "A.cel", encode_cel(doc32));
    put(nested / "B.cel", encode_cel(doc64));
    std::filesystem::create_directories(nested / "sub/catalog.MNG/empty");
    std::filesystem::create_directories(nested / ".mng/empty");
    std::filesystem::create_directories(nested / ".hidden.MnG/empty");
    std::filesystem::create_directories(nested / "Hidden.MNG/empty");
    hide(nested / "Hidden.MNG");
    std::filesystem::create_directories(nested_out);
    folder_numbered_recipe(nested_set, {nested}, nested_out);
    counts(success(executable, nested_set, "-", "batch-set-run"), true, 2, 2, 0);
    check(
        snapshot(nested_out).files.size() == 2 &&
            snapshot(nested_out).directories == std::set<Path>({"sub", "sub/catalog.MNG", "sub/catalog.MNG/empty"}),
        "nested catalog directory permits both saves while dot-hidden and UF_HIDDEN root directories are never scheduled");
    context = "folder numbered empty-root catalog is not planned";
    const auto empty_mng = p("empty-mng-input"), empty_mng_out = p("empty-mng-out"), empty_mng_set = p("empty-mng-set");
    std::filesystem::create_directories(empty_mng / "catalog.mng/empty");
    std::filesystem::create_directories(empty_mng_out);
    folder_numbered_recipe(empty_mng_set, {empty_mng, root_a}, empty_mng_out, "N", 7, 0);
    counts(success(executable, empty_mng_set, "-", "batch-set-run"), true, 2, 2, 0);
    check(!std::filesystem::exists(empty_mng_out / "catalog.mng") &&
              std::filesystem::exists(empty_mng_out / "N0007.cel") &&
              std::filesystem::exists(empty_mng_out / "N0008.cel"),
          "zero eligible catalog root creates no directories and consumes no number before later-root saves");
    context = "folder numbered all-empty traversal";
    const auto all_empty_out = p("all-empty-out"), all_empty_set = p("all-empty-set");
    std::filesystem::create_directories(all_empty_out);
    folder_numbered_recipe(all_empty_set, {empty_a, empty_b, empty_mng}, all_empty_out, "N", 9998, 0);
    counts(success(executable, all_empty_set, "-", "batch-set-run"), true, 0, 0, 0);
    check(snapshot(all_empty_out) == Tree{},
          "all-empty numbered traversal publishes no files and creates no descendants");
    context = "folder numbered actual DFS partial failure";
    const auto late = p("late-input"), late_out = p("late-out"), late_set = p("late-set");
    put(late / "B10.cel", encode_cel(doc32));
    put(late / "sub/B2.cel", encode_cel(doc64));
    put(late / "A2.cel", encode_cel(doc32));
    std::filesystem::create_directories(late / "empty");
    std::vector<Path> late_order;
    const auto walk = [&](auto&& self, const Path& directory) -> void {
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (entry.is_directory())
                self(self, entry.path());
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (!entry.is_directory())
                late_order.push_back(entry.path());
    };
    walk(walk, late);
    check(late_order.size() == 3, "bounded late-failure DFS records three native candidates");
    const auto first_doc = decode_cel(read_file(late_order[0]));
    put(late_order[1], Bytes{0, 1, 2, 3});
    const auto late_before = snapshot(late);
    std::filesystem::create_directories(late_out);
    folder_numbered_recipe(late_set, {late}, late_out, "N", 0, 0, {},
                           fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true));
    auto r = run(executable, {qpath(late_set), "-", "batch-set-run", "--include-fill", "0"});
    reject(r);
    counts(r, false, 1, 1, 36);
    expect_mirror(late_out / "N0000.cel", first_doc, false);
    check(
        snapshot(late_out).files.size() == 1 && snapshot(late_out).directories == std::set<Path>({"sub", "empty"}) &&
            snapshot(late) == late_before,
        "later decode failure keeps first flat publication and ready-root directories while preserving malformed and later sources");
    context = "folder numbered later-root failure";
    const auto good = p("late-good"), bad = p("late-bad"), root_late_out = p("root-late-out"),
               root_late_set = p("root-late-set");
    put(good / "Frame.cel", encode_cel(doc32));
    std::filesystem::create_directories(good / "ready-empty");
    put(bad / "Frame.DGA", Bytes{0, 1, 2});
    std::filesystem::create_directories(bad / "never-created");
    std::filesystem::create_directories(root_late_out);
    folder_numbered_recipe(root_late_set, {good, bad}, root_late_out, "N", 7, 0);
    const auto bad_before = snapshot(bad);
    r = run(executable, {qpath(root_late_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 1, 1, 0);
    expect_unpainted(root_late_out / "N0007.cel", doc32, false);
    check(
        snapshot(root_late_out).files.size() == 1 &&
            snapshot(root_late_out).directories == std::set<Path>({"ready-empty"}) && snapshot(bad) == bad_before,
        "failed first candidate in later root does not create its recorded directories or damage prior numbered output");
    context = "folder numbered unknown selected item";
    const auto unknown_out = p("unknown-out"), unknown_set = p("unknown-set");
    std::filesystem::create_directories(unknown_out);
    folder_numbered_recipe(unknown_set, {root_a}, unknown_out);
    leaf(unknown_set / "BatchList1/pref.pff", list_fields({1, 999, 2}));
    Fields unknown;
    integer(unknown, "BatchItemSelect", 1);
    leaf(unknown_set / "BatchList1/BatchItem2/pref.pff", unknown);
    r = run(executable, {qpath(unknown_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(snapshot(unknown_out) == Tree{},
          "unknown selected item rejects before flat numbered files or recorded directories");
    context = "folder numbered symlink member";
    const auto symlink_root = p("symlink-input"), symlink_out = p("symlink-out"), symlink_set = p("symlink-set");
    put(symlink_root / "Good.cel", encode_cel(doc32));
    std::filesystem::create_symlink(root_a / "B10.CEL", symlink_root / ".hidden-link.cel");
    std::filesystem::create_directories(symlink_out);
    folder_numbered_recipe(symlink_set, {symlink_root}, symlink_out);
    r = run(executable, {qpath(symlink_set), "-", "batch-set-run"});
    reject(r);
    counts(r, false, 0, 0, 0);
    check(snapshot(symlink_out) == Tree{} &&
              std::filesystem::is_symlink(std::filesystem::symlink_status(symlink_root / ".hidden-link.cel")),
          "even a hidden input member symlink cannot escape folder numbered discovery");
    sources_unchanged();
    context = "folder numbered argument group";
    const test_cli::Arguments valid{"--batch-folder",      qpath(root_a),
                                    "--batch-output",      qpath(unknown_out),
                                    "--batch-prefix",      "N",
                                    "--batch-number",      "7",
                                    "--batch-number-kind", "0"};
    std::vector<test_cli::Arguments> invalid;
    for (const auto& flag : {"--batch-output", "--batch-prefix", "--batch-number", "--batch-number-kind"}) {
        auto options = valid;
        const auto at = options.index(flag);
        options.erase(options.begin() + at + 1);
        options.erase(options.begin() + at);
        invalid.push_back(options);
    }
    for (const auto& prefix : test_cli::Arguments{" ", "a/b", std::string("非ASCII")}) {
        auto options = valid;
        options[options.index("--batch-prefix") + 1] = prefix;
        invalid.push_back(options);
    }
    for (const auto& flag : {"--batch-number", "--batch-number-kind"}) {
        auto options = valid;
        options[options.index(flag) + 1] = "2147483648";
        invalid.push_back(options);
    }
    auto mixed = valid;
    mixed << "--batch-input" << qpath(root_a / "B10.CEL");
    invalid.push_back(mixed);
    auto duplicate = valid;
    duplicate << "--batch-number" << "8";
    invalid.push_back(duplicate);
    for (std::size_t i = 0; i < invalid.size(); ++i) {
        const auto set = p("invalid-create-" + std::to_string(i));
        r = run(executable, test_cli::Arguments{"-", qpath(set), "batch-set-prefs"} + invalid[i]);
        reject(r);
        check(
            !std::filesystem::exists(set) && snapshot(unknown_out) == Tree{},
            "incomplete, malformed, duplicate or mixed-source folder numbering arguments publish no recipe or output");
    }
    sources_unchanged();
    context.clear();
}

void folder_overwrite_contracts(const std::string& executable, const Path& base, const DocumentData& doc32,
                                const DocumentData& doc64) {
    const auto p = [&](std::string_view name) { return base / Path(name); };
    const auto put = [&](const Path& path, const Bytes& bytes) {
        std::filesystem::create_directories(path.parent_path());
        write_file_atomic(path, bytes);
    };
    const auto bytes32 = encode_cel(doc32), bytes64 = encode_cel(doc64);
    const auto root = p("overwrite-input"), second = p("overwrite-second"), empty = p("overwrite-empty"),
               set = p("overwrite-set");
    put(root / "Frame.CEL", bytes32);
    put(root / "sub" / "Keep.DGA", bytes64);
    put(second / "Other.cel", bytes32);
    std::filesystem::create_directories(root / "empty");
    std::filesystem::create_directories(empty / "nested" / "empty");
    put(root / "_skip.cel", Bytes{8, 7});
    put(root / ".hidden" / "Skip.DGA", Bytes{6, 5});
    const auto original_tree = snapshot(root);
    context = "folder overwrite CLI default";
    const auto created = success(executable, "-", set, "batch-set-prefs",
                                 {"--batch-folder", qpath(empty), "--batch-folder", qpath(second), "--batch-folder",
                                  qpath(root), "--fill-family", "1", "--fill-row", "ffff00000000ffff", "0", "0", "1",
                                  "--fill-row", "ffffffff00000000", "2", "2", "1"});
    const auto summary = json(created);
    check(summary.at("input_folders").get<int>() == 3 && summary.at("input_files").get<int>() == 0,
          "actual overwrite recipe reports stored folder roots");
    check(read_file(set / "BatchList1/BatchItem1/pref.pff") == wire(folder_fields({empty, second, root})) &&
              read_file(set / "BatchList1/BatchItem3/pref.pff") == wire(output_fields(2)),
          "actual CLI default folder recipe encodes Source1 and Output2 without directory or extension fields");
    const auto recipe_before = snapshot(set);
    counts(success(executable, set, "-", "batch-set-run", {"--include-fill", "0"}), true, 3, 3, 108);
    expect_blue(root / "Frame.CEL", doc32);
    expect_blue(root / "sub" / "Keep.DGA", doc64);
    expect_blue(second / "Other.cel", doc32);
    const auto after = snapshot(root);
    check(after.directories == original_tree.directories && after.files.size() == original_tree.files.size() &&
              after.files.at("_skip.cel") == original_tree.files.at("_skip.cel") &&
              after.files.at(".hidden/Skip.DGA") == original_tree.files.at(".hidden/Skip.DGA") &&
              snapshot(set) == recipe_before,
          "actual folder overwrite preserves filenames, hidden files, directories and recipe bytes");
    context = "folder overwrite ignored routing";
    put(root / "Frame.CEL", bytes32);
    put(root / "sub" / "Keep.DGA", bytes64);
    auto output = output_fields(2);
    replace(output, "DivideFlag", word(1));
    string(output, "Path", p("unused-missing-output").string());
    string(output, "Extension", ".invalid");
    string(output, "LayerName", "bad/prefix");
    integer(output, "Number", -2147483647);
    integer(output, "NumberKind", -9);
    integer(output, "WARN", -1);
    string(output, "CutFolderName", "Cut");
    leaf(set / "BatchList1/BatchItem3/pref.pff", output);
    const auto ignored_recipe = snapshot(set);
    counts(success(executable, set, "-", "batch-set-run", {"--include-fill", "0"}), true, 3, 3, 108);
    expect_blue(root / "sub" / "Keep.DGA", doc64);
    check(!std::filesystem::exists(p("unused-missing-output")) && snapshot(set) == ignored_recipe,
          "actual raw Output2 routing values are ignored without changing recipe or source format");
    context = "folder overwrite no-op repeat";
    put(root / "Frame.CEL", bytes32);
    put(root / "sub" / "Keep.DGA", bytes64);
    const auto repeated = p("overwrite-repeated-set");
    success(
        executable, "-", repeated, "batch-set-prefs",
        {"--batch-folder", qpath(root / "sub"), "--batch-folder", qpath(root), "--batch-folder", qpath(root / "sub")});
    const auto repeated_recipe = snapshot(repeated);
    const auto before32 = inode(root / "Frame.CEL"), before64 = inode(root / "sub" / "Keep.DGA");
    counts(success(executable, repeated, "-", "batch-set-run"), true, 4, 4, 0);
    check(inode(root / "Frame.CEL") != before32 && inode(root / "sub" / "Keep.DGA") != before64 &&
              snapshot(repeated) == repeated_recipe,
          "actual overlapping roots reread replaced inodes and save every no-op occurrence");
    expect_unpainted(root / "Frame.CEL", doc32, false);
    expect_unpainted(root / "sub" / "Keep.DGA", doc64, true);
    context = "folder overwrite later native decode failure";
    const auto good = p("overwrite-good"), bad = p("overwrite-bad"), failed_set = p("overwrite-failed-set");
    put(good / "Ready.cel", bytes32);
    put(bad / "Broken.DGA", Bytes{3, 2, 1});
    success(executable, "-", failed_set, "batch-set-prefs",
            {"--batch-folder", qpath(good), "--batch-folder", qpath(bad), "--fill-family", "1", "--fill-row",
             "ffff00000000ffff", "0", "0", "1", "--fill-row", "ffffffff00000000", "2", "2", "1"});
    const auto failure_recipe = snapshot(failed_set);
    const auto failed = run(executable, {qpath(failed_set), "-", "batch-set-run", "--include-fill", "0"});
    reject(failed);
    counts(failed, false, 1, 1, 36);
    expect_blue(good / "Ready.cel", doc32);
    check(read_file(bad / "Broken.DGA") == Bytes({3, 2, 1}) && snapshot(failed_set) == failure_recipe,
          "actual failed later folder preserves prior overwrite and malformed current input");
    context = "empty folder source ignores explicit file paths";
    const auto zero = p("overwrite-zero-folder-set");
    recipe(zero, {p("ignored-missing-file.cel")}, fill_fields({}, true), 1, 2);
    const auto zero_recipe = snapshot(zero);
    counts(success(executable, zero, "-", "batch-set-run"), true, 0, 0, 0);
    check(snapshot(zero) == zero_recipe,
          "actual raw Source1 FolderCount0 succeeds without touching FilePath or recipe");
    context = "folder overwrite grammar";
    for (const auto& options :
         std::vector<test_cli::Arguments>{{"--batch-folder", qpath(root), "--batch-extension", "cel"},
                                          {"--batch-folder", qpath(root), "--batch-output", ""},
                                          {"--batch-folder", qpath(root), "--batch-output", " "}}) {
        const auto invalid = p("overwrite-invalid-" + std::to_string(checks));
        reject(run(executable, test_cli::Arguments{"-", qpath(invalid), "batch-set-prefs"} + options));
        check(
            !std::filesystem::exists(invalid),
            "actual folder overwrite rejects unused extension and native empty output sentinel before recipe publication");
    }
    context.clear();
}

}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "test requires actual paintman_process executable path");
        const auto executable = test_cli::executable(argv[1]);
        test_cli::TemporaryDirectory temporary;
        const auto base = std::filesystem::canonical(native(temporary.path()));
        const auto p = [&](std::string_view name) { return base / Path(name); };
        const auto a = p("A10 input ; $(literal).cel"), b = p("A2.DGA");
        auto doc_a = drawing(32), doc_b = drawing(64, true);
        const auto bytes_a = encode_cel(doc_a), bytes_b = encode_cel(doc_b);
        write_file_atomic(a, bytes_a);
        write_file_atomic(b, bytes_b);
        const auto defaults = p("default-set");
        const auto created = success(executable, "-", defaults, "batch-set-prefs",
                                     {"--batch-input", qpath(a), "--batch-input", qpath(b)});
        const auto create_json = json(created);
        check(create_json.at("lists").get<int>() == 1 && create_json.at("items").get<int>() == 3 &&
                  create_json.at("input_files").get<int>() == 2,
              "creation JSON reports custom list and explicit input count");
        check(read_file(defaults / "pref.pff") == wire(root_fields()),
              "new root uses literal BatchSetCount1/BatchListKind1=6 and omits uncertain OpenFolder");
        check(read_file(defaults / "BatchList1/pref.pff") == wire(list_fields({1, 23, 2})),
              "new list uses exact native name, focus and 1-based item kind leaves");
        check(read_file(defaults / "BatchList1/BatchItem1/pref.pff") == wire(input_fields({a, b})),
              "Input native leaf preserves explicit file order and raw ASCII path bytes");
        check(read_file(defaults / "BatchList1/BatchItem3/pref.pff") == wire(output_fields()),
              "Output leaf uses Source2 and omits wire-absent fields in the modern new-writer profile");
        const auto default_fill = read_file(defaults / "BatchList1/BatchItem2/pref.pff");
        check(
            default_fill == wire(fill_fields()) && default_fill.size() == 1800 && records(default_fill).size() == 73,
            "native BFIL constructor leaf matches independently framed73records1800bytes including all41common fields");
        // Four independent source literals exercise accepted native loader subsets,
        // not the full generated saver profile. Unknown kind999 stays raw.
        const auto minimal = p("literal-minimal-set");
        const std::array<std::pair<Path, Bytes>, 4> literals{
            {{"pref.pff",
              literal_hex(
                  "000d4261746368536574436f756e74000400000001000e42617463684c6973744b696e6431000400000006000a4f70656e466f6c646572000120")},
             {"BatchList1/pref.pff",
              literal_hex(
                  "000e42617463684c697374436f756e74000400000004000d42617463684c6973744e616d65000446696c6c000e42617463684c697374466f6375730004ffffffff000e42617463684974656d4b696e6431000400000001000e42617463684974656d4b696e6432000400000017000e42617463684974656d4b696e64330004000003e7000e42617463684974656d4b696e6434000400000002")},
             {"BatchList1/BatchItem1/pref.pff",
              literal_hex(
                  "000a536f757263654b696e64000400000000000946696c65436f756e74000400000002000946696c655061746831000c2f746d702f4131302e63656c000946696c655061746832000b2f746d702f41322e63656c000b466f6c646572436f756e74000400000000")},
             {"BatchList1/BatchItem4/pref.pff", literal_hex("000a536f757263654b696e64000400000002")}}};
        for (const auto& [path, bytes] : literals) {
            std::filesystem::create_directories((minimal / path).parent_path());
            write_file_atomic(minimal / path, bytes);
        }
        std::filesystem::create_directories(minimal / "BatchList1/BatchItem2");
        std::filesystem::create_directories(minimal / "BatchList1/BatchItem3");
        const auto minimal_copy = p("literal-minimal-copy");
        success(executable, minimal, minimal_copy, "batch-set-copy");
        check(
            snapshot(minimal_copy) == snapshot(minimal),
            "actual directory copy admits58/153/103/18-byte native loader leaves without inventing common fields or envelope bytes");
        auto raw = fill_fields({{0xffff0000ffff0000ULL, 2, 2, 1}}, true);
        raw.push_back({Bytes{'u', 0, 'n'}, {0, 13, 255}});
        integer(raw, "Done-9", -7);
        raw.push_back({text("Color-9"), word(0x7807560534031201ULL, 8)});
        const auto item_pff = p("source-item.pff");
        leaf(item_pff, raw);
        const auto item_bytes = read_file(item_pff);
        const auto custom = p("custom-set");
        success(executable, "-", custom, "batch-set-prefs",
                {"--batch-input",
                 qpath(a),
                 "--prefs",
                 qpath(item_pff),
                 "--name",
                 "",
                 "--fill-family",
                 "1",
                 "--fill-row",
                 "ffff00000000ffff",
                 "0",
                 "0",
                 "-7",
                 "--fill-row",
                 "ffffffff00000000",
                 "2",
                 "2",
                 "1",
                 "--wait-time",
                 "-1"});
        auto expected_fill = fill_fields({{0xffff00000000ffffULL, 0, 0, -7}, {0xffffffff00000000ULL, 2, 2, 1}}, true);
        expected_fill.insert(expected_fill.end(), raw.end() - 3, raw.end());
        check(
            read_file(custom / "BatchList1/BatchItem2/pref.pff") == wire(expected_fill),
            "explicit CLI rows and whole family table override loaded BFIL while preserving unknown NUL labels and stale row fields");
        check(read_file(custom / "BatchList1/pref.pff") == wire(list_fields({1, 23, 2}, "")) &&
                  read_file(custom / "BatchList1/BatchItem3/pref.pff") == wire(output_fields(2, -1)),
              "empty name persists literal space20 and negative native wait persists without delay");
        check(read_file(item_pff) == item_bytes, "loaded item fragment is preserved byte-for-byte");
        const auto raw_set = p("raw-set");
        recipe(raw_set, {a, b},
               fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true));
        auto root = root_fields(2);
        string(root, "OpenFolder", "");
        root.push_back({Bytes{'r', 0, 'w'}, {0xff, 0, 13}});
        leaf(raw_set / "pref.pff", root);
        leaf(raw_set / "BatchList1/pref.pff", list_fields({1, 7, 999, 23, 2}, "Raw list"));
        std::filesystem::rename(raw_set / "BatchList1/BatchItem2", raw_set / "BatchList1/BatchItem4");
        std::filesystem::rename(raw_set / "BatchList1/BatchItem3", raw_set / "BatchList1/BatchItem5");
        Fields unknown;
        integer(unknown, "BatchItemSelect", 0);
        integer(unknown, "BatchItemShowDialog", 2);
        unknown.push_back({text("opaque"), {0, 0xfe}});
        leaf(raw_set / "BatchList1/BatchItem3/pref.pff", unknown);
        std::filesystem::create_directories(raw_set / "orphan/empty");
        std::filesystem::create_directories(raw_set / "BatchList2");
        write_file_atomic(raw_set / "orphan/pref.pff", Bytes{0xff, 0xff});
        write_file_atomic(raw_set / "BatchList1/stale.asset", Bytes{0, 1, 13, 255});
        const auto raw_snapshot = snapshot(raw_set);
        const auto copied = p("copied-set");
        success(executable, raw_set, copied, "batch-set-copy");
        check(
            snapshot(copied) == raw_snapshot && snapshot(raw_set) == raw_snapshot,
            "copy preserves complete raw tree including missing ordinal, unknown item, orphan malformed leaf and empty directories");
        check(field(records(read_file(copied / "pref.pff")), "OpenFolder") == Bytes{0x20},
              "raw empty OpenFolder retains its native single-space payload");
        success(executable, copied, copied, "batch-set-copy");
        check(snapshot(copied) == raw_snapshot,
              "same-root raw copy retains complete original bytes and directory topology");
        const auto protected_tree = p("existing-destination");
        std::filesystem::create_directories(protected_tree);
        write_file_atomic(protected_tree / "protected", Bytes{1, 2, 3});
        const auto before_protected = snapshot(protected_tree);
        reject(run(executable, {qpath(raw_set), qpath(protected_tree), "batch-set-copy"}));
        check(snapshot(protected_tree) == before_protected && snapshot(raw_set) == raw_snapshot,
              "copy rejects an unrelated existing output directory without changing either tree");
        const auto normalized_copy = p("normalized-copy");
        success(executable, raw_set / ".." / "raw-set", normalized_copy, "batch-set-copy");
        check(snapshot(normalized_copy) == raw_snapshot,
              "caller path normalization admits legitimate parent traversal while retaining the captured tree");
        const auto executed =
            success(executable, raw_set, "-", "batch-set-run", {"--batch-list", "0", "--include-fill", "0"});
        counts(executed, true, 2, 2, 72);
        expect_blue(a, doc_a);
        expect_blue(b, doc_b);
        check(snapshot(raw_set) == raw_snapshot,
              "batch execution preserves all recipe/raw unknown leaves and orphan files");
        for (bool done : {false, true}) {
            write_file_atomic(a, bytes_a);
            write_file_atomic(b, bytes_b);
            const auto set = p(done ? "disabled-set" : "inactive-set");
            recipe(set, {a, b},
                   done ? fill_fields({{0xffff00000000ffffULL, 0, 0, 1}}, false)
                        : fill_fields({{0xffff00000000ffffULL, -2147483647, 2147483647, 0}}, true));
            const auto before_a = inode(a), before_b = inode(b);
            const auto r = success(executable, set, "-", "batch-set-run");
            counts(r, true, 2, 2, 0);
            check(inode(a) != before_a && inode(b) != before_b,
                  "Source0 force-save publishes files even when no owner is eligible or no Done row runs");
            check(decode_cel(read_file(a)).layers[0].planes[1].raster->tiles.empty() &&
                      decode_cel(read_file(b)).layers[0].planes[1].raster->tiles.empty(),
                  "default rule and inactive rows leave all target storage empty");
            const auto recipe_before = snapshot(set);
            for (const auto& signed_gap : std::vector<test_cli::Arguments>{{"--close-gap-px", "-1"},
                                                                           {"--close-gap-px", "-2147483648"},
                                                                           {"--close-gap-mm", "-1"},
                                                                           {"--close-gap-mm", "-1e300"}}) {
                write_file_atomic(a, bytes_a);
                write_file_atomic(b, bytes_b);
                const auto old_a = inode(a), old_b = inode(b);
                counts(success(executable, set, "-", "batch-set-run", signed_gap), true, 2, 2, 0);
                check(
                    decode_cel(read_file(a)).layers[0].planes[1].raster->tiles.empty() &&
                        decode_cel(read_file(b)).layers[0].planes[1].raster->tiles.empty() && inode(a) != old_a &&
                        inode(b) != old_b && snapshot(set) == recipe_before,
                    "BatchSet admits inactive signed gap settings and completes force-save without resolving or mutating recipe values");
            }
        }
        for (int depth : {32, 64}) {
            const auto source = retas_cli_paint_edit_fixture::erase_source(depth);
            const auto input = p("negative-vector-" + std::to_string(depth) + ".cel"),
                       set = p("negative-vector-set-" + std::to_string(depth));
            auto vector_fill = fill_fields({{0x4567abcd23451234ull, 3, 3, 1}}, true);
            replace(vector_fill, "BatchItemMatLayerSelect10", word(1));
            replace(vector_fill, "BatchItemMatLayerCheck10", word(1));
            recipe(set, {input}, vector_fill);
            const auto saved_recipe = snapshot(set);
            auto expected = source;
            auto graph = decode_vector_paint_archive(expected.layers[0]);
            graph.faces[0].value.color = 0x4567abcd23451234ull;
            expected.layers[0].specific = encode_vector_paint_archive(graph);
            for (const auto& signed_gap :
                 std::vector<test_cli::Arguments>{{"--close-gap-px", "-1"},
                                                  {"--close-gap-px", "-134217728"},
                                                  {"--close-gap-mm", "-0.01653645833333333"}}) {
                write_file_atomic(input, encode_cel(source));
                counts(success(executable, set, "-", "batch-set-run",
                               test_cli::Arguments{"--include-fill", "0"} + signed_gap),
                       true, 1, 1, 0);
                const auto actual = decode_cel(read_file(input));
                auto wanted = expected;
                wanted.preview = actual.preview;
                check(
                    !actual.preview.empty() && encode_cel(actual) == encode_cel(wanted) &&
                        snapshot(set) == saved_recipe,
                    "active BatchSet negative vector gap changes only independently specified Face color plus generated save preview, preserving every pool/H/list/suffix and recipe byte");
            }
        }
        const auto bad_kind = p("unknown-selected-set");
        recipe(bad_kind, {a, b}, fill_fields({{0xffff00000000ffffULL, 0, 0, 1}}, true));
        auto list = list_fields({1, 999, 2});
        leaf(bad_kind / "BatchList1/pref.pff", list);
        Fields selected;
        integer(selected, "BatchItemSelect", -1);
        leaf(bad_kind / "BatchList1/BatchItem2/pref.pff", selected);
        write_file_atomic(a, bytes_a);
        write_file_atomic(b, bytes_b);
        auto failed = run(executable, {qpath(bad_kind), "-", "batch-set-run"});
        reject(failed);
        counts(failed, false, 0, 0, 0);
        check(read_file(a) == bytes_a && read_file(b) == bytes_b,
              "unknown selected item rejects upfront before any explicit input file changes");
        const auto failing = p("later-failure-set");
        recipe(failing, {a, b},
               fill_fields({{0xffff00000000ffffULL, 0, 0, 1}, {0xffffffff00000000ULL, 2, 2, 1}}, true));
        for (bool unsupported : {false, true}) {
            write_file_atomic(a, bytes_a);
            Bytes bad{0, 1, 2, 3};
            if (unsupported) {
                auto d = doc_b;
                d.layers[1].planes[1].common.opacity_mode = 4;
                bad = encode_cel(d);
                check(decode_cel(bad).layers[1].planes[1].common.opacity_mode == 4,
                      "unsupported late target fixture is valid native DGA");
            }
            write_file_atomic(b, bad);
            failed = run(executable, {qpath(failing), "-", "batch-set-run", "--include-fill", "0"});
            reject(failed);
            counts(failed, false, 1, 1, 36);
            expect_blue(a, doc_a);
            check(
                read_file(b) == bad,
                "later decode or unsupported BFIL target failure keeps previous published file and every current input byte");
        }
        write_file_atomic(a, bytes_a);
        write_file_atomic(b, bytes_b);
        for (bool output : {false, true}) {
            const auto set = p(output ? "wrong-output-kind" : "wrong-input-kind");
            recipe(set, {a, b}, fill_fields({}, true), output ? 0 : 2, output ? 0 : 2);
            failed = run(executable, {qpath(set), "-", "batch-set-run"});
            reject(failed);
            counts(failed, false, 0, 0, 0);
            check(read_file(a) == bytes_a && read_file(b) == bytes_b,
                  "unsupported Input source or Output kind rejects before every input write");
        }
        const auto protected_output = p("wrong-run-output");
        write_file_atomic(protected_output, Bytes{0xab, 0xcd});
        failed = run(executable, {qpath(defaults), qpath(protected_output), "batch-set-run"});
        reject(failed);
        check(read_file(protected_output) == Bytes({0xab, 0xcd}) && read_file(a) == bytes_a && read_file(b) == bytes_b,
              "execution requires literal output '-' and protects supplied output and input files");
        const std::vector<test_cli::Arguments> bad_run{{"--batch-list"},
                                                       {"--batch-list", "-1"},
                                                       {"--batch-list", "1"},
                                                       {"--batch-list", "18446744073709551616"},
                                                       {"--color-margin", "-1"},
                                                       {"--color-margin", "256"},
                                                       {"--close-gap-px", "-2147483649"},
                                                       {"--close-gap-px", "2147483648"},
                                                       {"--close-gap-px", "201"},
                                                       {"--close-gap-mm", "nan"},
                                                       {"--close-gap-px", "0", "--close-gap-mm", "0"},
                                                       {"--include-fill", "3"},
                                                       {"--shift", "2"},
                                                       {"--shift", "0", "--shift", "1"},
                                                       {"--fill-family", "1"},
                                                       {"--layer", "0"}};
        for (const auto& options : bad_run) {
            failed = run(executable, test_cli::Arguments{qpath(defaults), "-", "batch-set-run"} + options);
            reject(failed);
            check(read_file(a) == bytes_a && read_file(b) == bytes_b,
                  "invalid run arguments cannot change files even with inactive default BFIL settings");
        }
        const std::vector<test_cli::Arguments> bad_create{
            {},
            {"--batch-input"},
            {"--batch-input", qpath(a), "--wait-time", "3601"},
            {"--batch-input", qpath(a), "--wait-time", "2147483648"},
            {"--batch-input", qpath(a), "--fill-family", "0"},
            {"--batch-input", qpath(a), "--fill-family", "19"},
            {"--batch-input", qpath(a), "--fill-row", "bad-color", "0", "0", "1"},
            {"--batch-input", qpath(a), "--fill-row", "ffffffffffffffff", "0", "0"},
            {"--batch-input", qpath(a), "--name", std::string("非ASCII")},
            {"--batch-input", qpath(a), "--prefs", qpath(p("missing.pff"))},
            {"--batch-input", qpath(a), "--wait-time", "0", "--wait-time", "1"},
            {"--batch-input", qpath(a), "--color-margin", "0"}};
        for (std::size_t i = 0; i < bad_create.size(); ++i) {
            const auto out = p("invalid-create-" + std::to_string(i));
            failed = run(executable, test_cli::Arguments{"-", qpath(out), "batch-set-prefs"} + bad_create[i]);
            reject(failed);
            check(!std::filesystem::exists(out) && read_file(a) == bytes_a && read_file(b) == bytes_b,
                  "invalid creation input has no directory publication or source changes");
        }
        const auto alias = p("tree-alias");
        std::filesystem::create_directory_symlink(raw_set, alias);
        failed = run(executable, {qpath(alias), qpath(p("alias-copy")), "batch-set-copy"});
        reject(failed);
        check(!std::filesystem::exists(p("alias-copy")) && snapshot(raw_set) == raw_snapshot,
              "external root symlink cannot substitute copied BatchSet tree");
        const auto linked = p("linked-input.cel");
        std::filesystem::create_symlink(a, linked);
        const auto symlink_set = p("linked-input-set");
        recipe(symlink_set, {linked, b});
        failed = run(executable, {qpath(symlink_set), "-", "batch-set-run"});
        reject(failed);
        check(read_file(a) == bytes_a && read_file(b) == bytes_b,
              "input file symlink rejects before any file is modified");
        std::filesystem::create_symlink(a, raw_set / "orphan/escape");
        failed = run(executable, {qpath(raw_set), qpath(p("member-link-copy")), "batch-set-copy"});
        reject(failed);
        check(!std::filesystem::exists(p("member-link-copy")) && read_file(a) == bytes_a,
              "raw member symlink cannot escape tree snapshot or publish destination");
        std::filesystem::remove(raw_set / "orphan/escape");
        const auto sparse = p("sparse-set"), sparse_copy = p("sparse-copy");
        leaf(sparse / "pref.pff", root_fields(10001));
        success(executable, sparse, sparse_copy, "batch-set-copy");
        check(snapshot(sparse_copy) == snapshot(sparse), "raw copy preserves sparse list numbering and absent folders");
        const auto overflow = p("aggregate-overflow"), overflow_copy = p("overflow-copy");
        leaf(overflow / "pref.pff", root_fields());
        auto oversized = list_fields({});
        replace(oversized, "BatchListCount", word(INT32_MAX));
        leaf(overflow / "BatchList1" / "pref.pff", oversized);
        const auto original_tree = snapshot(overflow);
        failed = run(executable, {qpath(overflow), qpath(overflow_copy), "batch-set-copy"});
        reject(failed);
        check(snapshot(overflow) == original_tree && !std::filesystem::exists(overflow_copy),
              "aggregate count overflow rejects before item allocation and publication");
        const auto truncated = p("truncated-root");
        std::filesystem::create_directories(truncated);
        write_file_atomic(truncated / "pref.pff", Bytes{0, 13, 'B'});
        failed = run(executable, {qpath(truncated), qpath(p("truncated-copy")), "batch-set-copy"});
        reject(failed);
        check(read_file(truncated / "pref.pff") == Bytes({0, 13, 'B'}) && !std::filesystem::exists(p("truncated-copy")),
              "truncated native PFF leaf cannot replace destination");
        folder_contracts(executable, base, doc_a, doc_b);
        numbered_contracts(executable, base, doc_a, doc_b);
        folder_numbered_contracts(executable, base, doc_a, doc_b);
        folder_overwrite_contracts(executable, base, doc_a, doc_b);
        const auto help = run(executable, {"--help"});
        check(help.code == 0 && help.out.contains("batch-set-prefs") && help.out.contains("batch-set-copy") &&
                  help.out.contains("batch-set-run") && help.out.contains("--batch-list") &&
                  help.out.contains("--batch-input") && help.out.contains("--batch-folder") &&
                  help.out.contains("--batch-output") && help.out.contains("--batch-extension") &&
                  help.out.contains("--batch-prefix") && help.out.contains("--batch-number") &&
                  help.out.contains("--batch-number-kind"),
              "production help advertises actual BatchSet directory workflows");
#ifdef _WIN32
        // Clean only this test's owned tree through a native extended path.
        std::error_code cleanup;
        std::filesystem::remove_all(Path(L"\\\\?\\" + base.native()), cleanup);
        if (cleanup)
            throw std::system_error(cleanup, "Remove owned BatchSet CLI test directory");
        temporary.keep();
#endif
        std::cout << checks << " BatchSet process CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "BatchSet process CLI failed after " << checks << " checks (" << context << "): " << e.what()
                  << '\n';
        return 1;
    }
}
