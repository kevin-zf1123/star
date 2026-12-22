#include "vector_load_expectations.hpp"
#include "retas/consecutive_fill.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/vector/edit/vector_fill_boundary.hpp"
#include "../src/vector/vector_tool_selection_binding.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace retas;
namespace {
int checks{};
void check(bool yes, const char* message) {
    ++checks;
    if (!yes)
        throw std::runtime_error(message);
}
constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull, green = 0xffff0000ffff0000ull;
void face_refs(Plane& plane, std::initializer_list<int> ids) {
    Writer w;
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
    w.i32(0);
    w.i32(0);
    plane.specific = w.data;
}
DocumentData adjacent(int depth) {
    auto d = make_document(9, 5, depth);
    auto& layer = d.layers[0];
    layer.family = 0x21200000;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = layer.common;
    const std::array<VectorFaceVertex, 6> points{{{0, 0}, {64, 0}, {64, 64}, {0, 64}, {128, 0}, {128, 64}}};
    const std::array<std::array<int, 2>, 7> ends{{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {1, 4}, {4, 5}, {5, 2}}};
    for (int i = 0; i < 6; ++i) {
        a.base.vertices.push_back({i, {points[i].x, points[i].y, {}}, {}});
        a.border.vertices.push_back(i);
    }
    for (int i = 0; i < 7; ++i) {
        const auto [x, y] = ends[i];
        a.base.vertices[x].value.subcurves.push_back(i);
        a.base.vertices[y].value.subcurves.push_back(i);
        a.base.subcurves.push_back({i, {x, y, 999, -999, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, i < 4 ? 0 : 1};
        m.scalars = {std::min(points[x].x, points[y].x),
                     std::min(points[x].y, points[y].y),
                     std::max(points[x].x, points[y].x) + 1,
                     std::max(points[x].y, points[y].y) + 1,
                     0,
                     0,
                     0,
                     0};
        if (i == 1) {
            m.target_kinds = {1, 1};
            m.targets = {1, 0};
        }
        a.base.models.push_back({i, m, {}});
        a.border.models.push_back(i);
    }
    a.regions.push_back({0, {{{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, 0, {0, 0, 65, 65}, {}}, {}, {0}}, {}});
    a.regions.push_back({1, {{{{4, 1}, {5, 1}, {6, 1}, {1, 0}}, 1, {64, 0, 129, 65}, {}}, {}, {1}}, {}});
    a.regions.push_back({2, {{{}, 2, {}, {}}, {0}, {}}, {}});
    a.loops.push_back({0, {{{3, 0}, {2, 0}, {6, 0}, {5, 0}, {4, 0}, {0, 0}}, 2, {0, 0, 129, 65}, {}}, {}});
    a.faces = {{0, {0, 1, blue, 0}, {}}, {1, {1, 1, red, 0}, {}}};
    a.border.regions = {0, 1, 2};
    a.base.high_water = {5, -1, 6, 6, -1, -1};
    a.face_high_water = {0, 2, 1, -1, -1, -1};
    layer.specific = encode_vector_paint_archive(a);
    auto& plane = layer.planes[0];
    plane.family = 0x22100001;
    plane.raster.reset();
    plane.common.width = plane.common.height = plane.common.depth = 0;
    plane.common.resolution = layer.common.resolution * 16;
    face_refs(plane, {0, 1});
    return d;
}
DocumentData diamond(int depth) {
    auto d = adjacent(depth);
    auto a = decode_vector_paint_archive(d.layers[0]);
    const std::array<VectorFaceVertex, 4> points{{{64, 0}, {64, 128}, {32, 64}, {96, 64}}};
    const std::array<std::array<int, 2>, 5> ends{{{0, 1}, {1, 2}, {2, 0}, {0, 3}, {3, 1}}};
    a.base.vertices.clear();
    a.base.subcurves.clear();
    a.base.models.clear();
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0, 1, 2, 3, 4};
    for (int i = 0; i < 4; ++i)
        a.base.vertices.push_back({i, {points[i].x, points[i].y, {}}, {}});
    for (int i = 0; i < 5; ++i) {
        const auto [x, y] = ends[i];
        a.base.vertices[x].value.subcurves.push_back(i);
        a.base.vertices[y].value.subcurves.push_back(i);
        a.base.subcurves.push_back(
            {i, {x, y, (points[x].x + points[y].x) / 2, (points[x].y + points[y].y) / 2, i, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.target_kinds = {0, 1};
        m.targets = {0, i < 3 ? 0 : 1};
        if (i == 0) {
            m.target_kinds = {1, 1};
            m.targets = {1, 0};
        }
        m.scalars = {std::min(points[x].x, points[y].x),
                     std::min(points[x].y, points[y].y),
                     std::max(points[x].x, points[y].x) + 1,
                     std::max(points[x].y, points[y].y) + 1,
                     0,
                     0,
                     0,
                     0};
        a.base.models.push_back({i, m, {}});
    }
    a.regions[0].value.outer = {{{0, 1}, {1, 1}, {2, 1}}, 0, {32, 0, 65, 129}, {}};
    a.regions[1].value.outer = {{{3, 1}, {4, 1}, {0, 0}}, 1, {64, 0, 97, 129}, {}};
    a.loops[0].value = {{{2, 0}, {1, 0}, {4, 0}, {3, 0}}, 2, {32, 0, 97, 129}, {}};
    a.base.high_water = {3, -1, 4, 4, -1, -1};
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
VectorPaintArchive expected_merge(const DocumentData& input) {
    auto a = decode_vector_paint_archive(input.layers[0]);
    a.base.subcurves.erase(std::ranges::find(a.base.subcurves, 1, &VectorPoolRecord<VectorSubcurve>::index));
    a.base.vertices[1].value.subcurves = {0, 4};
    a.base.vertices[2].value.subcurves = {2, 6};
    a.base.subcurves[3].value.model = 0;  // pool position3 now names original SC4
    a.base.subcurves[5].value.model = 2;  // original SC6
    auto& bottom = a.base.models[0].value;
    bottom.subcurves = {0, 4};
    bottom.scalars = {0, 0, 129, 1, 0, 0, 0, 0};
    bottom.targets[1] = 3;
    auto& top = a.base.models[2].value;
    top.subcurves = {6, 2};
    top.scalars = {0, 64, 129, 65, 0, 0, 0, 0};
    top.targets[1] = 3;
    a.base.models[3].value.targets[1] = 3;
    a.base.models[5].value.targets[1] = 3;
    std::erase_if(a.base.models, [](const auto& m) { return m.index == 1 || m.index == 4 || m.index == 6; });
    a.border.models = {0, 2, 3, 5};
    a.loops[0].value.members = {{3, 0}, {2, 0}, {5, 0}, {0, 0}};
    a.regions.erase(a.regions.begin(), a.regions.begin() + 2);
    a.regions.push_back({3, {{{{0, 1}, {5, 1}, {2, 1}, {3, 1}}, 3, {0, 0, 129, 65}, {}}, {}, {2}}, {}});
    a.border.regions = {2, 3};
    a.face_high_water[1] = 3;
    a.faces = {{2, {3, 1, red, -1}, {}}};
    a.face_high_water[2] = 2;
    return a;
}
}  // namespace
int main() {
    try {
        for (int depth : {32, 64}) {
            FillSettings settings;
            settings.active_bucket().include.mode = IncludeFillMode::None;
            auto left = diamond(depth), right = left;
            const auto outside = fill_vector_document(left, {2.4375, 3}, Pixel::rgba8(0, 255, 0), settings),
                       inside = fill_vector_document(right, {2.5625, 3}, Pixel::rgba8(0, 255, 0), settings);
            check(
                outside.handled && inside.handled && !outside.performed && inside.performed,
                "ordinary Bucket preserves distinct raw16 integer seeds within one owner pixel across a diagonal edge");
            auto source = adjacent(depth);
            auto graph = decode_vector_paint_archive(source.layers[0]);
            graph.border.common.resolution = source.layers[0].common.resolution * 16;
            graph.border.common.width = graph.border.common.height = graph.border.common.depth = 0;
            source.layers[0].specific = encode_vector_paint_archive(graph);
            auto packet = prepare_gradation_vector_tool_selection(rectangle_selection({0, 0, 4, 4}),
                                                                  source.layers[0].common, 144);
            std::uint64_t storage{}, work{};
            const auto& native = vector_selection_detail::reserve_vector_tool_selection(packet, storage, work);
            auto cache = native.owner();
            cache.specific = encode_vector_paint_archive(native.archive());
            RegionSelection indicated;
            indicated.state = SelectionLayerState::VectorIndicated;
            indicated.bounds = {0, 0, 9, 5};
            indicated.carrier_size = {9, 5};
            auto bitmap = std::make_shared<BinaryMask>(9, 5);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 9; ++x)
                    bitmap->set(x, y);
            indicated.mask = bitmap;
            indicated.vector_cache = std::make_shared<Layer>(cache);
            auto allowed = source;
            const auto accepted = fill_vector_document(allowed, {2, 2}, Pixel::rgba8(0, 255, 0), settings, indicated);
            check(accepted.handled && accepted.performed &&
                      std::ranges::any_of(decode_vector_paint_archive(allowed.layers[0]).faces,
                                          [](const auto& face) { return face.value.color == green; }),
                  "state4 actual native cache admits and paints its left Region");
            auto limited = source;
            const auto miss = fill_vector_document(limited, {6, 2}, Pixel::rgba8(0, 255, 0), settings, indicated);
            check(
                miss.handled && !miss.performed &&
                    std::ranges::none_of(decode_vector_paint_archive(limited.layers[0]).faces,
                                         [](const auto& face) { return face.value.color == green; }),
                "nonempty state4 candidate miss does not fall back to an unrelated right Region admitted by the bitmap");
            bitmap->clear();
            auto denied = source;
            const auto veto = fill_vector_document(denied, {2, 2}, Pixel::rgba8(0, 255, 0), settings, indicated);
            check(veto.handled && !veto.performed && !veto.storage_changed &&
                      denied.layers[0].specific == source.layers[0].specific,
                  "state4 cached geometry never bypasses actual bitmap point admission");
            bitmap->set(6, 2);
            VectorPaintArchive empty;
            empty.base.high_water.fill(-1);
            empty.face_high_water.fill(-1);
            empty.border.common = cache.planes[0].common;
            cache.specific = encode_vector_paint_archive(empty);
            face_refs(cache.planes[0], {});
            indicated.vector_cache = std::make_shared<Layer>(cache);
            auto fallback = source;
            const auto hit = fill_vector_document(fallback, {6, 2}, Pixel::rgba8(0, 255, 0), settings, indicated);
            check(hit.handled && hit.performed &&
                      std::ranges::any_of(decode_vector_paint_archive(fallback.layers[0]).faces,
                                          [](const auto& face) { return face.value.color == green; }),
                  "valid empty state4 candidate array retains native full-Border fallback");
        }

        for (int depth : {32, 64}) {
            auto vacant = adjacent(depth);
            VectorPaintArchive blank;
            blank.base.high_water.fill(-1);
            blank.face_high_water.fill(-1);
            blank.border.common = vacant.layers[0].planes[0].common;
            vacant.layers[0].specific = encode_vector_paint_archive(blank);
            face_refs(vacant.layers[0].planes[0], {});
            FillSettings settings;
            settings.active_bucket().include.mode = IncludeFillMode::None;
            auto full = full_selection(7, 3);
            full.bounds = {1, 1, 1, 1};
            const auto result = fill_vector_document(vacant, {5, 2}, Pixel::rgba8(0, 255, 0), settings, full);
            const auto graph = decode_vector_paint_archive(vacant.layers[0]);
            int x{}, y{};
            for (const auto& vertex : graph.base.vertices) {
                x = std::max(x, vertex.value.x);
                y = std::max(y, vertex.value.y);
            }
            check(
                result.handled && result.performed && x == 112 && y == 48 &&
                    std::ranges::any_of(graph.faces, [](const auto& face) { return face.value.color == green; }),
                "FullPlane Bucket materializes and fills the physical7x3 carrier rather than stored bounds or9x5 owner extent");
        }
        for (int depth : {32, 64})
            for (unsigned tag : {2u, 4u}) {
                auto source = adjacent(depth);
                auto graph = decode_vector_paint_archive(source.layers[0]);
                graph.faces.pop_back();
                graph.regions[1].value.faces.clear();
                graph.faces[0].value.flags = 0x12340000 | tag;
                graph.faces[0].value.material = 5;
                if (tag == 2) {
                    VectorArchiveGradation material;
                    material.flags = 1;
                    material.stops = {0, 1};
                    material.faces = {0};
                    material.end_x = 128;
                    material.minor_ratio_bits = 0x3f800000;
                    graph.gradations = {{5, encode_vector_gradation(material), {}}};
                    graph.gradnodes = {{0, encode_vector_gradnode({blue, 0, {}}), {}},
                                       {1, encode_vector_gradnode({green, 0x3f800000, {}}), {}}};
                    graph.face_high_water[3] = 1;
                    graph.face_high_water[4] = 5;
                } else {
                    VectorArchiveTexture material;
                    material.flags = 1;
                    material.offscreen = {0, 0, 0, 0};
                    material.faces = {0};
                    material.scale_x_bits = material.scale_y_bits = 0x3f800000;
                    graph.textures = {{5, encode_vector_texture(material), {}}};
                    graph.face_high_water[5] = 5;
                }
                source.layers[0].specific = encode_vector_paint_archive(graph);
                Writer refs;
                refs.i32(1);
                refs.i32(0);
                refs.i32(tag == 2);
                if (tag == 2)
                    refs.i32(5);
                refs.i32(tag == 4);
                if (tag == 4)
                    refs.i32(5);
                source.layers[0].planes[0].specific = refs.data;
                BinaryMask mask(9, 5);
                for (int y = 0; y < 5; ++y)
                    for (int x = 0; x < 9; ++x)
                        mask.set(x, y);
                SpreadFillSettings settings;
                settings.effect_choice = 2;
                Document document(source);
                const auto before = encode_cel(source);
                const auto result = spread_fill_vector_document(document.data, mask, {0, 0, 9, 5}, 0, settings);
                check(result.handled && result.performed && result.storage_changed,
                      "vector Spread copies a non-null material into a fully covered empty Region");
                const auto after = decode_vector_paint_archive(document.data.layers[0]);
                const auto fresh = after.faces.back().index;
                check(after.faces.back().value.flags == (0x12340000 | tag) && after.faces.back().value.material == 5,
                      "vector Spread retains full flags and shares the native material identity");
                const auto backlinks = tag == 2 ? decode_vector_gradation(after.gradations[0].value).faces
                                                : decode_vector_texture(after.textures[0].value).faces;
                check(backlinks == std::vector<std::int32_t>({0, fresh}),
                      "vector Spread appends reciprocal old-plus-new material Face pointers");
                document.commit(source, "Spread", HistorySelection::PreserveCurrent);
                const auto published = encode_cel(document.data);
                document.undo();
                check(encode_cel(document.data) == before, "material Spread Undo restores shared ownership exactly");
                document.redo();
                check(encode_cel(document.data) == published &&
                          encode_cel(decode_cel(published)) ==
                              retas_test::load_expectation::from_document(document.data),
                      "material Spread Redo and CEL reopen retain native typed material graph");
            }
        for (int depth : {32, 64}) {
            auto source = adjacent(depth);
            auto graph = decode_vector_paint_archive(source.layers[0]);
            graph.faces.pop_back();
            graph.regions[1].value.faces.clear();
            source.layers[0].specific = encode_vector_paint_archive(graph);
            face_refs(source.layers[0].planes[0], {0});
            check(capture_vector_spread_fill_face(source, {2, 2}) == 0 &&
                      !capture_vector_spread_fill_face(source, {6, 2}),
                  "vector Spread press captures the first actual Face, empty Region is not a sample");
            BinaryMask mask(9, 5);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 9; ++x)
                    mask.set(x, y);
            SpreadFillSettings settings;
            settings.effect_choice = 1;
            auto data = source;
            auto r = spread_fill_vector_document(data, mask, {0, 0, 9, 5}, 0, settings);
            check(r.handled && !r.performed && !r.storage_changed &&
                      data.layers[0].specific == source.layers[0].specific,
                  "vector Spread threshold compares raw16 saved bounds");
            settings.effect_choice = 2;
            data = source;
            r = spread_fill_vector_document(data, mask, {0, 0, 9, 5}, 0, settings);
            check(r.handled && r.performed && r.storage_changed,
                  "vector Spread accepts a fully covered empty narrow Region");
            auto after = decode_vector_paint_archive(data.layers[0]);
            auto seam = graph;
            seam.base = after.base;
            check(after.faces.size() == 2 && after.regions[1].value.faces.size() == 1 &&
                      after.faces.back().value.color == blue &&
                      encode_vector_paint_archive(seam) == source.layers[0].specific,
                  "vector Spread copies the press Face and preserves every seam without materializing Regions");
            check(encode_cel(decode_cel(encode_cel(data))) == retas_test::load_expectation::from_document(data),
                  "vector Spread publication survives CEL reopen");
            auto clipped = mask;
            clipped.set(6, 2, false);
            data = source;
            r = spread_fill_vector_document(data, clipped, {0, 0, 9, 5}, 0, settings);
            check(r.handled && !r.performed && data.layers[0].specific == source.layers[0].specific,
                  "vector Spread requires full mask containment including interior samples");
            std::stop_source stop;
            stop.request_stop();
            data = source;
            r = spread_fill_vector_document(data, mask, {0, 0, 9, 5}, 0, settings, {}, stop.get_token());
            check(r.cancelled && data.layers[0].specific == source.layers[0].specific,
                  "cancelled vector Spread retains the complete source graph");
        }
        for (int depth : {32, 64}) {
            auto d = adjacent(depth);
            auto a = decode_vector_paint_archive(d.layers[0]);
            a.faces[0].value.color = a.faces[1].value.color = green;
            a.faces.push_back({2, {2, 1, red, 0}, {}});
            a.regions[2].value.faces = {2};
            a.face_high_water[2] = 2;
            d.layers[0].specific = encode_vector_paint_archive(a);
            face_refs(d.layers[0].planes[0], {0, 1, 2});
            const auto before = d.layers[0].specific;
            FillSettings settings;
            settings.active_bucket().fill_separated = 1;
            settings.active_bucket().include.mode = IncludeFillMode::None;
            const auto r = fill_vector_document(d, {-1, -1}, Pixel::rgba8(0, 0, 255), settings);
            check(
                r.handled && !r.performed && !r.storage_changed && d.layers[0].specific == before,
                "separated Bucket repair preserves an unrelated equal-color seam when only the exterior seed is pending");
        }
        for (int depth : {32, 64}) {
            auto source = adjacent(depth);
            auto rows = ConsecutiveFillItem{};
            rows.rows = {{red, 2, 2, 1, 0}};
            ConsecutiveFillRuntime runtime;
            runtime.bucket.active_bucket().include.mode = IncludeFillMode::None;
            Document document(source);
            document.region_selection = rectangle_selection({0, 0, 1, 1});
            const auto selection = document.region_selection;
            const auto before = encode_cel(source);
            const auto result = execute_consecutive_fill(document, rows, runtime);
            if (!result.completed)
                std::cerr << result.error << '\n';
            check(result.completed && result.storage_changed && result.history_recorded,
                  "material-equivalent unoutlined seam runs production materializer");
            const auto expected = expected_merge(source);
            const auto actual = decode_vector_paint_archive(document.data.layers[0]);
            check(document.data.layers[0].specific == encode_vector_paint_archive(expected),
                  "complete primitive graph matches native allocation, contour order, MC merge and sparse H literals");
            check(actual.base.models.size() == 4 && actual.base.subcurves.size() == 6 && actual.regions.size() == 2 &&
                      actual.faces.size() == 1,
                  "seam dissolves with deep model and old Region/Face release");
            check(result.damage.size() == 1 && result.damage[0].local == Rect{0, 0, 4, 4},
                  "caller damage excludes materializer-only destination expansion");
            check(document.region_selection == selection && encode_cel(source) == before,
                  "atomic history retains selection and leaves source untouched");
            const auto after = encode_cel(document.data);
            check(encode_cel(decode_cel(after)) == retas_test::load_expectation::from_document(document.data),
                  "merged native graph reopens without repair");
            document.undo();
            check(encode_cel(document.data) == before && !document.can_undo(),
                  "single Undo restores original seams, pools and materials");
            document.redo();
            check(encode_cel(document.data) == after, "Redo restores complete merged graph");
            rows.rows.push_back({green, 6, 2, 1, 0});
            auto sequential = source;
            const auto sequential_result = apply_consecutive_fill(sequential, rows, runtime);
            auto final = expected;
            final.faces[0].value.color = green;
            check(sequential_result.completed && sequential_result.attempted_rows == 2 &&
                      sequential.layers[0].specific == encode_vector_paint_archive(final),
                  "next BFIL row queries replacement Region identity and live Face chain");
            check(sequential_result.damage[0].local == Rect{0, 0, 8, 4},
                  "later direct write reports replacement saved Region gate");
            rows.rows.resize(1);
            auto retained = source;
            auto profiles = decode_vector_paint_archive(retained.layers[0]);
            profiles.base.models[2].value.crosspoints = {4, 8};
            profiles.base.models[2].value.flags |= 0x30;
            profiles.base.models[6].value.crosspoints = {10, 9};
            profiles.base.models[6].value.flags |= 0x30;
            for (auto id : {4, 8, 9, 10}) {
                VectorCrosspoint cp;
                cp.words[0] = 1;
                cp.words[2] = id == 8 ? 0x3dcccccd : 0x3e4ccccd;
                cp.words[4] = 12;
                cp.words[5] = 64;
                cp.words[12] = 24;
                cp.words[13] = 64;
                profiles.base.crosspoints.push_back({id, cp, {}});
            }
            profiles.base.high_water[4] = 10;
            retained.layers[0].specific = encode_vector_paint_archive(profiles);
            auto retained_expected = expected_merge(retained);
            std::erase_if(retained_expected.base.crosspoints,
                          [](const auto& cp) { return cp.index == 4 || cp.index == 9; });
            for (auto& cp : retained_expected.base.crosspoints)
                cp.value.words[2] = cp.index == 8 ? 0x3dccccd0 : 0x3e4ccccc;
            auto& retained_top =
                std::ranges::find(retained_expected.base.models, 2, &VectorPoolRecord<VectorModelCurve>::index)->value;
            retained_top.crosspoints = {10, 8};
            retained_top.flags = 0x23;
            Document retained_document(retained);
            const auto retained_before = encode_cel(retained);
            const auto retained_result = execute_consecutive_fill(retained_document, rows, runtime);
            check(
                retained_result.completed &&
                    retained_document.data.layers[0].specific == encode_vector_paint_archive(retained_expected),
                "temporary keep reversal clears released old-head flag, transfers CP identity and preserves double F32 complement changes");
            const auto retained_after = encode_cel(retained_document.data);
            retained_document.undo();
            check(encode_cel(retained_document.data) == retained_before, "CP release and reverse bits undo atomically");
            retained_document.redo();
            check(encode_cel(retained_document.data) == retained_after, "CP ownership and sparse H replay exactly");
            auto acute = diamond(depth);
            auto acute_expected = decode_vector_paint_archive(acute.layers[0]);
            acute_expected.base.vertices[0].value.subcurves = {2, 3};
            acute_expected.base.vertices[1].value.subcurves = {1, 4};
            acute_expected.base.models.erase(acute_expected.base.models.begin());
            acute_expected.base.subcurves.erase(acute_expected.base.subcurves.begin());
            acute_expected.border.models = {1, 2, 3, 4};
            for (auto& mc : acute_expected.base.models)
                mc.value.targets[1] = 3;
            acute_expected.regions.erase(acute_expected.regions.begin(), acute_expected.regions.begin() + 2);
            acute_expected.regions.push_back(
                {3, {{{{1, 1}, {2, 1}, {3, 1}, {4, 1}}, 3, {32, 0, 97, 129}, {}}, {}, {2}}, {}});
            acute_expected.border.regions = {2, 3};
            acute_expected.faces = {{2, {3, 1, red, -1}, {}}};
            acute_expected.face_high_water[1] = 3;
            acute_expected.face_high_water[2] = 2;
            auto acute_rows = rows;
            acute_rows.rows = {{red, 3, 4, 1, 0}};
            const auto acute_result = apply_consecutive_fill(acute, acute_rows, runtime);
            check(acute_result.completed && acute.layers[0].specific == encode_vector_paint_archive(acute_expected),
                  "native near-angle radial refinement chooses preceding ray and retains acute MC partitions");
            auto shared_material = source;
            auto shared_graph = decode_vector_paint_archive(shared_material.layers[0]);
            shared_graph.faces.push_back({2, {0, 2, 0, 5}, {}});
            shared_graph.faces.push_back({3, {1, 2, 0, 5}, {}});
            shared_graph.regions[0].value.faces.push_back(2);
            shared_graph.regions[1].value.faces.push_back(3);
            shared_graph.face_high_water[2] = 3;
            VectorArchiveGradation gradient;
            gradient.flags = 1;
            gradient.stops = {7};
            gradient.faces = {2, 3};
            gradient.start_x = 0;
            gradient.start_y = 32;
            gradient.end_x = 128;
            gradient.end_y = 32;
            gradient.minor_ratio_bits = 0x3f800000;
            shared_graph.gradations = {{5, encode_vector_gradation(gradient), {}}};
            shared_graph.gradnodes = {{7, encode_vector_gradnode({red, 0, {}}), {}}};
            shared_graph.face_high_water[3] = 7;
            shared_graph.face_high_water[4] = 5;
            shared_material.layers[0].specific = encode_vector_paint_archive(shared_graph);
            auto sibling = shared_material.layers[0].planes[0];
            Writer sibling_refs;
            sibling_refs.i32(2);
            sibling_refs.i32(2);
            sibling_refs.i32(3);
            sibling_refs.i32(1);
            sibling_refs.i32(5);
            sibling_refs.i32(0);
            sibling.specific = sibling_refs.data;
            shared_material.layers[0].planes.insert(shared_material.layers[0].planes.begin(), sibling);
            auto material_expected = expected_merge(shared_material);
            material_expected.faces = {{4, {3, 1, red, -1}, {}}, {5, {3, 2, 0, 5}, {}}};
            material_expected.face_high_water[2] = 5;
            material_expected.regions.back().value.faces = {4, 5};
            gradient.faces = {5};
            material_expected.gradations[0].value = encode_vector_gradation(gradient);
            Document material_document(shared_material);
            const auto material_before = encode_cel(shared_material);
            const auto material_result = execute_consecutive_fill(material_document, rows, runtime);
            check(material_result.completed &&
                      material_document.data.layers[0].specific == encode_vector_paint_archive(material_expected),
                  "ordered multi-plane Face clone attaches same Grad identity before freeing both original consumers");
            Plane gradient_expected = shared_material.layers[0].planes[0];
            Writer gradient_refs;
            gradient_refs.i32(1);
            gradient_refs.i32(5);
            gradient_refs.i32(1);
            gradient_refs.i32(5);
            gradient_refs.i32(0);
            gradient_expected.specific = gradient_refs.data;
            Plane solid_expected = shared_material.layers[0].planes[1];
            face_refs(solid_expected, {4});
            check(material_document.data.layers[0].planes[0].specific == gradient_expected.specific &&
                      material_document.data.layers[0].planes[1].specific == solid_expected.specific,
                  "materializer publishes exact per-plane Face order and retained shared Grad owner lists");
            const auto material_after = encode_cel(material_document.data);
            material_document.undo();
            check(encode_cel(material_document.data) == material_before,
                  "multi-plane Face and Grad backlink allocation undo exactly");
            material_document.redo();
            check(encode_cel(material_document.data) == material_after &&
                      encode_cel(decode_cel(material_after)) ==
                          retas_test::load_expectation::from_document(material_document.data),
                  "shared material survives Redo and native reopen");
            auto with_hole = source;
            auto hole_graph = decode_vector_paint_archive(with_hole.layers[0]);
            const std::array<VectorFaceVertex, 4> hole_points{{{8, 8}, {24, 8}, {24, 24}, {8, 24}}};
            for (int i = 0; i < 4; ++i) {
                const int id = 6 + i;
                hole_graph.base.vertices.push_back(
                    {id, {hole_points[i].x, hole_points[i].y, {7 + i, 7 + (i + 3) % 4}}, {}});
                hole_graph.border.vertices.push_back(id);
                hole_graph.base.subcurves.push_back({7 + i, {id, 6 + (i + 1) % 4, 0, 0, 7, {}}, {}});
            }
            VectorModelCurve hole_model;
            hole_model.flags = 3;
            hole_model.line = 0;
            hole_model.crosspoints = {-1, -1};
            hole_model.subcurves = {7, 8, 9, 10};
            hole_model.target_kinds = {0, 0};
            hole_model.targets = {1, 2};
            hole_model.scalars = {8, 8, 25, 25, 8, 8, 25, 25};
            hole_graph.base.models.push_back({7, hole_model, {}});
            hole_graph.border.models.push_back(7);
            hole_graph.base.lines.push_back({0, {{{7, 1}}, 0x3f000000, red, {8, 8, 25, 25}}, {}});
            hole_graph.loops.push_back({1, {{{7, 0}}, 0, {8, 8, 25, 25}, {}}, {}});
            hole_graph.loops.push_back({2, {{{7, 1}}, -1, {8, 8, 25, 25}, {}}, {}});
            hole_graph.regions[0].value.holes = {1};
            hole_graph.base.high_water = {9, -1, 10, 7, -1, 0};
            hole_graph.face_high_water[0] = 2;
            with_hole.layers[0].specific = encode_vector_paint_archive(hole_graph);
            auto hole_expected = expected_merge(with_hole);
            hole_expected.border.models.push_back(7);
            hole_expected.regions.back().value.holes = {1};
            hole_expected.loops[1].value.region = 3;
            const auto hole_result = apply_consecutive_fill(with_hole, rows, runtime);
            check(
                hole_result.completed && with_hole.layers[0].specific == encode_vector_paint_archive(hole_expected),
                "unchanged outlined secondary Loop moves intact to replacement Region with original members and caches");
            auto exterior = source;
            auto exterior_graph = decode_vector_paint_archive(exterior.layers[0]);
            exterior_graph.faces.push_back({2, {2, 1, red, 0}, {}});
            exterior_graph.regions[2].value.faces = {2};
            exterior_graph.face_high_water[2] = 2;
            exterior.layers[0].specific = encode_vector_paint_archive(exterior_graph);
            face_refs(exterior.layers[0].planes[0], {0, 1, 2});
            auto exterior_expected = exterior_graph;
            exterior_expected.base.vertices.resize(4);
            exterior_expected.base.vertices[1].value.subcurves = {0, 1};
            exterior_expected.base.vertices[2].value.subcurves = {1, 2};
            exterior_expected.base.models.resize(4);
            exterior_expected.base.subcurves.resize(4);
            for (auto& mc : exterior_expected.base.models) {
                mc.value.target_kinds[0] = 0;
                mc.value.targets[0] = 1;
            }
            exterior_expected.border.vertices = {0, 1, 2, 3};
            exterior_expected.border.models = {0, 1, 2, 3};
            exterior_expected.border.regions = {0, 2};
            exterior_expected.loops = {{1, {{{1, 0}, {0, 0}, {3, 0}, {2, 0}}, 2, {0, 0, 65, 65}, {}}, {}}};
            exterior_expected.face_high_water[0] = 1;
            exterior_expected.regions.erase(exterior_expected.regions.begin() + 1);
            exterior_expected.regions[1].value.holes = {1};
            exterior_expected.faces.erase(exterior_expected.faces.begin() + 1);
            auto exterior_rows = rows;
            exterior_rows.rows = {{green, 8, -1, 1, 0}};
            Document exterior_document(exterior);
            const auto exterior_before = encode_cel(exterior);
            const auto exterior_result = execute_consecutive_fill(exterior_document, exterior_rows, runtime);
            check(
                exterior_result.completed && exterior_result.storage_changed && exterior_result.damage.empty() &&
                    exterior_document.data.layers[0].specific == encode_vector_paint_archive(exterior_expected),
                "existing exterior destination preserves its Face, rebuilds marked hole and frees only the matching adjacent Region");
            const auto exterior_after = encode_cel(exterior_document.data);
            exterior_document.undo();
            check(encode_cel(exterior_document.data) == exterior_before,
                  "existing-destination Loop and orphan Vertex release undo exactly");
            exterior_document.redo();
            check(encode_cel(exterior_document.data) == exterior_after, "exterior Region repair replays atomically");
            auto unequal = source;
            auto a = decode_vector_paint_archive(unequal.layers[0]);
            a.faces[1].value.flags = 0x10001;
            unequal.layers[0].specific = encode_vector_paint_archive(a);
            rows.rows.resize(1);
            const auto dissimilar = apply_consecutive_fill(unequal, rows, runtime);
            a.faces[0].value.color = red;
            check(dissimilar.completed && unequal.layers[0].specific == encode_vector_paint_archive(a),
                  "equal Color64 with different full Face flags does not dissolve seam");
            auto marked = source;
            a = decode_vector_paint_archive(marked.layers[0]);
            a.base.models[1].value.flags |= 0x40;
            marked.layers[0].specific = encode_vector_paint_archive(a);
            check(apply_consecutive_fill(marked, rows, runtime).completed &&
                      decode_vector_paint_archive(marked.layers[0]).base.models.size() == 7,
                  "MC marker0x40 skips common boundary before Face comparison");
        }
        std::cout << "Vector BFIL boundary contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Vector BFIL boundary failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
