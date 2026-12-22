#include "retas/capacity.hpp"
#include "retas/clipboard.hpp"
#include "retas/layer_plane.hpp"
#include "retas/text_tool.hpp"
#include "retas/text_font_backend.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/document/selection/selection_layer_bridge.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_combined_clear_marked_fixture.hpp"
#include <iostream>
using namespace retas;
namespace {
bool same_pixels(const Raster& a, const Raster& b) {
    if (a.width != b.width || a.height != b.height)
        return false;
    for (int y = 0; y < a.height; ++y)
        for (int x = 0; x < a.width; ++x)
            if (a.pixel(x, y) != b.pixel(x, y))
                return false;
    return true;
}
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
const auto red = Pixel::rgba8(200, 20, 30), blue = Pixel::rgba8(20, 30, 200);
Document fixture() {
    auto data = make_document(32, 24);
    data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
    data.active_plane()->raster->set_pixel(2, 2, red);
    Document d(data);
    d.set_region_selection(rectangle_selection({1, 1, 4, 4}));
    return d;
}
void local() {
    auto d = fixture();
    auto packet = d.copy_selection();
    const auto id = d.data.layers[0].common.runtime_identity;
    check(packet->sources && packet->sources->at(0).owner == id,
          "COPY carries original source identity independently of clone identity");
    check(packet->layers->front().common.runtime_identity != id, "payload clone has its own identity");
    check(d.paste_clipboard(*packet, true, "local"), "same-document clipboard imports");
    check(d.floating_selection()->layers->front().planes[0].raster->tiles.begin()->second !=
              packet->layers->front().planes[0].raster->tiles.begin()->second,
          "native import owns physical backing independently of holder");
    d.move_floating_selection(3, 0);
    d.finalize_floating_selection();
    check(d.data.layers.size() == 1 && d.data.active_plane()->raster->pixel(2, 2) == red &&
              d.data.active_plane()->raster->pixel(5, 2) == red,
          "same-document normal paste writes to original source without cutting original pixels");
    d.undo();
    check(d.has_floating_selection() && d.data.active_plane()->raster->pixel(5, 2) == Pixel{},
          "materialization Undo restores live import and only its target pixels");
    d.redo();
    check(!d.has_floating_selection() && d.data.active_plane()->raster->pixel(5, 2) == red,
          "materialization Redo reapplies actual payload");
    auto other = make_document(32, 24).layers[0];
    d.insert_layer(0, other, "insert");
    d.paste_clipboard(*packet, true, "remapped");
    d.move_floating_selection(6, 0);
    d.finalize_floating_selection();
    check(d.data.layers.size() == 2 && d.data.layers[1].planes[0].raster->pixel(8, 2) == red,
          "clipboard source identity survives layer insertion");
    d.delete_layers({1}, "remove source");
    d.paste_clipboard(*packet, true, "fallback");
    d.finalize_floating_selection();
    check(d.data.layers.size() == 2 && d.data.layers.back().planes[0].raster->pixel(2, 2) == red,
          "lost General source creates new topology instead of using a stale index");
}
void foreign_and_cut() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto source = make_document(8, 8, depth);
        if (depth == 1)
            source.layers[0].family = 0x10008000;
        SelectionCopyPacket holder;
        holder.layers = std::make_shared<const std::vector<Layer>>(source.layers);
        holder.capture_frame = holder.tight_bounds = {0, 0, 8, 8};
        Document target(make_document(8, 8));
        target.paste_clipboard(holder, false, "native depth");
        target.finalize_floating_selection();
        check(target.data.layers.size() == 2 && target.data.layers[1].planes[0].raster->depth == depth,
              "native foreign raster factory retains all seven actual depths including selection layer");
        target.undo();
        check(target.data.layers.size() == 1 && target.has_floating_selection(),
              "foreign low-depth or selection topology undoes with imported holder");
    }
    auto d = fixture();
    auto packet = d.cut_clipboard({}, "cut");
    check(packet && packet->layers && !d.has_floating_selection() && !d.region_selection.active() &&
              d.data.active_plane()->raster->pixel(2, 2) == Pixel{},
          "CUT atomically exports and removes selected source, clears selection, publishes no intermediate floater");
    d.undo();
    check(d.data.active_plane()->raster->pixel(2, 2) == red && d.region_selection.active() &&
              !d.has_floating_selection(),
          "CUT Undo restores content and selection in one step");
    d.redo();
    check(d.data.active_plane()->raster->pixel(2, 2) == Pixel{} && !d.region_selection.active(),
          "CUT Redo removes content and selection together");
    auto target = fixture();
    target.paste_clipboard(*packet, false, "foreign");
    target.finalize_floating_selection();
    check(target.data.layers.size() == 2 && target.data.layers.back().planes.size() == 1 &&
              target.data.layers.back().planes[0].raster->pixel(2, 2) == red,
          "foreign General paste creates exactly the imported plane topology");
    target.undo();
    check(target.data.layers.size() == 1 && target.has_floating_selection(),
          "foreign materialization Undo removes new topology and restores import");
    target.redo();
    check(target.data.layers.size() == 2 && !target.has_floating_selection(),
          "foreign materialization Redo restores topology and pixels");
}
void convert() {
    auto source = fixture();
    const auto packet = source.copy_selection();
    auto d = fixture();
    auto candidates = convert_paste_candidates(d.data, *packet);
    check(candidates.layers == std::vector<std::uint32_t>{0x10000100, 0x18004000} && candidates.planes.empty(),
          "General current owner offers fixed layer candidates and no plane candidate");
    check(d.convert_paste(*packet, {}, "convert"), "ConvertPaste creates layer target and grouped import");
    check(d.data.layers.size() == 2 && d.has_floating_selection() &&
              d.floating_selection()->target == FloatingTarget{1, 0},
          "new-layer import binds its actual current child");
    d.undo();
    check(d.data.layers.size() == 1 && !d.has_floating_selection(), "ConvertPaste topology and import undo together");
    d.redo();
    check(d.data.layers.size() == 2 && d.has_floating_selection(), "ConvertPaste topology and import redo together");
    d.finalize_floating_selection();
    check(d.data.layers[1].planes[0].raster->pixel(2, 2) == red, "converted payload materializes into new layer");
    auto data = make_document(32, 24);
    data.layers[0].family = 0x11000800;
    Document paint(data);
    candidates = convert_paste_candidates(paint.data, *packet);
    check(candidates.planes == std::vector<std::uint32_t>{0x10000001},
          "PaintMono offers base plane conversion for holder-wide generic payload");
    ConvertPasteOptions options;
    options.new_layer = false;
    options.family = 0x10000001;
    check(paint.convert_paste(*packet, options, "new plane"), "ConvertPaste AddPlane route imports");
    check(paint.data.layers[0].planes.size() == 2 && paint.floating_selection()->target == FloatingTarget{0, 1},
          "new-plane import binds created child");
    paint.undo();
    check(paint.data.layers[0].planes.size() == 1 && !paint.has_floating_selection(),
          "new-plane import undoes atomically");
    auto before = d.data;
    std::stop_source stop;
    stop.request_stop();
    bool rejected{};
    try {
        d.convert_paste(*packet, {}, "cancel", PasteSelection::SourceFrame, {}, stop.get_token());
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected && modal_detail::data_same(before, d.data), "cancelled ConvertPaste publishes no partial topology");
}
void layer_combine() {
    auto d = fixture();
    d.selection_to_layer("mask layer");
    const auto source = d.data.layers.back();
    d.set_region_selection(rectangle_selection({10, 10, 2, 2}));
    check(d.combine_selection_layer(false, "add"), "SADL admits current selection layer");
    check(d.region_selection.state == SelectionLayerState::Mask && d.region_selection.mask->test(2, 2) &&
              d.region_selection.mask->test(10, 10),
          "SADL combines physical source bits with live rectangle");
    d.undo();
    check(d.region_selection.state == SelectionLayerState::Rectangle && d.region_selection.bounds == Rect{10, 10, 2, 2},
          "SADL Undo restores selection without touching source layer");
    d.redo();
    d.set_region_selection(rectangle_selection({1, 1, 4, 4}));
    check(d.combine_selection_layer(true, "subtract"), "SDEL admits source layer");
    check(d.region_selection.active() && d.region_selection.bounds == Rect{1, 1, 4, 4} &&
              !d.region_selection.mask->test(2, 2),
          "SDEL retains stale state/bounds when last selected bit is removed");
    check(modal_detail::raster_same(*d.data.layers.back().planes[0].raster, *source.planes[0].raster),
          "selection layer remains a read-only source");
}
void marked_copy() {
    auto data =
        decode_cel(combined_clear_marked_fixture::fixture({0, false, false, false, 32, 0x21110001}, false, true, true));
    auto& owner = data.layers[0];
    owner.common.flags[2] = owner.common.flags[3] = 1;
    for (auto& p : owner.planes)
        p.common.flags[2] = p.common.flags[3] = 1;
    auto paint = decode_vector_paint_archive(owner);
    paint.faces[0].value.flags |= 0x10000u;
    owner.specific = encode_vector_paint_archive(paint);
    Document d(data);
    d.application_vector_selection_flags = 0x320;
    d.vector_indication_active = true;
    const auto source = d.data;
    auto packet = d.copy_selection();
    check(packet && packet->layers && packet->capture_frame.width > 0 && packet->capture_frame.height > 0,
          "marked vector COPY derives nonempty frame without bitmap selection");
    check(!decode_vector_paint_archive(packet->layers->front()).faces.empty(),
          "copy-only Paint prefix transfers real marked topology");
    d.paste_clipboard(*packet, true, "marked paste");
    d.finalize_floating_selection();
    check(d.data.layers.size() == 1 && !decode_vector_paint_archive(d.data.layers[0]).faces.empty(),
          "marked COPY/PASTE reaches actual original owner writeback");
}
void text() {
    auto data = make_document(32, 24);
    auto layer = data.layers[0];
    layer.family = 0x40000800;
    layer.planes[0].family = 0x40000004;
    layer.planes[0].raster.reset();
    TextParameters parameters;
    parameters.text = ascii("native clipboard");
    layer.planes[0].specific = encode_text_parameters(parameters);
    layer.common.flags[2] = 1;
    data.layers = {layer};
    data.current_layer = 0;
    Document d(data);
    TextFontBackend fonts;
    SelectionCopyOptions options;
    options.text_fonts = &fonts;
    auto packet = d.copy_selection(options, {});
    check(packet && packet->layers && decode_text_parameters(packet->layers->front().planes[0].specific) == parameters,
          "Text COPY retains complete parameter payload without a bitmap selection");
    d.paste_clipboard(*packet, true, "text paste");
    d.finalize_floating_selection();
    check(d.data.layers.size() == 2 && decode_text_parameters(d.data.layers[1].planes[0].specific) == parameters,
          "same-document Text paste creates a fresh owner");
    d.undo();
    check(d.data.layers.size() == 1 && d.has_floating_selection(),
          "Text materialization undoes topology and restores floating payload");
    auto cut = d.cut_clipboard({}, "live cut");
    check(cut && !d.has_floating_selection(), "live CUT exports without re-cutting source");
    Document original(data);
    auto copied = original.cut_clipboard(options, "text cut");
    check(copied && original.data.layers.empty(), "no-live Text CUT removes whole source owner");
    original.undo();
    check(original.data.layers.size() == 1 &&
              decode_text_parameters(original.data.layers[0].planes[0].specific) == parameters,
          "Text CUT Undo restores full owner");
}
void scaled_layers() {
    for (bool subtract : {false, true}) {
        auto empty = make_document(8, 8, 1, 144);
        empty.layers[0].family = 0x10008000;
        Document d(empty);
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {}, {8, 8}));
        d.vector_indication_active = true;
        d.combine_selection_layer(subtract, "history only");
        check(d.vector_indication_active && d.can_undo() && d.region_selection.bounds == Rect{1, 1, 2, 2},
              "empty selection-layer add/subtract records history without indication tail");
    }
    auto data = make_document(8, 8, 1, 144);
    auto& l = data.layers[0];
    l.family = 0x10008000;
    retas_test::mask_sample(*l.planes[0].raster, 2, 2, 1);
    Document d(data);
    auto live = rectangle_selection({0, 0, 1, 1}, {}, {8, 8});
    live.carrier_dpi = 288;
    d.set_region_selection(live);
    d.combine_selection_layer(false, "scaled add");
    check(d.region_selection.mask->test(4, 4) && d.region_selection.mask->test(5, 5) &&
              !d.region_selection.mask->test(2, 2) && d.region_selection.bounds == Rect{0, 0, 3, 3},
          "SADL uses source-grid scale2 while retaining unscaled metadata union");
    auto mask = std::make_shared<BinaryMask>(8, 8);
    for (int y = 4; y < 6; ++y)
        for (int x = 4; x < 6; ++x)
            mask->set(x, y);
    live.state = SelectionLayerState::Mask;
    live.bounds = {2, 2, 1, 1};
    live.mask = mask;
    d.set_region_selection(live);
    d.combine_selection_layer(true, "scaled subtract");
    check(!d.region_selection.mask->test(4, 4) && !d.region_selection.mask->test(5, 5) &&
              d.region_selection.bounds == live.bounds,
          "SDEL source-grid request clears scaled bits outside old bounds and retains stale empty metadata");
    live = cleared_selection({}, {5, 8});
    live.carrier_dpi = 288;
    d.set_region_selection(live);
    d.combine_selection_layer(false, "terminal partial");
    check(!d.region_selection.mask->test(4, 4), "scaled source-window truncation drops partial terminal factor block");
    std::uint64_t bytes = retas::capacity::bytes - 10, work{};
    bool rejected{};
    try {
        selection_detail::combine_selection_layer(l, cleared_selection({}, {1, 1}), false, 8, 8, 144, bytes, work, {});
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, "selection-layer source mask is charged to shared storage ledger before allocation");
}
void foreign_vectors() {
    for (auto source :
         {decode_cel(retas_test::vector_line_fixture()), decode_cel(retas_test::vector_ruler_render_fixture()),
          retas_test::vector_shape_selection_fixture()}) {
        SelectionCopyPacket packet;
        packet.layers = std::make_shared<const std::vector<Layer>>(source.layers);
        packet.capture_frame = packet.tight_bounds = {0, 0, source.base.width(), source.base.height()};
        Document d(make_document(32, 24, 32, source.base.dpi));
        d.paste_clipboard(packet, false, "foreign typed");
        d.finalize_floating_selection();
        check(d.data.layers.size() == 2 && d.data.layers[1].family == source.layers[0].family,
              "foreign native vector and extension finalization creates actual typed owner/child");
        const auto saved = encode_cel(d.data);
        const auto image = d.data.composite(32);
        check(decode_cel(saved).layers[1].family == source.layers[0].family,
              "native vector/extension finalization saves and reopens");
        d.undo();
        check(d.data.layers.size() == 1 && d.has_floating_selection(),
              "native typed finalization Undo removes created owner and restores import");
        d.redo();
        check(d.data.layers.size() == 2 && !d.has_floating_selection() && same_pixels(d.data.composite(32), image) &&
                  decode_cel(encode_cel(d.data)).layers[1].family == source.layers[0].family,
              "native typed finalization Redo restores materialized typed geometry");
    }
}

void topology_and_operability() {
    {
        auto local = fixture();
        auto& p = local.data.layers[0].planes[0];
        p.common.depth = 64;
        p.common.resolution = 288;
        p.raster = Raster(32, 24, 64, 288);
        p.raster->set_pixel(2, 2, {0x1234, 0x4567, 0x89ab, 0xffff});
        local.insert_plane(0, 1, make_plane(local.data.layers[0], 0x10000001), "sibling");
        local.data.layers[0].current_plane = 0;
        local.data.layers[0].planes[0].common.flags[2] = 1;
        local.data.layers[0].planes[1].common.flags[2] = 0;
        local.set_region_selection(full_selection(32, 24));
        auto held = local.copy_selection();
        local.delete_selected_planes("remove source child");
        local.paste_clipboard(*held, true, "new child");
        local.finalize_floating_selection();
        check(local.data.layers.size() == 1 && local.data.layers[0].planes.size() == 2 &&
                  local.data.layers[0].planes.back().raster->depth == 64 &&
                  local.data.layers[0].planes.back().raster->resolution == 288,
              "native new-child factory uses incoming actual depth and DPI under existing owner");
    }
    {
        auto local = fixture();
        auto held = local.copy_selection();
        local.paste_clipboard(*held, true, "selection settlement");
        local.move_floating_selection(3, 0);
        local.invert_region_selection("invert imported");
        check(local.data.layers.size() == 1 && !local.has_floating_selection() &&
                  local.data.active_plane()->raster->pixel(5, 2) == red,
              "selection command settles resident import by original identity");
        local.undo();
        check(local.data.layers.size() == 1 && local.has_floating_selection() &&
                  !local.data.active_plane()->raster->pixel(5, 2).a,
              "selection command Undo restores native import and target pixels together");
    }
    auto d = fixture();
    auto packet = d.copy_selection();
    d.data.layers[0].common.runtime_operable = false;
    check(d.can_copy_selection({}) && !d.can_cut_clipboard({}),
          "COPY query permits nonoperable source while CUT query retains native operability gate");
    d.paste_clipboard(*packet, true, "blocked source");
    const auto before = d.data;
    bool rejected{};
    try {
        d.finalize_floating_selection();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && d.has_floating_selection() && modal_detail::data_same(before, d.data),
          "native finalization rechecks destination operability before writeback");
    auto layer = make_document(2, 2).layers[0];
    SelectionCopyPacket many;
    many.layers = std::make_shared<const std::vector<Layer>>(51, layer);
    many.capture_frame = many.tight_bounds = {0, 0, 2, 2};
    Document target(make_document(2, 2));
    target.paste_clipboard(many, false, "large root");
    target.finalize_floating_selection();
    check(target.data.layers.size() == 52, "more than100 topology children publish as one materialization group");
    target.undo();
    check(target.data.layers.size() == 1 && target.has_floating_selection(),
          "materialization Undo retains all internal topology items beyond history entry cap");
    target.redo();
    check(target.data.layers.size() == 52 && !target.has_floating_selection(),
          "large topology Redo restores every imported root");
}

}  // namespace
int main() {
    try {
        local();
        foreign_and_cut();
        convert();
        layer_combine();
        scaled_layers();
        marked_copy();
        foreign_vectors();
        topology_and_operability();
        text();
        std::cout << checks << " clipboard workflow checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
