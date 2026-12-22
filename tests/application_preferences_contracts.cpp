#include "retas/application_preferences.hpp"
#include "retas/byte_storage.hpp"
#include <thread>
#include <atomic>
#ifndef _WIN32
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "retas/document.hpp"
#include "retas/paper_preferences.hpp"
#include <chrono>
#include <iostream>

namespace {
using namespace retas;
int checks{};
void* emergency_buffer{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
void preferences(const std::filesystem::path& root) {
    const auto defaults = default_application_preferences("cache", 50);
    check(defaults.size() == 58, "all ordinary PrefInfo fields are represented");
    check(std::get<std::int32_t>(defaults.at("UndoCount")) == 10 && std::get<double>(defaults.at("UndoTime")) == .2,
          "history constructor defaults");
    check(load_application_preferences(root, defaults) == defaults, "missing owner retains caller defaults");
    auto p = defaults;
    p["NewFileName"] = std::string("画稿");
    p["UseMmForTool"] = std::int32_t(-7);
    p["TransColor"] = std::uint64_t(0x0123456789abcdefull);
    save_application_preferences(root, p, {65001});
    check(load_application_preferences(root, defaults, {65001}) == p,
          "all58 types and Unicode round trip with raw flags and packed color");
    auto host = NativePreferenceHost::open(root, "PrefInfo", 2, {65001});
    host->append({ascii("Unknown"), Bytes{1, 2, 3}});
    host->close();
    save_application_preferences(root, {{"UndoCount", std::int32_t(2)}}, {65001});
    host = NativePreferenceHost::open(root, "PrefInfo", 1, {65001});
    check(host->lookup(ascii("Unknown"), 3).status == PrefLookupStatus::Found,
          "rewriting known field retains unknown record");
    host->close();
    host = NativePreferenceHost::open(root, "PrefInfo", 2, {65001});
    host->append({ascii("UndoCount"), Bytes{0, 1}});
    host->append({ascii("UndoCount"), pref_i32_payload(5)});
    host->close();
    check(std::get<std::int32_t>(load_application_preferences(root, defaults, {65001}).at("UndoCount")) == 10,
          "wrong-width first duplicate retains default");
    const auto bytes = read_file(root / "PrefInfo/pref.pff");
    rejects([&] { save_application_preferences(root, {{"UndoCount", 1.0}}, {65001}); },
            "wrong type rejects before output");
    check(read_file(root / "PrefInfo/pref.pff") == bytes, "invalid field does not alter persisted owner");
    p = defaults;
    check(next_document_name(p) == "untitled0001" && std::get<std::int32_t>(p.at("NewFileNumber")) == 2,
          "native name and increment");
    p["NewFileNumber"] = std::int32_t(-1);
    p["IncrementFileNumber"] = std::int32_t(0);
    check(next_document_name(p) == "untitled-001" && std::get<std::int32_t>(p.at("NewFileNumber")) == -2,
          "signed formatting and decrement");
    p["NewFileNumber"] = std::int32_t(-9999);
    next_document_name(p);
    check(std::get<std::int32_t>(p.at("NewFileNumber")) == -9999, "counter stops at lower boundary");
}
void history() {
    for (std::size_t limit : {0, 1, 2}) {
        Document doc(make_document(8, 8));
        doc.set_history_limit(limit);
        for (int i = 0; i < 3; ++i)
            doc.transact("pixel",
                         [&](DocumentData& d) { d.active_plane()->raster->set_pixel(i, 0, Pixel::rgba8(255, 0, 0)); });
        int n{};
        while (doc.can_undo()) {
            doc.undo();
            ++n;
        }
        check(n == int(limit), "top-level content history observes limit");
        while (doc.can_redo())
            doc.redo();
        check(doc.history_limit() == limit, "replay keeps configured limit");
        doc.set_region_selection(rectangle_selection({0, 0, 3, 1}));
        const auto original = *doc.data.active_plane()->raster;
        auto remainder = doc.data;
        for (int x = 0; x < 3; ++x)
            remainder.active_plane()->raster->set_pixel(x, 0, Pixel{});
        check(doc.cut_selection(remainder, "cut"), "cut creates compound content/selection operation");
        check(doc.can_undo() == bool(limit), "zero limit publishes cut without undo");
        if (limit) {
            doc.undo();
            check(doc.data.active_plane()->raster->same_pixels(original) && doc.region_selection.active(),
                  "one compound undo restores every pixel and selection child");
            doc.redo();
            check(!doc.region_selection.active() && !doc.data.active_plane()->raster->pixel(0, 0).a,
                  "compound redo reapplies content and selection");
        }
        check(doc.history_limit() == limit, "compound replay preserves limit");
        doc.select_color(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "select color");
        doc.select_region(cleared_selection(), "deselect");
        check(doc.history_limit() == limit, "selection candidate preserves limit");
        if (limit) {
            check(doc.can_undo(), "selection retained");
            doc.set_history_limit(limit);
            check(doc.can_undo(), "same limit retains history");
        }
        doc.set_history_limit(3);
        check(!doc.can_undo() && !doc.can_redo(), "changed count clears undo and redo");
    }
}
void compression(const std::filesystem::path& root) {
    auto data = make_document(16, 16);
    data.active_plane()->raster->set_pixel(3, 4, Pixel::rgba8(50, 60, 70));
    std::size_t raw_size{};
    for (int level : {0, -1, 1, 6, 9}) {
        const auto bytes = encode_cel(data, SavePolicy::LegacyCanonical, false, level);
        const auto loaded = decode_cel(bytes);
        check(loaded.active_plane()->raster->same_pixels(*data.active_plane()->raster),
              "all compression policies reopen identical pixels");
        if (level == 0)
            raw_size = bytes.size();
        else
            check(bytes.size() < raw_size, "nonzero compression reduces repetitive tile bytes");
    }
    rejects([&] { encode_cel(data, SavePolicy::LegacyCanonical, false, 10); }, "invalid compression rejected");
    Document live(data);
    live.data.layers[0].common.flags[2] = 1;
    live.data.active_plane()->common.flags[2] = 1;
    live.set_region_selection(rectangle_selection({0, 0, 8, 8}));
    check(live.begin_floating_selection_move("move"), "compression failure witness has floating content");
    const auto floating = live.floating_selection();
    const auto generation = live.state_generation();
    const auto pixels = *live.data.active_plane()->raster;
    const auto undo = live.can_undo();
    const auto destination = root / "unchanged.cel";
    write_file_atomic(destination, Bytes{1, 2, 3});
    rejects([&] { live.save(destination, SavePolicy::LegacyCanonical, 10); },
            "invalid save compression rejects before floating settlement");
    check(live.floating_selection() == floating && live.state_generation() == generation && live.can_undo() == undo &&
              live.data.active_plane()->raster->same_pixels(pixels) && read_file(destination) == Bytes{1, 2, 3},
          "failed compression preserves floating state, pixels, history, generation and target");
}
void memory_storage(const std::filesystem::path& root) {
    const auto [total, available] = physical_memory_status();
    check(total > 0 && available <= total, "physical memory reporting returns usable byte counts");
    check(native_vm_memory_budget(0, 1, 1001, 900) == 500, "automatic VM mode ignores stored manual percent");
    check(native_vm_memory_budget(1, 10, 1001, 900) == 200 && native_vm_memory_budget(1, 99, 1001, 900) == 800,
          "manual VM uses floor(total/100) and20..80 percent bounds");
    check(native_vm_memory_budget(0, 50, UINT64_MAX, 0) == 0x7fffffffu &&
              native_vm_memory_budget(2, 50, 1000, 1000) == 0,
          "VM budget caps at signed32 maximum and unknown mode is zero");
    std::filesystem::create_directories(root);
    auto data = make_document(256, 256);
    data.active_plane()->raster->set_pixel(4, 7, Pixel::rgba8(11, 22, 33));
    const auto baseline = encode_cel(data);
    configure_byte_storage({true, 32768, 8192, root});
    {
        Bytes heap(16384, 17), backed(32768, 29);
        const auto usage = byte_storage_usage();
        check(usage.resident == 16384 && usage.backed == 32768 && usage.allocations == 2,
              "resident allowance selects heap and real file-backed buffers");
        backed.resize(65536, 41);
        check(backed[0] == 29 && backed[32767] == 29 && backed.back() == 41,
              "file-backed vector reallocation preserves and initializes bytes");
        const auto encoded = encode_cel(data);
        check(encoded == baseline, "file-backed archive generation is byte-identical");
        const auto decoded = decode_cel(encoded);
        check(decoded.active_plane()->raster->pixel(4, 7) == Pixel::rgba8(11, 22, 33),
              "native raster decode reads file-backed buffers");
        configure_byte_storage({});
        check(backed[0] == 29, "configuration changes preserve existing mappings");
    }
    check(byte_storage_usage().allocations == 0 && byte_storage_usage().backed == 0 &&
              byte_storage_usage().resident == 0,
          "all mapping and resident reservations release exactly once");
    configure_byte_storage({true, 32768, 8192, root});
    std::atomic<bool> valid{true};
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                try {
                    for (int n = 0; n < 8; ++n) {
                        Bytes bytes(32768, std::uint8_t(t + n));
                        Bytes copy = bytes;
                        if (copy != bytes)
                            valid = false;
                    }
                } catch (...) {
                    valid = false;
                }
            });
    }
    check(valid && byte_storage_usage().allocations == 0,
          "concurrent file-backed allocations preserve data and release ownership");
    const auto removed = root / "removed";
    std::filesystem::create_directory(removed);
    configure_byte_storage({true, 0, 8192, removed});
    std::filesystem::remove(removed);
    bool resource_failure = false;
    try {
        Bytes bytes(8192);
    } catch (const std::bad_alloc&) {
        resource_failure = true;
    }
    check(resource_failure, "backing creation failure propagates as allocation failure before publication");
    check(byte_storage_usage().allocations == 0 && byte_storage_usage().resident == 0,
          "failed backing allocation leaves no reservation");
    configure_byte_storage({});
#ifndef _WIN32
    const auto child = fork();
    if (child == 0) {
        struct rlimit limit{};
        if (getrlimit(RLIMIT_FSIZE, &limit) != 0)
            _exit(2);
        limit.rlim_cur = 4096;
        if (setrlimit(RLIMIT_FSIZE, &limit) != 0)
            _exit(3);
        try {
            configure_byte_storage({true, 0, 8192, root});
            Bytes bytes(8192);
            _exit(4);
        } catch (const std::exception&) {
            _exit(byte_storage_usage().allocations == 0 ? 0 : 5);
        }
    }
    check(child > 0, "VM resource-limit child starts");
    int status{};
    check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "file-size limit raises an allocation error instead of SIGXFSZ");
#endif
#ifndef _WIN32
    const auto recovery = fork();
    if (recovery == 0) {
        alarm(5);
        configure_byte_storage({true, UINT64_MAX, 8192, root});
        emergency_buffer = byte_storage_detail::allocate(16384);
        std::set_new_handler([] {
            byte_storage_detail::deallocate(emergency_buffer);
            emergency_buffer = nullptr;
            throw std::bad_alloc();
        });
        try {
            auto* impossible = byte_storage_detail::allocate(SIZE_MAX - 16384);
            byte_storage_detail::deallocate(impossible);
            _exit(2);
        } catch (const std::bad_alloc&) {
            const auto usage = byte_storage_usage();
            _exit(!emergency_buffer && !usage.allocations && !usage.resident && !usage.backed ? 0 : 3);
        } catch (...) {
            _exit(4);
        }
    }
    check(recovery > 0, "VM allocation recovery child starts");
    int recovery_status{};
    check(waitpid(recovery, &recovery_status, 0) == recovery && WIFEXITED(recovery_status) &&
              WEXITSTATUS(recovery_status) == 0,
          "new_handler can release cached Bytes without deadlock and failed reservation rolls back");
#endif
    check(std::filesystem::is_empty(root), "temporary VM files leave no persistent artifact");
}

void papers(const std::filesystem::path& root) {
    auto values = default_paper_preferences();
    check(values.papers.size() == 4 && values.current == 3, "four paper constructors and default selection");
    const std::array<std::array<int, 2>, 4> sizes{{{1506, 1130}, {1530, 1148}, {1502, 1127}, {1280, 960}}};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto b = paper_preference_base(values.papers[i]);
        check(b.width() == sizes[i][0] && b.height() == sizes[i][1], "paper separately rounds frame and margins");
        check(b.lengths[14] == b.lengths[0] && b.lengths[15] == b.lengths[1] && b.frame_mode == 1,
              "paper base keeps full-canvas copies and frame mode");
    }
    const auto expanded = paper_preference_base(values.papers[0], {200, 2, 1, 1});
    check(expanded.dpi == 72 && expanded.scale == 200 && expanded.width() == 1394 && expanded.height() == 566 &&
              expanded.lengths[2].value == 377 && expanded.lengths[3].value == 283,
          "paper creation applies percentage before individual rounding and ratio before margins");
    const auto bottom = paper_preference_base(values.papers[0], {200, 2, 1, 3});
    check(bottom.lengths[2].value == 1017 && bottom.lengths[3].value == 283 &&
              bottom.lengths[4] == values.papers[0].lengths[0],
          "paper placement changes origin without scaling stored physical frame lengths");
    const auto bytes = paper_preference_length({1.0, 1, 144});
    check(bytes.size() == 24 && bytes[6] == 0xf0 && bytes[7] == 0x3f && bytes[8] == 1 && bytes[12] == 0 &&
              bytes[23] == 0x40,
          "PFF Length is24-byte LE x86 object with zero padding");
    check(load_paper_preference_length(paper_preference_length({2, -2, 0}), {1, 1, 144}) == Length{2, 1, 144},
          "Length assignment retains unit and DPI on native sentinels");
    save_paper_preferences(root, values, {65001});
    check(load_paper_preferences(root, {65001}) == values, "all paper owners and13 fields round trip");
    auto leaf = NativePreferenceHost::open(root, "PrefInfo\\Paper2", 2, {65001});
    leaf->append({ascii("PaperMarginLeft"), Bytes{1, 2}});
    leaf->close();
    auto compacted = load_paper_preferences(root, {65001});
    check(compacted.papers.size() == 3 && compacted.papers[1].name == values.papers[2].name && compacted.current == 0,
          "invalid mandatory leaf is skipped and current is checked after compaction");
    auto host = NativePreferenceHost::open(root, "PrefInfo", 2, {65001});
    host->append({ascii("PaperCurrent"), pref_i32_payload(-1)});
    host->close();
    check(load_paper_preferences(root, {65001}).current == -1, "negative native current retained as transport");
    host = NativePreferenceHost::open(root, "PrefInfo", 2, {65001});
    host->append({ascii("PaperCount"), pref_i32_payload(257)});
    host->close();
    rejects([&] { load_paper_preferences(root, {65001}); }, "hostile paper count rejected");
    values.papers[0].lengths[0].value = -1;
    rejects([&] { paper_preference_base(values.papers[0]); }, "negative paper extent cannot create document");
    values.papers[0].lengths[0] = {-.9999, 0, 144};
    rejects([&] { paper_preference_base(values.papers[0]); },
            "negative near-integer width rejects before native rounding can turn it positive");
}
}  // namespace
int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("retas-pref-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        preferences(root);
        history();
        compression(root);
        papers(root / "paper");
        memory_storage(root / "vm");
        std::filesystem::remove_all(root);
        std::cout << checks << " application preference checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::filesystem::remove_all(root);
        std::cerr << e.what() << '\n';
        return 1;
    }
}
