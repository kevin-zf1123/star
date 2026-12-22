#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/batch_set_archive.hpp"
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
void folder(const Path& path) {
    std::filesystem::create_directories(path);
}
void put(const Path& path, const Bytes& bytes) {
    folder(path.parent_path());
    write_file_atomic(path, bytes);
}
Path source(const Path& path, int depth = 32) {
    auto document = make_document(2, 2, depth);
    document.trailing = {17, 34, 51};
    put(path, encode_cel(document));
    return path;
}
BatchSet recipe(const std::vector<Path>& files, const Path& path, std::int32_t output_kind = 0) {
    BatchSet set;
    set.open_folder = "";
    BatchInputItem input;
    input.source_kind = 0;
    for (const auto& file : files)
        input.files.push_back(file.string());
    BatchOutputItem output;
    output.source_kind = output_kind;
    output.layer_name = "L";
    output.path = path.string();
    output.number = 7;
    output.number_kind = 0;
    output.extension = "cel";
    output.cut_folder_name = "Shot";
    output.warn = 0;
    BatchList list;
    list.items = {{1, true, 1, 0, input}, {2, true, 1, 0, output}};
    set.lists = {{6, std::move(list)}};
    return set;
}
BatchOutputItem& output(BatchSet& set) {
    return std::get<BatchOutputItem>(set.lists[0].list->items.back().value);
}
BatchInputItem& input(BatchSet& set) {
    return std::get<BatchInputItem>(set.lists[0].list->items.front().value);
}
BatchSetRuntime catalog(bool found, std::vector<Path> paths) {
    BatchSetRuntime runtime;
    runtime.output_catalog.emplace();
    runtime.output_catalog->management_found = found;
    runtime.output_catalog->folders = std::move(paths);
    return runtime;
}
void saved(const BatchSetResult& result, const Path& expected, int depth = 32, bool dga = false) {
    check(result.completed && result.files.size() == 1 && result.files[0].saved &&
              result.files[0].output_path == expected,
          result.error.c_str());
    const auto document = decode_cel(read_file(expected));
    check(document.active_plane()->raster->depth == depth && document.dga == dga &&
              document.trailing == Bytes({17, 34, 51}),
          "actual routed CEL/DGA preserves depth and unrelated tail");
}
void management(const Path& path) {
    auto bytes = make_management_file();
    for (unsigned tag = 1; tag < 5; ++tag)
        set_management_integer(bytes, tag, tag == 1 ? 1280 : tag == 2 ? 960 : tag == 3 ? 144 : 24);
    for (unsigned tag = 5; tag < 9; ++tag)
        set_management_string(bytes, tag, "");
    put(path, bytes);
}
void routing(const Path& base) {
    const auto file = source(base / "input" / "Take.cel"), fallback = base / "fallback", a = base / "A" / "Shot",
               b = base / "B" / "Shot", lower = base / "C" / "shot";
    for (const auto& path : {fallback, a, b, lower})
        folder(path);
    struct Case {
        bool found;
        std::string cut;
        std::vector<Path> paths;
        Path target;
    };
    const auto original = read_file(file);
    const std::vector<Case> cases{{false, "Shot", {a}, fallback / "L0007.cel"},
                                  {true, "Shot", {a, b}, a / "Shot0007.cel"},
                                  {true, "Ghost", {}, fallback / "Ghost0007.cel"},
                                  {true, "Shot", {lower}, fallback / "Shot0007.cel"},
                                  {true, "", {a}, fallback / "0007.cel"}};
    for (const auto& test : cases) {
        auto set = recipe({file}, fallback);
        output(set).cut_folder_name = test.cut;
        const auto before = set;
        auto result = execute_batch_set_files(set, 0, catalog(test.found, test.paths));
        saved(result, test.target);
        check(set == before && read_file(file) == original, "routing leaves recipe and input bytes immutable");
        std::filesystem::remove(test.target);
    }
    auto mirror = recipe({file}, fallback, 1);
    auto& item = output(mirror);
    item.layer_name = "bad/ignored";
    item.number.reset();
    item.number_kind.reset();
    item.divide_flag = -7;
    item.extension = "DgA";
    saved(execute_batch_set_files(mirror, 0, catalog(true, {b, a})), b / "Take.DgA", 32, true);
    const auto root = base / "tree";
    source(root / "sub" / "Clip.DGA", 64);
    folder(root / "empty");
    auto tree = recipe({}, fallback, 1);
    input(tree).source_kind = 1;
    input(tree).folders = {root.string()};
    output(tree).extension = "DgA";
    output(tree).divide_flag = 1;
    saved(execute_batch_set_files(tree, 0, catalog(true, {a})), a / "sub" / "Clip.DgA", 64, true);
    check(std::filesystem::is_directory(a / "empty"), "catalog mirror retains Source1 relative and empty directories");
    auto frozen = recipe({file, file}, fallback);
    auto runtime = catalog(true, {a});
    runtime.file_completed = [&](std::size_t index, const Path&) {
        if (!index) {
            runtime.output_catalog.reset();
            put(a / "late.mng", Bytes{1});
        }
    };
    const auto result = execute_batch_set_files(frozen, 0, runtime);
    check(result.completed && result.files.size() == 2 && result.files[1].output_path == a / "Shot0008.cel" &&
              std::filesystem::exists(a / "late.mng"),
          "runtime catalog edits and new MNG after first save do not change frozen routing or trigger rescan");
    auto ignored = recipe({file}, base / "missing", 2);
    output(ignored).layer_name = "bad/ignored";
    output(ignored).extension = "invalid";
    output(ignored).divide_flag = 1;
    auto unused = catalog(true, {Path(std::string(4097, 'X'))});
    const auto overwritten = execute_batch_set_files(ignored, 0, unused);
    check(overwritten.completed && overwritten.files[0].output_path == file &&
              !std::filesystem::exists(base / "missing"),
          "Output2 bypasses all catalog and Divide routing");
}
void division(const Path& base) {
    const auto file = source(base / "input.cel", 64), out = base / "out";
    folder(out);
    auto set = recipe({file, file, file}, out);
    auto& item = output(set);
    item.number = -7;
    item.number_kind.reset();
    item.divide_flag = -1;
    item.extension = "DgA";
    auto result = execute_batch_set_files(set, 0, catalog(false, {}));
    const std::vector<std::string> literals{"L-0007_01.DgA", "L-0007_02.DgA", "L-0007_03.DgA"};
    check(result.completed && result.files.size() == 3, "Divide runs without NumberKind");
    for (std::size_t i = 0; i < literals.size(); ++i) {
        check(result.files[i].output_path == out / literals[i] && decode_cel(read_file(out / literals[i])).dga,
              "Divide uses literal negative-width names and fixed main Number");
    }
    const auto full = base / "ninety-nine";
    folder(full);
    auto ninety = recipe(std::vector<Path>(99, file), full);
    output(ninety).divide_flag = 1;
    result = execute_batch_set_files(ninety, 0, catalog(false, {}));
    check(result.completed && result.files.size() == 99 && result.files.front().output_path == full / "L0007_01.cel" &&
              result.files.back().output_path == full / "L0007_99.cel",
          "Divide traverses runtime subnumbers1 through99");
    const auto wrap = base / "wrap";
    folder(wrap);
    auto hundred = recipe(std::vector<Path>(100, file), wrap);
    output(hundred).divide_flag = 1;
    result = execute_batch_set_files(hundred, 0, catalog(false, {}));
    check(!result.completed && result.files.empty() && std::filesystem::is_empty(wrap) &&
              result.error.find("duplicate") != std::string::npos,
          "99-to1 wrap is preflighted as duplicate destination before any output");
    const auto roots = base / "roots";
    source(roots / "A" / "One.cel");
    source(roots / "B" / "Two.cel");
    const auto across = base / "across";
    folder(across);
    auto folders = recipe({}, across);
    input(folders).source_kind = 1;
    input(folders).folders = {(roots / "A").string(), (roots / "B").string()};
    output(folders).divide_flag = 1;
    result = execute_batch_set_files(folders, 0, catalog(false, {}));
    check(result.completed && result.files[0].output_path == across / "L0007_01.cel" &&
              result.files[1].output_path == across / "L0007_02.cel",
          "Divide subnumber is shared across ordered Source1 roots");
}
void discovery_and_failures(const Path& base) {
    const auto file = source(base / "input.cel"), out = base / "out", shot = out / "Shot";
    folder(shot);
    management(out / "catalog.mng");
    put(shot / "cfinfo.cf6", encode_cel_folder_metadata({}));
    put(shot / "A001.tga", Bytes{1});
    auto set = recipe({file}, out);
    BatchSetRuntime runtime;
    runtime.catalog_options.image_extensions = {"tga"};
    saved(execute_batch_set_files(set, 0, runtime), shot / "Shot0007.cel");
    const auto cf6 = decode_cel_folder_metadata(read_file(shot / "cfinfo.cf6"));
    check(cf6.records.size() == 1 && cf6.records[0].filename == ascii("A001.tga"),
          "setup closes pending CF06; per-file CEL save does not refresh it again");
    const auto late = base / "late", late_shot = late / "Shot";
    folder(late_shot);
    management(late / "catalog.mng");
    put(late_shot / "cfinfo.cf6", encode_cel_folder_metadata({}));
    put(late_shot / "A001.tga", Bytes{1});
    const auto broken = base / "broken.cel";
    put(broken, Bytes{1, 2, 3});
    auto partial = recipe({file, broken}, late);
    auto result = execute_batch_set_files(partial, 0, runtime);
    check(!result.completed && result.files.size() == 2 && result.files[0].saved && !result.files[1].saved &&
              std::filesystem::exists(late_shot / "Shot0007.cel") &&
              !std::filesystem::exists(late_shot / "Shot0008.cel") &&
              decode_cel_folder_metadata(read_file(late_shot / "cfinfo.cf6")).records.size() == 1,
          "late decode failure retains prior routed CEL and setup CF06 effects");
    const auto empty = base / "empty";
    folder(empty);
    management(empty / "catalog.mng");
    auto no_folders = recipe({file}, empty);
    output(no_folders).cut_folder_name = "Ghost";
    saved(execute_batch_set_files(no_folders, 0, {}), empty / "Ghost0007.cel");
    const auto safe = base / "safe";
    folder(safe);
    auto bound = recipe({file}, safe);
    auto bad = catalog(true, {Path(std::string("bad\0file", 8))});
    result = execute_batch_set_files(bound, 0, bad);
    check(!result.completed && result.files.empty() && std::filesystem::is_empty(safe),
          "invalid catalog path rejects before output");
    bad.output_catalog->management_found = false;
    saved(execute_batch_set_files(bound, 0, bad), safe / "L0007.cel");
    const auto cancelled = base / "cancelled";
    folder(cancelled);
    auto stop_recipe = recipe({file, file}, cancelled);
    auto stop_runtime = catalog(true, {});
    std::stop_source stop;
    stop_runtime.file_completed = [&](std::size_t, const Path&) { stop.request_stop(); };
    result = execute_batch_set_files(stop_recipe, 0, stop_runtime, stop.get_token());
    check(result.cancelled && result.files.size() == 1 && result.files[0].saved &&
              std::filesystem::exists(cancelled / "Shot0007.cel"),
          "catalog prefix and prior publication survive cancellation after Save");
}
void comparator_snapshots(const Path& base) {
    const auto file = source(base / "input.cel");
    for (bool destroy : {false, true}) {
        const auto out = base / (destroy ? "destroy" : "replace");
        folder(out / "Shot");
        folder(out / "Other");
        management(out / "catalog.mng");
        auto set = recipe({file}, out);
        std::optional<BatchSetRuntime> runtime{std::in_place};
        int original{}, replacement{}, comparisons{};
        runtime->file_completed = [&](std::size_t, const Path&) { ++original; };
        runtime->catalog_options.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
            ++comparisons;
            if (destroy)
                runtime.reset();
            else
                runtime->file_completed = [&](std::size_t, const Path&) { ++replacement; };
            return {};
        };
        saved(execute_batch_set_files(set, 0, *runtime), out / "Shot" / "Shot0007.cel");
        check(comparisons && original == 1 && replacement == 0,
              "catalog comparator cannot replace frozen execution handles or invalidate their owner");
    }
    const auto out = base / "edited";
    folder(out / "Shot");
    folder(out / "Other");
    management(out / "catalog.mng");
    auto set = recipe({file}, out);
    BatchSetRuntime runtime;
    runtime.catalog_options.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
        output(set).number = 99;
        return {};
    };
    const auto result = execute_batch_set_files(set, 0, runtime);
    check(result.stale && result.files.empty() && !std::filesystem::exists(out / "Shot" / "Shot0007.cel") &&
              !std::filesystem::exists(out / "Shot" / "Shot0099.cel"),
          "comparator edit of the original recipe stops CEL publication after catalog setup");
    auto large = recipe({}, base / "unused", 2);
    BatchList unused;
    unused.name = std::string(16384, 'X');
    large.lists.resize(8193, {6, unused});
    const auto no_files = execute_batch_set_files(large, 0, {});
    check(no_files.completed && no_files.files.empty(), "a large unused catalog does not prevent an empty run");
}
void cli(const std::string& executable, const Path& base) {
    const auto q = [](const Path& path) { return std::string(path.string()); };
    const auto run = [&](const test_cli::Arguments& args, bool success = true) {
        const auto process = test_cli::invoke(executable, args);
        check((process.code == 0) == success, process.error.c_str());
        if (!success) {
            check(!process.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(process.out);
    };
    const auto file = source(base / "Take.cel"), out = base / "out", set = base / "set";
    folder(out / "Shot");
    management(out / "catalog.mng");
    run({"-", q(set), "batch-set-prefs", "--batch-input", q(file), "--batch-output", q(out), "--batch-prefix", "L",
         "--batch-number", "7", "--batch-divide", "-1", "--batch-cut-folder", "Shot"});
    const auto status = run({q(set), "-", "batch-set-run"});
    check(status["completed"].get<bool>() && status["saved_files"].get<int>() == 1 &&
              std::filesystem::exists(out / "Shot" / "Shot0007_01.cel"),
          "production raw CLI discovers catalog and executes Divide without NumberKind");
    const auto mirror = base / "mirror", mirror_set = base / "mirror-set";
    folder(mirror);
    run({"-", q(mirror_set), "batch-set-prefs", "--batch-input", q(file), "--batch-output", q(mirror),
         "--batch-extension", "DgA", "--batch-divide", "1"});
    run({q(mirror_set), "-", "batch-set-run"});
    check(decode_cel(read_file(mirror / "Take.DgA")).dga,
          "production Source0 mirror ignores Divide and replaces extension");
    const auto empty = base / "empty-prefix", empty_set = base / "empty-set";
    folder(empty);
    run({"-", q(empty_set), "batch-set-prefs", "--batch-input", q(file), "--batch-output", q(empty), "--batch-prefix",
         "", "--batch-number", "7", "--batch-number-kind", "0"});
    run({q(empty_set), "-", "batch-set-run"});
    check(std::filesystem::exists(empty / "0007.cel"), "empty shell prefix roundtrips through PFF and executes");
    const auto chosen = base / "chosen", middle = base / "middle", native_root = base / "native";
    folder(chosen / "Choice");
    folder(middle / "Wrong");
    management(chosen / "catalog.mng");
    management(middle / "catalog.mng");
    auto native = recipe({file}, chosen);
    auto ignored = output(native);
    ignored.path = middle.string();
    ignored.common.selected = 0;
    auto& list = *native.lists[0].list;
    list.items.insert(list.items.begin() + 1, {999, false, 0, 0, {}});
    list.items.insert(list.items.begin() + 2, {2, true, 1, 0, ignored});
    output(native).cut_folder_name = "stored-unmatched";
    output(native).extension = "DgA";
    native.lists.insert(native.lists.begin(), {6, std::nullopt});
    save_native_batch_set_preferences(native_root, native);
    const auto native_status = run({q(native_root), "-", "batch-set-run-native", "--batch-list", "0"});
    check(native_status["completed"].get<bool>() && std::filesystem::exists(chosen / "Choice" / "Choice0007.DgA") &&
              !std::filesystem::exists(middle / "Wrong" / "Wrong0007.cel"),
          "native CLI uses environment normalization and exact compacted list/last-Output catalog indices");
#ifndef _WIN32
    for (bool ancestor : {false, true}) {
        const auto test = base / (ancestor ? "linked-ancestor" : "linked-root"), real = test / "real",
                   out = real / "out", link = test / "link", prefs = test / "prefs";
        folder(out / "Shot");
        management(out / "catalog.mng");
        const auto mng = read_file(out / "catalog.mng");
        std::filesystem::create_directory_symlink(ancestor ? real : out, link);
        auto linked = recipe({file}, ancestor ? link / "out" : link);
        save_native_batch_set_preferences(prefs, linked);
        NativeBatchSetEnvironment environment;
        bool rejected{};
        try {
            load_native_batch_set_environment(prefs, environment);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && !std::filesystem::exists(out / "Shot" / "cfinfo.cf6"),
              "native environment rejects caller directory links before catalog CF06 creation");
        run({q(prefs), "-", "batch-set-run-native"}, false);
        run({q(prefs), "-", "batch-set-resolve-native", "--batch-documents", q(real)}, false);
        check(!std::filesystem::exists(out / "Shot" / "cfinfo.cf6") &&
                  !std::filesystem::exists(out / "Shot" / "Shot0007.cel") && read_file(out / "catalog.mng") == mng,
              "native run and resolve reject root and ancestor symlinks without modifying their referent");
    }
#endif
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const Path base = temp.path();
        routing(base / "routing");
        division(base / "division");
        discovery_and_failures(base / "discovery");
        comparator_snapshots(base / "snapshots");
        if (argc > 1)
            cli(test_cli::executable(argv[1]), base / "cli");
        std::cout << checks << " BatchSet catalog execution checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
