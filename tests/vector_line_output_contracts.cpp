#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_pixel.hpp"
#include "retas/layer_plane.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "../src/vector/render/vector_line_output.hpp"
#include <bit>
#include <iostream>

using namespace retas;
using namespace retas_test;
using namespace retas::vector_render_detail;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
std::uint64_t packed(Pixel p) {
    return std::uint64_t(p.a) << 48 | std::uint64_t(p.b) << 32 | std::uint64_t(p.g) << 16 | p.r;
}
Bytes empty_vert() {
    Writer top, refs, bundle;
    vector_refs(top, {});
    vector_refs(top, {});
    vector_refs(refs, {});
    bundle.section(top.data);
    bundle.section(refs.data);
    return bundle.data;
}
Pixel physical_word(const Raster& raster, int x, int y) {
    const auto& b = *raster.tiles.at({x / 256, y / 256});
    const auto at = std::size_t((y % 256) * 256 + x % 256) * 8;
    const auto word = [&](std::size_t n) { return std::uint16_t(unsigned(b[at + n]) + 256u * b[at + n + 1]); };
    return {word(4), word(2), word(0), word(6)};
}
DocumentData line(Pixel color) {
    auto data = make_document(64, 32);
    auto& layer = data.layers[0];
    layer.family = 0x22100000;
    VectorLineArchive a;
    a.high_water = {1, -1, 0, 0, -1, 0};
    a.vertices = {{0, {160, 160, {0}}, {}}, {1, {320, 160, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 160, 160, 0, {}}, {}}};
    VectorModelCurve m;
    m.subcurves = {0};
    m.flags = 3;
    m.targets = m.crosspoints = {-1, -1};
    m.scalars[4] = 144;
    m.scalars[5] = 144;
    m.scalars[6] = 337;
    m.scalars[7] = 177;
    a.models = {{0, m, {}}};
    VectorLine l;
    l.members = {{0, 1}};
    l.half_width_bits = std::bit_cast<std::uint32_t>(4.0f);
    l.color = packed(color);
    l.archived_bounds = {144, 144, 337, 177};
    a.lines = {{0, l, {}}};
    layer.specific = encode_vector_line_archive(a);
    Plane p;
    p.family = 0x21210001;
    p.common = layer.common;
    p.common.color = 0xffff0000ffff0000ull;
    Writer top, refs, bundle;
    vector_refs(top, {0, 1});
    vector_refs(top, {0});
    vector_refs(refs, {0});
    bundle.section(top.data);
    bundle.section(refs.data);
    p.specific = bundle.data;
    layer.planes = {p};
    return data;
}
Pixel terminal_pair(int depth) {
    auto p = output_terminal::behind_white({}, depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 32768},
                                           depth);
    return output_terminal::behind_white(p, depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 32768},
                                         depth);
}
}  // namespace
namespace {
void stylos_detail_preview() {
    auto data = make_document(128, 96, 32, 200);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    Document drawing(std::move(data));
    LineToolSettings setting;
    setting.pen_width_px = 4;
    LineCurveToolSession line(drawing, VectorLineCurveKind::Line, setting, 0xffff000000000000ull, false);
    check(line.begin_raw({128, 640}).accepted && line.release_endpoint_raw({1888, 640}).performed,
          "Detail preview crossing line");
    auto& layer = drawing.data.layers.front();
    auto detail = make_plane(layer, 0x11240001, {}, 0xffff00000000ffffull);
    for (int y : {30, 40})
        bitmap_cell(*detail.raster, 8, 52, y, 32);
    layer.planes.push_back(detail);
    for (bool front : {true, false}) {
        if (!front)
            std::rotate(layer.planes.begin(), layer.planes.end() - 1, layer.planes.end());
        for (bool v5 : {false, true}) {
            const auto reopened = decode_cel(
                encode_cel(drawing.data, SavePolicy::LegacyCanonical, false, {}, NativePreviewOptions{v5, true}));
            Reader reader(reopened.preview);
            check(reader.u16() == (v5 ? 8 : 1), "Detail uses requested DGA preview format");
            const auto image = decode_offscreen(reader);
            check(image.pixel(52, 30) == (v5 ? Pixel::rgba8(255, 129, 129) : Pixel::rgba8(255, 192, 192)),
                  "half-filled red detail uses the original sample grid");
            check(image.pixel(52, 40) ==
                      (front ? (v5 ? Pixel::rgba8(127, 0, 0) : Pixel::rgba8(127, 64, 64)) : Pixel::rgba8(0, 0, 0)),
                  "detail and vector lines share the reverse child order before resolve");
        }
    }
    auto wide = make_document(512, 96, 32, 200);
    wide.dga = true;
    wide.layers = {make_stylos_vector_drawing_layer(wide.base, default_application_preferences())};
    auto& wide_owner = wide.layers.front();
    auto band = make_plane(wide_owner, 0x11240001, {}, 0xffff00000000ffffull);
    for (int y = 30; y <= 50; ++y)
        bitmap_cell(*band.raster, 8, 332, y, 64);
    wide_owner.planes.push_back(std::move(band));
    wide_owner.common.x = 3;
    wide_owner.common.y = 2;
    auto wire = decode_cel(encode_cel(wide, SavePolicy::LegacyCanonical, false, {}, NativePreviewOptions{true, true}));
    Reader tags(wire.preview);
    check(tags.u16() == 8, "v5 wide Detail preview");
    auto full = decode_offscreen(tags);
    check(full.pixel(332, 30) == Pixel::rgba8(255, 65, 65) && full.pixel(332, 31) == Pixel::rgba8(255, 0, 0) &&
              full.pixel(332, 51) == Pixel::rgba8(255, 193, 193),
          "second save block uses the shared sample row cursor");
}
void singleton_width_projection() {
    auto doc = line(Pixel::rgba8(0, 0, 0));
    doc.dga = true;
    auto& owner = doc.layers.front();
    auto graph = decode_vector_line_archive(owner);
    auto& model = graph.models[0].value;
    model.flags = 1;
    graph.scales = {{0, {0x3f400001u, 0x3f800000u}, {}}};
    graph.high_water[1] = 0;
    graph.subcurves[0].value.scales = {0};
    owner.specific = encode_vector_line_archive(graph);
    const auto single = render_native_line_document(doc, 32, LineDocumentOutput::QualityPreview);
    graph.scales.push_back({1, {0x3f400001u, 0x3f800000u}, {}});
    graph.scales[0].value.parameter_bits = 0;
    graph.high_water[1] = 1;
    graph.subcurves[0].value.scales = {0, 1};
    owner.specific = encode_vector_line_archive(graph);
    const auto pair = render_native_line_document(doc, 32, LineDocumentOutput::QualityPreview);
    check(single && pair && single->same_pixels(*pair),
          "a single width node provides both endpoint widths of a stored linear span");
    graph.models[0].value.flags = 0;
    graph.subcurves[0].value.control_x = 210;
    graph.subcurves[0].value.control_y = 200;
    graph.subcurves[0].value.scales = {0};
    graph.scales.resize(1);
    graph.high_water[1] = 0;
    owner.specific = encode_vector_line_archive(graph);
    bool refused = false;
    try {
        (void)render_native_line_document(doc, 32, LineDocumentOutput::QualityPreview);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    check(refused, "a quadratic width interpolator requires an upper knot");
}
void stylos_minimum_and_tile_clip() {
    const double scale = 72. / 100. * 16;
    check(std::bit_cast<unsigned>(stylos260::minimum_line_half_width(scale, StylosInputPlatform::Win32)) ==
                  0x40dd2f1b &&
              std::bit_cast<unsigned>(stylos260::minimum_line_half_width(scale, StylosInputPlatform::MacI386)) ==
                  0x40dd2f1c,
          "the two native minimum-width initializers round a mixed-DPI scale at different stages");
    auto doc = line(Pixel::rgba8(0, 0, 0));
    doc.dga = true;
    doc.base = make_document(200, 280, 32, 200).base;
    auto& layer = doc.layers.front();
    layer.common.width = 200;
    layer.common.height = 280;
    layer.common.resolution = 200;
    layer.planes[0].common.resolution = 3200;
    auto graph = decode_vector_line_archive(layer);
    auto& a = graph.vertices[0].value;
    auto& b = graph.vertices[1].value;
    a.x = 2024;
    a.y = 2200;
    b.x = 2424;
    b.y = 2336;
    auto& curve = graph.subcurves[0].value;
    curve.control_x = 2152;
    curve.control_y = 2296;
    auto& m = graph.models[0].value;
    m.flags = 2;
    m.scalars = {2024, 2200, 2425, 2337, 2014, 2190, 2435, 2347};
    graph.lines[0].value.archived_bounds = {2014, 2190, 2435, 2347};
    graph.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(9.44881916f);
    layer.specific = encode_vector_line_archive(graph);
    const auto saved_pixel = [&](bool minimum, int x, int y) {
        const auto bytes = encode_cel(doc, SavePolicy::LegacyCanonical, false, 6, NativePreviewOptions{true, minimum});
        const auto saved = decode_cel(bytes);
        Reader previews(saved.preview);
        check(previews.u16() == 8, "quality preview emitted");
        const auto matched = match_dga_preview(saved);
        check(matched && matched->v5_compatible, "detected full-page source preview");
        auto stale = saved;
        stale.preview.push_back(0xfe);
        check(!match_dga_preview(stale), "matching rejects unrecognized trailing bytes");
        auto empty = saved;
        empty.preview.clear();
        check(!match_dga_preview(empty), "no original preview cannot prove a match");
        return decode_offscreen(previews).pixel(x, y);
    };
    check(saved_pixel(false, 133, 140) == Pixel::rgba8(219, 219, 219) &&
              saved_pixel(true, 133, 140) == Pixel::rgba8(145, 145, 145),
          "native minimum width changes the fractional edge before 4x sampling");
    a.x = 160;
    a.y = 4088;
    b.x = 320;
    b.y = 4088;
    curve.control_x = 240;
    curve.control_y = 4088;
    m.flags = 3;
    m.scalars = {160, 4088, 321, 4089, 150, 4078, 331, 4099};
    graph.lines[0].value.archived_bounds = {150, 4078, 331, 4099};
    layer.specific = encode_vector_line_archive(graph);
    check(saved_pixel(true, 15, 255) != Pixel::rgba8(255, 255, 255) &&
              saved_pixel(true, 15, 256) == Pixel::rgba8(255, 255, 255),
          "a clipped outline flattened to the next tile's first subpixel row deposits no ink there");
}
void stylos_preview_layers() {
    auto doc = make_document(2, 1, 32, 144);
    doc.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 128));
    const auto quality = [&] {
        auto saved = decode_cel(encode_cel(doc, SavePolicy::LegacyCanonical, false, 6, true));
        Reader reader(saved.preview);
        check(reader.u16() == 8, "quality output starts with the full image");
        return decode_offscreen(reader);
    };
    check(quality().pixel(0, 0) == Pixel::rgba8(255, 127, 127), "CEL keeps its native General raster compositor");
    doc.dga = true;
    check(quality().pixel(0, 0) == Pixel::rgba8(255, 128, 128), "DGA General raster uses the Stylos byte compositor");
    Layer frame;
    frame.family = 0x40001000;
    frame.current_plane = -1;
    frame.common.flags[1] = 1;
    doc.layers = {std::move(frame)};
    doc.current_layer = 0;
    const auto blank = quality();
    check(blank.pixel(0, 0) == Pixel::rgba8(255, 255, 255) && blank.pixel(1, 0) == Pixel::rgba8(255, 255, 255),
          "Frame-only DGA writes its white full-page preview");
}
void stylos_standard_drawing() {
    auto data = line(Pixel::rgba8(255, 0, 0));
    data.dga = true;
    data.layers.front().common.opacity = 65;
    const auto expected = render_retas_image_base(data);
    const auto ink = expected.pixel(15, 10);
    check(ink.a > 0 && ink.a < 65535, "partially transparent production line has visible coverage");
    auto correction = data.layers.front();
    correction.family = 0x24400000;
    correction.common.flags[1] = 0;
    correction.common.flags[4] = 1;
    correction.common.opacity = 50;
    data.layers.push_back(std::move(correction));
    Layer frame;
    frame.family = 0x40001000;
    Plane origin;
    origin.family = 0x40001008;
    frame.planes.push_back(std::move(origin));
    data.layers.push_back(std::move(frame));
    for (int visible : {0, 1}) {
        data.layers.back().common.flags[1] = visible;
        check(render_retas_image_base(data).same_pixels(expected),
              "typed frame and hidden correction changed standard ink");
    }
    auto& overlay = data.layers[1];
    overlay.common.color = packed(Pixel::rgba8(220, 244, 219));
    overlay.common.flags[1] = 1;
    const auto corrected = render_retas_image_base(data);
    check(corrected.pixel(0, 0) == Pixel::rgba8(220, 244, 219) && corrected.pixel(15, 10) != corrected.pixel(0, 0),
          "visible correction supplies background without replacing its ink");
    overlay.common.flags[4] = 0;
    check(render_retas_image_base(data).same_pixels(corrected), "correction owner tint cannot override child ink");
    overlay.common.flags[4] = 1;
    data.layers.back().planes.front().opaque = true;
    check(!render_native_line_document(data, 32, LineDocumentOutput::StandardImage),
          "unknown frame content cannot be classified as an origin guide");
    bool refused = false;
    try {
        (void)render_retas_image_base(data);
    } catch (const std::logic_error&) {
        refused = true;
    }
    check(refused, "unknown source silently discarded during image delivery");
}
void stylos_thumbnail_tile_boundary() {
    using namespace retas;
    auto doc = make_document(300, 200, 32, 200);
    doc.dga = true;
    auto& r = *doc.layers.front().planes.front().raster;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 256; ++x)
            r.set_pixel(x, y, Pixel::rgba8(0, 0, 0));
    const auto saved = decode_cel(encode_cel(doc, SavePolicy::LegacyCanonical, false, 6, true));
    Reader stream(saved.preview);
    check(stream.u16() == 8, "quality drawing writes the source before both scaled previews");
    (void)decode_offscreen(stream);
    check(stream.u16() == 1, "first thumbnail follows quality render");
    const auto small = decode_offscreen(stream);
    check(small.width == 128 && small.height == 86 && small.pixel(108, 20) == Pixel::rgba8(0, 0, 0) &&
              small.pixel(109, 20) == Pixel::rgba8(255, 255, 255),
          "first thumbnail restarts sample bins at source column 256");
    check(stream.u16() == 2 && decode_offscreen(stream).pixel(54, 10) == Pixel::rgba8(127, 127, 127),
          "icon averages the two corrected thumbnail columns");
}
void stylos_shadow_preview() {
    using namespace retas;
    auto data = make_document(3, 1, 32, 200);
    data.dga = true;
    auto& layer = data.layers.at(0);
    layer.family = 0x10040000;
    layer.common.opacity = 50;
    auto tint = layer.planes.at(0);
    tint.family = 0x12400001;
    tint.common.opacity_mode = 5;
    auto ink = tint;
    ink.family = 0x11410001;
    ink.raster = Raster(3, 1, 32, 200);
    tint.raster->set_pixel(0, 0, Pixel::rgba8(128, 128, 255));
    tint.raster->set_pixel(1, 0, Pixel::rgba8(255, 128, 0));
    tint.raster->set_pixel(2, 0, Pixel::rgba8(255, 0, 0));
    layer.planes = {std::move(tint), std::move(ink)};
    Layer frame;
    frame.family = 0x40001000;
    frame.current_plane = -1;
    frame.common.flags[1] = 1;
    data.layers.push_back(std::move(frame));
    const auto bytes = encode_cel(data, SavePolicy::LegacyCanonical, false, 6, true);
    const auto saved = decode_cel(bytes);
    Reader stream(saved.preview);
    check(stream.u16() == 8, "v5 drawing with a Shadow and Frame writes a full preview");
    const auto full = decode_offscreen(stream);
    check(full.pixel(0, 0) == Pixel::rgba8(192, 192, 255) && full.pixel(1, 0) == Pixel::rgba8(255, 192, 129) &&
              full.pixel(2, 0) == Pixel::rgba8(255, 129, 129),
          "saved Shadow uses the three native A0002 colour transfers");
    data.layers[0].planes.resize(1);
    const auto one = render_native_line_document(data, 32, LineDocumentOutput::QualityPreview);
    check(one && one->same_pixels(full), "a single visible Shadow child reaches the same transfer");
    data.layers[0].common.flags[1] = 0;
    data.layers[0].planes[0].raster.reset();
    const auto hidden = render_native_line_document(data, 32, LineDocumentOutput::PlainPreview);
    check(hidden && hidden->pixel(1, 0) == Pixel::rgba8(255, 255, 255),
          "hidden Shadow does not require an accessible raster to render a blank page");
}
}  // namespace
int main() {
    try {
        stylos_detail_preview();
        singleton_width_projection();
        stylos_preview_layers();
        stylos_standard_drawing();
        stylos_minimum_and_tile_clip();
        stylos_thumbnail_tile_boundary();
        stylos_shadow_preview();
        {
            const VectorBounds bounds{120, 120, 48153, 48153};
            VectorLineSpan diagonal;
            diagonal.start = {144, 144};
            diagonal.control = {24144, 24144};
            diagonal.end = {48144, 48144};
            diagonal.fixed_width = diagonal.linear = true;
            diagonal.half_width = 16;
            diagonal.bounds = bounds;
            StoredLinePlane plane;
            plane.lines.strokes.push_back({0, packed(Pixel::rgba8(0, 0, 0)), {diagonal}});
            plane.line_bounds = {bounds};
            plane.model_bounds[0] = bounds;
            StoredLineCacheCosts costs;
            const std::array<std::uint8_t, 1> visible{1};
            const auto result = render_stored_line_direct_4x(std::span{&plane, 1}, {3072, 3072, 32, 144, 16, {}, {}, 4},
                                                             visible, costs, {});
            check(result.pixel(1024, 1024).a > 0 && result.pixel(2048, 2048).a > 0 && result.pixel(1024, 1040).a == 0,
                  "sparse 4x diagonal renders inside budget across multiple native tiles");
        }
        {
            auto data = make_document(2, 1);
            data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 128));
            const auto image = render_retas_image_base(data, 32, true);
            check(image.pixel(1, 0) == Pixel::rgba8(255, 255, 255),
                  "image white-background request fills transparent pixels before root finish");
            check(image.pixel(0, 0) == Pixel::rgba8(255, 127, 127),
                  "image white-background request resolves native complement without straight-alpha normalization");
            auto hidden = data.layers[0].planes[0];
            hidden.common.flags[1] = 0;
            data.layers[0].planes.push_back(hidden);
            check(render_retas_image_base(data, 32, true).pixel(0, 0) == image.pixel(0, 0),
                  "white request disables single-source copy and keeps root finish stable");
        }

        for (int depth : {32, 64}) {
            const auto raw = terminal_pair(depth),
                       expected = depth == 32 ? Pixel::rgba8(171, 1, 85, 192) : Pixel{43691, 1, 21845, 49152};
            check(output_terminal::finish(raw, depth, std::nullopt, false) == expected,
                  "native document terminal uses complete lanes, ceil alpha and one PC53 normalization");
            check(output_terminal::finish(raw, depth, Pixel::rgba8(0, 0, 0), false) ==
                      (depth == 32 ? Pixel::rgba8(129, 1, 64) : Pixel{32769, 1, 16384, 65535}),
                  "native background resolves complement before normalization with typed integer rounding");
            auto data = line(Pixel::rgba8(255, 0, 0));
            const auto source = render_native_line_document(data, depth, LineDocumentOutput::StandardImage);
            check(source.has_value(), "ordinary Line-only source selects certified native output production path");
            check(source->pixel(15, 9) == (depth == 32 ? Pixel::rgba8(255, 0, 0, 63) : Pixel{65535, 0, 0, 16383}),
                  "request322 samples actual4x fractional layer into full document temporary surface");
            check(render_retas_image_base(data, depth).same_pixels(*source),
                  "public image output publishes the native Line document path");
            const auto plain = render_native_line_document(data, depth, LineDocumentOutput::PlainPreview);
            check(plain->pixel(15, 10) == Pixel::rgba8(255, 0, 0) && plain->pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                  "request61 preview uses direct integer geometry and white fallback background");
            const auto quality = render_native_line_document(data, depth, LineDocumentOutput::QualityPreview);
            check(quality->pixel(15, 10) ==
                      (depth == 32 ? Pixel::rgba8(255, 128, 128) : Pixel{65535, 32768, 32768, 65535}),
                  "request361 uses fractional4 mean geometry then opaque white background");
            if (depth == 32) {
                const auto bytes = encode_cel(data, SavePolicy::LegacyCanonical, false, 6, true);
                Reader file(bytes);
                file.take(6);
                auto preview = file.section();
                check(preview.u16() == 8, "v5 compatibility stores full preview first");
                const auto image = decode_offscreen(preview);
                check(image.width == 64 && image.height == 32 && image.pixel(15, 10) == Pixel::rgba8(255, 128, 128),
                      "v5 preference selects request361 fractional quality rather than plain preview");
            }
            data.layers[0].common.width = data.layers[0].common.height = 1;
            data.layers[0].common.x = 3;
            data.layers[0].common.y = -2;
            check(render_native_line_document(data, depth, LineDocumentOutput::StandardImage)->pixel(18, 7) ==
                      source->pixel(15, 9),
                  "native output samples on the document surface and applies owner placement before clipping");
            data.layers[0].family = 0x24400000;
            data.layers[0].common.x = data.layers[0].common.y = 0;
            data.layers[0].common.color = packed(Pixel::rgba8(20, 40, 60, 0));
            check(render_native_line_document(data, depth, LineDocumentOutput::StandardImage)->pixel(0, 0) ==
                      Pixel::rgba8(20, 40, 60),
                  "background family bit selects Common RGB even when its flags4 and alpha are zero");
            check(render_native_line_document(data, depth, LineDocumentOutput::PlainPreview)->pixel(0, 0) ==
                      Pixel::rgba8(20, 40, 60),
                  "native preview background layer takes precedence over white fallback");
        }
        {
            auto data = line(Pixel::rgba8(17, 17, 17, 150));
            const auto fast = render_native_line_document(data, 32, LineDocumentOutput::StandardImage);
            check(fast->pixel(15, 10) == Pixel::rgba8(17, 17, 17, 75),
                  "single stored plane enables native fast source copy without unwhite rounding");
            auto hidden = data.layers[0].planes[0];
            hidden.specific = empty_vert();
            hidden.common.flags[1] = 0;
            data.layers[0].planes.push_back(hidden);
            check(render_native_line_document(data, 32, LineDocumentOutput::StandardImage)->pixel(15, 10) ==
                      Pixel::rgba8(16, 16, 16, 75),
                  "hidden second stored plane disables fast copy despite one visible plane");
        }
        {
            auto data = line({4369, 4369, 4369, 300});
            check(render_native_line_document(data, 64, LineDocumentOutput::StandardImage)->pixel(15, 9) ==
                      Pixel{4369, 4369, 4369, 75},
                  "explicit64 fast path preserves all native material channel bits");
            auto hidden = data.layers[0].planes[0];
            hidden.specific = empty_vert();
            hidden.common.flags[1] = 0;
            data.layers[0].planes.push_back(hidden);
            check(render_native_line_document(data, 64, LineDocumentOutput::StandardImage)->pixel(15, 9) ==
                      Pixel{4368, 4368, 4368, 75},
                  "word unwhite preserves PC53 reciprocal boundary after hidden-plane fast suppression");
        }
        for (int depth : {32, 64}) {
            auto data = line(depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 32768});
            auto a = decode_vector_line_archive(data.layers[0]);
            a.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(16.0f);
            data.layers[0].specific = encode_vector_line_archive(a);
            auto upper = data.layers[0];
            a.lines[0].value.color = packed(depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 32768});
            upper.specific = encode_vector_line_archive(a);
            data.layers.push_back(upper);
            const auto expected = depth == 32 ? Pixel::rgba8(171, 1, 85, 192) : Pixel{43691, 1, 21845, 49152};
            check(
                render_retas_image_base(data, depth).pixel(15, 10) == expected,
                "actual public output composes separate owner surfaces through native document terminal and normalization");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto other = data.layers[0];
            other.family = 0x40001000;
            data.layers.push_back(other);
            check(!render_native_line_document(data, 32, LineDocumentOutput::StandardImage),
                  "mixed auxiliary families select the complete legacy document path");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto shadow = data.layers[0];
            shadow.family = 0x10040000;
            shadow.opaque = true;
            data.layers.push_back(shadow);
            check(render_native_line_document(data, 32, LineDocumentOutput::StandardImage).has_value(),
                  "request322 excludes shadow before certified output domain selection");
            check(!render_native_line_document(data, 32, LineDocumentOutput::PlainPreview),
                  "request61 retains shadow and selects whole-document legacy fallback");
            data.layers.back().family = 0x10008000;
            check(render_native_line_document(data, 32, LineDocumentOutput::PlainPreview).has_value(),
                  "request61 excludes transient selection before native preview source selection");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto selection = data.layers[0];
            selection.family = 0x10008000;
            auto& p = selection.planes[0];
            p.family = 0x77777777;
            p.opaque = true;
            p.opaque_record = {1, 2, 3, 4};
            data.layers.push_back(selection);
            data.preview = ascii("saved stale preview");
            const auto reopened = decode_cel(encode_cel(data));
            check(
                reopened.preview != data.preview && reopened.layers[1].planes[0].opaque_record == p.opaque_record,
                "actual CEL save refreshes request61 preview despite excluded opaque selection and preserves its raw bytes");
            Reader reader(reopened.preview);
            check(reader.u16() == 1, "native CEL preview bundle retains small-thumbnail tag");
            const auto small = decode_offscreen(reader);
            check(small.pixel(30, 18) == Pixel::rgba8(255, 0, 0),
                  "actual saved thumbnail uses native Plain1x opaque red upper body edge");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            data.preview = ascii("retain unsupported raw geometry preview");
            auto a = decode_vector_line_archive(data.layers[0]);
            a.lines[0].value.half_width_bits = 0x7f800000;
            data.layers[0].specific = encode_vector_line_archive(a);
            const auto reopened = decode_cel(encode_cel(data));
            check(
                reopened.preview == data.preview && reopened.layers[0].specific == data.layers[0].specific,
                "canonical raw save retains unsupported geometry and saved preview without treating it as a rendered image");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            data.preview = ascii("resource failure must not choose stale preview");
            auto a = decode_vector_line_archive(data.layers[0]);
            a.layer_suffix.resize(32U * 1024U * 1024U);
            data.layers[0].specific = encode_vector_line_archive(a);
            check(decode_cel(encode_cel(data)).preview != data.preview,
                  "large valid drawing refreshes its embedded preview");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto a = decode_vector_line_archive(data.layers[0]);
            a.lines[0].value.half_width_bits = 0x7f800000;
            data.layers[0].specific = encode_vector_line_archive(a);
            bool failed = false;
            try {
                (void)render_native_line_document(data, 32, LineDocumentOutput::StandardImage);
            } catch (const std::exception&) {
                failed = true;
            }
            check(failed, "certified-family invalid geometry refuses output rather than silently falling back");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            const auto owner = data.layers[0];
            data.layers.assign(20, owner);
            check(render_retas_image_base(data).width > 0, "multiple valid owners compose together");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            data.dga = true;
            const auto expected = render_retas_image_base(data);
            auto correction = data.layers.front();
            correction.family = 0x24400000;
            correction.common.flags[1] = 0;
            correction.common.flags[4] = 1;
            correction.common.opacity = 28;
            correction.common.color = packed(Pixel::rgba8(0, 0, 255));
            data.layers.push_back(std::move(correction));
            const auto result = render_native_line_document(data, 32, LineDocumentOutput::StandardImage);
            check(result && result->same_pixels(expected),
                  "hidden fixed-tint correction layer leaves original line image intact");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto& layer = data.layers[0];
            VectorLineArchive a;
            a.high_water.fill(-1);
            layer.specific = encode_vector_line_archive(a);
            layer.planes[0].specific = empty_vert();
            const auto plane = layer.planes[0];
            layer.planes.assign(1024, plane);
            const auto empty = render_retas_image_base(data);
            check(empty.tiles.empty(), "one owner with many empty Vert siblings remains valid transparent output");
            const auto owner = layer;
            data.layers.assign(7, owner);
            check(render_retas_image_base(data).tiles.empty(),
                  "multiple empty owners leave output transparent after one projection per owner");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            std::stop_source stop;
            stop.request_stop();
            bool failed = false;
            try {
                (void)render_native_line_document(data, 32, LineDocumentOutput::StandardImage, stop.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed, "native document output cancellation cannot publish a partial root surface");
        }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto data = make_document(64, 32, source_depth);
                auto& l = data.layers[0];
                auto& p = l.planes[0];
                const auto pigment =
                    source_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 0x8080};
                p.raster->set_pixel(5, 5, pigment);
                const auto fast = target_depth == 32   ? Pixel::rgba8(17, 34, 51, 128)
                                  : source_depth == 32 ? Pixel{4369, 8738, 13107, 32768}
                                                       : pigment;
                check(render_retas_image_base(data, target_depth).pixel(5, 5) == fast,
                      "actual pure General output preserves typed fast-copy RGB and native source alpha conversion");
                l.common.width = l.common.height = 1;
                l.common.x = -2;
                l.common.y = 3;
                p.common.x = 91;
                p.common.y = -41;
                p.common.opacity = 17;
                check(
                    render_retas_image_base(data, target_depth).pixel(3, 8) == fast,
                    "native General output uses parent placement and live raster bounds, ignoring child placement and opacity");
                auto hidden = p;
                hidden.raster->tiles.clear();
                hidden.common.flags[1] = 0;
                l.planes.push_back(hidden);
                const auto normal = target_depth == 32   ? Pixel::rgba8(17, 35, 51, 128)
                                    : source_depth == 32 ? Pixel{4369, 8739, 13107, 32768}
                                                         : Pixel{4607, 8875, 13176, 32896};
                check(render_retas_image_base(data, target_depth).pixel(3, 8) == normal,
                      "hidden saved General plane suppresses native fast copy and applies one PC53 normalization");
            }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto data = make_document(64, 32, source_depth);
                auto& l = data.layers[0];
                l.planes[0].raster->set_pixel(
                    5, 5, source_depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 0x8080});
                auto front = l.planes[0];
                front.raster->tiles.clear();
                front.raster->set_pixel(5, 5,
                                        source_depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 0x8080});
                l.planes.push_back(front);
                const auto expected = target_depth == 32   ? Pixel::rgba8(171, 1, 85, 192)
                                      : source_depth == 32 ? Pixel{43691, 1, 21845, 49152}
                                                           : Pixel{43748, 1, 21788, 49280};
                check(render_retas_image_base(data, target_depth).pixel(5, 5) == expected,
                      "native General output sends reverse planes individually through the root terminal");
            }
        {
            auto data = make_document(64, 32, 32);
            auto& l = data.layers[0];
            l.planes[0].raster->set_pixel(5, 5, Pixel::rgba8(0, 0, 255));
            auto front = l.planes[0];
            front.raster->tiles.clear();
            front.raster->set_pixel(5, 5, Pixel::rgba8(255, 0, 0));
            l.planes.push_back(front);
            check(
                render_retas_image_base(data, 64).pixel(5, 5) == Pixel{65281, 1, 255, 65535},
                "opaque source32 planes retain native partial word alpha instead of being precomposed with modern over");
        }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto data = line(Pixel::rgba8(255, 0, 0));
                auto raster = make_document(64, 32, source_depth).layers[0];
                raster.planes[0].raster->set_pixel(
                    15, 9, source_depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 0x8080});
                data.layers.push_back(raster);
                const auto above = target_depth == 32   ? Pixel::rgba8(51, 1, 205, 160)
                                   : source_depth == 32 ? Pixel{13107, 1, 52429, 40960}
                                                        : Pixel{13025, 1, 52511, 41056};
                check(render_retas_image_base(data, target_depth).pixel(15, 9) == above,
                      "mixed General and Line output retains fractional4 Line coverage and raster-front order");
                std::swap(data.layers[0], data.layers[1]);
                const auto below = target_depth == 32   ? Pixel::rgba8(102, 1, 154, 160)
                                   : source_depth == 32 ? Pixel{26214, 1, 39322, 40960}
                                                        : Pixel{26152, 1, 39383, 41056};
                check(render_retas_image_base(data, target_depth).pixel(15, 9) == below,
                      "mixed General and Line output preserves saved owner order through one root normalization");
            }
        {
            auto data = make_document(64, 32, 64);
            data.layers[0].planes[0].raster->set_pixel(5, 5, {0x0100, 0x0200, 0x0300, 1});
            check(render_retas_image_base(data, 32).pixel(5, 5) == Pixel::rgba8(1, 2, 3, 0),
                  "source64 fast32 preserves latent RGB after alpha high-byte quantization to zero");
        }
        {
            auto data = make_document(257, 1);
            auto& l = data.layers[0];
            auto& r = *l.planes[0].raster;
            r.set_pixel(256, 0, Pixel::rgba8(11, 22, 33));
            auto& bytes = *r.tiles.at({1, 0});
            bytes[4] = bytes[5] = bytes[6] = bytes[7] = 255;
            l.common.width = l.common.height = 1;
            l.common.x = -255;
            l.planes[0].common.x = 123;
            const auto output = render_retas_image_base(data);
            check(
                output.pixel(1, 0) == Pixel::rgba8(11, 22, 33) && output.pixel(0, 0) == Pixel{} &&
                    output.pixel(2, 0) == Pixel{},
                "native General source clips logical edge padding and sparse holes across translated tile boundaries");
        }
        {
            auto data = make_document(2, 1);
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(11, 22, 33));
            const auto bytes = encode_cel(data);
            const auto restored = decode_cel(bytes);
            check(render_retas_image_base(restored).pixel(0, 0) == Pixel::rgba8(11, 22, 33),
                  "actual General CEL save and reopen reaches native sparse-edge output");
        }
        {
            auto data = make_document(2, 1);
            data.preview = ascii("preserve unsupported General preview");
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(11, 22, 33));
            data.layers[0].planes[0].raster->color_order = 4;
            const auto restored = decode_cel(encode_cel(data));
            check(
                restored.preview == data.preview && restored.layers[0].planes[0].raster->color_order == 4,
                "canonical save preserves unmodeled General source and preview instead of retrying rejected data through a legacy renderer");
        }
        for (unsigned bad = 0; bad < 6; ++bad) {
            auto data = line(Pixel::rgba8(255, 0, 0));
            auto raster = make_document(2, 1).layers[0];
            auto& r = *raster.planes[0].raster;
            r.set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
            const auto backing = r.tiles.begin()->second;
            if (bad == 0)
                r.tiles[{1, 0}] = backing;
            else if (bad == 1)
                r.tiles[{-1, 0}] = backing;
            else if (bad == 2)
                r.tiles[{std::numeric_limits<int>::max(), 0}] = backing;
            else if (bad == 3)
                r.tiles[{0, 0}] = {};
            else if (bad == 4)
                r.tiles[{0, 0}] = std::make_shared<Bytes>(7);
            else
                r.color_order = 4;
            raster.common.flags[1] = 0;
            raster.planes[0].common.flags[1] = 0;
            data.layers.push_back(raster);
            bool denied = false;
            try {
                (void)render_retas_image_base(data);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied,
                  "native mixed output validates every hidden live raster before pixel access or tile arithmetic");
        }
        {
            auto data = make_document(64, 32, 64);
            data.layers[0].planes[0].raster->set_pixel(5, 5, {1, 2, 3, 4});
            auto owner = data.layers[0];
            owner.common.flags[1] = 0;
            data.layers.assign(1025, owner);
            check(render_retas_image_base(data).tiles.empty(),
                  "hidden owners remain transparent regardless of backing size");
        }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto data = make_document(2, 1, source_depth);
                auto& l = data.layers[0];
                l.common.opacity = 50;
                l.planes[0].raster->set_pixel(
                    0, 0, source_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 0x8080});
                const auto fast = target_depth == 32   ? Pixel::rgba8(17, 34, 51, source_depth == 32 ? 64 : 63)
                                  : source_depth == 32 ? Pixel{4369, 8738, 13107, 16384}
                                                       : Pixel{4607, 8875, 13175, 16448};
                check(render_retas_image_base(data, target_depth).pixel(0, 0) == fast,
                      "native output density uses typed rtMulDiv and source alpha before depth conversion");
                auto hidden = l.planes[0];
                hidden.raster->tiles.clear();
                hidden.common.flags[1] = 0;
                l.planes.push_back(hidden);
                const auto normal = target_depth == 32   ? (source_depth == 32 ? Pixel::rgba8(19, 35, 51, 64)
                                                                               : Pixel::rgba8(20, 36, 52, 63))
                                    : source_depth == 32 ? Pixel{4371, 8739, 13107, 16384}
                                                         : Pixel{4609, 8877, 13176, 16448};
                check(render_retas_image_base(data, target_depth).pixel(0, 0) == normal,
                      "native density normal output preserves per-plane scaling before PC53 normalization");
            }
        {
            auto data = make_document(2, 1, 64);
            data.layers[0].common.opacity = 50;
            data.layers[0].planes[0].raster->set_pixel(0, 0, {0x1100, 0x2200, 0x3300, 32769});
            check(render_retas_image_base(data, 32).pixel(0, 0) == Pixel::rgba8(17, 34, 51, 63),
                  "word density precedes high-byte quantization at the half-opacity boundary");
        }
        for (int target_depth : {32, 64}) {
            auto data = line(Pixel::rgba8(255, 0, 0));
            data.layers[0].common.opacity = 50;
            const auto expected = target_depth == 32 ? Pixel::rgba8(255, 0, 0, 31) : Pixel{65535, 0, 0, 8191};
            check(render_retas_image_base(data, target_depth).pixel(15, 9) == expected,
                  "Line output density applies once to the actual target-format temporary surface");
        }
        for (int mode : {1, 2, 3, 4}) {
            auto data = make_document(2, 1);
            data.layers[0].planes[0].common.opacity_mode = mode;
            data.layers[0].planes[0].common.opacity = 0;
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(17, 34, 51, 128),
                  "nonwhite-key child modes remain ordinary raster output when restricted plane view is bypassed");
        }
        for (int opacity : {50, 100}) {
            auto data = make_document(2, 1);
            data.layers[0].common.opacity = opacity;
            data.layers[0].planes[0].common.opacity_mode = 5;
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
            const auto fast = Pixel{4369, 8738, 13107, std::uint16_t(opacity == 50 ? 16448 : 32896)};
            check(render_retas_image_base(data, 64).pixel(0, 0) == fast,
                  "white-key32-to64 uses replicated word alpha rather than ordinary byte-shift alpha");
            auto hidden = data.layers[0].planes[0];
            hidden.common.flags[1] = 0;
            hidden.raster->tiles.clear();
            data.layers[0].planes.push_back(hidden);
            const auto normal = opacity == 50 ? Pixel{4370, 8741, 13108, 16448} : Pixel{4370, 8739, 13108, 32896};
            check(render_retas_image_base(data, 64).pixel(0, 0) == normal,
                  "white-key source opacity and root normalization use their own native word branch");
        }
        {
            auto data = make_document(2, 1, 64);
            auto& p = data.layers[0].planes[0];
            p.common.opacity_mode = 5;
            p.raster->set_pixel(0, 0, {0xff00, 0xff80, 0xfffe, 65535});
            check(render_retas_image_base(data, 32).pixel(0, 0) == Pixel{},
                  "no-LUT white-key64-to32 keys near-white high bytes after quantization");
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{0xff00, 0xff80, 0xfffe, 65535},
                  "word output retains the same near-white source because its complete RGB is not white");
            data.layers[0].common.opacity = 50;
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{0xff00, 0xff80, 0xfffe, 32767},
                  "word white-key density retains raw near-white RGB and typed half-opacity");
        }
        {
            auto data = make_document(2, 1);
            data.layers[0].common.opacity = 0;
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(17, 34, 51, 0),
                  "zero-density fast copy retains source RGB without manufacturing alpha");
            data.layers[0].planes[0].raster->tiles[{1, 0}] = data.layers[0].planes[0].raster->tiles[{0, 0}];
            bool denied = false;
            try {
                (void)render_retas_image_base(data);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied, "zero density cannot bypass complete malformed source validation");
        }
        for (int source_depth : {32, 64}) {
            auto data = make_document(2, 1, source_depth);
            data.layers[0].common.opacity = 50;
            data.layers[0].planes[0].raster->set_pixel(
                0, 0, source_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 0x8080});
            const auto reopened = decode_cel(encode_cel(data));
            Reader r(reopened.preview);
            check(r.u16() == 1, "density CEL preview retains thumbnail tag");
            const auto thumbnail = decode_offscreen(r);
            check(
                thumbnail.pixel(32, 32) ==
                    (source_depth == 32 ? Pixel::rgba8(196, 200, 204) : Pixel::rgba8(197, 201, 205)),
                "actual CEL preview applies owner density before opaque white background without normalizing source colors");
        }
        for (int source_depth : {32, 64})
            for (int mode : {1, 5}) {
                auto data = make_document(2, 1, source_depth);
                auto& l = data.layers[0];
                auto& p = l.planes[0];
                l.common.opacity = 50;
                p.common.opacity_mode = mode;
                p.common.flags[4] = 1;
                p.common.color = 0x800000000000ffffull;
                p.raster->set_pixel(
                    0, 0, source_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{0x11ff, 0x22ab, 0x3377, 0x8080});
                const auto fast = source_depth == 32
                                      ? Pixel{4369, 8738, 13107, std::uint16_t(mode == 5 ? 32896 : 32768)}
                                      : Pixel{4607, 8875, 13175, 32896};
                check(render_retas_image_base(data, 64).pixel(0, 0) == fast,
                      "native fixed64 ORs saved alpha into density while retaining source RGB");
                check(render_retas_image_base(data, 32).pixel(0, 0) ==
                          Pixel::rgba8(17, 34, 51, source_depth == 32 ? 64 : 63),
                      "native fixed32 keeps owner density and ignores fixed RGB and alpha");
                auto hidden = p;
                hidden.raster->tiles.clear();
                hidden.common.flags[1] = 0;
                l.planes.push_back(hidden);
                const auto normal =
                    source_depth == 32 ? (mode == 5 ? Pixel{4370, 8739, 13108, 32896} : Pixel{4369, 8739, 13107, 32768})
                                       : Pixel{4607, 8875, 13176, 32896};
                check(render_retas_image_base(data, 64).pixel(0, 0) == normal,
                      "fixed alpha density applies before ordinary native root normalization");
                l.planes.pop_back();
                l.common.opacity = 0;
                l.planes[0].common.color = 0xffff00000000ffffull;
                check(render_retas_image_base(data, 64).pixel(0, 0) == fast,
                      "fixed word alpha can supply effective full density at owner zero percent");
            }
        {
            auto data = make_document(2, 1);
            auto& l = data.layers[0];
            auto& p = l.planes[0];
            l.common.opacity = 0;
            p.common.flags[4] = 1;
            p.common.color = 0x123400000000ffffull;
            p.raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{4369, 8738, 13107, 2330},
                  "partial fixed alpha contributes its bit pattern to native word density");
            p.common.opacity_mode = 5;
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{4369, 8738, 13107, 2339},
                  "partial fixed alpha retains the distinct white-key replicated-alpha branch");
            p.common.color = 0x800000000000ffffull;
            p.common.opacity_mode = 1;
            l.common.opacity = 51;
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{4369, 8738, 13107, 16712},
                  "fixed word density uses exact OR even at its nonmonotonic percentage boundary");
        }
        {
            auto data = make_document(2, 1, 64);
            auto& p = data.layers[0].planes[0];
            data.layers[0].common.opacity = 25;
            p.common.flags[4] = 1;
            p.common.color = 0x800000000000ffffull;
            p.raster->set_pixel(0, 0, {1, 2, 3, 65535});
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{1, 2, 3, 49152},
                  "fixed word density is bitwise OR rather than max or multiplication");
        }
        check(output_terminal::opaque_present(Pixel::rgba8(250, 200, 150, 0), Pixel::rgba8(17, 34, 51, 0), 32, 32) ==
                  Pixel::rgba8(12, 0, 0),
              "opaque present terminal subtracts from dirty zero-alpha RGB instead of source copying");
        check(output_terminal::opaque_missing(Pixel::rgba8(17, 34, 51, 0)) == Pixel::rgba8(255, 255, 255),
              "missing opaque white fill resets dirty zero-alpha RGB to white");
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64}) {
                auto data = make_document(257, 1, source_depth);
                auto& l = data.layers[0];
                auto& p = l.planes[0];
                l.common.opacity_mode = 2;
                l.common.opacity = 0;
                p.common.opacity_mode = 5;
                p.common.flags[4] = -1;
                p.common.color = 0x123400000000ffffull;
                p.raster->set_pixel(
                    0, 0, source_depth == 32 ? Pixel::rgba8(17, 34, 51, 0) : Pixel{0x11ff, 0x22ab, 0x3377, 0});
                p.raster->set_pixel(2, 0, Pixel::rgba8(0, 0, 255, 1));
                const auto expected = target_depth == 32   ? Pixel::rgba8(17, 34, 51)
                                      : source_depth == 32 ? Pixel{4369, 8738, 13107, 255}
                                                           : Pixel{4607, 8875, 13175, 255};
                const auto fast = render_retas_image_base(data, target_depth);
                check(fast.pixel(0, 0) == expected,
                      "General opaque present pixels ignore source alpha, owner density and child white-key");
                check(fast.pixel(255, 0) ==
                              (target_depth == 32 ? Pixel::rgba8(255, 255, 255) : Pixel{65535, 65535, 65535, 255}) &&
                          fast.pixel(256, 0) == Pixel::rgba8(255, 255, 255),
                      "opaque present and missing tiles retain distinct native word alpha");
                l.common.width = l.common.height = 1;
                l.common.x = -255;
                const auto translated = render_retas_image_base(data, target_depth);
                check(translated.pixel(0, 0) == fast.pixel(255, 0) && translated.pixel(1, 0) == fast.pixel(256, 0) &&
                          translated.pixel(2, 0) == Pixel{},
                      "opaque grid clips translated source logical edges and padding");
                l.common.x = 0;
                auto hidden = p;
                hidden.raster->tiles.clear();
                hidden.common.flags[1] = 0;
                l.planes.push_back(hidden);
                const auto normal = render_retas_image_base(data, target_depth);
                check(normal.pixel(0, 0) == (target_depth == 32 ? expected : Pixel{0, 0, 0, 255}),
                      "opaque leaf ignores fast flag while root finish still respects saved-plane copy policy");
                const auto preview = render_native_line_document(data, target_depth, LineDocumentOutput::PlainPreview);
                check(preview->pixel(0, 0) ==
                          (target_depth == 32 ? expected : Pixel{expected.r, expected.g, expected.b, 65535}),
                      "opaque preview resolves word-alpha quirk against native white background");
            }
        for (int target_depth : {32, 64}) {
            auto data = make_document(2, 1);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            l.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255, 0));
            auto front = l.planes[0];
            front.raster->tiles.clear();
            front.raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0, 0));
            l.planes.push_back(front);
            check(render_retas_image_base(data, target_depth).pixel(0, 0) ==
                      (target_depth == 32 ? Pixel::rgba8(255, 0, 0) : Pixel{0, 0, 0, 255}),
                  "opaque word alpha allows following reverse planes to participate before final normalization");
        }
        {
            auto data = make_document(2, 1);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            l.planes[0].raster.emplace(16384, 8192);
            l.planes[0].common.width = 16384;
            l.planes[0].common.height = 8192;
            l.common.flags[1] = 0;
            check(render_retas_image_base(data).tiles.empty(),
                  "hidden owners remain transparent regardless of backing size");
        }
        check(output_terminal::mask_behind_white(Pixel::rgba8(250, 200, 150, 0), 255, 1, 255, 0x1234337722ab11ffull) ==
                  Pixel::rgba8(17, 34, 51),
              "binary full coverage copies material over dirty transparent RGB");
        check(output_terminal::mask_behind_white(Pixel::rgba8(250, 200, 150, 0), 255, 8, 255, 0x1234337722ab11ffull) ==
                  Pixel::rgba8(12, 0, 0),
              "byte full coverage subtracts material complement from dirty transparent RGB");
        for (int source_depth : {1, 8})
            for (int mode : {1, 2, 3, 4, 5})
                for (bool fixed : {false, true}) {
                    auto data = make_document(64, 32, source_depth);
                    auto& l = data.layers[0];
                    auto& p = l.planes[0];
                    l.common.opacity = 50;
                    p.common.opacity_mode = mode;
                    p.common.opacity = 0;
                    p.common.flags[4] = fixed;
                    p.common.color = 0x1234337722ab11ffull;
                    mask_sample(*p.raster, 5, 8, source_depth == 1 ? 1 : 128);
                    const auto fast =
                        source_depth == 1
                            ? (fixed ? Pixel::rgba8(137, 145, 154, 127) : Pixel::rgba8(128, 128, 128, 127))
                            : (fixed ? Pixel::rgba8(196, 200, 204, 64) : Pixel::rgba8(191, 191, 191, 64));
                    check(
                        render_retas_image_base(data).pixel(5, 8) == fast,
                        "native binary and byte sources use owner density and fixed high-byte RGB without child selectors or alpha");
                    check(render_native_line_document(data, 32, LineDocumentOutput::PlainPreview)->pixel(5, 8) ==
                              Pixel{fast.r, fast.g, fast.b, 65535},
                          "native mask preview resolves the actual white-cache RGB to opaque white background");
                    auto hidden = p;
                    hidden.raster->tiles.clear();
                    hidden.common.flags[1] = 0;
                    l.planes.push_back(hidden);
                    const auto normal = source_depth == 1
                                            ? (fixed ? Pixel::rgba8(18, 34, 52, 127) : Pixel::rgba8(0, 0, 0, 127))
                                            : (fixed ? Pixel::rgba8(19, 35, 51, 64) : Pixel::rgba8(0, 0, 0, 64));
                    check(render_retas_image_base(data).pixel(5, 8) == normal,
                          "hidden saved mask planes suppress root fast without changing the native coverage leaf");
                    l.planes.pop_back();
                    l.planes[0].common.color = 0xffff337722ab11ffull;
                    check(render_retas_image_base(data).pixel(5, 8) == fast,
                          "mask material ignores saved color alpha even with owner density below full");
                }
        for (int source_depth : {1, 8}) {
            auto data = make_document(257, 1, source_depth);
            auto& l = data.layers[0];
            auto& p = l.planes[0];
            p.common.flags[4] = 1;
            p.common.color = packed(Pixel::rgba8(255, 0, 0, 0));
            for (int x : {0, 7, 8, 255, 256})
                mask_sample(*p.raster, x, 0, source_depth == 1 ? 1 : 255);
            auto original = *p.raster;
            for (auto& [key, bytes] : original.tiles)
                bytes = std::make_shared<Bytes>(*bytes);
            auto output = render_retas_image_base(data);
            for (int x : {0, 7, 8, 255, 256})
                check(output.pixel(x, 0) == Pixel::rgba8(255, 0, 0),
                      "binary MSB packing and byte masks reach both sides of physical tile boundaries");
            check(output.pixel(1, 0) == Pixel{}, "zero mask samples remain transparent white without material RGB");
            l.common.width = l.common.height = 1;
            l.common.x = -255;
            p.common.x = 91;
            p.common.y = 23;
            output = render_retas_image_base(data);
            check(output.pixel(0, 0) == Pixel::rgba8(255, 0, 0) && output.pixel(1, 0) == Pixel::rgba8(255, 0, 0) &&
                      output.pixel(2, 0) == Pixel{},
                  "mask source clips logical edges after owner placement and ignores child placement");
            check(p.raster->same_pixels(original), "native mask output leaves the original packed backing unchanged");
            l.common.x = 0;
            const auto restored = decode_cel(encode_cel(data));
            check(restored.layers[0].common.depth == source_depth &&
                      restored.layers[0].planes[0].raster->color_order == 0 &&
                      render_retas_image_base(restored).pixel(256, 0) == Pixel::rgba8(255, 0, 0),
                  "actual CEL save and reopen preserves native low-depth owner and canonical source order");
            check(render_retas_image_base(data, 64).pixel(0, 0) == Pixel{},
                  "native word-target default does not convert low mask coverage to RGBA");
            l.common.opacity_mode = 2;
            check(render_retas_image_base(data).pixel(256, 0) == Pixel::rgba8(255, 0, 0),
                  "opaque low owner retains full binary or byte mask coverage instead of RGBA source-alpha rules");
        }
        {
            auto data = make_document(2, 1, 8);
            auto& l = data.layers[0];
            l.common.opacity = 50;
            mask_sample(*l.planes[0].raster, 0, 0, 1);
            mask_sample(*l.planes[0].raster, 1, 0, 2);
            const auto output = render_retas_image_base(data);
            check(output.pixel(0, 0) == Pixel{} && output.pixel(1, 0) == Pixel::rgba8(254, 254, 254, 1),
                  "byte density drops zero scaled coverage and retains the first nonzero threshold");
            l.common.opacity = 0;
            check(render_retas_image_base(data).tiles.empty(),
                  "zero-density masks skip writes instead of retaining latent material colors");
        }
        for (int source_depth : {1, 8}) {
            auto data = make_document(2, 1, source_depth);
            auto& p = data.layers[0].planes[0];
            p.common.opacity_mode = 5;
            p.common.flags[4] = 1;
            p.common.color = 0x0000ffffffffffffull;
            mask_sample(*p.raster, 0, 0, source_depth == 1 ? 1 : 128);
            check(render_retas_image_base(data).pixel(0, 0) ==
                      Pixel::rgba8(255, 255, 255, source_depth == 1 ? 255 : 128),
                  "white mask material is not keyed out by child mode5 or saved color alpha0");
        }
        for (int source_depth : {1, 8}) {
            auto data = line(Pixel::rgba8(0, 0, 255));
            auto mask = make_document(64, 32, source_depth).layers[0];
            mask.common.opacity = 50;
            mask.planes[0].common.flags[4] = 1;
            mask.planes[0].common.color = packed(Pixel::rgba8(255, 0, 0, 0));
            mask_sample(*mask.planes[0].raster, 15, 9, source_depth == 1 ? 1 : 128);
            data.layers.push_back(mask);
            check(render_retas_image_base(data).pixel(15, 9) ==
                      (source_depth == 1 ? Pixel::rgba8(205, 1, 51, 159) : Pixel::rgba8(147, 2, 109, 112)),
                  "mixed output sends red mask in front of actual fractional4 Line coverage through one root terminal");
            std::swap(data.layers[0], data.layers[1]);
            check(render_retas_image_base(data).pixel(15, 9) ==
                      (source_depth == 1 ? Pixel::rgba8(153, 1, 102, 159) : Pixel::rgba8(111, 2, 145, 112)),
                  "mixed output keeps fractional4 Line in front of saved mask source without precomposition");
        }
        for (int source_depth : {1, 8})
            for (int parent_depth : {1, 8, 32, 64}) {
                auto data = make_document(2, 1, source_depth);
                data.layers[0].common.depth = parent_depth;
                mask_sample(*data.layers[0].planes[0].raster, 0, 0, source_depth == 1 ? 1 : 128);
                check(render_retas_image_base(data).pixel(0, 0) ==
                          (source_depth == 1 ? Pixel::rgba8(0, 0, 0) : Pixel::rgba8(127, 127, 127, 128)),
                      "General mask output dispatches from actual source depth independent of owner depth");
            }
        for (int source_depth : {1, 8})
            for (unsigned bad = 0; bad < 6; ++bad) {
                auto data = make_document(2, 1, source_depth);
                auto& l = data.layers[0];
                auto& r = *l.planes[0].raster;
                mask_sample(r, 0, 0, 1);
                const auto backing = r.tiles.begin()->second;
                l.common.flags[1] = 0;
                l.planes[0].common.flags[1] = 0;
                if (bad == 0)
                    r.tiles[{1, 0}] = backing;
                else if (bad == 1)
                    r.tiles[{-1, 0}] = backing;
                else if (bad == 2)
                    r.tiles[{std::numeric_limits<int>::max(), 0}] = backing;
                else if (bad == 3)
                    r.tiles[{0, 0}] = {};
                else if (bad == 4)
                    r.tiles[{0, 0}] = std::make_shared<Bytes>(7);
                else
                    r.color_order = 3;
                bool denied = false;
                try {
                    (void)render_retas_image_base(data);
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(
                    denied,
                    "native output validates all hidden mask backing and color order before accessing packed samples");
            }
        {
            auto data = make_document(256, 256, 1);
            auto& l = data.layers[0];
            l.common.flags[1] = 0;
            mask_sample(*l.planes[0].raster, 0, 0, 1);
            const auto owner = l;
            data.layers.assign(2049, owner);
            check(render_retas_image_base(data).tiles.empty(),
                  "hidden owners remain transparent regardless of backing size");
        }
        for (int source_depth : {1, 8})
            for (int opacity : {0, 50, 100})
                for (bool fixed : {false, true}) {
                    auto data = make_document(257, 1, source_depth);
                    auto& l = data.layers[0];
                    auto& p = l.planes[0];
                    l.common.opacity_mode = 2;
                    l.common.opacity = opacity;
                    p.common.opacity_mode = 5;
                    p.common.opacity = 0;
                    p.common.flags[4] = fixed;
                    p.common.color = 0x0000337722ab11ffull;
                    mask_sample(*p.raster, 0, 0, source_depth == 1 ? 1 : 128);
                    const auto expected = source_depth == 1 ? (fixed ? Pixel::rgba8(17, 34, 51) : Pixel::rgba8(0, 0, 0))
                                                            : (fixed ? Pixel::rgba8(136, 145, 153, 128)
                                                                     : Pixel::rgba8(127, 127, 127, 128));
                    const auto fast = render_retas_image_base(data);
                    check(
                        fast.pixel(0, 0) == expected,
                        "opaque low source forces density100 but retains native byte coverage and fixed material RGB");
                    check(fast.pixel(1, 0) == Pixel{} && fast.pixel(255, 0) == Pixel{} &&
                              fast.pixel(256, 0) == Pixel::rgba8(255, 255, 255),
                          "opaque low source distinguishes allocated zero masks from missing logical blocks");
                    check(render_native_line_document(data, 32, LineDocumentOutput::PlainPreview)->pixel(0, 0) ==
                              Pixel{expected.r, expected.g, expected.b, 65535},
                          "opaque low preview resolves partial mask against white without discarding its coverage");
                    auto hidden = p;
                    hidden.common.flags[1] = 0;
                    hidden.raster->tiles.clear();
                    l.planes.push_back(hidden);
                    const auto normal = source_depth == 1
                                            ? expected
                                            : (fixed ? Pixel::rgba8(17, 35, 51, 128) : Pixel::rgba8(0, 0, 0, 128));
                    check(render_retas_image_base(data).pixel(0, 0) == normal,
                          "hidden saved plane suppresses opaque-mask root fast while leaf keeps its coverage");
                    l.planes.pop_back();
                    const auto restored = decode_cel(encode_cel(data));
                    check(
                        render_retas_image_base(restored).same_pixels(fast),
                        "canonical CEL save preserves occupied mask block and its zero-sample versus missing-block output");
                    l.common.x = -255;
                    l.common.width = l.common.height = 1;
                    check(render_retas_image_base(data).pixel(0, 0) == Pixel{} &&
                              render_retas_image_base(data).pixel(1, 0) == Pixel::rgba8(255, 255, 255) &&
                              render_retas_image_base(data).pixel(2, 0) == Pixel{},
                          "opaque mask grid clips translated logical source edges without filling source exterior");
                }
        for (int source_depth : {1, 8}) {
            auto data = make_document(257, 1, source_depth);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            mask_sample(*l.planes[0].raster, 1, 0, source_depth == 1 ? 1 : 128);
            auto front = make_document(257, 1).layers[0];
            front.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255, 128));
            front.planes[0].raster->set_pixel(256, 0, Pixel::rgba8(0, 0, 255, 128));
            data.layers.push_back(front);
            const auto output = render_retas_image_base(data);
            check(
                output.pixel(0, 0) == Pixel::rgba8(0, 0, 255, 128) &&
                    output.pixel(256, 0) == Pixel::rgba8(127, 127, 255),
                "opaque mask zero leaves front coverage untouched while missing white preserves cache RGB and fills alpha");
        }
        for (int source_depth : {1, 8}) {
            auto data = line(Pixel::rgba8(0, 0, 255));
            auto mask = make_document(64, 32, source_depth).layers[0];
            mask.common.opacity_mode = 2;
            mask.common.opacity = 0;
            mask.planes[0].common.flags[4] = 1;
            mask.planes[0].common.color = packed(Pixel::rgba8(255, 0, 0, 0));
            mask_sample(*mask.planes[0].raster, 15, 9, source_depth == 1 ? 1 : 128);
            data.layers.push_back(mask);
            check(render_retas_image_base(data).pixel(15, 9) ==
                      (source_depth == 1 ? Pixel::rgba8(255, 0, 0) : Pixel::rgba8(205, 1, 51, 160)),
                  "opaque low mask in front retains native coverage before following Line owner");
            std::swap(data.layers[0], data.layers[1]);
            check(render_retas_image_base(data).pixel(15, 9) ==
                      (source_depth == 1 ? Pixel::rgba8(192, 0, 63) : Pixel::rgba8(154, 1, 102, 160)),
                  "reverse owner iteration continues after opaque low mask without preview stack truncation");
        }
        for (int source_depth : {1, 8}) {
            auto data = make_document(2, 1, source_depth);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            l.common.flags[1] = 0;
            l.planes[0].raster.emplace(16384, 8192, source_depth);
            l.planes[0].common.width = 16384;
            l.planes[0].common.height = 8192;
            check(render_retas_image_base(data).tiles.empty(),
                  "hidden owners remain transparent regardless of backing size");
        }
        for (const auto [source_depth, target_depth] :
             std::array{std::pair{1, 64}, std::pair{2, 32}, std::pair{2, 64}, std::pair{8, 64}, std::pair{16, 32},
                        std::pair{16, 64}, std::pair{24, 64}})
            for (int mode : {1, 2}) {
                auto data = make_document(257, 1, source_depth);
                auto& l = data.layers[0];
                auto& p = l.planes[0];
                l.common.opacity_mode = mode;
                l.common.opacity = 0;
                p.common.flags[4] = 1;
                p.common.color = 0xffff00000000ffffull;
                p.common.opacity_mode = 5;
                p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0xab);
                const auto native = render_native_line_document(data, target_depth, LineDocumentOutput::StandardImage);
                check(native.has_value() && render_retas_image_base(data, target_depth).same_pixels(*native),
                      "public default-depth output reaches native dispatch without modern mask or RGB conversion");
                check(native->pixel(0, 0) == Pixel{} && native->pixel(255, 0) == Pixel{} &&
                          native->pixel(256, 0) == (mode == 2 ? Pixel::rgba8(255, 255, 255) : Pixel{}),
                      "default present pixels skip while only opaque missing logical blocks fill white");
                const auto preview = render_native_line_document(data, target_depth, LineDocumentOutput::PlainPreview);
                check(
                    preview->pixel(0, 0) == Pixel::rgba8(255, 255, 255) &&
                        preview->pixel(256, 0) == Pixel::rgba8(255, 255, 255),
                    "default-depth white preview resolves empty present samples and missing fill at target precision");
                const auto restored = decode_cel(encode_cel(data));
                check(restored.layers[0].common.depth == source_depth &&
                          render_retas_image_base(restored, target_depth).same_pixels(*native),
                      "CEL reopen preserves seven-depth source metadata for native default output");
                l.common.x = -255;
                l.common.width = l.common.height = 1;
                const auto shifted = render_retas_image_base(data, target_depth);
                check(shifted.pixel(0, 0) == Pixel{} &&
                          shifted.pixel(1, 0) == (mode == 2 ? Pixel::rgba8(255, 255, 255) : Pixel{}) &&
                          shifted.pixel(2, 0) == Pixel{},
                      "default opaque missing-grid fill clips source extent after owner placement");
                l.common.flags[1] = 0;
                p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
                bool denied = false;
                try {
                    (void)render_retas_image_base(data, target_depth);
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(denied, "native default depth still validates complete hidden backing before output");
            }
        for (const auto [source_depth, target_depth] :
             std::array{std::pair{2, 32}, std::pair{16, 32}, std::pair{1, 64}, std::pair{2, 64}, std::pair{8, 64},
                        std::pair{16, 64}, std::pair{24, 64}}) {
            auto data = make_document(2, 1, target_depth);
            data.layers[0].planes[0].raster->set_pixel(
                0, 0, target_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{4369, 8738, 13107, 32768});
            auto skipped = make_document(2, 1, source_depth).layers[0];
            skipped.planes[0].raster->tiles[{0, 0}] =
                std::make_shared<Bytes>(skipped.planes[0].raster->tile_bytes(), 0xab);
            data.layers.push_back(skipped);
            const auto expected = target_depth == 32 ? Pixel::rgba8(17, 35, 51, 128) : Pixel{4369, 8739, 13107, 32768};
            check(render_retas_image_base(data, target_depth).pixel(0, 0) == expected,
                  "visible default-depth owner still suppresses root fast and normalizes participating RGBA cache");
            std::swap(data.layers[0], data.layers[1]);
            check(render_retas_image_base(data, target_depth).pixel(0, 0) == expected,
                  "default present source preserves reverse owner traversal without changing earlier cache");
        }
        for (int parent_depth : {1, 2, 8, 16, 24, 32, 64}) {
            auto data = make_document(2, 1);
            data.layers[0].common.depth = parent_depth;
            data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(17, 34, 51, 128),
                  "General actual RGBA offscreen controls output independently of all valid saved owner depths");
        }
        {
            auto data = make_document(2, 1, 24);
            rgb24_sample(*data.layers[0].planes[0].raster, 0, 0, Pixel::rgba8(17, 34, 51), 255);
            check(render_retas_image_base(data).tiles.empty(),
                  "native source24 leaves a fresh zero-alpha root unchanged even with nonzero RGB and lookahead");
        }
        for (int opacity : {0, 50, 100})
            for (int mode : {1, 2})
                for (bool fixed : {false, true}) {
                    auto data = make_document(64, 32, 24);
                    auto& l = data.layers[0];
                    auto& p = l.planes[0];
                    l.common.opacity = opacity;
                    l.common.opacity_mode = mode;
                    p.common.flags[4] = fixed;
                    p.common.color = 0xffff0000ffff0000ull;
                    p.common.opacity_mode = 5;
                    p.common.opacity = 0;
                    rgb24_sample(*p.raster, 5, 8, Pixel::rgba8(17, 34, 51), 128);
                    auto front = make_document(64, 32).layers[0];
                    front.planes[0].raster->set_pixel(5, 8, Pixel::rgba8(255, 0, 0, 128));
                    data.layers.push_back(front);
                    const auto expected = mode == 2 || opacity == 100 ? Pixel::rgba8(177, 13, 18, 192)
                                          : opacity == 50             ? Pixel::rgba8(210, 9, 12, 160)
                                                                      : Pixel::rgba8(255, 0, 0, 128);
                    check(
                        render_retas_image_base(data).pixel(5, 8) == expected,
                        "RGB24 source uses current BGR and next physical byte coverage with owner density and ignored fixed RGB/child mode");
                    const auto raw = mode == 2 || opacity == 100 ? Pixel::rgba8(197, 73, 77)
                                     : opacity == 50             ? Pixel::rgba8(227, 101, 103)
                                                                 : Pixel::rgba8(255, 127, 127);
                    check(
                        render_native_line_document(data, 32, LineDocumentOutput::PlainPreview)->pixel(5, 8) == raw,
                        "native RGB24 preview resolves raw partial-alpha cache against white without PC53 source normalization");
                    const auto restored = decode_cel(encode_cel(data));
                    check(render_retas_image_base(restored).pixel(5, 8) == expected,
                          "actual CEL save and reopen reaches native RGB24 owned-lookahead output");
                    std::swap(data.layers[0], data.layers[1]);
                    check(
                        render_retas_image_base(data).pixel(5, 8) == Pixel::rgba8(255, 0, 0, 128),
                        "RGB24 sampled before front coverage skips its zero-alpha destination and preserves saved owner order");
                }
        {
            auto data = make_document(64, 32, 24);
            auto& p = data.layers[0].planes[0];
            p.common.opacity_mode = 5;
            rgb24_sample(*p.raster, 5, 8, Pixel::rgba8(255, 255, 255), 128);
            auto front = make_document(64, 32).layers[0];
            front.planes[0].raster->set_pixel(5, 8, Pixel::rgba8(255, 0, 0, 128));
            data.layers.push_back(front);
            check(render_retas_image_base(data).pixel(5, 8) == Pixel::rgba8(255, 85, 85, 192),
                  "source24 child mode5 does not key white source RGB or remove next-byte alpha");
        }
        {
            auto data = make_document(64, 32, 24);
            data.layers[0].common.opacity = 50;
            rgb24_sample(*data.layers[0].planes[0].raster, 5, 8, Pixel::rgba8(17, 34, 51), 2);
            auto front = make_document(64, 32).layers[0];
            front.planes[0].raster->set_pixel(5, 8, Pixel::rgba8(255, 0, 0, 128));
            data.layers.push_back(front);
            check(render_retas_image_base(data).pixel(5, 8) == Pixel::rgba8(255, 1, 1, 129),
                  "RGB24 zero rounded RGB weight can still grow alpha and change final normalization");
        }
        for (const auto [x, y] : std::array{std::pair{0, 0}, std::pair{255, 0}, std::pair{254, 255}}) {
            auto data = make_document(x + 1, y + 1, 24);
            rgb24_sample(*data.layers[0].planes[0].raster, x, y, Pixel::rgba8(17, 34, 51), 255);
            auto front = make_document(x + 1, y + 1).layers[0];
            front.planes[0].raster->set_pixel(x, y, Pixel::rgba8(255, 0, 0, 128));
            data.layers.push_back(front);
            const auto output = render_retas_image_base(data);
            check(output.pixel(x, y) == Pixel::rgba8(137, 17, 26),
                  "RGB24 coverage reads preserved logical padding, next physical row or final owned sample byte");
            const auto restored = decode_cel(encode_cel(data));
            check(render_retas_image_base(restored).pixel(x, y) == Pixel::rgba8(137, 17, 26),
                  "CEL canonical survivor keeps RGB24 physical padding required for terminal coverage");
        }
        for (unsigned alpha : {0, 128, 255})
            for (int opacity : {0, 100}) {
                auto data = make_document(256, 256, 24);
                data.layers[0].common.opacity = opacity;
                rgb24_sample(*data.layers[0].planes[0].raster, 255, 255, Pixel::rgba8(17, 34, 51), 255);
                auto front = make_document(256, 256).layers[0];
                front.planes[0].raster->set_pixel(255, 255, Pixel::rgba8(255, 0, 0, alpha));
                data.layers.push_back(front);
                data.preview = ascii("preserve unknown RGB24 coverage preview");
                bool denied = false;
                try {
                    const auto output = render_retas_image_base(data);
                    check(
                        output.pixel(255, 255) == (alpha ? Pixel::rgba8(255, 0, 0, alpha) : Pixel{}),
                        "empty/full destination or zero RGB24 density has invariant output without physical lookahead");
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(denied == (alpha == 128 && opacity == 100),
                      "only a partial active RGB24 destination requires refusal at the unowned final coverage byte");
                const auto restored = decode_cel(encode_cel(data));
                if (denied)
                    check(restored.preview == data.preview &&
                              restored.layers[0].planes[0].raster->pixel(255, 255) == Pixel::rgba8(17, 34, 51),
                          "raw CEL save retains source24 bytes and saved preview after atomic lookahead refusal");
            }
        for (unsigned bad = 0; bad < 3; ++bad) {
            auto data = make_document(2, 1, 24);
            auto& l = data.layers[0];
            l.common.flags[1] = 0;
            l.common.opacity = 0;
            rgb24_sample(*l.planes[0].raster, 0, 0, Pixel::rgba8(17, 34, 51), 128);
            auto& r = *l.planes[0].raster;
            if (bad == 0)
                r.color_order = 3;
            else if (bad == 1)
                r.tiles[{0, 0}] = std::make_shared<Bytes>(3);
            else
                r.tiles[{std::numeric_limits<int>::max(), 0}] = r.tiles.begin()->second;
            bool denied = false;
            try {
                (void)render_retas_image_base(data);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied,
                  "RGB24 zero density and hidden visibility cannot bypass complete canonical backing admission");
        }
        for (int source_depth : {32, 64})
            for (int target_depth : {32, 64})
                for (bool child_fixed : {false, true})
                    for (int parent_fixed : {1, -1}) {
                        auto data = make_document(2, 1, source_depth);
                        auto& l = data.layers[0];
                        l.common.opacity = 50;
                        l.common.flags[4] = parent_fixed;
                        l.common.color = 0xffff0000ffff0000ull;
                        l.planes[0].common.flags[4] = child_fixed;
                        l.planes[0].common.color = 0x800000000000ffffull;
                        l.planes[0].raster->set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 128));
                        const auto expected =
                            target_depth == 32
                                ? Pixel::rgba8(17, 34, 51, source_depth == 32 ? 64 : 63)
                                : Pixel{4369, 8738, 13107,
                                        std::uint16_t(source_depth == 32 ? (child_fixed ? 32768 : 16384)
                                                                         : (child_fixed ? 32896 : 16448))};
                        check(
                            render_retas_image_base(data, target_depth).pixel(0, 0) == expected,
                            "General parent fixed flag and color do not override child RGBA or word-alpha density packet");
                        const auto restored = decode_cel(encode_cel(data));
                        check(
                            restored.layers[0].common.flags[4] == parent_fixed &&
                                restored.layers[0].common.color == l.common.color &&
                                render_retas_image_base(restored, target_depth).pixel(0, 0) == expected,
                            "CEL preserves ignored General parent fixed metadata while retaining native child output");
                    }
        for (int source_depth : {1, 8}) {
            auto data = make_document(2, 1, source_depth);
            auto& l = data.layers[0];
            l.common.opacity = 50;
            l.common.flags[4] = 1;
            l.common.color = 0xffff0000ffff0000ull;
            l.planes[0].common.flags[4] = 1;
            l.planes[0].common.color = 0x0000337722ab11ffull;
            mask_sample(*l.planes[0].raster, 0, 0, source_depth == 1 ? 1 : 128);
            check(render_retas_image_base(data).pixel(0, 0) ==
                      (source_depth == 1 ? Pixel::rgba8(137, 145, 154, 127) : Pixel::rgba8(196, 200, 204, 64)),
                  "General parent fixed RGB and full alpha leave child mask material and owner density unchanged");
        }
        {
            auto data = line(Pixel::rgba8(255, 0, 0));
            data.layers[0].common.flags[4] = 1;
            check(!render_native_line_document(data, 32, LineDocumentOutput::StandardImage),
                  "ordinary Line parent fixed profile retains its separate output admission boundary");
        }
        for (int scale : {2, 4, 8})
            for (int mode : {1, 2}) {
                auto data = scaled_bitmap_document(scale, 64 * scale, 32 * scale);
                auto& l = data.layers[0];
                auto& p = l.planes[0];
                l.common.opacity_mode = mode;
                p.common.flags[4] = 1;
                p.common.color = 0x0000337722ab11ffull;
                p.common.opacity_mode = 5;
                p.common.opacity = 0;
                bitmap_cell(*p.raster, scale, 5, 8, 1);
                const auto original = *p.raster->tiles.begin()->second;
                const auto fast = scale == 2   ? Pixel::rgba8(197, 201, 205, 63)
                                  : scale == 4 ? Pixel::rgba8(241, 242, 243, 15)
                                               : Pixel::rgba8(253, 253, 253, 3);
                const auto native = render_native_line_document(data, 32, LineDocumentOutput::StandardImage);
                check(
                    native.has_value() && native->pixel(5, 8) == fast,
                    "native scaled bitmap output quantizes cell coverage before density and keeps cache RGB on root fast");
                check(render_retas_image_base(data).same_pixels(*native),
                      "public image output reaches scaled bitmap native terminal");
                for (auto purpose : {LineDocumentOutput::PlainPreview, LineDocumentOutput::QualityPreview}) {
                    const auto preview = render_native_line_document(data, 32, purpose);
                    check(preview->pixel(5, 8) == Pixel{fast.r, fast.g, fast.b, 65535} &&
                              preview->pixel(6, 8) == Pixel::rgba8(255, 255, 255),
                          "both native scaled previews resolve white without resampling source cells differently");
                }
                check(*p.raster->tiles.begin()->second == original,
                      "scaled output leaves independently snapshotted packed backing unchanged");
                const auto restored = decode_cel(encode_cel(data));
                check(restored.layers[0].planes[0].common.resolution == data.base.dpi * scale &&
                          *restored.layers[0].planes[0].raster->tiles.begin()->second == original &&
                          render_retas_image_base(restored).same_pixels(*native),
                      "CEL save and reopen preserves high DPI and physical source bits for native output");
                Reader preview(restored.preview);
                check(preview.u16() == 1, "scaled bitmap CEL refreshes small-preview bundle");
                const auto small = decode_offscreen(preview);
                check(small.pixel(10, 16) == Pixel{fast.r, fast.g, fast.b, 65535},
                      "actual saved thumbnail resolves scaled cache RGB against white");
                auto hidden = p;
                hidden.common.flags[1] = 0;
                hidden.raster->tiles.clear();
                l.planes.push_back(hidden);
                const auto normal = scale == 2   ? Pixel::rgba8(20, 36, 52, 63)
                                    : scale == 4 ? Pixel::rgba8(17, 34, 51, 15)
                                                 : Pixel::rgba8(85, 85, 85, 3);
                check(render_retas_image_base(data).pixel(5, 8) == normal,
                      "hidden saved scaled plane suppresses root fast and normalizes only after cell coverage");
            }
        for (int scale : {2, 4, 8}) {
            auto data = scaled_bitmap_document(scale, 512, scale, 256, 2);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            l.common.opacity = 50;
            bitmap_cell(*l.planes[0].raster, scale, 0, 0, unsigned(scale * scale / 2));
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(192, 192, 192, 63) &&
                      render_retas_image_base(data).pixel(256 / scale, 0) == Pixel{},
                  "scaled opaque owner retains its actual density and skips missing source blocks");
            l.planes[0].raster->tiles.clear();
            l.planes[0].raster.emplace(16384, 8192, 1, l.planes[0].common.resolution);
            l.planes[0].common.width = 16384;
            l.planes[0].common.height = 8192;
            check(render_retas_image_base(data).tiles.empty(),
                  "scaled opaque missing grids require no dense logical-work reservation or white fill");
            auto one = scaled_bitmap_document(scale, scale, scale);
            auto& p = one.layers[0].planes[0];
            one.layers[0].common.opacity = 0;
            p.common.flags[4] = 1;
            p.common.color = 0x8000337722ab11ffull;
            bitmap_cell(*p.raster, scale, 0, 0, 1);
            const auto zero = scale == 2   ? Pixel::rgba8(227, 229, 231, 31)
                              : scale == 4 ? Pixel::rgba8(249, 249, 250, 7)
                                           : Pixel{};
            check(render_retas_image_base(one).pixel(0, 0) == zero,
                  "only2x and4x OR saved child alpha into zero owner density after coverage quantization");
            one.layers[0].common.opacity = 50;
            p.raster->tiles.clear();
            bitmap_cell(*p.raster, scale, 0, 0, unsigned(scale * scale / 2));
            check(render_retas_image_base(one).pixel(0, 0) ==
                      (scale == 8 ? Pixel::rgba8(197, 201, 205, 63) : Pixel::rgba8(137, 145, 154, 127)),
                  "scaled child fixed alpha OR and8x overwrite differ at half-density boundary");
            one.layers[0].common.opacity = 0;
            p.common.color = 0xff00337722ab11ffull;
            p.raster->tiles.clear();
            bitmap_cell(*p.raster, scale, 0, 0, unsigned(scale * scale));
            check(render_retas_image_base(one).pixel(0, 0) == (scale == 8 ? Pixel{} : Pixel::rgba8(17, 34, 51)),
                  "8x overwrites full saved alpha while2x and4x retain its full-coverage effect");
            check(output_terminal::scaled_mask_behind_white(Pixel::rgba8(250, 200, 150, 0), unsigned(scale * scale),
                                                            scale, 255, 0x0000337722ab11ffull) ==
                      (scale == 8 ? Pixel::rgba8(17, 34, 51) : Pixel::rgba8(12, 0, 0)),
                  "only8x full coverage and full density copies material over dirty zero-alpha RGB");
            for (int child_mode : {1, 2, 3, 4, 5}) {
                one.layers[0].common.opacity = 100;
                p.common.opacity_mode = child_mode;
                p.common.color = 0xffffffffffffffffull;
                p.raster->tiles.clear();
                bitmap_cell(*p.raster, scale, 0, 0, 1);
                check(
                    render_retas_image_base(one).pixel(0, 0) == Pixel::rgba8(255, 255, 255,
                                                                             scale == 2   ? 63
                                                                             : scale == 4 ? 15
                                                                                          : 3),
                    "scaled leaf ignores child opacity selector including white key and retains white material coverage");
            }
            if (scale == 8)
                check(render_native_line_document(one, 64, LineDocumentOutput::StandardImage)->pixel(0, 0) ==
                          Pixel{65532, 65532, 65532, 3},
                      "8x source1 target64 receives constant black packet despite fixed white material");
        }
        {
            auto data = scaled_bitmap_document(4, 4, 4);
            data.layers[0].common.opacity = 25;
            bitmap_cell(*data.layers[0].planes[0].raster, 4, 0, 0, 1);
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(252, 252, 252, 3),
                  "4x quarter-density coverage retains two truncations instead of fused alpha4");
        }
        {
            auto data = scaled_bitmap_document(8, 8, 8);
            data.layers[0].common.opacity = 51;
            data.layers[0].planes[0].common.flags[4] = 1;
            data.layers[0].planes[0].common.color = 0x0000337722ab11ffull;
            bitmap_cell(*data.layers[0].planes[0].raster, 8, 0, 0, 1);
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(255, 255, 255, 1),
                  "8x density130 one-bit cell retains alpha1 despite zero rounded RGB subtraction");
        }
        for (int scale : {2, 4, 8}) {
            auto data = scaled_bitmap_document(scale, scale, scale, 2, 1);
            auto& l = data.layers[0];
            l.common.opacity_mode = 2;
            l.common.opacity = 50;
            l.planes[0].common.flags[4] = 1;
            l.planes[0].common.color = 0x000000000000ffffull;
            bitmap_cell(*l.planes[0].raster, scale, 0, 0, unsigned(scale * scale / 2));
            auto plain = make_document(2, 1).layers[0].planes[0];
            plain.raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 255, 0));
            l.planes.insert(l.planes.begin(), plain);
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(63, 0, 192),
                  "one mode2 owner dispatches scaled density and same-DPI forced opaque leaves per saved plane");
            std::swap(l.planes[0], l.planes[1]);
            check(render_retas_image_base(data).pixel(0, 0) == Pixel::rgba8(0, 0, 255),
                  "mixed-DPI saved-plane order preserves opaque front coverage before scaled leaf");
        }
        {
            auto data = scaled_bitmap_document(2, 3, 3, 3, 2);
            auto& r = *data.layers[0].planes[0].raster;
            for (auto [x, y] : std::array{std::pair{0, 0}, std::pair{2, 0}, std::pair{3, 0}, std::pair{3, 1}})
                mask_sample(r, x, y, 1);
            for (int x = 0; x < 4; ++x)
                mask_sample(r, x, 2, 1);
            const auto output = render_retas_image_base(data);
            check(output.pixel(0, 0) == Pixel::rgba8(192, 192, 192, 63) &&
                      output.pixel(1, 0) == Pixel::rgba8(64, 64, 64, 191) && output.pixel(2, 0) == Pixel{} &&
                      output.pixel(0, 1) == Pixel{},
                  "2x includes preserved odd-width padding but drops unpaired final row");
            check(render_retas_image_base(decode_cel(encode_cel(data))).same_pixels(output),
                  "CEL survivor retains physical odd-width bit consumed by2x output");
        }
        for (int scale : {4, 8}) {
            auto data = scaled_bitmap_document(scale, scale + 1, scale + 1, 2, 2);
            auto& r = *data.layers[0].planes[0].raster;
            mask_sample(r, 0, 0, 1);
            for (int x = 0; x <= scale; ++x)
                mask_sample(r, x, scale, 1);
            for (int y = 0; y <= scale; ++y)
                mask_sample(r, scale, y, 1);
            const auto output = render_retas_image_base(data);
            check(output.pixel(0, 0) == Pixel::rgba8(scale == 4 ? 240 : 252, scale == 4 ? 240 : 252,
                                                     scale == 4 ? 240 : 252, scale == 4 ? 15 : 3) &&
                      output.pixel(1, 0) == Pixel{} && output.pixel(0, 1) == Pixel{},
                  "4x and8x discard incomplete trailing columns and rows");
        }
        {
            auto data = scaled_bitmap_document(2, 257, 2, 130, 1);
            auto& r = *data.layers[0].planes[0].raster;
            for (auto [x, y] : std::array{std::pair{254, 0}, std::pair{255, 1}, std::pair{256, 0}, std::pair{257, 0},
                                          std::pair{257, 1}})
                mask_sample(r, x, y, 1);
            const auto output = render_retas_image_base(data);
            check(output.pixel(127, 0) == Pixel::rgba8(128, 128, 128, 127) &&
                      output.pixel(128, 0) == Pixel::rgba8(64, 64, 64, 191) && output.pixel(129, 0) == Pixel{},
                  "2x maps adjacent physical cells separately and includes final owned padding bit");
        }
        for (int scale : {2, 4, 8}) {
            auto data = scaled_bitmap_document(scale, 256 + scale, 256 + scale, 3, 3);
            auto& l = data.layers[0];
            auto& p = l.planes[0];
            l.common.width = l.common.height = 1;
            l.common.x = l.common.y = 1 - 256 / scale;
            p.common.x = 918;
            p.common.y = -718;
            bitmap_cell(*p.raster, scale, 256 / scale, 256 / scale, 1);
            const auto original = *p.raster->tiles.at({1, 1});
            const auto output = render_retas_image_base(data);
            check(
                output.pixel(1, 1) == Pixel::rgba8(scale == 2   ? 192
                                                   : scale == 4 ? 240
                                                                : 252,
                                                   scale == 2   ? 192
                                                   : scale == 4 ? 240
                                                                : 252,
                                                   scale == 2   ? 192
                                                   : scale == 4 ? 240
                                                                : 252,
                                                   scale == 2   ? 63
                                                   : scale == 4 ? 15
                                                                : 3) &&
                    output.pixel(0, 0) == Pixel{} && output.pixel(2, 1) == Pixel{},
                "scaled output clips aligned source cursor across both tile boundaries after parent placement without child or owner bounds");
            check(*p.raster->tiles.at({1, 1}) == original,
                  "translated scaled output retains independent source backing snapshot");
        }
        for (int scale : {2, 4, 8})
            for (unsigned bad = 0; bad < 4; ++bad) {
                auto data = scaled_bitmap_document(scale, scale, scale);
                auto& l = data.layers[0];
                auto& r = *l.planes[0].raster;
                l.common.flags[1] = 0;
                l.planes[0].common.flags[1] = 0;
                mask_sample(r, 0, 0, 1);
                if (bad == 0)
                    r.tiles[{0, 0}] = std::make_shared<Bytes>(7);
                else if (bad == 1)
                    r.tiles[{std::numeric_limits<int>::max(), 0}] = r.tiles.begin()->second;
                else if (bad == 2)
                    r.color_order = 3;
                else
                    r.resolution = data.base.dpi;
                bool denied = false;
                try {
                    (void)render_retas_image_base(data);
                } catch (const std::invalid_argument&) {
                    denied = true;
                }
                check(
                    denied,
                    "hidden high DPI sources require canonical full backing and consistent Common/header DPI before publication");
            }
        for (int scale : {2, 4, 8}) {
            auto data = scaled_bitmap_document(scale, 256, 256, 1, 1);
            auto& l = data.layers[0];
            l.common.flags[1] = 0;
            mask_sample(*l.planes[0].raster, 0, 0, 1);
            const auto owner = l;
            data.layers.assign(2049, owner);
            check(render_retas_image_base(data).tiles.empty(),
                  "hidden owners remain transparent regardless of backing size");
        }
        for (int scale : {2, 4, 8})
            for (int source_depth : {1, 2, 8, 16, 24, 32, 64})
                for (int target_depth : {32, 64}) {
                    if (source_depth == 1 && (target_depth == 32 || scale == 8))
                        continue;
                    for (int mode : {1, 2}) {
                        auto data = make_document(256, 32, source_depth);
                        auto& l = data.layers[0];
                        auto& p = l.planes[0];
                        l.common.opacity_mode = mode;
                        l.common.opacity = 0;
                        l.common.flags[4] = -1;
                        l.common.color = 0xffff00000000ffffull;
                        p.common.width = 512;
                        p.common.height = scale;
                        p.common.resolution = data.base.dpi * scale;
                        p.raster.emplace(512, scale, source_depth, p.common.resolution);
                        p.common.flags[4] = 1;
                        p.common.color = 0x80000000ffff0000ull;
                        p.common.opacity_mode = 5;
                        p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0xff);
                        const auto original = *p.raster->tiles.begin()->second;
                        const auto native =
                            render_native_line_document(data, target_depth, LineDocumentOutput::StandardImage);
                        check(native.has_value() && native->tiles.empty() && native->pixel(256 / scale, 0) == Pixel{} &&
                                  render_retas_image_base(data, target_depth).same_pixels(*native),
                              "native high DPI default depth skips nonzero present cells and mode2 missing blocks");
                        for (auto purpose : {LineDocumentOutput::PlainPreview, LineDocumentOutput::QualityPreview}) {
                            const auto preview = render_native_line_document(data, target_depth, purpose);
                            check(
                                preview->pixel(0, 0) == Pixel::rgba8(255, 255, 255) &&
                                    preview->pixel(63, 31) == Pixel::rgba8(255, 255, 255),
                                "high DPI default depth resolves white preview without treating source as masks or resampled RGBA");
                        }
                        check(*p.raster->tiles.begin()->second == original,
                              "default high DPI dispatch retains independent source snapshot");
                        const auto restored = decode_cel(encode_cel(data));
                        check(render_retas_image_base(restored, target_depth).same_pixels(*native) &&
                                  restored.layers[0].planes[0].common.resolution == p.common.resolution &&
                                  *restored.layers[0].planes[0].raster->tiles.begin()->second == original,
                              "CEL preserves default high DPI source payload and metadata without fabricating output");
                        auto color = make_document(64, 32, target_depth).layers[0];
                        color.planes[0].raster->set_pixel(
                            5, 8, target_depth == 32 ? Pixel::rgba8(17, 34, 51, 128) : Pixel{4369, 8738, 13107, 32768});
                        data.layers.push_back(color);
                        const auto expected =
                            target_depth == 32 ? Pixel::rgba8(17, 35, 51, 128) : Pixel{4369, 8739, 13107, 32768};
                        check(
                            render_retas_image_base(data, target_depth).pixel(5, 8) == expected,
                            "visible high DPI default owner suppresses root fast while preserving partial front cache");
                        std::swap(data.layers[0], data.layers[1]);
                        check(
                            render_retas_image_base(data, target_depth).pixel(5, 8) == expected,
                            "default high DPI output keeps reverse owner traversal and never fills missing white over following owner");
                        std::swap(data.layers[0], data.layers[1]);
                        data.layers.pop_back();
                        auto& hidden = data.layers[0];
                        hidden.common.flags[1] = 0;
                        hidden.planes[0].common.flags[1] = 0;
                        hidden.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(3);
                        bool denied = false;
                        try {
                            (void)render_retas_image_base(data, target_depth);
                        } catch (const std::invalid_argument&) {
                            denied = true;
                        }
                        check(denied,
                              "high DPI default skip still validates every hidden physical backing before publication");
                    }
                }
        for (unsigned count : {0u, 1u, 32u, 63u, 64u})
            for (int opacity : {0, 50, 100})
                for (int mode : {1, 2})
                    for (bool fixed : {false, true}) {
                        auto data = scaled_bitmap_document(8, 512, 256);
                        auto& l = data.layers[0];
                        auto& p = l.planes[0];
                        l.common.opacity = opacity;
                        l.common.opacity_mode = mode;
                        p.common.flags[4] = fixed;
                        p.common.color = 0xffffffffffffffffull;
                        p.common.opacity = 0;
                        p.common.opacity_mode = 5;
                        p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
                        bitmap_cell(*p.raster, 8, 5, 8, count);
                        const auto original = *p.raster->tiles.begin()->second;
                        const auto fast = count == 64   ? Pixel{0, 0, 0, 65535}
                                          : count == 63 ? Pixel{65284, 65284, 65284, 251}
                                          : count == 32 ? Pixel{65408, 65408, 65408, 127}
                                          : count == 1  ? Pixel{65532, 65532, 65532, 3}
                                                        : Pixel{};
                        const auto native = render_native_line_document(data, 64, LineDocumentOutput::StandardImage);
                        check(
                            native.has_value() && native->pixel(5, 16) == fast && native->pixel(5, 8) == Pixel{},
                            "8x WORD source keeps BYTE-sized partial alpha and writes double physical target rows with ignored material/density");
                        check(render_retas_image_base(data, 64).same_pixels(*native),
                              "public image output reaches owned8x WORD profile");
                        for (auto purpose : {LineDocumentOutput::PlainPreview, LineDocumentOutput::QualityPreview})
                            check(
                                render_native_line_document(data, 64, purpose)->pixel(5, 16) ==
                                    Pixel{fast.r, fast.g, fast.b, 65535},
                                "explicit WORD previews preserve constant packet and resolve only logical cells against white");
                        check(*p.raster->tiles.begin()->second == original,
                              "8x WORD output retains independent packed source snapshot");
                        const auto restored = decode_cel(encode_cel(data));
                        check(
                            render_retas_image_base(restored, 64).same_pixels(*native) &&
                                restored.layers[0].planes[0].common.resolution == p.common.resolution,
                            "CEL source preservation reaches explicit WORD output independently of byte thumbnail production");
                        auto hidden = p;
                        hidden.common.flags[1] = 0;
                        hidden.raster->tiles.clear();
                        l.planes.push_back(hidden);
                        const auto normal = count == 0 ? Pixel{} : Pixel{0, 0, 0, fast.a};
                        check(
                            render_retas_image_base(data, 64).pixel(5, 16) == normal,
                            "hidden saved bitmap plane suppresses WORD root fast without expanding partial source alpha");
                    }
        check(output_terminal::scaled_bitmap_word_behind_white(Pixel{0, 32767, 32768, 32766}, 64) ==
                  Pixel{32768, 65535, 0, 65535},
              "WORD full branch preserves signed product wrap and final WORD rollover at alpha32766");
        check(output_terminal::scaled_bitmap_word_behind_white(Pixel{0, 32767, 32768, 32767}, 64) ==
                  Pixel{0, 0, 0, 65535},
              "WORD full branch signed division changes at remaining32768");
        check(output_terminal::scaled_bitmap_word_behind_white(Pixel{50000, 45000, 40000, 64}, 64) ==
                  Pixel{50066, 45066, 40066, 65535},
              "WORD full branch adds wrapped negative quotient before final narrowing");
        for (unsigned alpha : {1u, 64u, 32766u, 32767u, 32768u}) {
            auto data = scaled_bitmap_document(8, 8, 8, 2, 1);
            bitmap_cell(*data.layers[0].planes[0].raster, 8, 0, 0, 64);
            auto front = make_document(2, 1, 64).layers[0];
            front.planes[0].raster->set_pixel(0, 0, Pixel{65535, 0, 0, std::uint16_t(alpha)});
            data.layers.push_back(front);
            const auto expected = alpha == 1       ? Pixel{2, 1, 1, 65535}
                                  : alpha == 64    ? Pixel{65, 1, 1, 65535}
                                  : alpha == 32766 ? Pixel{32767, 1, 1, 65535}
                                  : alpha == 32767 ? Pixel{32767, 0, 0, 65535}
                                                   : Pixel{32768, 0, 0, 65535};
            check(render_retas_image_base(data, 64).pixel(0, 0) == expected,
                  "actual participating RGBA cache reaches native WORD full signed branch boundaries");
        }
        {
            auto data = scaled_bitmap_document(8, 8, 512, 1, 64);
            auto& r = *data.layers[0].planes[0].raster;
            for (int y = 0; y < 64; ++y)
                bitmap_cell(r, 8, 0, y, 1);
            const auto fast = render_retas_image_base(data, 64);
            check(fast.pixel(0, 0) == Pixel{65532, 65532, 65532, 3} &&
                      fast.pixel(0, 32) == Pixel{65530, 65530, 65530, 6} && fast.pixel(0, 33) == Pixel{},
                  "WORD physical row overlap resets at each256 source block while odd target rows stay empty");
            check(physical_word(fast, 0, 94) == Pixel{65532, 65532, 65532, 3},
                  "WORD source block tail writes owned logical padding at physical row94");
            auto hidden = data.layers[0].planes[0];
            hidden.common.flags[1] = 0;
            hidden.raster->tiles.clear();
            data.layers[0].planes.push_back(hidden);
            const auto normal = render_retas_image_base(data, 64);
            check(normal.pixel(0, 32) == Pixel{10922, 10922, 10922, 6} &&
                      physical_word(normal, 0, 94) == Pixel{65532, 65532, 65532, 3},
                  "root WORD normalization touches logical overlap but preserves raw physical padding");
            check(physical_word(*render_native_line_document(data, 64, LineDocumentOutput::PlainPreview), 0, 94) ==
                      Pixel{65532, 65532, 65532, 3},
                  "WORD white preview also leaves padding outside its logical work rectangle unresolved");
        }
        {
            auto data = scaled_bitmap_document(8, 8, 512, 1, 64);
            auto& r = *data.layers[0].planes[0].raster;
            bitmap_cell(r, 8, 0, 16, 1);
            bitmap_cell(r, 8, 0, 32, 64);
            check(
                render_retas_image_base(data, 64).pixel(0, 32) == Pixel{1, 1, 1, 65535},
                "WORD source chunks preserve native row-first overlap order rather than precomposing or reversing cells");
        }
        {
            auto data = scaled_bitmap_document(8, 256, 16, 300, 3);
            data.layers[0].common.x = 250;
            auto& r = *data.layers[0].planes[0].raster;
            bitmap_cell(r, 8, 5, 1, 1);
            bitmap_cell(r, 8, 6, 1, 32);
            const auto out = render_retas_image_base(data, 64);
            check(out.pixel(255, 2) == Pixel{65532, 65532, 65532, 3} &&
                      out.pixel(256, 2) == Pixel{65408, 65408, 65408, 127} && out.pixel(256, 1) == Pixel{},
                  "WORD caller resets target work requests at physical256 column boundary");
        }
        {
            auto data = scaled_bitmap_document(8, 8, 256, 1, 16);
            data.layers[0].common.y = -16;
            auto& r = *data.layers[0].planes[0].raster;
            bitmap_cell(r, 8, 0, 16, 1);
            bitmap_cell(r, 8, 0, 17, 64);
            const auto out = render_retas_image_base(data, 64);
            check(out.pixel(0, 0) == Pixel{65532, 65532, 65532, 3} && out.pixel(0, 2) == Pixel{0, 0, 0, 65535} &&
                      out.pixel(0, 1) == Pixel{},
                  "WORD negative owner placement resets leaf cursor after clipping its source request");
        }
        for (bool occupied : {false, true}) {
            auto data = scaled_bitmap_document(8, 8, 256, 1, 300);
            data.layers[0].common.y = 194;
            auto& r = *data.layers[0].planes[0].raster;
            r.tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
            if (occupied)
                bitmap_cell(r, 8, 0, 0, 64);
            const auto original = *r.tiles.begin()->second;
            bool denied = false;
            try {
                (void)render_retas_image_base(data, 64);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(
                denied && *r.tiles.begin()->second == original,
                "WORD modern whole-chunk footprint refuses unowned rows before publication even when zero bits would skip writes");
            data.layers[0].common.flags[1] = 0;
            check(render_retas_image_base(data, 64).tiles.empty(),
                  "hidden valid WORD owner does not execute its unsafe physical footprint");
        }
        {
            auto data = scaled_bitmap_document(8, 8, 256, 1, 300);
            data.layers[0].common.y = 193;
            bitmap_cell(*data.layers[0].planes[0].raster, 8, 0, 31, 1);
            check(render_retas_image_base(data, 64).pixel(0, 255) == Pixel{65532, 65532, 65532, 3},
                  "WORD complete32-row chunk permits last owned physical row255");
        }
        for (unsigned bad = 0; bad < 3; ++bad) {
            auto data = scaled_bitmap_document(8, 8, 8);
            auto& l = data.layers[0];
            l.common.flags[1] = 0;
            auto& r = *l.planes[0].raster;
            mask_sample(r, 0, 0, 1);
            if (bad == 0)
                r.tiles[{0, 0}] = std::make_shared<Bytes>(3);
            else if (bad == 1)
                r.tiles[{0, 0}] = {};
            else
                r.resolution = data.base.dpi;
            bool denied = false;
            try {
                (void)render_retas_image_base(data, 64);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied, "WORD owned-memory profile validates complete hidden source before raw cache access");
        }
        std::cout << checks << " native Line document output checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
