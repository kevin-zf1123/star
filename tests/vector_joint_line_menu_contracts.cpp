#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "retas/joint_line.hpp"
#include "vector_joint_line_fixture.hpp"
#include "vector_joint_connect_fixture.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <semaphore>
#include <thread>
#include <unistd.h>
namespace {
using namespace retas;
int checks{};
void check(bool b, const std::string& m) {
    ++checks;
    if (!b)
        throw std::runtime_error(m);
}
Document make(const joint_oracle::Graph& g, int depth = 32, unsigned family = 0x22100000, unsigned plane = 0x21210001,
              std::array<int, 2> origin = {}) {
    Document d(decode_cel(joint_oracle::fixture(g, depth, family)));
    d.data.layers[0].common.x = origin[0];
    d.data.layers[0].common.y = origin[1];
    for (auto& p : d.data.layers[0].planes)
        p.family = plane;
    return d;
}
Document expected_document(const joint_oracle::Graph& g, int depth = 32, unsigned family = 0x22100000,
                           unsigned plane = 0x21210001, std::array<int, 2> origin = {}) {
    auto d = make(g, depth, family, plane, origin);
    d.data.layers[0].specific =
        retas_test::raw_vector_fixture::live_document(joint_oracle::fixture(g, depth, family)).layers[0].specific;
    return d;
}
std::shared_ptr<BinaryMask> mask(int w, int h, std::initializer_list<std::array<int, 2>> bits) {
    auto m = std::make_shared<BinaryMask>(w, h);
    for (auto p : bits)
        m->set(p[0], p[1]);
    return m;
}
void selection_same(const RegionSelection& a, const RegionSelection& b) {
    check(a.state == b.state && a.bounds == b.bounds && a.origin == b.origin && a.carrier_size == b.carrier_size &&
              a.mask == b.mask,
          "history preserves the captured selection carrier identity and frame");
}
void verify(Document& d, const Bytes& before, const Bytes& wanted, const JointLineResult& r, Rect dirty,
            const RegionSelection& selection) {
    if (!r.handled)
        std::cerr << r.error << '\n';
    check(r.handled && r.performed && r.storage_changed && r.history_recorded && r.dirty == dirty,
          "native menu result owns complete graph history and document-pixel damage");
    check(encode_cel(d.data) == wanted,
          "full independently authored CEL graph, profiles, raw flags, pools and aliases");
    selection_same(d.region_selection, selection);
    check(encode_cel(decode_cel(wanted)) == retas_test::load_expectation::file(wanted),
          "complete CEL reopen is stable");
    d.undo();
    check(encode_cel(d.data) == before, "Undo restores exact input and allocator snapshot");
    selection_same(d.region_selection, selection);
    d.redo();
    check(encode_cel(d.data) == wanted, "Redo restores complete output");
    selection_same(d.region_selection, selection);
}
void masks_and_aliases() {
    JointLineSettings s;
    s.gather_vector_edge = 1;
    s.range.pen_type = 5;
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (unsigned plane : {0x21210001u, 0x21220001u})
                for (int state : {3, 4})
                    for (const char* name : {"g2", "cross", "g1"}) {
                        const auto& c = *std::ranges::find(joint_oracle::cases, std::string_view(name),
                                                           [](const auto& c) { return std::string_view(c.name); });
                        auto d = make(c.source, depth, owner, plane, {100, -30});
                        auto expected = expected_document(c.expected, depth, owner, plane, {100, -30});
                        // Carrier coordinates13/17 -> owner8/12. The midpoint15 is denied.
                        d.region_selection = {SelectionLayerState(state),
                                              {12, 10, 6, 2},
                                              {95, -33},
                                              mask(32, 24, {{13, 11}, {17, 11}}),
                                              {32, 24}};
                        const auto selection = d.region_selection;
                        const auto before = encode_cel(d.data), wanted = encode_cel(expected.data);
                        JointLineMenuPacket p;
                        p.alternate_edit_mode = true;
                        auto dirty = c.dirty;
                        dirty.x += 100;
                        dirty.y -= 30;
                        verify(d, before, wanted, execute_joint_line_menu(d, s, false, p), dirty, selection);
                        check(
                            !selection.mask->test(15, 11),
                            "Gather and singleton continuation can cross a denied mask interior without inventing write clipping");
                        if (state == 3 && std::string_view(name) == "g2" && plane == 0x21210001) {
                            const auto path = std::filesystem::temp_directory_path() /
                                              ("retas-joint-menu-" + std::to_string(getpid()) + "-" +
                                               std::to_string(depth) + "-" + std::to_string(owner) + ".cel");
                            d.save(path);
                            auto reopened = decode_cel(read_file(path));
                            std::filesystem::remove(path);
                            check(encode_cel(reopened) == wanted,
                                  "actual disk save/reopen retains the full sparse joined graph");
                        }
                    }
}
void rectangle_states() {
    const auto& c = joint_oracle::cases.front();
    JointLineSettings s;
    s.gather_vector_edge = 1;
    for (int state : {0, 1, 2})
        for (int depth : {32, 64}) {
            auto d = make(c.source, depth);
            d.region_selection = {SelectionLayerState(state), c.roi, {5, 0}, mask(64, 64, {}), {64, 64}};
            JointLineMenuPacket p;
            if (state == 0) {
                d.region_selection.origin = {-7, 0};
                d.region_selection.carrier_size = {13, 9};
                d.region_selection.mask = mask(13, 9, {});
                p.reference_bounds = Rect{40, 40, 1, 1};
            }
            const auto snap = d.region_selection;
            const auto before = encode_cel(d.data);
            verify(d, before, encode_cel(expected_document(c.expected, depth).data),
                   execute_joint_line_menu(d, s, false, p), c.dirty, snap);
            // A full state0 carrier selects both endpoints and excludes each LC.
            // States1/2 use the stored rectangle.
            if (state == 0) {
                d = make(c.source, depth);
                d.region_selection = cleared_selection();
                const auto original = encode_cel(d.data);
                const auto r = execute_joint_line_menu(d, s, false);
                check(r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == original,
                      "state0 consumes carrier extent rather than dormant stored bounds");
            }
        }
    auto d = make(c.source);
    d.region_selection = cleared_selection({20, 0}, {4, 64});
    const auto original = encode_cel(d.data);
    const auto r = execute_joint_line_menu(d, s, false);
    check(r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == original,
          "custom reference carrier supplies state0 extent and translated footprint clipping");
    d = make(c.source);
    d.region_selection = rectangle_selection({70, 7, 6, 2});
    const auto miss = execute_joint_line_menu(d, s, false);
    check(miss.handled && !miss.performed && !d.can_undo(),
          "empty owner-reference intersection is a no-op before graph allocation");
}
void ordinary() {
    for (int depth : {32, 64})
        for (unsigned owner : {0x22100000u, 0x24400000u})
            for (const auto& c : ordinary_oracle::cases) {
                auto d = make(c.source, depth, owner);
                auto m = std::make_shared<BinaryMask>(64, 64);
                // These ordinary literals already have independent ASM topology oracles.
                // Dense selected bits preserve the source range; a wholly denied row
                // outside every source/hit supplies a nonrectangular actual carrier.
                for (int y = 0; y < 64; ++y)
                    for (int x = 0; x < 64; ++x)
                        if (y != 63)
                            m->set(x, y);
                d.region_selection = {SelectionLayerState::Mask, c.roi, {}, m, {64, 64}};
                const auto snap = d.region_selection;
                const auto before = encode_cel(d.data);
                JointLineSettings s;
                s.gap_px = c.gap_px;
                verify(d, before, encode_cel(expected_document(c.expected, depth, owner).data),
                       execute_joint_line_menu(d, s, false), c.dirty, snap);
            }
}
void projected_selection() {
    const auto& c = joint_oracle::cases.front();
    JointLineSettings s;
    s.gather_vector_edge = 1;
    for (int depth : {32, 64}) {
        auto d = make(c.source, depth);
        RegionSelection region{
            SelectionLayerState::Mask, {12, 10, 6, 2}, {-5, -3}, mask(32, 24, {{13, 11}, {17, 11}}), {32, 24}};
        const auto projected = project_selection(region, {}, 64, 64);
        check(projected && projected->contains(8, 8) && projected->contains(12, 8) && !projected->contains(10, 8),
              "existing projected gate carries nonconvex bits with exactly one origin subtraction");
        const auto before = encode_cel(d.data);
        auto r = execute_joint_line(d, s, false, {}, nullptr, {}, {}, LineEditCaller::Tool, projected);
        check(r.handled && r.performed && r.history_recorded &&
                  encode_cel(d.data) == encode_cel(expected_document(c.expected, depth).data),
              "legacy public apply/execute now consumes actual projected selection rather than rejecting it");
        d.undo();
        check(encode_cel(d.data) == before, "projected adapter is one reversible transaction");
        d = make(c.source, depth);
        BinaryMask denied(64, 64);
        r = execute_joint_line(d, s, false, {}, &denied, {}, {}, LineEditCaller::Tool, projected);
        check(r.handled && !r.performed && encode_cel(d.data) == before && !d.can_undo(),
              "projected selection intersects explicit endpoint mask without replacing either carrier");
        const auto& singleton = *std::ranges::find(joint_oracle::cases, std::string_view("g1"),
                                                   [](const auto& c) { return std::string_view(c.name); });
        d = make(singleton.source, depth);
        d.region_selection = {SelectionLayerState::Mask, c.roi, {}, mask(64, 64, {{8, 8}}), {64, 64}};
        const auto saved = encode_cel(d.data);
        r = execute_joint_line_menu(d, s, false);
        check(r.handled && !r.performed && !d.can_undo() && encode_cel(d.data) == saved,
              "actual mask rejects singleton continuation and nearest fallback when first hit is denied");
    }
}
void failures() {
    const auto& c = joint_oracle::cases.front();
    JointLineSettings s;
    s.gather_vector_edge = 1;
    for (int variant = 0; variant < 6; ++variant) {
        auto d = make(c.source);
        d.region_selection = rectangle_selection(c.roi);
        JointLineMenuPacket p;
        if (variant == 0)
            d.region_selection.state = SelectionLayerState::Mask;
        if (variant == 1) {
            d.region_selection.mask = mask(32, 32, {});
            d.region_selection.carrier_size = {64, 64};
        }
        if (variant == 2)
            d.region_selection.state = SelectionLayerState(5);
        if (variant == 3)
            p.reference_bounds = Rect{0, 0, -1, 1};
        if (variant == 4) {
            d.data.layers[0].common.x = INT32_MIN;
            d.region_selection.origin = {INT32_MIN, 0};
            d.region_selection.bounds = {1, 7, 12, 2};
        }
        if (variant == 5) {
            d.data.layers[0].planes[0].specific.pop_back();
            d.data.layers[0].planes[0].specific.resize(1);
        }
        const auto before = encode_cel(d.data);
        const auto selection = d.region_selection;
        const auto r = execute_joint_line_menu(d, s, false, p);
        check(!r.handled && !r.performed && !r.history_recorded && !d.can_undo() && encode_cel(d.data) == before,
              "invalid captured context or consumed graph rejects atomically");
        selection_same(d.region_selection, selection);
    }
    auto d = make(c.source);
    d.region_selection = rectangle_selection(c.roi);
    const auto before = encode_cel(d.data);
    std::stop_source stopped;
    stopped.request_stop();
    const auto r = execute_joint_line_menu(d, s, false, {}, stopped.get_token());
    check(r.cancelled && !r.performed && !d.can_undo() && encode_cel(d.data) == before,
          "pre-cancel leaves complete document and history untouched");
    // Cancellation after entry during bounded projected-mask initialization.
    // The source graph stays small; no enormous synthetic graph is required.
    d = make(c.source);
    d.data.layers[0].common.width = d.data.layers[0].common.height = 8192;
    RegionSelection big{
        SelectionLayerState::Mask, {0, 0, 8192, 8192}, {}, mask(8192, 8192, {{8, 8}, {12, 8}}), {8192, 8192}};
    const auto projected = project_selection(big, {}, 8192, 8192);
    const auto original = encode_cel(d.data);
    std::stop_source late;
    std::binary_semaphore entered(0);
    JointLineResult cancelled;
    std::jthread worker([&] {
        entered.release();
        cancelled = execute_joint_line(d, s, false, {}, nullptr, {}, late.get_token(), LineEditCaller::Tool, projected);
    });
    entered.acquire();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    late.request_stop();
    worker.join();
    check(cancelled.cancelled && !cancelled.performed && !cancelled.history_recorded && !d.can_undo() &&
              encode_cel(d.data) == original,
          "post-entry cancellation in projected-mask setup discards private storage and history");
}
void raster_native_frames() {
    for (int depth : {32, 64})
        for (int state : {1, 2, 3, 4}) {
            auto data = make_document(40, 40, depth, 100);
            data.active_plane()->common.flags[2] = 1;
            data.layers[0].common.x = 100;
            data.layers[0].common.y = -30;
            const auto color = depth == 32 ? Pixel::rgba8(210, 30, 40, 127) : Pixel{1234, 23456, 34567, 45678};
            for (int x : {8, 9, 10, 15, 16, 17})
                data.active_plane()->raster->set_pixel(x, 20, color);
            auto expected = data;
            for (int x = 11; x < 15; ++x)
                expected.active_plane()->raster->set_pixel(x, 20, color);
            Document d(data);
            d.region_selection = {SelectionLayerState(state),
                                  {13, 22, 5, 1},
                                  {97, -32},
                                  mask(32, 24,
                                       state >= 3 ? std::initializer_list<std::array<int, 2>>{{7, 18}, {12, 18}}
                                                  : std::initializer_list<std::array<int, 2>>{}),
                                  {32, 24}};
            const auto snap = d.region_selection;
            const auto before = encode_cel(d.data);
            JointLineSettings settings;
            settings.line_width_px = 1;
            const auto r = execute_joint_line_menu(d, settings, false);
            check(r.handled && r.performed && r.history_recorded && r.connectors == 1 && r.changed_pixels == 4 &&
                      r.dirty == Rect{110, -10, 6, 1},
                  "native raster translates work by delta and independently samples actual mask at point+delta");
            check(encode_cel(d.data) == encode_cel(expected),
                  "full literal raster CEL includes q in the inflated outer column beyond stored reference rectangle");
            selection_same(d.region_selection, snap);
            d.undo();
            check(encode_cel(d.data) == before, "shifted raster menu restores original complete CEL");
            d.redo();
            check(encode_cel(d.data) == encode_cel(expected),
                  "shifted raster menu redo retains exact output and frame");
        }
}
void raster_menu() {
    for (int depth : {32, 64}) {
        auto data = make_document(40, 40, depth, 100);
        data.active_plane()->common.flags[2] = 1;
        const auto red = depth == 32 ? Pixel::rgba8(210, 30, 40, 127) : Pixel{1234, 23456, 34567, 45678};
        for (int x : {8, 9, 10, 15, 16, 17})
            data.active_plane()->raster->set_pixel(x, 20, red);
        Document d(data);
        d.region_selection = {
            SelectionLayerState::Mask, {9, 19, 8, 3}, {}, mask(40, 40, {{10, 20}, {15, 20}}), {40, 40}};
        JointLineSettings s;
        s.gather_vector_edge = 1;
        s.line_width_px = 1;
        const auto snap = d.region_selection;
        const auto before = encode_cel(d.data);
        const auto r = execute_joint_line_menu(d, s, false);
        check(r.handled && r.performed && r.history_recorded && r.changed_pixels == 4 && r.dirty == Rect{10, 20, 6, 1},
              "menu raster ignores Gather and admits only real masked endpoints");
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 40; ++x)
                check(d.data.active_plane()->raster->pixel(x, y) == (y == 20 && x >= 8 && x <= 17 ? red : Pixel{}),
                      "actual RGBA connector crosses the denied mask interior and preserves source color");
        selection_same(d.region_selection, snap);
        d.undo();
        check(encode_cel(d.data) == before, "raster menu output owns reversible history");
        JointLineMenuPacket p;
        p.alternate_edit_mode = true;
        const auto refused = execute_joint_line_menu(d, s, false, p);
        check(!refused.handled && !refused.performed && !d.can_undo() && encode_cel(d.data) == before,
              "alternate native menu vector query rejects raster before mutation");
    }
}
}  // namespace
int main() {
    try {
        masks_and_aliases();
        rectangle_states();
        ordinary();
        projected_selection();
        failures();
        raster_native_frames();
        raster_menu();
        std::cout << "PASS " << checks << " JointLine menu selection contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
