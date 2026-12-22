#include "retas/gradation_tool.hpp"
#include "vector_shape_gradation_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
namespace {
using namespace retas;
namespace f = shape_gradation_fixture;
std::size_t checks{}, watched{}, copies{}, trigger{};
std::stop_source* stopping{};
Document* reentry{};
void check(bool v, const char* m) {
    ++checks;
    if (!v)
        throw std::runtime_error(m);
}
void complete(const DocumentData& actual, const DocumentData& wanted, int occurrences) {
    check(encode_cel(actual) == encode_cel(wanted), "Shape GRAD matches complete independent literal CEL");
    check(actual.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
          "Shape GRAD matches independent runtime H");
    const auto saved = encode_cel(actual);
    auto reopen = decode_cel(saved);
    // The third replacement releases slot 3 before slot 4. That lower hole
    // keeps live H at 4; loading activates only the retained IDs 0/1/2.
    auto loaded_wanted = wanted;
    auto archive = decode_vector_shape_archive(loaded_wanted.layers[0]);
    const int loaded_node_high = occurrences == 2 ? 4 : 2;
    archive.paint.face_high_water[3] = loaded_node_high;
    loaded_wanted.layers[0].runtime_vector_high_water.fill(std::nullopt);
    loaded_wanted.layers[0].specific = encode_vector_shape_archive(archive);
    const auto loaded_archive = decode_vector_shape_archive(reopen.layers[0]);
    std::vector<int> loaded_ids;
    for (const auto& node : loaded_archive.paint.gradnodes)
        loaded_ids.push_back(node.index);
    check(loaded_ids == (occurrences == 2 ? std::vector<int>{0, 3, 4} : std::vector<int>{0, 1, 2}),
          "Shape GRAD reload retains sparse node identities without compaction");
    check(loaded_archive.paint.face_high_water[3] == loaded_node_high,
          "Shape GRAD reload reconstructs H from retained node identities");
    check(encode_cel(reopen) == encode_cel(loaded_wanted),
          "Shape GRAD complete save/reopen matches independent loaded state");
    check(encode_cel(reopen, SavePolicy::ExactRaw, true) == saved,
          "Shape GRAD ExactRaw retains the file with its saved live H");
    const auto canonical = encode_cel(reopen);
    check(encode_cel(decode_cel(canonical)) == canonical, "Shape GRAD loaded canonical state is byte stable");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopen.composite(depth), expected = wanted.composite(depth);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                check(image.pixel(x, y) == expected.pixel(x, y) && again.pixel(x, y) == expected.pixel(x, y),
                      "complete Shape gradient and unchanged Line render survive persistent consumer");
        check(image.pixel(16, 12) == (depth == 32 ? Pixel::rgba8(123, 0, 131) : Pixel{31743, 0, 33791, 65535}),
              "independent native-AA2 gradient interior literal");
    }
}
void ordinary() {
    for (int depth : {32, 64})
        for (int occurrences : {1, 2, 3}) {
            const auto input = f::source(depth, occurrences), wanted = f::expected(input, occurrences);
            auto direct = input;
            auto r = apply_gradation(direct, f::settings(), f::axis);
            if (!r.error.empty())
                std::cerr << r.error << '\n';
            check(r.handled && r.accepted && r.performed && r.storage_changed && !r.history_recorded &&
                      !r.changed_pixels && r.dirty == Rect{8, 8, 17, 17} && r.history_dirty == r.dirty,
                  "Shape direct path has independent unpadded damage and no pixel mutation/history");
            complete(direct, wanted, occurrences);
            Document doc(input);
            doc.data.layers[0].common.x = 3;
            doc.data.layers[0].common.y = -2;
            auto shifted = wanted;
            shifted.layers[0].common.x = 3;
            shifted.layers[0].common.y = -2;
            const auto before = encode_cel(doc.data);
            GradationToolSession session(doc, f::settings(), GradationVectorOptions{0xffffffffu});
            check(session.update(f::axis).accepted && !doc.can_undo() && encode_cel(doc.data) == before,
                  "Shape gesture update only captures geometry");
            auto release = f::settings();
            release.type = 2;
            release.dither_choice = 3;
            release.angle_lock = 1;
            r = session.finish(release);
            check(r.performed && r.history_recorded && doc.can_undo() && r.document_damage == Rect{11, 6, 17, 17} &&
                      encode_cel(doc.data) == encode_cel(shifted),
                  "Shape release keeps captured Type/Dither/Angle, ignores Add/flags, records one unpadded history");
            doc.undo();
            check(encode_cel(doc.data) == before && doc.can_redo(), "actual Shape Undo restores full graph");
            doc.redo();
            check(encode_cel(doc.data) == encode_cel(shifted), "actual Shape Redo restores full graph");
        }
}
void companions() {
    for (int depth : {32, 64})
        for (unsigned line : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u})
            for (unsigned paint : {0x22100001u, 0x22100002u})
                for (bool hidden : {false, true}) {
                    const auto input = f::companions(depth, line, paint, hidden), wanted = f::expected(input);
                    Document d(input);
                    const auto before = encode_cel(d.data);
                    GradationToolSession session(d, f::settings());
                    const auto begun = session.update(f::axis);
                    check(begun.accepted,
                          "Shape GRAD captures combined target beside nonempty ordinary Line/Paint siblings");
                    const auto result = session.finish();
                    if (!result.error.empty())
                        std::cerr << result.error << '\n';
                    check(result.performed && result.history_recorded,
                          "Shape GRAD edits current combined Face with ordinary siblings");
                    check(d.data.layers[0].planes[0].specific == input.layers[0].planes[0].specific &&
                              d.data.layers[0].planes[2].specific == input.layers[0].planes[2].specific,
                          "Shape GRAD preserves ordinary sibling ownership lists and opaque tails");
                    const auto peer = decode_vector_shape_archive(d.data.layers[0]).paint.faces[1];
                    check(peer.index == 1 && peer.value.region == 0 && peer.value.flags == 1 &&
                              peer.value.color == f::red &&
                              peer.value.material ==
                                  decode_vector_shape_archive(input.layers[0]).paint.faces[1].value.material &&
                              peer.suffix == Bytes{0xe3},
                          "Shape GRAD preserves sibling-owned nonfirst Face");
                    complete(d.data, wanted, 1);
                    check(d.data.composite(depth).pixel(16, 4) == Pixel::rgba8(255, 0, 0),
                          "borrowed ordinary Line draws outside the Shape Face even when its owner child is hidden");
                    d.undo();
                    check(encode_cel(d.data) == before, "mixed Shape GRAD Undo restores full owner and siblings");
                    d.redo();
                    check(encode_cel(d.data) == encode_cel(wanted), "mixed Shape GRAD Redo restores complete result");
                }
}
void companion_protection() {
    for (unsigned family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u, 0x22100001u, 0x22100002u})
        for (int count : {-1, 1, 8193}) {
            auto input = f::companions(32, 0x21210001, 0x22100001);
            const bool paint = family == 0x22100001u || family == 0x22100002u;
            auto& peer = input.layers[0].planes[paint ? 2 : 0];
            peer.family = family;
            Writer broken;
            broken.i32(count);
            if (family == 0x21210001u || family == 0x21220001u) {
                Writer body, lines;
                f::refs(lines, {0});
                body.section(broken.data);
                body.section(lines.data);
                peer.specific = body.data;
            } else
                peer.specific = broken.data;
            const auto before = modal_detail::frozen(input, {});
            const auto result = apply_gradation(input, f::settings(), f::axis);
            check(!result.error.empty() && !result.storage_changed && modal_detail::data_same(input, before),
                  "each ordinary sibling family rejects negative, truncated and oversized counts without publication");
        }
    for (int bad = 0; bad < 6; ++bad) {
        auto input = f::companions(64, 0x21210001, 0x22100002);
        auto& l = input.layers[0];
        if (bad == 0) {
            Writer topology, lines, w;
            topology.i32(8193);
            f::refs(lines, {0});
            w.section(topology.data);
            w.section(lines.data);
            l.planes[0].specific = w.data;
        }
        if (bad == 1) {
            Writer w;
            f::refs(w, {1});
            f::refs(w, std::vector<int>(8192, 0));
            f::refs(w, {});
            l.planes[2].specific = w.data;
        }
        if (bad == 2) {
            auto a = decode_vector_shape_archive(l);
            a.paint.regions[0].value.faces = {1, 0};
            l.specific = encode_vector_shape_archive(a);
        }
        if (bad == 3)
            l.planes[0].common.resolution = 72;
        if (bad == 4) {
            Writer w;
            f::refs(w, {0, 1});
            f::refs(w, {});
            f::refs(w, {});
            l.planes[2].specific = w.data;
        }
        if (bad == 5)
            l.planes[2].family = 0x40000001;
        Document d(input);
        d.transact("old Redo", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        const auto before = modal_detail::frozen(d.data, {});
        const auto generation = d.state_generation();
        auto direct = d.data;
        const auto result = apply_gradation(direct, f::settings(), f::axis);
        check(!result.error.empty() && !result.storage_changed && modal_detail::data_same(direct, before),
              "invalid mixed Shape counts, metadata, competing ownership and peer first Face reject atomically");
        bool rejected = false;
        try {
            GradationToolSession session(d, f::settings());
            session.update(f::axis);
            const auto done = session.finish();
            rejected = !done.error.empty() && !done.history_recorded;
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected && d.can_redo() && !d.can_undo() && d.state_generation() == generation &&
                  modal_detail::data_same(d.data, before),
              "invalid mixed Shape session preserves complete live data and old Redo");
    }
    for (bool cancel : {false, true}) {
        Document d(f::companions(32, 0x21120001, 0x22100001));
        d.transact("old Redo", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        GradationToolSession session(d, f::settings());
        check(session.update(f::axis).accepted, "mixed Shape cancellation/stale capture admits");
        std::stop_source stop;
        if (cancel)
            stop.request_stop();
        else
            d.data.layers[0].planes[2].specific.push_back(0xe4);
        const auto before = modal_detail::frozen(d.data, {});
        const auto done = session.finish(stop.get_token());
        check((cancel ? done.cancelled : done.stale) && !done.history_recorded && d.can_redo() && !d.can_undo() &&
                  modal_detail::data_same(d.data, before),
              "mixed Shape cancellation and sibling edits retain newer state and old Redo");
    }
}
void no_hit() {
    for (int variant = 0; variant < 5; ++variant) {
        auto input = f::source(64);
        auto a = decode_vector_shape_archive(input.layers[0]);
        if (variant == 0)
            input.active_plane()->common.flags[3] = 0;
        if (variant == 1)
            a.shapes[0].value.flags = 0;
        if (variant == 2)
            a.shapes[0].value.region = -17;
        if (variant == 3) {
            a.paint.regions[0].value.faces.clear();
            a.paint.faces.clear();
            f::lists(input.layers[0].planes[0], {}, {}, {}, {64});
        }
        if (variant == 4) {
            a.shapes.clear();
            a.high_water = -1;
            f::lists(input.layers[0].planes[0], {0}, {}, {}, {});
        }
        input.layers[0].specific = encode_vector_shape_archive(a);
        Document d(input);
        d.transact("old Redo", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        const auto before = encode_cel(d.data);
        const auto gen = d.state_generation();
        GradationToolSession session(d, f::settings());
        check(session.update(f::axis).accepted, "empty Shape capture admits");
        const auto r = session.finish();
        check(r.accepted && !r.performed && !r.storage_changed && r.dirty == Rect{} && r.document_damage == Rect{} &&
                  r.history_recorded == (variant != 0) && d.can_undo() == (variant != 0) &&
                  d.can_redo() == (variant == 0) && d.state_generation() == gen + unsigned(variant != 0) &&
                  encode_cel(d.data) == before,
              "Shape scope0 is no-op; entered empty branch safely records history and truncates old Redo");
        if (variant) {
            d.undo();
            check(encode_cel(d.data) == before && d.can_redo(), "empty Shape history Undo safe");
            d.redo();
            check(encode_cel(d.data) == before && d.can_undo(), "empty Shape history Redo safe");
        }
    }
}
void selections() {
    for (int state = 0; state < 5; ++state)
        for (unsigned flags : {0u, 1u, 0xffffffffu}) {
            const auto input = f::source();
            Document d(input);
            auto selection = rectangle_selection({-50, 77, 2, 3});
            selection.state = SelectionLayerState(state);
            if (state >= 3)
                selection.mask.reset();
            d.set_region_selection(selection);
            GradationToolSession session(d, f::settings(), GradationVectorOptions{flags});
            check(session.update(f::axis).accepted,
                  "Shape accepts all actual selection states without materialized carrier");
            const auto r = session.finish();
            check(r.performed && r.history_recorded && d.region_selection == selection &&
                      encode_cel(d.data) == encode_cel(f::expected(input)),
                  "Shape ignores spatial application flags and state0..4; no converter or selection copy");
        }
}
void materials() {
    for (bool texture : {false, true})
        for (bool shared : {false, true}) {
            auto input = decode_cel(texture ? retas_test::vector_shape_texture_fixture(64, 64, true)
                                            : retas_test::vector_shape_gradation_fixture(64));
            input.active_plane()->common.flags[3] = 1;
            auto a = decode_vector_shape_archive(input.layers[0]);
            auto& p = a.paint;
            if (shared) {
                p.faces.push_back({1, p.faces[0].value, {0x91}});
                p.regions[0].value.faces.push_back(1);
                p.face_high_water[2] = 1;
                if (texture) {
                    auto t = decode_vector_texture(p.textures[0].value);
                    t.faces = {0, 1};
                    p.textures[0].value = encode_vector_texture(t);
                } else {
                    auto g = decode_vector_gradation(p.gradations[0].value);
                    g.faces = {0, 1};
                    p.gradations[0].value = encode_vector_gradation(g);
                }
                f::lists(input.layers[0].planes[0], {0, 1}, texture ? std::vector<int>{} : std::vector<int>{0},
                         texture ? std::vector<int>{0} : std::vector<int>{}, {64});
            } else if (texture) {
                auto t = decode_vector_texture(p.textures[0].value);
                t.faces = {0};
                p.textures[0].value = encode_vector_texture(t);
            } else {
                auto g = decode_vector_gradation(p.gradations[0].value);
                g.faces = {0};
                p.gradations[0].value = encode_vector_gradation(g);
            }
            input.layers[0].specific = encode_vector_shape_archive(a);
            auto d = input;
            const auto r = apply_gradation(d, f::settings(), f::axis);
            if (!r.error.empty())
                std::cerr << r.error << '\n';
            check(r.performed && r.storage_changed, "Shape replaces first Face old gradient/texture");
            const auto out = decode_vector_shape_archive(d.layers[0]);
            const auto& q = out.paint;
            check(q.faces[0].value.material == (texture ? 0 : 1) && q.faces[0].value.flags == 0x12340002 &&
                      q.faces.size() == p.faces.size() &&
                      (!shared || q.faces[1].value.flags == p.faces[1].value.flags &&
                                      q.faces[1].value.material == p.faces[1].value.material),
                  "Shape uses first Face only and allocates new parent before detaching old");
            check(texture ? q.textures.size() == unsigned(shared) : q.gradations.size() == 1 + unsigned(shared),
                  "shared old material retained; last consumer releases parent");
            check(q.gradnodes.size() == (texture  ? 3u
                                         : shared ? 4u
                                                  : 2u),
                  "old exclusive stops released only on last consumer, original orphan preserved");
            if (shared) {
                const auto back = texture ? decode_vector_texture(q.textures[0].value).faces
                                          : decode_vector_gradation(q.gradations[0].value).faces;
                check(back == std::vector<int>{1}, "shared material reciprocal first backlink removed");
            }
            check(encode_cel(decode_cel(encode_cel(d))) == encode_cel(d) && !d.has_unrendered_content(),
                  "material cleanup reaches actual persisted Shape consumer");
        }
}
void peer_material() {
    auto input = decode_cel(retas_test::vector_shape_gradation_fixture(64));
    input.active_plane()->common.flags[3] = 1;
    auto a = decode_vector_shape_archive(input.layers[0]);
    auto g = decode_vector_gradation(a.paint.gradations[0].value);
    g.faces = {0};
    a.paint.gradations[0].value = encode_vector_gradation(g);
    input.layers[0].specific = encode_vector_shape_archive(a);
    input.layers[0].planes.push_back(f::empty_peer(input.layers[0].planes[0], {}, {0}));
    f::lists(input.layers[0].planes[0], {0}, {}, {}, {64});
    const auto before = encode_cel(input);
    const auto r = apply_gradation(input, f::settings(), f::axis);
    check(r.error.find("old material requires current combined owner") != std::string::npos && !r.storage_changed &&
              encode_cel(input) == before,
          "valid borrowed peer gradient atomically rejects on the explicit modern edited-material ownership bound");
}
void companion_material_owner() {
    for (unsigned family : {0x22100001u, 0x22100002u}) {
        auto input = decode_cel(retas_test::vector_shape_gradation_fixture(64));
        input.active_plane()->common.flags[3] = 1;
        auto a = decode_vector_shape_archive(input.layers[0]);
        auto g = decode_vector_gradation(a.paint.gradations[0].value);
        g.faces = {0};
        a.paint.gradations[0].value = encode_vector_gradation(g);
        input.layers[0].specific = encode_vector_shape_archive(a);
        auto peer = input.layers[0].planes[0];
        peer.family = family;
        Writer w;
        f::refs(w, {});
        f::refs(w, {0});
        f::refs(w, {});
        peer.specific = w.data;
        input.layers[0].planes.push_back(peer);
        f::lists(input.layers[0].planes[0], {0}, {}, {}, {64});
        Document d(input);
        d.transact("old Redo", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        const auto before = modal_detail::frozen(d.data, {});
        GradationToolSession session(d, f::settings());
        check(session.update(f::axis).accepted, "ordinary peer material capture admits structural graph");
        const auto result = session.finish();
        check(result.error.find("old material requires current combined owner") != std::string::npos &&
                  !result.history_recorded && d.can_redo() && !d.can_undo() && modal_detail::data_same(d.data, before),
              "ordinary peer material retains current-owner release gate and old Redo");
    }
}
void duplicate_backlinks() {
    for (bool texture : {false, true}) {
        auto input = decode_cel(texture ? retas_test::vector_shape_texture_fixture(64)
                                        : retas_test::vector_shape_gradation_fixture(64));
        input.active_plane()->common.flags[3] = 1;
        Document d(input);
        d.transact("old Redo", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        const auto before = encode_cel(d.data);
        const auto high = d.data.layers[0].runtime_vector_high_water;
        auto direct = d.data;
        const auto r = apply_gradation(direct, f::settings(), f::axis);
        check(
            r.error.find("duplicate Face backlinks") != std::string::npos && !r.storage_changed &&
                encode_cel(direct) == before,
            "Shape repeated old gradient/texture Face backlinks reject without changing native first-unlink semantics");
        GradationToolSession session(d, f::settings());
        check(session.update(f::axis).accepted, "duplicate-backlink source capture remains bounded");
        const auto done = session.finish();
        check(!done.error.empty() && !done.storage_changed && !done.history_recorded && d.can_redo() && !d.can_undo() &&
                  d.data.layers[0].runtime_vector_high_water == high && encode_cel(d.data) == before,
              "duplicate-backlink rejection preserves complete CEL/H and old Redo");
    }
}
void distinct_faces() {
    auto d = f::source(64);
    auto a = decode_vector_shape_archive(d.layers[0]);
    VectorArchiveRegion region;
    region.outer.region = 1;
    region.faces = {1};
    a.paint.regions.push_back({1, region, {0xb5}});
    a.paint.faces.push_back({1, {1, 1, f::blue, -1}, {0xb6}});
    a.paint.face_high_water[1] = a.paint.face_high_water[2] = 1;
    auto shape = a.shapes[0].value;
    shape.region = 1;
    shape.line = -1;
    a.shapes.push_back({65, shape, {0xb7}});
    a.high_water = 65;
    d.layers[0].specific = encode_vector_shape_archive(a);
    f::lists(d.layers[0].planes[0], {0, 1}, {}, {}, {64, 65});
    const auto r = apply_gradation(d, f::settings(), f::axis);
    check(r.performed && r.dirty == Rect{8, 8, 17, 17}, "two distinct Face hits retain union of saved positive boxes");
    const auto out = decode_vector_shape_archive(d.layers[0]);
    check(out.paint.gradations.size() == 2 && out.paint.gradnodes.size() == 5 &&
              out.paint.faces[0].value.material == 0 && out.paint.faces[1].value.material == 1 &&
              decode_vector_gradation(out.paint.gradations[0].value).faces == std::vector<int>{0} &&
              decode_vector_gradation(out.paint.gradations[1].value).faces == std::vector<int>{1},
          "each marked Shape gets an independent parent even for identical gradient settings");
    check(!d.has_unrendered_content(), "empty second Face remains a valid independent Shape consumer");
}
void providers() {
    for (int type : {1, 2})
        for (int dither : {0, 1, 2, 3}) {
            auto d = f::source();
            auto s = f::settings();
            s.type = type;
            s.dither_choice = dither;
            const auto r = apply_gradation(d, s, f::axis, GradationVectorOptions{0}, {});
            check(r.performed, "Shape Type1/2 and original dither variants admit actual consumer");
            auto a = decode_vector_shape_archive(d.layers[0]);
            check(decode_vector_gradation(a.paint.gradations[0].value).flags ==
                      unsigned(type | (dither ? 1u << (3 + dither) : 0)),
                  "Shape persistent flags retain captured type/dither");
        }
    for (int bad = 0; bad < 5; ++bad) {
        auto d = f::source();
        const auto before = encode_cel(d);
        auto s = f::settings();
        if (bad == 0)
            s.stops.clear();
        if (bad == 1)
            s.stops.resize(5000);
        if (bad == 2)
            s.stops[0].position = std::numeric_limits<float>::quiet_NaN();
        if (bad == 3)
            s.type = 0;
        if (bad == 4)
            s.stops[1].position = -1;
        const auto r = apply_gradation(d, s, f::axis);
        check(!r.error.empty() && !r.storage_changed && encode_cel(d) == before,
              "Shape invalid borrowed provider rejects atomically");
    }
}
void protection() {
    for (int bad = 0; bad < 9; ++bad) {
        auto d = f::source();
        if (bad == 0)
            d.layers[0].common.flags[0] = 1;
        if (bad == 1)
            d.active_plane()->common.flags[1] = 0;
        if (bad == 2)
            d.active_plane()->common.opacity_mode = 4;
        if (bad == 3)
            d.layers[0].common.resolution = 72;
        if (bad == 4)
            d.layers[0].specific.resize(1);
        if (bad == 5) {
            auto peer = f::empty_peer(d.layers[0].planes[0], {0});
            d.layers[0].planes.push_back(peer);
            f::lists(d.layers[0].planes[0], {}, {}, {}, {64});
        }
        if (bad == 6) {
            auto p = d.layers[0].planes[0];
            d.layers[0].planes.push_back(p);
        }
        if (bad == 7)
            d.layers[0].common.position[0] = {0, 99, 144};
        if (bad == 8)
            d.layers[0].common.position[0] = {0, 0, std::numeric_limits<double>::quiet_NaN()};
        const auto before = d;
        const auto r = apply_gradation(d, f::settings(), f::axis);
        check(!r.error.empty() && !r.performed && modal_detail::data_same(d, before),
              "Shape busy/hidden/profile/truncated owner/peer Face/competing lists reject atomically");
    }
    for (int change = 0; change < 6; ++change) {
        Document d(f::source());
        d.transact("old", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
        d.undo();
        GradationToolSession session(d, f::settings());
        check(session.update(f::axis).accepted, "stale draft admitted");
        if (change == 0)
            d.data.layers[0].specific.push_back(9);
        if (change == 1)
            d.data.layers[0].runtime_vector_high_water[9] = 17;
        if (change == 2)
            d.data.trailing = {7};
        if (change == 3)
            d.set_region_selection(rectangle_selection({1, 2, 3, 4}));
        if (change == 4)
            d.data.layers[0].common.position[0].value = -0.0;
        std::stop_source stop;
        if (change == 5)
            stop.request_stop();
        const auto live = d.data;
        const auto gen = d.state_generation();
        const auto r = session.finish(stop.get_token());
        check((change == 5 ? r.cancelled : r.stale) && !r.storage_changed && !r.history_recorded && d.can_redo() &&
                  !d.can_undo() && d.state_generation() == gen && modal_detail::data_same(d.data, live),
              "Shape stale/full-document/cancel protection retains newer data, H and old Redo");
    }
}
void wire_boundary() {
    auto source = f::source(64);
    auto& wire = source.layers[0].specific;
    wire.resize(8 * 1024 * 1024 - source.active_plane()->specific.size() - 80, 0xa8);
    Document d(source);
    auto before = encode_cel(d.data);
    GradationToolSession session(d, f::settings());
    check(session.update(f::axis).accepted, "capture large valid Shape geometry");
    const auto result = session.finish();
    check(result.storage_changed && result.history_recorded && d.can_undo() && !d.can_redo(),
          "a gradient can add stops and reverse links to a large stored owner");
    const auto saved = encode_cel(d.data);
    check(saved.size() > before.size() && !decode_cel(saved).has_unrendered_content(),
          "the expanded owner remains readable");
    d.undo();
    check(encode_cel(d.data) == before, "large gradient undo restores the complete original payload");
    d.redo();
    check(encode_cel(d.data) == saved, "large gradient redo restores the expanded owner");
}
void allocation_boundaries() {
    for (bool mutate : {false, true})
        for (std::size_t at = 1; at <= 8; ++at) {
            Document d(f::source());
            d.transact("old", [](auto& q) { q.trailing = {9}; }, HistorySelection::PreserveCurrent);
            d.undo();
            GradationToolSession session(d, f::settings());
            check(session.update(f::axis).accepted, "allocation boundary draft admits");
            std::stop_source stop;
            watched = d.data.layers[0].specific.size();
            copies = 0;
            trigger = at;
            if (mutate)
                reentry = &d;
            else
                stopping = &stop;
            const auto r = session.finish(stop.get_token());
            watched = trigger = 0;
            reentry = nullptr;
            stopping = nullptr;
            if (copies >= at) {
                check((mutate ? r.stale : r.cancelled) && !r.history_recorded && !d.can_undo() && d.can_redo(),
                      "allocation reentry/cancellation prevents Shape history publication");
                check(d.data.layers[0].common.color == (mutate ? 123 : f::source().layers[0].common.color),
                      "rollback preserves actual newer live owner metadata");
            } else
                check(r.history_recorded, "unreached late hook permits complete Shape delivery");
        }
}
}  // namespace
void* operator new(std::size_t n) {
    if (watched && n == watched && ++copies == trigger) {
        if (stopping)
            stopping->request_stop();
        if (reentry) {
            auto* d = reentry;
            reentry = nullptr;
            d->data.layers[0].common.color = 123;
        }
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
int main() {
    try {
        ordinary();
        companions();
        companion_protection();
        no_hit();
        selections();
        materials();
        peer_material();
        companion_material_owner();
        duplicate_backlinks();
        distinct_faces();
        providers();
        protection();
        wire_boundary();
        allocation_boundaries();
        std::cout << "Shape GRAD: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        watched = 0;
        std::cerr << "Shape GRAD after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
