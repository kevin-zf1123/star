#include "../../src/studio/project/mask_links.hpp"
#include <algorithm>
#include <cmath>
#include "../../src/canvas/layer_composite.hpp"
#include "../../src/canvas/process.hpp"
#include "retas/studio/color.hpp"
#include "../../src/tools/layer_actions.hpp"
#include "../../src/tools/layer_selection.hpp"
#include "../../src/io/cel/render_input.hpp"
#include "../../src/io/cel/layer_style.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/archive.hpp"
#include "support.hpp"
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
using A = LayerAction;
Raster& pixels(DocumentData& d, std::size_t layer) {
    auto& l = d.layers.at(layer);
    return *l.planes.at(l.current_plane).raster;
}
PreviewPixel read(const DocumentData& d, int x = 20, int y = 20) {
    return PreviewScene(d).render_layers({x, y, 1, 1}).pixel(x, y);
}
Project page() {
    auto p = Project::create(72, 60, 144, 1, false);
    auto& d = p.active().document->data;
    auto paper = d.layers.at(d.current_layer);
    d.layers.clear();
    d.layers.push_back(std::move(paper));
    d.layers.push_back(make_layer(d.base, {}));
    d.layers.push_back(make_layer(d.base, {}));
    d.current_layer = 2;
    for (int i = 0; i < 3; ++i)
        d.layers[i].common.flags[2] = i == 2;
    for (int y = 8; y < 50; ++y)
        for (int x = 5; x < 59; ++x) {
            pixels(d, 0).set_pixel(x, y, Pixel::rgba8(192, 128, 64));
            pixels(d, 2).set_pixel(x, y, Pixel::rgba8(85, 255, 255));
        }
    return p;
}
void linked_masks() {
    using Kind = MaskSource::Kind;
    using Component = MaskSource::Channel;
    Temporary temp;
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto bind = [&](std::size_t dest, std::size_t source, Component component, bool inverted = false) {
        auto choices = mask_choices(p, p.active_id(), dest);
        auto member = d.layers.at(source).common.runtime_identity;
        auto f = std::ranges::find(choices, member, &MaskChoice::layer);
        require(f != choices.end(), "missing layer as mask source");
        auto edit = MaskEdit{p.key(p.active_id()), d.layers.at(dest).common.runtime_identity, *f, inverted, true};
        edit.source.link.channel = component;
        publish_masks(p, prepare_masks(p, edit).get());
    };
    auto m = [&](int x = 20, int y = 20) { return d.layers.at(2).appearance.coverage(x, y); };
    auto test = [&](Component component, unsigned expected) {
        bind(2, 0, component);
        require(m() == expected && !m(1, 1), "incorrect channel matte");
        bind(2, 0, component, true);
        require(m() == 255 - expected && m(1, 1) == 255, "inversion must complement coverage");
    };
    test(Component::Alpha, 255);
    test(Component::Red, 192);
    test(Component::Green, 128);
    test(Component::Blue, 64);
    // sRGB (192,128,64) has D50 L* 59.44665.
    test(Component::Luma, 152);
    bind(2, 0, Component::Red);
    auto in_flight = prepare_masks(p, {});
    auto source = [&](unsigned red) {
        doc.transact("Source ink", [&](auto& candidate) {
            pixels(candidate, 0).set_pixel(20, 20, Pixel::rgba8(red, 120, 200, 128));
        });
    };
    source(40);
    refused([&] { publish_masks(p, in_flight.get()); }, "accepted a result for a stale source");
    require(m() == 192, "old coverage replaced before a result was ready");
    publish_masks(p, prepare_masks(p, {}).get());
    require(std::abs(int(m()) - 20) <= 1, "alpha was ignored or applied twice");
    doc.undo();
    publish_masks(p, prepare_masks(p, {}).get());
    require(m() == 192 && pixels(d, 0).pixel(20, 20).r == 192 * 257, "mask refresh consumed another history step");
    auto before = p.key(p.active_id());
    refused([&] { bind(0, 2, Component::Alpha); }, "accepted a circular link");
    require(p.current(before) && !d.layers[0].appearance.mask_source, "cycle partially modified a second layer");
    auto file = temp.path / "linked.cel";
    p.save(p.active_id(), file);
    auto reopen = Project::open(file);
    auto& image = reopen.active().document->data;
    require(!reopen.active().ink_mismatch && image.layers[2].appearance.mask_source &&
                image.layers[0].appearance.source_id == image.layers[2].appearance.mask_source->id,
            "layer source did not survive reopening");
    auto render = decode_render_input(encode_render_input(image));
    require(render.layers[2].appearance.coverage(20, 20) == 192, "mask missing in render worker");
    require(bake_mask(doc, 2), "bake declined");
    source(200);
    publish_masks(p, prepare_masks(p, {}).get());
    require(m() == 192 && !d.layers[2].appearance.mask_source, "baking retained a live dependency");
    // A deleted source keeps the most recent valid coverage.
    doc.undo();
    doc.undo();
    require(d.layers[2].appearance.mask_source.has_value(), "undo did not restore link");
    doc.delete_layers({0}, "Delete source");
    auto held = prepare_masks(p, {}).get();
    require(held.missing && held.updates.empty() && d.layers[1].appearance.coverage(20, 20) == 192,
            "lost source silently erased a mask");
    doc.undo();
    auto group = create_folder(doc, "Source", true);
    move_layer_entry(doc, 0, 0, group, 0);
    auto linked = std::ranges::find_if(d.layers, [](auto& l) { return bool(l.appearance.mask_source); });
    require(linked != d.layers.end(), "could not locate original target");
    const auto target = std::size_t(linked - d.layers.begin());
    auto choices = mask_choices(p, p.active_id(), target);
    auto folder =
        std::ranges::find_if(choices, [group](auto& v) { return v.link.kind == Kind::Group && v.link.id == group; });
    require(folder != choices.end(), "missing group");
    auto edit = MaskEdit{p.key(p.active_id()), d.layers[target].common.runtime_identity, *folder};
    publish_masks(p, prepare_masks(p, edit).get());
    require(d.layers[target].appearance.coverage(20, 20) == 255, "folder alpha not projected");
    auto q = Project::create(72, 60, 144, 2, false);
    auto a = q.drawings()[0].id, b = q.drawings()[1].id;
    q.activate(a);
    auto& dest = *q.drawing(a).document;
    auto& src = *q.drawing(b).document;
    src.transact("Source", [](auto& art) { pixels(art, 0).set_pixel(6, 7, Pixel::rgba8(7, 146, 223, 240)); });
    auto other = mask_choices(q, a, 0);
    auto f = std::ranges::find(other, b, &MaskChoice::drawing);
    require(f != other.end() && f->link.kind == Kind::Drawing, "missing other drawing");
    edit = {q.key(a), dest.data.layers.front().common.runtime_identity, *f};
    publish_masks(q, prepare_masks(q, edit).get());
    require(dest.data.layers[0].appearance.coverage(6, 7) == 240, "did not sample other cel");
    auto archive = temp.path / "masks.star";
    q.finish_cut(q.publish_cut(archive, ScoreBank::Derived, true).get());
    auto loaded = Project::open(archive);
    auto& reader = loaded.drawings()[0].document->data.layers[0].appearance;
    require(reader.mask_source && reader.coverage(6, 7) == 240, "lost link in project package");
    loaded.drawings()[1].document->transact(
        "Source edit", [](auto& art) { pixels(art, 0).set_pixel(6, 7, Pixel::rgba8(50, 210, 235, 100)); });
    auto result = prepare_masks(loaded, {}).get();
    require(!result.missing, "saved source was not resolved by drawing identity");
    publish_masks(loaded, std::move(result));
    require(reader.coverage(6, 7) == 100, "source update did not reach linked drawing");
}
void folder_tree() {
    Temporary dir;
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    const auto background = d.layers[0].common.runtime_identity;
    const auto top = d.layers[2].common.runtime_identity;
    auto outer = create_folder(doc, "Layout", true);
    require(d.layers.size() == 3 && d.groups.size() == 1 && d.groups[0].name == "Layout" &&
                !d.layers[2].appearance.group,
            "empty folder created a native layer");
    move_layer_entry(doc, 0, 2, outer, 0);
    auto inner = create_folder(doc, "清書", false);
    require(d.groups.size() == 2 && d.groups[1].parent == outer && d.layers[2].appearance.group == inner &&
                d.layers[2].common.runtime_identity == top,
            "nested group lost its child");
    edit_folder(doc, inner, FolderAction::Rename, 0, "Line");
    edit_layer(doc, A::Blend, 2);
    auto mixed = read(d);
    require(mixed == PreviewPixel{64, 128, 64, 255}, "nested pass-through changed the backdrop");
    edit_folder(doc, outer, FolderAction::Blend, 0);
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "isolating an ancestor changed child blend semantics");
    edit_folder(doc, outer, FolderAction::Visible);
    require(read(d) == PreviewPixel{192, 128, 64, 255}, "hiding a parent left part of a subtree visible");
    doc.undo();
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "undo lost nested folder contents");
    doc.redo();
    require(read(d) == PreviewPixel{192, 128, 64, 255}, "redo failed to hide the subtree");
    edit_folder(doc, outer, FolderAction::Visible);
    edit_folder(doc, outer, FolderAction::Opacity, 50);
    auto frame = read(d);
    auto worker = decode_render_input(encode_render_input(d));
    require(worker.groups == d.groups && read(worker) == frame, "worker flattened folder metadata");
    auto previous = d.groups;
    refused([&] { move_layer_entry(doc, outer, 0, inner, 0); }, "moved a parent into a descendant");
    require(d.groups == previous && read(d) == frame, "rejected move changed pixels");
    move_layer_entry(doc, outer, 0, 0, 0, true);
    require(d.groups.size() == 4 && d.layers.size() == 4 && d.layers[0].common.runtime_identity != top &&
                d.layers[0].planes[0].common.runtime_identity != d.layers[3].planes[0].common.runtime_identity &&
                d.layers[0].appearance.group != d.layers[3].appearance.group,
            "copied folder reused source identities");
    doc.undo();
    require(d.groups == previous && d.layers[0].common.runtime_identity == background, "group copy was not one undo");
    auto empty = create_folder(doc, "Empty", true, outer);
    auto file = dir.path / "folders.cel";
    p.save(p.active_id(), file);
    auto loaded = Project::open(file);
    auto& restored = loaded.active().document->data;
    require(!loaded.active().ink_mismatch && restored.groups == d.groups && read(restored) == frame,
            "saved folder hierarchy or empty group disappeared");
    auto bytes = encode_appearance(d);
    bytes.pop_back();
    refused([&] { apply_appearance(restored, bytes); }, "accepted a truncated group");
    require(restored.groups == d.groups && read(restored) == frame, "incomplete group applied before validation");
    edit_folder(doc, empty, FolderAction::Ungroup);
    edit_folder(doc, inner, FolderAction::Ungroup);
    require(d.groups.size() == 1 && d.layers[2].appearance.group == outer, "dissolving a subfolder lost the parent");
    move_layer_entry(doc, 0, 2, 0, 0);
    require(!d.layers[0].appearance.group && d.layers[0].common.runtime_identity == top && !d.groups.empty(),
            "moving the last member also deleted its folder");
    auto sample = page();
    auto& data = sample.active().document->data;
    data.layers[0].common.flags[2] = 1;
    auto gap = data.layers[1].common.runtime_identity;
    auto group = create_folder(*sample.active().document, "Mixed selection");
    require(data.layers[0].common.runtime_identity == gap && data.layers[1].appearance.group == group &&
                data.layers[2].appearance.group == group && data.current_layer == 2,
            "nonadjacent selection lost order or grouped intervening artwork");
    ArtChecks checked;
    checked.groups.insert(group);
    checked.layers.insert(gap);
    const auto joined = create_folder(*sample.active().document, "Outer", false, 0, &checked);
    require(data.groups.size() == 2 && data.groups.front().id == joined && data.groups.back().parent == joined &&
                data.layers[0].appearance.group == joined && data.layers[1].appearance.group == group,
            "grouping a checked layer and a folder flattened its contents");
    sample.active().document->undo();
    require(data.groups.size() == 1 && !data.layers[0].appearance.group, "grouping was not one undo");
    checked.groups.clear();
    checked.layers.insert(data.layers[1].common.runtime_identity);
    refused([&] { create_folder(*sample.active().document, {}, false, 0, &checked); },
            "mixed parents silently moved layers out of their existing group");
    auto exact = page();
    checked.layers.clear();
    auto& layers = exact.active().document->data.layers;
    checked.layers.insert(layers[0].common.runtime_identity);
    checked.layers.insert(layers[1].common.runtime_identity);
    auto pair = create_folder(*exact.active().document, {}, false, 0, &checked);
    require(layers[0].appearance.group == pair && layers[1].appearance.group == pair && !layers[2].appearance.group,
            "unmarked current layer joined an explicit selection");
}
void lab_lightness() {
    // Reference values for D50 CIELAB. The primaries distinguish L* from
    // byte-weighted luma, linear Y, and HSV value.
    struct Sample {
        unsigned rgb;
        double L;
    };
    constexpr Sample swatches[] = {{0, 0},
                                   {0xffffff, 100},
                                   {0x808080, 53.585013},
                                   {0xff0000, 54.290541},
                                   {0x00ff00, 87.818534},
                                   {0x0000ff, 29.568302},
                                   {0x010101, .274175},
                                   {0xc08040, 59.446651},
                                   {0x0b24d1, 27.309025}};
    constexpr int n = 137;  // Multiple processing blocks and a tail.
    std::array<float, n> red{}, green{}, blue{}, alpha{}, mask{};
    PreviewImage input({0, 0, n, 1}), tinted({0, 0, n, 1});
    for (int i = 0; i < n; ++i) {
        auto [rgb, l] = swatches[i % std::size(swatches)];
        auto r = std::uint8_t(rgb >> 16), g = std::uint8_t(rgb >> 8), b = std::uint8_t(rgb);
        require(std::abs(color_coordinates(ColorModel::Lab, rgb)[0] - l) < .001, "D50 reference lightness");
        red[i] = r / 255.f;
        green[i] = g / 255.f;
        blue[i] = b / 255.f;
        alpha[i] = float(255 - ((i / 9) % 4) * 85) / 255.f;
        input.set_pixel(i, 0, {r, g, b, 255});
    }
    canvas::matte(canvas::MatteChannel::Luma, red, green, blue, alpha, mask);
    LayerAppearance style;
    style.monochrome = true;
    style.tint = 0;
    canvas::compose_layer(tinted, input, style, 0, 0, {});
    for (int i = 0; i < n; ++i) {
        const double unit = swatches[i % std::size(swatches)].L / 100.;
        auto expected = std::uint8_t(std::lround(255 * unit));
        require(std::abs(mask[i] - unit * alpha[i]) < 1.e-6, "Lab mask applied alpha before conversion or twice");
        require(tinted.pixel(i, 0) == PreviewPixel{expected, expected, expected, 255}, "Lab tint differs from mask");
    }
    // A soft, saturated edge retains the full hue before the Lab transfer.
    PreviewImage edge({0, 0, 4, 1}), result({0, 0, 4, 1});
    edge.set_pixel(0, 0, {255, 127, 127, 128});
    edge.set_pixel(1, 0, {127, 127, 127, 128});
    edge.set_pixel(2, 0, {255, 255, 255, 128});
    canvas::compose_layer(result, edge, style, 0, 0, {});
    require(result.pixel(0, 0) == PreviewPixel{196, 196, 196, 128} &&
                result.pixel(1, 0) == PreviewPixel{127, 127, 127, 128} &&
                result.pixel(2, 0) == PreviewPixel{255, 255, 255, 128} && result.pixel(3, 0) == PreviewPixel{},
            "tint changed partial coverage");
}
void monochrome_planes() {
    Temporary temp;
    auto p = Project::create(96, 72, 144, 1, true);
    auto& doc = *p.active().document;
    auto& d = doc.data;
    const auto main = std::size_t(d.layers[0].current_plane);
    auto& planes = d.layers[0].planes;
    auto trace = std::ranges::find(planes, 0x21220001u, &Plane::family);
    require(trace != planes.end(), "missing trace plane");
    const auto color = std::size_t(trace - planes.begin());
    auto draw = [&](std::size_t plane, double y, std::uint64_t ink) {
        p.select_plane(0, plane);
        auto& selected = *d.active_plane();
        selected.common.color = ink;
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 6;
        std::vector<VectorBrushStrokeSample> samples;
        for (double x = 4; x <= 82; x += 3)
            samples.push_back({{x, y}, 1});
        require(p.stroke(p.key(p.active_id()), pen, ink, samples), "stroke on native drawing plane");
    };
    draw(main, 16, 0xffff000000000000ull);
    draw(color, 46, 0xffff00000000ffffull);
    auto sample = [](const DocumentData& d, int y) { return read(d, 28, y); };
    require(sample(d, 16) == PreviewPixel{0, 0, 0, 255} && sample(d, 46) == PreviewPixel{255, 0, 0, 255},
            "line samples missed the fixture");
    require(edit_layer(doc, A::Tint, 0x489da4), "apply layer color");
    auto check = [&](const DocumentData& image) {
        require(sample(image, 16) == PreviewPixel{72, 157, 164, 255} &&
                    sample(image, 46) == PreviewPixel{171, 210, 213, 255},
                "layer color collapsed line planes to one shade");
        require(image.layers[0].planes[color].common.color == 0xffff00000000ffffull &&
                    image.layers[0].planes[main].common.color == 0xffff000000000000ull,
                "tint modified native ink");
    };
    check(d);
    p.select_plane(0, main);
    check(d);
    doc.undo();
    require(sample(d, 46) == PreviewPixel{255, 0, 0, 255}, "undo did not reveal original line");
    doc.redo();
    check(d);
    check(decode_render_input(encode_render_input(d)));
    auto file = temp.path / "two-lines.dga";
    p.save(p.active_id(), file);
    auto opened = Project::open(file);
    check(opened.active().document->data);
    require(edit_layer(doc, A::Monochrome) && sample(d, 46) == PreviewPixel{255, 0, 0, 255}, "tint toggle lost source");
}
void merge_artwork() {
    Temporary temp;
    constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
    auto ink = [](Project& p, std::size_t layer, std::size_t slot, double y, bool material) {
        p.select_plane(layer, slot);
        if (material) {
            brush::Stroke line;
            auto style = std::make_shared<brush::Style>();
            style->size = 7;
            line.style = style;
            line.name = "Test material";
            line.diameter = style->size;
            brush::Contact contact(*p.active().document, line);
            contact.append({8, y});
            contact.append({30, y});
            require(contact.finish({77, y}, "material"), "material stroke");
        } else {
            StylosPenSettings pen;
            pen.sampling = false;
            pen.width_px = 5;
            std::vector<VectorBrushStrokeSample> samples;
            for (double x = 9; x <= 79; x += 4)
                samples.push_back({{x, y}, 1});
            require(p.stroke(p.key(p.active_id()), pen, p.active().document->data.active_plane()->common.color,
                             samples), "native stroke");
        }
    };
    auto page = [&] {
        auto p = Project::create(96, 80, 144, 1, true);
        auto& d = p.active().document->data;
        auto& l = d.layers.front();
        l.planes = {make_plane(l, 0x21220001, {}, red), make_plane(l, 0x21210001, {}, blue)};
        l.current_plane = 1;
        l.planes[1].common.flags[2] = 1;
        return p;
    };
    auto check_ink = [](const Layer& l, std::size_t slot, std::size_t count) {
        auto& plane = l.planes.at(slot);
        auto& material = plane.ink;
        require(material && material->owner == l.common.runtime_identity &&
                    material->plane == plane.common.runtime_identity && material->strokes.size() == count &&
                    material->textured_lines.size() == count, "lost brush ownership during merge");
        auto all = brush::drawing_strokes(l, slot);
        const auto color = plane.common.color;
        const Pixel pigment{std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), 65535};
        for (const auto& stroke : material->strokes) {
            require(stroke->path && std::ranges::find(all, stroke->path->geometry) != all.end(), "merge path mismatch");
            require(stroke->path->geometry.color == color, "merged material geometry ink");
            require(stroke->color == pigment, "merged primary pigment");
            require(stroke->secondary == pigment, "merged secondary pigment");
        }
    };
    {
        auto p = page();
        auto& doc = *p.active().document;
        auto& d = doc.data;
        ink(p, 0, 0, 13, true);
        ink(p, 0, 1, 32, true);
        ink(p, 0, 1, 56, false);
        auto original = d.layers[0].specific;
        const auto id = d.layers[0].planes[0].common.runtime_identity;
        d.layers[0].planes[0].common.flags[0] = 1;
        require(!edit_layer(doc, A::MergePlaneDown), "merged into a locked plane");
        d.layers[0].planes[0].common.flags[0] = 0;
        require(edit_layer(doc, A::MergePlaneDown), "plane merge");
        auto check = [&](const DocumentData& image) {
            const auto& l = image.layers.front();
            require(l.planes.size() == 1 && l.current_plane == 0 && l.planes[0].family == 0x21220001 &&
                        l.planes[0].common.color == red, "plane merge lost lower role");
            const auto paths = brush::drawing_strokes(l, 0);
            require(paths.size() == 3 && std::ranges::all_of(paths, [=](auto& s) { return s.color == red; }),
                    "merged plane retained a source pigment");
            check_ink(l, 0, 2);
            for (int y : {13, 32, 56})
                require(read(image, 28, y) == PreviewPixel{255, 0, 0, 255}, "merged stroke used source color");
        };
        check(d);
        require(d.active_plane()->common.runtime_identity == id && !can_edit_layer(doc, A::MergePlaneDown),
                "selection did not land on the bottom plane");
        doc.undo();
        require(d.layers[0].planes.size() == 2 && d.layers[0].current_plane == 1 && original == d.layers[0].specific &&
                    read(d, 28, 32) == PreviewPixel{0, 0, 255, 255}, "undo lost the original vector plane");
        doc.redo();
        check(d);
        auto file = temp.path / "planes.dga";
        p.save(p.active_id(), file);
        auto opened = Project::open(file);
        require(!opened.active().ink_mismatch, "merged plane material rejected on reopen");
        check(opened.active().document->data);
    }
    {
        auto p = page();
        auto& doc = *p.active().document;
        auto& d = doc.data;
        auto upper = page().active().document->data.layers.front();
        upper.family = 0x24400000;
        upper.planes[1].common.color = red;
        upper.planes.push_back(make_plane(upper, 0x21220001, {}, blue));
        upper.common.name = ascii("Correction");
        d.layers.push_back(std::move(upper));
        ink(p, 0, 0, 12, true);
        ink(p, 0, 1, 23, false);
        ink(p, 1, 1, 37, false);
        ink(p, 1, 2, 50, true);
        ink(p, 1, 0, 67, true);
        const auto target_id = d.layers[0].common.runtime_identity;
        d.layers[1].common.x = 4;
        auto original = d.layers[1].specific;
        d.layers[0].common.flags[1] = 0;
        require(!can_edit_layer(doc, A::MergeDown), "hidden lower vector layer accepted");
        d.layers[0].common.flags[1] = 1;
        const auto group = create_folder(doc, "group");
        require(!edit_layer(doc, A::MergeDown), "crossed a folder boundary");
        edit_folder(doc, group, FolderAction::Ungroup);
        require(edit_layer(doc, A::MergeDown), "vector layer merge");
        auto check = [&](const DocumentData& image) {
            const auto& l = image.layers.front();
            require(image.layers.size() == 1 && image.current_layer == 0 && l.family == 0x22100000 &&
                        l.planes.size() == 4 && l.current_plane == 0, "merge lost a distinct type or color");
            const unsigned families[]{0x21220001, 0x21210001, 0x21210001, 0x21220001};
            const std::uint64_t colors[]{red, blue, red, blue};
            for (int j = 0; j < 4; ++j)
                require(l.planes[j].family == families[j] && l.planes[j].common.color == colors[j] &&
                            brush::drawing_strokes(l, j).size() == (j == 0 ? 2 : 1), "vector track assigned a wrong plane");
            check_ink(l, 0, 2);
            check_ink(l, 3, 1);
            require(l.planes[0].ink->strokes[1]->path->keys.front().x == 12 &&
                        l.planes[3].ink->strokes[0]->path->keys.front().x == 12, "material offset lost");
            for (int y : {12, 23, 37, 50, 67})
                require(read(image, 29, y).a == 255, "line missing from merged drawing");
        };
        check(d);
        require(d.layers[0].common.runtime_identity == target_id, "discarded merge target");
        doc.undo();
        require(d.layers.size() == 2 && d.current_layer == 1 && d.layers[1].specific == original &&
                    d.layers[1].family == 0x24400000, "undo lost correction layer");
        doc.redo();
        check(d);
        const auto file = temp.path / "merge.dga";
        p.save(p.active_id(), file);
        auto opened = Project::open(file);
        require(!opened.active().ink_mismatch, "merged layer material rejected on reopen");
        check(opened.active().document->data);
    }
    {
        auto p = page();
        auto& doc = *p.active().document;
        auto& d = doc.data;
        ink(p, 0, 0, 15, true);
        ink(p, 0, 1, 38, false);
        auto raster = make_layer(d.base, {});
        raster.planes.front().raster->set_pixel(16, 55, Pixel::rgba8(25, 45, 101));
        d.layers.push_back(std::move(raster));
        p.select_plane(1, 0);
        require(!edit_layer(doc, A::MergeDown) && !can_edit_layer(doc, A::TransferDown) && d.layers.size() == 2,
                "raster was allowed to replace a vector");
        std::swap(d.layers[0], d.layers[1]);
        p.select_plane(1, 1);
        require(edit_layer(doc, A::MergeDown), "vector to raster");
        require(d.layers.size() == 1 && d.layers[0].family == 0x10000100 && d.active_plane()->raster &&
                    read(d, 27, 15) == PreviewPixel{255, 0, 0, 255} && read(d, 27, 38) == PreviewPixel{0, 0, 255, 255} &&
                    read(d, 16, 55) == PreviewPixel{25, 45, 101, 255}, "incorrect merge pixels");
        doc.undo();
        require(d.layers.size() == 2 && d.current_layer == 1 && d.active_plane()->family == 0x21210001,
                "rasterization undo lost the original vectors");

        auto& bitmap = d.layers[0];
        bitmap.family = 0x14002000;
        bitmap.common.depth = 1;
        bitmap.planes = {make_plane(bitmap, 0x11210001, {}, blue)};
        bitmap.planes[0].common.flags[2] = 1;
        ink(p, 0, 0, 65, true);
        p.select_plane(1, 1);
        require(edit_layer(doc, A::MergeDown), "vector to 8x correction");
        auto check = [&](const DocumentData& result) {
            const auto& layer = result.layers.front();
            require(layer.family == 0x14002000 && layer.planes.size() == 2 && layer.current_plane == 0 &&
                        layer.planes[1].family == 0x11220001, "lost 8x correction or color separation");
            for (const auto& plane : layer.planes)
                require(plane.raster && plane.raster->depth == 1 && plane.raster->width == 96 * 8 &&
                            plane.raster->height == 80 * 8 && !plane.ink, "incorrect line bitmap pitch");
            for (int y : {15, 38, 65}) {
                const auto pixel = read(result, 28, y);
                require(pixel.a && (y == 15 ? pixel.r > pixel.b : pixel.b > pixel.r), "missing 8x ink");
            }
        };
        check(d);
        auto file = temp.path / "bitmap.dga";
        p.save(p.active_id(), file);
        auto opened = Project::open(file);
        check(opened.active().document->data);
        doc.undo();
        require(d.layers.size() == 2 && d.active_plane()->family == 0x21210001, "8x undo lost vectors");
    }
}
void compositing() {
    Temporary temp;
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto change = [&](A a, unsigned u = 0) { require(edit_layer(doc, a, u), "layer edit declined"); };
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "incorrect source order");
    change(A::Label, 0xff5960);
    change(A::PlaneLabel, 0x111111);
    change(A::Reference);
    change(A::Draft);
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "label/references changed art");
    PreviewOptions opt;
    opt.motion_check = true;
    require(PreviewScene(d, nullptr, {}, opt).render_layers({20, 20, 1, 1}).pixel(20, 20) ==
                PreviewPixel{192, 128, 64, 255},
            "draft leaked into motion check");
    change(A::Blend, 2);
    const PreviewPixel multiplied{64, 128, 64, 255};
    require(read(d) == multiplied, "multiply visible over opaque background");
    for (unsigned n = 1; n <= 27; ++n) {
        unsigned mode = n == 27 ? 36 : n;
        change(A::Blend, mode);
        require(read(d).a == 255 && read(d, 0, 0).a == 0, "blend changed opaque or transparent coverage");
    }
    change(A::Blend, 2);
    d.layers[1].common.flags[2] = 1;
    change(A::Group);
    require(read(d) == multiplied, "pass-through group blocked backdrop");
    change(A::GroupBlend, 0);
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "isolated group mixed with backdrop");
    change(A::GroupVisible);
    require(read(d) == PreviewPixel{192, 128, 64, 255}, "hidden group leaked");
    change(A::GroupVisible);
    change(A::GroupBlend, 255);
    change(A::GroupOpacity, 50);
    require(read(d) == PreviewPixel{128, 128, 64, 255}, "pass-through opacity applied to individual children");
    change(A::GroupOpacity, 100);
    change(A::Blend, 0);
    change(A::Tint, 0x489da4);
    require(read(d) == PreviewPixel{240, 247, 247, 255} && pixels(d, 2).pixel(20, 20) == Pixel::rgba8(85, 255, 255),
            "monochrome damaged original");
    doc.region_selection = rectangle_selection({8, 8, 20, 20});
    change(A::AddMask);
    require(read(d, 40, 40) == PreviewPixel{192, 128, 64, 255} && read(d) == PreviewPixel{240, 247, 247, 255},
            "selection mask bounds");
    change(A::InvertMask);
    require(read(d) == PreviewPixel{192, 128, 64, 255}, "invert mask");
    change(A::EnableMask);
    require(read(d) == PreviewPixel{240, 247, 247, 255}, "mask disabled");
    change(A::EnableMask);
    change(A::InvertMask);
    auto helpers = decode_render_input(encode_render_input(d));
    require(read(helpers) == read(d) && read(helpers, 35, 40) == read(d, 35, 40), "worker projection different");
    const auto name = temp.path / "settings.cel";
    p.save(p.active_id(), name);
    auto reopened = Project::open(name);
    auto& saved = reopened.active().document->data;
    require(!reopened.active().ink_mismatch && saved.layers[2].appearance.mask &&
                saved.layers[2].appearance.reference && saved.layers[2].appearance.draft &&
                saved.layers[2].appearance.label == 0xff5960 && saved.active_plane()->label == 0x111111 &&
                read(saved, 30, 40) == read(d, 30, 40) && read(saved) == read(d),
            "saved cel lost group, labels or mask");
    auto encoded = encode_appearance(saved);
    encoded.pop_back();
    auto baseline = page().active().document;
    refused([&] { apply_appearance(baseline->data, encoded); }, "truncated mask metadata accepted");
    require(!baseline->data.layers.back().appearance.label, "invalid metadata applied partially");
    change(A::ApplyMask);
    require(!pixels(d, 2).pixel(40, 40).a && pixels(d, 2).pixel(15, 15).a && !d.layers[2].appearance.mask,
            "mask application");
    doc.undo();
    require(pixels(d, 2).pixel(40, 40).a && d.layers[2].appearance.mask, "mask apply undo");
    change(A::DropMask);
    change(A::Group);
    change(A::Monochrome);
    change(A::TransferDown);
    require(d.layers.size() == 3 && pixels(d, 1).pixel(20, 20).a && !pixels(d, 2).pixel(20, 20).a,
            "transfer keeps top");
    doc.undo();
    change(A::MergeDown);
    require(d.layers.size() == 2 && d.current_layer == 1 && read(d) == PreviewPixel{85, 255, 255, 255}, "merge down");
    doc.undo();
    require(d.layers.size() == 3 && pixels(d, 2).pixel(20, 20).a, "merge undo");
}
void dot_screen() {
    Temporary temp;
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    d.layers[0].common.flags[1] = false;
    const auto original = pixels(d, 2);
    ScreenTone t;
    t.enabled = true;
    t.frequency = 12;
    t.degrees = 0;
    t.density = 50;
    t.shape = ScreenTone::Shape::Lines;
    require(set_layer_tone(doc, t), "tone tool declined");
    auto pattern = PreviewScene(d).render_layers({0, 0, 72, 60});
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 72; ++x) {
            const bool inside = x >= 5 && x < 59 && y >= 8 && y < 50;
            auto px = pattern.pixel(x, y);
            require(bool(px.a) == (inside && y % 12 >= 3 && y % 12 < 9), "line screen changed the original silhouette");
            if (px.a)
                require(px == PreviewPixel{0, 0, 0, 255}, "line screen lost ink");
        }
    t.offset = {1, -3};
    require(set_layer_tone(doc, t), "tone pattern move");
    require(!read(d, 18, 20).a && read(d, 18, 16).a == 255, "phase did not move at the given LPI");
    require(pixels(d, 2).same_pixels(original) && d.layers[2].common.y == 0, "tone offset translated the art");
    doc.undo();
    require(read(d, 18, 20).a == 255, "tone undo");
    doc.redo();
    require(!read(d, 18, 20).a, "tone redo");
    edit_layer(doc, A::Lock);
    require(!set_layer_tone(doc, {}), "locked tone was editable");
    edit_layer(doc, A::Lock);
    for (auto shape :
         {ScreenTone::Shape::Dots, ScreenTone::Shape::Crosses, ScreenTone::Shape::Diamonds, ScreenTone::Shape::Lines}) {
        t.shape = shape;
        t.degrees = 33;
        int old = 0;
        for (unsigned density : {0u, 20u, 50u, 80u, 100u}) {
            t.density = density;
            set_layer_tone(doc, t);
            PreviewScene scene(d);
            auto wide = scene.render_layers({0, 0, 72, 60});
            auto crop = scene.render_layers({15, 9, 36, 35});
            int n = 0;
            for (int y = 9; y < 44; ++y)
                for (int x = 15; x < 51; ++x) {
                    require(wide.pixel(x, y) == crop.pixel(x, y), "tile boundary shifted pattern origin");
                    n += crop.pixel(x, y).a != 0;
                }
            require(n >= old && std::abs(n / 1260. - density / 100.) < .04,
                    "tone density not proportional to covered area");
            old = n;
        }
    }
    t.shape = ScreenTone::Shape::Dots;
    t.degrees = 15;
    t.source = ScreenTone::Source::Brightness;
    set_layer_tone(doc, t);
    pixels(d, 2).set_pixel(18, 21, Pixel::rgba8(255, 255, 255));
    pixels(d, 2).set_pixel(19, 21, Pixel::rgba8(0, 0, 0));
    require(!read(d, 18, 21).a && read(d, 19, 21).a, "brightness screen reversed black or white");
    t.source = ScreenTone::Source::Alpha;
    set_layer_tone(doc, t);
    require(read(d, 18, 21).a, "alpha screen discarded opaque white");
    t.source = ScreenTone::Source::Fixed;
    t.density = 51;
    set_layer_tone(doc, t);
    edit_layer(doc, A::Tint, 0x113377);
    auto live = decode_render_input(encode_render_input(d));
    require(live.layers[2].appearance.tone == t && read(live) == read(d), "tone protocol changed a phase");
    auto invalid = t;
    invalid.frequency = 0;
    refused([&] { set_layer_tone(doc, invalid); }, "accepted zero frequency");
    auto folder = temp.path / "tone.cel";
    p.save(p.active_id(), folder);
    auto again = Project::open(folder);
    auto& result = again.active().document->data;
    require(!again.active().ink_mismatch && result.layers[2].appearance.tone == t, "saved tone missing");
    auto query = encode_appearance(result);
    query.pop_back();
    auto dest = page();
    refused([&] { apply_appearance(dest.active().document->data, query); }, "partial extended appearance");
    require(!dest.active().document->data.layers[2].appearance.tone.enabled, "partial settings modified data");
}
void filter_masks() {
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto& stack = d.layers.at(2).appearance.effects;
    stack.nodes = {fx::make(fx::Op::Invert), fx::make(fx::Op::Brightness)};
    create_filter_mask(stack.nodes[0], doc);
    const auto original = pixels(d, 2);
    require(read(d) == PreviewPixel{170, 0, 0, 255}, "unpainted mask hid the effect");
    StrokeOptions options;
    options.tool = Tool::Eraser;
    options.paint_mask = true;
    options.mask_effect = {0, 1};
    options.eraser.width_px = 12;
    Gesture paint(p, options, {{10, 20}, 1});
    paint.feed({{25, 20}, 1});
    require(paint.finish({{45, 20}, 1}) && read(d) == PreviewPixel{85, 255, 255, 255} &&
                read(d, 20, 42) == PreviewPixel{170, 0, 0, 255} && original.same_pixels(pixels(d, 2)) &&
                !d.layers[2].appearance.mask && !d.layers[2].appearance.effects.nodes[1].mask,
            "mask painted underlying image");
    doc.undo();
    require(read(d) == PreviewPixel{170, 0, 0, 255}, "undo individual filter mask");
    doc.redo();
    require(read(d) == PreviewPixel{85, 255, 255, 255}, "redo individual filter mask");
    auto choices = mask_choices(p, p.active_id(), 2);
    auto f = std::ranges::find(choices, d.layers.at(0).common.runtime_identity, &MaskChoice::layer);
    require(f != choices.end(), "individual mask source");
    auto edit = MaskEdit{p.key(p.active_id()), d.layers.at(2).common.runtime_identity, *f};
    edit.source.link.channel = MaskSource::Channel::Red;
    edit.effect = {0, 2};
    publish_masks(p, prepare_masks(p, edit).get());
    auto& nodes = d.layers[2].appearance.effects.nodes;
    require(nodes[1].mask_source && nodes[1].mask->pixel(20, 20).a / 257 == 192 && nodes[0].mask_inverted &&
                !nodes[0].mask_source,
            "link affected a different node");
    auto group = create_folder(doc, "Masked group", true);
    move_layer_entry(doc, 0, 2, group, 0);
    auto folder = [&]() -> LayerGroup& { return *std::ranges::find(d.groups, group, &LayerGroup::id); };
    folder().effects.nodes = {fx::make(fx::Op::Invert)};
    create_filter_mask(folder().effects.nodes.front(), doc);
    auto before = read(d, 20, 20);
    auto plane = pixels(d, d.current_layer);
    options.mask_effect = {group, 1};
    Gesture stroke(p, options, {{10, 20}, 1});
    require(stroke.finish({{42, 20}, 1}) && read(d, 20, 20) != before && plane.same_pixels(pixels(d, d.current_layer)),
            "folder filter's mask did not confine the effect");
    doc.undo();
    require(read(d, 20, 20) == before, "undo folder mask");
}
void thumbnail_coverage() {
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    auto& source = d.layers[1];
    source.common.x = -5;
    source.common.y = 2;
    source.common.opacity = 14;
    source.common.flags[1] = 0;
    for (int i : {1, 4, 32, 64, 127, 128, 200, 255})
        pixels(d, 1).set_pixel(5 + i / 4, 18, Pixel::rgba8(120, 80, 92, i));
    for (int y = 20; y <= 30; ++y)
        for (int x = 10; x <= 56; ++x)
            pixels(d, 1).set_pixel(x + 5, y, Pixel::rgba8(0, 0, 0, 128));
    auto matte = std::make_shared<Raster>(72, 60, 8, 144);
    matte->tiles[{0, 0}] = std::make_shared<Bytes>(matte->tile_bytes(), 0);
    (*matte->tiles.at({0, 0}))[18 * 256 + 13] = 94;
    source.appearance.mask = matte;
    source.appearance.mask_inverted = true;
    auto selection = LayerSelection(d, 1, 0, false).read();
    require(selection.coverage_document(0, 20) == 1 && selection.coverage_document(8, 20) == 32 &&
                selection.coverage_document(50, 20) == 200 && selection.coverage_document(63, 20) == 255 &&
                selection.coverage_document(20, 24) == 128 && !selection.contains_document(1, 1),
            "alpha selection applied visibility, opacity, mask or wrong owner offset");
    source.appearance.mask_enabled = false;
    auto stored = LayerSelection(d, 1, 0, true).read();
    require(stored.coverage_document(8, 20) == 161 && stored.coverage_document(0, 0) == 0 &&
                stored.coverage_document(19, 4) == 255 && !source.appearance.mask_enabled,
            "disabled inverted mask selected the display fallback or leaked outside the layer");
    auto flipped = invert_selection(selection, 72, 60);
    require(flipped.coverage_document(8, 20) == 223 && flipped.coverage_document(20, 24) == 127, "invert gray alpha");
    auto moved = move_selection(selection, 72, 60, 2, 4);
    require(moved.coverage_document(10, 24) == 32, "moving a mask flattened its levels");
    BinaryMask patch(72, 60);
    patch.set_coverage(20, 24, 80);
    for (auto [mode, expected] : {std::pair{SelectionCombine::Replace, 80},
                                  {SelectionCombine::Add, 128},
                                  {SelectionCombine::Intersect, 80},
                                  {SelectionCombine::Subtract, 48}}) {
        auto result = combine_selection_mask(selection, mode, 72, 60, {20, 24, 1, 1}, patch);
        require(result.coverage_document(20, 24) == expected, "composing area masks lost gray levels");
    }
    doc.select_region(selection, "Alpha");
    doc.select_region(stored, "Mask");
    doc.undo();
    require(doc.region_selection.coverage_document(8, 20) == 32, "undo lost fractional coverage");
    doc.redo();
    require(doc.region_selection.coverage_document(8, 20) == 161, "redo lost fractional coverage");
    doc.undo();
    require(edit_layer(doc, A::AddMask) && d.layers[2].appearance.coverage(20, 24) == 128,
            "selection to mask binarized alpha");
    StrokeOptions o;
    o.eraser.width_px = 8;
    o.eraser.pressure_on = false;
    o.physical_width = false;
    o.tool = Tool::Eraser;
    o.paint_mask = true;
    auto path = [&](StrokeOptions options) {
        Gesture s(p, options, {{12, 24}, 1});
        s.feed({{42, 24}, 1});
        s.preview();
        s.feed({{12, 24}, 1});
        require(s.finish({{42, 24}, 1}), "gray selection stroke refused");
    };
    path(o);
    require(d.layers[2].appearance.coverage(20, 24) == 64, "mask stroke accumulated selection per dab");
    doc.undo();
    require(edit_layer(doc, A::DropMask), "drop layer mask");
    o.paint_mask = false;
    path(o);
    require(pixels(d, 2).pixel(20, 24).a == 127 * 257 && pixels(d, 2).pixel(20, 21).a == 65535,
            "eraser did not use gray coverage once");
    doc.undo();
    const auto group = create_folder(doc, "Paint");
    auto& folder = d.groups.front();
    folder.mask = matte;
    folder.mask_inverted = true;
    folder.opacity = 30;
    auto area = LayerSelection(d, 0, group, false).read();
    require(area.coverage_document(20, 24) == 255, "folder alpha applied its own opacity");
    o.mask_effect = {group, 0};
    o.paint_mask = true;
    auto original = pixels(d, 2);
    path(o);
    require(LayerSelection(d, 0, group, true).read().coverage_document(20, 24) == 127 &&
                pixels(d, 2).same_pixels(original),
            "folder mask changed layer artwork or applied the wrong selection");
    doc.undo();
    require(LayerSelection(d, 0, group, true).read().coverage_document(20, 24) == 255, "folder mask undo");
    o.mask_effect = {};
    o.paint_mask = false;
    auto style = std::make_shared<brush::Style>();
    style->size = 8;
    style->hardness = 1;
    o.ink_style = style;
    o.ink_title = "ink";
    o.pen.width_px = o.brush.width_px = 8;
    o.pen.sampling = false;
    o.pen.direct_draw = true;
    o.pen.pressure = o.brush.pressure_on = false;
    o.brush.hardness = 100;
    o.color = 0xffff00000000ffffull;
    Temporary temp;
    for (auto tool : {Tool::Pen, Tool::Brush, Tool::Ink}) {
        o.tool = tool;
        pixels(d, 2) = Raster(72, 60, 32, 144);
        path(o);
        const auto c = pixels(d, 2).pixel(20, 24);
        require(c.a == 128 * 257 && c.r == 65535 && !c.g && !c.b && !pixels(d, 2).pixel(20, 21).a,
                "repeated dabs darkened a 50% selection or picked up hidden white");
        if (tool == Tool::Ink) {
            const auto file = temp.path / "gray.cel";
            p.save(p.active_id(), file);
            auto reopened = Project::open(file);
            require(!reopened.active().ink_mismatch && pixels(reopened.active().document->data, 2).pixel(20, 24) == c,
                    "material replay lost the stored stencil");
            auto erase = std::make_shared<brush::Style>(*style);
            erase->blend = brush::Composite::Erase;
            o.ink_style = erase;
            path(o);
            require(pixels(d, 2).pixel(20, 24).a == 64 * 257, "material eraser lost the partial mask");
            doc.undo();
        }
        doc.undo();
        require(!pixels(d, 2).pixel(20, 24).a && doc.region_selection.coverage_document(20, 24) == 128,
                "gray stroke undo damaged the selection");
    }
}
void protected_ink() {
    Temporary temp;
    auto p = page();
    auto& doc = *p.active().document;
    auto& d = doc.data;
    pixels(d, 2).set_pixel(16, 23, Pixel::rgba8(81, 91, 78, 117));
    require(edit_layer(doc, A::LockAlpha), "lock alpha");
    {
        Raster alpha(519, 9), color(519, 9);
        for (int x = 0; x < 519; ++x) {
            alpha.set_pixel(x, 4, Pixel::rgba8(0, 33, 121, x % 255));
            color.set_pixel(x, 4, Pixel::rgba8(12, 4, 19));
        }
        canvas::keep_alpha(color, alpha);
        for (int x = 0; x < 519; ++x)
            require(color.pixel(x, 4).a == alpha.pixel(x, 4).a, "alpha crossed storage boundary");
    }
    auto before = pixels(d, 2);
    StrokeOptions o;
    o.tool = Tool::Ink;
    auto style = std::make_shared<brush::Style>();
    style->size = 9;
    o.ink_style = style;
    o.ink_title = "ink";
    o.color = 0xffff00000000ffffull;
    Gesture stroke(p, o, {{1, 23}, 1});
    stroke.feed({{21, 23}, 1});
    auto preview = stroke.preview();
    require(stroke.finish({{68, 23}, 1}), "locked alpha did not allow recoloring");
    require(before.pixel(16, 23) != pixels(d, 2).pixel(16, 23), "partial pixel did not recolor");
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 72; ++x)
            require(before.pixel(x, y).a == pixels(d, 2).pixel(x, y).a, "alpha changed");
    const auto name = temp.path / "locked.cel";
    p.save(p.active_id(), name);
    auto opened = Project::open(name);
    require(!opened.active().ink_mismatch && opened.active().document->data.active_plane()->ink &&
                pixels(opened.active().document->data, 2).same_pixels(pixels(d, 2)),
            "alpha-locked replay");
    require(edit_layer(doc, A::LockAlpha) && edit_layer(doc, A::Lock), "lock owner");
    refused([&] { Gesture invalid(p, o, {{1, 2}, 1}); }, "locked layer received ink");
    require(edit_layer(doc, A::Lock) && edit_layer(doc, A::AddMask), "enable editable mask");
    auto source = pixels(d, 2);
    o.tool = Tool::Eraser;
    o.paint_mask = true;
    o.eraser.width_px = 12;
    Gesture hide(p, o, {{8, 20}, 1});
    hide.feed({{25, 20}, 1});
    hide.preview();
    require(hide.finish({{46, 20}, 1}) && !d.layers[2].appearance.coverage(20, 20) && source.same_pixels(pixels(d, 2)),
            "mask eraser altered source or failed");
    o.tool = Tool::Ink;
    Gesture show(p, o, {{12, 20}, 1});
    require(show.finish({{28, 20}, 1}) && d.layers[2].appearance.coverage(20, 20) > 0 &&
                source.same_pixels(pixels(d, 2)),
            "mask brush did not restore original");
    auto material = std::make_shared<brush::Style>(*o.ink_style);
    material->blend = brush::Composite::Erase;
    o.ink_style = material;
    Gesture erase_tip(p, o, {{12, 20}, 1});
    erase_tip.feed({{25, 20}, 1});
    require(erase_tip.finish({{28, 20}, 1}) && !d.layers[2].appearance.coverage(20, 20) &&
                source.same_pixels(pixels(d, 2)),
            "material eraser did not hide a painted mask");
    doc.undo();
    require(d.layers[2].appearance.coverage(20, 20), "material mask undo");
    doc.undo();
    require(!d.layers[2].appearance.coverage(20, 20), "mask brush undo");
}
}  // namespace
int main() try {
    lab_lightness();
    monochrome_planes();
    compositing();
    merge_artwork();
    folder_tree();
    linked_masks();
    filter_masks();
    thumbnail_coverage();
    protected_ink();
    dot_screen();
    std::cout << "Layer composition, masks, locks and archive round trip passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
