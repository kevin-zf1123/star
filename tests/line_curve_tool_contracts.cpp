#include "retas/line_curve_tool.hpp"
#include "retas/fill.hpp"
#include "retas/layer_plane.hpp"
#include "retas/stylos_vector_layer.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
using namespace retas;
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
DocumentData fixture(int depth = 32, int width = 32, int height = 24) {
    auto data = make_document(width, height, depth);
    data.layers[0].common.flags[2] = data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
Bytes state(const DocumentData& data) {
    Writer writer;
    writer.section(encode_cel(data));
    for (const auto& [point, tile] : data.active_plane()->raster->tiles) {
        writer.i32(point.x);
        writer.i32(point.y);
        writer.section(*tile);
    }
    return std::move(writer.data);
}
constexpr std::uint64_t color = 0x7807560534031201ull;
Pixel pigment(int depth) {
    return depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56, 0x78) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
}
struct Row {
    int y, left, right;
};
void literal(const Raster& raster, std::span<const Row> rows, std::size_t expected, Pixel ink) {
    std::size_t hits{};
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x) {
            bool hit{};
            for (auto row : rows)
                hit |= y == row.y && x >= row.left && x <= row.right;
            hits += hit;
            check(raster.pixel(x, y) == (hit ? ink : Pixel{}),
                  "actual LINE/CURV integer-mask output matches independent source-only whole rows");
        }
    check(hits == expected, "independent complete-mask literal count");
}
LineCurveToolResult draw(LineCurveToolSession& session, LineCurveRawDraft draft) {
    check(session.begin_raw(draft.start).accepted, "raw start begins transient session");
    const auto released = session.release_endpoint_raw(draft.end);
    if (draft.kind == VectorLineCurveKind::Line)
        return released;
    check(released.accepted && !released.performed && session.stage() == LineCurveToolStage::Control,
          "raw Quadratic endpoint release arms direct-control stage");
    return session.commit_control_raw(draft.control);
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}
int main() {
    using namespace retas;
    try {
        {
            auto drawing = make_document(48, 48, 32, 144);
            drawing.dga = true;
            drawing.layers = {make_stylos_vector_drawing_layer(drawing.base, default_application_preferences())};
            Document doc(std::move(drawing));
            LineToolSettings options;
            options.pattern_rect = 1;
            options.in_on = 1;
            options.in_length_px = 4;
            LineCurveToolSession line(doc, VectorLineCurveKind::Line, options, 0xffff000000000000ull, false);
            check(!line.material().pattern_rect, "a Stylos drawing ignores the PaintMan-only PatternRect preference");
            check(line.begin_raw({64, 64}).accepted && line.release_endpoint_raw({320, 64}).performed,
                  "the round line from a shared preference can be saved and undone");
            const auto edited = encode_cel(doc.data);
            doc.undo();
            doc.redo();
            check(encode_cel(doc.data) == edited, "replaying the drawing preserves the original tapered geometry");
        }
        {
            auto data = fixture(32);
            auto& layer = data.layers[0];
            layer.family = 0x12000200;
            layer.planes = {make_plane(layer, 0x11210001, ascii("Trace"))};
            layer.current_plane = 0;
            Document document(data);
            document.set_region_selection(rectangle_selection({4, 4, 4, 4}));
            LineToolSettings settings;
            settings.pen_width_px = 2;
            LineCurveToolSession pen(document, VectorLineCurveKind::Line, settings, 0xffff000000000000ull, false);
            check(pen.begin_raw({64, 96}).accepted && pen.update_endpoint_raw({256, 96}).accepted,
                  "detail line gesture admitted");
            auto smooth = pen.temporary_raster(true, false), plain = pen.temporary_raster(false, false);
            check(smooth.width == 256 && plain.width == 32 && smooth.pixel(12 * 8, 6 * 8).a && plain.pixel(12, 6).a,
                  "AA selects 8x live mask and preview extends outside selection");
            check(!document.can_undo() && document.data.active_plane()->raster->tiles.empty(),
                  "temporary mask does not alter target backing");
            const auto result = pen.release_endpoint_raw({256, 96});
            check(result.performed && document.data.active_plane()->raster->pixel(6 * 8, 6 * 8).a &&
                      !document.data.active_plane()->raster->pixel(12 * 8, 6 * 8).a,
                  "8x final writes follow document-scale selection");
            document.undo();
            check(document.data.active_plane()->raster->tiles.empty(), "one undo restores original detail plane");
        }
        {
            LineToolSettings settings;
            const auto material = line_curve_material(settings, color, 144, false);
            check(material.raw_half_width == 40 && material.raw_inlet_length == 0 && material.raw_outlet_length == 0 &&
                      material.runtime_color == color,
                  "native shared provider material defaults5px and currentColor snapshot");
            settings.pen_width_mm = std::numeric_limits<double>::quiet_NaN();
            settings.in_length_mm = settings.out_length_mm = settings.pen_width_mm;
            settings.in_length_px = settings.out_length_px = -99;
            check(line_curve_material(settings, color, 144, false).raw_half_width == 40,
                  "pixel active-unit material skips inactive mm and disabled invalid taper lengths");
            settings.pen_width_mm = 25.4 * 5 / 144;
            settings.pen_width_px = -99;
            check(line_curve_material(settings, color, 144, true).raw_half_width == 40,
                  "mm material follows native source conversion and F32 store");
            settings.in_on = -7;
            settings.out_on = 2;
            settings.in_length_mm = 25.4 * 4 / 144;
            settings.out_length_mm = 25.4 * 2 / 144;
            const auto tapered = line_curve_material(settings, color, 144, true);
            check(tapered.raw_inlet_length == 64 && tapered.raw_outlet_length == 32,
                  "native nonzero InOn/OutOn enables active mm lengths without boolean normalization");
            settings.in_on = settings.out_on = 0;
            settings.pen_width_mm = 0;
            check(line_curve_material(settings, color, 144, true).raw_half_width == 0,
                  "nonnegative material domain includes H0");
            for (int invalid = 0; invalid < 8; ++invalid) {
                auto bad = LineToolSettings{};
                bool metric{};
                switch (invalid) {
                case 0:
                    bad.pen_width_px = -1;
                    break;
                case 1:
                    bad.pen_width_mm = std::numeric_limits<double>::infinity();
                    metric = true;
                    break;
                case 2:
                    bad.in_on = 1;
                    bad.in_length_px = -1;
                    break;
                case 3:
                    bad.out_on = 1;
                    bad.out_length_mm = std::numeric_limits<double>::quiet_NaN();
                    metric = true;
                    break;
                case 4:
                    bad.pen_width_px = -1;
                    bad.pen_width_mm = -1;
                    break;
                case 5:
                    bad.magnet_on = 1;
                    break;
                case 6:
                    bad.angle_lock = 1;
                    break;
                case 7:
                    bad.pen_width_px = 8193;
                    break;
                }
                bool rejected{};
                try {
                    line_curve_material(bad, color, 144, metric);
                } catch (const std::invalid_argument&) {
                    rejected = true;
                }
                check(rejected, "invalid active material and unsupported adapters reject before capture");
            }
        }
        const LineCurveRawDraft straight{VectorLineCurveKind::Line, {128, 128}, {}, {160, 128}};
        const LineCurveRawDraft curved{VectorLineCurveKind::Quadratic, {128, 128}, {128, 192}, {192, 192}};
        const std::array<Row, 5> collapsed_rows{{{6, 7, 9}, {7, 6, 10}, {8, 6, 10}, {9, 6, 10}, {10, 7, 9}}};
        const std::array<Row, 5> straight_rows{{{6, 7, 11}, {7, 6, 12}, {8, 6, 12}, {9, 6, 12}, {10, 7, 11}}};
        {
            const auto material = line_curve_material({}, color, 144, false);
            auto draft = straight;
            draft.start = {128.25, 128.75};
            draft.end = draft.start;
            draft.control = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
            const auto g = line_curve_contour(draft, material);
            const auto& span = g.geometry.strokes[0].spans[0];
            check(span.start == VectorPoint{128, 128} && span.end == VectorPoint{129, 128} &&
                      span.control == VectorPoint{128, 128} && g.geometry.archive.models[0].value.flags == 3 &&
                      g.geometry.archive.vertices.size() == 2 &&
                      g.geometry.archive.vertices[0].index != g.geometry.archive.vertices[1].index,
                  "LINE native double coincidence nudge precedes truncation and preserves distinct endpoint identity");
            draft.start = {1, 128};
            draft.end = {1.0 + 1e-8, 128};
            const auto boundary = line_curve_contour(draft, material);
            check(boundary.geometry.strokes[0].spans[0].start == VectorPoint{1, 128} &&
                      boundary.geometry.strokes[0].spans[0].end == VectorPoint{1, 128} &&
                      boundary.geometry.archive.vertices.size() == 2,
                  "strict absolute epsilon upper boundary does not nudge despite rounded delta being smaller than1e-8");
            draft.start = {-.5, 128};
            draft.end = draft.start;
            const auto zero = line_curve_contour(draft, material);
            check(zero.geometry.strokes[0].spans[0].start == VectorPoint{0, 128} &&
                      zero.geometry.strokes[0].spans[0].end == VectorPoint{0, 128} &&
                      zero.geometry.archive.vertices.size() == 2,
                  "native negative fractional nudge can still integerize to a collapsed distinct-identity LINE seed");
            draft.start = {-17.9, -9.9};
            draft.end = {32.4, 10.4};
            const auto signed_seed = line_curve_contour(draft, material).geometry.strokes[0].spans[0];
            check(signed_seed.start == VectorPoint{-17, -9} && signed_seed.end == VectorPoint{32, 10} &&
                      signed_seed.control == VectorPoint{7, 0},
                  "final doubles truncate toward zero before signed-SAR midpoint generation");
        }
        for (int depth : {32, 64})
            for (bool collapsed : {false, true}) {
                Document doc(fixture(depth));
                const auto source = *doc.data.active_plane()->raster;
                auto settings = LineToolSettings{};
                std::uint64_t current = color;
                LineCurveToolSession session(doc, VectorLineCurveKind::Line, settings, current, false);
                auto draft = straight;
                if (collapsed)
                    draft.end = draft.start;
                check(session.begin_raw(draft.start).accepted && session.update_endpoint_raw({144.8, 128.2}).accepted &&
                          !doc.modified() && !doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                      "LINE endpoint updates remain transient without raster/history writes");
                current = 0;
                settings.pen_width_px = 1;
                const auto result = session.release_endpoint_raw(draft.end);
                const auto raster = *doc.data.active_plane()->raster;
                check(result.performed && result.changed_pixels == (collapsed ? 21u : 31u) && session.finished() &&
                          session.material().runtime_color == color && session.settings().pen_width_px == 5,
                      "LINE first release commits frozen color/width through wide integer mask at all depths");
                literal(raster, collapsed ? std::span<const Row>(collapsed_rows) : std::span<const Row>(straight_rows),
                        collapsed ? 21 : 31, pigment(depth));
                check(result.document_damage == result.dirty && doc.can_undo() && doc.modified() &&
                          source.tiles.empty(),
                      "real LINE publication records exact final diff and damage once");
                doc.undo();
                check(!doc.can_undo() && doc.can_redo() && doc.data.active_plane()->raster->tiles == source.tiles,
                      "one LINE Undo restores original COW storage");
                doc.redo();
                check(!doc.can_redo() && doc.data.active_plane()->raster->same_pixels(raster),
                      "one LINE Redo restores entire integer circle output");
                const auto file =
                    std::filesystem::temp_directory_path() /
                    ("paintman-line-curve-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
                doc.save(file);
                const auto reopened = decode_cel(read_file(file));
                std::filesystem::remove(file);
                check(reopened.active_plane()->raster->same_pixels(raster),
                      "LINE CEL save/reopen persists actual direct color words without transient geometry/session");
                const auto saved_generation = doc.state_generation();
                const auto saved_tiles = doc.data.active_plane()->raster->tiles;
                LineCurveToolSession again(doc, VectorLineCurveKind::Line, session.settings(), color, false);
                const auto noop = draw(again, draft);
                check(noop.handled && !noop.performed && !noop.changed_pixels &&
                          doc.state_generation() == saved_generation && !doc.modified() &&
                          doc.data.active_plane()->raster->tiles == saved_tiles,
                      "equal material integer redraw ignores COW pointer-only changes and preserves saved ledger");
                auto data = fixture(depth);
                data.active_plane()->raster->set_pixel(8, 8, Pixel::rgba8(0, 0, 255));
                const auto previous = data.active_plane()->raster->tiles;
                const auto applied = apply_line_curve(data, draft, session.material());
                check(
                    applied.performed && data.active_plane()->raster->pixel(8, 8) == pigment(depth) &&
                        previous.begin()->second != data.active_plane()->raster->tiles.begin()->second,
                    "integer LINE overwrites painted blue directly rather than alpha blending and clones shared source backing");
            }
        for (int depth : {32, 64}) {
            Document doc(fixture(depth));
            LineCurveToolSession session(doc, VectorLineCurveKind::Quadratic, {}, color, false);
            const auto before = state(doc.data);
            check(session.begin_raw(curved.start).accepted && session.release_endpoint_raw(curved.end).accepted &&
                      session.stage() == LineCurveToolStage::Control && !doc.can_undo() && !doc.modified() &&
                      state(doc.data) == before,
                  "CURV endpoint release only arms second stage and retains immutable target");
            check(session.update_control_raw({160, 224}).accepted &&
                      session.draft().control == LineCurveRawPoint{160, 224} && state(doc.data) == before,
                  "CURV direct control hover remains typed transient input");
            const auto result = session.commit_control_raw(curved.control);
            const auto raster = *doc.data.active_plane()->raster;
            check(result.performed && session.finished() && doc.can_undo() && raster.pixel(8, 8) == pigment(depth) &&
                      raster.pixel(12, 12) == pigment(depth) && raster.pixel(6, 10) == pigment(depth) &&
                      raster.pixel(11, 6) == Pixel{},
                  "CURV final control click produces actual curved integer-mask output rather than endpoint chord");
            std::size_t diff{};
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    diff += raster.pixel(x, y) != Pixel{};
            check(result.changed_pixels == diff, "CURV changed count is final destination diff");
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "CURV endpoint and control stages share one final history item");
            doc.redo();
            check(doc.data.active_plane()->raster->same_pixels(raster),
                  "CURV Redo restores native normalized geometry output");
            auto pixels = LineToolSettings{}, mm = pixels;
            mm.pen_width_mm = 25.4 * 5 / 144;
            auto a = fixture(depth), b = fixture(depth);
            check(apply_line_curve(a, curved, line_curve_material(pixels, color, 144, false)).performed &&
                      apply_line_curve(b, curved, line_curve_material(mm, color, 144, true)).performed &&
                      a.active_plane()->raster->same_pixels(*b.active_plane()->raster),
                  "CURV active mm/px material parity reaches the same integer producer/kernel");
            Document armed(fixture(depth));
            LineCurveToolSession coincident(armed, VectorLineCurveKind::Quadratic, {}, color, false);
            check(
                coincident.begin_raw({128, 128}).accepted && coincident.release_endpoint_raw({128, 128}).accepted &&
                    coincident.stage() == LineCurveToolStage::Control && !armed.can_undo(),
                "raw CURV always arms Control; native display-epsilon immediate-LINE branch is not guessed from raw units");
            coincident.cancel();
            check(coincident.finished() && !armed.modified() && !armed.can_undo(),
                  "explicit modern cancel releases incomplete CURV without claiming native deactivation cleanup");
        }
        for (int depth : {32, 64})
            for (auto kind : {VectorLineCurveKind::Line, VectorLineCurveKind::Quadratic}) {
                const auto draft = kind == VectorLineCurveKind::Line ? straight : curved;
                Document doc(fixture(depth));
                doc.data.layers[0].common.x = 30;
                doc.data.layers[0].common.y = -7;
                doc.data.active_plane()->common.x = 999;
                auto mask = std::make_shared<BinaryMask>(34, 26);
                for (int y = 1; y < 25; ++y)
                    for (int x = 1; x < 33; ++x)
                        mask->set(x, y);
                mask->set(9, 9, false);
                doc.set_region_selection({SelectionLayerState::Mask, {1, 1, 32, 24}, {29, -8}, mask, {34, 26}});
                LineCurveToolSession session(doc, kind, {}, color, false);
                const auto result = draw(session, draft);
                check(
                    result.performed && doc.data.active_plane()->raster->pixel(8, 8) == Pixel{} &&
                        result.document_damage.x == result.dirty.x + 30 &&
                        result.document_damage.y == result.dirty.y - 7,
                    "LINE/CURV integer final mask honors translated selection holes and owner damage, not plane metadata position");
                doc.undo();
                check(!doc.can_undo() && doc.region_selection.mask == mask,
                      "LINE/CURV content Undo preserves captured selection carrier");
                for (unsigned alpha : {1u, 255u, 256u}) {
                    auto data = fixture(depth);
                    const auto material =
                        line_curve_material({}, (std::uint64_t(alpha) << 48) | 0x560534031201ull, 144, false);
                    const auto output = apply_line_curve(data, straight, material);
                    check(output.handled && output.error.empty() && output.performed == !(depth == 32 && alpha < 256) &&
                              data.active_plane()->raster->tiles.empty() == (depth == 32 && alpha < 256),
                          "native packed32 high-byte alpha versus exact64 word controls absent-block allocation");
                }
                auto zero_width = LineToolSettings{};
                zero_width.pen_width_px = 0;
                auto data = fixture(depth);
                const LineCurveRawDraft center{VectorLineCurveKind::Line, {128, 128}, {}, {128, 128}};
                const auto tiny = apply_line_curve(data, center, line_curve_material(zero_width, color, 144, false));
                check(tiny.performed && tiny.changed_pixels == 1 &&
                          data.active_plane()->raster->pixel(8, 8) == pigment(depth),
                      "H0 LINE still uses native D1 integer circle and coincidence lowering");
            }
        for (int depth : {32, 64})
            for (bool selected : {false, true}) {
                Document doc(fixture(depth));
                doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
                const auto tiles = doc.data.active_plane()->raster->tiles;
                std::shared_ptr<BinaryMask> mask;
                if (selected) {
                    mask = std::make_shared<BinaryMask>(32, 24);
                    doc.set_region_selection({SelectionLayerState::Mask, {6, 6, 7, 5}, {}, mask, {32, 24}});
                }
                LineCurveToolSession session(doc, VectorLineCurveKind::Line, {}, 0, false);
                const auto result = draw(session, straight);
                check(
                    result.performed && result.changed_pixels == 0 && result.dirty == Rect{0, 0, 32, 24} &&
                        doc.data.active_plane()->raster->tiles.empty() && doc.can_undo(),
                    "integer alpha-only Optimize publishes canonical empty physical tile deletion even when all mask bits arezero");
                doc.undo();
                check(!doc.can_undo() && doc.data.active_plane()->raster->tiles == tiles,
                      "storage-only integer deletion owns exact tile-presence Undo");
                doc.redo();
                check(doc.data.active_plane()->raster->tiles.empty() &&
                          (!selected || doc.region_selection.mask == mask),
                      "storage-only integer deletion Redo preserves selection");
            }
        for (auto kind : {VectorLineCurveKind::Line, VectorLineCurveKind::Quadratic}) {
            for (int mutation = 0; mutation < 5; ++mutation) {
                Document doc(fixture());
                LineCurveToolSession session(doc, kind, {}, color, false);
                check(session.begin_raw({128, 128}).accepted, "stale test captures source before mutation");
                if (kind == VectorLineCurveKind::Quadratic)
                    check(session.release_endpoint_raw({192, 192}).accepted, "stale Curve control stage captured");
                switch (mutation) {
                case 0:
                    doc.transact("other",
                                 [](auto& d) { d.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0)); });
                    break;
                case 1:
                    doc.data.layers[0].common.x = 1;
                    break;
                case 2:
                    doc.data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
                    break;
                case 3:
                    doc.set_region_selection(rectangle_selection({1, 1, 3, 3}));
                    break;
                case 4:
                    doc.data.active_plane()->common.opacity_mode = 5;
                    break;
                }
                const auto before = state(doc.data);
                const auto generation = doc.state_generation();
                const bool undo = doc.can_undo();
                const auto stale = kind == VectorLineCurveKind::Line ? session.release_endpoint_raw({160, 128})
                                                                     : session.commit_control_raw({128, 192});
                check(stale.stale && !stale.performed && session.finished() && state(doc.data) == before &&
                          doc.state_generation() == generation && doc.can_undo() == undo,
                      "stale LINE/CURV release refuses changed source/mask/target and preserves newer content ledger");
            }
            for (bool cancellation : {false, true}) {
                bool success{};
                int interrupted{};
                for (long n = 0; n < 2400 && !success; ++n) {
                    Document doc(fixture());
                    LineCurveToolSession session(doc, kind, {}, color, false);
                    check(session.begin_raw({128, 128}).accepted, "failure sweep begins source capture");
                    if (kind == VectorLineCurveKind::Quadratic)
                        check(session.release_endpoint_raw({192, 192}).accepted, "failure sweep arms control capture");
                    const auto before = state(doc.data);
                    const auto tiles = doc.data.active_plane()->raster->tiles;
                    const auto generation = doc.state_generation();
                    LineCurveToolResult result;
                    std::stop_source stop;
                    if (cancellation) {
                        allocation_stop = &stop;
                        stop_after = n;
                    } else
                        fail_after = n;
                    try {
                        result = kind == VectorLineCurveKind::Line
                                     ? session.release_endpoint_raw({160, 128}, stop.get_token())
                                     : session.commit_control_raw({128, 192}, stop.get_token());
                    } catch (const std::bad_alloc&) {
                    }
                    fail_after = stop_after = -1;
                    allocation_stop = nullptr;
                    success = result.performed;
                    if (!success) {
                        ++interrupted;
                        check(
                            state(doc.data) == before && doc.data.active_plane()->raster->tiles == tiles &&
                                doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                            "LINE/CURV geometry/mask/transfer/history allocation and cancellation failures retain source atomically");
                    }
                    if (stop.stop_requested())
                        check(result.cancelled && !result.performed && result.error.empty(),
                              "LINE/CURV stop classification survives producer/kernel/publication boundaries");
                    check(session.finished(), "terminal release always cleans LINE/CURV capture");
                }
                check(success && interrupted > 20,
                      "allocation/cancellation sweeps reach actual production commit after covering transient stages");
            }
        }
        {
            auto data = fixture();
            const auto before = state(data);
            const auto material = line_curve_material({}, color, 144, false);
            for (int invalid = 0; invalid < 4; ++invalid) {
                auto bad = straight;
                switch (invalid) {
                case 0:
                    bad.start.x = std::numeric_limits<double>::quiet_NaN();
                    break;
                case 1:
                    bad.end.y = std::numeric_limits<double>::infinity();
                    break;
                case 2:
                    bad.end.x = 1073741825.0;
                    break;
                case 3:
                    bad.kind = static_cast<VectorLineCurveKind>(99);
                    break;
                }
                const auto output = apply_line_curve(data, bad, material);
                check(!output.performed && !output.error.empty() && state(data) == before &&
                          !data.active_plane()->pixels_changed,
                      "invalid raw input/kind refuses partial integer geometry output");
            }
            auto broad = material;
            broad.raw_half_width = 65536;
            auto long_line = straight;
            long_line.end.x = 16000;
            const auto wide = apply_line_curve(data, long_line, broad);
            check(wide.performed && wide.error.empty() && wide.changed_pixels == 32u * 24 &&
                      wide.dirty == Rect{0, 0, 32, 24} && data.active_plane()->pixels_changed,
                  "wide circle is clipped to the page");
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    check(data.active_plane()->raster->pixel(x, y) == pigment(32), "wide line covers each page pixel");
            Document doc(fixture());
            LineCurveToolSession session(doc, VectorLineCurveKind::Line, {}, color, false);
            std::stop_source stop;
            stop.request_stop();
            check(session.begin_raw({128, 128}, stop.get_token()).cancelled && session.finished() && !doc.modified() &&
                      !doc.can_undo(),
                  "pre-cancelled raw begin preserves original document");
            LineCurveToolSession wrong(doc, VectorLineCurveKind::Quadratic, {}, color, false);
            check(!wrong.commit_control_raw({128, 192}).error.empty() && wrong.finished() && !doc.can_undo(),
                  "out-of-order control commit explicitly terminates without geometry or history");
        }

        for (int depth : {32, 64}) {
            auto initial = fixture(depth);
            initial.layers.push_back(initial.layers[0]);
            initial.layers[1].planes[0].pixels_changed = true;
            initial.layers[1].planes[0].raster->set_pixel(0, 0, pigment(depth));
            const auto sibling = *initial.layers[1].planes[0].raster;
            Document doc(initial);
            LineCurveToolSession session(doc, VectorLineCurveKind::Quadratic, {}, color, false);
            const auto result = draw(session, curved);
            const auto painted = *doc.data.active_plane()->raster;
            check(
                result.performed && doc.data.layers[1].planes[0].raster->tiles == sibling.tiles &&
                    initial.active_plane()->raster->tiles.empty(),
                "CURV publication preserves sibling/source ownership without serializing transient graph into those planes");
            const auto file = std::filesystem::temp_directory_path() /
                              ("paintman-curve-core-" +
                               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            doc.save(file);
            const auto reopened = decode_cel(read_file(file));
            std::filesystem::remove(file);
            check(reopened.active_plane()->raster->same_pixels(painted) &&
                      reopened.layers[1].planes[0].raster->same_pixels(sibling),
                  "CURV saved CEL persists only native integer raster output and untouched sibling");
            auto data = fixture(depth);
            std::shared_ptr<Bytes> tile;
            // Use Raster's canonical initializer for logical bytes, then retain
            // nondefault alpha exclusively in padding outside this32x24 raster.
            data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            tile = std::make_shared<Bytes>(*data.active_plane()->raster->tiles.at({0, 0}));
            (*tile)[(std::size_t(255) * 256 + 255) * std::size_t(depth / 8) + std::size_t(depth / 8 - 1)] = 1;
            data.active_plane()->raster->tiles[{0, 0}] = tile;
            Document padded(data);
            const auto original = padded.data.active_plane()->raster->tiles;
            LineCurveToolSession zero(padded, VectorLineCurveKind::Line, {}, 0, false);
            const auto optimized = draw(zero, straight);
            check(
                optimized.performed && !optimized.changed_pixels && padded.data.active_plane()->raster->tiles.empty(),
                "native whole physical alpha Optimize ignores edge-padding alpha but publishes exact storage-only deletion");
            padded.undo();
            check(!padded.can_undo() && padded.data.active_plane()->raster->tiles == original,
                  "storage-only Undo restores complete padding bytes and presence");
            padded.redo();
            const auto padded_file =
                std::filesystem::temp_directory_path() /
                ("paintman-line-padding-" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
            padded.save(padded_file);
            const auto empty = decode_cel(read_file(padded_file));
            std::filesystem::remove(padded_file);
            check(empty.active_plane()->raster->tiles.empty(),
                  "integer physical tile deletion persists through CEL despite unchanged logical default pixels");
        }
        for (int target = 0; target < 7; ++target) {
            auto data = fixture();
            switch (target) {
            case 0:
                data.layers[0].common.flags[2] = 0;
                break;
            case 1:
                data.active_plane()->common.flags[1] = 0;
                break;
            case 2:
                data.active_plane()->family = 0x21110001;
                break;
            case 3:
                data.layers[0].family = 0x22100000;
                break;
            case 4:
                data.active_plane()->common.opacity_mode = 4;
                break;
            case 5:
                data.active_plane()->common.resolution = 72;
                break;
            case 6:
                data = fixture(8);
                break;
            }
            const auto tiles = data.active_plane()->raster->tiles;
            const auto output = apply_line_curve(data, straight, line_curve_material({}, color, 144, false));
            check(!output.performed && !output.error.empty() && data.active_plane()->raster->tiles == tiles &&
                      !data.active_plane()->pixels_changed,
                  "unsupported target/mode/DPI/depth gates reject raw LINE before output allocation");
            Document doc(data);
            bool rejected{};
            try {
                LineCurveToolSession session(doc, VectorLineCurveKind::Line, {}, color, false);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && !doc.can_undo() && !doc.modified(),
                  "Session capture enforces same marked visible normal target gate");
        }
        {
            auto source = fixture(64, 16000, 16000);
            source.active_plane()->raster->set_pixel(256, 0, Pixel::rgba8(255, 0, 0));
            const auto backing = source.active_plane()->raster->tiles.begin()->second;
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x)
                    if (x || y)
                        source.active_plane()->raster->tiles[{x, y}] = backing;
            source.active_plane()->raster->tiles[{32, 0}] = backing;
            source.active_plane()->pixels_changed = false;
            Document doc(std::move(source));
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            LineCurveToolSession session(doc, VectorLineCurveKind::Line, {}, color, false);
            const auto output = draw(session, straight);
            check(output.performed && output.error.empty() && doc.data.active_plane()->pixels_changed &&
                      doc.state_generation() > generation && doc.can_undo() && doc.modified() &&
                      doc.data.active_plane()->raster->pixel(8, 8) == pigment(64),
                  "sparse 64-bit canvas accepts an additional tile");
            doc.undo();
            check(doc.data.active_plane()->raster->tiles == tiles, "large drawing Undo restores original shared tiles");
        }

        for (int depth : {32, 64}) {
            Document doc(fixture(depth));
            doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto tiles = doc.data.active_plane()->raster->tiles;
            const auto generation = doc.state_generation();
            LineCurveToolSession session(doc, VectorLineCurveKind::Quadratic, {}, 0, false);
            const LineCurveRawDraft tiny{VectorLineCurveKind::Quadratic, {128, 128}, {129, 128}, {130, 128}};
            const auto result = draw(session, tiny);
            check(result.handled && !result.performed && result.error.empty() && session.finished() &&
                      doc.data.active_plane()->raster->tiles == tiles && doc.state_generation() == generation &&
                      !doc.can_undo() && !doc.modified(),
                  "fully-pruned direct CURV seed skips integer Optimize and preserves physical storage/history");
        }
        {
            auto data = fixture();
            const auto tiles = data.active_plane()->raster->tiles;
            const LineCurveRawDraft edge{VectorLineCurveKind::Line, {1073741824.0, 0}, {}, {1073741824.0, 0}};
            const auto rejected = apply_line_curve(data, edge, line_curve_material({}, color, 144, false));
            check(
                !rejected.performed && !rejected.error.empty() && data.active_plane()->raster->tiles == tiles &&
                    !data.active_plane()->pixels_changed,
                "coincident raw-domain upper edge rejects bounded midpoint/bounds overflow atomically instead of accepting an unsafe endpoint");
        }

        // Independent5B92F0/5A5D30/5379A0/CircleFill rows. The high-turn
        // direct CURV normalizes to4SCs before sampling (55, not single-seed54).
        const std::array<Row, 9> normalized_rows{{{6, 7, 9},
                                                  {7, 6, 10},
                                                  {8, 6, 10},
                                                  {9, 6, 12},
                                                  {10, 6, 13},
                                                  {11, 6, 14},
                                                  {12, 7, 14},
                                                  {13, 8, 14},
                                                  {14, 11, 13}}};
        const std::array<Row, 6> low_rows{{{6, 7, 11}, {7, 6, 13}, {8, 6, 14}, {9, 6, 14}, {10, 7, 14}, {11, 10, 13}}};
        const std::array<Row, 5> taper_rows{{{6, 9, 13}, {7, 8, 14}, {8, 8, 16}, {9, 9, 14}, {10, 11, 13}}};
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 7> knot_bits{{{0, 0},
                                                                                {0x3e2aaaab, 0x3f000000},
                                                                                {0x3eaaaaab, 0x3f5db3d8},
                                                                                {0x3f000000, 0x3f800000},
                                                                                {0x3f2aaaab, 0x3f5db3d8},
                                                                                {0x3f555556, 0x3f000000},
                                                                                {0x3f800000, 0}}};
        for (int depth : {32, 64}) {
            const LineCurveRawDraft low{VectorLineCurveKind::Quadratic, {128, 128}, {160, 128}, {192, 144}};
            Document direct(fixture(depth));
            LineCurveToolSession low_session(direct, VectorLineCurveKind::Quadratic, {}, color, false);
            const auto low_result = draw(low_session, low);
            check(low_result.performed && low_result.changed_pixels == 43,
                  "direct low-turn CURV preserves source n2 original curve sampling");
            literal(*direct.data.active_plane()->raster, low_rows, 43, pigment(depth));
            const auto high_graph = line_curve_contour(curved, line_curve_material({}, color, 144, false));
            const std::array<std::array<VectorPoint, 3>, 4> triples{{{{{128, 128}, {128, 144}, {132, 156}}},
                                                                     {{{132, 156}, {136, 168}, {144, 176}}},
                                                                     {{{144, 176}, {152, 184}, {164, 188}}},
                                                                     {{{164, 188}, {176, 192}, {192, 192}}}}};
            check(high_graph.geometry.strokes[0].spans.size() == 4 && high_graph.geometry.archive.models.size() == 1 &&
                      high_graph.geometry.archive.models[0].value.flags == 2,
                  "direct CURV seed uses one Model2 with native4 half-split spans, not PLLN midpoint seed or Model15");
            for (std::size_t i = 0; i < triples.size(); ++i) {
                const auto& span = high_graph.geometry.strokes[0].spans[i];
                check(
                    span.start == triples[i][0] && span.control == triples[i][1] && span.end == triples[i][2],
                    "every original normalized direct-control triple matches independent deCasteljau source literals");
            }
            Document normal(fixture(depth));
            LineCurveToolSession high_session(normal, VectorLineCurveKind::Quadratic, {}, color, false);
            const auto high_result = draw(high_session, curved);
            check(high_result.performed && high_result.changed_pixels == 55,
                  "native high-turn CURV normalization changes single-quadratic synthetic54 to actual55");
            literal(*normal.data.active_plane()->raster, normalized_rows, 55, pigment(depth));
            auto tapered = LineToolSettings{};
            tapered.in_on = -1;
            tapered.out_on = 2;
            tapered.in_length_px = tapered.out_length_px = 4;
            const LineCurveRawDraft seed{VectorLineCurveKind::Line, {128, 128}, {}, {256, 128}};
            const auto material = line_curve_material(tapered, color, 144, false);
            const auto graph = line_curve_contour(seed, material);
            const auto& span = graph.geometry.strokes[0].spans[0];
            check(
                graph.geometry.archive.models[0].value.flags == 1 && span.width_nodes.size() == 7 &&
                    !span.fixed_width && span.half_width == 40,
                "native LINE taper material produces Model1 and all7 quarter-sine F32 knots before integer rendering");
            for (std::size_t i = 0; i < knot_bits.size(); ++i)
                check(std::bit_cast<std::uint32_t>(float(span.width_nodes[i].parameter)) == knot_bits[i].first &&
                          std::bit_cast<std::uint32_t>(float(span.width_nodes[i].scale)) == knot_bits[i].second,
                      "native G128/LiLo64 taper knots match independent F32 bit literals");
            Document doc(fixture(depth));
            LineCurveToolSession session(doc, VectorLineCurveKind::Line, tapered, color, false);
            const auto result = draw(session, seed);
            check(result.performed && result.changed_pixels == 30,
                  "native sine-taper production emits30 pixels rather than synthetic triangular-knot26");
            literal(*doc.data.active_plane()->raster, taper_rows, 30, pigment(depth));
            doc.undo();
            check(!doc.can_undo() && doc.data.active_plane()->raster->tiles.empty(),
                  "full taper material and all varying circles share one raster history item");
            doc.redo();
            check(doc.data.active_plane()->raster->pixel(16, 8) == pigment(depth),
                  "zero-radius taper endpoint still emits native D1");
            // Low-turn quadratic remains one original SC. Li=Lo64 makes the
            // native meeting parameter exactly.5; n2 samples therefore have
            // scales0,1,0 at devices(8,8),(10,8),(12,9). Its D1/D2 endpoints
            // lie inside the central D5, giving this independently derived21mask.
            const std::array<Row, 5> variable_rows{{{6, 9, 11}, {7, 8, 12}, {8, 8, 12}, {9, 8, 12}, {10, 9, 11}}};
            Document variable(fixture(depth));
            LineCurveToolSession variable_session(variable, VectorLineCurveKind::Quadratic, tapered, color, false);
            const auto variable_result = draw(variable_session, low);
            check(
                variable_result.performed && variable_result.changed_pixels == 21,
                "variable original Quadratic taper samples its native meeting scale at n2 rather than linear point chords");
            literal(*variable.data.active_plane()->raster, variable_rows, 21, pigment(depth));
            const auto variable_graph = line_curve_contour(low, line_curve_material(tapered, color, 144, false));
            check(variable_graph.geometry.archive.models[0].value.flags == 0 &&
                      !variable_graph.geometry.strokes[0].spans[0].fixed_width &&
                      variable_graph.geometry.strokes[0].spans[0].width_nodes.size() >= 3,
                  "CURV taper retains original Model0 and native scale pool for integer consumer");
        }

        for (int depth : {32, 64})
            for (bool owner : {false, true}) {
                auto data = fixture(depth);
                if (owner)
                    data.layers[0].common.flags[0] = 1;
                else
                    data.active_plane()->common.flags[0] = 1;
                const auto tiles = data.active_plane()->raster->tiles;
                const auto output = apply_line_curve(data, straight, line_curve_material({}, color, 144, false));
                check(!output.performed && !output.handled && !output.error.empty() &&
                          data.active_plane()->raster->tiles == tiles && !data.active_plane()->pixels_changed,
                      "native552640 busy owner/target rejects direct LINE before geometry/mask output at32/64");
                Document doc(data);
                const auto generation = doc.state_generation();
                bool rejected{};
                try {
                    LineCurveToolSession session(doc, VectorLineCurveKind::Line, {}, color, false);
                } catch (const std::invalid_argument&) {
                    rejected = true;
                }
                check(rejected && doc.data.active_plane()->raster->tiles == tiles &&
                          doc.state_generation() == generation && !doc.can_undo() && !doc.modified(),
                      "busy metadata rejects session capture without publishing raster/history or changing busy state");
                Document stale(fixture(depth));
                LineCurveToolSession session(stale, VectorLineCurveKind::Quadratic, {}, color, false);
                check(session.begin_raw(curved.start).accepted && session.release_endpoint_raw(curved.end).accepted,
                      "busy-stale test arms genuine CURV second stage");
                if (owner)
                    stale.data.layers[0].common.flags[0] = 1;
                else
                    stale.data.active_plane()->common.flags[0] = 1;
                const auto previous = stale.data.active_plane()->raster->tiles;
                const auto result = session.commit_control_raw(curved.control);
                check(
                    result.stale && !result.performed && session.finished() &&
                        stale.data.active_plane()->raster->tiles == previous && !stale.can_undo() && !stale.modified(),
                    "busy owner/target transition during CURV capture invalidates publication consistently with initial native gate");
            }
        for (int depth : {32, 64}) {
            LineToolSettings settings;
            settings.pattern_rect = 1;
            settings.pen_width_px = 4;
            settings.in_on = settings.out_on = 1;
            settings.in_length_px = settings.out_length_px = 100;
            Document doc(fixture(depth));
            const auto before = state(doc.data);
            LineCurveToolSession session(doc, VectorLineCurveKind::Line, settings, color, false);
            const auto result = draw(session, {VectorLineCurveKind::Line, {48, 64}, {}, {144, 64}});
            check(result.performed && doc.can_undo(), "rectangular pattern commits real raster and history");
            const Row rows[]{{4, 3, 12}, {5, 3, 12}, {6, 3, 12}, {7, 3, 12}};
            literal(*doc.data.active_plane()->raster, rows, 40, pigment(depth));
            doc.undo();
            check(state(doc.data) == before, "square line undo restores complete raster storage");
            doc.redo();
            literal(*doc.data.active_plane()->raster, rows, 40, pigment(depth));
            settings.pen_width_px = 0;
            Document point(fixture(depth));
            LineCurveToolSession single(point, VectorLineCurveKind::Line, settings, color, false);
            check(draw(single, {VectorLineCurveKind::Line, {48, 64}, {}, {48, 64}}).performed,
                  "zero-width square line uses one pixel without coincidence nudge");
            const Row one[]{{4, 3, 3}};
            literal(*point.data.active_plane()->raster, one, 1, pigment(depth));
            settings.pen_width_px = 4;
            Document curve(fixture(depth));
            LineCurveToolSession curved_square(curve, VectorLineCurveKind::Quadratic, settings, color, false);
            check(draw(curved_square, {VectorLineCurveKind::Quadratic, {48, 64}, {96, 64}, {144, 64}}).performed,
                  "quadratic square branch samples actual mask");
            literal(*curve.data.active_plane()->raster, rows, 40, pigment(depth));
            Document selected(fixture(depth));
            selected.set_region_selection(rectangle_selection({5, 5, 3, 2}, {}, {32, 24}));
            LineCurveToolSession clipped(selected, VectorLineCurveKind::Line, settings, color, false);
            check(draw(clipped, {VectorLineCurveKind::Line, {48, 64}, {}, {144, 64}}).performed,
                  "square line consumes selection before direct color write");
            const Row limited[]{{5, 5, 7}, {6, 5, 7}};
            literal(*selected.data.active_plane()->raster, limited, 6, pigment(depth));
        }
        for (int depth : {32, 64}) {
            LineToolSettings square;
            square.pattern_rect = 1;
            square.pen_width_px = 4;
            auto data = fixture(depth);
            auto carrier = std::make_shared<BinaryMask>(4, 5);
            RegionSelection region{SelectionLayerState::Mask, {0, 0, 32, 24}, {}, carrier, {32, 24}};
            const auto projected = project_selection(region, {}, 32, 24);
            const auto result = apply_line_curve(data, {VectorLineCurveKind::Line, {48, 64}, {}, {144, 64}},
                                                 line_curve_material(square, color, 144, false), projected);
            check(result.performed && data.active_plane()->raster->pixel(3, 4) == Pixel{} &&
                      data.active_plane()->raster->pixel(4, 4) == pigment(depth),
                  "square mask visits only the physical selection carrier and leaves out-of-carrier mask intact");
            Document doc(fixture(depth));
            doc.data.active_plane()->raster->set_pixel(0, 0, Pixel{});
            const auto before = doc.data.active_plane()->raster->tiles;
            auto blank = std::make_shared<BinaryMask>(32, 24);
            doc.set_region_selection({SelectionLayerState::Mask, {3, 4, 10, 4}, {}, blank, {32, 24}});
            LineCurveToolSession zero(doc, VectorLineCurveKind::Line, square, 0, false);
            const auto erased = draw(zero, {VectorLineCurveKind::Line, {48, 64}, {}, {144, 64}});
            check(erased.performed && erased.changed_pixels == 0 && doc.data.active_plane()->raster->tiles.empty(),
                  "square alpha-zero transfer optimizes physical tiles even when selection removes every bit");
            doc.undo();
            check(doc.data.active_plane()->raster->tiles == before,
                  "square storage-only publication owns tile-presence undo");
        }
        std::cout << checks << " LINE/CURV contracts passed\n";
    } catch (const std::exception& error) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << "LINE/CURV check " << checks << ": " << error.what() << '\n';
        return 1;
    }
}
