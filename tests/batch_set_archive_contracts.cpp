#include "retas/batch_set_archive.hpp"
#include <iostream>
#include <cstdlib>
#include <cstring>
#include <new>
#ifdef _WIN32
#include "windows_batch_fixtures.hpp"
#include "windows_batch_publication_hooks.hpp"
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace retas;
namespace allocation_probe {
bool armed{}, tripped{};
#ifdef _WIN32
wchar_t parent[32768]{};
bool stage_exists() {
    WIN32_FIND_DATAW entry{};
    const auto handle = ::FindFirstFileW(parent, &entry);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    bool found{};
    do {
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !std::wcsncmp(entry.cFileName, L".paintman-batch-", 15))
            found = true;
    } while (::FindNextFileW(handle, &entry));
    ::FindClose(handle);
    return found;
}
#else
char parent[4096]{};
bool stage_exists() {
    if (auto* dir = ::opendir(parent)) {
        bool found{};
        while (auto* entry = ::readdir(dir))
            if (!std::strncmp(entry->d_name, "FaultTree.pmb-", sizeof("FaultTree.pmb-") - 1))
                found = true;
        ::closedir(dir);
        return found;
    }
    return false;
}
#endif
}  // namespace allocation_probe
// One-shot allocation failure AFTER a real temporary directory appears. The
// hook itself uses libc only and neither allocates nor calls a product helper.
void* operator new(std::size_t n) {
    if (allocation_probe::armed && allocation_probe::stage_exists()) {
        allocation_probe::armed = false;
        allocation_probe::tripped = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    ::operator delete(p);
}
namespace {
int checks{};
const char* last_check = "before first check";
void check(bool value, const char* message) {
    ++checks;
    last_check = message;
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
Bytes hex(std::string_view s) {
    Bytes b;
    for (std::size_t i = 0; i < s.size(); i += 2)
        b.push_back(std::uint8_t(std::stoul(std::string(s.substr(i, 2)), nullptr, 16)));
    return b;
}
Bytes encoded(std::initializer_list<PrefRecord> r) {
    return encode_preference_archive(std::span(r.begin(), r.size()));
}
struct Directory {
    std::filesystem::path path;
    explicit Directory(std::string base = "/tmp") {
#ifdef _WIN32
        (void)base;
        path = windows_batch_fixture::directory();
#else
        const auto name = base + "/paintman-batch-directory-XXXXXX";
        std::vector<char> buffer(name.begin(), name.end());
        buffer.push_back(0);
        const auto p = ::mkdtemp(buffer.data());
        if (!p)
            throw std::runtime_error("mkdtemp");
        path = std::filesystem::canonical(p);
#endif
    }
    ~Directory() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};
void put(const std::filesystem::path& p, const Bytes& b) {
    std::filesystem::create_directories(p.parent_path());
    write_file_atomic(p, b);
}
const auto root_literal = hex(
    "000d4261746368536574436f756e74000400000001000e42617463684c6973744b696e6431000400000006000a4f70656e466f6c646572000120");
const auto list_literal = hex(
    "000e42617463684c697374436f756e74000400000004000d42617463684c6973744e616d65000446696c6c000e42617463684c697374466f6375730004ffffffff000e42617463684974656d4b696e6431000400000001000e42617463684974656d4b696e6432000400000017000e42617463684974656d4b696e64330004000003e7000e42617463684974656d4b696e6434000400000002");
const auto input_literal = hex(
    "000a536f757263654b696e64000400000000000946696c65436f756e74000400000002000946696c655061746831000c2f746d702f4131302e63656c000946696c655061746832000b2f746d702f41322e63656c000b466f6c646572436f756e74000400000000");
const auto fill_literal = hex(
    "00084c69737453697a650004000000010007436f6c6f722d300008780756053403120100085461726765582d300004ffffffff00085461726765592d300004000000020006446f6e652d300004fffffff9000753686f77506f730004ffffffed");
void fixture(const std::filesystem::path& root) {
    put(root / "pref.pff", root_literal);
    const auto list = root / "BatchList1";
    put(list / "pref.pff", list_literal);
    put(list / "BatchItem1/pref.pff", input_literal);
    put(list / "BatchItem2/pref.pff", fill_literal);
    put(list / "BatchItem3/pref.pff",
        hex("000f42617463684974656d53656c6563740004000000000007556e6b6e6f776e000380000d"));
    put(list / "BatchItem4/pref.pff", hex("000a536f757263654b696e64000400000002"));
    put(root / "BatchList9/BatchItem3/pref.pff", Bytes{0x80, 0, 13});
    put(root / "notes.bin", Bytes{1, 0, 255, 13});
    std::filesystem::create_directories(root / "empty");
}
}  // namespace
int main() {
    try {
        Directory dir;
        const auto source = dir.path / "BatchSet", copy = dir.path / "Copy";
        fixture(source);
        auto archive = load_batch_set_directory(source);
        check(root_literal.size() == 58 && list_literal.size() == 153 && input_literal.size() == 103,
              "independent native framing literal sizes");
        check(archive.set.open_folder == std::optional<std::string>("") && archive.set.lists.size() == 1 &&
                  archive.set.lists[0].kind == 6,
              "root1-based count/kind and ASCII-space empty path");
        const auto& list = *archive.set.lists[0].list;
        check(list.name == "Fill" && list.focus == -1 && list.items.size() == 4,
              "list literal metadata remains persisted wire projection");
        const auto& input = std::get<BatchInputItem>(list.items[0].value);
        check(input.source_kind == 0 && input.files == std::vector<std::string>{"/tmp/A10.cel", "/tmp/A2.cel"} &&
                  input.folders.empty(),
              "explicit input path1/path2 order and raw no extra RCString envelope");
        check(input.common.layers[0] == ConsecutiveFillLayerRule{} && input.common.own_setting == 1,
              "generic Input constructor rules stay zero");
        const auto& fill = std::get<ConsecutiveFillItem>(list.items[1].value);
        check(fill.rows.size() == 7 && fill.rows[0].color == 0x7807560534031201ull && fill.rows[0].x == -1 &&
                  fill.rows[0].y == 2 && fill.rows[0].done == -7 && fill.show_pos == -19,
              "nested Type23 directly consumes original field fragment and native row pad");
        check(list.items[2].kind == 999 && list.items[2].unknown_selected == 0 &&
                  std::holds_alternative<std::monostate>(list.items[2].value),
              "disabled unknown class preserves raw leaf");
        const auto& output = std::get<BatchOutputItem>(list.items[3].value);
        check(output.source_kind == 2 && !output.path && !output.number && output.wait_time == 0,
              "Output absent machine-derived values remain uncertain");
        save_batch_set_directory(copy, archive);
        check(read_file(copy / "pref.pff") == root_literal && read_file(copy / "BatchList1/pref.pff") == list_literal,
              "unchanged ExactRaw retains root/list original records exactly");
        for (const auto& file : archive.files)
            check(read_file(copy / file.relative_path) == file.bytes,
                  "complete raw leaf and orphan bytes survive directory copy");
        check(std::filesystem::is_directory(copy / "empty"), "empty orphan directory survives tree copy");
        auto editable = load_batch_set_directory(source);
        std::get<ConsecutiveFillItem>(editable.set.lists[0].list->items[1].value).rows[0].color = 0xffff00000000ffffull;
        save_batch_set_directory(source, editable);
        const auto edited = load_batch_set_directory(source);
        check(std::get<ConsecutiveFillItem>(edited.set.lists[0].list->items[1].value).rows[0].color ==
                  0xffff00000000ffffull,
              "same-root staged publication publishes typed BFIL edit");
        check(read_file(source / "BatchList9/BatchItem3/pref.pff") == Bytes({0x80, 0, 13}) &&
                  read_file(source / "notes.bin") == Bytes({1, 0, 255, 13}),
              "native stale/orphan data is retained after typed rewrite");
        rejects([&] { save_batch_set_directory(source, editable); },
                "same snapshot cannot overwrite a replaced generation");
        rejects([&] { save_batch_set_directory(copy, edited); },
                "unrelated existing destination rejects without removing its files");
        check(read_file(copy / "pref.pff") == root_literal, "unrelated destination remains original after rejection");
        auto unsafe = load_batch_set_directory(source);
        unsafe.set.lists[0].list->name = std::string("x\0y", 3);
        const auto before = read_file(source / "BatchList1/pref.pff");
        rejects([&] { save_batch_set_directory(source, unsafe); },
                "typed canonical NUL text rejects before publication");
        check(read_file(source / "BatchList1/pref.pff") == before, "encoding failure leaves original tree intact");
        unsafe = load_batch_set_directory(source);
        unsafe.files.push_back({"../escape", Bytes{1}});
        rejects([&] { save_batch_set_directory(dir.path / "escaped", unsafe); },
                "untrusted relative traversal is rejected");
        check(!std::filesystem::exists(dir.path / "escape"), "path rejection cannot create escaped file");
        const auto missing = dir.path / "Missing";
        put(missing / "pref.pff", encoded({PrefRecord{ascii("BatchSetCount"), pref_i32_payload(2)},
                                           PrefRecord{ascii("BatchListKind1"), pref_i32_payload(6)}}));
        std::filesystem::create_directories(missing / "BatchList2");
        const auto absent = load_batch_set_directory(missing);
        check(absent.set.lists.size() == 2 && !absent.set.lists[0].list && absent.set.lists[1].list &&
                  absent.set.lists[1].list->items.empty() && absent.set.lists[1].list->focus == -1,
              "missing directory is absent ordinal while missing leaf uses constructor");
        const auto defaults = dir.path / "Defaults";
        put(defaults / "pref.pff", root_literal);
        put(defaults / "BatchList1/pref.pff", encoded({PrefRecord{ascii("BatchListCount"), pref_i32_payload(3)},
                                                       PrefRecord{ascii("BatchItemKind1"), pref_i32_payload(1)},
                                                       PrefRecord{ascii("BatchItemKind2"), pref_i32_payload(23)},
                                                       PrefRecord{ascii("BatchItemKind3"), pref_i32_payload(2)}}));
        for (int i = 1; i <= 3; ++i)
            std::filesystem::create_directories(defaults / "BatchList1" / ("BatchItem" + std::to_string(i)));
        const auto defaulted = load_batch_set_directory(defaults);
        check(std::get<BatchInputItem>(defaulted.set.lists[0].list->items[0].value).source_kind == 2 &&
                  std::get<ConsecutiveFillItem>(defaulted.set.lists[0].list->items[1].value).rows.size() == 7,
              "present item directories without PFF initialize native known defaults");
        const auto negative = dir.path / "Negative";
        const auto negative_bytes = encoded({PrefRecord{ascii("BatchSetCount"), pref_i32_payload(-7)}});
        put(negative / "pref.pff", negative_bytes);
        std::filesystem::create_directories(negative / "BatchList1");
        const auto neg = load_batch_set_directory(negative);
        check(neg.set.lists.empty(), "signed negative native root count means zero visits");
        save_batch_set_directory(dir.path / "NegativeCopy", neg);
        check(read_file(dir.path / "NegativeCopy/pref.pff") == negative_bytes,
              "negative count raw round-trip does not normalize secretly");
        const auto duplicate = dir.path / "Duplicate";
        const auto duplicate_bytes = encoded({PrefRecord{ascii("BatchSetCount"), Bytes{1}},
                                              PrefRecord{ascii("BatchSetCount"), pref_i32_payload(1)},
                                              PrefRecord{ascii("OpenFolder"), Bytes{0x80, 0, 13}}});
        put(duplicate / "pref.pff", duplicate_bytes);
        const auto dup = load_batch_set_directory(duplicate);
        check(dup.set.lists.empty() && dup.set.open_folder == std::optional<std::string>(std::string("\x80\0\r", 3)),
              "first width mismatch suppresses later duplicate and raw unsupported text is retained");
        save_batch_set_directory(dir.path / "DuplicateCopy", dup);
        check(read_file(dir.path / "DuplicateCopy/pref.pff") == duplicate_bytes,
              "unsupported text ExactRaw copy retains original bytes");
        rejects([&] { save_batch_set_directory(dir.path / "DuplicateCanonical", dup, SavePolicy::LegacyCanonical); },
                "canonical unsupported text rejects without inventing UTF8/codepage conversion");
        const auto oversized = dir.path / "Oversized";
        put(oversized / "pref.pff", encoded({PrefRecord{ascii("BatchSetCount"), pref_i32_payload(10001)}}));
        check(load_batch_set_directory(oversized).set.lists.size() == 10001, "large list count retains empty slots");
        auto collision = load_batch_set_directory(source);
        collision.files.push_back({"empty", Bytes{1}});
        rejects([&] { save_batch_set_directory(dir.path / "Collision", collision); },
                "file/directory collision rejects before staged tree publication");
        auto stale = load_batch_set_directory(source);
        put(source / "notes.bin", Bytes{9});
        rejects([&] { save_batch_set_directory(source, stale); },
                "external leaf generation change rejects stale replacement");
        check(read_file(source / "notes.bin") == Bytes{9}, "stale failure preserves external writer bytes");
        const auto symlink = dir.path / "Symlink";
        fixture(symlink);
        std::filesystem::create_symlink(source / "notes.bin", symlink / "link");
        rejects([&] { load_batch_set_directory(symlink); },
                "source tree symlink rejects before reading any member bytes");
        std::stop_source stop;
        stop.request_stop();
        rejects([&] { load_batch_set_directory(source, stop.get_token()); }, "load cancellation is explicit");
        rejects(
            [&] { save_batch_set_directory(dir.path / "Cancelled", edited, SavePolicy::ExactRaw, stop.get_token()); },
            "save cancellation before publication creates no tree");
        check(!std::filesystem::exists(dir.path / "Cancelled"), "cancelled tree destination stays absent");
        BatchSetArchive fresh;
        BatchList custom;
        custom.name = "";
        custom.items = {{1, true, 1, 0, BatchInputItem{}},
                        {23, true, 1, 0, ConsecutiveFillItem{}},
                        {2, true, 1, 0, BatchOutputItem{}}};
        fresh.set.open_folder = "";
        fresh.set.lists = {{6, custom}};
        save_batch_set_directory(dir.path / "New", fresh, SavePolicy::LegacyCanonical);
        check(read_file(dir.path / "New/pref.pff") == root_literal,
              "new canonical root uses independent58-byte native leaf literal");
        const auto new_root = load_batch_set_directory(dir.path / "New");
        check(new_root.set.lists[0].list->name.empty() && new_root.set.lists[0].list->items.size() == 3,
              "new customkind6 list stores native Input/BFIL/Output directories");
#ifndef _WIN32
        const auto alias = std::filesystem::path("/tmp") / dir.path.filename() / "New";
        check(load_batch_set_directory(alias).source_directory == dir.path / "New",
              "actual/tmp alias canonicalizes captured source generation");
        Directory var("/var/tmp");
        const auto var_root = std::filesystem::path("/var/tmp") / var.path.filename() / "BatchSet";
        save_batch_set_directory(var_root, fresh);
        check(load_batch_set_directory(var_root).source_directory == var.path / "BatchSet",
              "actual/var alias works for tree publication and load");
#endif
        const auto many = dir.path / "Many";
        put(many / "pref.pff", Bytes(4 * 100001, 0));
        check(load_batch_set_directory(many).set.lists.empty(), "large framed preference archive loads");
        auto absent_edit = load_batch_set_directory(source);
        absent_edit.set.lists[0].list.reset();
        rejects([&] { save_batch_set_directory(source, absent_edit); },
                "an absent slot cannot silently delete retained native child directories");
        auto count_edit = load_batch_set_directory(source);
        count_edit.set.lists[0].list->items.clear();
        save_batch_set_directory(source, count_edit);
        check(load_batch_set_directory(source).set.lists[0].list->items.empty() &&
                  std::filesystem::exists(source / "BatchList1/BatchItem4/pref.pff"),
              "count/vector removal controls visits while retaining native stale directories");
        auto optional_edit = load_batch_set_directory(copy);
        optional_edit.set.open_folder.reset();
        save_batch_set_directory(dir.path / "OptionalRetain", optional_edit);
        check(load_batch_set_directory(dir.path / "OptionalRetain").set.open_folder == std::optional<std::string>(""),
              "omitted optional pending value retains unshadowed old record");
        auto wide_path = load_batch_set_directory(copy);
        wide_path.files.push_back({std::string(5000, 'a'), Bytes{1}});
        rejects([&] { save_batch_set_directory(dir.path / "WidePath", wide_path); },
                "modern member path width rejects before candidate path copies");
#ifndef _WIN32
        if (::geteuid() != 0) {
            const auto readonly = dir.path / "ReadOnly";
            fixture(readonly);
            auto ro = load_batch_set_directory(readonly);
            ro.set.lists[0].list->name = "Changed";
            const auto leaf = readonly / "BatchList9";
            if (::chmod(leaf.c_str(), 0555) != 0)
                throw std::runtime_error("chmod");
            bool rejected{};
            try {
                save_batch_set_directory(readonly, ro);
            } catch (const std::exception&) {
                rejected = true;
            }
            ::chmod(leaf.c_str(), 0755);
            check(rejected && read_file(readonly / "BatchList1/pref.pff") == list_literal,
                  "readonly old child directory rejects before exchange and preserves original tree");
            bool stage{};
            for (const auto& e : std::filesystem::directory_iterator(dir.path))
                if (e.path().filename().string().find("ReadOnly.pmb-") == 0)
                    stage = true;
            check(!stage, "readonly cleanup admission leaves no old-stage backup directory");
        }
#else
        {
            const auto locked = dir.path / "Locked";
            fixture(locked);
            auto archive = load_batch_set_directory(locked);
            archive.set.lists[0].list->name = "Changed";
            {
                windows_batch_fixture::File reader(locked / "notes.bin", GENERIC_READ, FILE_SHARE_READ);
                rejects([&] { save_batch_set_directory(locked, archive); },
                        "non-delete-sharing reader rejects tree replacement before publication");
                check(read_file(locked / "BatchList1/pref.pff") == list_literal,
                      "locked original tree bytes remain intact");
            }
            save_batch_set_directory(locked, archive);
            check(load_batch_set_directory(locked).set.lists[0].list->name == "Changed",
                  "tree replacement succeeds after reader closes");
        }
#endif
#ifdef _WIN32
        {
            BatchSetArchive aliases;
            aliases.files = {{"Case.bin", Bytes{1}}, {"case.bin", Bytes{2}}};
            const auto target = dir.path / "CaseAliases";
            rejects([&] { save_batch_set_directory(target, aliases); },
                    "Windows archive case-alias members reject before creating a tree");
            check(!std::filesystem::exists(target), "case-alias rejection leaves destination absent");
            for (const auto& name : {std::filesystem::path(L"COM\u00b9"), std::filesystem::path(L"note:stream")}) {
                BatchSetArchive invalid;
                invalid.files = {{name, Bytes{3}}};
                rejects([&] { save_batch_set_directory(target, invalid); },
                        "Windows device and stream member paths reject before publication");
            }
        }
        for (int mode : {3, 4, 5}) {
            const auto root = dir.path / ("Rollback" + std::to_string(mode));
            fixture(root);
            auto candidate = load_batch_set_directory(root);
            candidate.set.lists[0].list->name = "Candidate";
            windows_batch_hook::output = root;
            windows_batch_hook::mode = mode;
            windows_batch_hook::renames = 0;
            windows_batch_hook::failure = 0;
            {
                windows_batch_hook::Import patched(reinterpret_cast<void**>(&__imp_SetFileInformationByHandle),
                                                   reinterpret_cast<void*>(&windows_batch_hook::on_information));
                rejects([&] { save_batch_set_directory(root, candidate); },
                        "second native directory rename failure reports failed publication");
            }
            windows_batch_hook::mode = 0;
            const std::filesystem::path retained(windows_batch_hook::retained.data());
            check(windows_batch_hook::renames >= 3 && windows_batch_hook::failure == 0,
                  "first native rename ran before failed publish and rollback");
            if (mode == 3) {
                check(read_file(root / "BatchList1/pref.pff") == list_literal && !std::filesystem::exists(retained),
                      "successful rollback restores complete original tree and consumes backup");
            } else {
                check(read_file(retained / "BatchList1/pref.pff") == list_literal,
                      "failed rollback retains original bytes in backup");
                if (mode == 4)
                    check(!std::filesystem::exists(root), "failed rollback does not invent a source root");
                else {
                    check(std::filesystem::is_empty(root), "foreign root remains untouched after failed rollback");
                    std::filesystem::remove(root);
                }
                std::filesystem::rename(retained, root);
            }
            auto retry = load_batch_set_directory(root);
            retry.set.lists[0].list->name = "Retry";
            save_batch_set_directory(root, retry);
            check(load_batch_set_directory(root).set.lists[0].list->name == "Retry",
                  "reloaded original tree succeeds after rollback failure is removed");
        }
        {
            const auto unicode = dir.path / std::filesystem::path(L"中文目录"),
                       copied = dir.path / std::filesystem::path(L"中文副本");
            fixture(unicode);
            const auto archive = load_batch_set_directory(unicode);
            save_batch_set_directory(copied, archive);
            check(read_file(copied / "notes.bin") == Bytes({1, 0, 255, 13}),
                  "wide Windows archive roots preserve opaque file bytes");
        }
#endif
        const auto fault_root = dir.path / "FaultTree";
        const auto fault_before = encoded({PrefRecord{ascii("BatchSetCount"), pref_i32_payload(0)}});
        put(fault_root / "pref.pff", fault_before);
        auto fault = load_batch_set_directory(fault_root);
        fault.set.open_folder = "Changed";
#ifdef _WIN32
        const auto search = dir.path / L"*";
        std::wcscpy(allocation_probe::parent, search.c_str());
#else
        std::strcpy(allocation_probe::parent, dir.path.c_str());
#endif
        allocation_probe::armed = true;
        bool allocation_failed{};
        try {
            save_batch_set_directory(fault_root, fault);
        } catch (const std::bad_alloc&) {
            allocation_failed = true;
        } catch (...) {
            allocation_probe::armed = false;
            throw;
        }
        allocation_probe::armed = false;
        check(allocation_probe::tripped && allocation_failed && read_file(fault_root / "pref.pff") == fault_before,
              "real post-stage-creation allocation failure preserves original directory bytes");
        check(!allocation_probe::stage_exists(),
              "post-stage-creation allocation failure removes its empty stage without further allocation");
        std::cout << checks << " batch directory checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Archive failed after " << checks << " checks (" << last_check << "): " << e.what() << '\n';
        return 1;
    }
}
