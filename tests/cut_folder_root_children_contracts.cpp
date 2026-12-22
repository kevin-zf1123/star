#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/document.hpp"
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
    bool caught{};
    try {
        action();
    } catch (const E&) {
        caught = true;
    }
    check(caught, why);
}
MngCatalogOptions options() {
    MngCatalogOptions out;
    out.image_extensions = {"tga"};
    return out;
}
CutFolderRootLoadSettings settings() {
    CutFolderRootLoadSettings out;
    out.model_root = "C:\\CUT";
    for (std::size_t i = 0; i < 9; ++i)
        out.category_names[i] = ascii("Label" + std::to_string(i));
    return out;
}
CutFolderRoot root(const Path& directory, std::uint16_t kind = 1) {
    std::filesystem::create_directories(directory);
    const auto path = directory / "cut.mn6";
    write_file_atomic(path, encode_mn6_archive(make_mn6_archive(kind, {})));
    return CutFolderRoot::load(path, settings());
}
void folder(const Path& path, bool existing = false) {
    std::filesystem::create_directories(path);
    if (existing)
        write_file_atomic(path / "cfinfo.cf6", encode_cel_folder_metadata({}));
}
void image(const Path& directory, const char* name = "A001.tga") {
    write_file_atomic(directory / name, ascii("extension admission, no decoder probe"));
}
std::vector<std::string> names(const CutFolderRoot& root, std::uint32_t mask = 0) {
    std::vector<std::string> out;
    for (const auto& view : root.child_folders(mask))
        out.push_back(view.path.filename().string());
    return out;
}
const CelFolder* find(const CutFolderRoot& root, const Path& path) {
    for (const auto& view : root.child_folders())
        if (view.path == path)
            return &view.owner;
    throw std::runtime_error("Missing expected child");
}
void roles_and_reuse(const Path& directory) {
    auto value = root(directory);
    folder(directory / "Layout");
    folder(directory / "BG" / "ignored-inner");
    folder(directory / "Key Animation" / "B");
    folder(directory / "Key Animation" / "A");
    folder(directory / "Inbetween" / "I");
    folder(directory / "Other");
    folder(directory / ".hidden");
    image(directory / "Layout");
    check(value.child_folders().empty() && !std::filesystem::exists(directory / "Layout" / "cfinfo.cf6"),
          "load leaves caches and child metadata untouched");
    value.expand_children(0x100, options());
    check(value.child_folders().empty(), "nonzero low16 mask without low role bits selects none");
    value.expand_children(0x10000, options());
    check(names(value) == std::vector<std::string>{"Layout", "A", "B", "I", "BG"},
          "independent role/group order and ASCII child sorting");
    check(value.child_count() == 5 && value.child_count(4) == 2 && value.child_count(0x10) == 0,
          "child count follows masks without snapshot allocation");
    const auto views = value.child_folders();
    check(views.size() == 5 && views[0].flags == 0x1001 && views[1].flags == 0x1004 && views[3].flags == 0x1008 &&
              views[4].flags == 0x1002,
          "independent literal kind1 flags");
    check(std::filesystem::exists(directory / "BG" / "cfinfo.cf6") &&
              !std::filesystem::exists(directory / "BG" / "ignored-inner" / "cfinfo.cf6") &&
              !std::filesystem::exists(directory / "Key Animation" / "cfinfo.cf6") &&
              !std::filesystem::exists(directory / "Other" / "cfinfo.cf6"),
          "Layout/BG open directly, animation containers only open inner folders");
    const auto* layout = &views[0].owner;
    check(layout->index().entries.size() == 1, "first Open creates and indexes registered image");
    image(directory / "Layout", "A002.tga");
    write_file_atomic(directory / "Layout" / "cfinfo.cf6", ascii("corrupt since initial Open"));
    value.expand_children(1, options());
    check(find(value, directory / "Layout") == layout && layout->index().entries.size() == 1,
          "cache hit preserves heap identity and never reopens or rescans existing child");
    value.clear_children(0x10);
    check(value.child_folders().size() == 5, "clear obeys low16 role mask");
    value.clear_children(1);
    check(value.child_folders(1).empty() && value.child_folders(4).size() == 2, "clear removes only selected role");
    value.expand_children(1, options());
    check(value.child_folders(1).empty() && value.child_failures().size() == 1,
          "ordinary malformed CF06 Open skips child and records failure");
    write_file_atomic(directory / "Layout" / "cfinfo.cf6", encode_cel_folder_metadata({}));
    value.expand_children(1, options());
    check(find(value, directory / "Layout")->index().entries.size() == 2 && find(value, directory / "Layout")->dirty(),
          "cleared role reopens existing CF06 and retains pending refresh");
    const auto child_wire = read_file(directory / "Layout" / "cfinfo.cf6");
    value.save();
    check(read_file(directory / "Layout" / "cfinfo.cf6") == child_wire && find(value, directory / "Layout")->dirty(),
          "Root Save is metadata-only and leaves child pending");
    value.close();
    check(decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.size() == 2 &&
              value.child_folders().empty(),
          "Root Close flushes children even when root clean and removes owners");
    value.close();
    rejects<std::logic_error>([&] { value.expand_children(); }, "closed root rejects expansion");
}
void pruning_and_masks(const Path& directory) {
    auto value = root(directory);
    folder(directory / "Layout");
    folder(directory / "BG");
    folder(directory / "Key Animation" / "A");
    folder(directory / "Key Animation" / "B");
    value.expand_children(0, options());
    const auto* b = find(value, directory / "Key Animation" / "B");
    std::filesystem::remove_all(directory / "Key Animation" / "A");
    std::filesystem::remove_all(directory / "BG");
    value.expand_children(4, options());
    check(value.child_folders(4).size() == 1 && find(value, directory / "Key Animation" / "B") == b &&
              value.child_folders(2).size() == 1,
          "selected prune removes missing role members and preserves unselected cache");
    std::filesystem::remove_all(directory / "Key Animation" / "B");
    write_file_atomic(directory / "Key Animation" / "B", ascii("now a regular file"));
    value.expand_children(4, options());
    check(find(value, directory / "Key Animation" / "B") == b, "prune checks existence rather than directory type");
    const auto renamed = Path(directory.string() + "-moved");
    std::filesystem::rename(directory, renamed);
    value.expand_children(0, options());
    check(value.child_folders().size() == 3, "missing root returns without pruning any cache");
    std::filesystem::rename(renamed, directory);
    value.clear_children(0x10000);
    check(value.child_folders().empty(), "zero low16 clear removes all roles");
    value.close();
    auto lower = root(directory / "case");
    folder(directory / "case" / "layout");
    lower.expand_children(0, options());
    check(lower.child_folders().empty(), "role names compare case-sensitively");
    auto other = root(directory / "other-kind", 7);
    folder(other.directory() / "Layout");
    other.expand_children();
    check(other.child_folders().empty(), "non1/2 root has no child discovery route");
}
void management(const Path& directory) {
    auto value = root(directory, 2);
    for (const auto* name : {"Z", "A", "-LO", "BG", "-Key", ".hidden"})
        folder(directory / name);
    folder(directory / "Nested" / "Layout");
    folder(directory / "BadOuter" / "BadInner");
    write_file_atomic(directory / "BadOuter" / "BadInner" / "cfinfo.cf6", ascii("bad"));
    value.expand_children(0x100, options());
    check(names(value) == std::vector<std::string>{"-LO", "Layout", "BG", "A", "Z"},
          "kind2 ignores mask, flattens inner folders and applies reserved ranks");
    const auto initial = value.child_folders();
    check(initial[0].flags == 0x2009 && initial[1].flags == 0x2019 && initial[2].flags == 0x200a &&
              initial[3].flags == 0x2008,
          "independent MNG flat/nested and basename flag literals");
    check(value.child_failures().size() == 1 && !std::filesystem::exists(directory / "BadOuter" / "cfinfo.cf6") &&
              !std::filesystem::exists(directory / "-Key" / "cfinfo.cf6"),
          "failed inner suppresses outer fallback and exact -Key is excluded");
    const auto* outer = find(value, directory / "A");
    folder(directory / "A" / "B");
    value.expand_children(1, options());
    check(find(value, directory / "A") == outer && find(value, directory / "A" / "B") != outer &&
              value.child_folders().size() == 6,
          "MNG later nested discovery retains still-existing prior outer owner");
    value.clear_children(0x100);
    check(value.child_folders().empty(), "kind2 clear ignores mask");
    value.close();
}
void enumeration_failure(const Path& directory) {
    auto value = root(directory);
    folder(directory / "Layout");
    folder(directory / "Key Animation" / "A", true);
    image(directory / "Key Animation" / "A");
    value.expand_children(0, options());
    const auto* layout = find(value, directory / "Layout");
    check(find(value, directory / "Key Animation" / "A")->dirty(), "fixture contains pending existing child");
    folder(directory / "Key Animation" / "bad:name");
    rejects<std::invalid_argument>([&] { value.expand_children(4, options()); },
                                   "reached unsafe directory component raises enumeration error");
    check(value.child_folders(4).empty() && find(value, directory / "Layout") == layout,
          "enumeration failure clears selected group and preserves other owners");
    check(decode_cel_folder_metadata(read_file(directory / "Key Animation" / "A" / "cfinfo.cf6")).records.size() == 1,
          "enumeration cleanup explicitly closes pending selected child");
    value.close();
}
void close_and_prune_failure(const Path& directory) {
    auto value = root(directory);
    for (const auto* name : {"A", "B", "C"}) {
        folder(directory / "Key Animation" / name, true);
        image(directory / "Key Animation" / name);
    }
    value.expand_children(4, options());
    const auto* b = find(value, directory / "Key Animation" / "B");
    const auto* c = find(value, directory / "Key Animation" / "C");
    const auto target = directory / "Key Animation" / "B" / "cfinfo.cf6";
    const auto old = read_file(target);
    std::filesystem::remove(target);
    std::filesystem::create_directory(target);
    rejects([&] { value.close(); }, "middle child Close failure propagates");
    check(names(value, 4) == std::vector<std::string>{"B", "C"} &&
              find(value, directory / "Key Animation" / "B") == b &&
              find(value, directory / "Key Animation" / "C") == c,
          "Close removes completed prefix and retains failed/later heap owners");
    check(decode_cel_folder_metadata(read_file(directory / "Key Animation" / "A" / "cfinfo.cf6")).records.size() == 1 &&
              decode_cel_folder_metadata(read_file(directory / "Key Animation" / "C" / "cfinfo.cf6")).records.empty(),
          "Close ordering publishes A and leaves C pending");
    std::filesystem::remove(target);
    write_file_atomic(target, old);
    value.close();
    check(value.child_folders().empty() && decode_cel_folder_metadata(read_file(target)).records.size() == 1,
          "Close retries and publishes retained pending children");
    auto pruning = root(directory / "prune");
    const auto missing = pruning.directory() / "Key Animation" / "A";
    folder(missing, true);
    image(missing);
    pruning.expand_children(4, options());
    const auto* kept = find(pruning, missing);
    std::filesystem::remove_all(missing);
    rejects([&] { pruning.expand_children(4, options()); }, "prune Close fails on missing pending directory");
    check(pruning.child_folders().size() == 1 && find(pruning, missing) == kept && kept->dirty(),
          "pre-prune failure retains valid pending owner without enumeration clear");
    folder(missing, true);
    pruning.close();
    check(decode_cel_folder_metadata(read_file(missing / "cfinfo.cf6")).records.size() == 1,
          "restored prune target can finish pending Close");
}
void sorting_limits_and_moves(const Path& directory) {
    auto value = root(directory);
    folder(directory / "Key Animation" / "A");
    folder(directory / "Key Animation" / "B");
    value.expand_children(4, options());
    const auto* a = find(value, directory / "Key Animation" / "A");
    auto reverse = options();
    reverse.compare_paths = [](const Path& a, const Path& b) -> std::optional<int> {
        return a.filename() > b.filename() ? -1 : a.filename() < b.filename() ? 1 : 0;
    };
    value.expand_children(0x10, reverse);
    check(names(value, 4) == std::vector<std::string>{"B", "A"} && find(value, directory / "Key Animation" / "A") == a,
          "successful kind1 expansion sorts unselected groups and preserves owner identity");
    auto failure = options();
    failure.compare_paths = [](const Path&, const Path&) -> std::optional<int> {
        throw std::runtime_error("comparison failed");
    };
    rejects([&] { value.expand_children(4, failure); }, "sort provider failure propagates");
    check(names(value, 4) == std::vector<std::string>{"B", "A"},
          "sort failure preserves group's prior order and cache");
    CelFolderBudget work;
    value.expand_children(4, options(), work);
    const auto used = work.work;
    value.expand_children(4, options(), work);
    check(work.work > used && work.allocation_bytes > 0, "cache hits still consume cumulative scan and sort admission");
    CelFolderBudget exhausted{retas::capacity::counter, 0};
    rejects<std::length_error>([&] { value.expand_children(4, options(), exhausted); },
                               "shared exhausted work rejects");
    check(find(value, directory / "Key Animation" / "A") == a, "fatal work limit preserves existing child cache");
    CelFolderBudget memory{0, retas::capacity::bytes};
    rejects<std::length_error>([&] { value.expand_children(4, options(), memory); }, "shared exhausted memory rejects");
    check(value.child_folders().size() == 2, "fatal allocation admission preserves cache");
    std::stop_source stop;
    auto cancel = options();
    cancel.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
        stop.request_stop();
        return 0;
    };
    rejects([&] { value.expand_children(4, cancel, stop.get_token()); }, "sort cancellation propagates");
    check(value.child_folders().size() == 2 && find(value, directory / "Key Animation" / "A") == a,
          "sort cancellation preserves owners and releases active guard");
    rejects([&] { value.expand_children(4, options(), stop.get_token()); },
            "entry cancellation rejects before cache mutation");
    auto reentry = options();
    reentry.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
        value.clear_children();
        return 0;
    };
    rejects<std::logic_error>([&] { value.expand_children(4, reentry); }, "sort callback cannot clear active owner");
    check(value.child_folders().size() == 2, "ordinary callback reentry leaves cache intact");
    std::optional<CutFolderRoot> moved;
    auto move = options();
    move.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
        moved.emplace(std::move(value));
        return 0;
    };
    rejects<std::logic_error>([&] { value.expand_children(4, move); },
                              "sort callback move is detected before publication");
    check(moved && find(*moved, directory / "Key Animation" / "A") == a && value.child_folders().empty(),
          "move target retains stable child ownership after detected callback move");
    moved->close();
    value.close();
}
void write_boundaries(const Path& directory) {
    const auto abandoned = directory / "abandoned";
    {
        auto value = root(abandoned);
        folder(abandoned / "Layout", true);
        image(abandoned / "Layout");
        value.expand_children(1, options());
        check(find(value, abandoned / "Layout")->dirty(), "destructor fixture is pending");
    }
    check(decode_cel_folder_metadata(read_file(abandoned / "Layout" / "cfinfo.cf6")).records.empty(),
          "destruction performs no implicit child I/O");
    auto value = root(directory / "readonly");
    folder(value.directory() / "Layout", true);
    image(value.directory() / "Layout");
    value.expand_children(1, options());
    auto info = project_cut_folder_new_metadata(value.archive().info);
    info.text_04 = ascii("edited");
    value.set_metadata(info);
    std::filesystem::permissions(value.archive_path(), std::filesystem::perms::owner_read);
    value.close();
    check(value.write_suppressed() &&
              decode_cel_folder_metadata(read_file(value.directory() / "Layout" / "cfinfo.cf6")).records.size() == 1,
          "read-only primary root suppression does not suppress child Close");
    std::filesystem::permissions(value.archive_path(), std::filesystem::perms::owner_all);
}
void cumulative_child_limit(const Path& directory) {
    auto first = root(directory);
    const auto a = directory / "Key Animation" / "A";
    folder(a);
    image(a);
    CelFolderMetadata metadata;
    metadata.records.resize(1000);
    for (auto& record : metadata.records) {
        record.filename = ascii("A001.tga");
        record.number = ascii("1");
    }
    const auto wire = encode_cel_folder_metadata(metadata);
    write_file_atomic(a / "cfinfo.cf6", wire);
    CelFolderBudget single;
    first.expand_children(4, options(), single);
    check(first.child_folders().size() == 1 && first.child_folders()[0].owner.index().entries.size() == 1000,
          "shared-limit fixture retains duplicate existing rows");
    first.close();
    const auto b = directory / "Key Animation" / "B";
    folder(b);
    image(b);
    write_file_atomic(b / "cfinfo.cf6", wire);
    auto limited = CutFolderRoot::load(directory / "cut.mn6", settings());
    const auto allowance = single.allocation_bytes + 8192;
    CelFolderBudget shared{0, retas::capacity::bytes - allowance};
    rejects<std::length_error>([&] { limited.expand_children(4, options(), shared); },
                               "second large child exceeds remaining shared allocation");
    check(limited.child_folders().size() == 1 && limited.child_folders()[0].owner.index().entries.size() == 1000,
          "deep shared-limit failure preserves the already-admitted first owner");
    limited.close();
}
void case_identity_and_group_sort(const Path& directory) {
    auto value = root(directory / "identity");
    const auto upper = value.directory() / "Key Animation" / "A", lower = value.directory() / "Key Animation" / "a";
    folder(upper);
    image(upper);
    value.expand_children(4, options());
    const auto* owner = find(value, upper);
    if (std::filesystem::exists(lower)) {
        const auto temporary = Path(upper.string() + "-rename");
        std::filesystem::rename(upper, temporary);
        std::filesystem::rename(temporary, lower);
    } else
        folder(lower);
    write_file_atomic(lower / "cfinfo.cf6", ascii("case alias must not reopen"));
    value.expand_children(4, options());
    check(value.child_folders().size() == 1 && find(value, upper) == owner && owner->index().entries.size() == 1 &&
              value.child_failures().empty(),
          "ASCII case-equivalent path reuses first owner and stored spelling without reopening alias");
    value.close();
    auto groups = root(directory / "groups");
    for (const auto* name : {"A", "B"})
        folder(groups.directory() / "Key Animation" / name);
    for (const auto* name : {"C", "D"})
        folder(groups.directory() / "Inbetween" / name);
    groups.expand_children(0, options());
    auto compare = options();
    compare.compare_paths = [](const Path& a, const Path& b) -> std::optional<int> {
        if (a.parent_path().filename() == "Inbetween")
            throw std::runtime_error("later group fails");
        return a.filename() > b.filename() ? -1 : a.filename() < b.filename() ? 1 : 0;
    };
    rejects([&] { groups.expand_children(0x10, compare); }, "later group sort failure propagates");
    check(names(groups, 4) == std::vector<std::string>{"B", "A"} &&
              names(groups, 8) == std::vector<std::string>{"C", "D"},
          "earlier sorted group stays published while failing group retains prior order");
    groups.close();
}
void cli(const std::string& executable, const Path& directory) {
    auto value = root(directory);
    value.close();
    folder(directory / "Layout", true);
    image(directory / "Layout");
    const auto q = [](const Path& p) { return std::string(p.string()); };
    test_cli::Arguments flags{"--model-root", "C:\\CUT", "--cf6-image-extension", "tga"};
    for (int i = 0; i < 9; ++i)
        flags << "--mn6-label-hex" << "";
    test_cli::Arguments arguments{q(directory / "cut.mn6"), "-", "cut-root-children"};
    arguments << flags << "--root-child-mask" << "1" << "--root-child-mask" << "1" << "--root-child-clear-mask" << "1"
              << "--root-child-mask" << "1";
    const auto process = test_cli::invoke(executable, arguments);
    check(process.code == 0, process.error.c_str());
    const auto json = nlohmann::json::parse(process.out);
    check(json.is_object(), "actual child CLI emits complete JSON");
    const auto stages = json["stages"];
    check(stages.size() == 4 && stages[0]["folders"][0]["pending_write"].get<bool>() &&
              stages[1]["folders"][0]["pending_write"].get<bool>() && stages[2]["folders"].empty() &&
              !stages[3]["folders"][0]["pending_write"].get<bool>(),
          "ordered CLI actions retain, explicitly clear/flush and reopen child owners");
    check(decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.size() == 1,
          "actual child CLI performs Close publication");
    for (const auto& operation :
         {std::string("cut-root-load"), std::string("cut-root-save"), std::string("cut-root-admit")}) {
        test_cli::Arguments args{q(operation == "cut-root-admit" ? directory : directory / "cut.mn6"), "-", operation};
        args << flags << "--root-child-mask" << "1";
        const auto unrelated = test_cli::invoke(executable, args);
        check(unrelated.code != 0 && unrelated.error.contains("Option does not belong"),
              "child action remains rejected by other root commands");
        check(unrelated.out.empty(), "invalid root action emits no JSON");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const Path base = temp.path();
        roles_and_reuse(base / "roles");
        pruning_and_masks(base / "pruning");
        management(base / "management");
        enumeration_failure(base / "enumeration");
        close_and_prune_failure(base / "failure");
        sorting_limits_and_moves(base / "sorting");
        write_boundaries(base / "writes");
        cumulative_child_limit(base / "limits");
        case_identity_and_group_sort(base / "cases");
        if (argc > 1)
            cli(test_cli::executable(argv[1]), base / "cli");
        std::cout << checks << " CutFolder child cache checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
