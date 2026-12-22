#include "retas/layer_plane.hpp"
#include "retas/legacy_text.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/document/layer_plane_internal.hpp"
#include "../src/canvas/raster/binary_line_offscreen.hpp"
#include "../src/canvas/raster/resolution_raster_internal.hpp"
#include "retas/preview.hpp"
#include <iostream>
#include <algorithm>
#include <bit>
#include <limits>
#include <chrono>
using namespace retas;
namespace {
int checks{};
void check(bool x, const char* why) {
    ++checks;
    if (!x)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f) {
    bool caught = false;
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, "invalid operation must reject");
}
Layer layer(std::uint32_t family, int depth = 32) {
    auto d = make_document(16, 16, depth);
    LayerCreateOptions o;
    o.family = family;
    o.depth = depth;
    auto l = make_layer(d.base, o);
    l.common.flags[2] = 1;
    return l;
}
Document document(std::uint32_t family = 0x10000100) {
    auto data = make_document(16, 16);
    data.layers = {layer(family)};
    return Document(std::move(data));
}
void sparse_binary_line() {
    Raster stored;
    stored.width = 31200;
    stored.height = 16000;
    stored.depth = 1;
    stored.color_order = 0;
    stored.resolution = 1600;
    auto ink = std::make_shared<Bytes>(8192, 0);
    (*ink)[0] = 0x80;
    stored.tiles.emplace(TileCoord{121, 62}, ink);
    const auto encoded = encode_offscreen(stored);
    Reader r(encoded);
    const auto decoded = decode_binary_line_offscreen(r);
    check(decoded.width == 31200 && decoded.height == 16000 && decoded.tiles.size() == 1 &&
              decoded.pixel(30976, 15872).a == 65535 && decoded.pixel(0, 0).a == 0,
          "8x binary line decodes only stored ink");
    check(encode_offscreen(decoded) == encoded, "sparse binary line storage roundtrip");
    auto drawing = make_document(64, 64, 32, 200);
    drawing.dga = true;
    auto& layer = drawing.layers.front();
    layer.family = 0x14002000;
    layer.common.width = 3900;
    layer.common.height = 2000;
    layer.planes.clear();
    for (const auto family : {0x11210001u, 0x11220001u, 0x11240001u}) {
        auto child = make_plane(layer, family);
        check(child.raster->width == 31200 && child.raster->tiles.empty(), "8x line plane factory uses sparse storage");
        child.raster->tiles = decoded.tiles;
        layer.planes.push_back(std::move(child));
    }
    const auto reopened = decode_cel(encode_cel(drawing));
    for (const auto& plane : reopened.layers.front().planes)
        check(plane.raster->same_pixels(decoded),
              "native DGA reader preserves far-edge ink on all binary line plane aliases");
    Reader ordinary(encoded);
    const auto sparse = decode_offscreen(ordinary);
    check(sparse.tiles.size() == 1 && sparse.same_pixels(decoded),
          "ordinary decoding retains the single far-edge tile without allocating the full page");
    auto invalid = encoded;
    // Two section sizes and the version precede the big-endian width.
    std::fill_n(invalid.begin() + 10, 4, std::uint8_t{0xff});
    rejects([&] {
        Reader r(invalid);
        (void)decode_offscreen(r);
    });
}
void factories() {
    for (const auto& f : new_layer_families())
        for (int depth : {32, 64}) {
            auto l = layer(f.id, depth);
            auto d = make_document(16, 16);
            d.layers = {l};
            const auto decoded = decode_cel(encode_cel(d));
            check(decoded.layers[0].family == f.id, "factory family survives CEL");
            check(decoded.layers[0].planes[0].family == l.planes[0].family, "factory topology survives CEL");
            check(decoded.layers[0].current_plane == 0 && decoded.layers[0].planes[0].common.flags[2] == 1,
                  "factory active plane markers");
            if (f.id == 0x21200000)
                check(decode_vector_paint_archive(decoded.layers[0]).faces.empty(), "empty vector Paint graph decodes");
        }
    check(layer(0x40001000).planes[0].family == 0x40001008, "Frame creates Origin, not Camera");
    const auto selected = layer(0x10008000, 64);
    check(selected.common.depth == 1 && selected.common.opacity == 50 && selected.planes[0].raster->depth == 1 &&
              selected.planes[0].common.color == 0xffff00007fff0000ull,
          "native selection factory overrides depth and material");
    check(new_plane_families(layer(0x10000100)).empty(), "normal New Plane is gated");
    check(new_plane_families(layer(0x11000800)) == std::vector<std::uint32_t>{0x10000001},
          "paint New catalog differs from initializer");
    auto d = document(0x11000800);
    auto choices = new_layer_families(d.data);
    check(std::ranges::find(choices, 0x11001000) == choices.end(), "paint creation excludes sibling paint families");
}
void adjustment() {
    // Independent BE wrapper: contrast -7, brightness 13, opaque child/outer tails.
    const Bytes bytes{0, 0, 0, 1, 0, 0, 0, 9, 255, 255, 255, 249, 0, 0, 0, 13, 0xaa, 0xbb};
    auto a = decode_adjust_parameters(bytes);
    check(std::get<ContrastSettings>(a.settings) == ContrastSettings{-7, 13}, "native adjust scalar order");
    check(encode_adjust_parameters(a) == bytes, "adjust suffixes roundtrip");
    auto d = document(0x40000200);
    d.data.active_plane()->specific = bytes;
    auto next = a;
    next.settings = ContrastSettings{4, 20};
    check(d.set_adjust_parameters(0, 0, next, "adjust"), "adjust edits helper");
    d.data.active_plane()->common.name = ascii("later name");
    d.undo();
    check(d.data.active_plane()->specific == bytes && d.data.active_plane()->common.name == ascii("later name"),
          "adjust Undo owns payload only");
    d.redo();
    check(decode_adjust_parameters(d.data.active_plane()->specific).settings == next.settings, "adjust redo");
    const auto saved = encode_cel(d.data);
    auto reopened = decode_cel(saved);
    check(reopened.active_plane()->specific == d.data.active_plane()->specific, "edited adjust survives reopen");
    for (auto kind : {FilterKind::Level, FilterKind::ToneCurve}) {
        AdjustParameters p;
        p.kind = kind;
        p.settings = default_filter_settings(kind);
        check(decode_adjust_parameters(encode_adjust_parameters(p)).settings == p.settings,
              "Level/Tone semantic roundtrip");
    }
    rejects([&] { decode_adjust_parameters(Bytes{0, 0, 0, 4, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 5}); });
    check(!d.set_adjust_parameters(0, 0, next, "same"), "unchanged adjust does not add history");
    for (auto kind : {FilterKind::GaussianBlur, FilterKind::UnsharpMask, FilterKind::Hsv, FilterKind::ColorBalance,
                      FilterKind::Dust}) {
        AdjustParameters p;
        p.kind = kind;
        p.settings = default_filter_settings(kind);
        p.payload_suffix = {0xa1};
        p.wrapper_suffix = {0xb2};
        const auto encoded = encode_adjust_parameters(p);
        auto restored = decode_adjust_parameters(encoded);
        check(restored.kind == kind && restored.settings == p.settings && encode_adjust_parameters(restored) == encoded,
              "all parameterized native Adjust helpers retain scalar order and tails");
        auto doc = document(0x40000200);
        doc.data.active_plane()->specific = encoded;
        check(can_set_current_plane(doc.data), "loaded native Adjust helper admits Setting");
        if (kind == FilterKind::GaussianBlur)
            std::get<GaussianBlurSettings>(restored.settings).size_mm = 1.25;
        if (kind == FilterKind::UnsharpMask)
            std::get<UnsharpMaskSettings>(restored.settings).strength = 75;
        if (kind == FilterKind::Hsv)
            std::get<HsvSettings>(restored.settings).hue = 17.5;
        if (kind == FilterKind::ColorBalance)
            std::get<ColorBalanceSettings>(restored.settings).red = -12.5;
        if (kind == FilterKind::Dust)
            std::get<DustSettings>(restored.settings).size_mm = 1.25;
        check(doc.set_adjust_parameters(0, 0, restored, "loaded helper"), "loaded helper edit publishes history");
        const auto edited = doc.data.active_plane()->specific;
        doc.undo();
        check(doc.data.active_plane()->specific == encoded, "loaded helper Undo restores exact bytes");
        doc.redo();
        check(doc.data.active_plane()->specific == edited &&
                  decode_cel(encode_cel(doc.data)).active_plane()->specific == edited,
              "loaded helper Redo and CEL reopen retain edits");
    }
    for (auto kind : {8u, 16u, 32u, 64u, 128u, 256u}) {
        Writer w;
        w.u32(kind);
        w.section(Bytes{0xaa});
        w.u8(0xbb);
        const auto raw = w.data;
        auto p = decode_adjust_parameters(raw);
        check(p.parameterless_kind == kind && encode_adjust_parameters(p) == raw,
              "fixed Adjust helpers retain exact kind and skipped suffix");
        auto doc = document(0x40000200);
        doc.data.active_plane()->specific = raw;
        check(can_set_current_plane(doc.data) && !doc.set_adjust_parameters(0, 0, p, "fixed") && !doc.can_undo(),
              "fixed helper Setting succeeds without invented parameters or history");
    }
    rejects([&] { decode_adjust_parameters(Bytes{0, 0, 0x20, 0, 0, 0, 0, 0}); });
    rejects([&] { decode_adjust_parameters(Bytes{0, 0, 8, 0, 0, 0, 0, 0}); });
    const auto hex = [](std::string_view s) {
        Bytes out;
        for (std::size_t i = 0; i < s.size(); i += 2)
            out.push_back(std::uint8_t(std::stoul(std::string(s.substr(i, 2)), nullptr, 16)));
        return out;
    };
    const std::pair<const char*, FilterSettings> fixtures[]{
        {"000002000000000c3ff400000000000000000007", GaussianBlurSettings{1.25, 7, true}},
        {"000010000000000c000000050000000700000041", UnsharpMaskSettings{5, 7, 65}},
        {"00002000000000183ff80000000000004004000000000000c00c000000000000", HsvSettings{1.5, 2.5, -3.5}},
        {"000040000000001c3fe00000000000003ff8000000000000c00400000000000000000001",
         ColorBalanceSettings{0.5, 1.5, -2.5, 1}},
        {"0000800000000010000000023ff400000000000000000007", DustSettings{DustMode::ExactColor, 1.25, 7, true}}};
    for (const auto& [encoded, expected] : fixtures) {
        const auto bytes = hex(encoded);
        const auto parsed = decode_adjust_parameters(bytes);
        check(parsed.settings == expected && encode_adjust_parameters(parsed) == bytes,
              "literal big-endian Adjust fixture proves field order and IEEE64 values");
    }
    {
        auto doc = document(0x40000200);
        AdjustParameters p;
        p.kind = FilterKind::GaussianBlur;
        p.settings = GaussianBlurSettings{1.25, 7, true};
        doc.data.active_plane()->specific = encode_adjust_parameters(p);
        std::get<GaussianBlurSettings>(p.settings).use_millimeters = false;
        check(!doc.set_adjust_parameters(0, 0, p, "units") && !doc.can_undo(),
              "nonserialized unit preference alone creates no helper history");
        p.kind = FilterKind::Hsv;
        p.settings = HsvSettings{};
        rejects([&] { doc.set_adjust_parameters(0, 0, p, "wrong helper"); });
    }
}
void conversions() {
    auto d = document();
    const auto original = d.data.layers[0].common.runtime_identity;
    d.data.active_plane()->raster->set_pixel(3, 4, Pixel::rgba8(30, 50, 70));
    check(d.edit_layer_plane(LayerPlaneOperation::ConvertLayer, {0x11000800}, "convert"),
          "normal to binary conversion");
    check(d.data.layers.size() == 1 && d.data.layers[0].family == 0x11000800 &&
              d.data.layers[0].planes[1].raster->pixel(3, 4) == Pixel::rgba8(30, 50, 70) &&
              d.data.layers[0].planes[0].raster->tiles.empty(),
          "conversion payload belongs to line plane");
    const auto replacement = d.data.layers[0].common.runtime_identity;
    d.undo();
    check(d.data.layers[0].common.runtime_identity == original &&
              d.data.active_plane()->raster->pixel(3, 4) == Pixel::rgba8(30, 50, 70),
          "conversion undo preserves source identity");
    d.redo();
    check(d.data.layers[0].common.runtime_identity == replacement, "redo reuses replacement identity");
    auto& l = d.data.layers[0];
    l.current_plane = 1;
    l.planes[0].common.flags[2] = 0;
    l.planes[1].common.flags[2] = 1;
    d.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x10000001, {}, false}, "plane");
    check(d.data.layers[0].planes.size() == 3, "default role conversion forces keep source");
    check(d.data.active_plane()->family == 0x10000001 &&
              d.data.active_plane()->raster->pixel(3, 4) == Pixel::rgba8(30, 50, 70),
          "role to ordinary payload conversion");
    d.undo();
    check(d.data.layers[0].planes.size() == 2, "plane conversion undo");
    auto multi = document();
    multi.data.layers.push_back(layer(0x10000100));
    multi.data.layers[0].planes[0].raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
    multi.data.layers[1].planes[0].raster->set_pixel(1, 0, Pixel::rgba8(0, 0, 255));
    multi.edit_layer_plane(LayerPlaneOperation::ConvertLayer, {0x11001000}, "multi");
    check(multi.data.layers.size() == 1 && multi.data.layers[0].planes[1].raster->pixel(0, 0).r == 65535 &&
              multi.data.layers[0].planes[1].raster->pixel(1, 0).b == 65535,
          "all selected sources convert");
    multi.undo();
    check(multi.data.layers.size() == 2, "all source identities restored");
}
Layer vector_layer(int x) {
    auto l = layer(0x10000100);
    l.family = 0x22100000;
    l.common.x = x;
    l.runtime_vector_cache_extent = {0, 0, 16, 16};
    VectorLineArchive a;
    a.high_water = {1, -1, 0, 0, -1, 0};
    a.vertices = {{0, {16, 16, {0}}, {}}, {1, {128, 16, {0}}, {}}};
    a.subcurves = {{0, {0, 1, 72, 16, 0, {}}, {}}};
    VectorModelCurve m;
    m.subcurves = {0};
    m.flags = 3;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    a.models = {{0, m, {}}};
    a.models[0].value.scalars = {16, 16, 128, 16, 8, 8, 136, 24};
    VectorLine line;
    line.members = {{0, 1}};
    line.half_width_bits = std::bit_cast<std::uint32_t>(8.f);
    line.color = 0xffff000000000000ull;
    line.archived_bounds = {8, 8, 136, 24};
    a.lines = {{0, line, {}}};
    l.specific = encode_vector_line_archive(a);
    l.planes = {make_plane(l, 0x21210001)};
    Writer t, r, w;
    t.i32(2);
    t.i32(0);
    t.i32(1);
    t.i32(1);
    t.i32(0);
    r.i32(1);
    r.i32(0);
    w.section(t.data);
    w.section(r.data);
    l.planes[0].specific = w.data;
    l.planes[0].common.flags[2] = 1;
    return l;
}
void vector_copy() {
    for (int depth : {32, 64})
        for (unsigned family : {0x21210001u, 0x21220001u, 0x40000001u, 0x40000002u}) {
            auto data = make_document(16, 16, depth);
            if (family == 0x40000001)
                data = decode_cel(retas_test::vector_ruler_render_fixture(depth));
            else if (family == 0x40000002)
                data = decode_cel(retas_test::vector_shape_render_fixture(depth));
            else {
                data.layers = {vector_layer(0)};
                data.layers[0].common.depth = depth;
                data.layers[0].planes[0].family = family;
            }
            data.layers[0].common.runtime_operable = true;
            auto& source = data.layers[0].planes[0];
            source.common.name = ascii("source");
            source.common.opacity_mode = 4;
            source.common.field_14 = 17;
            source.suffix = {0x7f};
            const auto graph = data.layers[0].specific, wire = source.specific;
            const auto h = data.layers[0].runtime_vector_high_water;
            Document doc(data);
            check(doc.can_copy_current_plane() && doc.copy_current_plane("copy"),
                  "native vector Copy accepts Vert/Ruler/Shape");
            const auto& owner = doc.data.layers[0];
            const auto& clone = owner.planes.back();
            check(owner.planes.size() == data.layers[0].planes.size() + 1 &&
                      owner.current_plane == int(owner.planes.size() - 1),
                  "vector Copy selects appended fresh child");
            check(owner.specific == graph && owner.runtime_vector_high_water == h && owner.planes[0].specific == wire,
                  "vector Copy leaves all shared pools and source payload unchanged");
            check(clone.family == family && !clone.raster &&
                      clone.common.runtime_identity != source.common.runtime_identity &&
                      clone.common.opacity_mode == 1 && clone.common.field_14 == -1 && clone.suffix.empty(),
                  "vector Copy has fresh identity/mode/ordinal and constructor-only payload");
            auto expected_name = ascii("source");
            const auto suffix = encode_cp936("的拷贝");
            expected_name.insert(expected_name.end(), suffix.begin(), suffix.end());
            check(clone.common.name == expected_name, "vector Copy appends native name suffix");
            check(clone.specific.size() == (family == 0x40000001   ? 28u
                                            : family == 0x40000002 ? 48u
                                                                   : 20u),
                  "vector Copy exact empty constructor byte size");
            if (family == 0x40000001 || family == 0x40000002) {
                const auto refs = vector_extension_plane_references(clone);
                check(refs.vertices.empty() && refs.models.empty() && refs.regions.empty() && refs.lines.empty() &&
                          refs.faces.empty() && refs.gradations.empty() && refs.textures.empty() &&
                          refs.extensions.empty(),
                      "extension Copy does not clone any commands or geometry");
            } else
                check(vector_line_plane_references(clone).empty() && vector_line_plane_topology(clone).models.empty(),
                      "Vert Copy creates empty topology");
            const auto after = encode_cel(doc.data);
            check(encode_cel(decode_cel(after)) == after, "vector Copy persists and reopens");
            const auto identity = clone.common.runtime_identity;
            doc.undo();
            check(doc.data.layers[0].planes.size() == data.layers[0].planes.size() &&
                      doc.data.layers[0].specific == graph,
                  "vector Copy Undo removes only new shell");
            doc.redo();
            check(doc.data.layers[0].planes.back().common.runtime_identity == identity && encode_cel(doc.data) == after,
                  "vector Copy Redo restores the same shell identity");
            auto named = data;
            named.active_plane()->common.name.assign(256, 0x61);
            Document long_name(named);
            check(long_name.copy_current_plane("long name") && long_name.data.active_plane()->common.name.size() == 262,
                  "native vector Copy retains loaded names beyond new-dialog255-byte limit");
            const auto long_wire = encode_cel(long_name.data);
            check(encode_cel(decode_cel(long_wire)) == long_wire, "long vector Copy name persists and reopens");
            Document disabled(data);
            disabled.data.layers[0].common.runtime_operable = false;
            check(!disabled.can_copy_current_plane() && !disabled.copy_current_plane("blocked") && !disabled.can_undo(),
                  "inoperable native vector owner blocks public Copy");
            Document hidden(data);
            hidden.data.active_plane()->common.flags[0] = 1;
            hidden.data.active_plane()->common.flags[1] = 0;
            check(hidden.can_copy_current_plane() && hidden.copy_current_plane("hidden"),
                  "vector Copy query preserves hidden busy source admission");
        }
    auto d = document(0x21200000);
    for (unsigned family : {0x21110001u, 0x21120001u, 0x22100001u, 0x22100002u, 0x24100001u}) {
        d.data.active_plane()->family = family;
        check(!d.can_copy_current_plane(), "native Copy excludes Pure Paint and Border children");
    }
}
void merges() {
    auto d = document();
    auto extra = layer(0x10000100);
    extra.common.flags[1] = 0;
    extra.common.flags[2] = 0;
    extra.planes[0].raster->set_pixel(1, 2, Pixel::rgba8(0, 0, 255));
    d.data.layers.push_back(layer(0x40000200));
    d.data.layers.push_back(extra);
    const auto survivor = d.data.layers[0].common.runtime_identity, donor = d.data.layers[2].common.runtime_identity;
    d.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "merge");
    check(d.data.layers.size() == 2 && d.data.layers[0].planes[0].raster->pixel(1, 2).b == 65535,
          "nonadjacent hidden unselected layers merge structurally");
    d.data.layers[0].common.name = ascii("later");
    d.undo();
    check(d.data.layers.size() == 3 && d.data.layers[2].common.runtime_identity == donor &&
              d.data.layers[0].common.name == ascii("later"),
          "merge Undo restores donor and preserves survivor name");
    d.redo();
    check(d.data.layers[0].common.runtime_identity == survivor && d.data.layers[0].common.name == ascii("later"),
          "merge redo survivor identity");
    check(!d.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "noop"), "no duplicates no history");
    auto plane = document(0x18004000);
    plane.data.layers[0].planes.push_back(make_plane(plane.data.layers[0], 0x10000001));
    plane.data.layers[0].planes[1].raster->set_pixel(0, 1, Pixel::rgba8(5, 6, 7));
    plane.edit_layer_plane(LayerPlaneOperation::MergePlanes, {}, "planes");
    check(plane.data.layers[0].planes.size() == 1 &&
              plane.data.active_plane()->raster->pixel(0, 1) == Pixel::rgba8(5, 6, 7),
          "plane merge payload and topology");
    plane.undo();
    check(plane.data.layers[0].planes.size() == 2, "plane Undo shells");
    auto vector = document();
    vector.data.layers = {vector_layer(0), vector_layer(2)};
    vector.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "vector");
    const auto graph = decode_vector_line_archive(vector.data.layers[0]);
    check(graph.vertices.size() == 4 && graph.lines.size() == 2 && graph.models.size() == 2,
          "cross-owner merge remaps independent pools");
    check(vector_line_plane_topology(vector.data.layers[0].planes[1]).lines[0] != 0,
          "donor owner list points at remapped line");
    const auto persisted = decode_cel(encode_cel(vector.data));
    check(decode_vector_line_archive(persisted.layers[0]).lines.size() == 2, "merged vector graph persists");
    vector.edit_layer_plane(LayerPlaneOperation::MergePlanes, {}, "vector planes");
    check(vector.data.layers[0].planes.size() == 1 &&
              vector_line_plane_references(vector.data.layers[0].planes[0]).size() == 2,
          "same-owner vector list transfer");
    vector.undo();
    vector.undo();
    check(vector.data.layers.size() == 2, "vector compound undo restores owners");
    auto bad = document();
    bad.data.layers.push_back(layer(0x10000100));
    bad.data.layers[1].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(2);
    const auto before = bad.state_generation();
    rejects([&] { bad.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "bad"); });
    check(bad.data.layers.size() == 2 && !bad.can_undo() && bad.state_generation() == before, "failed merge atomic");
}
void regressions() {
    for (int depth : {32, 64}) {
        Raster target(1, 1, depth), source(1, 1, depth);
        target.set_pixel(0, 0, Pixel::rgba8(20, 30, 40, 50));
        source.set_pixel(0, 0, Pixel::rgba8(255, 255, 255, 128));
        stack_detail::merge_raster(target, source, 0, 0, 5, 4);
        check(target.pixel(0, 0) == Pixel::rgba8(20, 30, 40, 128), "source AlphaCopy overrides destination white-key");
    }
    auto d = document();
    auto donor = layer(0x10000100);
    donor.common.x = -10;
    donor.common.y = -7;
    donor.common.width = 100;
    donor.common.height = 90;
    auto& p = donor.planes[0];
    p.common.width = 100;
    p.common.height = 90;
    p.raster = Raster(100, 90);
    p.raster->set_pixel(99, 89, Pixel::rgba8(8, 9, 10));
    d.data.layers.push_back(donor);
    d.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "extent");
    const auto& merged = d.data.layers[0];
    check(merged.planes[0].raster->pixel(89 - merged.common.x, 82 - merged.common.y) == Pixel::rgba8(8, 9, 10),
          "negative origin union retains far source corner");
    d.undo();
    check(d.data.layers[1].planes[0].raster->pixel(99, 89) == Pixel::rgba8(8, 9, 10),
          "extent undo retains source corner");
    auto draw = layer(0x10000100);
    draw.family = 0x12000200;
    draw.planes = {make_plane(draw, 0x11210001)};
    draw.planes[0].common.flags[2] = 1;
    draw.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(draw.planes[0].raster->tile_bytes(), 0);
    (*draw.planes[0].raster->tiles[{0, 0}])[127 * 32 + 15] = 1;
    auto rd = make_document(16, 16);
    rd.layers = {draw};
    Document convert(rd);
    convert.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11220001}, "gray line");
    check(convert.data.active_plane()->raster->width == 128 && convert.data.active_plane()->raster->depth == 1 &&
              convert.data.active_plane()->raster->pixel(127, 127).a != 0,
          "8x line role conversion retains binary storage");
    Document merge(rd);
    draw.common.runtime_identity = next_element_identity();
    draw.common.x = 2;
    draw.planes[0].common.runtime_identity = next_element_identity();
    merge.data.layers.push_back(draw);
    merge.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "draw merge");
    const auto& last = merge.data.layers[0].planes.back();
    check(last.raster->width == merge.data.layers[0].common.width * 8 && last.common.width == last.raster->width,
          "8x merge retains plane geometry");
    check(last.raster->pixel(143, 127).a != 0, "8x merge scales owner translation");
    auto mixed = document(0x21200000);
    mixed.data.layers[0].planes.push_back(make_plane(mixed.data.layers[0], 0x10000001));
    auto other = layer(0x21200000);
    other.common.x = 2;
    other.runtime_vector_cache_extent = {0, 0, 16, 16};
    other.planes.push_back(make_plane(other, 0x10000001));
    other.planes.back().raster->set_pixel(15, 15, Pixel::rgba8(60, 70, 80));
    mixed.data.layers.push_back(other);
    mixed.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "mixed");
    check(mixed.data.layers[0].planes.back().raster->pixel(17, 15) == Pixel::rgba8(60, 70, 80),
          "vector owner merge retains raster companion at expanded extent");
    auto vector = document();
    vector.data.layers = {vector_layer(0)};
    vector.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11240001}, "detail");
    check(vector.data.active_plane()->raster && vector.data.active_plane()->raster->depth == 1 &&
              vector.data.active_plane()->raster->width == 128,
          "vector to DetailLine uses renderer then low-depth storage");
    auto keep = document(0x11000800);
    keep.edit_layer_plane(LayerPlaneOperation::ConvertLayer, {0x11001000, {}, true}, "paint");
    check(keep.data.layers.size() == 1, "paint to paint forces source removal");
    {
        Raster target(1, 1, 16), source(1, 1, 32);
        source.set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
        stack_detail::merge_raster(target, source, 0, 0, 1);
        check(target.tiles.at({0, 0})->at(0) == 255 && target.tiles.at({0, 0})->at(1) == 145,
              "mixed-depth merge writes weighted gray16");
    }
    for (bool keep_source : {false, true}) {
        auto paint = document(0x21200000);
        auto& owner = paint.data.layers[0];
        owner.planes[0].common.flags[2] = 0;
        owner.planes[1].common.flags[2] = 1;
        owner.current_plane = 1;
        paint.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x10000001, {}, keep_source},
                               "paint line to raster");
        check(paint.data.layers[0].planes.size() == (keep_source ? 3u : 2u),
              "vector to raster preserves requested keep-source choice");
    }
    auto hostile = document();
    auto large = layer(0x10000100);
    large.family = 0x12000200;
    large.planes = {make_plane(large, 0x11210001)};
    large.planes[0].raster->resolution = large.planes[0].common.resolution = std::numeric_limits<double>::max();
    hostile.data.layers = {large, large};
    rejects([&] { hostile.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "overflow"); });
    check(hostile.data.layers.size() == 2 && !hostile.can_undo(), "huge finite DPI ratio rejects atomically");
}

void paint_merges() {
    auto d = document(0x21200000);
    auto& l = d.data.layers[0];
    auto graph = decode_vector_paint_archive(l);
    VectorArchiveRegion region;
    region.outer.region = 0;
    region.faces = {0, 1};
    graph.regions = {{0, region, {}}};
    graph.face_high_water[1] = 0;
    graph.face_high_water[2] = 1;
    graph.faces = {{0, {0, 1, 0xffff00000000ffffull, 0}, {}}, {1, {0, 0x10001, 0xffffffff00000000ull, 0}, {}}};
    graph.border.regions = {0};
    l.specific = encode_vector_paint_archive(graph);
    auto lists = [](int face) {
        Writer w;
        w.i32(1);
        w.i32(face);
        w.i32(0);
        w.i32(0);
        return w.data;
    };
    l.planes[0].specific = lists(0);
    auto donor = make_plane(l, 0x22100001);
    donor.specific = lists(1);
    l.planes.push_back(donor);
    d.edit_layer_plane(LayerPlaneOperation::MergePlanes, {}, "paint merge");
    auto merged = decode_vector_paint_archive(d.data.layers[0]);
    check(merged.faces.size() == 1 && merged.faces[0].index == 1 && merged.faces[0].value.flags == 1 &&
              merged.regions[0].value.faces == std::vector<int>{1},
          "Paint plane merge removes old sink face on same Region and clears donor mark");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).faces.size() == 2,
          "Paint merge Undo restores removed face and donor shell");
    auto source = d.data.layers[0];
    source.common.runtime_identity = next_element_identity();
    for (auto& p : source.planes)
        p.common.runtime_identity = next_element_identity();
    d.data.layers.push_back(source);
    d.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "paint owners");
    merged = decode_vector_paint_archive(d.data.layers[0]);
    check(merged.faces.size() == 4 && merged.regions.size() == 2 && merged.border.regions.size() == 2,
          "Paint owner merge remaps regions/faces/Border together");
    check(decode_cel(encode_cel(d.data)).layers.size() == 1, "Paint merge CEL roundtrip");
    auto extensions = document();
    extensions.data.layers = {vector_layer(0), vector_layer(0)};
    auto a = decode_vector_line_archive(extensions.data.layers[1]);
    a.models[0].suffix = {1};
    extensions.data.layers[1].specific = encode_vector_line_archive(a);
    extensions.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "retained extension");
    const auto rebased = decode_vector_line_archive(extensions.data.layers[0]);
    check(rebased.models.size() == 2 && rebased.models.back().suffix == Bytes{1} &&
              rebased.models.back().value.line == rebased.lines.back().index,
          "known references rebase while skipped record extensions remain raw");
}

void native_completion() {
    auto d = document();
    d.data.dga = true;
    check(new_layer_families(d).size() == 9, "unnamed document mode is independent of DGA archive flag");
    d.path = "drawing.DGA";
    check(new_layer_families(d).size() == 6, "DGA path suppresses all Paint families");
    d.data.layers[0].family = 0x12000200;
    d.path = "drawing.cel";
    check(new_layer_families(d).size() == 9, "CEL permits Paint creation beside Draw");
    d.path = "drawing.png";
    check(new_layer_families(d).size() == 6, "external image with Draw suppresses Paint");
    auto draw = layer(0x10000100);
    for (auto family : {0x11210001u, 0x11220001u, 0x11240001u})
        check(make_plane(draw, family).common.opacity_mode == 1, "Draw line constructor retains ordinary mode");
    auto source = make_plane(draw, 0x10000001), sink = source;
    source.raster = Raster(8, 8, 32, 288);
    sink.raster = Raster(4, 4, 32, 144);
    auto a = draw.common, b = a;
    a.resolution = 288;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            source.raster->set_pixel(x, y, Pixel::rgba8(x < 4 ? 200 : 20, y < 4 ? 180 : 30, 40));
    stack_detail::transfer_raster(sink, b, source, a, false);
    check(sink.raster->pixel(0, 0) == Pixel::rgba8(200, 180, 40) &&
              sink.raster->pixel(3, 3) == Pixel::rgba8(20, 30, 40),
          "different owner and plane DPI uses native half-size transfer");
    {
        auto high = source, low = sink;
        high.raster = Raster(8, 8, 64, 288);
        low.raster = Raster(4, 4, 32, 144);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                high.raster->set_pixel(x, y, {0x8000, 0, 0, 65535});
        stack_detail::transfer_raster(low, b, high, a, false);
        check(low.raster->pixel(0, 0) == Pixel::rgba8(128, 0, 0),
              "mixed depth Half samples64 through the native high-byte Get32");
    }
    {
        Raster color(8, 8, 32);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                color.set_pixel(x, y, Pixel::rgba8(x % 2 ? 255 : 0, x % 2 ? 255 : 0, x % 2 ? 255 : 0));
        resolution_detail::Budget budget;
        const auto binary = resolution_detail::resample(color, {0, 0, 8, 8}, 4, 4, 144, budget, true, 1);
        check(binary.pixel(0, 0).a == 65535, "cross-depth Half averages RGBA before binary thresholding");
    }
    {
        Raster gray(8, 8, 8);
        gray.tiles[{0, 0}] = std::make_shared<Bytes>(gray.tile_bytes(), 128);
        resolution_detail::Budget budget;
        const auto color = resolution_detail::resample(gray, {0, 0, 8, 8}, 4, 4, 144, budget, true, 32);
        check(color.pixel(0, 0) == Pixel::rgba8(0, 0, 0, 128),
              "shortcut low source uses zero base tint with coverage alpha");
    }
    {
        Raster color(11, 11, 32);
        color.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
        resolution_detail::Budget budget;
        const auto high = resolution_detail::resample(color, {0, 0, 11, 11}, 7, 7, 144, budget, true, 64);
        check(high.tiles.empty(), "native general64 returns unchanged for a non64 source");
    }
    {
        Raster high(11, 11, 64);
        high.set_pixel(0, 0, {65535, 0, 0, 65535});
        resolution_detail::Budget budget;
        const auto low = resolution_detail::resample(high, {0, 0, 11, 11}, 7, 7, 144, budget, true, 32);
        check(low.pixel(0, 0) == Pixel::rgba8(11, 0, 0, 0),
              "native general non64 preserves the source64 empty-slot output initializer");
    }
    {
        Raster bits(12, 16, 1);
        bits.tiles[{0, 0}] = std::make_shared<Bytes>(bits.tile_bytes(), 0);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 12; ++x)
                if ((x + y) % 2)
                    (*bits.tiles[{0, 0}])[y * 32 + x / 8] |= std::uint8_t(1u << (7 - x % 8));
        resolution_detail::Budget a, b;
        const auto majority = resolution_detail::resample(bits, {0, 0, 12, 16}, 8, 8, 144, a, true, 1, true);
        const auto area = resolution_detail::resample(bits, {0, 0, 12, 16}, 8, 8, 144, b, true, 1, false);
        check(!majority.pixel(0, 0).a && !area.pixel(0, 0).a,
              "binary mode0 majority and native area rounding both keep exact half ties clear");
    }
    {
        Raster color(12, 12, 32);
        for (int y = 0; y < 12; ++y)
            for (int x = 0; x < 12; ++x) {
                const int c = x % 2 ? 128 : 126;
                color.set_pixel(x, y, Pixel::rgba8(c, c, c));
            }
        resolution_detail::Budget budget;
        const auto bits = resolution_detail::resample(color, {0, 0, 12, 12}, 8, 8, 144, budget, true, 1, true);
        check(bits.pixel(1, 0).a == 65535,
              "binary mode0 averages source colors in integer buckets before thresholding");
    }
    {
        Raster bits(12, 16, 1);
        bits.tiles[{0, 0}] = std::make_shared<Bytes>(bits.tile_bytes(), 0);
        for (int y = 0; y < 16; ++y)
            for (int x = 2; x < 12; x += 3)
                (*bits.tiles[{0, 0}])[y * 32 + x / 8] |= std::uint8_t(1u << (7 - x % 8));
        resolution_detail::Budget a, b;
        const auto majority = resolution_detail::resample(bits, {0, 0, 12, 16}, 8, 8, 144, a, true, 1, true);
        const auto area = resolution_detail::resample(bits, {0, 0, 12, 16}, 8, 8, 144, b, true, 1, false);
        check(!majority.pixel(1, 0).a && area.pixel(1, 0).a == 65535,
              "binary mode0 integer buckets differ from mode1 fractional area weights");
    }
    source.raster = Raster(16, 16, 32, 144);
    sink.raster = Raster(16, 16, 32, 144);
    a.resolution = 144;
    source.common.opacity_mode = 5;
    source.raster->set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
    stack_detail::transfer_raster(sink, b, source, a, true);
    check(!sink.raster->pixel(1, 1).a, "Convert white-key comes from source mode");
    stack_detail::transfer_raster(sink, b, source, a, false);
    check(sink.raster->pixel(1, 1).a == 65535, "Merge Same white-key comes from destination mode");
    auto vector = document();
    vector.data.layers = {vector_layer(2), vector_layer(3)};
    auto& other = vector.data.layers[1];
    other.common.resolution = 288;
    other.planes[0].common.resolution = 4608;
    vector.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "mixed vector DPI");
    auto graph = decode_vector_line_archive(vector.data.layers[0]);
    check(graph.vertices.back().value.x == 112 && vector.data.layers[0].planes.back().common.resolution == 4608,
          "vector merge retains cloned plane DPI and native origin matrix");
    vector.undo();
    check(vector.data.layers.size() == 2 && vector.data.layers[1].planes[0].common.resolution == 4608,
          "mixed DPI vector Undo restores owner");
    auto companions = document();
    companions.data.layers = {vector_layer(0)};
    auto& l = companions.data.layers[0];
    l.common.opacity = 25;
    l.planes.push_back(make_plane(l, 0x11240001));
    companions.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11240001}, "native converter");
    check(companions.data.active_plane()->raster->pixel(32, 8).a != 0,
          "vector conversion uses destination geometry despite display-ineligible opacity and raster sibling");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster destination(1, 1, depth), white(1, 1, 32);
        white.set_pixel(0, 0, Pixel::rgba8(255, 255, 255));
        stack_detail::merge_raster(destination, white, 0, 0, 1, 4);
        check(destination.pixel(0, 0).a == 65535, "AlphaCopy dispatches each native destination depth");
    }
    {
        Raster low(1, 1, 8), out(1, 1, 32);
        low.tiles[{0, 0}] = std::make_shared<Bytes>(low.tile_bytes(), 255);
        stack_detail::merge_raster(out, low, 0, 0, 1);
        check(!out.pixel(0, 0).a, "ordinary low source uses CommonCopy3 zero tint");
    }
    for (int depth : {16, 24}) {
        Raster source(1, 1, 32), target(1, 1, depth);
        source.set_pixel(0, 0, Pixel::rgba8(17, 34, 51, 0));
        stack_detail::merge_raster(target, source, 0, 0, 1);
        check(target.tiles.contains({0, 0}), "low destination copy retains transparent source backing");
        const auto& bytes = *target.tiles.at({0, 0});
        check(depth == 24 ? bytes[0] == 51 && bytes[1] == 34 && bytes[2] == 17 : bytes[0] == 0 && bytes[1] == 36,
              "low destination setters retain hidden RGB or gray even with zero alpha");
    }
    {
        Raster gray(1, 1, 8), rgb(1, 1, 24);
        gray.tiles[{0, 0}] = std::make_shared<Bytes>(gray.tile_bytes(), 128);
        stack_detail::merge_raster(rgb, gray, 0, 0, 1);
        check(rgb.pixel(0, 0) == Pixel::rgba8(127, 127, 127), "Copy's eight-to24-bit branch uses inverted gray");
    }
    for (int depth : {8, 16, 24}) {
        Raster source(768, 1, depth), target(768, 1, depth);
        for (int x : {0, 2})
            source.tiles[{x, 0}] = std::make_shared<Bytes>(source.tile_bytes(), 0);
        target.tiles[{1, 0}] = std::make_shared<Bytes>(target.tile_bytes(), 0);
        (*target.tiles[{1, 0}])[0] = 1;
        stack_detail::merge_raster(target, source, 0, 0, 1);
        check(depth == 8    ? target.tiles.at({1, 0})->at(0) == 2
              : depth == 24 ? target.pixel(256, 0) == Pixel::rgba8(255, 255, 255)
                            : target.tiles.at({1, 0})->at(0) == 1 && target.tiles.at({1, 0})->at(1) == 0,
              "low-depth three-stage copy processes sparse holes inside the source extent");
    }
    {
        Raster source(768, 512, 16), target(768, 512, 16);
        for (int x : {0, 2})
            source.tiles[{x, 0}] = std::make_shared<Bytes>(source.tile_bytes(), 0);
        target.tiles[{1, 0}] = std::make_shared<Bytes>(target.tile_bytes(), 0);
        (*target.tiles[{1, 0}])[0] = 255;
        (*target.tiles[{1, 0}])[1] = 20;
        stack_detail::merge_raster(target, source, 0, 0, 1);
        check(target.tiles.at({1, 0})->at(0) == 255 && target.tiles.at({1, 0})->at(1) == 20,
              "partial source extent bypasses CopyAll and retains the forced-copy transparent-white hole");
    }
    {
        Raster source(1, 1, 16), target(2, 1, 16);
        target.tiles[{0, 0}] = std::make_shared<Bytes>(target.tile_bytes(), 0);
        for (int x = 0; x < 2; ++x) {
            (*target.tiles[{0, 0}])[2 * x] = 255;
            (*target.tiles[{0, 0}])[2 * x + 1] = 20;
        }
        stack_detail::merge_raster(target, source, 0, 0, 1, 1, true);
        const auto& bytes = *target.tiles.at({0, 0});
        check(bytes[1] == 20 && bytes[3] == 0,
              "full conversion distinguishes an in-bounds missing cursor from clipped source geometry");
    }
    {
        auto doc = document(0x11000800);
        auto& l = doc.data.layers[0];
        l.common.depth = 8;
        l.planes = {make_plane(l, 0x10000001), make_plane(l, 0x10000001)};
        for (auto& p : l.planes)
            p.common.flags[2] = 1;
        l.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(l.planes[0].raster->tile_bytes(), 0);
        (*l.planes[0].raster->tiles[{0, 0}])[0] = 1;
        doc.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x10000001}, "empty source materializer");
        check(doc.data.active_plane()->raster->tiles.at({0, 0})->at(0) == 2,
              "Convert processes a fully sparse source across the full materialization request");
        doc.undo();
        check(doc.data.layers[0].planes.size() == 2 && doc.data.layers[0].planes[1].raster->tiles.empty(),
              "empty source conversion Undo restores sparse donor");
    }
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster source(255, 1, depth), target(512, 1, 32);
        source.tiles[{0, 0}] = std::make_shared<Bytes>(source.tile_bytes(), 0);
        stack_detail::merge_raster(target, source, 1, 0, 1);
        check(target.tiles.contains({0, 0}) && target.tiles.contains({1, 0}) == (depth <= 8),
              "CommonCopy3 only advances the low-source cursor beyond its final pixel");
    }
    for (int count : {31, 32, 64}) {
        auto source = vector_layer(0);
        source.family = 0x12000200;
        source.specific.clear();
        source.planes = {make_plane(source, 0x11210001)};
        auto& p = source.planes[0];
        p.common.flags[4] = 1;
        p.common.color = 0xffff333322221111ull;
        p.common.flags[2] = 1;
        p.raster->tiles[{0, 0}] = std::make_shared<Bytes>(p.raster->tile_bytes(), 0);
        for (int n = 0; n < count; ++n)
            (*p.raster->tiles[{0, 0}])[(8 + n / 8) * 32 + 1] |= std::uint8_t(1u << (7 - n % 8));
        auto line = document();
        line.data.layers = {source};
        line.edit_layer_plane(LayerPlaneOperation::ConvertLayer, {0x10000100}, "line threshold");
        const auto actual = line.data.active_plane()->raster->pixel(1, 1);
        check(count < 32 ? !actual.a : actual == Pixel::rgba8(17, 34, 51),
              "eightfold line conversion preserves placement, threshold127 and fixed tint");
    }
    {
        Raster source(2, 2, 32);
        source.set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
        source.set_pixel(1, 1, Pixel::rgba8(9, 8, 7));
        resolution_detail::Budget budget;
        const auto output = resolution_detail::resample(source, {0, 0, 2, 2}, 2, 2, 144, budget, true);
        check(output.pixel(1, 1) == Pixel::rgba8(1, 2, 3),
              "ChangeResolution2 checks approximate Double before identity");
    }
    {
        auto clear = document();
        clear.data.layers = {vector_layer(0), vector_layer(0)};
        clear.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "prepare two owners");
        auto graph = decode_vector_line_archive(clear.data.layers[0]);
        graph.lines.back().value.color = 0;
        clear.data.layers[0].specific = encode_vector_line_archive(graph);
        for (auto& p : clear.data.layers[0].planes)
            p.common.flags[2] = 1;
        clear.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11240001}, "direct clear");
        check(!clear.data.active_plane()->raster->pixel(32, 8).a,
              "direct binary converter lets later transparent lines clear prior bits");
    }
    {
        auto cache = document();
        cache.data.layers = {vector_layer(0)};
        cache.data.layers[0].runtime_vector_cache_extent = {};
        PreviewScene scene(cache.data);
        scene.publish_vector_cache_extents(cache.data);
        check(cache.data.layers[0].runtime_vector_cache_extent.width > 0,
              "published native preview supplies vector shadow block extent");
    }
    {
        auto sparse = document();
        auto far = layer(0x10000100);
        far.common.x = 1000;
        sparse.data.layers.push_back(far);
        sparse.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "empty extent");
        check(sparse.data.layers[0].common.width == 16, "absent source blocks do not expand a merge survivor");
    }
    {
        auto thin = document();
        thin.data.layers = {vector_layer(0)};
        auto graph = decode_vector_line_archive(thin.data.layers[0]);
        graph.lines[0].value.half_width_bits = std::bit_cast<std::uint32_t>(0.1f);
        graph.lines[0].value.color = 1ull << 48;
        thin.data.layers[0].specific = encode_vector_line_archive(graph);
        thin.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11240001}, "minimum width");
        check(thin.data.active_plane()->raster->pixel(32, 4).a != 0,
              "direct binary conversion enforces raw9.6 minimum and honors nonzero alpha WORD below one byte");
    }
    {
        auto curved = document();
        curved.data.layers = {vector_layer(0)};
        auto graph = decode_vector_line_archive(curved.data.layers[0]);
        graph.models[0].value.flags = 2;
        graph.subcurves[0].value.control_y = 128;
        graph.models[0].value.scalars = {16, 16, 128, 72, 8, 8, 136, 80};
        graph.lines[0].value.archived_bounds = {8, 8, 136, 80};
        curved.data.layers[0].specific = encode_vector_line_archive(graph);
        curved.edit_layer_plane(LayerPlaneOperation::ConvertPlane, {0x11240001}, "quadratic converter");
        check(curved.data.active_plane()->raster->pixel(36, 36).a &&
                  !curved.data.active_plane()->raster->pixel(36, 8).a,
              "direct binary affine converter samples the bowed quadratic rather than its endpoint chord");
    }
    {
        auto from = layer(0x10000100);
        from.common.resolution = 288;
        from.common.x = from.common.y = 2;
        auto line = make_plane(from, 0x11210001);
        line.raster->tiles[{0, 0}] = std::make_shared<Bytes>(line.raster->tile_bytes(), 0);
        for (int y = 16; y < 32; ++y)
            for (int x = 16; x < 32; ++x)
                (*line.raster->tiles[{0, 0}])[y * 32 + x / 8] |= std::uint8_t(1u << (7 - x % 8));
        auto to = layer(0x10000100);
        to.common.x = to.common.y = 1;
        auto target = make_plane(to, 0x10000001);
        target.raster = Raster(8, 8, 32, 144);
        stack_detail::transfer_raster(target, to.common, line, from.common, true);
        check(target.raster->pixel(1, 1).a == 65535 && !target.raster->pixel(3, 3).a,
              "line materialization combines mixed owner DPI with nonzero origin before eightfold thresholding");
    }
    {
        auto doc = document();
        auto target = layer(0x10000100), donor = target;
        target.family = donor.family = 0x12000200;
        target.common.resolution = 288;
        target.planes = {make_plane(target, 0x11210001)};
        donor.planes = {make_plane(donor, 0x11210001)};
        donor.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(donor.planes[0].raster->tile_bytes(), 255);
        doc.data.layers = {target, donor};
        doc.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "mixed-DPI Draw merge");
        check(doc.data.layers[0].planes.back().raster->resolution / doc.data.layers[0].common.resolution == 4,
              "Draw merge preserves a non-eightfold cloned child DPI");
        doc.edit_layer_plane(LayerPlaneOperation::ConvertLayer, {0x10000100}, "merged Draw conversion");
        const auto& pixels = *doc.data.active_plane()->raster;
        check(pixels.pixel(7, 7).a == 65535 && !pixels.pixel(8, 8).a,
              "merged fourfold child uses actual cursor geometry and fixed eight-by-eight scan");
        doc.undo();
        check(doc.data.layers[0].family == 0x12000200 && doc.data.layers[0].planes.size() == 2,
              "non-eightfold conversion Undo restores merged child graph");
    }
    {
        auto owner = layer(0x10000100);
        owner.common.width = 65;
        owner.common.height = 2;
        auto line = make_plane(owner, 0x11210001), target = make_plane(owner, 0x10000001);
        line.raster = Raster(260, 8, 1, owner.common.resolution * 4);
        line.raster->tiles[{1, 0}] = std::make_shared<Bytes>(line.raster->tile_bytes(), 0);
        for (int y = 0; y < 8; ++y)
            (*line.raster->tiles[{1, 0}])[y * 32] = 0xf0;
        stack_detail::transfer_raster(target, owner.common, line, owner.common, true);
        check(!target.raster->pixel(32, 0).a,
              "native line scan discards a source block remainder shorter than eight bits");
    }
    {
        auto owner = layer(0x10000100);
        owner.common.width = 512;
        owner.common.height = 2;
        auto line = make_plane(owner, 0x11210001), target = make_plane(owner, 0x10000001);
        line.raster = Raster(8192, 32, 1, owner.common.resolution * 16);
        line.raster->tiles[{15, 0}] = std::make_shared<Bytes>(line.raster->tile_bytes(), 0);
        for (int y = 0; y < 8; ++y)
            for (int x = 16; x < 32; ++x)
                (*line.raster->tiles[{15, 0}])[y * 32 + x] = 255;
        stack_detail::transfer_raster(target, owner.common, line, owner.common, true);
        check(target.raster->pixel(0, 1).a == 65535 && !target.raster->pixel(256, 0).a,
              "non-eightfold line scan preserves raw cursor row aliasing within its physical tile");
    }
}
void saved_history() {
    const auto path =
        std::filesystem::temp_directory_path() /
        ("retas-stack-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".cel");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } cleanup{path};
    auto d = document();
    auto donor = layer(0x10000100);
    donor.planes[0].raster->set_pixel(2, 3, Pixel::rgba8(21, 42, 63));
    d.data.layers.push_back(donor);
    d.edit_layer_plane(LayerPlaneOperation::MergeLayers, {}, "merge and save");
    d.save(path);
    check(!d.modified() && decode_cel(read_file(path)).layers.size() == 1, "Document save installs merged clean graph");
    d.undo();
    check(d.modified() && d.data.layers.size() == 2, "Undo after save restores source and is dirty");
    d.redo();
    check(d.data.layers.size() == 1 && d.data.active_plane()->raster->pixel(2, 3) == Pixel::rgba8(21, 42, 63),
          "Redo after save restores merged content");
}

}  // namespace
int main() {
    try {
        sparse_binary_line();
        factories();
        adjustment();
        conversions();
        vector_copy();
        merges();
        regressions();
        paint_merges();
        native_completion();
        saved_history();
        std::cout << checks << " layer/plane checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << " after " << checks << " checks\n";
        return 1;
    }
}
