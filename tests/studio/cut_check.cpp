#include "support.hpp"
#include "thumbnail.hpp"
#include "retas/brush/dga.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/studio/motion.hpp"
#include "retas/studio/render.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/retas_resources.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <bit>
#include <iostream>
#include <cctype>
#include <charconv>

using namespace retas;
using namespace retas::studio;
namespace {
std::vector<PreviewPixel> render(RenderService& service, const Drawing& d) {
    auto& doc = *d.document;
    auto& data = doc.data;
    const Rect page{0, 0, data.base.width(), data.base.height()};
    const RenderKey key{{d.id, doc.state_generation()}, page};
    service.submit(key, doc, true);
    auto reply = service.wait();
    if (!reply.error.empty())
        throw std::runtime_error(reply.error);
    require(reply.key == key, "preview identity");
    const auto oracle = PreviewScene(data).render_layers(page);
    if (oracle.pixels() != reply.pixels) {
        const auto offset = std::ranges::mismatch(oracle.pixels(), reply.pixels).in1 - oracle.pixels().begin();
        throw std::runtime_error("parallel preview first difference at " + std::to_string(offset));
    }
    return std::move(reply.pixels);
}
void stroke(Project& p, double y, StrokeOptions opts) {
    opts.pen.width_px = 3;
    opts.pen.sampling = false;
    opts.pen.pressure = true;
    Gesture pen(p, opts, {{6, y}, .3});
    for (auto x : {8, 11, 20, 27, 34})
        pen.append({{double(x), y}, .8});
    require(pen.finish({{39, y}, .4}), "pen did not complete");
}
auto geometry(const DocumentData& data) {
    const auto& owner = data.layers.at(data.current_layer);
    return brush::drawing_strokes(owner, std::size_t(owner.current_plane));
}
void compare_strokes(const auto& expected, const DocumentData& data, const char* stage) {
    auto actual = geometry(data);
    if (actual == expected)
        return;
    const auto fail = [&](std::string detail) { throw std::runtime_error(std::string(stage) + " " + detail); };
    if (actual.size() != expected.size())
        fail("line count");
    for (std::size_t n = 0; n < actual.size(); ++n) {
        const auto& a = actual[n];
        const auto& b = expected[n];
        const auto id = "LC " + std::to_string(a.line) + " ";
        if (a.line != b.line)
            fail(id + "order");
        if (a.half_width_bits != b.half_width_bits)
            fail(id + "base width");
        if (a.spans != b.spans) {
            if (a.spans.size() != b.spans.size())
                fail(id + "segment count");
            for (std::size_t j = 0; j < a.spans.size(); ++j) {
                const auto& left = a.spans[j];
                const auto& right = b.spans[j];
                if (left == right)
                    continue;
                auto text = id + "MC " + std::to_string(left.model) + " SC " + std::to_string(left.subcurve) + " ";
                if (left.width != right.width)
                    fail(text + "width nodes");
                if (left.control_x != right.control_x || left.control_y != right.control_y)
                    fail(text + "control point");
                if (left.selector != right.selector)
                    fail(text + "direction");
                fail(text + "endpoints, flags or identities");
            }
        }
    }
    for (std::size_t n = 0; n < actual.size(); ++n)
        if (actual[n].color != expected[n].color) {
            auto* plane = data.active_plane();
            fail("LC " + std::to_string(actual[n].line) + " color " + std::to_string(expected[n].color) + " -> " +
                 std::to_string(actual[n].color) + " plane=" + std::to_string(plane->common.color) +
                 " fixed=" + std::to_string(plane->common.flags[4]));
        }
}
void compatible_image(Project& p, DrawingId id, const fs::path& destination, const DocumentData& reopened) {
    const auto codecs = default_batch_image_codecs();
    const auto* png = codecs.find("png");
    require(png && png->decode, "PNG decoder required for delivery checks");
    auto copy = destination;
    copy.replace_extension(".png");
    const auto key = p.key(id);
    p.export_png(id, copy).get();
    const auto& live = *p.drawing(id).document;
    require(p.current(key) && live.can_redo() && !live.modified() && live.path == fs::absolute(destination),
            "compatible image changed source or history");
    auto decoded = png->decode("png", read_file(copy), {});
    const auto* image = decoded.data.active_plane();
    // Construct the expected image independently from the saved ownership
    // lists. Moving a line can leave a different RGB value in its LC record.
    auto expected = reopened;
    for (auto& layer : expected.layers) {
        if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000))
            continue;
        auto graph = decode_vector_line_archive(layer);
        std::map<int, VectorLine*> by_id;
        for (auto& line : graph.lines)
            by_id.emplace(line.index, &line.value);
        for (const auto& plane : layer.planes) {
            if (!plane.common.flags[1] || (plane.family != 0x21210001 && plane.family != 0x21220001))
                continue;
            for (int id : vector_line_plane_references(plane))
                by_id.at(id)->color = plane.common.color | 0xffff000000000000ull;
        }
        layer.specific = encode_vector_line_archive(graph);
    }
    require(image && image->raster && image->raster->same_pixels(render_retas_image_base(expected, 32)),
            "decoded PNG differs from the reopened drawing's plane inks");
}
std::size_t editable(RenderService& renderer,
                     Project& p,
                     const Drawing& drawing,
                     const fs::path& destination,
                     const std::vector<PreviewPixel>& base,
                     bool delivery,
                     const StrokeOptions& options) {
    auto& d = *drawing.document;
    const auto& layer = d.data.layers.at(d.data.current_layer);
    const auto& plane = layer.planes.at(layer.current_plane);
    require(!layer.opaque && !plane.opaque && layer.common.flags[1] && plane.common.flags[1],
            "inactive line target");
    const auto ids = [&] { return vector_line_plane_references(*d.data.active_plane()); };
    const auto n = ids().size();
    stroke(p, 18, options);
    const auto first = ids();
    require(first.size() == n + 1, "first pen line count");
    auto controls = geometry(d.data);
    auto expected = render(renderer, drawing);
    require(expected != base, "pen added a line but no visible pixels");
    stroke(p, 34, options);
    require(ids().size() == n + 2, "second pen line count");
    p.step(1);
    require(p.active_id() != drawing.id, "no second drawing to switch to");
    p.step(-1);
    require(p.active_id() == drawing.id && d.can_undo(), "history did not follow the drawing");
    d.undo();
    require(ids() == first && d.can_redo(), "wrong line identities after undo");
    // VecDraw replay applies the receiving child's color to every owned
    // line (Stylos 0x627470 -> 0x632E80). Verify the exact expected result.
    const auto child_color = d.data.active_plane()->common.color;
    std::size_t changed_colors{};
    for (auto& line : controls) {
        changed_colors += line.color != child_color;
        line.color = child_color;
    }
    compare_strokes(controls, d.data, "undo");
    require(render(renderer, drawing) == expected, "undo altered preview");
    p.save(drawing.id, destination);
    auto other = Project::open(destination);
    const auto& reopened = other.active();
    require(vector_line_plane_references(*reopened.document->data.active_plane()) == first,
            "reopen changed line identities");
    compare_strokes(controls, reopened.document->data, "reopen");
    require(d.data.active_plane()->common.color == reopened.document->data.active_plane()->common.color,
            "plane color changed");
    require(render(renderer, reopened) == expected, "DGA reopen altered preview");
    if (delivery) {
        const auto match = match_dga_preview(reopened.document->data);
        require(match.has_value(), "edited DGA contains a stale or incomplete preview");
        compatible_image(p, drawing.id, destination, reopened.document->data);
    }
    return changed_colors;
}
bool select_layer(Project& project) {
    auto& d = project.active().document->data;
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        auto& l = d.layers[i];
        if (l.opaque || !l.common.flags[1] || l.common.flags[0] ||
            (l.family != 0x22100000 && l.family != 0x24400000))
            continue;
        for (int k = int(l.planes.size()) - 1; k >= 0; --k) {
            const auto& p = l.planes[k];
            if ((p.family == 0x21210001 || p.family == 0x21220001) && !p.opaque && p.common.flags[1] &&
                !p.common.flags[0]) {
                project.select_plane(i, std::size_t(k));
                return true;
            }
        }
    }
    return false;
}
// Use one new pressure stroke on the actual drawing plane. Only this
// controlled stroke has known coordinates and width. Existing lines remain
// in the graph, so replay and save still exercise the production drawing.
void exercise_brush(
    RenderService& worker, Project& p, const Drawing& item, const fs::path& destination, StrokeOptions options) {
    auto& doc = *item.document;
    const auto existing = vector_line_plane_references(*doc.data.active_plane());
    stroke(p, 18, options);
    const auto original = geometry(doc.data);
    const auto it = std::ranges::find_if(
        original, [&](const auto& v) { return std::ranges::find(existing, v.line) == existing.end(); });
    require(it != original.end() && original.size() == existing.size() + 1, "calibration stroke identity");
    const int id = it->line;
    const auto find_stroke = [id](const auto& strokes) -> const brush::NativeStroke& {
        auto match = std::ranges::find(strokes, id, &brush::NativeStroke::line);
        require(match != strokes.end(), "lost calibration stroke");
        return *match;
    };
    require(!it->spans.empty() && std::ranges::any_of(it->spans, [](const auto& s) { return !s.width.empty(); }),
            "missing pressure width nodes");
    options.tool = Tool::Push;
    options.push.mode = LinePushMode::Translate;
    options.push.area_px = 2;
    Gesture push(p, options, {{20, 18}, 1});
    require(push.append({{20, 21}, 1}).has_value() && geometry(doc.data) == original,
            "held push must preview without editing");
    require(push.finish({{20, 25}, 1}), "line push missed calibration stroke");
    auto shifted = geometry(doc.data);
    auto expected = it->spans;
    for (auto& span : expected) {
        span.y0 += 7 * 16;
        span.y1 += 7 * 16;
        span.control_y += 7 * 16;
    }
    require(find_stroke(shifted).spans == expected, "translation changed spans or width keys");
    options.tool = Tool::Width;
    options.width.const_px = 7;
    options.width.whole_line = 1;
    Gesture width(p, options, {{17, 22}, 1});
    require(width.finish({{23, 28}, 1}), "width edit missed calibration stroke");
    auto wide = geometry(doc.data);
    require(find_stroke(wide).half_width_bits == std::bit_cast<std::uint32_t>(56.f),
            "base width is not seven pixels");
    options.tool = Tool::Eraser;
    options.eraser.width_px = 5;
    options.eraser.vector_eraser_type = 1;
    Gesture erase(p, options, {{20, 14}, 1});
    erase.append({{20, 25}, 1});
    require(erase.finish({{20, 36}, 1}), "whole stroke eraser missed");
    const auto erased = geometry(doc.data);
    require(std::ranges::find(erased, id, &brush::NativeStroke::line) == erased.end(),
            "whole stroke survived erasure");
    if (p.drawings().size() > 1) {
        p.step(1);
        require(p.active_id() != item.id, "failed to switch drawings after erasing");
        p.step(-1);
    }
    require(p.active_id() == item.id && doc.can_undo(), "lost brush history");
    const auto color = doc.data.active_plane()->common.color;
    for (auto& line : wide)
        line.color = color;
    doc.undo();
    compare_strokes(wide, doc.data, "undo eraser");
    doc.undo();
    for (auto& line : shifted)
        line.color = color;
    compare_strokes(shifted, doc.data, "undo width");
    doc.redo();
    compare_strokes(wide, doc.data, "redo width");
    const auto prior = render(worker, item);
    p.save(item.id, destination);
    auto copy = Project::open(destination);
    compare_strokes(wide, copy.active().document->data, "brush reopen");
    require(render(worker, copy.active()) == prior, "brush pixels changed on reopen");
    require(doc.can_redo(), "save discarded eraser redo");
}
int cut(RenderService& worker,
        const fs::path& input,
        unsigned cp,
        std::string_view mode,
        const StrokeOptions& options) {
    Temporary temporary;
    auto p = Project::open(input, {{cp}});
    int total = 0, previews = 0, edited = 0, unavailable = 0, failed = 0, refs = 0, affected = 0;
    std::size_t recolored{};
    std::cout << "CUT " << input.filename().string() << " resident=" << p.drawings().size()
              << " frames=" << (p.sheet() ? p.sheet()->data().general.frame_count : 0) << std::endl;
    const auto report = p.exposure_report();
    std::cout << "EXPOSURES resolved=" << report.resolved << "/" << report.numbered
              << " unmatched_labels=" << report.missing.size() << std::endl;
    if (mode == "registrations") {
        for (const auto& m : report.missing)
            std::cout << (m.first.bank == ScoreBank::Primary ? "Key " : "Inbetween ") << m.track_name << " ["
                      << m.label << "] first_frame=" << m.first.frame + 1 << " occurrences=" << m.occurrences
                      << '\n';
        return 0;
    }
    for (const auto& item : p.drawings()) {
        if (!item.document->data.dga) {
            try {
                render(worker, item);
                ++refs;
            } catch (const std::exception& e) {
                ++failed;
                std::cout << "REF_FAIL " << item.name << " " << e.what() << std::endl;
            }
            continue;
        }
        ++total;
        auto source = item.document->path.lexically_relative(p.root());
        try {
            p.activate(item.id);
            auto base = render(worker, item);
            ++previews;
            if (!select_layer(p)) {
                ++unavailable;
                std::cout << "NO_VECTOR " << item.name << std::endl;
                continue;
            }
            const auto output = temporary.path / (std::to_string(item.id) + ".dga");
            if (mode == "brush") {
                exercise_brush(worker, p, item, output, options);
                ++edited;
                continue;
            }
            const auto changed = editable(worker, p, item, output, base, mode == "delivery", options);
            affected += changed != 0;
            recolored += changed;
            ++edited;
        } catch (const std::exception& e) {
            ++failed;
            std::cout << "FAIL " << source.string() << " " << e.what() << std::endl;
        }
    }
    std::cout << "RESULT total=" << total << " preview=" << previews << " refs=" << refs
              << " labels=" << report.resolved << "/" << report.numbered << " edited=" << edited
              << " png=" << (mode == "delivery" ? edited : 0) << " replay_color_drawings=" << affected
              << " recolored_lines=" << recolored << " no_vector=" << unavailable << " failed=" << failed
              << std::endl;
    return failed || unavailable || !edited ? 1 : 0;
}
int exchange(const fs::path& input, unsigned cp) {
    Temporary temp;
    auto p = Project::open(input, {{cp}});
    require(p.sheet(), "no exposure sheet");
    const auto original = p.sheet()->data();
    int failed = 0;
    for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
        auto leaf = bank == ScoreBank::Primary ? "original.xdts" : "animation.xdts";
        try {
            const auto path = temp.path / leaf;
            p.export_sheet(path, bank);
            auto q = Project::open(path, {{cp}});
            const auto& expected = layers(original, bank);
            const auto& actual = layers(q.sheet()->data(), bank);
            require(expected.size() == actual.size(), "track count differs");
            std::size_t checked = 0;
            for (std::size_t n = 0; n < expected.size(); ++n) {
                require(expected[n].name == actual[n].name, "track name differs");
                require(expected[n].cells.size() == actual[n].cells.size(), "duration differs");
                for (std::size_t f = 0; f < expected[n].cells.size(); ++f) {
                    if (exposure(expected[n].cells[f], p.encoding()) != exposure(actual[n].cells[f], q.encoding()))
                        throw std::runtime_error("Exposure differs at row " + std::to_string(n + 1) + ", frame " +
                                                 std::to_string(f + 1));
                    ++checked;
                }
            }
            require(!p.import_sheet({read_file(path)}, bank), "unchanged bank import changed native data");
            require(original == p.sheet()->data(), "native metadata changed on import");
            std::cout << leaf << " tracks=" << expected.size() << " cells=" << checked << std::endl;
        } catch (const std::exception& e) {
            ++failed;
            std::cout << "XDTS_FAIL " << leaf << " " << e.what() << std::endl;
        }
    }
    try {
        auto native = temp.path / "roundtrip.sxf";
        p.save_sheet(native);
        auto reopened = ScoreDocument::open(native);
        require(original == reopened.data(), "native SXF fields differ after reopening");
        std::cout << "SXF OK" << std::endl;
    } catch (const std::exception& e) {
        ++failed;
        std::cout << "SXF_FAIL " << e.what() << std::endl;
    }
    return failed ? 1 : 0;
}
int raster(RenderService& worker, const fs::path& root) {
    auto codecs = default_batch_image_codecs();
    int total{}, failed{};
    for (auto& e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file() || e.is_symlink() || e.path().filename().string().starts_with('.'))
            continue;
        auto ext = e.path().extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (ext != ".tga" && ext != ".jpg" && ext != ".jpeg" && ext != ".png" && ext != ".bmp" && ext != ".tif" &&
            ext != ".tiff")
            continue;
        ++total;
        try {
            auto type = ext.substr(1);
            const auto* codec = codecs.find(type);
            require(codec && codec->decode, "no raster decoder");
            auto image = codec->decode(type, read_file(e.path()), {});
            Drawing d;
            d.id = total;
            d.document = std::make_shared<Document>(std::move(image.data));
            render(worker, d);
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "IMAGE_FAIL " << e.path().lexically_relative(root).string() << ' ' << error.what()
                      << std::endl;
        }
    }
    std::cout << "IMAGES " << root.filename().string() << " total=" << total << " failed=" << failed << std::endl;
    return failed ? 1 : 0;
}
} // namespace
int main(int argc, char** argv) {
    if (argc < 4)
        return 2;
    try {
        RenderService worker(argv[1]);
        if (std::string_view(argv[2]) == "motion") {
            if (argc < 6 || argc > 7)
                throw std::invalid_argument("motion <cut> <first> <last> [code-page]");
            auto first = std::stoul(argv[4]), last = std::stoul(argv[5]);
            if (!first || first > last)
                throw std::invalid_argument("Invalid motion range");
            unsigned cp = argc > 6 ? unsigned(std::stoul(argv[6])) : 65001;
            auto project = Project::open(argv[3], {{cp}});
            auto sheet = project.sheet();
            require(sheet && last <= unsigned(sheet->data().general.frame_count), "Unknown sheet or frame");
            std::vector<MotionTrack> tracks;
            for (std::size_t row = 0; row < layers(sheet->data(), ScoreBank::Derived).size(); ++row)
                tracks.emplace_back(ScoreBank::Derived, row);
            auto plan = MotionPlan::capture(project, tracks, first - 1, last - 1);
            const auto& frames = plan.result;
            std::cout << "MOTION " << frames.width << "x" << frames.height
                      << " drawings=" << project.drawings().size() << " distinct=" << frames.unique.size()
                      << std::endl;
            for (std::size_t n = 0; n < frames.frames.size(); ++n) {
                auto& group = frames.unique.at(frames.frames[n]);
                std::cout << "FRAME " << n + first << " " << frames.frames[n] << (group.missing ? " MISSING" : "");
                for (auto id : group.drawings)
                    std::cout << " " << project.drawing(id).name;
                std::cout << std::endl;
            }
            std::size_t failed{};
            for (auto k : frames.sources) {
                auto& d = project.drawing(k.id);
                auto& src = d.document->data;
                for (std::size_t i=0; i<src.layers.size(); ++i) {
                    const auto& layer = src.layers[i];
                    if (layer.opaque || (layer.family != 0x22100000 && layer.family != 0x24400000 && layer.family != 0x20000200))
                        continue;
                    const auto archive = decode_vector_line_archive(layer);
                    for (const auto& sc : archive.subcurves) {
                        const auto& v = sc.value;
                        if (v.vertex_a < 0 || v.vertex_a != v.vertex_b)
                            continue;
                        auto model=std::ranges::find(archive.models, v.model, &VectorPoolRecord<VectorModelCurve>::index);
                        std::cout << "COLLAPSED " << d.name << " layer=" << i+1 << " model=" << v.model
                                  << " curve=" << sc.index << " vertex=" << v.vertex_a
                                  << " widths=" << v.scales.size();
                        if (model != archive.models.end())
                            std::cout << " line=" << model->value.line << " segments=" << model->value.subcurves.size();
                        std::cout << std::endl;
                    }
                }
                for (bool movie : {false, true}) {
                    RenderKey key{k, {0, 0, src.base.width(), src.base.height()}};
                    key.motion_check = movie;
                    try {
                        worker.submit(key, *d.document, true);
                        auto out = worker.wait();
                        if (!out.error.empty())
                            throw std::runtime_error(out.error);
                        require(out.key == key, "Wrong preview key");
                        auto filled = std::ranges::count_if(out.pixels, [](auto c) { return c.a != 0; });
                        std::cout << (movie ? "MOTION_CEL " : "DRAWING ") << d.name << " filled=" << filled
                                  << " layers=" << src.layers.size() << std::endl;
                    } catch (const std::exception& e) {
                        ++failed;
                        std::cerr << "FAILED " << d.name << " motion=" << movie << " " << e.what() << std::endl;
                        PreviewOptions opts;
                        opts.motion_check = opts.stylos_score_pixels = movie;
                        for (std::size_t i = 0; i < src.layers.size(); ++i) {
                            auto single = src;
                            single.layers = {src.layers[i]};
                            single.current_layer = 0;
                            try {
                                (void)PreviewScene(single, nullptr, {}, opts).render_layers(key.region);
                            } catch (const std::exception& e) {
                                std::cerr << "layer " << i + 1 << " family=" << std::hex << src.layers[i].family
                                          << std::dec << " " << e.what() << std::endl;
                            }
                        }
                    }
                }
            }
            std::atomic_size_t ready{};
            auto clip = std::move(plan).render(argv[1], 2, {960, 540, true}, {}, ready);
            require(ready == clip.unique.size() && clip.images.size() == clip.unique.size(),
                    "Incomplete playback frames");
            std::cout << "PLAYBACK " << clip.frames.size() << " frames, " << ready.load() << " exposures"
                      << std::endl;
            return failed ? 1 : 0;
        }
        if (std::string_view(argv[2]) == "images")
            return raster(worker, argv[3]);
        const std::string_view mode(argv[2]);
        unsigned cp = 65001;
        StrokeOptions options;
        options.pen.input_platform = desktop_input_platform;
        const bool editing = mode == "cut" || mode == "brush" || mode == "delivery";
        for (int i = 4; i < argc; ++i) {
            const std::string_view token(argv[i]);
            if (editing && token == "--tablet")
                options.tablet = true;
            else if (editing && token == "--stylos-platform" && i + 1 < argc)
                options.pen.input_platform = stylos_platform(argv[++i]);
            else {
                const auto end = token.data() + token.size();
                const auto parsed = std::from_chars(token.data(), end, cp);
                if (i != 4 || parsed.ec != std::errc{} || parsed.ptr != end)
                    throw std::invalid_argument(
                        "Expected [code page] [--tablet] [--stylos-platform win32|mac-i386]");
            }
        }
        if (editing)
            std::cout << "INPUT "
                      << (options.pen.input_platform == StylosInputPlatform::MacI386 ? "mac-i386" : "win32")
                      << " tablet=" << options.tablet << std::endl;
        if (mode == "exchange")
            return exchange(argv[3], cp);
        if (mode == "thumbnails") {
            auto project = Project::open(argv[3], {{cp}});
            int passed{}, failed{};
            for (const auto& item : project.drawings()) {
                const auto& base = item.document->data.base;
                const int width = base.width(), height = base.height();
                try {
                    // Derive bounds by fitting the dominant dimension first.
                    const bool wide = 120LL * width >= 184LL * height;
                    const auto w = std::min(width, wide ? 184 : std::max(1, int(120LL * width / height)));
                    const auto h = std::min(height, wide ? std::max(1, int(184LL * height / width)) : 120);
                    test::check_thumbnail(worker, item, {0, 0, width, height}, 184, 120, w, h);
                    ++passed;
                } catch (const std::exception& error) {
                    std::cout << "THUMBNAIL_FAIL " << item.name << " " << error.what() << std::endl;
                    ++failed;
                }
            }
            std::cout << "THUMBNAILS checked=" << passed + failed << " matched=" << passed << " failed=" << failed
                      << std::endl;
            return passed && !failed ? 0 : 1;
        }
        if (mode == "embedded") {
            auto p = Project::open(argv[3], {{cp}});
            int checked = 0, matched = 0, minimum = 0, full = 0;
            for (const auto& item : p.drawings())
                if (item.document->data.dga) {
                    ++checked;
                    if (auto options = match_dga_preview(item.document->data)) {
                        ++matched;
                        minimum += options->minimum_line_width;
                        full += options->v5_compatible;
                        if (options->minimum_line_width)
                            std::cout << "MINIMUM_WIDTH " << item.name << std::endl;
                    } else
                        std::cout << "UNMATCHED_PREVIEW " << item.name << std::endl;
                }
            std::cout << "EMBEDDED checked=" << checked << " matched=" << matched << " minimum=" << minimum
                      << " full=" << full << std::endl;
            return checked && checked == matched ? 0 : 1;
        }
        if (mode != "cut" && mode != "delivery" && mode != "brush" && mode != "registrations")
            throw std::invalid_argument(
                "Expected cut, delivery, brush, thumbnails, embedded, images, exchange or registrations");
        return cut(worker, argv[3], cp, mode, options);
    } catch (const std::exception& e) {
        std::cerr << "CUT_ERROR " << e.what() << std::endl;
        return 2;
    }
}
