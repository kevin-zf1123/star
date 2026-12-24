#include "support.hpp"
#include "../../src/studio/media/spider.hpp"
#include "../../src/studio/drawing_planes.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/archive.hpp"
#include "retas/png.hpp"
#include "retas/studio/session.hpp"
#include <algorithm>
#include <iostream>
#include <chrono>
#include <set>

using namespace retas;
using namespace retas::studio;
namespace {
using namespace media;
void binary() {
    constexpr int tile = Raster::tile_side;
    for (auto family : {0x12000200u, 0x14002000u}) {
        auto d = make_document(tile, tile);
        d.dga = true;
        auto& layer = d.layers.at(0);
        layer.family = family;
        layer.common.depth = 1;
        layer.planes = {make_plane(layer, 0x11210001),
                        make_plane(layer, 0x11220001, ascii("blue"), 0xffffeeee00000000ull)};
        layer.current_plane = 0;
        layer.appearance.effects.nodes.push_back(fx::make(fx::Op::Invert));
        auto& image = *layer.planes[0].raster;
        require(line_bitmap_scale(layer, layer.planes[0]) == 8, "not a fine native line plane");
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                auto block = std::make_shared<Bytes>(tile * tile / 8, 0);
                block->front() = 0x80;
                block->back() = 1;
                block->at(37) = std::uint8_t(y * 8 + x);
                image.tiles[{x, y}] = block;
            }
        auto file = encode_spider(d);
        require(file.logical_tiles == 2 * 64 && file.stored_tiles == 64,
                "8x must use 64 same-sized tiles and retain sparsity");
        auto next = decode_spider(file.bytes);
        auto& l = next.drawing.layers[0];
        require(l.family == family && l.appearance.effects == layer.appearance.effects &&
                    l.planes[1].raster->tiles.empty() && line_bitmap_scale(l, l.planes[1]) == 8 &&
                    l.planes[0].raster->same_pixels(image),
                "lost binary line data");
        require(l.planes[0].raster->tile_bytes() == 8192 && image.pixel(255, 255).a && image.pixel(256, 256).a &&
                    !image.pixel(254, 255).a,
                "incorrect 1 bit coverage or addressing");
        auto& cell = l.planes[0].raster->tiles.at({3, 5});
        cell = std::make_shared<Bytes>(*cell);
        cell->at(9) ^= 1;
        auto written = encode_spider(next.drawing, next.info, &next.file);
        require(written.reused_tiles == 63, "unrelated tiles were recompressed");
        auto fresh = decode_spider(written.bytes);
        require(fresh.drawing.active_plane()->raster->same_pixels(*l.planes[0].raster), "stale COW stream after edit");
        auto legacy = decode_cel(encode_cel(fresh.drawing));
        require(legacy.active_plane()->raster->same_pixels(*l.planes[0].raster),
                "native DGA interchange lost binary ink");
    }
}
void painting() {
    auto d = make_document(521, 270, 32, 300);
    auto& art = d.layers[0];
    auto& raster = *d.active_plane()->raster;
    for (auto i : {0, 255, 256, 257, 518}) {
        raster.set_pixel(i, 131, Pixel::rgba8(147, 71, 52, 189));
        raster.set_pixel(i, 269, Pixel::rgba8(247, 70, 53, 81));
    }
    d.groups.push_back({11, 0, 0, "group"});
    d.groups.front().label = 0x8931ee;
    art.appearance.group = 11;
    art.appearance.mask = std::make_shared<const Raster>(521, 270, 8, 300);
    art.appearance.mask_inverted = true;
    art.appearance.effects.nodes.push_back(fx::make(fx::Op::Curve));
    art.planes[0].label = 0x17f288;
    d.layers.push_back(make_layer(d.base, {}));
    d.layers[1].appearance.effects = {{fx::make(fx::Op::HSL), fx::make(fx::Op::Gaussian)}, true};
    d.layers[1].appearance.effects.nodes.front().p[0] = 111;
    SpiderInfo info;
    info.frames = AnimationPaper{};
    info.frames->margins = {12, 18, 42, 54};
    info.paper = ClipPaper{"Blue", {0, 789, 9345}, 143, false};
    info.work_time_ms = 8971564;
    info.light.emplace().opacity = 52;
    SpiderFile extensions;
    extensions.extensions[132] = ascii("optional application data");
    auto data = encode_spider(d, info, &extensions);
    auto next = decode_spider(data.bytes);
    auto& drawing = next.drawing;
    require(next.info.frames == info.frames && next.info.paper == info.paper &&
                next.info.work_time_ms == info.work_time_ms && next.info.light && next.info.light->opacity == 52 &&
                next.file.extensions == extensions.extensions,
            "paper, time, light table or extension changed");
    require(drawing.groups == d.groups && drawing.layers[1].appearance.effects == d.layers[1].appearance.effects &&
                drawing.layers[0].appearance.effects == d.layers[0].appearance.effects &&
                drawing.layers[0].appearance.mask && drawing.layers[0].appearance.mask_inverted &&
                drawing.layers[0].planes[0].label == 0x17f288 &&
                drawing.active_plane()->raster->same_pixels(*d.active_plane()->raster),
            "layer tree or graph binding changed");
    require(drawing.layers[0].common.runtime_identity != d.layers[0].common.runtime_identity,
            "process-local id was reused");
    auto again = encode_spider(drawing, next.info, &next.file);
    require(*again.bytes == *data.bytes && again.reused_tiles == 6, "save was not deterministic");
    for (std::size_t pos : std::array<std::size_t, 5>{0, 43, 64, 129, data.bytes->size() - 16}) {
        auto invalid = std::make_shared<Bytes>(*data.bytes);
        (*invalid)[pos] ^= 63;
        refused([&] { (void)decode_spider(invalid); }, "damaged section or directory accepted");
    }
    auto short_file = std::make_shared<Bytes>(*data.bytes);
    short_file->pop_back();
    refused([&] { (void)decode_spider(short_file); }, "truncated archive");
    std::stop_source cancelled;
    cancelled.request_stop();
    refused([&] { (void)encode_spider(d, info, nullptr, cancelled.get_token()); }, "cancelled encode");
    refused([&] { (void)decode_spider(data.bytes, cancelled.get_token()); }, "cancelled decode");
}
void project_io(const fs::path& dir) {
    auto path = dir / "Study.spider";
    auto index_path = dir / "Index.spider";
    SpiderInfo hints;
    auto thumb = std::make_shared<Thumbnail>();
    thumb->width = 71;
    thumb->height = 63;
    thumb->rgba.assign(71u * 63 * 4, 233);
    hints.thumbnail = thumb;
    auto body = make_document(512, 512);
    body.active_plane()->raster->set_pixel(21, 24, Pixel::rgba8(102, 4, 61));
    write_file_atomic(index_path, *encode_spider(body, hints).bytes);
    auto hint = read_spider_thumbnail(index_path);
    require(hint && hint->width == 71 && hint->height == 63 && hint->rgba == thumb->rgba,
            "thumbnail not selectively readable");
    auto edit = read_spider(index_path);
    require(edit.info.thumbnail && edit.info.thumbnail->rgba == thumb->rgba &&
                edit.drawing.active_plane()->raster->pixel(21, 24) == Pixel::rgba8(102, 4, 61),
            "hint replaced editable pixels");
    auto bare = dir / "Uncached.spider";
    write_file_atomic(bare, *encode_spider(body, {}, &edit.file).bytes);
    require(!read_spider_thumbnail(bare), "changed drawing retained a stale preview");
    CutSpec cut;
    cut.width = 315;
    cut.height = 240;
    cut.vector = false;
    auto p = Project::create_single(cut);
    p.add_work_time(17561);
    auto paint = [](Project& p, int x) {
        p.active().document->transact("Edit", [x](auto& data) {
            data.active_plane()->raster->set_pixel(x, 7, Pixel::rgba8(67, 85, 189));
            data.active_plane()->pixels_changed = true;
            data.layers[0].appearance.effects.nodes = {fx::make(fx::Op::Invert)};
        });
    };
    paint(p, 6);
    auto save = p.publish_spider(path, true);
    paint(p, 7);
    p.finish_cut(save.get());
    auto r = Project::open(path);
    require(r.active().name == "Study.spider" && r.active().name == p.active().name, "standalone drawing title");
    require(p.spider_file() && p.modified() && p.source_path() == path && r.spider_file() && !r.modified() &&
                r.work_time_ms() == 17561 && !r.active().document->data.active_plane()->raster->pixel(7, 7).a &&
                p.active().document->can_undo(),
            "background publication marked a later revision clean");
    p.finish_cut(p.publish_spider(path, true).get());
    require(!p.modified(), "saved revision stayed dirty");
    paint(p, 8);
    auto session = dir / "recover.msgpack";
    auto crash = SessionArchive::save(p, {}, session, false).get();
    auto resumed = SessionArchive::read(session);
    require(crash.recovered && resumed.project.spider_file() && resumed.project.modified() &&
                resumed.project.drawings().size() == 1 &&
                resumed.project.active().document->data.active_plane()->raster->pixel(8, 7).a &&
                resumed.project.active().document->data.layers[0].appearance.effects.active(),
            "local recovery lost Spider edits or filters");
    auto autosave = SessionArchive::save(resumed.project, {}, session, true).get();
    require(autosave.package && autosave.package->spider && autosave.error.empty(), "background write failed");
    resumed.project.finish_cut(std::move(*autosave.package));
    auto checkpoint = SessionArchive::read(session);
    require(!checkpoint.project.modified() && checkpoint.project.spider_file() &&
                checkpoint.project.drawings().size() == 1,
            "successful checkpoint did not reopen the saved Spider file");
    auto saved = Project::open(path);
    require(saved.active().document->data.active_plane()->raster->pixel(8, 7).a, "autosave lost a stroke");
    paint(p, 10);
    refused([&] { (void)p.publish_spider(path, true).get(); }, "silently overwrote a changed Spider file");
    auto backup = dir / "Copy.spider";
    (void)p.publish_spider(backup, false).get();
    require(p.modified() && p.source_path() == path && Project::open(backup).editable(),
            "separate export rebound working file");
    const auto png = dir / "Source.png";
    auto src = make_document(193, 171);
    auto original = encode_png(*src.active_plane()->raster);
    write_file_atomic(png, original);
    auto photo = Project::open(png);
    paint(photo, 70);
    auto target = photo.picture_target();
    require(target == fs::canonical(dir) / "Source.spider", "bitmap companion path");
    photo.finish_cut(photo.publish_spider(target, true).get());
    require(photo.spider_file() && photo.import_origin().empty() && read_file(png) == original,
            "non-destructive save changed the source");
}
void vectors() {
    CutSpec spec;
    spec.width = 231;
    spec.height = 149;
    spec.vector = true;
    auto source = Project::create_cut(spec).active().document->data;
    source.layers[0].appearance.effects.nodes = {fx::make(fx::Op::Levels)};
    auto file = encode_spider(source);
    auto next = decode_spider(file.bytes);
    auto& l = next.drawing.layers[0];
    require(l.specific == source.layers[0].specific && l.family == source.layers[0].family &&
                l.planes.size() == source.layers[0].planes.size(),
            "vector geometry changed");
    require(encode_cel(source) == encode_cel(next.drawing), "vector round-trip changed native projection");
}
}  // namespace
int main() try {
    Temporary dir;
    binary();
    painting();
    vectors();
    project_io(dir.path);
    std::cout << "Spider blocks, layers, masks, graphs and two 8x line families OK\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
