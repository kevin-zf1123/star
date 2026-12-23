#include "../../src/io/cel/render_input.hpp"
#include "../../src/tools/brush/edge_window.hpp"
#include "../../src/tools/brush/effects.hpp"
#include "../../src/tools/brush/plot.hpp"
#include "../../src/tools/brush/scatter.hpp"
#include "retas/brush/csp_path.hpp"
#include "../../src/tools/brush/input_filter.hpp"
#include "../../src/tools/brush/revision.hpp"
#include "../../src/tools/brush/taper.hpp"
#include "retas/layer_plane.hpp"
#include "retas/brush/pressure.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/studio/session.hpp"
#include "retas/preview.hpp"
#include "support.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <iostream>
#include <numbers>
#include <algorithm>
using namespace retas;
using namespace retas::brush;
using namespace retas::studio;
namespace {
void closely_spaced_samples() {
    auto style = std::make_shared<Style>();
    style->aa = 2;
    style->size = 6;
    style->continuous = true;
    style->stabilization = 3;
    style->adjust_velocity = true;
    style->flick = 4;
    auto& width = style->control(Channel::Size);
    width.flags = 16;
    width.minimum = .2;
    width.pressure.points = {{0, 0}, {1, 1}};
    auto& flow = style->control(Channel::Flow);
    flow.flags = 16 | 64;
    flow.pressure.points = width.pressure.points;
    flow.speed.points = {{0, 1}, {1, .15}};
    Stroke line;
    line.style = style;
    line.device = ContactSource::Tablet;
    line.input_zoom = 24.;
    line.diameter = style->size;
    line.color = Pixel::rgba8(21, 46, 114);
    for (bool taper : {false, true}) {
        style->end = taper;
        style->end_length = 4;
        style->taper = {{1001, .15}};
        Engine full(Raster(130, 80), line, true);
        for (int i = 0; i <= 800; ++i) {
            double x = 10. + .01 * i + 10 * (i / 80);
            double y = 32. + .1 * std::sin(.2 * i);
            Sample q{x, y, (i % 8 + 2) / 10., 5., 6., .25 * i, 1000000ull + 4000000ull * i};
            full.append(q);
            if (i % 20 == 0) {
                q.pulses = 1;
                full.append(q);
            }
            if (i % 31 == 0)
                (void)full.result();
        }
        full.finish();
        line.path = std::make_shared<VectorStroke>(full.path());
        require(line.path->keys.size() == line.path->geometry.spans.size() + 1, "subpixel collapse lost width keys");
        std::uint32_t deposits{};
        for (const auto& key : line.path->keys)
            deposits += key.pulses;
        require(deposits == 41, "subpixel movement dropped stationary spray events");
        Engine replay(Raster(130, 80), line, true);
        require(replay.result().same_pixels(full.result()), "subpixel material replay changed with grid collapse");
        line.path.reset();
    }
}
void tilt_widths() {
    for (bool vector : {false, true}) {
        auto width = [&](double tilt, double pressure) {
            auto project = Project::create(240, 176, 144, 1, vector);
            auto& doc = *project.active().document;
            auto style = std::make_shared<Style>();
            style->size = 20;
            style->aa = 0;
            auto& d = style->control(Channel::Size);
            d.flags = 16 | 32;
            d.tilt_min = 1.;
            d.tilt_max = 4.;
            d.tilt.points = {{0, 1}, {1, 0}};
            d.pressure.points = {{0, 0}, {1, 1}};
            Stroke line;
            line.style = style;
            line.device = ContactSource::Tablet;
            line.diameter = style->size;
            line.color = Pixel::rgba8(0, 0, 0);
            Contact contact(doc, line);
            for (int i = 0; i < 36; ++i)
                contact.append({30. + 5 * i, 88, pressure, tilt, 0, 0, 1000000ull + 4000000ull * i});
            require(contact.finish({210, 88, pressure, tilt, 0, 0, 145000000ull}, "Tilt"), "no tilted stroke");
            const auto& image = ink_layer(doc.data)->rendered;
            int diameter = 0;
            for (int y = 0; y < 176; ++y)
                diameter += image.pixel(120, y).a > 32767;
            return diameter;
        };
        const auto upright = width(0, 1), angled = width(45, 1), low = width(81, 1), light = width(45, .5);
        std::cout << (vector ? "Vector" : "Raster") << " 20px tilt widths " << upright << ", " << angled << ", " << low
                  << ", half pressure " << light << '\n';
        require(std::abs(upright - 20) <= 1 && std::abs(angled - 50) <= 1 && std::abs(low - 74) <= 1 &&
                    std::abs(light - 25) <= 1,
                "tilt enlargement clipped or discarded pressure");
    }
}
void input_axes() {
    using namespace retas::brush::input;
    Style base;
    base.adjust_velocity = true;
    auto q = [](double x, double pressure, std::uint64_t t) { return Sample{x, 26., pressure, 0, 0, 0, t * 1000000}; };
    Filter velocity(base, ContactSource::Tablet, 1.);
    require(velocity.feed(q(0, 1, 10)).velocity == 0 && velocity.feed(q(4, 1, 20)).velocity == .1 &&
                velocity.feed(q(12, 1, 40)).velocity == .1 && velocity.feed(q(20, 1, 60)).velocity == .1,
            "velocity must read the first timestamp before rolling the history");
    require(velocity.feed(q(1000, 1, 60)).velocity == 1 && velocity.feed(q(999, 1, 30)).velocity == 0,
            "velocity saturation and reordered input timestamps");
    Filter reversal(base, ContactSource::Tablet, 1.);
    reversal.feed(q(0, 1, 10));
    reversal.feed(q(4, 1, 20));
    require(reversal.feed(q(0, 1, 30)).velocity == .1, "a moving pen reversed direction at zero reported speed");
    Filter precise(base, ContactSource::Tablet, 1.);
    precise.feed(q(0, 1, 10));
    auto half = q(1, 1, 10);
    half.time_ns += 500'000;
    require(precise.feed(half).velocity == .5, "submillisecond pen interval was truncated before velocity calculation");
    Filter pointer(base, ContactSource::Pointer, 2.);
    pointer.feed(q(0, 1, 10));
    require(pointer.feed(q(25, 1, 20)).velocity == .5, "pointer velocity should follow logical distance");
    Filter timeless(base, ContactSource::Tablet, 2.);
    timeless.feed(q(0, 1, 0));
    require(timeless.feed(q(5, 1, 20)).velocity == .5, "missing tablet clock");
    Filter crossing(base, ContactSource::Tablet, 1.);
    crossing.feed(q(1, .75, 11));
    crossing.feed(q(8, .125, 16));
    auto end = crossing.feed(q(21, 0, 21));
    require(end.x == 13 && end.pressure == 0 && crossing.release().empty(),
            "negative release prediction must land at pressure zero");
    base.flick = 4;
    Filter rate(base, ContactSource::Tablet, 1.);
    rate.feed(q(0, 1, 11));
    require(rate.feed(q(5, 0, 16)).pressure == .75, "pressure fell faster than the flick permits");
    base.stabilization = 6;
    base.adaptive_window = true;
    base.stabilize_by_speed = true;
    Filter straight(base, ContactSource::Tablet, 1.), folded(base, ContactSource::Tablet, 1.),
        touch(base, ContactSource::Touch, 1.);
    for (unsigned i = 0; i < 75; ++i) {
        straight.feed(q(.5 * i, 1, i * 4));
        folded.feed(q(.5 * (i % 2), 1, i * 4));
        touch.feed(q(.5 * i, 1, i * 4));
    }
    require(straight.window() > folded.window() && folded.window() == 6 && touch.window() == 6,
            "a slow straight line and tight reversals need distinct tablet windows");
    require(straight.feed(q(105, .5, 2000)).x == 105, "stale samples from before a long pause survived");
    base.stabilization = 3;
    base.stabilize_by_speed = false;
    base.flick = 0;
    Filter fractional(base, ContactSource::Tablet, 1.);
    fractional.feed(q(0, .5, 2));
    auto middle = fractional.feed(q(12, .25, 8));
    require(fractional.window() == 3 && middle.x == 4 && middle.pressure == 1.25 / 3,
            "short history should repeat the oldest available packet");
    auto style = std::make_shared<Style>();
    style->adjust_velocity = true;
    style->flick = 4;
    style->size = 7;
    style->continuous = true;
    auto& width = style->control(Channel::Size);
    width.flags = 16 | 64 | 128;
    width.random_min = .5;
    width.minimum = .02;
    width.pressure.points = {{0, 0}, {1, 1}};
    width.speed.points = {{0, 1}, {1, .25}};
    Stroke line;
    line.style = style;
    line.diameter = style->size;
    line.input_zoom = 1.5;
    line.color = Pixel::rgba8(20, 35, 57);
    auto inspect = [&](ContactSource device, bool vector) {
        line.device = device;
        Engine engine(Raster(314, 60), line, vector);
        auto project = Project::create(314, 60, 144, 1, vector);
        auto& doc = *project.active().document;
        Contact pen(doc, line);
        std::vector<Sample> packet;
        for (unsigned i = 0; i < 85; ++i) {
            auto sample = q(18. + 3.25 * i, device == ContactSource::Tablet ? .75 : 1., 2 + 4 * i);
            if (i > 50)
                sample.y += std::sin(.25 * (i - 50)) * 9.;
            packet.push_back(sample);
            if (i == 41) {
                auto pulse = sample;
                pulse.pulses = 1;
                packet.push_back(pulse);
            }
        }
        for (std::size_t i = 0; i < packet.size(); ++i) {
            pen.append(packet[i]);
            engine.append(packet[i]);
            if (!(i % 3))
                (void)pen.drawing();
            if (!(i % 5))
                (void)engine.result();
        }
        auto seen = engine.result();
        auto up = packet.back();
        if (device == ContactSource::Tablet)
            up.pressure = 0;
        engine.append(up);
        engine.finish();
        require(engine.result().same_pixels(seen), "release at the same position changed the displayed ink");
        require(pen.finish(up, "Input"), "contact failed on release");
        auto& stroke = *ink_layer(doc.data)->strokes.front();
        require(stroke.samples.size() == packet.size() + 1 && stroke.samples[42].pulses == 1,
                "a timing or pressure event was dropped");
        if (vector) {
            const auto& path = *stroke.path;
            require(path.keys.front().velocity == 0 && path.keys.back().velocity > 0 &&
                        std::ranges::count_if(path.keys, [](auto& k) { return k.pulses == 1; }) == 1,
                    "velocity or held events vanished from editable geometry");
            if (device != ContactSource::Tablet)
                require(path.keys.front().pressure == 0 && path.keys.back().pressure == 0,
                        "missing non-pressure flick at a long path endpoint");
        }
        auto archive = encode_ink(doc.data);
        auto reopened = decode_cel(encode_cel(doc.data));
        require(attach_ink(reopened, archive), "input attachment was rejected");
        auto& saved = *ink_layer(reopened)->strokes.front();
        require(saved.device == device && saved.input_zoom == line.input_zoom && saved.style->flick == 4 &&
                    saved.style->adjust_velocity &&
                    ink_layer(doc.data)->rendered.same_pixels(ink_layer(reopened)->rendered),
                "reopened velocity or flick no longer matches the live contact");
        auto malformed = nlohmann::json::from_msgpack(archive);
        require(malformed["version"] == 6, "wrong input version");
        auto& info = malformed["layers"][0]["strokes"][0];
        info["device"] = unsigned(ContactSource::Touch) + 1;
        refused(
            [&] {
                auto copy = decode_cel(encode_cel(doc.data));
                attach_ink(copy, nlohmann::json::to_msgpack(malformed));
            },
            "unknown pen device accepted");
        if (vector) {
            info["device"] = unsigned(device);
            info["keys"][0][9] = 1.5;
            refused(
                [&] {
                    auto copy = decode_cel(encode_cel(doc.data));
                    attach_ink(copy, nlohmann::json::to_msgpack(malformed));
                },
                "out of range measured velocity accepted");
        }
    };
    for (auto d : {ContactSource::Pointer, ContactSource::Touch, ContactSource::Tablet})
        for (bool vector : {false, true})
            inspect(d, vector);
    line.device = ContactSource::Pointer;
    Engine dot(Raster(64, 64), line, true);
    dot.append(q(32, 1, 1));
    auto mark = dot.result();
    dot.finish();
    require(mark.pixel(32, 26).a && dot.result().same_pixels(mark) && dot.path().keys.front().pressure == 1,
            "a stationary non-pressure tap must not vanish before release");
}
void post_correction() {
    using namespace retas::brush::revision;
    auto style = std::make_shared<Style>();
    style->correct = true;
    style->correct_view = true;
    style->correct_speed = false;
    style->correction = 5;
    style->size = 9;
    auto& width = style->control(Channel::Size);
    width.flags = 16;
    width.minimum = .05;
    width.pressure.points = {{0, 0}, {1, 1}};
    require(strength(*style, 1) == 2.5 && strength(*style, 4) == .625, "zoom-scaled correction strength");
    require(!corner({0, 0}, {10, 0}, {20, 3}, 0, 1) && corner({0, 0}, {10, 0}, {10, 10}, .5, 1) &&
                corner({0, 0}, {10, 0}, {8, 0}, 1, 1),
            "corner and reversal classification");
    std::vector<Sample> line;
    for (int i = 0; i <= 60; ++i)
        line.push_back({12. + i * 5., 52., i == 26 ? .12 : .96, 9, 15, 0, 1u + 4000000ull * i});
    auto smooth = apply(line, *style, 1, style->size);
    require(smooth && smooth->anchors.size() < line.size() &&
                std::ranges::any_of(smooth->anchors, [](auto q) { return q.pressure == .12; }),
            "pressure landmark disappeared while reducing a straight stroke");
    auto varied = line;
    for (std::size_t i = 1; i + 1 < varied.size(); ++i)
        varied[i].y += (i % 2 ? 1. : -1.);
    auto coarse = apply(varied, *style, 1., style->size);
    auto strict = apply(varied, *style, 12., style->size);
    require(coarse && (!strict || strict->anchors.size() > coarse->anchors.size()),
            "magnified correction must preserve the visible detail");
    style->correct_speed = true;
    auto slow = apply(varied, *style, 1., style->size);
    require(!slow || slow->anchors.size() > coarse->anchors.size(), "speed-dependent correction ignored slow input");
    style->correct_speed = false;
    style->correct_bezier = true;
    auto fitted = apply(line, *style, 1., style->size);
    require(fitted && fitted->handles.size() + 1 == fitted->anchors.size() &&
                std::ranges::any_of(fitted->anchors, [](auto& s) { return s.pressure == .12; }),
            "Bézier pass failed to reproject the narrow pressure landmark");
    for (bool use_bezier : {false, true})
        for (bool vector : {false, true}) {
            auto settings = std::make_shared<Style>(*style);
            settings->correct_bezier = use_bezier;
            Stroke stroke;
            stroke.style = settings;
            stroke.diameter = settings->size;
            stroke.input_zoom = .75;
            stroke.color = Pixel::rgba8(54, 18, 110);
            Engine engine(Raster(330, 102), stroke, vector);
            auto project = Project::create(330, 102, 144, 1, vector);
            auto& doc = *project.active().document;
            Contact held(doc, stroke);
            for (std::size_t i = 0; i < varied.size(); ++i) {
                engine.append(varied[i]);
                if (i + 1 < varied.size())
                    held.append(varied[i]);
                if (i % 7 == 0) {
                    (void)held.drawing();
                    (void)engine.take_damage();
                }
            }
            auto raw = engine.result();
            (void)engine.take_damage();
            engine.finish();
            const auto changed = engine.take_damage();
            require(changed.width > 0 && changed.height > 0 && !engine.result().same_pixels(raw),
                    "enabled post correction left the original wiggle on release");
            for (int y = 0; y < 102; ++y)
                for (int x = 0; x < 330; ++x)
                    if (raw.pixel(x, y) != engine.result().pixel(x, y))
                        require(changed.contains(x, y), "old or revised pixel was omitted from publication");
            auto& result = engine.path();
            require(result.geometry.spans.size() < (varied.size() - 1) * 2 &&
                        result.geometry.spans.front().x0 == 12 * 16 && result.geometry.spans.back().x1 == 312 * 16,
                    "revision removed an endpoint or retained all input knots");
            const auto pixels = engine.result();
            engine.finish();
            require(engine.take_damage().width == 0 && pixels.same_pixels(engine.result()),
                    "a second finish applied the correction again");
            require(held.finish(varied.back(), "Correction"), "contact lost corrected ink");
            auto encoded = encode_ink(doc.data);
            auto root = nlohmann::json::from_msgpack(encoded);
            require(root.at("version") == 6, "missing revision metadata");
            auto native = decode_cel(encode_cel(doc.data));
            require(attach_ink(native, encoded), "cannot attach corrected stroke");
            const auto* loaded = ink_layer(native);
            require(loaded && loaded->rendered.same_pixels(ink_layer(doc.data)->rendered) &&
                        loaded->strokes.front()->input_zoom == stroke.input_zoom &&
                        loaded->strokes.front()->style->correct_bezier == use_bezier &&
                        loaded->strokes.front()->samples.size() == varied.size(),
                    "correction settings, samples or texture changed across native reopen");
            if (vector)
                require(loaded->strokes.front()->path->geometry == ink_layer(doc.data)->strokes.front()->path->geometry,
                        "reapplied correction to editable DGA geometry");
            doc.undo();
            require(!ink_layer(doc.data), "corrected ink not undone");
            doc.redo();
            require(ink_layer(doc.data)->rendered.same_pixels(loaded->rendered), "corrected redo changed output");
            root["layers"][0]["strokes"][0]["inputZoom"] = 0.;
            refused(
                [&] {
                    auto copy = decode_cel(encode_cel(doc.data));
                    attach_ink(copy, nlohmann::json::to_msgpack(root));
                },
                "zero input zoom accepted for post correction");
        }
    // Older documents may already carry the dormant preference in a style.
    Stroke legacy;
    legacy.input_zoom = 0;
    legacy.style = style;
    legacy.diameter = style->size;
    legacy.color = Pixel::rgba8(83, 27, 98);
    auto old = Project::create(330, 102, 144, 1, false);
    Contact contact(*old.active().document, legacy);
    for (std::size_t i = 0; i + 1 < varied.size(); ++i)
        contact.append(varied[i]);
    require(contact.finish(varied.back(), "Old preset"), "failed to record old stroke");
    auto bytes = encode_ink(old.active().document->data);
    auto old_file = decode_cel(encode_cel(old.active().document->data));
    require(attach_ink(old_file, bytes) && !ink_layer(old_file)->strokes.front()->revises() &&
                ink_layer(old_file)->rendered.same_pixels(ink_layer(old.active().document->data)->rendered),
            "reopening an older raster stroke unexpectedly applied post correction");
}
void profile_upgrade() {
    Temporary dir;
    auto path = dir.path / "profile.msgpack";
    {
        auto eraser = std::make_shared<Style>();
        eraser->blend = Composite::Erase;
        eraser->erase_all = true;
        eraser->erase_scope = retas::studio::EraseScope::Group;
        save_library(path, {{"test-erase", "Group eraser", eraser}});
        auto loaded = read_library(path).at(0).style;
        require(loaded->erase_all && loaded->erase_scope == retas::studio::EraseScope::Group,
                "material eraser lost scope");
    }
    auto installed = std::make_shared<Style>();
    installed->continuous = true;
    installed->start_unit = 2;
    installed->control(Channel::Blur).flags = 16;
    installed->control(Channel::Blur).pressure.points = {{0, 0}, {1, 1}};
    Library presets{{"ink-test", "factory", installed}};
    auto local = std::make_shared<Style>();
    local->size = 31;
    local->blend = Composite::Normal;
    save_library(path, {{"ink-test", "my settings", local}});
    auto current = read_overrides(path, presets);
    require(!current[0].style->continuous && current[0].style->start_unit == 0,
            "explicit zero in saved settings was overwritten");
    using Json = nlohmann::ordered_json;
    auto data = Json::from_msgpack(read_file(path));
    auto& old = data.at("presets").at(0).at("settings");
    old.erase("continuous");
    old.erase("startUnit");
    old.at("dynamics").erase("blur");
    write_file_atomic(path, Json::to_msgpack(data));
    auto upgraded = read_overrides(path, presets);
    const auto& s = *upgraded[0].style;
    require(s.size == 31 && s.start_unit == 2 && s.continuous && s.control(Channel::Blur).pressure.points.size() == 2 &&
                upgraded[0].title == "my settings" && !read_library(path)[0].style->continuous,
            "missing properties should come from the matching preset only");
}
void tip_samples() {
    // Two visible taps with very different alpha. Both contribute to the
    // pigment, while the uncovered taps only reduce the coverage.
    const Bytes alpha{255, 1, 0, 0};
    const Bytes rgb{255, 0, 0, 0, 0, 255, 0, 255, 0, 255, 255, 255};
    const Bytes gray{0, 255, 255, 255};
    plot::BitmapDab dab{{2, 2, alpha, 0, rgb}, .5, .5, 2, 2, {1, 0}, true};
    std::array<Pixel, 1> output{};
    std::array<std::uint16_t, 1> weights{};
    plot::TipColors colors{output, Pixel::rgba8(255, 0, 0), Pixel::rgba8(0, 0, 255)};
    dab.row(0, 0, weights, 32768, colors);
    require(weights[0] == 32768 * 256 / 1020 && output[0] == Pixel::rgba8(127, 0, 127),
            "AA must average nontransparent pigment separately from coverage");
    dab.row(0, 0, weights, 32768);
    constexpr int white = 255 * (4936 + 9687 + 1891);
    require(weights[0] == std::uint64_t(32768 * 256 / 1020) * (white - 127 * (4936 + 1891)) / white,
            "RGB line tip must use luminance");
    dab.image.tones = gray;
    dab.row(0, 0, weights, 32768, colors);
    require(weights[0] == 32768 * 256 / 1020 && output[0] == Pixel::rgba8(128, 0, 127),
            "gray must interpolate between main and secondary ink");
    plot::TipSample light{129, 1, 0, 0, 1};
    require(light.resolve({}, 1, 1, 2, 0) == 1 && plot::TipSample{516, 4, 0, 0, 4}.resolve({}, 1, 4, 2, 0) == 0,
            "gray coverage rounded at the wrong stage");
    Mask grid;
    grid.width = grid.height = 4;
    grid.pixels.resize(16);
    grid.tones.resize(16, 97);
    grid.pixels[0] = 255;
    grid.pixels[4] = 1;
    grid.pixels[3] = 3;
    grid.tones[0] = 0;
    grid.tones[4] = 255;
    MaskLevels levels(grid);
    require(levels.reduced[0].pixels == std::vector<std::uint8_t>{64, 0, 0, 0} &&
                levels.reduced[0].tones == std::vector<std::uint8_t>{127, 255, 255, 255} &&
                levels.reduced[1].pixels == std::vector<std::uint8_t>{16} &&
                levels.reduced[1].tones == std::vector<std::uint8_t>{127},
            "minified tip included hidden pigment or used premultiplied color");
}
void tip_archive() {
    using Json = nlohmann::ordered_json;
    auto tip = std::make_shared<Mask>();
    tip->width = tip->height = 8;
    tip->pixels.assign(64, 255);
    for (int i = 0; i < 64; ++i)
        tip->tones.insert(tip->tones.end(), {209, 39, 86});
    auto style = std::make_shared<Style>();
    style->tips = {tip};
    style->size = 8;
    style->aa = 2;
    Stroke line;
    line.style = style;
    line.diameter = style->size;
    line.color = Pixel::rgba8(21, 39, 133);
    line.secondary = Pixel::rgba8(205, 227, 46);
    Temporary dir;
    auto file = dir.path / "tips.msgpack";
    save_library(file, {{"dual", "Ink", style}});
    auto config = Json::from_msgpack(read_file(file));
    require(config.at("version") == 2 && read_library(file).front().style->tips.at(0)->tones == tip->tones,
            "RGB payload lost when registering preset");
    for (unsigned depth : {1u, 2u}) {
        auto broken = config;
        broken["assets"][0]["channels"] = depth;
        write_file_atomic(file, Json::to_msgpack(broken));
        refused([&] { read_library(file); }, "inconsistent material channels accepted");
    }
    config["assets"][0]["tones"].get_binary().pop_back();
    write_file_atomic(file, Json::to_msgpack(config));
    refused([&] { read_library(file); }, "truncated material color accepted");
    for (bool ribbon : {false, true})
        for (bool vector : {false, true}) {
            style->ribbon = ribbon;
            auto p = Project::create(324, 100, 144, 1, vector);
            auto& doc = *p.active().document;
            Contact pen(doc, line);
            for (int x = 228; x <= 272; x += 2)
                pen.append({double(x), 40});
            const auto& preview = pen.drawing();
            const auto held = vector ? ink_layer(preview)->rendered : *preview.active_plane()->raster;
            require(pen.finish({280, 40}, "tip"), "colored contact empty");
            auto* ink = ink_layer(doc.data);
            for (int x = 251; x <= 260; ++x) {
                auto c = ink->rendered.pixel(x, 40);
                require(c.a && c == held.pixel(x, 40), "stamp changed across tile boundary on release");
                if (vector)
                    require(c.r == c.g && c.g == c.b, "RGB pigment replaced the vector ink");
                else
                    require(c == Pixel::rgba8(209, 39, 86), "original RGB material lost in raster");
            }
            auto attachment = encode_ink(doc.data);
            auto other = decode_cel(encode_cel(doc.data));
            require(Json::from_msgpack(attachment).at("version") == 7 && attach_ink(other, attachment) &&
                        ink_layer(other)->rendered.same_pixels(ink->rendered) &&
                        ink_layer(other)->strokes[0]->fixed_ink == vector,
                    "native color replay changed ink");
        }
    style->ribbon = false;
    style->tip_color = false;
    save_library(file, {{"mask", "Mask", style}});
    require(!read_library(file).front().style->tip_color, "lost monochrome preference");
    Engine masked(Raster(64, 64), line);
    masked.append({30, 30});
    masked.finish();
    auto mono = masked.result().pixel(30, 30);
    require(mono.r == line.color.r && mono.g == line.color.g && mono.b == line.color.b && mono.a && mono.a < 65535,
            "monochrome mode must color a reduced alpha with main ink");
    auto gray = std::make_shared<Mask>(*tip);
    gray->tones.assign(64, 255);
    auto two_tone = std::make_shared<Style>();
    two_tone->tips = {gray};
    line.style = two_tone;
    Engine secondary(Raster(64, 64), line);
    secondary.append({30, 30});
    secondary.finish();
    require(secondary.result().pixel(30, 30) == line.secondary, "white tip did not use secondary ink");
}
void strip_paths() {
    auto style = std::make_shared<Style>();
    style->ribbon = true;
    style->aa = 0;
    auto image = [](int alpha) {
        auto mask = std::make_shared<Mask>();
        mask->width = 8;
        mask->height = 11;
        mask->pixels.assign(8 * 11, std::uint8_t(alpha));
        return mask;
    };
    style->tips = {image(255), image(85)};
    Stroke line;
    line.style = style;
    line.color = Pixel::rgba8(0, 0, 0);
    line.diameter = style->size = 8;
    auto strip = [&](int end) {
        Engine engine(Raster(320, 100), line);
        engine.append({239, 40});
        require(engine.result().tiles.empty(), "isolated point should only prime a ribbon");
        for (int x = 242; x < end; x += 3) {
            engine.append({double(x), 40});
            (void)engine.result();
        }
        engine.append({double(end), 40});
        auto held = engine.result();
        engine.finish();
        require(engine.result().same_pixels(held), "last partial interval changed on release");
        return held;
    };
    auto result = strip(300);
    for (int x = 239; x < 300; ++x) {
        const bool pale = ((x - 239) / 11) % 2;
        const auto alpha = result.pixel(x, 40).a / 257;
        if (alpha != (pale ? 85 : 255))
            throw std::runtime_error("ribbon seam or cross-tile texture phase at " + std::to_string(x) + " alpha " +
                                     std::to_string(alpha));
    }
    require(!result.pixel(301, 40).a && !result.pixel(245, 35).a, "ribbon exceeded width or endpoint");
    style->pattern_order = 4;
    result = strip(300);
    require(result.pixel(260, 40).a && !result.pixel(261, 40).a, "single-pass material did not stop");
    style->angle = 90;
    line.diameter = 11;
    result = strip(300);
    require(result.pixel(254, 40).a && !result.pixel(255, 40).a, "orientation did not exchange width and length");
    style->pattern_order = 1;
    style->aa = 2;
    style->mirror_x = 3;
    for (bool vector : {false, true}) {
        auto p = Project::create(600, 300, 144, 1, vector);
        auto& doc = *p.active().document;
        Contact g(doc, line);
        for (int i = 0; i < 60; ++i) {
            g.append({10. + i * 9., 150. + 102. * std::cos(i * .24), .82});
            if (i % 7 == 0)
                (void)g.drawing();
        }
        require(g.finish({560, 98, .4}, "ribbon"), "curved ribbon commit");
        auto again = decode_cel(encode_cel(doc.data));
        require(attach_ink(again, encode_ink(doc.data)) && ink_layer(again)->strokes.front()->style->ribbon &&
                    ink_layer(doc.data)->rendered.same_pixels(ink_layer(again)->rendered),
                "ribbon appearance changed during re-open");
    }
}
void held_contact() {
    for (bool vector : {false, true}) {
        auto project = Project::create(180, 110, 144, 1, vector);
        auto& doc = *project.active().document;
        auto style = std::make_shared<Style>();
        style->continuous = true;
        style->size = 18;
        style->flow = .15;
        style->correct = true;
        require(!style->repeats_at_rest(), "post correction did not suppress the timer");
        style->correct = false;
        require(style->repeats_at_rest(), "continuous timer is unavailable");
        StrokeOptions s;
        s.tool = Tool::Ink;
        s.ink_style = style;
        s.ink_title = "timer";
        VectorBrushStrokeSample point{{24, 38}, 1};
        Gesture g(project, s, point);
        auto center = [&]() {
            auto r = g.preview();
            require(r && r->area.contains(24, 38), "stationary stroke was not drawn");
            return r->pixels.at((38 - r->area.y) * r->area.width + 24 - r->area.x).a;
        };
        auto density = center();
        for (int i = 1; i <= 3; ++i) {
            g.feed(point, {0, 0, 0, 100000000ull * i, true});
            auto now = center();
            require(now > density, "held input did not build up the paint");
            density = now;
        }
        for (int i = 1; i <= 8; ++i)
            g.feed({{24. + i * 11, 38. + i * 3}, .8});
        require(g.finish({{130, 61}, .6}), "timed stroke did not commit");
        auto before = ink_layer(doc.data);
        auto frozen = decode_cel(encode_cel(doc.data));
        require(before && attach_ink(frozen, encode_ink(doc.data)), "timed brush attachment");
        auto after = ink_layer(frozen);
        require(after && after->rendered.same_pixels(before->rendered) && after->strokes.front()->style->continuous,
                "DGA lost timer deposits");
        if (vector)
            require(after->strokes.front()->path->keys.front().pulses == 3, "held ticks lost in native path");
        doc.undo();
        require(!doc.can_undo() && !ink_layer(doc.data), "timer polluted undo");
    }
}
void wet_pixels() {
    using namespace retas::brush::plot;
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
    Style style;
    style.mix = true;
    MixSpace rgb(style);
    Average avg;
    avg.add(red);
    avg.add({});
    Feedback memory;
    require(memory.update(avg, 0, rgb) && memory.alpha == 0x7fffffffu, "transparent sample count");
    require(memory.mix(blue, 0, 0, rgb, false) == Pixel{65535, 0, 0, 32767}, "alpha-weighted sample and bleed");
    auto incoming = memory.mix(blue, .5, 1, rgb, false);
    require(incoming == Pixel{39321, 0, 26214, 65535}, "paint amount must use squared, alpha-weighted pigment");
    Average empty;
    require(!memory.update(empty, 0, rgb), "empty clip must have no effect");
    empty.add({});
    require(memory.update(empty, .05, rgb) && memory.alpha == 0x3fffffffu && memory.rgb[0] == UINT32_MAX,
            "transparent pickup must retain the colour and attenuate alpha");
    style.color_mix = 1;
    // Independently evaluated D65 cone transform, with rounding at the
    // transfer tables and each matrix before inversion.
    constexpr Pixel expected[] = {{12604, 6238, 11158, 65535},
                                  {18690, 10734, 17000, 65535},
                                  {23730, 15080, 21964, 65535},
                                  {27830, 18962, 26068, 65535},
                                  {31182, 22346, 29460, 65535}};
    for (int k = 0; k < 5; ++k) {
        style.luminance = k;
        MixSpace space(style);
        require(space.blend(red, blue, 1, 1) == expected[k] && space.blend(red, blue, 0, 1) == blue &&
                    space.blend(red, red, 1, 9) == red,
                "perceptual mixture unit or luminance");
    }
    Smear filter;
    Smear::Field blk;
    for (auto radius : {1, 2, 3, 4, 5, 6, 19}) {
        blk.resize(41, 41);
        std::ranges::fill(blk.mask, 255);
        std::ranges::fill(blk.colors, red);
        filter.filter(blk, radius, true);
        require(std::ranges::all_of(blk.colors, [&](Pixel p) { return p == red; }), "smear clipped a constant edge");
    }
    blk.resize(3, 1);
    blk.colors = {red, Pixel{}, blue};
    blk.mask = {255, 255, 255};
    filter.filter(blk, 1, false);
    require(blk.colors[1] == Pixel{32768, 0, 32768, 43690}, "transparent ink polluted filtered colour");
    blk.colors = {red, Pixel{}, blue};
    blk.mask = {255, 255, 0};
    filter.filter(blk, 1, false);
    require(blk.colors[1] == Pixel{65535, 0, 0, 32768}, "smear mixed a blocked pixel");
    Raster source(512, 64);
    for (int j = 0; j < source.height; ++j)
        for (int i = 240; i < 272; ++i)
            source.set_pixel(i, j, i < 256 ? red : blue);
    style.color_mix = 0;
    style.ink = 0;
    style.ink_density = 1;
    style.aa = 0;
    style.size = 18;
    Stroke s;
    s.diameter = 18;
    s.color = red;
    auto tap = [&](Sampler sampler) {
        s.style = std::make_shared<const Style>(style);
        s.sampler = sampler;
        Engine engine(source, s);
        engine.append({256, 32});
        engine.finish();
        return engine.result();
    };
    auto old = tap(Sampler::FixedPoint), current = tap(Sampler::Material);
    auto l = current.pixel(255, 32), r = current.pixel(256, 32);
    require(l == r && l.r && l.b && !l.g && old.pixel(255, 32) == blue, "dab across a tile picked only its centre");
    s.clip = {256, 0, 256, 64};
    auto clipped = tap(Sampler::Material);
    require(clipped.pixel(255, 32) == red && clipped.pixel(256, 32) == blue, "masked pigment outside selection");
    s.clip = {};
    style.water_mode = 1;
    style.blur_fixed = true;
    style.blur = 2;
    auto bleed = tap(Sampler::Material);
    require(bleed.pixel(255, 32).r > bleed.pixel(255, 32).b && bleed.pixel(255, 32).b > 0 &&
                bleed.pixel(251, 32) == red,
            "local bleed flattened the whole dab");
}
void single_ink_glaze() {
    auto paper = std::make_shared<Mask>();
    paper->width = 5;
    paper->height = 3;
    paper->pixels = {82, 41, 155, 9, 255, 0, 25, 250, 87, 109, 0, 170, 205, 118, 10};
    for (bool textured : {false, true})
        for (bool maximum : {false, true}) {
            auto style = std::make_shared<Style>();
            style->size = 37.5;
            style->aa = 3;
            style->mix = true;
            style->water_mode = 2;
            style->hardness = .68;
            style->flow = .57;
            style->opacity = .66;
            style->ink = .27;
            style->ink_density = .47;
            style->extension = .62;
            style->darken_overlap = maximum;
            style->control(Channel::Size).flags = 1;
            if (textured) {
                style->paper = paper;
                style->texture_each = true;
                style->texture_strength = .74;
            }
            Stroke reference;
            reference.style = style;
            reference.fixed_ink = true;
            reference.diameter = style->size;
            reference.color = Pixel::rgba8(199, 51, 64);
            reference.clip = {203, 8, 103, 73};
            Stroke line = reference;
            line.coverage_only = true;
            Raster source(323, 86);
            Engine pigment(source, reference), mask(source, line);
            auto compare = [&] {
                const auto& full = pigment.result();
                const auto& alpha = mask.result();
                for (int y = 0; y < 86; ++y)
                    for (int x = 182; x < 323; ++x)
                        require(full.pixel(x, y).a == alpha.pixel(x, y).a, "single-ink glaze changed coverage");
            };
            for (int i = 0; i < 18; ++i) {
                Sample sample{207.5 + 11.7 * (i < 9 ? i : 18 - i), 41 + 25 * std::sin(i * .93),
                              .58 + .4 * std::sin(i * .81)};
                pigment.append(sample);
                mask.append(sample);
                if (i == 6 || i == 13)
                    compare();
            }
            pigment.finish();
            mask.finish();
            compare();
            require(mask.dirty().width > 35, "glaze test did not paint across tile boundaries");
        }
}
void coverage_quality() {
    auto paint = [](int quality, double zoom, bool bitmap, Rect clip = {}) {
        auto style = std::make_shared<Style>();
        style->aa = 3;
        style->quality = quality;
        style->size = 114;
        if (bitmap) {
            auto tip = std::make_shared<Mask>();
            tip->width = tip->height = 15;
            tip->pixels.resize(225);
            for (int y = 0; y < 15; ++y)
                for (int x = 0; x < 15; ++x)
                    tip->pixels[y * 15 + x] = x > y ? 190 : 0;
            style->tips = {tip};
        }
        Stroke stroke;
        stroke.style = style;
        stroke.input_zoom = zoom;
        stroke.diameter = style->size;
        stroke.clip = clip;
        stroke.color = Pixel::rgba8(30, 24, 88);
        Raster page(512, 256);
        Engine engine(page, stroke);
        engine.append({254.4, 131.8});
        engine.finish();
        return engine.result();
    };
    for (bool bitmap : {false, true}) {
        auto full = paint(0, .25, bitmap);
        auto medium = paint(1, .25, bitmap);
        auto low = paint(2, .25, bitmap);
        require(!full.same_pixels(medium) && !medium.same_pixels(low), "reduced brush quality ignored zoom");
        require(full.same_pixels(paint(2, 1., bitmap)) && medium.same_pixels(paint(3, .25, bitmap)),
                "quality mode changed a full-resolution stamp or ignored auto sizing");
        auto clip = paint(2, .25, bitmap, {251, 63, 42, 148});
        const auto page_blank = Raster(1, 1).pixel(0, 0);
        for (int y = 62; y < 212; y++)
            for (int x = 250; x < 294; x++)
                require(clip.pixel(x, y) ==
                            ((x < 251 || x >= 293 || y < 63 || y >= 211) ? page_blank : low.pixel(x, y)),
                        "coarse brush changed sampling phase at selection or tile boundary");
    }
}
void sequence_and_envelopes() {
    using namespace retas::brush::plot;
    Style s;
    auto asset = std::make_shared<Mask>();
    asset->width = asset->height = 1;
    asset->pixels = {255};
    s.tips = {asset, asset, asset};
    auto run = [&](unsigned order) {
        s.pattern_order = order;
        s.mirror_x = 3;
        Sequence sequence;
        std::uint32_t seed = 33;
        std::size_t cursor{};
        sequence.start(s, seed);
        std::vector<int> picked;
        for (int i = 0; i < 6; ++i) {
            auto tip = sequence.next(s, cursor, seed);
            if (!tip)
                break;
            picked.push_back(int(tip->index) + (tip->horizontal ? 10 : 0));
        }
        return picked;
    };
    require(run(0) == std::vector{0, 1, 2, 0, 1, 2} && run(1) == std::vector{0, 1, 12, 11, 0, 1} &&
                run(2) == std::vector{0, 1, 2, 2, 2, 2} && run(4) == std::vector{0, 1, 2},
            "material repeat or turnaround");
    auto order = run(5);
    require(order == run(5), "random single pass differs on replay");
    std::ranges::sort(order);
    require(order == std::vector{0, 1, 2}, "random single pass repeated an entry");
    s = Style{};
    s.start = s.end = true;
    s.taper[1001] = .25;
    s.start_length = 40;
    s.end_length = 20;
    Taper t(s, 144);
    t.measure(std::array{0., 30.});
    require(t.value(0) == 0 && t.value(20) == 1 && t.value(30) == 0 && t.effect(Channel::Size, t.value(0)) == .25 &&
                t.effect(Channel::Flow, t.value(0)) == 1,
            "overlapping ends or untargeted dynamics");
    s.taper_speed = true;
    Taper by_speed(s, 144);
    by_speed.measure(std::array{0., 8., 76., 80.});
    require(by_speed.value(8) == 1 && by_speed.value(76) == 1, "speed limit must use span lengths");
    s.taper_speed = false;
    s.start_unit = 2;
    s.start_length = 25.4;
    Taper physical(s, 144);
    physical.measure(std::array{0., 300.});
    require(physical.value(143) < 1 && physical.value(144) == 1, "taper length unit");
}
void incremental_material() {
    const auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
    Raster base(390, 80);
    for (int y = 0; y < 80; ++y)
        for (int x = 30; x < 280; ++x)
            base.set_pixel(x, y, blue);
    for (int mode : {0, 1, 2})
        for (bool vector : {false, true})
            for (bool ratio : {false, true}) {
                auto style = std::make_shared<Style>();
                style->mix = true;
                style->color_mix = 1;
                style->luminance = 4;
                style->water_mode = mode;
                style->extension = .4;
                style->blur_quality = true;
                style->ink = .6;
                style->ink_density = .84;
                style->flow = .7;
                style->start = style->end = true;
                style->start_length = 29;
                style->end_length = 25;
                style->taper = {{1001, .1}, {1021, .37}, {1082, .48}};
                style->taper_type = int(ratio);
                style->start_ratio = .3;
                style->end_ratio = .4;
                Stroke stroke;
                stroke.style = style;
                stroke.color = red;
                stroke.diameter = 11;
                Engine live(base, stroke, vector), final(base, stroke, vector);
                for (int i = 0; i < 25; ++i) {
                    Sample p{20. + i * 14, 40. + 12 * std::sin(i * .33)};
                    stroke.samples.push_back(p);
                    live.append(p);
                    final.append(p);
                    if (i % 3 == 0)
                        (void)live.result();
                }
                const auto last = live.result();
                live.finish();
                final.finish();
                require(last.same_pixels(live.result()) && live.result().same_pixels(final.result()),
                        "tip preview changes material, seed or curve at pen-up");
                if (vector) {
                    stroke.path = std::make_shared<VectorStroke>(live.path());
                    auto& spans = stroke.path->geometry.spans;
                    require(std::bit_cast<float>(spans.front().width.front().scale_bits) == .1f &&
                                std::bit_cast<float>(spans.back().width.back().scale_bits) == .1f,
                            "native width nodes omit end treatment");
                }
                std::array<std::shared_ptr<const Stroke>, 1> history{std::make_shared<Stroke>(stroke)};
                require(replay(base, history).same_pixels(live.result()),
                        "saved brush reapplied taper or lost feedback");
            }
}
void scatter_colors() {
    using namespace retas::brush::plot;
    Sample origin{32., 32.};
    auto red = Pixel::rgba8(255, 0, 0), blue = Pixel::rgba8(0, 0, 255);
    auto s = std::make_shared<Style>();
    s->vary_color = true;
    s->hue = 120;
    Stroke line;
    line.style = s;
    line.color = red;
    line.secondary = blue;
    line.diameter = 32;
    auto ink = [&] {
        std::uint32_t rng = 4;
        Colors color(line, rng);
        return color.dab(origin, 0, nullptr, 1, rng);
    };
    require(ink() == Pixel::rgba8(0, 255, 0), "HSV rotation did not advance two sectors");
    s->color_target = 2;
    s->secondary = 1;
    require(ink() == red, "targeted hue variation must precede secondary blend");
    s->secondary = .5;
    s->hue = 0;
    require(ink() == Pixel{32768, 0, 32768, 65535}, "subcolour mix");
    line.color = Pixel::rgba8(83, 83, 83);
    s->secondary = 0;
    s->saturation = 1;
    s->color_target = 1;
    auto gray = ink();
    require(gray.r == gray.g && gray.g == gray.b, "colour variation tinted zero saturation");
    line.color = red;
    s->saturation = 0;
    s->secondary = 1;
    s->spray = true;
    s->fixed_particles = true;
    s->points = {{0., .5}, {.5, 0.}};
    s->aa = 0;
    s->particle_size = 4;
    unsigned seed = 123;
    const auto rotated = particle_offset(*s, 0, 90, 16, seed);
    require(rotated.x == -8 && rotated.y == 0 && seed == 123, "fixed particles consumed RNG or lost orientation");
    Engine spray(Raster(64, 64), line);
    spray.append(origin);
    spray.finish();
    require(spray.result().pixel(32, 40) == blue && spray.result().pixel(40, 32) == blue &&
                !spray.result().pixel(32, 32).a,
            "fixed scatter pixels or secondary colour");
    s->fixed_particles = false;
    s->bias = -1;
    unsigned next = seed;
    (void)csp504::random_fraction(next);
    auto offset = particle_offset(*s, 0, 0, 32, seed);
    require(seed == next && offset.x * offset.x + offset.y * offset.y > 31 * 31, "ring emission consumed radial RNG");
    s->bias = .4;
    s->particles = 6;
    s->vary_stroke = true;
    s->stroke_hue = 45;
    auto& random = s->control(Channel::Particle);
    random.flags = 128;
    random.random_min = .1;
    auto p = Project::create(130, 96, 144, 2, false);
    auto& doc = *p.active().document;
    auto apply = [&](Sampler sampler) {
        line.sampler = sampler;
        Contact contact(doc, line);
        contact.append({15, 30});
        contact.append({39, 32});
        require(contact.finish({107, 33}, "Spray"), "spray made no marks");
    };
    apply(Sampler::Material);
    auto reload = [&] {
        auto native = decode_cel(encode_cel(doc.data));
        require(attach_ink(native, encode_ink(doc.data)), "material sidecar rejected");
        auto* before = ink_layer(doc.data);
        auto* after = ink_layer(native);
        require(before && after && before->rendered.same_pixels(after->rendered), "scatter changed on re-open");
        auto& h = after->strokes;
        require(h.front()->sampler == Sampler::Material && h.front()->secondary == blue &&
                    h.front()->style->points.size() == 2,
                "secondary colour or particle settings lost");
        return h.back()->sampler;
    };
    require(reload() == Sampler::Material, "new stroke sampler version");
    line.style = builtins().back().style;
    line.color = Pixel::rgba8(27, 64, 106);
    apply(Sampler::FixedPoint);
    require(reload() == Sampler::FixedPoint, "v3 stroke in a mixed archive lost its centre sampling");
    line.color = Pixel::rgba8(102, 55, 210);
    apply(Sampler::Legacy);
    require(reload() == Sampler::Legacy, "v1/2 strokes changed in a mixed archive");
}
void classic_edge_neighborhood() {
    using namespace plot;
    EdgeWindow window;
    // Reference the square directly. The production passes run by rows
    // and columns and can include source pixels on adjacent tiles.
    auto check = [&](const MaterialSurface& plane, const Raster& raster, Rect area, int radius) {
        window.build(plane, area, raster, radius);
        for (int y = area.y; y < area.y + area.height; ++y)
            for (int x = area.x; x < area.x + area.width; ++x) {
                EdgeSample ref{std::int64_t(radius + 1) * (radius + 1), 0};
                for (int v = std::max(0, y - radius); v <= std::min(raster.height - 1, y + radius); ++v)
                    for (int u = std::max(0, x - radius); u <= std::min(raster.width - 1, x + radius); ++u) {
                        const auto weight = plane.at(u, v).coverage;
                        ref.maximum = std::max(ref.maximum, weight);
                        if (!weight) {
                            auto dx = std::int64_t(x - u), dy = std::int64_t(y - v);
                            ref.distance2 = std::min(ref.distance2, dx * dx + dy * dy);
                        }
                    }
                require(window.at(x, y) == ref, "edge distance or peak differs from the direct neighborhood");
            }
    };
    Raster tiny(3, 3);
    MaskTiles masks;
    WetState wet;
    constexpr auto n = Raster::tile_side;
    auto& initial = masks[{0, 0}];
    initial = std::make_shared<std::vector<std::uint16_t>>(n * n);
    MaterialSurface plane{masks, wet, {}, one};
    for (unsigned pattern = 0; pattern < 512; ++pattern) {
        for (int i = 0; i < 9; ++i)
            (*initial)[i % 3 + (i / 3) * n] = pattern & (1u << i) ? std::uint16_t(1 + 3101 * i) : 0;
        check(plane, tiny, {0, 0, 3, 3}, 1);
        check(plane, tiny, {0, 0, 3, 3}, 4);
    }
    Raster raster(267, 269);
    for (auto key : {TileCoord{1, 0}, TileCoord{0, 1}, TileCoord{0, 0}}) {
        auto data = std::make_shared<std::vector<std::uint16_t>>(n * n);
        for (int i = 0; i < n * n; ++i)
            (*data)[i] = i % 31 ? std::uint16_t((i * 71 + 21) % one) : 0;
        if (key.y)
            wet.textured[key] = data;
        else
            masks[key] = data;
    }
    plane.opacity = one / 2;
    for (auto area : {Rect{245, 247, 22, 22}, Rect{0, 0, 12, 13}, Rect{95, 81, 17, 15}, Rect{200, 120, 1, 1}})
        for (auto radius : {0, 1, 3, 13, 26})
            check(plane, raster, area, radius);
    for (auto& [_, mask] : masks)
        std::ranges::fill(*mask, one);
    wet.textured.clear();
    (*masks.at({0, 0}))[40 * n + 37] = 0;
    (*masks.at({0, 0}))[65 * n + 40] = 0;
    (*masks.at({0, 0}))[71 * n + 68] = 0;
    check(plane, raster, {32, 48, 41, 23}, 24);
    check(plane, raster, {100, 100, 8, 4}, 18);
}
void dual_and_edge() {
    using namespace retas::brush::plot;
    const int q = one;
    constexpr int expect[] = {20480, 4096, 24576, 8192, 8192, 16384, 20480, 8192, 21845, 0, 0, 8192, 24576};
    auto a = Pixel::rgba8(60, 91, 135), b = Pixel::rgba8(120, 34, 215);
    for (int m = 0; m <= 12; ++m) {
        require(combine_masks(m, q / 2, q / 4) == expect[m], "dual mask arithmetic");
        const auto no_secondary = combine_brushes(m, true, {q / 2, a}, {0, b});
        require(no_secondary.coverage == q / 2 && no_secondary.color == a, "empty RGB brush changed pigment");
    }
    auto mask = combine_brushes(1, false, {q, a}, {0, b});
    auto color = combine_brushes(0, true, {q, a}, {q, b});
    require(!mask.coverage && color.color == b && color.coverage == q, "RGB and coverage are different brush modes");
    auto black = vivid({8192, Pixel::rgba8(0, 0, 0)}, q, 1, 1);
    require(black.coverage == 12288 && black.color == Pixel::rgba8(0, 0, 0), "black vivid edge");
    auto same = vivid({12513, b}, 0, 1, .4);
    require(same.color == b && same.coverage == 12513, "constant brush interior");
    for (bool vector : {false, true})
        for (int kind : {0, 1, 2, 3, 4}) {
            auto s = std::make_shared<Style>();
            s->size = 14;
            s->flow = .38;
            s->end = true;
            s->end_length = 12;
            s->taper[1021] = .1;
            if (kind < 2) {
                auto second = std::make_shared<Style>();
                second->size = 29;
                second->spacing = 0;
                second->interval = .45;
                second->vary_color = true;
                second->secondary = 1;
                second->flow = .74;
                second->hardness = .74;
                s->dual = second;
                s->dual_enabled = true;
                s->dual_rgb = kind == 1;
                s->dual_mode = kind == 0 ? 1 : 0;
            } else {
                s->edge = true;
                s->edge_radius = 2;
                s->edge_mode = kind == 3;
                if (kind == 4) {
                    s->edge_after = true;
                    s->edge_blur = 2;
                }
            }
            Stroke line;
            line.style = s;
            line.color = a;
            line.secondary = b;
            line.diameter = 14;
            Raster base(404, 86);
            Engine continuous(base, line, vector), snapshot(base, line, vector);
            for (int i = 0; i < 16; ++i) {
                Sample sample{40. + 20 * i, 40. + std::sin(i) * 14, .7};
                continuous.append(sample);
                snapshot.append(sample);
                line.samples.push_back(sample);
                if (i % 2 == 0)
                    (void)continuous.result();
            }
            const auto last = continuous.result();
            continuous.finish();
            snapshot.finish();
            require(!continuous.result().tiles.empty() && snapshot.result().same_pixels(continuous.result()),
                    "multi-tip preview left marks on the settled path");
            require(last.same_pixels(continuous.result()) == !s->edge_after, "unexpected change at pen-up");
            if (vector)
                line.path = std::make_shared<VectorStroke>(continuous.path());
            std::array<std::shared_ptr<const Stroke>, 1> saved{std::make_shared<Stroke>(line)};
            require(replay(base, saved).same_pixels(continuous.result()),
                    "dual-tip or water edge path changed at replay");
            auto plain = std::make_shared<Style>(*s);
            plain->edge = plain->dual_enabled = false;
            line.style = plain;
            saved.front() = std::make_shared<Stroke>(line);
            require(!replay(base, saved).same_pixels(continuous.result()), "second tip or edge had no effect");
            auto project = Project::create(404, 86, 144, 2, vector);
            auto& doc = *project.active().document;
            line.style = s;
            line.path.reset();
            line.samples.clear();
            Contact pen(doc, line);
            pen.append({212, 24});
            pen.append({246, 43});
            require(pen.finish({296, 28}, "Two tips"), "contact rejected");
            auto reopened = decode_cel(encode_cel(doc.data));
            require(attach_ink(reopened, encode_ink(doc.data)) &&
                        ink_layer(reopened)->rendered.same_pixels(ink_layer(doc.data)->rendered),
                    "dual brush or edge lost in editable reload");
        }
}
void calibration() {
    PressureCurve plain;
    // Include non-LUT nodes and pairs that would alias in the 8-bit path.
    for (float x : {.00315f, .2392f, .2393f, .499f, .501f, .992f, 1.f})
        require(plain.map(x) == x, "pressure quantization");
    require(plain.map(.2393f) > plain.map(.2392f), "sub-byte pressure response");
    PressureCapture fit;
    require(!fit.add(std::array{.5, .5, .5}, true) && !fit.count, "constant sample changed calibration");
    require(fit.add(std::array{1., 0., .25, .125, .5, .875}, true), "pressure capture");
    auto g = fit.fit();
    require(g.points.size() == 5 && g.points[1].x == 683. / 4096 && g.points[1].y == .0625 && g.points[2].x == .5 &&
                g.points[2].y == .625 && g.points[3].y == .9375,
            "equal-count pressure buckets");
    require(fit.add(std::array{.5, .25, .375}, true) && fit.count == 2, "multi-stroke fit");
    g = fit.fit();
    require(g.points.size() == 7 && g.points[4].x == .75 && g.points[5].x == .75 && g.points[6].x == 1,
            "pressure peak must be weighted per stroke");
    auto table = PressureCurve(g);
    for (std::size_t i = 0; i <= 4096; ++i)
        require(table.map(float(i) / 4096) == float(g.value(double(i) / 4096)), "wrong pressure table node");
    require(table.map(1) == 1 && table.map(.88f) == 1, "pressure plateau");
    require(fit.add(std::array{0., .01, .02}, false) && fit.count == 1 && fit.fit().points[4].x == 410. / 4096,
            "single mode or peak floor");
    auto hard = adjust_pressure(plain.response, false);
    require(hard.points.size() == 5 && hard.points[2].y == .4375, "harder");
    auto soft = adjust_pressure(hard, true);
    require(soft.points[2].y == .5, "softer");
    refused([&] { PressureCurve bad(Graph{{{0, 0}, {NAN, .2}, {1, 1}}}); }, "nonfinite graph");
}
void operations() {
    constexpr int Q = 32768;
    auto base = Pixel::rgba8(113, 184, 66), ink = Pixel::rgba8(201, 172, 128);
    require(composite(base, ink, Composite::Normal, Q, Q) == ink, "normal stroke");
    require(composite(base, ink, Composite::Multiply, Q, Q) == Pixel::rgba8(89, 124, 33), "multiply");
    require(composite(Pixel{}, ink, Composite::Multiply, Q, Q) == ink, "empty layer loses multiply ink");
    auto q = composite(base, ink, Composite::ReplaceAlpha, Q, Q / 2);
    require(q == Pixel::rgba8(201, 172, 128, 127), "replace-alpha opacity was applied as tip strength");
    auto thin = composite(base, ink, Composite::Erase, Q / 2, Q);
    require(thin == Pixel::rgba8(113, 184, 66, 128), "eraser");
    for (unsigned i = 0; i <= 36; ++i)
        if (supported_composite(i)) {
            require(composite(base, ink, Composite(i), 0, Q) == base, "zero coverage modified colour");
            for (auto a : {0, 1, 127, 255})
                for (auto b : {0, 1, 127, 255})
                    for (auto p : {1, 128, 129, Q / 2, Q - 1, Q})
                        (void)composite(Pixel::rgba8(a, b, 255, a), Pixel::rgba8(b, a, 0, b), Composite(i), p, Q);
        }
    Graph curve{{{0, 0}, {.5, 0}, {1, 1}}};
    require(curve.value(.5) == .25 && curve.value(0) == 0 && curve.value(1) == 1, "quadratic response");
    Dynamics d;
    d.pressure = curve;
    d.minimum = .2;
    d.flags = 16;
    std::uint32_t seed = 42;
    require(d.apply(10, .5, 0, 0, seed) == 4 && seed == 42, "pressure minimum or RNG consumption");
    d.random_min = 0;
    d.flags |= 128;
    auto val = d.apply(10, .5, 0, 0, seed);
    auto next = std::uint32_t(1103515245u * 42 + 1234567u);
    require(seed == next && val == 4 * ((next >> 16) & 32767) / 32768., "CSP RNG");
}
void workflow(const Preset& preset, const fs::path& dir) {
    CutSpec spec;
    spec.width = 220;
    spec.height = 136;
    spec.drawings = 2;
    spec.hold = 2;
    auto p = Project::create_cut(spec);
    auto& doc = *p.active().document;
    Stroke s;
    s.style = preset.style;
    s.name = preset.title;
    s.diameter = 15;
    s.color = Pixel::rgba8(49, 60, 70);
    auto write = [&](Document& target, double y) {
        Contact tool(target, s);
        for (int i = 0; i < 20; ++i)
            tool.append({20. + i * 6, y, .7});
        require(tool.finish({142, y, .8}, "Ink"), "write CSP contact");
    };
    write(doc, 41);
    auto session = dir / "recovery.msgpack";
    auto recovered = SessionArchive::save(p, {}, session, true).get();
    require(recovered.error.empty() && recovered.recovered, "stroke recovery failed");
    auto local = SessionArchive::read(session);
    require(ink_layer(local.project.active().document->data), "local recovery lost ink source");
    auto root = dir / "scene";
    p.finish_cut(p.publish_cut(root, ScoreBank::Derived, true).get());
    auto file = p.active().document->path, sidecar = ink_path(file);
    auto again = Project::open(root);
    require(fs::is_regular_file(sidecar) && ink_layer(again.active().document->data), "native cut lost brush archive");
    auto out = dir / "export";
    (void)again.publish_cut(out, ScoreBank::Derived).get();
    require(ink_layer(Project::open(out).active().document->data), "clean export omitted brush attachment");
    write(doc, 71);
    auto result = SessionArchive::save(p, {}, session, true).get();
    require(result.error.empty() && SessionArchive::finish(p, result) && !p.modified(), "named ink autosave");
    auto third = Project::open(file);
    require(ink_layer(third.active().document->data)->strokes.size() == 2, "subsequent native save lost brush strokes");
    doc.undo();
    p.save(p.active_id(), file);
    require(ink_layer(Project::open(file).active().document->data)->strokes.size() == 1, "saved undo reload");
    auto before = read_file(file);
    write_file_atomic(sidecar, ascii("external change"));
    write(doc, 95);
    refused([&] { p.save(p.active_id(), file); }, "changed ink was overwritten");
    require(read_file(file) == before && read_file(sidecar) == ascii("external change"),
            "sidecar conflict wrote the native file");
    auto damaged = Project::open(file);
    require(damaged.active().ink_mismatch && !ink_layer(damaged.active().document->data),
            "corrupt ink must fall back to valid native picture");
}
void paint(const Preset& preset, bool vector, ContactSource device = ContactSource::Pointer) {
    auto p = Project::create(400, 260, 144, 2, vector);
    auto& doc = *p.active().document;
    Stroke stroke;
    stroke.style = preset.style;
    stroke.device = device;
    stroke.name = preset.title;
    stroke.diameter = stroke.style->pixels(144);
    stroke.color = Pixel::rgba8(26, 66, 130);
    auto previous = doc.state_generation();
    auto time = std::chrono::steady_clock::now();
    Contact tool(doc, stroke);
    for (int i = 0; i < 75; ++i) {
        tool.append({50. + i * 4, 115. + 24 * std::sin(i * .13), .4 + .5 * std::sin(std::numbers::pi * i / 75), 12, -15,
                     20, 1000000ull + i * 5000000ull});
        if (i % 9 == 0) {
            auto& active = tool.drawing();
            (void)PreviewScene(active).render_layers({0, 0, 400, 260});
        }
    }
    require(doc.state_generation() == previous && !doc.can_undo(), "held edit escaped the single contact");
    const auto release = device == ContactSource::Tablet ? 0. : .35;
    require(tool.finish({350, 113, release, 10, -15, 20, 392000000}, "Test ink"), "empty stroke");
    auto end = std::chrono::steady_clock::now();
    auto* live = ink_layer(doc.data);
    require(live && live->strokes.size() == 1 && live->strokes[0]->samples.size() == 76, "input samples lost");
    const Raster painted = live->rendered;
    auto image = PreviewScene(doc.data).render_layers({0, 0, 400, 260});
    require(std::ranges::any_of(image.pixels(), [](auto p) { return p.a > 0; }), "stroke absent from native renderer");
    auto encoded = encode_cel(doc.data);
    auto other = decode_cel(encoded);
    auto compatible = PreviewScene(other).render_layers({0, 0, 400, 260});
    if (vector) {
        require(live->vector && doc.data.layers.size() == 1 && live->strokes.front()->path &&
                    drawing_strokes(other.layers.front(), other.layers.front().current_plane).at(0) ==
                        live->strokes.front()->path->geometry,
                "missing native editable DGA curve");
        require(std::ranges::any_of(compatible.pixels(), [](auto p) { return p.a > 0; }), "native DGA is blank");
        auto worker = decode_render_input(encode_render_input(doc.data));
        require(PreviewScene(worker).render_layers({0, 0, 400, 260}).pixels() == image.pixels(),
                "texture missing in worker");
    } else
        require(compatible.pixels() == image.pixels(), "reopened CEL appearance changed without extension");
    auto sidecar = encode_ink(doc.data);
    require(attach_ink(other, sidecar) && ink_layer(other) && ink_layer(other)->rendered.same_pixels(painted),
            "editable reload");
    auto bound = editable_ink(other).value();
    require(PreviewScene(other).render_layers({0, 0, 400, 260}).pixels() == image.pixels(),
            "reloaded texture mismatch");
    auto& edited = other.layers[bound.layer];
    if (vector) {
        auto graph = decode_vector_line_archive(edited);
        graph.subcurves.front().value.control_x += 1;
        edited.specific = encode_vector_line_archive(graph);
        edited.planes.at(bound.plane).ink.reset();
    } else
        edited.planes[bound.plane].raster->set_pixel(1, 0, Pixel::rgba8(1, 7, 9));
    require(!attach_ink(other, sidecar) && !ink_layer(other), "external changes overwritten by stale ink");
    p.step(1);
    p.step(-1);
    doc.undo();
    require(!ink_layer(doc.data) && !doc.can_undo(), "a stroke should be one undo step");
    doc.redo();
    live = ink_layer(doc.data);
    require(live && live->rendered.same_pixels(painted), "redo");
    auto replacement = std::make_shared<Stroke>(*live->strokes[0]);
    replacement->diameter *= .7;
    replacement->samples[39].y += 21;
    require(replace_stroke(doc, 0, replacement, "Reshape") && !ink_layer(doc.data)->rendered.same_pixels(painted),
            "edit source geometry");
    doc.undo();
    require(ink_layer(doc.data)->rendered.same_pixels(painted), "undo geometry");
    std::cout << preset.title << (device == ContactSource::Tablet ? " (pen) " : " (pointer) ") << painted.tiles.size()
              << " tiles   " << sidecar.size() << " bytes   "
              << std::chrono::duration<double, std::milli>(end - time).count() << " ms including display\n";
}
}  // namespace
int main(int argc, char** argv) {
    try {
        closely_spaced_samples();
        input_axes();
        tilt_widths();
        post_correction();
        profile_upgrade();
        tip_samples();
        tip_archive();
        strip_paths();
        held_contact();
        wet_pixels();
        single_ink_glaze();
        coverage_quality();
        sequence_and_envelopes();
        incremental_material();
        scatter_colors();
        classic_edge_neighborhood();
        dual_and_edge();
        calibration();
        operations();
        auto presets = argc > 1 ? read_library(argv[1]) : builtins();
        require(!presets.empty(), "no brushes loaded");
        Temporary tmp;
        auto file = tmp.path / "copy.msgpack";
        save_library(file, presets);
        auto copy = read_library(file);
        require(presets.size() == copy.size(), "lost preset");
        for (std::size_t i = 0; i < presets.size(); ++i) {
            auto& a = presets[i];
            auto& b = copy[i];
            require(a.id == b.id && a.title == b.title && a.style->size == b.style->size &&
                        a.style->blend == b.style->blend && a.style->tips.size() == b.style->tips.size(),
                    "preset changed");
            paint(b, true);
            paint(b, true, ContactSource::Tablet);
        }
        workflow(copy.front(), tmp.path);
        paint(copy.front(), false);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
