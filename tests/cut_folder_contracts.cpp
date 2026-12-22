#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder.hpp"
#include "retas/batch_set_archive.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <iostream>
#ifndef _WIN32
#include <sys/stat.h>
#endif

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
    bool caught{};
    try {
        action();
    } catch (const E&) {
        caught = true;
    }
    check(caught, why);
}
Bytes txt(std::string_view text) {
    return {text.begin(), text.end()};
}
void u32(Bytes& out, std::uint32_t value, bool little) {
    for (unsigned i = 0; i < 4; ++i)
        out.push_back(std::uint8_t(value >> (little ? i * 8 : (3 - i) * 8)));
}
Bytes integer(std::uint32_t value) {
    Bytes out;
    u32(out, value, false);
    return out;
}
using Fields = std::vector<std::pair<std::string, Bytes>>;
Bytes pff(const Fields& fields) {
    Bytes out;
    for (const auto& [name, value] : fields) {
        out.push_back(std::uint8_t(name.size() >> 8));
        out.push_back(std::uint8_t(name.size()));
        out.insert(out.end(), name.begin(), name.end());
        out.push_back(std::uint8_t(value.size() >> 8));
        out.push_back(std::uint8_t(value.size()));
        out.insert(out.end(), value.begin(), value.end());
    }
    return out;
}
// Independent LE framing, including a malformed unused tail after all tags.
Bytes mng() {
    Bytes out;
    for (const auto& [tag, value] : std::vector<std::pair<std::uint32_t, Bytes>>{{3, txt("72")},
                                                                                 {1, txt("+640px")},
                                                                                 {2, txt("480")},
                                                                                 {5, {'A', 0, 0xff}},
                                                                                 {6, txt("1")},
                                                                                 {8, {0xff}},
                                                                                 {7, txt("7")},
                                                                                 {4, txt("24fps")}}) {
        u32(out, tag, true);
        u32(out, std::uint32_t(value.size()), true);
        out.insert(out.end(), value.begin(), value.end());
    }
    out.push_back(0xff);
    return out;
}
void write(const Path& path, const Bytes& bytes) {
    std::filesystem::create_directories(path.parent_path());
    write_file_atomic(path, bytes);
}
void dir(const Path& path) {
    std::filesystem::create_directories(path);
}
Path leaf(const Path& root, std::string_view relative = "") {
    return root / "BatchSet" / relative / "pref.pff";
}
std::vector<std::string> basenames(const MngCutFolder& root) {
    std::vector<std::string> out;
    for (const auto& folder : root.folders)
        out.push_back(folder.path.filename().string());
    return out;
}
void metadata() {
    check(decode_mng_cut_folder_info(mng()) ==
              MngCutFolderInfo{640, 480, 72, 24, "A", "1", std::string(1, char(0xff)), "7"},
          "MNG typed metadata uses decimal prefix,first NUL,5/6/8/7 order and ignores unreachable tail");
    rejects<FormatError>([] { decode_mng_cut_folder_info({}); },
                         "missing required tags reject native uninitialized-local cases");
    auto changed = mng();
    changed[8] = 'x';
    rejects<FormatError>([&] { decode_mng_cut_folder_info(changed); }, "nonnumeric required field rejects");
    Bytes first;
    u32(first, 1, true);
    u32(first, 2, true);
    first.insert(first.end(), {'4', '2'});
    const auto rest = mng();
    first.insert(first.end(), rest.begin(), rest.end());
    check(decode_mng_cut_folder_info(first).width == 42,
          "first duplicate tag wins without requiring tag0 or sorted tags");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { decode_mng_cut_folder_info(mng(), stop.get_token()); }, "cancelled metadata load rejects");
}
void sorting(const Path& root) {
    write(root / "one.MNG", mng());
    for (const char* name : {"Z2", "Z10", "Alpha", "Inbetween", "Key Animation", "BG", "Layout", "-Key", ".hidden"})
        dir(root / name);
    std::filesystem::create_directory_symlink(root / "Layout", root / "Alias");
    MngCatalogOptions fallback;
    fallback.compare_paths = [](const auto&, const auto&) -> std::optional<int> { return {}; };
    auto loaded = open_mng_cut_folder(root / "one.MNG", fallback);
    check(loaded.management_path == root / "one.MNG" && loaded.archive_path == root / "one.mn6",
          "MNG sets same-stem lower mn6 companion path");
    check(basenames(loaded) ==
              std::vector<std::string>{"Layout", "BG", "Key Animation", "Inbetween", "Alpha", "Z10", "Z2"},
          "reserved exact-case ranks precede ASCII CompareNoCase lexical order without natural numbers");
    check(loaded.folders[0].flags == 0x2009 && loaded.folders[1].flags == 0x200a && loaded.folders[4].flags == 0x2008,
          "outer Layout/BG flags are exact case and preserve2008 base");
    check(!std::filesystem::exists(root / "-Key/cfinfo.cf6") && !std::filesystem::exists(root / ".hidden/cfinfo.cf6"),
          "excluded -Key and hidden directories have no admission side effect");
    for (const auto& child : loaded.folders)
        check(std::filesystem::exists(child.path / "cfinfo.cf6"), "new MNG child publishes CF06 during Open");
    loaded.close();
    MngCatalogOptions reverse;
    std::size_t calls{};
    reverse.compare_paths = [&](const Path& a, const Path& b) -> std::optional<int> {
        ++calls;
        return a.filename().string() > b.filename().string() ? -1 : a.filename() == b.filename() ? 0 : 1;
    };
    auto host = open_mng_cut_folder(root / "one.MNG", reverse);
    check(calls && basenames(host) ==
                       std::vector<std::string>{"Layout", "BG", "Key Animation", "Inbetween", "Z2", "Z10", "Alpha"},
          "host comparator applies only after reserved ranks");
    host.close();
    MngCatalogOptions replace;
    std::size_t replacements{};
    replace.compare_paths = [&replace, &replacements,
                             payload = std::vector<char>(4096, 'x')](const Path&, const Path&) -> std::optional<int> {
        replace.compare_paths = {};
        check(payload.front() == 'x', "frozen comparator owns captures after original function replacement");
        ++replacements;
        return {};
    };
    auto frozen = open_mng_cut_folder(root / "one.MNG", replace);
    check(replacements && basenames(frozen) == basenames(loaded),
          "comparator self-replacement leaves frozen fallback order valid");
    frozen.close();
    const auto cf = root / "Z2/cfinfo.cf6";
    const auto old = read_file(cf);
    write(root / "Z2/A001.cel", encode_cel(make_document(2, 2, 32)));
    auto pending = open_mng_cut_folder(root / "one.MNG");
    check(read_file(cf) == old && std::any_of(pending.folders.begin(), pending.folders.end(),
                                              [](const auto& child) { return child.owner.dirty(); }),
          "MNG Open retains dirty existing child writes until explicit root Close");
    pending.close();
    check(decode_cel_folder_metadata(read_file(cf)).records.size() == 1,
          "MNG Close publishes refreshed child through real CF06 writer");
    write(root / "two.mng", mng());
    const auto catalog = scan_mng_output_catalog(root);
    check(catalog.management_found && catalog.folders.size() == 14 &&
              std::equal(catalog.folders.begin(), catalog.folders.begin() + 7, catalog.folders.begin() + 7),
          "each MNG appends its independently sorted paths without cross-root deduplication");
    check(!scan_mng_output_catalog(root / "one.MNG").management_found &&
              scan_mng_output_catalog(root / "missing").folders.empty(),
          "regular file or nonexistent scan path yields an empty catalog");
    const auto case_root = root / "case";
    write(case_root / "one.mng", mng());
    dir(case_root / "layout");
    dir(case_root / "BG");
    auto lower_case = open_mng_cut_folder(case_root / "one.mng");
    check(basenames(lower_case) == std::vector<std::string>{"BG", "layout"} && lower_case.folders[1].flags == 0x2008,
          "lowercase layout is an ordinary role when no prior case alias was admitted");
    lower_case.close();
    dir(case_root / "A");
    dir(case_root / "a");
    auto unique = open_mng_cut_folder(case_root / "one.mng");
    check(unique.folders.size() == 3, "each MNG admits at most one successful path per case-insensitive identity");
    unique.close();
}
void nested_and_failures(const Path& root) {
    write(root / "one.mng", mng());
    dir(root / "Parent/Layout/Third");
    dir(root / "Parent/BG");
    dir(root / "Parent/-Key");
    dir(root / "OnlyHidden/.inner");
    dir(root / "Broken/Inner");
    write(root / "Broken/Inner/cfinfo.cf6", {'b', 'a', 'd'});
    auto loaded = open_mng_cut_folder(root / "one.mng");
    check(basenames(loaded) == std::vector<std::string>{"Layout", "BG", "-Key", "OnlyHidden"},
          "visible inner folders replace outer;hidden-only inner scan falls back to outer");
    check(loaded.folders[0].flags == 0x2019 && loaded.folders[1].flags == 0x201a && loaded.folders[2].flags == 0x2018 &&
              loaded.folders[3].flags == 0x2008,
          "nested2018 role flags and direct2008 flags are retained");
    check(loaded.rejected_folders.size() == 1 && loaded.rejected_folders[0].path == root / "Broken/Inner" &&
              !std::filesystem::exists(root / "Broken/cfinfo.cf6"),
          "failed inner Open is reported and still suppresses outer fallback");
    check(!std::filesystem::exists(root / "Parent/cfinfo.cf6") &&
              !std::filesystem::exists(root / "Parent/Layout/Third/cfinfo.cf6"),
          "MNG expands exactly two levels");
    loaded.close();
    const auto empty = root / "all-failed";
    write(empty / "one.mng", mng());
    write(empty / "Outer/Inner/cfinfo.cf6", {'x'});
    const auto failed = scan_mng_output_catalog(empty);
    check(failed.management_found && failed.folders.empty() && failed.rejected_folders.size() == 1,
          "management-found flag remains true when every child fails to open");
    const auto bounded = root / "bounded";
    write(bounded / "one.mng", mng());
    dir(bounded / "Child");
    CelFolderBudget work;
    work.work = UINT64_MAX;
    rejects<std::length_error>([&] { scan_mng_output_catalog(bounded, {}, work); },
                               "shared exhausted work counter rejects before further traversal");
    CelFolderBudget memory;
    memory.allocation_bytes = std::uint64_t(PTRDIFF_MAX) - 1;
    rejects<std::length_error>([&] { open_mng_cut_folder(bounded / "one.mng", {}, memory); },
                               "shared exhausted allocation counter rejects before MNG bulk read");
    check(!std::filesystem::exists(bounded / "Child/cfinfo.cf6"), "budget rejection retains absent child metadata");
    MngCatalogOptions invalid;
    invalid.image_extensions = {".png"};
    rejects<std::invalid_argument>([&] { scan_mng_output_catalog(bounded, invalid); },
                                   "invalid registry extension rejects before child creation");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { scan_mng_output_catalog(bounded, {}, stop.get_token()); },
            "cancelled catalog scan rejects before child creation");
    std::filesystem::create_symlink("one.mng", bounded / "alias.mng");
    rejects<std::invalid_argument>([&] { open_mng_cut_folder(bounded / "alias.mng"); },
                                   "explicit MNG metadata symlink rejects");
}
struct EnvironmentFixture {
    Path preferences, documents, full, empty, plain, regular;
};
EnvironmentFixture environment_fixture(const Path& root) {
    EnvironmentFixture f{root / "prefs", root / "Documents", root / "full",
                         root / "empty", root / "plain",     root / "regular"};
    write(f.documents / "doc.mng", mng());
    dir(f.documents / "DoNotScan");
    write(f.full / "full.mng", mng());
    dir(f.full / "A001.cel");
    dir(f.full / "Z2");
    write(f.empty / "empty.mng", mng());
    dir(f.plain / "NoMng");
    write(f.regular, {'x'});
    write(leaf(f.preferences), pff({{"BatchSetCount", integer(1)}, {"BatchListKind1", integer(6)}}));
    Fields list{{"BatchListCount", integer(7)}};
    for (int i = 1; i <= 7; ++i)
        list.push_back({"BatchItemKind" + std::to_string(i), integer(2)});
    write(leaf(f.preferences, "BatchList1"), pff(list));
    const std::vector<std::optional<std::string>> paths{
        {}, " ", (root / "absent").string(), f.regular.string(), f.plain.string(), f.empty.string(), f.full.string()};
    for (std::size_t i = 0; i < paths.size(); ++i) {
        Fields fields{{"SourceKind", integer(2)}, {"DivideFlag", integer(1)}, {"CutFolderName", txt("old.cel")}};
        if (paths[i])
            fields.push_back({"Path", txt(*paths[i])});
        write(leaf(f.preferences, "BatchList1/BatchItem" + std::to_string(i + 1)), pff(fields));
    }
    return f;
}
NativeBatchSetDefaults defaults(const EnvironmentFixture& f) {
    NativeBatchSetDefaults d;
    d.open_folder = "";
    d.layer_name = "P";
    d.output_path = f.full.string();
    d.number_kind = 0;
    d.number = 1;
    return d;
}
void environment(const EnvironmentFixture& f) {
    const auto constructor = defaults(f);
    const auto plain = load_native_batch_set_preferences(f.preferences, constructor);
    check(std::get<BatchOutputItem>(plain.lists[0].list->items[0].value).path == f.full.string() &&
              !std::filesystem::exists(f.full / "A001.cel/cfinfo.cf6"),
          "plain native field projection retains constructor Path without ambient side effects");
    NativeBatchSetEnvironment host;
    host.documents_directory = f.documents;
    const auto result = load_native_batch_set_environment(f.preferences, host, constructor);
    check(result.outputs.size() == 7 && result.set.lists[0].list->items.size() == 7,
          "environment loader keeps actual collection and one runtime state per Output");
    for (std::size_t i = 0; i < 7; ++i) {
        const auto& state = result.outputs[i];
        const auto& p = std::get<BatchOutputItem>(result.set.lists[0].list->items[i].value);
        check(state.list == 0 && state.item == i, "runtime catalog binds compacted Output indices");
        if (i < 3)
            check(state.used_documents && p.path == f.documents.string() && !state.catalog.management_found,
                  "missing,space and nonexistent stored Path use Documents regardless of constructor Path");
    }
    check(!std::filesystem::exists(f.documents / "DoNotScan/cfinfo.cf6"),
          "Documents fallback does not run another catalog scan");
    for (std::size_t i : {3u, 4u, 5u}) {
        const auto& p = std::get<BatchOutputItem>(result.set.lists[0].list->items[i].value);
        check(!result.outputs[i].used_documents && p.cut_folder_name == "old.cel" &&
                  result.outputs[i].catalog.folders.empty(),
              "existing regular file,plain directory and empty MNG retain loaded cut name on zero catalog");
    }
    check(result.outputs[5].catalog.management_found && !result.outputs[4].catalog.management_found &&
              !result.outputs[3].catalog.management_found,
          "management-found distinguishes zero-entry MNG from noncatalog/file paths");
    const auto& p = std::get<BatchOutputItem>(result.set.lists[0].list->items[6].value);
    check(p.path == f.full.string() && p.cut_folder_name == "A001.cel" &&
              result.outputs[6].catalog.folders.size() == 2 && std::filesystem::exists(f.full / "A001.cel/cfinfo.cf6"),
          "SourceKind2/Divide1 still scan;first folder basename including extension replaces CutFolderName");
    auto invalid = host;
    invalid.documents_directory = "relative";
    rejects<std::invalid_argument>([&] { load_native_batch_set_environment(f.preferences, invalid, constructor); },
                                   "Documents fallback requires an explicit absolute host path");
}
void snapshots(const Path& root) {
    const auto f = environment_fixture(root);
    write(leaf(f.preferences, "BatchList1/BatchItem1"), pff({{"Path", txt(f.full.string())}}));
    std::optional<Path> source = f.preferences;
    std::optional<NativeBatchSetDefaults> constructor = defaults(f);
    std::optional<NativeBatchSetEnvironment> host = NativeBatchSetEnvironment{};
    host->documents_directory = f.documents;
    std::size_t calls{};
    host->catalog.compare_paths = [&source, &constructor, &host, &calls, payload = std::vector<char>(4096, 'x')](
                                      const Path&, const Path&) -> std::optional<int> {
        source.reset();
        constructor.reset();
        host.reset();
        check(payload.front() == 'x', "environment owns comparator closure after caller destroys original inputs");
        ++calls;
        return {};
    };
    const auto loaded = load_native_batch_set_environment(*source, *host, *constructor);
    check(calls && loaded.outputs.size() == 7 && loaded.outputs[1].used_documents &&
              std::get<BatchOutputItem>(loaded.set.lists[0].list->items[1].value).path == f.documents.string(),
          "later Output uses frozen root,defaults and Documents after callback destroys all original owners");
}
void special_files(const Path& root) {
#ifndef _WIN32
    dir(root);
    const auto fifo = root / "pipe.mng";
    check(::mkfifo(fifo.c_str(), 0600) == 0, "create metadata FIFO fixture");
    rejects<std::runtime_error>([&] { open_mng_cut_folder(fifo); },
                                "explicit MNG FIFO rejects before blocking stream open");
    const auto child = root / "Child";
    dir(child);
    check(::mkfifo((child / "cfinfo.cf6").c_str(), 0600) == 0, "create child metadata FIFO fixture");
    write(root / "one.mng", mng());
    auto loaded = open_mng_cut_folder(root / "one.mng");
    check(loaded.folders.empty() && loaded.rejected_folders.size() == 1,
          "special CF06 metadata records rejected child without blocking");
    std::filesystem::remove(child / "cfinfo.cf6");
    auto folder = CelFolder::open(child);
    folder.close();
    write(child / "A001.cel", encode_cel(make_document(2, 2, 32)));
    auto pending = CelFolder::open(child);
    std::filesystem::remove(child / "cfinfo.cf6");
    check(::mkfifo((child / "cfinfo.cf6").c_str(), 0600) == 0, "replace dirty target with FIFO fixture");
    rejects<std::runtime_error>([&] { pending.close(); }, "Close rejects special metadata target");
    check(pending.dirty() && std::filesystem::is_fifo(std::filesystem::symlink_status(child / "cfinfo.cf6")),
          "failed Close retains FIFO and dirty model");
    std::filesystem::remove(child / "cfinfo.cf6");
    pending.close();
    check(!pending.dirty() && std::filesystem::is_regular_file(child / "cfinfo.cf6"),
          "Close retries after special target removal");
#endif
}
void close_and_budget(const Path& root) {
    const auto partial = root / "partial";
    write(partial / "one.mng", mng());
    const auto baseline = encode_cel_folder_metadata({});
    for (const char* name : {"A", "Z"}) {
        write(partial / name / "cfinfo.cf6", baseline);
        write(partial / name / "A001.cel", encode_cel(make_document(2, 2, 32)));
    }
    auto pending = open_mng_cut_folder(partial / "one.mng");
    std::filesystem::remove(partial / "Z/cfinfo.cf6");
    dir(partial / "Z/cfinfo.cf6");
    rejects<std::runtime_error>([&] { pending.close(); }, "later child Close failure propagates");
    check(decode_cel_folder_metadata(read_file(partial / "A/cfinfo.cf6")).records.size() == 1 &&
              !pending.folders[0].owner.dirty() && pending.folders[1].owner.dirty() &&
              std::filesystem::is_directory(partial / "Z/cfinfo.cf6"),
          "failed root Close retains completed first child and pending second child without replacing special target");
    std::filesystem::remove(partial / "Z/cfinfo.cf6");
    pending.close();
    check(!pending.folders[1].owner.dirty() &&
              decode_cel_folder_metadata(read_file(partial / "Z/cfinfo.cf6")).records.size() == 1,
          "root Close retries remaining child after target repair");
    const auto budget_root = root / "budget";
    write(budget_root / "one.mng", mng());
    CelFolderMetadata costly;
    costly.records.push_back({txt("a"), Bytes(7000, '\r'), 0, {}});
    const auto wire = encode_cel_folder_metadata(costly);
    for (const char* name : {"A", "B"}) {
        write(budget_root / name / "a", {});
        write(budget_root / name / "cfinfo.cf6", wire);
    }
    auto pair = open_mng_cut_folder(budget_root / "one.mng");
    check(pair.folders.size() == 2, "two native CR-heavy children fit shared conversion budget");
    pair.close();
    write(budget_root / "C/a", {});
    write(budget_root / "C/cfinfo.cf6", wire);
    auto all = open_mng_cut_folder(budget_root / "one.mng");
    check(all.folders.size() == 3, "opening three large CR strings retains every child");
    for (const auto& folder : all.folders)
        check(folder.owner.index().entries.at(0).number.size() == 2 * 6999,
              "each native CR sequence expands independently");
    all.close();
}
void cli(const EnvironmentFixture& f, const std::string& executable) {
    const auto q = [](const Path& path) { return std::string(path.string()); };
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto child = test_cli::invoke(executable, args);
        const auto error = child.error;
        check((child.code == 0) == success, error.c_str());
        if (!success) {
            check(!child.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(child.out);
    };
    const auto catalog = run({q(f.full), "-", "mng-catalog"});
    check(catalog["management_found"].get<bool>() && catalog["folders"].size() == 2,
          "actual CLI discovers MNG catalog and writes child metadata");
    const auto resolved = run({q(f.preferences), "-", "batch-set-resolve-native", "--batch-documents", q(f.documents)});
    check(resolved["outputs"].size() == 7 && resolved["outputs"][0]["used_documents"].get<bool>() &&
              resolved["outputs"][6]["cut_folder_name"] == "A001.cel",
          "actual CLI resolves complete native collection and exposes runtime catalog state");
    const auto target = f.preferences.parent_path() / "saved";
    run({q(f.preferences), q(target), "batch-set-resolve-native", "--batch-documents", q(f.documents),
         "--batch-open-folder", "", "--batch-prefix", "P", "--batch-number", "1", "--batch-number-kind", "0"});
    const auto records = decode_preference_archive(read_file(leaf(target, "BatchList1/BatchItem7")));
    check(records[44].label == txt("Path") && records[44].payload == txt(f.full.string()) &&
              records[49].label == txt("CutFolderName") && records[49].payload == txt("A001.cel"),
          "resolved CLI saves normalized native fields through actual leaf Close");
    run({q(f.preferences), "-", "batch-set-resolve-native"}, false);
    run({q(f.full), q(target), "mng-catalog"}, false);
    run({q(f.full), "-", "mng-catalog", "--cf6-image-extension", ".png"}, false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temporary;
        const Path root = temporary.path();
        metadata();
        sorting(root / "sorting");
        nested_and_failures(root / "nested");
        const auto f = environment_fixture(root / "environment");
        environment(f);
        snapshots(root / "snapshots");
        special_files(root / "special");
        close_and_budget(root / "close-and-budget");
        if (argc > 1)
            cli(f, test_cli::executable(argv[1]));
        std::cout << checks << " CutFolder checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
