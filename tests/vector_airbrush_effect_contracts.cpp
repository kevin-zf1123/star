#include "retas/vector_airbrush_effect.hpp"
#include "retas/capacity.hpp"
#include "retas/gradation_tool.hpp"
#include "vector_airbrush_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/document/vector_paint_history.hpp"
#include "../src/tools/raster/airbrush_texture_kernel.hpp"
#include <iostream>
#include <algorithm>

namespace {
using namespace retas;
std::size_t checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
void accepted(const VectorAirbrushEffectResult& r) {
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && !r.cancelled && r.error.empty(), "vector Airbrush accepted");
}
VectorAirbrushEffectRequest request(int radius = 1) {
    VectorAirbrushEffectRequest r;
    r.settings.effect_size_px = radius;
    return r;
}
VectorArchiveTexture texture(const DocumentData& d) {
    const auto a = decode_vector_paint_archive(d.layers[0]);
    check(a.textures.size() == 1, "one shared Texture");
    return decode_vector_texture(a.textures[0].value);
}
Raster image(const VectorArchiveTexture& t) {
    Reader r(t.offscreen);
    return decode_offscreen(r);
}
void arithmetic() {
    for (int depth : {32, 64}) {
        auto d = retas_test::airbrush_fixture(2, 2, 2, depth);
        auto before = decode_vector_paint_archive(d.layers[0]);
        const auto r = apply_vector_airbrush_effect(d, request());
        accepted(r);
        check(r.performed && r.regions == 2 && r.color_classes == 2,
              "two classes perform without requiring adjacent topology");
        check(r.dirty == Rect{-1, -1, 6, 4} && r.texture_window == VectorBounds{0, 0, 4, 2},
              "Q remains padded saved bounds, positive W intersects page");
        const auto t = texture(d);
        const auto pixels = image(t);
        const Pixel expected[]{
            Pixel::rgba8(255, 0, 0), {43690, 0, 21845, 65535}, {21845, 0, 43690, 65535}, Pixel::rgba8(0, 0, 255)};
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 4; ++x)
                check(pixels.pixel(x, y) == expected[x], "independent arithmetic mean, not RMS or alpha weighted");
        check(t.flags == 0x12 && t.origin_x == 0 && t.origin_y == 0 && t.scale_x_bits == 0x41800000 &&
                  t.scale_y_bits == 0x41800000 && t.rotation_bits == 0 && t.shear_x_bits == 0,
              "native Texture scalar metadata");
        const auto after = decode_vector_paint_archive(d.layers[0]);
        auto geometry = after;
        geometry.faces = before.faces;
        geometry.textures = before.textures;
        geometry.face_high_water = before.face_high_water;
        check(encode_vector_paint_archive(geometry) == encode_vector_paint_archive(before),
              "menu replaces materials without cutting or repairing topology");
        check(after.faces[0].value.color == before.faces[0].value.color &&
                  after.faces[1].value.color == before.faces[1].value.color,
              "receiver latent colors survive texture replacement");
    }
}
void classes() {
    for (int n : {250, 251}) {
        auto d = retas_test::airbrush_fixture(n, 1, 1);
        auto a = decode_vector_paint_archive(d.layers[0]);
        for (int i = 0; i < n; ++i)
            a.faces[i].value.color = 0x0001560034001200ull + std::uint64_t(i);
        store_vector_paint_archive(d.layers[0], a);
        const auto r = apply_vector_airbrush_effect(d, request(0));
        accepted(r);
        check(r.performed && r.color_classes == std::size_t(n),
              "class threshold counts full Color64 before byte quantization");
        const auto t = texture(d);
        auto pixels = image(t);
        const int offset = n == 250 ? 0 : 2;
        check(r.texture_window.left == -offset && r.texture_window.top == -offset && pixels.width == n + 2 * offset,
              "only <=250 positive intersection replaces W");
        check(pixels.pixel(offset, offset) == (n == 250 ? Pixel::rgba8(0x12, 0x34, 0x56, 0) : Pixel{}),
              "250 keeps first original WORD profile;251 samples quantized A0 surface");
        if (n == 251)
            check(pixels.pixel(0, 0) == Pixel{}, "out-of-page Texture margin is white A0");
    }
    auto same = retas_test::airbrush_fixture();
    auto a = decode_vector_paint_archive(same.layers[0]);
    a.faces[1].value.color = a.faces[0].value.color;
    store_vector_paint_archive(same.layers[0], a);
    Document document(same);
    const auto r = execute_vector_airbrush_effect(document, request(0));
    accepted(r);
    check(!r.performed && !document.can_undo(), "one distinct class is handled no-op");
}
void scopes() {
    for (int app : {0, 1})
        for (int state = 0; state <= 4; ++state)
            for (int scoped : {0, 1}) {
                auto d = retas_test::airbrush_fixture();
                d.layers[0].planes[0].common.flags[3] = scoped;
                RegionSelection s;
                s.state = SelectionLayerState(state);
                s.bounds = {0, 0, 4, 2};
                s.carrier_size = {4, 2};
                s.carrier_dpi = 144;
                if (state >= 3) {
                    auto mask = std::make_shared<BinaryMask>(4, 2);
                    for (int y = 0; y < 2; ++y)
                        for (int x = 0; x < 4; ++x)
                            mask->set(x, y);
                    s.mask = mask;
                }
                auto r = request(0);
                r.app_flags = app;
                const auto result = apply_vector_airbrush_effect(d, r, s);
                accepted(result);
                check(result.performed == (app || !scoped),
                      "bit0/scope/state collector matrix uses marks only for scoped nonspatial branch");
            }
    auto marked = retas_test::airbrush_fixture();
    marked.layers[0].planes[0].common.flags[3] = 1;
    auto a = decode_vector_paint_archive(marked.layers[0]);
    for (auto& f : a.faces)
        f.value.flags |= 0x10000;
    store_vector_paint_archive(marked.layers[0], a);
    auto r = apply_vector_airbrush_effect(marked, request(0));
    accepted(r);
    check(r.performed, "marked solid Faces participate in scoped nonspatial route");
    auto d = retas_test::airbrush_fixture();
    auto mask = std::make_shared<BinaryMask>(4, 2);
    for (int y = 0; y < 2; ++y) {
        mask->set(0, y);
        mask->set(3, y);
    }
    RegionSelection s;
    s.state = SelectionLayerState::VectorIndicated;
    s.mask = mask;
    s.bounds = {0, 0, 4, 2};
    s.carrier_size = {4, 2};
    s.carrier_dpi = 144;
    auto op = request(1);
    op.app_flags = 1;
    r = apply_vector_airbrush_effect(d, op, s);
    accepted(r);
    check(r.performed && r.dirty == Rect{0, 0, 4, 2},
          "actual state4 mask supplies post-cleanup Q without frozen cache");
    auto pixels = image(texture(d));
    check(pixels.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && pixels.pixel(3, 0) == Pixel::rgba8(0, 0, 255),
          "selection holes exclude both centers and samples");
}
void gates_dpi_missing() {
    auto d = retas_test::airbrush_fixture();
    auto& c = d.layers[0].common;
    auto& p = d.layers[0].planes[0];
    c.flags[0] = p.common.flags[0] = 1;
    c.flags[2] = p.common.flags[2] = 0;
    c.opacity = p.common.opacity = 27;
    c.opacity_mode = p.common.opacity_mode = 5;
    p.family = 0x22100002;
    check(can_apply_vector_airbrush_effect(d), "query ignores busy/marked/opacity and accepts Paint alias");
    auto r = apply_vector_airbrush_effect(d, request(0));
    accepted(r);
    check(r.performed, "same metadata works in producer without white-key filtering");
    c.runtime_operable = false;
    check(!can_apply_vector_airbrush_effect(d), "query reads runtime operable");
    d = retas_test::airbrush_fixture();
    d.layers[0].planes[0].common.resolution = 1152;
    r = apply_vector_airbrush_effect(d, request(0));
    accepted(r);
    check(r.performed && r.dirty == Rect{-1, -1, 10, 6}, "Q uses child DPI while scratch still draws at raw16");
    auto px = image(texture(d));
    check(px.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && px.pixel(3, 0) == Pixel::rgba8(0, 0, 255),
          "mixed child DPI does not change scratch raw16 mapping");
    d = retas_test::airbrush_fixture();
    d.layers[0].planes[0].common.resolution = 4608;
    r = apply_vector_airbrush_effect(d, request(1));
    accepted(r);
    check(r.performed && r.dirty == Rect{-1, -1, 4, 3},
          "32x child DPI shrinks initial Q independently of raw16 geometry");
    px = image(texture(d));
    check(px.pixel(2, 0) == Pixel::rgba8(127, 0, 127),
          "initial Q clips scratch image and mask before mean neighborhoods");
    d = retas_test::airbrush_fixture();
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.faces.pop_back();
    a.regions[2].value.faces.clear();
    Writer lists;
    lists.i32(1);
    lists.i32(0);
    lists.i32(0);
    lists.i32(0);
    d.layers[0].planes[0].specific = lists.data;
    store_vector_paint_archive(d.layers[0], a);
    r = apply_vector_airbrush_effect(d, request(0));
    accepted(r);
    a = decode_vector_paint_archive(d.layers[0]);
    check(r.performed && a.faces.size() == 2 && a.faces.back().value.color == 0,
          "missing Face class is white A0 and receives fresh zero-color Texture Face");
}
void actual_materials() {
    for (int depth : {32, 64}) {
        auto d = retas_test::airbrush_fixture(2, 2, 2, depth);
        GradationToolSettings settings;
        settings.stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 1}};
        const auto grad = apply_gradation(d, settings, {0, 0, 64, 0, 1});
        check(grad.accepted && grad.performed, "GRAD prepares real non-solid Face source");
        const auto r = apply_vector_airbrush_effect(d, request(0));
        accepted(r);
        check(r.performed && r.color_classes == 2, "collector reads retained Color64 after GRAD");
        auto first = image(texture(d));
        check(first.pixel(1, 0) == (depth == 32 ? Pixel::rgba8(191, 0, 63) : Pixel{49151, 0, 16383, 65535}),
              "scratch reads actual gradient at raw query rather than latent class color");
        const auto second = apply_vector_airbrush_effect(d, request(0));
        accepted(second);
        check(second.performed && second.color_classes == 2,
              "live Texture source keeps class colors for a later operation");
        const auto again = image(texture(d));
        for (int x = 0; x < 4; ++x)
            check(again.pixel(x, 0) == first.pixel(x, 0), "subsequent radius-zero operation reads actual Texture");
    }
}
void partial_history() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto source = retas_test::airbrush_fixture(3, 2, 2, 32, 4);
        source.layers[0].family = family;
        Document d(source);
        d.region_selection = rectangle_selection({0, 0, 8, 2}, {}, {18, 2});
        auto op = request(0);
        op.app_flags = 1;
        auto result = execute_vector_airbrush_effect(d, op);
        accepted(result);
        check(result.performed && result.regions == 2 && result.history_window == VectorBounds{0, 0, 144, 32},
              "partial Airbrush binds final W once in raw coordinates");
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        const std::uint64_t newer = 0x123456789abcdef0ull;
        for (auto& f : a.faces)
            if (f.index == 2)
                f.value.color = newer;
        store_vector_paint_archive(d.data.layers[0], a);
        d.undo();
        a = decode_vector_paint_archive(d.data.layers[0]);
        const auto outside = std::ranges::find(a.faces, 2, &VectorPoolRecord<VectorArchiveFace>::index);
        check(outside != a.faces.end() && outside->value.color == newer,
              "partial Undo preserves live outside-window Face");
        d.redo();
        a = decode_vector_paint_archive(d.data.layers[0]);
        check(std::ranges::find(a.faces, 2, &VectorPoolRecord<VectorArchiveFace>::index)->value.color == newer,
              "partial Redo preserves live outside-window Face");
    }
}
void history_and_failure() {
    for (auto family : {0x21200000u, 0x20800000u}) {
        auto source = retas_test::airbrush_fixture();
        source.layers[0].family = family;
        Document d(source);
        const auto r = execute_vector_airbrush_effect(d, request(0));
        accepted(r);
        check(r.performed && r.history_recorded && d.can_undo(),
              "radius zero creates Texture and partial history for Paint and Select");
        const auto written = texture(d.data);
        d.undo();
        auto a = decode_vector_paint_archive(d.data.layers[0]);
        check((a.faces[0].value.flags & 15) == 1 && !d.can_undo() && d.can_redo(), "Undo restores solid Face closure");
        d.redo();
        a = decode_vector_paint_archive(d.data.layers[0]);
        check((a.faces[0].value.flags & 15) == 4 && a.faces[0].value.color == 0,
              "Redo native clone clears non-solid latent Color64");
        const auto reopened = decode_cel(encode_cel(d.data));
        check(texture(reopened).offscreen == written.offscreen, "Texture survives CEL persistence");
    }
    auto source = retas_test::airbrush_fixture();
    Document d(source);
    std::stop_source stop;
    stop.request_stop();
    auto r = execute_vector_airbrush_effect(d, request(), stop.get_token());
    check(r.cancelled && !d.can_undo() && modal_detail::data_same(source, d.data),
          "cancelled operation leaves artwork/history unchanged");
    auto bad = request(4097);
    r = execute_vector_airbrush_effect(d, bad);
    check(!r.error.empty() && !d.can_undo() && modal_detail::data_same(source, d.data), "radius refusal is atomic");
}
void document_material_chain() {
    auto source = retas_test::airbrush_fixture();
    source.layers[0].family = 0x20800000;
    Document d(source);
    auto result = execute_vector_airbrush_effect(d, request(0));
    accepted(result);
    check(result.performed, "Select Airbrush creates initial typed history baseline");
    const auto first = texture(d.data).offscreen;
    GradationToolSettings settings;
    settings.stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 1}};
    GradationToolSession grad(d, settings);
    check(grad.update({0, 0, 64, 0, 1}).accepted && grad.finish().performed,
          "ordinary Select GRAD publishes its whole-owner history");
    result = execute_vector_airbrush_effect(d, request(0));
    accepted(result);
    check(result.performed, "Airbrush after GRAD binds current Select content");
    d.undo();
    auto a = decode_vector_paint_archive(d.data.layers[0]);
    check(!a.gradations.empty() && a.textures.empty() && (a.faces.front().value.flags & 15) == 2,
          "Airbrush Undo restores preceding GRAD instead of stale Texture baseline");
    d.redo();
    check(!decode_vector_paint_archive(d.data.layers[0]).textures.empty(),
          "Airbrush Redo restores Texture after generic producer");
    d.undo();
    d.undo();
    check(texture(d.data).offscreen == first, "generic GRAD Undo restores initial Texture");
    result = execute_vector_airbrush_effect(d, request(0));
    accepted(result);
    check(result.performed, "Airbrush after generic Undo captures restored source");
    d.undo();
    check(texture(d.data).offscreen == first, "new Airbrush Undo retains source restored by generic history");
}
void history_gate() {
    using vector_paint_history_detail::Manager;
    vector_paint_history_detail::Budget b;
    auto paint = retas_test::airbrush_fixture(), select = retas_test::airbrush_fixture();
    select.layers[0].family = 0x20800000;
    const auto prior = Manager::ensure({}, paint.layers[0], b);
    const auto default_select = Manager::ensure(prior, select.layers[0], b, true);
    check(!default_select->paint_baseline(), "different owner cannot inherit explicit Select Paint history capability");
    const auto enabled = Manager::ensure(default_select, select.layers[0], b, false, false, true);
    check(enabled->paint_baseline() != nullptr, "explicit Select Paint history creates baseline");
    const auto refreshed = Manager::ensure(enabled, select.layers[0], b, true);
    check(refreshed->paint_baseline() != nullptr, "same-owner Select baseline survives forced refresh");
}
void halo_budget() {
    Raster source(7, 7, 32, 144);
    // One output visits 7x7 samples, its center and seven column sums.
    constexpr auto cost = 8u * (49 + 1 + 7);
    auto run = [&](std::uint64_t& bytes, std::uint64_t& work) {
        airbrush_texture_detail::mean(source, {}, 3, false, nullptr, {3, 3, 4, 4},
                                      airbrush_texture_detail::MeanSource::Surface, {bytes, work}, {});
    };
    std::uint64_t bytes{}, work = capacity::counter - cost + 1;
    bool refused = false;
    try {
        run(bytes, work);
    } catch (const std::length_error&) {
        refused = true;
    }
    check(refused && bytes == 0 && source.tiles.empty(), "halo work must be charged before storage or sampling");
    work = capacity::counter - cost;
    run(bytes, work);
    check(work == capacity::counter && bytes > 0, "exact halo work allowance did not fit");
}
void dilation() {
    Raster source(7, 1, 32, 144);
    source.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    source.set_pixel(4, 0, Pixel::rgba8(0, 0, 255));
    std::uint64_t bytes{}, work{};
    auto result = airbrush_texture_detail::dilate_twice(source, {0, 0, 7, 1}, {bytes, work}, {});
    for (int x = 0; x < 7; ++x)
        check(result.pixel(x, 0) == (x < 2 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(0, 0, 255)),
              "two frozen passes preserve later scan overwrite precedence");
}
}  // namespace
int main() {
    try {
        arithmetic();
        classes();
        scopes();
        gates_dpi_missing();
        actual_materials();
        partial_history();
        history_and_failure();
        dilation();
        halo_budget();
        history_gate();
        document_material_chain();
        std::cout << checks << " vector Airbrush checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
