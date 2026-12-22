#include "retas/selection_color.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/document/selection/selection_mask_source.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace {
using namespace retas;
int checks{};
long fail_after = -1, inject_after = -1;
bool injected{};
Document* injected_document{};
const RegionSelection* injected_selection{};
std::stop_source* injected_stop{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> bool bits(const RegionSelection& s, int width, int height, F expected) {
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (s.contains_local(x, y) != expected(x, y))
                return false;
    return true;
}
std::vector<TileCoord> blocks(const BinaryMask& mask) {
    std::vector<TileCoord> result;
    for (int ty = 0; ty * 256 < mask.height(); ++ty)
        for (int tx = 0; tx * 256 < mask.width(); ++tx)
            if (mask.block_present(tx, ty))
                result.push_back({tx, ty});
    return result;
}
Bytes raw_image(const Raster& image) {
    Writer outer, header, extent, blocks, framed;
    header.u16(0x100);
    header.u32(image.width);
    header.u32(image.height);
    header.u32(image.depth);
    header.f64(image.resolution);
    const unsigned count = (image.width + 255) / 256 * ((image.height + 255) / 256);
    header.u32(count);
    header.u8(image.color_order);
    outer.section(header.data);
    extent.i32(0);
    extent.i32(0);
    extent.i32(image.width);
    extent.i32(image.height);
    extent.u8(0);
    outer.section(extent.data);
    for (int y = 0; y < image.height; y += 256)
        for (int x = 0; x < image.width; x += 256) {
            auto it = image.tiles.find({x / 256, y / 256});
            blocks.u8(it != image.tiles.end());
            if (it != image.tiles.end()) {
                blocks.u32(image.tile_bytes());
                blocks.raw(*it->second);
            }
        }
    outer.section(blocks.data);
    framed.section(outer.data);
    return framed.data;
}

DocumentData face_source(std::uint64_t color = 0xffff00000000ffffull, int width = 8, int height = 8) {
    auto d = decode_cel(retas_test::vector_paint_fixture());
    d.base = make_document(width, height, 32).base;
    auto& l = d.layers[0];
    l.common.width = width;
    l.common.height = height;
    auto a = decode_vector_paint_archive(l);
    const std::array<VectorFaceVertex, 4> xy{{{16, 16}, {48, 16}, {48, 48}, {16, 48}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices[i].value.x = xy[i].x;
        a.base.vertices[i].value.y = xy[i].y;
    }
    a.base.models[0].value.scalars = {16, 16, 49, 49, 0, 0, 0, 0};
    a.loops[0].value.archived_bounds = a.regions[0].value.outer.archived_bounds = {16, 16, 49, 49};
    a.faces[0].value.color = color;
    l.specific = encode_vector_paint_archive(a);
    return d;
}
DocumentData line_source(std::vector<std::uint64_t> colors = {0xffff000000000000ull}, std::uint32_t root = 0x22100000,
                         std::uint32_t plane = 0x21120001) {
    auto d = decode_cel(retas_test::vector_line_fixture(32, root, plane, 0, 0, 65, 33));
    auto& l = d.layers[0];
    auto a = decode_vector_line_archive(l);
    for (auto& v : a.vertices) {
        v.value.x = v.value.x == 128 ? 192 : 512;
        v.value.y = 128;
    }
    a.subcurves[0].value.control_x = 352;
    a.subcurves[0].value.control_y = 128;
    a.models[0].value.scalars = {192, 128, 513, 129, 160, 96, 545, 161};
    a.lines[0].value.half_width_bits = 0x42000000;
    a.lines[0].value.archived_bounds = {160, 96, 545, 161};
    a.lines[0].value.color = colors.front();
    for (std::size_t i = 1; i < colors.size(); ++i) {
        const int id = int(i), v0 = 2 * id, v1 = v0 + 1;
        a.vertices.push_back({v0, {192, 128, {id}}, {}});
        a.vertices.push_back({v1, {512, 128, {id}}, {}});
        a.subcurves.push_back({id, {v0, v1, 352, 128, id, {}}, {}});
        auto m = a.models[0];
        m.index = id;
        m.value.subcurves = {id};
        m.value.line = id;
        a.models.push_back(m);
        auto line = a.lines[0];
        line.index = id;
        line.value.members = {{id, 1}};
        line.value.color = colors[i];
        a.lines.push_back(line);
    }
    a.high_water[0] = int(colors.size()) * 2 - 1;
    a.high_water[2] = a.high_water[3] = a.high_water[5] = int(colors.size()) - 1;
    l.specific = encode_vector_line_archive(a);
    Writer refs;
    refs.i32(int(colors.size()));
    for (std::size_t i = 0; i < colors.size(); ++i)
        refs.i32(int(i));
    if (plane == 0x21210001 || plane == 0x21220001) {
        Writer topology, body;
        topology.i32(int(colors.size()) * 2);
        for (int i = 0; i < int(colors.size()) * 2; ++i)
            topology.i32(i);
        topology.i32(int(colors.size()));
        for (int i = 0; i < int(colors.size()); ++i)
            topology.i32(i);
        body.section(topology.data);
        body.section(refs.data);
        l.planes[0].specific = body.data;
    } else
        l.planes[0].specific = refs.data;
    return d;
}
bool circle(int x, int y) {
    return y == 6 ? (x >= 11 && x <= 32) : y >= 7 && y <= 9 ? (x >= 10 && x <= 33) : false;
}
void core() {
    const auto red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0);
    for (auto c : {0xffff00000000ffffull, 0x000000000000ffffull}) {
        const auto d = face_source(c);
        const auto bytes = encode_cel(d);
        const auto ref = Pixel{65535, 0, 0, std::uint16_t(c >> 48)};
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, ref);
        check(s.state == SelectionLayerState::Mask && s.bounds == Rect{1, 1, 2, 2} &&
                  bits(s, 8, 8, [](int x, int y) { return x >= 1 && x < 3 && y >= 1 && y < 3; }),
              "matched Face fills exact four literal bits even when its material alpha is zero");
        check(s.mask && blocks(*s.mask) == std::vector<TileCoord>{{0, 0}} && encode_cel(d) == bytes,
              "Face selection preserves source bytes and actual mask carrier");
    }
    {
        const auto d = face_source();
        auto old = rectangle_selection({5, 5, 1, 1});
        const auto no = select_vector_color_bitmap(d, old, SelectionColorCommand::Color, green);
        check(no.state == SelectionLayerState::Cleared && no.origin == std::array<int, 2>{},
              "Replace with no matched objects clears selection and origin");
        const auto add = select_vector_color_bitmap(d, old, SelectionColorCommand::ColorAdd, green);
        check(add == old, "Add with no matched objects preserves previous selection exactly");
        const auto yes = select_vector_color_bitmap(d, old, SelectionColorCommand::NotColor, green);
        check(yes.bounds == Rect{1, 1, 2, 2}, "Face NotColor uses exact Color64 rather than rendered raster color");
        const auto joined = select_vector_color_bitmap(d, old, SelectionColorCommand::ColorAdd, red);
        check(joined.bounds == Rect{1, 1, 5, 5} && joined.contains_local(5, 5) && joined.contains_local(2, 2),
              "ColorAdd unions rectangle backing with matching Face bits");
    }
    for (auto root : {0x22100000u, 0x24400000u})
        for (auto plane : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            const auto d = line_source({0x0001000000000000ull}, root, plane);
            const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 1});
            check(
                s.mask && s.bounds == Rect{10, 6, 24, 4} && bits(s, 65, 33, circle),
                "every ordinary Pure/Vert alias uses alpha WORD1 and saved raw16 LC clipping with full literal pixels");
        }
    {
        const auto d = line_source({0xffff000000000000ull, 0x0000000000000000ull});
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::NotColor, green);
        check(s.state == SelectionLayerState::Cleared,
              "forward LC order lets a later alpha-zero line erase the matching opaque outline");
        const auto reversed = line_source({0x0000000000000000ull, 0xffff000000000000ull});
        const auto r = select_vector_color_bitmap(reversed, {}, SelectionColorCommand::NotColor, green);
        check(r.mask && bits(r, 65, 33, circle),
              "reversed source order leaves opaque geometry without sorting or batching matches");
    }
    {
        auto d = line_source();
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[0].value.archived_bounds = {160, 96, 200, 161};
        d.layers[0].specific = encode_vector_line_archive(a);
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 65535});
        check(s.mask && bits(s, 65, 33, [](int x, int y) { return circle(x, y) && x <= 12; }),
              "each matching LC's own saved bbox is the native constructor clip, with inclusive right span");
    }
    {
        auto d = face_source();
        d.layers[0].common.x = 2;
        d.layers[0].common.y = -1;
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red);
        check(s.bounds == Rect{3, 0, 2, 2} && bits(s, 8, 8, [](int x, int y) { return x >= 3 && x < 5 && y < 2; }),
              "owner translation changes both saved bbox and fixed-scale geometry");
        d.layers[0].planes[0].common.resolution = 1152;
        const auto wider = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red);
        check(wider.mask && bits(wider, 8, 8, [](int x, int y) { return x == 4 && y == 1; }),
              "child DPI changes only projected saved bbox while fixed-scale geometry stays raw16");
    }
    {
        const auto d = face_source(0xffff00000000ffffull, 4, 4);
        auto old = rectangle_selection({255, 0, 1, 1}, {-255, 0}, {260, 4});
        const auto replaced = select_vector_color_bitmap(d, old, SelectionColorCommand::Color, red);
        check(replaced.origin == std::array<int, 2>{} && replaced.carrier_size == std::array<int, 2>{260, 4} &&
                  replaced.bounds == Rect{1, 1, 2, 2} && replaced.mask->width() == 260,
              "Replace resets origin but retains expanded physical carrier");
        const auto added = select_vector_color_bitmap(d, old, SelectionColorCommand::ColorAdd, red);
        check(added == old, "Add page-size scratch cannot reach page-minus-old-origin outside its own logical size");
        auto tiny = cleared_selection({}, {1, 1});
        const auto cropped = select_vector_color_bitmap(d, tiny, SelectionColorCommand::Color, red);
        check(cropped.state == SelectionLayerState::Mask && cropped.bounds == Rect{1, 1, 2, 2} &&
                  cropped.mask->width() == 1 && !cropped.mask->test(0, 0),
              "stored request bounds survive even when old physical carrier cannot contain any selected bit");
    }
    {
        auto d = face_source();
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags = 0x12340000;
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red).state ==
                  SelectionLayerState::Cleared,
              "non-solid Face cannot match Color");
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::NotColor, red).bounds == Rect{1, 1, 2, 2},
              "non-solid Face matches NotColor without interpreting material");
    }
    {
        auto d = line_source();
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[0].value.half_width_bits = 0;
        d.layers[0].specific = encode_vector_line_archive(a);
        const auto zero = select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 65535});
        const auto minimum =
            select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 65535}, false, true);
        check(!zero.active(), "minimum preference OFF retains zero-width no-edge output");
        check(minimum.mask &&
                  bits(minimum, 65, 33,
                       [](int x, int y) { return y == 7 ? (x >= 11 && x <= 32) : y == 8 && (x >= 12 && x <= 32); }),
              "minimum preference ON uses raw Float32 9.6 with saved bbox and native round-cap quantization");
    }
    for (auto c : {0xffff0000ffff0000ull, 0xffff000000000000ull}) {
        const auto d = line_source({c});
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::ColorSpace, red);
        check((s.state == SelectionLayerState::Mask) == (c == 0xffff0000ffff0000ull),
              "vector WORD YIQ selects green but not black independent of reference");
    }
    {
        auto d = face_source();
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags = 2;
        a.faces[0].value.material = 0;
        a.face_high_water[3] = 1;
        a.face_high_water[4] = 0;
        a.gradnodes = {{0, encode_vector_gradnode({0xffff00000000ffffull, 0x7fc12345, {}}), {}},
                       {1, encode_vector_gradnode({0x00010000ffff0000ull, 0xff800000, {}}), {}}};
        a.gradations = {{0, encode_vector_gradation({0xdead0000, {0, 1}, {}, 0, 0, 0, 0, 0x7fc12345, {}}), {}}};
        d.layers[0].specific = encode_vector_paint_archive(a);
        const auto s = select_vector_color_bitmap(d, {}, SelectionColorCommand::ColorSpace, red);
        check(
            s.bounds == Rect{1, 1, 2, 2},
            "one out-of-space WORD-alpha1 gradient stop selects entire Face despite unordered nonfinite stop positions and unused transform");
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red).state ==
                      SelectionLayerState::Cleared &&
                  select_vector_color_bitmap(d, {}, SelectionColorCommand::NotColor, red).bounds == s.bounds,
              "gradient Color and NotColor depend on Face kind rather than stop/rendered color");
    }
    {
        auto d = face_source();
        d.base.dpi = 1;
        d.base.lengths[0].reference = d.base.lengths[1].reference = 1;
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.regions[0].value.outer.archived_bounds = {5000, 5000, 6000, 6000};
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(!select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red).active(),
              "offscreen matched Face never constructs an invalid curve-sampling context");
    }
    {
        auto d = face_source();
        auto& l = d.layers[0];
        l.common.flags[0] = 1;
        l.common.flags[2] = 0;
        l.planes[0].common.flags[0] = 1;
        l.planes[0].common.flags[2] = 0;
        check(can_select_vector_color_bitmap(d, SelectionColorCommand::Color) &&
                  select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, red).active(),
              "query ignores owner/plane busy and selected flags");
        l.planes[0].common.opacity_mode = 4;
        check(!can_select_vector_color_bitmap(d, SelectionColorCommand::ColorSpace) &&
                  can_select_vector_color_bitmap(d, SelectionColorCommand::Color),
              "only ColorSpace query excludes mode4");
        l.common.flags[1] = 0;
        check(!can_select_vector_color_bitmap(d, SelectionColorCommand::Color),
              "hidden owner rejects vector color selection");
    }
}
void textures() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (bool padding : {false, true}) {
            auto d = face_source();
            auto a = decode_vector_paint_archive(d.layers[0]);
            a.faces[0].value.flags = 4;
            a.faces[0].value.material = 0;
            a.face_high_water[5] = 0;
            // Sparse source spans two logical blocks; only block0 is present.
            Raster image(257, 1, depth, 72);
            auto tile = std::make_shared<Bytes>(image.tile_bytes(), 0);
            const int x = padding ? 2 : 0;
            if (depth == 24) {
                (*tile)[x * 3 + 1] = 255;
            } else if (depth == 32) {
                (*tile)[x * 4 + 1] = 255;
                (*tile)[x * 4 + 3] = 255;
            } else if (depth == 64) {
                (*tile)[x * 8 + 2] = (*tile)[x * 8 + 3] = (*tile)[x * 8 + 6] = (*tile)[x * 8 + 7] = 255;
            }
            // Use logical width1 for padding test; the red/green padding sample
            // cannot contribute even though its physical block remains present.
            if (padding)
                image.width = 1;
            image.tiles[{0, 0}] = tile;
            VectorArchiveTexture texture;
            texture.offscreen = raw_image(image);
            texture.flags = 0xBAD00000;
            texture.scale_x_bits = texture.scale_y_bits = 0x7fc12345;
            texture.rotation_bits = 0x7fc12345;
            a.textures = {{0, encode_vector_texture(texture), {}}};
            d.layers[0].specific = encode_vector_paint_archive(a);
            const auto selected = select_vector_color_bitmap(d, {}, SelectionColorCommand::ColorSpace, {});
            check(
                (selected.state == SelectionLayerState::Mask) == (!padding && depth >= 24),
                "texture SPACE uses Get32 conversion across canonical depths, sparse blocks and logical bounds while ignoring transform/mode");
        }
    for (unsigned alpha : {1, 255, 256}) {
        auto d = face_source();
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags = 4;
        a.faces[0].value.material = 0;
        a.face_high_water[5] = 0;
        Raster image(1, 1, 64);
        image.set_pixel(0, 0, {65535, 0, 0, std::uint16_t(alpha)});
        VectorArchiveTexture texture;
        texture.offscreen = raw_image(image);
        a.textures = {{0, encode_vector_texture(texture), {}}};
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::ColorSpace, {}).active() == (alpha >= 256),
              "texture SPACE truncates alpha WORD to high BYTE before testing visibility");
    }
    {
        auto d = face_source();
        auto a = decode_vector_paint_archive(d.layers[0]);
        a.faces[0].value.flags = 2;
        a.faces[0].value.material = -1;
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(!select_vector_color_bitmap(d, {}, SelectionColorCommand::ColorSpace, {}).active() &&
                  select_vector_color_bitmap(d, {}, SelectionColorCommand::NotColor, {}).active(),
              "nullable gradient has no SPACE hit but is still NotColor");
        a.faces[0].value.flags = 3;
        d.layers[0].specific = encode_vector_paint_archive(a);
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 0}).active(),
              "unknown odd raw Face kind retains loader-initialized zero Color64 for bit0 predicate");
    }
}
void floating() {
    auto initial = line_source({0xffff000000000000ull}, 0x22100000, 0x21210001);
    initial.layers[0].common.runtime_operable = true;
    initial.active_plane()->common.color = 0xffff000000000000ull;
    Document d(initial);
    auto all = full_selection(65, 33);
    all.carrier_dpi = 144;
    d.set_region_selection(all);
    check(d.begin_floating_selection_move("capture") && d.has_floating_selection(),
          "vector source creates a real prior floating payload");
    d.move_floating_selection(1, 0);
    const auto pending = d.floating_selection();
    const auto before = d.region_selection;
    const auto wire = encode_cel(d.data);
    check(d.select_vector_color_bitmap(SelectionColorCommand::Color, {0, 0, 0, 65535}, "vector color") &&
              !d.has_floating_selection(),
          "vector color command settles a real prior vector floater");
    const auto selected = d.region_selection;
    const auto settled = encode_cel(d.data);

    check(selected.bounds == Rect{11, 6, 24, 4},
          "color selection scans vector geometry after floating translation is materialized");
    d.undo();
    check(d.has_floating_selection() && d.floating_selection()->layers == pending->layers &&
              d.region_selection == before && encode_cel(d.data) == wire,
          "one Undo restores both prior vector floating content and selection");
    d.redo();
    check(!d.has_floating_selection() && d.region_selection == selected && encode_cel(d.data) == settled,
          "one Redo restores grouped vector settlement and bitmap selection");
}

void failures() {
    const auto data = face_source();
    const auto red = Pixel::rgba8(255, 0, 0);
    bool complete{};
    long allocations{};
    for (; allocations < 1024 && !complete; ++allocations) {
        Document d(data);
        d.select_region(rectangle_selection({5, 5, 1, 1}, {}, {8, 8}), "prior");
        d.undo();
        const auto before = d.region_selection;
        const auto generation = d.state_generation();
        try {
            fail_after = allocations;
            d.select_vector_color_bitmap(SelectionColorCommand::Color, red, "failure");
            fail_after = -1;
            complete = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            check(d.region_selection == before && d.state_generation() == generation && d.can_redo() && !d.can_undo(),
                  "every allocation failure keeps selection, generation and Redo unpublished");
        } catch (...) {
            fail_after = -1;
            throw;
        }
    }
    check(complete && allocations > 1, "allocation failure sweep reaches successful vector selection publication");
    for (bool stop : {false, true})
        for (long i = 0; i < allocations + 1; ++i) {
            Document d(data);
            d.select_region(rectangle_selection({5, 5, 1, 1}, {}, {8, 8}), "prior");
            d.undo();
            const auto before = d.region_selection;
            const auto late = rectangle_selection({7, 7, 1, 1}, {}, {8, 8});
            std::stop_source source;
            injected_document = &d;
            injected_selection = &late;
            injected_stop = stop ? &source : nullptr;
            injected = false;
            inject_after = i;
            try {
                d.select_vector_color_bitmap(SelectionColorCommand::Color, red, "inject", false, false,
                                             source.get_token());
            } catch (const std::runtime_error&) {
            } catch (const std::logic_error&) {
            }
            inject_after = -1;
            injected_document = nullptr;
            injected_selection = nullptr;
            injected_stop = nullptr;
            if (!injected)
                break;
            check(d.region_selection == (stop ? before : late) && d.can_redo() && !d.can_undo(),
                  "allocation-delivered stop or newer selection survives worker and final history-slot preparation");
        }
    {
        auto d = line_source({0xffff000000000000ull, 0xffff0000ffff0000ull});
        auto a = decode_vector_line_archive(d.layers[0]);
        a.lines[1].value.half_width_bits = 0x7fc12345;
        d.layers[0].specific = encode_vector_line_archive(a);
        check(select_vector_color_bitmap(d, {}, SelectionColorCommand::Color, {0, 0, 0, 65535}).active(),
              "unmatched LC's unsupported width is never projected by a current-plane color predicate");
        a.lines[0].value.half_width_bits = 0x7fc12345;
        a.lines[0].value.archived_bounds = {5000, 5000, 6000, 6000};
        d.layers[0].specific = encode_vector_line_archive(a);
        const auto old = rectangle_selection({1, 1, 1, 1});
        check(!select_vector_color_bitmap(d, old, SelectionColorCommand::Color, {0, 0, 0, 65535}).active() &&
                  select_vector_color_bitmap(d, old, SelectionColorCommand::ColorAdd, {0, 0, 0, 65535}) == old,
              "matched offscreen LC skips rendering width/SC/CP while retaining empty Replace/Add semantics");
    }
}

void source_sizes() {
    BinaryMask source(128, 256);
    source.set(0, 0);
    source.set(127, 255);
    const auto s = selection_detail::combine_mask_source(cleared_selection({}, {128, 512}), SelectionCombine::Replace,
                                                         128, 512, {0, 0, 128, 256}, source);
    check(s.carrier_size == std::array<int, 2>{128, 512} && s.bounds == Rect{0, 0, 128, 256} &&
              s.mask->test(127, 255) && blocks(*s.mask) == std::vector<TileCoord>{{0, 0}, {0, 1}},
          "Copy1 unequal heights avoids CopyAll and preserves partial-width terminal NextY beyond source height");
    auto old = rectangle_selection({1, 1, 1, 1}, {}, {128, 512});
    const auto add =
        selection_detail::combine_mask_source(old, SelectionCombine::Add, 128, 512, {0, 0, 128, 256}, source);
    check(add.mask->test(1, 1) && add.mask->test(127, 255) && blocks(*add.mask) == std::vector<TileCoord>{{0, 0}},
          "CArea Add has no Copy1 terminal tail on an active selection");
}
void document() {
    Document d(face_source());
    const auto before = encode_cel(d.data);
    const auto previous = rectangle_selection({6, 6, 1, 1}, {}, {8, 8});
    d.set_region_selection(previous);
    check(d.select_vector_color_bitmap(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "vector color"),
          "Document admits actual vector bitmap color command");
    const auto selected = d.region_selection;
    check(selected.bounds == Rect{1, 1, 2, 2} && !d.modified() && d.can_undo(),
          "selection-only command records history while preserving content dirty state");
    d.undo();
    check(d.region_selection == previous && encode_cel(d.data) == before,
          "Undo restores selection without rewriting vector artwork");
    d.redo();
    check(d.region_selection == selected, "Redo restores actual mask and carrier");
    check(d.select_vector_color_bitmap(SelectionColorCommand::Color, Pixel::rgba8(0, 255, 0), "empty") &&
              d.region_selection.state == SelectionLayerState::Cleared && d.can_undo(),
          "empty command still produces undoable selection history");
    d.undo();
    check(d.region_selection == selected, "empty command Undo restores selected mask");
    std::stop_source stop;
    stop.request_stop();
    bool rejected{};
    try {
        d.select_vector_color_bitmap(SelectionColorCommand::Color, Pixel::rgba8(255, 0, 0), "cancelled", false, false,
                                     stop.get_token());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected && d.region_selection == selected && encode_cel(d.data) == before,
          "cancelled vector command preserves selection, history and source");
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (inject_after == 0) {
        inject_after = -1;
        injected = true;
        if (injected_stop)
            injected_stop->request_stop();
        else
            injected_document->set_region_selection(*injected_selection);
    } else if (inject_after > 0)
        --inject_after;
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        core();
        textures();
        source_sizes();
        document();
        floating();
        failures();
        std::cout << checks << " vector color selection checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
