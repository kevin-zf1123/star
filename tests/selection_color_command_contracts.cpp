#include "retas/selection_color.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
namespace {
int checks{};
long fail_after = -1;
std::size_t hook_size{};
int skip{};
Document* changed{};
int change_kind{};
std::stop_source* cancelled{};
bool fired{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool bad{};
    try {
        f();
    } catch (const std::exception&) {
        bad = true;
    }
    check(bad, why);
}
DocumentData primitive_source() {
    auto data = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001));
    auto a = decode_vector_line_archive(data.layers[0]);
    a.models[0].value.flags = 0x20;
    a.models[0].value.subcurves.clear();
    a.subcurves[0].value.model = -1;
    auto second = a.models[0];
    second.index = 1;
    second.value.flags = 0x400;
    a.models.push_back(second);
    a.high_water[3] = 1;
    a.lines[0].value.members = {{0, 0}, {1, 7}};
    a.lines[0].value.color = 0xffff;
    a.lines[0].value.half_width_bits = 0x7fc12345;
    a.lines[0].value.archived_bounds = {5000, 7000, -1, -2};
    data.layers[0].specific = encode_vector_line_archive(a);
    return data;
}
Document primitive() {
    Document d(primitive_source());
    d.application_vector_selection_flags = 0x320;
    return d;
}
std::array<unsigned, 2> flags(const Document& d) {
    const auto a = decode_vector_line_archive(d.data.layers[0]);
    return {a.models[0].value.flags, a.models[1].value.flags};
}
DocumentData bitmap_source() {
    auto data = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001));
    auto a = decode_vector_line_archive(data.layers[0]);
    a.lines[0].value.color = 0xffff000000000000ull;
    a.lines[0].value.half_width_bits = 0;
    data.layers[0].specific = encode_vector_line_archive(a);
    return data;
}
void primitive_publication() {
    auto d = primitive();
    d.data.layers[0].common.flags[0] = 1;
    d.data.layers[0].common.runtime_operable = false;
    d.data.layers[0].planes[0].common.flags[0] = 1;
    const auto original = encode_cel(d.data);
    check(d.can_select_color(SelectionColorCommand::Color) &&
              d.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, "Color"),
          "native query and primitive publication admit alpha0 LC with unusable geometry");
    check(flags(d) == std::array<unsigned, 2>{0x10020, 0x10400} && d.vector_indication_active &&
              d.data.layers[0].common.flags[3] == 1 && d.data.layers[0].planes[0].common.flags[3] == 1 &&
              !d.region_selection.active(),
          "all MC members and coupled summaries/global publish without a geometry refresh");
    check(!d.modified() && d.can_undo(), "primitive indications are selection-only history rather than content dirty");
    d.undo();
    check(!d.vector_indication_active && flags(d) == std::array<unsigned, 2>{0x20, 0x400} &&
              !d.region_selection.active() && encode_cel(d.data) == original && !d.can_undo(),
          "Undo restores clear selection and clears direct marks through normal unpaired replay");
    d.redo();
    check(!d.vector_indication_active && flags(d) == std::array<unsigned, 2>{0x20, 0x400} &&
              !d.region_selection.active(),
          "Redo recomputes from clear selection and does not rerun color predicate or restore exact marks");
    d = primitive();
    auto a = decode_vector_line_archive(d.data.layers[0]);
    a.models[0].value.flags = 0x10020;
    d.data.layers[0].specific = encode_vector_line_archive(a);
    d.data.layers[0].common.flags[3] = d.data.layers[0].planes[0].common.flags[3] = 1;
    d.vector_indication_active = true;
    d.set_region_selection(rectangle_selection({1, 2, 3, 4}, {-5, 6}, {32, 24}));
    const auto previous = d.region_selection;
    check(d.select_color(SelectionColorCommand::ColorAdd, {0, 65535, 0, 65535}, "Add miss") &&
              d.region_selection == previous && flags(d)[0] == 0x10020 && d.vector_indication_active &&
              !d.data.layers[0].common.flags[3] && !d.data.layers[0].planes[0].common.flags[3],
          "primitive Add miss keeps selection/old marks but overwrites summaries and retains independent global latch");
    for (auto command : {SelectionColorCommand::Color, SelectionColorCommand::NotColor, SelectionColorCommand::ColorAdd,
                         SelectionColorCommand::ColorSpace}) {
        auto q = primitive();
        auto b = decode_vector_line_archive(q.data.layers[0]);
        b.lines[0].value.color = 0xffff0000ffff0000ull;
        q.data.layers[0].specific = encode_vector_line_archive(b);
        const auto reference =
            command == SelectionColorCommand::NotColor ? Pixel::rgba8(255, 0, 0) : Pixel{0, 65535, 0, 65535};
        check(q.select_color(command, reference, "four primitive commands") &&
                  flags(q) == std::array<unsigned, 2>{0x10020, 0x10400} && q.vector_indication_active,
              "all four public commands reach direct primitive producer");
    }
    for (bool add : {false, true}) {
        auto q = primitive();
        auto b = decode_vector_line_archive(q.data.layers[0]);
        b.lines[0].value.color = 0xffff0000ffff0000ull;
        q.data.layers[0].specific = encode_vector_line_archive(b);
        q.set_region_selection(rectangle_selection({2, 3, 1, 1}));
        const auto previous = q.region_selection;
        q.select_color(SelectionColorCommand::ColorSpace, {}, "Space modifier", add);
        check((q.region_selection.active() == add) && (!add || q.region_selection == previous),
              "explicit Shift modifier controls primitive ColorSpace Add versus Replace");
    }
    auto bit = primitive();
    bit.application_vector_selection_flags = 0x321;
    const auto before = encode_cel(bit.data);
    check(bit.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, "bitmap empty geometry") &&
              !bit.region_selection.active() && !bit.vector_indication_active &&
              flags(bit) == std::array<unsigned, 2>{0x20, 0x400},
          "VecselectType bit0 selects clipped-away bitmap output rather than direct primitive marks");
    check(bit.can_undo() && encode_cel(bit.data) == before,
          "empty bitmap command keeps history without publishing primitive marks");
}
void face_publication() {
    auto data = decode_cel(retas_test::vector_paint_fixture());
    auto a = decode_vector_paint_archive(data.layers[0]);
    a.faces[0].value.flags = 1;
    a.faces[0].value.color = 0xffff;
    a.faces[0].value.region = -1;
    a.regions[0].value.faces.clear();
    data.layers[0].specific = encode_vector_paint_archive(a);
    Document d(data);
    d.application_vector_selection_flags = 0x320;
    check(d.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, "Face no Region") &&
              decode_vector_paint_archive(d.data.layers[0]).faces[0].value.flags == 0x10001 &&
              d.vector_indication_active,
          "primitive Face publishes directly without requiring Region geometry or changing boundary MCs");
    d.undo();
    d.redo();
    check(decode_vector_paint_archive(d.data.layers[0]).faces[0].value.flags == 1 && !d.vector_indication_active,
          "Face Redo follows unpaired selection refresh rather than color snapshot");
}
void bitmap_and_query() {
    for (bool minimum : {false, true}) {
        Document d(bitmap_source());
        d.application_vector_selection_flags = 0x321;
        check(d.select_color(SelectionColorCommand::Color, {0, 0, 0, 65535}, "minimum bitmap", false, minimum),
              "bitmap route executes independently of primitive publication");
        check(d.region_selection.active() == minimum &&
                  (!minimum || (d.region_selection.mask && d.region_selection.mask->test(16, 8))),
              "minimum-width flag reaches actual zero-width vector bitmap renderer");
    }
    for (auto command : {SelectionColorCommand::Color, SelectionColorCommand::NotColor, SelectionColorCommand::ColorAdd,
                         SelectionColorCommand::ColorSpace}) {
        auto data = make_document(8, 4);
        data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
        data.active_plane()->raster->set_pixel(2, 1, Pixel::rgba8(0, 0, 0));
        Document d(data);
        d.set_region_selection(rectangle_selection({6, 1, 1, 1}));
        const auto expected = select_raster_color(data, d.region_selection, command, Pixel::rgba8(0, 255, 0));
        check(d.select_color(command, Pixel::rgba8(0, 255, 0), "raster dispatch") &&
                  modal_detail::selection_same(d.region_selection, expected) && !d.modified(),
              "all raster commands use their existing literal-tested bitmap worker and selection-only history");
    }
    for (int gate : {0, 1, 2, 3, 4}) {
        auto data = make_document(8, 4);
        if (gate == 0)
            data.current_layer = -1;
        if (gate == 1)
            data.layers[0].common.flags[1] = 0;
        if (gate == 2)
            data.layers[0].planes[0].common.flags[1] = 0;
        if (gate == 3)
            data.layers[0].family |= 0x40000000;
        if (gate == 4)
            data.layers[0].planes[0].common.opacity_mode = 4;
        Document d(data);
        const auto command = gate == 4 ? SelectionColorCommand::ColorSpace : SelectionColorCommand::Color;
        check(!d.can_select_color(command) && !d.select_color(command, {}, "rejected query") && !d.can_undo(),
              "only native visibility auxiliary and Space mode4 query gates reject");
    }
    auto data = make_document(8, 4);
    data.layers[0].planes[0].family = 0x31000001;
    Document unknown(data);
    unknown.set_region_selection(rectangle_selection({2, 1, 1, 1}));
    const auto before = unknown.region_selection;
    check(unknown.can_select_color(SelectionColorCommand::Color) &&
              unknown.select_color(SelectionColorCommand::Color, {}, "unsupported family") &&
              unknown.region_selection == before && unknown.can_undo(),
          "visible unknown nibble is query-admitted history-only, not an algorithm query rejection");
    Document low(make_document(8, 4, 8));
    low.set_region_selection(rectangle_selection({1, 1, 1, 1}));
    const auto selection = low.region_selection;
    check(low.can_select_color(SelectionColorCommand::ColorSpace) &&
              low.select_color(SelectionColorCommand::ColorSpace, {}, "below32 Space") &&
              low.region_selection == selection && low.can_undo(),
          "below32 raster Space records old selection history without producer/refresh");
}
void floating() {
    auto data = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001));
    Document d(data);
    d.application_vector_selection_flags = 0x320;
    auto source = make_document(8, 8);
    source.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
    FloatingSelection incoming;
    incoming.kind = FloatingKind::General;
    incoming.layers = std::make_shared<const std::vector<Layer>>(source.layers);
    incoming.capture_frame = incoming.tight_bounds = {0, 0, 8, 8};
    d.paste_foreign_floating(incoming, "pending foreign");
    check(d.has_floating_selection() && d.data.layers.size() == 1,
          "foreign payload remains pending before color command");
    check(d.select_color(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "settle then resolve") &&
              !d.has_floating_selection() && d.data.layers.size() == 2 && d.data.current_layer == 1 &&
              d.region_selection.mask && d.region_selection.mask->test(1, 1),
          "command re-resolves current raster after foreign settlement rather than using initial vector branch");
    d.undo();
    check(d.has_floating_selection() && d.data.layers.size() == 1,
          "one Undo restores floating and removes settlement topology");
    d.redo();
    check(!d.has_floating_selection() && d.data.layers.size() == 2 && d.region_selection.mask &&
              d.region_selection.mask->test(1, 1),
          "one Redo restores command group in Select then Floating order");
}
void settlement_mode_gate() {
    auto data = make_document(8, 8);
    Document d(data);
    auto source = make_document(8, 8);
    source.active_plane()->common.opacity_mode = 4;
    source.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
    FloatingSelection incoming;
    incoming.kind = FloatingKind::General;
    incoming.layers = std::make_shared<const std::vector<Layer>>(source.layers);
    incoming.capture_frame = incoming.tight_bounds = {0, 0, 8, 8};
    d.paste_foreign_floating(incoming, "pending mode4");
    check(d.can_select_color(SelectionColorCommand::ColorSpace),
          "entry target admits Space before pending target materializes");
    check(d.select_color(SelectionColorCommand::ColorSpace, {}, "Space after mode4") &&
              d.data.active_plane()->common.opacity_mode == 4 && d.region_selection.mask &&
              d.region_selection.mask->test(1, 1) && !d.can_select_color(SelectionColorCommand::ColorSpace),
          "post-settlement execute bypasses repeated mode4 query while future queries reject the new target");
}
void local_primitive_replay() {
    auto data = make_document(32, 24);
    data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
    data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
    auto vector = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001)).layers[0];
    auto a = decode_vector_line_archive(vector);
    a.lines[0].value.color = 0xffff000000000000ull;
    vector.specific = encode_vector_line_archive(a);
    vector.common.flags[2] = vector.planes[0].common.flags[2] = 0;
    data.layers.push_back(vector);
    Document d(data);
    d.set_region_selection(full_selection(32, 24));
    d.begin_floating_selection_move("local raster capture");
    d.move_floating_selection(2, 1);
    d.data.current_layer = 1;
    d.application_vector_selection_flags = 0x320;
    check(d.select_color(SelectionColorCommand::Color, {0, 0, 0, 65535}, "local then primitive") &&
              !d.has_floating_selection() &&
              (decode_vector_line_archive(d.data.layers[1]).models[0].value.flags & 0x10000),
          "local raster floating settles before direct primitive marking");
    d.undo();
    d.application_vector_selection_flags = 0x321;
    d.redo();
    check(!d.vector_indication_active &&
              !(decode_vector_line_archive(d.data.layers[1]).models[0].value.flags & 0x10000),
          "local floating Redo does not reintroduce first direct-color marks after current-preference Select refresh");
}
void preserve_tails() {
    for (int mode : {0, 1, 2}) {
        auto data = make_document(8, 4);
        data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(0, 255, 0));
        auto vector = primitive_source().layers[0];
        auto a = decode_vector_line_archive(vector);
        a.models[0].value.flags = 0x10020;
        vector.specific = encode_vector_line_archive(a);
        vector.common.flags[3] = vector.planes[0].common.flags[3] = 1;
        data.layers.push_back(vector);
        Document d(data);
        d.application_vector_selection_flags = 0x320;
        d.vector_indication_active = mode != 2;
        d.set_region_selection(mode == 0 ? full_selection(8, 4) : rectangle_selection({0, 0, 1, 1}));
        const auto before = d.region_selection;
        const auto reference = mode == 0 ? Pixel::rgba8(0, 255, 0) : Pixel::rgba8(255, 0, 0);
        d.select_color(mode == 2 ? SelectionColorCommand::Color : SelectionColorCommand::ColorAdd, reference,
                       "native bitmap tail");
        const auto flags = decode_vector_line_archive(d.data.layers[1]).models;
        check(flags[0].value.flags == 0x10020 && flags[1].value.flags == 0x400 &&
                  d.vector_indication_active == (mode != 2) &&
                  (mode == 2 ? !d.region_selection.active() : d.region_selection == before),
              "Add FullPlane/no-hit Preserve and inactive-gate ClearOnly do not synthesize a geometry refresh");
    }
}
void scoped_raster_history() {
    auto data = make_document(8, 8);
    auto owner = make_document(8, 8).layers[0];
    auto peer = owner.planes[0];
    peer.common.runtime_identity = next_element_identity();
    owner.planes.push_back(peer);
    data.layers.push_back(owner);
    Document d(data);
    auto source = make_document(8, 8);
    source.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
    FloatingSelection incoming;
    incoming.kind = FloatingKind::General;
    incoming.layers = std::make_shared<const std::vector<Layer>>(source.layers);
    incoming.capture_frame = incoming.tight_bounds = {0, 0, 8, 8};
    d.paste_targeted_floating(incoming, {1, 1}, "target peer");
    d.select_color(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "targeted raster color");
    check(d.data.layers[1].planes[1].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0),
          "targeted raster settlement reaches bound peer plane");
    d.data.layers[1].planes[0].raster->set_pixel(7, 7, Pixel::rgba8(100, 20, 180));
    d.undo();
    check(d.has_floating_selection() && d.data.layers[1].planes[1].raster->pixel(1, 1).a == 0 &&
              d.data.layers[1].planes[0].raster->pixel(7, 7) == Pixel::rgba8(100, 20, 180),
          "Undo restores only typed target plane while preserving unrelated sibling artwork");
    d.redo();
    check(!d.has_floating_selection() && d.data.layers[1].planes[1].raster->pixel(1, 1) == Pixel::rgba8(255, 0, 0) &&
              d.data.layers[1].planes[0].raster->pixel(7, 7) == Pixel::rgba8(100, 20, 180),
          "Redo retains target ownership and newer sibling pixels");
    const auto scoped_before = encode_cel(d.data);
    d.data.layers[1].planes[0].common.runtime_identity = d.data.layers[1].planes[1].common.runtime_identity;
    rejects([&] { d.undo(); }, "ambiguous scope identity introduced after commit rejects replay");
    check(!d.has_floating_selection() && d.can_undo() && encode_cel(d.data) == scoped_before,
          "ambiguous replay preserves live pixels and both history branches");
    auto mixed = make_document(8, 8);
    mixed.layers[0].common.flags[2] = mixed.layers[0].planes[0].common.flags[2] = 1;
    mixed.active_plane()->common.width = mixed.active_plane()->common.height = 16;
    mixed.active_plane()->common.resolution = 288;
    mixed.active_plane()->raster = Raster(16, 16, 32, 288);
    mixed.active_plane()->raster->set_pixel(4, 4, Pixel::rgba8(0, 255, 0));
    Document move(mixed);
    auto selection = full_selection(8, 8);
    selection.carrier_dpi = 144;
    move.set_region_selection(selection);
    move.begin_floating_selection_move("mixed capture");
    move.move_floating_selection(2, 1);
    const auto before = modal_detail::frozen(move.data, {});
    move.select_color(SelectionColorCommand::Color, Pixel::rgba8(0, 255, 0), "mixed Size scope");
    const auto after = modal_detail::frozen(move.data, {});
    check(after.layers[0].common.width != before.layers[0].common.width ||
              after.layers[0].common.height != before.layers[0].common.height,
          "mixed-DPI floating creates actual native owner Size scope");
    move.undo();
    check(modal_detail::data_same(move.data, before) && move.has_floating_selection(),
          "scoped Size Undo restores actual owner/child dimensions and offscreen DPI");
    move.redo();
    check(modal_detail::data_same(move.data, after) && !move.has_floating_selection(),
          "scoped Size Redo preserves mixed-DPI materialization exactly");
    for (int duplicate_kind : {0, 1, 2}) {
        auto copied = make_document(8, 8);
        copied.layers[0].common.flags[2] = copied.layers[0].planes[0].common.flags[2] = 1;
        copied.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 0, 0));
        if (duplicate_kind == 1)
            copied.layers.push_back(copied.layers[0]);
        else if (duplicate_kind == 0)
            copied.layers[0].planes.push_back(copied.layers[0].planes[0]);
        else {
            auto sibling = copied.layers[0].planes[0];
            sibling.common.runtime_identity = next_element_identity();
            sibling.common.flags[2] = 0;
            copied.layers[0].planes.push_back(sibling);
            copied.layers[0].planes.push_back(sibling);
        }
        Document bad(copied);
        bad.set_region_selection(full_selection(8, 8));
        bad.begin_floating_selection_move("duplicate capture");
        bad.move_floating_selection(1, 1);
        const auto old = encode_cel(bad.data);
        const auto generation = bad.state_generation();
        rejects([&] { bad.select_color(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "ambiguous binding"); },
                "duplicate materialization owner/plane identity rejects before publication");
        check(bad.has_floating_selection() && bad.state_generation() == generation && encode_cel(bad.data) == old,
              "ambiguous scope preserves captured pixels/runtime/history");
    }
    auto vector_data = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21210001));
    vector_data.layers[0].common.runtime_operable = true;
    vector_data.layers[0].common.flags[2] = vector_data.layers[0].planes[0].common.flags[2] = 1;
    Document vector_move(vector_data);
    vector_move.set_region_selection(full_selection(32, 24));
    vector_move.begin_floating_selection_move("vector capture");
    check(vector_move.has_floating_selection(),
          "unsupported vector settlement fixture owns a real Vert floating payload");
    const auto vector_before = encode_cel(vector_move.data);
    check(vector_move.select_color(SelectionColorCommand::Color, {}, "vector settlement") &&
              !vector_move.has_floating_selection(),
          "local vector-owned materialization enters unified selection command");
    vector_move.undo();
    check(vector_move.has_floating_selection(),
          "vector selection Undo restores live payload after typed source replay");
    vector_move.redo();
    check(!vector_move.has_floating_selection(), "vector selection Redo materializes typed content");
}

void many_plane_cancel() {
    auto data = make_document(1, 1);
    auto seed = data.layers[0].planes[0];
    seed.raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    data.layers[0].planes.clear();
    for (int i = 0; i < 128; ++i) {
        auto plane = seed;
        plane.common.runtime_identity = next_element_identity();
        plane.common.flags[2] = 1;
        data.layers[0].planes.push_back(std::move(plane));
    }
    data.layers[0].common.flags[2] = 1;
    Document d(data);
    d.set_region_selection(full_selection(1, 1));
    check(d.begin_floating_selection_move("many-plane capture") && d.has_floating_selection(),
          "many-plane cancellation fixture has actual mapped floating targets");
    const auto generation = d.state_generation();
    const auto before = encode_cel(d.data);
    std::stop_source stop;
    hook_size = 1024;
    skip = 0;
    cancelled = &stop;
    fired = false;
    rejects(
        [&] {
            d.select_color(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), std::string(1023, 'x'), false, false,
                           stop.get_token());
        },
        "stop during many-plane owning preparation rejects scope publication");
    hook_size = 0;
    cancelled = nullptr;
    check(fired && stop.stop_requested() && d.state_generation() == generation && d.has_floating_selection() &&
              encode_cel(d.data) == before,
          "many-target preparation polls stop and preserves pixels/runtime/history");
}
void foreign_vector_identity() {
    Document d(make_document(32, 24));
    d.application_vector_selection_flags = 0x320;
    auto vector = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001));
    auto a = decode_vector_line_archive(vector.layers[0]);
    a.lines[0].value.color = 0xffff000000000000ull;
    vector.layers[0].specific = encode_vector_line_archive(a);
    FloatingSelection incoming;
    incoming.kind = FloatingKind::General;
    incoming.layers = std::make_shared<const std::vector<Layer>>(vector.layers);
    incoming.capture_frame = incoming.tight_bounds = {0, 0, 32, 24};
    d.paste_foreign_floating(incoming, "foreign vector");
    check(d.select_color(SelectionColorCommand::Color, {0, 0, 0, 65535}, "new vector marks") &&
              d.data.layers.size() == 2 && d.vector_indication_active &&
              (decode_vector_line_archive(d.data.layers[1]).models[0].value.flags & 0x10000),
          "foreign vector topology becomes current and publishes primitive marks");
    const auto identity = d.data.layers[1].common.runtime_identity;
    d.undo();
    d.redo();
    check(d.data.layers.size() == 2 && d.data.layers[1].common.runtime_identity == identity &&
              !d.vector_indication_active &&
              (decode_vector_line_archive(d.data.layers[1]).models[0].value.flags & 0x10000),
          "AddLayer retains detached object fields independently of Select indication replay");
}
void failures() {
    auto d = primitive();
    const auto wire = encode_cel(d.data);
    std::stop_source early;
    early.request_stop();
    rejects([&] { d.select_color(SelectionColorCommand::Color, {}, "cancel", false, false, early.get_token()); },
            "pre-cancelled command is atomic");
    for (long n : {0, 1, 4, 8, 16}) {
        fail_after = n;
        bool bad{};
        try {
            d.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, "alloc");
        } catch (const std::bad_alloc&) {
            bad = true;
        }
        fail_after = -1;
        check(bad && !d.can_undo() && encode_cel(d.data) == wire && !d.vector_indication_active,
              "allocation failure preserves command source and both publication states");
    }
    const std::string label(1023, 'x');
    for (int kind : {0, 1, 2}) {
        d = primitive();
        std::stop_source late;
        hook_size = 1024;
        skip = 1;
        fired = false;
        change_kind = kind;
        changed = kind ? &d : nullptr;
        cancelled = kind ? nullptr : &late;
        rejects(
            [&] {
                d.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, label, false, false, late.get_token());
            },
            "late final history allocation cannot overwrite stop/selection/preference changes");
        hook_size = 0;
        changed = nullptr;
        cancelled = nullptr;
        check(fired && !d.can_undo() && encode_cel(d.data) == wire &&
                  (kind == 0   ? late.stop_requested()
                   : kind == 1 ? d.region_selection.bounds == Rect{4, 5, 1, 1}
                               : d.application_vector_selection_flags == 0x321),
              "actual final publication hook preserves newer selection/application preference and source");
    }
    d = primitive();
    d.select_color(SelectionColorCommand::Color, {65535, 0, 0, 0}, "redo");
    d.undo();
    check(d.can_redo(), "command creates redo");
    rejects([&] { d.select_color(SelectionColorCommand::Color, {}, "cancel", false, false, early.get_token()); },
            "cancel retains existing redo");
    check(d.can_redo() && !d.can_undo(), "rejected candidate never truncates redo");
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (hook_size && n == hook_size) {
        if (skip > 0)
            --skip;
        else {
            hook_size = 0;
            fired = true;
            if (cancelled)
                cancelled->request_stop();
            if (changed) {
                if (change_kind == 1)
                    changed->set_region_selection(rectangle_selection({4, 5, 1, 1}));
                else
                    changed->application_vector_selection_flags = 0x321;
            }
        }
    }
    if (auto* p = std::malloc(n ? n : 1))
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
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        primitive_publication();
        face_publication();
        bitmap_and_query();
        floating();
        settlement_mode_gate();
        local_primitive_replay();
        preserve_tails();
        scoped_raster_history();
        many_plane_cancel();
        foreign_vector_identity();
        failures();
        std::cout << checks << " color command checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        hook_size = 0;
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
