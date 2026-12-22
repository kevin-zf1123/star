#include "vector_native_history_fields.hpp"
#include "retas/vector_eraser_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/tools/vector/vector_eraser_tool.hpp"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#include "vector_document_geometry_fixture.hpp"
#pragma clang diagnostic pop
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_probe {
long fail_after = -1;
bool watched{};
std::size_t large{}, cancel_at{};
std::stop_source* stop{};
}  // namespace allocation_probe
void* operator new(std::size_t n) {
    if (allocation_probe::fail_after == 0) {
        allocation_probe::fail_after = -1;
        throw std::bad_alloc();
    }
    if (allocation_probe::fail_after > 0)
        --allocation_probe::fail_after;
    if (allocation_probe::watched && n >= 1024 * 1024) {
        ++allocation_probe::large;
        if (allocation_probe::stop && allocation_probe::large == allocation_probe::cancel_at)
            allocation_probe::stop->request_stop();
    }
    if (auto p = std::malloc(n ? n : 1))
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
namespace {
using namespace retas;
using namespace retas_test;
int checks{};
void check(bool hit, const char* reason) {
    ++checks;
    if (!hit)
        throw std::runtime_error(reason);
}
void refs(Writer& w, const std::vector<int>& ids) {
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
}
EraserSettings settings(int mode) {
    EraserSettings s;
    s.vector_eraser_type = mode;
    s.pattern_raw = 0;
    return s;
}
constexpr VectorEraserPacket hit{{1, 1, 7, 7}, nullptr, 1};
DocumentData paint_line(int depth, unsigned root, unsigned alias, bool narrow_gradient = false) {
    auto d = decode_cel(vector_paint_fixture(depth, root));
    auto& owner = d.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    a.border.regions = {0, 1};
    a.loops[0].value.region = 1;
    a.regions.push_back({1, {{{}, 1, {}, {}}, {0}, {}}, {0xea}});
    a.face_high_water[1] = 1;
    for (auto& v : a.base.vertices) {
        v.value.x /= 4;
        v.value.y /= 4;
    }
    for (auto& s : a.base.subcurves) {
        s.value.control_x /= 4;
        s.value.control_y /= 4;
    }
    auto& m = a.base.models[0].value;
    m.line = 0;
    m.scalars = {32, 32, 97, 97, 15, 15, 114, 114};
    a.regions[0].value.outer.archived_bounds = {32, 32, 97, 97};
    a.loops[0].value.archived_bounds = {32, 32, 97, 97};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0xffffffff00000000ull;
    line.archived_bounds = {15, 15, 114, 114};
    a.base.lines = {{0, line, {0xe8}}};
    a.base.high_water[5] = 0;
    a.faces[0].value.flags = 2;
    a.faces[0].value.material = 0;
    a.gradnodes = {{0, encode_vector_gradnode({0xffff000000000000ull, 0, {}}), {}},
                   {1, encode_vector_gradnode({0xffff00000000ffffull, 0x3f800000, {}}), {}}};
    VectorArchiveGradation g;
    g.flags = 2;
    g.stops = {0, 1};
    g.faces = {0};
    g.end_x = 1;
    g.minor_ratio_bits = std::bit_cast<std::uint32_t>(narrow_gradient ? 1e-36f : 0.5f);
    a.gradations = {{0, encode_vector_gradation(g), {}}};
    a.face_high_water[3] = 1;
    a.face_high_water[4] = 0;
    Writer f;
    refs(f, {0});
    refs(f, {0});
    refs(f, {});
    f.u8(0xbe);
    owner.planes[0].specific = f.data;
    Plane p;
    p.family = alias;
    p.common = owner.planes[0].common;
    Writer links;
    refs(links, {0});
    links.u8(0xc7);
    p.specific = links.data;
    owner.planes.push_back(p);
    owner.current_plane = 1;
    owner.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData expected_soft(const DocumentData& source) {
    auto d = source;
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.models[0].value.line = -1;
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    d.layers[0].specific = encode_vector_paint_archive(a);
    Writer links;
    refs(links, {});
    links.u8(0xc7);
    d.layers[0].planes[1].specific = links.data;
    return d;
}
bool face_only_supported(const DocumentData& d) {
    const auto& l = d.layers[0];
    const auto a = decode_vector_paint_archive(l);
    auto faces = project_vector_paint_planes(a, l);
    std::vector<std::vector<const VectorFaceGeometry*>> refs(faces.size());
    std::vector<VectorFacePlaneView> views;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        for (const auto& f : faces[i].faces)
            refs[i].push_back(&f.geometry);
        views.push_back({refs[i]});
    }
    return can_render_vector_face_planes(
        views, {l.common.width, l.common.height, l.common.depth, l.common.resolution, 16, {}, std::nullopt, 2});
}
Document with_redo(DocumentData source) {
    Document d(std::move(source));
    d.transact(
        "existing branch", [](auto& data) { data.layers[0].common.name = {0x61, 0x62}; },
        HistorySelection::PreserveCurrent);
    d.undo();
    return d;
}
struct State {
    Bytes wire;
    std::array<std::optional<std::int32_t>, 12> h;
    RegionSelection selected;
    std::uint64_t generation{}, selection_generation{};
    bool dirty{}, undo{}, redo{};
    bool operator==(const State&) const = default;
};
State state(const Document& d) {
    return {encode_cel(d.data),
            d.data.layers[0].runtime_vector_high_water,
            d.region_selection,
            d.state_generation(),
            d.region_selection_generation(),
            d.modified(),
            d.can_undo(),
            d.can_redo()};
}
void gradient_domain() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int mode : {0, 1, 2}) {
                    const auto source = paint_line(depth, root, alias, true);
                    const auto raw = encode_cel(source);
                    const auto expected = expected_soft(source);
                    check(!source.has_unrendered_content() && source.composite(depth).pixel(3, 3).a != 0,
                          "actual mixed Paint accepts and renders the narrow Type2 gradient before LC release");
                    check(
                        !face_only_supported(expected) && expected.has_unrendered_content() &&
                            decode_vector_paint_archive(expected.layers[0]).base.lines.empty(),
                        "independent soft-release graph switches to the actual rejecting Face-only gradient consumer");
                    auto data = source;
                    const auto answer = apply_vector_eraser(data, settings(mode), hit);
                    check(!answer.handled && !answer.performed && !answer.storage_changed && !answer.error.empty() &&
                              encode_cel(data) == raw &&
                              data.layers[0].runtime_vector_high_water == source.layers[0].runtime_vector_high_water,
                          "public apply rejects unrenderable Point Whole Trim output before publishing native LC/H");
                    auto d = with_redo(source);
                    d.set_region_selection(rectangle_selection({1, 1, 7, 7}));
                    const auto before = state(d);
                    const auto result = execute_vector_eraser(d, settings(mode), hit);
                    check(
                        !result.handled && !result.history_recorded && !result.error.empty() && state(d) == before,
                        "public execute rejects unrenderable output without changing generation selection dirty or old Redo");
                    d.redo();
                    check(d.data.layers[0].common.name == Bytes({0x61, 0x62}),
                          "rejected output retains an actually replayable old Redo");
                }
}
void supported() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u})
                for (int mode : {0, 1, 2}) {
                    const auto source = paint_line(depth, root, alias);
                    const auto wanted = encode_cel(expected_soft(source));
                    Document d(source);
                    const auto result = execute_vector_eraser(d, settings(mode), hit);
                    check(
                        result.handled && result.performed && result.history_recorded && encode_cel(d.data) == wanted &&
                            !d.data.has_unrendered_content(),
                        "supported Point Whole Trim soft release retains complete expected native graph and Face-only renderability");
                    const auto reopened = decode_cel(encode_cel(d.data));
                    check(reopened.composite(depth).pixel(3, 3).a != 0 && reopened.composite(depth).pixel(0, 0).a == 0,
                          "admitted gradient output encodes reopens and actually renders its retained Face");
                    d.undo();
                    check(retas_test::native_history_equal(d.data, source),
                          "admitted output Undo restores complete source");
                    d.redo();
                    check(retas_test::native_history_equal(d.data, decode_cel(wanted)),
                          "admitted output Redo restores complete validated output");
                }
}
void metadata_hidden_sparse() {
    for (int fault = 0; fault < 6; ++fault) {
        auto source = paint_line(32, 0x21200000, 0x21110001);
        if (fault == 0)
            source.layers[0].common.opacity = 37;
        if (fault == 1)
            source.layers[0].common.opacity_mode = 2;
        if (fault == 2)
            source.layers[0].planes[0].common.opacity = 37;
        if (fault == 3) {
            source.layers[0].planes[0].common.flags[1] = 0;
            source.layers[0].planes[0].common.x = 1;
        }
        if (fault == 4)
            source.layers[0].common.position[0].value = 1;
        if (fault == 5)
            source.layers[0].planes[0].common.position[1].value = 1;
        auto d = with_redo(source);
        const auto before = state(d);
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto r = execute_vector_eraser(d, settings(1), hit);
        allocation_probe::watched = false;
        check(!r.handled && !r.error.empty() && allocation_probe::large == 0 && state(d) == before,
              "unsupported modern metadata rejects before capture while preserving source and old branch");
    }
    for (int depth : {32, 64}) {
        auto source = paint_line(depth, 0x20800000, 0x21120001, true);
        source.layers[0].planes[0].common.flags[1] = 0;
        check(!source.has_unrendered_content(),
              "hidden narrow gradient sibling remains valid in mixed source admission");
        auto d = with_redo(source);
        const auto before = state(d);
        const auto r = execute_vector_eraser(d, settings(1), hit);
        check(!r.handled && state(d) == before,
              "hidden Face sibling still participates in full output consumer admission");
    }
    // Sparse large Paint remains legal when a surviving LC keeps its actual
    // sparse mixed consumer; ordinary dense Line admission is a separate lane.
    for (int depth : {32, 64}) {
        auto source = paint_line(depth, 0x21200000, 0x21110001);
        auto page = make_document(8192, 4096, depth);
        source.base = page.base;
        source.layers[0].common.width = 8192;
        source.layers[0].common.height = 4096;
        auto a = decode_vector_paint_archive(source.layers[0]);
        a.faces.clear();
        a.regions[0].value.faces.clear();
        a.gradnodes.clear();
        a.gradations.clear();
        a.face_high_water[2] = a.face_high_water[3] = a.face_high_water[4] = -1;
        Writer f;
        refs(f, {});
        refs(f, {});
        refs(f, {});
        f.u8(0xbe);
        source.layers[0].planes[0].specific = f.data;
        source.layers[0].specific = encode_vector_paint_archive(a);
        check(!source.has_unrendered_content(),
              "large sparse Paint source is actually renderable without a dense ordinary framebuffer");
        Document d(source);
        const auto before = state(d);
        const auto r = execute_vector_eraser(d, settings(0), {{2, 1, 1, 2}, nullptr, 1});
        check(r.handled && r.performed && r.history_recorded && !d.data.has_unrendered_content(),
              "large sparse Paint partial erasing preserves a valid sparse mixed consumer");
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before.wire)),
              "large sparse accepted output retains actual Undo");
    }
}
void failures() {
    int failed{};
    bool succeeded{};
    for (long n = 0; n < 2048; ++n) {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        const auto before = state(d);
        VectorEraserResult r;
        try {
            allocation_probe::fail_after = n;
            r = execute_vector_eraser(d, settings(1), hit);
            allocation_probe::fail_after = -1;
        } catch (const std::bad_alloc&) {
            allocation_probe::fail_after = -1;
            check(state(d) == before, "exception allocation failure leaves complete source and old history");
            ++failed;
            continue;
        }
        if (!r.handled) {
            ++failed;
            check(state(d) == before,
                  "candidate graph or consumer allocation failure preserves all source generations and Redo");
            continue;
        }
        check(r.performed && r.history_recorded && failed > 0,
              "allocation sweep reaches a real accepted output after actual failures");
        succeeded = true;
        break;
    }
    check(succeeded, "focused allocation sweep completes");
    for (int cancel_at : {1, 2}) {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        d.data.preview.resize(2 * 1024 * 1024, 0x5a);
        const auto before = state(d);
        std::stop_source stop;
        allocation_probe::stop = &stop;
        allocation_probe::cancel_at = cancel_at;
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto r = execute_vector_eraser(d, settings(1), hit, stop.get_token());
        allocation_probe::watched = false;
        allocation_probe::stop = nullptr;
        check(stop.stop_requested() && r.cancelled && r.handled && !r.history_recorded && state(d) == before,
              "in-flight candidate or rollback cancellation leaves source LC/H selection and Redo unchanged");
    }
    {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        std::stop_source stop;
        stop.request_stop();
        const auto before = state(d);
        const auto r = execute_vector_eraser(d, settings(1), hit, stop.get_token());
        check(r.cancelled && state(d) == before, "pre-cancelled output leaves existing history and graph untouched");
    }
}
void aggregate_snapshots_and_mask() {
    for (int scale : {1, 4}) {
        auto source = paint_line(32, 0x21200000, 0x21110001);
        auto dimensions = make_document(2048, 1024);
        source.base = dimensions.base;
        source.layers[0].common.width = 2048;
        source.layers[0].common.height = 1024;
        check(!source.has_unrendered_content() && face_only_supported(expected_soft(source)),
              "moderate sparse source and standalone Face-only output are both actual supported consumers");
        source.preview.assign(2 * 1024 * 1024, 0x5a);
        Document d(source);
        BinaryMask mask(2048 * scale, 1024 * scale);
        mask.set(2 * scale, 2 * scale);
        const auto before = state(d);
        auto options = settings(1);
        options.pattern_raw = 1;
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto prior = std::uint64_t(PTRDIFF_MAX) - 3 * source.preview.size() + 1;
        const auto rejected =
            vector_eraser_detail::execute_prepared_vector_eraser(d, options, {hit.bounds, &mask, scale}, {prior, 0});
        allocation_probe::watched = false;
        check(!rejected.handled && !rejected.history_recorded && !rejected.error.empty() && !allocation_probe::large &&
                  state(d) == before,
              "insufficient address space for held mask and three snapshots rejects before any large copy");
        const auto result = execute_vector_eraser(d, options, {hit.bounds, &mask, scale});
        check(result.handled && result.performed && result.history_recorded && d.data.preview == source.preview &&
                  mask.test(2 * scale, 2 * scale),
              "the same borrowed mask and metadata survive a successful edit");
        d.undo();
        check(retas_test::native_history_equal(d.data, source), "Undo restores the original mixed source");
    }
}
void textures_and_ordinary() {
    for (int depth : {32, 64})
        for (unsigned root : {0x21200000u, 0x20800000u})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                auto source = paint_line(depth, root, alias);
                auto& l = source.layers[0];
                auto a = decode_vector_paint_archive(l);
                a.faces[0].value.flags = 4;
                auto texture = decode_vector_texture(vector_texture_leaf(depth));
                texture.faces = {0};
                texture.origin_x = texture.origin_y = 32;
                const auto leaf = encode_vector_texture(texture);
                a.textures = {{0, leaf, {0xe9}}};
                a.face_high_water[5] = 0;
                a.gradations.clear();
                a.gradnodes.clear();
                a.face_high_water[3] = a.face_high_water[4] = -1;
                Writer f;
                refs(f, {0});
                refs(f, {});
                refs(f, {0});
                f.u8(0xbe);
                l.planes[0].specific = f.data;
                l.specific = encode_vector_paint_archive(a);
                const auto raw = encode_cel(source),
                           wanted = encode_cel(retas_test::bound_fields(expected_soft(source)));
                const auto retained =
                    decode_vector_paint_archive(retas_test::bound_fields(source).layers[0]).textures[0];
                check(!source.has_unrendered_content(), "actual typed embedded Texture is supported in mixed source");
                Document d(source);
                const auto r = execute_vector_eraser(d, settings(1), hit);
                const auto output = decode_vector_paint_archive(d.data.layers[0]);
                check(
                    r.handled && r.history_recorded && encode_cel(d.data) == wanted &&
                        output.textures[0].value == retained.value && output.textures[0].suffix == retained.suffix,
                    "Texture projection after encoding preserves complete offscreen metadata transform padding and suffix bytes");
                check(!d.data.has_unrendered_content() && decode_cel(wanted).composite(depth).pixel(3, 3).a != 0,
                      "accepted Texture Face-only output reopens and actually renders");
                d.undo();
                check(retas_test::native_history_equal(d.data, decode_cel(raw)),
                      "Texture output Undo restores immutable embedded material");
                d.redo();
                check(retas_test::native_history_equal(d.data, decode_cel(wanted)),
                      "Texture output Redo restores exact encoded material");
                l.planes[0].common.flags[1] = 0;
                a.textures[0].value = leaf;
                texture.rotation_bits = 0x7f800000;
                a.textures[0].value = encode_vector_texture(texture);
                l.specific = encode_vector_paint_archive(a);
                auto rejected = with_redo(source);
                const auto before = state(rejected);
                const auto answer = execute_vector_eraser(rejected, settings(1), hit);
                check(!answer.handled && state(rejected) == before,
                      "unsupported hidden Texture also rejects before graph or history publication");
            }
    for (int depth : {32, 64})
        for (unsigned root : {0x22100000u, 0x24400000u})
            for (unsigned alias : {0x21210001u, 0x21220001u}) {
                auto source = decode_cel(vector_line_fixture(depth, root, alias));
                const auto page = make_document(8192, 4096, depth);
                source.base = page.base;
                source.layers[0].common.width = 8192;
                source.layers[0].common.height = 4096;
                auto d = with_redo(source);
                const auto before = d.data;
                const auto r = execute_vector_eraser(d, settings(0), {{10, 7, 2, 3}, nullptr, 1});
                check(r.handled && r.performed && r.history_recorded && d.can_undo() && !d.can_redo() &&
                          vector_line_plane_references(d.data.layers[0].planes[0]).size() == 2,
                      "Point erasing a large Line owner publishes two remaining runs");
                d.undo();
                check(retas_test::native_history_equal(d.data, before) && d.can_redo(),
                      "Undo restores a large drawing and the original controls");
                Document cleanup(source);
                const auto cleared = execute_vector_eraser(cleanup, settings(1), {{8, 7, 1, 3}, nullptr, 1});
                check(
                    cleared.handled && cleared.performed && cleared.history_recorded &&
                        !cleanup.data.has_unrendered_content() &&
                        decode_vector_line_archive(cleanup.data.layers[0]).lines.empty(),
                    "large ordinary Whole cleanup remains legal when its actual empty output needs no dense Line work");
            }
}
void prepared_costs() {
    using vector_eraser_detail::PreparedInputCosts;
    for (const auto costs : {PreparedInputCosts{std::uint64_t(PTRDIFF_MAX), 0}, PreparedInputCosts{0, UINT64_MAX - 1},
                             PreparedInputCosts{UINT64_MAX, 0}, PreparedInputCosts{0, UINT64_MAX}}) {
        auto source = paint_line(32, 0x21200000, 0x21110001);
        source.preview.assign(2 * 1024 * 1024, 0x5a);
        auto d = with_redo(source);
        const auto before = state(d);
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto r = vector_eraser_detail::execute_prepared_vector_eraser(d, settings(1), hit, costs);
        allocation_probe::watched = false;
        check(
            !r.handled && !r.history_recorded && !r.error.empty() && allocation_probe::large == 0 && state(d) == before,
            "held selection storage and already spent preparation work reject aggregate overflow before any Document copy");
        auto data = source;
        const auto raw = encode_cel(data);
        const auto h = data.layers[0].runtime_vector_high_water;
        const auto answer = vector_eraser_detail::apply_prepared_vector_eraser(data, settings(1), hit, costs);
        check(!answer.handled && !answer.performed && encode_cel(data) == raw &&
                  data.layers[0].runtime_vector_high_water == h,
              "prepared apply work and held-storage overflow preserve source wire and native H");
        d.redo();
        check(d.can_undo() && !d.can_redo(), "prepared-cost rejection preserves actual preexisting Redo replay");
    }
    {
        auto source = paint_line(32, 0x21200000, 0x21110001);
        BinaryMask selected(32, 24);
        selected.set(3, 3);
        selected.materialize_block(0, 0);
        const std::uint64_t held = sizeof(BinaryMask) + 24 * 4 + 1;
        const PreparedInputCosts costs{held, 1234};
        auto data = source;
        const auto expected = encode_cel(expected_soft(source));
        const auto result = vector_eraser_detail::apply_prepared_vector_eraser(data, settings(1), hit, costs);
        check(result.handled && result.performed && encode_cel(data) == expected && selected.test(3, 3),
              "valid carried resources retain real output bytes and borrowed selection mask");
        auto d = with_redo(source);
        const auto before_doc = encode_cel(d.data), expected_doc = encode_cel(expected_soft(d.data));
        const auto generation = d.state_generation();
        const auto answer = vector_eraser_detail::execute_prepared_vector_eraser(d, settings(1), hit, costs);
        check(answer.handled && answer.history_recorded && encode_cel(d.data) == expected_doc &&
                  d.state_generation() == generation + 1 && !d.can_redo(),
              "valid prepared execute publishes exactly one current-generation history item");
        d.undo();
        check(retas_test::native_history_equal(d.data, decode_cel(before_doc)),
              "prepared resources do not replace the actual source Undo snapshot");
    }
    {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        const auto before = state(d);
        std::stop_source stopped;
        stopped.request_stop();
        const auto r = vector_eraser_detail::execute_prepared_vector_eraser(
            d, settings(1), hit, {std::uint64_t(PTRDIFF_MAX), UINT64_MAX}, stopped.get_token());
        check(r.handled && r.cancelled && !r.history_recorded && state(d) == before,
              "prepared cost admission observes cancellation without publishing or consuming old Redo");
    }
    for (int cancel_at : {1, 2}) {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        d.data.preview.assign(2 * 1024 * 1024, 0x5a);
        const auto before = state(d);
        std::stop_source stop;
        allocation_probe::stop = &stop;
        allocation_probe::cancel_at = cancel_at;
        allocation_probe::large = 0;
        allocation_probe::watched = true;
        const auto r =
            vector_eraser_detail::execute_prepared_vector_eraser(d, settings(1), hit, {128, 1234}, stop.get_token());
        allocation_probe::watched = false;
        allocation_probe::stop = nullptr;
        check(
            stop.stop_requested() && r.handled && r.cancelled && !r.history_recorded && state(d) == before,
            "carried preparation resources preserve source generation H and Redo on in-flight candidate or rollback cancellation");
    }
    int failed{};
    bool success{};
    for (long n = 0; n < 2048; ++n) {
        auto d = with_redo(paint_line(32, 0x21200000, 0x21110001));
        const auto before = state(d);
        VectorEraserResult result;
        try {
            allocation_probe::fail_after = n;
            result = vector_eraser_detail::execute_prepared_vector_eraser(d, settings(1), hit, {128, 1234});
            allocation_probe::fail_after = -1;
        } catch (const std::bad_alloc&) {
            allocation_probe::fail_after = -1;
            ++failed;
            check(state(d) == before,
                  "prepared release exception allocation failure preserves source history and generation");
            continue;
        }
        if (!result.handled) {
            ++failed;
            check(state(d) == before,
                  "prepared release allocation failure preserves source LC H selection dirty and Redo");
            continue;
        }
        check(failed > 0 && result.history_recorded && result.performed,
              "prepared release allocation sweep reaches a real validated history publication");
        success = true;
        break;
    }
    check(success, "prepared release allocation sweep completes");
}
}  // namespace
int main() {
    try {
        gradient_domain();
        supported();
        metadata_hidden_sparse();
        failures();
        aggregate_snapshots_and_mask();
        textures_and_ordinary();
        prepared_costs();
        std::cout << checks << " vector Eraser admission checks passed\n";
    } catch (const std::exception& e) {
        allocation_probe::fail_after = -1;
        allocation_probe::watched = false;
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
