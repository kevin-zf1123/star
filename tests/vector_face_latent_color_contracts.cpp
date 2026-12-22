#include "retas/gradation_tool.hpp"
#include "retas/vector_face_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "../src/vector/vector_polyline_paint.hpp"
#include "../src/vector/geometry/vector_boundary_integrate.hpp"
#include "../src/document/vector_paint_history.hpp"
#include "../src/document/layer_plane_internal.hpp"
#include "../src/document/selection/selection_copy.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <chrono>
#include <iostream>

namespace {
using namespace retas;
std::size_t checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
constexpr std::uint64_t colors[]{0x0000abcd23451234ull, 0x123456789abcdef0ull};
DocumentData fixture(int depth = 64) {
    auto d = make_document(8, 2, depth, 144);
    auto& owner = d.layers[0];
    owner.family = 0x21200000;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = owner.common;
    a.border.common.width = a.border.common.height = a.border.common.depth = 0;
    a.border.common.resolution = 2304;
    a.regions = {{0, {{{}, 0, {}, {}}, {0, 1}, {}}, {}}};
    a.border.regions = {0};
    for (int r = 0; r < 2; ++r) {
        const int x = r * 64, start = r * 4, region = r + 1;
        const std::array<VectorFaceVertex, 4> points{{{x, 0}, {x + 32, 0}, {x + 32, 32}, {x, 32}}};
        for (int i = 0; i < 4; ++i) {
            const int id = start + i, next = start + (i + 1) % 4;
            a.base.vertices.push_back({id, {points[i].x, points[i].y, {id, start + (i + 3) % 4}}, {}});
            a.base.subcurves.push_back({id,
                                        {id,
                                         next,
                                         (points[i].x + points[(i + 1) % 4].x) / 2,
                                         (points[i].y + points[(i + 1) % 4].y) / 2,
                                         r,
                                         {}},
                                        {}});
            a.border.vertices.push_back(id);
        }
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.subcurves = {start, start + 1, start + 2, start + 3};
        m.target_kinds = {0, 1};
        m.targets = {r, region};
        m.crosspoints = {-1, -1};
        m.scalars = {x, 0, x + 33, 33, 0, 0, 0, 0};
        a.base.models.push_back({r, m, {}});
        a.border.models.push_back(r);
        a.loops.push_back({r, {{{r, 0}}, 0, {x, 0, x + 33, 33}, {}}, {}});
        a.regions.push_back({region, {{{{r, 1}}, region, {x, 0, x + 33, 33}, {}}, {}, {r}}, {}});
        a.border.regions.push_back(region);
        a.faces.push_back({r, {region, 1, colors[r], -1}, {}});
    }
    a.base.high_water = {7, -1, 7, 1, -1, -1};
    a.face_high_water = {1, 2, 1, -1, -1, -1};
    Plane p;
    p.family = 0x22100001;
    p.common = a.border.common;
    Writer lists;
    lists.i32(2);
    lists.i32(0);
    lists.i32(1);
    lists.i32(0);
    lists.i32(0);
    p.specific = lists.data;
    owner.planes = {p};
    store_vector_paint_archive(owner, a);
    return d;
}
GradationToolSettings gradient() {
    GradationToolSettings s;
    s.stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 1}};
    return s;
}
void to_gradient(DocumentData& d) {
    const auto r = apply_gradation(d, gradient(), {0, 0, 96, 0, 1});
    if (!r.accepted)
        std::cerr << r.error << '\n';
    check(r.accepted && r.performed, "real GRAD replaces both existing solid Faces");
}
std::uint64_t color(const Layer& owner, int id) {
    auto a = decode_vector_paint_archive(owner);
    return vector_graph_detail::record(a.faces, id).value.color;
}
template <class F> void edit(DocumentData& d, F operation) {
    std::uint64_t storage{}, work{};
    auto target = vector_polyline_detail::prepare_paint_target(d, storage, work, {});
    {
        vector_graph_detail::Editor graph(target.archive.base, &target.archive, target.layer,
                                          vector_graph_detail::BorderOwnerTag{}, target.wire, target.nodes,
                                          target.references, storage, work, {});
        vector_boundary_detail::Integrator context(graph);
        operation(context, target.archive);
        context.publish();
    }
    store_vector_paint_archive(target.layer, target.archive);
    d.layers[0] = std::move(target.layer);
}
void to_texture(DocumentData& d) {
    edit(d, [&](auto& context, auto&) {
        auto texture = decode_vector_texture(retas_test::vector_texture_leaf(64));
        texture.faces.clear();
        texture.flags = 1;
        const int id = context.create_material(11, 0, encode_vector_texture(texture));
        context.replace_face_texture(0, id);
        context.replace_face_texture(1, id);
    });
}
void replacement_and_reuse() {
    for (int depth : {32, 64}) {
        auto d = fixture(depth);
        to_gradient(d);
        for (int id : {0, 1})
            check(color(d.layers[0], id) == colors[id],
                  "solid to gradation preserves complete latent Color64, including zero-alpha RGB");
        to_texture(d);
        for (int id : {0, 1})
            check(color(d.layers[0], id) == colors[id], "gradation to Texture preserves receiver Color64");
        edit(d, [&](auto& context, auto& a) {
            const auto source = vector_graph_detail::record(a.faces, 1).value;
            context.erase_face(0);
            const int id = context.create_face(0, 1, source);
            check(id == 0, "native Face allocator reuses the released slot");
        });
        check(color(d.layers[0], 0) == 0 && color(d.layers[0], 1) == colors[1],
              "fresh non-solid clone clears Color64 and cannot resurrect the retired slot value");
        edit(d, [](auto& context, auto&) { context.replace_face_solid(1, 0x777788889999aaaall); });
        check(!d.layers[0].runtime_vector_face_colors && color(d.layers[0], 1) == 0x777788889999aaaall,
              "solid replacement stores its color on wire and removes the runtime entry");
    }
}
void typed_history() {
    auto d = fixture();
    to_gradient(d);
    const auto source = d.layers[0];
    vector_paint_history_detail::Budget budget;
    const auto entry = vector_paint_history_detail::Edit::bind(source, VectorBounds{0, 0, 32, 32}, budget);
    auto live = source;
    auto a = decode_vector_paint_archive(live);
    a.faces[1].value.color = 0x800012342345abcdull;
    store_vector_paint_archive(live, a);
    vector_paint_history_detail::Budget replay;
    const auto undo = entry->replay(live, replay);
    check(color(undo.layer, 0) == 0, "partial typed Face copy clears non-solid latent Color64");
    check(color(undo.layer, 1) == 0x800012342345abcdull, "partial replay retains the live outside-window Face color");
    check(color(live, 0) == colors[0] && color(source, 1) == colors[1],
          "typed replay keeps both input owners immutable");
    vector_paint_history_detail::Budget again;
    const auto redo = undo.opposite->replay(undo.layer, again);
    check(color(redo.layer, 0) == 0 && color(redo.layer, 1) == 0x800012342345abcdull,
          "opposite typed replay also distinguishes copied and surviving Face colors");
}
void saves_and_stale() {
    auto d = fixture();
    to_gradient(d);
    const auto wire = d.layers[0].specific;
    const auto saved = encode_cel(d);
    check(color(d.layers[0], 0) == colors[0], "encoding does not discard the live latent color");
    const auto reopened = decode_cel(saved);
    check(reopened.layers[0].specific == wire && color(reopened.layers[0], 0) == 0 &&
              !reopened.layers[0].runtime_vector_face_colors,
          "CEL reopens non-solid Color64 as zero without changing persistent Face bytes");
    auto only_runtime = reopened;
    auto a = decode_vector_paint_archive(only_runtime.layers[0]);
    a.faces[0].value.color = colors[0];
    store_vector_paint_archive(only_runtime.layers[0], a);
    check(encode_cel(only_runtime, SavePolicy::ExactRaw, true) == saved,
          "runtime-only latent state does not invalidate exact raw saving");
    Document doc(d);
    GradationToolSession session(doc, gradient());
    check(session.update({0, 0, 96, 0, 1}).accepted, "live GRAD session captures a material owner");
    a = decode_vector_paint_archive(doc.data.layers[0]);
    a.faces[0].value.color ^= 1;
    store_vector_paint_archive(doc.data.layers[0], a);
    const auto before = modal_detail::frozen(doc.data, {});
    const auto r = session.finish();
    check(r.stale && !r.accepted && !doc.can_undo() && modal_detail::data_same(doc.data, before),
          "map-only source mutation rejects a captured session and preserves the newer state");
    const auto path =
        std::filesystem::temp_directory_path() /
        ("retas-latent-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
    Document live(d);
    live.save(path);
    const auto from_disk = decode_cel(read_file(path));
    std::filesystem::remove(path);
    check(color(live.data.layers[0], 0) == colors[0] && color(from_disk.layers[0], 0) == 0,
          "live Save retains runtime Color64 while reopening the saved file clears it");
}
void clipboard_clones() {
    auto d = fixture();
    to_gradient(d);
    FloatingSelection holder;
    holder.kind = FloatingKind::General;
    holder.layers = std::make_shared<const std::vector<Layer>>(d.layers);
    holder.capture_frame = holder.tight_bounds = {0, 0, 8, 2};
    std::uint64_t bytes{}, work{};
    const auto packet = selection_copy_detail::live(holder, true, bytes, work, {});
    check(color(packet->layers->front(), 0) == 0 && color(d.layers[0], 0) == colors[0],
          "live COPY creates a typed owner with zero latent color and retains its source");
    const auto imported = prepare_plain_paste(d, holder, false);
    check(imported.floating && color(imported.floating->layers->front(), 0) == 0,
          "ordinary foreign import uses the typed owner clone color policy");
    check(color(holder.layers->front(), 0) == colors[0], "foreign import leaves the retained holder immutable");
}
void layer_clone() {
    auto target = fixture();
    to_gradient(target);
    auto donor = fixture();
    to_texture(donor);
    donor.layers[0].common.x = 8;
    stack_detail::append_vector_layer(target.layers[0], donor.layers[0]);
    const auto a = decode_vector_paint_archive(target.layers[0]);
    check(a.faces.size() == 4 && color(target.layers[0], 0) == colors[0] && color(target.layers[0], 1) == colors[1],
          "layer merge preserves existing target latent colors");
    check(a.faces[2].value.color == 0 && a.faces[3].value.color == 0,
          "layer merge constructs new non-solid Faces with zero latent color");
    check(color(donor.layers[0], 0) == colors[0], "layer merge leaves donor runtime color untouched");
}
}  // namespace
int main() {
    try {
        replacement_and_reuse();
        typed_history();
        saves_and_stale();
        clipboard_clones();
        layer_clone();
        std::cout << checks << " Face latent color checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
