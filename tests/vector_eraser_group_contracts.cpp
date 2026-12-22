#include "vector_native_history_fields.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/tools/vector/vector_eraser_group.hpp"
#include "../src/tools/vector/vector_eraser_tool.hpp"
#include "../src/vector/render/vector_square_mask_render.hpp"
#include "../src/vector/vector_paint_graph_input.hpp"
#include <iostream>
#include <cstdlib>
#include <new>
namespace allocation_watch {
bool enabled{};
std::size_t large{}, at{}, total{}, largest{};
std::stop_source* stop{};
bool fail{};
retas::Document* stale{};
retas::Document* early{};
bool early_selection{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    if (allocation_watch::enabled && allocation_watch::early) {
        auto* d = allocation_watch::early;
        allocation_watch::early = nullptr;
        if (allocation_watch::early_selection)
            d->set_region_selection(retas::rectangle_selection({12, 12, 2, 2}));
        else
            d->data.current_layer = 1;
    }
    if (allocation_watch::enabled) {
        ++allocation_watch::total;
        allocation_watch::largest = std::max(allocation_watch::largest, n);
    }
    if (allocation_watch::enabled && n >= 1024 * 1024) {
        ++allocation_watch::large;
        if (allocation_watch::large == allocation_watch::at) {
            if (allocation_watch::stop)
                allocation_watch::stop->request_stop();
            if (allocation_watch::stale)
                allocation_watch::stale->data.current_layer = 1;
            if (allocation_watch::fail)
                throw std::bad_alloc();
        }
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
namespace {
using namespace retas;
unsigned owner_family = 0x21200000;
int mask_scale() {
    return owner_family == 0x21200000 ? 4 : 1;
}
int checks{};
void check(bool ok, const char* msg) {
    ++checks;
    if (!ok)
        throw std::runtime_error(msg);
}
void refs(Writer& w, std::initializer_list<int> ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
DocumentData fixture(int depth = 32, unsigned alias = 0x22100001) {
    auto d = make_document(16, 16, depth, 144);
    auto& o = d.layers[0];
    o.family = owner_family;
    o.suffix = {0xa1};
    o.plane_suffix = {0xa2};
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = o.common;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    a.border.common.resolution *= 16;
    a.border.common.suffix = {0xb1};
    a.border.record_suffix = {0xb2};
    a.border.topology_suffix = {0xb3};
    a.border.specific_suffix = {0xb4};
    const std::array<VectorFaceVertex, 4> points{{{32, 32}, {96, 32}, {96, 96}, {32, 96}}};
    for (int i = 0; i < 4; ++i) {
        const int z = (i + 1) % 4;
        a.base.vertices.push_back({i, {points[i].x, points[i].y, {i, (i + 3) % 4}}, {0xc1}});
        a.base.subcurves.push_back(
            {i, {i, z, (points[i].x + points[z].x) / 2, (points[i].y + points[z].y) / 2, 0, {}}, {0xc2}});
    }
    VectorModelCurve m;
    m.flags = 0x43;
    m.line = -1;
    m.subcurves = {0, 1, 2, 3};
    m.target_kinds = {0, 1};
    m.targets = {0, 0};
    m.crosspoints = {-1, -1};
    m.scalars = {32, 32, 97, 97, 0, 0, 0, 0};
    a.base.models = {{0, m, {0xc3}}};
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    a.loops = {{0, {{{0, 0}}, 1, {32, 32, 97, 97}, {0xd1}}, {0xd2}}};
    a.regions = {{0, {{{{0, 1}}, 0, {32, 32, 97, 97}, {0xd3}}, {}, {0}}, {0xd4}},
                 {1, {{{}, 1, {}, {0xd5}}, {0}, {}}, {0xd6}}};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {0xd7}}};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 1};
    o.specific = encode_vector_paint_archive(a);
    Plane p;
    p.family = alias;
    p.common = a.border.common;
    Writer w;
    refs(w, {0});
    refs(w, {});
    refs(w, {});
    w.u8(0xe1);
    p.specific = w.data;
    p.suffix = {0xe2};
    o.planes = {p};
    o.current_plane = 0;
    return d;
}
DocumentData expected(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces.clear();
    a.regions[0].value.faces.clear();
    a.face_high_water[2] = -1;
    d.layers[0].runtime_vector_high_water[8] = -1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer w;
    refs(w, {});
    refs(w, {});
    refs(w, {});
    w.u8(0xe1);
    d.layers[0].planes[0].specific = w.data;
    return d;
}
EraserSettings release(int mode, int pattern = 0) {
    EraserSettings s;
    s.vector_eraser_type = mode;
    s.pattern_raw = pattern;
    s.width_px = 1;
    return s;
}
template <class F> bool bits(const BinaryMask& m, F f) {
    for (int y = 0; y < m.height(); ++y)
        for (int x = 0; x < m.width(); ++x)
            if (m.test(x, y) != f(x, y))
                return false;
    return true;
}
void mixed_dpi_release() {
    auto data = fixture();
    auto& owner = data.layers[0];
    owner.common.resolution = 72;
    owner.planes[0].common.resolution = 1152;
    auto a = decode_vector_paint_archive(owner);
    a.border.common.resolution = 1152;
    owner.specific = encode_vector_paint_archive(a);
    BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
    for (int y = 0; y < mask.height(); ++y)
        for (int x = 0; x < mask.width(); ++x)
            mask.set(x, y);
    Document document(data);
    const double bitmap_dpi = owner_family == 0x21200000 ? 288 : 144;
    const auto result = execute_vector_eraser(document, release(1), {{0, 0, 16, 16}, &mask, mask_scale(), bitmap_dpi});
    check(result.handled && result.performed && result.erased_faces == 1 && result.history_recorded &&
              decode_vector_paint_archive(document.data.layers[0]).faces.empty(),
          "public grouped Eraser uses actual mask DPI independently of document bbox and owner topology DPI");
    document.undo();
    check(retas_test::native_history_equal(document.data, data),
          "mixed-DPI grouped Eraser Undo restores typed original Face and geometry");
}
void numeric() {
    using namespace vector_render_detail;
    VectorLineSpan span;
    span.start = {32, 32};
    span.control = {64, 32};
    span.end = {96, 32};
    span.linear = true;
    span.fixed_width = true;
    span.round_start = span.round_end = true;
    span.half_width = 2;
    span.model_index = 0;
    StoredLinePlane source;
    source.lines.strokes = {{0, 0xffff000000000000ull, {span}}};
    source.line_bounds = {{0, 0, 128, 64}};
    source.model_bounds = {{0, source.line_bounds[0]}};
    VectorRenderContext c{64, 64, 1, 576, 4, {}, VectorBounds{0, 0, 64, 64}, 1};
    const auto square = render_stored_line_square_eraser_mask_4x(source, c);
    check(bits(square.mask, [](int x, int y) { return x >= 6 && x < 26 && y >= 6 && y < 10; }),
          "raw32..96 H2 Square actual4x scalar2 complete independent mask");
    check(square.draw_clip == square.trace_clip, "Square4x has no Circle inflation");
    const auto forced = render_stored_line_circle_eraser_mask_4x(source, c);
    check(bits(forced.mask,
               [](int x, int y) {
                   return y == 5             ? (x >= 7 && x <= 24)
                          : y >= 6 && y <= 9 ? (x >= 5 && x <= 26)
                                             : y == 10 && (x >= 8 && x <= 24);
               }),
          "forced rawF32(9.6) Circle cap floor24.8 scanline full123-bit independent literal");
    span.start = {320, 320};
    span.control = {322, 320};
    span.end = {324, 320};
    span.half_width = 1;
    span.fixed_width = false;
    span.width_nodes = {{0, .5}, {1, .5}};
    source.lines.strokes[0].spans = {span};
    source.line_bounds[0] = source.model_bounds[0] = {300, 300, 350, 350};
    c = {128, 128, 1, 576, 4, {}, VectorBounds{0, 0, 128, 128}, 1};
    const auto pressured = render_stored_line_square_eraser_mask_4x(source, c);
    check(bits(pressured.mask, [](int x, int y) { return x >= 78 && x < 83 && y >= 78 && y < 82; }),
          "mask-half-radius2 applies after pressure, spacing keeps original raw radius");
    c.clip = VectorBounds{500, 500, 501, 501};
    const auto circle = render_stored_line_circle_eraser_mask_4x(source, c);
    check(bits(circle.mask, [](int, int) { return false; }) && !circle.mask.block_present(0, 0),
          "forced Circle4x respects failed SDK intersection exit");
    const auto fallback = render_stored_line_square_eraser_mask_4x(source, c);
    check(bits(fallback.mask, [](int x, int y) { return x >= 78 && x < 83 && y >= 78 && y < 82; }),
          "Square4x preserves ignored SDK failure physical fallback");
}
void stencil() {
    auto d = fixture();
    const auto a = decode_vector_paint_archive(d.layers[0]);
    std::uint64_t work{}, storage{};
    vector_probe_detail::PaintGraph graph(a, {work, {}});
    BinaryMask selection(64, 64);
    selection.set(8, 8);
    auto scope = vector_probe_detail::Scope::masked(selection, 4, {0, 0}, std::nullopt, {work, {}});
    const auto r = graph.stencil(a.regions[0].value, scope, a.border.common.resolution, storage, {work, {}});
    check(bits(r, [](int x, int y) { return x >= 8 && x < 24 && y >= 8 && y < 24; }),
          "Region4x original raw square produces full exclusive stencil, no geometry enlargement");
    check(graph.matches(a.regions[0].value, scope, false, a.border.common.resolution, storage, {work, {}}),
          "ANY stencil consumes real4x pixel");
    selection = BinaryMask(64, 64);
    selection.set(24, 24);
    scope = vector_probe_detail::Scope::masked(selection, 4, {0, 0}, std::nullopt, {work, {}});
    check(!graph.matches(a.regions[0].value, scope, false, a.border.common.resolution, storage, {work, {}}),
          "saved bbox overlap cannot replace actual4x region pixel coverage");
}
void selection() {
    CommonElement owner;
    owner.x = 5;
    owner.y = -3;
    RegionSelection s;
    s.state = SelectionLayerState::Mask;
    s.origin = {2, -1};
    s.bounds = {0, 0, 1, 1};
    auto selection_mask = std::make_shared<BinaryMask>(10, 8);
    selection_mask->set(3, 2);
    selection_mask->set(7, 5);
    s.mask = selection_mask;
    BinaryMask m(32, 24);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 32; ++x)
            m.set(x, y);
    std::uint64_t w{};
    vector_eraser_detail::cleanup_region_selection_4x(m, s, {10, 8}, owner, {0, 4, 5, 4}, {w, {}});
    check(bits(m, [](int x, int y) { return !(x < 20 && y >= 16) || (x < 4 && y < 20); }),
          "actual carrier zero cleanup offset4, out-of-working remains, saved logical bounds ignored");
    owner.x = owner.y = 0;
    s.origin = {1, 1};
    s.mask = std::make_shared<BinaryMask>(4, 4);
    m = BinaryMask(16, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            m.set(x, y);
    vector_eraser_detail::cleanup_region_selection_4x(m, s, {4, 4}, owner, {0, 0, 4, 4}, {w, {}});
    check(bits(m, [](int x, int y) { return x < 4 || y < 4; }),
          "outside real1x backing is unvisited rather than falsely cleared");
    owner.x = -5;
    owner.y = 3;
    s.origin = {-10, -4};
    auto negative = std::make_shared<BinaryMask>(10, 12);
    negative->set(5, 7);
    negative->set(8, 10);
    s.mask = negative;
    m = BinaryMask(16, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            m.set(x, y);
    vector_eraser_detail::cleanup_region_selection_4x(m, s, {10, 12}, owner, {0, 0, 4, 4}, {w, {}});
    check(bits(m, [](int x, int y) { return (x < 4 && y < 4) || (x >= 12 && y >= 12); }),
          "negative source/owner delta maps actualstraybit tiles to complete32-bit native literal");
    owner.x = owner.y = 0;
    s.mask = std::make_shared<BinaryMask>(4, 4);
    s.origin = {0, 0};
    m = BinaryMask(16, 16);
    m.set(5, 5);
    vector_eraser_detail::cleanup_region_selection_4x(m, s, {4, 4}, owner, {0, 0, 4, 4}, {w, {}});
    check(!m.block_present(0, 0) && bits(m, [](int, int) { return false; }),
          "post-cleanup OptimizeBlock releases present-zero native handle");
    s.origin = {300, 0};
    s.mask = std::make_shared<BinaryMask>(1, 1);
    m = BinaryMask(512, 256);
    m.materialize_block(0, 0);
    vector_eraser_detail::cleanup_region_selection_4x(m, s, {1, 1}, owner, {0, 0, 128, 64}, {w, {}});
    check(
        !m.block_present(0, 0),
        "native optimization still releases present-zero target block when mapped working rect visits no actual source backing");
}
void public_release(int mode) {
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u}) {
            const auto source = fixture(depth, alias), wanted = expected(source);
            const auto before = encode_cel(source);
            BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
            mask.set(2 * mask_scale(), 2 * mask_scale());
            Document doc(source);
            const auto r = execute_vector_eraser(doc, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
            check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.erased_faces == 1 &&
                      r.erased_lines == 0 && r.mode_bits == std::uint32_t(mode == 1 ? 0x222 : 0x212),
                  "public grouped Whole0x222/Trim0x212 deletes Face, not LC and records native context item");
            check(encode_cel(doc.data) == encode_cel(wanted) && encode_cel(source) == before,
                  "complete literal topology/owners/suffix/H equals Face-only release and immutable source");
            check(r.immediate_dirty == VectorBounds{32, 32, 97, 97} && r.context_dirty == r.immediate_dirty,
                  "native immediate saved outer box and converter context remain separate");
            const auto reopened = decode_cel(encode_cel(doc.data));
            check(encode_cel(reopened) == encode_cel(wanted), "real erased CEL reopens byte-exact");
            const auto image = reopened.composite(depth);
            bool transparent = true;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    transparent &= image.pixel(x, y).a == 0;
            check(transparent, "full actual RGBA becomes transparent with protected outlined topology retained");
            doc.undo();
            check(retas_test::typed_equal(doc.data, source) && !doc.can_undo(), "single Undo restores complete graph");
            doc.redo();
            check(retas_test::typed_equal(doc.data, wanted), "single Redo restores release");
            auto data = source;
            const auto applied = apply_vector_eraser(data, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
            check(applied.performed && !applied.history_recorded && encode_cel(data) == encode_cel(wanted),
                  "public data apply shares real group kernel without history");
            Document missed(source);
            missed.transact("existing", [](DocumentData& d) { d.layers[0].common.name = {0x61}; });
            missed.undo();
            BinaryMask empty(16 * mask_scale(), 16 * mask_scale());
            const auto miss = execute_vector_eraser(missed, release(mode), {{1, 1, 6, 6}, &empty, mask_scale()});
            check(miss.handled && !miss.performed && !miss.storage_changed && !miss.history_recorded &&
                      missed.can_redo() && encode_cel(missed.data) == before,
                  "actual empty mask miss preserves old Redo and creates no transaction");
        }
}
void producer(int mode) {
    const std::array<VectorEraserStrokeSample, 5> input{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int depth : {32, 64})
        for (int pattern : {0, 1})
            for (bool pressure : {false, true}) {
                auto source = fixture(depth);
                auto settings = release(mode, pattern);
                settings.pressure_on = pressure;
                const auto frozen = prepare_vector_eraser_stroke(source, settings, input);
                check(frozen.mask_scale == mask_scale() && frozen.mask.width() == 16 * mask_scale() &&
                          frozen.mask.height() == 16 * mask_scale() && frozen.radius16 == 8,
                      "public real raw16 TempPen builds owner-specific actual mask density before Region release");
                auto d = source;
                const auto r = apply_vector_eraser_stroke(d, settings, input);
                check(r.handled && r.performed && r.erased_faces == 1 && encode_cel(d) == encode_cel(expected(source)),
                      "actual prepared Square/Circle fixed/pressure mask drives full public group deletion");
                Document doc(source);
                const auto x = execute_vector_eraser_stroke(doc, settings, input);
                check(x.handled && x.mode_bits == std::uint32_t(mode == 1 ? 0x222 : 0x212) && x.history_recorded &&
                          encode_cel(doc.data) == encode_cel(expected(source)),
                      "real gesture prepare-execute uses one native context history entry");
                doc.undo();
                check(retas_test::typed_equal(doc.data, source), "real gesture Undo restores all geometry");
                doc.redo();
                check(retas_test::typed_equal(doc.data, expected(source)),
                      "real gesture Redo restores exact group result");
            }
}
void hidden_and_unrelated(int mode) {
    for (int depth : {32, 64}) {
        auto source = fixture(depth);
        auto a = decode_vector_paint_archive(source.layers[0]);
        a.faces.push_back({1, {0, 1, 0xffff00000000ffffull, -1}, {0xf1}});
        a.regions[0].value.faces = {0, 1};
        a.face_high_water[2] = 1;
        source.layers[0].specific = encode_vector_paint_archive(a);
        Plane hidden = source.layers[0].planes[0];
        hidden.common.flags[1] = 0;
        Writer p;
        refs(p, {1});
        refs(p, {});
        refs(p, {});
        p.u8(0xf2);
        hidden.specific = p.data;
        source.layers[0].planes.push_back(hidden);
        // Unrelated real Raster owner and its complete metadata are not inputs.
        auto raster = make_document(16, 16, depth, 144).layers[0];
        raster.common.name = {0x71};
        raster.suffix = {0x72};
        source.layers.push_back(raster);
        auto wanted = source;
        auto expected_archive = a;
        expected_archive.faces.erase(expected_archive.faces.begin());
        expected_archive.regions[0].value.faces = {1};
        expected_archive.face_high_water[2] = 1;
        wanted.layers[0].runtime_vector_high_water[8] = 1;
        wanted.layers[0].specific = encode_vector_paint_archive(expected_archive);
        Writer empty;
        refs(empty, {});
        refs(empty, {});
        refs(empty, {});
        empty.u8(0xe1);
        wanted.layers[0].planes[0].specific = empty.data;
        Document d(source);
        BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
        mask.set(2 * mask_scale(), 2 * mask_scale());
        const auto r = execute_vector_eraser(d, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
        check(r.handled && r.erased_faces == 1 && r.history_recorded,
              "current selected Paint child deletes only own Face, allSelected counts hidden sibling");
        check(encode_cel(d.data) == encode_cel(wanted),
              "hidden Face sibling and unrelated Raster metadata stay complete CEL exact");
        check(d.data.composite(depth).pixel(3, 3).a == 0,
              "hidden remaining Face is not made visible by delete-all shortcut");
        d.undo();
        check(retas_test::typed_equal(d.data, source), "multi-layer Undo restores selected and hidden ownership");
    }
}
void selection_public(int mode) {
    const std::array<VectorEraserStrokeSample, 5> local{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int depth : {32, 64})
        for (int pattern : {0, 1})
            for (int state : {0, 1, 2, 3, 4}) {
                auto source = fixture(depth);
                source.layers[0].common.x = 5;
                source.layers[0].common.y = -3;
                auto samples = local;
                for (auto& v : samples) {
                    v.client.x += 5;
                    v.client.y -= 3;
                }
                Document d(source);
                RegionSelection selected;
                selected.state = SelectionLayerState(state);
                selected.bounds = {14, 14, 1, 1};
                selected.origin = {3, -2};
                selected.mask = std::make_shared<BinaryMask>(16, 16);
                d.set_region_selection(selected);
                const auto saved = d.region_selection;
                const auto before = encode_cel(d.data);
                const auto r = execute_vector_eraser_stroke(d, release(mode, pattern), samples);
                check(r.handled && r.performed == (state < 2) && r.history_recorded == (state < 2),
                      "grouped public states0/1 bypass, active2/3/4 actual zero backing clears working mask");
                check(d.region_selection == saved,
                      "gesture preserves actual selected origin/logical box/carrier identity");
                check(encode_cel(d.data) == (state < 2 ? encode_cel(expected(source)) : before),
                      "selection cleanup drives complete CEL rather than rectangle/bbox shortcut");
                if (state >= 2) {
                    auto stray = std::make_shared<BinaryMask>(16, 16);
                    stray->set(5, 1);
                    selected.mask = stray;
                    Document hit(source);
                    hit.set_region_selection(selected);
                    const auto x = execute_vector_eraser_stroke(hit, release(mode, pattern), samples);
                    check(
                        x.handled && x.performed && x.erased_faces == 1 &&
                            encode_cel(hit.data) == encode_cel(expected(source)),
                        "actual stray bit outside logical bounds with nonzero origin delta retains corresponding native-density hit tile");
                    check(hit.region_selection == selected,
                          "cleanup never changes held actual selection bits/presence");
                }
            }
    auto source = fixture();
    Document d(source);
    d.set_region_selection(rectangle_selection({12, 12, 2, 2}, {0, 0}, {16, 16}));
    const auto r = execute_vector_eraser_stroke(d, release(mode), local);
    check(r.handled && !r.performed && !r.history_recorded && encode_cel(d.data) == encode_cel(source),
          "Rectangle without bitmap is actually materialized within its physical carrier");
}
void admission_and_cancel(int mode) {
    const std::array<VectorEraserStrokeSample, 5> input{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int kind = 0; kind < 6; ++kind) {
        auto source = fixture();
        if (kind == 0)
            source.layers[0].common.width = capacity::extent + 1;
        if (kind == 1)
            source.layers[0].specific.resize(2);
        if (kind == 2)
            source.layers[0].current_plane = -1;
        if (kind == 3)
            source.layers[0].family = 0x22100000;
        if (kind == 4)
            source.layers[0].planes.push_back(make_document(16, 16, 32, 144).layers[0].planes[0]);
        auto settings = release(mode);
        if (kind == 5)
            settings.vector_eraser_type = 3;
        Document d(std::move(source));
        allocation_watch::enabled = true;
        allocation_watch::large = 0;
        const auto r = execute_vector_eraser_stroke(d, settings, input);
        allocation_watch::enabled = false;
        check(
            !r.handled && !r.error.empty() && !r.history_recorded && allocation_watch::large == 0,
            "invalid geometry, framing, plane selection, owner or mode rejects before large clone or bitmap allocation");
    }
    for (int at : {1, 2}) {
        auto source = fixture();
        Document d(source);
        d.transact("old redo", [](DocumentData& data) { data.layers[0].common.name = {0x61}; });
        d.undo();
        d.data.preview.resize(2 * 1024 * 1024, 0x7a);
        const auto before = encode_cel(d.data);
        const auto high = d.data.layers[0].runtime_vector_high_water;
        std::stop_source stop;
        allocation_watch::enabled = true;
        allocation_watch::large = 0;
        allocation_watch::at = at;
        allocation_watch::stop = &stop;
        const auto r = execute_vector_eraser_stroke(d, release(mode), input, {}, stop.get_token());
        allocation_watch::enabled = false;
        allocation_watch::stop = nullptr;
        check(stop.stop_requested() && r.cancelled && !r.performed && !r.storage_changed && !r.history_recorded,
              "actual candidate/rollback-copy delivered cancellation is atomic before publication");
        check(encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == high && d.can_redo() &&
                  !d.can_undo(),
              "cancelled group gesture preserves complete CEL/runtimeH/old Redo");
    }
}

void materializer_history(int mode) {
    for (bool remaining : {false, true})
        for (int depth : {32, 64}) {
            auto source = fixture(depth);
            auto& owner = source.layers[0];
            auto a = decode_vector_paint_archive(owner);
            a.base.models[0].value.flags = 3;
            a.faces.push_back({1, {1, 1, 0xffff00000000ffffull, -1}, {0xf1}});
            a.regions[1].value.faces = {1};
            a.face_high_water[2] = 1;
            if (remaining) {
                const std::array<VectorFaceVertex, 4> q{{{128, 32}, {192, 32}, {192, 96}, {128, 96}}};
                for (int i = 0; i < 4; ++i) {
                    const int z = (i + 1) % 4;
                    a.base.vertices.push_back({i + 4, {q[i].x, q[i].y, {i + 4, (i + 3) % 4 + 4}}, {0xf2}});
                    a.base.subcurves.push_back(
                        {i + 4, {i + 4, z + 4, (q[i].x + q[z].x) / 2, (q[i].y + q[z].y) / 2, 1, {}}, {0xf3}});
                }
                auto m = a.base.models[0].value;
                m.flags = 0x43;
                m.subcurves = {4, 5, 6, 7};
                m.targets = {1, 2};
                m.scalars = {128, 32, 193, 97, 0, 0, 0, 0};
                a.base.models.push_back({1, m, {0xf4}});
                a.loops.push_back({1, {{{1, 0}}, 1, {128, 32, 193, 97}, {0xf5}}, {0xf6}});
                a.regions.push_back({2, {{{{1, 1}}, 2, {128, 32, 193, 97}, {0xf7}}, {}, {2}}, {0xf8}});
                a.regions[1].value.holes = {0, 1};
                a.faces.push_back({2, {2, 1, 0xffff00000000ffffull, -1}, {0xf9}});
                a.base.high_water[0] = a.base.high_water[2] = 7;
                a.base.high_water[3] = 1;
                a.face_high_water[0] = 1;
                a.face_high_water[1] = a.face_high_water[2] = 2;
                a.border.vertices = {0, 1, 2, 3, 4, 5, 6, 7};
                a.border.models = {0, 1};
                a.border.regions = {0, 1, 2};
            }
            owner.specific = encode_vector_paint_archive(a);
            Writer empty;
            refs(empty, {});
            refs(empty, {});
            refs(empty, {});
            empty.u8(0xe1);
            owner.planes[0].specific = empty.data;
            Plane hidden = owner.planes[0];
            hidden.common.flags[1] = 0;
            Writer f;
            if (remaining)
                refs(f, {0, 1, 2});
            else
                refs(f, {0, 1});
            refs(f, {});
            refs(f, {});
            f.u8(0xfa);
            hidden.specific = f.data;
            owner.planes.push_back(hidden);
            auto wanted = source;
            auto literal = a;
            literal.base.vertices.erase(literal.base.vertices.begin(), literal.base.vertices.begin() + 4);
            literal.base.subcurves.erase(literal.base.subcurves.begin(), literal.base.subcurves.begin() + 4);
            literal.base.models.erase(literal.base.models.begin());
            literal.loops.erase(literal.loops.begin());
            literal.regions.erase(literal.regions.begin());
            literal.faces.erase(literal.faces.begin());
            literal.regions[0].value.holes = remaining ? std::vector<int>{1} : std::vector<int>{};
            literal.border.vertices = remaining ? std::vector<int>{4, 5, 6, 7} : std::vector<int>{};
            literal.border.models = remaining ? std::vector<int>{1} : std::vector<int>{};
            literal.border.regions = remaining ? std::vector<int>{1, 2} : std::vector<int>{1};
            literal.base.high_water[3] = remaining ? 1 : -1;
            literal.face_high_water[0] = remaining ? 1 : -1;
            auto& target = wanted.layers[0];
            target.specific = encode_vector_paint_archive(literal);
            target.runtime_vector_high_water[0] = remaining ? 7 : 3;
            target.runtime_vector_high_water[2] = remaining ? 7 : 3;
            target.runtime_vector_high_water[3] = remaining ? 1 : -1;
            target.runtime_vector_high_water[6] = remaining ? 1 : -1;
            target.runtime_vector_high_water[7] = remaining ? 2 : 1;
            target.runtime_vector_high_water[8] = remaining ? 2 : 1;
            Writer keep;
            if (remaining)
                refs(keep, {1, 2});
            else
                refs(keep, {1});
            refs(keep, {});
            refs(keep, {});
            keep.u8(0xfa);
            target.planes[1].specific = keep.data;
            Document d(source);
            d.transact("old redo", [](DocumentData& data) { data.layers[0].common.name = {0x61}; });
            d.undo();
            BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
            mask.set(2 * mask_scale(), 2 * mask_scale());
            const auto r = execute_vector_eraser(d, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
            check(r.handled && !r.performed && r.storage_changed && r.erased_faces == 0 &&
                      r.history_recorded == remaining,
                  "materializer publication/history are independent of Face-delete BOOL");
            check(
                r.immediate_dirty == VectorBounds{} &&
                    r.context_dirty == (remaining ? VectorBounds{128, 32, 193, 97} : VectorBounds{}),
                "converter context positivity selects native child history while initial Face-delete dirty stays empty");
            check(encode_cel(d.data) == encode_cel(wanted),
                  "hidden equal materials dissolve original Region boundary to complete independent sparse literal");
            check(d.can_redo() == !remaining && d.can_undo() == remaining,
                  "empty context publication preserves old Redo; positive context creates child item and clears Redo");
            if (remaining) {
                d.undo();
                check(retas_test::typed_equal(d.data, source),
                      "BOOLfalse native-context history Undo restores exact original graph");
                d.redo();
                check(retas_test::typed_equal(d.data, wanted),
                      "BOOLfalse context history Redo restores materialized graph");
            }
        }
}

void pressure_and_view(int mode) {
    const std::array<VectorEraserStrokeSample, 5> zero{
        {{{0, 2}, 0}, {{2, 2}, 0}, {{4, 2}, 0}, {{6, 2}, 0}, {{8, 2}, 0}}};
    for (int pattern : {0, 1})
        for (bool minimum : {false, true}) {
            auto source = fixture();
            auto s = release(mode, pattern);
            s.pressure_on = true;
            VectorEraserStrokeView view;
            view.minimum_width_on = minimum;
            const auto wire = encode_cel(source);
            const auto f = prepare_vector_eraser_stroke(source, s, zero, view);
            check(
                bits(f.mask,
                     [&](int x, int y) {
                         return pattern == 0       ? (x >= 10 && x <= 33 && y >= 6 && y <= 9)
                                : y == 5           ? (x >= 11 && x <= 32)
                                : y >= 6 && y <= 9 ? (x >= 9 && x <= 34)
                                                   : y == 10 && (x >= 12 && x <= 32);
                     }),
                "actual TempPen zero pressure Square scalar2/Circle forced9.6 full mask literal is independent of global preference");
            check(encode_cel(source) == wire && f.mask_scale == 4,
                  "forced pressure producer preserves full source and native4x density");
            auto d = source;
            const auto r = apply_vector_eraser_stroke(d, s, zero, view);
            check(r.performed && encode_cel(d) == encode_cel(expected(source)),
                  "zero pressure native minimum mask truly erases Region in public apply");
        }
    for (bool physical : {false, true})
        for (bool alt : {false, true}) {
            auto source = fixture(64);
            auto s = release(mode);
            s.sync_view_scale = true;
            s.width_mm = 25.4 / 144;
            VectorEraserStrokeView view;
            view.mapper.zoom_units = 8192;
            view.drawable_origin = {20, 30};
            view.physical_width = physical;
            view.alt = alt;
            auto samples = zero;
            for (auto& p : samples) {
                p.client.x = p.client.x * 2 + 20;
                p.client.y = p.client.y * 2 + 30;
                p.pressure = 1;
            }
            const auto f = prepare_vector_eraser_stroke(source, s, samples, view);
            check(f.radius16 == (alt ? 1.f : 4.f),
                  "raw16 physical/pixel width then view-sync then Alt preserves exact F32 producer order");
            Document d(source);
            const auto r = execute_vector_eraser_stroke(d, s, samples, view);
            check(r.performed && r.history_recorded && encode_cel(d.data) == encode_cel(expected(source)),
                  "actual continuous view/drawable/physical/Alt path drives real4x Region deletion");
        }
}
void selection_block_result() {
    {
        CommonElement owner;
        owner.resolution = 216;
        auto bits = std::make_shared<BinaryMask>(90, 8);
        bits->set(82, 1);
        RegionSelection s;
        s.state = SelectionLayerState::Mask;
        s.bounds = {82, 1, 1, 1};
        s.mask = bits;
        BinaryMask g(270, 16);
        g.set(255, 3);
        std::uint64_t work{};
        check(vector_eraser_detail::cleanup_region_selection(g, s, {90, 8}, owner, {80, 1, 176, 3}, 1, {work, {}}, 216,
                                                             72) &&
                  g.test(255, 3) && !g.block_present(1, 0),
              "3x selection cleanup truncates its pullback at a physical block boundary");
    }

    CommonElement owner;
    owner.resolution = 144;
    for (double dpi : {72., 144.})
        for (bool src : {false, true})
            for (bool dst : {false, true}) {
                auto source = std::make_shared<BinaryMask>(8, 8);
                if (src)
                    source->materialize_block(0, 0);
                RegionSelection s;
                s.state = SelectionLayerState::Mask;
                s.bounds = {0, 0, 8, 8};
                s.mask = source;
                BinaryMask gesture(16, 16);
                if (dst)
                    gesture.materialize_block(0, 0);
                std::uint64_t work{};
                const bool dispatch = vector_eraser_detail::cleanup_region_selection(
                    gesture, s, {8, 8}, owner, {0, 0, 8, 8}, 1, {work, {}}, 144, dpi);
                check(dispatch == (!src || dst),
                      "smooth dispatch uses actual block presence for all-zero source and destination");
            }
}
void select_cleanup() {
    CommonElement owner;
    RegionSelection s;
    s.state = SelectionLayerState::Mask;
    s.bounds = {7, 7, 1, 1};
    s.origin = {1, 1};
    s.mask = std::make_shared<BinaryMask>(4, 4);
    BinaryMask mask(8, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            mask.set(x, y);
    std::uint64_t work{};
    vector_eraser_detail::cleanup_region_selection(mask, s, {4, 4}, owner, {0, 0, 8, 8}, 1, {work, {}});
    check(bits(mask, [](int x, int y) { return x < 1 || x >= 5 || y < 1 || y >= 5; }),
          "Select1x same-DPI transfer visits actual source carrier only, preserving target hits outside it");
    mask = BinaryMask(8, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            mask.set(x, y);
    vector_eraser_detail::cleanup_region_selection(mask, s, {4, 4}, owner, {2, 2, 2, 2}, 1, {work, {}});
    check(bits(mask, [](int x, int y) { return x < 2 || x >= 4 || y < 2 || y >= 4; }),
          "Select1x cleanup keeps hits outside saved working rectangle even inside source carrier");
    s.origin = {-1, -1};
    auto stray = std::make_shared<BinaryMask>(4, 4);
    stray->set(2, 2);
    s.mask = stray;
    mask = BinaryMask(4, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            mask.set(x, y);
    vector_eraser_detail::cleanup_region_selection(mask, s, {4, 4}, owner, {0, 0, 4, 4}, 1, {work, {}});
    check(
        bits(mask, [](int x, int y) { return x == 3 || y == 3 || (x == 1 && y == 1); }),
        "Select1x negative origin uses actual straybit outside logical bounds without clearing source-carrier-exterior");
    s.origin = {0, 0};
    s.mask = std::make_shared<BinaryMask>(4, 4);
    mask = BinaryMask(16, 16);
    mask.set(2, 2);
    vector_eraser_detail::cleanup_region_selection(mask, s, {4, 4}, owner, {0, 0, 4, 4}, 1, {work, {}});
    check(!mask.block_present(0, 0), "Select1x mapped partial physical block is optimized after last set bit clears");
    s.origin = {300, 0};
    mask = BinaryMask(512, 256);
    mask.materialize_block(0, 0);
    vector_eraser_detail::cleanup_region_selection(mask, s, {4, 4}, owner, {0, 0, 128, 64}, 1, {work, {}});
    check(!mask.block_present(0, 0),
          "Select1x optimization visits mapped working block even when source carrier is not visited");
}
void preparation_currency(int mode) {
    const std::array<VectorEraserStrokeSample, 5> input{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (bool selected : {false, true}) {
        auto source = fixture();
        source.layers.push_back(make_document(16, 16, 32, 144).layers[0]);
        Document d(source);
        d.transact("old redo", [](DocumentData& v) { v.layers[0].common.name = {0x61}; });
        d.undo();
        const auto high = d.data.layers[0].runtime_vector_high_water;
        const auto generation = d.state_generation();
        auto wanted = source;
        if (!selected)
            wanted.current_layer = 1;
        allocation_watch::early = &d;
        allocation_watch::early_selection = selected;
        allocation_watch::enabled = true;
        const auto r = execute_vector_eraser_stroke(d, release(mode), input);
        allocation_watch::enabled = false;
        allocation_watch::early = nullptr;
        check(
            !r.handled && r.error.find("during preparation") != std::string::npos && !r.performed &&
                !r.storage_changed && !r.history_recorded,
            "group semantic currency guard survives density1 and rejects current/selection change delivered during preparation");
        check(encode_cel(d.data) == encode_cel(wanted) && d.data.layers[0].runtime_vector_high_water == high &&
                  d.state_generation() == generation && d.can_redo() && !d.can_undo(),
              "preparation current/selection change retains newer live state, full source/H and executable oldRedo");
        if (selected)
            check(d.region_selection.bounds == Rect{12, 12, 2, 2}, "newer selection survives rejected grouped gesture");
        d.redo();
        check(d.data.layers[0].common.name == Bytes{0x61},
              "preparation stale rejection leaves actual oldRedo replayable");
    }
}
void select_masks(int mode) {
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u}) {
            const auto source = fixture(depth, alias);
            const auto before = encode_cel(source), wanted = encode_cel(expected(source));
            // Accepted main source is raw(48,64)..(128,64), H32. These are the
            // same native1x cap/RectFill constructions as the stored-Line literals,
            // with independently translated start/end coordinates, not scaled4x bits.
            const std::array<VectorEraserStrokeSample, 5> input{
                {{{0, 4}, 1}, {{2, 4}, 1}, {{4, 4}, 1}, {{6, 4}, 1}, {{8, 4}, 1}}};
            for (int pattern : {0, 1})
                for (bool minimum : {false, true}) {
                    auto settings = release(mode, pattern);
                    settings.width_px = 4;
                    VectorEraserStrokeView view;
                    view.minimum_width_on = minimum;
                    const auto f = prepare_vector_eraser_stroke(source, settings, input, view);
                    check(
                        f.mask_scale == 1 && f.mask.width() == 16 && f.mask.height() == 16 && f.radius16 == 32 &&
                            bits(f.mask,
                                 [&](int x, int y) {
                                     return pattern == 0 ? (y >= 2 && y <= 5 && x >= 1 && x <= 9)
                                                         : (y == 2 && x >= 2 && x <= 8) ||
                                                               (y >= 3 && y <= 5 && x >= 1 && x <= 9) ||
                                                               (y == 6 && x >= 3 && x <= 8);
                                 }),
                        "Select real1x Square/Circle complete mask is an independent native cap/RectFill literal, never a4x resample");
                    Document doc(source);
                    const auto r = execute_vector_eraser_stroke(doc, settings, input, view);
                    check(r.handled && r.performed && r.history_recorded && r.erased_faces == 1 &&
                              r.mode_bits == std::uint32_t(mode == 1 ? 0x222 : 0x212) && encode_cel(doc.data) == wanted,
                          "Select1x producer drives native grouped Region delete and independent complete CEL");
                    doc.undo();
                    check(encode_cel(doc.data) == before, "Select1x literal gesture Undo restores complete source");
                    doc.redo();
                    check(encode_cel(doc.data) == wanted, "Select1x literal gesture Redo restores complete result");
                }
            // H2 is below the ordinary1x quantized Circle polygon. The captured
            // minimum clamps drawing to raw9.6; Select does not force this preference.
            auto subpixel = input;
            for (auto& q : subpixel)
                q.client.y = 4.375;
            for (int pattern : {0, 1})
                for (bool minimum : {false, true}) {
                    auto settings = release(mode, pattern);
                    VectorEraserStrokeView view;
                    view.alt = true;
                    view.minimum_width_on = minimum;
                    const auto f = prepare_vector_eraser_stroke(source, settings, subpixel, view);
                    const bool hit = pattern == 0 || minimum;
                    check(
                        f.radius16 == 2 && f.mask_scale == 1 &&
                            bits(f.mask,
                                 [&](int x, int y) {
                                     return pattern == 0 ? (y == 4 && x >= 3 && x <= 8)
                                                         : minimum && ((y == 3 && x >= 2 && x <= 8) ||
                                                                       (y == 4 && x >= 3 && x <= 8));
                                 }),
                        "Select1x tiny Square ignores minimum while Circle honors captured floor off/on with complete independent mask");
                    Document doc(source);
                    doc.transact("old redo", [](DocumentData& d) { d.layers[0].common.name = {0x61}; });
                    doc.undo();
                    const auto r = execute_vector_eraser_stroke(doc, settings, subpixel, view);
                    check(
                        r.handled && r.performed == hit && r.history_recorded == hit &&
                            encode_cel(doc.data) == (hit ? wanted : before) && doc.can_redo() == !hit,
                        "Select1x actual minimum changes Region hit/history and preserves oldRedo on genuine empty Circle mask");
                }
            for (int state : {3, 4}) {
                Document doc(source);
                RegionSelection selected;
                selected.state = SelectionLayerState(state);
                selected.origin = {300, 0};
                selected.bounds = {14, 14, 1, 1};
                selected.carrier_size = {4, 4};
                selected.mask = std::make_shared<BinaryMask>(4, 4);
                doc.set_region_selection(selected);
                auto settings = release(mode);
                settings.width_px = 4;
                const auto r = execute_vector_eraser_stroke(doc, settings, input);
                check(
                    r.handled && r.performed && r.history_recorded && encode_cel(doc.data) == wanted &&
                        doc.region_selection == selected,
                    "public Select1x does not erase tool-mask hits outside the actual selection carrier; source selection is retained");
            }
            BinaryMask wrong(64, 64);
            wrong.set(8, 8);
            auto rejected = source;
            const auto r = apply_vector_eraser(rejected, release(mode), {{1, 1, 6, 6}, &wrong, 4});
            check(
                !r.handled && r.error.find("Paint4x/Select1x") != std::string::npos && encode_cel(rejected) == before,
                "Select rejects a dimensionally valid4x mask before snapshot instead of silently changing its native density");
            check(encode_cel(source) == before,
                  "Select mask preparation preserves full source CEL and marked metadata");
        }
}
void publication_atomic(int mode) {
    const std::array<VectorEraserStrokeSample, 5> input{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int at : {1, 2}) {
        Document d(fixture());
        d.transact("old redo", [](DocumentData& x) { x.layers[0].common.name = {0x61}; });
        d.undo();
        d.data.preview.resize(2 * 1024 * 1024, 0x7a);
        const auto before = encode_cel(d.data);
        allocation_watch::enabled = true;
        allocation_watch::large = 0;
        allocation_watch::at = at;
        allocation_watch::fail = true;
        const auto r = execute_vector_eraser_stroke(d, release(mode), input);
        allocation_watch::enabled = allocation_watch::fail = false;
        check(!r.handled && !r.history_recorded && !r.performed && encode_cel(d.data) == before && d.can_redo(),
              "candidate/rollback allocation fault retains original complete CEL and old Redo");
    }
    for (int at : {1, 2}) {
        auto source = fixture();
        source.layers.push_back(make_document(16, 16, 32, 144).layers[0]);
        source.preview.resize(2 * 1024 * 1024, 0x7a);
        Document d(source);
        d.transact("old redo", [](DocumentData& v) { v.layers[0].common.name = {0x61}; });
        d.undo();
        auto wanted = source;
        wanted.current_layer = 1;
        const auto owner = source.layers[0].specific;
        const auto runtime = source.layers[0].runtime_vector_high_water;
        allocation_watch::enabled = true;
        allocation_watch::large = 0;
        allocation_watch::at = at;
        allocation_watch::stale = &d;
        const auto r = execute_vector_eraser_stroke(d, release(mode), input);
        allocation_watch::enabled = false;
        allocation_watch::stale = nullptr;
        check(
            !r.handled && !r.history_recorded && !r.performed && d.data.current_layer == 1 &&
                d.data.layers[0].specific == owner && encode_cel(d.data) == encode_cel(wanted) &&
                d.data.layers[0].runtime_vector_high_water == runtime && d.can_redo() && !d.can_undo(),
            "allocation-delivered current owner switch rejects stale candidate without overriding new current identity");
    }
    for (int which = 0; which < 3; ++which) {
        auto source = fixture();
        Document d(source);
        BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
        mask.set(2 * mask_scale(), 2 * mask_scale());
        vector_eraser_detail::PreparedInputCosts costs;
        if (which == 0)
            costs.additional_held_bytes = capacity::bytes;
        if (which == 1)
            costs.prior_work = capacity::counter;
        if (which == 2)
            costs = {capacity::bytes - 1024, capacity::counter - 1024};
        const auto r = vector_eraser_detail::execute_prepared_vector_eraser(d, release(mode),
                                                                            {{1, 1, 6, 6}, &mask, mask_scale()}, costs);
        check(!r.handled && !r.history_recorded && encode_cel(d.data) == encode_cel(source),
              "actual held carrier/prior work/source snapshots combine in one rejection ledger");
    }
}

DocumentData malformed_graph(int kind, int depth) {
    auto d = fixture(depth);
    auto& layer = d.layers[0];
    if (kind == 0)
        layer.specific[0] = 0xff;  // Truncated outer section
    if (kind == 1)
        layer.specific.resize(5);  // Absent nested sections
    if (kind == 2)
        for (int i = 0; i < 4; ++i)
            layer.planes[0].specific[std::size_t(i)] = 255;
    if (kind == 3)
        layer.planes[0].specific = {0, 0, 0x20, 0};  // Missing referenced records
    layer.common.suffix.resize(2 * 1024 * 1024, 0x7a);
    return d;
}
void graph_admission_before_ownership(int mode) {
    const std::array<VectorEraserStrokeSample, 5> input{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int kind = 0; kind < 4; ++kind)
        for (int depth : {32, 64})
            for (int entry = 0; entry < 5; ++entry) {
                auto source = malformed_graph(kind, depth);
                Document d(source);
                d.transact("old redo", [](DocumentData& x) { x.layers[0].common.name.push_back(0x61); });
                d.undo();
                const auto before = encode_cel(d.data);
                const auto h = d.data.layers[0].runtime_vector_high_water;
                const auto generation = d.state_generation();
                BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
                mask.set(2 * mask_scale(), 2 * mask_scale());
                VectorEraserResult r;
                bool thrown = false;
                allocation_watch::enabled = true;
                allocation_watch::large = allocation_watch::total = allocation_watch::largest = 0;
                allocation_watch::at = 1;
                allocation_watch::fail = true;
                if (entry == 0)
                    r = apply_vector_eraser(d.data, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
                if (entry == 1)
                    r = execute_vector_eraser(d, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
                if (entry == 2)
                    try {
                        (void)prepare_vector_eraser_stroke(d.data, release(mode), input);
                    } catch (const std::exception& e) {
                        thrown = true;
                        r.handled = false;
                        r.error = e.what();
                    }
                if (entry == 3)
                    r = apply_vector_eraser_stroke(d.data, release(mode), input);
                if (entry == 4)
                    r = execute_vector_eraser_stroke(d, release(mode), input);
                allocation_watch::enabled = allocation_watch::fail = false;
                check(
                    !r.handled && (entry != 2 || thrown) && !r.error.empty() &&
                        r.error.find("bad_alloc") == std::string::npos && allocation_watch::large == 0 &&
                        allocation_watch::largest < 512,
                    "truncated section or malformed count rejects before owning source metadata, TempPen or mask allocations");
                check(encode_cel(d.data) == before && d.data.layers[0].runtime_vector_high_water == h &&
                          d.state_generation() == generation && d.data.current_layer == 0 &&
                          d.data.layers[0].current_plane == 0 && d.can_redo() && !d.can_undo(),
                      "early borrowed graph admission preserves full CEL/H/current/source and oldRedo with no history");
                d.redo();
                check(d.data.layers[0].common.name.back() == 0x61,
                      "graph rejection leaves actual oldRedo record replayable");
            }
}

// Independent mixed-owner fixture: a Pure LC outlines the existing Border,
// while a Vert LC owns an unrelated horizontal segment. Neither is an Eraser
// target; its full list, pool identities and opaque tails must survive.
DocumentData mixed_fixture(int depth, unsigned paint_alias, unsigned line_alias, bool hidden) {
    auto d = fixture(depth, paint_alias);
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    Plane line;
    line.family = line_alias;
    line.common = owner.planes[0].common;
    line.common.flags[1] = !hidden;
    line.common.color = 0xffff0000ffff0000ull;
    Writer list;
    refs(list, {9});
    list.u8(0xf3);
    const bool vert = line_alias == 0x21210001 || line_alias == 0x21220001;
    if (vert) {
        a.base.vertices.push_back({10, {32, 192, {10}}, {}});
        a.base.vertices.push_back({11, {192, 192, {10}}, {}});
        a.base.subcurves.push_back({10, {10, 11, 112, 192, 10, {}}, {}});
        VectorModelCurve m;
        m.flags = 15;
        m.line = 9;
        m.subcurves = {10};
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {32, 192, 193, 193, 16, 176, 209, 209};
        a.base.models.push_back({10, m, {}});
        a.base.lines.push_back({9, {{{10, 1}}, 0x41800000, line.common.color, {16, 176, 209, 209}}, {}});
        a.base.high_water[0] = 11;
        a.base.high_water[2] = 10;
        a.base.high_water[3] = 10;
        Writer topology, wire;
        refs(topology, {10, 11});
        refs(topology, {10});
        topology.u8(0xf4);
        wire.section(topology.data);
        wire.section(list.data);
        wire.u8(0xf5);
        line.specific = wire.data;
    } else {
        a.base.models[0].value.line = 9;
        a.base.models[0].value.scalars = {32, 32, 97, 97, 16, 16, 113, 113};
        a.base.lines.push_back({9, {{{0, 1}}, 0x41800000, line.common.color, {16, 16, 113, 113}}, {}});
        line.specific = list.data;
    }
    a.base.high_water[5] = 9;
    owner.specific = encode_vector_paint_archive(a);
    owner.planes.push_back(line);
    return d;
}
void mixed_children(int mode) {
    const std::array<VectorEraserStrokeSample, 5> stroke{
        {{{0, 2}, 1}, {{2, 2}, 1}, {{4, 2}, 1}, {{6, 2}, 1}, {{8, 2}, 1}}};
    for (int depth : {32, 64})
        for (unsigned paint_alias : {0x22100001u, 0x22100002u})
            for (unsigned line_alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
                for (bool hidden : {false, true}) {
                    const auto source = mixed_fixture(depth, paint_alias, line_alias, hidden), want = expected(source);
                    const auto wire = encode_cel(source), expected_wire = encode_cel(want);
                    BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
                    mask.set(2 * mask_scale(), 2 * mask_scale());
                    auto direct = source;
                    const auto applied =
                        apply_vector_eraser(direct, release(mode), {{1, 1, 6, 6}, &mask, mask_scale()});
                    if (!applied.handled)
                        std::cerr << "mixed alias=" << std::hex << line_alias << std::dec << " " << applied.error
                                  << '\n';
                    check(applied.handled && applied.erased_faces == 1 && encode_cel(direct) == expected_wire,
                          "mixed grouped direct release retains complete independent Line graph");
                    Document doc(source);
                    const auto result = execute_vector_eraser_stroke(doc, release(mode), stroke);
                    if (!result.handled)
                        std::cerr << "mixed history " << result.error << '\n';
                    check(result.handled && result.history_recorded && result.erased_faces == 1 &&
                              result.erased_lines == 0 && encode_cel(doc.data) == expected_wire,
                          "mixed grouped gesture deletes current Face with native history");
                    check(doc.data.layers[0].planes[1].specific == source.layers[0].planes[1].specific,
                          "mixed grouped owner retains exact sibling topology and tails");
                    const auto reopened = decode_cel(expected_wire);
                    check(encode_cel(reopened) == expected_wire, "mixed grouped output saves and reopens");
                    for (int precision : {32, 64}) {
                        const auto actual = doc.data.composite(precision), expected_image = want.composite(precision);
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                check(actual.pixel(x, y) == expected_image.pixel(x, y),
                                      "mixed grouped whole RGBA equals independent retained-Line graph");
                        check(
                            hidden
                                ? actual.pixel(3, line_alias == 0x21210001u || line_alias == 0x21220001u ? 12 : 2).a ==
                                      0
                                : actual.pixel(3, line_alias == 0x21210001u || line_alias == 0x21220001u ? 12 : 2).g >
                                      0,
                            "mixed sibling visibility preserves actual green Line pixels");
                    }
                    doc.undo();
                    check(retas_test::typed_equal(doc.data, source),
                          "mixed grouped Undo restores full source and sibling");
                    doc.redo();
                    check(retas_test::typed_equal(doc.data, want),
                          "mixed grouped Redo restores full independent output");
                    check(encode_cel(source) == wire, "mixed grouped preparation leaves input immutable");
                }
}
void point_regions() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x22100001u, 0x22100002u}) {
            auto source = fixture(depth, alias);
            auto expanded = decode_vector_paint_archive(source.layers[0]);
            for (auto& v : expanded.base.vertices) {
                v.value.x *= 2;
                v.value.y *= 2;
            }
            for (auto& sc : expanded.base.subcurves) {
                sc.value.control_x *= 2;
                sc.value.control_y *= 2;
            }
            for (int i = 0; i < 4; ++i)
                expanded.base.models[0].value.scalars[i] *= 2;
            expanded.loops[0].value.archived_bounds = {64, 64, 194, 194};
            expanded.regions[0].value.outer.archived_bounds = {64, 64, 194, 194};
            source.layers[0].specific = encode_vector_paint_archive(expanded);
            const auto before = encode_cel(source);
            BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
            for (int y = 6 * mask_scale(); y < 10 * mask_scale(); ++y)
                for (int x = 6 * mask_scale(); x < 10 * mask_scale(); ++x)
                    mask.set(x, y);
            Document doc(source);
            const auto result = execute_vector_eraser(doc, release(0), {{0, 0, 16, 16}, &mask, mask_scale()});
            if (!result.handled || !result.storage_changed || !result.history_recorded || !result.erased_faces)
                std::cerr << "Point owner=" << std::hex << owner_family << std::dec
                          << " changed=" << result.storage_changed << " hist=" << result.history_recorded
                          << " erased=" << result.erased_faces << " " << result.error << '\n';
            check(result.handled && result.storage_changed && result.history_recorded && result.mode_bits == 0x201 &&
                      result.erased_faces > 0,
                  "Point traces actual mask and partitions target Region before deletion");
            for (int precision : {32, 64}) {
                const auto image = doc.data.composite(precision);
                check(image.pixel(7, 7).a == 0 && image.pixel(4, 4).a > 0 && image.pixel(11, 11).a > 0,
                      "Point erases interior pixels while retaining original Region exterior");
            }
            const auto after = encode_cel(doc.data);
            check(encode_cel(decode_cel(after)) == after, "Point partitioned CEL reopens with valid topology");
            doc.undo();
            check(retas_test::native_history_equal(doc.data, source),
                  "Point Undo restores original Face and complete geometry");
            doc.redo();
            check(encode_cel(doc.data) == after, "Point Redo restores complete partitioned archive");
            auto direct = source;
            const auto r = apply_vector_eraser(direct, release(0), {{0, 0, 16, 16}, &mask, mask_scale()});
            check(r.handled && encode_cel(direct) == after,
                  "Point direct and history entry publish the same complete graph");
            BinaryMask empty(16 * mask_scale(), 16 * mask_scale());
            Document missed(source);
            missed.transact("old", [](auto& d) { d.preview.push_back(1); });
            missed.undo();
            const auto miss = execute_vector_eraser(missed, release(0), {{0, 0, 16, 16}, &empty, mask_scale()});
            check(miss.handled && !miss.storage_changed && !miss.history_recorded && missed.can_redo() &&
                      encode_cel(missed.data) == before,
                  "empty Point mask keeps source and old Redo");
            std::stop_source stop;
            stop.request_stop();
            auto cancelled = source;
            const auto c =
                apply_vector_eraser(cancelled, release(0), {{0, 0, 16, 16}, &mask, mask_scale()}, stop.get_token());
            check(c.cancelled && encode_cel(cancelled) == before, "cancelled Point mask publishes no graph");
        }
}
void grouped_profile_boundaries() {
    for (int depth : {32, 64})
        for (int mode : {1, 2}) {
            auto source = fixture(depth);
            Document d(source);
            d.transact("old redo", [](DocumentData& v) { v.layers[0].common.name = {0x61}; });
            d.undo();
            const auto before = encode_cel(d.data), high = d.data.layers[0].specific;
            BinaryMask mask(16 * mask_scale(), 16 * mask_scale());
            mask.set(2 * mask_scale(), 2 * mask_scale());
            const auto no_mask = execute_vector_eraser(d, release(mode), {{1, 1, 6, 6}, nullptr, 4});
            const auto wrong_density =
                execute_vector_eraser(d, release(mode), {{1, 1, 6, 6}, &mask, mask_scale() == 4 ? 1 : 4});
            check(!no_mask.handled && !wrong_density.handled,
                  "Region Eraser requires its owner-specific actual carrier");
            check(encode_cel(d.data) == before && d.data.layers[0].specific == high && d.can_redo() && !d.can_undo(),
                  "unsupported maskless/density/Point calls preserve full source and oldRedo");
            d.redo();
            check(d.data.layers[0].common.name == Bytes{0x61},
                  "protected group-domain rejection leaves oldRedo genuinely replayable");
        }
}

void borrowed_prefix_contract() {
    for (int kind : {0, 1}) {
        auto source = fixture();
        auto a = decode_vector_paint_archive(source.layers[0]);
        if (kind == 0) {
            for (int i = 0; i < 4084; ++i)
                a.gradnodes.push_back({i, {}, {}});
            a.face_high_water[3] = 4083;
        } else
            a.base.vertices[0].value.subcurves.assign(8171, 0);
        source.layers[0].specific = encode_vector_paint_archive(a);
        const auto before = encode_cel(source), wire = source.layers[0].specific;
        std::uint64_t work = 123;
        allocation_watch::enabled = true;
        allocation_watch::total = allocation_watch::largest = 0;
        vector_paint_input_detail::admit_graph_prefix(source.layers[0], work);
        allocation_watch::enabled = false;
        check(work > 123 && allocation_watch::total == 0 && source.layers[0].specific == wire &&
                  encode_cel(source) == before,
              "large record and reference tables use the allocation-free borrowed prefix");
        for (int error : {0, 1}) {
            auto layer = source.layers[0];
            std::uint64_t budget = error ? capacity::counter : 0;
            std::stop_source stop;
            if (error == 0)
                stop.request_stop();
            bool rejected = false;
            allocation_watch::enabled = true;
            allocation_watch::large = allocation_watch::total = allocation_watch::largest = 0;
            try {
                vector_paint_input_detail::admit_graph_prefix(layer, budget, stop.get_token());
            } catch (const std::exception&) {
                rejected = true;
            }
            allocation_watch::enabled = false;
            check(rejected && allocation_watch::large == 0 && allocation_watch::largest < 512 && layer.specific == wire,
                  "borrowed graph work/cancel guard rejects before source ownership without changing bytes");
        }
    }
    auto source = fixture();
    Plane child;
    child.family = 0x21210001;
    Writer t, lc, p;
    t.i32(8168);
    for (int i = 0; i < 8168; ++i)
        t.i32(0);
    t.i32(0);
    lc.i32(0);
    p.section(t.data);
    p.section(lc.data);
    child.specific = p.data;
    source.layers[0].planes.push_back(child);
    std::uint64_t work{};
    allocation_watch::enabled = true;
    allocation_watch::total = 0;
    vector_paint_input_detail::admit_graph_prefix(source.layers[0], work);
    allocation_watch::enabled = false;
    check(allocation_watch::total == 0,
          "actual Vert-Line serialized V/model seeds join aggregate references without allocating arrays");
    t = Writer{};
    t.i32(8169);
    for (int i = 0; i < 8169; ++i)
        t.i32(0);
    t.i32(0);
    p = Writer{};
    p.section(t.data);
    p.section(lc.data);
    source.layers[0].planes.back().specific = p.data;
    const auto previous = work;
    vector_paint_input_detail::admit_graph_prefix(source.layers[0], work);
    check(work > previous, "large Vert-Line arrays are framed without a synthetic reference quota");
}

}  // namespace
int main() {
    try {
        selection_block_result();
        numeric();
        stencil();
        selection();
        select_cleanup();
        for (unsigned family : {0x21200000u, 0x20800000u}) {
            owner_family = family;
            mixed_dpi_release();
            for (int mode : {1, 2}) {
                public_release(mode);
                producer(mode);
                mixed_children(mode);
                hidden_and_unrelated(mode);
                selection_public(mode);
                admission_and_cancel(mode);
                materializer_history(mode);
                if (owner_family == 0x21200000)
                    pressure_and_view(mode);
                else
                    select_masks(mode);
                preparation_currency(mode);
                publication_atomic(mode);
                graph_admission_before_ownership(mode);
            }
            point_regions();
            grouped_profile_boundaries();
            borrowed_prefix_contract();
        }
        std::cout << checks << " Whole/Trim Region Eraser checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
