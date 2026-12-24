#include "support.hpp"
#include "retas/effect_stack.hpp"
#include "retas/studio/project.hpp"
#include "../../src/studio/media/clip.hpp"
#include "../../src/studio/media/spider.hpp"
#include "../../src/studio/project/mask_links.hpp"
#include "../../src/document/layer_groups.hpp"
#include "../../src/canvas/effect_render.hpp"
#include "../../src/io/cel/render_input.hpp"
#include "../../src/io/cel/attached_effects.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/archive.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <thread>

using namespace retas;
using namespace retas::studio;
using namespace retas::fx;
namespace {
std::vector<Word> pattern(Grid g) {
    std::vector<Word> result(g.count());
    for (int y = 0; y < g.height; ++y)
        for (int x = 0; x < g.width; ++x)
            result[y * g.width + x] = ((17u * x + 7 * y) & 255) | (((x + 11 * y) & 255) << 8) |
                                      (((3 * x + y) & 255) << 16) | ((x < 13 ? unsigned(y * 13) : 255u) << 24);
    return result;
}
void operations() {
    const Grid grid{71, 47};
    auto src = pattern(grid);
    Host a, b;
    std::vector<Word> dst(src.size()), ref(src.size());
    std::set<std::string_view> names;
    for (auto& def : catalog()) {
        auto n = make(def.op);
        for (unsigned j = 0; j < def.count; ++j)
            change(n, j, def.fields[j].initial + 2 * def.fields[j].step);
        n.opacity = .9f;
        Stack stack{{n}};
        auto bytes = encode_graph(stack, 13);
        require(names.insert(def.key).second && decode_graph(bytes, 13) == stack, "operation graph round trip");
        refused([&] { (void)decode_graph(bytes, 4); }, "graph accepted a different source");
        bytes.pop_back();
        refused([&] { (void)decode_graph(bytes, 13); }, "truncated operation graph");
        auto original = src;
        a.run(grid, stack, src, dst);
        b.run(grid, stack, src, ref);
        if (ref != dst || src != original)
            throw std::runtime_error("unstable filter " + std::string(def.key));
        stack.nodes[0].enabled = false;
        a.run(grid, stack, src, ref);
        require(src == ref, "disabled filter changed pixels");
    }
    auto first = make(Op::Brightness);
    first.p[0] = 10;
    auto invert = make(Op::Invert);
    Stack stack{{first, invert}};
    a.run(grid, stack, src, dst, 11);
    for (std::size_t i = 0; i < src.size(); ++i) {
        auto u = src[i], v = dst[i];
        require((u >> 24) == (v >> 24), "tone filter changed alpha");
        for (int k = 0; k < 3; ++k) {
            auto channel = (u >> (8 * k)) & 255;
            auto expected = 255 - std::min(255u, channel + 26);
            require(((v >> (8 * k)) & 255) == expected, "top-to-bottom filter order");
        }
    }
    stack.nodes.back().opacity = .5;
    a.run(grid, stack, src, dst, 11);
    b.run(grid, stack, src, ref);
    require(dst == ref && a.reused() == 1 && a.bytes() >= grid.count() * 4, "unchanged prefix was stale or discarded");
    std::ranges::reverse(stack.nodes);
    a.run(grid, stack, src, dst, 11);
    b.run(grid, stack, src, ref);
    require(dst == ref && !a.reused(), "reordered graph reused the wrong prefix");
    auto pixel = src[0] = 0xffff8040;
    a.run(grid, stack, src, dst, 12);
    require(!a.reused() && dst[0] != pixel, "source revision did not invalidate the cache");
    // A masked multi-pass node must retain its unfiltered source through
    // the final coverage mix, including an in-place request.
    auto blur = make(Op::Gaussian);
    blur.mask = std::make_shared<const Raster>(grid.width, grid.height, 8);
    auto in_place = src;
    a.run(grid, Stack{{blur}}, in_place, in_place);
    require(in_place == src, "empty mask lost the input while blurring in place");
    auto bad = make(Op::Gaussian);
    bad.p[0] = std::numeric_limits<float>::quiet_NaN();
    refused([&] { a.run(grid, Stack{{bad}}, src, dst); }, "non-finite blur radius");
    std::stop_source cancelled;
    cancelled.request_stop();
    refused([&] { a.run(grid, stack, src, dst, 9, cancelled.get_token()); }, "cancelled effects published");
    std::cout << names.size() << " CPU operations and workflow snapshots verified\n";
}
void source_upload() {
    constexpr int width = 1377, height = 1009;
    auto data = make_document(width, height);
    auto& layer = data.layers.front();
    layer.common.x = -17;
    layer.common.y = 29;
    auto& raster = *data.active_plane()->raster;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width;) {
            if (x == 512) {
                x += Raster::tile_side;
                continue;
            }
            auto run = raster.writable_row8(x, y);
            for (int j = 0; j < run.count; ++j, ++x) {
                run.r[j] = std::uint8_t(x);
                run.g[j] = std::uint8_t(y);
                run.b[j] = std::uint8_t(x + y);
                run.a[j] = std::uint8_t(13 * x + 37 * y);
            }
        }
    }
    // Exercise native BGRA and editable planar storage in the same frame.
    auto& tile = raster.tiles.at({1, 0});
    tile = std::make_shared<Bytes>(*tile.native_block());
    PreviewScene scene(data);
    const auto image = scene.render_layers({0, 0, width, height});
    for (int y = 0; y < height; y += 71) {
        const auto band = scene.render_layers({0, y, width, std::min(71, height - y)});
        require(std::equal(band.pixels().begin(), band.pixels().end(), image.pixels().begin() + y * width),
                "strip and whole layer preparation differ");
    }
    std::vector<Word> words(image.pixels().size());
    std::vector<std::uint8_t> bytes(4 * words.size());
    canvas::effect_input(image, words);
    canvas::effect_rgba(image, bytes);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const int u = x + 17, v = y - 29;
            PreviewPixel expected;
            if (v >= 0 && u < width && (u < 512 || u >= 768))
                expected = preview_behind(
                    {}, {std::uint8_t(u), std::uint8_t(v), std::uint8_t(u + v), std::uint8_t(13 * u + 37 * v)});
            const auto i = y * width + x;
            require(image.pixels()[i] == expected, "offset or missing source tile changed");
            for (int c = 0; c < 4; ++c)
                require(bytes[4 * i + c] == std::uint8_t(words[i] >> (c * 8)), "GPU and CPU source differ");
        }
    refused([&] { canvas::effect_rgba(image, std::span(bytes).subspan(1)); }, "invalid upload length");
    std::stop_source cancel;
    cancel.request_stop();
    refused([&] { canvas::effect_rgba(image, bytes, cancel.get_token()); }, "cancelled upload was published");
}
void projection() {
    auto d = make_document(840, 480);
    d.active_plane()->raster->set_pixel(151, 311, Pixel::rgba8(132, 17, 55));
    d.layers.front().appearance.effects.nodes.push_back(make(Op::Gaussian));
    PreviewScene scene(d);
    auto small = scene.render_layers({150, 312, 6, 14});
    auto whole = scene.render_layers({0, 0, 840, 480});
    require(whole.pixel(151, 312).a > 0, "blur failed to reach its neighboring strip");
    for (int y = 312; y < 326; ++y)
        for (int x = 150; x < 156; ++x)
            require(small.pixel(x, y) == whole.pixel(x, y), "filter seam at the edge of a dirty rectangle");
    auto image = make_document(62, 37);
    image.active_plane()->raster->set_pixel(4, 6, Pixel::rgba8(16, 33, 65));
    image.layers.push_back(make_layer(image.base, {}));
    auto& s = image.layers.back().appearance.effects;
    s = {{make(Op::Invert)}, true};
    auto one = [&] { return PreviewScene(image).render_layers({4, 6, 1, 1}).pixel(4, 6); };
    require(one() == PreviewPixel{239, 222, 190, 255}, "adjustment layer did not filter its backing");
    image.layers.back().common.opacity = 50;
    auto mixed = one();
    require(mixed.r == 128 && mixed.g == 128 && mixed.b == 128, "adjustment opacity incorrect");
    image.layers.back().common.flags[1] = 0;
    require(one() == PreviewPixel{16, 33, 65, 255}, "hidden adjustment changed the composite");
    image.layers.back().common.flags[1] = 1;
    image.layers.back().appearance.mask = std::make_shared<const Raster>(62, 37, 8, 144);
    require(one() == PreviewPixel{16, 33, 65, 255}, "masked-out adjustment changed the composite");
}
void folder_filters(const fs::path& dir) {
    auto d = make_document(91, 67);
    auto point = Pixel::rgba8(20, 35, 40);
    d.layers[0].common.name = ascii("Source");
    d.layers[0].appearance.source_id = 315;
    d.layers[0].appearance.group = 100;
    d.layers[0].planes[0].raster->set_pixel(14, 27, Pixel::rgba8(255, 255, 255));
    auto& subject = d.layers.emplace_back(make_layer(d.base, {}));
    subject.common.name = ascii("Ink");
    subject.planes.front().raster->set_pixel(14, 27, point);
    subject.planes.front().raster->set_pixel(17, 26, point);
    subject.appearance.group = 201;
    LayerGroup matte;
    matte.id = 100;
    matte.name = "Source mask";
    LayerGroup group;
    group.id = 201;
    group.name = "Details";
    group.gap = 1;
    auto coverage = std::make_shared<Raster>(91, 67, 8, d.base.dpi);
    auto bytes = std::make_shared<Bytes>(coverage->tile_bytes(), 0);
    (*bytes)[27 * Raster::tile_side + 14] = 255;
    coverage->tiles[{0, 0}] = bytes;
    auto& fg = group.effects.nodes.emplace_back(make(Op::Invert));
    fg.mask = coverage;
    fg.mask_source = MaskSource{MaskSource::Kind::Layer, MaskSource::Channel::Alpha, 315};
    auto& local = subject.appearance.effects.nodes.emplace_back(make(Op::Brightness));
    local.mask = coverage;
    local.mask_source = MaskSource{MaskSource::Kind::Group, MaskSource::Channel::Alpha, 100};
    local.mask_inverted = true;
    d.groups = {matte, group};
    folders::rebuild_effects(d);
    auto check = [&](const DocumentData& q) {
        require(q.groups.size() == 2 && q.layers.size() == 2, "lost folder filter owner");
        auto& a = q.layers[1].appearance;
        auto& root = q.layers[0].appearance;
        auto it = std::ranges::find(q.groups, a.group, &LayerGroup::id);
        require(it != q.groups.end() && it->effects.nodes.size() == 1 && a.effects.nodes.size() == 1, "lost graph");
        auto& n = it->effects.nodes[0];
        auto& m = a.effects.nodes[0];
        require(m.mask && n.mask && m.mask->same_pixels(*coverage) && n.mask->same_pixels(*coverage) &&
                    m.mask_inverted && m.mask_source && m.mask_source->id == root.group && n.mask_source &&
                    n.mask_source->id == root.source_id && root.source_id,
                "mask lost source identity");
        auto view = PreviewScene(q).render_layers({10, 20, 40, 20});
        require(view.pixel(14, 27) == PreviewPixel{235, 220, 215, 255} &&
                    view.pixel(17, 26) == PreviewPixel{20, 35, 40, 255},
                "folder or individual effect mask changed");
    };
    check(d);
    check(decode_cel(encode_cel(d)));
    check(media::decode_spider(media::encode_spider(d).bytes).drawing);
    check(decode_render_input(encode_render_input(d)));
    const auto path = dir / "Folders.clip";
    ImportedAnimation book;
    book.still = d;
    write_file_atomic(path, media::encode_clip(book, {65001}));
    auto p = Project::open(path);
    check(p.active().document->data);
    require(!prepare_masks(p, {}).get().missing, "reopened reference is unresolved");
    p.finish_cut(p.publish_clip(path, ScoreBank::Derived, true).get());
    auto again = Project::open(path);
    check(again.active().document->data);
    const auto delivery = dir / "Rasters.clip";
    (void)again.publish_clip(delivery, ScoreBank::Derived, false).get();
    auto baked = Project::open(delivery);
    auto& data = baked.active().document->data;
    require(!fx::attached(data) && data.layers.size() == 2 && data.layers.back().family == 0x10000100,
            "CLIP export retained live filters or removed unrelated layers");
    auto final = PreviewScene(data).render_layers({10, 20, 40, 20});
    require(final.pixel(14, 27) == PreviewPixel{235, 220, 215, 255} &&
                final.pixel(17, 26) == PreviewPixel{20, 35, 40, 255},
            "CLIP export rendered the stack twice or lost coverage");
    check(again.active().document->data);
}
void persistence(const fs::path& dir) {
    auto d = make_document(177, 141);
    d.trailing = ascii("opaque-tail");
    auto original = Pixel::rgba8(83, 117, 19);
    d.active_plane()->raster->set_pixel(45, 77, original);
    const auto base = encode_cel(d);
    Stack graph{{make(Op::Invert), make(Op::Gradient)}};
    auto& f = d.layers[0].appearance.effects;
    f = graph;
    auto check = [&](const DocumentData& restored) {
        require(restored.layers[0].appearance.effects == graph, "lost attached graph");
        require(restored.layers[0].planes[0].raster->pixel(45, 77) == original,
                "filter was baked into original pixels");
    };
    auto raw = encode_cel(d);
    require(raw.size() > base.size() && std::ranges::equal(std::span(raw).first(base.size()), base),
            "CEL native color and preview streams changed");
    auto cel = decode_cel(raw);
    check(cel);
    require(cel.trailing == d.trailing && encode_cel(cel) == raw, "repeated save nested an effects footer");
    check(decode_render_input(encode_render_input(d)));
    auto invalid = raw;
    invalid[base.size() + 5] ^= 1;
    refused([&] { (void)decode_cel(invalid); }, "corrupt filter extension");
    const auto path = dir / "Filters.clip";
    ImportedAnimation book;
    book.still = d;
    write_file_atomic(path, media::encode_clip(book, {65001}));
    auto shot = Project::open(path);
    auto& doc = *shot.active().document;
    check(doc.data);
    graph.nodes.pop_back();
    doc.transact("Remove one filter", [&](auto& data) { data.layers.front().appearance.effects = graph; });
    shot.finish_cut(shot.publish_clip(path, ScoreBank::Derived, true).get());
    auto updated = Project::open(path);
    check(updated.active().document->data);
    const auto view = PreviewScene(updated.active().document->data).render_layers({45, 77, 1, 1});
    require(view.pixel(45, 77) == PreviewPixel{172, 138, 236, 255}, "filtered native image is wrong");
    for (auto mode : {media::ClipView::Subview, media::ClipView::Thumbnail}) {
        auto layer = media::read_clip_image(path, mode);
        const auto at = 4 * (77 * 177 + 45);
        require(layer.native && layer.native->rgba.at(at) == 172 && layer.native->rgba.at(at + 1) == 138 &&
                    layer.native->rgba.at(at + 2) == 236,
                "reference viewer ignored saved filter");
    }
    updated.active().document->transact("Remove all filters",
                                        [](auto& data) { data.layers[0].appearance.effects = {}; });
    updated.finish_cut(updated.publish_clip(path, ScoreBank::Derived, true).get());
    auto plain = Project::open(path);
    require(!fx::attached(plain.active().document->data), "clearing the stack left a live graph");
    CutSpec spec;
    spec.width = 81;
    spec.height = 55;
    auto vector = Project::create_cut(spec);
    auto drawing = vector.active().document->data;
    auto native = encode_cel(drawing);
    drawing.layers[0].appearance.effects = graph;
    auto v = encode_cel(drawing);
    require(std::ranges::equal(std::span(v).first(native.size()), native) &&
                decode_cel(v).layers[0].appearance.effects == graph,
            "DGA stack changed the native geometry or preview");
}
}  // namespace
int main() try {
    Temporary dir;
    operations();
    source_upload();
    projection();
    persistence(dir.path);
    folder_filters(dir.path);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
