#include "retas/stylos_line_push.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_joint_line_fixture.hpp"
#include <bit>
#include <iostream>
#include <stdexcept>

using namespace retas;
namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
DocumentData drawing(bool second = false, bool separate = false) {
    joint_oracle::Graph g{};
    g.planes.resize(separate ? 2 : 1);
    const auto add = [&](int y, int plane) {
        int id = int(g.lines.size()), a = id * 2, b = a + 1;
        std::array<int, 4> center{128, y, 641, y + 1}, bounds{112, y - 16, 657, y + 17};
        g.vertices.push_back({a, 128, y, {id}, {}});
        g.vertices.push_back({b, 640, y, {id}, {}});
        g.subs.push_back({id, a, b, 384, y, id, {}, {}});
        g.models.push_back({id, {id}, id, 3, center, bounds, {}});
        g.lines.push_back({id, {{id, 1}}, 0x41800000u, 0xffff00000000ffffull, bounds, {}});
        auto& p = g.planes[plane];
        p.vertices.push_back(a);
        p.vertices.push_back(b);
        p.models.push_back(id);
        p.lines.push_back(id);
        g.high_water = {b, -1, id, id, -1, id};
    };
    add(256, 0);
    if (second)
        add(288, separate ? 1 : 0);
    auto data = decode_cel(joint_oracle::fixture(g, 32));
    data.dga = true;
    for (auto& plane : data.layers[0].planes)
        plane.common.color = 0xffff00000000ffffull;
    return data;
}
void modes(StylosInputPlatform platform) {
    for (auto mode :
         {LinePushMode::FixedEnds, LinePushMode::FixedFarEnd, LinePushMode::FreeEnds, LinePushMode::Translate}) {
        Document doc(drawing());
        auto before = encode_cel(doc.data);
        LinePushSettings settings;
        settings.mode = mode;
        settings.area_px = 1;
        StylosLinePushSession session(doc, settings, false, {384, 256}, platform);
        check(session.hit(), "center hit");
        auto damage = session.move({384, 272});
        check(damage.width > 0 && damage.height > 0, "held damage");
        auto held = decode_vector_line_archive(session.preview_data().layers[0]);
        // cos^2(256/1600 * pi/2) * 16 truncates to 15.
        const int a = mode == LinePushMode::Translate ? 16 : mode == LinePushMode::FixedEnds ? 0 : 15;
        const int b = mode == LinePushMode::Translate ? 16 : mode == LinePushMode::FreeEnds ? 15 : 0;
        check(held.vertices[0].value.y == 256 + a && held.vertices[1].value.y == 256 + b,
              "end constraints and right-end tie");
        check(held.subcurves[0].value.control_y == 272, "center receives full delta");
        check(encode_cel(doc.data) == before && !doc.can_undo(), "held edits private");
        auto result = session.finish({384, 272});
        check(result.hit && result.performed && result.history_recorded && doc.can_undo(), "release owns one edit");
        auto saved = encode_cel(doc.data);
        check(encode_cel(decode_cel(saved)) == saved, "saved DGA reopens");
        doc.undo();
        check(encode_cel(doc.data) == before && !doc.can_undo(), "exact single undo");
        doc.redo();
        check(encode_cel(doc.data) == saved, "exact redo");
    }
}
void scope() {
    LinePushSettings options;
    options.mode = LinePushMode::Translate;
    options.area_px = 2;
    for (bool separate : {false, true}) {
        Document doc(drawing(true, separate));
        doc.data.active_plane()->common.flags[2] = 0;
        StylosLinePushSession session(doc, options, false, {384, 256});
        auto r = session.finish({400, 272});
        check(r.performed, "unmarked current plane");
        auto g = decode_vector_line_archive(doc.data.layers[0]);
        check(g.vertices[0].value.x == 144 && g.vertices[2].value.x == (separate ? 128 : 144),
              "inclusive radius and active plane scope");
        doc.undo();
        const auto before = encode_cel(doc.data);
        StylosLinePushSession miss(doc, options, false, {384, 600});
        check(!miss.hit() && !miss.finish({384, 256}).history_recorded && doc.can_redo(), "miss retains redo");
        StylosLinePushSession cancel(doc, options, false, {384, 256});
        cancel.move({394, 268});
        cancel.cancel();
        check(encode_cel(doc.data) == before && doc.can_redo(), "cancel retains drawing and redo");
        StylosLinePushSession click(doc, options, false, {384, 256});
        check(click.finish({384, 256}).history_recorded && doc.can_undo() && !doc.can_redo(),
              "hit click records history");
    }
}
void original_win32_drag() {
    auto data = make_document(256, 256, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    Document source(std::move(data));
    LineToolSettings line;
    line.pen_width_px = 3;
    LineCurveToolSession draw(source, VectorLineCurveKind::Line, line, 0xffff000000000000ull, false);
    check(draw.begin_raw({1024, 2048}).accepted && draw.release_endpoint_raw({3072, 2048}).performed,
          "control drawing");
    // Values from the saved original Stylos 2.6.0.0 DGA for each radio button.
    struct Saved {
        int first_y, control_y, last_y, flags, top, bottom;
    };
    constexpr std::array<Saved, 4> original{{{2048, 2192, 2048, 2, 2024, 2217},
                                             {2195, 2192, 2048, 2, 2024, 2220},
                                             {2195, 2195, 2048, 2, 2024, 2220},
                                             {2240, 2240, 2240, 3, 2216, 2265}}};
    for (size_t i = 0; i < original.size(); ++i) {
        Document doc(source.data);
        LinePushSettings settings;
        settings.mode = LinePushMode(i);
        StylosLinePushSession gesture(doc, settings, false, {1536, 2048});
        auto result = gesture.finish({1536, 2240});
        check(result.history_recorded, "native hit history");
        const auto saved = encode_cel(doc.data);
        const auto g = decode_vector_line_archive(decode_cel(saved).layers.front());
        const auto expected = original[i];
        check(g.lines.size() == 1 && g.subcurves.size() == 1 && g.vertices.size() == 2 && g.models.size() == 1,
              "original topology after release");
        check(g.vertices[0].value.x == 1024 && g.vertices[0].value.y == expected.first_y &&
                  g.subcurves[0].value.control_x == 2048 && g.subcurves[0].value.control_y == expected.control_y &&
                  g.vertices[1].value.x == 3072 && g.vertices[1].value.y == expected.last_y,
              "original saved centers");
        check(g.models[0].value.flags == unsigned(expected.flags) &&
                  g.lines[0].value.archived_bounds == VectorBounds{1000, expected.top, 3097, expected.bottom},
              "original saved bounds and flags");
        doc.undo();
        check(doc.data.layers[0].specific == source.data.layers[0].specific, "original undo graph");
        doc.redo();
        check(encode_cel(doc.data) == saved, "native single-line redo");
    }
}
void captured_anchors(StylosInputPlatform platform, bool quarter_turn = false) {
    auto data = drawing();
    auto& layer = data.layers.front();
    auto g = decode_vector_line_archive(layer);
    g.vertices[0].value.x = 128;
    g.vertices[0].value.y = 128;
    g.vertices[1].value.x = 192;
    g.vertices[1].value.y = 128;
    auto& model = g.models[0].value;
    model.flags |= 0x10;
    model.crosspoints = {0, -1};
    model.scalars = {128, 128, 193, 129, 112, 112, 209, 145};
    auto& sub = g.subcurves[0].value;
    sub.control_x = 160;
    sub.control_y = 128;
    g.lines[0].value.archived_bounds = {112, 112, 209, 145};
    VectorCrosspoint cp;
    cp.words = {3, 3, 0, 0, 128, 120, 0, 0, 128, 128, 0, 0, 128, 136};
    g.crosspoints.push_back({0, cp, {}});
    g.high_water[4] = 0;
    if (quarter_turn) {
        g.vertices[0].value.x = 16;
        g.vertices[1].value.x = 80;
        g.vertices[0].value.y = g.vertices[1].value.y = sub.control_y = 32;
        sub.control_x = 48;
        model.scalars = {16, 32, 81, 33, 0, 16, 97, 49};
        g.lines[0].value.archived_bounds = {0, 16, 97, 49};
        g.crosspoints[0].value.words = {3, 3, 0, 0, 16, 24, 0, 0, 16, 32, 0, 0, 16, 40};
    }
    layer.specific = encode_vector_line_archive(g);
    Document doc(std::move(data));
    LinePushSettings opts;
    opts.area_px = 1;
    StylosLinePushSession session(doc, opts, false,
                                  quarter_turn ? VectorFaceVertex{48, 32} : VectorFaceVertex{160, 128}, platform);
    session.move(quarter_turn ? VectorFaceVertex{16, 64} : VectorFaceVertex{160, 160});
    const auto edited = decode_vector_line_archive(session.preview_data().layers[0]);
    const auto& words = edited.crosspoints.at(0).value.words;
    if (quarter_turn) {
        check(words[4] == 24 && words[5] == 31 && words[12] == 8 && words[13] == 32,
              "absolute rotation matrix rounds at the one-unit boundary");
        return;
    }
    check(words[4] == 133 && words[5] == 122 && words[8] == 128 && words[9] == 128 && words[12] == 122 &&
              words[13] == 133,
          "captured cut anchors rotate about the fixed endpoint");
}
void curved_body_and_reverse_member() {
    auto data = drawing();
    auto& layer = data.layers.front();
    auto graph = decode_vector_line_archive(layer);
    graph.vertices[0].value = {128, 128, {0}};
    graph.vertices[1].value = {256, 128, {0}};
    auto& sub = graph.subcurves[0].value;
    sub.control_x = 192;
    sub.control_y = 32;
    auto& model = graph.models[0].value;
    model.flags = 2;
    model.scalars = {128, 32, 257, 129, 112, 16, 273, 145};
    graph.lines[0].value.archived_bounds = {112, 16, 273, 145};
    layer.specific = encode_vector_line_archive(graph);
    LinePushSettings settings;
    settings.mode = LinePushMode::Translate;
    settings.area_px = 2;
    Document doc(std::move(data));
    StylosLinePushSession handle(doc, settings, false, {192, 32});
    check(!handle.finish({192, 32}).hit, "a detached Bezier control handle does not count as a body hit");
    StylosLinePushSession body(doc, settings, false, {192, 80});
    check(body.hit(), "curve centerline is inside the grab radius");
    body.move({224, 64});
    const auto held = decode_vector_line_archive(body.preview_data().layers[0]);
    check(held.subcurves.at(0).value.control_x == 224 && held.subcurves[0].value.control_y == 16 &&
              held.vertices[0].value.x == 160 && held.vertices[1].value.y == 112,
          "translate preserves the held quadratic");
    check(body.finish({224, 64}).history_recorded, "curve drag normalizes and binds on release");

    auto reversed = drawing();
    auto g = decode_vector_line_archive(reversed.layers.front());
    g.lines[0].value.members[0].selector = 0;
    reversed.layers.front().specific = encode_vector_line_archive(g);
    Document reverse_doc(std::move(reversed));
    settings.mode = LinePushMode::FixedFarEnd;
    StylosLinePushSession reverse(reverse_doc, settings, false, {384, 256});
    reverse.move({384, 272});
    const auto moved = decode_vector_line_archive(reverse.preview_data().layers[0]);
    check(moved.vertices[0].value.y == 256 && moved.vertices[1].value.y == 271,
          "equal-distance fixed-end selection follows reversed member order");
}
void shared_vertex_translation() {
    joint_oracle::Graph g{};
    g.vertices = {{0, 128, 256, {0}, {}}, {1, 384, 256, {0, 1}, {}}, {2, 640, 256, {1}, {}}};
    g.subs = {{0, 0, 1, 256, 256, 0, {}, {}}, {1, 1, 2, 512, 256, 1, {}, {}}};
    g.models = {{0, {0}, 0, 3, {128, 256, 385, 257}, {112, 240, 401, 273}, {}},
                {1, {1}, 1, 3, {384, 256, 641, 257}, {368, 240, 657, 273}, {}}};
    g.lines = {{0, {{0, 1}}, 0x41800000u, 0, {112, 240, 401, 273}, {}},
               {1, {{1, 1}}, 0x41800000u, 0, {368, 240, 657, 273}, {}}};
    g.planes = {{{0, 1, 2}, {0, 1}, {0, 1}}};
    g.high_water = {2, -1, 1, 1, -1, 1};
    auto source = decode_cel(joint_oracle::fixture(g, 32));
    source.dga = true;
    Document doc(std::move(source));
    LinePushSettings settings;
    settings.mode = LinePushMode::Translate;
    settings.area_px = 1;
    StylosLinePushSession session(doc, settings, false, {384, 256});
    session.move({384, 272});
    const auto held = decode_vector_line_archive(session.preview_data().layers[0]);
    check(held.vertices[0].value.y == 272 && held.vertices[1].value.y == 288 && held.vertices[2].value.y == 272,
          "each grabbed line translates its incidence of a shared vertex");
}
void native_history_order() {
    joint_oracle::Graph g{};
    g.planes.resize(1);
    auto& child = g.planes[0];
    const auto add = [&](int left, int right, int y) {
        const int id = int(g.lines.size()), a = 2 * id, b = a + 1;
        g.vertices.push_back({a, left, y, {id}, {}});
        g.vertices.push_back({b, right, y, {id}, {}});
        g.subs.push_back({id, a, b, (left + right) / 2, y, id, {}, {}});
        const std::array<int, 4> center{left, y, right + 1, y + 1}, stroke{left - 16, y - 16, right + 17, y + 17};
        g.models.push_back({id, {id}, id, 3, center, stroke, {}});
        g.lines.push_back({id, {{id, 1}}, 0x41800000u, 0, stroke, {}});
        child.vertices.insert(child.vertices.end(), {a, b});
        child.models.push_back(id);
        g.high_water = {b, -1, id, id, -1, id};
    };
    add(128, 640, 256);  // grabbed and moved down
    add(128, 640, 600);  // outside the history window
    add(200, 260, 320);  // inside the window, outside the grab radius
    add(0, 800, 352);    // crosses the window but extends beyond its sides
    child.lines = {2, 3, 0, 1};
    auto data = decode_cel(joint_oracle::fixture(g, 32));
    data.dga = true;
    Document doc(std::move(data));
    LinePushSettings settings;
    settings.mode = LinePushMode::Translate;
    settings.area_px = 1;
    StylosLinePushSession session(doc, settings, false, {384, 256});
    const auto order = [&] { return vector_line_plane_references(*doc.data.active_plane()); };
    check(session.finish({384, 384}).history_recorded && order() == child.lines, "drag does not change plane order");
    // Win32 6341B0 removes completely contained lines. 634030 appends
    // the captured list in its saved traversal order, after the survivors.
    const std::vector<int> expected{3, 1, 2, 0};
    doc.undo();
    check(order() == expected, "undo appends contained lines in captured order");
    doc.redo();
    check(order() == expected, "redo preserves the survivor prefix and captured order");
}
void translate_crosspoint_fields() {
    auto data = drawing();
    auto& owner = data.layers.front();
    auto graph = decode_vector_line_archive(owner);
    auto& model = graph.models.front().value;
    model.flags |= 0x10;
    model.crosspoints = {0, -1};
    const VectorCrosspoint cp{
        {3, 3, 0, 0, 128, 240, std::bit_cast<unsigned>(-8), 17, 128, 256, 41, std::bit_cast<unsigned>(-9), 128, 272}};
    graph.crosspoints.push_back({0, cp, {}});
    graph.high_water[4] = 0;
    owner.specific = encode_vector_line_archive(graph);
    Document doc(std::move(data));
    LinePushSettings settings;
    settings.mode = LinePushMode::Translate;
    settings.area_px = 1;
    StylosLinePushSession push(doc, settings, false, {384, 256});
    push.move({352, 272});
    auto expected = cp.words;
    for (int i = 4; i < 14; i += 2) {
        expected[i] -= 32;
        expected[i + 1] += 16;
    }
    const auto held = decode_vector_line_archive(push.preview_data().layers[0]);
    check(held.crosspoints.size() == 1 && held.crosspoints[0].value.words == expected,
          "translation shifts both anchors, both unused control pairs and the center");
    check(push.finish({352, 272}).history_recorded, "cut-end translation commits");
    const auto saved = encode_cel(doc.data);
    auto reopened = decode_vector_line_archive(decode_cel(saved).layers[0]);
    const auto& words = reopened.crosspoints.at(0).value.words;
    check(words[6] == expected[6] && words[7] == expected[7] && words[10] == expected[10] && words[11] == expected[11],
          "unused crosspoint controls retain their translated coordinates after normalization and save");
}
void platform_release_normalization() {
    for (int kind = 0; kind < 3; ++kind) {
        joint_oracle::Graph g{};
        unsigned width = std::bit_cast<unsigned>(16.f);
        VectorFaceVertex point{};
        if (kind == 0) {
            // Consecutive tangents (26,-9) and (240,-277) straddle 30°.
            g.vertices = {{0, 128, 480, {0}, {}}, {1, 394, 194, {0}, {}}};
            g.subs = {{0, 0, 1, 154, 471, 0, {}, {}}};
            g.models = {{0, {0}, 0, 2, {128, 194, 395, 481}, {112, 178, 411, 497}, {}}};
            g.planes = {{{0, 1}, {0}, {0}}};
            g.high_water = {1, -1, 0, 0, -1, 0};
            point = {128, 480};
        } else {
            // The 8 px example has a 154° limit. In the other example
            // both hosts return the same headings but fold the gap differently.
            const VectorFaceVertex u = kind == 1 ? VectorFaceVertex{23, 26} : VectorFaceVertex{-16, 0};
            const VectorFaceVertex v = kind == 1 ? VectorFaceVertex{-70, -29} : VectorFaceVertex{32, 16};
            point = {512, 512};
            const int x = point.x, y = point.y;
            width = kind == 1 ? std::bit_cast<unsigned>(64.f) : 0x425bd640u;
            g.vertices = {
                {0, x + 2 * u.x, y + 2 * u.y, {0}, {}}, {1, x, y, {0, 1}, {}}, {2, x + 2 * v.x, y + 2 * v.y, {1}, {}}};
            g.subs = {{0, 0, 1, x + u.x, y + u.y, 0, {}, {}}, {1, 1, 2, x + v.x, y + v.y, 0, {}, {}}};
            const std::array<int, 4> center{x + 2 * std::min({0, u.x, v.x}), y + 2 * std::min({0, u.y, v.y}),
                                            x + 2 * std::max({0, u.x, v.x}) + 1, y + 2 * std::max({0, u.y, v.y}) + 1};
            int h = int(std::bit_cast<float>(width));
            const std::array<int, 4> stroke{center[0] - h, center[1] - h, center[2] + h, center[3] + h};
            g.models = {{0, {0, 1}, 0, 3, center, stroke, {}}};
            g.planes = {{{0, 1, 2}, {0}, {0}}};
            g.high_water = {2, -1, 1, 0, -1, 0};
        }
        g.lines = {{0, {{0, 1}}, width, 0, g.models[0].stroke, {}}};
        for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            auto data = decode_cel(joint_oracle::fixture(g, 32));
            data.dga = true;
            Document doc(std::move(data));
            LinePushSettings settings;
            settings.mode = LinePushMode::Translate;
            settings.area_px = 1;
            StylosLinePushSession push(doc, settings, false, point, platform);
            check(push.finish(point).history_recorded, "a clicked line reaches the release normalizer");
            const auto graph = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers[0]);
            const bool mac = platform == StylosInputPlatform::MacI386;
            if (kind == 0)
                check(graph.subcurves.size() == (mac ? 2u : 1u),
                      "subcurve subdivision uses the host thirty-degree angle");
            else
                check(graph.models.size() == (mac ? 1u : 2u) &&
                          graph.lines[0].value.members.size() == graph.models.size(),
                      "width-dependent normalization uses the host model angle");
            doc.undo();
            doc.redo();
            const auto replay = decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers[0]);
            check(replay.models.size() == graph.models.size() && replay.subcurves.size() == graph.subcurves.size() &&
                      replay.vertices.size() == graph.vertices.size(),
                  "redo restores the normalized topology");
            for (size_t i = 0; i < graph.subcurves.size(); ++i) {
                const auto& before = graph.subcurves[i].value;
                const auto& after = replay.subcurves[i].value;
                check(after.vertex_a == before.vertex_a && after.vertex_b == before.vertex_b &&
                          after.control_x == before.control_x && after.control_y == before.control_y,
                      "redo restores normalized controls and endpoint references");
            }
        }
    }
}
void platform_saved_junction() {
    const auto source = [] {
        joint_oracle::Graph g{};
        g.vertices = {{0, 32, 1000, {0, 1}, {}}, {1, 933, 39, {0}, {}}, {2, 948, 23, {1}, {}}};
        g.subs = {{0, 0, 1, 482, 519, 0, {}, {}}, {1, 0, 2, 490, 511, 1, {}, {}}};
        g.models = {{0, {0}, 0, 3, {32, 39, 934, 1001}, {0, 7, 966, 1033}, {}},
                    {1, {1}, 1, 3, {32, 23, 949, 1001}, {0, -9, 981, 1033}, {}}};
        g.lines = {{0, {{0, 1}}, 0x42000000u, 0, g.models[0].stroke, {}},
                   {1, {{1, 1}}, 0x42000000u, 0, g.models[1].stroke, {}}};
        g.planes = {{{0, 1, 2}, {0, 1}, {0, 1}}};
        g.high_water = {2, -1, 1, 1, -1, 1};
        auto data = decode_cel(joint_oracle::fixture(g, 32));
        data.dga = true;
        return data;
    };
    for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        Document doc(source());
        LinePushSettings settings;
        settings.mode = LinePushMode::Translate;
        settings.area_px = 1;
        StylosLinePushSession session(doc, settings, false, {32, 1000}, platform);
        check(session.finish({32, 1000}).history_recorded, "native shared-end release");
        const auto expected = platform == StylosInputPlatform::Win32 ? 2u : 0u;
        const auto count = [&] {
            return decode_vector_line_archive(decode_cel(encode_cel(doc.data)).layers[0]).crosspoints.size();
        };
        check(count() == expected, "canonical DGA carries the crosspoint count selected by native direction keys");
        doc.undo();
        check(count() == 0, "undo restores the original bare junction");
        doc.redo();
        check(count() == expected, "redo reinstates the host-specific junction");
    }
}
void invalidated_gestures() {
    Document doc(drawing(true, true));
    LinePushSettings settings;
    settings.mode = LinePushMode::Translate;
    const auto before = doc.data.layers[0].specific;
    StylosLinePushSession stale(doc, settings, false, {384, 256});
    stale.move({390, 264});
    doc.data.layers[0].current_plane = 1;
    bool rejected = false;
    try {
        stale.finish({394, 268});
    } catch (const std::logic_error&) {
        rejected = true;
    }
    check(rejected && doc.data.layers[0].specific == before && !doc.can_undo(),
          "switching the active child drops the held edit");
    doc.data.layers[0].current_plane = 0;
    StylosLinePushSession display(doc, settings, false, {384, 256});
    rejected = false;
    try {
        display.finish({400, 288}, {}, [](const DocumentData&) { throw std::runtime_error("display unavailable"); });
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected && doc.data.layers[0].specific == before && !doc.can_undo(),
          "display failure precedes geometry and history publication");
    std::stop_source stop;
    StylosLinePushSession cancelled(doc, settings, false, {384, 256});
    stop.request_stop();
    rejected = false;
    try {
        cancelled.move({394, 268}, stop.get_token());
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected && !cancelled.hit() && !doc.can_undo(), "cancelled move invalidates private state");
}
void metric_tie() {
    auto data = drawing();
    // At 25.4 owner DPI, 1.53125 mm spans 24.5 raw units.
    data.layers[0].common.resolution = 25.4;
    data.active_plane()->common.resolution = 25.4 * 16;
    LinePushSettings settings;
    settings.area_mm = 1.53125;
    settings.mode = LinePushMode::Translate;
    Document doc(std::move(data));
    StylosLinePushSession win(doc, settings, true, {384, 281}, StylosInputPlatform::Win32);
    StylosLinePushSession mac(doc, settings, true, {384, 281}, StylosInputPlatform::MacI386);
    check(!win.hit() && mac.hit(), "metric hit radius uses the host's conversion at a half unit");
}
void packet_truncation() {
    LinePushSettings options;
    options.mode = LinePushMode::FreeEnds;
    Document doc(drawing());
    StylosLinePushSession multi(doc, options, false, {384, 256});
    multi.move({384, 257});
    multi.move({384, 258});
    auto stepped = decode_vector_line_archive(multi.preview_data().layers[0]);
    multi.cancel();
    StylosLinePushSession single(doc, options, false, {384, 256});
    single.move({384, 258});
    auto coarse = decode_vector_line_archive(single.preview_data().layers[0]);
    check(stepped.vertices[0].value.y == 256 && coarse.vertices[0].value.y == 257,
          "each packet truncates independently");
}
}  // namespace
int main() {
    try {
        original_win32_drag();
        modes(StylosInputPlatform::Win32);
        modes(StylosInputPlatform::MacI386);
        scope();
        curved_body_and_reverse_member();
        shared_vertex_translation();
        native_history_order();
        translate_crosspoint_fields();
        platform_release_normalization();
        platform_saved_junction();
        invalidated_gestures();
        metric_tie();
        packet_truncation();
        captured_anchors(StylosInputPlatform::Win32);
        captured_anchors(StylosInputPlatform::MacI386);
        captured_anchors(StylosInputPlatform::MacI386, true);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
