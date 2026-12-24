#include "finish_export.hpp"
#include "support.hpp"
#include "../project/files.hpp"
#include "retas/cel_folder.hpp"
#include "retas/retas_resources.hpp"
#include "retas/tga.hpp"
#include "retas/tsf.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/studio/color.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/layer_plane.hpp"
#include <algorithm>
#include <array>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto derived = ScoreBank::Derived;
Project sample(bool vector) {
    CutSpec spec;
    spec.name = "Shot";
    spec.width = 132;
    spec.height = 80;
    spec.frames = 24;
    spec.fps = 24;
    spec.drawings = 2;
    spec.hold = 3;
    spec.tracks = 6;
    spec.vector = vector;
    auto p = Project::create_cut(spec);
    if (vector) {
        const std::array<VectorBrushStrokeSample, 3> pts{{{{10, 20}, 1}, {{31, 38}, 1}, {{111, 54}, 1}}};
        require(p.stroke(p.key(p.active_id()), {}, pack_ink(0), pts), "vector input");
    } else {
        auto& plane = *p.active().document->data.active_plane();
        plane.pixels_changed = true;
        plane.raster->set_pixel(1, 1, Pixel::rgba8(36, 105, 165, 128));
    }
    return p;
}
void check_preview(const fs::path& root) {
    CutSpec spec;
    spec.width = 1281;
    spec.height = 731;
    spec.frames = 8;
    spec.drawings = 1;
    spec.hold = 1;
    spec.vector = true;
    auto p = Project::create_cut(spec);
    auto& data = p.active().document->data;
    const auto primary = std::size_t(data.layers[0].current_plane);
    auto& planes = data.layers[0].planes;
    const auto trace = std::size_t(std::ranges::find(planes, 0x21220001u, &Plane::family) - planes.begin());
    require(trace < planes.size(), "trace ink");
    auto stroke = [&](std::size_t plane, double y, double slope, unsigned color) {
        p.select_plane(0, plane);
        std::vector<VectorBrushStrokeSample> points;
        for (int x = 120; x <= 420; x += 6)
            points.push_back({{double(x), y + (x - 120) * slope}, 1});
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 3;
        require(p.stroke(p.key(p.active_id()), pen, pack_ink(0), points), "preview crossing stroke");
        auto& layer = data.layers[0];
        auto& child = layer.planes[plane];
        set_vector_layer_line_colors(layer, vector_line_plane_references(child), pack_ink(0xff0000));
        child.common.color = pack_ink(color);
    };
    stroke(primary, 200, .25, 0);
    stroke(trace, 275, -.25, 0x0000ff);
    const auto wire = data.layers[0].specific;
    finish::Sample source{data, p.encoding(), false};
    auto check = [&](const finish::Page& page) {
        const auto image = page->at_scale(3);
        require(image->width == 1281 && image->height == 731 && page->at_scale(.25)->width < 400,
                "zoomed preview used a thumbnail, or missing reduced levels");
        const auto& bytes = image->rgba;
        unsigned blue{}, black{}, soft{};
        for (std::size_t i = 0; i < bytes.size(); i += 4) {
            require(bytes[i] <= bytes[i + 2], "preview used the red ink on an archived stroke");
            blue += bytes[i + 2] > bytes[i] + 128;
            black += !bytes[i] && !bytes[i + 1] && !bytes[i + 2];
            soft += bytes[i + 1] > 0 && bytes[i + 1] < 255;
        }
        require(blue > 200 && black > 200, "missing plane ink at a crossing");
        return soft;
    };
    finish::Options options;
    auto& style = options.style[2];
    const auto first = finish::preview(source, style, {});
    require(first.before && first.after && first.error.empty(), "binary preview failed");
    require(check(first.before) > 0 && check(first.after) == 0, "binary mode or original coverage");
    style.vector_level = 220;
    auto wide = finish::preview(source, style, {});
    require(wide.before == first.before && wide.after->levels[0]->rgba != first.after->levels[0]->rgba,
            "line width changed the original or did not refresh output");
    style.vectors = finish::VectorMode::Raster;
    auto smooth = finish::preview(source, style, {});
    require(smooth.before == first.before && check(smooth.after) > 0, "antialiasing ignored");
    style.binary_raster = false;
    auto other = finish::preview(source, style, {});
    require(other.after->levels[0]->rgba == smooth.after->levels[0]->rgba,
            "bitmap settings changed a pure vector plane");
    finish::Progress progress;
    finish::Plan::capture(p, options).write(root, progress);
    auto saved = decode_tga(read_file(root / "A/A0001.tga"));
    const auto& bytes = smooth.after->levels[0]->rgba;
    for (int y = 190; y < 285; ++y)
        for (int x = 100; x < 450; ++x) {
            auto at = (std::size_t(y) * saved.width + x) * 4;
            require(saved.pixel(x, y) == Pixel::rgba8(bytes[at], bytes[at + 1], bytes[at + 2]),
                    "exported ink did not match the displayed result");
        }
    style.vectors = finish::VectorMode::Vector;
    auto kept = finish::preview(source, style, {});
    if (!kept.after)
        throw std::runtime_error("vector preview: " + kept.error);
    check(kept.after);
    for (const auto& page : {kept.before, kept.after}) {
        require(bool(page->vectors), "retained vectors did not reach display renderer");
        auto view = finish::draw_region({page->vectors, {105, 185, 192, 104}, 4}, {});
        require(view && view->width == 768 && view->height == 416, "high resolution viewport size");
        unsigned blue{}, black{};
        for (std::size_t n = 0; n < view->rgba.size(); n += 4) {
            const auto* px = view->rgba.data() + n;
            blue += px[2] > px[0] + 64;
            black += !px[0] && !px[1] && !px[2];
            require(px[0] <= px[2], "redraw reintroduced archived stroke colors");
        }
        require(blue > 1000 && black > 1000, "zoomed region missed a translated line");
    }
    auto prepared = finish::prepare_preview(source, style, {});
    auto cel = decode_cel(encode_cel(prepared));
    require(cel.layers.at(0).family == 0x21200000 && cel.layers[0].planes.size() == 3 &&
                !vector_line_plane_references(cel.layers[0].planes[2]).empty(),
            "lost editable trace plane");
    require(data.layers[0].specific == wire && source.drawing.layers[0].specific == wire,
            "preview modified the drawing");
}
void bitmap_preview() {
    auto p = sample(false);
    auto& data = p.active().document->data;
    auto& owner = data.layers.front();
    owner.family = 0x12000200;
    owner.common.depth = 1;
    owner.common.x = 4;
    owner.common.y = 3;
    owner.planes = {make_plane(owner, 0x11210001, ascii("Red"), pack_ink(0xff0000))};
    auto& raster = *owner.planes[0].raster;
    auto& tile = raster.tiles[{1, 0}];
    tile = std::make_shared<Bytes>(raster.tile_bytes(), 0);
    for (int y = 0; y < 4; ++y)
        (*tile)[y * 32 + 3] = 255;
    data.base.lengths[6].value = 3;
    data.base.lengths[7].value = 2;
    finish::Sample source{data, p.encoding(), false};
    finish::Style style;
    auto color = [&](int x, int y) {
        auto pair = finish::preview(source, style, {});
        if (!pair.after)
            throw std::runtime_error(pair.error);
        auto& image = pair.after->levels[0];
        auto at = image->rgba.data() + 4 * (y * image->width + x);
        return Pixel::rgba8(at[0], at[1], at[2]);
    };
    const auto white = Pixel::rgba8(255, 255, 255);
    style.raster_level = 127;
    require(color(36, 1) == white, "bitmap threshold admitted less than half coverage");
    style.raster_level = 128;
    require(color(36, 1) == Pixel::rgba8(255, 0, 0), "bitmap threshold tie or cropped placement");
    style.raster_level = 255;
    require(color(37, 1) == white, "blank bitmap became ink at maximum width");
    style.binary_raster = false;
    auto smooth = color(36, 1);
    require(smooth.r == 65535 && smooth.g > 0 && smooth.g < 65535 && smooth.b == smooth.g,
            "smooth bitmap lost coverage");
    style.vectors = finish::VectorMode::Raster;
    require(color(36, 1) == smooth, "vector mode affected bitmap ink");
}
void check_names(const fs::path& path) {
    auto p = sample(true);
    const auto base = p.active_id();
    const std::array<std::string, 6> names{"A", "Bup", "Empty", "B", "A_go_a", "A_go"};
    for (std::size_t i = 1; i < names.size(); ++i) {
        p.sheet()->rename_layer(i, ascii(names[i]));
        if (i == 2)
            continue;
        const auto id = p.add_drawing(derived, i, i, "1", true);
        const std::array<VectorBrushStrokeSample, 2> pts{{{{10., double(i) * 10}, 1}, {{100., double(i) * 10}, 1}}};
        require(p.stroke(p.key(id), {}, pack_ink(0), pts), "independent strokes");
    }
    set_exposure(*p.sheet(), derived, 0, 7, {Mark::Blank, {}}, p.encoding());
    set_exposure(*p.sheet(), derived, 0, 9, {Mark::Drawing, "1"}, p.encoding());
    const auto sheet = encode_score(p.sheet()->data());
    const auto version = p.key(base);
    finish::Options options;
    options.sheet_images = true;
    options.style[2].change_main = true;
    options.style[2].main_color = 0x0442ab;
    auto plan = finish::Plan::capture(p, options);
    finish::Progress progress;
    auto result = std::move(plan).write(path, progress);
    require(result.core && result.pictures == 6 && result.pages && progress.done == 6, "incomplete cut export");
    require(!fs::exists(path / "Empty") && read_file(path / "Shot.sxf") == sheet && p.key(base) == version,
            "empty slot, score or current stroke changed");
    const auto tsf = decode_tsf(read_file(path / "Shot.tsf"));
    require(tsf.main.width == 132 && tsf.main.height == 80 && tsf.main.fps == 24 && tsf.main.source_count == 24 &&
                tsf.pages.size() == 7 && tsf.items.size() == 7,
            "timing header");
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto& page = tsf.pages.at(i + 1);
        auto& item = tsf.items.at(page.words0[1]);
        require(item.name == ascii(names[i]) && page.name == item.name, "track shifted in material table");
        if (i == 2) {
            require(item.children.empty(), "empty track borrows a different asset");
            continue;
        }
        auto expected = names[i] + "0001.tga";
        require(item.path == ascii(names[i]) && item.children.front().name == ascii(expected) &&
                    fs::is_regular_file(path / names[i] / expected),
                "source group/file mislinked");
        require(page.cells.at(i).exposure == 1, "first exposed frame failed to link");
        if (i) {
            auto cel = decode_tga(read_file(path / names[i] / expected));
            const auto has_line = [&](int y) {
                for (int x = 0; x < cel.width; ++x)
                    if (cel.pixel(x, y) == Pixel::rgba8(4, 66, 171))
                        return true;
                return false;
            };
            require(has_line(int(i) * 10) && !has_line(int(i) * 10 + 10), "wrong track image or ink");
        }
    }
    auto& frames = tsf.pages[1].cells;
    require(frames[2].exposure == 1 && frames[3].exposure == 2 && !frames[8].exposure && frames[12].exposure == 1,
            "TGA holds and blank exposures");
    auto bytes = read_file(path / "A/A0001.tga");
    const auto image = decode_tga(bytes);
    require(bytes[2] == 10 && bytes[16] == 24 && image.width == 132 && image.height == 80, "TGA RLE defaults");
    require(decode_retas_resource_archive(bytes).has_value(), "mainline plate missing");
    bool ink = false;
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x) {
            auto color = image.pixel(x, y);
            if (color == Pixel::rgba8(255, 255, 255))
                continue;
            require(color == Pixel::rgba8(4, 66, 171), "non-binary trace or main ink replacement");
            ink = true;
        }
    require(ink, "empty TGA");
    auto q = Project::open(path);
    require(q.resolve(derived, 4, 4).has_value() && q.resolve(derived, 5, 5).has_value() &&
                q.resolve(derived, 4, 4) != q.resolve(derived, 5, 5),
            "reopened exported tracks alias");
    refused([&] { finish::Plan::capture(p, options).write(path, progress); }, "overwrote delivery");
    require(read_file(path / "A/A0001.tga") == bytes, "changed existing image");
    finish::Progress cancel;
    cancel.stop.request_stop();
    refused([&] { finish::Plan::capture(p, options).write(path / "cancelled", cancel); }, "ignored cancellation");
    require(!fs::exists(path / "cancelled"), "published incomplete output");
}
void authored_stage(const fs::path& root) {
    auto p = sample(false);
    p.add_drawing(derived, 1, 0, "1", true);
    p.add_drawing(derived, 2, 1, "1", true);
    const auto original = encode_score(p.sheet()->data());
    TimelineStage timeline;
    StageNode row;
    row.title = "C";
    row.row = 2;
    row.look.opacity = 40;
    row.look.mode = PreviewReferenceMode::Monotone;
    row.look.tint = 0x7090bb;
    const auto c = timeline.add(row);
    row.title = "B";
    row.row = 1;
    row.look = {};
    row.look.visible = false;
    timeline.add(row);
    row.title = "A";
    row.row = 0;
    row.look = {};
    const auto a = timeline.add(row);
    const auto camera = timeline.group(std::array{c, a}, "Camera", 102, 58);
    timeline.find(camera)->value(StageAxis::Angle, 4, 9., true);
    p.set_stage(std::move(timeline));
    finish::Options options;
    options.enabled = true;
    auto captured = finish::Plan::capture(p, options);
    require(captured.films.size() == 3, "visible-only delivery included a closed eye");
    finish::Progress progress;
    std::move(captured).write(root, progress);
    require(read_file(root / "Shot.sxf") == original && encode_score(p.sheet()->data()) == original,
            "finished cut mutated source exposures or stored stage data in the Xsheet");
    const auto tsf = decode_tsf(read_file(root / "Shot.tsf"));
    require(tsf.pages.at(1).name == ascii("C") && tsf.pages.at(2).name == ascii("A") &&
                tsf.pages[1].cells[1].exposure == 1 && !fs::exists(root / "B"),
            "finished cut lost authored order or cel binding");
    auto q = Project::open(root);
    const auto* lane = q.stage().track(derived, 2);
    require(lane && lane->look.opacity == 40 && lane->look.tint == 0x7090bb &&
                lane->look.mode == PreviewReferenceMode::Monotone && q.stage().path(lane->id) == "Camera" &&
                q.stage().find(lane->parent)->motion[StageAxis::Angle].at(4) == 9. &&
                q.stage().track(derived, 1)->look.visible == false && q.resolve(derived, 2, 1),
            "delivered cut lost camera membership, motion, visibility or track appearance");
}
void check_alpha(const fs::path& root) {
    auto p = sample(false);
    finish::Options options;
    options.white = false;
    options.compressed = false;
    options.core_sheet = false;
    finish::Progress progress;
    auto plan = finish::Plan::capture(p, options);
    p.active().document->data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
    auto path = root / "rgba";
    auto result = std::move(plan).write(path, progress);
    auto b = read_file(path / "A/A0001.tga");
    auto image = decode_tga(b);
    require(b[16] == 32 && b[2] == 2 && (b[17] & 15) == 8 && image.pixel(1, 1) == Pixel::rgba8(36, 105, 165, 128) &&
                image.pixel(0, 0).a == 0 && !result.core && !fs::exists(path / "Shot.tsf"),
            "straight TGA or independent snapshot");
    auto& base = p.active().document->data.base;
    base.lengths[6] = {3, 0, base.dpi};
    base.lengths[7] = {4, 0, base.dpi};
    auto trimmed = finish::prepare(p.active().document->data, {}, false, p.encoding(), {});
    require(trimmed.base.width() == 129 && trimmed.base.height() == 76, "crop paper margins");
    auto full = finish::prepare(p.active().document->data, {}, true, p.encoding(), {});
    require(full.base.width() == 132 && full.base.height() == 80, "preserve margins");
}
void check_export_names(const fs::path& root) {
    auto p = sample(true);
    auto timing = encode_score(p.sheet()->data());
    auto original = p.active().name;
    std::set<fs::path> core;
    auto files = finish::Plan::output_paths(p, {}, core);
    require(files.size() == 2 && files.front() == "A/A0001.tga" && core.size() == 2, "export preview selection");
    ExportNames names;
    names.rules.match = "A";
    names.rules.text = "Cr_";
    names.rules.numbers = RenameRules::Numbers::Offset;
    names.rules.start = "4";
    auto preview = names.preview(files, p.encoding(), core);
    require(preview.ready() && preview.rows.front().name == "A/Cr_0005.tga" &&
                preview.rows.back().name == "A/Cr_0006.tga",
            "export replacement and offset");
    names.individual[files[1]] = "cr_0005";
    require(names.preview(files, p.encoding(), core).conflicts == 2, "case-insensitive filename conflict");
    names.individual[files[1]] = "Alt05";
    require(names.preview(files, p.encoding(), core).conflicts == 2, "ambiguous TSF exposure");
    names.individual[files[1]] = "../move";
    require(names.preview(files, p.encoding()).conflicts == 1, "manual name escaped the output folder");
    names.individual[files[1]] = "Detail";
    require(names.preview(files, p.encoding(), core).conflicts == 1 && names.preview(files, p.encoding()).ready(),
            "blank Core number permitted or arbitrary standalone filename rejected");
    names.individual[files[1]] = "Detail0100";
    finish::Progress progress;
    auto result = finish::Plan::capture(p, {}, names).write(root, progress);
    auto tsf = decode_tsf(read_file(root / "Shot.tsf"));
    const auto& cells = tsf.pages.at(1).cells;
    require(result.pictures == 2 && cells.at(0).exposure == 5 && cells.at(3).exposure == 100 &&
                tsf.items.at(1).children.at(1).name == ascii("Detail0100.tga") &&
                fs::is_regular_file(root / "A/Cr_0005.tga") && fs::is_regular_file(root / "A/Detail0100.tga"),
            "custom filenames lost Core links");
    auto q = Project::open(root);
    require(q.resolve(derived, 0, 3) && q.drawing(*q.resolve(derived, 0, 3)).number == "2" &&
                q.drawing(*q.resolve(derived, 0, 3)).name == "Detail0100.tga" && p.active().name == original &&
                read_file(root / "Shot.sxf") == timing,
            "export renamed a source cel or changed the original exposure");
}
void check_fraction(const fs::path& root) {
    auto p = sample(true);
    auto extra = p.add_drawing(derived, 0, 9, "5", true);
    auto id = p.add_drawing(derived, 0, 13, "a0.5", true);
    auto before = encode_score(p.sheet()->data());
    finish::Progress progress;
    auto result = finish::Plan::capture(p, {}).write(root, progress);
    auto tsf = decode_tsf(read_file(root / "Shot.tsf"));
    auto& cells = tsf.pages.at(1).cells;
    require(result.nonstandard == 1 && cells[13].exposure != 0 && cells[13].exposure != cells[9].exposure &&
                cells[9].exposure == 5 && cells[18].exposure == cells[13].exposure,
            "fraction collapsed into integer");
    require(read_file(root / "Shot.sxf") == before && p.resolve(derived, 0, 9) == extra &&
                p.resolve(derived, 0, 13) == id,
            "changed electronic timing");
    auto q = Project::open(root);
    require(q.resolve(derived, 0, 9) != q.resolve(derived, 0, 13) && q.resolve(derived, 0, 13) &&
                q.drawing(*q.resolve(derived, 0, 13)).number == "a0.5",
            "decimal registration missing on reopen");
}
void check_manual_mapping(const fs::path& path) {
    auto p = sample(true);
    auto id = p.active_id();
    p.sheet()->rename_layer(1, ascii("A_go"));
    for (int frame : {7, 14})
        set_exposure(*p.sheet(), derived, 1, frame, {Mark::Drawing, "9"}, p.encoding());
    p.map_exposure(derived, 1, 7, id);
    const auto before = encode_score(p.sheet()->data());
    finish::Options options;
    options.exposed = true;
    finish::Progress progress;
    auto result = finish::Plan::capture(p, options).write(path, progress);
    auto tsf = decode_tsf(read_file(path / "Shot.tsf"));
    const auto& cells = tsf.pages.at(2).cells;
    require(!result.unmatched && cells.at(7).exposure == 9 && cells.at(14).exposure == 9 &&
                tsf.items.at(2).children.size() == 1 &&
                read_file(path / "A_go/A_go0009.tga") == read_file(path / "A/A0001.tga"),
            "mapped exposure was blank, duplicated, or resolved to the wrong track");
    auto q = Project::open(path);
    auto assigned = q.resolve(derived, 1, 7);
    require(assigned && assigned == q.resolve(derived, 1, 14) && q.drawing(*assigned).number == "9" &&
                read_file(path / "Shot.sxf") == before && p.manual_mapping(derived, 1, 7) == id,
            "cross-track export altered source timing or registration");
}
void check_shadow(const fs::path& root) {
    auto p = sample(true);
    auto& data = p.active().document->data;
    create_shadow_layer(data, {});
    auto& layer = data.layers.front();
    auto& paint = *layer.planes.front().raster;
    const auto ink = Pixel::rgba8(75, 122, 165);
    paint.set_pixel(30, 20, ink);
    layer.common.x = 3;
    layer.common.y = 2;
    layer.planes.front().pixels_changed = true;
    data.base.lengths[6] = {3, 0, data.base.dpi};
    data.base.lengths[7] = {4, 0, data.base.dpi};
    const auto margin = raster_export_page(data.base, {}).offset;
    finish::Progress progress;
    finish::Options opts;
    auto bytes = [&](const std::string& dir, bool on) {
        opts.style.at(std::size_t(finish::Group::Animation)).include.at(std::size_t(RasterExportCategory::Shadow)) = on;
        auto path = root / dir;
        finish::Plan::capture(p, opts).write(path, progress);
        return read_file(path / "A/A0001.tga");
    };
    auto with = bytes("shadow", true), without = bytes("no-shadow", false);
    auto archive = decode_retas_resource_archive(with);
    auto empty = decode_retas_resource_archive(without);
    require(archive && empty && archive->find(retas_resource_document_data) &&
                !empty->find(retas_resource_document_data),
            "shadow export switch ignored");
    auto visible = decode_tga(with);
    auto fg = decode_retas_ff06_raster(archive->find(retas_resource_document_data)->payload, visible.width,
                                       visible.height, data.base.dpi);
    require(fg.raster.pixel(33 - margin[0], 22 - margin[1]) == ink && visible.same_pixels(decode_tga(without)),
            "shadow paint offset incorrect or baked into TGA");
}
void formats(const fs::path& root) {
    auto p = sample(true);
    finish::Progress progress;
    for (auto f :
         {finish::Format::Cel, finish::Format::Png, finish::Format::Bmp, finish::Format::Sgi, finish::Format::Pic,
          finish::Format::Tiff, finish::Format::Yuv, finish::Format::Pict, finish::Format::Jpeg}) {
        auto codecs = default_batch_image_codecs();
        const auto ext = std::string(finish::suffix(f));
        auto codec = codecs.find(ext);
        if (!codec || !codec->encode)
            continue;
        finish::Options opts;
        opts.format = f;
        if (f == finish::Format::Cel)
            opts.style[2].vectors = finish::VectorMode::Vector;
        auto dest = root / ext;
        auto result = finish::Plan::capture(p, opts).write(dest, progress);
        auto b = read_file(dest / "A" / ("A0001." + ext));
        require(!b.empty(), "empty image");
        if (f == finish::Format::Cel) {
            auto doc = decode_cel(b);
            require(!doc.dga && doc.layers.front().family == 0x21200000 &&
                        !vector_line_plane_references(doc.layers.front().planes.at(1)).empty(),
                    "CEL vector became raster");
        } else if (codec->decode) {
            auto q = codec->decode(ext, b, {});
            require(q.data.base.width() == 132 && q.data.base.height() == 80, "wrong encoded geometry");
        }
    }
}
}  // namespace
int main(int argc, char** argv) try {
    if (argc == 3 && std::string_view(argv[1]) == "--sample") {
        check_names(argv[2]);
        return 0;
    }
    if (argc >= 3) {
        auto p = Project::open(argv[1]);
        finish::Options opts;
        if (argc > 3)
            opts.sheet_images = true;
        auto plan = finish::Plan::capture(p, opts);
        finish::Progress progress;
        std::cout << plan.films.size() << " drawings, " << plan.unmatched << " unresolved starts\n" << std::flush;
        auto result = std::move(plan).write(argv[2], progress);
        std::cout << result.pictures << " TGA, " << result.pages << " page images, " << result.nonstandard
                  << " aliases\n";
        return 0;
    }
    Temporary tmp;
    {
        auto d = make_document(71, 53);
        d.active_plane()->raster->set_pixel(20, 31, Pixel::rgba8(12, 64, 118));
        d.layers.front().appearance.effects.nodes = {fx::make(fx::Op::Invert)};
        auto p = Project::picture(std::move(d), "Image", false);
        p.finish_cut(p.publish_spider(tmp.path / "Image.spider", true).get());
        auto saved = Project::open(tmp.path / "Image.spider");
        auto codecs = default_batch_image_codecs();
        for (auto f : {finish::Format::Png, finish::Format::Bmp, finish::Format::Tga, finish::Format::Tiff,
                       finish::Format::Sgi, finish::Format::Pic, finish::Format::Jpeg}) {
            auto name = finish::suffix(f);
            auto codec = codecs.find(name);
            if (f == finish::Format::Jpeg && (!codec || !codec->encode))
                continue;
            auto target = tmp.path / ("Layer." + std::string(name));
            finish::export_image(saved, saved.active_id(), target, f).get();
            require(fs::file_size(target) > 20, "flat image missing");
            if (codec && codec->decode && f != finish::Format::Jpeg) {
                auto b = codec->decode(name, read_file(target), {});
                auto pixel = b.data.active_plane()->raster->pixel(20, 31);
                require(pixel == Pixel::rgba8(243, 191, 137), "flat export missing filter or wrong color");
            }
            refused([&] { finish::export_image(saved, saved.active_id(), target, f).get(); },
                    "existing export overwritten");
        }
        require(saved.spider_file() && !saved.modified() &&
                    saved.active().document->data.active_plane()->raster->pixel(20, 31) == Pixel::rgba8(12, 64, 118),
                "image output replaced the native source");
    }
    check_preview(tmp.path / "preview");
    bitmap_preview();
    check_names(tmp.path / "ink");
    authored_stage(tmp.path / "stage");
    check_alpha(tmp.path);
    check_fraction(tmp.path / "fractions");
    check_export_names(tmp.path / "names");
    check_manual_mapping(tmp.path / "mapped");
    check_shadow(tmp.path);
    formats(tmp.path);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
