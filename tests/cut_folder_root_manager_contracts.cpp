#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/document.hpp"
#include "retas/management_file.hpp"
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
CutFolderRootLoadSettings settings() {
    CutFolderRootLoadSettings out;
    out.model_root = "C:\\CUT";
    for (std::size_t i = 0; i < 9; ++i)
        out.category_names[i] = ascii("Label" + std::to_string(i));
    return out;
}
Path metadata(const Path& directory, std::string name = "cut.mn6") {
    std::filesystem::create_directories(directory);
    const auto path = directory / name;
    write_file_atomic(path, encode_mn6_archive(make_mn6_archive(1, {})));
    return path;
}
void child(const Path& directory) {
    std::filesystem::create_directories(directory / "Layout");
    write_file_atomic(directory / "Layout" / "cfinfo.cf6", encode_cel_folder_metadata({}));
    write_file_atomic(directory / "Layout" / "A001.tga", ascii("registry extension admission"));
}
MngCatalogOptions options() {
    MngCatalogOptions value;
    value.image_extensions = {"tga"};
    return value;
}
void edit(CutFolderRoot* root, const char* name) {
    auto info = project_cut_folder_new_metadata(root->archive().info);
    info.text_04 = ascii(name);
    root->set_metadata(info);
}
void management(const Path& path) {
    auto bytes = make_management_file();
    for (unsigned tag = 1; tag < 5; ++tag)
        set_management_integer(bytes, tag, tag == 1 ? 1280 : tag == 2 ? 960 : tag == 3 ? 144 : 24);
    for (unsigned tag = 5; tag < 9; ++tag)
        set_management_string(bytes, tag, "");
    write_file_atomic(path, bytes);
}
void shared_lifetime(const Path& directory) {
    const auto path = metadata(directory);
    child(directory);
    CutFolderRootManager manager;
    auto* first = manager.acquire(path, settings());
    check(first && manager.size() == 1 && manager.references(first) == 1, "first acquire owns one root reference");
    first->expand_children(1, options());
    const auto* owner = &first->child_folders()[0].owner;
    edit(first, "shared");
    const auto original = read_file(path);
    write_file_atomic(path, ascii("corrupt after first load"));
    CutFolderRootLoadSettings invalid;
    invalid.image_extensions = {"bad.ext"};
    auto* second = manager.acquire(path, invalid);
    check(second == first && manager.references(first) == 2 && second->dirty(),
          "hit ignores invalid load settings and corrupted metadata, preserving dirty owner");
    check(&second->child_folders()[0].owner == owner && owner->dirty(),
          "manager hit preserves child cache identity and pending state");
    check(manager.release(first) && !first && manager.references(second) == 1 && manager.size() == 1,
          "nonfinal release clears only caller lease and decrements count");
    check(read_file(path) == ascii("corrupt after first load") &&
              decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.empty(),
          "nonfinal release performs no root or child publication");
    check(manager.release(second) && !second && manager.size() == 0, "last release closes and removes owner");
    check(decode_mn6_archive(read_file(path)).info.text_04 == ascii("shared") &&
              decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.size() == 1,
          "last release publishes root and pending child");
    write_file_atomic(path, ascii("bad"));
    rejects([&] { manager.acquire(path, settings()); }, "miss propagates malformed load");
    check(manager.size() == 0, "failed provisional load publishes no cache entry");
    write_file_atomic(path, original);
    auto* reopened = manager.acquire(path, settings());
    check(reopened->archive().info.text_04.empty() && manager.references(reopened) == 1,
          "reacquire after final release loads fresh wire state");
    write_file_atomic(directory / "Layout" / "A002.tga", ascii("new image"));
    reopened->expand_children(1, options());
    check(!reopened->dirty() && reopened->child_folders()[0].owner.dirty(),
          "clean cached root can own a pending child");
    check(manager.release(reopened) && manager.size() == 0 &&
              decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.size() == 2,
          "last release closes pending child even with clean root");
    check(!manager.release(reopened) && !reopened, "releasing consumed null reference is harmless");
}
void ordered_keys(const Path& directory) {
    std::filesystem::create_directories(directory);
    const auto mng = directory / "Shot.mng", mn6 = directory / "Shot.mn6";
    management(mng);
    CutFolderRootManager manager;
    auto* a = manager.acquire(mng, settings());
    auto* b = manager.acquire(mng, settings());
    check(a != b && manager.size() == 2 && a->archive_path() == mn6 && b->archive_path() == mn6,
          "repeated pure-MNG acquire creates distinct owners sharing the MN6 target");
    CutFolderRootLoadSettings invalid;
    auto* alias = manager.acquire(mn6, invalid);
    check(alias == a && manager.references(a) == 2 && !std::filesystem::exists(mn6),
          "MN6 target matches first inserted MNG owner without loading missing MN6");
    manager.release(alias);
    manager.release(a);
    auto* next = manager.acquire(mn6, invalid);
    check(next == b && manager.references(b) == 2,
          "after first owner removal duplicate target lookup reaches next owner");
    write_file_atomic(mng, ascii("bad"));
    rejects([&] { manager.acquire(mng, settings()); }, "new MNG acquire still reloads and fails independently");
    check(manager.size() == 1 && manager.references(b) == 2, "failed MNG load retains existing duplicate target owner");
    manager.release(next);
    manager.release(b);
    check(!std::filesystem::exists(mn6), "clean MNG owners do not create MN6 on final release");
    management(mng);
    auto* dirty_release = manager.acquire(mng, settings());
    edit(dirty_release, "released");
    manager.release(dirty_release);
    check(!dirty_release && decode_mn6_archive(read_file(mn6)).info.text_04 == ascii("released") &&
              decode_mng_cut_folder_info(read_file(mng)).field_0c == "released",
          "last release of dirty MNG root creates MN6 and updates management metadata");
    management(mng);
    auto* dirty_a = manager.acquire(mng, settings());
    auto* dirty_b = manager.acquire(mng, settings());
    edit(dirty_a, "first");
    edit(dirty_b, "second");
    manager.close();
    check(decode_mn6_archive(read_file(mn6)).info.text_04 == ascii("second") &&
              decode_mng_cut_folder_info(read_file(mng)).field_0c == "second",
          "duplicate target owners publish in insertion order, later dirty state wins");
    const auto path = metadata(directory / "identity", "Case.mn6");
    auto* upper = manager.acquire(path, settings());
    auto folded = path.string();
    const auto at = folded.rfind("Case.mn6");
    folded.replace(at, 8, "cASE.MN6");
    auto* lower = manager.acquire(Path(folded), invalid);
    auto* trailing = manager.acquire(Path(path.string() + "///"), invalid);
    check(upper == lower && upper == trailing && manager.references(upper) == 3,
          "portable ASCII fold and trailing host slashes reuse first owner spelling");
    auto* dotted = manager.acquire(path.parent_path() / "." / path.filename(), settings());
    check(dotted != upper && manager.size() == 2,
          "path spelling identity retains dot components rather than canonical file identity");
    for (int i = 0; i < 12; ++i)
        manager.acquire(metadata(directory / ("other" + std::to_string(i))), settings());
    check(manager.references(upper) == 3 && upper->archive_path() == path,
          "vector growth preserves root address and references");
    manager.close();
}
void retry_and_shutdown(const Path& directory) {
    const auto path = metadata(directory / "retry");
    child(path.parent_path());
    CutFolderRootManager manager;
    auto* value = manager.acquire(path, settings());
    value->expand_children(1, options());
    edit(value, "saved-before-child");
    const auto cf6 = path.parent_path() / "Layout" / "cfinfo.cf6";
    const auto old = read_file(cf6);
    std::filesystem::remove(cf6);
    std::filesystem::create_directory(cf6);
    const auto* owner = &value->child_folders()[0].owner;
    rejects([&] { manager.release(value); }, "last release propagates child Close failure");
    check(value && manager.references(value) == 1 && manager.size() == 1 && !value->dirty() &&
              &value->child_folders()[0].owner == owner,
          "failed final release retains caller pointer, refs1 and pending child after root Save");
    check(decode_mn6_archive(read_file(path)).info.text_04 == ascii("saved-before-child"),
          "root publication survives later child Close failure");
    rejects([&] { manager.release(value); },
            "failed final release remains retryable rather than decrementing below zero");
    std::filesystem::remove(cf6);
    write_file_atomic(cf6, old);
    check(manager.release(value) && !value && manager.size() == 0 &&
              decode_cel_folder_metadata(read_file(cf6)).records.size() == 1,
          "repaired final release publishes and removes retained root");
    auto* first = manager.acquire(metadata(directory / "first"), settings());
    auto* second = manager.acquire(metadata(directory / "second"), settings());
    auto* second_alias = manager.acquire(second->archive_path(), settings());
    auto* third = manager.acquire(metadata(directory / "third"), settings());
    edit(first, "first");
    edit(second, "second");
    edit(third, "third");
    const auto second_path = second->archive_path(), third_path = third->archive_path();
    const auto second_wire = read_file(second_path);
    std::filesystem::remove(second_path);
    std::filesystem::create_directory(second_path);
    rejects([&] { manager.close(); }, "manager Close stops on middle owner Save failure");
    check(manager.size() == 2 && manager.references(second) == 2 && manager.references(third) == 1 &&
              second == second_alias,
          "manager Close removes completed prefix and keeps failed/later owners with counts");
    check(decode_mn6_archive(read_file(directory / "first" / "cut.mn6")).info.text_04 == ascii("first") &&
              decode_mn6_archive(read_file(third_path)).info.text_04.empty(),
          "manager shutdown follows insertion order and leaves later files pending");
    std::filesystem::remove(second_path);
    write_file_atomic(second_path, second_wire);
    manager.close();
    check(manager.size() == 0 && decode_mn6_archive(read_file(third_path)).info.text_04 == ascii("third"),
          "explicit shutdown retries and drains owners regardless of outstanding refs");
}
void bounds_and_abandonment(const Path& directory) {
    const auto path = metadata(directory);
    CutFolderRootManager manager, other;
    auto* value = manager.acquire(path, settings());
    auto* unrelated = other.acquire(path, settings());
    check(!manager.release(unrelated) && unrelated && other.references(unrelated) == 1 && manager.size() == 1,
          "foreign live pointer release remains unchanged");
    CutFolderRoot* null = nullptr;
    check(!manager.release(null) && manager.references(nullptr) == 0, "null release and query are harmless");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { manager.acquire(path, settings(), stop.get_token()); }, "pre-cancelled cache hit rejects");
    rejects([&] { manager.release(value, stop.get_token()); }, "pre-cancelled release rejects");
    rejects([&] { manager.close(stop.get_token()); }, "pre-cancelled shutdown rejects");
    check(value && manager.references(value) == 1 && manager.size() == 1,
          "cancellation preserves count, pointer and cache");
    CelFolderBudget exhausted{retas::capacity::counter, 0};
    rejects<std::length_error>([&] { manager.acquire(path, settings(), exhausted); },
                               "cache lookup consumes shared work admission");
    CelFolderBudget memory{0, retas::capacity::bytes};
    rejects<std::length_error>([&] { manager.acquire(path, settings(), memory); },
                               "cache lookup consumes shared allocation admission");
    check(manager.references(value) == 1, "failed lookup admission never increments refs");
    CelFolderBudget budget;
    auto* alias = manager.acquire(path, settings(), budget);
    const auto used = budget.work;
    manager.release(alias);
    alias = manager.acquire(path, settings(), budget);
    check(budget.work > used && budget.allocation_bytes > 0, "caller budget accumulates across hits");
    manager.release(alias);
    rejects<std::invalid_argument>([&] { manager.acquire({}, settings()); }, "empty metadata path rejects");
    rejects<std::invalid_argument>([&] { manager.acquire(Path(std::string("bad\0path", 8)), settings()); },
                                   "embedded NUL path rejects");
    manager.close();
    other.close();
    const auto abandoned = metadata(directory / "abandoned");
    child(abandoned.parent_path());
    {
        CutFolderRootManager unsaved;
        auto* owner = unsaved.acquire(abandoned, settings());
        edit(owner, "discarded");
        owner->expand_children(1, options());
    }
    check(decode_mn6_archive(read_file(abandoned)).info.text_04.empty() &&
              decode_cel_folder_metadata(read_file(abandoned.parent_path() / "Layout" / "cfinfo.cf6")).records.empty(),
          "manager destruction releases memory without implicit root or child I/O");
}
void cli(const std::string& executable, const Path& directory) {
    const auto path = metadata(directory);
    child(directory);
    const auto q = [](const Path& p) { return std::string(p.string()); };
    test_cli::Arguments flags{"--model-root", "C:\\CUT", "--cf6-image-extension", "tga"};
    for (int i = 0; i < 9; ++i)
        flags << "--mn6-label-hex" << "";
    const auto run = [&](std::string operation, test_cli::Arguments actions) {
        test_cli::Arguments args{q(path), "-", operation};
        args << flags << actions;
        const auto process = test_cli::invoke(executable, args);
        return std::pair{process.code, process.out};
    };
    const auto [code, wire] = run("cut-root-cache", {"--root-cache-expand", "0", "1", "--root-cache-acquire", q(path),
                                                     "--root-cache-release", "0", "--root-cache-expand", "1", "1",
                                                     "--root-cache-release", "1", "--root-cache-acquire", q(path)});
    const auto json = nlohmann::json::parse(wire);
    check(code == 0 && json.is_object(), "actual manager CLI succeeds with JSON");
    const auto stages = json["stages"];
    check(stages.size() == 7 && stages[2]["owner"].get<int>() == 0 && stages[2]["references"].get<int>() == 2 &&
              stages[4]["children"].get<int>() == 1 && stages[5]["roots"].get<int>() == 0 &&
              stages[6]["owner"].get<int>() == 1,
          "ordered CLI acquires reuse owners, release leases and create fresh identities after removal");
    check(decode_cel_folder_metadata(read_file(directory / "Layout" / "cfinfo.cf6")).records.size() == 1,
          "actual final release publishes pending child metadata");
    const auto [bad, bad_wire] = run("cut-root-cache", {"--root-cache-release", "99"});
    check(bad != 0 && bad_wire.empty(), "invalid cache lease fails without partial JSON");
    for (const auto& operation : {"cut-root-load", "cut-root-save", "cut-root-admit", "cut-root-children"}) {
        const auto [rejected, out] = run(operation, {"--root-cache-acquire", q(path)});
        check(rejected != 0 && out.empty(), "cache actions reject other root commands");
    }
    const auto [mixed, mixed_wire] = run("cut-root-cache", {"--root-child-mask", "1"});
    check(mixed != 0 && mixed_wire.empty(), "child-only actions reject cache command");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temporary;
        const Path base = temporary.path();
        shared_lifetime(base / "shared");
        ordered_keys(base / "keys");
        retry_and_shutdown(base / "retry");
        bounds_and_abandonment(base / "bounds");
        if (argc > 1)
            cli(test_cli::executable(argv[1]), base / "cli");
        std::cout << checks << " CutFolder root manager checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
