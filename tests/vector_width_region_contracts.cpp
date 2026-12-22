#include "vector_width_region_fixture.hpp"
#include "vector_joint_line_fixture.hpp"
#include "retas/line_volume.hpp"
#include "retas/vector_render.hpp"
#include <iostream>
#include <map>
#include <limits>

namespace {
using namespace retas;
using namespace retas_test::width_region;
int checks{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
        throw std::runtime_error(why);
}
// Give the horizontal archive an ordinary Stylos drawing child. Both
// platforms consume the same sparse node IDs, source bytes and gesture.
DocumentData platform_fixture(const Case& input) {
    auto data = decode_cel(fixture(32, input, false));
    data.dga = true;
    auto& plane = data.layers.front().planes.front();
    plane.family = 0x21210001;
    plane.common.flags[2] = 1;
    Writer top, lines, payload;
    retas_test::vector_refs(top, {0, 1});
    retas_test::vector_refs(top, {0});
    retas_test::vector_refs(lines, {0});
    payload.section(top.data);
    payload.section(lines.data);
    plane.specific = std::move(payload.data);
    return data;
}
void platform_drawing_width() {
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        const bool mac = platform == StylosInputPlatform::MacI386;
        const auto edit = [&](DocumentData d, LineVolumeSettings settings, Rect bounds, bool metric = false) {
            Document doc(std::move(d));
            const auto result = execute_stylos_line_volume(doc, settings, metric, bounds, nullptr, {}, platform);
            if (!result.performed)
                throw std::runtime_error("drawing width failed: " + result.error);
            return decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers.front());
        };
        auto source = cases.front();
        source.base = 0x41c00000;
        source.before.front().w = 0x3f000000;
        LineVolumeSettings whole;
        whole.whole_line = 1;
        whole.add_px = 1;
        auto added = edit(platform_fixture(source), whole, {0, 0, 128, 48});
        check(added.scales.front().value.scale_bits == (mac ? 0x3f555556u : 0x3f555555u),
              "whole variable-width addition");
        whole.type = 1;
        whole.sub_px = 1;
        source.before.front().w = 0x3eaaaaab;
        auto removed = edit(platform_fixture(source), whole, {0, 0, 128, 48});
        check(removed.scales.front().value.scale_bits == (mac ? 0u : 0x322aaaabu),
              "whole variable-width subtraction at zero");

        auto metric = platform_fixture(source);
        const double dpi = 0x1.9000006600000p+7;
        metric.base.dpi = metric.layers.front().common.resolution = dpi;
        metric.layers.front().planes.front().common.resolution = dpi * 16;
        whole.type = 4;
        whole.const_mm = .1;
        auto fixed = edit(std::move(metric), whole, {0, 0, 128, 48}, true);
        check(fixed.lines.front().value.half_width_bits == (mac ? 0x40c99327u : 0x40c99326u),
              "metric half-width conversion");

        LineVolumeSettings partial;
        partial.type = 2;
        partial.mult = 1;
        const auto& duplicate = *std::ranges::find_if(
            cases, [](const auto& c) { return std::string_view(c.name) == "duplicate_original_right"; });
        const auto& b = duplicate.roi;
        auto gap = edit(platform_fixture(duplicate), partial, {b[0], b[1], b[2], b[3]});
        check(std::ranges::count_if(gap.scales, [](const auto& r) { return r.value.parameter_bits == 0x3f400000u; }) ==
                  (mac ? 1 : 2),
              "native insertion compares the width parameter at native precision");
        source.length = 800;
        source.before.front().w = 0x3f000000;
        source.before.back().w = 0x3f800000;
        auto interpolation = edit(platform_fixture(source), partial, {1, 8, 30, 1});
        check(std::ranges::any_of(interpolation.scales,
                                  [&](const auto& r) {
                                      return r.value.parameter_bits == 0x3eaaaaabu &&
                                             r.value.scale_bits == (mac ? 0x3f2aaaaau : 0x3f2aaaabu);
                                  }),
              "width of an inserted node at one third");

        source.length = 384;
        source.before.insert(std::next(source.before.begin()), Node{7, 0x3d8f5c29, 0x3f000000, -1});
        auto curved = platform_fixture(source);
        auto geometry = decode_vector_line_archive(curved.layers.front());
        geometry.vertices.front().value.x = 160;
        geometry.subcurves.front().value.control_x = 224;
        geometry.models.front().value.flags &= ~1u;
        curved.layers.front().specific = encode_vector_line_archive(geometry);
        partial.mult = 2;
        auto clipped = edit(std::move(curved), partial, {10, 8, 10, 1});
        const auto key = std::ranges::find(clipped.scales, 7, &VectorPoolRecord<VectorLineScale>::index);
        check(key != clipped.scales.end() && key->value.scale_bits == (mac ? 0x3f000000u : 0x3f800000u),
              "platform curve evaluation decides whether the boundary row contains a width node");

        source.length = 50;
        auto mask_source = platform_fixture(source);
        auto mask_graph = decode_vector_line_archive(mask_source.layers.front());
        mask_graph.vertices.front().value.x = 2;
        mask_graph.subcurves.front().value.control_x = 26;
        mask_graph.models.front().value.flags &= ~1u;
        mask_source.layers.front().specific = encode_vector_line_archive(mask_graph);
        Document masked(std::move(mask_source));
        BinaryMask mask(128, 48);
        mask.set(2, 8);
        LineVolumeSettings set;
        set.whole_line = 1;
        set.type = 4;
        set.const_px = 7;
        const auto hit = execute_stylos_line_volume(masked, set, false, {2, 8, 1, 1}, &mask, {}, platform);
        check(hit.handled && hit.error.empty() && hit.performed != mac,
              "native mask sampling admits the whole line only on the matching platform");
    }
}
void drawing_replay() {
    auto graph = joint_oracle::cases.at(1).source;
    graph.planes = {{{0, 1}, {0}, {0}}, {{2, 3}, {1}, {1}}};
    auto data = decode_cel(joint_oracle::fixture(graph, 32));
    data.dga = true;
    for (auto& plane : data.layers[0].planes)
        plane.common.flags[2] = 1;
    Document doc(data);
    LineVolumeSettings settings;
    settings.type = 4;
    settings.const_px = 7;
    settings.whole_line = 1;
    const auto result = execute_scoped_line_volume(doc, settings, false, Rect{0, 0, 32, 32});
    check(result.history_recorded && result.vector_damage.size() == 2 && result.vector_damage[0].plane == 0 &&
              result.vector_damage[1].plane == 1,
          "drawing width records both damaged Vert children in saved order");
    const auto widths = [](const Layer& owner) {
        std::map<int, std::uint32_t> values;
        for (const auto& line : decode_vector_line_archive(owner).lines)
            values.emplace(line.index, line.value.half_width_bits);
        return values;
    };
    const auto original = widths(data.layers[0]), changed = widths(doc.data.layers[0]);
    check(original != changed, "Const width rewrites the stored drawing widths");
    const Bytes name{'L', 'V'};
    doc.data.layers[0].common.name = name;
    doc.undo();
    check(widths(doc.data.layers[0]) == original && doc.data.layers[0].common.name == name,
          "width Undo restores geometry while keeping a live drawing attribute");
    doc.redo();
    check(widths(doc.data.layers[0]) == changed && doc.data.layers[0].common.name == name,
          "width Redo restores geometry without replacing the live owner");
}
void mixed_dpi_drawing_scope() {
    auto data = decode_cel(joint_oracle::fixture(joint_oracle::cases.at(1).source, 32));
    data.dga = true;
    data.base.dpi = 72;
    auto& layer = data.layers.at(0);
    layer.common.x = 8;
    layer.common.y = 4;
    for (auto& plane : layer.planes)
        plane.common.flags[2] = 1;
    LineVolumeSettings settings;
    settings.type = 4;
    settings.const_px = 7;
    settings.whole_line = 1;
    const Rect box{6, 6, 1, 1};
    BinaryMask gesture(64, 64);
    gesture.set(6, 6);
    const auto run = [&](const BinaryMask* mask, double selection_dpi) {
        Document doc(data);
        if (selection_dpi > 0) {
            auto selected = rectangle_selection(box, {8, 4}, {64, 64});
            selected.carrier_dpi = selection_dpi;
            doc.set_region_selection(std::move(selected));
        }
        const auto result = execute_stylos_line_volume(doc, settings, false, box, mask);
        check(result.handled && !result.cancelled, "mixed-DPI canvas scope executes without an error");
        if (result.performed) {
            const auto g = decode_vector_line_archive(doc.data.layers[0]);
            check(std::bit_cast<float>(g.lines.at(0).value.half_width_bits) == 56 &&
                      std::bit_cast<float>(g.lines.at(1).value.half_width_bits) == 16,
                  "only the line at raw (64,128) changes width");
        }
        return result.history_recorded;
    };
    check(run(&gesture, 0), "mask pixel (6,6) binds to raw (64,128) at two owner pixels per mask pixel");
    check(!run(nullptr, 0), "unselected axis rectangle translates the Temp origin before scaling by sixteen");
    Document axis(data);
    const auto shifted = execute_stylos_line_volume(axis, settings, false, {8, 10, 1, 1});
    check(shifted.history_recorded, "axis LVOL maps (8,10) through Temp delta (-4,-2) to raw (64,128)");
    check(!run(&gesture, 144), "freehand selection finer than the gesture bitmap leaves the drawing untouched");
    check(run(nullptr, 144), "selected axis rectangle copies bits at unit offsets before probing raw coordinates");
}
void literal_packets() {
    for (int depth : {32, 64})
        for (const auto& c : cases) {
            const auto source = decode_cel(fixture(depth, c, false));
            const auto expected = encode_cel(decode_cel(fixture(depth, c, true)));
            Document doc(source);
            doc.set_region_selection(rectangle_selection({3, 4, 5, 6}, {0, 0}, {128, 48}));
            const auto selected = doc.region_selection;
            LineVolumeSettings s;
            s.type = c.type;
            s.whole_line = 0;
            s.add_px = s.sub_px = s.const_px = c.amount;
            s.mult = 1.25;
            s.div = .5;
            const bool metric = std::string(c.name) == "untouched_over5_no_normal";
            if (metric)
                s.add_mm = 25.4 / 144 * .25;
            const auto result =
                execute_scoped_line_volume(doc, s, metric, Rect{c.roi[0], c.roi[1], c.roi[2], c.roi[3]});
            check(result.handled && result.performed && result.history_recorded && !result.cancelled &&
                      result.changed_pixels == 0,
                  "native partial packet records one compound history edit");
            check(encode_cel(doc.data) == expected,
                  "complete partial width CEL equals independent RN53/F32 and pool literals");
            check(doc.region_selection == selected &&
                      decode_cel(expected).layers[0].specific == doc.data.layers[0].specific,
                  "explicit scope preserves document selection and persistent reopen bytes");
            const auto runtime = doc.data.layers[0].runtime_vector_high_water;
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source) && doc.region_selection == selected && !doc.can_undo(),
                  "partial Undo restores graph, profiles, raw words and runtime allocation state");
            doc.redo();
            check(encode_cel(doc.data) == expected && doc.data.layers[0].runtime_vector_high_water == runtime &&
                      doc.region_selection == selected,
                  "partial Redo restores full edit and live H");
            if (std::string(c.name) == "five_add") {
                doc = Document(source);
                BinaryMask mask(128, 48);
                mask.set(16, 8);
                const auto masked = execute_scoped_line_volume(doc, s, false, {}, &mask);
                check(masked.history_recorded && encode_cel(doc.data) == expected,
                      "native mask query accepts the SC and rewrites only its selected inserted node");
                doc = Document(source);
                const RasterSelection coverage({16, 8, 1, 1});
                const auto projected =
                    execute_scoped_line_volume(doc, s, false, {}, nullptr, {}, {}, LineEditCaller::Tool, coverage);
                check(projected.history_recorded && encode_cel(doc.data) == expected,
                      "projected immutable coverage is bound to actual partial editing");
                doc = Document(source);
                const auto clipped =
                    execute_scoped_line_volume(doc, s, false, Rect{0, 0, 128, 48}, nullptr, Rect{16, 8, 1, 1});
                check(clipped.history_recorded && encode_cel(doc.data) == expected,
                      "write scope intersects partial query and node selection");
            }
            if (std::string(c.name) == "duplicate_original_right") {
                check(!doc.data.has_unrendered_content(),
                      "native duplicate interior parameters stay consumable after edit and save");
                const auto raster = doc.data.composite();
                check(raster.pixel(72, 8) == Pixel::rgba8(0, 0, 255),
                      "saved duplicate profile renders an actual Line pixel");
                bool fresh = false;
                try {
                    (void)decode_vector_line_geometry(doc.data.layers[0], 0);
                } catch (const std::invalid_argument&) {
                    fresh = true;
                }
                check(fresh,
                      "public Fresh projection keeps strict parameters independently of native saved-node admission");
            }
        }
}
void normalize_and_prepare() {
    const auto& c = cases[3];
    for (int depth : {32, 64})
        for (int type = 0; type < 5; ++type) {
            auto source = decode_cel(fixture(depth, c, false));
            auto a = decode_vector_line_archive(source.layers[0]);
            a.lines[0].value.half_width_bits = 0x40000000;
            a.scales[0].value.scale_bits = a.scales[1].value.scale_bits = 0x40800000;
            if (type == 1) {
                a.scales.push_back({1, {0x41000000, 0x3f000000}, {}});
                a.subcurves[0].value.scales = {0, 1, 63};
            }
            for (int i = 1; i <= 2; ++i) {
                a.vertices.push_back({2 * i, {0, 128 + 128 * i, {i}}, {}});
                a.vertices.push_back({2 * i + 1, {256, 128 + 128 * i, {i}}, {}});
                a.subcurves.push_back(
                    {i,
                     {2 * i, 2 * i + 1, 0, 128 + 128 * i, i, i == 1 ? std::vector<int>{2, 3} : std::vector<int>{}},
                     {}});
                auto m = a.models[0];
                m.index = i;
                m.value.flags = 3;
                m.value.subcurves = {i};
                m.value.scalars = {0, 128 + 128 * i, 257, 129 + 128 * i, -24, 104 + 128 * i, 281, 153 + 128 * i};
                a.models.push_back(m);
                a.lines[0].value.members.push_back({i, 1});
            }
            a.scales.push_back({2, {0x41400000, 0}, {}});
            a.scales.push_back({3, {0x41400000, 0x3f800000}, {}});
            a.high_water[0] = 5;
            a.high_water[2] = a.high_water[3] = 2;
            a.lines[0].value.archived_bounds = {-32, 96, 545, 409};
            source.layers[0].planes[0].family = 0x21120001;
            Writer refs;
            refs.i32(1);
            refs.i32(0);
            source.layers[0].planes[0].specific = refs.data;
            source.layers[0].specific = encode_vector_line_archive(a);
            auto expected = a;
            expected.scales[0].value.scale_bits = expected.scales[1].value.scale_bits = 0x40200000;
            if (type == 1)
                expected.scales[2].value.scale_bits = 0x40a00000;
            else {
                expected.scales.push_back({1, {0x40a00000, 0x3f000000}, {}});
                expected.subcurves[0].value.scales = {0, 1, 63};
            }
            for (auto& n : expected.scales)
                if (n.index == 2 || n.index == 3)
                    n.value.scale_bits = 0x40f00000;
            expected.scales.push_back({4, {0x3f200000, 0}, {}});
            expected.scales.push_back({5, {0x3f200000, 0x3f800000}, {}});
            std::ranges::sort(expected.scales, {}, &VectorPoolRecord<VectorLineScale>::index);
            expected.high_water[1] = 63;
            expected.subcurves[2].value.scales = {4, 5};
            expected.lines[0].value.half_width_bits = 0x404ccccd;
            expected.lines[0].value.archived_bounds = {-24, 112, 529, 387};
            expected.models[0].value.scalars = {0, 128, 513, 129, -16, 112, 529, 145};
            expected.models[1].value.scalars = {0, 256, 257, 257, -24, 232, 281, 281};
            expected.models[2].value.scalars = {0, 384, 257, 385, -2, 382, 259, 387};
            for (auto& m : expected.models)
                m.value.flags = 1;
            Document doc(source);
            LineVolumeSettings s;
            s.type = type;
            s.whole_line = 0;
            s.add_px = 1;
            s.sub_px = 0;
            s.const_px = 2;
            s.mult = s.div = 2;
            const auto result = execute_scoped_line_volume(doc, s, false, Rect{16, 8, 1, 1});
            check(
                result.history_recorded && doc.data.layers[0].specific == encode_vector_line_archive(expected),
                "all five region modes normalize the whole LC including outside profiles and empty fixed SCs with exact literals");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source),
                  "whole-group partial normalization fully rolls back with Undo");
        }
    for (int depth : {32, 64}) {
        auto source = decode_cel(fixture(depth, cases[6], false));
        auto a = decode_vector_line_archive(source.layers[0]);
        a.models[0].value.flags = 3;
        a.vertices.push_back({2, {0, 256, {1}}, {}});
        a.vertices.push_back({3, {256, 256, {1}}, {}});
        a.subcurves.push_back({1, {2, 3, 0, 256, 1, {}}, {}});
        auto m = a.models[0];
        m.index = 1;
        m.value.subcurves = {1};
        m.value.scalars = {2048, 128, 2305, 129, -16, 240, 273, 273};
        a.models.push_back(m);
        a.lines[0].value.members.push_back({1, 1});
        a.lines[0].value.archived_bounds = {-16, 112, 785, 273};
        a.high_water[0] = 3;
        a.high_water[2] = a.high_water[3] = 1;
        source.layers[0].planes[0].family = 0x21120001;
        Writer refs;
        refs.i32(1);
        refs.i32(0);
        source.layers[0].planes[0].specific = refs.data;
        source.layers[0].specific = encode_vector_line_archive(a);
        auto expected = a;
        expected.models[0].value.flags = expected.models[1].value.flags = 1;
        expected.models[0].value.scalars = {0, 128, 769, 129, -16, 112, 785, 145};
        expected.models[1].value.scalars = {0, 256, 257, 257, -16, 240, 273, 273};
        expected.subcurves[0].value.scales = {0, 3, 4, 63};
        expected.subcurves[1].value.scales = {1, 2};
        expected.high_water[1] = 63;
        expected.scales.push_back({1, {0x3f800000, 0}, {}});
        expected.scales.push_back({2, {0x3f800000, 0x3f800000}, {}});
        expected.scales.push_back({3, {0x3f666666, 0x3eaaaaab}, {}});
        expected.scales.push_back({4, {0x3f333333, 0x3f2aaaab}, {}});
        std::ranges::sort(expected.scales, {}, &VectorPoolRecord<VectorLineScale>::index);
        LineVolumeSettings s;
        Document doc(source);
        const auto result = execute_scoped_line_volume(doc, s, false, Rect{16, 8, 16, 1});
        check(
            result.history_recorded && doc.data.layers[0].specific == encode_vector_line_archive(expected),
            "first fixed MC converts every member before the outside saved MC gate, allocating endpoint nodes before partial inserts");
    }
}
void safety_and_signed_zero() {
    for (int type : {1, 2, 3}) {
        auto data = decode_cel(fixture(32, cases[3], false));
        auto a = decode_vector_line_archive(data.layers[0]);
        a.scales[0].value.scale_bits = 0x80000000;
        data.layers[0].specific = encode_vector_line_archive(a);
        LineVolumeSettings s;
        s.type = type;
        s.sub_px = 0;
        s.mult = s.div = 1;
        check(apply_line_volume(data, s, false, Rect{0, 8, 16, 1}).performed &&
                  decode_vector_line_archive(data.layers[0]).scales[0].value.scale_bits == 0x80000000,
              "partial Sub0 and positive relative factors preserve negative zero");
    }
    for (int type = 0; type < 5; ++type) {
        auto data = decode_cel(fixture(64, cases[3], false));
        auto a = decode_vector_line_archive(data.layers[0]);
        a.lines[0].value.half_width_bits = 0;
        data.layers[0].specific = encode_vector_line_archive(a);
        const auto before = encode_cel(data);
        LineVolumeSettings s;
        s.type = type;
        s.mult = s.div = 2;
        const auto result = apply_line_volume(data, s, false, Rect{16, 8, 1, 1});
        if (type == 2 || type == 3) {
            const auto out = decode_vector_line_archive(data.layers[0]);
            check(result.performed && out.lines[0].value.half_width_bits == 0 &&
                      out.scales[1].value.scale_bits == 0x40000000,
                  "zero-base relative partial modes remain finite and rewrite profile nodes");
        } else
            check(!result.handled && !result.performed && encode_cel(data) == before,
                  "zero-base absolute partial modes reject atomically before publishing division output");
    }
    auto source = decode_cel(fixture(32, cases[3], false));
    for (int fault = 0; fault < 5; ++fault) {
        Document doc(source);
        LineVolumeSettings s;
        std::stop_source stop;
        std::optional<Rect> roi = Rect{16, 8, 1, 1};
        BinaryMask wrong(1, 1);
        const BinaryMask* mask = nullptr;
        if (fault == 0)
            stop.request_stop();
        if (fault == 1)
            roi = Rect{std::numeric_limits<int>::max(), 0, 1, 1};
        if (fault == 2)
            mask = &wrong;
        if (fault == 3)
            s.mult = std::numeric_limits<double>::infinity(), s.type = 2;
        if (fault == 4) {
            auto a = decode_vector_line_archive(doc.data.layers[0]);
            a.vertices[1].value.x = 2000000;
            a.models[0].value.scalars[2] = 2000001;
            a.lines[0].value.archived_bounds.right = 2000017;
            doc.data.layers[0].specific = encode_vector_line_archive(a);
            roi = Rect{1, 8, 120000, 1};
        }
        const auto before = encode_cel(doc.data);
        const auto runtime = doc.data.layers[0].runtime_vector_high_water;
        const auto result = execute_scoped_line_volume(doc, s, false, roi, mask, {}, stop.get_token());
        check(!result.performed && (result.cancelled || !result.handled) && !doc.can_undo() &&
                  encode_cel(doc.data) == before && doc.data.layers[0].runtime_vector_high_water == runtime,
              "cancelled, invalid, and node-budget-exhausted scope packets preserve full graph and history");
    }
}
void paint_owners() {
    for (int depth : {32, 64})
        for (auto family : {0x21200000u, 0x20800000u}) {
            auto source = retas_test::vector_paint_line_fixture(depth, family, 0x21220001);
            auto a = decode_vector_paint_archive(source.layers[0]);
            a.base.models[1].value.flags = 1;
            a.base.scales = {{0, {0x3f800000, 0x7fc12345}, {0xe1}},
                             {2, {0x3f800000, 0x3f000000}, {0xe2}},
                             {63, {0x3f800000, 0xffc54321}, {0xe3}}};
            a.base.high_water[1] = 99;
            a.base.subcurves[4].value.scales = {0, 2, 63};
            a.gradations = {{37, {0xde, 0xad, 0x81}, {0xef}}};
            a.textures = {{39, {0xff, 0, 0x80}, {0xab}}};
            a.face_high_water[4] = 37;
            a.face_high_water[5] = 39;
            source.layers[0].specific = encode_vector_paint_archive(a);
            auto expected = a;
            expected.base.scales[1].value.scale_bits = 0x3fc00000;
            expected.base.models[1].value.scalars = {128, 128, 385, 129, 104, 104, 409, 153};
            expected.base.lines[0].value.archived_bounds = {104, 104, 409, 153};
            LineVolumeSettings s;
            Document doc(source);
            const auto result = execute_scoped_line_volume(doc, s, false, Rect{16, 8, 1, 1});
            auto complete = source;
            complete.layers[0].specific = encode_vector_paint_archive(expected);
            complete.layers[0].runtime_vector_high_water[1] = 63;
            check(doc.data.layers[0].runtime_vector_high_water[1] == 63,
                  "width allocator starts at maximum active scale ID, independently of archived H99");
            check(result.history_recorded && encode_cel(doc.data) == encode_cel(complete),
                  "partial Paint/Select vertex-line aliases preserve Face plane and unrelated opaque materials");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source),
                  "partial Paint owner compound Undo restores complete material/Line graph");
        }
}
void native_menu() {
    for (int depth : {32, 64}) {
        const auto& c = cases[3];
        const auto source = decode_cel(fixture(depth, c, false)), expected = decode_cel(fixture(depth, c, true));
        LineVolumeSettings s;
        s.whole_line = 0;
        LineVolumeMenuPacket packet;
        for (auto state : {SelectionLayerState::FullPlane, SelectionLayerState::Rectangle, SelectionLayerState::Mask,
                           SelectionLayerState::VectorIndicated}) {
            Document doc(source);
            RegionSelection selected{state, {1, 8, 31, 1}, {0, 0}, {}, {128, 48}};
            if (state == SelectionLayerState::Mask || state == SelectionLayerState::VectorIndicated) {
                auto m = std::make_shared<BinaryMask>(128, 48);
                m->set(16, 8);
                selected.mask = m;
            }
            doc.set_region_selection(selected);
            const auto result = execute_line_volume_menu(doc, s, false, packet);
            check(result.history_recorded && encode_cel(doc.data) == encode_cel(expected) &&
                      doc.region_selection == selected,
                  "native menu states1/2 use stored bbox and3/4 use actual mask, preserving selection");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source) && doc.region_selection == selected,
                  "native menu Undo preserves exact selection carrier and source graph");
        }
        Document cleared(source);
        packet.reference_bounds = Rect{1, 8, 31, 1};
        check(execute_line_volume_menu(cleared, s, false, packet).history_recorded &&
                  encode_cel(cleared.data) == encode_cel(expected),
              "native cleared selection uses explicit reference offscreen bounds");
        Document translated(source);
        translated.data.layers[0].common.x = 20;
        translated.data.layers[0].common.y = -4;
        auto shifted = source;
        shifted.layers[0].common = translated.data.layers[0].common;
        auto shifted_expected = expected;
        shifted_expected.layers[0].common = translated.data.layers[0].common;
        translated.set_region_selection(rectangle_selection({16, 12, 31, 1}, {5, -8}, {128, 48}));
        packet.reference_bounds = {};
        check(execute_line_volume_menu(translated, s, false, packet).history_recorded &&
                  encode_cel(translated.data) == encode_cel(shifted_expected),
              "native bbox translates from reference-owner origin to target owner before native16x mapping");
        translated = Document(shifted);
        auto mask = std::make_shared<BinaryMask>(128, 48);
        mask->set(31, 12);
        RegionSelection selected{SelectionLayerState::Mask, {16, 12, 31, 1}, {5, -8}, mask, {128, 48}};
        translated.set_region_selection(selected);
        check(execute_line_volume_menu(translated, s, false, packet).history_recorded &&
                  encode_cel(translated.data) == encode_cel(shifted_expected),
              "native mask clip stays in carrier coordinates while its raw mapping uses origin difference");
        packet.application_flags = 0;
        Document inactive(source);
        inactive.set_region_selection(rectangle_selection({1, 8, 31, 1}, {}, {128, 48}));
        check(execute_line_volume_menu(inactive, s, false, packet).handled && !inactive.can_undo() &&
                  encode_cel(inactive.data) == encode_cel(source),
              "native flag0 with no vector indication and active selection exits without editing");
        Document fallback(source);
        auto direct = source;
        auto a = decode_vector_line_archive(source.layers[0]);
        for (auto& n : a.scales)
            n.value.scale_bits = 0x3fc00000;
        a.models[0].value.scalars = {0, 128, 513, 129, -24, 104, 537, 153};
        a.lines[0].value.archived_bounds = {-24, 104, 537, 153};
        direct.layers[0].specific = encode_vector_line_archive(a);
        check(execute_line_volume_menu(fallback, s, false, packet).history_recorded &&
                  encode_cel(fallback.data) == encode_cel(direct),
              "native cleared flag0 fallback is direct even when WholeLine is zero");
        Document moved(source);
        moved.set_region_selection(cleared_selection({-64, 0}, {16, 48}));
        packet.application_flags = 1;
        const auto skipped = execute_line_volume_menu(moved, s, false, packet);
        check(skipped.handled && !skipped.performed && !moved.can_undo() &&
                  encode_cel(moved.data) == encode_cel(source),
              "cleared native scope still uses its moved physical reference carrier rather than current owner frame");
        packet.reference_bounds = Rect{1, 8, 31, 1};
        packet.reference_origin = std::array{0, 0};
        check(execute_line_volume_menu(moved, s, false, packet).history_recorded &&
                  encode_cel(moved.data) == encode_cel(expected),
              "explicit native reference snapshots override moved cleared carrier geometry");
        packet.reference_bounds = {};
        packet.reference_origin = {};
        auto hidden = source;
        hidden.layers[0].common.flags[0] = 1;
        auto empty = hidden.layers[0].planes[0];
        empty.family = 0x21120001;
        Writer empty_refs;
        empty_refs.i32(0);
        empty.specific = empty_refs.data;
        empty.common.flags[1] = 0;
        hidden.layers[0].planes.push_back(empty);
        hidden.layers[0].current_plane = 1;
        Document hidden_current(hidden);
        check(!can_apply_line_volume(hidden, s, LineEditCaller::Tool) &&
                  can_apply_line_volume(hidden, s, LineEditCaller::Menu) &&
                  execute_line_volume_menu(hidden_current, s, false, packet).history_recorded,
              "native menu admits busy owner and hidden current empty plane while editing visible marked sibling");
        for (bool crossing : {false, true})
            for (bool direct_mode : {false, true}) {
                auto marked_source = source;
                auto a = decode_vector_line_archive(source.layers[0]);
                a.models[0].value.flags |= 0x10000;
                if (crossing) {
                    a.models[0].value.scalars[0] = a.models[0].value.scalars[1] = -1;
                    a.models[0].value.scalars[2] = a.models[0].value.scalars[3] = 1;
                }
                marked_source.layers[0].specific = encode_vector_line_archive(a);
                auto want = marked_source;
                if (crossing || direct_mode) {
                    for (auto& n : a.scales)
                        n.value.scale_bits = 0x3fc00000;
                    a.models[0].value.scalars = {0, 128, 513, 129, -24, 104, 537, 153};
                    a.lines[0].value.archived_bounds = {-24, 104, 537, 153};
                } else {
                    a.models[0].value.scalars = {0, 128, 513, 129, -16, 112, 529, 145};
                    a.lines[0].value.archived_bounds = {-16, 112, 529, 145};
                }
                want.layers[0].specific = encode_vector_line_archive(a);
                Document doc(marked_source);
                doc.set_region_selection({SelectionLayerState::Mask, {1, 8, 31, 1}, {}, {}, {128, 48}});
                packet.vector_indication = true;
                packet.application_flags = direct_mode ? 0x20 : 0;
                s.whole_line = direct_mode ? 0 : 1;
                const auto result = execute_line_volume_menu(doc, s, false, packet);
                check(
                    result.history_recorded && encode_cel(doc.data) == encode_cel(want),
                    "marked native menu skips selection binding; direct uses flag20, partial retains the zero-bbox saved MC gate independently of WholeLine");
                doc.undo();
                check(encode_cel(doc.data) == encode_cel(marked_source),
                      "marked no-node rewrite still owns complete cache/history Undo");
            }
        packet.vector_indication = false;
        packet.application_flags = 1;
        Document broken(source);
        broken.set_region_selection({SelectionLayerState::Mask, {1, 8, 31, 1}, {}, {}, {128, 48}});
        const auto result = execute_line_volume_menu(broken, s, false, packet);
        check(!result.handled && !result.performed && !broken.can_undo() &&
                  encode_cel(broken.data) == encode_cel(source),
              "ordinary masked menu refuses missing physical carrier atomically");
    }
}
void native_marked_groups() {
    for (int depth : {32, 64}) {
        auto source = decode_cel(fixture(depth, cases[3], false));
        auto a = decode_vector_line_archive(source.layers[0]);
        a.models[0].value.flags = 0x10001;
        a.vertices.push_back({2, {0, 256, {1}}, {}});
        a.vertices.push_back({3, {256, 256, {1}}, {}});
        a.scales.push_back({1, {0x3f800000, 0x7fc12345}, {0xe1}});
        a.scales.push_back({2, {0x3f800000, 0xffc54321}, {0xe2}});
        a.subcurves.push_back({1, {2, 3, 0, 256, 1, {1, 2}}, {}});
        auto m = a.models[0];
        m.index = 1;
        m.value.flags = 1;
        m.value.subcurves = {1};
        a.models.push_back(m);
        a.lines[0].value.members.push_back({1, 1});
        a.high_water[0] = 3;
        a.high_water[2] = a.high_water[3] = 1;
        for (auto& mc : a.models)
            mc.value.scalars = {2000, 2000, 2001, 2001, 3000, 3000, 3001, 3001};
        a.lines[0].value.archived_bounds = {4000, 4000, 4001, 4001};
        source.layers[0].specific = encode_vector_line_archive(a);
        source.layers[0].planes[0].family = 0x21120001;
        Writer refs;
        refs.i32(1);
        refs.i32(0);
        source.layers[0].planes[0].specific = refs.data;
        source.layers[0].common.flags[3] = 1;
        for (int type = 0; type < 5; ++type) {
            auto expected = a;
            const int inflate = type == 0 || type == 4 ? 24 : type == 2 ? 20 : 8;
            if (type <= 1)
                for (auto& n : expected.scales)
                    n.value.scale_bits = type == 0 ? 0x3fc00000 : 0x3f000000;
            if (type == 2 || type == 3)
                expected.lines[0].value.half_width_bits = type == 2 ? 0x41a00000 : 0x41000000;
            if (type == 4) {
                expected.lines[0].value.half_width_bits = 0x41c00000;
                expected.scales.clear();
                expected.high_water[1] = 63;
                for (auto& mc : expected.models)
                    mc.value.flags |= 2;
                for (auto& sc : expected.subcurves)
                    sc.value.scales.clear();
            }
            expected.models[0].value.scalars = {0,        128,           513,           129,
                                                -inflate, 128 - inflate, 513 + inflate, 129 + inflate};
            expected.models[1].value.scalars = {0,        256,           257,           257,
                                                -inflate, 256 - inflate, 257 + inflate, 257 + inflate};
            expected.lines[0].value.archived_bounds = {-inflate, 128 - inflate, 513 + inflate, 257 + inflate};
            auto complete = source;
            complete.layers[0].specific = encode_vector_line_archive(expected);
            LineVolumeSettings s;
            s.type = type;
            s.whole_line = 0;
            s.const_px = 3;
            s.mult = 1.25;
            s.div = .5;
            LineVolumeMenuPacket packet;
            packet.application_flags = 0x20;
            Document doc(source);
            doc.set_region_selection(rectangle_selection({100, 0, 1, 1}, {}, {128, 48}));
            const auto result = execute_line_volume_menu(doc, s, false, packet);
            check(
                result.history_recorded && encode_cel(doc.data) == encode_cel(complete) &&
                    doc.data.layers[0].common.flags[3] == 1,
                "native marked direct uses persisted owner indication, bypasses every saved ROI gate and edits unmarked MC members in all five modes");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(source),
                  "marked direct full-group edit preserves original saved caches and indication with Undo");
        }
        auto fixed_source = source;
        auto expected = a;
        expected.models[0].value.flags |= 2;
        expected.models[1].value.flags |= 2;
        expected.subcurves[1].value.scales.clear();
        fixed_source.layers[0].specific = encode_vector_line_archive(expected);
        expected.models[0].value.flags &= ~2u;
        expected.models[1].value.flags &= ~2u;
        expected.scales.push_back({3, {0x3f800000, 0}, {}});
        expected.scales.push_back({4, {0x3f800000, 0x3f800000}, {}});
        std::ranges::sort(expected.scales, {}, &VectorPoolRecord<VectorLineScale>::index);
        expected.subcurves[1].value.scales = {3, 4};
        expected.high_water[1] = 63;
        expected.models[0].value.scalars = {0, 128, 513, 129, -16, 112, 529, 145};
        expected.models[1].value.scalars = {0, 256, 257, 257, -16, 240, 273, 273};
        expected.lines[0].value.archived_bounds = {-16, 112, 529, 273};
        auto complete = fixed_source;
        complete.layers[0].specific = encode_vector_line_archive(expected);
        LineVolumeMenuPacket packet;
        packet.application_flags = 0;
        LineVolumeSettings s;
        s.whole_line = 1;
        Document doc(fixed_source);
        const auto result = execute_line_volume_menu(doc, s, false, packet);
        check(
            result.history_recorded && encode_cel(doc.data) == encode_cel(complete) &&
                doc.data.layers[0].runtime_vector_high_water[1] == 63,
            "marked partial first-fixed conversion allocates empty outside profiles before rejecting zero-bbox MC gates and still performs full cache/history");
        packet.vector_indication = false;
        doc = Document(source);
        doc.set_region_selection(rectangle_selection({100, 0, 1, 1}, {}, {128, 48}));
        check(!execute_line_volume_menu(doc, s, false, packet).performed && !doc.can_undo() &&
                  encode_cel(doc.data) == encode_cel(source),
              "explicit false latch snapshot overrides persisted owner indication without clearing it");
    }
    auto paint = retas_test::vector_paint_line_fixture();
    paint.layers[0].common.flags[3] = 1;
    auto a = decode_vector_paint_archive(paint.layers[0]);
    a.faces[0].value.flags |= 0x10000;
    paint.layers[0].specific = encode_vector_paint_archive(a);
    Document doc(paint);
    LineVolumeSettings s;
    LineVolumeMenuPacket packet;
    packet.application_flags = 0;
    check(!execute_line_volume_menu(doc, s, false, packet).performed && !doc.can_undo() &&
              encode_cel(doc.data) == encode_cel(paint),
          "Face-only indication latch does not invent a marked Line candidate");
    for (int fault = 0; fault < 3; ++fault) {
        const auto source = decode_cel(fixture(64, cases[3], false));
        Document doc(source);
        LineVolumeSettings s;
        check(execute_line_volume(doc, s, false).history_recorded,
              "native menu failure fixture retains an earlier real history edit");
        const auto before = encode_cel(doc.data);
        const auto runtime = doc.data.layers[0].runtime_vector_high_water;
        LineVolumeMenuPacket packet;
        std::stop_source stop;
        if (fault == 0)
            stop.request_stop();
        if (fault == 1)
            packet.reference_origin = std::array{std::numeric_limits<int>::max(), 0};
        if (fault == 2) {
            auto mask = std::make_shared<BinaryMask>(1, 1);
            doc.set_region_selection({SelectionLayerState::Mask, {1, 8, 31, 1}, {}, mask, {128, 48}});
        }
        const auto selected = doc.region_selection;
        const auto result = execute_line_volume_menu(doc, s, false, packet, stop.get_token());
        check(
            !result.performed && (result.cancelled || !result.handled) && encode_cel(doc.data) == before &&
                doc.data.layers[0].runtime_vector_high_water == runtime && doc.region_selection == selected,
            "native menu cancelled/overflow/mismatched carrier packet preserves complete content, live H and selection");
        doc.undo();
        check(encode_cel(doc.data) == encode_cel(source) && !doc.can_undo(),
              "failed native menu preserves the prior history without adding an entry");
    }
}
}  // namespace
int main() {
    try {
        platform_drawing_width();
        drawing_replay();
        mixed_dpi_drawing_scope();
        literal_packets();
        normalize_and_prepare();
        safety_and_signed_zero();
        paint_owners();
        native_menu();
        native_marked_groups();
        std::cout << checks << " vector partial width behavior checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
