#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/move_plane.hpp"
#include "retas/layer_plane.hpp"
#include "retas/fill.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <iostream>

using namespace retas;
namespace {
std::size_t checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> void reject(F f) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, "unsafe input rejects");
}
DocumentData source(int width = 4, int height = 3, int depth = 32) {
    auto d = make_document(width, height);
    LayerCreateOptions o;
    o.family = 0x11001000;
    o.depth = depth;
    d.layers = {make_layer(d.base, o)};
    d.layers[0].current_plane = 0;
    d.layers[0].common.flags[2] = 1;
    return d;
}
void put(Plane& p, int x, int y, std::uint64_t word) {
    selection_detail::store_raw_pixel(*p.raster, x, y, word);
}
std::uint64_t get(const Plane& p, int x, int y) {
    return selection_detail::raw_pixel(*p.raster, x, y);
}
void surface(Plane& p, int w, int h, int depth, double dpi) {
    p.common.width = w;
    p.common.height = h;
    p.common.depth = depth;
    p.common.resolution = dpi;
    p.raster = Raster(w, h, depth, dpi);
}
void query_and_scan() {
    for (int state = 0; state < 5; ++state)
        for (int root : {-1, 0, 1})
            for (int plane : {-1, 0, 1, 2}) {
                auto d = source();
                d.current_layer = root;
                d.layers[0].current_plane = plane;
                d.layers[0].common.flags = {1, 0, 0, 0, 0};
                RegionSelection s;
                s.state = SelectionLayerState(state);
                check(can_move_plane(d, s) == (state && root == 0 && (plane == 0 || plane == 1)),
                      "query checks current root and plane only, ignoring visibility lock marks and bounds");
            }
    auto d = source();
    d.layers.push_back(make_layer(d.base, LayerCreateOptions{}));
    d.current_layer = 1;
    auto& l = d.layers[0];
    l.common.flags = {1, 0, 0, 0, 0};
    l.common.runtime_operable = false;
    l.planes.push_back(make_plane(l, 0x12100001));
    l.planes.push_back(make_plane(l, 0x10000001));
    put(l.planes[0], 1, 1, 0xff102030);
    put(l.planes[1], 2, 1, 0xff405060);
    Document doc(d);
    doc.set_region_selection(full_selection(4, 3));
    check(!can_move_plane(doc.data, doc.region_selection), "direct execute can have disabled current-owner query");
    const auto out = doc.move_plane();
    check(out.handled && out.performed && out.layer == 0 && out.source_plane == 0 && out.destination_plane == 2 &&
              out.raster_items == 3,
          "execution selects first owner and last noncurrent eligible plane");
    const auto& after = doc.data.layers[0];
    check(after.planes[0].raster->tiles.empty() && get(after.planes[2], 1, 1) == 0xff102030 &&
              get(after.planes[1], 2, 1) == 0xff405060,
          "only source and last companion change");
    check(after.planes[0].raster_modified && after.planes[1].raster_modified && after.planes[2].raster_modified &&
              !after.planes[3].raster_modified,
          "history marks every eligible plane including unchanged middle, excluding base");
    check(doc.data.current_layer == 1 && doc.modified() && doc.can_undo(),
          "execution retains current root and records content history");
    doc.data.layers[0].planes[1].common.opacity = 17;
    doc.undo();
    check(get(doc.data.layers[0].planes[0], 1, 1) == 0xff102030 &&
              get(doc.data.layers[0].planes[2], 1, 1) == 0xffffff && doc.data.layers[0].planes[1].common.opacity == 17,
          "typed undo restores raster ROI while retaining later metadata");
    doc.redo();
    check(get(doc.data.layers[0].planes[2], 1, 1) == 0xff102030, "redo restores companion");
}
void selections() {
    for (int state : {1, 2, 3, 4}) {
        auto d = source();
        auto& l = d.layers[0];
        for (int x = 0; x < 4; ++x)
            put(l.planes[0], x, 1, 0xff102030);
        put(l.planes[1], 3, 2, 0xff405060);
        Document doc(d);
        auto s = state == 1 ? full_selection(4, 3) : rectangle_selection({1, 1, 2, 1}, {}, {4, 3});
        s.state = SelectionLayerState(state);
        if (state >= 3) {
            auto mask = std::make_shared<BinaryMask>(4, 3);
            mask->set(1, 1);
            s.mask = mask;
        }
        doc.set_region_selection(s);
        const auto stored = doc.region_selection;
        const auto out = doc.move_plane();
        check(out.performed && out.raster_items == 2 && doc.region_selection == stored,
              "all live states preserve exact selection snapshot");
        for (int x = 0; x < 4; ++x) {
            const bool selected = state == 1 || (state == 2 ? (x == 1 || x == 2) : x == 1);
            check(get(doc.data.layers[0].planes[0], x, 1) == (selected ? 0xffffffu : 0xff102030u),
                  "source clears exactly full/rect/mask scope");
            check(get(doc.data.layers[0].planes[1], x, 1) == (selected ? 0xff102030u : 0xffffffu),
                  "companion receives exactly full/rect/mask scope");
        }
        check(get(doc.data.layers[0].planes[1], 3, 2) == 0xff405060, "companion existing artwork survives compositing");
        doc.undo();
        check(doc.data.layers[0].planes[0].raster->same_pixels(*d.layers[0].planes[0].raster),
              "scope history undoes source");
        doc.redo();
        check(get(doc.data.layers[0].planes[1], 1, 1) == 0xff102030, "scope history redoes destination");
    }
    for (bool backed : {false, true}) {
        auto d = source();
        put(d.layers[0].planes[0], 1, 1, 0xff102030);
        auto mask = std::make_shared<BinaryMask>(4, 3);
        if (backed)
            mask->materialize_block(0, 0);
        auto s = rectangle_selection({0, 0, 4, 3}, {}, {4, 3});
        s.state = SelectionLayerState::Mask;
        s.mask = mask;
        Document doc(d);
        doc.set_region_selection(s);
        check(doc.move_plane().performed && get(doc.data.layers[0].planes[0], 1, 1) == 0xff102030 &&
                  doc.data.layers[0].planes[1].raster->tiles.empty(),
              "absent and backed-zero mask preserve source and clear payload");
    }
}
void modes_and_depths() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int state : {1, 2}) {
            auto d = source();
            auto& l = d.layers[0];
            for (auto& p : l.planes)
                surface(p, 4, 3, depth, 144);
            const std::uint64_t ink = depth == 1    ? 1
                                      : depth == 2  ? 3
                                      : depth == 8  ? 255
                                      : depth == 16 ? 255
                                      : depth == 24 ? 0
                                      : depth == 32 ? 0xff123456ull
                                                    : 0xffff123456789abcull;
            put(l.planes[0], 1, 1, ink);
            Document doc(d);
            doc.set_region_selection(state == 1 ? full_selection(4, 3) : rectangle_selection({1, 1, 1, 1}, {}, {4, 3}));
            check(doc.move_plane().performed, "seven canonical depths support full and patch transfer");
            check(get(doc.data.layers[0].planes[0], 1, 1) == selection_detail::clear_word(depth),
                  "seven depth source clear values");
            doc.undo();
            check(get(doc.data.layers[0].planes[0], 1, 1) == ink, "seven depth history preserves raw words");
        }
    for (int state : {1, 2})
        for (int source_mode : {1, 4, 5})
            for (int destination_mode : {1, 4, 5}) {
                auto d = source();
                auto& l = d.layers[0];
                l.planes[0].common.opacity_mode = source_mode;
                l.planes[1].common.opacity_mode = destination_mode;
                put(l.planes[0], 1, 1, 0xffffffff);
                put(l.planes[1], 1, 1, 0xff123456);
                Document doc(d);
                doc.set_region_selection(state == 1 ? full_selection(4, 3)
                                                    : rectangle_selection({1, 1, 1, 1}, {}, {4, 3}));
                doc.move_plane();
                const bool white = destination_mode != 5 && (state == 1 || source_mode != 5);
                check(
                    get(doc.data.layers[0].planes[1], 1, 1) == (white ? 0xffffffffu : 0xff123456u),
                    "factory mode overrides source alpha editing; source white conversion only patches, destination white key controls final blend");
            }
    for (int depth : {32, 64}) {
        auto d = source(4, 3, depth);
        d.layers[0].planes[0].common.opacity = 0;
        d.layers[0].planes[1].common.opacity = 0;
        d.layers[0].common.opacity = 0;
        put(d.layers[0].planes[0], 1, 1, depth == 32 ? 0xff123456ull : 0xffff123456789abcull);
        Document doc(d);
        doc.set_region_selection(full_selection(4, 3));
        doc.move_plane();
        const auto expected = depth == 32 ? 0xff123456ull : 0xffff121256569a9aull;
        check(get(doc.data.layers[0].planes[1], 1, 1) == expected,
              "final CommonCopy3 ignores densities and samples64 through packed32");
    }
}
void geometry_and_failure() {
    auto d = source();
    surface(d.layers[0].planes[1], 4, 3, 64, 144);
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    put(d.layers[0].planes[1], 2, 2, 0xffff123456789abcull);
    Document mismatch(d);
    mismatch.set_region_selection(full_selection(4, 3));
    check(mismatch.move_plane().performed && mismatch.data.layers[0].planes[0].raster->tiles.empty() &&
              get(mismatch.data.layers[0].planes[1], 2, 2) == 0xffff123456789abcull,
          "CopyAll depth mismatch silently skips companion but clears source");
    d = source();
    surface(d.layers[0].planes[0], 5, 3, 32, 144);
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    Document factory(d);
    factory.set_region_selection(full_selection(4, 3));
    check(factory.move_plane().performed && get(factory.data.layers[0].planes[0], 1, 1) == 0xff123456 &&
              factory.data.layers[0].planes[1].raster->tiles.empty(),
          "source-to-factory and factory-to-source CopyAll mismatches are native no-ops");
    d = source();
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    surface(d.layers[0].planes[1], 4, 3, 32, 288);
    Document dpi(d);
    dpi.set_region_selection(full_selection(4, 3));
    check(dpi.move_plane().performed && get(dpi.data.layers[0].planes[1], 1, 1) == 0xff123456,
          "CopyAll ignores unequal source and companion DPI");
    d = source(6, 3);
    d.layers[0].common.x = 2;
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    Document offset(d);
    offset.set_region_selection(rectangle_selection({2, 1, 1, 1}, {1, 0}, {6, 3}));
    const auto out = offset.move_plane();
    check(out.history_region == Rect{3, 1, 1, 1} && get(offset.data.layers[0].planes[1], 1, 1) == 0xff123456,
          "worker subtracts owner origin while history keeps document coordinates");
    offset.undo();
    check(get(offset.data.layers[0].planes[0], 1, 1) == 0xffffff,
          "native history ROI does not restore out-of-ROI source writes");
    Document empty(source());
    empty.set_region_selection(rectangle_selection({100, 100, 1, 1}));
    empty.vector_indication_active = true;
    check(!empty.move_plane().performed && !empty.vector_indication_active && !empty.can_undo(),
          "empty intersection retains completed transient prelude without raster history");
    Document none(source());
    none.set_region_selection(cleared_selection());
    check(!none.move_plane().performed && !none.modified() && !none.can_undo(),
          "cleared selection is handled without content changes");
    for (int bad : {0, 1, 2, 3}) {
        auto x = source();
        if (bad == 0)
            x.layers[0].planes.pop_back();
        if (bad == 1)
            x.layers[0].planes[1].opaque = true;
        if (bad == 2)
            x.layers[0].planes[1].raster->tiles[{0, 0}] = std::make_shared<Bytes>(1);
        if (bad == 3)
            x.layers[0].planes[1].common.resolution = 0;
        Document doc(x);
        doc.set_region_selection(full_selection(4, 3));
        doc.vector_indication_active = true;
        const auto generation = doc.state_generation();
        reject([&] { doc.move_plane(); });
        check(doc.state_generation() == generation && doc.vector_indication_active && !doc.can_undo() &&
                  !doc.modified(),
              "invalid structure rolls back prelude history and data");
    }
    Document cancel(source());
    cancel.set_region_selection(full_selection(4, 3));
    std::stop_source stop;
    stop.request_stop();
    reject([&] { cancel.move_plane(stop.get_token()); });
    check(!cancel.can_undo() && !cancel.modified(), "cancellation publishes nothing");
    cancel.begin_text_preview(123);
    reject([&] { cancel.move_plane(); });
    cancel.end_text_preview(123);
}
void cross_depth() {
    constexpr int depths[]{1, 2, 8, 16, 24, 32, 64};
    constexpr std::uint64_t samples[]{1, 2, 128, 0x6080, 0x123456, 0x80123456, 0x9abc123456789abcull};
    // Independent native getter/setter vectors, followed by same-depth final
    // writeback onto an empty destination. Rows are source, columns destination.
    constexpr std::uint64_t expected[7][7]{{1, 3, 255, 0xff, 0, 0xff000000, 0xffff000000000000ull},
                                           {0, 2, 0, 0xffff, 0xffffff, 0xffffffff, 0xffffffffffffffffull},
                                           {1, 3, 128, 0x80, 0x7f7f7f, 0x80000000, 0x8080000000000000ull},
                                           {0, 3, 80, 0x6080, 0x606060, 0x80606060, 0x8080606060606060ull},
                                           {1, 3, 199, 0x38ff, 0x123456, 0xff123456, 0xffff121234345656ull},
                                           {0, 3, 100, 0x3880, 0x123456, 0x80123456, 0x8080121234345656ull},
                                           {0, 3, 96, 0x5f9a, 0x12569a, 0x9a12569a, 0x9a9a121256569a9aull}};
    for (int s = 0; s < 7; ++s)
        for (int t = 0; t < 7; ++t) {
            auto d = source();
            surface(d.layers[0].planes[0], 4, 3, depths[s], 144);
            surface(d.layers[0].planes[1], 4, 3, depths[t], 144);
            d.layers[0].planes[0].common.opacity_mode = d.layers[0].planes[1].common.opacity_mode = 1;
            put(d.layers[0].planes[0], 1, 1, samples[s]);
            Document doc(d);
            doc.set_region_selection(rectangle_selection({1, 1, 1, 1}, {}, {4, 3}));
            const auto out = doc.move_plane();
            check(out.performed && get(doc.data.layers[0].planes[1], 1, 1) == expected[s][t],
                  "49 native patch getter/setter depth pairs");
            doc.undo();
            check(get(doc.data.layers[0].planes[0], 1, 1) == samples[s],
                  "cross-depth history restores exact source raw sample");
            doc.redo();
            check(get(doc.data.layers[0].planes[1], 1, 1) == expected[s][t],
                  "cross-depth history restores destination");
        }
    for (bool present : {false, true}) {
        auto d = source(300, 2);
        surface(d.layers[0].planes[0], 300, 2, 8, 144);
        surface(d.layers[0].planes[1], 300, 2, 64, 144);
        if (present)
            put(d.layers[0].planes[0], 255, 0, 0);
        Document doc(d);
        doc.set_region_selection(rectangle_selection({255, 0, 1, 1}, {}, {300, 2}));
        doc.move_plane();
        const auto& r = *doc.data.layers[0].planes[1].raster;
        check(r.tiles.contains({0, 0}) && r.tiles.contains({1, 0}) == !present,
              "Copy64 missing-block terminal differs from backed transparent source");
    }
}
void dpi_roundtrip_and_masks() {
    for (int depth : {1, 2, 8, 16, 24}) {
        auto d = source(768, 256);
        for (auto& p : d.layers[0].planes)
            surface(p, 768, 256, depth, 144);
        put(d.layers[0].planes[0], 1, 1, depth == 24 ? 0 : depth == 1 ? 1 : depth == 2 ? 3 : 255);
        put(d.layers[0].planes[0], 513, 1, depth == 24 ? 0 : depth == 1 ? 1 : depth == 2 ? 3 : 255);
        Document doc(d);
        doc.set_region_selection(full_selection(768, 256));
        doc.move_plane();
        const auto& r = *doc.data.layers[0].planes[1].raster;
        check(r.tiles.size() == 2 && r.tiles.contains({0, 0}) && r.tiles.contains({2, 0}) && !r.tiles.contains({1, 0}),
              "low-depth three-stage full CopyAll preserves absent middle blocks");
        d = source(127, 300);
        for (auto& p : d.layers[0].planes)
            surface(p, 127, 300, depth, 144);
        put(d.layers[0].planes[0], 1, 1, depth == 24 ? 0 : depth == 1 ? 1 : depth == 2 ? 3 : 255);
        Document tail(d);
        tail.set_region_selection(full_selection(127, 300));
        tail.move_plane();
        const auto& out = *tail.data.layers[0].planes[1].raster;
        check(out.tiles.contains({0, 0}) && out.tiles.contains({0, 1}) == (depth <= 2),
              "low Copy1/2 partial-width terminalNextY allocates row-tail block, other low depths do not");
    }
    {
        auto d = source(768, 1);
        for (auto& p : d.layers[0].planes)
            surface(p, 768, 1, 2, 66);
        put(d.layers[0].planes[0], 256, 0, 1);
        Document doc(d);
        doc.set_region_selection(full_selection(768, 1));
        doc.move_plane();
        check(get(doc.data.layers[0].planes[1], 255, 0) == 0, "unaligned native Copy2 normalizes undefined code1");
    }
    {
        auto d = source();
        for (auto& p : d.layers[0].planes)
            surface(p, 4, 3, 2, 144);
        put(d.layers[0].planes[0], 1, 1, 3);
        put(d.layers[0].planes[1], 1, 1, 1);
        Document doc(d);
        doc.set_region_selection(full_selection(4, 3));
        doc.move_plane();
        check(get(doc.data.layers[0].planes[1], 1, 1) == 3,
              "old destination code1 is transparent to second-stage Get2BitColor");
    }
    {
        auto d = source();
        surface(d.layers[0].planes[1], 4, 3, 24, 144);
        put(d.layers[0].planes[0], 1, 1, 0x123456);
        Document doc(d);
        doc.set_region_selection(rectangle_selection({1, 1, 1, 1}, {}, {4, 3}));
        doc.move_plane();
        check(get(doc.data.layers[0].planes[1], 1, 1) == 0x123456,
              "cross-depth Copy to RGB24 retains source hidden RGB with alpha0");
    }
    for (int depth : {8, 16, 32}) {
        auto d = source(768, 1);
        for (auto& p : d.layers[0].planes)
            surface(p, 768, 1, depth, 66);
        put(d.layers[0].planes[0], 256, 0, depth == 8 ? 255 : depth == 16 ? 0xff : 0xff123456);
        if (depth < 32)
            put(d.layers[0].planes[1], 511, 0, depth == 8 ? 128 : 0xc880);
        Document doc(d);
        doc.set_region_selection(full_selection(768, 1));
        doc.move_plane();
        const auto& p = doc.data.layers[0].planes[1];
        check(get(p, 255, 0) == (depth == 8    ? 255u
                                 : depth == 16 ? 0xffu
                                               : 0xff123456u),
              "stored owner/child DPI roundtrip shifts the source block one pixel left");
        if (depth < 32)
            check(get(p, 511, 0) == (depth == 8 ? 129u : 0x80u),
                  "rounded request includes extra missing source sample with native low-depth temporary default");
    }
    for (int state : {3, 4}) {
        auto d = source(8, 4);
        for (auto& p : d.layers[0].planes)
            surface(p, 8, 4, 32, 288);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 8; ++x)
                put(d.layers[0].planes[0], x, y, 0xff123456);
        auto s = rectangle_selection({1, 0, 2, 2}, {}, {8, 4});
        auto mask = std::make_shared<BinaryMask>(8, 4);
        mask->set(1, 0);
        s.mask = mask;
        s.state = SelectionLayerState(state);
        s.carrier_dpi = 144;
        Document doc(d);
        doc.set_region_selection(s);
        doc.move_plane();
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 8; ++x) {
                const bool hit = (x == 2 || x == 3) && y < 2;
                check(get(doc.data.layers[0].planes[0], x, y) == (hit ? 0xffffffu : 0xff123456u),
                      "integer-upscaled actual carrier clears selected source cell");
                check(get(doc.data.layers[0].planes[1], x, y) == (hit ? 0xff123456u : 0xffffffu),
                      "integer-upscaled carrier trims the companion payload");
            }
    }
    auto d = source();
    surface(d.layers[0].planes[1], 4, 3, 32, 72);
    for (int x = 0; x < 4; ++x)
        put(d.layers[0].planes[0], x, 1, 0xff123456);
    auto s = rectangle_selection({1, 1, 2, 1}, {}, {4, 3});
    auto mask = std::make_shared<BinaryMask>(4, 3);
    mask->set(1, 1);
    s.mask = mask;
    s.state = SelectionLayerState::Mask;
    s.carrier_dpi = 144;
    Document low(d);
    low.set_region_selection(s);
    low.move_plane();
    check(get(low.data.layers[0].planes[1], 2, 1) == 0xff123456 &&
              get(low.data.layers[0].planes[0], 2, 1) == 0xff123456,
          "lower-DPI companion mask is native no-op while current mask still selects one sample");
    d = source(258, 6);
    for (auto& p : d.layers[0].planes)
        surface(p, 258, 6, 32, 432);
    put(d.layers[0].planes[0], 256, 0, 0xff123456);
    s = rectangle_selection({0, 0, 86, 2}, {}, {86, 2});
    mask = std::make_shared<BinaryMask>(86, 2);
    mask->set(85, 0);
    s.mask = mask;
    s.state = SelectionLayerState::Mask;
    s.carrier_dpi = 144;
    Document unsafe(d);
    unsafe.set_region_selection(s);
    const auto before = encode_cel(unsafe.data);
    reject([&] { unsafe.move_plane(); });
    check(encode_cel(unsafe.data) == before && !unsafe.can_undo(),
          "native scaled cursor outside locked backing rejects the entire command");
}
void floating() {
    auto d = source(8, 4);
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    Document doc(d);
    doc.set_region_selection(rectangle_selection({1, 1, 1, 1}, {}, {8, 4}));
    check(doc.begin_floating_selection_move("capture"), "floating precondition");
    doc.move_floating_selection(2, 0);
    const auto s = doc.region_selection;
    const auto out = doc.move_plane();
    check(out.performed && out.floating_settled && !doc.has_floating_selection() && doc.region_selection == s,
          "MovePlane settles floating before selecting/capturing and keeps resulting selection");
    check(get(doc.data.layers[0].planes[1], 3, 1) == 0xff123456, "MovePlane consumes settled floating pixels");
    doc.undo();
    check(get(doc.data.layers[0].planes[0], 3, 1) == 0xff123456, "first undo replays MovePlane raster item");
}
void cli(const std::string& exe) {
    test_cli::TemporaryDirectory temp;
    const std::filesystem::path dir = temp.path(), input = dir / "in.cel", output = dir / "out.dga";
    auto d = source();
    put(d.layers[0].planes[0], 1, 1, 0xff123456);
    write_file_atomic(input, encode_cel(d));
    const auto original = read_file(input);
    for (const std::string op : {std::string("move-plane"), std::string("EDIT_MOVEPLANE")}) {
        const auto p =
            test_cli::invoke(exe, {std::string(input.string()), std::string(output.string()), op, "--selection-all"});
        check(p.code == 0, "actual native/friendly CLI completes");
        const auto result = nlohmann::json::parse(p.out);
        check(result["performed"].get<bool>() && result["raster_items"].get<int>() == 2 &&
                  result["history_recorded"].get<bool>(),
              "CLI reports raster transaction");
        const auto loaded = decode_cel(read_file(output));
        check(loaded.dga && get(loaded.layers[0].planes[1], 1, 1) == 0xff123456 &&
                  loaded.layers[0].planes[0].raster->tiles.empty() && read_file(input) == original,
              "CLI saves DGA pixels and preserves source");
    }
}
}  // namespace
int main(int argc, char** argv) {
    try {
        query_and_scan();
        selections();
        modes_and_depths();
        geometry_and_failure();
        cross_depth();
        dpi_roundtrip_and_masks();
        floating();
        if (argc > 1)
            cli(test_cli::executable(argv[1]));
        std::cout << checks << " MovePlane checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "MovePlane check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
