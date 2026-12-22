#include "retas/consecutive_fill.hpp"
#include "retas/vector_face_archive.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <iostream>
#include <algorithm>
#include <limits>
#include <stdexcept>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
bool loaded_stable(const Bytes& bytes) {
    const auto loaded = encode_cel(decode_cel(bytes));
    return encode_cel(decode_cel(loaded)) == loaded;
}
std::uint64_t packed(Pixel p) {
    return std::uint64_t(p.r) | (std::uint64_t(p.g) << 16) | (std::uint64_t(p.b) << 32) | (std::uint64_t(p.a) << 48);
}
ConsecutiveFillItem item() {
    ConsecutiveFillItem i;
    i.layers[0].check = 1;
    i.rows.clear();
    return i;
}
ConsecutiveFillRuntime runtime() {
    ConsecutiveFillRuntime r;
    r.bucket.active_bucket().include.mode = IncludeFillMode::None;
    return r;
}
const Pixel red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255),
            black = Pixel::rgba8(0, 0, 0);
DocumentData vector_doc(int depth = 32, bool hole = false) {
    auto data = make_document(8, 8, depth);
    auto& layer = data.layers[0];
    layer.family = 0x21200000;
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = layer.common;
    a.outer_suffix = {0xfa};
    a.core_suffix = {0xfb};
    for (int ring = 0; ring < (hole ? 2 : 1); ++ring) {
        const int first = ring * 4, lo = ring ? 48 : 32, hi = ring ? 80 : 96;
        const VectorBounds box{lo, lo, hi + 1, hi + 1};
        const std::array<VectorFaceVertex, 4> points{{{lo, lo}, {hi, lo}, {hi, hi}, {lo, hi}}};
        for (int v = 0; v < 4; ++v) {
            const int id = first + v;
            a.base.vertices.push_back({id, {points[v].x, points[v].y, {id, first + (v + 3) % 4}}, {0xa1}});
            a.base.subcurves.push_back({id, {id, first + (v + 1) % 4, -123, 456, ring, {}}, {0xa2}});
        }
        VectorModelCurve m;
        m.flags = 3;
        m.line = ring;
        m.subcurves = {first, first + 1, first + 2, first + 3};
        m.target_kinds = {0, 1};
        m.targets = {ring, ring};
        m.crosspoints = {-1, -1};
        m.scalars = {box.left, box.top, box.right, box.bottom, -7, 9, 123, -456};
        a.base.models.push_back({ring, m, {0xa3}});
        a.base.lines.push_back({ring, {{{ring, 1}}, 0x3f000000, packed(black), box}, {0xa4}});
        a.loops.push_back({ring, {{{ring, 0}}, ring ? 0 : -1, box, {0xa5}}, {0xa6}});
        a.regions.push_back({ring,
                             {{{{ring, 1}}, ring, box, {0xa7}},
                              ring   ? std::vector<int>{}
                              : hole ? std::vector<int>{1}
                                     : std::vector<int>{},
                              ring ? std::vector<int>{} : std::vector<int>{-7, 0, 0}},
                             {0xa8}});
        a.border.regions.push_back(ring);
    }
    const int rings = hole ? 2 : 1;
    a.base.high_water = {4 * rings - 1, -1, 4 * rings - 1, rings - 1, -1, rings - 1};
    a.face_high_water = {rings - 1, rings - 1, 0, 0, -1, -1};
    a.faces.push_back({0, {0, 0x12340001, 0x7807560534031201ull, 0}, {0xa9}});
    a.gradnodes.push_back({0, Bytes{0xde, 0xad}, {0xaa}});
    layer.specific = encode_vector_paint_archive(a);
    auto& p = layer.planes[0];
    p.family = 0x22100001;
    p.raster.reset();
    p.common.width = p.common.height = p.common.depth = 0;
    p.common.resolution = 2304;
    Writer refs;
    refs.i32(1);
    refs.i32(0);
    refs.i32(0);
    refs.i32(0);
    refs.u8(0xab);
    p.specific = refs.data;
    return data;
}
void negative_gap_contracts() {
    for (int depth : {32, 64})
        for (int option : {0, 1, 2}) {
            const auto source = vector_doc(depth);
            auto expected = source;
            auto graph = decode_vector_paint_archive(expected.layers[0]);
            graph.faces[0].value.color = packed(green);
            expected.layers[0].specific = encode_vector_paint_archive(graph);
            const auto before = encode_cel(source), wanted = encode_cel(expected);
            auto rt = runtime();
            rt.bucket.active_bucket().fill_separated = 0;
            rt.bucket.active_bucket().close_gap_on = 1;
            rt.bucket.active_bucket().close_gap_distance_px = option == 2 ? -134217728 : -1;
            if (option == 1) {
                rt.bucket.use_mm_for_tools = true;
                rt.bucket.active_bucket().close_gap_distance_mm = -0.01653645833333333;
            }
            ConsecutiveFillItem rows;
            rows.rows = {{packed(green), 3, 3, 1, 0}};
            Document d(source);
            const auto r = execute_consecutive_fill(d, rows, rt);
            check(
                r.handled && r.completed && r.performed && r.storage_changed && r.history_recorded &&
                    r.attempted_rows == 1 && r.changed_pixels == 0 && r.damage.size() == 1 &&
                    r.damage[0].local == Rect{2, 2, 4, 4},
                "negative effective vector gap completes the original Region/color/materializer route with one history");
            check(encode_cel(d.data) == wanted &&
                      d.data.layers[0].runtime_vector_high_water == source.layers[0].runtime_vector_high_water &&
                      loaded_stable(wanted),
                  "negative gap changes only independent Face color, preserving every pool/list/H/tail and reopen");
            d.undo();
            check(encode_cel(d.data) == before, "negative BFIL Undo restores complete original CEL");
            d.redo();
            check(encode_cel(d.data) == wanted, "negative BFIL Redo restores complete expected CEL");
            const auto same = execute_consecutive_fill(d, rows, rt);
            check(same.completed && same.performed && !same.storage_changed && same.history_recorded &&
                      encode_cel(d.data) == wanted,
                  "same-color negative gap still owns native performed/damage/history without a storage delta");
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (unsigned alias : {0x22100001u, 0x22100002u})
                    for (bool dispatch : {false, true}) {
                        auto data = source;
                        data.layers[0].family = family;
                        data.layers[0].planes[0].family = alias;
                        auto wanted_data = expected;
                        wanted_data.layers[0].family = family;
                        wanted_data.layers[0].planes[0].family = alias;
                        const auto filled = dispatch ? fill_document(data, {3.9, 3.1}, green, rt.bucket)
                                                     : fill_vector_document(data, {3.9, 3.1}, green, rt.bucket);
                        check(
                            filled.handled && filled.performed && filled.storage_changed && !filled.changed_pixels &&
                                filled.dirty == Rect{2, 2, 4, 4} && encode_cel(data) == encode_cel(wanted_data),
                            "ordinary Bucket dispatch/direct negative-gap profile preserves complete independent Paint/Select alias CEL");
                        const auto repeated = fill_vector_document(data, {3.9, 3.1}, green, rt.bucket);
                        check(repeated.performed && !repeated.storage_changed &&
                                  encode_cel(data) == encode_cel(wanted_data),
                              "ordinary same-color negative gap retains execution and complete storage");
                    }
            Document failed(source);
            failed.transact("oldRedo", [](DocumentData& q) { q.trailing = {0x73}; }, HistorySelection::PreserveCurrent);
            const auto redo = encode_cel(failed.data);
            failed.undo();
            std::stop_source stop;
            stop.request_stop();
            const auto cancelled = execute_consecutive_fill(failed, rows, rt, stop.get_token());
            check(cancelled.cancelled && !cancelled.history_recorded && encode_cel(failed.data) == before &&
                      failed.can_redo(),
                  "pre-cancelled negative gap keeps source and actual old Redo");
            failed.redo();
            check(encode_cel(failed.data) == redo, "negative-gap cancellation keeps old Redo executable");
        }
    for (bool raster : {false, true}) {
        auto source = raster ? make_document(8, 8) : vector_doc();
        auto rows = item();
        if (!raster)
            rows = ConsecutiveFillItem{};
        rows.rows = {{packed(green), 3, 3, 1, 0}};
        auto rt = runtime();
        rt.bucket.active_bucket().close_gap_on = 1;
        rt.bucket.active_bucket().close_gap_distance_px = raster ? -1 : INT32_MIN;
        Document d(source);
        const auto before = encode_cel(d.data);
        const auto r = execute_consecutive_fill(d, rows, rt);
        check(!r.handled && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
              "active raster negative gap and vector resolved signed overflow remain atomic failures");
    }
}
void vector_fill_contracts() {
    for (int depth : {32, 64}) {
        auto source = vector_doc(depth);
        source.layers[0].common.resolution = 72;
        source.layers[0].planes[0].common.resolution = 1152;
        auto expected = source;
        auto a = decode_vector_paint_archive(expected.layers[0]);
        a.faces[0].value.color = packed(green);
        expected.layers[0].specific = encode_vector_paint_archive(a);
        auto rows = ConsecutiveFillItem{};
        rows.rows = {{packed(green), 3, 3, 1, 0}};
        auto data = source;
        const auto result = apply_consecutive_fill(data, rows, runtime());
        check(result.handled && result.storage_changed && encode_cel(data) == encode_cel(expected),
              "independent owner DPI retains native16 Bucket query and exact Face write");
        data = source;
        const auto direct = fill_vector_document(data, {3, 3}, green, runtime().bucket);
        check(direct.handled && direct.storage_changed && encode_cel(data) == encode_cel(expected),
              "ordinary Bucket admits owner72 with document144 and child1152");
    }
    for (int depth : {32, 64}) {
        auto source = vector_doc(depth);
        BinaryMask mask(8, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                mask.set(x, y);
        CloseFillSettings settings;
        settings.include.mode = IncludeFillMode::None;
        auto result = close_fill_document(source, mask, {0, 0, 8, 8}, green, settings);
        check(result.handled && result.performed && result.storage_changed &&
                  decode_vector_paint_archive(source.layers[0]).faces[0].value.color == packed(green),
              "vector Close Fill admits a wholly contained Region and writes its active Face");
        settings.only_transparent = 1;
        const auto before = encode_cel(source);
        result = close_fill_document(source, mask, {0, 0, 8, 8}, red, settings);
        check(result.handled && !result.performed && !result.storage_changed && encode_cel(source) == before,
              "vector Close Fill OnlyTransparent gates Region face count before direct mutation");
        settings.only_transparent = 0;
        mask.set(3, 3, false);
        result = close_fill_document(source, mask, {0, 0, 8, 8}, red, settings);
        check(result.handled && !result.performed && encode_cel(source) == before,
              "vector Close Fill requires full-region native stencil containment across mask holes");
    }
    for (int depth : {32, 64}) {
        auto data = vector_doc(depth);
        FillSettings settings;
        settings.active_bucket().include.mode = IncludeFillMode::None;
        auto result = fill_document(data, {3.9, 3.1}, green, settings);
        check(result.handled && result.performed && result.storage_changed && !result.changed_pixels &&
                  decode_vector_paint_archive(data.layers[0]).faces[0].value.color == packed(green),
              "ordinary vector Bucket dispatch retains raw16 subpixel seed and direct Face color");
        result = fill_vector_document(data, {3.9, 3.1}, green, settings);
        check(
            result.handled && result.performed && !result.storage_changed && result.dirty == Rect{2, 2, 4, 4},
            "same-color vector Bucket retains native performed and saved Region damage independently of storage change");
        settings.active_bucket().stop_if_leaked = 1;
        result = fill_vector_document(data, {3, 3}, blue, settings);
        check(result.handled && result.performed &&
                  decode_vector_paint_archive(data.layers[0]).faces[0].value.color == packed(blue),
              "vector Bucket does not invent raster leak-stop policy");
        auto before = encode_cel(data);
        std::stop_source stop;
        stop.request_stop();
        result = fill_vector_document(data, {3, 3}, red, settings, {}, stop.get_token());
        check(result.cancelled && !result.performed && !result.storage_changed && encode_cel(data) == before,
              "cancelled ordinary vector Bucket publishes no geometry or Face writes");
        settings.active_bucket().fill_separated = 1;
        settings.active_bucket().close_gap_on = 1;
        settings.active_bucket().close_gap_distance_px = -99;
        settings.active_bucket().include.mode = static_cast<IncludeFillMode>(99);
        result = fill_vector_document(data, {3, 3}, red, settings);
        check(result.handled && result.performed &&
                  decode_vector_paint_archive(data.layers[0]).faces[0].value.color == packed(red),
              "separated vector Bucket bypasses normal gap and Include branches");
        result = fill_vector_document(data, {3, 3}, red, settings);
        check(result.performed && !result.storage_changed,
              "same-color separated Face write retains execution without storage change");
        auto cache = data;
        cache.layers[0].family = 0x20800000;
        cache.layers[0].common.depth = 1;
        result = fill_vector_document(cache, {3, 3}, green, settings);
        check(result.handled && result.performed &&
                  decode_vector_paint_archive(cache.layers[0]).faces[0].value.color == packed(green),
              "Select208 depth1 shares the native vector Paint worker without raster depth gates");
        auto missing = vector_doc(depth);
        auto blank = decode_vector_paint_archive(missing.layers[0]);
        blank.faces.clear();
        blank.regions[0].value.faces.clear();
        blank.face_high_water[2] = -1;
        missing.layers[0].specific = encode_vector_paint_archive(blank);
        Writer empty_refs;
        empty_refs.i32(0);
        empty_refs.i32(0);
        empty_refs.i32(0);
        missing.layers[0].planes[0].specific = empty_refs.data;
        Raster light(8, 8, 32);
        FillReferences references;
        references.light_line = FillReference{&light};
        references.vector_light_lines.push_back({nullptr});
        settings.active_bucket().use_light_line = 1;
        result = fill_vector_document(missing, {3, 3}, green, settings, {}, {}, references);
        check(
            result.handled && result.performed &&
                decode_vector_paint_archive(missing.layers[0]).faces[0].value.color == packed(green),
            "ordinary separated Bucket ignores unreachable raster/vector LightLine source geometry and creates a missing Face");
        for (bool null_gradient : {false, true}) {
            auto material = vector_doc(depth, true);
            auto a = decode_vector_paint_archive(material.layers[0]);
            a.faces[0].value.flags = 2;
            a.faces[0].value.material = null_gradient ? -1 : 0;
            a.faces.push_back({1, {1, 1, packed(blue), 0}, {}});
            a.regions[1].value.faces = {1};
            a.face_high_water[2] = 1;
            if (!null_gradient) {
                VectorArchiveGradation gradient;
                gradient.flags = 1;
                gradient.end_x = 32;
                gradient.faces = {0};
                a.gradations = {{0, encode_vector_gradation(gradient), {}}};
                a.face_high_water[4] = 0;
            }
            material.layers[0].specific = encode_vector_paint_archive(a);
            Writer refs;
            refs.i32(2);
            refs.i32(0);
            refs.i32(1);
            refs.i32(null_gradient ? 0 : 1);
            if (!null_gradient)
                refs.i32(0);
            refs.i32(0);
            material.layers[0].planes[0].specific = refs.data;
            result = fill_vector_document(material, {2.5, 2.5}, red, settings);
            check(
                result.handled && result.performed == null_gradient &&
                    decode_vector_paint_archive(material.layers[0]).faces[1].value.color ==
                        (null_gradient ? packed(red) : packed(blue)),
                "separated gradient descriptor compares nullable payload pointers, never a solid Face dormant scalar");
        }
    }
    for (int depth : {32, 64}) {
        auto source = vector_doc(depth);
        auto& owner = source.layers[0];
        owner.common.x = 10;
        owner.common.y = -4;
        owner.common.flags[0] = 9;
        owner.common.flags[2] = 0;
        owner.planes[0].common.flags = {9, 0, 0, 0, 0};
        owner.planes[0].common.x = 999;
        owner.planes[0].common.opacity_mode = 5;
        const auto before = encode_cel(source), raw = owner.specific;
        auto list = ConsecutiveFillItem{};
        list.rows = {{0x00009abc56781234ull, 13, -1, -7, 91},
                     {0x7807560534031201ull, 13, -1, 1, 0},
                     {packed(green), 14, 0, 1, 0},
                     {0, std::numeric_limits<int>::min(), 0, 0, 0}};
        Document d(source);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        const auto selected = d.region_selection;
        std::size_t banks{}, shifts{};
        auto rt = runtime();
        rt.bucket_provider = [&](std::size_t l) {
            check(l == 0, "vector bank uses actual eligible owner");
            ++banks;
            return runtime().bucket;
        };
        rt.shift_provider = [&](std::size_t l, std::size_t row) {
            check(l == 0 && row == shifts, "vector Shift reads Done rows in native order");
            ++shifts;
            return false;
        };
        const auto result = execute_consecutive_fill(d, list, rt);
        check(result.handled && result.completed && result.history_recorded && result.targets == 1 &&
                  result.attempted_rows == 3 && result.changed_pixels == 0 && result.storage_changed && banks == 1 &&
                  shifts == 3,
              "outlined existing vector rows publish raw material changes without invented raster pixel counts");
        check(result.damage.size() == 1 && result.damage[0].local == Rect{2, 2, 4, 4} &&
                  result.damage[0].document == Rect{12, -2, 4, 4},
              "vector geometric damage FTOLs saved raw edges before translating owner");
        auto expected = decode_vector_paint_archive(source.layers[0]);
        expected.faces[0].value.color = packed(green);
        check(
            d.data.layers[0].specific == encode_vector_paint_archive(expected) &&
                d.data.layers[0].planes[0].specific == source.layers[0].planes[0].specific &&
                source.layers[0].specific == raw,
            "only raw Face color changes: IDs, flags, ordered refs, caches, suffixes, hidden target and source stay exact");
        check(d.region_selection == selected && d.data.current_layer == 0 && d.data.layers[0].current_plane == 0 &&
                  !d.data.layers[0].planes[0].raster,
              "vector BFIL ignores selection and retains active indices without raster publication");
        d.undo();
        check(encode_cel(d.data) == before && !d.can_undo(), "one vector Undo restores complete native graph");
        d.redo();
        check(d.data.layers[0].specific == encode_vector_paint_archive(expected),
              "vector Redo restores exact final material");
        auto same = source;
        list.rows = {{0x7807560534031201ull, 13, -1, 1, 0}};
        const auto noop = apply_consecutive_fill(same, list, runtime());
        check(noop.performed && !noop.storage_changed && noop.changed_pixels == 0 && noop.damage.size() == 1 &&
                  encode_cel(same) == before,
              "same raw vector color still reports native geometric damage and traversal");
        list.rows = {{0x00009abc56781234ull, 13, -1, 1, 0}};
        same = source;
        check(apply_consecutive_fill(same, list, runtime()).storage_changed &&
                  decode_vector_paint_archive(same.layers[0]).faces[0].value.color == list.rows[0].color,
              "vector32 and64 retain all WORDs and alpha0 latent RGB");
        list.rows = {{packed(red), 10, -4, 1, 0}};
        same = source;
        const auto miss = apply_consecutive_fill(same, list, runtime());
        check(miss.handled && miss.completed && miss.attempted_rows == 1 && !miss.storage_changed &&
                  miss.damage.empty() && encode_cel(same) == before,
              "no Region hit completes without Face creation or graph mutation");
        // Saved gates are used at query and dirty publication, never rebuilt.
        auto cached = vector_doc(depth);
        auto a = decode_vector_paint_archive(cached.layers[0]);
        a.regions[0].value.outer.archived_bounds = {0, 0, 17, 17};
        cached.layers[0].specific = encode_vector_paint_archive(a);
        const auto cached_before = encode_cel(cached);
        list.rows = {{packed(red), 3, 3, 1, 0}};
        const auto gated = apply_consecutive_fill(cached, list, runtime());
        check(gated.completed && !gated.storage_changed && encode_cel(cached) == cached_before,
              "noncanonical nonempty saved outer gate can suppress a geometric hit");
        cached = vector_doc(depth);
        a = decode_vector_paint_archive(cached.layers[0]);
        a.base.models[0].value.scalars[1] = 0;
        a.base.models[0].value.scalars[3] = 17;
        cached.layers[0].specific = encode_vector_paint_archive(a);
        list.rows = {{packed(red), 3, 3, 1, 0}};
        check(apply_consecutive_fill(cached, list, runtime()).damage.empty(),
              "saved MC axis gate filters actual original-span ray before classification");
        auto hole = vector_doc(depth, true);
        list.rows = {{packed(red), 2, 2, 1, 0}};
        check(apply_consecutive_fill(hole, list, runtime()).storage_changed,
              "outlined hole region admits a seed outside its hole");
        a = decode_vector_paint_archive(hole.layers[0]);
        a.face_high_water[2] = 7;
        hole.layers[0].specific = encode_vector_paint_archive(a);
        list.rows = {{packed(green), 2, 2, 1, 0}, {packed(red), 4, 4, 1, 0}};
        const auto allocated = apply_consecutive_fill(hole, list, runtime());
        a = decode_vector_paint_archive(hole.layers[0]);
        check(allocated.completed && a.faces.size() == 2 && a.faces[1].index == 1 && a.face_high_water[2] == 1,
              "later hole-interior allocation reconstructs live H rather than trusting noncanonical raw H");
        for (unsigned fault : {0u, 2u, 4u, 5u, 6u, 7u}) {
            auto invalid = vector_doc(depth);
            a = decode_vector_paint_archive(invalid.layers[0]);
            auto options = runtime();
            list.rows = {{packed(red), 3, 3, 1, 0}};
            if (fault == 0) {
                a.base.models[0].value.line = -1;
                a.base.lines.clear();
                a.base.high_water[5] = -1;
                invalid.layers[0].specific = encode_vector_paint_archive(a);
            } else if (fault == 1) {
                a.regions[0].value.outer.archived_bounds = {0, 0, 0, 0};
                invalid.layers[0].specific = encode_vector_paint_archive(a);
            } else if (fault == 2)
                options.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
            else if (fault == 3)
                options.bucket.active_bucket().use_light_line = 1;
            else if (fault == 4) {
                options.bucket.active_bucket().close_gap_on = 1;
                options.bucket.active_bucket().close_gap_distance_px = INT32_MIN;
            } else if (fault == 5)
                invalid.layers[0].planes[0].common.resolution = 144;
            else if (fault == 6) {
                invalid.layers[0].common.resolution = std::numeric_limits<double>::max();
                invalid.layers[0].planes[0].common.resolution = std::numeric_limits<double>::infinity();
            } else {
                Writer refs;
                refs.i32(8193);
                for (int i = 0; i < 8193; ++i)
                    refs.i32(i);
                refs.i32(0);
                refs.i32(0);
                invalid.layers[0].planes[0].specific = refs.data;
            }
            const auto original = modal_detail::frozen(invalid, {});
            Document rejected(invalid);
            const auto result = execute_consecutive_fill(rejected, list, options);
            check(!result.handled && !result.history_recorded && !rejected.can_undo() &&
                      modal_detail::data_same(rejected.data, original),
                  "merge, unbounded gates, Include propagation, Light, gap and metadata reject atomically");
        }
        for (auto gate : {VectorBounds{0, 0, 0, 0}, VectorBounds{96, 96, 32, 32}}) {
            auto exterior = vector_doc(depth);
            auto raw = decode_vector_paint_archive(exterior.layers[0]);
            raw.regions[0].value.outer.archived_bounds = gate;
            exterior.layers[0].specific = encode_vector_paint_archive(raw);
            const auto original = encode_cel(exterior);
            Document d(exterior);
            list.rows = {{packed(red), 0, 0, 1, 0}};
            const auto result = execute_consecutive_fill(d, list, runtime());
            raw.faces[0].value.color = packed(red);
            check(result.completed && result.storage_changed && result.history_recorded && result.damage.empty() &&
                      d.data.layers[0].specific == encode_vector_paint_archive(raw),
                  "empty/inverted exterior outer gate admits off-geometry seed but reports no positive direct dirty");
            const auto final = encode_cel(d.data);
            check(decode_vector_paint_archive(decode_cel(final).layers[0]).faces[0].value.color == packed(red) &&
                      loaded_stable(final),
                  "exterior direct Face and saved gate survive canonical save and reopen");
            d.undo();
            check(encode_cel(d.data) == original, "exterior fill Undo restores all saved gates and raw material");
            d.redo();
            check(encode_cel(d.data) == final, "exterior fill Redo restores exact bytes");
            auto holes = vector_doc(depth, true);
            raw = decode_vector_paint_archive(holes.layers[0]);
            raw.regions[0].value.outer.archived_bounds = gate;
            holes.layers[0].specific = encode_vector_paint_archive(raw);
            list.rows = {{packed(red), 4, 4, 1, 0}};
            check(apply_consecutive_fill(holes, list, runtime()).completed &&
                      decode_vector_paint_archive(holes.layers[0]).faces[0].value.color == 0x7807560534031201ull,
                  "exterior query still excludes saved secondary hole and continues to next Region");
            list.rows = {{packed(red), 0, 0, 1, 0}};
            check(apply_consecutive_fill(holes, list, runtime()).storage_changed &&
                      decode_vector_paint_archive(holes.layers[0]).faces[0].value.color == packed(red),
                  "exterior with hole admits point outside both geometric rings");
        }
        auto empty_outer = vector_doc(depth);
        auto empty_graph = decode_vector_paint_archive(empty_outer.layers[0]);
        empty_graph.regions[0].value.outer.members.clear();
        empty_graph.regions[0].value.outer.archived_bounds = {};
        empty_graph.base.models[0].value.targets[1] = -1;
        empty_graph.base.models[0].value.target_kinds[1] = 0;
        empty_outer.layers[0].specific = encode_vector_paint_archive(empty_graph);
        const auto no_outer_before = encode_cel(empty_outer);
        list.rows = {{packed(red), 3, 3, 1, 0}};
        const auto no_outer = apply_consecutive_fill(empty_outer, list, runtime());
        check(no_outer.completed && !no_outer.storage_changed && no_outer.damage.empty() &&
                  encode_cel(empty_outer) == no_outer_before,
              "empty embedded outer membership suppresses direct write independently of exterior seed admission");
        for (bool line : {false, true}) {
            auto fallback = vector_doc(depth);
            auto options = runtime();
            if (line)
                options.bucket.active_bucket().use_light_line = 1;
            else
                options.bucket.active_bucket().use_light_color = 1;
            check(apply_consecutive_fill(fallback, list, options).storage_changed &&
                      decode_vector_paint_archive(fallback.layers[0]).faces[0].value.color == packed(red),
                  "flag-on missing actual Light pointer/sample uses native ordinary fallback");
        }
        Raster absent_color(8, 8, 64), precise_color(8, 8, 64), opaque_color(8, 8, 64);
        absent_color.set_pixel(3, 3, {65535, 0, 0, 0});
        precise_color.set_pixel(3, 3, {0x1201, 0x3403, 0x5605, 1});
        opaque_color.set_pixel(3, 3, green);
        auto sampled = vector_doc(depth);
        auto options = runtime();
        options.bucket.active_bucket().use_light_color = 1;
        options.references_provider = [&](std::size_t) {
            return ConsecutiveFillReferences{{}, {{&absent_color}, {&precise_color}, {&opaque_color}}};
        };
        list.rows = {{packed(red), 3, 3, 1, 0}};
        auto sample_expected = decode_vector_paint_archive(sampled.layers[0]);
        sample_expected.faces[0].value.color = 0x0001560534031201ull;
        check(
            apply_consecutive_fill(sampled, list, options).completed &&
                sampled.layers[0].specific == encode_vector_paint_archive(sample_expected),
            "vector LightColor skips latent alpha0, accepts first alphaWORD1 and preserves every WORD before target depth conversion");
        sampled = vector_doc(depth);
        options.references_provider = [&](std::size_t) { return ConsecutiveFillReferences{{}, {{&absent_color}}}; };
        sample_expected = decode_vector_paint_archive(sampled.layers[0]);
        sample_expected.faces[0].value.color = packed(red);
        check(apply_consecutive_fill(sampled, list, options).completed &&
                  sampled.layers[0].specific == encode_vector_paint_archive(sample_expected),
              "vector LightColor with actual references but no successful sample retains original row Color64");
        sampled = vector_doc(depth);
        options = runtime();
        options.bucket.active_bucket().use_light_line = 1;
        options.references_provider = [&](std::size_t) {
            return ConsecutiveFillReferences{FillReference{&opaque_color}, {}};
        };
        check(apply_consecutive_fill(sampled, list, options).completed &&
                  sampled.layers[0].specific == encode_vector_paint_archive(sample_expected),
              "actual LightLine pointer is unconsumed when seed Region already has a Face chain");
        sampled = vector_doc(depth);
        auto unpainted = decode_vector_paint_archive(sampled.layers[0]);
        unpainted.faces.clear();
        unpainted.regions[0].value.faces.clear();
        unpainted.face_high_water[2] = -1;
        sampled.layers[0].specific = encode_vector_paint_archive(unpainted);
        Writer empty_paint;
        empty_paint.i32(0);
        empty_paint.i32(0);
        empty_paint.i32(0);
        sampled.layers[0].planes[0].specific = empty_paint.data;
        const auto unpainted_before = encode_cel(sampled);
        Document unpainted_document(sampled);
        check(
            !execute_consecutive_fill(unpainted_document, list, options).handled && !unpainted_document.can_undo() &&
                encode_cel(unpainted_document.data) == unpainted_before,
            "unclosed actual LightLine source-copy branch rejects atomically rather than pretending geometry was copied");
        auto axis_gate = vector_doc(depth);
        auto axis_graph = decode_vector_paint_archive(axis_gate.layers[0]);
        axis_graph.base.models[0].value.scalars[0] = 100;
        axis_graph.base.models[0].value.scalars[2] = -100;
        axis_gate.layers[0].specific = encode_vector_paint_archive(axis_graph);
        list.rows = {{packed(red), 3, 3, 1, 0}};
        check(apply_consecutive_fill(axis_gate, list, runtime()).storage_changed,
              "horizontal native MC axis gate ignores inactive inverted X bounds");
        auto empty_gate = vector_doc(depth);
        axis_graph = decode_vector_paint_archive(empty_gate.layers[0]);
        axis_graph.base.models[0].value.scalars[1] = axis_graph.base.models[0].value.scalars[3] = 0;
        empty_gate.layers[0].specific = encode_vector_paint_archive(axis_graph);
        const auto empty_gate_before = encode_cel(empty_gate);
        check(apply_consecutive_fill(empty_gate, list, runtime()).completed &&
                  encode_cel(empty_gate) == empty_gate_before,
              "empty consumed MC axis gate filters the query without a global geometry rejection");
        Document cancelled(vector_doc(depth));
        std::stop_source stop;
        rt = runtime();
        rt.shift_provider = [&](std::size_t, std::size_t) {
            stop.request_stop();
            return false;
        };
        list.rows = {{packed(red), 3, 3, 1, 0}};
        const auto cancel_before = encode_cel(cancelled.data);
        check(execute_consecutive_fill(cancelled, list, rt, stop.get_token()).cancelled && !cancelled.can_undo() &&
                  encode_cel(cancelled.data) == cancel_before,
              "vector Shift cancellation discards candidate and history");
        Document stale(vector_doc(depth));
        rt = runtime();
        rt.shift_provider = [&](std::size_t, std::size_t) {
            stale.data.layers[0].common.name = {0xc1};
            return false;
        };
        check(execute_consecutive_fill(stale, list, rt).stale && !stale.can_undo() &&
                  decode_vector_paint_archive(stale.data.layers[0]).faces[0].value.color == 0x7807560534031201ull &&
                  stale.data.layers[0].common.name == Bytes{0xc1},
              "vector provider reentry preserves external edit and rejects all Face publication");
        auto shifted = vector_doc(depth);
        rt = runtime();
        rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
        rt.shift_provider = [](std::size_t, std::size_t) { return true; };
        check(apply_consecutive_fill(shifted, list, rt).storage_changed,
              "vector Shift forces per-row IncludeNone without rewriting bank");
        auto except = vector_doc(depth);
        rt = runtime();
        rt.bucket.active_bucket().include.mode = IncludeFillMode::ExceptSpecifiedColors;
        rt.bucket.active_bucket().include.enabled.fill(1);
        rt.bucket.active_bucket().color_margin = -99;
        rt.bucket.active_bucket().close_gap_on = 1;
        rt.bucket.active_bucket().close_gap_distance_px = 0;
        check(
            apply_consecutive_fill(except, list, rt).storage_changed,
            "vector Include2 uses native no-propagation path with no protected-color barrier and accepts effective gap0");
        auto ordered = vector_doc(depth);
        a = decode_vector_paint_archive(ordered.layers[0]);
        a.faces.push_back({1, {0, 0x43210001, packed(blue), 0}, {0xcd}});
        a.face_high_water[2] = 1;
        a.regions[0].value.faces = {-7, 1, 0, 1};
        ordered.layers[0].specific = encode_vector_paint_archive(a);
        Writer refs;
        refs.i32(2);
        refs.i32(0);
        refs.i32(1);
        refs.i32(0);
        refs.i32(0);
        ordered.layers[0].planes[0].specific = refs.data;
        check(apply_consecutive_fill(ordered, list, runtime()).storage_changed,
              "ordered Region Face lookup retains duplicate nodes and safely skips nullable IDs under modern policy");
        a = decode_vector_paint_archive(ordered.layers[0]);
        check(a.faces[0].value.color == 0x7807560534031201ull && a.faces[1].value.color == packed(red) &&
                  a.faces[1].value.flags == 0x43210001,
              "Region first selected Face wins independently of pool ID and plane-list order, retaining full flags");
        auto material = vector_doc(depth);
        a = decode_vector_paint_archive(material.layers[0]);
        a.gradations.push_back({0, Bytes{0xde, 0xad}, {0xbe}});
        a.face_high_water[4] = 0;
        material.layers[0].specific = encode_vector_paint_archive(a);
        check(apply_consecutive_fill(material, list, runtime()).completed &&
                  decode_vector_paint_archive(material.layers[0]).gradations[0].value == Bytes({0xde, 0xad, 0xbe}),
              "inactive opaque material leaves remain untouched while a solid Face is recolored");
    }
}
DocumentData vector_blank(int depth) {
    auto data = vector_doc(depth);
    auto& layer = data.layers[0];
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common = layer.common;
    VectorArchiveRegion r;
    r.outer.region = 0;
    a.regions = {{0, r, {}}};
    a.border.regions = {0};
    a.face_high_water[1] = 0;
    layer.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(0);
    w.i32(0);
    w.i32(0);
    layer.planes[0].specific = w.data;
    return data;
}
DocumentData vector_light_source(int depth, int low = 32, int high = 96) {
    auto data = vector_doc(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.outer_suffix.clear();
    a.core_suffix.clear();
    a.base.lines.clear();
    a.base.high_water[5] = -1;
    a.gradnodes.clear();
    a.face_high_water[3] = -1;
    a.loops.clear();
    a.face_high_water[0] = -1;
    a.base.models[0].value.line = -1;
    a.base.models[0].value.targets = {-1, 0};
    a.base.models[0].value.target_kinds = {0, 1};
    a.regions[0].value.faces = {0};
    const VectorBounds b{low, low, high + 1, high + 1};
    const std::array<VectorFaceVertex, 4> points{{{low, low}, {high, low}, {high, high}, {low, high}}};
    a.border.vertices = {0, 1, 2, 3};
    a.border.models = {0};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices[i].value.x = points[i].x;
        a.base.vertices[i].value.y = points[i].y;
        a.base.vertices[i].suffix.clear();
        a.base.subcurves[i].suffix.clear();
    }
    a.base.models[0].suffix.clear();
    a.base.models[0].value.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
    a.regions[0].value.outer.archived_bounds = b;
    a.regions[0].value.outer.suffix.clear();
    a.regions[0].suffix.clear();
    a.faces[0].value = {0, 1, packed(blue), -1};
    a.faces[0].suffix.clear();
    l.specific = encode_vector_paint_archive(a);
    return data;
}
DocumentData vector_open_gap(int depth) {
    auto data = vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<VectorFaceVertex, 4> p{{{0, 0}, {64, 0}, {64, 64}, {0, 8}}};
    for (int i = 0; i < 4; ++i) {
        std::vector<int> adjacent;
        if (i > 0)
            adjacent.push_back(i - 1);
        if (i < 3)
            adjacent.push_back(i);
        a.base.vertices.push_back({i, {p[i].x, p[i].y, adjacent}, {}});
        a.border.vertices.push_back(i);
    }
    for (int i = 0; i < 3; ++i)
        a.base.subcurves.push_back({i, {i, i + 1, (p[i].x + p[i + 1].x) / 2, (p[i].y + p[i + 1].y) / 2, 0, {}}, {}});
    VectorModelCurve m;
    m.flags = 3;
    m.line = -1;
    m.targets = {0, 0};
    m.target_kinds = {0, 0};
    m.crosspoints = {-1, -1};
    m.subcurves = {0, 1, 2};
    m.scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    a.base.models = {{0, m, {}}};
    a.border.models = {0};
    a.loops = {{0, {{{0, 1}, {0, 0}}, 0, {0, 0, 65, 65}, {}}, {}}};
    a.regions[0].value.holes = {0};
    a.regions[0].value.faces = {0};
    a.faces = {{0, {0, 1, packed(red), -1}, {}}};
    a.base.high_water = {3, -1, 2, 0, -1, -1};
    a.face_high_water = {0, 0, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
DocumentData vector_gap_rods(int depth) {
    auto data = vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    const std::array<std::pair<VectorFaceVertex, VectorFaceVertex>, 2> rods{
        {{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}}};
    for (int i = 0; i < 2; ++i) {
        auto [p, q] = rods[i];
        for (auto [id, v] : {std::pair{i * 2, p}, std::pair{i * 2 + 1, q}}) {
            a.base.vertices.push_back({id, {v.x, v.y, {i}}, {}});
            a.border.vertices.push_back(id);
        }
        a.base.subcurves.push_back({i, {i * 2, i * 2 + 1, (p.x + q.x) / 2, (p.y + q.y) / 2, i, {}}, {}});
        const VectorBounds b{std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x) + 1, std::max(p.y, q.y) + 1};
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {i, i};
        m.target_kinds = {0, 0};
        m.crosspoints = {-1, -1};
        m.subcurves = {i};
        m.scalars = {b.left, b.top, b.right, b.bottom, 0, 0, 0, 0};
        a.base.models.push_back({i, m, {}});
        a.border.models.push_back(i);
        a.loops.push_back({i, {{{i, 1}, {i, 0}}, 0, b, {}}, {}});
        a.regions[0].value.holes.push_back(i);
    }
    a.base.high_water = {3, -1, 1, 1, -1, -1};
    a.face_high_water[0] = 1;
    l.specific = encode_vector_paint_archive(a);
    return data;
}
void negative_gap_pending() {
    for (int depth : {32, 64}) {
        const auto source = vector_gap_rods(depth);
        Document d(source);
        const auto before = encode_cel(source);
        ConsecutiveFillItem rows;
        rows.rows = {{packed(green), 5, 5, 1, 0}};
        auto rt = runtime();
        rt.bucket.active_bucket().close_gap_on = 1;
        rt.bucket.active_bucket().close_gap_distance_px = -1;
        const auto r = execute_consecutive_fill(d, rows, rt);
        const auto a = decode_vector_paint_archive(d.data.layers[0]);
        check(r.completed && r.history_recorded && r.storage_changed && r.performed && r.damage.empty() &&
                  a.base.vertices.empty() && a.base.subcurves.empty() && a.base.models.empty() && a.loops.empty() &&
                  a.faces.empty() && a.regions.size() == 1 && a.regions[0].value.holes.empty(),
              "negative gap creates no connector but still materializes every pending unpainted rod/hole");
        const auto after = encode_cel(d.data);
        check(loaded_stable(after), "negative-gap materializer-only result reopens exactly");
        d.undo();
        check(encode_cel(d.data) == before, "negative-gap materializer-only Undo restores all original rods");
        d.redo();
        check(encode_cel(d.data) == after, "negative-gap materializer-only Redo restores completed result");
    }
}
DocumentData vector_light_expected(int depth, std::uint64_t color, int low = 32, int high = 96) {
    auto data = vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    const VectorBounds box{low, low, high + 1, high + 1};
    const std::array<VectorFaceVertex, 4> p{{{low, low}, {high, low}, {high, high}, {low, high}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices.push_back({i, {p[i].x, p[i].y, i ? std::vector<int>{i - 1, i} : std::vector<int>{0, 3}}, {}});
        a.border.vertices.push_back(i);
        a.base.subcurves.push_back(
            {i, {i, (i + 1) % 4, (p[i].x + p[(i + 1) % 4].x) / 2, (p[i].y + p[(i + 1) % 4].y) / 2, 0, {}}, {}});
    }
    VectorModelCurve m;
    m.flags = 3;
    m.line = -1;
    m.targets = {0, 1};
    m.target_kinds = {0, 1};
    m.crosspoints = {-1, -1};
    m.subcurves = {0, 1, 2, 3};
    m.scalars = {low, low, high + 1, high + 1, 0, 0, 0, 0};
    a.base.models = {{0, m, {}}};
    a.border.models = {0};
    a.regions[0].value.holes = {0};
    a.regions.push_back({1, {{{{0, 1}}, 1, box, {}}, {}, {0}}, {}});
    a.border.regions = {0, 1};
    a.loops = {{0, {{{0, 0}}, 0, box, {}}, {}}};
    a.faces = {{0, {1, 1, color, 0}, {}}};
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
DocumentData vector_gap_expected(int depth, std::uint64_t color) {
    auto data = vector_blank(depth);
    auto& l = data.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.base.vertices = {{1, {64, 0, {1, 3}}, {}}, {2, {64, 64, {1, 2}}, {}}, {3, {0, 8, {2, 3}}, {}}};
    a.border.vertices = {1, 2, 3};
    a.base.subcurves = {{1, {1, 2, 64, 32, 0, {}}, {}}, {2, {2, 3, 32, 36, 0, {}}, {}}, {3, {3, 1, 32, 0, 1, {}}, {}}};
    VectorModelCurve first;
    first.flags = 3;
    first.line = -1;
    first.targets = {2, 2};
    first.target_kinds = {0, 1};
    first.crosspoints = {-1, -1};
    first.subcurves = {1, 2};
    first.scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    auto second = first;
    second.subcurves = {3};
    second.scalars = {0, 0, 65, 9, 0, 0, 0, 0};
    a.base.models = {{0, first, {}}, {1, second, {}}};
    a.border.models = {0, 1};
    a.regions[0].value.holes = {2};
    a.regions.push_back({2, {{{{1, 1}, {0, 1}}, 2, {0, 0, 65, 65}, {}}, {}, {0}}, {}});
    a.border.regions = {0, 2};
    a.loops = {{2, {{{1, 0}, {0, 0}}, 0, {0, 0, 65, 65}, {}}, {}}};
    a.faces = {{0, {2, 1, color, 0}, {}}};
    a.base.high_water = {5, -1, 3, 1, -1, -1};
    a.face_high_water = {2, 2, 0, -1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    Writer w;
    w.i32(1);
    w.i32(0);
    w.i32(0);
    w.i32(0);
    l.planes[0].specific = w.data;
    return data;
}
void vector_light_companions() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21210001u, 0x21220001u}) {
            auto source = vector_light_source(depth);
            auto& owner = source.layers[0];
            auto a = decode_vector_paint_archive(owner);
            a.base.vertices.push_back({10, {160, 160, {10}}, {}});
            a.base.vertices.push_back({11, {192, 160, {10}}, {}});
            a.base.subcurves.push_back({10, {10, 11, 176, 160, 10, {}}, {}});
            VectorModelCurve m;
            m.flags = 3;
            m.line = 10;
            m.targets = {-1, -1};
            m.crosspoints = {-1, -1};
            m.subcurves = {10};
            m.scalars = {160, 160, 193, 161, 152, 152, 201, 169};
            a.base.models.push_back({10, m, {}});
            a.base.lines.push_back({10, {{{10, 1}}, 0x41000000, packed(red), {152, 152, 201, 169}}, {}});
            a.base.high_water[0] = 11;
            a.base.high_water[2] = a.base.high_water[3] = a.base.high_water[5] = 10;
            owner.specific = encode_vector_paint_archive(a);
            Plane vert;
            vert.family = alias;
            vert.common = owner.planes[0].common;
            Writer topology, lines, wire;
            topology.i32(2);
            topology.i32(10);
            topology.i32(11);
            topology.i32(1);
            topology.i32(10);
            lines.i32(1);
            lines.i32(10);
            wire.section(topology.data);
            wire.section(lines.data);
            vert.specific = wire.data;
            owner.planes.push_back(vert);
            auto raster = make_document(8, 8, depth).layers[0].planes[0];
            raster.raster->set_pixel(3, 3, red);
            owner.planes.push_back(raster);
            const auto source_wire = encode_cel(source);
            auto rt = runtime();
            rt.bucket.active_bucket().use_light_line = 1;
            rt.references_provider = [&](std::size_t) {
                ConsecutiveFillReferences refs;
                refs.vector_light_lines = {{&source.layers[0], {}, true}};
                return refs;
            };
            ConsecutiveFillItem rows;
            rows.rows = {{packed(green), 3, 3, 1, 0}};
            Document doc(vector_blank(depth));
            const auto result = execute_consecutive_fill(doc, rows, rt);
            if (!result.handled)
                throw std::runtime_error(result.error);
            const auto wanted = encode_cel(vector_light_expected(depth, packed(green)));
            check(result.completed && result.history_recorded && encode_cel(doc.data) == wanted,
                  "BFIL copies only Border geometry from Paint with independent nonempty Vert and raster siblings");
            check(encode_cel(source) == source_wire,
                  "BFIL keeps all borrowed mixed source geometry and pixels unchanged");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(vector_blank(depth)),
                  "BFIL mixed-source Undo restores original target");
            doc.redo();
            check(encode_cel(doc.data) == wanted, "BFIL mixed-source Redo restores independent complete target");
        }
}
void vector_prepass_contracts() {
    for (int depth : {32, 64}) {
        auto source = vector_light_source(depth);
        const auto source_before = encode_cel(source);
        auto target = vector_blank(depth);
        ConsecutiveFillItem rows;
        rows.rows = {{0x123456789abcdeffull, 3, 3, 1, 0}};
        auto rt = runtime();
        rt.bucket.active_bucket().use_light_line = 1;
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&source.layers[0], {}, true}};
            return refs;
        };
        Document d(target);
        const auto before = encode_cel(d.data);
        const auto filled = execute_consecutive_fill(d, rows, rt);
        if (!filled.handled)
            throw std::runtime_error("public LightLine: " + filled.error);
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        check(filled.completed && filled.history_recorded && filled.storage_changed && filled.changed_pixels == 0 &&
                  filled.damage.size() == 1,
              "public LightLine performs actual geometry copy and one compound vector history");
        check(a.base.models.size() == 1 && a.base.subcurves.size() == 4 && a.base.lines.empty() &&
                  a.regions.size() == 2 && a.loops.size() == 1,
              "LightLine empty plane map copies native geometry and missing-side exterior, without source LC/material");
        check(a.faces.size() == 1 && a.faces[0].value.color == rows.rows[0].color && a.faces[0].value.flags == 1,
              "LightLine newly bounded target gets exact raw row Color64");
        check(encode_cel(d.data) == encode_cel(vector_light_expected(depth, rows.rows[0].color)),
              "public LightLine complete CEL matches independent pool/side/cache/allocator/list literal");
        check(a.regions[0].value.outer.members.empty() && a.regions[0].value.holes == std::vector<int>{0} &&
                  a.regions[1].value.outer.members.size() == 1,
              "LightLine retained exterior owns copied reverse boundary and fresh positive Region");
        check(encode_cel(source) == source_before, "LightLine borrowed source is immutable");
        check(!d.data.has_unrendered_content() && d.data.composite_pixel(3, 3).a != 0,
              "actual copied LightLine Face reaches Document Paint output consumer");
        const auto after = encode_cel(d.data);
        check(loaded_stable(after), "LightLine copied geometry and Face survive actual CEL reopen");
        d.undo();
        check(encode_cel(d.data) == before, "LightLine Undo restores empty target topology");
        d.redo();
        check(encode_cel(d.data) == after, "LightLine Redo restores exact all-pool archive");
        // Two physical sources both run. The nested second contour wins the
        // post-generation LAST-hit query; its inherited source Face is skipped.
        auto inner = vector_light_source(depth, 48, 80);
        target = vector_blank(depth);
        rows.rows[0].x = rows.rows[0].y = 4;
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&source.layers[0], {}, true}, {&inner.layers[0], {}, true}};
            return refs;
        };
        const auto nested = apply_consecutive_fill(target, rows, rt);
        if (!nested.handled)
            throw std::runtime_error("nested LightLine: " + nested.error);
        a = decode_vector_paint_archive(target.layers[0]);
        check(
            a.base.models.size() == 1 && a.base.models[0].index == 1 && a.base.vertices[0].index == 4 &&
                a.regions.size() == 2 && a.loops.size() == 1 && a.faces.size() == 1,
            "all ordered LightLine sources allocate before final pending materializer dissolves equal unpainted outer boundary");
        const auto face = a.faces[0].value;
        const auto winner = std::ranges::find(a.regions, face.region, &VectorPoolRecord<VectorArchiveRegion>::index);
        check(winner != a.regions.end() && winner->value.outer.archived_bounds == VectorBounds{48, 48, 81, 81} &&
                  face.color == rows.rows[0].color,
              "post-copy last target Region hit selects second nested contour");
        target = vector_blank(depth);
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&inner.layers[0], {}, true}, {&source.layers[0], {}, true}};
            return refs;
        };
        const auto reverse_order = apply_consecutive_fill(target, rows, rt);
        if (!reverse_order.handled)
            throw std::runtime_error("reverse source order: " + reverse_order.error);
        a = decode_vector_paint_archive(target.layers[0]);
        check(
            a.border.regions == std::vector<int>({0, 1}) && a.base.models.size() == 1 && a.base.models[0].index == 0 &&
                a.base.vertices[0].index == 0 &&
                a.regions[1].value.outer.archived_bounds == VectorBounds{48, 48, 81, 81} && a.faces.size() == 1 &&
                a.faces[0].value.region == 1,
            "reverse source order still colors inner: later outer excludes seed through moved inner hole before LAST-hit query");
        auto reverse_expected = vector_light_expected(depth, rows.rows[0].color, 48, 80);
        auto reverse_graph = decode_vector_paint_archive(reverse_expected.layers[0]);
        reverse_graph.base.high_water[0] = reverse_graph.base.high_water[2] = 7;
        reverse_expected.layers[0].specific = encode_vector_paint_archive(reverse_graph);
        check(encode_cel(target) == encode_cel(reverse_expected),
              "reverse ordered sources full CEL retains first inner geometry and released outer allocator H");
        auto overlap = source;
        auto source_a = decode_vector_paint_archive(overlap.layers[0]);
        const auto source_b = decode_vector_paint_archive(inner.layers[0]);
        for (auto record : source_b.base.vertices) {
            record.index += 4;
            for (auto& id : record.value.subcurves)
                id += 4;
            source_a.base.vertices.push_back(record);
            source_a.border.vertices.push_back(record.index);
        }
        for (auto record : source_b.base.subcurves) {
            record.index += 4;
            record.value.vertex_a += 4;
            record.value.vertex_b += 4;
            record.value.model = 1;
            source_a.base.subcurves.push_back(record);
        }
        auto model = source_b.base.models[0];
        model.index = 1;
        model.value.targets[1] = 1;
        for (auto& id : model.value.subcurves)
            id += 4;
        source_a.base.models.push_back(model);
        source_a.border.models.push_back(1);
        auto region = source_b.regions[0];
        region.index = 1;
        region.value.outer.region = 1;
        region.value.outer.members = {{1, 1}};
        region.value.faces = {1};
        source_a.regions.push_back(region);
        source_a.border.regions.push_back(1);
        source_a.faces.push_back({1, {1, 1, packed(blue), -1}, {}});
        source_a.base.high_water[0] = source_a.base.high_water[2] = 7;
        source_a.base.high_water[3] = 1;
        source_a.face_high_water[1] = source_a.face_high_water[2] = 1;
        overlap.layers[0].specific = encode_vector_paint_archive(source_a);
        Writer overlap_refs;
        overlap_refs.i32(2);
        overlap_refs.i32(0);
        overlap_refs.i32(1);
        overlap_refs.i32(0);
        overlap_refs.i32(0);
        overlap.layers[0].planes[0].specific = overlap_refs.data;
        target = vector_blank(depth);
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&overlap.layers[0], {}, true}};
            return refs;
        };
        const auto first_source = apply_consecutive_fill(target, rows, rt);
        if (!first_source.handled)
            throw std::runtime_error("source first-hit: " + first_source.error);
        a = decode_vector_paint_archive(target.layers[0]);
        check(a.base.models.size() == 1 && a.regions[1].value.outer.archived_bounds == VectorBounds{32, 32, 97, 97},
              "each LightLine source chooses FIRST matching Region independently of generated target LAST-hit rule");
        target = vector_blank(depth);
        rows.rows[0].x = rows.rows[0].y = 3;
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&source.layers[0], {-16, 0}, true}};
            return refs;
        };
        const auto translated = apply_consecutive_fill(target, rows, rt);
        check(translated.completed, "prepared raw LightLine translation reaches actual consumer");
        a = decode_vector_paint_archive(target.layers[0]);
        check(a.regions[1].value.outer.archived_bounds == VectorBounds{16, 32, 81, 97} &&
                  a.base.vertices[0].value.x == 16,
              "LightLine translation is applied once in raw geometry and saved bounds");
        target = vector_blank(depth);
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{nullptr, {}, false}};
            return refs;
        };
        const auto unchanged = encode_cel(target);
        check(apply_consecutive_fill(target, rows, rt).completed && encode_cel(target) == unchanged,
              "disabled actual vector reference follows ordinary exterior write gate without touching source");
        auto wrong = source;
        wrong.layers[0].planes[0].family = 0x21220001;
        rt.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&wrong.layers[0], {}, true}};
            return refs;
        };
        check(!apply_consecutive_fill(target, rows, rt).handled && encode_cel(target) == unchanged,
              "unconverted VertexLine source rejects atomically rather than synthesizing Border topology");
        auto gap_data = vector_open_gap(depth);
        const auto gap_before = encode_cel(gap_data);
        check(
            !gap_data.has_unrendered_content() && gap_data.composite_pixel(2, 1) == Pixel{} &&
                encode_cel(gap_data) == gap_before,
            "original codec-valid open rod under canonical empty-outer red Face is admitted native no-op and preserves full CEL");
        for (int yy = 0; yy < 8; ++yy)
            for (int xx = 0; xx < 8; ++xx)
                check(gap_data.composite_pixel(xx, yy) == Pixel{},
                      "original canonical empty-outer red Face has independent complete8x8 transparent output");
        check(encode_cel(gap_data) == gap_before, "original canonical no-op fullRGBA reads preserve complete archive");
        Document gap(gap_data);
        rows.rows = {{packed(green), 2, 2, 1, 0}};
        rt = runtime();
        rt.bucket.active_bucket().close_gap_on = 1;
        rt.bucket.active_bucket().close_gap_distance_px = 1;
        const auto closed = execute_consecutive_fill(gap, rows, rt);
        if (!closed.handled)
            throw std::runtime_error("public gap: " + closed.error);
        a = decode_vector_paint_archive(gap.data.layers[0]);
        check(closed.completed && closed.history_recorded && closed.storage_changed && closed.changed_pixels == 0 &&
                  closed.damage.size() == 1,
              "positive gap actual open-contour closure is delivered through public BFIL");
        check(a.regions.size() == 2 && a.faces.size() == 2 && a.base.models.size() == 2 && a.base.subcurves.size() == 3,
              "positive gap replaces source span and emits bounded Region plus retained exterior");
        const auto green_face = std::ranges::find(a.faces, packed(green), [](const auto& f) { return f.value.color; });
        check(green_face != a.faces.end() &&
                  !std::ranges::find(a.regions, green_face->value.region, &VectorPoolRecord<VectorArchiveRegion>::index)
                       ->value.outer.members.empty(),
              "gap first-output-hit selects fresh bounded Region and writes green Face");
        check(a.faces[0].value.color == packed(red),
              "gap existing exterior Face remains raw red under independent member-count write gate");
        const auto gap_after = encode_cel(gap.data);
        std::array<Pixel, 64> colored_gap_output{};
        check(
            !gap.data.has_unrendered_content() && gap.data.composite_pixel(2, 1) == green,
            "canonical empty-outer red Face is an admitted native no-op while public gap positive Face renders green");
        for (int yy = 0; yy < 8; ++yy)
            for (int xx = 0; xx < 8; ++xx) {
                const auto p = gap.data.composite_pixel(xx, yy);
                colored_gap_output[std::size_t(yy * 8 + xx)] = p;
                check(p.a == 0 || (p.r == 0 && p.b == 0),
                      "entire public gap RGBA output contains no visible retained exterior red Face contribution");
            }
        check(encode_cel(gap.data) == gap_after,
              "native empty-outer consumer reads retain complete Face/material/hole/allocator archive bytes");
        auto reopened_gap = decode_cel(gap_after);
        const auto loaded_gap = encode_cel(reopened_gap);
        check(
            loaded_stable(loaded_gap) && !reopened_gap.has_unrendered_content() &&
                reopened_gap.composite_pixel(2, 1) == green && encode_cel(reopened_gap) == loaded_gap,
            "canonical empty-outer Face plus positive gap Face remains stable and renders after loaded H reconstruction");
        gap.undo();
        check(encode_cel(gap.data) == gap_before, "public positive gap Undo restores original open graph");
        check(
            !gap.data.has_unrendered_content() && gap.data.composite_pixel(2, 1) == Pixel{} &&
                encode_cel(gap.data) == gap_before,
            "Undo restores codec-valid open-rod hole and red empty-outer native no-op without output or wire changes");
        for (int yy = 0; yy < 8; ++yy)
            for (int xx = 0; xx < 8; ++xx)
                check(gap.data.composite_pixel(xx, yy) == Pixel{},
                      "Undo restored original canonical empty-outer red Face has complete8x8 transparent output");
        check(encode_cel(gap.data) == gap_before, "Undo canonical no-op fullRGBA reads preserve complete archive");
        gap.redo();
        check(encode_cel(gap.data) == gap_after, "public positive gap Redo restores closed graph and materials");
        check(!gap.data.has_unrendered_content() && gap.data.composite_pixel(2, 1) == green &&
                  encode_cel(gap.data) == gap_after,
              "Redo restores colored canonical exterior data and visible positive gap Face without consumer edits");
        auto uncolored = vector_open_gap(depth);
        auto uncolored_a = decode_vector_paint_archive(uncolored.layers[0]);
        uncolored_a.regions[0].value.faces.clear();
        uncolored_a.faces.clear();
        uncolored_a.face_high_water[2] = -1;
        uncolored.layers[0].specific = encode_vector_paint_archive(uncolored_a);
        Writer uncolored_refs;
        uncolored_refs.i32(0);
        uncolored_refs.i32(0);
        uncolored_refs.i32(0);
        uncolored.layers[0].planes[0].specific = uncolored_refs.data;
        const auto rendered_gap = apply_consecutive_fill(uncolored, rows, rt);
        check(rendered_gap.completed && !uncolored.has_unrendered_content() && uncolored.composite_pixel(2, 1) == green,
              "uncolored exterior public gap creates renderable positive Face and reaches Document composite consumer");
        check(
            encode_cel(uncolored) == encode_cel(vector_gap_expected(depth, packed(green))),
            "public special gap complete CEL matches independent source-replacement/weld/Region/Loop/allocator literal");
        for (int yy = 0; yy < 8; ++yy)
            for (int xx = 0; xx < 8; ++xx)
                check(
                    uncolored.composite_pixel(xx, yy) == colored_gap_output[std::size_t(yy * 8 + xx)],
                    "retaining canonical empty-outer red Face changes no sample in complete positive-Face RGBA output");
        check(encode_cel(uncolored) == encode_cel(vector_gap_expected(depth, packed(green))),
              "full RGBA consumer comparison preserves independent uncolored positive-gap archive");
        auto image = vector_blank(depth);
        rows.rows = {{packed(green), 3, 3, 1, 0}};
        auto light_image = runtime();
        light_image.bucket.active_bucket().use_light_line = 1;
        light_image.references_provider = [&](std::size_t) {
            ConsecutiveFillReferences refs;
            refs.vector_light_lines = {{&source.layers[0], {}, true}};
            return refs;
        };
        check(apply_consecutive_fill(image, rows, light_image).completed && !image.has_unrendered_content(),
              "source-copy rectangular output admits full actual RGBA oracle");
        for (int yy = 0; yy < 8; ++yy)
            for (int xx = 0; xx < 8; ++xx)
                check(image.composite_pixel(xx, yy) == (xx >= 2 && xx < 6 && yy >= 2 && yy < 6 ? green : Pixel{}),
                      "independent complete8x8 rectangular LightLine RGBA literal");
        for (bool cancel_gap : {false, true}) {
            auto initial = vector_blank(depth);
            if (cancel_gap) {
                initial = vector_open_gap(depth);
                auto clean = decode_vector_paint_archive(initial.layers[0]);
                clean.regions[0].value.faces.clear();
                clean.faces.clear();
                clean.face_high_water[2] = -1;
                initial.layers[0].specific = encode_vector_paint_archive(clean);
                initial.layers[0].planes[0].specific = uncolored_refs.data;
            }
            Document late(initial);
            late.grid.origin = {1, 0};
            late.commit_grid_move({0, 0}, "existing grid history");
            late.grid.origin = {2, 0};
            late.commit_grid_move({1, 0}, "existing second grid history");
            late.undo();
            const auto late_before = encode_cel(late.data);
            check(late.can_undo() && late.can_redo(), "late-cancel fixture retains pre-existing Undo AND Redo lanes");
            std::stop_source late_stop;
            auto late_runtime = cancel_gap ? rt : light_image;
            late_runtime.shift_provider = [&](std::size_t, std::size_t index) {
                if (index == 1)
                    late_stop.request_stop();
                return false;
            };
            auto two = rows;
            if (cancel_gap)
                two.rows[0].x = two.rows[0].y = 2;
            two.rows.push_back({packed(red), 3, 3, 1, 0});
            const auto late_result = execute_consecutive_fill(late, two, late_runtime, late_stop.get_token());
            check(
                late_result.cancelled && !late_result.history_recorded && encode_cel(late.data) == late_before &&
                    encode_cel(source) == source_before && late.can_undo() && late.can_redo(),
                "late cancel after first-row source-copy/gap keeps source/fullCEL/existing UndoRedo and publishes no candidate");
            late.undo();
            check(late.grid.origin[0] == 0 && late.can_redo(),
                  "late native topology cancellation keeps existing Undo operation usable");
            late.redo();
            check(late.grid.origin[0] == 1 && late.can_redo() && encode_cel(late.data) == late_before,
                  "late native topology cancellation keeps existing Redo operation exact");
        }
        // Actual source-copy + gap can retire the Region already saved by
        // the LAST-hit generation pass. Native pool backing remains an empty
        // pointer slot; final pending processing must tolerate its retirement.
        auto combined_source = vector_light_source(depth);
        auto combined_graph = decode_vector_paint_archive(combined_source.layers[0]);
        for (auto& sc : combined_graph.base.subcurves) {
            const auto p = combined_graph.base.vertices[std::size_t(sc.value.vertex_a)].value,
                       q = combined_graph.base.vertices[std::size_t(sc.value.vertex_b)].value;
            sc.value.control_x = (p.x + q.x) / 2;
            sc.value.control_y = (p.y + q.y) / 2;
        }
        combined_graph.base.vertices.push_back({4, {40, 64, {4}}, {}});
        combined_graph.base.vertices.push_back({5, {72, 64, {4}}, {}});
        combined_graph.border.vertices.insert(combined_graph.border.vertices.end(), {4, 5});
        combined_graph.base.subcurves.push_back({4, {4, 5, 56, 64, 1, {}}, {}});
        VectorModelCurve rod;
        rod.flags = 3;
        rod.line = -1;
        rod.subcurves = {4};
        rod.crosspoints = {-1, -1};
        rod.target_kinds = {0, 0};
        rod.targets = {0, 0};
        rod.scalars = {40, 64, 73, 65, 0, 0, 0, 0};
        combined_graph.base.models.push_back({1, rod, {}});
        combined_graph.border.models.push_back(1);
        combined_graph.loops.push_back({0, {{{1, 1}, {1, 0}}, 0, {40, 64, 73, 65}, {}}, {}});
        combined_graph.regions[0].value.holes = {0};
        combined_graph.base.high_water[0] = 5;
        combined_graph.base.high_water[2] = 4;
        combined_graph.base.high_water[3] = 1;
        combined_graph.face_high_water[0] = 0;
        combined_source.layers[0].specific = encode_vector_paint_archive(combined_graph);
        const auto combined_source_before = encode_cel(combined_source);
        for (int gap_px : {1, 2, 3}) {
            Document combined(vector_blank(depth));
            const auto combined_before = encode_cel(combined.data);
            auto combined_runtime = runtime();
            combined_runtime.bucket.active_bucket().use_light_line = 1;
            combined_runtime.bucket.active_bucket().close_gap_on = 1;
            combined_runtime.bucket.active_bucket().close_gap_distance_px = gap_px;
            combined_runtime.references_provider = [&](std::size_t) {
                ConsecutiveFillReferences refs;
                refs.vector_light_lines = {{&combined_source.layers[0], {}, true}};
                return refs;
            };
            auto combined_rows = rows;
            combined_rows.rows = {{packed(green), 3, 3, 1, 0}};
            const auto result = execute_consecutive_fill(combined, combined_rows, combined_runtime);
            if (!result.handled)
                throw std::runtime_error("combined source+gap: " + result.error);
            const auto graph = decode_vector_paint_archive(combined.data.layers[0]);
            check(result.completed && result.history_recorded && result.storage_changed && graph.faces.size() == 1 &&
                      graph.faces[0].value.color == packed(green),
                  "source-copy plus gap materializes live output despite retired original pending Region");
            check(encode_cel(combined_source) == combined_source_before,
                  "combined gap retains immutable prepared source");
            const auto combined_after = encode_cel(combined.data);
            check(loaded_stable(combined_after),
                  "combined copied/intersected/gap graph stabilizes after native loaded H reconstruction");
            combined.undo();
            check(encode_cel(combined.data) == combined_before,
                  "combined source+gap Undo restores exact initial empty graph");
            combined.redo();
            check(encode_cel(combined.data) == combined_after,
                  "combined source+gap Redo restores exact final pools and material");
        }
        auto ordinary_data = vector_gap_rods(depth);
        Document ordinary(ordinary_data);
        const auto ordinary_before = encode_cel(ordinary.data);
        rows.rows = {{packed(green), 5, 5, 1, 0}};
        rt.bucket.use_mm_for_tools = true;
        rt.bucket.active_bucket().close_gap_distance_mm = 40.0 * 25.4 / 2304;
        const auto joined = execute_consecutive_fill(ordinary, rows, rt);
        if (!joined.handled)
            throw std::runtime_error("public ordinary gap: " + joined.error);
        a = decode_vector_paint_archive(ordinary.data.layers[0]);
        check(joined.completed && joined.storage_changed && joined.history_recorded && joined.damage.empty() &&
                  a.faces.empty(),
              "metric ordinary gap retains geometry-only mutation under empty outer direct-write gate");
        check(a.base.models.empty() && a.base.subcurves.empty() && a.base.vertices.empty() && a.loops.empty() &&
                  a.regions.size() == 1,
              "ordinary gap final pending materializer dissolves all equal unpainted unoutlined open boundaries");
        const auto ordinary_after = encode_cel(ordinary.data);
        check(loaded_stable(ordinary_after), "ordinary gap geometry-only result survives real CEL reopen");
        ordinary.undo();
        check(encode_cel(ordinary.data) == ordinary_before, "ordinary gap geometry-only Undo restores open rods");
        ordinary.redo();
        check(encode_cel(ordinary.data) == ordinary_after, "ordinary gap geometry-only Redo restores split and bridge");
        rt.bucket.use_mm_for_tools = false;
        target = vector_doc(depth);
        const auto initial = decode_vector_paint_archive(target.layers[0]);
        rows.rows = {{packed(green), 3, 3, 1, 0}};
        const auto no_join = apply_consecutive_fill(target, rows, rt);
        a = decode_vector_paint_archive(target.layers[0]);
        check(no_join.completed && a.base.subcurves.size() == initial.base.subcurves.size() &&
                  a.faces[0].value.color == packed(green),
              "positive gap with no candidate still follows direct raw Face write");
    }
}
Pixel word_pixel(std::uint64_t c) {
    return {std::uint16_t(c), std::uint16_t(c >> 16), std::uint16_t(c >> 32), std::uint16_t(c >> 48)};
}
void support_refs(Plane& plane, std::initializer_list<int> ids) {
    Writer w;
    w.i32(int(ids.size()));
    for (auto id : ids)
        w.i32(id);
    w.u8(0xc7);
    plane.specific = w.data;
}
DocumentData vector_support_doc(int depth) {
    auto d = vector_doc(depth, true);
    auto& layer = d.layers[0];
    layer.common.x = 10;
    layer.common.y = -4;
    auto a = decode_vector_paint_archive(layer);
    a.base.lines[0].value.color = a.faces[0].value.color;
    a.base.lines[0].value.archived_bounds = {-33, -17, 193, 145};
    a.base.lines[1].value.color = 0x00009abc56781234ull;
    a.base.lines[1].value.archived_bounds = {17, -49, 257, 65};
    a.base.lines.push_back({9, {{}, 0x7fc00042, 0x1111222233334444ull, {1000, 1000, 1001, 1001}}, {0xc8}});
    a.base.high_water[5] = 9;
    layer.specific = encode_vector_paint_archive(a);
    auto line = layer.planes[0];
    line.family = 0x21120001;
    line.common.flags = {9, 0, 0, 0, 0};
    line.common.color = 0x0f0e0d0c0b0a0908ull;
    line.common.resolution = 17;
    support_refs(line, {0, 9});
    layer.planes.push_back(line);
    support_refs(line, {1});
    layer.planes.push_back(line);
    return d;
}
void vector_include_contracts() {
    constexpr std::uint64_t old = 0x7807560534031201ull, latent = 0x00009abc56781234ull, next = 0x0000888866664444ull;
    for (int depth : {32, 64}) {
        auto source = vector_support_doc(depth);
        const auto before = encode_cel(source);
        ConsecutiveFillItem rows;
        rows.rows = {{next, 12, -2, 1, 0}};
        auto rt = runtime();
        auto& include = rt.bucket.active_bucket().include;
        include.mode = IncludeFillMode::SpecifiedColors;
        include.whole_vector = -7;
        for (bool custom : {false, true}) {
            auto options = rt;
            if (custom) {
                options.bucket.active_bucket().include.enabled[3] = -99;
                options.bucket.active_bucket().include.custom_colors[0] = word_pixel(latent);
            }
            Document d(source);
            const auto result = execute_consecutive_fill(d, rows, options);
            auto expected = decode_vector_paint_archive(source.layers[0]);
            expected.faces[0].value.color = next;
            expected.base.lines[0].value.color = next;
            if (custom)
                expected.base.lines[1].value.color = next;
            check(result.completed && result.storage_changed && result.history_recorded && result.changed_pixels == 0 &&
                      result.attempted_rows == 1,
                  "WholeVector nonzero propagates previous seed plus enabled custom Color64 without raster counts");
            check(result.damage.size() == 1 && result.damage[0].plane == 0 &&
                      result.damage[0].local == (custom ? Rect{-2, -3, 18, 12} : Rect{-2, -1, 14, 10}) &&
                      result.damage[0].document == (custom ? Rect{8, -7, 18, 12} : Rect{8, -5, 14, 10}),
                  "support damage uses saved Line rectangles unioned raw before FTOL and owner translation");
            check(
                d.data.layers[0].specific == encode_vector_paint_archive(expected) &&
                    d.data.layers[0].planes[1].specific == source.layers[0].planes[1].specific &&
                    d.data.layers[0].planes[1].common.color == source.layers[0].planes[1].common.color &&
                    d.data.layers[0].planes[2].common.flags == source.layers[0].planes[2].common.flags,
                "support changes only matched raw line colors and Face, preserving line topology, hidden plane metadata, sparse IDs, bounds, suffixes and unrelated lines");
            const auto after = encode_cel(d.data);
            check(loaded_stable(after) && encode_cel(source) == before,
                  "native save/reopen stabilizes propagated pools and preserves original source");
            d.undo();
            check(encode_cel(d.data) == before && !d.can_undo(), "one support Undo restores every Face/Line byte");
            d.redo();
            check(encode_cel(d.data) == after, "support Redo restores exact final archive");
        }
        const std::array<std::uint64_t, 6> keys{0xffff00000000ffffull, 0xffff0000ffff0000ull,
                                                0xffffffff00000000ull, latent,
                                                0x1111222233334444ull, 0x1234000100020003ull};
        for (unsigned slot = 0; slot < 6; ++slot)
            for (bool exact : {false, true}) {
                auto data = source;
                auto a = decode_vector_paint_archive(data.layers[0]);
                a.base.lines[1].value.color = keys[slot] + (exact ? 0 : 1);
                data.layers[0].specific = encode_vector_paint_archive(a);
                auto options = rt;
                auto& list = options.bucket.active_bucket().include;
                list.enabled[slot] = -7;
                for (unsigned i = 0; i < 3; ++i) {
                    list.custom_colors[i] = word_pixel(keys[i + 3]);
                    list.primary_colors[i] = word_pixel(next);
                }
                options.bucket.active_bucket().color_margin = 255;
                const auto result = apply_consecutive_fill(data, rows, options);
                a.faces[0].value.color = next;
                a.base.lines[0].value.color = next;
                if (exact)
                    a.base.lines[1].value.color = next;
                check(
                    result.completed && data.layers[0].specific == encode_vector_paint_archive(a),
                    "all six native keys use exact rawWORD equality, fixed primary constants and signed enabled flags regardless of color margin");
            }
        auto sequential = source;
        auto options = rt;
        options.bucket.active_bucket().include.enabled[3] = 1;
        options.bucket.active_bucket().include.custom_colors[0] = word_pixel(latent);
        rows.rows = {{next, 12, -2, 1, 0}, {old, 12, -2, -7, 0}};
        check(apply_consecutive_fill(sequential, rows, options).completed,
              "support rows consume previous candidate colors in order");
        auto a = decode_vector_paint_archive(sequential.layers[0]);
        check(a.faces[0].value.color == old && a.base.lines[0].value.color == old && a.base.lines[1].value.color == old,
              "later previous-Face key follows both lines after the earlier custom propagation");
        rows.rows = {{next, 12, -2, 1, 0}};
        auto shared = source;
        a = decode_vector_paint_archive(shared.layers[0]);
        a.base.models[1].value.line = 0;
        a.base.lines[0].value.members.push_back({1, -7});
        a.base.lines[1].value.members.clear();
        shared.layers[0].specific = encode_vector_paint_archive(a);
        const auto shared_result = apply_consecutive_fill(shared, rows, rt);
        a.faces[0].value.color = next;
        a.base.lines[0].value.color = next;
        check(
            shared_result.completed && shared.layers[0].specific == encode_vector_paint_archive(a) &&
                shared_result.damage[0].local == Rect{-2, -1, 14, 10},
            "multiple MC nodes reaching the same whole Line preserve all nodes and evolve the live color without whole-plane recolor");
        for (auto family : {0x21110001u, 0x21210001u, 0x21220001u}) {
            auto other = source;
            other.layers[0].planes[2].family = family;
            if (family != 0x21110001) {
                Writer topo, lines, specific;
                topo.i32(0);
                topo.i32(0);
                lines.i32(1);
                lines.i32(1);
                specific.section(topo.data);
                specific.section(lines.data);
                specific.u8(0xb9);
                other.layers[0].planes[2].specific = specific.data;
            }
            check(apply_consecutive_fill(other, rows, options).completed &&
                      decode_vector_paint_archive(other.layers[0]).base.lines[1].value.color == latent,
                  "known pure/vertex aliases other than exact21120001 skip even an enabled matching color");
        }
        auto equal = source;
        a = decode_vector_paint_archive(equal.layers[0]);
        a.base.lines[0].value.archived_bounds = {160, 160, 175, 175};
        equal.layers[0].specific = encode_vector_paint_archive(a);
        rows.rows = {{old, 12, -2, 1, 0}};
        const auto noop = apply_consecutive_fill(equal, rows, rt);
        check(noop.completed && !noop.storage_changed && noop.damage[0].local == Rect{2, 2, 8, 8},
              "same-valued matching support still expands raw dirty with a subpixel rectangle before FTOL");
        rows.rows = {{next, 12, -2, 1, 0}};
        auto fresh = source;
        a = decode_vector_paint_archive(fresh.layers[0]);
        a.faces.clear();
        a.face_high_water[2] = -1;
        a.regions[0].value.faces.clear();
        a.base.lines[0].value.color = 0;
        fresh.layers[0].specific = encode_vector_paint_archive(a);
        Writer refs;
        refs.i32(0);
        refs.i32(0);
        refs.i32(0);
        fresh.layers[0].planes[0].specific = refs.data;
        const auto created = apply_consecutive_fill(fresh, rows, rt);
        a.faces.push_back({0, {0, 1, next, 0}, {}});
        a.face_high_water[2] = 0;
        a.regions[0].value.faces.push_back(0);
        a.base.lines[0].value.color = next;
        check(created.completed && created.storage_changed &&
                  fresh.layers[0].specific == encode_vector_paint_archive(a),
              "new Face propagation uses native previous color0 and retains dense creation semantics");
        for (unsigned mode : {0, 2}) {
            auto data = source;
            auto none = options;
            none.bucket.active_bucket().include.mode = IncludeFillMode(mode);
            check(apply_consecutive_fill(data, rows, none).completed &&
                      decode_vector_paint_archive(data.layers[0]).base.lines[0].value.color == old,
                  "Include0/2 do not propagate even when WholeVector and matching custom colors are set");
        }
        for (unsigned fault = 0; fault < 4; ++fault) {
            auto invalid = source;
            auto settings = rt;
            if (fault == 0) {
                settings.bucket.active_bucket().include.whole_vector = 0;
                invalid.layers[0].planes[1].common.flags[1] = 1;
            } else if (fault == 1)
                support_refs(invalid.layers[0].planes[1], {9});
            else if (fault == 2)
                support_refs(invalid.layers[0].planes[2], {0, 1});
            else
                invalid.layers[0].planes[2].family = 0x40000004;
            const auto raw = encode_cel(invalid);
            Document d(invalid);
            const auto result = execute_consecutive_fill(d, rows, settings);
            check(
                !result.completed && !result.history_recorded && !d.can_undo() && encode_cel(d.data) == raw,
                "extended partition Line, unowned linked Line, competing owner or unsupported sibling rejects atomically after private Face write");
        }
        Document cancelled(source);
        std::stop_source stop;
        options = rt;
        options.shift_provider = [&](std::size_t, std::size_t row) {
            if (row == 1)
                stop.request_stop();
            return false;
        };
        rows.rows = {{next, 12, -2, 1, 0}, {old, 12, -2, 1, 0}};
        check(execute_consecutive_fill(cancelled, rows, options, stop.get_token()).cancelled && !cancelled.can_undo() &&
                  encode_cel(cancelled.data) == before,
              "late cancellation discards private Face and linked Line changes");
        Document stale(source);
        options = rt;
        options.shift_provider = [&](std::size_t, std::size_t row) {
            if (row == 1)
                stale.data.layers[0].common.name = {0xdf};
            return false;
        };
        check(execute_consecutive_fill(stale, rows, options).stale && !stale.can_undo() &&
                  stale.data.layers[0].specific == source.layers[0].specific &&
                  stale.data.layers[0].common.name == Bytes{0xdf},
              "late stale provider edit is retained while every private support color is discarded");
    }
}
void vector_creation_contracts() {
    const auto refs = [](Plane& p, const std::vector<int>& ids) {
        Writer w;
        w.i32(int(ids.size()));
        for (auto id : ids)
            w.i32(id);
        w.i32(0);
        w.i32(0);
        w.u8(0xab);
        p.specific = w.data;
    };
    for (int depth : {32, 64})
        for (int count : {0, 63, 64}) {
            auto source = vector_doc(depth);
            auto& layer = source.layers[0];
            auto a = decode_vector_paint_archive(layer);
            const auto old = a.faces[0];
            a.faces.clear();
            a.regions[0].value.faces.clear();
            std::vector<int> peer_ids;
            for (int id = 0; id < count; ++id) {
                auto record = old;
                record.index = id;
                record.value.color += id;
                a.faces.push_back(record);
                a.regions[0].value.faces.push_back(id);
                peer_ids.push_back(id);
            }
            a.face_high_water[2] = count - 1;
            layer.specific = encode_vector_paint_archive(a);
            refs(layer.planes[0], peer_ids);
            auto target = layer.planes[0];
            target.family = 0x22100002;
            target.common.flags = {9, 0, 0, 0, 0};
            refs(target, {});
            layer.planes.push_back(target);
            const auto before = encode_cel(source);
            ConsecutiveFillItem list;
            list.rows = {{0, 3, 3, 1, 0}, {0x00009abc56781234ull, 3, 3, -7, 0}, {packed(green), 4, 4, 1, 0}};
            Document d(source);
            const auto result = execute_consecutive_fill(d, list, runtime());
            const auto after = decode_vector_paint_archive(d.data.layers[0]);
            check(result.completed && result.history_recorded && result.storage_changed && result.changed_pixels == 0 &&
                      result.attempted_rows == 3 && after.faces.size() == std::size_t(count + 1) &&
                      after.face_high_water[2] == count,
                  "empty/63/64 dense pools append one native slot and repeated target rows reuse it");
            check(after.faces.back().index == count && after.faces.back().value.region == 0 &&
                      after.faces.back().value.flags == 1 && after.faces.back().value.color == packed(green) &&
                      after.faces.back().suffix.empty(),
                  "new Face initializes plain flags1/raw64 and null attachments without invented suffix");
            a.faces.push_back({count, {0, 1, packed(green), 0}, {}});
            a.face_high_water[2] = count;
            a.regions[0].value.faces.push_back(count);
            auto expected_plane = target;
            refs(expected_plane, {count});
            check(
                d.data.layers[0].specific == encode_vector_paint_archive(a) &&
                    d.data.layers[0].planes[1].specific == expected_plane.specific &&
                    d.data.layers[0].planes[0].specific == layer.planes[0].specific,
                "creation appends Region and target Plane lists, preserving every peer Face/plane and complete suffix");
            const auto reopened = decode_cel(encode_cel(d.data));
            check(loaded_stable(encode_cel(d.data)) &&
                      reopened.layers[0].planes[1].specific == expected_plane.specific &&
                      reopened.layers[0].current_plane == 0,
                  "native CEL save/reopen retains created Face ID and both links without active-index changes");
            d.undo();
            check(encode_cel(d.data) == before && !d.can_undo(),
                  "one Undo removes all created Face fields and both list entries");
            d.redo();
            check(d.data.layers[0].specific == encode_vector_paint_archive(a) &&
                      d.data.layers[0].planes[1].specific == expected_plane.specific,
                  "Redo restores exact new Face and linked lists");
            if (count == 0) {
                auto zero = source;
                list.rows = {{0, 3, 3, 1, 0}};
                const auto z = apply_consecutive_fill(zero, list, runtime());
                check(z.completed && z.storage_changed &&
                          decode_vector_paint_archive(zero.layers[0]).faces[0].value.color == 0,
                      "all-zero transparent pigment still creates a persistent plain Face");
            }
        }
    for (int fault = 0; fault < 3; ++fault) {
        auto source = vector_doc();
        auto a = decode_vector_paint_archive(source.layers[0]);
        std::vector<int> ids{0};
        a.regions[0].value.faces = {0};
        if (fault == 0)
            a.face_high_water[2] = 7;
        else if (fault == 1) {
            a.faces[0].index = 2;
            a.face_high_water[2] = 2;
            a.regions[0].value.faces = {2};
            ids = {2};
        } else {
            auto second = a.faces[0];
            second.index = 1;
            a.faces.insert(a.faces.begin(), second);
            a.face_high_water[2] = 1;
            a.regions[0].value.faces = {0, 1};
            ids = {0, 1};
        }
        source.layers[0].specific = encode_vector_paint_archive(a);
        refs(source.layers[0].planes[0], ids);
        auto target = source.layers[0].planes[0];
        target.family = 0x22100002;
        refs(target, {});
        source.layers[0].planes.push_back(target);
        const auto before = encode_cel(source);
        ConsecutiveFillItem list;
        list.rows = {{packed(green), 3, 3, 1, 0}};
        Document d(source);
        const int allocated = fault == 0 ? 1 : fault == 1 ? 0 : 2;
        const auto result = execute_consecutive_fill(d, list, runtime());
        auto expected = a;
        expected.faces.push_back({allocated, {0, 1, packed(green), 0}, {}});
        std::ranges::sort(expected.faces, {}, &VectorPoolRecord<VectorArchiveFace>::index);
        expected.face_high_water[2] = fault == 1 ? 2 : allocated;
        expected.regions[0].value.faces.push_back(allocated);
        auto target_expected = target;
        refs(target_expected, {allocated});
        check(result.completed && result.history_recorded &&
                  d.data.layers[0].specific == encode_vector_paint_archive(expected) &&
                  d.data.layers[0].planes[1].specific == target_expected.specific,
              "noncanonical/sparse/unsorted Face pools use native lowest-free IDs, reconstructed H and sorted save");
        d.undo();
        check(encode_cel(d.data) == before, "sparse allocation Undo restores raw order/H and both pointer lists");
        d.redo();
        check(d.data.layers[0].specific == encode_vector_paint_archive(expected),
              "sparse allocation Redo restores exact candidate");
        source.layers[0].planes[1].family = 0x21110001;
        check(apply_consecutive_fill(source, list, runtime()).storage_changed,
              "noncanonical pool also retains existing-Face recoloring");
    }
    for (int depth : {32, 64}) {
        auto mixed = vector_doc(depth, true);
        ConsecutiveFillItem rows;
        rows.rows = {{packed(blue), 4, 4, 1, 0}, {packed(green), 2, 2, 1, 0}, {0, 4, 4, -7, 0}};
        check(apply_consecutive_fill(mixed, rows, runtime()).completed,
              "new hole-interior Face and existing outer Face can execute in one row sequence");
        const auto graph = decode_vector_paint_archive(mixed.layers[0]);
        check(graph.faces.size() == 2 && graph.faces[0].value.color == packed(green) &&
                  graph.faces[1].value.color == 0 && graph.regions[1].value.faces == std::vector<int>{1},
              "reallocation preserves lookup of original Face and later rows reuse created Face");
    }
    auto source = vector_doc();
    auto a = decode_vector_paint_archive(source.layers[0]);
    a.faces.clear();
    a.face_high_water[2] = -1;
    a.regions[0].value.faces.clear();
    source.layers[0].specific = encode_vector_paint_archive(a);
    refs(source.layers[0].planes[0], {});
    const auto before = encode_cel(source);
    ConsecutiveFillItem list;
    list.rows = {{packed(red), 3, 3, 1, 0}, {packed(green), 4, 4, 1, 0}};
    Document stopped(source);
    std::stop_source stop;
    auto rt = runtime();
    rt.shift_provider = [&](std::size_t, std::size_t row) {
        if (row == 1)
            stop.request_stop();
        return false;
    };
    check(execute_consecutive_fill(stopped, list, rt, stop.get_token()).cancelled && !stopped.can_undo() &&
              encode_cel(stopped.data) == before,
          "cancellation after private Face creation rolls back pool and both links");
    Document stale(source);
    rt = runtime();
    rt.shift_provider = [&](std::size_t, std::size_t row) {
        if (row == 1)
            stale.data.layers[0].common.name = {0xde};
        return false;
    };
    check(execute_consecutive_fill(stale, list, rt).stale && !stale.can_undo() &&
              stale.data.layers[0].specific == source.layers[0].specific &&
              stale.data.layers[0].planes[0].specific == source.layers[0].planes[0].specific &&
              stale.data.layers[0].common.name == Bytes{0xde},
          "stale edit after private creation survives while new Face publication is rejected");
}
void material_refs(Plane& p, const std::vector<int>& faces, const std::vector<int>& gradients,
                   const std::vector<int>& textures) {
    Writer w;
    for (const auto* ids : {&faces, &gradients, &textures}) {
        w.i32(int(ids->size()));
        for (auto id : *ids)
            w.i32(id);
    }
    w.u8(0xab);
    p.specific = w.data;
}
DocumentData vector_material_doc(int depth, unsigned kind, const std::vector<int>& reverse, bool shared, int id) {
    auto d = vector_doc(depth, true);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces[0].value = {0, 0x12340000u | kind, 0, id};
    if (shared) {
        a.faces.push_back({1, {1, 0x55660000u | kind, 0, id}, {0xce}});
        a.regions[1].value.faces = {1};
        a.face_high_water[2] = 1;
    }
    if (kind == 2) {
        a.gradnodes.clear();
        for (int node : {0, 1})
            a.gradnodes.push_back(
                {node,
                 encode_vector_gradnode({0x123456789abcdef0ull, std::uint32_t(node ? 0x7fc12345 : 0), {0xee}}),
                 {0xef}});
        a.face_high_water[3] = 99;
        VectorArchiveGradation g{0xa5a50007, {0, 1}, reverse, -123, 456, 789, -101, 0x7fc12345, {0xf1}};
        a.gradations.push_back({id, encode_vector_gradation(g), {0xf2}});
        a.face_high_water[4] = 99;
    } else {
        Writer image;
        image.section(Bytes{0xde, 0xad});
        VectorArchiveTexture t{image.data, {0, '\r', 0xff}, 0xa5a50007, reverse, -123, 456, 0x7fc12345,
                               0,          0xffc12345,      0x7fc54321, {0xf3}};
        a.textures.push_back({id, encode_vector_texture(t), {0xf4}});
        a.face_high_water[5] = 99;
    }
    d.layers[0].specific = encode_vector_paint_archive(a);
    material_refs(d.layers[0].planes[0], shared ? std::vector<int>{0, 1} : std::vector<int>{0},
                  kind == 2 ? std::vector<int>{id} : std::vector<int>{},
                  kind == 4 ? std::vector<int>{id} : std::vector<int>{});
    return d;
}
void vector_material_contracts() {
    constexpr std::uint64_t next = 0x00009abc56781234ull, last = 0x1111222233334444ull;
    for (int depth : {32, 64})
        for (unsigned kind : {2u, 4u})
            for (int id : {0, 10})
                for (unsigned variant = 0; variant < 4; ++variant) {
                    const bool shared = variant == 1;
                    const std::vector<int> reverse = variant == 0   ? std::vector<int>{0}
                                                     : shared       ? std::vector<int>{0, 1}
                                                     : variant == 2 ? std::vector<int>{-7, 0, 0}
                                                                    : std::vector<int>{-7};
                    const auto source = vector_material_doc(depth, kind, reverse, shared, id);
                    const auto before = encode_cel(source);
                    Document d(source);
                    ConsecutiveFillItem rows;
                    rows.rows = {{next, 2, 2, 1, 0}};
                    auto expected = decode_vector_paint_archive(source.layers[0]);
                    auto expected_plane = source.layers[0].planes[0];
                    expected.faces[0].value.flags = 0x12340001;
                    expected.faces[0].value.color = next;
                    expected.faces[0].value.material = -1;
                    const auto remaining = variant == 0   ? std::vector<int>{}
                                           : shared       ? std::vector<int>{1}
                                           : variant == 2 ? std::vector<int>{-7, 0}
                                                          : std::vector<int>{-7};
                    if (kind == 2) {
                        if (variant == 0) {
                            expected.gradations.clear();
                            expected.gradnodes.clear();
                            expected.face_high_water[3] = 1;
                            expected.face_high_water[4] = id ? 10 : -1;
                        } else {
                            auto g = decode_vector_gradation(expected.gradations[0].value);
                            g.faces = remaining;
                            expected.gradations[0].value = encode_vector_gradation(g);
                        }
                    } else {
                        if (variant == 0) {
                            expected.textures.clear();
                            expected.face_high_water[5] = id ? 10 : -1;
                        } else {
                            auto t = decode_vector_texture(expected.textures[0].value);
                            t.faces = remaining;
                            expected.textures[0].value = encode_vector_texture(t);
                        }
                    }
                    if (variant == 0)
                        material_refs(expected_plane, {0}, {}, {});
                    const auto result = execute_consecutive_fill(d, rows, runtime());
                    check(
                        result.completed && result.storage_changed && result.history_recorded &&
                            result.changed_pixels == 0 &&
                            d.data.layers[0].specific == encode_vector_paint_archive(expected) &&
                            d.data.layers[0].planes[0].specific == expected_plane.specific,
                        "material replacement detaches FIRST backlink, preserves null/duplicate/shared nodes and frees only an empty payload with exact native H");
                    const auto after = encode_cel(d.data);
                    check(loaded_stable(after) && result.damage[0].local == Rect{2, 2, 4, 4},
                          "material detach retains native Face damage and stable canonical pool output");
                    d.undo();
                    check(encode_cel(d.data) == before,
                          "material Undo restores resources, child slots, raw H and pointer-node order");
                    d.redo();
                    check(encode_cel(d.data) == after, "material Redo restores complete structural candidate");
                    if (shared) {
                        Document both(source);
                        rows.rows.push_back({last, 4, 4, 1, 0});
                        const auto all = execute_consecutive_fill(both, rows, runtime());
                        expected.faces[1].value.flags = 0x55660001;
                        expected.faces[1].value.color = last;
                        expected.faces[1].value.material = -1;
                        if (kind == 2) {
                            expected.gradations.clear();
                            expected.gradnodes.clear();
                            expected.face_high_water[3] = 1;
                            expected.face_high_water[4] = id ? 10 : -1;
                        } else {
                            expected.textures.clear();
                            expected.face_high_water[5] = id ? 10 : -1;
                        }
                        material_refs(expected_plane, {0, 1}, {}, {});
                        check(all.completed && both.data.layers[0].specific == encode_vector_paint_archive(expected) &&
                                  both.data.layers[0].planes[0].specific == expected_plane.specific,
                              "later row releases the last shared consumer and child pool exactly once");
                        both.undo();
                        check(encode_cel(both.data) == before, "shared multirow detach is one complete Undo");
                    }
                }
    for (unsigned kind : {0u, 2u, 4u, 7u}) {
        auto d = vector_doc();
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags = 0xabcd0000u | kind;
        a.faces[0].value.material = -17;
        d.layers[0].specific = encode_vector_paint_archive(a);
        ConsecutiveFillItem rows;
        rows.rows = {{next, 3, 3, 1, 0}};
        check(apply_consecutive_fill(d, rows, runtime()).completed &&
                  decode_vector_paint_archive(d.layers[0]).faces[0].value.flags == 0xabcd0001,
              "empty/null/unknown no-payload style rewrites only native low selector bits to solid");
    }
    const auto source = vector_material_doc(32, 2, {0, 1}, true, 10);
    const auto before = encode_cel(source);
    ConsecutiveFillItem rows;
    rows.rows = {{next, 2, 2, 1, 0}, {last, 4, 4, 1, 0}};
    for (unsigned fault = 0; fault < 3; ++fault) {
        Document d(source);
        std::stop_source stop;
        auto rt = runtime();
        rt.shift_provider = [&](std::size_t, std::size_t row) {
            if (row == 1) {
                if (fault == 0)
                    stop.request_stop();
                else if (fault == 1)
                    d.data.layers[0].common.name = {0xc1};
                else
                    throw std::runtime_error("injected provider failure");
            }
            return false;
        };
        const auto result = execute_consecutive_fill(d, rows, rt, stop.get_token());
        check(!result.completed && !d.can_undo() && !result.history_recorded &&
                  d.data.layers[0].specific == source.layers[0].specific &&
                  (fault == 1 ? result.stale : encode_cel(d.data) == before),
              "late cancellation/stale/exception after a private detach preserves every resource and history boundary");
    }
    auto competing = source;
    auto a = decode_vector_paint_archive(competing.layers[0]);
    a.gradations.push_back({11, encode_vector_gradation({1, {0}, {}, 0, 0, 0, 0, 0, {}}), {}});
    a.face_high_water[4] = 11;
    competing.layers[0].specific = encode_vector_paint_archive(a);
    const auto raw = encode_cel(competing);
    Document invalid(competing);
    const auto rejected = execute_consecutive_fill(invalid, rows, runtime());
    check(!rejected.completed && !invalid.can_undo() && encode_cel(invalid.data) == raw,
          "gradient cascade refuses shared intrusive child IDs before private publication");
}
DocumentData vector_uniform_doc(int depth) {
    auto d = vector_support_doc(depth);
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.base.lines.pop_back();
    a.base.high_water[5] = 1;
    for (auto& line : a.base.lines)
        line.suffix.clear();
    const std::array<VectorBounds, 2> boxes{{{-64, 0, 129, 128}, {17, 17, 129, 129}}};
    for (int i = 0; i < 2; ++i) {
        const auto b = boxes[i];
        for (int j = 0; j < 4; ++j)
            a.base.models[i].value.scalars[4 + j] = std::array{b.left, b.top, b.right, b.bottom}[j];
        d.layers[0].planes[i + 1].common.flags[1] = 1;
        support_refs(d.layers[0].planes[i + 1], {i});
    }
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
void vector_uniform_partition_contracts() {
    constexpr std::uint64_t next = 0x0000888866664444ull, latent = 0x00009abc56781234ull;
    for (int depth : {32, 64}) {
        const auto source = vector_uniform_doc(depth);
        const auto before = encode_cel(source);
        ConsecutiveFillItem rows;
        rows.rows = {{next, 12, -2, 1, 0}};
        auto rt = runtime();
        auto& inc = rt.bucket.active_bucket().include;
        inc.mode = IncludeFillMode::SpecifiedColors;
        inc.enabled[3] = -7;
        inc.custom_colors[0] = word_pixel(latent);
        Document d(source);
        const auto result = execute_consecutive_fill(d, rows, rt);
        auto expected = decode_vector_paint_archive(source.layers[0]);
        expected.faces[0].value.color = next;
        expected.base.models[0].value.line = 2;
        expected.base.models[1].value.line = 0;
        const auto first = expected.base.lines[0], second = expected.base.lines[1];
        expected.base.lines = {{0, second.value, {}}, {2, first.value, {}}};
        expected.base.high_water[5] = 2;
        expected.base.lines[0].value.color = expected.base.lines[1].value.color = next;
        expected.base.lines[0].value.archived_bounds = {17, 17, 129, 129};
        expected.base.lines[1].value.archived_bounds = {-64, 0, 129, 128};
        auto expected_doc = source;
        expected_doc.layers[0].specific = encode_vector_paint_archive(expected);
        support_refs(expected_doc.layers[0].planes[1], {2});
        support_refs(expected_doc.layers[0].planes[2], {0});
        check(
            result.completed && result.storage_changed && result.history_recorded && result.changed_pixels == 0 &&
                encode_cel(d.data) == encode_cel(expected_doc),
            "uniform native partition clones before release: pool0/2,H2,plane2/0 with exact parent refs and cached bounds");
        check(result.damage.size() == 1 && result.damage[0].local == Rect{-4, 0, 12, 8} &&
                  result.damage[0].document == Rect{6, -4, 12, 8},
              "caller damage uses post-clone recolor bounds, excluding old Line prepass context-only damage");
        const auto after = encode_cel(d.data);
        check(loaded_stable(after),
              "uniform partition native save/reopen retains new IDs, sorted pool and plane chain order");
        d.undo();
        check(encode_cel(d.data) == before && !d.can_undo(),
              "uniform partition one Undo restores every released record and raw ordered link");
        d.redo();
        check(encode_cel(d.data) == after, "uniform partition Redo restores exact structural candidate");
        Document same(source);
        ConsecutiveFillItem equal;
        equal.rows = {{0x7807560534031201ull, 12, -2, 1, 0}};
        auto unchanged_color = rt;
        unchanged_color.bucket.active_bucket().include.enabled.fill(0);
        const auto structural = execute_consecutive_fill(same, equal, unchanged_color);
        auto same_graph = decode_vector_paint_archive(same.data.layers[0]);
        check(structural.completed && structural.storage_changed && structural.history_recorded &&
                  structural.changed_pixels == 0 && same_graph.base.lines[0].index == 0 &&
                  same_graph.base.lines[1].index == 2 && same_graph.faces[0].value.color == 0x7807560534031201ull &&
                  same_graph.base.lines[0].value.color == latent &&
                  same_graph.base.lines[1].value.color == 0x7807560534031201ull,
              "same material still clones/releases native Lines and publishes structural history");
        same.undo();
        check(encode_cel(same.data) == before, "same-color structural Undo restores exact preimage");
        auto repeated = source;
        rows.rows.push_back({latent, 12, -2, 1, 0});
        check(apply_consecutive_fill(repeated, rows, rt).completed,
              "second row repartitions preceding clones without visiting its fresh clones");
        auto a = decode_vector_paint_archive(repeated.layers[0]);
        Reader p0(repeated.layers[0].planes[1].specific), p1(repeated.layers[0].planes[2].specific);
        check(a.base.lines.size() == 2 && a.base.lines[0].index == 1 && a.base.lines[1].index == 2 &&
                  a.base.high_water[5] == 2 && a.base.models[0].value.line == 1 && a.base.models[1].value.line == 2 &&
                  p0.i32() == 1 && p0.i32() == 1 && p1.i32() == 1 && p1.i32() == 2 &&
                  a.base.lines[0].value.color == latent && a.base.lines[1].value.color == latent,
              "live allocator cursor/free rules retain literal second-row pool1/2 and plane1/2");
        rows.rows.resize(1);
        for (bool hidden : {false, true}) {
            auto data = source;
            if (hidden) {
                data.layers[0].planes[1].common.flags[1] = 0;
                data.layers[0].planes[2].common.flags[1] = 0;
            } else {
                a = decode_vector_paint_archive(data.layers[0]);
                for (auto& line : a.base.lines)
                    line.value.archived_bounds = {1000, 1000, 1100, 1100};
                data.layers[0].specific = encode_vector_paint_archive(a);
            }
            auto unchanged_topology = decode_vector_paint_archive(data.layers[0]);
            unchanged_topology.faces[0].value.color = next;
            unchanged_topology.base.lines[0].value.color = unchanged_topology.base.lines[1].value.color = next;
            const auto refs0 = data.layers[0].planes[1].specific;
            check(apply_consecutive_fill(data, rows, rt).completed &&
                      data.layers[0].specific == encode_vector_paint_archive(unchanged_topology) &&
                      data.layers[0].planes[1].specific == refs0,
                  "hidden/no-overlap Lines still recolor without clones and preserve raw H/order/ref bytes");
        }
        auto sparse = vector_doc(depth);
        a = decode_vector_paint_archive(sparse.layers[0]);
        a.base.lines[0].index = 10;
        a.base.lines[0].suffix.clear();
        a.base.lines[0].value.color = a.faces[0].value.color;
        a.base.models[0].value.line = 10;
        a.base.high_water[5] = 99;
        sparse.layers[0].specific = encode_vector_paint_archive(a);
        auto line = sparse.layers[0].planes[0];
        line.family = 0x21120001;
        line.common.flags[1] = 1;
        support_refs(line, {10});
        sparse.layers[0].planes.push_back(line);
        ConsecutiveFillItem single;
        single.rows = {{next, 3, 3, 1, 0}};
        check(apply_consecutive_fill(sparse, single, rt).completed,
              "sparse pool reconstructs lowest free cursor independently of raw archive marker");
        a = decode_vector_paint_archive(sparse.layers[0]);
        check(a.base.lines.size() == 1 && a.base.lines[0].index == 0 && a.base.high_water[5] == 10 &&
                  a.base.models[0].value.line == 0,
              "clone0/free10 preserves native H10 despite final maxlive0 and input H99");
        for (unsigned fault = 0; fault < 2; ++fault) {
            auto invalid = source;
            a = decode_vector_paint_archive(invalid.layers[0]);
            ConsecutiveFillItem request = rows;
            if (fault == 0)
                a.base.lines[0].suffix = {0xe1};
            else {
                a.base.models[0].value.targets[0] = -1;
                a.loops[0].value.members.clear();
            }
            invalid.layers[0].specific = encode_vector_paint_archive(a);
            const auto raw = encode_cel(invalid);
            Document rejected(invalid);
            const auto denied = execute_consecutive_fill(rejected, request, rt);
            check(!denied.completed && !denied.history_recorded && !rejected.can_undo() &&
                      encode_cel(rejected.data) == raw,
                  "extended Line or null classifier lane rejects entire structural candidate");
        }
        {
            auto mixed = source;
            auto expected = decode_vector_paint_archive(source.layers[0]);
            expected.base.models[1].value.line = 0;
            expected.base.lines[0].value.color = latent;
            expected.base.lines[0].value.members.push_back({1, -7});
            expected.base.lines[1].value.members.clear();
            mixed.layers[0].specific = encode_vector_paint_archive(expected);
            const auto before = encode_cel(mixed);
            Document doc(mixed);
            ConsecutiveFillItem request;
            request.rows = {{next, 14, 0, 1, 0}};
            const auto result = execute_consecutive_fill(doc, request, rt);
            const auto first = expected.base.lines[0].value, empty = expected.base.lines[1].value;
            expected.base.lines = {{0, empty, {}}, {2, first, {}}, {3, first, {}}};
            expected.base.lines[0].value.archived_bounds = {};
            expected.base.lines[2].value.members = {{1, -7}};
            expected.base.lines[1].value.members = {{0, 1}};
            expected.base.lines[1].value.archived_bounds = {-64, 0, 129, 128};
            expected.base.lines[2].value.archived_bounds = {17, 17, 129, 129};
            expected.base.lines[2].value.color = next;
            expected.base.high_water[5] = 3;
            expected.base.models[0].value.flags |= 0x20;
            expected.base.models[0].value.crosspoints[1] = 0;
            expected.base.models[0].value.line = 2;
            expected.base.models[1].value.flags |= 0x10;
            expected.base.models[1].value.crosspoints[0] = 1;
            expected.base.models[1].value.line = 3;
            expected.base.crosspoints = {{0, {{1, 1, 0x3f800000, 0x3f800000, 31, 32, 0, 0, 32, 32, 0, 0, 32, 32}}, {}},
                                         {1, {{1, 1, 0, 0, 48, 48, 0, 0, 48, 48, 0, 0, 48, 47}}, {}}};
            expected.base.high_water[4] = 1;
            expected.faces.push_back({1, {1, 1, next, 0}, {}});
            expected.face_high_water[2] = 1;
            expected.regions[1].value.faces = {1};
            auto out = mixed;
            out.layers[0].specific = encode_vector_paint_archive(expected);
            support_refs(out.layers[0].planes[1], {2, 3});
            support_refs(out.layers[0].planes[2], {0});
            Writer f;
            f.i32(2);
            f.i32(0);
            f.i32(1);
            f.i32(0);
            f.i32(0);
            f.u8(0xab);
            out.layers[0].planes[0].specific = f.data;
            if (!result.completed)
                std::cerr << result.error << '\n';
            check(
                result.completed && result.history_recorded && encode_cel(doc.data) == encode_cel(out),
                "mixed membership creates consecutive Lines, retained endpoint CP literals and a Face in one actual BFIL candidate");
            const auto after = encode_cel(doc.data);
            doc.undo();
            check(encode_cel(doc.data) == before,
                  "mixed BFIL Undo restores all released Lines, CP allocations and Face links");
            doc.redo();
            check(encode_cel(doc.data) == after && doc.data.layers[0].runtime_vector_high_water[4] == 1 &&
                      doc.data.layers[0].runtime_vector_high_water[5] == 3,
                  "mixed BFIL Redo restores exact geometry plus live CP/Line H");
            check(loaded_stable(after),
                  "mixed BFIL save/reopen stabilizes the independently checked CP and run output");
        }
        Document cancelled(source);
        std::stop_source stop;
        auto options = rt;
        options.shift_provider = [&](std::size_t, std::size_t row) {
            if (row == 1)
                stop.request_stop();
            return false;
        };
        rows.rows.push_back({latent, 12, -2, 1, 0});
        check(execute_consecutive_fill(cancelled, rows, options, stop.get_token()).cancelled && !cancelled.can_undo() &&
                  encode_cel(cancelled.data) == before,
              "cancellation after private clone/release restores original pool and both plane lists");
    }
    auto large = vector_uniform_doc(32);
    auto a = decode_vector_paint_archive(large.layers[0]);
    VectorArchiveRegion unused;
    unused.outer.region = 9;
    unused.outer.archived_bounds = {32, 32, 97, 97};
    std::vector<int> owned{0};
    for (int id = 2; id < 1026; ++id) {
        VectorModelCurve m;
        m.flags = 3;
        m.line = id;
        m.target_kinds = {1, 1};
        m.targets = {9, 9};
        m.crosspoints = {-1, -1};
        m.scalars = {32, 32, 97, 97, 32, 32, 97, 97};
        a.base.models.push_back({id, m, {}});
        a.base.lines.push_back({id, {{{id, 1}}, 0, 0, {32, 32, 97, 97}}, {}});
        unused.outer.members.push_back({id, 0});
        unused.outer.members.push_back({id, 1});
        owned.push_back(id);
    }
    a.regions.push_back({9, unused, {}});
    a.face_high_water[1] = 9;
    a.base.high_water[3] = a.base.high_water[5] = 1025;
    large.layers[0].specific = encode_vector_paint_archive(a);
    Writer plane_refs;
    plane_refs.i32(int(owned.size()));
    for (auto id : owned)
        plane_refs.i32(id);
    plane_refs.u8(0xc7);
    large.layers[0].planes[1].specific = plane_refs.data;
    const auto original = encode_cel(large);
    Document bounded(large);
    ConsecutiveFillItem request;
    request.rows.assign(256, {next, 12, -2, 1, 0});
    auto rt = runtime();
    rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
    const auto limited = execute_consecutive_fill(bounded, request, rt);
    check(limited.completed, "dense allocator scans complete");
    if (limited.history_recorded)
        bounded.undo();
    check(encode_cel(bounded.data) == original, "dense fill can restore its input");
}
DocumentData vector_quad(int depth, bool midpoint = false, bool create = false, int offset = 0) {
    auto d = vector_doc(depth);
    auto a = decode_vector_paint_archive(d.layers[0]);
    for (auto& v : a.base.vertices) {
        v.value.x += offset - 32;
        v.value.y -= offset + 32;
    }
    const std::array<VectorFaceVertex, 4> curved{{{32, -32}, {96, 32}, {32, 96}, {-32, 32}}},
        mid{{{32, 0}, {64, 32}, {32, 64}, {0, 32}}};
    for (std::size_t i = 0; i < a.base.subcurves.size(); ++i) {
        const auto p = (midpoint ? mid : curved)[i];
        a.base.subcurves[i].value.control_x = p.x + offset;
        a.base.subcurves[i].value.control_y = p.y - offset;
    }
    const VectorBounds box = midpoint ? VectorBounds{offset, -offset, 65 + offset, 65 - offset}
                                      : VectorBounds{-32 + offset, -32 - offset, 97 + offset, 97 - offset};
    a.base.models[0].value.flags = 2;
    for (int i = 0; i < 4; ++i)
        a.base.models[0].value.scalars[i] = std::array{box.left, box.top, box.right, box.bottom}[i];
    a.regions[0].value.outer.archived_bounds = box;
    for (auto& l : a.loops)
        l.value.archived_bounds = box;
    if (create) {
        a.faces.clear();
        a.face_high_water[2] = -1;
        a.regions[0].value.faces.clear();
        Writer refs;
        refs.i32(0);
        refs.i32(0);
        refs.i32(0);
        refs.u8(0xab);
        d.layers[0].planes[0].specific = refs.data;
    }
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
void vector_quadratic_contracts() {
    const std::array<std::string_view, 13> curve{{".............", ".............", ".............", "......#......",
                                                  "....#####....", "....#####....", "...######....", "....#####....",
                                                  "....####.....", ".............", ".............", ".............",
                                                  "............."}},
        midpoint{{".............", ".............", ".............", ".............", "....####.....", "....####.....",
                  "....####.....", "....####.....", ".............", ".............", ".............", ".............",
                  "............."}};
    for (int depth : {32, 64})
        for (bool mid : {false, true})
            for (bool create : {false, true}) {
                const auto source = vector_quad(depth, mid, create);
                const auto before = encode_cel(source);
                unsigned hits{};
                for (int y = -4; y <= 8; ++y)
                    for (int x = -4; x <= 8; ++x) {
                        auto data = source;
                        ConsecutiveFillItem row;
                        row.rows = {{0x00009abc56781234ull, x, y, 1, 0}};
                        const auto result = apply_consecutive_fill(data, row, runtime());
                        const bool hit = (mid ? midpoint : curve)[y + 4][x + 4] == '#';
                        hits += hit;
                        check(result.completed && result.attempted_rows == 1 && result.storage_changed == hit &&
                                  result.changed_pixels == 0,
                              "actual quadratic BFIL matches complete independent F32/original-span hit map");
                        auto expected = decode_vector_paint_archive(source.layers[0]);
                        if (hit) {
                            if (create) {
                                expected.faces.push_back({0, {0, 1, row.rows[0].color, 0}, {}});
                                expected.face_high_water[2] = 0;
                                expected.regions[0].value.faces.push_back(0);
                            } else
                                expected.faces[0].value.color = row.rows[0].color;
                        }
                        check(
                            data.layers[0].specific ==
                                    (hit ? encode_vector_paint_archive(expected) : source.layers[0].specific) &&
                                encode_cel(source) == before,
                            "quadratic rows modify only exact raw Face/list fields and preserve all original controls/caches");
                    }
                check(hits == (mid ? 16 : 26),
                      "quadratic midpoint and genuine bowed contours retain distinct native boundary classification");
                Document d(source);
                ConsecutiveFillItem row;
                row.rows = {{packed(green), 2, 2, 1, 0}};
                check(execute_consecutive_fill(d, row, runtime()).history_recorded,
                      "quadratic active path publishes one complete history");
                const auto after = encode_cel(d.data);
                d.undo();
                check(encode_cel(d.data) == before && !d.can_undo(),
                      "quadratic Undo restores exact source curve/material graph");
                d.redo();
                check(encode_cel(d.data) == after, "quadratic Redo restores exact output curve/material graph");
            }
    for (int depth : {32, 64}) {
        auto low = vector_quad(depth), high = vector_quad(depth, false, false, 134217600);
        ConsecutiveFillItem row;
        row.rows = {{packed(red), 4, 4, 1, 0}};
        check(!apply_consecutive_fill(low, row, runtime()).storage_changed,
              "origin quadratic corner query has the independent miss");
        row.rows[0].x += 8388600;
        row.rows[0].y -= 8388600;
        check(
            apply_consecutive_fill(high, row, runtime()).storage_changed,
            "absolute raw quadratic F32 weights preserve the large-coordinate hit instead of assuming translation invariance");
    }
    auto invalid = vector_quad(32);
    auto a = decode_vector_paint_archive(invalid.layers[0]);
    a.base.models[0].value.flags = 0;
    invalid.layers[0].specific = encode_vector_paint_archive(a);
    ConsecutiveFillItem row;
    row.rows = {{packed(red), 2, 2, 1, 0}};
    check(apply_consecutive_fill(invalid, row, runtime()).storage_changed &&
              decode_vector_paint_archive(invalid.layers[0]).base.models[0].value.flags == 0,
          "variable quadratic Model0 fills through original spans without rewriting width state");
}
void vector_noop_contracts() {
    for (int depth : {32, 64}) {
        auto source = make_document(2, 2, depth);
        auto& layer = source.layers[0];
        layer.family = 0x21200000;
        VectorPaintArchive archive;
        archive.base.high_water.fill(-1);
        archive.face_high_water.fill(-1);
        archive.border.common = layer.common;
        archive.outer_suffix = {0x83};
        layer.specific = encode_vector_paint_archive(archive);
        auto& plane = layer.planes[0];
        plane.family = 0x22100001;
        plane.raster.reset();
        Writer refs;
        refs.i32(0);
        refs.i32(0);
        refs.i32(0);
        refs.u8(0xb5);
        plane.specific = refs.data;
        plane.common.flags = {9, 0, 0, 0, 0};
        plane.common.x = 99;
        for (unsigned state = 0; state < 3; ++state) {
            auto data = source;
            ConsecutiveFillItem request;
            request.rows.clear();
            if (state)
                request.rows = {{0x00009abc56781234ull, std::numeric_limits<int>::min(),
                                 std::numeric_limits<int>::max(), state == 1 ? 0 : -7, 91}};
            if (state == 2)
                data.layers[0].planes[0].family = 0x21110001;
            const auto before = encode_cel(data);
            Document document(data);
            std::size_t banks{};
            auto rt = runtime();
            rt.bucket_provider = [&](std::size_t index) {
                check(index == 0, "vector no-op reads its actual eligible bank once");
                ++banks;
                auto settings = runtime().bucket;
                settings.current_set = 1;
                settings.bucket_banks[1].color_margin = -99;
                settings.bucket_banks[1].close_gap_on = 1;
                settings.bucket_banks[1].close_gap_distance_mm = std::numeric_limits<double>::quiet_NaN();
                return settings;
            };
            rt.shift_provider = [](std::size_t, std::size_t) -> bool {
                throw std::runtime_error("vector no-op must not read Shift");
            };
            rt.references_provider = [](std::size_t) -> ConsecutiveFillReferences {
                throw std::runtime_error("vector no-op must not read references");
            };
            const auto result = execute_consecutive_fill(document, request, rt);
            check(result.handled && result.completed && result.performed && result.history_recorded &&
                      result.targets == 1 && result.attempted_rows == 0 && result.changed_pixels == 0 &&
                      !result.storage_changed && result.damage.empty() && banks == 1,
                  "vector empty rows, Done0 or no matching plane complete without a worker");
            check(encode_cel(document.data) == before && document.can_undo(),
                  "vector no-op preserves complete native graph and owns compound history");
            document.undo();
            check(encode_cel(document.data) == before && !document.can_undo(),
                  "vector no-op Undo retains native bytes and consumes one history");
            document.redo();
            check(encode_cel(document.data) == before, "vector no-op Redo retains native bytes");
        }
        ConsecutiveFillItem active;
        active.rows = {{packed(red), 0, 0, 1, 0}};
        auto data = source;
        const auto before = encode_cel(data);
        const auto refused = apply_consecutive_fill(data, active, runtime());
        check(!refused.handled && !refused.completed && encode_cel(data) == before,
              "active vector worker remains explicitly unsupported without candidate publication");
        Document invalid(source);
        auto rt = runtime();
        rt.bucket.current_set = 2;
        ConsecutiveFillItem empty;
        empty.rows.clear();
        check(!execute_consecutive_fill(invalid, empty, rt).handled && !invalid.can_undo() &&
                  encode_cel(invalid.data) == before,
              "vector no-op still validates the current bank before traversal");
        Document changed(source);
        rt = runtime();
        rt.bucket_provider = [&](std::size_t) {
            changed.data.layers[0].common.name = {0x91};
            return runtime().bucket;
        };
        const auto stale = execute_consecutive_fill(changed, empty, rt);
        check(stale.stale && !stale.history_recorded && !changed.can_undo() &&
                  changed.data.layers[0].common.name == Bytes{0x91},
              "vector no-op provider mutation rejects stale candidate and retains external edit");
        Document cancelled(source);
        std::stop_source stop;
        rt = runtime();
        rt.bucket_provider = [&](std::size_t) {
            stop.request_stop();
            return runtime().bucket;
        };
        check(execute_consecutive_fill(cancelled, empty, rt, stop.get_token()).cancelled && !cancelled.can_undo() &&
                  encode_cel(cancelled.data) == before,
              "vector no-op provider cancellation publishes no history or graph change");
    }
}
void vector_model_state_contracts() {
    for (int depth : {32, 64})
        for (bool linear : {false, true})
            for (std::uint32_t extra : {0u, 2u, 0xcu, 0x30u, 0x10000u, 0x80000000u, 0xfffffffeu}) {
                auto source = linear ? vector_doc(depth) : vector_quad(depth);
                auto a = decode_vector_paint_archive(source.layers[0]);
                a.base.models[0].value.flags = extra | unsigned(linear);
                a.base.scales.push_back({0, {0xffc12345, 0x7fc54321}, {0xce}});
                a.base.high_water[1] = 0;
                a.base.subcurves[0].value.scales = {0};
                VectorCrosspoint cp;
                cp.words.fill(0xffffffff);
                a.base.crosspoints.push_back({0, cp, {0xcf}});
                a.base.high_water[4] = 0;
                a.base.models[0].value.crosspoints = {0, 0};
                a.base.lines[0].value.half_width_bits = 0x7fc12345;
                source.layers[0].specific = encode_vector_paint_archive(a);
                const auto before = encode_cel(source);
                ConsecutiveFillItem rows;
                rows.rows = {{packed(green), 2, 2, 1, 0}};
                Document d(source);
                const auto result = execute_consecutive_fill(d, rows, runtime());
                a.faces[0].value.color = packed(green);
                check(
                    result.completed && result.storage_changed && result.history_recorded &&
                        d.data.layers[0].specific == encode_vector_paint_archive(a),
                    "Face containment ignores all model state except linear bit, preserving raw CP/width/NaN/flag records during fill");
                d.undo();
                check(encode_cel(d.data) == before,
                      "model-state fill Undo restores exact geometry and uninterpreted width state");
                d.redo();
                check(d.data.layers[0].specific == encode_vector_paint_archive(a),
                      "model-state fill Redo restores material only");
            }
    for (unsigned kind : {2u, 4u}) {
        auto d = vector_material_doc(32, kind, {0}, false, 0);
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.base.lines[0].value.color = 0;
        d.layers[0].specific = encode_vector_paint_archive(a);
        auto line = d.layers[0].planes[0];
        line.family = 0x21120001;
        support_refs(line, {0, 1});
        d.layers[0].planes.push_back(line);
        ConsecutiveFillItem rows;
        rows.rows = {{packed(green), 2, 2, 1, 0}};
        auto rt = runtime();
        rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
        rt.bucket.active_bucket().include.whole_vector = 1;
        const auto result = apply_consecutive_fill(d, rows, rt);
        check(result.completed && decode_vector_paint_archive(d.layers[0]).base.lines[0].value.color == packed(green),
              "attached gradient/texture uses previous Color64 zero for Include1 after material detach");
    }
    {
        auto source = vector_doc();
        auto a = decode_vector_paint_archive(source.layers[0]);
        a.base.lines[0].index = 10;
        a.base.lines[0].suffix.clear();
        a.base.high_water[5] = 99;
        a.base.models[0].value.line = 10;
        for (int j = 0; j < 4; ++j)
            a.base.models[0].value.scalars[4 + j] = std::array{32, 32, 97, 97}[j];
        source.layers[0].specific = encode_vector_paint_archive(a);
        auto p = source.layers[0].planes[0];
        p.family = 0x21120001;
        p.common.flags[1] = 1;
        support_refs(p, {10});
        source.layers[0].planes.push_back(p);
        Document doc(source);
        ConsecutiveFillItem rows;
        rows.rows = {{packed(green), 3, 3, 1, 0}};
        auto rt = runtime();
        rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
        check(execute_consecutive_fill(doc, rows, rt).completed &&
                  decode_vector_paint_archive(doc.data.layers[0]).base.high_water[5] == 10,
              "first sparse partition initializes native live H10");
        const auto before = encode_cel(doc.data);
        check(execute_consecutive_fill(doc, rows, rt).completed &&
                  decode_vector_paint_archive(doc.data.layers[0]).base.lines[0].index == 1 &&
                  decode_vector_paint_archive(doc.data.layers[0]).base.high_water[5] == 10,
              "successive BFIL invocation keeps runtime H10 while cloning low slot1");
        auto reopened = decode_cel(encode_cel(doc.data));
        const auto after = encode_cel(doc.data);
        doc.undo();
        check(encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water[5] == 10,
              "BFIL Undo restores persistent and live allocator state together");
        doc.redo();
        check(encode_cel(doc.data) == after && doc.data.layers[0].runtime_vector_high_water[5] == 10,
              "BFIL Redo restores next-operation native H");
        check(apply_consecutive_fill(doc.data, rows, rt).completed &&
                  apply_consecutive_fill(reopened, rows, rt).completed &&
                  decode_vector_paint_archive(doc.data.layers[0]).base.high_water[5] == 10 &&
                  decode_vector_paint_archive(reopened.layers[0]).base.high_water[5] == 0,
              "live BFIL retains trailing H10 while reopen reconstructs live max1 and frees down to H0");
    }
}
}  // namespace
int main() {
    try {
        vector_fill_contracts();
        negative_gap_contracts();
        vector_light_companions();
        vector_prepass_contracts();
        negative_gap_pending();
        vector_include_contracts();
        vector_uniform_partition_contracts();
        vector_creation_contracts();
        vector_material_contracts();
        vector_model_state_contracts();
        vector_quadratic_contracts();
        vector_noop_contracts();
        ConsecutiveFillItem defaults;
        check(defaults.rows.size() == 7 && defaults.rows[0] == ConsecutiveFillRow{} &&
                  defaults.rows[6].color == 0xffffffffffffffffull,
              "native constructor initializes seven white inactive rows");
        check(defaults.layers[0] == ConsecutiveFillLayerRule{1, 0} &&
                  defaults.layers[4] == ConsecutiveFillLayerRule{1, 1} &&
                  defaults.layers[5] == ConsecutiveFillLayerRule{1, 1} &&
                  defaults.layers[9] == ConsecutiveFillLayerRule{1, 1},
              "native table support/check defaults preserve general opt-in");
        defaults.current_row = 3;
        defaults.rows[3].tail = 0x12345678;
        record_consecutive_fill_point(defaults, -9, 17, 0x7807560534031201ull);
        check(defaults.rows[3] == ConsecutiveFillRow{0x7807560534031201ull, -9, 17, 1, 0x12345678} &&
                  defaults.rows.size() == 7 && defaults.rows[2].done == 0,
              "point recorder updates existing row and preserves opaque tail");
        defaults.current_row = 7;
        const auto saved = defaults;
        bool rejected = false;
        try {
            record_consecutive_fill_point(defaults, 0, 0, 0);
        } catch (const std::out_of_range&) {
            rejected = true;
        }
        check(rejected && defaults == saved, "point recorder never grows or corrupts invalid row");
        for (int depth : {32, 64}) {
            // Independent literal fixture: a black column separates two normal
            // zero-margin components. Row order writes left red and right green.
            auto data = make_document(5, 3, depth);
            auto& raster = *data.active_plane()->raster;
            for (int y = 0; y < 3; ++y)
                raster.set_pixel(2, y, black);
            const auto frozen = raster;
            const auto backing = raster.tiles.at({0, 0});
            auto list = item();
            list.rows = {{packed(red), 0, 1, 1, 0},
                         {packed(green), 4, 1, -7, 99},
                         {0, std::numeric_limits<int>::min(), 0, 0, 5}};
            const auto result = apply_consecutive_fill(data, list, runtime());
            check(result.handled && result.completed && result.performed && result.targets == 1 &&
                      result.attempted_rows == 2 && result.changed_pixels == 12,
                  "ordered active rows use native Done nonzero and skip inactive coordinates");
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 5; ++x)
                    check(data.active_plane()->raster->pixel(x, y) == (x < 2    ? red
                                                                       : x == 2 ? black
                                                                                : green),
                          "literal RRKGG normal Bucket components");
            check(result.damage.size() == 1 && result.damage[0].local == Rect{0, 0, 5, 3},
                  "per-target changed damage unions rows");
            check(frozen.pixel(0, 1).a == 0 && frozen.tiles.at({0, 0}) == backing &&
                      data.active_plane()->raster->tiles.at({0, 0}) != backing,
                  "continuous fill preserves source tile COW");
            data = make_document(3, 3, depth);
            auto raw = item();
            raw.rows = {{0x7807560534031201ull, 0, 0, 1, 0}};
            check(apply_consecutive_fill(data, raw, runtime()).changed_pixels == 9,
                  "full-color raw BFIL color fills normal raster");
            const Pixel expected = depth == 32 ? Pixel::rgba8(18, 52, 86, 120) : Pixel{0x1201, 0x3403, 0x5605, 0x7807};
            for (int x = 0; x < 3; ++x)
                check(data.active_plane()->raster->pixel(x, 0) == expected,
                      "native RTCOLORREF64to32 high bytes or exact64 words");
            raw.rows = {{0x00009abc56781234ull, 0, 0, 1, 0}};
            data = make_document(1, 1, depth);
            const auto latent = apply_consecutive_fill(data, raw, runtime());
            check(latent.performed &&
                      data.active_plane()->raster->pixel(0, 0) ==
                          (depth == 32 ? Pixel::rgba8(0x12, 0x56, 0x9a, 0) : Pixel{0x1234, 0x5678, 0x9abc, 0}),
                  "BFIL alpha0 retains raw latent RGB");
            // Literal ANYBIT chooses last matching target even if its eye/marker/
            // lock differ. Its plane position is metadata, not pixel translation.
            data = make_document(3, 3, depth);
            auto last = data.layers[0].planes[0];
            last.common.flags = {9, 0, 0, 0, 0};
            last.common.x = 222;
            last.common.y = -444;
            data.layers[0].planes.push_back(last);
            data.layers[0].current_plane = 0;
            data.layers[0].common.flags[0] = 8;
            data.layers[0].common.flags[2] = 0;
            raw.rows = {{packed(red), 0, 0, 1, 0}};
            check(apply_consecutive_fill(data, raw, runtime()).changed_pixels == 9,
                  "last matching plane ignores live Bucket admission guards");
            check(data.layers[0].planes[0].raster->pixel(0, 0).a == 0 &&
                      data.layers[0].planes[1].raster->pixel(0, 0) == red && data.layers[0].current_plane == 0 &&
                      data.current_layer == 0,
                  "target binding restores active indices and ignores stored plane XY");
            // Owner origin subtracts once; native selection source is null.
            Document document(make_document(3, 3, depth));
            document.data.layers[0].common.x = 10;
            document.data.layers[0].common.y = -4;
            document.region_selection = rectangle_selection({0, 0, 1, 1});
            raw.rows = {{packed(blue), 10, -4, 1, 0}};
            auto rt = runtime();
            rt.bucket.active_bucket().stop_if_leaked = 1;
            rt.bucket.active_bucket().fill_separated = 1;
            const auto original_selection = document.region_selection;
            const auto batch = execute_consecutive_fill(document, raw, rt);
            check(batch.history_recorded && batch.changed_pixels == 9 && batch.damage[0].document == Rect{10, -4, 3, 3},
                  "BFIL ignores shared selection and leak-stop while translating document points once");
            check(document.region_selection == original_selection && document.can_undo(),
                  "compound history preserves shared selection");
            document.undo();
            check(document.data.active_plane()->raster->pixel(0, 0).a == 0 && !document.can_undo(),
                  "one Undo reverses complete batch");
            document.redo();
            check(document.data.active_plane()->raster->pixel(2, 0) == blue, "Redo restores frozen final batch colors");
            auto sequential = item();
            sequential.rows = {{packed(red), 0, 0, 1, 0}, {packed(green), 2, 0, 1, 0}};
            Document ordered(make_document(3, 3, depth));
            check(execute_consecutive_fill(ordered, sequential, runtime()).changed_pixels == 18,
                  "later row samples prior row output then overwrites its component");
            for (int x = 0; x < 3; ++x)
                check(ordered.data.active_plane()->raster->pixel(x, 0) == green,
                      "row-order literal all-green final surface");
            ordered.undo();
            check(!ordered.can_undo() && ordered.data.active_plane()->raster->tiles.empty(),
                  "sequential rows publish one history only");
            // Provider bank is read once per target, Shift is read per Done row.
            data = make_document(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                data.active_plane()->raster->set_pixel(1, y, blue);
            auto shifted = item();
            shifted.rows = {{packed(red), 0, 0, 1, 0}, {packed(green), 2, 0, 1, 0}};
            rt = runtime();
            rt.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
            rt.bucket.active_bucket().include.enabled[0] = 1;
            std::size_t shifts{};
            rt.shift_provider = [&](std::size_t l, std::size_t row) {
                check(l == 0 && row == shifts, "Shift provider receives actual layer/row order");
                ++shifts;
                return true;
            };
            check(apply_consecutive_fill(data, shifted, rt).changed_pixels == 6 && shifts == 2 &&
                      data.active_plane()->raster->pixel(1, 0) == blue,
                  "Shift overrides IncludeFill per row without changing saved settings");
            auto twin = make_document(2, 1, depth);
            twin.layers.push_back(twin.layers[0]);
            std::size_t providers{};
            rt = runtime();
            rt.bucket_provider = [&](std::size_t layer) {
                check(layer == providers, "Bucket provider is live per-target in array order");
                ++providers;
                auto settings = runtime().bucket;
                settings.current_set = int(layer);
                settings.bucket_banks[layer].include.mode = IncludeFillMode::None;
                return settings;
            };
            raw.rows = {{packed(red), 0, 0, 1, 0}};
            check(apply_consecutive_fill(twin, raw, rt).targets == 2 && providers == 2,
                  "multiple target layers use current bank at execution");
            // Prepared Light references retain native first nontransparent color
            // selection. A transparent sample must fall back or continue.
            Raster transparent(3, 3, depth), light(3, 3, depth);
            light.set_pixel(0, 0, green);
            rt = runtime();
            rt.bucket.active_bucket().use_light_color = 1;
            rt.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{{}, {{&transparent}, {&light}}};
            };
            data = make_document(3, 3, depth);
            check(apply_consecutive_fill(data, raw, rt).changed_pixels == 9 &&
                      data.active_plane()->raster->pixel(2, 0) == green,
                  "LightColor continues past alpha0 and wins over captured row color");
            rt.references_provider = [&](std::size_t) { return ConsecutiveFillReferences{{}, {{&transparent}}}; };
            data = make_document(3, 3, depth);
            check(apply_consecutive_fill(data, raw, rt).changed_pixels == 9 &&
                      data.active_plane()->raster->pixel(0, 0) == red,
                  "failed LightColor uses recorded row color");
            Raster line(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                line.set_pixel(1, y, black);
            rt = runtime();
            rt.bucket.active_bucket().use_light_line = 1;
            rt.references_provider = [&](std::size_t) { return ConsecutiveFillReferences{FillReference{&line}, {}}; };
            data = make_document(3, 3, depth);
            check(apply_consecutive_fill(data, raw, rt).changed_pixels == 3 &&
                      data.active_plane()->raster->pixel(2, 0).a == 0,
                  "prepared LightLine is a native normal Bucket barrier");
            auto paired = make_document(3, 3, depth);
            paired.layers[0].family = 0x11000800;
            paired.layers[0].planes[0].family = 0x11110002;
            for (int y = 0; y < 3; ++y)
                paired.layers[0].planes[0].raster->set_pixel(1, y, black);
            auto paint = paired.layers[0].planes[0];
            paint.family = 0x12100001;
            paint.raster = Raster(3, 3, depth);
            paired.layers[0].planes.push_back(paint);
            auto native_default = ConsecutiveFillItem{};
            native_default.rows = {{packed(red), 0, 0, 1, 0}};
            check(apply_consecutive_fill(paired, native_default, runtime()).changed_pixels == 3 &&
                      paired.layers[0].planes[1].raster->pixel(0, 0) == red &&
                      paired.layers[0].planes[1].raster->pixel(2, 0).a == 0,
                  "default color owner finds paint through02000000 and reads sibling line barrier");
            // Runtime RCVOffscreen1Bit Get64BitColorFast maps raw bit1 to opaque
            // black. This companion is read-only, and need not be editable.
            paired.layers[0].planes[0].raster = Raster(3, 3, 1);
            paired.layers[0].planes[0].common.depth = 1;
            auto binary = std::make_shared<Bytes>(paired.layers[0].planes[0].raster->tile_bytes(), 0);
            for (int y = 0; y < 3; ++y)
                (*binary)[std::size_t(y) * 32] = 0x40;
            paired.layers[0].planes[0].raster->tiles[{0, 0}] = binary;
            paired.layers[0].planes[1].raster = Raster(3, 3, depth);
            check(apply_consecutive_fill(paired, native_default, runtime()).changed_pixels == 3 &&
                      paired.layers[0].planes[1].raster->pixel(0, 0) == red &&
                      paired.layers[0].planes[1].raster->pixel(2, 0).a == 0,
                  "same-DPI one-bit native line protects32/64paint without editable-line gate");
            check(paired.layers[0].planes[0].raster->tiles.at({0, 0}) == binary && (*binary)[32] == 0x40,
                  "binary line companion backing is never modified");
            paired.layers[0].planes[0].common.flags[1] = 0;
            paired.layers[0].planes[1].raster = Raster(3, 3, depth);
            auto later_line = paired.layers[0].planes[0];
            later_line.common.flags[1] = 1;
            paired.layers[0].planes.push_back(later_line);
            check(apply_consecutive_fill(paired, native_default, runtime()).changed_pixels == 9,
                  "native first line sibling eye disables companion evidence");
            paired.layers[0].planes[0].common.flags[1] = 1;
            paired.layers[0].planes[1].family = 0x12100002;
            paired.layers[0].planes[1].raster = Raster(3, 3, depth);
            check(apply_consecutive_fill(paired, native_default, runtime()).changed_pixels == 9,
                  "native target12100002 does not install generic line siblings");
            auto single_row = make_document(3, 1, depth);
            const auto singleton = apply_consecutive_fill(single_row, raw, runtime());
            check(singleton.changed_pixels == 1 && singleton.damage[0].local == Rect{0, 0, 1, 1} &&
                      single_row.active_plane()->raster->pixel(0, 0) == red &&
                      single_row.active_plane()->raster->pixel(1, 0).a == 0,
                  "native one-row popped-descriptor rectangle limits writeback despite wider mask");
            auto same_blank = make_document(3, 3, depth);
            auto blank = item();
            blank.rows = {{packed(Pixel{}), 1, 1, 1, 0}};
            const auto blank_result = apply_consecutive_fill(same_blank, blank, runtime());
            check(blank_result.performed && blank_result.changed_pixels == 0 && blank_result.storage_changed &&
                      same_blank.active_plane()->raster->tiles.size() == 1 && same_blank.active_plane()->pixels_changed,
                  "native same-valued blank write materializes physical tile and marks accepted target");
            auto same_value = make_document(1, 1, depth);
            same_value.active_plane()->raster->set_pixel(0, 0, red);
            const auto kept = same_value.active_plane()->raster->tiles.at({0, 0});
            (*kept)[kept->size() - 1] = 0x37;
            const auto old_surface = *same_value.active_plane()->raster;
            const auto write_same = apply_consecutive_fill(same_value, raw, runtime());
            check(write_same.changed_pixels == 0 && !write_same.storage_changed && !write_same.damage.empty() &&
                      same_value.active_plane()->raster->tiles.at({0, 0}) != kept &&
                      old_surface.tiles.at({0, 0}) == kept &&
                      same_value.active_plane()->raster->tiles.at({0, 0})->back() == 0x37,
                  "same-valued selected writes use COW and retain physical noncanonical padding withoutOptimize");
            // A513x257 component wraps a complete256-square LightLine obstacle.
            // Reported rect covers six tiles; the middle top tile has no mask bits.
            Raster hole_line(513, 257, depth);
            for (int y = 0; y < 256; ++y)
                for (int x = 256; x < 512; ++x)
                    hole_line.set_pixel(x, y, black);
            auto hole = make_document(513, 257, depth);
            auto hole_runtime = runtime();
            hole_runtime.bucket.active_bucket().use_light_line = 1;
            hole_runtime.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{FillReference{&hole_line}, {}};
            };
            const auto native_hole = apply_consecutive_fill(hole, raw, hole_runtime);
            check(native_hole.changed_pixels == 66305 && native_hole.damage[0].local == Rect{0, 0, 513, 257} &&
                      hole.active_plane()->raster->tiles.size() == 6 &&
                      hole.active_plane()->raster->tiles.contains({1, 0}),
                  "native writer materializes a whole physical tile with zero solved mask bits inside reportedRect");
            check(hole.active_plane()->raster->pixel(300, 100) == Pixel{} &&
                      hole.active_plane()->raster->pixel(512, 100) == red &&
                      hole.active_plane()->raster->pixel(300, 256) == red,
                  "independent rectangular LightLine-hole literal pixels");
            auto old = make_document(513, 257, depth);
            auto old_settings = runtime().bucket;
            old_settings.active_bucket().use_light_line = 1;
            FillReferences old_refs;
            old_refs.light_line = FillReference{&hole_line};
            check(fill_document(old, {0, 0}, red, old_settings, {}, {}, old_refs).changed_pixels == 66305 &&
                      old.active_plane()->raster->tiles.size() == 5 &&
                      !old.active_plane()->raster->tiles.contains({1, 0}),
                  "existing Bucket default retains difference-only storage policy");
            auto seed_gate = make_document(3, 3, depth);
            seed_gate.layers[0].family = 0x11000800;
            seed_gate.layers[0].planes[0].family = 0x11110002;
            seed_gate.layers[0].planes[0].common.opacity_mode = 5;
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    seed_gate.layers[0].planes[0].raster->set_pixel(x, y, Pixel::rgba8(255, 255, 255));
            auto empty_paint = seed_gate.layers[0].planes[0];
            empty_paint.family = 0x12100001;
            empty_paint.common.opacity_mode = 1;
            empty_paint.raster = Raster(3, 3, depth);
            seed_gate.layers[0].planes.push_back(empty_paint);
            auto native_seed = ConsecutiveFillItem{};
            native_seed.rows = {{packed(red), 0, 0, 1, 0}};
            const auto white_seed = apply_consecutive_fill(seed_gate, native_seed, runtime());
            check(white_seed.handled && white_seed.performed && white_seed.changed_pixels == 0 &&
                      white_seed.damage.empty() && seed_gate.layers[0].planes[1].raster->tiles.empty(),
                  "normal target companion seed gate rejects opaque white even when line metadata mode5");
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    seed_gate.layers[0].planes[0].raster->set_pixel(x, y, red);
            auto excluded = runtime();
            excluded.bucket.active_bucket().include.mode = IncludeFillMode::ExceptSpecifiedColors;
            excluded.bucket.active_bucket().include.enabled[0] = 1;
            const auto red_seed = apply_consecutive_fill(seed_gate, native_seed, excluded);
            check(red_seed.handled && red_seed.changed_pixels == 0 &&
                      seed_gate.layers[0].planes[1].raster->tiles.empty(),
                  "opaque colored companion seed rejects before Include2 unselected-color predicate");
            seed_gate.layers[0].planes[0].raster = Raster(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                seed_gate.layers[0].planes[0].raster->set_pixel(1, y, Pixel::rgba8(255, 255, 255));
            check(apply_consecutive_fill(seed_gate, native_seed, runtime()).changed_pixels == 9 &&
                      seed_gate.layers[0].planes[1].raster->pixel(2, 0) == red,
                  "clear seed permits opaque-white companion bulk pixels through fixed materializer selector1");
            auto light_opaque = make_document(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    light_opaque.active_plane()->raster->set_pixel(x, y, red);
            auto opaque_request = item();
            opaque_request.rows = {{packed(green), 0, 0, 1, 0}};
            auto opaque_light = runtime();
            opaque_light.bucket.active_bucket().use_light_line = 1;
            opaque_light.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{FillReference{&line}, {}};
            };
            check(apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 9 &&
                      light_opaque.active_plane()->raster->pixel(2, 0) == green,
                  "native LightLine is inactive for opaque target seed and does not divide its component");
            seed_gate.layers[0].planes[1].raster = Raster(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                seed_gate.layers[0].planes[0].raster->set_pixel(0, y, blue);
            seed_gate.layers[0].current_plane = 1;
            const auto lower_gate = fill_consecutive_document(seed_gate, {0, 0}, red, excluded.bucket);
            check(lower_gate.pixels.handled && !lower_gate.performed && lower_gate.scan == Rect{} &&
                      seed_gate.layers[0].planes[1].raster->tiles.empty(),
                  "public BFIL lower entry distinguishes rejected opaque companion seed from batch success");
            seed_gate.layers[0].planes[0].raster = Raster(3, 3, depth);
            seed_gate.layers[0].planes[1].raster = Raster(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                seed_gate.layers[0].planes[0].raster->set_pixel(1, y, red);
            check(apply_consecutive_fill(seed_gate, native_seed, excluded).changed_pixels == 3 &&
                      seed_gate.layers[0].planes[1].raster->pixel(2, 0).a == 0,
                  "native colored companion bulk gate blocks Include2 before selected-color predicate");
            for (int y = 0; y < 3; ++y)
                seed_gate.layers[0].planes[0].raster->set_pixel(1, y, blue);
            seed_gate.layers[0].planes[1].raster = Raster(3, 3, depth);
            auto support = runtime();
            support.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
            support.bucket.active_bucket().include.enabled[0] = 1;
            check(apply_consecutive_fill(seed_gate, native_seed, support).changed_pixels == 3 &&
                      seed_gate.layers[0].planes[1].raster->pixel(1, 0).a == 0,
                  "native opaque companion is not revived by generic Include1 selected-line support");
            Raster matching(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    matching.set_pixel(x, y, red);
            opaque_light.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{FillReference{&matching}, {}};
            };
            light_opaque = make_document(3, 3, depth);
            check(
                apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 9 &&
                    light_opaque.active_plane()->raster->pixel(2, 0) == green,
                "native LightLine accepts matching opaque reference colors instead of treating them as alpha barriers");
            matching = Raster(3, 3, depth);
            for (int y = 0; y < 3; ++y)
                matching.set_pixel(1, y, Pixel{65535, 0, 0, 0});
            light_opaque = make_document(3, 3, depth);
            check(apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 3 &&
                      light_opaque.active_plane()->raster->pixel(2, 0).a == 0,
                  "native raw32 LightLine comparison preserves alpha0 latent RGB barriers");
            Raster precision(3, 3, 64);
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    precision.set_pixel(x, y, Pixel{65535, 0, 0, 1});
            for (int y = 0; y < 3; ++y)
                precision.set_pixel(1, y, Pixel{65535, 0, 0, 255});
            opaque_light.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{FillReference{&precision}, {}};
            };
            light_opaque = make_document(3, 3, depth);
            check(apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 9,
                  "native raw32 LightLine equality ignores64-bit low alpha byte differences0001 versus00ff");
            for (int y = 0; y < 3; ++y)
                precision.set_pixel(1, y, Pixel{65535, 0, 0, 256});
            light_opaque = make_document(3, 3, depth);
            check(apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 3,
                  "native raw32 LightLine alpha-highbyte0100 differs from seed0001 and blocks");
            if (depth == 64) {
                light_opaque = make_document(3, 3, 64);
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x)
                        light_opaque.active_plane()->raster->set_pixel(x, y, Pixel{65535, 0, 0, 255});
                check(apply_consecutive_fill(light_opaque, opaque_request, opaque_light).changed_pixels == 9,
                      "target alphaWORD00ff disables LightLine despite its zero high byte");
            }
        }
        auto empty = item();
        Document noop(make_document(2, 1));
        const auto no_rows = execute_consecutive_fill(noop, empty, runtime());
        check(no_rows.completed && no_rows.performed && no_rows.history_recorded && no_rows.attempted_rows == 0 &&
                  noop.can_undo(),
              "eligible empty native item still owns compound history");
        noop.undo();
        check(!noop.can_undo(), "empty native item undoes once");
        auto missing = make_document(2, 1);
        missing.layers[0].planes[0].family = 0x40000000;
        Document no_plane(missing);
        check(execute_consecutive_fill(no_plane, empty, runtime()).history_recorded,
              "no matching plane per-target success retains compound history");
        std::size_t no_op_provider_calls{};
        auto current_bank = runtime();
        current_bank.bucket_provider = [&](std::size_t) {
            ++no_op_provider_calls;
            return runtime().bucket;
        };
        check(execute_consecutive_fill(no_plane, empty, current_bank).history_recorded && no_op_provider_calls == 1,
              "native current Bucket bank is fetched even when target has no matching plane/rows");
        Document ineligible(make_document(2, 1));
        check(!execute_consecutive_fill(ineligible, ConsecutiveFillItem{}, runtime()).performed &&
                  !ineligible.can_undo(),
              "default general owner check0 does not execute");
        auto row = item();
        row.rows = {{packed(red), 0, 0, 1, 0}};
        auto data = make_document(2, 1);
        data.layers[0].common.flags[1] = 0;
        check(!apply_consecutive_fill(data, row, runtime()).performed,
              "hidden owners skip native framework target loop");
        auto unchanged = make_document(2, 1);
        for (int x = 0; x < 2; ++x)
            unchanged.active_plane()->raster->set_pixel(x, 0, red);
        Document same(unchanged);
        check(execute_consecutive_fill(same, row, runtime()).history_recorded && same.can_undo(),
              "same-valued writes still produce native batch history");
        std::stop_source stop;
        stop.request_stop();
        Document cancelled(make_document(2, 1));
        check(execute_consecutive_fill(cancelled, row, runtime(), stop.get_token()).cancelled &&
                  !cancelled.can_undo() && cancelled.data.active_plane()->raster->tiles.empty(),
              "pre-cancel publishes no pixels/history");
        stop = std::stop_source{};
        auto mid = runtime();
        mid.shift_provider = [&](std::size_t, std::size_t index) {
            if (index == 1)
                stop.request_stop();
            return false;
        };
        auto two = row;
        two.rows.push_back({packed(green), 0, 0, 1, 0});
        check(execute_consecutive_fill(cancelled, two, mid, stop.get_token()).cancelled && !cancelled.can_undo() &&
                  cancelled.data.active_plane()->raster->tiles.empty(),
              "between-row cancel drops already painted candidate atomically");
        auto reentry = runtime();
        reentry.bucket_provider = [&](std::size_t) {
            cancelled.select_region(rectangle_selection({0, 0, 1, 1}), "external selection");
            return runtime().bucket;
        };
        const auto stale = execute_consecutive_fill(cancelled, row, reentry);
        check(stale.stale && cancelled.data.active_plane()->raster->tiles.empty() &&
                  cancelled.region_selection.active(),
              "provider Document reentry keeps external operation and rejects BFIL publication");
        Document grid_reentry(make_document(3, 3));
        reentry = runtime();
        reentry.bucket_provider = [&](std::size_t) {
            grid_reentry.grid.origin = {1, 0};
            grid_reentry.commit_grid_move({0, 0}, "external grid");
            return runtime().bucket;
        };
        check(execute_consecutive_fill(grid_reentry, row, reentry).stale &&
                  grid_reentry.data.active_plane()->raster->tiles.empty() && grid_reentry.grid.origin[0] == 1 &&
                  grid_reentry.can_undo(),
              "Grid history reentry also invalidates BFIL publication while preserving external grid change");
        auto invalid = runtime();
        invalid.bucket.current_set = 2;
        data = make_document(2, 1);
        check(!apply_consecutive_fill(data, row, invalid).handled && data.active_plane()->raster->tiles.empty(),
              "invalid active bank rejects without clamping");
        for (int kind = 0; kind < 5; ++kind) {
            data = make_document(2, 1);
            auto& p = *data.active_plane();
            if (kind == 0)
                p.family = 0x20000001;
            if (kind == 1)
                p.common.opacity_mode = 4;
            if (kind == 2)
                p.raster->resolution = 72;
            if (kind == 3)
                p.opaque = true;
            if (kind == 4)
                p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
            const auto before = data;
            const auto failure = apply_consecutive_fill(data, row, runtime());
            check(!failure.handled && failure.changed_pixels == 0 &&
                      data.active_plane()->raster->tiles == before.active_plane()->raster->tiles,
                  "unsupported/malformed target rejects atomically");
        }
        data = make_document(2, 1);
        data.layers[0].common.x = 1;
        row.rows[0].x = std::numeric_limits<int>::min();
        check(!apply_consecutive_fill(data, row, runtime()).handled,
              "modern coordinate overflow rejects instead of signed wrapping");
        row.rows[0].x = 0;
        auto no_op_rows = item();
        no_op_rows.rows.resize(25001);
        data = make_document(1, 1);
        check(apply_consecutive_fill(data, no_op_rows, runtime()).completed, "large inactive row list completes");
        auto active = no_op_rows;
        active.rows.resize(2);
        for (auto& entry : active.rows) {
            entry.done = 1;
            entry.color = packed(red);
        }
        check(apply_consecutive_fill(data, active, runtime()).completed, "same-value fill rows complete");
        auto inactive_nan = make_document(2, 3);
        inactive_nan.base.lengths[15].value = std::bit_cast<double>(0x7ff8000000000055ull);
        Document nan_document(inactive_nan);
        check(execute_consecutive_fill(nan_document, row, runtime()).history_recorded,
              "stable inactive IEEE metadata does not make unchanged source stale");
        nan_document.undo();
        check(std::bit_cast<std::uint64_t>(nan_document.data.base.lengths[15].value) == 0x7ff8000000000055ull,
              "Undo retains inactive NaN payload bits");
        auto bad_fixed = runtime();
        bad_fixed.bucket.active_bucket().include.mode = IncludeFillMode::SpecifiedColors;
        bad_fixed.bucket.active_bucket().include.enabled[0] = 1;
        bad_fixed.bucket.active_bucket().include.primary_colors[0] = red;
        data = make_document(3, 3);
        check(!apply_consecutive_fill(data, row, bad_fixed).handled && data.active_plane()->raster->tiles.empty(),
              "BFIL rejects editable-primary extension instead of changing native fixed BGR slots");
        bad_fixed.shift_provider = [](std::size_t, std::size_t) { return true; };
        check(apply_consecutive_fill(data, row, bad_fixed).changed_pixels == 9,
              "Shift makes nonnative stored primary colors inactive without mutating them");
        for (int depth : {32, 64}) {
            auto framed = make_document(5, 5, depth);
            for (int index : {6, 7, 8, 9})
                framed.base.lengths[std::size_t(index)] = {1, 0, 144};
            auto center = item();
            center.rows = {{packed(red), 2, 2, 1, 0}};
            const auto inside = apply_consecutive_fill(framed, center, runtime());
            check(inside.changed_pixels == 9 && inside.damage[0].local == Rect{1, 1, 3, 3},
                  "native inner-frame four-margin work rectangle excludes surrounding pixels");
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 5; ++x)
                    check(framed.active_plane()->raster->pixel(x, y) ==
                              (x >= 1 && x <= 3 && y >= 1 && y <= 3 ? red : Pixel{}),
                          "independent5x5 inner nine-pixel literal");
            framed = make_document(5, 5, depth);
            for (int index : {6, 7, 8, 9})
                framed.base.lengths[std::size_t(index)] = {1, 0, 144};
            center.rows[0].x = 0;
            center.rows[0].y = 0;
            check(apply_consecutive_fill(framed, center, runtime()).changed_pixels == 25,
                  "seed outside document inner frame falls back to complete physical offscreen");
            framed = make_document(5, 5, depth);
            for (int index : {6, 7, 8, 9})
                framed.base.lengths[std::size_t(index)] = {1, 0, 144};
            framed.layers[0].common.x = 1;
            center.rows[0].x = 1;
            center.rows[0].y = 2;
            const auto shifted_frame = apply_consecutive_fill(framed, center, runtime());
            check(shifted_frame.changed_pixels == 9 && shifted_frame.damage[0].local == Rect{0, 1, 3, 3} &&
                      shifted_frame.damage[0].document == Rect{1, 1, 3, 3},
                  "owner origin translates native inner frame and document seed exactly once");
            framed = make_document(5, 5, depth);
            for (int index : {6, 7, 8, 9})
                framed.base.lengths[std::size_t(index)] = {1, 0, 144};
            framed.layers[0].common.x = 1;
            center.rows[0].x = 4;
            check(apply_consecutive_fill(framed, center, runtime()).changed_pixels == 25,
                  "half-open translated frame right edge uses physical fallback");
            framed = make_document(5, 5, depth);
            framed.layers[0].common.x = -2;
            center.rows[0].x = 0;
            check(!apply_consecutive_fill(framed, center, runtime()).handled &&
                      framed.active_plane()->raster->tiles.empty(),
                  "inner frame outside physical storage rejects without an invented clip");
            Raster dim_alpha(3, 3, 64), opaque(3, 3, 64);
            dim_alpha.set_pixel(0, 0, {0x1201, 0x3403, 0x5605, 1});
            opaque.set_pixel(0, 0, green);
            auto exact_light = runtime();
            exact_light.bucket.active_bucket().use_light_color = 1;
            exact_light.references_provider = [&](std::size_t) {
                return ConsecutiveFillReferences{{}, {{&dim_alpha}, {&opaque}}};
            };
            framed = make_document(3, 3, depth);
            center.rows[0].x = center.rows[0].y = 0;
            check(
                apply_consecutive_fill(framed, center, exact_light).changed_pixels == 9 &&
                    framed.active_plane()->raster->pixel(2, 2) ==
                        (depth == 32 ? Pixel::rgba8(18, 52, 86, 0) : Pixel{0x1201, 0x3403, 0x5605, 1}),
                "LightColor accepts alpha WORD1 before32 high-byte conversion and stops before opaque next reference");
        }
        std::cout << "Consecutive Fill contracts: " << checks << " checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Consecutive Fill contracts failed after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
