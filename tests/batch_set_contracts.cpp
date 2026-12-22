#include "retas/batch_set.hpp"
#include <iostream>
#include <algorithm>
#include <cstring>
#include <set>
#ifdef _WIN32
#include "windows_batch_fixtures.hpp"
#include "windows_batch_publication_hooks.hpp"
#else
#include <fcntl.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
namespace publication_boundary {
int mode{}, hits{}, hook_error{};
std::string output, moved, backup, foreign;
std::array<char, 4096> temporary{};
}  // namespace publication_boundary
extern "C" int fsync(int fd) {
    using Function = int (*)(int);
    static const auto real = reinterpret_cast<Function>(::dlsym(RTLD_NEXT, "fsync"));
    const int result = real(fd);
    auto& state = publication_boundary::mode;
    if (result == 0 && (state == 1 || state == 2)) {
        const int action = state;
        state = 0;
        if (action == 1) {
            if (::rename(publication_boundary::output.c_str(), publication_boundary::moved.c_str()) != 0 ||
                ::mkdir(publication_boundary::output.c_str(), 0700) != 0)
                publication_boundary::hook_error = errno;
        } else if (::fcntl(fd, F_GETPATH, publication_boundary::temporary.data()) != 0 ||
                   ::rename(publication_boundary::temporary.data(), publication_boundary::backup.c_str()) != 0 ||
                   ::symlink(publication_boundary::foreign.c_str(), publication_boundary::temporary.data()) != 0)
            publication_boundary::hook_error = errno;
    }
    return result;
}
extern "C" int lstat(const char* path, struct stat* value) {
    using Function = int (*)(const char*, struct stat*);
    static const auto real = reinterpret_cast<Function>(::dlsym(RTLD_NEXT, "lstat"));
    const int result = real(path, value);
    if (result == 0 && publication_boundary::mode == 3 && !std::strcmp(path, publication_boundary::output.c_str()) &&
        ++publication_boundary::hits == 3) {
        publication_boundary::mode = 0;
        if (::rename(path, publication_boundary::moved.c_str()) != 0 || ::mkdir(path, 0700) != 0)
            publication_boundary::hook_error = errno;
    }
    return result;
}
#endif
using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
struct Directory {
    std::filesystem::path path;
    explicit Directory(std::string base = "/tmp") {
#ifdef _WIN32
        (void)base;
        path = windows_batch_fixture::directory();
#else
        const auto name = base + "/paintman-batch-files-XXXXXX";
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
ConsecutiveFillItem fill(std::uint64_t color) {
    ConsecutiveFillItem item;
    item.layers[0].check = 1;
    item.rows = {{color, 0, 0, 1, 0}};
    return item;
}
BatchSet set(const std::vector<std::filesystem::path>& paths) {
    BatchSet result;
    BatchList list;
    list.name = "Fill";
    BatchInputItem input;
    input.source_kind = 0;
    for (const auto& p : paths)
        input.files.push_back(p.string());
    input.common.selected = 0;
    BatchOutputItem output;
    output.common.selected = 0;
    list.items = {{1, true, 1, 0, input},
                  {23, true, 1, 0, fill(0xffff00000000ffffull)},
                  {999, true, 0, 0, {}},
                  {23, true, 1, 0, fill(0xffffffff00000000ull)},
                  {2, true, 1, 0, output}};
    result.lists = {{6, std::move(list)}};
    return result;
}
BatchSetRuntime runtime() {
    BatchSetRuntime r;
    r.fill.bucket.active_bucket().include.mode = IncludeFillMode::None;
    return r;
}
void blank(const std::filesystem::path& p, int depth) {
    write_file_atomic(p, encode_cel(make_document(3, 3, depth)));
}
Pixel pixel(const std::filesystem::path& p) {
    return decode_cel(read_file(p)).active_plane()->raster->pixel(0, 0);
}
BatchSet inplace_folders(const std::vector<std::filesystem::path>& roots) {
    auto model = set({});
    auto& input = std::get<BatchInputItem>(model.lists[0].list->items.front().value);
    input.source_kind = 1;
    for (const auto& root : roots)
        input.folders.push_back(root.string());
    return model;
}
std::vector<std::filesystem::path> discovered(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> files;
    std::function<void(const std::filesystem::path&)> visit = [&](const auto& directory) {
        std::vector<std::filesystem::directory_entry> entries;
        for (const auto& e : std::filesystem::directory_iterator(directory))
            entries.push_back(e);
        std::stable_partition(entries.begin(), entries.end(), [](const auto& e) { return e.is_directory(); });
        for (const auto& entry : entries) {
            const auto name = entry.path().filename().string();
            bool exclude = name.starts_with('.');
#ifdef __APPLE__
            struct stat st{};
            if (::lstat(entry.path().c_str(), &st) != 0)
                throw std::runtime_error("discovery stat");
            exclude |= bool(st.st_flags & UF_HIDDEN);
#elif defined(_WIN32)
            exclude |= windows_batch_fixture::hidden(entry.path(), true);
#endif
            if (exclude)
                continue;
            if (entry.is_directory()) {
                visit(entry.path());
                continue;
            }
            if (!entry.is_regular_file() || name.starts_with('_') || name.starts_with('-'))
                continue;
            auto extension = entry.path().extension().string();
            for (auto& c : extension)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            if (extension == ".cel" || extension == ".dga")
                files.push_back(entry.path());
        }
    };
    visit(root);
    return files;
}
std::set<std::filesystem::path> tree_names(const std::filesystem::path& root) {
    std::set<std::filesystem::path> names;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
        names.insert(entry.path().lexically_relative(root));
    return names;
}
void folder_overwrite_contracts() {
    for (int depth : {32, 64}) {
        Directory tree, second, empty;
        const auto root = tree.path / "input";
        std::filesystem::create_directories(root / "sub" / "empty");
        std::filesystem::create_directories(root / "catalog.MNG");
        std::filesystem::create_directories(root / ".hidden");
        std::filesystem::create_directories(root / "_dir");
        for (const auto* relative : {"Frame.CEL", "sub/Frame.DGA", "catalog.MNG/Inside.cel", "_dir/Inside.cel",
                                     "_skip.cel", "-skip.dga", ".hidden/Hidden.cel"})
            blank(root / relative, depth);
        auto native = make_document(3, 3, depth);
        native.dga = true;
        native.trailing = {0x81, 0, 13};
        write_file_atomic(root / "sub" / "Frame.DGA", encode_cel(native));
        blank(second.path / "Other.cel", depth);
        write_file_atomic(root / "index.mng", Bytes{3});
#ifdef __APPLE__
        blank(root / "flag.cel", depth);
        if (::chflags((root / "flag.cel").c_str(), UF_HIDDEN) != 0)
            throw std::runtime_error("hidden overwrite fixture");
#elif defined(_WIN32)
        blank(root / "flag.cel", depth);
        windows_batch_fixture::hidden(root / "flag.cel");
#endif
        const auto names = tree_names(tree.path);
        const auto skipped = read_file(root / "_skip.cel");
        auto expected = discovered(second.path);
        const auto first = discovered(root);
        expected.insert(expected.end(), first.begin(), first.end());
        auto model = inplace_folders({empty.path, second.path, root});
        auto& input = std::get<BatchInputItem>(model.lists[0].list->items.front().value);
        input.files = {"ignored missing input.cel"};
        auto& output = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
        output.path = (tree.path / "never-create").string();
        output.extension = ".invalid";
        output.layer_name = "unused/prefix";
        output.number = -2147483647;
        output.number_kind = -7;
        output.divide_flag = 1;
        output.cut_folder_name = "cut";
        output.warn = -1;
        const auto recipe = model;
        auto rt = runtime();
        std::vector<std::filesystem::path> observed;
        rt.file_completed = [&](std::size_t, const auto& path) {
            observed.push_back(path);
            check(pixel(path) == Pixel::rgba8(0, 0, 255), "folder overwrite callback observes published native frame");
        };
        auto result = execute_batch_set_files(model, 0, rt);
        check(result.completed && result.files.size() == 5 && observed == expected,
              "folder overwrite retains stored root and actual depth-first file discovery order");
        for (std::size_t i = 0; i < expected.size(); ++i)
            check(result.files[i].path == expected[i] && result.files[i].output_path == expected[i] &&
                      result.files[i].saved &&
                      decode_cel(read_file(expected[i])).active_plane()->raster->depth == depth,
                  "folder overwrite reports identical source/destination and preserves depth");
        const auto dga = decode_cel(read_file(root / "sub" / "Frame.DGA"));
        check(dga.dga && dga.trailing == native.trailing &&
                  dga.active_plane()->raster->pixel(2, 2) == Pixel::rgba8(0, 0, 255),
              "folder overwrite preserves DGA identity and unrelated native bytes without extension routing");
        check(tree_names(tree.path) == names && read_file(root / "_skip.cel") == skipped &&
                  !std::filesystem::exists(tree.path / "never-create") && model == recipe,
              "folder overwrite ignores all output routing and preserves recipe/topology/excluded files");
        for (auto& item : model.lists[0].list->items)
            if (auto* f = std::get_if<ConsecutiveFillItem>(&item.value))
                f->selected = 0;
#ifdef _WIN32
        const auto before = windows_batch_fixture::identity(expected[0]);
        result = execute_batch_set_files(model, 0, runtime());
        const auto after = windows_batch_fixture::identity(expected[0]);
#else
        struct stat before{};
        if (::stat(expected[0].c_str(), &before) != 0)
            throw std::runtime_error("overwrite inode");
        result = execute_batch_set_files(model, 0, runtime());
        struct stat after{};
        if (::stat(expected[0].c_str(), &after) != 0)
            throw std::runtime_error("overwrite inode");
#endif
        check(result.completed && result.files[0].executed_items == 0 && result.files[0].saved &&
#ifdef _WIN32
                  before != after
#else
                  before.st_ino != after.st_ino
#endif
              ,
              "folder force0 BFIL initial1219 saves no-op native candidate atomically");
        Directory repeated;
        std::filesystem::create_directory(repeated.path / "sub");
        const auto same = repeated.path / "sub" / "Same.cel";
        blank(same, depth);
        model = inplace_folders({repeated.path, repeated.path / "sub", repeated.path});
        rt = runtime();
        rt.file_completed = [&](std::size_t index, const auto& path) {
            if (index == 0) {
                auto d = decode_cel(read_file(path));
                d.trailing.push_back(77);
                write_file_atomic(path, encode_cel(d));
            }
        };
        result = execute_batch_set_files(model, 0, rt);
        check(result.completed && result.files.size() == 3 && result.files[0].path == same &&
                  result.files[1].path == same && result.files[2].saved &&
                  decode_cel(read_file(same)).trailing == Bytes{77},
              "repeated and overlapping overwrite roots fresh-read prior publication without an initial-inode gate");
        Directory failures;
        blank(failures.path / "One.cel", depth);
        blank(failures.path / "Two.cel", depth);
        const auto ordered = discovered(failures.path);
        auto reset = [&] {
            for (const auto& p : ordered)
                blank(p, depth);
        };
        model = inplace_folders({failures.path});
        const auto original = read_file(ordered[1]);
        std::stop_source between;
        rt = runtime();
        rt.file_completed = [&](std::size_t, const auto&) { between.request_stop(); };
        result = execute_batch_set_files(model, 0, rt, between.get_token());
        check(result.cancelled && result.files.size() == 1 && result.files[0].saved &&
                  read_file(ordered[1]) == original,
              "folder overwrite cancellation after save preserves first output and later original");
        reset();
        std::stop_source during;
        rt = runtime();
        rt.fill_provider = [&](std::size_t index, std::size_t) {
            if (index == 1)
                during.request_stop();
            return runtime().fill;
        };
        result = execute_batch_set_files(model, 0, rt, during.get_token());
        check(result.cancelled && result.files[0].saved && !result.files[1].saved && read_file(ordered[1]) == original,
              "folder overwrite cancellation in current candidate preserves its original bytes");
        reset();
        write_file_atomic(ordered[1], Bytes{8, 7, 6});
        result = execute_batch_set_files(model, 0, runtime());
        check(!result.completed && result.files[0].saved && !result.files[1].saved &&
                  pixel(ordered[0]) == Pixel::rgba8(0, 0, 255) && read_file(ordered[1]) == Bytes({8, 7, 6}),
              "later folder decode failure retains prior overwrite and malformed original");
        reset();
        rt = runtime();
        rt.fill_provider = [&](std::size_t index, std::size_t) {
            if (index == 1)
                throw std::runtime_error("later overwrite item failure");
            return runtime().fill;
        };
        result = execute_batch_set_files(model, 0, rt);
        check(!result.completed && result.files[0].saved && !result.files[1].saved && read_file(ordered[1]) == original,
              "later folder worker failure leaves the current source unpublished");
        reset();
        std::get<BatchOutputItem>(model.lists[0].list->items.back().value).wait_time = 2;
        rt = runtime();
        rt.delay_provider = [&](auto duration, std::stop_token) {
            check(duration == std::chrono::milliseconds(2000) && pixel(ordered[0]) == Pixel::rgba8(0, 0, 255),
                  "folder overwrite wait starts after actual publication");
            return false;
        };
        result = execute_batch_set_files(model, 0, rt);
        check(result.cancelled && result.files.size() == 1 && result.files[0].saved &&
                  read_file(ordered[1]) == original,
              "folder overwrite wait cancellation keeps published source and stops subsequent files");
        reset();
        model = inplace_folders({failures.path});
        auto replacement = make_document(3, 3, depth);
        replacement.trailing = {91};
        const auto replaced = encode_cel(replacement);
        rt = runtime();
        rt.fill_provider = [&](std::size_t, std::size_t) {
            write_file_atomic(ordered[0], replaced);
            return runtime().fill;
        };
        result = execute_batch_set_files(model, 0, rt);
        check(result.stale && !result.files[0].saved && read_file(ordered[0]) == replaced &&
                  read_file(ordered[1]) == original,
              "folder overwrite protects provider-replaced source from stale publication");
        reset();
        model = inplace_folders({failures.path});
        rt = runtime();
        rt.fill_provider = [&](std::size_t, std::size_t) {
            model.lists.clear();
            return runtime().fill;
        };
        result = execute_batch_set_files(model, 0, rt);
        check(result.stale && !result.files[0].saved && read_file(ordered[0]) == original,
              "folder overwrite freezes recipe before provider invalidates its owner");
        reset();
        model = inplace_folders({failures.path});
        rt = runtime();
        rt.file_completed = [&](std::size_t, const auto&) { model.lists.clear(); };
        result = execute_batch_set_files(model, 0, rt);
        check(result.stale && result.files.size() == 1 && result.files[0].saved && read_file(ordered[1]) == original,
              "post-save recipe mutation retains completed folder overwrite");
        reset();
        model = inplace_folders({failures.path, failures.path / "missing"});
        result = execute_batch_set_files(model, 0, runtime());
        check(!result.completed && result.files.empty() && read_file(ordered[0]) == original,
              "all overwrite roots are admitted before any source publication");
        Directory parent;
        const auto guarded = parent.path / "root", moved = parent.path / "moved";
        std::filesystem::create_directory(guarded);
        blank(guarded / "Frame.cel", depth);
        const auto guarded_bytes = read_file(guarded / "Frame.cel");
        model = inplace_folders({guarded});
        bool changed{};
        rt = runtime();
        rt.fill_provider = [&](std::size_t, std::size_t) {
            if (!changed) {
                std::filesystem::rename(guarded, moved);
                std::filesystem::create_directory(guarded);
                changed = true;
            }
            return runtime().fill;
        };
        result = execute_batch_set_files(model, 0, rt);
        check(result.stale && !result.files[0].saved && std::filesystem::is_empty(guarded) &&
                  read_file(moved / "Frame.cel") == guarded_bytes,
              "folder root identity change is rejected before overwrite staging");
        Directory alias;
        blank(alias.path / "Real.cel", depth);
        std::filesystem::create_symlink(alias.path / "Real.cel", alias.path / "Link.cel");
        result = execute_batch_set_files(inplace_folders({alias.path}), 0, runtime());
        check(!result.completed && result.files.empty() && pixel(alias.path / "Real.cel").a == 0,
              "folder overwrite symlink rejects whole manifest before source modification");
    }
}
}  // namespace
int main() {
    try {
        folder_overwrite_contracts();
        Directory dir;
        const auto a = dir.path / "A10.cel", b = dir.path / "A2.cel";
        for (int depth : {32, 64}) {
            blank(a, depth);
            blank(b, depth);
            auto model = set({a, b});
            auto rt = runtime();
            std::vector<std::size_t> order;
            rt.fill_provider = [&](std::size_t file, std::size_t item) {
                check(item == 1 || item == 3, "selected middle items retain original ordinal");
                order.push_back(file * 10 + item);
                return runtime().fill;
            };
            rt.file_completed = [&](std::size_t file, const auto& p) {
                check(p == (file == 0 ? a : b) && pixel(p) == Pixel::rgba8(0, 0, 255),
                      "callback observes published blue file in explicit order");
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            if (!result.completed)
                std::cerr << result.error << '\n';
            check(result.completed && result.files.size() == 2 && result.files[0].saved && result.files[1].saved,
                  "two actual CEL files publish independently");
            check(result.files[0].output_path == a && result.files[1].output_path == b,
                  "Source0 output_path exposes overwrite destination without changing callback source");
            check(order == std::vector<std::size_t>{1, 3, 11, 13}, "A10 then A2 order is not natural-sorted");
            check(result.files[0].executed_items == 2 && result.files[0].changed_pixels == 18,
                  "ordered red then blue BFIL writes report cumulative changes");
            for (const auto& p : {a, b}) {
                const auto d = decode_cel(read_file(p));
                check(d.current_layer == 0 && d.layers[0].current_plane == 0, "batch saves original active indices");
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x)
                        check(d.active_plane()->raster->pixel(x, y) == Pixel::rgba8(0, 0, 255),
                              "source literal final blue across3x3");
            }
            std::swap(model.lists[0].list->items[1], model.lists[0].list->items[3]);
            blank(a, depth);
            check(execute_batch_set_files(model, 0, runtime()).completed && pixel(a) == Pixel::rgba8(255, 0, 0),
                  "reversed middle source order produces red");
            blank(a, depth);
            blank(b, depth);
            model = set({a, b});
            model.lists[0].list->items[2].unknown_selected = -3;
            const auto old_a = read_file(a), old_b = read_file(b);
            check(!execute_batch_set_files(model, 0, runtime()).completed && read_file(a) == old_a &&
                      read_file(b) == old_b,
                  "selected unknown rejects before either file write");
            model = set({a, b});
            std::get<ConsecutiveFillItem>(model.lists[0].list->items[3].value).show_dialog = 1;
            check(!execute_batch_set_files(model, 0, runtime()).completed && read_file(a) == old_a,
                  "selected dialog item preflight retains first file");
            model = set({a, b});
            std::get<ConsecutiveFillItem>(model.lists[0].list->items[1].value).selected = 0;
            std::get<ConsecutiveFillItem>(model.lists[0].list->items[3].value).selected = 0;
            const auto empty = execute_batch_set_files(model, 0, runtime());
            check(empty.completed && empty.files[0].saved && empty.files[0].executed_items == 0 && pixel(a).a == 0,
                  "Source0 force1 saves even no selected middle item");
            model = set({a, b});
            blank(a, depth);
            write_file_atomic(b, Bytes{1, 2, 3, 4});
            const auto corrupt = read_file(b);
            const auto failed = execute_batch_set_files(model, 0, runtime());
            check(!failed.completed && failed.files.size() == 2 && failed.files[0].saved && !failed.files[1].saved &&
                      pixel(a) == Pixel::rgba8(0, 0, 255) && read_file(b) == corrupt,
                  "second decode failure retains completed first output and untouched second");
            blank(a, depth);
            blank(b, depth);
            std::stop_source cancel;
            rt = runtime();
            rt.file_completed = [&](std::size_t file, const auto&) {
                if (file == 0)
                    cancel.request_stop();
            };
            const auto stopped = execute_batch_set_files(model, 0, rt, cancel.get_token());
            check(stopped.cancelled && !stopped.completed && stopped.files.size() == 1 && stopped.files[0].saved &&
                      pixel(a) == Pixel::rgba8(0, 0, 255) && pixel(b).a == 0,
                  "cancel between files retains first atomic output");
            blank(a, depth);
            blank(b, depth);
            std::stop_source mid;
            rt = runtime();
            rt.fill_provider = [&](std::size_t file, std::size_t) {
                if (file == 1)
                    mid.request_stop();
                return runtime().fill;
            };
            const auto halfway = execute_batch_set_files(model, 0, rt, mid.get_token());
            check(halfway.cancelled && halfway.files[0].saved && !halfway.files[1].saved && pixel(b).a == 0,
                  "cancel during second candidate never publishes its partial item");
            blank(a, depth);
            blank(b, depth);
            std::get<BatchOutputItem>(model.lists[0].list->items.back().value).wait_time = 2;
            rt = runtime();
            int waits{};
            rt.delay_provider = [&](auto duration, std::stop_token) {
                ++waits;
                check(duration == std::chrono::milliseconds(2000) && pixel(a) == Pixel::rgba8(0, 0, 255),
                      "WaitTime seconds occurs after completed save");
                return false;
            };
            const auto delayed = execute_batch_set_files(model, 0, rt);
            check(delayed.cancelled && waits == 1 && delayed.files[0].saved && pixel(b).a == 0,
                  "stop-aware delay abort retains saved frame");
            std::get<BatchOutputItem>(model.lists[0].list->items.back().value).wait_time = -1;
            check(execute_batch_set_files(model, 0, runtime()).completed, "negative native WaitTime performs no delay");
            model = set({a, b});
            std::get<BatchInputItem>(model.lists[0].list->items.front().value).source_kind = 1;
            const auto no_folders = execute_batch_set_files(model, 0, runtime());
            check(no_folders.completed && no_folders.files.empty(),
                  "empty Source1 ignores explicit file paths and completes without work");
            model = set({a});
            model.lists[0].list->items.insert(model.lists[0].list->items.begin(), BatchItemSlot{7, false, 1, 0, {}});
            check(execute_batch_set_files(model, 0, runtime()).completed,
                  "missing ordinal slots project actual first Input and last Output");
            blank(a, depth);
            model = set({a, b});
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                model.lists.clear();
                return runtime().fill;
            };
            const auto stale = execute_batch_set_files(model, 0, rt);
            check(stale.stale && !stale.completed && !stale.files[0].saved && pixel(a).a == 0,
                  "provider clearing aliased collection cannot invalidate frozen recipe or publish current file");
            blank(a, depth);
            blank(b, depth);
            model = set({a, b});
            rt = runtime();
            rt.file_completed = [&](std::size_t, const auto&) { model.lists.clear(); };
            const auto post_stale = execute_batch_set_files(model, 0, rt);
            check(post_stale.stale && post_stale.files.size() == 1 && post_stale.files[0].saved && pixel(b).a == 0,
                  "completed callback collection edit retains prior output and stops subsequent files safely");
            blank(a, depth);
            blank(b, depth);
            model = set({a, b});
            auto external = make_document(3, 3, depth);
            external.trailing = {77};
            const auto replacement = encode_cel(external);
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(a, replacement);
                return runtime().fill;
            };
            const auto input_stale = execute_batch_set_files(model, 0, rt);
            check(input_stale.stale && !input_stale.files[0].saved && read_file(a) == replacement && pixel(b).a == 0,
                  "provider inode replacement is preserved and current stale candidate is not saved");
            blank(a, depth);
            model = set({a});
            auto mutated = read_file(a);
            mutated.back() ^= 1;
#ifdef _WIN32
            const auto original_id = windows_batch_fixture::identity(a);
            const auto original_size = std::filesystem::file_size(a);
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                windows_batch_fixture::mutate_byte(a, mutated.size() - 1, mutated.back());
                check(windows_batch_fixture::identity(a) == original_id &&
                          std::filesystem::file_size(a) == original_size,
                      "byte mutation retains full identity and size");
                return runtime().fill;
            };
#else
            struct stat original_stat{};
            if (::stat(a.c_str(), &original_stat) != 0)
                throw std::runtime_error("stat");
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                const int fd = ::open(a.c_str(), O_WRONLY | O_NOFOLLOW);
                if (fd < 0)
                    throw std::runtime_error("open");
                const auto written = ::pwrite(fd, mutated.data() + mutated.size() - 1, 1, off_t(mutated.size() - 1));
#ifdef __APPLE__
                const struct timespec times[2]{original_stat.st_atimespec, original_stat.st_mtimespec};
#else
                const struct timespec times[2]{original_stat.st_atim, original_stat.st_mtim};
#endif
                const auto restored = ::futimens(fd, times);
                ::close(fd);
                if (written != 1 || restored != 0)
                    throw std::runtime_error("in-place source mutation");
                return runtime().fill;
            };
#endif
            const auto bytes_stale = execute_batch_set_files(model, 0, rt);
            check(bytes_stale.stale && bytes_stale.error.find("bytes changed") != std::string::npos &&
                      !bytes_stale.files[0].saved && read_file(a) == mutated,
                  "same inode/size/restoredmtime still requires exact current input byte equality");
            blank(a, depth);
            blank(b, depth);
            model = set({a, b});
            rt = runtime();
            int frozen_calls{};
            rt.fill_provider = [&](std::size_t, std::size_t) {
                ++frozen_calls;
                return runtime().fill;
            };
            rt.file_completed = [&](std::size_t, const auto&) {
                rt.fill_provider = {};
                rt.file_completed = {};
            };
            check(execute_batch_set_files(model, 0, rt).completed && frozen_calls == 4 &&
                      pixel(b) == Pixel::rgba8(0, 0, 255),
                  "runtime handles remain owned even when callback clears caller handles");
        }
        blank(a, 32);
        auto delayed = set({a});
        std::get<BatchOutputItem>(delayed.lists[0].list->items.back().value).wait_time = INT32_MAX;
        auto timing = runtime();
        bool observed_delay = false;
        timing.delay_provider = [&](auto duration, std::stop_token) {
            observed_delay = duration == std::chrono::milliseconds(std::int64_t(INT32_MAX) * 1000);
            return true;
        };
        check(execute_batch_set_files(delayed, 0, timing).completed && observed_delay,
              "native positive WaitTime reaches the caller in milliseconds");
        const auto link = dir.path / "linked.cel";
        std::filesystem::create_symlink(a, link);
        check(!execute_batch_set_files(set({link}), 0, runtime()).completed,
              "input symlink is outside bounded file profile");
        std::stop_source cancelled;
        cancelled.request_stop();
        check(execute_batch_set_files(set({a}), 0, runtime(), cancelled.get_token()).cancelled,
              "already cancelled run publishes no file");
#ifndef _WIN32
        blank(a, 32);
        check(execute_batch_set_files(set({std::filesystem::path("/tmp") / dir.path.filename() / a.filename()}), 0,
                                      runtime())
                  .completed,
              "actual protected/tmp input alias resolves to current file");
        Directory var("/var/tmp");
        const auto var_file = var.path / "Alias.cel";
        blank(var_file, 64);
        check(execute_batch_set_files(
                  set({std::filesystem::path("/var/tmp") / var.path.filename() / var_file.filename()}), 0, runtime())
                      .completed &&
                  pixel(var_file) == Pixel::rgba8(0, 0, 255),
              "actual protected/var input alias resolves without wrong current directory");
#endif
        const auto dga = dir.path / "Frame.DGA";
        auto dga_data = make_document(3, 3, 64);
        dga_data.dga = true;
        dga_data.trailing = {0x80, 0, 13};
        write_file_atomic(dga, encode_cel(dga_data));
        check(execute_batch_set_files(set({dga}), 0, runtime()).completed,
              "actual DGA decoder and writer participate in multi-file workflow");
        const auto dga_after = decode_cel(read_file(dga));
        check(dga_after.dga && dga_after.trailing == Bytes({0x80, 0, 13}) &&
                  dga_after.active_plane()->raster->pixel(2, 2) == Pixel::rgba8(0, 0, 255),
              "DGA identity and unrelated trailing bytes survive modified output");
        auto folder_set = [](const std::vector<std::filesystem::path>& roots, const std::filesystem::path& output) {
            auto model = set({});
            auto& in = std::get<BatchInputItem>(model.lists[0].list->items.front().value);
            in.source_kind = 1;
            for (const auto& p : roots)
                in.folders.push_back(p.string());
            auto& out = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
            out.source_kind = 1;
            out.path = output.string();
            return model;
        };
        {
            Directory input, output;
            std::filesystem::path relative;
            for (int level = 0; level < 48; ++level)
                relative /= "a";
            std::filesystem::create_directories(input.path / relative);
            std::filesystem::create_directories(output.path / relative);
            blank(input.path / relative / "Deep.cel", 32);
            auto model = folder_set({input.path}, output.path);
            auto result = execute_batch_set_files(model, 0, runtime());
            check(result.completed && result.files.size() == 1 &&
                      pixel(output.path / relative / "Deep.cel") == Pixel::rgba8(0, 0, 255),
                  "deep batch input and existing output tree both preserve nesting");
        }
        for (int depth : {32, 64}) {
            Directory tree, out;
            const auto root = tree.path / "input";
            std::filesystem::create_directory(root);
            std::filesystem::create_directories(root / "sub" / "empty");
            std::filesystem::create_directory(root / "_dir");
            std::filesystem::create_directory(root / "-dir");
            std::filesystem::create_directory(root / ".hidden");
            for (const auto& relative : {"B10.cel", "A2.DGA", "sub/B2.CEL", "_dir/X1.cel", "-dir/X2.cel", "_skip.cel",
                                         "-skip.dga", ".dot.cel", ".hidden/Hidden.cel"})
                blank(root / relative, depth);
            write_file_atomic(root / "note.txt", Bytes{1});
#ifdef __APPLE__
            blank(root / "flag.cel", depth);
            if (::chflags((root / "flag.cel").c_str(), UF_HIDDEN) != 0)
                throw std::runtime_error("chflags");
#elif defined(_WIN32)
            blank(root / "flag.cel", depth);
            windows_batch_fixture::hidden(root / "flag.cel");
#endif
            const auto original = read_file(root / "A2.DGA");
            auto model = folder_set({root}, out.path);
            auto rt = runtime();
            std::vector<std::filesystem::path> observed;
            // Independently enumerate the platform's discovered order; this is not a Windows ordering claim.
            auto expected = discovered(root);
            rt.file_completed = [&](std::size_t, const auto& input) {
                observed.push_back(input);
                check(std::filesystem::is_directory(out.path / "sub" / "empty"),
                      "first successful save creates all recorded empty descendants");
            };
            auto result = execute_batch_set_files(model, 0, rt);
            if (!result.completed)
                std::cerr << result.error << '\n';
            check(result.completed && result.files.size() == 5 && observed == expected,
                  "folder discovery order is unsorted depth-first and callbacks retain input paths");
            for (std::size_t i = 0; i < result.files.size(); ++i) {
                const auto relative = expected[i].lexically_relative(root);
                auto destination = out.path / relative;
                destination.replace_extension("cel");
                check(result.files[i].path == expected[i] && result.files[i].output_path == destination &&
                          result.files[i].saved,
                      "outcome reports input and relative mirror destination separately");
                const auto d = decode_cel(read_file(destination));
                check(!d.dga && d.active_plane()->raster->depth == depth &&
                          d.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                      "default inline cel target controls magic without reducing depth");
            }
            check(read_file(root / "A2.DGA") == original && !std::filesystem::exists(out.path / root.filename()) &&
                      !std::filesystem::exists(out.path / "_skip.cel") &&
                      !std::filesystem::exists(out.path / "flag.cel"),
                  "mirror preserves sources, omits root basename and excluded files");
            Directory dga_out;
            model = folder_set({root}, dga_out.path);
            auto& output = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
            output.extension = "DGA";
            for (auto& item : model.lists[0].list->items)
                if (auto* f = std::get_if<ConsecutiveFillItem>(&item.value))
                    f->selected = 0;
            result = execute_batch_set_files(model, 0, runtime());
            check(result.completed && result.files[0].executed_items == 0 && result.files[0].saved,
                  "Source1 force0 driver's initial1219 saves even without a selected BFIL item");
            const auto bytes = read_file(dga_out.path / "A2.DGA");
            const auto dga_copy = decode_cel(bytes);
            check(bytes[0] == 0x43 && bytes[1] == 0x44 && bytes[2] == 0x47 && bytes[3] == 0x41 && dga_copy.dga &&
                      dga_copy.active_plane()->raster->depth == depth,
                  "target DGA emits independent CDGA magic and retains depth");
            Directory empty, empty_out;
            std::filesystem::create_directories(empty.path / "empty" / "nested");
            write_file_atomic(empty.path / "note.txt", Bytes{5});
            result = execute_batch_set_files(folder_set({empty.path}, empty_out.path), 0, runtime());
            check(result.completed && result.files.empty() && std::filesystem::is_empty(empty_out.path),
                  "zero eligible root creates no descendant mirrors");
            Directory root2, collision_out;
            blank(root2.path / "A2.cel", depth);
            model = folder_set({root, root2.path}, collision_out.path);
            result = execute_batch_set_files(model, 0, runtime());
            check(!result.completed && result.files.size() == 5 && result.files.back().saved,
                  "later-root duplicate rejects after retaining prior root publications");
            Directory alias, alias_out;
            blank(alias.path / "Case.cel", depth);
            blank(alias.path / "case.dga", depth);
            result = execute_batch_set_files(folder_set({alias.path}, alias_out.path), 0, runtime());
            check(!result.completed && std::filesystem::is_empty(alias_out.path),
                  "case-fold destination aliases reject on case-sensitive and insensitive hosts");
            Directory existing;
            write_file_atomic(existing.path / "A2.cel", Bytes{77});
            const auto preserved = read_file(existing.path / "A2.cel");
            result = execute_batch_set_files(folder_set({root}, existing.path), 0, runtime());
            check(!result.completed && result.files.empty() && read_file(existing.path / "A2.cel") == preserved &&
                      !std::filesystem::exists(existing.path / "sub"),
                  "existing output preflight rejects without directories or overwrites");
            Directory cancelled_out;
            std::stop_source stop;
            rt = runtime();
            rt.file_completed = [&](std::size_t, const auto&) { stop.request_stop(); };
            result = execute_batch_set_files(folder_set({root}, cancelled_out.path), 0, rt, stop.get_token());
            check(result.cancelled && result.files.size() == 1 && result.files[0].saved &&
                      std::filesystem::exists(result.files[0].output_path),
                  "folder cancellation retains previously published first file");
            Directory two, bad_out;
            blank(two.path / "first.cel", depth);
            blank(two.path / "second.cel", depth);
            model = folder_set({two.path}, bad_out.path);
            rt = runtime();
            rt.fill_provider = [&](std::size_t file, std::size_t) {
                if (file == 1)
                    throw std::runtime_error("later provider failure");
                return runtime().fill;
            };
            result = execute_batch_set_files(model, 0, rt);
            check(!result.completed && result.files.size() == 2 && result.files[0].saved && !result.files[1].saved &&
                      std::filesystem::exists(result.files[0].output_path) &&
                      !std::filesystem::exists(result.files[1].output_path),
                  "later folder item failure leaves prior publication and current absence");
            const auto discovered = std::filesystem::directory_iterator(two.path)->path();
            Directory stale_out;
            model = folder_set({two.path}, stale_out.path);
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(discovered, Bytes{44});
                return runtime().fill;
            };
            result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && std::filesystem::is_empty(stale_out.path),
                  "provider-modified input is never mirrored stale");
            blank(discovered, depth);
            Directory appeared;
            model = folder_set({two.path}, appeared.path);
            rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(appeared.path / discovered.filename(), Bytes{91});
                return runtime().fill;
            };
            result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved &&
                      read_file(appeared.path / discovered.filename()) == Bytes({91}),
                  "new output after manifest admission cannot be overwritten");
            Directory replaced, replacement;
            model = folder_set({two.path}, replaced.path);
            rt = runtime();
            bool changed{};
            const auto moved = replaced.path.string() + "-moved";
            rt.fill_provider = [&](std::size_t, std::size_t) {
                if (!changed) {
                    std::filesystem::rename(replaced.path, moved);
                    std::filesystem::create_directory(replaced.path);
                    changed = true;
                }
                return runtime().fill;
            };
            result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && std::filesystem::is_empty(replaced.path),
                  "output parent replacement identity rejects before publication");
            std::filesystem::remove_all(moved);
            Directory link_out;
            std::filesystem::create_symlink(two.path / "first.cel", two.path / "link.cel");
            result = execute_batch_set_files(folder_set({two.path}, link_out.path), 0, runtime());
            check(!result.completed && std::filesystem::is_empty(link_out.path),
                  "discovered caller symlink rejects complete manifest before output");
            for (const auto& extension : {".cel", "cel/dga", "", "txt"}) {
                Directory rejected;
                model = folder_set({root}, rejected.path);
                std::get<BatchOutputItem>(model.lists[0].list->items.back().value).extension = extension;
                check(!execute_batch_set_files(model, 0, runtime()).completed &&
                          std::filesystem::is_empty(rejected.path),
                      "invalid target extension rejects before writes");
            }
            for (bool cut : {false, true}) {
                Directory mirrored;
                model = folder_set({root}, mirrored.path);
                auto& out_item = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
                if (cut)
                    out_item.cut_folder_name = "sub";
                else
                    out_item.divide_flag = 1;
                const auto copied = execute_batch_set_files(model, 0, runtime());
                check(copied.completed && copied.files.size() == 5 &&
                          std::filesystem::exists(mirrored.path / "A2.cel") &&
                          std::filesystem::exists(mirrored.path / "sub" / "B2.cel"),
                      "mirror ignores Divide and noncatalog CutFolderName while retaining relative basenames");
            }
            model = folder_set({root}, root / "sub");
            check(!execute_batch_set_files(model, 0, runtime()).completed,
                  "output inside source traversal rejects before scanning/writes");
            model = folder_set({root}, out.path / "nonexistent");
            check(!execute_batch_set_files(model, 0, runtime()).completed &&
                      !std::filesystem::exists(out.path / "nonexistent"),
                  "output path must explicitly exist without machine fallback");
            Directory ordered1, ordered2, ordered_out;
            blank(ordered1.path / "One.cel", depth);
            blank(ordered2.path / "Two.cel", depth);
            result =
                execute_batch_set_files(folder_set({ordered2.path, ordered1.path}, ordered_out.path), 0, runtime());
            check(result.completed && result.files[0].path == ordered2.path / "Two.cel" &&
                      result.files[1].path == ordered1.path / "One.cel",
                  "stored roots retain order independent of lexical root filenames");
        }
        {
            Directory input, out;
            const auto path = input.path / "Multi.cel";
            auto original = make_document(3, 3, 64);
            auto sibling = original.layers[0];
            sibling.common.flags[1] = 0;
            sibling.planes[0].raster->set_pixel(2, 1, Pixel{0x1234, 0x5678, 0x9abc, 0xdef0});
            original.layers.push_back(std::move(sibling));
            original.current_layer = 0;
            write_file_atomic(path, encode_cel(original));
            const auto result = execute_batch_set_files(folder_set({input.path}, out.path), 0, runtime());
            const auto reopened = decode_cel(read_file(out.path / "Multi.cel"));
            check(result.completed && reopened.layers.size() == 2 && reopened.layers[1].planes[0].raster->depth == 64 &&
                      reopened.layers[1].planes[0].raster->pixel(2, 1) == Pixel({0x1234, 0x5678, 0x9abc, 0xdef0}),
                  "mirrored target preserves all sibling layers and exact64-bit words");
        }
        {
            Directory input, out;
            blank(input.path / "Dup.cel", 32);
            const auto duplicate =
                execute_batch_set_files(set({input.path / "Dup.cel", input.path / "Dup.cel"}), 0, runtime());
            check(duplicate.completed && duplicate.files.size() == 2 && duplicate.files[1].saved,
                  "Source0 repeated input preserves existing per-file save semantics");
        }
        {
            Directory input, out;
            blank(input.path / "Frame.cel", 32);
            std::filesystem::create_directory(input.path / "nested");
            auto model = folder_set({input.path}, out.path);
            auto rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(out.path / "FRAME.CEL", Bytes{99});
                return runtime().fill;
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && read_file(out.path / "FRAME.CEL") == Bytes({99}) &&
                      !std::filesystem::exists(out.path / "nested"),
                  "case-alias output appearing in callback remains protected");
        }
        {
            Directory input, out;
            std::filesystem::create_directory(input.path / "sub");
            blank(input.path / "sub" / "Frame.cel", 32);
            auto model = folder_set({input.path}, out.path);
            auto rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                std::filesystem::create_directory(out.path / "SUB");
                return runtime().fill;
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && std::filesystem::is_empty(out.path / "SUB"),
                  "case-alias directory appearing after preflight cannot create a parallel mirror");
        }
        {
            BatchFileOutcome legacy{a, 0, 0, false};
            check(legacy.output_path.empty(),
                  "old four-field aggregate initialization keeps default empty output_path");
        }
#ifdef __APPLE__
        for (int depth : {32, 64})
            for (int action : {1, 2, 3}) {
                Directory input, out;
                blank(input.path / "Frame.cel", depth);
                const auto original = read_file(input.path / "Frame.cel");
                auto model = folder_set({input.path}, out.path);
                auto rt = runtime();
                publication_boundary::output = out.path.string();
                publication_boundary::moved = out.path.string() + "-moved";
                publication_boundary::backup = (out.path / "stage-backup").string();
                publication_boundary::foreign = (input.path / "foreign.cel").string();
                write_file_atomic(publication_boundary::foreign, Bytes{99, 88});
                publication_boundary::hook_error = 0;
                publication_boundary::hits = 0;
                // foreign.cel is excluded from the input discovery by using an underscore name.
                std::filesystem::rename(publication_boundary::foreign, input.path / "_foreign.cel");
                publication_boundary::foreign = (input.path / "_foreign.cel").string();
                rt.fill_provider = [&](std::size_t, std::size_t) {
                    publication_boundary::mode = action;
                    return runtime().fill;
                };
                const auto result = execute_batch_set_files(model, 0, rt);
                publication_boundary::mode = 0;
                check(publication_boundary::hook_error == 0 && result.stale && !result.completed &&
                          !result.files[0].saved && read_file(input.path / "Frame.cel") == original,
                      "publication-boundary replacement is stale and keeps input unchanged");
                check(!std::filesystem::exists(out.path / "Frame.cel"),
                      "replacement parent or stage never publishes a foreign final output");
                if (action == 2) {
                    check(!std::filesystem::exists(out.path / "stage-backup") &&
                              std::filesystem::is_symlink(
                                  std::filesystem::symlink_status(publication_boundary::temporary.data())) &&
                              read_file(publication_boundary::temporary.data()) == Bytes({99, 88}),
                          "cleanup removes renamed owned stage and preserves foreign symlink substitution");
                } else {
                    const auto moved = std::filesystem::path(publication_boundary::moved);
                    check(std::filesystem::is_empty(moved) && std::filesystem::is_empty(out.path),
                          "directory-fd-relative cleanup leaves no stage in moved or replacement parent");
                    std::filesystem::remove(moved);
                }
            }
        {
            Directory input, out;
            blank(input.path / "K.cel", 32);
            std::filesystem::create_directory(input.path / "empty");
            const auto foreign = out.path / std::filesystem::path("\xe2\x84\xaa.cel");
            write_file_atomic(foreign, Bytes{7, 8, 9});
            check(std::filesystem::exists(out.path / "K.cel"),
                  "macOS actual filesystem aliases Kelvin filename with planned ASCII K");
            const auto result = execute_batch_set_files(folder_set({input.path}, out.path), 0, runtime());
            check(!result.completed && result.files.empty() && read_file(foreign) == Bytes({7, 8, 9}) &&
                      !std::filesystem::exists(out.path / "empty"),
                  "actual Unicode file alias rejects manifest before any directory creation");
        }
        {
            Directory input, out;
            blank(input.path / "Frame.cel", 32);
            std::filesystem::create_directory(input.path / "K");
            std::filesystem::create_directory(out.path / std::filesystem::path("\xe2\x84\xaa"));
            check(std::filesystem::is_directory(out.path / "K"),
                  "macOS actual filesystem resolves Unicode directory alias");
            const auto result = execute_batch_set_files(folder_set({input.path}, out.path), 0, runtime());
            check(!result.completed && result.files.empty() && !std::filesystem::exists(out.path / "Frame.cel"),
                  "planned directory Unicode alias rejects full manifest before file publication");
        }
#endif
#ifdef _WIN32
        for (int action : {1, 2}) {
            Directory input, out;
            const auto source = input.path / "Frame.cel";
            blank(source, 32);
            const auto original = read_file(source);
            auto model = folder_set({input.path}, out.path);
            auto rt = runtime();
            windows_batch_hook::output = out.path;
            windows_batch_hook::moved = out.path.string() + "-moved";
            windows_batch_hook::backup = out.path / "stage-backup";
            windows_batch_hook::foreign = input.path / "_foreign.cel";
            write_file_atomic(windows_batch_hook::foreign, Bytes{99, 88});
            windows_batch_hook::failure = 0;
            rt.fill_provider = [&](std::size_t, std::size_t) {
                windows_batch_hook::mode = action;
                return runtime().fill;
            };
            BatchSetResult result;
            {
                windows_batch_hook::Import patched(reinterpret_cast<void**>(&__imp_FlushFileBuffers),
                                                   reinterpret_cast<void*>(&windows_batch_hook::on_flush));
                result = execute_batch_set_files(model, 0, rt);
            }
            windows_batch_hook::mode = 0;
            check(read_file(source) == original, "publication boundary preserves input bytes");
            if (action == 1) {
                check(windows_batch_hook::failure != 0 && result.completed && result.files[0].saved &&
                          !std::filesystem::exists(windows_batch_hook::moved),
                      "held open stage prevents Windows parent rename and publishes in admitted parent");
            } else {
                check(windows_batch_hook::failure == 0 && result.stale && !result.files[0].saved &&
                          !std::filesystem::exists(out.path / "Frame.cel"),
                      "renamed stage and foreign reparse substitution reject before exclusive publication");
                check(!std::filesystem::exists(windows_batch_hook::backup) &&
                          read_file(std::filesystem::path(windows_batch_hook::temporary.data())) == Bytes({99, 88}),
                      "handle cleanup deletes renamed owned stage and preserves substituted foreign link");
            }
        }
        {
            Directory input, out;
            blank(input.path / "Ready.cel", 32);
            const auto original = read_file(input.path / "Ready.cel");
            const auto reserved = input.path / L"NUL";
            const auto native = std::wstring(L"\\\\?\\") + reserved.native();
            if (!::CreateDirectoryW(native.c_str(), nullptr))
                throw std::runtime_error("native reserved directory fixture failed");
            const auto result = execute_batch_set_files(folder_set({input.path}, out.path), 0, runtime());
            check(!result.completed && result.files.empty() && std::filesystem::is_empty(out.path) &&
                      read_file(input.path / "Ready.cel") == original,
                  "actual extended-path reserved descendant rejects the full folder manifest before any publication");
            if (!::RemoveDirectoryW(native.c_str()))
                throw std::runtime_error("native reserved directory cleanup failed");
        }
        {
            Directory files;
            const auto path = files.path / (std::string(247, 'P') + "0007.cel");
            blank(path, 32);
            const auto native = std::filesystem::path(std::wstring(L"\\\\?\\") + path.native());
            const auto before = windows_batch_fixture::identity(native);
            const auto result = execute_batch_set_files(set({path}), 0, runtime());
            if (!result.completed)
                std::cerr << "Maximum input result: " << result.error << "\n";
            check(result.completed && result.files[0].saved && pixel(path) == Pixel::rgba8(0, 0, 255),
                  "maximum255-character input basename survives actual Output2 save and generic reopen");
            check(windows_batch_fixture::identity(native) != before,
                  "maximum-length Output2 replaces the actual native file identity");
            if (!::DeleteFileW(native.c_str()))
                throw std::runtime_error("maximum-length input cleanup failed");
        }
        for (DWORD sharing : {DWORD(FILE_SHARE_READ), DWORD(FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)}) {
            Directory files;
            const auto first = files.path / "First.cel", second = files.path / "Second.cel";
            blank(first, 32);
            blank(second, 32);
            const auto original = read_file(second);
            {
                windows_batch_fixture::File reader(second, GENERIC_READ, sharing);
                const auto result = execute_batch_set_files(set({first, second}), 0, runtime());
                check(
                    !result.completed && result.files[0].saved && !result.files[1].saved &&
                        read_file(second) == original,
                    "Windows open reader retains prior output and blocks current MoveFileEx overwrite, including delete sharing");
            }
            check(execute_batch_set_files(set({second}), 0, runtime()).completed,
                  "input replacement retries after reader closes");
        }
#endif
        auto numbered_set = [](const std::vector<std::filesystem::path>& files, const std::filesystem::path& out,
                               std::int32_t number, std::int32_t kind, std::string prefix = "A") {
            auto model = set(files);
            auto& output = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
            output.source_kind = 0;
            output.path = out.string();
            output.layer_name = std::move(prefix);
            output.number = number;
            output.number_kind = kind;
            return model;
        };
        for (int depth : {32, 64}) {
            Directory input;
            const auto source = input.path / "Input.DGA";
            auto original = make_document(3, 3, depth);
            original.dga = true;
            original.trailing = {12, 34, 56};
            auto sibling = original.layers[0];
            sibling.common.flags[1] = 0;
            sibling.planes[0].raster->set_pixel(2, 1, Pixel::rgba8(17, 34, 51, 68));
            original.layers.push_back(std::move(sibling));
            write_file_atomic(source, encode_cel(original));
            const auto original_bytes = read_file(source);
            struct Literal {
                std::int32_t number, kind;
                std::vector<std::string> names;
            };
            const std::vector<Literal> literals{{7, 0, {"A0007.cel", "A0008.cel"}},
                                                {-7, 0, {"A-0007.cel", "A-0006.cel"}},
                                                {-7, -4, {"A-0007.cel", "A-0008.cel"}},
                                                {0, INT32_MIN, {"A0000.cel", "A-0001.cel"}},
                                                {9998, 0, {"A9998.cel", "A9999.cel", "A10000.cel", "A0000.cel"}},
                                                {-9998, 9, {"A-9998.cel", "A-9999.cel", "A-10000.cel", "A0000.cel"}},
                                                {INT32_MAX, 0, {"A2147483647.cel", "A0000.cel"}},
                                                {INT32_MIN, 0, {"A-2147483648.cel", "A0000.cel"}}};
            for (const auto& literal : literals) {
                Directory out;
                const std::vector<std::filesystem::path> files(literal.names.size(), source);
                auto model = numbered_set(files, out.path, literal.number, literal.kind);
                const auto frozen = model;
                auto rt = runtime();
                std::size_t callbacks{};
                rt.file_completed = [&](std::size_t file, const auto& path) {
                    ++callbacks;
                    check(path == source && std::filesystem::exists(out.path / literal.names[file]),
                          "numbered completion callback retains input and observes literal published destination");
                };
                const auto result = execute_batch_set_files(model, 0, rt);
                if (!result.completed)
                    std::cerr << result.error << '\n';
                check(result.completed && result.files.size() == literal.names.size() &&
                          callbacks == literal.names.size() && model == frozen,
                      "numbered repeated inputs save independently while frozen recipe counter remains unchanged");
                for (std::size_t i = 0; i < literal.names.size(); ++i) {
                    check(result.files[i].output_path == out.path / literal.names[i] &&
                              result.files[i].path == source && result.files[i].saved,
                          "source-derived signed-width and native counter literal filenames");
                    const auto data = read_file(result.files[i].output_path);
                    const auto reopened = decode_cel(data);
                    check(data[0] == 0x43 && data[1] == 0x43 && data[2] == 0x45 && data[3] == 0x4c && !reopened.dga &&
                              reopened.layers.size() == 2 && reopened.layers[0].planes[0].raster->depth == depth &&
                              reopened.layers[1].planes[0].raster->pixel(2, 1) == Pixel::rgba8(17, 34, 51, 68) &&
                              reopened.trailing == Bytes({12, 34, 56}),
                          "true CDGA input converts to CCEL without depth/layer/tail loss");
                }
                check(read_file(source) == original_bytes, "numbered output never writes repeated source input");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 7, 0);
                for (auto& item : model.lists[0].list->items)
                    if (auto* fill_item = std::get_if<ConsecutiveFillItem>(&item.value))
                        fill_item->selected = 0;
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(result.completed && result.files[0].saved && result.files[1].saved &&
                          result.files[0].executed_items == 0 && result.files[0].changed_pixels == 0 &&
                          decode_cel(read_file(out.path / "A0008.cel")).active_plane()->raster->pixel(0, 0).a == 0,
                      "Source0 force1 no-selected-items still saves and advances numbered destinations");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 0, -1);
                for (auto& item : model.lists[0].list->items)
                    if (auto* fill_item = std::get_if<ConsecutiveFillItem>(&item.value))
                        for (auto& row : fill_item->rows)
                            row.done = 0;
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(result.completed && result.files[0].executed_items == 2 && result.files[0].changed_pixels == 0 &&
                          std::filesystem::exists(out.path / "A-0001.cel"),
                      "selected no-op BFIL saves and ANY-nonzero descending counter advances");
            }
            {
                Directory out;
                auto model = numbered_set({source}, out.path, -7, 0, "Frame.");
                std::get<BatchOutputItem>(model.lists[0].list->items.back().value).extension = "DgA";
                const auto result = execute_batch_set_files(model, 0, runtime());
                const auto bytes = read_file(out.path / "Frame.-0007.DgA");
                check(result.completed && bytes[1] == 0x44 && bytes[2] == 0x47 && bytes[3] == 0x41 &&
                          decode_cel(bytes).active_plane()->raster->depth == depth,
                      "explicit mixed-case DgA extension is preserved with CDGA magic");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 7, 0);
                write_file_atomic(out.path / "a0008.CEL", Bytes{66});
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(!result.completed && result.files.empty() && !std::filesystem::exists(out.path / "A0007.cel") &&
                          read_file(out.path / "a0008.CEL") == Bytes({66}),
                      "later numbered alias conflict prevents earlier file publication");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 7, 0);
                std::stop_source stop;
                auto rt = runtime();
                rt.file_completed = [&](std::size_t, const auto&) { stop.request_stop(); };
                const auto result = execute_batch_set_files(model, 0, rt, stop.get_token());
                check(result.cancelled && result.files.size() == 1 && result.files[0].saved &&
                          std::filesystem::exists(out.path / "A0007.cel") &&
                          !std::filesystem::exists(out.path / "A0008.cel"),
                      "numbered cancellation retains prior output without a second publication");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 7, 0);
                auto rt = runtime();
                rt.fill_provider = [&](std::size_t file, std::size_t) {
                    if (file == 1)
                        throw std::runtime_error("numbered item aborted");
                    return runtime().fill;
                };
                const auto result = execute_batch_set_files(model, 0, rt);
                check(!result.completed && result.files[0].saved && !result.files[1].saved &&
                          std::filesystem::exists(out.path / "A0007.cel") &&
                          !std::filesystem::exists(out.path / "A0008.cel") && read_file(source) == original_bytes,
                      "numbered later abort preserves completed output and original source bytes");
            }
            {
                Directory out;
                auto model = numbered_set({source}, out.path, 7, 0);
                auto rt = runtime();
                rt.fill_provider = [&](std::size_t, std::size_t) {
                    write_file_atomic(source, Bytes{45});
                    return runtime().fill;
                };
                const auto result = execute_batch_set_files(model, 0, rt);
                check(result.stale && !result.files[0].saved && std::filesystem::is_empty(out.path) &&
                          read_file(source) == Bytes({45}),
                      "numbered provider input replacement fails atomically");
                write_file_atomic(source, original_bytes);
            }
            {
                Directory out;
                auto model = numbered_set({source}, out.path, 7, 0);
                auto rt = runtime();
                rt.fill_provider = [&](std::size_t, std::size_t) {
                    write_file_atomic(out.path / "A0007.cel", Bytes{88});
                    return runtime().fill;
                };
                const auto result = execute_batch_set_files(model, 0, rt);
                check(result.stale && !result.files[0].saved && read_file(out.path / "A0007.cel") == Bytes({88}),
                      "numbered output appearing after manifest admission stays protected");
            }
            for (int field : {0, 1, 2, 3}) {
                Directory out;
                auto model = numbered_set({source}, out.path, 7, 0);
                auto& output = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
                if (field == 0)
                    output.layer_name.reset();
                if (field == 1)
                    output.number.reset();
                if (field == 2)
                    output.number_kind.reset();
                if (field == 3)
                    output.path.reset();
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(!result.completed && result.files.empty() && std::filesystem::is_empty(out.path),
                      "numbered missing explicit machine-dependent fields reject before writes");
            }
            for (const std::string& prefix : std::vector<std::string>{
                     "a/b", "a\\b", std::string("a\0b", 3), "a\rb", "a\nb", std::string(1, char(127)),
                     std::string(1, char(128)), std::string(248, 'A')}) {
                Directory out;
                const auto result =
                    execute_batch_set_files(numbered_set({source}, out.path, 7, 0, prefix), 0, runtime());
                check(!result.completed && result.files.empty() && std::filesystem::is_empty(out.path),
                      "numbered nonprintable/unsafe/oversized prefix rejects before publication");
            }
            for (const auto& prefix : {"", ".", "..", "; $(literal)"}) {
                Directory out;
                const auto result =
                    execute_batch_set_files(numbered_set({source}, out.path, 7, 0, prefix), 0, runtime());
                check(result.completed && std::filesystem::exists(out.path / (std::string(prefix) + "0007.cel")),
                      "printable dot and punctuation prefixes remain literal filename components");
            }
            for (const auto& marker : {"catalog.MNG"}) {
                Directory out;
                write_file_atomic(out.path / marker, Bytes{42});
                const auto result = execute_batch_set_files(numbered_set({source}, out.path, 7, 0), 0, runtime());
                check(!result.completed && result.files.empty() && !std::filesystem::exists(out.path / "A0007.cel") &&
                          read_file(out.path / marker) == Bytes({42}),
                      "direct MNG catalogs including hidden names conservatively reject numbered plain output");
            }
            {
                Directory out;
                std::filesystem::create_directory(out.path / "catalog.MnG");
                check(execute_batch_set_files(numbered_set({source}, out.path, 7, 0), 0, runtime()).completed &&
                          std::filesystem::is_directory(out.path / "catalog.MnG"),
                      "MNG-named directory is not management metadata and permits numbered output");
            }
            {
                Directory out;
                std::filesystem::create_directory(out.path / "nested");
                write_file_atomic(out.path / "nested" / "catalog.mng", Bytes{22});
                check(execute_batch_set_files(numbered_set({source}, out.path, 7, 0), 0, runtime()).completed,
                      "nested MNG marker is outside native root-only catalog discovery");
            }
            {
                Directory out;
                auto model = numbered_set({source}, out.path, 7, 0);
                std::get<BatchInputItem>(model.lists[0].list->items.front().value).source_kind = 1;
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(result.completed && result.files.empty() && std::filesystem::is_empty(out.path),
                      "Source1 numbered mode ignores explicit file list when no folder roots are stored");
            }
            {
                Directory out;
                auto model = numbered_set({source}, out.path, 9999, 0, std::string(247, 'A'));
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(result.completed && result.files[0].output_path.filename().string().size() == 255,
                      "actual generated numbered filename admits exactly255 bytes");
            }
            {
                Directory out;
                auto model = numbered_set({source, source}, out.path, 9999, 0, std::string(247, 'A'));
                const auto result = execute_batch_set_files(model, 0, runtime());
                check(!result.completed && result.files.empty() && std::filesystem::is_empty(out.path),
                      "future10000 number expands filename and rejects complete plan before first255-byte save");
            }
        }
        auto folder_numbered_set = [&](const std::vector<std::filesystem::path>& roots,
                                       const std::filesystem::path& out, std::int32_t number, std::int32_t kind,
                                       std::string prefix = "A") {
            auto model = folder_set(roots, out);
            auto& output = std::get<BatchOutputItem>(model.lists[0].list->items.back().value);
            output.source_kind = 0;
            output.layer_name = std::move(prefix);
            output.number = number;
            output.number_kind = kind;
            return model;
        };
        for (int depth : {32, 64}) {
            Directory first, empty, last, out;
            blank(first.path / "B10.cel", depth);
            std::filesystem::create_directories(first.path / "sub" / "empty");
            blank(first.path / "sub" / "B2.CEL", depth);
            auto dga_doc = make_document(3, 3, depth);
            dga_doc.dga = true;
            dga_doc.trailing = {4, 5, 6};
            write_file_atomic(first.path / "A2.dga", encode_cel(dga_doc));
            blank(last.path / "X.cel", depth);
            std::filesystem::create_directories(empty.path / "A9999.cel" / "unused");
            write_file_atomic(empty.path / "note.txt", Bytes{8});
            // Observe only this fixture's platform directory discovery order. The
            // expected global numbered sequence below is an independent literal.
            auto expected = discovered(first.path);
            expected.push_back(last.path / "X.cel");
            const std::vector<std::string> names{"A9998.cel", "A9999.cel", "A10000.cel", "A0000.cel"};
            std::vector<Bytes> originals;
            for (const auto& input : expected)
                originals.push_back(read_file(input));
            auto model = folder_numbered_set({first.path, empty.path, last.path}, out.path, 9998, 0);
            const auto frozen = model;
            auto rt = runtime();
            std::vector<std::filesystem::path> callbacks;
            rt.file_completed = [&](std::size_t index, const auto& path) {
                callbacks.push_back(path);
                check(path == expected[index] && std::filesystem::exists(out.path / names[index]),
                      "folder-numbered callback observes literal global sequence and original input path");
                check(std::filesystem::is_directory(out.path / "sub" / "empty"),
                      "first eligible root prepares every descendant including empty ones before flat save");
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            if (!result.completed)
                std::cerr << result.error << '\n';
            check(result.completed && result.files.size() == 4 && callbacks == expected && model == frozen,
                  "DFS files and stored root order share one unchanged recipe counter across empty roots");
            for (std::size_t i = 0; i < names.size(); ++i) {
                const auto decoded = decode_cel(read_file(out.path / names[i]));
                check(result.files[i].path == expected[i] && result.files[i].output_path == out.path / names[i] &&
                          result.files[i].saved && decoded.active_plane()->raster->depth == depth &&
                          decoded.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                      "folder-numbered output is flat with preserved depth and actual BFIL writes");
                check(read_file(expected[i]) == originals[i],
                      "folder-numbered run preserves every original input byte");
            }
            check(
                !std::filesystem::exists(out.path / "sub" / "B2.cel") &&
                    !std::filesystem::exists(out.path / first.path.filename()) &&
                    !std::filesystem::exists(out.path / "A9999.cel" / "unused"),
                "original basenames never become planned destinations and zero-eligible root descendants are ignored");
            {
                Directory output;
                auto no_work = folder_numbered_set({first.path, last.path}, output.path, 7, 0);
                for (auto& item : no_work.lists[0].list->items)
                    if (auto* fill_item = std::get_if<ConsecutiveFillItem>(&item.value))
                        fill_item->selected = 0;
                std::get<BatchOutputItem>(no_work.lists[0].list->items.back().value).extension = "DgA";
                const auto saved = execute_batch_set_files(no_work, 0, runtime());
                const auto bytes = read_file(output.path / "A0010.DgA");
                check(
                    saved.completed && saved.files.size() == 4 && saved.files[0].executed_items == 0 &&
                        saved.files[0].changed_pixels == 0 && bytes[1] == 0x44 && bytes[2] == 0x47 &&
                        bytes[3] == 0x41 && decode_cel(bytes).active_plane()->raster->depth == depth,
                    "folder force0 initial1219 saves without selected BFIL work and respects mixed-case output magic");
            }
            {
                Directory output;
                std::stop_source stop;
                auto cancel = runtime();
                cancel.file_completed = [&](std::size_t, const auto&) { stop.request_stop(); };
                const auto stopped = execute_batch_set_files(
                    folder_numbered_set({first.path, last.path}, output.path, 7, 0), 0, cancel, stop.get_token());
                check(stopped.cancelled && stopped.files.size() == 1 && stopped.files[0].saved &&
                          std::filesystem::exists(output.path / "A0007.cel") &&
                          !std::filesystem::exists(output.path / "A0008.cel") &&
                          std::filesystem::is_directory(output.path / "sub" / "empty"),
                      "folder-numbered cancellation retains completed flat output and prepared root descendants");
            }
            {
                Directory output;
                auto abort = runtime();
                abort.fill_provider = [&](std::size_t file, std::size_t) {
                    if (file == 3)
                        throw std::runtime_error("later root failed");
                    return runtime().fill;
                };
                const auto failed =
                    execute_batch_set_files(folder_numbered_set({first.path, last.path}, output.path, 7, 0), 0, abort);
                check(!failed.completed && failed.files.size() == 4 && failed.files[2].saved &&
                          !failed.files[3].saved && std::filesystem::exists(output.path / "A0009.cel") &&
                          !std::filesystem::exists(output.path / "A0010.cel"),
                      "later root failure ends entire numbered run and preserves earlier root publications");
            }
            {
                Directory output;
                write_file_atomic(output.path / "a0008.CEL", Bytes{44});
                const auto failed = execute_batch_set_files(
                    folder_numbered_set({first.path, last.path}, output.path, 7, 0), 0, runtime());
                check(!failed.completed && failed.files.empty() &&
                          !std::filesystem::exists(output.path / "A0007.cel") &&
                          !std::filesystem::exists(output.path / "sub") &&
                          read_file(output.path / "a0008.CEL") == Bytes({44}),
                      "later flat name alias rejects complete folder manifest before first directory or file");
            }
        }
        for (int depth : {32, 64}) {
            for (const auto& catalog : {"catalog.mng", "catalog.MnG"}) {
                Directory input, out;
                blank(input.path / "A.cel", depth);
                blank(input.path / "B.cel", depth);
                std::filesystem::create_directories(input.path / catalog / "empty");
                const auto first = read_file(input.path / "A.cel"), second = read_file(input.path / "B.cel");
                const auto result =
                    execute_batch_set_files(folder_numbered_set({input.path}, out.path, 7, 0), 0, runtime());
                check(result.completed && result.files.size() == 2 && std::filesystem::exists(out.path / "A0007.cel") &&
                          std::filesystem::is_directory(out.path / catalog / "empty") &&
                          read_file(input.path / "A.cel") == first && read_file(input.path / "B.cel") == second,
                      "MNG-named descendant directory accompanies flat numbered output without becoming a catalog");
                Directory mirror;
                const auto mirrored = execute_batch_set_files(folder_set({input.path}, mirror.path), 0, runtime());
                check(mirrored.completed && mirrored.files.size() == 2 &&
                          std::filesystem::is_directory(mirror.path / catalog / "empty") &&
                          std::filesystem::exists(mirror.path / "A.cel") &&
                          std::filesystem::exists(mirror.path / "B.cel"),
                      "mirror output retains root MNG-named directories without numbered catalog restriction");
            }
            {
                Directory input, out;
                blank(input.path / "A.cel", depth);
                blank(input.path / "B.cel", depth);
                std::filesystem::create_directories(input.path / "sub" / "catalog.MNG" / "empty");
                const auto result =
                    execute_batch_set_files(folder_numbered_set({input.path}, out.path, 7, 0), 0, runtime());
                check(
                    result.completed && result.files.size() == 2 && result.files[1].saved &&
                        std::filesystem::is_directory(out.path / "sub" / "catalog.MNG" / "empty") &&
                        std::filesystem::exists(out.path / "A0007.cel") &&
                        std::filesystem::exists(out.path / "A0008.cel"),
                    "scheduled nested MNG directory remains outside root-only catalog restriction through second save");
            }
            {
                Directory empty, input, out;
                std::filesystem::create_directories(empty.path / "catalog.mng" / "empty");
                blank(input.path / "A.cel", depth);
                const auto result = execute_batch_set_files(
                    folder_numbered_set({empty.path, input.path}, out.path, 7, 0), 0, runtime());
                check(result.completed && result.files.size() == 1 &&
                          result.files[0].output_path == out.path / "A0007.cel" &&
                          !std::filesystem::exists(out.path / "catalog.mng"),
                      "zero-eligible root does not schedule its MNG directory or block a later numbered root");
            }
            {
                Directory input, out;
                blank(input.path / "A.cel", depth);
                blank(input.path / "B.cel", depth);
                std::filesystem::create_directories(input.path / ".mng" / "empty");
                std::filesystem::create_directory(input.path / ".hidden.MnG");
                const auto result =
                    execute_batch_set_files(folder_numbered_set({input.path}, out.path, 7, 0), 0, runtime());
                check(result.completed && result.files.size() == 2 && result.files[1].saved &&
                          !std::filesystem::exists(out.path / ".mng") &&
                          !std::filesystem::exists(out.path / ".hidden.MnG"),
                      "dot-hidden input MNG directories including exact dot-mng are skipped rather than scheduled");
            }
#ifdef __APPLE__
            {
                Directory input, out;
                blank(input.path / "A.cel", depth);
                blank(input.path / "B.cel", depth);
                std::filesystem::create_directory(input.path / "flag.MNG");
                if (::chflags((input.path / "flag.MNG").c_str(), UF_HIDDEN) != 0)
                    throw std::runtime_error("hidden MNG fixture");
                const auto result =
                    execute_batch_set_files(folder_numbered_set({input.path}, out.path, 7, 0), 0, runtime());
                check(result.completed && result.files.size() == 2 && result.files[1].saved &&
                          !std::filesystem::exists(out.path / "flag.MNG"),
                      "UF_HIDDEN MNG input directory does not enter numbered output plan");
            }
#endif
        }
        {
            Directory one, two, three, out;
            for (const auto* root : {&one, &two, &three})
                blank(root->path / "Same.cel", 32);
            const auto result = execute_batch_set_files(
                folder_numbered_set({one.path, two.path, three.path}, out.path, -9999, -42), 0, runtime());
            check(
                result.completed && result.files.size() == 3 &&
                    result.files[0].output_path == out.path / "A-9999.cel" &&
                    result.files[1].output_path == out.path / "A-10000.cel" &&
                    result.files[2].output_path == out.path / "A0000.cel",
                "same basenames across roots get unique descending numbers and native zero wrap remains a valid destination");
        }
        {
            Directory input, out;
            std::filesystem::create_directory(input.path / "nested");
            blank(input.path / "nested" / "Same.cel", 32);
            const auto original = read_file(input.path / "nested" / "Same.cel");
            const auto result = execute_batch_set_files(
                folder_numbered_set({input.path, input.path / "nested", input.path}, out.path, 7, 0), 0, runtime());
            check(result.completed && result.files.size() == 3 && result.files[0].path == result.files[1].path &&
                      result.files[1].path == result.files[2].path && std::filesystem::exists(out.path / "A0007.cel") &&
                      std::filesystem::exists(out.path / "A0008.cel") &&
                      std::filesystem::exists(out.path / "A0009.cel") &&
                      std::filesystem::is_directory(out.path / "nested") &&
                      read_file(input.path / "nested" / "Same.cel") == original,
                  "repeated and overlapping roots reread same source with distinct numbered outputs");
        }
        for (bool cross_root : {false, true}) {
            Directory one, two, out;
            blank(one.path / "First.cel", 32);
            std::filesystem::create_directories((cross_root ? two.path : one.path) / "a0008.CEL" / "empty");
            blank(two.path / "Second.cel", 32);
            const auto result =
                execute_batch_set_files(folder_numbered_set({one.path, two.path}, out.path, 7, 0), 0, runtime());
            check(!result.completed && result.files.size() == 1 && result.files[0].saved &&
                      std::filesystem::exists(out.path / "A0007.cel"),
                  "later-root flat-name directory conflict retains the first root publication");
        }
        {
            Directory one, two, out;
            blank(one.path / "First.cel", 32);
            blank(two.path / "Second.cel", 32);
            std::filesystem::create_directory(two.path / "empty");
            auto rt = runtime();
            rt.file_completed = [&](std::size_t file, const auto&) {
                if (file == 0)
                    std::filesystem::create_directory(out.path / "EMPTY");
            };
            const auto result =
                execute_batch_set_files(folder_numbered_set({one.path, two.path}, out.path, 7, 0), 0, rt);
            check(!result.completed && result.files.size() == 1 && result.files[0].saved &&
                      read_file(out.path / "A0007.cel").size() > 0 &&
                      !std::filesystem::exists(out.path / "A0008.cel") && std::filesystem::is_empty(out.path / "EMPTY"),
                  "late second-root directory alias retains prior numbered publication and protects foreign directory");
        }
        {
            Directory input, out;
            blank(input.path / "First.cel", 32);
            std::filesystem::create_directory(input.path / "empty");
            const auto model = folder_numbered_set({input.path}, out.path, 7, 0);
            auto rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(input.path / "First.cel", Bytes{87});
                return runtime().fill;
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && std::filesystem::is_empty(out.path) &&
                      read_file(input.path / "First.cel") == Bytes({87}),
                  "folder-numbered stale source stops before descendant preparation or publication");
        }
        {
            Directory input, out;
            blank(input.path / "First.cel", 32);
            std::filesystem::create_directory(input.path / "empty");
            auto rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                write_file_atomic(out.path / "A0007.cel", Bytes{93});
                return runtime().fill;
            };
            const auto result = execute_batch_set_files(folder_numbered_set({input.path}, out.path, 7, 0), 0, rt);
            check(
                result.stale && !result.files[0].saved && !std::filesystem::exists(out.path / "empty") &&
                    read_file(out.path / "A0007.cel") == Bytes({93}),
                "folder-numbered late flat output collision preserves foreign bytes and leaves descendants uncreated");
        }
        {
            Directory first, empty, out;
            blank(first.path / "First.cel", 32);
            std::filesystem::create_directory(empty.path / "A0007.cel");
            std::filesystem::create_directory(empty.path / "EMPTY");
            const auto result =
                execute_batch_set_files(folder_numbered_set({empty.path, first.path}, out.path, 7, 0), 0, runtime());
            check(
                result.completed && result.files.size() == 1 && std::filesystem::exists(out.path / "A0007.cel") &&
                    !std::filesystem::exists(out.path / "EMPTY"),
                "zero-eligible leading root directory names neither conflict with later numbered file nor create output descendants");
        }
        {
            Directory first, second;
            blank(first.path / "Frame.cel", 32);
            std::filesystem::create_directory(second.path / "output");
            const auto result = execute_batch_set_files(
                folder_numbered_set({first.path, second.path}, second.path / "output", 7, 0), 0, runtime());
            check(
                !result.completed && result.files.empty() && std::filesystem::is_empty(second.path / "output"),
                "folder numbered output must remain outside every stored input root even if later root is otherwise empty");
        }
        {
            Directory input, out;
            const auto source = input.path / "Failure.cel";
            auto data = make_document(3, 3, 32);
            data.layers[0].planes[0].common.opacity_mode = 2;
            write_file_atomic(source, encode_cel(data));
            const auto bytes = read_file(source);
            const auto model = numbered_set({source}, out.path, 7, 0);
            const auto result = execute_batch_set_files(model, 0, runtime());
            check(!result.completed && !result.files[0].saved && result.files[0].executed_items == 0 &&
                      std::filesystem::is_empty(out.path) && read_file(source) == bytes,
                  "actual selected BFIL target failure aborts before numbered output publication");
        }
        {
            Directory input, out;
            const auto source = input.path / "Same.cel";
            blank(source, 32);
            auto model = numbered_set({source, source}, out.path, 7, 0);
            auto rt = runtime();
            rt.file_completed = [&](std::size_t, const auto&) { write_file_atomic(source, Bytes{55}); };
            const auto result = execute_batch_set_files(model, 0, rt);
            check(result.stale && result.files.size() == 2 && result.files[0].saved && !result.files[1].saved &&
                      std::filesystem::exists(out.path / "A0007.cel") &&
                      !std::filesystem::exists(out.path / "A0008.cel") && read_file(source) == Bytes({55}),
                  "numbered repeated input has fixed manifest identity unlike Source0 overwrite fresh reads");
        }
        {
            Directory input, out;
            const auto source = input.path / "Frame.cel";
            blank(source, 32);
            auto model = numbered_set({source}, out.path, 7, 0);
            auto rt = runtime();
            rt.fill_provider = [&](std::size_t, std::size_t) {
                model.lists.clear();
                return runtime().fill;
            };
            const auto result = execute_batch_set_files(model, 0, rt);
            check(result.stale && !result.files[0].saved && std::filesystem::is_empty(out.path),
                  "numbered callback mutation cannot alter frozen recipe or publish candidate");
        }
        {
            Directory input, out;
            const auto source = input.path / "Frame.cel";
            blank(source, 32);
            auto model = numbered_set({source}, out.path, 7, 0);
            std::get<BatchOutputItem>(model.lists[0].list->items.back().value).divide_flag = 1;
            check(execute_batch_set_files(model, 0, runtime()).completed &&
                      std::filesystem::exists(out.path / "A0007_01.cel"),
                  "numbered DivideFlag uses native division suffix");
            std::get<BatchOutputItem>(model.lists[0].list->items.back().value).divide_flag = 0;
            std::get<BatchOutputItem>(model.lists[0].list->items.back().value).cut_folder_name = "cut";
            check(execute_batch_set_files(model, 0, runtime()).completed &&
                      std::filesystem::exists(out.path / "A0007.cel"),
                  "CutFolderName is ignored when no management catalog was found");
        }
#ifdef __APPLE__
        {
            Directory input, out;
            const auto source = input.path / "Frame.cel";
            blank(source, 32);
            const auto foreign = out.path / std::filesystem::path("\xe2\x84\xaa"
                                                                  "0007.cel");
            write_file_atomic(foreign, Bytes{23});
            check(std::filesystem::exists(out.path / "K0007.cel"),
                  "numbered ASCII prefix shares actual macOS Unicode alias");
            const auto result = execute_batch_set_files(numbered_set({source}, out.path, 7, 0, "K"), 0, runtime());
            check(!result.completed && result.files.empty() && read_file(foreign) == Bytes({23}),
                  "numbered actual filesystem alias rejects entire manifest before writes");
        }
#endif
        std::cout << checks << " batch set checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
