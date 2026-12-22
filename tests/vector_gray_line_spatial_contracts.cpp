#include "../src/vector/edit/vector_gray_line_spatial.hpp"
#include "vector_gray_line_spatial_fixture.hpp"
#include <iostream>

namespace {
using namespace retas;
using namespace gray_line_oracle;
std::size_t checks{};
void check(bool condition, const char* message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{128}, storage{}, work{};
};
vector_gray_detail::GraySpatialResult run(DocumentData& data, const vector_probe_detail::Scope& scope, Ledger& budget,
                                          std::stop_token stop = {}) {
    auto& layer = data.layers.at(0);
    budget.wire = layer.specific.size() + layer.planes.at(layer.current_plane).specific.size();
    if (layer.family == 0x21200000 || layer.family == 0x20800000) {
        auto paint = decode_vector_paint_archive(layer);
        auto& a = paint.base;
        budget.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() +
                       a.crosspoints.size() + a.lines.size();
        const auto r =
            vector_gray_detail::gray_spatial(a, &paint, layer, layer.current_plane, scope, requested_color, budget.wire,
                                             budget.nodes, budget.refs, budget.storage, budget.work, stop);
        layer.specific = encode_vector_paint_archive(paint);
        return r;
    }
    auto a = decode_vector_line_archive(layer);
    budget.nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
                   a.lines.size();
    const auto r =
        vector_gray_detail::gray_spatial(a, nullptr, layer, layer.current_plane, scope, requested_color, budget.wire,
                                         budget.nodes, budget.refs, budget.storage, budget.work, stop);
    layer.specific = encode_vector_line_archive(a);
    return r;
}
void compare(const DocumentData& got, const DocumentData& wanted) {
    check(encode_cel(got) == encode_cel(wanted),
          "Full CEL matches positional literal pools, tails and physical owner lists");
    check(got.layers[0].runtime_vector_high_water == wanted.layers[0].runtime_vector_high_water,
          "Every runtime sparse-pool H matches the independent literal");
    const auto raw = encode_cel(got);
    check(encode_cel(decode_cel(raw)) == raw, "Complete native CEL reopens canonically");
    for (int depth : {32, 64}) {
        const auto image = got.composite(depth), oracle = wanted.composite(depth);
        check(image.width == oracle.width && image.height == oracle.height, "Consumer dimensions match");
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x)
                check(image.pixel(x, y) == oracle.pixel(x, y),
                      "Every real composite RGBA pixel matches the literal candidate");
    }
}
void variants(DocumentData& source, DocumentData& wanted, Owner owner, bool temp, unsigned alias) {
    if (!pure(owner) && temp)
        source.layers[0].family = wanted.layers[0].family = 0x24400000;
    if (pure(owner))
        source.active_plane()->family = wanted.active_plane()->family = alias;
}
void spatial_cases() {
    for (int depth : {32, 64})
        for (Owner owner : {Owner::Vert2121, Owner::Vert2122, Owner::PaintPure, Owner::SelectPure})
            for (int selector : {0, 1})
                for (bool temp : {false, true})
                    for (unsigned alias : {0x21110001u, 0x21120001u}) {
                        if ((pure(owner) && temp) || (!pure(owner) && alias == 0x21120001))
                            continue;
                        for (bool mask : {false, true}) {
                            auto source = spatial(depth, owner, selector, false, mask);
                            auto wanted = spatial(depth, owner, selector, true, mask);
                            variants(source, wanted, owner, temp, alias);
                            for (int state : {1, 2}) {
                                auto data = source;
                                Ledger ledger;
                                // State aliases share the same actual scope; no Frozen208 transfer.
                                auto selection = actual_mask(state == 1 ? SelectionLayerState::Mask
                                                                        : static_cast<SelectionLayerState>(4));
                                const auto scope =
                                    mask ? vector_probe_detail::Scope::masked(*selection.mask, 16, {}, selection.bounds,
                                                                              {ledger.work, {}})
                                         : vector_probe_detail::Scope::rectangle({128, 112, 256, 144});
                                const auto r = run(data, scope, ledger);
                                check(r.performed && r.changed == (mask ? mask_changed : rectangle_changed) &&
                                          r.context == spatial_context,
                                      "Spatial accepted LC damage is distinct from original context damage");
                                compare(data, wanted);
                                check(selection.mask->extent({0, 0, 64, 32}) == Rect{8, 7, 8, 2},
                                      "Actual RasterMask is borrowed without modification");
                            }
                        }
                        auto data = spatial_full(depth, owner, selector, false);
                        auto wanted = spatial_full(depth, owner, selector, true);
                        variants(data, wanted, owner, temp, alias);
                        Ledger ledger;
                        const auto r = run(data, vector_probe_detail::Scope::rectangle({0, 0, 1024, 512}), ledger);
                        check(r.performed && r.changed == spatial_context && r.context == spatial_context,
                              "Full actual rectangle still retires old LC and creates selected LC");
                        compare(data, wanted);
                        data = no_selected(depth, owner, false);
                        wanted = no_selected(depth, owner, true);
                        variants(data, wanted, owner, temp, alias);
                        ledger = {};
                        const auto snap = run(data, vector_probe_detail::Scope::rectangle({16, 0, 32, 16}), ledger);
                        check(!snap.performed && snap.changed == VectorBounds{} && snap.context == no_selected_context,
                              "No-selected internal snap retains positive context and actual topology");
                        compare(data, wanted);
                    }
}
void edge_cases() {
    {
        auto data = spatial(64, Owner::Vert2121, 1, false, false);
        auto a = decode_vector_line_archive(data.layers[0]);
        auto sub = a.subcurves[0].value;
        sub.model = 4;
        sub.scales.clear();
        a.subcurves.push_back({2, sub, {0xd1}});
        for (auto& v : a.vertices)
            v.value.subcurves.push_back(2);
        auto model = a.models[0].value;
        model.subcurves = {2};
        model.flags = 3;
        model.line = 2;
        a.models.push_back({4, model, {0xd2}});
        auto line = a.lines[0].value;
        line.members = {{4, 1}};
        a.lines.push_back({2, line, {0xd3}});
        a.high_water = {1, 1, 2, 4, -1, 2};
        data.layers[0].specific = encode_vector_line_archive(a);
        data.layers[0].planes[0].specific = vert_lists({0, 1}, {0, 4}, {0, 2});
        auto wanted = data;
        // Literal full-scope allocation sequence: allocate LC1/release LC0,
        // then allocate LC0/release LC2. Original LC2 must still be visited;
        // newly allocated LC1 must not be visited again. Native final H is1.
        a.models[0].value.line = 1;
        a.models[1].value.line = 0;
        // 59B840(1) refreshes this fixed-radius1 MC/LC box from endpoints
        // (0,128),(512,128): floor/minus1 and floor/plus1 inclusivity.
        a.models[1].value.scalars = {0, 128, 513, 129, -1, 127, 514, 130};
        auto first = a.lines[0].value;
        first.color = gray_color;
        line.color = gray_color;
        line.archived_bounds = {-1, 127, 514, 130};
        a.lines = {{0, line, {}}, {1, first, {}}};
        a.high_water[5] = 1;
        wanted.layers[0].specific = encode_vector_line_archive(a);
        wanted.layers[0].planes[0].specific = vert_lists({0, 1}, {0, 4}, {1, 0});
        wanted.layers[0].runtime_vector_high_water[5] = 1;
        Ledger ledger;
        const auto r = run(data, vector_probe_detail::Scope::rectangle({-16, 0, 1040, 512}), ledger);
        check(r.performed && r.changed == spatial_context && r.context == spatial_context,
              "Original sparse multi-LC chain is visited exactly once despite selected/residual allocations");
        compare(data, wanted);
    }
    for (Owner owner : {Owner::Vert2121, Owner::PaintPure}) {
        {
            auto data = spatial(64, owner, 1, false, false);
            auto paint = pure(owner) ? decode_vector_paint_archive(data.layers[0]) : VectorPaintArchive{};
            auto line = pure(owner) ? VectorLineArchive{} : decode_vector_line_archive(data.layers[0]);
            auto& a = pure(owner) ? paint.base : line;
            const int mc = pure(owner) ? 1 : 0, sc = pure(owner) ? 4 : 0;
            auto& model = std::ranges::find(a.models, mc, &VectorPoolRecord<VectorModelCurve>::index)->value;
            model.scalars = {127, 128, 129, 129, 125, 126, 131, 131};
            const auto& sub = std::ranges::find(a.subcurves, sc, &VectorPoolRecord<VectorSubcurve>::index)->value;
            std::ranges::find(a.vertices, sub.vertex_a, &VectorPoolRecord<VectorVertex>::index)->value.x = 127;
            std::ranges::find(a.vertices, sub.vertex_b, &VectorPoolRecord<VectorVertex>::index)->value.x = 128;
            data.layers[0].specific =
                pure(owner) ? encode_vector_paint_archive(paint) : encode_vector_line_archive(line);
            const auto wanted = data;
            Ledger budget;
            const auto r = run(data, vector_probe_detail::Scope::rectangle({128, 112, 144, 144}), budget);
            check(!r.performed && r.changed == VectorBounds{} && r.context == spatial_context,
                  "Endpoint-only Any hit retains positive context with zero selected LC and no storage edit");
            compare(data, wanted);
        }
        for (bool mask : {false, true}) {
            auto data = spatial(64, owner, 1, false, mask, gray_color);
            const auto wanted = spatial(64, owner, 1, true, mask, gray_color);
            Ledger ledger;
            const auto selection = actual_mask();
            const auto scope =
                mask ? vector_probe_detail::Scope::masked(*selection.mask, 16, {}, selection.bounds, {ledger.work, {}})
                     : vector_probe_detail::Scope::rectangle({128, 112, 256, 144});
            const auto r = run(data, scope, ledger);
            check(r.performed, "Equal-color selected LC still reports native acceptance");
            compare(data, wanted);
        }
        for (bool mask : {false, true}) {
            auto data = spatial(64, owner, 1, false, mask);
            const auto raw = encode_cel(data);
            Ledger ledger;
            BinaryMask empty(64, 32);
            const auto scope =
                mask ? vector_probe_detail::Scope::masked(empty, 16, {}, Rect{0, 0, 64, 32}, {ledger.work, {}})
                     : vector_probe_detail::Scope::rectangle({640, 320, 656, 336});
            const auto r = run(data, scope, ledger);
            check(!r.performed && r.changed == VectorBounds{} && r.context == VectorBounds{} && encode_cel(data) == raw,
                  "Miss and empty real mask leave complete source unchanged");
        }
    }
    for (int failure = 0; failure < 6; ++failure) {
        auto source = spatial(64, Owner::Vert2121, 1, false, false);
        const auto source_wire = encode_cel(source);
        auto candidate = source;
        auto& layer = candidate.layers[0];
        auto a = decode_vector_line_archive(layer);
        Ledger ledger;
        ledger.wire = failure == 1 ? UINT32_MAX : 1024;
        ledger.nodes = failure == 2 ? UINT64_MAX : 10;
        ledger.refs = failure == 3 ? UINT64_MAX : 16;
        ledger.storage = failure == 4 ? std::uint64_t(PTRDIFF_MAX) : 0;
        ledger.work = failure == 5 ? UINT64_MAX : 0;
        std::stop_source stop;
        if (failure == 0)
            stop.request_stop();
        bool rejected{};
        try {
            (void)vector_gray_detail::gray_spatial(
                a, nullptr, layer, 0, vector_probe_detail::Scope::rectangle({128, 112, 256, 144}), requested_color,
                ledger.wire, ledger.nodes, ledger.refs, ledger.storage, ledger.work, stop.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected && encode_cel(source) == source_wire,
              "Cancelled/exhausted ledger candidate is rejected and source remains unpublished");
    }
    auto data = spatial(64, Owner::Vert2121, 1, false, false);
    auto a = decode_vector_line_archive(data.layers[0]);
    Ledger ledger;
    bool rejected{};
    try {
        (void)vector_gray_detail::gray_spatial(a, nullptr, data.layers[0], 0, {}, requested_color, ledger.wire,
                                               ledger.nodes, ledger.refs, ledger.storage, ledger.work, {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "Unconfigured scope cannot silently become force-all");
    auto pure_data = spatial(64, Owner::PaintPure, 1, false, false);
    auto paint = decode_vector_paint_archive(pure_data.layers[0]);
    auto detached = paint.base;
    for (bool missing : {false, true}) {
        rejected = false;
        ledger = {};
        try {
            (void)vector_gray_detail::gray_spatial(detached, missing ? nullptr : &paint, pure_data.layers[0], 1,
                                                   vector_probe_detail::Scope::rectangle({128, 112, 256, 144}),
                                                   requested_color, ledger.wire, ledger.nodes, ledger.refs,
                                                   ledger.storage, ledger.work, {});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "Pure-Line rejects missing Border owner and detached Paint base identity");
    }
}
}  // namespace
int main() {
    try {
        spatial_cases();
        edge_cases();
        std::cout << checks << " GrayLine spatial checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
