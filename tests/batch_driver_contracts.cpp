#include "retas/batch_set.hpp"
#include "retas/motion_check.hpp"
#include "retas/layer_plane.hpp"
#include "retas/plane_operations.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include <algorithm>
#include <iostream>
#ifdef _WIN32
#include "windows_batch_fixtures.hpp"
#else
#include <unistd.h>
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
    Directory() {
#ifdef _WIN32
        path = windows_batch_fixture::directory();
#else
        char p[] = "/tmp/paintman-batch-driver-XXXXXX";
        const auto value = ::mkdtemp(p);
        if (!value)
            throw std::runtime_error("mkdtemp");
        path = std::filesystem::canonical(value);
#endif
    }
    ~Directory() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};
BatchOperationItem operation(int kind) {
    auto p = default_batch_operation(kind);
    p.common.layers[0].check = 1;
    return p;
}
void integer(BatchOperationItem& item, std::string_view key, int value) {
    for (auto& p : item.parameters)
        if (p.label == ascii(key)) {
            p.payload = pref_i32_payload(value);
            return;
        }
    throw std::runtime_error("Unknown test parameter");
}
BatchSet recipe(std::vector<int> kinds = {35}) {
    BatchSet set;
    BatchList list;
    BatchInputItem input;
    input.source_kind = 0;
    list.items.push_back({1, true, 1, 0, input});
    for (int kind : kinds)
        list.items.push_back({kind, true, 1, 0, operation(kind)});
    list.items.push_back({2, true, 1, 0, BatchOutputItem{}});
    set.lists = {{0, list}};
    return set;
}
BatchInputItem& input(BatchSet& set) {
    return std::get<BatchInputItem>(set.lists[0].list->items.front().value);
}
BatchOutputItem& output(BatchSet& set) {
    return std::get<BatchOutputItem>(set.lists[0].list->items.back().value);
}
BatchDecodedImage image(int width = 5, int height = 1) {
    return {make_document(width, height, 32), {}};
}
void blank(const std::filesystem::path& path) {
    write_file_atomic(path, encode_cel(image().data));
}
CelSequenceProviders providers(std::vector<std::filesystem::path>& loaded, int& saves, CloseSaveResponse decision) {
    CelSequenceProviders p;
    p.load = [&](const auto& path, std::stop_token) -> std::optional<BatchDecodedImage> {
        loaded.push_back(path);
        return BatchDecodedImage{decode_cel(read_file(path)), {}};
    };
    p.settle = [decision](const auto&) { return decision; };
    p.save = [&](const auto& path, const auto& data, const auto&, std::stop_token) -> std::optional<Bytes> {
        ++saves;
        const auto bytes = encode_cel(data);
        write_file_atomic(path, bytes);
        return bytes;
    };
    return p;
}
void drivers() {
    auto set = recipe({35, 3});
    auto& contrast = std::get<BatchOperationItem>(set.lists[0].list->items[2].value);
    contrast.common.make_adjust = 1;
    Document doc(image().data);
    output(set).wait_time = 99999;
    output(set).path = "/invalid/ignored";
    auto result = execute_batch_set_current(doc, set, 0, {});
    check(result.completed && result.files[0].native_status == 1 && result.files[0].executed_items == 2,
          "current driver overwrites1219 with last1 and ignores Output/Wait");
    check(doc.data.layers.size() == 2 && doc.can_undo(), "current driver owns per-item history");
    doc.undo();
    check(doc.data.layers.size() == 1, "current driver typed Adjust undo");
    std::swap(set.lists[0].list->items[1], set.lists[0].list->items[2]);
    Document reversed(image().data);
    result = execute_batch_set_current(reversed, set, 0, {});
    check(result.completed && result.files[0].native_status == 1219, "later1219 overwrites earlier1");
    auto settings = recipe();
    std::get<BatchOperationItem>(settings.lists[0].list->items[1].value).common.show_dialog = 1;
    BatchSetRuntime rt;
    rt.settings_provider = [](auto, auto, const auto&) -> std::optional<BatchItemSlot> { return {}; };
    Document cancelled(image().data);
    result = execute_batch_set_current(cancelled, settings, 0, rt);
    check(!result.completed && result.files[0].native_status == 2 && result.files[0].executed_items == 0,
          "accepted settings Cancel aborts before worker");
    rt.settings_provider = [](auto, auto, const auto& source) -> std::optional<BatchItemSlot> {
        auto out = source;
        integer(std::get<BatchOperationItem>(out.value), "ShowLayer", -7);
        return out;
    };
    result = execute_batch_set_current(cancelled, settings, 0, rt);
    check(result.completed && cancelled.data.layers[0].common.flags[1] == -7,
          "accepted settings replace only the private item");
    Document stale(image().data);
    rt.settings_provider = [&](auto, auto, const auto& source) -> std::optional<BatchItemSlot> {
        stale.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
        return source;
    };
    result = execute_batch_set_current(stale, settings, 0, rt);
    check(result.stale && !result.completed && stale.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(1, 2, 3),
          "current callback alias mutation is stale and retains newer data");
    Directory a, b;
    blank(a.path / "A.cel");
    auto folders = recipe();
    input(folders).source_kind = 1;
    input(folders).folders = {a.path.string(), b.path.string()};
    BatchSetRuntime dynamic;
    dynamic.file_completed = [&](std::size_t n, const auto&) {
        if (n == 0)
            blank(b.path / "Created.cel");
    };
    result = execute_batch_set_files(folders, 0, dynamic);
    check(result.completed && result.files.size() == 2 && result.files[1].path == b.path / "Created.cel",
          "Source1 discovers the next root after prior callbacks");
    auto dormant = recipe();
    input(dormant).source_kind = 3;
    output(dormant).path = "/invalid";
    output(dormant).wait_time = 999999;
    result = execute_batch_set_files(dormant, 0, {});
    check(result.completed && result.files.empty(), "Source3 dormant branch performs no I/O or Wait");
    Directory io;
    blank(io.path / "Good.cel");
    write_file_atomic(io.path / "Bad.raw", Bytes{1, 2});
    blank(io.path / "Later.cel");
    auto bad = recipe();
    input(bad).files = {(io.path / "Good.cel").string(), (io.path / "Bad.raw").string(),
                        (io.path / "Later.cel").string()};
    output(bad).source_kind = 1;
    output(bad).path = io.path.string();
    output(bad).extension = "dga";
    result = execute_batch_set_files(bad, 0, {});
    check(!result.completed && result.files.size() == 2 && result.files[0].saved &&
              !std::filesystem::exists(io.path / "Later.dga"),
          "ordinary Open failure stops the complete loop after prior publication");
}
void budgets() {
    auto data = make_document(1024, 1024, 32);
    data.layers.push_back(data.layers[0]);
    data.layers.push_back(data.layers[0]);
    for (auto& l : data.layers) {
        l.common.runtime_identity = next_element_identity();
        for (auto& p : l.planes)
            p.common.runtime_identity = next_element_identity();
    }
    Document document(std::move(data));
    const auto generation = document.state_generation();
    const auto result = execute_batch_operation(document, 9, operation(9));
    check(result.status == 1219 && !result.cancelled && result.error.empty() && document.can_undo() &&
              document.state_generation() == generation + 3,
          "Batch commits one history entry per selected owner");
    for (auto& owner : document.data.layers)
        check(owner.planes[0].raster->tiles.size() == 16, "each owner gets its own filter output");
    for (int i = 2; i >= 0; --i) {
        document.undo();
        check(document.data.layers[i].planes[0].raster->tiles.empty(), "Undo steps through owners in reverse order");
    }
    check(!document.can_undo(), "three owners create exactly three undo entries");
    document.redo();
    check(document.data.layers[0].planes[0].raster->tiles.size() == 16, "typed redo restores the first output");
    auto colored = make_document(1024, 1024, 32);
    colored.active_plane()->raster->set_pixel(512, 512, Pixel::rgba8(20, 40, 60));
    Document one(colored);
    const auto first = execute_batch_operation(one, 9, operation(9));
    colored.layers.push_back(colored.layers[0]);
    colored.layers.push_back(colored.layers[0]);
    for (auto& l : colored.layers) {
        l.common.runtime_identity = next_element_identity();
        for (auto& p : l.planes)
            p.common.runtime_identity = next_element_identity();
    }
    Document batch(std::move(colored));
    const auto all = execute_batch_operation(batch, 9, operation(9));
    check(first.status == 1219 && first.changed_pixels > 0 && all.status == 1219 &&
              all.changed_pixels == 3 * first.changed_pixels,
          "batch totals include every committed owner");
    Document replacement_doc(make_document(257, 257, 64));
    auto replacement = operation(22);
    for (auto& field : replacement.parameters) {
        if (field.label == ascii("ColorSrc-0"))
            field.payload = pref_u64_payload(pack_plane_split_pff_color(Pixel{}));
        if (field.label == ascii("ColorDst-0"))
            field.payload = pref_u64_payload(pack_plane_split_pff_color(Pixel::rgba8(255, 0, 0)));
        if (field.label == ascii("Done-0"))
            field.payload = pref_i32_payload(1);
    }
    const auto changed = execute_batch_operation(replacement_doc, 22, replacement);
    check(changed.status == 1219 &&
              replacement_doc.data.active_plane()->raster->pixel(256, 256) == Pixel::rgba8(255, 0, 0) &&
              replacement_doc.can_undo(),
          "replacing a transparent class materializes even a partial edge tile");
    replacement_doc.undo();
    check(replacement_doc.data.active_plane()->raster->tiles.empty(),
          "replacement undo releases the materialized backing");
    auto mismatched = image().data;
    mismatched.layers[0].common.depth = 64;
    Document mask(std::move(mismatched));
    const auto mismatch = execute_batch_operation(mask, 25, operation(25));
    check(mismatch.status == 2 && !mismatch.error.empty() && !mask.can_undo() &&
              mask.data.layers[0].planes[0].raster->tiles.empty(),
          "Batch Mask owner/child depth mismatch rejects atomically");
    bool rejected{};
    try {
        (void)mask.capture_batch_filter_preview(0, FilterKind::Invert, {}, {{UINT64_MAX, UINT64_MAX}});
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, "public cumulative filter seed cannot underflow resource limits");
}
void sequence() {
    Directory dir;
    std::vector<std::filesystem::path> paths{dir.path / "A.cel", dir.path / "B.cel", dir.path / "C.cel"};
    for (const auto& p : paths)
        blank(p);
    std::vector<std::filesystem::path> loaded;
    int saves{};
    CelSequence sequence(paths, 1, image(), providers(loaded, saves, CloseSaveResponse::Discard));
    sequence.document().set_batch_layer_visibility(0, 0);
    auto set = recipe();
    input(set).source_kind = 2;
    BatchSetRuntime rt;
    rt.sequence = &sequence;
    rt.sequence_first = 1;
    rt.sequence_last = 2;
    const auto result = execute_batch_set_files(set, 0, rt);
    check(result.completed && result.files.size() == 2 && result.files[0].saved && result.files[1].saved && saves == 2,
          "Source2 navigates and saves inclusive range");
    check(result.sequence_restore_attempted && result.sequence_reloaded && sequence.index() == 1,
          "Source2 same-index restore follows native reload fallback");
    check(loaded.front() == paths[1] && loaded.back() == paths[1],
          "Source2 first Discard reloads before traversal and final cleanup reloads current file");
    loaded.clear();
    CelSequence aborted(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    aborted.document().set_batch_layer_visibility(0, 0);
    const auto identity = aborted.document().data.layers[0].common.runtime_identity;
    auto cancelled_batch = execute_batch_set_sequence(aborted, set, 0, rt);
    check(cancelled_batch.cancelled && !cancelled_batch.sequence_restore_attempted && loaded.empty() &&
              aborted.document().modified() && aborted.document().data.layers[0].common.runtime_identity == identity,
          "first Source2 Cancel preserves unsaved live ownership without cleanup reload");
    for (int mode : {0, 1}) {
        Directory destination;
        loaded.clear();
        CelSequence routed(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
        auto routed_set = recipe();
        input(routed_set).source_kind = 2;
        auto& out = output(routed_set);
        out.source_kind = mode;
        out.path = destination.path.string();
        out.extension = "cel";
        out.layer_name = "Z";
        out.number = 7;
        out.number_kind = 0;
        BatchSetRuntime routed_runtime;
        routed_runtime.sequence_first = 1;
        routed_runtime.sequence_last = 1;
        routed_runtime.file_completed = [&](auto, const auto&) {
            check(!routed.document().modified() &&
                      routed.document().path == (mode == 0 ? destination.path / "Z0007.cel" : paths[0]),
                  "Source2 Output0 prebind result and Output1 copy result are clean after publication");
        };
        const auto r = execute_batch_set_sequence(routed, routed_set, 0, routed_runtime);
        check(r.completed && r.files[0].saved && loaded.size() == 1,
              "clean Source2 skips initial reload and reloads once on unchanged final restore");
    }
    loaded.clear();
    const auto preview = run_cel_preview(sequence, 4);
    check(preview.navigated == 4 && sequence.index() == 2, "CEL_PREVIEW immediately wraps and retains final index");
    CelSequence single({paths[0]}, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    check(run_cel_preview(single, 5).navigated == 0, "single-frame CEL_PREVIEW stops at unchanged navigation");
    sequence.document().set_batch_layer_visibility(0, 0);
    CelSequence cancelled(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    cancelled.document().set_batch_layer_visibility(0, 0);
    check(cancelled.navigate(1) == CelNavigation::Cancelled && cancelled.index() == 0,
          "dirty navigation Cancel preserves live document and index");
}
void frames() {
    auto source = image();
    for (int x = 0; x < 5; ++x)
        source.data.active_plane()->raster->set_pixel(x, 0, Pixel::rgba8(10 + 10 * x, 0, 0));
    MotionFrameRequest request;
    request.fixed_area = {0, 0, 5, 1};
    request.settings.scale = 60;  // Height would round to1 under native rounding.
    auto frame = prepare_motion_check_frame(source.data, request);
    check(frame.width == 3 && frame.pixel(0, 0).r == 10 * 257 && frame.pixel(1, 0).r == 25 * 257 &&
              frame.pixel(2, 0).r == 40 * 257,
          "MotionCheck12-bit5-to3 bins drop the final source sample");
    source = image(2, 6);
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 2; ++x)
            source.data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(10 * y, 0, 0));
    request.fixed_area = {0, 0, 10, 6};
    request.settings.scale = 66.67;
    frame = prepare_motion_check_frame(source.data, request);
    check(frame.width == 7 && frame.height == 4 && frame.pixel(0, 2).r == 20 * 257 && frame.pixel(0, 3).r == 40 * 257,
          "MotionCheck Stretch6-to4 uses error phase0,1,2,4");
    source = image(1, 1);
    source.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(117, 117, 117, 128));
    request.fixed_area = {0, 0, 1, 1};
    request.settings.scale = 100;
    request.settings.background = 0x111111;
    frame = prepare_motion_check_frame(source.data, request);
    check(frame.pixel(0, 0) == Pixel::rgba8(67, 67, 67),
          "MotionCheck resolves explicit background with shift terminal after white composition");
    MotionCheckSettings prefs;
    prefs.show_score_layer = 0x1234;
    prefs.scale = -12;
    prefs.fps_index = 99;
    const PrefArchive old{{ascii("Unknown"), Bytes{3}}};
    const auto records = store_motion_check_preferences(prefs, old);
    check(load_motion_check_preferences(records) == prefs && records.back().label == ascii("Unknown"),
          "MotionCheck exact-width preferences retain raw values and unknown tail");
    auto malformed = records;
    malformed.insert(malformed.begin(), {ascii("FPSIndex"), Bytes{1}});
    check(load_motion_check_preferences(malformed).fps_index == 2,
          "MotionCheck first wrong-width record retains constructor value");
}
void playback() {
    Directory dir;
    std::vector<std::filesystem::path> paths{dir.path / "A.cel", dir.path / "B.cel", dir.path / "C.cel"};
    for (const auto& p : paths)
        blank(p);
    std::vector<std::filesystem::path> loaded;
    int saves{};
    CelSequence sequence(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    MotionCheckSession player(sequence, {});
    const int last = 6;
    auto event = player.tick(0, std::span(&last, 1));
    check(event.index == 0 && event.warming && event.deadline_ms == 41,
          "MotionCheck starts at range first and ignores warm-up navigation");
    event = player.tick(40);
    check(event.index == 0 && player.cached_frames() == 1, "MotionCheck waits for integer24fps period");
    event = player.tick(41);
    check(event.index == 1, "MotionCheck advances one frame at deadline");
    event = player.tick(1000);
    check(event.index == 2 && event.deadline_ms == 1041, "late timer advances once without catch-up");
    event = player.tick(1041);
    check(event.index == 0 && !event.warming && player.cached_frames() == 3 && loaded.size() == 2,
          "first cycle warms lazy cache exactly once per index");
    const int pause = 8;
    event = player.tick(1042, std::span(&pause, 1));
    check(!event.playing, "Pause accepted after warm-up");
    const int previous = 1;
    event = player.tick(2000, std::span(&previous, 1));
    check(event.index == 2 && !event.playing && loaded.size() == 2,
          "manual previous wraps with cached frame and pauses");
    const int fps = 16;
    event = player.tick(2001, std::span(&fps, 1));
    check(event.playing && event.deadline_ms == 2126 && player.settings().fps_index == 5,
          "FPS command selects8fps and resumes");
    const int play = 7, space = 32;
    player.tick(2002, std::span(&pause, 1));
    event = player.tick(2003, std::span(&play, 1));
    check(event.playing && event.index == 0 && event.deadline_ms == 2128,
          "Play from paused advances immediately and wraps");
    player.tick(2004, std::span(&space, 1));
    event = player.tick(2005, std::span(&space, 1));
    check(event.playing && event.index == 1, "Space from paused advances immediately before resuming");
    check(load_motion_check_preferences(player.close()).fps_index == 5, "normal close returns updated preferences");
    MotionFrameRequest request;
    request.settings.pause = 1;
    request.settings.pause_time = 2;
    MotionCheckSession blanked(sequence, request, {1, 2});
    blanked.tick(0);
    blanked.tick(41);
    event = blanked.tick(82);
    check(!event.blank && !event.warming && event.index == 0 && event.deadline_ms == 123,
          "first cycle wraps directly before pause is enabled");
    blanked.tick(123);
    event = blanked.tick(164);
    check(event.blank && event.deadline_ms == 2164, "blank pause begins only after a subsequent complete cycle");
    event = blanked.tick(2000, std::span(&last, 1));
    check(event.blank && event.index == 1, "blank phase ignores ordinary commands");
    const int escape = 27;
    check(blanked.tick(2001, std::span(&escape, 1)).exited, "Escape exits blank phase immediately");
}
void callback_boundaries() {
    Directory dir, out;
    std::vector<std::filesystem::path> paths{dir.path / "A.cel", dir.path / "B.cel"};
    for (const auto& p : paths)
        blank(p);
    std::vector<std::filesystem::path> loaded;
    int saves{};
    auto set = recipe();
    input(set).source_kind = 2;
    output(set).source_kind = 1;
    output(set).path = out.path.string();
    output(set).extension = "dga";
    std::get<BatchOperationItem>(set.lists[0].list->items[1].value).common.show_dialog = 1;
    CelSequence sequence(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    BatchSetRuntime runtime;
    runtime.sequence_first = runtime.sequence_last = 1;
    runtime.settings_provider = [&](auto, auto, const auto& source) -> std::optional<BatchItemSlot> {
        sequence.navigate(1);
        return source;
    };
    auto result = execute_batch_set_sequence(sequence, set, 0, runtime);
    check(!result.completed && !result.files[0].saved && std::filesystem::is_empty(out.path),
          "settings callback cannot navigate while Source2 borrows Document");
    std::get<BatchOperationItem>(set.lists[0].list->items[1].value).common.show_dialog = 0;
    auto* codec = const_cast<BatchImageCodec*>(runtime.codecs.find("dga"));
    const auto writer = codec->encode;
    codec->encode = [&](auto ext, const auto& data, const auto& context, auto stop) {
        sequence.navigate(1);
        return writer(ext, data, context, stop);
    };
    result = execute_batch_set_sequence(sequence, set, 0, runtime);
    check(!result.completed && !result.files[0].saved && std::filesystem::is_empty(out.path),
          "encoder callback cannot replace leased Document");
    codec->encode = [&](auto ext, const auto& data, const auto& context, auto stop) {
        sequence.document().data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(9, 8, 7));
        return writer(ext, data, context, stop);
    };
    result = execute_batch_set_sequence(sequence, set, 0, runtime);
    check(result.stale && !result.sequence_restore_attempted &&
              sequence.document().data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(9, 8, 7) &&
              std::filesystem::is_empty(out.path),
          "encoder live alias mutation is preserved and never published or discarded by cleanup");
    auto empty = recipe({});
    input(empty).source_kind = 2;
    output(empty) = output(set);
    CelSequence transient(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    transient.document().begin_text_preview(3);
    result = execute_batch_set_sequence(transient, empty, 0, runtime);
    check(!result.completed && std::filesystem::is_empty(out.path) && transient.document().has_text_preview(),
          "clean transient document rejects before any Batch output publication");
    int calls{};
    auto failed = providers(loaded, saves, CloseSaveResponse::Cancel);
    failed.load = [&](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> {
        ++calls;
        return {};
    };
    CelSequence cleanup(paths, 0, image(), std::move(failed));
    auto one = recipe();
    input(one).source_kind = 2;
    BatchSetRuntime direct;
    direct.sequence_first = direct.sequence_last = 1;
    result = execute_batch_set_sequence(cleanup, one, 0, direct);
    check(!result.completed && result.files[0].saved && result.sequence_restore_attempted &&
              !result.sequence_reloaded && calls == 1,
          "failed cleanup reload reports failure while retaining saved prefix");
    auto raw = image();
    raw.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
    CelSequence* pointer{};
    auto mutate = providers(loaded, saves, CloseSaveResponse::Cancel);
    mutate.load = [&](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> {
        (*pointer->document().data.active_plane()->raster->tiles.begin()->second)[0] = 7;
        return image();
    };
    CelSequence guarded(paths, 0, std::move(raw), std::move(mutate));
    pointer = &guarded;
    bool rejected{};
    try {
        guarded.navigate(1);
    } catch (const CelSequenceSourceChanged&) {
        rejected = true;
    }
    check(rejected && guarded.index() == 0 &&
              (*guarded.document().data.active_plane()->raster->tiles.begin()->second)[0] == 7,
          "navigation detects raw tile aliases without losing newer content");
}
void sequence_literals() {
    Directory dir, out;
    std::vector<std::filesystem::path> paths{dir.path / "A.lif", dir.path / "B.cel", dir.path / "C.cel"};
    write_file_atomic(paths[0], Bytes{1});
    blank(paths[1]);
    blank(paths[2]);
    std::vector<std::filesystem::path> loaded;
    int saves{};
    CelSequence skipped(paths, 2, image(), providers(loaded, saves, CloseSaveResponse::Discard));
    skipped.document().set_batch_layer_visibility(0, 0);
    auto set = recipe();
    input(set).source_kind = 2;
    BatchSetRuntime runtime;
    runtime.sequence_first = 1;
    runtime.sequence_last = 2;
    runtime.skip_unwritable_inputs = true;
    const auto done = execute_batch_set_sequence(skipped, set, 0, runtime);
    check(done.completed && done.files.size() == 1 && loaded.front() == paths[1],
          "skipped first range entry does not force an extra reload of dirty currentC");
    auto throwing = providers(loaded, saves, CloseSaveResponse::Cancel);
    throwing.load = [](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> { throw 7; };
    CelSequence failed({paths[1], paths[2]}, 0, image(), std::move(throwing));
    runtime.sequence_first = runtime.sequence_last = 1;
    const auto cleanup = execute_batch_set_sequence(failed, set, 0, runtime);
    check(!cleanup.completed && cleanup.files[0].saved && !cleanup.error.empty(),
          "nonstandard cleanup exception is returned as failed result with saved prefix");
    auto image_a = image(), image_b = image();
    auto& owner = image_a.data.layers[0];
    owner.family = 0x11001000;
    auto line = owner.planes[0], color = line;
    line.family = 0x11110001;
    color.family = 0x12100001;
    line.common.flags[1] = 0;
    color.common.flags[1] = 0x100;
    owner.planes = {line, color};
    owner.current_plane = 0;
    image_b.data = image_a.data;
    auto duplicate = color;
    duplicate.common.runtime_identity = next_element_identity();
    image_b.data.layers[0].planes.push_back(duplicate);
    auto target = image_b;
    CelSequenceProviders p;
    p.load = [target](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> { return target; };
    CelSequence layp({paths[1], paths[2]}, 0, std::move(image_a), std::move(p));
    check(run_cel_preview(layp, 1).navigated == 1, "CEL preview reaches LAYP inheritance");
    const auto& inherited = layp.document().data.layers[0];
    check(inherited.planes[0].common.flags[1] == 0 && inherited.planes[1].common.flags[1] == 1 &&
              inherited.planes[2].common.flags[1] == 1 && inherited.current_plane == 2 &&
              inherited.planes[2].common.flags[2] == 1 && !inherited.planes[1].common.flags[2],
          "LAYP normalizes first gray state and selects last matching color plane");
    CelSequence transient({paths[1], paths[2]}, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    auto routed = recipe();
    input(routed).source_kind = 2;
    output(routed).source_kind = 1;
    output(routed).path = out.path.string();
    output(routed).extension = "dga";
    BatchSetRuntime encode;
    encode.sequence_first = encode.sequence_last = 1;
    auto* codec = const_cast<BatchImageCodec*>(encode.codecs.find("dga"));
    const auto writer = codec->encode;
    codec->encode = [&](auto ext, const auto& data, const auto& context, auto stop) {
        transient.document().begin_text_preview(3);
        return writer(ext, data, context, stop);
    };
    const auto interrupted = execute_batch_set_sequence(transient, routed, 0, encode);
    check(interrupted.stale && transient.document().has_text_preview() && !interrupted.sequence_restore_attempted &&
              std::filesystem::is_empty(out.path),
          "encoder callback starting text preview blocks publication and retains newer session");
}

void motion_boundaries() {
    auto source = decode_cel(retas_test::vector_line_fixture(64));
    MotionFrameRequest request;
    request.fixed_area = {0, 0, 32, 24};
    auto frame = prepare_motion_check_frame(source, request);
    check(frame.depth == 32 && frame.pixel(16, 8) == Pixel::rgba8(0, 0, 255),
          "Motion owner64 uses root32 AA2 temporary");
    source.layers[0].common.flags[1] = 0;
    request.only_line = true;
    frame = prepare_motion_check_frame(source, request);
    check(frame.pixel(16, 8) == Pixel::rgba8(255, 255, 255), "OnlyLine keeps hidden vector owner hidden");
    auto bad = std::make_shared<Raster>(1, 1, 32, 144);
    bad->tiles[{0, 0}] = {};
    request.light_table = bad;
    bool rejected{};
    try {
        prepare_motion_check_frame(image().data, request);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "Motion rejects null LightTable tile before pixel access");
    Directory dir;
    std::vector<std::filesystem::path> paths{dir.path / "A.cel", dir.path / "B.cel"};
    for (const auto& p : paths)
        blank(p);
    std::vector<std::filesystem::path> loaded;
    int saves{};
    CelSequence sequence(paths, 0, image(), providers(loaded, saves, CloseSaveResponse::Cancel));
    auto lt = std::make_shared<Raster>(5, 1, 32, 144);
    lt->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    request = {};
    request.light_table = lt;
    request.settings.show_light_table = 1;
    MotionCheckSession player(sequence, request);
    const auto first = player.tick(0).frame->pixel(0, 0);
    (*lt->tiles.begin()->second)[0] ^= 255;
    const auto second = player.tick(41).frame->pixel(0, 0);
    check(first == second, "Motion session freezes raw LightTable backing across cache misses");
    MotionCheckSession* recursive{};
    auto reentrant = providers(loaded, saves, CloseSaveResponse::Cancel);
    reentrant.load = [&](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> {
        recursive->tick(41);
        return image();
    };
    CelSequence nested(paths, 0, image(), std::move(reentrant));
    MotionCheckSession guarded(nested, {});
    recursive = &guarded;
    guarded.tick(0);
    rejected = false;
    try {
        guarded.tick(41);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    bool closed{};
    try {
        guarded.tick(42);
    } catch (const std::logic_error&) {
        closed = true;
    }
    check(rejected && closed, "Motion reentrant loader rejects and invalidates failed session");
    auto absent = providers(loaded, saves, CloseSaveResponse::Cancel);
    absent.load = [](const auto&, std::stop_token) -> std::optional<BatchDecodedImage> { return {}; };
    CelSequence missing(paths, 1, image(), std::move(absent));
    request = {};
    request.settings.show_light_table = 1;
    request.light_table = lt;
    MotionCheckSession unavailable(missing, request);
    check(unavailable.tick(0).frame->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
          "unavailable frame fills BG directly and does not composite LightTable");
    request = {};
    request.fixed_area = {0, 0, INT32_MAX, 1};
    rejected = false;
    try {
        MotionCheckSession huge(missing, request);
        huge.tick(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "missing-frame BG uses the same preallocation extent limits");
}
void aggregate_helpers() {
    using namespace vector_render_detail;
    const VectorRenderContext context{32, 24, 32, 144, 16, {}, std::nullopt, 2};
    const StoredLineCacheCosts prior{123456, 789};
    const auto line = stored_line_output_costs({}, context, StoredLineOutputSampling::AA2, prior);
    const auto ruler = ruler_output_costs({}, context, prior);
    const auto shape = shape_output_costs({}, context, prior);
    const auto lb = stored_line_output_costs({}, context, StoredLineOutputSampling::AA2),
               rb = ruler_output_costs({}, context, {}), sb = shape_output_costs({}, context, {});
    check(line.storage == lb.storage + prior.storage && line.work == lb.work + prior.work &&
              ruler.storage == rb.storage + prior.storage && ruler.work == rb.work + prior.work &&
              shape.storage == sb.storage + prior.storage && shape.work == sb.work + prior.work,
          "empty helper batches preserve exact cumulative storage and work");
    bool rejected{};
    try {
        stored_line_output_costs({}, context, StoredLineOutputSampling::AA2,
                                 {std::uint64_t(PTRDIFF_MAX) - lb.storage + 1, 0});
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, "empty output helper rejects combined storage beyond limit before allocation");
    Document sparse(make_document(10000, 10000, 32));
    auto split = operation(25);
    integer(split, "PlaneType", 0x01000000);
    const auto result = execute_batch_operation(sparse, 25, split);
    check(result.status == 1219 && result.error.empty(),
          "sparse large Send no-op does not charge unvisited page pixels");
}

void codecs() {
    auto registry = default_batch_image_codecs();
    auto source = image(3, 2);
    source.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(17, 91, 203));
    for (const auto* extension : {"bmp", "png", "jpg"}) {
        const auto* codec = registry.find(extension);
        if (!codec || !codec->decode || !codec->encode)
            continue;
        const auto bytes = codec->encode(extension, source.data, {}, {});
        const auto decoded = codec->decode(extension, bytes, {});
        check(decoded.data.base.width() == 3 && decoded.data.base.height() == 2,
              "registered real codec round trips geometry without UI application");
    }
}
void codec_failures() {
    auto registry = default_batch_image_codecs();
    for (const auto* extension : {"png", "jpg"}) {
        const auto* codec = registry.find(extension);
        if (!codec || !codec->decode)
            continue;
        bool rejected{};
        try {
            codec->decode(extension, Bytes{0xff, 0xd8, 0, 0}, {});
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "malformed native image decode releases C resources and rejects");
    }
    if (const auto* jpeg = registry.find("jpg"); jpeg && jpeg->encode) {
        BatchImageContext context;
        context.write.jpeg_quality = 1;
        auto data = image(8, 8).data;
        data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(10, 20, 30));
        const auto bytes = jpeg->encode("jpg", data, context, {});
        bool word_table{};
        for (std::size_t i = 2; i + 4 < bytes.size();) {
            if (bytes[i] != 0xff)
                break;
            const auto marker = bytes[i + 1];
            if (marker == 0xda || marker == 0xd9)
                break;
            const auto size = std::size_t(bytes[i + 2]) * 256 + bytes[i + 3];
            if (size < 2 || size > bytes.size() - i - 2)
                break;
            if (marker == 0xdb && bytes[i + 4] >> 4)
                word_table = true;
            i += size + 2;
        }
        check(word_table, "native JPEG quality1 retains16-bit quantization instead of baseline clamping");
        check(bytes.size() > 18 && bytes[13] == 0 && bytes[14] == 0 && bytes[15] == 1 && bytes[16] == 0 &&
                  bytes[17] == 1,
              "native JPEG writer retains default unitless1x1 density");
    }
}

}  // namespace
int main() {
    try {
        drivers();
        budgets();
        sequence();
        frames();
        playback();
        callback_boundaries();
        sequence_literals();
        motion_boundaries();
        aggregate_helpers();
        codecs();
        codec_failures();
        std::cout << checks << " Batch driver checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
