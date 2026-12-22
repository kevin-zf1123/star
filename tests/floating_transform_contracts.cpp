#include "retas/document.hpp"
#include "retas/floating.hpp"
#include "retas/floating_transform.hpp"
#include "retas/fill.hpp"
#include "../src/canvas/floating_preview_probe.hpp"
#include "../src/document/raster_history.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <cstdlib>
#include <new>
#include <functional>
#include <cstddef>
#include <chrono>

namespace allocation_test {
std::size_t forbidden{}, live_tiles{}, peak_tiles{}, tile32_events{}, allocation_count{}, hook_after{};
bool attempted{}, count_allocations{};
void (*hook)(){};
long fail_after = -1;
struct alignas(__STDCPP_DEFAULT_NEW_ALIGNMENT__) Header {
    std::size_t size;
};
}  // namespace allocation_test
// Keep the instrumented allocation boundary opaque to builtin new/delete
// folding; the prefix belongs to our malloc block, outside the user object.
[[gnu::noinline]] void* operator new(std::size_t n) {
    if (allocation_test::count_allocations)
        ++allocation_test::allocation_count;
    if (auto hook = allocation_test::hook) {
        if (allocation_test::hook_after)
            --allocation_test::hook_after;
        else {
            allocation_test::hook = nullptr;
            hook();
        }
    }
    if (allocation_test::fail_after == 0) {
        allocation_test::fail_after = -1;
        throw std::bad_alloc();
    }
    if (allocation_test::fail_after > 0)
        --allocation_test::fail_after;
    if (allocation_test::forbidden && n == allocation_test::forbidden) {
        allocation_test::attempted = true;
        throw std::bad_alloc();
    }
    if (void* p = std::malloc(sizeof(allocation_test::Header) + (n ? n : 1))) {
        auto* h = static_cast<allocation_test::Header*>(p);
        h->size = n;
        if (n == 262144)
            ++allocation_test::tile32_events;
        if (n == 524288) {
            allocation_test::live_tiles += n;
            allocation_test::peak_tiles = std::max(allocation_test::peak_tiles, allocation_test::live_tiles);
        }
        return h + 1;
    }
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* p) noexcept {
    if (!p)
        return;
    auto* h = static_cast<allocation_test::Header*>(p) - 1;
    if (h->size == 524288)
        allocation_test::live_tiles -= h->size;
    std::free(h);
}
[[gnu::noinline]] void* operator new[](std::size_t n) {
    return ::operator new(n);
}
[[gnu::noinline]] void operator delete[](void* p) noexcept {
    ::operator delete(p);
}

namespace {
using namespace retas;
int checks{};
Document* reentrant_document{};
std::stop_source* reentrant_stop{};
void cancel_from_allocation() {
    reentrant_document->cancel_floating_transform();
}
void cancel_select_from_allocation() {
    reentrant_document->cancel_floating_transform();
    reentrant_document->select_region(retas::cleared_selection(), "newer selection after Cancel");
}
void stop_from_allocation() {
    reentrant_stop->request_stop();
}
void disable_owner_from_allocation() {
    reentrant_document->data.layers[0].common.runtime_operable = false;
}
retas::FloatingTransformCommand reentrant_command{};
bool reentrant_command_rejected{};
void command_from_allocation() {
    try {
        reentrant_document->execute_floating_transform_command(reentrant_command);
    } catch (const std::logic_error&) {
        reentrant_command_rejected = true;
    }
}
void check(bool ok, const char* what) {
    ++checks;
    if (!ok)
        throw std::runtime_error(what);
}
template <class F> void rejects(F&& f, const char* what) {
    bool rejected = false;
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, what);
}
Document make(int w, int h, int depth = 32) {
    auto data = make_document(w, h, depth);
    data.layers[0].common.flags[2] = 1;
    data.layers[0].planes[0].common.flags[2] = 1;
    Document d(std::move(data));
    d.set_region_selection(rectangle_selection({0, 0, w, h}, {}, {w, h}));
    return d;
}
void started(Document& d) {
    check(d.begin_floating_transform() == FloatingTransformBegin::Started,
          "normal selection begins one staged Transform");
    check(d.has_floating_transform() && !d.can_undo() && !d.can_redo(), "active modal owner isolates ordinary history");
}
void marked_companion(Document& d) {
    auto line = decode_cel(retas_test::vector_line_fixture(32)).layers[0];
    line.common.flags[2] = 0;
    auto archive = decode_vector_line_archive(line);
    archive.models[0].value.flags = 0x10003;
    line.specific = encode_vector_line_archive(archive);
    line.common.flags[3] = line.planes[0].common.flags[3] = 1;
    d.data.layers.push_back(std::move(line));
    d.application_vector_selection_flags = 0x120;
    d.vector_indication_active = true;
}
enum class LateChange { Flags, Latch, Selection, Content, Operability };
LateChange late_change;
void change_failed_capture_source() {
    auto& d = *reentrant_document;
    switch (late_change) {
    case LateChange::Flags:
        d.application_vector_selection_flags = *d.application_vector_selection_flags ^ 1u;
        break;
    case LateChange::Latch:
        d.vector_indication_active = !d.vector_indication_active;
        break;
    case LateChange::Selection:
        ++d.region_selection.origin[0];
        break;
    case LateChange::Content:
        ++d.data.layers[0].common.field_14;
        break;
    case LateChange::Operability:
        d.data.layers[0].common.runtime_operable = !d.data.layers[0].common.runtime_operable;
        break;
    }
}
Document failed_capture_source(bool preview) {
    auto d = make(8, 8);
    marked_companion(d);
    if (preview) {
        auto& layer = d.data.layers[0];
        layer.common.width = 12;
        layer.planes[0].common.width = 12;
        layer.planes[0].raster = Raster(12, 8);
        layer.planes[0].raster->set_pixel(9, 2, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(rectangle_selection({9, 1, 2, 3}, {}, {8, 8}));
    } else
        d.set_region_selection(cleared_selection());
    d.transact(
        "existing redo",
        [](DocumentData& data) { data.layers[0].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0)); },
        HistorySelection::PreserveCurrent);
    d.undo();
    return d;
}
void failed_command_capture() {
    {
        auto d = make(2, 2);
        const auto wire = encode_cel(d.data);
        check(d.begin_floating_transform() == FloatingTransformBegin::NoUsablePayload && d.modified() &&
                  !d.can_undo() && !d.has_floating_transform() && !d.has_floating_selection() &&
                  encode_cel(d.data) == wire,
              "an empty raster bind leaves dirty state without requiring changed pixels or public history");
    }
    {
        auto d = failed_capture_source(false);
        d.data.layers[0].common.flags[2] = 0;
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(1, 1);
        auto selected = rectangle_selection({1, 1, 1, 1}, {}, {8, 8});
        selected.state = SelectionLayerState::VectorIndicated;
        selected.mask = mask;
        selected.vector_flags = *d.application_vector_selection_flags;
        selected.vector_cache = std::make_shared<const Layer>(d.data.layers[1]);
        d.set_region_selection(selected);
        check(d.begin_floating_transform() == FloatingTransformBegin::NoUsablePayload &&
                  d.region_selection == selected && !d.vector_indication_active && !d.has_floating_transform() &&
                  !d.has_floating_selection() && !d.can_undo() && d.can_redo() && !d.modified(),
              "empty capture tail preserves state4, bitmap and vector cache without creating Select history");
    }
    {
        auto d = failed_capture_source(false);
        d.data.layers[1].common.flags[2] = 1;
        d.data.layers[1].common.runtime_operable = true;
        const auto before = encode_cel(d.data);
        check(
            d.begin_floating_transform() == FloatingTransformBegin::Unsupported && encode_cel(d.data) == before &&
                d.vector_indication_active && !d.has_floating_transform() && !d.has_floating_selection() &&
                !d.can_undo() && d.can_redo(),
            "state-zero marked vector capture retains the explicit unsupported raster-profile boundary without clearing its marks");
    }
    for (bool preview : {false, true}) {
        const auto baseline = failed_capture_source(preview);
        const auto wire = encode_cel(baseline.data);
        auto counted = baseline;
        allocation_test::allocation_count = 0;
        allocation_test::count_allocations = true;
        const auto result = counted.begin_floating_transform();
        allocation_test::count_allocations = false;
        const auto allocations = allocation_test::allocation_count;
        check(result == FloatingTransformBegin::NoUsablePayload && allocations > 0 && allocations < 2000,
              "semantic capture failure finishes a bounded preparation");
        const auto archive = decode_vector_line_archive(counted.data.layers[1]);
        check(!counted.has_floating_transform() && !counted.has_floating_selection() && !counted.can_undo() &&
                  counted.can_redo() && counted.region_selection == baseline.region_selection &&
                  counted.region_selection_generation() == baseline.region_selection_generation() &&
                  counted.floating_selection_generation() == baseline.floating_selection_generation(),
              "failed CommandBegin keeps selection and both history directions without creating a session or Select");
        check(!counted.vector_indication_active && archive.models[0].value.flags == 3 &&
                  counted.data.layers[1].common.flags[3] == 0 &&
                  counted.data.layers[1].planes[0].common.flags[3] == 0 && counted.modified() == preview &&
                  counted.state_generation() == baseline.state_generation() + 1,
              "semantic failure publishes one tail clear and dirties only an actual source bind");
        if (preview)
            check(counted.data.layers[0].planes[0].raster->pixel(9, 2) == Pixel::rgba8(255, 255, 255, 0),
                  "failed preview retains the completed off-page source cut");
        if (preview) {
            const auto path = std::filesystem::temp_directory_path() /
                              ("paintman-failed-capture-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            try {
                counted.save(path);
                const auto reopened = decode_cel(read_file(path));
                check(
                    reopened.layers[0].planes[0].raster->pixel(9, 2).a == 0 &&
                        decode_vector_line_archive(reopened.layers[1]).models[0].value.flags == 3 &&
                        !counted.modified(),
                    "Save and CEL reopen preserve a failed CommandBegin source cut and tail without an active session");
            } catch (...) {
                std::filesystem::remove(path);
                throw;
            }
            std::filesystem::remove(path);
        }
        counted.redo();
        check(counted.data.layers[0].planes[0].raster->pixel(1, 1) == Pixel::rgba8(0, 255, 0) && counted.can_undo(),
              "preexisting redo remains executable after a semantic CommandBegin failure");
        for (std::size_t i = 0; i < allocations; ++i) {
            auto d = baseline;
            bool failed{};
            try {
                allocation_test::fail_after = long(i);
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(
                failed && encode_cel(d.data) == wire && d.region_selection == baseline.region_selection &&
                    d.vector_indication_active &&
                    d.application_vector_selection_flags == baseline.application_vector_selection_flags &&
                    d.state_generation() == baseline.state_generation() && !d.has_floating_transform() &&
                    !d.has_floating_selection() && !d.can_undo() && d.can_redo() && !d.modified(),
                "every failed-capture allocation failure preserves content, marks, latch, selection and history atomically");
        }
        for (auto change : {LateChange::Flags, LateChange::Latch, LateChange::Selection, LateChange::Content,
                            LateChange::Operability}) {
            auto d = baseline;
            late_change = change;
            reentrant_document = &d;
            allocation_test::hook_after = allocations - 1;
            allocation_test::hook = change_failed_capture_source;
            rejects([&] { (void)d.begin_floating_transform(); },
                    "late source or preference changes reject failed-capture publication");
            const bool injected = allocation_test::hook == nullptr;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            auto wanted = baseline;
            reentrant_document = &wanted;
            change_failed_capture_source();
            check(injected && encode_cel(d.data) == encode_cel(wanted.data) &&
                      d.data.layers[0].common.runtime_operable == wanted.data.layers[0].common.runtime_operable &&
                      d.region_selection == wanted.region_selection &&
                      d.vector_indication_active == wanted.vector_indication_active &&
                      d.application_vector_selection_flags == wanted.application_vector_selection_flags &&
                      d.state_generation() == baseline.state_generation() && !d.has_floating_transform() &&
                      !d.has_floating_selection() && !d.can_undo() && d.can_redo(),
                  "stale semantic failure retains the newer state and leaves both history directions intact");
        }
        auto cancelled = baseline;
        std::stop_source stop;
        reentrant_stop = &stop;
        allocation_test::hook_after = allocations - 1;
        allocation_test::hook = stop_from_allocation;
        rejects(
            [&] { (void)cancelled.begin_floating_transform(FloatingTransformOperation::Scale, 0, stop.get_token()); },
            "late cancellation rejects semantic-failure publication");
        allocation_test::hook = nullptr;
        allocation_test::hook_after = 0;
        check(stop.stop_requested() && encode_cel(cancelled.data) == wire && cancelled.vector_indication_active &&
                  cancelled.state_generation() == baseline.state_generation() && cancelled.can_redo(),
              "cancelled semantic failure leaves the original source and tail unpublished");
    }
}
void successful_command_capture() {
    for (bool active : {false, true}) {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        d.vector_indication_active = active;
        const auto selected = d.region_selection;
        started(d);
        check(!d.vector_indication_active &&
                  decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == (active ? 3u : 0x10003u) &&
                  d.data.layers[1].common.flags[3] == int(!active),
              "successful fresh Begin publishes one gated indication tail independently of helper success");
        check(d.region_selection == selected && d.floating_selection()->capture_frame == Rect{} &&
                  d.floating_transform()->transformed_plane(0, 0).pixel(1, 1) == Pixel::rgba8(255, 0, 0),
              "fresh Transform initializes an empty capture frame while preserving late selection and payload");
        d.switch_floating_transform_operation(FloatingTransformOperation::Rotate);
        d.cancel_floating_transform();
        check(decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == (active ? 3u : 0x10003u),
              "Cancel does not revive vector marks removed by the successful source capture tail");
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(1, 1);
        auto selected = rectangle_selection({1, 1, 1, 1}, {}, {8, 8});
        selected.state = SelectionLayerState::VectorIndicated;
        selected.mask = mask;
        selected.carrier_dpi = 144;
        selected.vector_flags = *d.application_vector_selection_flags;
        selected.vector_cache = std::make_shared<const Layer>(d.data.layers[1]);
        selected.vector_cache_origin = {3, 5};
        d.set_region_selection(selected);
        started(d);
        auto actual = d.region_selection;
        const auto actual_mask = actual.mask;
        actual.mask = selected.mask;
        check(actual == selected && actual_mask && actual_mask != mask && actual_mask->block_present(0, 0) &&
                  !d.vector_indication_active,
              "successful Begin tail preserves raw state4 fields and cache with private bitmap storage");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                check(actual_mask->test(x, y) == (x == 1 && y == 1),
                      "successful Begin preserves exact late state4 bitmap coverage");
        d.cancel_floating_transform();
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        check(d.begin_floating_selection_move("prior tail"), "prior tail prerequisite");
        auto archive = decode_vector_line_archive(d.data.layers[1]);
        archive.models[0].value.flags = 0x10003;
        d.data.layers[1].specific = encode_vector_line_archive(archive);
        d.data.layers[1].common.flags[3] = d.data.layers[1].planes[0].common.flags[3] = 1;
        d.vector_indication_active = true;
        d.set_region_selection(cleared_selection());
        const auto frame = d.floating_selection()->capture_frame;
        started(d);
        check(d.floating_selection()->capture_frame == frame && d.vector_indication_active &&
                  decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == 0x10003 &&
                  d.data.layers[1].common.flags[3] == 1,
              "prior-floating Transform Begin bypasses source capture and its indication tail");
        d.cancel_floating_transform();
        check(!d.vector_indication_active && decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == 3,
              "prior Cancel supplies its independent Select refresh after the bypassed Begin");
    }
    {
        auto base = make(8, 8);
        base.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(base);
        const auto wire = encode_cel(base.data);
        auto counted = base;
        allocation_test::allocation_count = 0;
        allocation_test::count_allocations = true;
        const auto result = counted.begin_floating_transform();
        allocation_test::count_allocations = false;
        const auto allocations = allocation_test::allocation_count;
        check(result == FloatingTransformBegin::Started && allocations > 0 && allocations < 2000,
              "count successful Begin with an active companion indication tail");
        for (std::size_t i = 0; i < allocations; ++i) {
            auto d = base;
            allocation_test::fail_after = long(i);
            bool failed{};
            try {
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(failed && !d.has_floating_transform() && !d.has_floating_selection() && !d.can_undo() &&
                      d.vector_indication_active && d.region_selection == base.region_selection &&
                      d.state_generation() == base.state_generation() && encode_cel(d.data) == wire,
                  "every successful-Begin preparation allocation failure leaves cut, tail and session unpublished");
        }
        for (auto change : {LateChange::Flags, LateChange::Latch, LateChange::Selection, LateChange::Content,
                            LateChange::Operability}) {
            auto d = base;
            reentrant_document = &d;
            late_change = change;
            allocation_test::hook_after = allocations - 1;
            allocation_test::hook = change_failed_capture_source;
            rejects([&] { (void)d.begin_floating_transform(); },
                    "final-allocation source or indication change rejects successful Begin publication");
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            auto wanted = base;
            reentrant_document = &wanted;
            change_failed_capture_source();
            check(injected && !d.has_floating_transform() && !d.has_floating_selection() &&
                      d.vector_indication_active == wanted.vector_indication_active &&
                      d.application_vector_selection_flags == wanted.application_vector_selection_flags &&
                      d.region_selection == wanted.region_selection && encode_cel(d.data) == encode_cel(wanted.data),
                  "rejected successful Begin retains the newer receiver and publishes neither cut nor marks");
        }
    }
}
enum class ReplayChange { Text, Selection, Content, Attached, Grid, Guide };
ReplayChange replay_change;
void change_replay_source() {
    auto& d = *reentrant_document;
    if (replay_change == ReplayChange::Text)
        d.begin_text_preview(99);
    else if (replay_change == ReplayChange::Selection)
        d.select_region(cleared_selection(), "newer selection");
    else if (replay_change == ReplayChange::Attached)
        d.publish_attached_temporary_layers(std::make_shared<const AttachedTemporaryLayers>());
    else if (replay_change == ReplayChange::Grid)
        ++d.grid.origin[0];
    else if (replay_change == ReplayChange::Guide)
        d.guide.enabled = !d.guide.enabled;
    else
        d.data.layers[0].common.field_14 = 77;
}
void accepted_raster_history() {
    for (int depth : {32, 64}) {
        auto d = make(512, 512, depth);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        d.set_region_selection(rectangle_selection({1, 1, 2, 1}, {}, {512, 512}));
        started(d);
        d.reverse_floating_transform(false);
        d.accept_floating_transform();
        check(d.data.active_plane()->raster->pixel(2, 1) == Pixel::rgba8(255, 0, 0),
              "accepted flip places the literal source pixel at its reflected coordinate");
        d.data.active_plane()->raster->set_pixel(300, 300, Pixel::rgba8(0, 0, 255));
        d.data.layers[0].common.name = Bytes{'L'};
        d.data.active_plane()->common.resolution = d.data.active_plane()->raster->resolution = 72;
        auto archive = decode_vector_line_archive(d.data.layers[1]);
        archive.models[0].value.flags = 0xa0010003;
        d.data.layers[1].specific = encode_vector_line_archive(archive);
        d.data.layers[1].runtime_vector_high_water[1] = 73;
        const auto vector_bytes = d.data.layers[1].specific;
        d.application_vector_selection_flags = 1;
        d.undo();
        check(!d.can_undo() && d.can_redo() && d.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0) &&
                  d.data.active_plane()->raster->pixel(2, 1) == Pixel{},
              "typed fresh Undo restores the source ROI after paste and Select");
        check(d.data.active_plane()->raster->pixel(300, 300) == Pixel::rgba8(0, 0, 255) &&
                  d.data.layers[0].common.name == Bytes{'L'} && d.data.active_plane()->raster->resolution == 72 &&
                  d.data.layers[1].specific == vector_bytes && d.data.layers[1].runtime_vector_high_water[1] == 73,
              "typed Undo preserves live properties, unbound pixels, vector archive and allocator state");
        d.redo();
        check(d.data.active_plane()->raster->pixel(2, 1) == Pixel::rgba8(255, 0, 0) &&
                  d.data.active_plane()->raster->pixel(300, 300) == Pixel::rgba8(0, 0, 255) &&
                  d.data.layers[1].specific == vector_bytes && d.data.active_plane()->raster->resolution == 72,
              "typed Redo restores the lazily saved paste without replacing unrelated live state");
    }
    for (int depth : {32, 64}) {
        auto d = make(8, 8, depth);
        d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
        auto sibling = d.data.layers[0].planes[0];
        sibling.common.runtime_identity += 1000;
        sibling.common.flags[2] = 0;
        sibling.raster = Raster(8, 8, depth, d.data.base.dpi);
        sibling.raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
        d.data.layers[0].planes.push_back(sibling);
        started(d);
        d.release_floating_transform_scale(
            floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 2, {8, 8}));
        d.accept_floating_transform();
        const auto wire = encode_cel(d.data);
        check(d.data.layers[0].common.x == -256 && d.data.layers[0].common.y == -256 &&
                  d.data.layers[0].common.width == 264 &&
                  d.data.layers[0].planes[1].raster->pixel(257, 257) == Pixel::rgba8(0, 255, 0),
              "Size history binds every raster sibling before tile-padded expansion");
        d.data.layers[0].planes[1].common.name = Bytes{'S'};
        d.undo();
        check(d.data.layers[0].common.x == 0 && d.data.layers[0].common.width == 8 &&
                  d.data.layers[0].planes[1].raster->width == 8 &&
                  d.data.layers[0].planes[1].raster->pixel(1, 1) == Pixel::rgba8(0, 255, 0) &&
                  d.data.layers[0].planes[1].common.name == Bytes{'S'},
              "Size Undo restores sibling geometry/backing while retaining its live common name");
        d.redo();
        d.data.layers[0].planes[1].common.name = sibling.common.name;
        check(encode_cel(d.data) == wire, "Size Redo reproduces the accepted sparse backing and geometry");
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        check(d.begin_floating_selection_move("prior"), "prior Accept prerequisite");
        d.move_floating_selection(2, 1);
        const auto prior = d.floating_selection();
        auto peer = d.data.layers[0];
        peer.common.runtime_identity += 1000;
        peer.planes[0].common.runtime_identity += 1000;
        peer.common.flags[2] = 0;
        d.data.layers.push_back(std::move(peer));
        started(d);
        d.reverse_floating_transform(false);
        d.accept_floating_transform();
        std::swap(d.data.layers[0], d.data.layers[1]);
        d.data.current_layer = 1;
        d.undo();
        check(d.has_floating_selection() && d.floating_selection()->delta == prior->delta &&
                  d.floating_selection()->capture_frame == Rect{} && d.floating_selection()->same_document_source &&
                  d.floating_selection()->sources->front().layer == 1,
              "prior Accept Undo restores Float1 payload/delta with omitted frame and live provenance");
        d.redo();
        check(!d.has_floating_selection() && d.can_undo(),
              "prior Accept Redo clears Float1 and reapplies the paste as one group");
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(1, 1);
        auto selected = rectangle_selection({1, 1, 1, 1}, {}, {8, 8});
        selected.state = SelectionLayerState::VectorIndicated;
        selected.mask = mask;
        selected.carrier_dpi = 72;
        d.set_region_selection(selected);
        started(d);
        // Application preferences and the global latch are live runtime inputs.
        d.vector_indication_active = true;
        d.application_vector_selection_flags = 1;
        d.accept_floating_transform();
        check(
            !d.vector_indication_active && decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == 3 &&
                d.region_selection.state == SelectionLayerState::VectorIndicated,
            "Accept publishes the final cleared latch rather than the old-or-new redraw result and preserves raw state4");
    }
    {
        auto base = make(8, 8);
        base.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        base.application_vector_selection_flags = 0x120;
        auto counted = base;
        started(counted);
        counted.reverse_floating_transform(false);
        allocation_test::allocation_count = 0;
        allocation_test::count_allocations = true;
        counted.accept_floating_transform();
        allocation_test::count_allocations = false;
        const auto count = allocation_test::allocation_count;
        for (std::size_t i = 0; i < count; ++i) {
            auto d = base;
            started(d);
            d.reverse_floating_transform(false);
            const auto wire = encode_cel(d.data);
            allocation_test::fail_after = long(i);
            bool failed{};
            try {
                d.accept_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(failed && d.has_floating_transform() && !d.can_undo() && encode_cel(d.data) == wire,
                  "every Accept allocation failure retains the complete active session and unpublished history");
        }
        for (auto change : {LateChange::Flags, LateChange::Latch, LateChange::Selection, LateChange::Content,
                            LateChange::Operability}) {
            auto d = base;
            started(d);
            d.reverse_floating_transform(false);
            late_change = change;
            reentrant_document = &d;
            allocation_test::hook_after = count - 1;
            allocation_test::hook = change_failed_capture_source;
            rejects([&] { d.accept_floating_transform(); },
                    "final-allocation source, selection or indication change rejects Transform Accept");
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            check(injected && d.has_floating_transform() && !d.can_undo(),
                  "rejected Accept leaves its active session and newer receiver available");
        }
        auto d = base;
        started(d);
        d.reverse_floating_transform(false);
        std::stop_source stop;
        reentrant_stop = &stop;
        allocation_test::hook_after = count - 1;
        allocation_test::hook = stop_from_allocation;
        rejects([&] { d.accept_floating_transform("Transform", stop.get_token()); },
                "final-allocation cancellation rejects Transform Accept");
        allocation_test::hook = nullptr;
        allocation_test::hook_after = 0;
        check(stop.stop_requested() && d.has_floating_transform() && !d.can_undo(),
              "cancelled Accept does not consume the pending session or history");
        auto changed = base;
        started(changed);
        changed.reverse_floating_transform(false);
        reentrant_document = &changed;
        allocation_test::hook_after = count - 1;
        allocation_test::hook = cancel_select_from_allocation;
        rejects([&] { changed.accept_floating_transform(); },
                "Cancel followed by a new Select during final Accept allocation rejects stale publication");
        const bool injected = !allocation_test::hook;
        allocation_test::hook = nullptr;
        allocation_test::hook_after = 0;
        check(injected && !changed.has_floating_transform() && changed.can_undo() &&
                  !changed.region_selection.active() &&
                  changed.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0),
              "rejected Accept preserves reentrant cancellation and the newly committed history");
    }
    for (bool redo : {false, true}) {
        auto base = make(8, 8);
        base.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        started(base);
        base.reverse_floating_transform(false);
        base.accept_floating_transform();
        if (redo)
            base.undo();
        auto counted = base;
        allocation_test::allocation_count = 0;
        allocation_test::count_allocations = true;
        if (redo)
            counted.redo();
        else
            counted.undo();
        allocation_test::count_allocations = false;
        const auto count = allocation_test::allocation_count;
        for (std::size_t i = 0; i < count; ++i) {
            auto d = base;
            const auto wire = encode_cel(d.data);
            const auto generation = d.state_generation();
            allocation_test::fail_after = long(i);
            bool failed{};
            try {
                if (redo)
                    d.redo();
                else
                    d.undo();
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(failed && encode_cel(d.data) == wire && d.state_generation() == generation &&
                      d.can_undo() == base.can_undo() && d.can_redo() == base.can_redo(),
                  "every typed compound replay allocation failure preserves both history directions and data");
        }
        for (std::size_t i = 0; i < count; ++i) {
            auto d = base;
            replay_change = ReplayChange::Selection;
            reentrant_document = &d;
            allocation_test::hook_after = i;
            allocation_test::hook = change_replay_source;
            rejects(
                [&] {
                    if (redo)
                        d.redo();
                    else
                        d.undo();
                },
                "selection history reentry at every compound preparation allocation rejects stale replay");
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            check(injected && !d.region_selection.active() && d.can_undo() && !d.can_redo(),
                  "early and late replay reentry preserve the newly committed Select history");
        }
        for (auto change : {ReplayChange::Text, ReplayChange::Selection, ReplayChange::Content, ReplayChange::Attached,
                            ReplayChange::Grid, ReplayChange::Guide}) {
            auto d = base;
            replay_change = change;
            reentrant_document = &d;
            allocation_test::hook_after = count - 1;
            allocation_test::hook = change_replay_source;
            rejects(
                [&] {
                    if (redo)
                        d.redo();
                    else
                        d.undo();
                },
                "final-allocation reentry rejects stale typed compound publication");
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            check(injected && (change == ReplayChange::Text        ? d.has_text_preview()
                               : change == ReplayChange::Selection ? !d.region_selection.active()
                               : change == ReplayChange::Attached  ? bool(d.attached_temporary_layers())
                               : change == ReplayChange::Grid      ? d.grid.origin[0] == base.grid.origin[0] + 1
                               : change == ReplayChange::Guide     ? d.guide.enabled != base.guide.enabled
                                                                   : d.data.layers[0].common.field_14 == 77),
                  "rejected outer replay retains the newer modal owner, selection, attachment, grid, guide or content");
            if (d.has_text_preview())
                d.end_text_preview(99);
        }
    }
    {
        auto d = make(512, 512);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        d.application_vector_selection_flags = 1;
        d.set_region_selection(rectangle_selection({1, 1, 2, 1}, {}, {512, 512}));
        started(d);
        d.reverse_floating_transform(false);
        d.accept_floating_transform();
        std::swap(d.data.layers[0], d.data.layers[1]);
        d.data.current_layer = 1;
        const auto vector_bytes = d.data.layers[0].specific;
        d.undo();
        check(d.data.layers[1].planes[0].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0) &&
                  d.data.layers[0].specific == vector_bytes,
              "accepted raster history resolves reordered owners by identity and keeps unbound archives");
        d.redo();
        check(d.data.layers[1].planes[0].raster->pixel(2, 1) == Pixel::rgba8(255, 0, 0),
              "reordered target remains bound across lazy opposite replay");
        d.data.layers.erase(d.data.layers.begin() + 1);
        d.data.current_layer = 0;
        const auto wire = encode_cel(d.data);
        rejects([&] { d.undo(); }, "missing accepted history owner rejects the whole group");
        check(d.can_undo() && !d.can_redo() && encode_cel(d.data) == wire,
              "missing-target rejection preserves the receiver and both history directions");
    }
    {
        using namespace raster_history_detail;
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        auto captured = prepare_floating_capture(d.data, d.region_selection);
        Budget budget{storage_limit - 1, 0, {}};
        rejects([&] { Edit::paste(captured.remainder, *captured.floating, budget); },
                "paste history consumes the caller's existing storage ledger rather than resetting it");
        budget = {0, work_limit, {}};
        rejects([&] { Edit::paste(captured.remainder, *captured.floating, budget); },
                "paste extent/expansion visits consume the existing work ledger");
        std::stop_source stop;
        stop.request_stop();
        budget = {0, 0, stop.get_token()};
        rejects([&] { Edit::paste(captured.remainder, *captured.floating, budget); },
                "paste history polls cancellation before preparing geometry or snapshots");
    }
}
void cancel_raster_history() {
    using namespace raster_history_detail;
    for (int depth : {32, 64}) {
        Raster empty(512, 512, depth), copied(512, 512, depth);
        Budget budget;
        copy_roi(empty, copied, {255, 255, 1, 1}, budget);
        check(copied.tiles.size() == 2 && copied.tiles.contains({0, 0}) &&
                  copied.tiles.contains(depth == 32 ? TileCoord{0, 1} : TileCoord{1, 0}),
              "native single ROI copy has depth-specific one-past backing");
        auto saved = snapshot(empty, {255, 255, 1, 1}, budget);
        Raster restored(512, 512, depth);
        copy_roi(saved, restored, {255, 255, 1, 1}, budget);
        check(restored.tiles.size() == std::size_t(depth == 32 ? 2 : 1) && restored.tiles.contains({0, 0}) &&
                  (depth == 64 || restored.tiles.contains({0, 1})),
              "history's primary snapshot then restore differs from direct64 missing-block copy");
        Raster sparse(257, 257, depth);
        sparse.set_pixel(256, 256, Pixel{0x1234, 0x5678, 0x9abc, 0xdef0});
        auto& tail = *sparse.tiles.at({1, 1});
        tail.back() = 0xa5;
        auto full = snapshot(sparse, {0, 0, 257, 257}, budget);
        check(full.tiles.size() == 1 && *full.tiles.at({1, 1}) == tail &&
                  full.tiles.at({1, 1}) != sparse.tiles.at({1, 1}),
              "full primary snapshot preserves latent bytes and sparse topology with private backing");
        auto invalid = sparse;
        invalid.color_order = 4;
        rejects([&] { copy_roi(invalid, restored, {0, 0, 1, 1}, budget); },
                "ROI history rejects unsupported color order before pixel access");
        Raster live(257, 257, depth, 72);
        copy_roi(sparse, live, {0, 0, 257, 257}, budget);
        check(live.resolution == 72 && *live.tiles.at({1, 1}) == tail,
              "whole-ROI RasterPlane history transfers backing while retaining the live descriptor DPI");
    }
    for (int depth : {32, 64}) {
        auto d = make(512, 512, depth);
        d.data.active_plane()->raster->set_pixel(255, 255, Pixel::rgba8(255, 0, 0));
        auto second = d.data.layers[0].planes[0];
        second.common.runtime_identity = CommonElement{}.runtime_identity;
        second.raster = Raster(512, 512, depth);
        d.data.layers[0].planes.push_back(std::move(second));
        d.set_region_selection(rectangle_selection({255, 255, 1, 1}, {}, {512, 512}));
        started(d);
        d.data.layers[0].planes[1].raster->tiles.clear();
        d.cancel_floating_transform();
        const auto& image = *d.data.layers[0].planes[1].raster;
        check(image.tiles.size() == std::size_t(depth == 32 ? 2 : 1) && image.tiles.contains({0, 0}) &&
                  (depth == 64 || image.tiles.contains({0, 1})),
              "Document Cancel consumes the native two-stage source ROI snapshot");
    }
    for (int depth : {32, 64}) {
        auto d = make(16, 16, depth);
        d.data.active_plane()->raster->set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(rectangle_selection({2, 2, 2, 2}, {}, {16, 16}));
        marked_companion(d);
        d.application_vector_selection_flags = 1;
        started(d);
        d.data.layers[0].common.name = ascii("live name");
        d.data.layers[0].common.x = 7;
        d.data.layers[0].common.opacity = 37;
        d.data.layers[0].planes[0].common.color = 0x12345678;
        d.data.layers[0].planes[0].raster->set_pixel(12, 12, Pixel::rgba8(0, 255, 0));
        d.data.layers[1].runtime_vector_high_water[0] = 63;
        d.data.layers[1].common.name = ascii("live vector");
        auto archive = decode_vector_line_archive(d.data.layers[1]);
        archive.models[0].value.flags = 0x20003;
        d.data.layers[1].specific = encode_vector_line_archive(archive);
        const auto live_vector = d.data.layers[1].specific;
        d.vector_indication_active = false;
        d.cancel_floating_transform();
        const auto restored_pixel = d.data.layers[0].planes[0].raster->pixel(2, 2),
                   outside_pixel = d.data.layers[0].planes[0].raster->pixel(12, 12);
        const bool roi_equal = restored_pixel == Pixel::rgba8(255, 0, 0),
                   outside_equal = outside_pixel == Pixel::rgba8(0, 255, 0);
        check(roi_equal && outside_equal,
              "Cancel restores only the bound source ROI and preserves current pixels outside it");
        check(d.data.layers[0].common.name == ascii("live name") && d.data.layers[0].common.x == 7 &&
                  d.data.layers[0].common.opacity == 37 && d.data.layers[0].planes[0].common.color == 0x12345678,
              "raster Cancel preserves live owner and plane properties");
        check(d.data.layers[1].specific == live_vector && d.data.layers[1].runtime_vector_high_water[0] == 63 &&
                  d.data.layers[1].common.name == ascii("live vector") && !d.vector_indication_active,
              "inactive Select refresh and raster restoration preserve an unbound vector owner");
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        auto other = make_document(8, 8).layers[0];
        other.common.flags[2] = 0;
        other.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
        d.data.layers.push_back(std::move(other));
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        started(d);
        std::swap(d.data.layers[0], d.data.layers[1]);
        d.cancel_floating_transform();
        check(d.data.layers[1].planes[0].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0) &&
                  d.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
              "Cancel resolves bound owner identity after live reordering");
    }
    for (int depth : {32, 64}) {
        auto d = make(4, 1, depth);
        auto& owner = d.data.layers[0];
        owner.common.width = 8;
        owner.planes[0].common.width = 8;
        owner.planes[0].raster = Raster(8, 1, depth);
        owner.planes[0].raster->set_pixel(1, 0, Pixel::rgba8(255, 0, 0));
        owner.planes[0].raster->set_pixel(6, 0, Pixel::rgba8(0, 0, 255));
        d.set_region_selection(full_selection(4, 1));
        started(d);
        d.cancel_floating_transform();
        check(d.data.layers[0].planes[0].raster->pixel(1, 0) == Pixel::rgba8(255, 0, 0) &&
                  d.data.layers[0].planes[0].raster->pixel(6, 0) == Pixel{},
              "FullPlane Cancel restores stored-bounds ROI independently of its full-plane source cut");
    }
    {
        auto d = make(4096, 4096, 64);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(rectangle_selection({1, 1, 4094, 4094}, {}, {4096, 4096}));
        const auto tile = d.data.active_plane()->raster->tiles.at({0, 0});
        const auto generation = d.state_generation();
        allocation_test::forbidden = tile->size();
        allocation_test::attempted = false;
        bool failed = false;
        try {
            (void)d.begin_floating_transform();
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        allocation_test::forbidden = 0;
        check(failed && allocation_test::attempted && !d.has_floating_transform() && !d.has_floating_selection() &&
                  !d.can_undo() && d.state_generation() == generation &&
                  d.data.active_plane()->raster->tiles.at({0, 0}) == tile &&
                  d.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0),
              "failed tile clone on a large sparse page preserves the original session");
    }
    for (bool plane : {false, true}) {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        started(d);
        if (plane)
            d.data.layers[0].planes.push_back(d.data.layers[0].planes[0]);
        else
            d.data.layers.push_back(d.data.layers[0]);
        const auto wire = encode_cel(d.data);
        const auto generation = d.state_generation();
        rejects([&] { d.cancel_floating_transform(); },
                "a duplicate bound runtime identity rejects stale Cancel instead of using its old hint");
        check(d.has_floating_transform() && d.state_generation() == generation && encode_cel(d.data) == wire,
              "ambiguous target rejection leaves live source and session untouched");
        if (plane)
            d.data.layers[0].planes.pop_back();
        else
            d.data.layers.pop_back();
        d.cancel_floating_transform();
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        auto other = make_document(8, 8).layers[0];
        other.common.flags[2] = 0;
        auto sibling = other.planes[0];
        sibling.common.runtime_identity = CommonElement{}.runtime_identity;
        sibling.common.flags[2] = 0;
        d.data.layers[0].planes.push_back(std::move(sibling));
        d.data.layers.push_back(std::move(other));
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        check(d.begin_floating_selection_move("prior reorder"), "prior reorder prerequisite");
        started(d);
        std::swap(d.data.layers[0], d.data.layers[1]);
        std::swap(d.data.layers[1].planes[0], d.data.layers[1].planes[1]);
        d.cancel_floating_transform();
        check(d.floating_selection() && d.floating_selection()->sources->front().layer == 1 &&
                  d.floating_selection()->sources->front().planes == std::vector<std::size_t>{1},
              "prior Float1 Cancel remaps owner and plane identity after live reordering");
    }
    {
        auto d = make(32, 24);
        d.data.active_plane()->raster->set_pixel(8, 4, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(full_selection(32, 24));
        marked_companion(d);
        d.application_vector_selection_flags = 1;
        d.vector_indication_active = false;
        auto archive = decode_vector_line_archive(d.data.layers[1]);
        archive.models[0].value.flags = 3;
        d.data.layers[1].specific = encode_vector_line_archive(archive);
        d.data.layers[1].common.flags[3] = d.data.layers[1].planes[0].common.flags[3] = 0;
        started(d);
        d.application_vector_selection_flags = 0x120;
        d.data.layers[1].common.flags[2] = 1;
        d.data.layers[1].common.runtime_operable = true;
        d.cancel_floating_transform();
        check(d.vector_indication_active &&
                  decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == 0x10003 &&
                  d.data.layers[1].common.flags[3] == 1 && d.region_selection.vector_flags == 0x120,
              "Cancel Select refresh creates new vector marks using current preferences and live owner admission");
    }
    for (bool resize : {false, true}) {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        marked_companion(d);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(1, 1);
        auto selected = rectangle_selection({1, 1, 2, 2}, {}, {8, 8});
        selected.state = SelectionLayerState::VectorIndicated;
        selected.mask = mask;
        selected.carrier_dpi = 72;
        selected.vector_cache = std::make_shared<const Layer>(d.data.layers[1]);
        selected.vector_cache_origin = {7, 9};
        d.set_region_selection(selected);
        started(d);
        d.application_vector_selection_flags = 1;
        d.region_selection.carrier_dpi = 288;
        if (resize) {
            d.region_selection.carrier_size = {9, 8};
            d.region_selection.mask = std::make_shared<const BinaryMask>(9, 8);
        }
        d.cancel_floating_transform();
        check(d.region_selection.state == SelectionLayerState::Mask && !d.region_selection.vector_cache &&
                  d.region_selection.vector_cache_origin == std::array<int, 2>{} &&
                  d.region_selection.vector_flags == 1 && d.region_selection.carrier_dpi == (resize ? 72 : 288),
              "Cancel normalizes state4, drops cache and uses live DPI only for equal carrier dimensions");
        check(!d.vector_indication_active && decode_vector_line_archive(d.data.layers[1]).models[0].value.flags == 3 &&
                  !d.data.layers[1].common.flags[3],
              "Cancel Select clears active marks with current bit0 before restoring raster pixels");
    }
    {
        auto d = make(8, 8);
        d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        check(d.begin_floating_selection_move("prior-floating prerequisite"), "prior-floating prerequisite");
        const auto original = d.floating_selection();
        started(d);
        d.data.layers[0].common.name = ascii("after Begin");
        d.application_vector_selection_flags = 1;
        d.cancel_floating_transform();
        check(d.floating_selection() && d.floating_selection()->delta == original->delta &&
                  d.floating_selection()->capture_frame == Rect{} && d.floating_selection()->same_document_source &&
                  d.data.layers[0].common.name == ascii("after Begin"),
              "prior-floating Cancel applies Float1 snapshot omissions and preserves current document content");
    }
    {
        auto base = make(8, 8);
        base.application_vector_selection_flags = 0;
        base.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        base.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        started(base);
        auto counted = base;
        allocation_test::allocation_count = 0;
        allocation_test::count_allocations = true;
        counted.cancel_floating_transform();
        allocation_test::count_allocations = false;
        const auto allocations = allocation_test::allocation_count;
        check(allocations > 0 && allocations < 1000, "Cancel privately prepares a bounded raster and selection result");
        const auto wire = encode_cel(base.data);
        const auto generation = base.state_generation();
        for (std::size_t i = 0; i < allocations; ++i) {
            auto d = base;
            allocation_test::fail_after = long(i);
            bool failed{};
            try {
                d.cancel_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(failed && d.floating_transform() == base.floating_transform() && d.state_generation() == generation &&
                      d.region_selection == base.region_selection && encode_cel(d.data) == wire,
                  "every Cancel allocation failure leaves live source, selection and modal ownership unpublished");
        }
        for (auto change : {LateChange::Flags, LateChange::Latch, LateChange::Selection, LateChange::Content,
                            LateChange::Operability}) {
            auto d = base;
            reentrant_document = &d;
            late_change = change;
            allocation_test::hook_after = allocations - 1;
            allocation_test::hook = change_failed_capture_source;
            rejects([&] { d.cancel_floating_transform(); },
                    "final-allocation source change invalidates Cancel publication");
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            check(injected && d.has_floating_transform() && d.state_generation() == generation,
                  "stale Cancel preserves newer source and active owner for retry");
            d.cancel_floating_transform();
            check(!d.has_floating_transform(), "Cancel retries against the newer live receiver");
        }
    }
}
}  // namespace
int main() {
    try {
        for (auto command : {FloatingTransformCommand::Scale, FloatingTransformCommand::Rotate,
                             FloatingTransformCommand::ReverseHorizontal, FloatingTransformCommand::ReverseVertical}) {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto original = encode_cel(d.data);
            reentrant_document = &d;
            reentrant_command = command;
            reentrant_command_rejected = false;
            allocation_test::hook = command_from_allocation;
            const auto result = d.execute_floating_transform_command(FloatingTransformCommand::Scale);
            const bool injected = !allocation_test::hook;
            allocation_test::hook = nullptr;
            check(injected && reentrant_command_rejected && result.session_active &&
                      result.begin == FloatingTransformBegin::Started,
                  "every public command rejects Begin allocation reentry without corrupting outer capture");
            d.cancel_floating_transform();
            check(encode_cel(d.data) == original && !d.can_undo(),
                  "outer capture remains cancellable after rejected reentrant command");
        }
        for (auto command : {FloatingTransformCommand::Rotate, FloatingTransformCommand::ReverseHorizontal}) {
            auto base = make(2, 2);
            base.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            auto counted = base;
            started(counted);
            allocation_test::allocation_count = 0;
            allocation_test::count_allocations = true;
            counted.execute_floating_transform_command(command);
            allocation_test::count_allocations = false;
            const auto count = allocation_test::allocation_count;
            check(count > 0 && count < 2000, "public command has bounded preparation allocations");
            for (std::size_t i = 0; i < count; ++i) {
                auto d = base;
                started(d);
                const auto state = d.floating_transform()->state();
                const auto generation = d.state_generation();
                const auto wire = encode_cel(d.data);
                bool failed{};
                try {
                    allocation_test::fail_after = long(i);
                    d.execute_floating_transform_command(command);
                } catch (const std::bad_alloc&) {
                    failed = true;
                } catch (...) {
                    allocation_test::fail_after = -1;
                    throw;
                }
                allocation_test::fail_after = -1;
                check(failed && d.has_floating_transform() && d.state_generation() == generation &&
                          d.floating_transform()->state().packet == state.packet &&
                          d.floating_transform()->state().records == state.records && encode_cel(d.data) == wire,
                      "every mode switch/reverse preparation allocation failure preserves active session");
            }
        }
        {
            auto base = make(2, 2);
            base.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto wire = encode_cel(base.data);
            auto counted = base;
            allocation_test::allocation_count = 0;
            allocation_test::count_allocations = true;
            counted.execute_floating_transform_command(FloatingTransformCommand::ReverseHorizontal);
            allocation_test::count_allocations = false;
            const auto count = allocation_test::allocation_count;
            auto d = base;
            allocation_test::fail_after = long(count - 1);
            bool failed{};
            try {
                d.execute_floating_transform_command(FloatingTransformCommand::ReverseHorizontal);
            } catch (const std::bad_alloc&) {
                failed = true;
            } catch (...) {
                allocation_test::fail_after = -1;
                throw;
            }
            allocation_test::fail_after = -1;
            check(failed && d.has_floating_transform() && !d.can_undo(),
                  "fresh Reverse late acceptance failure retains a retryable session after completed Begin");
            d.cancel_floating_transform();
            check(encode_cel(d.data) == wire && !d.can_undo(),
                  "late fresh Reverse failure can cancel to pre-capture content");
        }
        accepted_raster_history();
        successful_command_capture();
        cancel_raster_history();
        failed_command_capture();
        {
            auto d = make(2, 2);
            d.set_region_selection(cleared_selection());
            check(d.begin_floating_transform() == FloatingTransformBegin::NoSelection && !d.has_floating_transform(),
                  "fresh no-selection does not select whole document");
        }
        {
            auto d = make(2, 2, 64);
            d.data.active_plane()->raster->set_pixel(0, 0, {1, 2, 3, 255});
            check(d.begin_floating_transform() == FloatingTransformBegin::NoUsablePayload &&
                      !d.has_floating_transform() && !d.can_undo() && d.modified() &&
                      d.data.active_plane()->raster->pixel(0, 0) == Pixel{65535, 65535, 65535, 0},
                  "64 low-alpha capture leaves32 helper unusable and retains its dirty source cut without history");
        }
        {
            auto d = make(8, 8);
            auto& layer = d.data.layers[0];
            layer.common.width = 12;
            layer.planes[0].common.width = 12;
            layer.planes[0].raster = Raster(12, 8);
            layer.planes[0].raster->set_pixel(9, 2, Pixel::rgba8(255, 0, 0));
            d.set_region_selection(rectangle_selection({9, 1, 2, 3}, {}, {8, 8}));
            check(d.begin_floating_transform() == FloatingTransformBegin::NoUsablePayload &&
                      !d.has_floating_transform() && !d.has_floating_selection() && !d.can_undo() && d.modified() &&
                      d.data.active_plane()->raster->pixel(9, 2) == Pixel::rgba8(255, 255, 255, 0),
                  "opaque off-page capture leaves its source cut when the real page-sized helper is empty");
            d.data.active_plane()->raster->set_pixel(9, 2, Pixel::rgba8(255, 0, 0));
            d.data.active_plane()->raster->set_pixel(7, 2, Pixel::rgba8(0, 255, 0));
            d.set_region_selection(rectangle_selection({7, 1, 4, 3}, {}, {8, 8}));
            started(d);
            d.cancel_floating_transform();
            check(
                d.data.active_plane()->raster->pixel(7, 2) == Pixel::rgba8(0, 255, 0) &&
                    d.data.active_plane()->raster->pixel(9, 2) == Pixel::rgba8(255, 0, 0),
                "a boundary-crossing capture starts from its surviving page helper block and Cancel restores off-page content");
        }
        for (bool opaque : {false, true}) {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(11, 22, 33, opaque ? 255 : 0));
            const auto captured = prepare_floating_capture(d.data, d.region_selection);
            const auto payload = captured.floating->layers->front().planes[0].raster->tiles.at({0, 0});
            const auto before = *payload;
            std::uint64_t work = 128ull * 1024 * 1024;
            const auto result = floating_preview_detail::transform_has_blocks(captured.remainder, *captured.floating,
                                                                              work, 512ull * 1024 * 1024);
            check(
                result == opaque && work < 128ull * 1024 * 1024 && *payload == before,
                "real helper Optimize drops allocated-zero backing and retains opaque backing without mutating captured bytes");
            auto edge = make(257, 257);
            auto& raster = *edge.data.active_plane()->raster;
            raster.set_pixel(256, 256, Pixel::rgba8(11, 22, 33, opaque ? 255 : 0));
            (*raster.tiles.at({1, 1}))[7] = 255;
            const auto edge_capture = prepare_floating_capture(edge.data, full_selection(257, 257));
            work = 128ull * 1024 * 1024;
            check(
                floating_preview_detail::transform_has_blocks(edge_capture.remainder, *edge_capture.floating, work,
                                                              512ull * 1024 * 1024) == opaque,
                "helper Optimize retains nonzero tile coordinates and tests logical edge samples while ignoring opaque padding");
            if (!opaque)
                continue;
            for (bool storage : {false, true}) {
                work = storage ? 128ull * 1024 * 1024 : 1;
                const auto available = work;
                allocation_test::forbidden = 262144;
                allocation_test::attempted = false;
                bool capped = false;
                try {
                    (void)floating_preview_detail::transform_has_blocks(captured.remainder, *captured.floating, work,
                                                                        storage ? 262143 : 512ull * 1024 * 1024);
                } catch (const std::length_error&) {
                    capped = true;
                }
                allocation_test::forbidden = 0;
                check(
                    capped && !allocation_test::attempted && work == available,
                    "shared helper work/storage admission rejects before allocating a helper block and preserves the caller ledger");
            }
            std::stop_source stop;
            reentrant_stop = &stop;
            allocation_test::hook = stop_from_allocation;
            work = 128ull * 1024 * 1024;
            rejects(
                [&] {
                    (void)floating_preview_detail::transform_has_blocks(captured.remainder, *captured.floating, work,
                                                                        512ull * 1024 * 1024, stop.get_token());
                },
                "allocation-delivered cancellation rejects the helper probe");
            allocation_test::hook = nullptr;
            check(stop.stop_requested() && work == 128ull * 1024 * 1024 && *payload == before,
                  "cancelled helper preparation preserves caller work and immutable payload backing");
        }
        {
            auto counted = make(2, 2);
            counted.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            // The witness below reads the native block. Give the counting
            // fixture the identical cache state before measuring the last allocation.
            (void)encode_cel(counted.data);
            allocation_test::allocation_count = 0;
            allocation_test::count_allocations = true;
            const auto result = counted.begin_floating_transform();
            allocation_test::count_allocations = false;
            const auto allocations = allocation_test::allocation_count;
            check(result == FloatingTransformBegin::Started && allocations > 0,
                  "count a complete successful Begin preparation");
            counted.cancel_floating_transform();
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto wire = encode_cel(d.data);
            const auto selected = d.region_selection;
            const auto generation = d.state_generation();
            reentrant_document = &d;
            allocation_test::hook_after = allocations - 1;
            allocation_test::hook = disable_owner_from_allocation;
            rejects([&] { (void)d.begin_floating_transform(); },
                    "owner operability change at final Begin allocation rejects stale publication");
            const bool injected = allocation_test::hook == nullptr;
            allocation_test::hook = nullptr;
            allocation_test::hook_after = 0;
            check(injected && !d.data.layers[0].common.runtime_operable && !d.has_floating_transform() &&
                      !d.has_floating_selection() && !d.can_undo() && !d.can_redo() &&
                      d.state_generation() == generation && d.region_selection == selected &&
                      encode_cel(d.data) == wire,
                  "rejected Begin preserves newer operability, source pixels, selection and history");
        }
        for (int depth : {32, 64}) {
            auto d = make(2, 2, depth);
            const std::array<Pixel, 4> source{Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 255, 0), Pixel::rgba8(0, 0, 255),
                                              Pixel::rgba8(255, 255, 255)};
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    d.data.active_plane()->raster->set_pixel(x, y, source[std::size_t(y * 2 + x)]);
            const auto wire = encode_cel(d.data);
            const auto selection = d.region_selection;
            started(d);
            const auto count = d.floating_transform()->state().records;
            auto packet = floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 2, {0, 0});
            d.preview_floating_transform(packet);
            check(d.floating_transform()->state().records == count, "numeric preview does not append a raster record");
            rejects([&] { d.undo(); }, "public Undo is blocked while modal");
            rejects([&] { d.transact("blocked", [](DocumentData&) {}); },
                    "ordinary transaction cannot settle active TRNS as MoveImage");
            rejects([&] { d.set_region_selection(cleared_selection()); },
                    "selection replacement is blocked by transform ownership");
            d.cancel_floating_transform();
            check(!d.has_floating_transform() && !d.has_floating_selection() && !d.can_undo() &&
                      d.region_selection == selection,
                  "Cancel restores selection/floating and adds no history");
            check(encode_cel(d.data) == wire, "Cancel retains exact current CEL bytes");
            started(d);
            d.reverse_floating_transform(false);
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            check(raw.pixel(0, 0) == source[1] && raw.pixel(1, 1) == source[2],
                  "released horizontal reverse resamples real private payload");
            const auto outcome = d.accept_floating_transform();
            check(outcome.accepted && outcome.history && !d.has_floating_transform() && !d.has_floating_selection() &&
                      d.can_undo(),
                  "accept publishes exactly one compound step");
            check(d.data.active_plane()->raster->pixel(0, 0) == source[1],
                  "accepted transform writes original raster target");
            const auto accepted = encode_cel(d.data);
            d.undo();
            check(encode_cel(d.data) == wire && !d.can_undo(),
                  "one Undo reverses complete Transform source cut/materialization");
            d.redo();
            check(encode_cel(d.data) == accepted, "one Redo restores accepted native CEL content");
            check(decode_cel(accepted).active_plane()->raster->pixel(0, 0) == source[1],
                  "accepted transform survives CEL encode/decode");
        }
        {
            auto d = make(4, 1);
            const std::array<Pixel, 4> pixels{Pixel::rgba8(10, 20, 30, 255), Pixel::rgba8(100, 110, 120, 0),
                                              Pixel::rgba8(210, 220, 230, 128), Pixel::rgba8(50, 60, 70, 0)};
            for (int x = 0; x < 4; ++x)
                d.data.active_plane()->raster->set_pixel(x, 0, pixels[std::size_t(x)]);
            started(d);
            auto packet = floating_transform_scale_packet(d.floating_transform()->state().packet, .25, 1, {0, 0});
            d.release_floating_transform_scale(packet);
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            check(raw.width == 1 && raw.height == 1 && raw.pixel(0, 0) == Pixel::rgba8(110, 120, 130, 95),
                  "native32 low bins average RGB over nonzero-alpha samples and alpha over all samples");
            d.cancel_floating_transform();
        }
        {
            auto d = make(4, 1, 64);
            const std::array<Pixel, 4> pixels{Pixel{0x0001, 0x1111, 0x2222, 0xffff}, Pixel{0xdead, 0xbeef, 0xabcd, 0},
                                              Pixel{0x0103, 0x2223, 0x4445, 0x0101}, Pixel{0x1234, 0x2345, 0x3456, 0}};
            for (int x = 0; x < 4; ++x)
                d.data.active_plane()->raster->set_pixel(x, 0, pixels[std::size_t(x)]);
            started(d);
            auto packet = floating_transform_scale_packet(d.floating_transform()->state().packet, .25, 1, {0, 0});
            d.release_floating_transform_scale(packet);
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            check(raw.pixel(0, 0) == Pixel{0x0082, 0x199a, 0x3333, 0x4040},
                  "native64 low averaging preserves WORD low bits in private record raster");
            d.accept_floating_transform();
            check(d.data.active_plane()->raster->pixel(0, 0) == Pixel{0, 0x1919, 0x3333, 0x4040},
                  "normal target writeback samples64 through native Get32 promotion");
        }
        {
            auto d = make(3, 2);
            std::array<Pixel, 6> colors{};
            for (int i = 0; i < 6; ++i) {
                colors[std::size_t(i)] = Pixel::rgba8(unsigned(10 + i), unsigned(20 + i), unsigned(30 + i));
                d.data.active_plane()->raster->set_pixel(i % 3, i / 3, colors[std::size_t(i)]);
            }
            started(d);
            const auto packet = floating_transform_rotate_packet(d.floating_transform()->state().packet, 37, {1, 1});
            d.release_floating_transform_rotate(packet, 37);
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            const std::array<int, 9> map{-1, 0, -1, 3, 4, 1, -1, 4, 5};
            check(raw.width == 3 && raw.height == 3, "37-degree fixed12 kernel derives native integer output extent");
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) {
                    const auto index = map[std::size_t(y * 3 + x)];
                    check(raw.pixel(x, y) == (index < 0 ? Pixel{} : colors[std::size_t(index)]),
                          "independent source-only fixed12 37-degree full map");
                }
            check(d.floating_transform()->state().delta == d.floating_transform()->state().base_compensation &&
                      d.floating_transform()->state().delta[1] == -256,
                  "negative helper edge applies256-padded shared delta/base compensation");
            d.cancel_floating_transform();
        }
        {
            const auto q =
                FloatingTransformQuad{FloatingTransformPoint{-.25, -.5}, {1.25, -.5}, {1.25, 2.1}, {-.25, 2.1}};
            check(floating_transform_bounds(q) == Rect{-1, -1, 3, 4}, "quad bounds floor minima and ceil maxima");
            auto p = FloatingTransformPacket{q, {0, 0}};
            rejects([&] { (void)floating_transform_scale_packet(p, 0, 1, {0, 0}); },
                    "zero scale rejects before a record");
            p.quad[0].x = std::numeric_limits<double>::quiet_NaN();
            rejects([&] { (void)floating_transform_bounds(p.quad); },
                    "nonfinite quad rejects before integer conversion");
        }
        // Exercise a shared source tile at multiple physical positions.
        {
            auto d = make(43264, 256, 64);
            auto& r = *d.data.active_plane()->raster;
            auto tile = std::make_shared<Bytes>(r.tile_bytes(), 255);
            for (int x = 0; x < 169; ++x)
                r.tiles[{x, 0}] = tile;
            d.set_region_selection(rectangle_selection({0, 0, 43264, 128}, {}, {43264, 256}));
            const auto generation = d.state_generation();
            bool failed = false;
            allocation_test::forbidden = 524288;
            allocation_test::attempted = false;
            try {
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            }
            allocation_test::forbidden = 0;
            check(failed && allocation_test::attempted, "aliased source requires a private writable tile");
            check(!d.has_floating_transform() && !d.can_undo() && d.state_generation() == generation &&
                      r.tiles.at({0, 0}) == tile,
                  "failed clone publishes no cut, session or history");
        }
        for (int method = 0; method < 4; ++method) {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            const auto original = d.floating_transform();
            const auto generation = d.state_generation();
            const auto value = original->state().packet;
            std::stop_source stop;
            reentrant_stop = &stop;
            allocation_test::hook = stop_from_allocation;
            bool rejected = false;
            try {
                if (method == 0)
                    d.preview_floating_transform(value, stop.get_token());
                else if (method == 1)
                    d.release_floating_transform_scale(value, 0, stop.get_token());
                else if (method == 2)
                    d.release_floating_transform_rotate(value, 0, stop.get_token());
                else
                    d.reverse_floating_transform(false, stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            allocation_test::hook = nullptr;
            check(stop.stop_requested() && rejected && d.floating_transform() == original &&
                      d.state_generation() == generation,
                  "late allocation cancellation wins before Preview/Scale/Rotate/Reverse publication");
            d.cancel_floating_transform();
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto wire = encode_cel(d.data);
            started(d);
            reentrant_document = &d;
            allocation_test::hook = cancel_from_allocation;
            rejects([&] { d.preview_floating_transform(d.floating_transform()->state().packet); },
                    "reentrant Cancel cannot resurrect cancelled preview");
            allocation_test::hook = nullptr;
            check(!d.has_floating_transform() && !d.can_undo() && encode_cel(d.data) == wire,
                  "reentrant Cancel preserves original document and history");
        }
        for (int depth : {32, 64}) {
            auto d = make(4, 4, depth);
            d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(12, 34, 56));
            d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {4, 4}));
            started(d);
            check(d.data.active_plane()->raster->pixel(1, 1) == Pixel{},
                  "partial rectangle capture uses native initialized transparent white at32/64 depths");
            d.cancel_floating_transform();
        }
        {
            auto d = make(25088, 256, 64);
            auto& r = *d.data.active_plane()->raster;
            auto tile = std::make_shared<Bytes>(r.tile_bytes(), 255);
            for (int x = 0; x < 98; ++x)
                r.tiles[{x, 0}] = tile;
            d.set_region_selection(rectangle_selection({0, 0, 25088, 128}, {}, {25088, 256}));
            allocation_test::peak_tiles = allocation_test::live_tiles;
            started(d);
            d.cancel_floating_transform();
            check(!d.has_floating_transform() && !d.can_undo() &&
                      d.data.active_plane()->raster->pixel(0, 0) == Pixel{65535, 65535, 65535, 65535},
                  "admitted49MiB aliased source can Cancel using reserved rollback publication role");
            check(allocation_test::peak_tiles > tile->size(), "captured blocks own storage independent of the input");
        }
        {
            auto d = make(8, 8);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            d.data.layers[0].common.x = std::numeric_limits<int>::min();
            d.set_region_selection(rectangle_selection({0, 0, 8, 8}, {std::numeric_limits<int>::min(), 0}, {8, 8}));
            check(d.begin_floating_transform() == FloatingTransformBegin::Unsupported && !d.has_floating_transform() &&
                      !d.can_undo(),
                  "INT_MIN source origin rejects before publishing an unusable packet/session");
        }
        for (int depth : {32, 64}) {
            auto d = make(514, 1, depth);
            for (int x = 0; x < 514; ++x)
                d.data.active_plane()->raster->set_pixel(
                    x, 0,
                    x < 256 ? Pixel::rgba8(10, 20, 30, 255)
                            : (x < 512 ? Pixel::rgba8(200, 100, 50, 128) : Pixel::rgba8(250, 0, 10, 255)));
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 3. / 514, 1, {0, 0}));
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            const std::array<Pixel, 3> oracle32{Pixel::rgba8(10, 20, 30, 255), Pixel::rgba8(200, 100, 50, 128),
                                                Pixel::rgba8(250, 0, 10, 255)},
                oracle64{Pixel{2570, 5140, 7710, 65535}, Pixel{27127, 15480, 10295, 49120},
                         Pixel{51549, 25401, 12730, 33275}};
            check(raw.width == 3, "514-to3 native Low output extent");
            for (int x = 0; x < 3; ++x)
                check(raw.pixel(x, 0) == (depth == 32 ? oracle32 : oracle64)[std::size_t(x)],
                      "independent cross256 source-block32 versus global-bin64 literal");
            d.cancel_floating_transform();
        }
        for (int depth : {32, 64}) {
            auto d = make(1, 1, depth);
            const auto color = Pixel::rgba8(13, 27, 39);
            d.data.active_plane()->raster->set_pixel(0, 0, color);
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 512, 1, {0, 0}));
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            check(raw.width == 512, "1-to512 low upscaling spans two physical destination blocks");
            for (int x : {0, 255, 256, 511})
                check(raw.pixel(x, 0) == (depth == 32 && x < 256 ? Pixel{} : color),
                      "native32 empty first mapped source request differs from64 global sampling");
            d.cancel_floating_transform();
        }
        {
            auto d = make(4, 1);
            for (int x = 0; x < 4; ++x)
                d.data.active_plane()->raster->set_pixel(x, 0, Pixel::rgba8(unsigned(10 + 10 * x), 0, 0));
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, .5, 1, {0, 0}));
            d.reverse_floating_transform(false);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 1, {0, 0}));
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            const std::array<unsigned, 4> expected{35, 35, 15, 15};
            check(d.floating_transform()->state().records == 4,
                  "three distinct releases preserve their ordered native records");
            for (int x = 0; x < 4; ++x)
                check(raw.pixel(x, 0) == Pixel::rgba8(expected[std::size_t(x)], 0, 0),
                      "ordered shrink-reverse-expand preserves intermediate Low averages");
            d.accept_floating_transform();
            check(d.can_undo(), "three released records finalize one compound history item");
            d.undo();
            check(!d.can_undo() && d.data.active_plane()->raster->pixel(3, 0) == Pixel::rgba8(40, 0, 0),
                  "one Undo restores all three released record effects");
        }
        {
            auto d = make(4, 1);
            for (int x = 0; x < 4; ++x)
                d.data.active_plane()->raster->set_pixel(x, 0, Pixel::rgba8(unsigned(10 + 10 * x), 0, 0));
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, .5, 1, {0, 0}));
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 1, {0, 0}));
            d.reverse_floating_transform(false);
            d.reverse_floating_transform(false);
            const auto raw = d.floating_transform()->transformed_plane(0, 0);
            for (int x = 0; x < 4; ++x)
                check(raw.pixel(x, 0) == Pixel::rgba8(unsigned(10 + 10 * x), 0, 0),
                      "adjacent same Scale flags use latest absolute box and paired horizontal reversals cancel");
            d.cancel_floating_transform();
        }
        for (bool majority : {false, true}) {
            auto d = make(4, 1);
            for (int x = 0; x < 4; ++x)
                d.data.active_plane()->raster->set_pixel(x, 0, Pixel::rgba8(255, 0, 0));
            auto bits = std::make_shared<BinaryMask>(4, 1);
            bits->set(0, 0);
            bits->set(2, 0);
            if (majority)
                bits->set(1, 0);
            d.set_region_selection({SelectionLayerState::Mask, {0, 0, 4, 1}, {}, bits, {4, 1}});
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, .25, 1, {0, 0}));
            check(d.region_selection.state == SelectionLayerState::Mask &&
                      d.region_selection.mask->test(0, 0) == majority,
                  "1bit native Low uses strict majority with zero at ties");
            d.cancel_floating_transform();
        }
        {
            auto d = make(257, 257, 64);
            for (int y = 0; y < 257; ++y)
                for (int x = 0; x < 257; ++x)
                    d.data.active_plane()->raster->set_pixel(x, y, {65535, 65535, 65535, 65535});
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 1. / 257, 1. / 257, {0, 0}));
            check(d.floating_transform()->transformed_plane(0, 0).pixel(0, 0) == Pixel{508, 508, 508, 508},
                  "native64 accumulation wraps32 bits before dividing66049 samples");
            d.accept_floating_transform();
            check(d.data.active_plane()->raster->pixel(0, 0) == Pixel{257, 257, 257, 257},
                  "normal accepted64 writeback promotes wrapped high bytes rather than private WORD low bits");
        }
        for (int method = 0; method < 3; ++method) {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            check(d.begin_floating_selection_move("prior"), "ordinary local floater prerequisite starts");
            const auto prior = d.floating_selection();
            const auto history = d.can_undo();
            d.set_region_selection(cleared_selection());
            started(d);
            if (method == 0)
                d.release_floating_transform_scale(d.floating_transform()->state().packet);
            else if (method == 1)
                d.release_floating_transform_rotate(d.floating_transform()->state().packet, 0);
            else
                d.reverse_floating_transform(true);
            check(d.region_selection.state == SelectionLayerState::Cleared && !d.region_selection.mask,
                  "state0 prior floater skips every native mask producer");
            d.cancel_floating_transform();
            check(d.has_floating_selection() && d.floating_selection()->delta == prior->delta &&
                      d.can_undo() == history && !d.region_selection.active(),
                  "Cancel restores prior floater and preexisting history with cleared selection");
        }
        {
            auto original = make(2, 2);
            original.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            auto bytes = std::make_shared<Bytes>(encode_cel(original.data));
            auto loaded = decode_cel(*bytes);
            loaded.original = bytes;
            auto baseline = std::make_shared<DocumentData>(loaded);
            baseline->original_content.reset();
            loaded.original_content = baseline;
            Document d(std::move(loaded));
            d.set_region_selection(rectangle_selection({0, 0, 2, 2}, {}, {2, 2}));
            const auto exact = *bytes;
            started(d);
            (*bytes)[0] ^= 1;
            baseline->active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
            check(d.floating_transform()->transformed_plane(0, 0).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                  "retained writable raw/baseline aliases cannot mutate admitted source payload");
            d.cancel_floating_transform();
            check(d.can_save_exact() && *d.data.original == exact &&
                      d.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                  "Cancel restores privately frozen original raw bytes and semantic baseline");
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            d.data.layers[0].runtime_vector_high_water[1] = 63;
            rejects([&] { d.accept_floating_transform(); },
                    "allocator-only mutation makes transform's full document candidate stale");
            check(d.data.layers[0].runtime_vector_high_water[1] == 63 && d.has_floating_transform(),
                  "rejected transform acceptance retains foreign runtime H and pending session");
            d.cancel_floating_transform();
            check(d.data.layers[0].runtime_vector_high_water[1] == 63 && !d.has_floating_transform(),
                  "explicit transform Cancel preserves the live allocator outside raster history ownership");
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            auto session = d.floating_transform();
            d.data.layers[0].specific.push_back(17);
            rejects([&] { d.accept_floating_transform(); },
                    "generation-free metadata mutation makes the source snapshot stale");
            d.cancel_floating_transform();
            check(
                d.data.layers[0].specific == Bytes{17} &&
                    d.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                    session->transformed_plane(0, 0).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                "stale Cancel restores bound pixels while preserving live owner metadata and immutable session source");
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
            check(session->transformed_plane(0, 0).pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                  "published rollback raster does not expose old session tile aliases");
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            const auto wire = encode_cel(d.data);
            allocation_test::forbidden = 262144;
            allocation_test::attempted = false;
            bool failed = false;
            try {
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            }
            allocation_test::forbidden = 0;
            check(failed && allocation_test::attempted && !d.has_floating_transform() && !d.can_undo() &&
                      encode_cel(d.data) == wire,
                  "failed source snapshot allocation leaves Begin completely unpublished");
            started(d);
            const auto session = d.floating_transform();
            allocation_test::forbidden = 262144;
            rejects([&] { d.accept_floating_transform(); },
                    "failed Accept tile allocation leaves the active modal owner recoverable");
            allocation_test::forbidden = 0;
            check(d.floating_transform() == session && !d.can_undo(),
                  "Accept allocation failure preserves session and isolated history");
            d.cancel_floating_transform();
        }
        for (int field : {0, 2, 3}) {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            if (field == 0)
                d.data.layers[0].family = 0x20000200;
            if (field == 2)
                d.data.active_plane()->raster->resolution = 72;
            if (field == 3)
                d.data.active_plane()->common.opacity_mode = 4;
            check(d.begin_floating_transform() == FloatingTransformBegin::Unsupported && !d.has_floating_transform() &&
                      !d.can_undo(),
                  "vector/mixed-DPI/material-mode sources explicitly reject unsupported profile");
        }
        for (auto family : {0x40000200u, 0x40001000u}) {
            auto only = make(2, 2);
            only.data.layers[0].family = family;
            only.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            check(only.begin_floating_transform() == FloatingTransformBegin::NoUsablePayload &&
                      !only.has_floating_transform() && !only.can_undo() &&
                      only.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0),
                  "an auxiliary-only source is skipped and reports no payload");
            auto mixed = make(2, 2);
            mixed.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            auto auxiliary = mixed.data.layers[0];
            auxiliary.family = family;
            auxiliary.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
            mixed.data.layers.push_back(std::move(auxiliary));
            started(mixed);
            check(mixed.floating_selection()->layers->size() == 1 &&
                      mixed.floating_selection()->sources->front().layer == 0 &&
                      mixed.floating_transform()->transformed_plane(0, 0).pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                      mixed.data.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                  "auxiliary selected peers preserve normal source capture and remain untouched");
            mixed.cancel_floating_transform();
            check(mixed.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
                      mixed.data.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 0, 255) &&
                      !mixed.can_undo(),
                  "Cancel restores the captured normal source alongside the skipped auxiliary peer");
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            d.transact(
                "existing",
                [](DocumentData& data) { data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0)); },
                HistorySelection::PreserveCurrent);
            d.undo();
            check(d.can_redo(), "redo prerequisite exists before modal session");
            started(d);
            check(!d.can_save_exact() && !d.can_copy_current_plane() && !d.can_delete_selected_planes(),
                  "modal save/topology query guards agree with executing guards");
            rejects([&] { d.save(std::filesystem::temp_directory_path() / "trns-must-not-save.cel"); },
                    "Save refuses to settle an active Transform");
            auto other = make(2, 2);
            rejects([&] { other.swap_runtime(d); }, "runtime exchange checks both documents for modal ownership");
            d.cancel_floating_transform();
            check(d.can_redo() && !d.can_undo(), "Cancel retains preexisting redo without creating a history item");
        }
        {
            auto d = make(2, 2);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            d.reverse_floating_transform(false);
            d.accept_floating_transform();
            const auto path = std::filesystem::temp_directory_path() /
                              ("paintman-trns-native-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            try {
                d.save(path);
                const auto reopened = decode_cel(read_file(path));
                check(reopened.active_plane()->raster->pixel(1, 0) == Pixel::rgba8(255, 0, 0),
                      "actual Document Save and CEL reopen retain transformed target pixels");
            } catch (...) {
                std::filesystem::remove(path);
                throw;
            }
            std::filesystem::remove(path);
        }
        {
            auto d = make(2, 2);
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    d.data.active_plane()->raster->set_pixel(x, y, Pixel::rgba8(10, 20, 30));
            const auto wire = encode_cel(d.data);
            started(d);
            d.preview_floating_transform(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 2, {0, 0}));
            const auto outcome = d.accept_floating_transform();
            check(outcome.accepted && !outcome.changed && outcome.history && encode_cel(d.data) == wire,
                  "Preview-only identity Accept keeps released pixels yet creates one native compound history");
            d.undo();
            check(!d.can_undo() && encode_cel(d.data) == wire,
                  "unchanged Accept still has exactly one undoable modal transaction");
        }
        {
            auto d = make(2, 1);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            d.data.active_plane()->raster->set_pixel(1, 0, Pixel::rgba8(0, 255, 0));
            auto second = d.data.layers[0];
            second.common.name = ascii("second source");
            second.planes[0].raster = Raster(2, 1, 32, d.data.base.dpi);
            second.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
            second.planes[0].raster->set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
            d.data.layers.push_back(std::move(second));
            const auto before = encode_cel(d.data);
            started(d);
            d.reverse_floating_transform(false);
            d.accept_floating_transform();
            check(d.data.layers[0].planes[0].raster->pixel(0, 0) == Pixel::rgba8(0, 255, 0) &&
                      d.data.layers[1].planes[0].raster->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                  "one modal record replays across all captured source-object mappings");
            d.undo();
            check(!d.can_undo() && encode_cel(d.data) == before,
                  "all transformed target layers share one compound Undo");
            d.redo();
            check(d.data.layers[1].planes[0].raster->pixel(1, 0) == Pixel::rgba8(0, 0, 255),
                  "multi-target Redo restores actual second source pixels");
        }
        {
            auto d = make(4, 1);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(40, 50, 60, 0));
            d.data.active_plane()->raster->set_pixel(1, 0, Pixel::rgba8(70, 80, 90, 0));
            d.data.active_plane()->raster->set_pixel(2, 0, Pixel::rgba8(255, 0, 0));
            d.data.active_plane()->raster->set_pixel(3, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            d.release_floating_transform_scale(
                floating_transform_scale_packet(d.floating_transform()->state().packet, .5, 1, {0, 0}));
            check(d.floating_transform()->transformed_plane(0, 0).pixel(0, 0) == Pixel{0, 0, 0, 0},
                  "Low bin with no nonzero alpha retains native raw ZERO distinct from ClrRect WHITE");
            d.cancel_floating_transform();
        }
        {
            auto d = make(50000, 1);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            started(d);
            d.release_floating_transform_scale(d.floating_transform()->state().packet);
            check(d.floating_transform()->transformed_plane(0, 0).width == 50000,
                  "equal-size native Copy bypasses otherwise overflowing Low multiplication");
            const auto session = d.floating_transform();
            rejects(
                [&] {
                    d.release_floating_transform_scale(
                        floating_transform_scale_packet(session->state().packet, 49999. / 50000, 1, {0, 0}));
                },
                "nonidentity Low signed partition products reject before publishing unsupported arithmetic");
            check(d.floating_transform() == session,
                  "overflowing Low release preserves the last admitted record and selection");
            d.cancel_floating_transform();
        }
        {
            auto d = make(16, 16, 64);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            constexpr std::size_t name_bytes = 65535;
            d.data.layers[0].common.name.assign(name_bytes, 'A');
            d.set_region_selection(rectangle_selection({0, 0, 16, 8}, {}, {16, 16}));
            allocation_test::forbidden = name_bytes;
            allocation_test::attempted = false;
            bool failed = false;
            try {
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            }
            allocation_test::forbidden = 0;
            check(failed && allocation_test::attempted && !d.has_floating_transform() && !d.can_undo(),
                  "a failed name copy leaves the transform unpublished");
        }
        {
            auto d = make(100000, 700);
            auto& r = *d.data.active_plane()->raster;
            auto tile = std::make_shared<Bytes>(r.tile_bytes(), 255);
            r.tiles[{0, 0}] = tile;
            r.tiles[{390, 2}] = tile;
            auto bits = std::make_shared<BinaryMask>(100000, 700);
            bits->set(0, 0);
            bits->set(99999, 699);
            d.set_region_selection({SelectionLayerState::Mask, {0, 0, 100000, 700}, {}, bits, {100000, 700}});
            allocation_test::forbidden = 262144;
            allocation_test::attempted = false;
            bool failed = false;
            try {
                (void)d.begin_floating_transform();
            } catch (const std::bad_alloc&) {
                failed = true;
            }
            allocation_test::forbidden = 0;
            check(failed && allocation_test::attempted && !d.has_floating_transform() && !d.can_undo(),
                  "failed raster allocation preserves the source under a large sparse mask");
        }
        {
            auto d = make(256, 256);
            d.data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
            auto bits = std::make_shared<BinaryMask>(256, 256);
            bits->set(0, 0);
            const RegionSelection selected{SelectionLayerState::Mask, {0, 0, 1, 1}, {}, bits, {256, 256}};
            std::uint64_t work = 3, bytes = 512ull * 1024 * 1024;
            bool capped = false;
            allocation_test::forbidden = 262144;
            allocation_test::attempted = false;
            try {
                (void)prepare_transform_floating_capture(d.data, selected, work, bytes, {});
            } catch (const std::length_error&) {
                capped = true;
            }
            allocation_test::forbidden = 0;
            check(capped && !allocation_test::attempted && work == 3,
                  "narrow mask capture precharges complete touched logical tiles for Optimize before allocation");
            rejects([&] { admit_transform_floating_capture_work(d.data, selected, 3); },
                    "pure capture admission uses the same whole-tile Optimize visit bound");
        }
        {
            auto d = make(2, 2);
            const std::array<Pixel, 4> source{Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 255, 0), Pixel::rgba8(0, 0, 255),
                                              Pixel::rgba8(255, 255, 255)};
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    d.data.active_plane()->raster->set_pixel(x, y, source[std::size_t(y * 2 + x)]);
            started(d);
            d.preview_floating_transform(
                floating_transform_scale_packet(d.floating_transform()->state().packet, 2, 2, {0, 0}));
            auto image = d.floating_transform()->preview_raster();
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x)
                    check(image.pixel(x, y) == source[0],
                          "actual pending Scale preview privately resamples and clips to document page");
            image.set_pixel(0, 0, source[2]);
            check(d.floating_transform()->state().records == 1 &&
                      d.floating_transform()->preview_raster().pixel(0, 0) == source[0] &&
                      d.floating_transform()->transformed_plane(0, 0).pixel(1, 0) == source[1],
                  "preview composite returns independent tiles and never commits its synthetic preview record");
            d.cancel_floating_transform();
        }
        {
            auto d = make(1024, 1024);
            auto& source = *d.data.active_plane()->raster;
            auto tile = std::make_shared<Bytes>(source.tile_bytes(), 255);
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    source.tiles[{x, y}] = tile;
            d.data.base = make_document(4096, 1024).base;
            auto line = d.data.layers[0];
            line.common.width = 4000;
            line.common.height = 1000;
            line.common.depth = 1;
            line.common.opacity_mode = 2;
            line.common.flags[2] = 0;
            line.planes[0].common.width = 4000;
            line.planes[0].common.height = 1000;
            line.planes[0].common.depth = 1;
            line.planes[0].common.flags[2] = 0;
            line.planes[0].raster = Raster(4000, 1000, 1, d.data.base.dpi);
            for (int i = 0; i < 33; ++i)
                d.data.layers.push_back(line);
            started(d);
            const auto preview = d.floating_transform()->preview_raster();
            check(preview.width == 4096 && preview.height == 1024 && d.has_floating_transform(),
                  "a wide page with multiple companion layers retains the live transform during preview");
            d.cancel_floating_transform();
        }
        {
            auto d = make(8, 8);
            d.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            check(d.begin_floating_selection_move("prior origin"),
                  "prior floater source starts for padded-coordinate boundary");
            d.move_floating_selection(std::numeric_limits<int>::min() + 256, 0);
            d.set_region_selection(cleared_selection());
            started(d);
            const auto session = d.floating_transform();
            const auto packet = floating_transform_scale_packet(session->state().packet, 1.5, 1,
                                                                {double(std::numeric_limits<int>::min() + 766), 0});
            rejects([&] { d.release_floating_transform_scale(packet); },
                    "native256 helper padding rejects a newly reached INT_MIN delta before publication");
            check(d.floating_transform() == session && d.floating_transform()->state().records == 1 &&
                      d.floating_transform()->state().delta[0] == std::numeric_limits<int>::min() + 256,
                  "failed padded origin release preserves admitted prior state and record list");
            d.cancel_floating_transform();
        }
        std::cout << checks << " floating transform checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
