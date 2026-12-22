#include "../src/document/modal_document_guard.hpp"
#include "retas/clipboard.hpp"
#include "retas/preview.hpp"
#include "retas/fill.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <set>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1;
using State = retas::SelectionLayerState;
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
bool same_payload(const retas::FloatingSelection& actual, const retas::FloatingSelection& before) {
    retas::DocumentData a, b;
    a.layers = *actual.layers;
    b.layers = *before.layers;
    if (!retas::modal_detail::data_same(a, b) || actual.kind != before.kind || actual.delta != before.delta ||
        actual.target != before.target || actual.tight_bounds != before.tight_bounds ||
        actual.native_clipboard != before.native_clipboard || actual.clipboard_local != before.clipboard_local ||
        actual.clipboard_current_plane_only != before.clipboard_current_plane_only ||
        bool(actual.sources) != bool(before.sources))
        return false;
    if (actual.sources) {
        if (actual.sources->size() != before.sources->size())
            return false;
        for (std::size_t i = 0; i < actual.sources->size(); ++i)
            if ((*actual.sources)[i].layer != (*before.sources)[i].layer ||
                (*actual.sources)[i].planes != (*before.sources)[i].planes)
                return false;
    }
    return true;
}
void raw(retas::Raster& raster, int x, int y, std::uint64_t value) {
    auto& bytes = raster.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<retas::Bytes>(raster.tile_bytes(), 0);
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    if (raster.depth < 8) {
        const unsigned shift = 8 - raster.depth - unsigned(p * raster.depth % 8), mask = ((1u << raster.depth) - 1)
                                                                                         << shift;
        (*bytes)[p * raster.depth / 8] = std::uint8_t(((*bytes)[p * raster.depth / 8] & ~mask) | (value << shift));
    } else
        for (int i = 0; i < raster.depth / 8; ++i)
            (*bytes)[p * (raster.depth / 8) + i] = std::uint8_t(value >> (8 * i));
}
retas::FloatingSelection exported(retas::DocumentData data, bool mono = false) {
    if (mono) {
        data.layers[0].family = 0x11000800;
        data.layers[0].planes[0].family = 0x12100001;
    }
    retas::FloatingSelection result;
    result.kind = retas::FloatingKind::General;
    result.capture_frame = result.tight_bounds = {0, 0, data.base.width(), data.base.height()};
    result.layers = std::make_shared<const std::vector<retas::Layer>>(std::move(data.layers));
    return result;
}
retas::DocumentData target(int width, int height, bool mono = false) {
    auto data = retas::make_document(width, height);
    if (mono) {
        data.layers[0].family = 0x11000800;
        data.layers[0].planes[0].family = 0x12100001;
    }
    return data;
}
void row(const retas::RegionSelection& selected, unsigned expected, int count = 4, int y = 0) {
    for (int x = 0; x < count; ++x)
        check((selected.mask && selected.mask->test(x, y)) == bool(expected & (0x80u >> x)),
              "mask matches independent MSB-first byte oracle");
}
std::set<std::pair<int, int>> blocks(const retas::RegionSelection& selection) {
    std::set<std::pair<int, int>> result;
    if (selection.mask)
        for (int y = 0; y < (selection.mask->height() + 255) / 256; ++y)
            for (int x = 0; x < (selection.mask->width() + 255) / 256; ++x)
                if (selection.mask->block_present(x, y))
                    result.emplace(x, y);
    return result;
}
void byte_oracles() {
    auto data = retas::make_document(4, 1);
    auto& r = *data.active_plane()->raster;
    raw(r, 0, 0, 0x00422317);
    raw(r, 1, 0, 0xffffffff);
    raw(r, 2, 0, 0x01000000);
    raw(r, 3, 0, 0x80ff0000);
    for (bool mono : {false, true}) {
        const auto payload = exported(data, mono);
        const auto source = retas::encode_cel(data);
        auto imported = retas::prepare_plain_paste(target(4, 1, mono), payload, true);
        row(imported.selection, mono ? 0x30 : 0x70);
        check(imported.floating && imported.selection.state == State::Mask &&
                  imported.floating->capture_frame == payload.capture_frame &&
                  imported.floating->tight_bounds == payload.tight_bounds && retas::encode_cel(data) == source,
              "content selection retains both floating frames and original source bytes");
    }
    auto payload = exported(data, true);
    auto destination = target(4, 1, true);
    auto imported = retas::prepare_targeted_paste(destination, payload, {0, 0}, true);
    row(imported.selection, 0x70);
    check(imported.floating->kind == retas::FloatingKind::TargetedPaintMono,
          "targeted kind3 is selected before mask generation and retains white alpha");
    for (int depth : {1, 2, 8, 16, 24, 64}) {
        data = retas::make_document(4, 1, depth);
        auto& source = *data.active_plane()->raster;
        const std::array<std::uint64_t, 4> values =
            depth == 1    ? std::array<std::uint64_t, 4>{0, 1, 0, 1}
            : depth == 2  ? std::array<std::uint64_t, 4>{0, 1, 2, 3}
            : depth == 8  ? std::array<std::uint64_t, 4>{0, 1, 127, 255}
            : depth == 16 ? std::array<std::uint64_t, 4>{0, 0xff01, 0xffff, 0x00ff}
            : depth == 24 ? std::array<std::uint64_t, 4>{0xffffff, 0, 0xfffffe, 0xffffff}
                          : std::array<std::uint64_t, 4>{0x00ff000000000000, 0x0100000000000000, 0xfffffffeffffffff,
                                                         0xffff000000000000};
        for (int x = 0; x < 4; ++x)
            raw(source, x, 0, values[x]);
        imported = retas::prepare_plain_paste(target(4, 1, true), exported(data, true), true);
        row(imported.selection, depth == 1 || depth == 64   ? 0x50
                                : depth == 2 || depth == 16 ? 0x10
                                : depth == 8                ? 0x70
                                                            : 0x60);
        if (depth == 64) {
            imported = retas::prepare_plain_paste(target(4, 1), exported(data), true);
            row(imported.selection, 0x70);
            data.active_plane()->common.opacity_mode = 5;
            imported = retas::prepare_plain_paste(target(4, 1), exported(data), true);
            row(imported.selection, 0x50);
        }
    }
}
void helper_backing() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(512, 256, depth);
        data.layers[0].common.opacity = 0;
        raw(*data.active_plane()->raster, 256, 0, 0);
        auto foreground = retas::make_document(512, 256);
        raw(*foreground.active_plane()->raster, 1, 1, 0xff000000);
        data.layers.push_back(foreground.layers[0]);
        const auto imported = retas::prepare_plain_paste(target(512, 256), exported(data), true);
        check(imported.selection.bounds == retas::Rect{1, 1, 1, 1} &&
                  blocks(imported.selection) == std::set<std::pair<int, int>>{{0, 0}, {1, 0}},
              "native source presence allocates helper and mask blocks before density, alpha or depth-switch skips");
    }
    auto data = retas::make_document(512, 256);
    raw(*data.active_plane()->raster, 1, 1, 0xff000000);
    auto imported = retas::prepare_plain_paste(target(512, 256), exported(data), true);
    check(blocks(imported.selection) == std::set<std::pair<int, int>>{{0, 0}},
          "absent ordinary source tiles remain absent");
    data = retas::make_document(512, 256);
    data.layers[0].common.opacity_mode = 2;
    imported = retas::prepare_plain_paste(target(512, 256), exported(data), true);
    check(imported.selection.bounds == retas::Rect{0, 0, 512, 256} && blocks(imported.selection).size() == 2,
          "opaque missing source fills white helper and selects its alpha");
    data = retas::make_document(257, 1, 1);
    auto& p = *data.active_plane();
    p.common.width = 2049;
    p.common.height = 8;
    p.common.resolution = 1152;
    p.raster = retas::Raster(2049, 8, 1, 1152);
    raw(*p.raster, 2048, 0, 0);
    auto black = retas::make_document(257, 1);
    raw(*black.active_plane()->raster, 1, 0, 0xff000000);
    data.layers.push_back(black.layers[0]);
    imported = retas::prepare_plain_paste(target(257, 1), exported(data), true);
    check(imported.selection.bounds == retas::Rect{1, 0, 1, 1} &&
              blocks(imported.selection) == std::set<std::pair<int, int>>{{0, 0}, {1, 0}},
          "scaled residual source allocates a helper tile before discovering no complete sampling cell");
    data = retas::make_document(520, 260);
    raw(*data.active_plane()->raster, 1, 1, 0xff000000);
    auto mono = exported(data, true);
    mono.capture_frame = {0, 0, 768, 512};
    imported = retas::prepare_plain_paste(target(768, 512, true), mono, true);
    check(blocks(imported.selection) == std::set<std::pair<int, int>>{{0, 0}, {2, 0}, {0, 1}, {1, 1}, {2, 1}} &&
              imported.selection.bounds == retas::Rect{1, 1, 1, 1},
          "generic Copy32 preserves partial missing blocks and applies full-missing delayed erase");
    mono.capture_frame = {0, 0, 520, 260};
    imported = retas::prepare_plain_paste(target(520, 260, true), mono, true);
    check(blocks(imported.selection) == std::set<std::pair<int, int>>{{0, 0}},
          "exact CopyAll preserves the original sparse helper topology");
    // A nonintegral owner offset reaches an empty neighbor through NextX.
    data = retas::make_document(255, 1);
    data.layers[0].common.x = 1;
    raw(*data.active_plane()->raster, 1, 0, 0xff000000);
    mono = exported(data, true);
    mono.capture_frame = mono.tight_bounds = {0, 0, 520, 1};
    imported = retas::prepare_plain_paste(target(520, 1, true), mono, true);
    check(imported.selection.mask->block_present(1, 0) && imported.selection.mask->test(2, 0),
          "unaligned Copy32 one-past cursor retains an empty neighboring helper block");
    data = retas::make_document(256, 255);
    data.layers[0].common.y = 1;
    raw(*data.active_plane()->raster, 1, 1, 0xff000000);
    mono = exported(data, true);
    mono.capture_frame = mono.tight_bounds = {0, 0, 256, 520};
    imported = retas::prepare_plain_paste(target(256, 520, true), mono, true);
    check(imported.selection.mask->block_present(0, 1) && imported.selection.mask->test(1, 2),
          "Copy32 aligned-X row path preserves the final NextY allocation");
}
void geometry_and_raw_copy() {
    auto data = retas::make_document(768, 1);
    for (int x = 510; x < 530; ++x)
        raw(*data.active_plane()->raster, x, 0, 0xff000000);
    auto carrier = retas::cleared_selection({91, -7}, {520, 1});
    carrier.vector_flags = 0xBEE;
    auto imported = retas::prepare_plain_paste(target(768, 1), exported(data), true, carrier);
    check(imported.selection.origin == std::array<int, 2>{} &&
              imported.selection.carrier_size == std::array<int, 2>{520, 1} &&
              imported.selection.bounds == retas::Rect{510, 0, 10, 1} && imported.selection.vector_flags == 0xBEE &&
              blocks(imported.selection) == std::set<std::pair<int, int>>{{1, 0}, {2, 0}},
          "mask resets origin, retains carrier and clips logical tail bits without losing valid block presence");
    data = retas::make_document(768, 1);
    raw(*data.active_plane()->raster, 525, 0, 0xff000000);
    imported = retas::prepare_plain_paste(target(768, 1), exported(data), true, carrier);
    check(!imported.floating && !imported.selection.active() && !imported.selection.mask &&
              imported.selection.carrier_size == carrier.carrier_size,
          "content wholly outside retained carrier clears newly allocated zero blocks and suppresses continuation");
    data = retas::make_document(8, 2);
    data.layers[0].common.x = 2;
    data.active_plane()->common.resolution = 288;
    data.active_plane()->raster->resolution = 288;
    raw(*data.active_plane()->raster, 3, 0, 0xff000000);
    auto payload = exported(data, true);
    imported = retas::prepare_plain_paste(target(8, 2, true), payload, true);
    check(imported.selection.bounds == retas::Rect{5, 0, 1, 1} && imported.selection.mask->test(5, 0),
          "PaintMono raw copy ignores child DPI and retains owner offset");
    data.layers[0].common.flags[1] = 0;
    data.active_plane()->common.flags[1] = 0;
    data.layers[0].common.opacity = 0;
    imported = retas::prepare_plain_paste(target(8, 2, true), exported(data, true), true);
    check(imported.selection.bounds == retas::Rect{5, 0, 1, 1},
          "PaintMono copy bypasses source visibility and density");
    auto vector = retas::decode_cel(retas_test::vector_line_fixture());
    const auto wire = retas::encode_cel(vector);
    imported = retas::prepare_plain_paste(target(32, 24), exported(vector), true);
    check(imported.floating && imported.selection.mask && imported.selection.mask->test(16, 8) &&
              !imported.selection.mask->test(0, 0) && retas::encode_cel(vector) == wire,
          "content selection consumes the existing certified vector helper without changing its archived pools");
}
void document_history() {
    auto pixels = retas::make_document(4, 2);
    raw(*pixels.active_plane()->raster, 1, 0, 0xff000000);
    const auto nonempty = exported(pixels), empty = exported(retas::make_document(4, 2));
    for (int depth : {32, 64}) {
        retas::Document document(retas::make_document(8, 6, depth));
        const auto wire = retas::encode_cel(document.data);
        auto previous = retas::rectangle_selection({2, 2, 2, 1}, {7, -3}, {520, 260});
        previous.vector_flags = 0xABC;
        document.set_region_selection(previous);
        int previews{};
        const bool accepted = document.paste_foreign_floating(
            nonempty, "content", retas::PasteSelection::Content, [&](const auto& data, auto floating) {
                ++previews;
                check(bool(floating), "nonempty validator receives live floating content");
                retas::prepare_floating_preview(data, *floating);
            });
        check(accepted, "content paste admits a valid source");
        check(document.has_floating_selection(), "content paste publishes live floating content");
        check(document.modified(),
              "pending floating content participates in Document modified state before settlement");
        check(retas::encode_cel(document.data) == wire, "content paste preserves exact CEL before settlement");
        check(previews == 1 && document.region_selection.origin == std::array<int, 2>{} &&
                  document.region_selection.carrier_size == previous.carrier_size &&
                  document.region_selection.bounds == retas::Rect{1, 0, 1, 1},
              "Document preserves the existing carrier and validates the prepared continuation once");
        const auto selected = document.region_selection;
        document.undo();
        check(!document.has_floating_selection() && document.region_selection == previous && document.can_redo() &&
                  !document.can_undo() && !document.modified(),
              "one Undo reverses content creation and selection history without leaving ordinary content dirty");
        document.redo();
        check(document.has_floating_selection() && document.region_selection == selected,
              "one Redo recreates content and its exact immutable mask");
        document.undo();
        previews = 0;
        check(document.paste_foreign_floating(empty, "empty", retas::PasteSelection::Content,
                                              [&](const auto&, auto) { ++previews; }) &&
                  !document.has_floating_selection() && !document.region_selection.active() &&
                  !document.region_selection.mask && previews == 0 && document.can_undo() && !document.can_redo() &&
                  !document.modified() && retas::encode_cel(document.data) == wire,
              "empty content still publishes a selection edit, clears Redo and omits new-floating validation");
        document.undo();
        check(document.region_selection == previous && !document.can_undo(),
              "empty content selection is independently undoable");
        document.redo();
        check(!document.region_selection.active() && !document.has_floating_selection(),
              "empty content Redo has no floating item");
    }
    retas::Document fresh(retas::make_document(4, 2));
    check(fresh.paste_foreign_floating(empty, "empty", retas::PasteSelection::Content) && fresh.can_undo() &&
              !fresh.modified(),
          "even cleared-to-cleared empty paste records an admitted selection history item");
    for (bool local : {false, true}) {
        auto data = retas::make_document(8, 6);
        data.layers[0].common.flags[2] = 1;
        data.active_plane()->common.flags[2] = 1;
        raw(*data.active_plane()->raster, 2, 2, 0xff000000);
        retas::Document document(data);
        if (local) {
            document.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}));
            document.begin_floating_selection_move("capture");
            document.move_floating_selection(1, 0);
        } else
            document.paste_foreign_floating(nonempty, "prior");
        const auto pending = document.floating_selection();
        const auto before = retas::encode_cel(document.data);
        const auto selected = document.region_selection;
        document.paste_foreign_floating(empty, "empty", retas::PasteSelection::Content);
        check(!document.has_floating_selection() && !document.region_selection.active(),
              "empty paste settles prior local or foreign floating content");
        const auto settled = retas::encode_cel(document.data);
        document.undo();
        check(document.has_floating_selection() && same_payload(*document.floating_selection(), *pending) &&
                  document.region_selection == selected && retas::encode_cel(document.data) == before,
              "one Undo restores prior floating payload and selection plus exact pre-settlement CEL");
        document.redo();
        check(!document.has_floating_selection() && !document.region_selection.active() &&
                  retas::encode_cel(document.data) == settled,
              "one Redo repeats prior settlement and empty selection together");
    }
    retas::Document bound(target(4, 2, true));
    check(bound.paste_targeted_floating(nonempty, {0, 0}, "targeted", retas::PasteSelection::Content) &&
              bound.floating_selection()->kind == retas::FloatingKind::TargetedPaintMono,
          "Document targeted API routes through kind3 content-mask admission");
}
void failure_atomicity() {
    auto data = retas::make_document(4, 2);
    raw(*data.active_plane()->raster, 1, 0, 0xff000000);
    const auto payload = exported(data);
    retas::Document document(retas::make_document(8, 6));
    document.select_region(retas::rectangle_selection({1, 1, 2, 2}, {}, {8, 6}), "selection");
    document.undo();
    const auto wire = retas::encode_cel(document.data), source = retas::encode_cel(data);
    const auto selected = document.region_selection;
    const auto generation = document.state_generation(), selection_generation = document.region_selection_generation();
    bool rejected{};
    try {
        document.paste_foreign_floating(payload, "fail", retas::PasteSelection::Content,
                                        [](const auto&, auto) { throw std::runtime_error("validator failure"); });
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected && document.region_selection == selected && !document.has_floating_selection() &&
              document.can_redo() && !document.can_undo() && document.state_generation() == generation &&
              document.region_selection_generation() == selection_generation &&
              retas::encode_cel(document.data) == wire,
          "failed content validator preserves original selection, CEL, history and generations");
    bool success{};
    int failures{};
    for (long allocation = 0; allocation < 256 && !success; ++allocation) {
        try {
            fail_after = allocation;
            document.paste_foreign_floating(payload, "alloc", retas::PasteSelection::Content);
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        if (!success)
            check(document.region_selection == selected && !document.has_floating_selection() && document.can_redo() &&
                      !document.can_undo() && document.state_generation() == generation &&
                      retas::encode_cel(document.data) == wire && retas::encode_cel(data) == source,
                  "allocation failure leaves source, content, selection and existing Redo untouched");
    }
    check(success && failures > 0, "allocation-failure sweep reaches a complete successful content paste");
    document.undo();
    const auto late = retas::rectangle_selection({3, 2, 1, 1}, {}, {8, 6});
    rejected = false;
    try {
        document.paste_foreign_floating(payload, "stale", retas::PasteSelection::Content,
                                        [&](const auto&, auto) { document.set_region_selection(late); });
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && document.region_selection == late && !document.has_floating_selection() && document.can_redo() &&
              retas::encode_cel(document.data) == wire,
          "reentrant selection update survives rejection of the older paste candidate");
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        byte_oracles();
        helper_backing();
        geometry_and_raw_copy();
        document_history();
        failure_atomicity();
        std::cout << checks << " paste content checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
