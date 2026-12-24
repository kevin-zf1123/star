#include "app.hpp"
#include "../media/clip.hpp"
#include "../project/package.hpp"
#include "retas/batch_image_codec.hpp"
#include "support.hpp"
#include "../../src/tools/process_geometry.hpp"
#include "../../src/tools/object_targets.hpp"
#include "retas/brush/cache.hpp"
#include "retas/clipboard.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "retas/vector_clear_menu.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/text_tool.hpp"
#include "retas/tga.hpp"
#include "retas/png.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <numbers>
#include <iostream>
#include <thread>

using namespace retas;
using namespace retas::studio;
using namespace std::chrono_literals;

namespace {
using P = ui::Point;
using Id = ui::Id;
using ui::Device;
using ui::Input;
using ui::Key;
constexpr auto animation = ScoreBank::Derived, keybank = ScoreBank::Primary;
P center(ui::Rect b) {
    return {b.x + b.w / 2, b.y + b.h / 2};
}
auto cut() {
    CutSpec spec;
    spec.frames = 93;
    spec.tracks = 4;
    spec.width = 300;
    spec.height = 180;
    spec.drawings = 4;
    spec.hold = 3;
    return Project::create_cut(spec);
}
struct Run {
    App& a;
    const fs::path& tmp;
    fs::path captures;
    std::string stage;
    ui::Scene& s() { return a.scene(); }
    void layout() {
        a.rebuild = false;
        a.layout();
    }
    void image(std::string name, float dpi = 1) {
        if (captures.empty())
            return;
        ui::Offscreen o;
        s().invalidate();
        auto frame = s().paint(dpi);
        a.prepare_frame(frame);
        auto image = o.render(frame, dpi);
        auto bytes = ascii("P6\n" + std::to_string(image->width) + " " + std::to_string(image->height) + "\n255\n");
        auto& v = image->rgba;
        for (std::size_t i = 0; i < v.size(); i += 4)
            bytes.insert(bytes.end(), v.begin() + i, v.begin() + i + 3);
        write_file_atomic(captures / (name + ".ppm"), bytes);
        s().invalidate();
    }
    void pointer(Input type, Device device, P at, unsigned id = 1) {
        ui::Event ev{type, device, id};
        ev.position = at;
        ev.pressure = .7f;
        ev.button = 1;
        s().dispatch(ev);
        if (type == Input::Up)
            settle_ink();
    }
    void settle_ink() {
        auto start = Clock::now();
        while (a.releasing()) {
            a.poll_transform();
            a.preview_gesture();
            a.drain_input();
            if (Clock::now() - start > std::chrono::seconds(30))
                throw std::runtime_error("Stroke did not publish");
            std::this_thread::yield();
        }
    }
    void click(Id id, Device device = Device::Touch) {
        if (!s().contains(id))
            throw std::runtime_error("Missing button " + std::to_string(id));
        auto pos = center(s().bounds(id));
        auto hit = s().hit(pos);
        if (hit != id)
            throw std::runtime_error("Hit " + std::to_string(hit) + " instead of " + std::to_string(id));
        pointer(Input::Down, device, pos);
        pointer(Input::Up, device, pos);
        if (a.rebuild)
            layout();
    }
    void tap(unsigned n) {
        auto at = center(s().bounds(a.xview.open ? SheetGrid : Canvas));
        for (unsigned i = 0; i < n; ++i)
            pointer(Input::Down, Device::Touch, {at.x + 30 * i, at.y}, i + 1);
        for (unsigned i = 0; i < n; ++i)
            pointer(Input::Up, Device::Touch, {at.x + 30 * i, at.y}, i + 1);
        if (a.rebuild)
            layout();
    }
    void key(Key k, unsigned mods = 0) {
        ui::Event e{Input::KeyDown, Device::Keyboard};
        e.key = k;
        e.modifiers = mods;
        if (!a.keyboard(e))
            s().dispatch(e);
        settle_ink();
        if (a.rebuild)
            layout();
    }
    std::size_t count() const {
        return vector_line_plane_references(*a.project.active().document->data.active_plane()).size();
    }
    void stroke(Device device, float y, bool midway = false) {
        auto b = a.paper;
        auto pos = P{b.x + .3f * b.w, b.y + y * b.h};
        require(s().hit(pos) == Canvas, "canvas pointer target");
        pointer(Input::Down, device, pos);
        for (int i = 1; i <= 5; ++i) {
            pos.x += b.w * .052f;
            pointer(Input::Move, device, pos);
            if (midway && i == 2) {
                a.pencil_tap();
                require(a.options.tool == Tool::Pen, "Pencil tap tore live stroke");
            }
        }
        pointer(Input::Up, device, pos);
        a.update_hands(Clock::now());
        if (a.rebuild)
            layout();
    }
    Id ball(Panel kind) {
        for (auto [id, orb] : a.panels.layout.orbs)
            if (!orb.pager() && a.panels.layout.panels.at(id).kind == kind)
                return id;
        throw std::runtime_error("Missing floating orb");
    }
    void brush_layers() {
        stage = "CSP brushes stay on the selected vector and raster plane";
        a.load(cut());
        a.choose_layout(StudioLayout::standard());
        a.set_compact(false);
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        const auto size = doc.data.layers.size();
        const auto plane = doc.data.active_plane()->common.runtime_identity;
        a.update_brush(
            [](auto& b) {
                b.continuous = true;
                b.flow = .2;
            },
            false);
        auto held = P{a.paper.x + a.paper.w * .4f, a.paper.y + a.paper.h * .35f};
        pointer(Input::Down, Device::Pen, held);
        require(a.stationary.has_value(), "timer did not arm");
        auto next = a.stationary->next;
        auto total = a.submitted_packets;
        a.paint_at_rest(next - 1ms);
        require(a.submitted_packets == total, "timer fired early");
        a.paint_at_rest(next);
        require(a.submitted_packets == total + 1, "missing held sample");
        a.paint_at_rest(next + 5s);
        require(a.submitted_packets == total + 2, "timer caught up in a burst");
        pointer(Input::Up, Device::Pen, held);
        require(!a.stationary, "timer survived pen up");
        settle_ink();
        require(doc.can_undo(), "stationary brush failed to commit");
        doc.undo();
        a.update_brush(
            [](auto& b) {
                b.continuous = false;
                b.flow = 1;
            },
            false);
        a.refresh();
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .35f);
        wait_for_drawings();
        stroke(Device::Pen, .42f);
        wait_for_drawings();
        auto* ink = brush::ink_layer(doc.data);
        require(doc.data.layers.size() == size && doc.data.active_plane()->common.runtime_identity == plane && ink &&
                    ink->vector && ink->strokes.size() == 2 && ink->textured_lines.size() == 2,
                "CSP contact left its native drawing plane");
        stage = "CSP vector width, direct point edit, material and hover plane picker";
        a.select_tool(Tool::Inspect);
        layout();
        wait_for_drawings();
        require(a.inspection_editable() && s().contains(21404), "CSP object controls unavailable");
        auto old = a.inspection->lines.at(a.inspection->stroke);
        s().get(21404).on_event(s(), 21404, ui::Event{Input::Action});
        settle_ink();
        layout();
        wait_for_drawings();
        require(a.inspection->lines.at(a.inspection->stroke).half_width_bits != old.half_width_bits,
                "CSP width edit did not reach the native graph");
        auto seg = *a.inspection->segment();
        auto click_point =
            a.paper_transform.map(P{a.paper.x + a.paper.w * seg.control_x / (16.f * doc.data.base.width()),
                                    a.paper.y + a.paper.h * seg.control_y / (16.f * doc.data.base.height())});
        pointer(Input::Down, Device::Pen, click_point);
        auto drag = click_point;
        drag.y += 21;
        pointer(Input::Move, Device::Pen, drag);
        pointer(Input::Up, Device::Pen, drag);
        layout();
        wait_for_drawings();
        require(a.inspection->segment()->control_y != seg.control_y, "CSP control drag missed selected handle");
        image("vector-controls");
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        wait_for_drawings();
        auto main = doc.data.layers[0].current_plane;
        auto keyup = [&](Key k) {
            ui::Event e{Input::KeyUp, Device::Keyboard};
            e.key = k;
            a.keyboard(e);
            if (a.rebuild)
                layout();
        };
        auto hover = [&](P at) {
            pointer(Input::Move, Device::Pen, at);
            key(Key::F8);
            require(bool(a.hover_picker), "hover action unavailable");
            a.hover_tick(Clock::now() + 60ms);
            a.hover_tick(Clock::now() + 100ms);
        };
        P h{a.paper.x + a.paper.w * .41f, a.paper.y + a.paper.h * .42f};
        hover(h);
        key(Key::Down);
        key(Key::Return);
        key(Key::Escape);
        keyup(Key::F8);
        require(doc.data.layers[0].current_plane == main && !a.hover_picker, "cancel committed a plane");
        hover(h);
        key(Key::Down);
        key(Key::Return);
        keyup(Key::F8);
        require(doc.data.layers[0].current_plane != main && !a.hover_picker, "keyboard hold did not switch planes");
        wait_for_drawings();
        (void)s().paint(1);
        hover(h);
        image("hover");
        pointer(Input::Move, Device::Pen, {a.paper.x + .1f * a.paper.w, a.paper.y + .1f * a.paper.h});
        keyup(Key::F8);
        require(doc.data.layers[0].current_plane == main && !a.hover_picker,
                "hover trace lost confirmed plane over blank paper");
        require(brush::ink_layer(doc.data)->strokes.size() == 2, "hover dropped accidental ink");
        LayerCreateOptions frame;
        frame.family = 0x40001000;
        doc.insert_layer(size, make_layer(doc.data.base, frame), "Frame");
        const auto original_frame = doc.data.active_plane()->specific;
        a.resolve_tool();
        a.refresh();
        layout();
        wait_for_drawings();
        require(!a.supports(Tool::Ink) && s().contains(15719) && a.plane_title(size, 0) == tr("layers.origin_frame"),
                "a native origin frame looks like paintable raster");
        image("guide-target");
        click(15719);
        layout();
        wait_for_drawings();
        require(doc.data.current_layer == int(size) && doc.data.active_plane()->raster && a.options.tool == Tool::Ink,
                "one-click raster layer did not keep the selected brush");
        stroke(Device::Pen, .52f);
        wait_for_drawings();
        const auto raster = doc.data.active_plane()->common.runtime_identity;
        doc.transact(
            "Raster edit", [](auto& data) { data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 20, 50)); },
            HistorySelection::PreserveCurrent);
        a.refresh();
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .62f);
        wait_for_drawings();
        require(doc.data.layers.size() == size + 2 && doc.data.layers.back().planes.at(0).specific == original_frame &&
                    doc.data.active_plane()->common.runtime_identity == raster &&
                    doc.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(255, 20, 50) &&
                    brush::ink_layer(doc.data) && brush::ink_layer(doc.data)->strokes.size() == 1,
                "CSP raster duplicated after a non-brush edit");
        image("real-raster");
        click(15717);
        layout();
        wait_for_drawings();
        require(doc.data.layers.size() == size + 1 && doc.data.layers.back().planes.at(0).specific == original_frame,
                "trash action did not preserve the frame");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.data.active_plane()->common.runtime_identity == raster,
                "undo did not return to the deleted raster");
        a.load(cut());
        layout();
        wait_for_drawings();
    }
    void welcome() {
        stage = "Recent projects and resume";
        Home written;
        auto settings = tmp / "catalog" / "preferences.json";
        auto sessions = tmp / "resume";
        written.start(settings, sessions);
        const auto first = tmp / "first.star", second = tmp / "second.star";
        auto thumbnail = std::make_shared<ui::Image>(16, 9);
        thumbnail->rgba[1] = 83;
        written.remember({first, "one", "", {}, thumbnail});
        written.remember({second, "two"});
        written.remember({first, "new name", "24 fps", {}, nullptr, 83});
        written.flush();
        Home reopened;
        reopened.start(settings, sessions);
        reopened.flush();
        require(!reopened.read_error && reopened.recent.size() == 2 && reopened.recent[0].name == "new name" &&
                    reopened.recent[0].path == first && reopened.recent[0].frames == 83 && reopened.recent[0].image &&
                    reopened.recent[0].image->rgba[1] == 83,
                "home MRU lost thumbnail, count or order");
        reopened.remove(first);
        reopened.flush();
        Home removed;
        removed.start(settings, sessions);
        removed.flush();
        require(!removed.session && removed.recent.size() == 1 && removed.recent[0].path == second,
                "forgetting one project removed the wrong entry");
        auto key = a.project.key(a.project.active_id());
        a.set_compact(false);
        layout();
        const auto frame = a.frame;
        const auto scroll = a.pan;
        click(HomeButton);
        layout();
        require(a.last_caption.starts_with(tr("studio.product")) &&
                    a.last_caption.find("studio.product") == std::string::npos,
                "home title did not resolve after translation load");
        require(a.home.visible && s().contains(21002) && s().contains(21003) && s().contains(21005) &&
                    s().get(21005).enabled,
                "home missing new, open or continue");
        auto& badge = a.home.version;
        const auto brand = center(s().bounds(21001));
        const auto outside = center(s().bounds(21005));
        auto advance = [&](int ms) { return badge.advance(badge.last + std::chrono::milliseconds(ms), false); };
        require(!studio_version().empty() && s().get(21001).accessible_name.ends_with(studio_version()) &&
                    !badge.visible() && badge.progress == 0,
                "home version should start hidden");
        image("home-hidden");
        pointer(Input::Move, Device::Mouse, brand);
        require(advance(90) && badge.progress > 0 && badge.progress < 1, "version did not fade in on hover");
        image("home-hover");
        layout();
        require(badge.visible(), "a refresh of the recent projects list cancelled the hover");
        const auto halfway = badge.progress;
        pointer(Input::Move, Device::Mouse, outside);
        require(advance(35) && badge.progress < halfway && badge.progress > 0, "version snapped on hover reversal");
        require(advance(200) && badge.progress == 0 && !advance(30), "version did not finish fading out");
        pointer(Input::Move, Device::Mouse, brand);
        click(21001, Device::Mouse);
        pointer(Input::Move, Device::Mouse, outside);
        require(advance(200) && badge.progress == 1 && !advance(12), "clicked version did not stay visible");
        image("home-version");
        const auto prior_view = s().viewport();
        const auto prior_theme = s().theme();
        s().set_theme(ui::Theme::Light);
        s().resize(520, 380);
        layout();
        require(badge.visible() && s().hit(center(s().bounds(21001))) == 21001, "compact version button lost its pin");
        image("home-narrow");
        s().resize(prior_view.w, prior_view.h);
        s().set_theme(prior_theme);
        layout();
        click(21001, Device::Mouse);
        require(advance(200) && badge.progress == 0, "second click must dismiss even under the pointer");
        pointer(Input::Move, Device::Mouse, outside);
        pointer(Input::Move, Device::Mouse, brand);
        require(badge.visible(), "hover did not re-arm after dismiss");
        pointer(Input::Move, Device::Mouse, outside);
        click(21001);
        require(badge.advance(Clock::now(), true) && badge.progress == 1, "touch or reduced motion version reveal");
        click(21001);
        require(advance(200) && badge.progress == 0, "touch version dismiss");
        click(21001);
        click(21005);
        layout();
        require(!a.home.visible && a.project.key(a.project.active_id()) == key, "continue changed active document");
        a.set_compact(true);
        a.liquid.menu = true;
        layout();
        click(HomeButton);
        require(a.home.visible && !a.liquid.menu && s().get(21005).selected, "compact home button");
        require(!badge.visible() && badge.progress == 0, "a previous version pin leaked into a new home visit");
        click(21005);
        require(a.panels.layout.liquid && a.project.key(a.project.active_id()) == key && a.frame == frame &&
                    a.pan.x == scroll.x && a.pan.y == scroll.y,
                "home changed the active workspace");
        a.set_compact(false);
        layout();
    }
    void view_routes(const char* library = nullptr) {
        stage = "canvas view processing and editable aliases";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        a.load(cut());
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .28f);
        a.choose_layout(std::move(desk));
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        wait_for_drawings();
        s().paint();
        if (library) {
            a.drop_file({utf8(fs::absolute(path_of(library))), center(a.paper), 0, {}});
            auto& shelf = a.brush_book;
            while (shelf.importer_busy()) {
                if (shelf.importing.valid())
                    shelf.importing.wait();
                a.poll_brushes();
            }
            layout();
            wait_for_drawings();
            auto loaded = InputProfile::read(a.binding_path(), a.options);
            auto lookup = [&](Output op) -> const Subtool& {
                auto row = std::ranges::find_if(loaded.subtools, [&](auto& s) {
                    return s.id.starts_with("csp-") && s.options.process.output == op;
                });
                if (row == loaded.subtools.end())
                    throw std::runtime_error("missing navigation preset " + std::to_string(int(op)));
                return *row;
            };
            require(lookup(Output::ViewPan).tool == Tool::Hand && lookup(Output::ZoomIn).tool == Tool::Zoom &&
                        lookup(Output::ZoomOut).tool == Tool::Zoom &&
                        lookup(Output::TurnView).options.process.view.degrees == 45 &&
                        lookup(Output::PickActive).options.process.view.preview &&
                        !lookup(Output::PickDisplay).options.process.view.preview &&
                        lookup(Output::PlaceText).options.process.view.text_size == 10 &&
                        !lookup(Output::PlaceText).options.process.view.font.empty() &&
                        lookup(Output::LayerMove).tool == Tool::Move &&
                        lookup(Output::EditObject).tool == Tool::Object &&
                        lookup(Output::ReferenceMove).tool == Tool::LightMove &&
                        lookup(Output::FrameScrub).options.process.input == Form::Horizontal,
                    "import and restore view presets");
            a.keys = std::move(loaded);
            a.choose_tool(Tool::Pen, "pen/thin");
            layout();
            auto imported = std::ranges::count_if(a.keys.subtools, [](auto& t) { return t.id.starts_with("csp-"); });
            if (imported > 11) {
                auto pick = [&](Output output) -> const Subtool& {
                    auto result = std::ranges::find_if(a.keys.subtools, [&](auto& s) {
                        return s.id.starts_with("csp-") && s.options.process.output == output;
                    });
                    if (result == a.keys.subtools.end())
                        throw std::runtime_error("missing pattern operation");
                    return *result;
                };
                const auto& arc = pick(Output::CircularText).options.process;
                require(pick(Output::ToneMove).tool == Tool::Move && pick(Output::GridMove).tool == Tool::Move &&
                            arc.input == Form::Point && arc.view.text_size == 30 && arc.view.arc.radius == 100 &&
                            !arc.view.arc.inward,
                        "special navigation and text import lost target or geometry");
            }
            // Keep every registered preset intact while exercising the same
            // slot-editing path on a private input profile.
            auto scratch = a.keys;
            auto live = a.options;
            int alternate = 0;
            for (auto& s : scratch.subtools)
                if (s.id.starts_with("csp-")) {
                    auto before = s.options.process.input;
                    auto forms = compatible_inputs(*s.output());
                    if (auto it = std::ranges::find_if(forms, [&](auto f) { return f != before; }); it != forms.end()) {
                        s.configure(*s.output(), *it);
                        ++alternate;
                    }
                    auto* other =
                        recipe(s.target() == Tool::SelectRegion ? "studio/figures/line" : "studio/selectRegion/box");
                    s.configure(*other, Form::Cubic);
                    s.options.process.point_input = false;
                }
            Temporary temporary;
            auto file = temporary.path / "changed.json";
            scratch.save(file, live);
            auto changed = InputProfile::read(file, live);
            std::ptrdiff_t restored = 0;
            for (const auto& original : a.keys.subtools)
                if (original.id.starts_with("csp-")) {
                    auto* slot = changed.edit_slot(original.id);
                    require(slot && slot->tool == original.tool && slot->options.process.input == Form::Cubic &&
                                !slot->options.process.point_input && slot->target() != original.target(),
                            "reassigned imported tool did not reopen");
                    auto forms = compatible_inputs(*original.output());
                    auto next =
                        std::ranges::find_if(forms, [&](auto f) { return f != original.options.process.input; });
                    auto old = slot->stored.find(original.output()->id);
                    require(old != slot->stored.end() &&
                                old->second.input == (next == forms.end() ? original.options.process.input : *next),
                            "inactive imported input lost");
                    slot->restore_output();
                    require(slot->output() == original.registered() &&
                                slot->options.process.input == original.options.process.input &&
                                slot->options.process.output == original.options.process.output &&
                                slot->options.process.point_input == original.options.process.point_input,
                            "reset did not recover the imported input and output");
                    ++restored;
                }
            require(restored == imported, "missing reconfigured tool");
            std::cout << "Changed and restored " << restored << " outputs and " << alternate << " alternate inputs"
                      << std::endl;
            std::cout << "Imported and reloaded " << imported << " subtools" << std::endl;
        }
        auto control = [&](Id id) { return a.panels.control(props, id).value(); };
        auto choose = [&](Id local, std::string_view text) {
            auto id = control(local);
            auto& widget = s().get(id);
            auto it = std::ranges::find(widget.items, text);
            if (it == widget.items.end())
                throw std::runtime_error("missing view operation " + std::string(text));
            s().set_value(id, double(it - widget.items.begin()));
            auto fn = widget.on_event;
            fn(s(), id, {Input::Change});
            layout();
            s().paint();
        };
        auto route = [&](std::string_view name) {
            auto pick = name == "viewTool.fromCanvas" || name == "viewTool.fromLayer" || name == "pattern.filter";
            choose(25510, tr(pick ? "shelf.pick" : "shelf.view"));
            choose(26670, tr(name));
        };
        auto shape = [&](Form f) { choose(25511, tr(input_name(f))); };
        auto drag = [&](P first, P last) {
            if (s().hit(first) != Canvas)
                throw std::runtime_error("view gesture misses canvas");
            pointer(Input::Down, Device::Pen, first);
            pointer(Input::Move, Device::Pen, last);
            pointer(Input::Up, Device::Pen, last);
            layout();
            wait_for_drawings();
            s().paint();
        };
        auto start = center(a.paper);
        auto old = a.pan;
        route("layout.hand");
        shape(Form::Horizontal);
        drag(start, {start.x + 72, start.y + 31});
        require(std::abs(a.pan.x - old.x - 72) < .01 && a.pan.y == old.y && !a.project.active().document->can_undo(),
                "a reassigned pen did not pan horizontally");
        route("viewTool.zoomOut");
        shape(Form::Point);
        auto zoom = a.zoom;
        drag(start, start);
        require(std::abs(a.zoom - zoom / 1.25) < .001, "tap out direction");
        route("viewTool.zoomIn");
        shape(Form::Box);
        zoom = a.zoom;
        drag({start.x - 45, start.y - 26}, {start.x + 45, start.y + 26});
        require(a.zoom > zoom * 2, "zoom rectangle");
        a.reset_view();
        layout();
        s().paint();
        route("layout.rotate");
        shape(Form::Horizontal);
        click(control(25903));
        drag(start, {start.x + 66, start.y + 23});
        require(std::abs(a.angle - 30.) < .001, "rotation step ignored during axis drag");
        a.reset_view();
        layout();
        s().paint();
        a.seek(0);
        layout();
        wait_for_drawings();
        s().paint();
        route("viewTool.frames");
        shape(Form::Horizontal);
        drag(start, {start.x + 97, start.y + 8});
        require(a.frame == 4 && !a.dragging, "frame drag from canvas");
        a.seek(0);
        layout();
        wait_for_drawings();
        s().paint();
        route("viewTool.drawings");
        shape(Form::Vertical);
        drag(start, {start.x - 31, start.y + 47});
        require(a.frame == 6 && !a.dragging, "drawing drag failed to skip held frames");
        click(control(25902));
        drag(start, {start.x + 45, start.y + 24});
        require(a.frame == 3 && !a.dragging, "reversed drawing scrub");
        auto settings = tmp / "view-gestures.json";
        a.keys.save(settings, a.options);
        auto restored = InputProfile::read(settings, a.options);
        auto* assigned = restored.slot("pen/thin");
        require(assigned && assigned->target() == Tool::Hand && assigned->options.process.output == Output::CelScrub &&
                    assigned->options.process.view.reverse && assigned->options.process.input == Form::Vertical &&
                    assigned->stored.at("view/rotate").view.snap,
                "view route did not survive reload");
        a.keys = std::move(restored);
        layout();
        s().paint();
        click(control(25512));
        require(a.keys.target(Tool::Pen) == Tool::Pen, "view restore");
        stage = "eyedropper active layer and displayed area";
        auto p = Project::create(280, 180, 144, 1, false);
        auto& d = p.active().document->data;
        auto& art = *d.active_plane()->raster;
        for (int y = 45; y < 126; ++y)
            for (int x = 55; x < 225; ++x)
                art.set_pixel(x, y, x < 140 ? Pixel::rgba8(248, 24, 30) : Pixel::rgba8(48, 214, 66));
        auto above = make_layer(d.base, {});
        auto& blue = *above.planes.at(above.current_plane).raster;
        for (int y = 42; y < 130; ++y)
            for (int x = 40; x < 240; ++x)
                blue.set_pixel(x, y, Pixel::rgba8(21, 72, 220));
        d.layers.push_back(std::move(above));
        a.load(std::move(p));
        a.reset_view();
        a.select_tool(Tool::Dropper);
        layout();
        wait_for_drawings();
        s().paint();
        auto pt = [&](float x, float y) {
            return a.paper_transform.map(P{a.paper.x + x * a.paper.w / 280.f, a.paper.y + y * a.paper.h / 180.f});
        };
        auto finish = [&] {
            auto deadline = Clock::now() + 10s;
            while (a.pick_state || a.pick_job.valid()) {
                a.poll_pick();
                if (Clock::now() > deadline)
                    throw std::runtime_error("layer eyedropper timeout");
                std::this_thread::yield();
            }
            layout();
            s().paint();
        };
        auto pixel = pt(95, 82);
        a.set_color(0x101010);
        route("viewTool.fromCanvas");
        shape(Form::Point);
        drag(pixel, pixel);
        finish();
        auto composite = a.ink_colors[a.ink_index];
        route("viewTool.fromLayer");
        shape(Form::Point);
        drag(pixel, pixel);
        finish();
        auto under = a.ink_colors[a.ink_index];
        require((composite & 255) > 208 && (under >> 16) >= 242 && (under & 255) < 38,
                "wrong source in layer eyedropper");
        shape(Form::Box);
        drag(pt(80.25f, 60.25f), pt(199.25f, 110.25f));
        finish();
        auto mixed = a.ink_colors[a.ink_index];
        require(std::abs(int(mixed >> 16) - 148) <= 1 && std::abs(int((mixed >> 8) & 255) - 119) <= 1 &&
                    std::abs(int(mixed & 255) - 48) <= 1,
                "rectangle did not average the covered area");
        shape(Form::Ellipse);
        drag(pt(80.25f, 60.25f), pt(199.25f, 110.25f));
        finish();
        require(a.ink_colors[a.ink_index] == mixed, "ellipse average lost symmetry");
        image("sample-layer");
        shape(Form::Point);
        drag(pixel, pixel);
        a.set_color(0x3581ef);
        finish();
        require(a.ink_colors[a.ink_index] == 0x3581ef, "late sample overrode a newer colour choice");
        route("pattern.filter");
        shape(Form::Point);
        a.project.active().document->data.layers.back().appearance.draft = true;
        auto toggle = control(25916);
        if (!a.keys.slot(a.keys.current(Tool::Dropper))->options.process.omit_draft)
            click(toggle);
        layout();
        s().paint();
        drag(pixel, pixel);
        finish();
        require(a.ink_colors[a.ink_index] == under, "filtered eyedropper still sampled the draft");
        auto& top = a.project.active().document->data.layers.back();
        top.appearance.draft = false;
        top.appearance.purpose = LayerAppearance::Purpose::Balloon;
        drag(pixel, pixel);
        finish();
        require(a.ink_colors[a.ink_index] == composite, "balloon missing without the exclusion");
        click(control(25915));
        drag(pixel, pixel);
        finish();
        require(a.ink_colors[a.ink_index] == under && top.common.flags[1],
                "balloon filter changed the drawing or sampled the balloon");
        top.appearance.purpose = LayerAppearance::Purpose::Artwork;
        click(control(25512));
        require(a.keys.target(Tool::Dropper) == Tool::Dropper, "restore default eyedropper");
        a.choose_tool(Tool::LayerPick, "studio/pickLayer/pick");
        layout();
        auto& data = a.project.active().document->data;
        auto old_layer = data.current_layer;
        top.common.flags[0] = 1;
        click(control(25917));
        shape(Form::Point);
        drag(pixel, pixel);
        finish();
        require(data.current_layer == old_layer, "point pick selected an excluded locked layer");
        shape(Form::Box);
        drag(pt(70, 65), pt(118, 100));
        finish();
        require(data.current_layer == old_layer && top.common.flags[1], "box pick selected an excluded locked layer");
        top.common.flags[0] = 0;
        top.appearance.purpose = LayerAppearance::Purpose::SolidFill;
        drag(pt(70, 65), pt(118, 100));
        finish();
        require(data.current_layer == old_layer, "solid-fill exclusion did not apply to a box pick");
        top.appearance.purpose = LayerAppearance::Purpose::Artwork;
        shape(Form::Ellipse);
        drag(pt(19.5f, 21.5f), pt(40.5f, 42.5f));
        finish();
        require(data.current_layer == old_layer, "elliptical layer pick included an outside corner");
        shape(Form::Box);
        drag(pt(19.5f, 21.5f), pt(40.5f, 42.5f));
        finish();
        require(std::size_t(data.current_layer) + 1 == data.layers.size() && data.current_layer != old_layer &&
                    a.ink_colors[a.ink_index] == under,
                "area layer pick missed a painted corner or changed ink");
        a.project.select_plane(old_layer, data.layers.at(old_layer).current_plane);
        a.pick_area({10, 10}, {249, 143}, Form::Ellipse);
        a.discard_pick();
        finish();
        require(data.current_layer == old_layer, "canceled layer search changed the active plane");
        a.select_tool(Tool::Pen);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void eraser_controls() {
        stage = "eraser options, coverage and registered defaults";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& entry : brush::builtins())
            a.keys.add_brush(entry, a.options);
        StudioLayout layout_state;
        auto props = layout_state.make(Panel::Properties);
        layout_state.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .31f);
        a.choose_layout(std::move(layout_state));
        a.load(Project::create(340, 180, 200, 1, true));
        a.mode_change(Mode::Stylos);
        auto choose = [&](std::string id) {
            a.choose_tool(Tool::Eraser, id);
            layout();
            wait_for_drawings();
            s().paint();
        };
        auto control = [&](Id local) {
            auto id = a.panels.control(props, local);
            if (!id || !s().contains(*id))
                throw std::runtime_error("missing eraser property " + std::to_string(local));
            return *id;
        };
        auto change = [&](Id local, unsigned n) {
            auto id = control(local);
            s().set_value(id, n);
            auto fn = s().get(id).on_event;
            fn(s(), id, ui::Event{Input::Change});
            layout();
        };
        auto toggle = [&](Id local) {
            auto id = control(local);
            auto fn = s().get(id).on_event;
            fn(s(), id, ui::Event{Input::Action});
            layout();
        };
        auto profile = tmp / "erase-properties.json";
        choose("studio/eraser/all");
        require(s().get(control(28001)).selected && s().get(control(25494)).items.size() == 3,
                "through preset lost its defaults");
        toggle(28001);
        require(!a.panels.control(props, 25494) && !s().get(control(28001)).selected, "cannot turn penetration off");
        choose("eraser/part");
        toggle(28001);
        change(25494, 1);
        change(174, 2);
        require(a.options.eraser.vector_eraser_type == 2 && a.keys.slot("eraser/part")->options.process.erase_through,
                "vector method and through switch are not independent");
        toggle(25573);
        image("erase-scope");
        choose("studio/eraser/intersection");
        require(!s().get(control(28001)).selected && s().get(control(174)).value == 2, "old preset migration");
        change(174, 0);
        a.keys.save(profile, a.options);
        StrokeOptions restored;
        auto next = InputProfile::read(profile, restored);
        auto part = next.slot("eraser/part");
        require(part && part->options.process.erase_through && part->options.process.erase_scope == EraseScope::Group &&
                    part->options.eraser.vector_eraser_type == 2 && part->options.process.intersect_layers &&
                    !next.slot("studio/eraser/all")->options.process.erase_through &&
                    !next.slot("studio/eraser/intersection")->options.eraser.vector_eraser_type,
                "reopened eraser conflated scope and method");
        auto routed = next.edit_slot("pen/thin");
        require(routed, "routed eraser setup");
        routed->configure(*recipe("studio/eraser/all"), Form::Brush);
        routed->options.process.erase_scope = EraseScope::Layer;
        routed->options.process.erase_method = 2;
        next.save(profile, restored);
        next = InputProfile::read(profile, restored);
        next.contact("pen/thin", restored);
        require(restored.process.erase_through && restored.process.erase_scope == EraseScope::Layer &&
                    restored.eraser.vector_eraser_type == 2,
                "routed eraser lost independent vector method");
        auto page = Project::create(340, 180, 200, 1, false);
        auto& raster = *page.active().document->data.active_plane()->raster;
        for (int y = 0; y < 180; ++y)
            for (int x = 0; x < 340; ++x)
                raster.set_pixel(x, y, Pixel::rgba8(32, 43, 84));
        const auto original = raster;
        a.load(std::move(page));
        a.reset_view();
        choose("studio/eraser/hard");
        change(28003, 1);
        change(28010, 87);
        change(28013, 31);
        require(s().get(control(28002)).value == 1, "paper did not select the brush tip");
        a.options.eraser.pressure_on = false;
        a.options.eraser.width_px = 30;
        a.keys.save(profile, a.options);
        StrokeOptions o;
        auto reload = InputProfile::read(profile, o);
        auto& cfg = reload.slot("studio/eraser/hard")->options.process.eraser_surface;
        require(cfg.tip == "round" && cfg.paper == "@fine" && cfg.strength == 87 && cfg.angle == 31,
                "paper or raster controls not saved");
        a.keys = std::move(reload);
        a.options = o;
        choose("studio/eraser/hard");
        auto& doc = *a.project.active().document;
        stroke(Device::Pen, .5f);
        wait_for_drawings();
        auto& art = *doc.data.active_plane()->raster;
        std::set<unsigned> alpha;
        for (int x = 117; x < 177; ++x)
            alpha.insert(art.pixel(x, 90).a);
        require(alpha.size() > 6 && *alpha.begin() < 60000 && art.pixel(130, 58).a == 65535,
                "raster eraser ignored texture or exceeded diameter");
        image("eraser-paper");
        auto painted = art;
        auto cel = tmp / "paper-eraser.cel";
        a.project.save(a.project.active_id(), cel);
        auto reopened = Project::open(cel);
        require(!reopened.active().ink_mismatch &&
                    reopened.active().document->data.active_plane()->raster->same_pixels(painted),
                "paper eraser changed on reopen");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.data.active_plane()->raster->same_pixels(original),
                "paper eraser undo");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void eraser_materials(std::span<char*> files = {}) {
        stage = "named eraser material, saved gestures and pen memory";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        auto page = Project::create(340, 180, 200, 1, false);
        auto& art = *page.active().document->data.active_plane()->raster;
        for (int y = 20; y < 160; ++y)
            for (int x = 18; x < 322; ++x)
                art.set_pixel(x, y, Pixel::rgba8(36, 76, 106));
        auto original = art;
        a.load(std::move(page));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout layout_state;
        auto props = layout_state.make(Panel::Properties);
        layout_state.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .26f);
        a.choose_layout(std::move(layout_state));
        a.choose_tool(Tool::Ink, "ink-pen");
        a.preferences_.liquid.pencil = PencilTap::PenEraser;
        layout();
        wait_for_drawings();
        s().paint();
        const auto owner = a.options.ink_style;
        const auto eraser_size = a.options.eraser.width_px;
        std::vector<std::string> slots;
        if (files.empty()) {
            auto style = std::make_shared<brush::Style>();
            style->size = 16;
            style->blend = brush::Composite::Erase;
            brush::Preset eraser{"test/matte", "Frame cleanup", style, true, Form::Line};
            a.write_brush_override(eraser);
            a.brush_book.save();
            slots.push_back(eraser.id);
        } else {
            auto& shelf = a.brush_book;
            for (auto* name : files) {
                const auto previous = shelf.edited.size();
                a.drop_file({utf8(fs::absolute(path_of(name))), center(a.paper), 0, {}});
                auto deadline = Clock::now() + 20s;
                while (shelf.importer_busy()) {
                    if (shelf.importing.valid())
                        shelf.importing.wait();
                    a.poll_brushes();
                    require(Clock::now() < deadline, "import eraser timeout");
                }
                require(shelf.edited.size() == previous + 1 && shelf.edited.back().eraser_tool,
                        "import did not register an eraser");
                slots.push_back(shelf.edited.back().id);
                if (a.brush_editor)
                    a.close_brushes();
                layout();
                wait_for_drawings();
            }
        }
        auto deadline = Clock::now() + 15s;
        while (a.brush_book.dirty || a.brush_book.saving.valid()) {
            a.poll_brushes();
            require(Clock::now() < deadline, "erase preset not saved");
        }
        a.write_input_settings(a.keys, a.options);
        auto& doc = *a.project.active().document;
        StrokeOptions restored;
        auto next = InputProfile::read(a.binding_path(), restored);
        for (auto& item : brush::builtins())
            next.add_brush(item, restored);
        for (auto& item : brush::read_library(a.brush_book.path))
            next.add_brush(item, restored);
        require(next.current(Tool::Ink) == "ink-pen" && a.options.ink_style == owner,
                "eraser import replaced current pen");
        a.keys = std::move(next);
        a.options = std::move(restored);
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        wait_for_drawings();
        auto xy = [&](float x, float y) {
            return a.paper_transform.map(P{a.paper.x + x * a.paper.w / 340, a.paper.y + y * a.paper.h / 180});
        };
        auto drag = [&](Device device) {
            auto start = xy(44, 93);
            require(s().hit(start) == Canvas, "erase point not on canvas");
            pointer(Input::Down, device, start);
            for (int n = 1; n < 48; ++n)
                pointer(Input::Move, device, xy(44 + n * 5, 93));
            pointer(Input::Up, device, xy(284, 93));
            layout();
            wait_for_drawings();
            s().paint();
        };
        for (auto& slot : slots) {
            stage = "eraser material " + slot;
            auto* item = a.keys.edit_slot(slot);
            require(item && item->eraser_tip() && item->owns_tip() && item->options.ink_style &&
                        item->options.ink_style->blend == brush::Composite::Erase,
                    "eraser slot or mode lost on reopen");
            a.choose_tool(Tool::Eraser, slot);
            layout();
            wait_for_drawings();
            s().paint();
            require(a.active_tip()->id == slot && a.options.tool == Tool::Eraser &&
                        a.options.eraser.width_px == eraser_size,
                    "eraser changed the native settings");
            require(a.panels.control(props, 3860).has_value(), "material eraser has no brush manager");
            const auto saved_size = item->options.ink_style->size;
            auto previous = a.options.ink_style;
            a.option_command("OPTION_LARGER");
            layout();
            require(a.active_tip()->options.ink_style->size > saved_size && previous == a.options.ink_style,
                    "eraser shortcut resized a drawing brush");
            a.option_command("OPTION_SMALLER");
            layout();
            drag(Device::Pen);
            require(!doc.data.active_plane()->raster->same_pixels(original), "eraser did not edit its raster");
            if (files.empty())
                image("registered-eraser");
            require(a.command(RETAS_UNDO) == RETAS_OK && doc.data.active_plane()->raster->same_pixels(original),
                    "eraser undo changed the source raster");
            layout();
            wait_for_drawings();
            a.pencil_tap();
            layout();
            require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == "ink-pen" &&
                        previous == a.options.ink_style,
                    "Pencil tap did not restore the selected brush");
            drag(Device::Eraser);
            require(a.options.tool == Tool::Ink && !doc.data.active_plane()->raster->same_pixels(original),
                    "inverted stylus changed the regular tool or omitted its named eraser");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
            require(doc.data.active_plane()->raster->same_pixels(original), "inverted stylus undo");
            a.pencil_tap();
            layout();
            require(a.options.tool == Tool::Eraser && a.keys.current(Tool::Eraser) == slot,
                    "Pencil tap changed the selected eraser");
            if (!files.empty())
                std::cout << "Eraser applied via tool and inverted stylus" << std::endl;
        }
        if (files.empty()) {
            auto* item = a.keys.edit_slot(slots.front());
            require(item->initial_form() == Form::Line && item->options.process.input == Form::Line,
                    "registered eraser lost the line gesture");
            item->configure(*recipe("view/hand"), Form::Horizontal);
            item->restore_output();
            require(item->target() == Tool::Ink && item->options.process.input == Form::Line &&
                        item->options.ink_style->blend == brush::Composite::Erase,
                    "restore replaced the material");
            a.open_brushes();
            layout();
            require(a.brush_editor && a.brush_editor->id == slots.front(), "eraser properties opened the pen");
            a.brush_editor->name = "Second cleanup";
            a.register_brush(true);
            layout();
            auto copy = std::string(a.keys.current(Tool::Eraser));
            require(copy != slots.front() && a.keys.slot(copy)->eraser_tip() && a.options.tool == Tool::Eraser &&
                        a.keys.current(Tool::Ink) == "ink-pen",
                    "copied eraser moved to pen");
            a.remove_brush();
            a.remove_brush();
            a.close_brushes();
            require(!a.keys.slot(copy) && !a.keys.current(Tool::Eraser).empty() &&
                        a.keys.current(Tool::Ink) == "ink-pen",
                    "removing the eraser left a stale active slot");
        }
        a.choose_tool(Tool::Ink, "ink-pen");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void layer_motion() {
        stage = "moving image art and copied selections";
        a.set_compact(false);
        a.keys = InputProfile::read({}, a.options);
        a.load(Project::create(440, 260, 144, 1, false));
        auto& doc = *a.project.active().document;
        auto& data = doc.data;
        const auto first = data.layers.size();
        auto layer = make_layer(data.base, {});
        layer.planes.front().raster->set_pixel(131, 73, Pixel::rgba8(255, 0, 0));
        data.layers.push_back(std::move(layer));
        const auto original = data.current_layer;
        a.project.select_plane(original, data.layers.at(original).current_plane);
        a.choose_tool(Tool::Move, "view/layer");
        layout();
        wait_for_drawings();
        a.view_config = ProcessSettings::from(*recipe("view/layer"));
        auto& cfg = a.view_config;
        cfg.view.pick_under_pointer = true;
        cfg.parameters.keep_original = true;
        auto at = [&](int index, int x, int y) {
            auto& l = data.layers.at(index);
            return l.planes.at(l.current_plane).raster->pixel(x - l.common.x, y - l.common.y).a;
        };
        a.move_art({131, 73}, {171, 93}, false);
        require(data.layers.size() == first + 2 && data.current_layer == original && at(first, 131, 73) &&
                    at(first + 1, 171, 93) && !at(first + 1, 131, 73),
                "clicked copy modified source or stole selection");
        doc.undo();
        require(data.layers.size() == first + 1 && at(first, 131, 73), "duplicate layer did not undo together");
        cfg.parameters.select_moved = true;
        cfg.parameters.keep_original = false;
        a.move_art({131, 73}, {165, 79}, false);
        require(std::size_t(data.current_layer) == first && at(first, 165, 79) && !at(first, 131, 73),
                "moved layer not selected");
        doc.undo();
        doc.region_selection = rectangle_selection({121, 64, 20, 18});
        cfg.parameters.move_inside = true;
        cfg.parameters.keep_original = true;
        a.move_art({131, 73}, {150, 68}, false);
        require(at(first, 131, 73) && at(first, 150, 68) && doc.region_selection.contains_document(150, 68),
                "selected layer content was not copied");
        doc.undo();
        require(at(first, 131, 73) && !at(first, 150, 68) && doc.region_selection.contains_document(131, 73),
                "paired move history");
        a.choose_layout(StudioLayout::standard());
        a.refresh();
        layout();
    }
    void positioned_input() {
        stage = "place individual anchors in existing subtools";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        a.load(Project::create(440, 260, 144, 2, false));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        auto& doc = *a.project.active().document;
        auto refresh = [&] {
            settle_ink();
            if (a.rebuild)
                layout();
            wait_for_drawings();
            s().paint();
        };
        auto choose = [&](Tool t, std::string_view id) {
            a.choose_tool(t, id);
            layout();
            refresh();
            require(a.options.tool == t && a.keys.current(t) == id, "path tool selection");
        };
        auto xy = [&](float x, float y) {
            return a.paper_transform.map(P{a.paper.x + x * a.paper.w / 440, a.paper.y + y * a.paper.h / 260});
        };
        auto place = [&](P from, P to) {
            require(s().hit(from) == Canvas, "point gesture outside canvas");
            pointer(Input::Down, Device::Pen, from);
            if (to.x != from.x || to.y != from.y)
                pointer(Input::Move, Device::Pen, to);
            pointer(Input::Up, Device::Pen, to);
            refresh();
        };
        auto tap = [&](int x, int y) { place(xy(x, y), xy(x, y)); };
        auto clear = [&] {
            require(a.command(RETAS_UNDO) == RETAS_OK, "one path should take one undo step");
            refresh();
        };
        auto visible = [&](int x, int y, int radius = 2) {
            auto& r = *doc.data.active_plane()->raster;
            for (int v = y - radius; v <= y + radius; ++v)
                for (int u = x - radius; u <= x + radius; ++u)
                    if (r.pixel(u, v).a)
                        return true;
            return false;
        };
        const auto first = a.project.active_id();
        choose(Tool::Figure, "studio/figures/box");
        auto& figure = a.keys.edit_slot("studio/figures/box")->options.process.parameters;
        figure.center = true;
        figure.aspect = true;
        figure.aspect_mode = 1;
        figure.width = {128, 0};
        figure.height = {70, 0};
        figure.round_corners = true;
        figure.radius = {32, 0};
        figure.round_by = 1;
        figure.draw_mode = 2;
        tap(200, 130);
        require(visible(200, 130) && visible(263, 130) && !visible(268, 130, 1) && !visible(137, 96, 0),
                "tapping a fixed-size rounded rectangle missed the fill, edge, or corner");
        clear();
        figure.aspect = false;
        figure.round_corners = false;
        figure.rotate_after = true;
        figure.draw_mode = 0;
        place(xy(200, 130), xy(270, 165));
        require(a.point_current() && !doc.can_undo(), "sizing an unconfirmed rotated shape painted the page");
        tap(165, 200);
        require(!a.point_path && visible(200, 178) && !visible(249, 130),
                "second click did not rotate about the center");
        clear();
        choose(Tool::Figure, "studio/figures/poly");
        auto& curve = a.keys.edit_slot("studio/figures/poly")->options.process.parameters;
        curve.curve_kind = 3;
        curve.point_method = 1;
        place(xy(86, 168), xy(86, 68));
        place(xy(326, 168), xy(326, 220));
        click(25986);
        refresh();
        require(visible(206, 111, 4) && !visible(206, 168), "cubic drag handles lost on release");
        clear();
        a.keys.edit_slot("studio/figures/poly")->options.process.parameters.curve_kind = 0;
        tap(60, 95);
        tap(215, 38);
        tap(381, 95);
        tap(215, 38);
        place(xy(224, 95), xy(224, 132));
        click(25986);
        refresh();
        require(visible(224, 132, 3) && !visible(215, 38), "tap deletion or insertion into a live segment");
        clear();
        choose(Tool::SelectRegion, "studio/selectRegion/lasso");
        a.keys.edit_slot("studio/selectRegion/lasso")->options.process.lasso_mode = 1;
        place(xy(35, 43), xy(255, 43));
        tap(255, 153);
        tap(35, 173);
        require(a.point_current() && !doc.region_selection.active(), "multipart lasso committed at the first pen lift");
        tap(35, 43);
        require(doc.region_selection.contains_document(135, 105) && !doc.region_selection.contains_document(19, 93),
                "multipart lasso lost its original freehand segment");
        a.keys.edit_slot("studio/selectRegion/lasso")->options.process.select_move = true;
        doc.data.active_plane()->raster->set_pixel(127, 101, Pixel::rgba8(68, 50, 80));
        place(xy(135, 105), xy(185, 120));
        require(doc.data.active_plane()->raster->pixel(177, 116).a &&
                    !doc.data.active_plane()->raster->pixel(127, 101).a &&
                    doc.region_selection.contains_document(290, 92),
                "dragging an interlocked selection lost its art");
        clear();
        doc.data.active_plane()->raster->set_pixel(127, 101, Pixel{});
        clear();
        choose(Tool::SelectRegion, "studio/selectRegion/poly");
        tap(53, 44);
        tap(342, 47);
        tap(390, 89);
        require(a.point_current() && !doc.region_selection.active() && !doc.can_undo(), "partial polygon leaked");
        click(25984);
        tap(178, 209);
        image("point-selection");
        tap(53, 44);
        require(!a.point_path && doc.region_selection.contains_document(174, 88) &&
                    !doc.region_selection.contains_document(357, 81),
                "vertex backstep or polygon closure");
        clear();
        require(!doc.region_selection.active(), "polygon selection undo");
        choose(Tool::Figure, "studio/figures/poly");
        tap(53, 94);
        tap(220, 44);
        tap(360, 151);
        require(a.point_current() && !doc.can_undo(), "polyline applied before confirmation");
        click(25986);
        refresh();
        require(!a.point_path && visible(220, 44) && !visible(205, 122), "open polyline was implicitly closed");
        clear();
        tap(53, 94);
        tap(220, 44);
        tap(360, 151);
        click(25985);
        refresh();
        require(visible(205, 122), "explicitly closed polyline left last edge open");
        clear();
        tap(53, 94);
        tap(220, 44);
        key(Key::Escape);
        refresh();
        require(a.point_current() && !s().get(25986).enabled, "escape did not remove a vertex");
        click(25983);
        refresh();
        require(!a.point_path && !doc.can_undo(), "cancel recorded a stroke");
        auto action = std::ranges::find(a.keys.menu, std::string("STUDIO_FINISH_PATH"), &Binding::name);
        require(action != a.keys.menu.end() && action->scope == "path", "missing path binding");
        action->key = native_key(Key('j'));
        tap(53, 94);
        tap(220, 44);
        key(Key('j'));
        refresh();
        require(!a.point_path && visible(139, 68), "rebound path confirmation missed");
        clear();
        a.keys.edit_slot("ink-pen")->configure(*direct_output(Tool::Ink), Form::Curve);
        choose(Tool::Ink, "ink-pen");
        place(xy(64, 156), xy(356, 156));
        require(a.point_current() && !visible(210, 156), "chord was painted before bending");
        pointer(Input::Move, Device::Pen, xy(210, 36));
        image("point-curve");
        tap(210, 36);
        require(!a.point_path && visible(210, 96, 4) && !visible(210, 156, 5),
                "registered brush did not follow quadratic");
        clear();
        choose(Tool::Figure, "studio/figures/bezier");
        tap(64, 139);
        tap(368, 139);
        tap(100, 21);
        require(a.point_current() && !doc.can_undo(), "cubic accepted only one control");
        pointer(Input::Move, Device::Pen, xy(300, 214));
        image("point-bezier");
        tap(300, 214);
        require(!a.point_path && visible(204, 123, 6) && !visible(131, 139, 3), "cubic ignored its controls");
        clear();
        click(a.panels.control(props, 25980).value());
        refresh();
        a.write_input_settings(a.keys, a.options);
        StrokeOptions check;
        auto profile = InputProfile::read(a.binding_path(), check);
        require(!profile.slot("studio/figures/bezier")->options.process.point_input &&
                    profile.slot("studio/figures/poly")->options.process.point_input,
                "per-tool input behavior did not persist");
        place(xy(64, 139), xy(368, 139));
        require(!a.point_path && visible(163, 139), "one-drag path option");
        clear();
        auto single = a.keys.duplicate_tool("studio/figures/bezier", "Single contact");
        a.keys.edit_slot(single)->options.process.point_input = true;
        auto* bezier = a.keys.edit_slot("studio/figures/bezier");
        bezier->configure(*bezier->output(), Form::Curve);
        bezier->options.process.point_input = true;
        auto one_control = a.keys.duplicate_tool(bezier->id, "One control");
        a.write_input_settings(a.keys, a.options);
        profile = InputProfile::read(a.binding_path(), check);
        require(profile.slot(one_control)->initial_form() == Form::Curve &&
                    profile.slot("studio/figures/bezier")->options.process.input == Form::Curve,
                "chosen quadratic restored as a legacy cubic");
        auto* one = profile.edit_slot(single);
        require(one && one->options.process.point_input, "changed point mode was lost");
        one->restore_output();
        require(!one->options.process.point_input, "registered one-stroke behavior was lost");
        auto* original = profile.edit_slot("studio/figures/bezier");
        original->restore_output();
        require(original->options.process.input == Form::Cubic, "lost original recipe after registration");
        choose(Tool::Figure, "studio/figures/poly");
        tap(72, 91);
        tap(179, 90);
        a.activate_page(a.project.drawings().back().id);
        layout();
        refresh();
        require(!a.point_path && !doc.can_undo() && !a.project.active().document->can_undo(), "path crossed drawings");
        a.activate_page(first);
        layout();
        refresh();
        a.select_tool(Tool::Curve);
        layout();
        refresh();
        place(xy(64, 156), xy(356, 156));
        require(a.point_current() && !doc.can_undo(), "original curve lost its chord");
        tap(210, 36);
        require(!a.point_path && visible(210, 96, 5) && !visible(210, 156, 5),
                "native curve did not follow its control");
        clear();
        a.select_tool(Tool::Polyline);
        layout();
        refresh();
        tap(72, 91);
        tap(179, 90);
        tap(310, 133);
        tap(310, 133);
        require(!a.point_path && visible(114, 90, 3), "native polyline double-tap did not finish");
        clear();
        a.select_tool(Tool::Hand);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void styled_letters() {
        stage = "typographic controls and stored text";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        a.load(Project::create(540, 360, 144, 1, false));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::Properties);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        a.choose_tool(Tool::Text, "view/text");
        auto* item = a.keys.edit_slot("view/text");
        require(item, "no text slot");
        auto& cfg = item->options.process;
        auto& v = cfg.parameters;
        v.font_family = "Arial";
        v.font_size = 19.5;
        v.font_style = 1;
        v.text_source = 2;
        v.text_color.channels = {UINT32_MAX, 0, 0};
        v.text_bg = true;
        v.background.channels = {0, 0, UINT32_MAX};
        v.bg_alpha = 40;
        v.text_edge = true;
        v.edge_width = {2, 0};
        v.vertical = 1;
        v.line_spacing = 134;
        v.text_width = 114;
        v.text_height = 92;
        v.letter_space = 6;
        v.rotation = -7;
        v.wrap = true;
        v.text_drag = 0;
        v.text_insert = 1;
        cfg.view.font = "Arial";
        cfg.view.text_size = 20;
        layout();
        wait_for_drawings();
        s().paint();
        auto xy = [&](float x, float y) {
            return a.paper_transform.map(P{a.paper.x + x * a.paper.w / 540, a.paper.y + y * a.paper.h / 360});
        };
        auto start = xy(62, 56), end = xy(311, 276);
        pointer(Input::Down, Device::Pen, start);
        pointer(Input::Move, Device::Pen, end);
        pointer(Input::Up, Device::Pen, end);
        layout();
        require(a.cut.page == CutPage::Type && a.cut.fields[9] == "249" && a.cut.fields[10] == "220" &&
                    a.cut.fields[2] == "19.5",
                "dragged text frame or fractional points lost");
        a.cut.fields[0] = "描画45試作";
        a.cut.fields[8] = "びょうが";
        a.apply_paper_action();
        layout();
        wait_for_drawings();
        s().paint();
        if (a.cut.visible())
            throw std::runtime_error("lettering: " + a.cut.error);
        auto& doc = *a.project.active().document;
        const auto* p = doc.data.active_plane();
        auto settings = decode_text_parameters(p->specific);
        auto look = lettering::layout_of(settings);
        require(look.width == 249 && look.reading == "びょうが" && look.options.font_size == 19.5 &&
                    look.options.vertical == 1 && settings.text_color == 255,
                "stored text lost style");
        auto* raster = text_raster_cache(*p);
        require(raster, "missing typeset raster");
        unsigned red = 0, blue = 0, white = 0;
        for (int y = 0; y < raster->height; ++y)
            for (int x = 0; x < raster->width; ++x) {
                const auto c = raster->pixel(x, y);
                if (!c.a)
                    continue;
                red += c.r > 60000 && c.b < 3000;
                blue += c.b > 64000 && c.a < 30000;
                white += c.r > 62000 && c.g > 62000 && c.b > 62000;
            }
        require(red > 80 && blue > 300 && white > 40, "missing custom ink, edge or background");
        const auto before = *raster;
        image("vertical-letters");
        auto file = tmp / "lettering.cel";
        a.project.save(a.project.active_id(), file);
        auto reopened = Project::open(file);
        auto* saved = reopened.active().document->data.active_plane();
        require(saved && text_raster_cache(*saved) && before.same_pixels(*text_raster_cache(*saved)) &&
                    lettering::layout_of(decode_text_parameters(saved->specific)) == look,
                "styled glyphs changed after reopen");
        a.type_at({}, true);
        layout();
        require(a.cut.fields[8] == "びょうが" && a.cut.fields[9] == "249", "text edit lost reading or frame");
        a.cut.fields[0] = "再編集";
        a.apply_paper_action();
        layout();
        wait_for_drawings();
        s().paint();
        require(!a.cut.visible() && !before.same_pixels(*text_raster_cache(*doc.data.active_plane())),
                "text edit failed");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(text_raster_cache(*doc.data.active_plane()) &&
                    before.same_pixels(*text_raster_cache(*doc.data.active_plane())),
                "styled text undo");
        auto count = doc.data.layers.size();
        auto* select = a.keys.edit_slot("view/text");
        select->options.process.parameters.vertical = 0;
        select->options.process.parameters.rotation = 0;
        a.type_at({20, 296});
        layout();
        a.cut.fields[0] = "Horizontal sample";
        a.apply_paper_action();
        layout();
        wait_for_drawings();
        require(!a.cut.visible() && doc.data.layers.size() == count &&
                    doc.data.layers.at(doc.data.current_layer).planes.size() == 2,
                "append to selected text did not create a second text plane");
        stage = "text frame selection and transform handles";
        auto move = [&](P from, P to) {
            pointer(Input::Down, Device::Mouse, from);
            pointer(Input::Move, Device::Mouse, to);
            s().paint();
            pointer(Input::Up, Device::Mouse, to);
            layout();
            wait_for_drawings();
            s().paint();
        };
        auto anchors = [&] {
            std::vector<std::array<int, 2>> result;
            for (const auto& p : doc.data.layers.at(doc.data.current_layer).planes)
                result.push_back(decode_text_parameters(p.specific).text_anchor);
            return result;
        };
        auto initial = anchors();
        auto& text = a.keys.edit_slot("view/text")->options.process.parameters;
        text.text_drag = 1;
        text.text_select = 0;
        move(xy(5, 8), xy(512, 344));
        require(!a.cut.visible() && anchors() == initial, "text marquee modified the selected captions");
        text.text_drag = 2;
        move(xy(145, 145), xy(165, 151));
        auto positions = anchors();
        require(positions.size() == 2 && positions[0][0] == initial[0][0] + 20 &&
                    positions[0][1] == initial[0][1] + 6 && positions[1][0] == initial[1][0] + 20 &&
                    positions[1][1] == initial[1][1] + 6,
                "moving selected text skipped a frame");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        s().paint();
        require(anchors() == initial, "multi-frame text edit required a second undo");
        a.project.select_plane(doc.data.current_layer, 0);
        layout();
        s().paint();
        const auto angle = -7 * std::numbers::pi / 180.;
        auto corner = [&](double f) {
            return xy(float(186.5 + f * (124.5 * std::cos(angle) - 110 * std::sin(angle))),
                      float(166 + f * (124.5 * std::sin(angle) + 110 * std::cos(angle))));
        };
        text.text_aspect = true;
        move(corner(1), corner(1.26));
        auto resized = lettering::layout_of(decode_text_parameters(doc.data.active_plane()->specific));
        require(resized.width > 270 && resized.height > 235 && resized.options.font_size > 21 &&
                    std::abs(double(resized.width) / resized.height - 249. / 220.) < .01,
                "proportional text grip did not scale lettering");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        auto native = settings;
        native.suffix = ascii("untouched");
        lettering::set_layout(native, look);
        lettering::set_layout(native, look);
        lettering::set_layout(native, {});
        require(native.suffix == ascii("untouched"), "layout replaced unrelated native text payload");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void special_drawing_tools() {
        stage = "grid and tone movement independent of layer translation";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        auto p = Project::create(440, 260, 144, 1, false);
        auto& art = *p.active().document->data.active_plane()->raster;
        for (int y = 22; y < 238; ++y)
            for (int x = 30; x < 410; ++x) {
                if (std::hypot(x - 220., (y - 130.) * 1.5) < 152.)
                    art.set_pixel(x, y, Pixel::rgba8(62, 92, 168));
            }
        auto original = art;
        a.load(std::move(p));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        auto& doc = *a.project.active().document;
        auto select = [&](Tool t, std::string_view name) {
            a.choose_tool(t, name);
            layout();
            wait_for_drawings();
            s().paint();
            require(a.options.tool == t && a.keys.current(t) == name, "special tool preset was not selectable");
        };
        auto ctl = [&](Id id) { return a.panels.control(props, id).value(); };
        auto xy = [&](float x, float y) {
            return a.paper_transform.map(P{a.paper.x + x * a.paper.w / 440.f, a.paper.y + y * a.paper.h / 260.f});
        };
        auto drag = [&](P begin, P end) {
            require(s().hit(begin) == Canvas, "special gesture outside canvas");
            pointer(Input::Down, Device::Pen, begin);
            pointer(Input::Move, Device::Pen, end);
            pointer(Input::Up, Device::Pen, end);
            layout();
            wait_for_drawings();
            s().paint();
        };
        select(Tool::Move, "view/grid");
        require(doc.grid.enabled && s().contains(ctl(25920)), "grid was not shown");
        auto grid = doc.grid;
        const auto modified = doc.modified();
        drag(xy(130, 90), xy(146, 81));
        require(doc.grid.origin[0] == grid.origin[0] + 16 && doc.grid.origin[1] == grid.origin[1] - 9 &&
                    doc.modified() == modified,
                "grid move not kept separate from art");
        image("paper-grid");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(doc.grid.origin == grid.origin, "grid move undo");
        a.command(RETAS_REDO);
        layout();
        wait_for_drawings();
        require(doc.grid.origin[0] == grid.origin[0] + 16, "grid move redo");
        click(ctl(25920));
        require(!doc.grid.enabled, "hide grid");
        select(Tool::Move, "view/tone");
        click(ctl(25930));
        layout();
        wait_for_drawings();
        s().paint();
        auto tone = [&] { return doc.data.layers.at(doc.data.current_layer).appearance.tone; };
        require(tone().enabled, "enabling tone did not change appearance");
        auto begin = xy(78, 103), end = xy(89, 109);
        pointer(Input::Down, Device::Pen, begin);
        pointer(Input::Move, Device::Pen, end);
        auto deadline = Clock::now() + 10s;
        while (!a.tone_patch && Clock::now() < deadline) {
            a.poll_tone();
            std::this_thread::yield();
        }
        require(a.tone_patch && a.tone_patch->image && tone().offset[0] == 0,
                "tone preview changed document or failed");
        a.cancel();
        require(!a.tone_patch && tone().offset == std::array<int, 2>{}, "cancelled tone edit remained");
        pointer(Input::Up, Device::Pen, end);
        drag(begin, end);
        require(tone().offset == std::array{11, 6} && original.same_pixels(*doc.data.active_plane()->raster) &&
                    !doc.data.layers.at(doc.data.current_layer).common.x,
                "dragging dots changed art");
        image("dot-screen");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        s().paint();
        require(tone().enabled && tone().offset == std::array<int, 2>{}, "tone drag undo");
        click(ctl(25930));
        layout();
        wait_for_drawings();
        stage = "circle by radius and text by box height";
        auto* ring = a.keys.edit_slot("studio/ruler/figure");
        ring->configure(*ring->output(), Form::Line);
        select(Tool::Ruler, "studio/ruler/figure");
        drag(xy(153, 130), xy(183, 170));
        auto& compass = a.guides.at(a.project.active_id());
        require(compass.points.size() == 2 && std::abs(compass.points.front().x - 103) < .01 &&
                    std::abs(compass.points.back().y - 180) < .01,
                "circle ruler was based on the bounding box");
        a.guides.clear();
        auto* text_slot = a.keys.ensure_slot(Tool::Text, a.options);
        text_slot->configure(*recipe("view/text"), Form::Box);
        select(Tool::Text, text_slot->id);
        drag(xy(200, 130), xy(82, 90));
        require(a.cut.page == CutPage::Type && !a.cut.circular && a.cut.fields[2] == "20" && a.cut.fields[3] == "82" &&
                    a.cut.fields[4] == "90",
                "text box missed DPI or reverse drag");
        click(21715);
        layout();
        wait_for_drawings();
        stage = "circular lettering and on-canvas controls";
        select(Tool::Text, "view/circle");
        drag(xy(220, 130), xy(296, 130));
        require(a.cut.page == CutPage::Type && a.cut.circular && a.cut.fields[5] == "76", "drag did not set a radius");
        auto field = [&](Id id, std::string text) {
            s().set_text(id, text);
            auto handler = s().get(id).on_event;
            handler(s(), id, ui::Event{Input::Change});
        };
        field(21702, "STAR  04   STUDIO   ANIMATION");
        field(21706, "13");
        click(25969);
        image("letter-panel");
        click(21716);
        layout();
        wait_for_drawings();
        s().paint();
        auto active = [&]() -> const Plane& { return *doc.data.active_plane(); };
        require(!a.cut.visible() && active().arc && active().arc->radius == 76 && active().arc->justify,
                "circular text placement");
        auto* cache = text_raster_cache(active());
        require(cache && !cache->tiles.empty(), "empty circular text cache");
        auto original_text = *cache;
        auto any = [](const Raster& r, int x0, int y0, int w, int h) {
            for (int y = y0; y < y0 + h; ++y)
                for (int x = x0; x < x0 + w; ++x)
                    if (r.pixel(x, y).a)
                        return true;
            return false;
        };
        require(any(*cache, 108, 13, 224, 44) && any(*cache, 108, 203, 224, 51) && !any(*cache, 176, 89, 84, 84),
                "text did not cover upper and lower arcs");
        image("circular-type");
        drag(xy(220, 130), xy(231, 137));
        require(decode_text_parameters(active().specific).text_anchor == std::array{231, 137}, "move circle center");
        drag(xy(307, 137), xy(313, 137));
        require(active().arc && active().arc->radius == 82, "change text radius");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        s().paint();
        require(active().arc && active().arc->radius == 76 && text_raster_cache(active()) &&
                    original_text.same_pixels(*text_raster_cache(active())),
                "undo arc move did not restore text");
        a.type_at({}, true);
        layout();
        click(25968);
        field(25964, "90");
        field(25966, "180");
        click(21716);
        layout();
        wait_for_drawings();
        s().paint();
        require(active().arc && active().arc->start == 90 && active().arc->sweep == 180 && active().arc->inward &&
                    !original_text.same_pixels(*text_raster_cache(active())),
                "change direction and arc endpoints");
        auto angle = *active().arc;
        auto inside = *text_raster_cache(active());
        auto file = tmp / "arc-text.cel";
        a.project.save(a.project.active_id(), file);
        auto again = Project::open(file);
        auto* after = again.active().document->data.active_plane();
        require(!again.active().ink_mismatch && after && after->arc == angle && text_raster_cache(*after) &&
                    inside.same_pixels(*text_raster_cache(*after)),
                "reopening changed circular layout");
        auto raw = decode_cel(encode_cel(doc.data));
        require(!raw.active_plane()->arc && raw.active_plane()->specific == active().specific,
                "circular layout changed legacy text data");
        a.type_at({}, true);
        layout();
        click(25967);
        click(21716);
        layout();
        wait_for_drawings();
        require(!active().arc, "remove circular layout");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(active().arc && *active().arc == angle && inside.same_pixels(*text_raster_cache(active())),
                "text layout lost in history");
        a.select_tool(Tool::Hand);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void object_targets() {
        stage = "editable object filters and vector selection";
        a.set_compact(false);
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        a.load(Project::create(440, 220, 144, 1, true));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        auto& doc = *a.project.active().document;
        auto& d = doc.data;
        StrokeOptions line;
        line.tool = Tool::Figure;
        line.process = ProcessSettings::from(*recipe("studio/figures/line"));
        line.process.diameter = 4;
        for (auto y : {52., 134.}) {
            line.input_path = std::make_shared<const ToolPath>(ToolPath{{64, y}, {368, y}});
            require(apply_paths(doc, line), "object fixture");
        }
        auto current = [&] {
            const auto& l = d.layers.at(d.current_layer);
            return brush::drawing_strokes(l, l.current_plane);
        };
        const auto before = current();
        auto* slot = a.keys.ensure_slot(Tool::Object, a.options);
        require(slot, "missing object tool");
        const auto identifier = slot->id;
        a.choose_tool(Tool::Object, identifier);
        StudioLayout desk;
        const auto detail = desk.make(Panel::ToolDetail);
        desk.dock.dock(detail, ui::DockLayout::document, ui::DockEdge::Right, .36f);
        a.choose_layout(std::move(desk));
        auto layout_frame = [&] {
            settle_ink();
            layout();
            wait_for_drawings();
            s().paint();
        };
        layout_frame();
        auto toggle = [&](std::string_view key) {
            for (auto [_, id] : a.panels.controls.at(detail)) {
                auto& field = s().get(id);
                if (field.kind != ui::Kind::Button ||
                    !(field.accessible_name == tr(key) || field.text.starts_with(tr(key))))
                    continue;
                auto fn = field.on_event;
                fn(s(), id, {Input::Action});
                layout_frame();
                return;
            }
            throw std::runtime_error("missing object option " + std::string(key));
        };
        auto controls = [&]() -> ToolParameters& { return a.keys.edit_slot(identifier)->options.process.parameters; };
        toggle("toolParam.ObjectSelectable");
        toggle("object.vector");
        toggle("object.balloon");
        require(!(controls().object_targets & (objects::vector | objects::balloon)) &&
                    (controls().object_targets & objects::text),
                "object filter toggles overlapped");
        auto file = tmp / "filter.sut";
        auto native = a.exchange_subtool({Tool::Object, identifier, "Object filter"});
        write_file_atomic(file, brush::sut::encode(native, 144.));
        auto again = brush::sut::read_collection(file, false, 144.).tools.at(0);
        require(again.settings.parameters.object_targets == controls().object_targets, "SUT lost object choices");
        image("object-filters");
        auto xy = [&](P p) {
            return a.paper_transform.map(P{a.paper.x + p.x * a.paper.w / 440, a.paper.y + p.y * a.paper.h / 220});
        };
        auto drag = [&](P start, P end) {
            pointer(Input::Down, Device::Mouse, xy(start));
            pointer(Input::Move, Device::Mouse, xy(end));
            pointer(Input::Up, Device::Mouse, xy(end));
            layout_frame();
        };
        drag({140, 52}, {140, 77});
        require(current() == before, "drag changed an excluded vector");
        toggle("object.vector");
        drag({140, 52}, {140, 77});
        auto moved = current();
        require(moved.size() == 2 && moved[0].spans[0].y0 == before[0].spans[0].y0 + 400 && moved[1] == before[1],
                "object drag did not move only the selected line");
        image("object-frame");
        a.command(RETAS_UNDO);
        layout_frame();
        require(current() == before, "object move did not undo");
        controls().blank_gestures = objects::range | objects::in_layer;
        drag({35, 29}, {397, 171});
        drag({148, 52}, {148, 58});
        auto group = current();
        require(group[0].spans[0].y0 == before[0].spans[0].y0 + 96 &&
                    group[1].spans[0].y0 == before[1].spans[0].y0 + 96,
                "rectangle-selected objects were not moved together");
        a.command(RETAS_UNDO);
        layout_frame();
        controls().blank_gestures = objects::range | objects::points;
        drag({36, 26}, {95, 75});
        drag({64, 52}, {80, 64});
        auto points = current();
        require(points[0].spans[0].x0 == 80 * 16 && points[0].spans[0].y0 == 64 * 16 &&
                    points[0].spans[0].x1 == before[0].spans[0].x1 && points[1] == before[1],
                "frame selection of a control point moved an unselected endpoint");
        a.command(RETAS_UNDO);
        layout_frame();
        a.choose_layout(StudioLayout::standard());
        a.select_tool(Tool::Hand);
        layout_frame();
    }
    void vector_owners() {
        stage = "control points across visible vector layers";
        a.set_compact(false);
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.load(Project::create(440, 220, 144, 1, true));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        auto& doc = *a.project.active().document;
        auto& d = doc.data;
        const auto original = d.current_layer;
        auto option = *recipe("studio/figures/line");
        StrokeOptions line;
        line.tool = option.tool;
        line.process = ProcessSettings::from(option);
        line.input_path = std::make_shared<const ToolPath>(ToolPath{{64, 52}, {368, 52}});
        require(apply_paths(doc, line), "vector target setup");
        auto paint = make_layer(d.base, {});
        d.layers.push_back(std::move(paint));
        const auto base = d.layers.size() - 1;
        a.project.select_plane(base, 0);
        auto& entry = *a.keys.edit_slot("studio/node/add");
        const auto active = entry.id;
        require(!a.supports(entry), "single-layer point tool active on a bitmap");
        entry.options.process.parameters.vector_all = true;
        require(a.supports(entry), "cannot target lines in other layers");
        a.choose_tool(Tool::Inspect, active);
        layout();
        wait_for_drawings();
        auto tap = [&](float x, float y) {
            auto pt = a.paper_transform.map(P{a.paper.x + a.paper.w * x / 440, a.paper.y + a.paper.h * y / 220});
            pointer(Input::Down, Device::Pen, pt);
            pointer(Input::Up, Device::Pen, pt);
            settle_ink();
            layout();
            wait_for_drawings();
        };
        tap(200, 104);
        require(std::size_t(d.current_layer) == base, "blank point changed the layer");
        auto& l = d.layers.at(original);
        const auto plane = l.current_plane;
        l.common.flags[0] = 1;
        tap(200, 52);
        require(std::size_t(d.current_layer) == base, "protected line was picked");
        l.common.flags[0] = 0;
        const auto before = brush::drawing_strokes(l, plane);
        tap(200, 52);
        require(d.current_layer == original &&
                    brush::drawing_strokes(d.layers.at(original), plane).at(0).spans.size() ==
                        before.at(0).spans.size() + 1,
                "cross-layer control was not inserted");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(brush::drawing_strokes(d.layers.at(original), plane) == before, "undo edited the wrong vector plane");
        a.select_tool(Tool::Hand);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void point_controls() {
        stage = "control points on an ordinary vector drawing";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        a.mode_change(Mode::Stylos);
        a.load(Project::create(520, 300, 144, 1, true));
        a.reset_view();
        StudioLayout layout_;
        auto props = layout_.make(Panel::Properties);
        layout_.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .28f);
        a.choose_layout(std::move(layout_));
        a.choose_tool(Tool::Pen, "pen/normal");
        a.options.physical_width = false;
        a.options.pen.pressure = a.options.pen.sampling = a.options.pen.magnet = false;
        a.options.pen.width_px = 6;
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        auto lines = [&] {
            auto& l = doc.data.layers.at(doc.data.current_layer);
            return brush::drawing_strokes(l, l.current_plane);
        };
        auto xy = [&](double x, double y) {
            return a.paper_transform.map(
                P{a.paper.x + float(x * a.paper.w / 520.), a.paper.y + float(y * a.paper.h / 300.)});
        };
        auto drag = [&](P from, P to) {
            require(s().hit(from) == Canvas, "point gesture outside canvas");
            pointer(Input::Down, Device::Pen, from);
            if (from.x != to.x || from.y != to.y)
                pointer(Input::Move, Device::Pen, to);
            pointer(Input::Up, Device::Pen, to);
            layout();
            wait_for_drawings();
        };
        auto select = [&](std::string id) {
            auto slot = "studio/node/" + id;
            a.choose_tool(Tool::Inspect, slot);
            layout();
            wait_for_drawings();
            s().paint();
            require(a.keys.current(Tool::Inspect) == slot && a.inspection_editable(),
                    "selected ordinary controls still read-only");
        };
        pointer(Input::Down, Device::Pen, xy(40, 128));
        for (int x = 41; x < 474; x += 8)
            pointer(Input::Move, Device::Pen, xy(x, 128));
        pointer(Input::Up, Device::Pen, xy(475, 128));
        layout();
        wait_for_drawings();
        auto initial = lines();
        require(initial.size() == 1 && !doc.data.active_plane()->ink, "expected one plain line");
        select("add");
        auto centre = xy(251., 128.);
        drag(centre, centre);
        auto extra = lines();
        require(extra.at(0).spans.size() == initial.at(0).spans.size() + 1, "tap failed to insert a control");
        select("move");
        auto up = xy(253, 88);
        drag(centre, up);
        auto bent = lines();
        require(bent != extra && !doc.data.active_plane()->ink, "moving a plain node required a new material");
        image("native-controls");
        select("width");
        drag(up, {up.x + 45, up.y});
        auto wide = lines();
        require(wide != bent && std::ranges::any_of(wide.at(0).spans, [](auto& s) { return !s.fixed_width; }),
                "horizontal drag did not vary native widths");
        select("move");
        auto* part = a.inspection->segment();
        require(part && !part->fixed_width && part->width.size() >= 2, "width did not create an editable pair");
        auto tap_node = [&](int x, int y) {
            auto node = xy(x / 16., y / 16.);
            drag(node, node);
        };
        tap_node(part->x0, part->y0);
        require(a.inspection->width == 0, "start handle did not select its width");
        part = a.inspection->segment();
        tap_node(part->x1, part->y1);
        require(a.inspection->width + 1 == a.inspection->segment()->width.size() && lines() == wide,
                "end handle did not select its width or inadvertently edited the stroke");
        select("opacity");
        drag(up, {up.x - 70, up.y});
        auto* ink = brush::ink_layer(doc.data);
        require(ink && ink->strokes.size() == 1 &&
                    std::ranges::any_of(ink->strokes[0]->path->keys,
                                        [](auto& q) { return q.opacity > .27 && q.opacity < .33; }),
                "horizontal drag did not edit point opacity");
        image("node-alpha");
        select("split");
        drag(up, up);
        require(count() == 2 && brush::ink_layer(doc.data)->strokes.size() == 2, "split dropped a material");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(lines() == wide && brush::ink_layer(doc.data)->strokes.size() == 1, "undo split at moved vertex");
        select("delete");
        drag(up, up);
        require(lines().front().spans.size() == initial.front().spans.size(),
                "delete did not remove the chosen vertex");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(lines() == wide, "undo tap deletion");
        auto* del = a.keys.edit_slot("studio/node/delete");
        del->configure(*del->output(), Form::Drag);
        layout();
        wait_for_drawings();
        const auto empty = xy(251, 205);
        pointer(Input::Down, Device::Pen, empty);
        pointer(Input::Move, Device::Pen, up);
        require(a.point_release && lines() == wide, "node removed before release");
        pointer(Input::Up, Device::Pen, empty);
        require(!a.point_release && lines() == wide, "missed release removed a distant point");
        drag(empty, up);
        require(lines().front().spans.size() == initial.front().spans.size(), "release did not remove target point");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        del->restore_output();
        require(lines() == wide, "undo delete node");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(!brush::ink_layer(doc.data), "undo did not restore original ink kind");
        select("corner");
        drag(up, up);
        require(lines() != wide, "corner gesture did not alter tangent continuity");
        a.set_compact(true);
        a.pin_orb(orb_group(Tool::Inspect), {a.liquid.free.w * .9f, a.liquid.free.h * .4f});
        layout();
        auto pin = a.liquid.active;
        auto items = a.orb_children(pin);
        require(!items.empty() && std::ranges::any_of(items, [](auto& v) { return v.slot == "studio/node/corner"; }),
                "selected vertex action outside persistent ring");
        a.set_compact(false);
        layout();
        a.choose_tool(Tool::Inspect, "studio/node/move");
        a.select_tool(Tool::Pen);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void imported_corrections(const char* file) {
        stage = "import vector subtools into a drawing";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& item : brush::builtins())
            a.keys.add_brush(item, a.options);
        a.mode_change(Mode::Stylos);
        a.load(Project::create(480, 300, 200, 1, true));
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        a.choose_tool(Tool::Pen, "pen/normal");
        a.options.physical_width = false;
        a.options.pen.pressure = a.options.pen.sampling = a.options.pen.magnet = false;
        a.options.pen.width_px = 4;
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        auto lines = [&] {
            auto& l = doc.data.layers.at(doc.data.current_layer);
            return brush::drawing_strokes(l, l.current_plane);
        };
        auto stroke = [&](std::vector<ToolPoint> path) {
            for (std::size_t i = 0; i < path.size(); ++i) {
                auto raw =
                    P{float(a.paper.x + a.paper.w * path[i].x / 480.), float(a.paper.y + a.paper.h * path[i].y / 300.)};
                auto p = a.paper_transform.map(raw);
                require(s().hit(p) == Canvas, "vector tool point outside canvas");
                pointer(!i ? Input::Down : (i + 1 == path.size() ? Input::Up : Input::Move), Device::Pen, p);
            }
            layout();
            wait_for_drawings();
        };
        stroke({{64, 60}, {65, 60}, {135, 60}, {187, 60}, {202, 60}});
        stroke({{206, 60}, {207, 60}, {303, 60}, {396, 60}, {397, 60}});
        std::vector<ToolPoint> jagged;
        // A small ripple has no protected corners and can be simplified
        // even by a preset with a low tolerance.
        for (int i = 0; i < 135; ++i)
            jagged.push_back({60. + 2.35 * i, 150. + 2.1 * std::sin(i * .46)});
        stroke(jagged);
        stroke({{70, 250}, {72, 250}, {235, 250}, {400, 250}});
        auto original = lines();
        require(original.size() == 4, "vector tool setup");
        a.drop_file({utf8(fs::absolute(path_of(file))), center(a.paper), 0, {}});
        auto& shelf = a.brush_book;
        while (shelf.importer_busy()) {
            if (shelf.importing.valid())
                shelf.importing.wait();
            a.poll_brushes();
        }
        layout();
        wait_for_drawings();
        auto profile = InputProfile::read(a.binding_path(), a.options);
        std::vector<std::string> ids;
        for (auto& sub : profile.subtools)
            if (sub.id.starts_with("csp-") &&
                (line_correction(sub.tool) || sub.tool == Tool::Redraw || sub.tool == Tool::Inspect)) {
                auto* previous = a.keys.slot(sub.id);
                require(previous && previous->options.width == sub.options.width &&
                            previous->options.joint == sub.options.joint &&
                            previous->options.smooth == sub.options.smooth &&
                            previous->options.push.pinch_level == sub.options.push.pinch_level,
                        "registered correction lost its settings");
                ids.push_back(sub.id);
            }
        require(ids.size() == 7, "expected seven active vector tools");
        a.keys = std::move(profile);
        for (auto& id : ids) {
            const auto& sub = *a.keys.slot(id);
            auto t = sub.tool;
            stage = "apply imported " + std::string(sub.output()->id);
            a.choose_tool(t, id);
            layout();
            wait_for_drawings();
            s().paint();
            require(a.options.tool == t && a.keys.current(t) == id, "wrong correction after reload");
            if (t == Tool::Inspect) {
                require(sub.output()->output == Output::PointDelete, "unexpected fixture point action");
                auto& edge = original.at(2).spans;
                require(edge.size() > 2, "ripple did not provide an interior control");
                auto& hit = edge[edge.size() / 2];
                const ToolPoint centre{hit.x0 / 16., hit.y0 / 16.};
                stroke({centre, centre});
                image("remove-control");
            } else if (t == Tool::Join) {
                stroke({{205, 48}, {205, 53}, {205, 66}, {205, 73}});
                require(lines().size() == 3, "join preset missed adjacent endpoints");
                image("pair-ends");
            } else if (t == Tool::Smooth) {
                stroke({{75, 150}, {165, 150}, {240, 150}, {325, 150}});
                image("simplify");
            } else if (t == Tool::Push) {
                stroke({{225, 250}, {226, 237}, {231, 220}});
                image("pinch");
            } else if (t == Tool::Width) {
                stroke({{205, 231}, {205, 250}, {205, 258}});
                image("line-transition");
            } else
                stroke({{70, 250}, {172, 235}, {234, 226}, {330, 239}, {400, 250}});
            auto edited = lines();
            require(edited != original, "the selected vector preset did not change any geometry");
            auto restored = decode_cel(encode_cel(doc.data));
            auto& layer = restored.layers.at(restored.current_layer);
            require(brush::drawing_strokes(layer, layer.current_plane) == edited,
                    "native vector edit changed on reopen");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
            require(lines() == original, "one gesture was not one undo step");
            std::cout << sub.output()->id << " applied, reopened and undone" << std::endl;
        }
    }
    void imported_regions(const char* file) {
        stage = "drop and reconfigure closed-area tools";
        a.set_compact(false);
        a.hide_panels = false;
        a.load(Project::create(300, 180, 144, 1, false));
        auto& d = a.project.active().document->data;
        auto source = make_layer(d.base, {});
        source.common.flags[2] = 0;
        source.appearance.reference = true;
        auto& art = *source.planes.at(source.current_plane).raster;
        auto ink = Pixel::rgba8(32, 44, 56);
        for (int x = 75; x <= 225; ++x)
            for (int y : {45, 135})
                art.set_pixel(x, y, ink);
        for (int y = 45; y <= 135; ++y)
            for (int x : {75, 225})
                art.set_pixel(x, y, ink);
        d.layers.push_back(std::move(source));
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        for (auto& item : brush::builtins())
            a.keys.add_brush(item, a.options);
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        wait_for_drawings();
        const auto initial = a.keys.subtools.size();
        auto drop = [&] {
            a.drop_file({utf8(fs::absolute(path_of(file))), center(a.paper), 0, {}});
            auto& shelf = a.brush_book;
            while (shelf.importer_busy()) {
                if (shelf.importing.valid())
                    shelf.importing.wait();
                a.poll_brushes();
            }
            layout();
            wait_for_drawings();
        };
        drop();
        require(a.keys.subtools.size() == initial + 3 && a.options.tool == Tool::FillRegion && !a.brush_editor,
                "collection did not install in fill tools");
        auto chosen = a.keys.subtools.at(initial).id;
        auto eraser = a.keys.subtools.at(initial + 1).id;
        auto original = a.keys.slot(chosen);
        require(original && original->options.process.input == Form::Lasso &&
                    original->options.process.output == Output::Underpaint,
                "lost imported lasso");
        auto loop = [&](const std::string& id) {
            a.choose_tool(Tool::FillRegion, id);
            a.set_color(0xff0000);
            layout();
            wait_for_drawings();
            s().paint();
            auto point = [&](float x, float y) { return P{a.paper.x + a.paper.w * x, a.paper.y + a.paper.h * y}; };
            pointer(Input::Down, Device::Pen, point(.16f, .14f));
            for (auto q : {point(.84f, .14f), point(.84f, .86f), point(.16f, .86f)})
                pointer(Input::Move, Device::Pen, q);
            pointer(Input::Up, Device::Pen, point(.16f, .14f));
            layout();
            wait_for_drawings();
            s().paint();
        };
        a.toggle_art(d.layers.size() - 1, {});
        loop(chosen);
        auto red = Pixel::rgba8(255, 0, 0);
        auto at = [&](int x, int y) { return d.active_plane()->raster->pixel(x, y); };
        require(at(100, 60) == red && at(225, 75) == red && !at(53, 80).a, "underpaint failed through real input");
        image("closed-fill");
        loop(eraser);
        require(!at(100, 60).a && !at(225, 75).a &&
                    d.layers.back().planes[d.layers.back().current_plane].raster->pixel(225, 75) == ink,
                "erase affected the reference or missed coverage");
        auto child = a.keys.edit_slot(chosen);
        child->configure(*recipe("studio/selectRegion/box"), Form::Ellipse);
        a.keys.save(a.binding_path(), a.options);
        auto restored = InputProfile::read(a.binding_path(), a.options);
        auto* back = restored.edit_slot(chosen);
        require(back && back->target() == Tool::SelectRegion && back->options.process.input == Form::Ellipse,
                "reload imported alias");
        back->restore_output();
        require(back->options.process.source == FillSource::Selected && back->options.process.gap == 20 &&
                    back->options.process.closed == ClosedTarget::Silhouette,
                "restoring discarded import settings");
        drop();
        require(a.keys.subtools.size() == initial + 6 && a.keys.subtools.at(initial + 3).id != chosen &&
                    a.keys.slot(chosen)->target() == Tool::SelectRegion,
                "repeat import overwrote original subtool");
        std::cout << "Imported, painted, erased, reconfigured and reloaded closed-region variants" << std::endl;
    }
    void imported_tools(std::span<char*> files) {
        stage = "native subtool import from drag/drop";
        a.preferences_.normalize_sut_multiply = true;
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        wait_for_drawings();
        const auto initial = a.brush_book.edited.size();
        std::vector<std::weak_ptr<void>> sources;
        auto drop = [&](const char* path) {
            auto owner = std::make_shared<int>(1);
            sources.push_back(owner);
            a.drop_file({utf8(fs::absolute(path_of(path))), center(a.paper), 0, std::move(owner)});
        };
        for (auto file : files)
            drop(file);
        layout();
        require(a.brush_editor && a.brush_book.importer_busy() && s().get(3961).selected,
                "a SUT drop did not open the importer");
        require(std::ranges::none_of(sources, [](auto& lease) { return lease.expired(); }),
                "provider release before the asynchronous read");
        auto finish = [&] {
            auto& shelf = a.brush_book;
            while (shelf.importer_busy() || shelf.dirty || shelf.saving.valid()) {
                if (shelf.importing.valid())
                    shelf.importing.wait();
                if (shelf.saving.valid())
                    shelf.saving.wait();
                a.poll_brushes();
            }
            if (a.rebuild)
                layout();
            require(std::ranges::all_of(sources, [](auto& lease) { return lease.expired(); }),
                    "provider access outlived all import operations");
        };
        finish();
        const auto& entries = a.brush_book.edited;
        require(entries.size() == initial + files.size(), "incorrect imported preset count");
        for (std::size_t i = initial; i < entries.size(); ++i) {
            const auto& item = entries[i];
            require(a.keys.slot(item.id), "missing shortcut destination");
            if (item.style->source_blend == unsigned(brush::Composite::Multiply))
                require(item.style->blend == brush::Composite::Normal, "multiplication not normalized");
        }
        auto id = entries.at(initial).id;
        click(3961, Device::Mouse);
        require(!Preferences::read(a.opts.settings).normalize_sut_multiply, "SUT preference was not persisted");
        drop(files.front());
        finish();
        require(entries.size() == initial + files.size() + 1 && entries.back().id != id &&
                    entries.back().title != entries[initial].title && a.keys.slot(id) &&
                    entries.back().style->source_blend == unsigned(entries.back().style->blend),
                "repeat import overwrote the bound preset or changed its source blend");
        auto& e = *a.brush_editor;
        auto preset = e.id;
        e.dirty = true;
        e.name = "Keep unsaved edits";
        drop(files.back());
        finish();
        require(e.id == preset && e.dirty && e.name == "Keep unsaved edits",
                "background import discarded an unsaved subtool");
        a.edit_brush(id);
        while (e.preview_request != e.preview_active || e.rendering.valid()) {
            a.poll_brush_preview();
            if (e.rendering.valid())
                e.rendering.wait();
        }
        require(e.sample != nullptr, "imported preset has no tip preview");
        layout();
        image("sut-library");
        click(3823);
        stroke(Device::Pen, .5f);
        auto& doc = *a.project.active().document;
        auto ink = brush::ink_layer(doc.data);
        require(ink && ink->strokes.size() == 1 && ink->strokes.front()->name == entries[initial].title,
                "imported brush did not land on the current drawing");
        auto stored = brush::read_library(a.brush_book.path);
        require(stored.size() == entries.size(), "imported brush library did not reopen");
        auto native = decode_cel(encode_cel(doc.data));
        require(brush::attach_ink(native, brush::encode_ink(doc.data)) &&
                    brush::ink_layer(native)->rendered.same_pixels(ink->rendered),
                "imported tip changed after native save");
        doc.undo();
        require(!brush::ink_layer(doc.data), "imported stroke undo");
        doc.redo();
        require(brush::ink_layer(doc.data), "imported stroke redo");
        std::cout << "Imported " << files.size()
                  << " sources with duplicate, deferred access, preview, drawing, reopening and history" << std::endl;
    }
    void brush_tests() {
        stage = "CSP sub tool registration";
        auto original = a.project.key(a.project.active_id());
        require(a.brush_book.ready && a.supports(Tool::Ink), "brush library not loaded");
        auto change = [&](Id control, double value) {
            s().set_value(control, value);
            s().get(control).on_event(s(), control, ui::Event{Input::Change});
            if (a.rebuild)
                layout();
        };
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        require(a.options.ink_style && s().contains(3860), "brush has no properties");
        click(3860);
        require(a.brush_editor && s().contains(3805), "brush registration UI");
        auto start = Clock::now();
        while (!a.brush_editor->sample) {
            a.poll_brush_preview();
            require(Clock::now() - start < std::chrono::seconds(20), "no brush preview");
            std::this_thread::yield();
        }
        auto cache_button = [&](Id control) {
            auto fn = s().get(control).on_event;
            fn(s(), control, {Input::Action});
            layout();
        };
        cache_button(25552);
        auto deadline = Clock::now() + 10s;
        while (a.brush_book.baking.valid() && Clock::now() < deadline) {
            a.poll_brushes();
            std::this_thread::yield();
        }
        require(brush::tip_cache_stats(a.brush_editor->style).saved, "manager did not prepare masks");
        layout();
        cache_button(25553);
        require(!brush::tip_cache_stats(a.brush_editor->style).saved, "manager did not clear masks");
        click(25580);
        change(3881, 0);
        change(3885, 1);
        require(a.brush_editor->style.limit_reference && !a.brush_editor->style.snap, "reference brush options");
        change(3887, 1);
        require(a.brush_editor->style.reference_center, "reference centreline UI");
        image("brush-reference");
        change(3885, 0);
        change(3881, 1);
        click(25581);
        change(3881, 1);
        change(3883, 1);
        change(3885, 1);
        change(3887, 1);
        change(3889, 0);
        require(a.brush_editor->style.blend == brush::Composite::Erase && a.brush_editor->style.vector_erase &&
                    a.brush_editor->style.erase_mode == 1 && a.brush_editor->style.erase_all &&
                    a.brush_editor->style.erase_scope == EraseScope::Group &&
                    !a.brush_editor->style.erase_intersections_all,
                "vector eraser settings conflated");
        image("brush-erase");
        change(3881, 0);
        click(3813);
        image("brush-library");
        click(3814);
        change(3881, blend_row(brush::Composite::Multiply));
        change(3891, 1);
        change(3893, 1);
        require(a.brush_editor->style.mix && a.brush_editor->style.water_mode == 1, "bleed unavailable");
        image("ink-bleed");
        change(3891, 0);
        click(3818);
        change(3881, 1);
        change(3885, 1);
        require(a.brush_editor->style.taper_type == 1 && a.brush_editor->style.start, "taper editing");
        change(3885, 0);
        click(3819);
        change(3883, 1);
        require(a.brush_editor->style.vary_color, "brush variation controls");
        change(3883, 0);
        click(3957);
        change(3881, 1);
        require(a.brush_editor->style.spray, "particle controls");
        change(3881, 0);
        click(3814);
        click(3958);
        change(3881, 1);
        require(a.brush_editor->style.dual_enabled && a.brush_editor->style.dual,
                "enable dual brush from a single preset");
        click(3959);
        change(3881, 1);
        change(3883, 1);
        require(a.brush_editor->style.edge && a.brush_editor->style.edge_mode == 1 &&
                    !a.brush_editor->style.dual_enabled && a.brush_editor->style.dual,
                "switch to vivid edge without deleting the other brush");
        change(3881, 0);
        click(3814);
        s().set_text(3805, "My brush");
        s().get(3805).on_event(s(), 3805, ui::Event{Input::Change});
        click(3821);
        auto id = std::string(a.keys.current(Tool::Ink));
        require(id.starts_with("custom/") && a.options.ink_style->blend == brush::Composite::Multiply,
                "register a brush with a custom blend");
        click(3815);
        image("brush-pressure");
        click(3823);
        require(!a.brush_editor && a.options.tool == Tool::Ink, "apply preset");
        auto saved = a.options.ink_style->size;
        a.set_brush_width(Tool::Ink, .5, 1);
        constexpr double ladder[]{.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 5, 6, 7, 8.5, 10, 12, 15, 18, 20};
        for (std::size_t i = 1; i < std::size(ladder); ++i) {
            a.option_command("OPTION_LARGER");
            require(std::abs(a.options.ink_style->size - ladder[i]) < 1e-9,
                    "material size up skipped a half-pixel stop");
        }
        for (std::size_t i = std::size(ladder) - 1; i > 0; --i) {
            a.option_command("OPTION_SMALLER");
            require(std::abs(a.options.ink_style->size - ladder[i - 1]) < 1e-9, "material size down is not reversible");
        }
        a.set_brush_width(Tool::Ink, saved, 1);
        a.option_command("OPTION_LARGER");
        layout();
        require(a.options.ink_style->size > saved, "brush shortcut did not modify current preset");
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        require(a.options.ink_style->size == saved && a.options.ink_style->blend == brush::Composite::Normal,
                "registration mutated the source");
        a.choose_tool(Tool::Ink, id);
        layout();
        while (a.brush_book.dirty || a.brush_book.saving.valid()) {
            a.poll_brushes();
            require(Clock::now() - start < std::chrono::seconds(30), "brush save did not finish");
            std::this_thread::yield();
        }
        auto loaded = brush::read_library(a.brush_book.path);
        auto preset = std::ranges::find(loaded, id, &brush::Preset::id);
        require(preset != loaded.end() && preset->title == "My brush" &&
                    preset->style->size == a.options.ink_style->size,
                "saved preset or identity changed");
        auto& d = *a.project.active().document;
        stroke(Device::Pen, .5f);
        require(brush::ink_layer(d.data) && brush::ink_layer(d.data)->strokes.size() == 1,
                "brush did not edit document");
        a.command(RETAS_UNDO);
        require(!brush::ink_layer(d.data) && !a.project.current(original), "editable brush stroke undo");

        stage = "register a tip with another output and restore its own input";
        auto* source = a.keys.edit_slot(id);
        source->configure(*recipe("native/join"), Form::Box);
        source->options.joint.range.pen_width_px = 27;
        source->configure(*recipe("view/rotate"), Form::Vertical);
        source->options.process.view.degrees = 23;
        a.keys.project(id, a.options);
        a.open_brushes();
        layout();
        s().set_text(3805, "Rotate canvas");
        s().get(3805).on_event(s(), 3805, ui::Event{Input::Change});
        click(3821);
        auto copy = std::string(a.keys.current(Tool::Ink));
        require(copy != id && copy.starts_with("custom/"), "tip registration did not make a copy");
        click(3823);
        auto* slot = a.keys.edit_slot(copy);
        require(slot && slot->registered() == recipe("view/rotate") && slot->initial_form() == Form::Vertical &&
                    slot->options.ink_style && slot->options.ink_style->size == preset->style->size,
                "new tip did not inherit its gesture and material");
        slot->configure(*recipe("native/join"), Form::Lasso);
        require(slot->options.joint.range.pen_width_px == 27 &&
                    a.keys.slot(id)->options.process.input == Form::Vertical,
                "registered brush lost its correction settings");
        slot->options.joint.range.pen_width_px = 25;
        a.keys.project(copy, a.options);
        a.write_input_settings(a.keys, a.options);
        StrokeOptions check;
        auto restored = InputProfile::read(a.binding_path(), check);
        while (a.brush_book.dirty || a.brush_book.saving.valid()) {
            a.poll_brushes();
            require(Clock::now() - start < 30s, "routed brush did not save");
            std::this_thread::yield();
        }
        for (const auto& item : brush::read_library(a.brush_book.path))
            restored.add_brush(item, check);
        auto* saved_copy = restored.edit_slot(copy);
        require(saved_copy && saved_copy->options.process.input == Form::Lasso && saved_copy->target() == Tool::Join &&
                    saved_copy->options.joint.range.pen_width_px == 25 &&
                    restored.slot(id)->options.joint.range.pen_width_px == 27 && saved_copy->options.ink_style,
                "saved brush shared correction settings with its source");
        saved_copy->restore_output();
        require(saved_copy->options.process.input == Form::Vertical && saved_copy->target() == Tool::Rotate &&
                    saved_copy->options.process.view.degrees == 23,
                "restore lost registration gesture or parameters");
        a.keys.edit_slot(id)->restore_output();
        a.choose_tool(Tool::Ink, "ink-pen");
        a.choose_tool(Tool::Pen, {});
        layout();
    }
    void pressure_tests() {
        const auto attached = a.tablets;
        const auto previous_device = a.last_tablet;
        a.tablets = {{{1386, 0}, "Test tablet", ""}, {{9580, 0}, "Test display", ""}};
        a.last_tablet = {};
        stage = "float pressure calibration";
        const auto original = a.project.key(a.project.active_id());
        a.open_pressure();
        a.tablets_changed({{{1386, 0}, "Test tablet", ""}, {{9580, 0}, "Test display", ""}});
        layout();
        s().set_value(3744, 1);
        s().get(3744).on_event(s(), 3744, ui::Event{Input::Change});
        layout();
        auto pad = s().bounds(3741);
        auto sample = [&](Input kind, float x, float pressure) {
            ui::Event e{kind, Device::Pen, 31};
            e.position = {pad.x + pad.w * x, pad.y + pad.h * (.4f + .2f * std::sin(8 * x))};
            e.pressure = pressure;
            e.pen_vendor = 1386;
            e.button = 1;
            s().dispatch(e);
        };
        auto line = [&] {
            sample(Input::Down, .05f, .03f);
            for (int n = 1; n < 31; ++n)
                sample(Input::Move, .05f + .03f * n, .03f + .022f * n);
            sample(Input::Up, .96f, 0);
            auto start = Clock::now();
            require(!a.calibration->tests.empty(), "calibration pad received no input");
            while (a.calibration->tests.back().contact) {
                a.poll_pressure();
                require(Clock::now() - start < 15s, "pressure proof never completed");
                std::this_thread::yield();
            }
            require(bool(a.calibration->tests.back().picture), "pressure pad did not stamp");
        };
        line();
        require(a.calibration->capture.count == 1 && a.calibration->curve.map(.8f) == 1,
                "unmapped pressure was not captured");
        click(3747);
        float expected = a.calibration->curve.map(.4f);
        s().set_value(3745, 2);
        s().get(3745).on_event(s(), 3745, ui::Event{Input::Change});
        layout();
        line();
        require(a.calibration->capture.count == 1 && a.calibration->curve.map(.4f) == expected,
                "test pad recalibrated its own output");
        image("pressure");
        click(3753);
        auto settings = Preferences::read(a.opts.settings);
        require(!a.calibration && settings.response(1386).map(.4f) == expected &&
                    settings.response(9580).map(.4f) == .4f && a.project.current(original),
                "device curve not isolated");
        stage = "discard a reset of the calibrated pressure curve";
        a.open_pressure();
        // A completed hardware scan can select the generic curve on a
        // machine without tablets. Reset the profile we actually saved.
        a.choose_tablet({1386, 0});
        layout();
        require(a.calibration->curve.map(.4f) == expected, "calibration did not reopen the saved pressure curve");
        click(3750);
        click(3752);
        require(a.settings_prompt.has_value(), "resetting the saved pressure curve did not prompt on close");
        click(SettingsDiscard);
        require(a.preferences_.response(1386).map(.4f) == expected && a.project.current(original),
                "cancel leaked pressure curve");
        stage = "float tilt calibration";
        a.open_pressure(true);
        layout();
        a.choose_tablet({1386, 0});
        require(a.calibration->tilt, "wrong calibration channel");
        a.calibration->curve_changed = true;
        a.calibration->curve = brush::PressureCurve(brush::Graph{{{0, 0}, {1, .5}}});
        click(3753);
        auto tilt = Preferences::read(a.opts.settings);
        require(tilt.tilt(1386, -60, 30) == P{-30, 15} && tilt.tilt(1386, 0, 0) == P{} &&
                    tilt.tilt(9580, 40, -25) == P{40, -25} && tilt.response(1386).map(.4f) == expected,
                "device tilt changed azimuth, another vendor or pressure");
        a.open_pressure(true);
        layout();
        click(3750);
        click(3753);
        // Let the worker publish while contact is down. End at the same
        // position, when the display patch can contain only retained tiles.
        for (bool tilt : {false, true}) {
            a.open_pressure(tilt);
            layout();
            pad = s().bounds(3741);
            auto packet = [&](Input kind, float x) {
                ui::Event e{kind, Device::Pen, 91};
                e.position = {pad.x + pad.w * x, pad.y + .54f * pad.h};
                e.pressure = std::min(1.f, .18f + .71f * x);
                e.tilt_x = x * 38;
                e.tilt_y = -24;
                e.rotation = tilt ? x * 270 : 0;
                e.pen_vendor = 1386;
                e.button = 1;
                s().dispatch(e);
            };
            auto wait = [&](bool end) {
                auto start = Clock::now();
                require(a.calibration && !a.calibration->tests.empty(), "proof pad received no live samples");
                for (;;) {
                    a.poll_pressure();
                    auto& test = a.calibration->tests.back();
                    if (!test.contact || (!end && test.picture))
                        break;
                    require(Clock::now() - start < 10s, "live calibration did not publish");
                    std::this_thread::yield();
                }
            };
            packet(Input::Down, .1f);
            packet(Input::Move, .31f);
            wait(false);
            for (int i = 10; i < 34; ++i)
                packet(Input::Move, i / 30.f);
            auto previous = a.calibration->tests.back().picture;
            const auto start = Clock::now();
            while (a.calibration->tests.back().contact && a.calibration->tests.back().picture == previous) {
                a.poll_pressure();
                require(Clock::now() - start < 10s, "calibration edge sample did not arrive");
                std::this_thread::yield();
            }
            packet(Input::Up, 1.1f);
            wait(true);
            const auto& state = *a.calibration;
            const auto& test = state.tests.back();
            if (!state.notice.empty() || test.region.width <= pad.w * .7f)
                std::cerr << "calibration " << (tilt ? "tilt" : "pressure") << " " << state.notice << " image "
                          << test.region.width << " x " << test.region.height << " pad " << pad.w << " x " << pad.h
                          << "\n";
            require(test.picture && state.notice.empty() && test.region.width > pad.w * .7f,
                    "calibration dropped earlier tiles, ignored the last update or rejected an empty dirty box");
            std::array<bool, 2> seen{};
            for (std::size_t i = 3; i < test.picture->rgba.size(); i += 4)
                if (test.picture->rgba[i])
                    seen[(i / 4) % test.picture->width >= test.picture->width / 2] = true;
            require(seen[0] && seen[1], "calibration image was allocated but lacked stamped alpha");
            image(tilt ? "tablet-tilt" : "tablet-pen");
            click(3752);
            if (a.settings_prompt)
                click(SettingsDiscard);
            require(!a.calibration, "leaving calibration kept an unapplied curve open");
        }
        a.tablets = attached;
        a.last_tablet = previous_device;
        a.pen_rate = {};
    }
    void tablet_switching() {
        stage = "plugging in pen tablets, model curves and native eraser contacts";
        auto saved_devices = a.tablets;
        auto last = a.last_tablet;
        const auto original = a.project.key(a.project.active_id());
        const auto old = a.preferences_;
        a.last_tablet = {};
        a.open_pressure(true);
        a.tablets_changed({});
        a.choose_tablet({});
        layout();
        require(a.calibration->automatic && a.calibration->choices.size() == 1, "phantom devices in the picker");
        const ui::TabletInfo small{{0x056a, 0x0358}, "Wacom Intuos Pro L", "Pen driver"};
        const ui::TabletInfo display{{0x256c, 0x006b}, "Huion Tablet_GT1902", "Display driver"};
        a.tablets_changed({small, display});
        layout();
        require(s().get(3744).items.size() == 3 && s().get(3744).items[1].find("PTH-860") != std::string::npos &&
                    s().get(3744).items[2].find("Kamvas Pro 19") != std::string::npos,
                "hot-plug did not populate the matching tablet names");
        auto hover = [&](ui::TabletModel model, Device kind, unsigned buttons = 0, float degrees = 0) {
            ui::Event e{Input::Move, kind, 871};
            e.pen_vendor = model.vendor;
            e.position = center(s().bounds(3741));
            e.buttons = buttons;
            e.rotation = degrees;
            e.pen_rotation = degrees != 0;
            s().dispatch(e);
            if (a.rebuild)
                layout();
        };
        hover(small.model, Device::Pen, 2, 121.5f);
        require(a.calibration->model == small.model && s().get(3755).text == small.driver &&
                    s().get(3757).text.find("121.5") != std::string::npos,
                "lost vendor, driver or rotation readout");
        click(3748);
        auto curve = a.calibration->curve.map(.4f);
        s().set_value(3756, 1);
        auto bind = s().get(3756).on_event;
        bind(s(), 3756, {Input::Change});
        layout();
        hover(display.model, Device::Eraser);
        require(a.calibration->model == display.model && a.calibration->eraser_buttons == 0 &&
                    s().get(3757).text.find(tr("tablet.eraser")) != std::string::npos &&
                    s().get(3757).text.find("121.5") == std::string::npos,
                "other tablet inherited the pen or axis");
        click(3747);
        auto second = a.calibration->curve.map(.4f);
        require(curve != second, "test curves must differ");
        hover(small.model, Device::Pen, 2);
        require(a.calibration->model == small.model && a.calibration->curve.map(.4f) == curve &&
                    a.calibration->eraser_buttons == 1 && s().get(3757).text.starts_with(tr("tablet.eraser")),
                "switching devices lost pending curve or side-button mapping");
        click(3754);
        hover(display.model, Device::Pen);
        require(a.calibration->model == small.model, "manual device did not lock");
        click(3754);
        layout();
        require(a.calibration->model == display.model, "auto mode did not resume");
        a.tablets_changed({small});
        layout();
        require(a.calibration->model == small.model && s().get(3744).items.size() == 2,
                "unplugged display left a stale calibration target");
        a.tablets_changed({small, display});
        layout();
        hover(display.model, Device::Pen);
        require(a.calibration->curve.map(.4f) == second, "reconnected device discarded an unapplied curve");
        click(3753);
        auto read = Preferences::read(a.opts.settings);
        require(read.response(1386, true, 0x358).map(.4f) == curve &&
                    read.response(9580, true, 0x6b).map(.4f) == second &&
                    read.response(1386, true, 0x357).map(.4f) == old.response(1386, true).map(.4f) &&
                    read.side_eraser(small.model) == 1 && read.side_eraser(display.model) == 0,
                "model overrides, legacy vendor fallback or barrel controls not persisted");
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        auto contact = [&](ui::TabletModel model, Device kind, unsigned buttons, Tool wanted) {
            ui::Event e{Input::Down, kind, 86};
            e.position = center(a.paper);
            e.pen_vendor = model.vendor;
            e.button = 1;
            e.buttons = 1 | buttons;
            e.pressure = .8f;
            s().dispatch(e);
            require(a.gesture && a.effective_tool == wanted && a.cursor_tool() == wanted,
                    "eraser end, mapped barrel or normal tip picked the wrong tool");
            e.type = Input::Cancel;
            s().dispatch(e);
            require(!s().captured() && !a.gesture && a.options.tool == Tool::Pen && a.project.current(original),
                    "temporary eraser changed the preset or left a captured stroke");
        };
        contact(small.model, Device::Pen, 2, Tool::Eraser);
        contact(small.model, Device::Pen, 0, Tool::Pen);
        contact(display.model, Device::Pen, 2, Tool::Pen);
        contact(display.model, Device::Eraser, 0, Tool::Eraser);
        // Do not include simulated product IDs or driver names in screenshots.
        a.tablets = ui::connected_tablets();
        if (!captures.empty() && !a.tablets.empty()) {
            a.last_tablet = a.tablets.front().model;
            a.open_pressure(true);
            layout();
            image("tablet-devices");
            click(3752);
        }
        a.tablets = std::move(saved_devices);
        a.last_tablet = last;
        a.preferences_ = old;
        a.preferences_.save(a.opts.settings);
        a.pen_rate = {};
    }
    void pen_diagnostics() {
        stage = "separate pen delivery and ink timing";
        wait_for_drawings();
        // Earlier UI gestures also create reports, even without a device clock.
        a.pen_reports = {};
        const auto original = a.project.key(a.project.active_id());
        const auto fill = [&](unsigned vendor, std::uint64_t interval, bool gap) {
            for (unsigned i = 0; i < 5; ++i) {
                ui::Event e{i == 0 ? Input::Down : i == 4 ? Input::Up : Input::Move, Device::Pen, 31};
                e.position = {a.paper.x + (.3f + .08f * i) * a.paper.w, a.paper.y + .52f * a.paper.h};
                e.button = 1;
                e.pressure = .7f;
                e.time_ns = 1'000'000'000u + i * interval;
                e.pen_vendor = vendor;
                e.pen_packet = 1 + i + (gap && i >= 2);
                e.input_age_ms = 1.5 + i;
                s().dispatch(e);
            }
            settle_ink();
            a.submitted_ink = App::PenPresentation{a.pen_rate.press_time, {}, false};
            a.presenting = Clock::now();
            a.frame_presented();
            require(a.trace_completed && !a.trace_completed->ink_frames,
                    "a stale presentation acknowledged ink that was not on that frame");
            s().invalidate(Canvas);
            auto frame = s().paint(1);
            a.prepare_frame(frame);
            a.frame_presented();
            const auto& report = a.pen_reports.front();
            require(report.vendor == vendor && report.original == 5 && report.consumed == 5 &&
                        report.max_input_age == 5.5 && report.skipped == unsigned(gap) && report.presentations &&
                        report.widest == interval && report.count == 5,
                    "native events, queue samples or displayed frames mixed together");
            require(a.command(RETAS_UNDO) == RETAS_OK, "diagnostic pen undo");
            layout();
            wait_for_drawings();
        };
        const auto bridge = a.preferences_.bridge_drag_gaps;
        a.preferences_.bridge_drag_gaps = true;
        fill(0x056a, 8'000'000, false);
        fill(0x256c, 12'500'000, true);
        a.preferences_.bridge_drag_gaps = bridge;
        require(a.pen_reports[0].hz() == 80 && a.pen_reports[0].inserted == 2 && a.pen_reports[1].hz() == 125 &&
                    a.pen_reports[1].inserted == 0 && !a.project.current(original),
                "extra midpoints inflated device rate or displaced the previous stroke");
        a.modal_settings = true;
        layout();
        click(3650);
        click(3760);
        require(s().get(3767).text.find("Huion") != std::string::npos && s().get(3777).text == "1",
                "report did not open on the latest pen");
        const auto& latest = a.pen_reports.front();
        const auto csv = a.pen_summary_csv();
        require(s().get(24801).enabled && latest.timed_delivery && latest.ink_frames && latest.first_ink_ms >= 0 &&
                    latest.max_ink_ms >= 0 && csv.starts_with("star,stroke,vendor_id,pen_stabilization") &&
                    csv.find("max_packet_to_submit_ms") != std::string::npos && std::ranges::count(csv, '\n') == 3 &&
                    csv.find(",1,9580,") != std::string::npos && csv.find(a.project.active().name) == std::string::npos,
                "timing export mixed counts or exposed a file name");
        PenRate sdl;
        ui::Event delivery{Input::Down, Device::Pen, 72};
        delivery.time_ns = 354;
        delivery.input_age_ms = 2.7;
        sdl.sample(delivery);
        require(sdl.timed_delivery && sdl.max_input_age == 2.7 && !sdl.last_native,
                "SDL age requires an AppKit sequence");
        PenRate coarse;
        for (unsigned i = 0; i <= 200; ++i) {
            ui::Event e{i == 0 ? Input::Down : i == 200 ? Input::Up : Input::Move, Device::Pen, 73};
            e.time_ns = 1'000'000'000ull + (i * 64 / 200) * 15'625'000ull;
            coarse.sample(e);
        }
        require(coarse.hz() == 64 && coarse.event_hz() == 200 && coarse.repeated == 136 && coarse.count == 65,
                "shared timestamps concealed the delivered event rate");
        delivery.type = Input::Move;
        delivery.time_ns = 353;
        sdl.sample(delivery);
        delivery.time_ns = 0;
        sdl.sample(delivery);
        delivery.time_ns = 1'000'354;
        sdl.sample(delivery);
        require(sdl.reversed == 1 && sdl.missing == 1 && sdl.hz() == 1000 && !sdl.event_hz(),
                "invalid pen timestamps produced a misleading event rate");
        PenRate batched;
        for (unsigned n = 0; n <= 240; ++n) {
            ui::Event event{n == 0 ? Input::Down : n == 240 ? Input::Up : Input::Move, Device::Pen, 83};
            event.time_ns = 1'000'000'000ull + n * 1'000'000'000ull / 240;
            if (n == 0 || n % 2 == 1) {
                event.pen_batches = 1;
                event.pen_samples = n == 0 ? 1 : 2;
            }
            batched.sample(event);
        }
        require(batched.native_hz() == 240 && batched.event_hz() == 240 && batched.batch_hz() == 120 &&
                    batched.native_samples == 241 && batched.native_batches == 121 && !batched.frame_hz(),
                "batched mobile pencil samples were reported as display frames");
        a.pen_reports[2] = coarse;
        a.pen_reports[3] = sdl;
        const auto clocks = a.pen_summary_csv();
        require(clocks.find("event_hz,repeated_timestamps,reversed_timestamps,missing_timestamps,") !=
                        std::string::npos &&
                    clocks.find(",201,65,64,") != std::string::npos &&
                    clocks.find(",200,136,0,0,,,,,,\r\n") != std::string::npos && clocks.ends_with(",,0,1,1,,,,,,\r\n"),
                "CSV did not distinguish duplicate, missing and out-of-order pen clocks");
        a.pen_reports[3] = batched;
        require(a.pen_summary_csv().ends_with(",241,121,120,240,120,\r\n"), "lost measured batch metadata in CSV");
        layout();
        click(3766);
        require(s().get(3803).text == "240.00 Hz" && s().get(3805).text == "120.00 Hz" &&
                    s().get(3807).text == "120 / 241",
                "mobile input rate display mixed samples with callbacks");
        image("pen-batches");
        a.pen_reports[2] = a.pen_reports[3] = {};
        click(3763);
        image("pen-timing");
        click(3764);
        require(s().get(3767).text.find("Wacom") != std::string::npos && s().get(3777).text == "0",
                "switching pen reports did not restore the earlier sample counters");
        click(3762);
        require(s().contains(3651), "no way back to pen settings");
        click(341);
    }
    void physical_width() {
        stage = "physical size settings";
        a.modal_settings = true;
        layout();
        click(3650);
        require(s().contains(3651) && s().contains(3652) && a.options.live_antialias, "ink settings page");
        auto change = [&](Id control, int value) {
            s().set_value(control, value);
            s().get(control).on_event(s(), control, ui::Event{Input::Change});
            layout();
        };
        change(3651, 1);
        require(a.options.physical_width, "unit not applied");
        auto pixel = a.options.pen.width_px;
        a.options.pen.width_mm = .2;
        a.option_command("OPTION_LARGER");
        require(std::abs(a.options.pen.width_mm - .21) < 1e-10 && pixel == a.options.pen.width_px,
                "physical size shortcut altered pixel width");
        click(341);
        require(Preferences::read(a.opts.settings).physical_width, "unit not persisted");
        StrokeOptions copy;
        auto profile = InputProfile::read(a.binding_path(), copy);
        require(std::abs(copy.pen.width_mm - .21) < 1e-10 && copy.pen.width_px == pixel, "unit values not persisted");
        a.modal_settings = true;
        layout();
        require(s().get(37931).value == 0 && !a.preferences_.exponential_size,
                "common size stops were not the default");
        s().set_text(37933, "1.50");
        s().get(37933).on_event(s(), 37933, {Input::Blur});
        require(s().get(37931).value == 1 && a.preferences_.brush_size_base == 1.5 && s().get(37932).value == 1.5,
                "typing the growth factor did not enable exponential steps");
        s().set_text(37933, "0");
        s().get(37933).on_event(s(), 37933, {Input::Blur});
        require(a.preferences_.brush_size_base == 1.5 && s().get(37933).text != "0", "invalid growth factor kept");
        a.options.pen.width_mm = .25;
        for (auto expected : {.38, .56, .84, 1.27}) {
            a.option_command("OPTION_LARGER");
            require(std::abs(a.options.pen.width_mm - expected) < 1e-8, "metric steps accumulated rounding errors");
        }
        for (int i = 0; i != 4; ++i)
            a.option_command("OPTION_SMALLER");
        require(a.options.pen.width_mm == .25, "metric steps lost the chosen origin");
        image("brush-size-steps");
        click(341);
        const auto saved = Preferences::read(a.opts.settings);
        require(saved.exponential_size && saved.brush_size_base == 1.5, "exponential mode did not persist");
        a.modal_settings = true;
        layout();
        change(3651, 0);
        a.options.pen.width_px = 6;
        for (int expected : {9, 14, 20}) {
            a.option_command("OPTION_LARGER");
            require(a.options.pen.width_px == expected, "pixel shortcut ignored exponential steps");
        }
        brush::Style ink;
        ink.size = .1;
        ink.unit = 0;
        a.preferences_.brush_size_base = 1.01;
        require(a.next_tip_size(ink, true) == .2, "minimum brush size stalled at a small base");
        ink.size = .2;
        require(a.next_tip_size(ink, false) == .1, "small exponential steps did not reverse");
        change(37931, 0);
        a.preferences_.brush_size_base = 1.2;
        a.options.pen.width_px = pixel;
        a.options.pen.width_mm = .21;
        click(330);
        click(341);
    }
    void dock_navigation() {
        stage = "dock geometry";
        const auto phone = workspace_area({0, 0, 412, 915}, {12, 37, 388, 846}, 29);
        require(phone.content.y == 66 && phone.dock.y == 70 && phone.dock.x == 16 &&
                    phone.dock.x + phone.dock.w == 396 && phone.dock.y + phone.dock.h == 850,
                "status bar, side gestures and navigation insets must surround the full workspace");
        const auto rotated = workspace_area({0, 0, 915, 412}, {41, 0, 847, 390}, 0);
        require(rotated.dock.x == 45 && rotated.dock.y == 4 && rotated.dock.w == 839 &&
                    rotated.dock.y + rotated.dock.h == 357,
                "rotated workspace retained the portrait menu offset");
        auto& l = a.panels.layout;
        auto& d = l.dock;
        auto leaf = [&](Panel p) { return d.stack(l.first(p)); };
        using enum ui::DockEdge;
        require(l.edge(leaf(Panel::Wheel)) == Left && l.edge(leaf(Panel::Layers)) == Right &&
                    l.edge(leaf(Panel::Commands)) == Above && l.edge(leaf(Panel::Filmstrip)) == Below,
                "fold direction");
        auto state = d.state();
        auto wheel = l.first(Panel::Wheel);
        auto group = l.group(leaf(Panel::Wheel));
        require(group != leaf(Panel::Wheel) && l.group(leaf(Panel::Palette)) == group, "shared column");
        click(a.panels.control(wheel, PanelCollapse).value());
        require(a.panels.cell(group) && !a.panels.cell(leaf(Panel::Palette)) && a.panels.cell(leaf(Panel::Layers)),
                "entire adjacent column folds");
        auto bar = a.panels.cell(group)->area;
        P expand{bar.x + bar.w / 2, bar.y + 17};
        pointer(Input::Down, Device::Mouse, expand);
        pointer(Input::Up, Device::Mouse, expand);
        layout();
        require(d.state() == state && a.panels.cell(leaf(Panel::Palette)), "restore column and saved splits");
        auto time = l.first(Panel::Timing);
        auto right_insets = [&] {
            auto area = a.panels.cell(leaf(Panel::Timing))->area;
            std::vector<float> offsets;
            for (auto id : {PanelCollapse, PanelMore, PanelClose}) {
                auto target = a.panels.control(time, id).value();
                auto rect = s().bounds(target);
                require(s().hit(center(rect)) == target, "overlapping timeline title controls");
                offsets.push_back(area.x + area.w - rect.x);
            }
            return offsets;
        };
        auto open_icons = right_insets();
        click(a.panels.control(time, PanelCollapse).value());
        require(!a.panels.shown(time) && right_insets() == open_icons,
                "docked row moved its title controls to the left");
        click(a.panels.control(time, PanelCollapse).value());
        require(a.panels.shown(time) && d.state() == state && right_insets() == open_icons,
                "docked row did not restore");
        a.zoom = 1.73;
        a.pan = {-41, 37};
        a.set_view_angle(20);
        layout();
        auto norm = [&](P at) {
            auto q = a.paper_transform.unmap(at);
            return P{(q.x - a.paper.x) / a.paper.w, (q.y - a.paper.y) / a.paper.h};
        };
        auto same = [](P a, P b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-5f; };
        auto pivot = norm(a.screen_center());
        a.rotate(107);
        layout();
        require(same(pivot, norm(a.screen_center())), "rotation must keep screen centre fixed");
        for (auto axis : {"VIEW_REVERSE_HORZ", "VIEW_REVERSE_VERT"}) {
            auto mid = a.screen_center();
            auto side = P{mid.x + 51, mid.y + 37};
            auto opposite =
                std::string_view(axis) == "VIEW_REVERSE_HORZ" ? P{mid.x - 51, side.y} : P{side.x, mid.y - 37};
            auto original = norm(side);
            a.dispatch_shortcut(axis);
            layout();
            require(same(pivot, norm(mid)) && same(original, norm(opposite)),
                    "mirror moved screen center or used canvas axes");
            a.dispatch_shortcut(axis);
            layout();
            require(same(original, norm(side)) && a.angle == 107,
                    "double mirror failed to restore panned and rotated view");
        }
        auto old = a.paper;
        auto src = norm(center(a.canvas_view));
        const auto old_view = a.canvas_view;
        const auto still = [&] {
            return std::abs(a.paper.w - old.w) < .001 && std::abs(a.paper.h - old.h) < .001 &&
                   std::abs(a.paper.x - old.x) < .001 && std::abs(a.paper.y - old.y) < .001 &&
                   same(src, norm(center(old_view)));
        };
        key(Key::Tab);
        require(a.hide_panels && a.canvas_view != old_view && still(), "Tab moved the paper when uncovering it");
        s().paint(1);
        require(still(), "first focused paint changed the transform");
        key(Key::Tab);
        require(!a.hide_panels && still(), "Tab return moved the paper");
        for (int i = 0; i < 3; ++i) {
            key(Key::Tab, ui::Shift);
            require(a.panels.layout.liquid && std::abs(a.paper.w - old.w) < .001 &&
                        same(src, norm(center(a.canvas_view))),
                    "compact entry changed the scale or centre point");
            key(Key::Tab, ui::Shift);
            require(!a.panels.layout.liquid && std::abs(a.paper.w - old.w) < .001 &&
                        same(src, norm(center(a.canvas_view))),
                    "compact exit changed the scale or centre point");
        }
        a.reset_view();
        layout();
    }
    void gesture_view_anchor() {
        stage = "anchored zoom between paint events and modifier rotation";
        auto saved = a.keys;
        a.keys = InputProfile::read({}, a.options);
        a.keys.rules.clear();
        a.keys.assign({0, 0, 10, DragRotate});
        a.keys.assign({0, 0, 9, DragZoom});
        a.keys.rotate_mask = 2;
        a.set_compact(false);
        a.select_tool(Tool::Pen);
        auto packet = [&](Input input, P p, unsigned mods) {
            ui::Event e{input, Device::Pen, 17};
            e.button = 1;
            e.modifiers = mods;
            e.position = p;
            a.pointer(e);
        };
        auto normalized = [&](P p) {
            auto at = a.paper_transform.unmap(p);
            return P{(at.x - a.paper.x) / a.paper.w, (at.y - a.paper.y) / a.paper.h};
        };
        auto close = [](P a, P b) { return std::hypot(a.x - b.x, a.y - b.y) < .00003f; };
        for (bool focus : {false, true})
            for (unsigned interval : {1u, 9u, 200u}) {
                a.hide_panels = focus;
                a.zoom = .52;
                a.angle = 17;
                a.pan = {39, -18};
                a.last_fit_scale = 0;
                layout();
                auto p = center(a.canvas_view);
                p.y += a.canvas_view.h * .39f;
                p.x -= 12;
                const auto before = normalized(p);
                require(!a.paper.contains(a.paper_transform.unmap(p)), "zoom test starts inside paper");
                auto begin = a.paper;
                a.space_held = true;
                packet(Input::Down, p, ui::Control);
                require(a.dragging && a.navigation == App::Navigation::Zoom, "modifier did not enter zoom");
                for (unsigned i = 0; i <= 120; ++i) {
                    // The recording starts below the paper and sends multiple
                    // short vertical tablet moves between consecutive repaints.
                    auto tip = P{p.x + float(i) * .025f, p.y - float(i) * 1.04f};
                    packet(Input::Move, tip, ui::Control);
                    if (i % interval == 0 || i == 120) {
                        a.position_paper(a.canvas_view);
                        require(close(normalized(p), before) && !a.paper.clipped(a.canvas_view).empty(),
                                "zoom lost the contact anchor or paper between frames");
                    }
                }
                packet(Input::Move, p, ui::Control);
                packet(Input::Up, p, ui::Control);
                a.space_held = false;
                a.position_paper(a.canvas_view);
                require(std::abs(a.paper.w - begin.w) < .001f && close(normalized(p), before),
                        "returning a drag to the press point triggered tap zoom");
            }
        a.hide_panels = false;
        a.reset_view();
        layout();
        const auto c = a.screen_center();
        const auto anchor = normalized(c);
        a.space_held = true;
        auto at = [&](double degrees) {
            auto phase = degrees * std::numbers::pi / 180.;
            return P{c.x + float(113 * std::cos(phase)), c.y + float(113 * std::sin(phase))};
        };
        packet(Input::Down, at(0), ui::Shift);
        for (double degrees : {2., 4.5, 7.9, 12.8, 19.35, 44.2, 123., 178., 181., 207.1}) {
            packet(Input::Move, at(degrees), ui::Shift);
            a.position_paper(a.canvas_view);
            require(std::abs(std::remainder(a.angle - degrees, 360.)) < .001 && close(anchor, normalized(c)),
                    "rotation chord snapped or shifted the pivot");
        }
        packet(Input::Up, at(207.1), ui::Shift);
        a.space_held = false;
        a.keys = std::move(saved);
        a.reset_view();
        layout();
    }
    void navigation_input() {
        stage = "tablet and trackpad";
        auto at = center(a.canvas_view);
        ui::Event e{Input::Pan, Device::Trackpad};
        e.position = at;
        e.wheel = {42, -31};
        s().dispatch(e);
        require(a.pan.x == 42 && a.pan.y == -31, "trackpad pan");
        e.type = Input::Magnify;
        e.wheel.y = 2;
        s().dispatch(e);
        require(a.zoom == 2 && a.pan.x == 84 && a.pan.y == -62, "trackpad pinch");
        auto before = a.paper_transform.unmap(a.screen_center());
        auto b = a.paper;
        e.type = Input::Rotate;
        e.rotation = 90;
        s().dispatch(e);
        auto after = a.paper_transform.unmap(a.screen_center());
        require(std::abs((before.x - b.x) - (after.x - a.paper.x)) < .001 &&
                    std::abs((before.y - b.y) - (after.y - a.paper.y)) < .001,
                "trackpad rotation moved the screen centre");
        e.type = Input::SmartMagnify;
        s().dispatch(e);
        require(a.angle == 0 && a.zoom == 1, "smart fit");
        s().dispatch(e);
        require(a.zoom == 2 && a.angle == 90, "smart restore");
        a.reset_view();
        layout();
        std::array<P, 2> fingers{{{at.x - 50, at.y}, {at.x + 50, at.y}}};
        auto slight = fingers;
        slight[1].x += 1;
        a.touch_gesture({Input::Down, fingers, fingers, 0ms});
        a.touch_gesture({Input::Move, fingers, slight, 8ms});
        require(a.zoom > 1, "waiting for a tap threshold delayed the first pinch frame");
        a.touch_gesture({Input::Up, fingers, slight, 16ms});
        require(a.zoom == 1 && a.angle == 0 && a.pan.x == 0 && a.pan.y == 0, "two-finger tap drifted the view");
        PenRate rate;
        ui::Event sample{Input::Down, Device::Pen, 57};
        sample.time_ns = 1000000000;
        rate.sample(sample);
        for (std::uint64_t i = 1; i <= 250; ++i) {
            sample.time_ns += 8000000;
            sample.type = i == 250 ? Input::Up : Input::Move;
            rate.sample(sample);
            sample.type = Input::PenAxis;
            rate.sample(sample);
        }
        require(rate.hz() == 125 && rate.count == 251 && rate.widest == 8000000 && !rate.active,
                "tablet report counted axis components as samples");
        pointer(Input::Move, Device::Pen, at);
        a.sync_cursor();
        require(a.cursor && a.cursor_area.contains(at), "pen hover missing");
        auto original = a.project.key(a.project.active_id());
        pointer(Input::ProximityOut, Device::Pen, at);
        a.sync_cursor();
        require(!a.cursor && a.cursor_area.empty(), "out-of-range pen left a stale outline");
        pointer(Input::ProximityIn, Device::Pen, at, 9);
        a.sync_cursor();
        require(a.cursor && a.cursor_area.contains(at) && !s().captured() && a.project.current(original),
                "returning with a different Wacom device ID should show hover without a click");
        pointer(Input::ProximityOut, Device::Pen, at);
        require(a.cursor.has_value(), "old device's proximity-out cleared the new cursor");
        pointer(Input::Down, Device::Pen, at, 9);
        pointer(Input::ProximityOut, Device::Pen, at, 9);
        require(!a.gesture && !s().captured() && !a.cursor && a.project.current(original),
                "leaving range during a stroke must cancel it");
        pointer(Input::ProximityIn, Device::Pen, at, 9);
        a.sync_cursor();
        require(a.cursor.has_value() && !a.gesture, "hovering again should not resume the cancelled stroke");
        a.select_tool(Tool::Eraser);
        layout();
        a.options.eraser.width_px = 17;
        a.options.eraser.sync_view_scale = true;
        require(a.cursor_size(Tool::Eraser) == 17, "view synchronized eraser outline");
        a.options.eraser.sync_view_scale = false;
        a.clear_cursor();
        a.select_tool(Tool::Pen);
        layout();
    }
    void outline_tests() {
        stage = "selection outlines and brush coverage";
        const auto first = a.project.active_id();
        auto& doc = *a.project.active().document;
        auto b = a.paper;
        auto pt = [&](float x, float y) { return P{b.x + b.w * x, b.y + b.h * y}; };
        a.choose_tool(Tool::SelectRegion, "studio/selectRegion/lasso");
        layout();
        pointer(Input::Down, Device::Pen, pt(.2f, .2f));
        pointer(Input::Move, Device::Pen, pt(.8f, .2f));
        pointer(Input::Move, Device::Pen, pt(.8f, .8f));
        pointer(Input::Up, Device::Pen, pt(.2f, .2f));
        layout();
        auto paint = s().paint(1);
        require(doc.region_selection.active() && a.selection_mask && a.selection_owner == first &&
                    std::ranges::any_of(paint.draws, [](auto& d) { return d.kind == ui::Primitive::MaskOutline; }),
                "lasso lacks marching ants");
        auto& mask = *a.selection_mask;
        auto alpha = [&](unsigned x, unsigned y) { return mask.rgba[std::size_t(y * mask.width + x) * 4 + 3]; };
        require(alpha(mask.width / 4, 3 * mask.height / 4) == 0 && alpha(3 * mask.width / 4, mask.height / 4) == 255,
                "lasso replaced by bounding rectangle");
        auto first_phase = a.dash_phase;
        a.update_ants(Clock::now() + 1s);
        require(a.dash_phase != first_phase && s().dirty(), "marching ants are stationary");
        require(a.command(RETAS_UNDO) == RETAS_OK && !doc.region_selection.active(), "selection undo");
        a.select_tool(Tool::Join);
        layout();
        auto q = pt(.45f, .4f), r = pt(.57f, .4f);
        pointer(Input::Down, Device::Pen, q);
        for (int i = 0; i < 11; ++i)
            pointer(Input::Move, Device::Pen, i % 2 ? q : r);
        auto range = s().paint(1);
        require(a.mask_preview && std::ranges::count_if(range.draws,
                                                        [&](auto& d) {
                                                            return d.image == a.mask_preview && d.fill.a > 0 &&
                                                                   d.fill.a < 1;
                                                        }) == 1,
                "overlapping brush dabs must composite once");
        pointer(Input::Cancel, Device::Pen, r);
        a.cancel();
        a.select_tool(Tool::Pen);
        layout();
    }
    void clear_keys() {
        stage = "selection clearing";
        auto& doc = *a.project.active().document;
        stroke(Device::Pen, .44f);
        wait_for_drawings();
        const auto id = a.project.active_id();
        const auto display = a.cache.at(id).picture;
        require(display && a.edit_command("EDIT_SELECTALL") && a.edit_command("EDIT_DESELECT") &&
                    a.cache.at(id).picture == display && a.cache.at(id).key == a.project.key(id) &&
                    !a.requested.contains(id),
                "selection overlays must reuse the current drawing preview");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.region_selection.active() &&
                    a.command(RETAS_UNDO) == RETAS_OK && !doc.region_selection.active(),
                "selection history was lost while retaining the drawing preview");
        auto selection = rectangle_selection({65, 48, 143, 52}, {}, {300, 180});
        doc.set_region_selection(selection);
        auto old = count();
        require(old > 0, "missing test line");
        for (auto [k, m] : {std::pair{Key::Delete, 0u}, std::pair{Key::Backspace, 0u},
                            std::pair{Key::Backspace, unsigned(ui::Command)}}) {
            key(k, m);
            require(count() == 0 && doc.region_selection.active(), "delete must clear just the selection");
            require(a.command(RETAS_UNDO) == RETAS_OK && count() == old && doc.region_selection.active(),
                    "clear undo must restore line and preserve selection");
            layout();
        }
        auto lines = [](const DocumentData& data) {
            const auto& layer = data.layers.at(data.current_layer);
            return brush::drawing_strokes(layer, std::size_t(layer.current_plane));
        };
        const auto intact = lines(doc.data);
        for (auto k : {Key::Delete, Key::Backspace}) {
            doc.set_region_selection(rectangle_selection({115, 36, 22, 70}, {}, {300, 180}));
            key(k, k == Key::Backspace ? ui::Command : 0);
            auto split = lines(doc.data);
            require(split.size() == 2, "the line crossing both sides of a rectangle must split");
            auto left = split.front().spans.back().x1, right = split.back().spans.front().x0;
            require(left == 115 * 16 && right == 137 * 16 - 1 &&
                        split.front().half_width_bits == intact.front().half_width_bits &&
                        split.back().half_width_bits == intact.front().half_width_bits,
                    "native clip boundary or line width");
            require(lines(decode_cel(encode_cel(doc.data))) == split, "DGA lost clipped segment");
            require(a.command(RETAS_UNDO) == RETAS_OK && lines(doc.data) == intact && doc.region_selection.active(),
                    "partial deletion undo");
            layout();
        }
        doc.set_region_selection(cleared_selection());
        key(Key::Delete);
        require(count() == old, "delete without selection cleared artwork");
        require(a.command(RETAS_UNDO) == RETAS_OK && count() == 0, "pen undo");
        layout();
    }
    void drawing_targets() {
        stage = "mixed DGA pen, lasso and clear";
        auto& d = *a.project.active().document;
        auto& layers = d.data.layers;
        std::optional<std::pair<std::size_t, std::size_t>> raster, vector;
        for (std::size_t i = 0; i < layers.size(); ++i)
            for (std::size_t j = 0; j < layers[i].planes.size(); ++j) {
                auto& plane = layers[i].planes[j];
                if (plane.family == 0x21210001u)
                    vector = {{i, j}};
                if (plane.family == 0x10000001u)
                    raster = {{i, j}};
            }
        require(bool(vector), "test needs a DGA main line plane");
        if (!raster) {
            LayerCreateOptions create;
            d.insert_layer(layers.size(), make_layer(d.data.base, create), "Draw");
            raster = {{std::size_t(d.data.current_layer), 0}};
        }
        auto activate = [&](auto target) {
            a.project.select_plane(target.first, target.second);
            a.mode_change(Mode::Stylos);
            a.select_tool(Tool::Pen);
            layout();
            require(a.options.tool == Tool::Pen && a.supports(Tool::Pen), "pen is disabled after switching planes");
        };
        activate(*raster);
        auto original = *d.data.active_plane()->raster;
        stroke(Device::Pen, .24f);
        require(!d.data.active_plane()->raster->same_pixels(original), "Stylos pen did not draw on raster");
        auto w = d.data.base.width(), h = d.data.base.height();
        d.set_region_selection(rectangle_selection({0, 0, w, h / 3}, {}, {w, h}));
        key(Key::Backspace, ui::Command);
        require(d.data.active_plane()->raster->same_pixels(original), "Command-Backspace left raster ink");
        d.set_region_selection(cleared_selection());
        activate(*vector);
        auto snapshot = [&] { return brush::drawing_strokes(d.data.layers.at(vector->first), vector->second); };
        auto known = snapshot();
        auto at = [&](float x, float y) { return P{a.paper.x + a.paper.w * x, a.paper.y + a.paper.h * y}; };
        auto down = at(.15f, .25f);
        pointer(Input::Down, Device::Pen, down);
        for (int i = 1; i < 25; ++i)
            pointer(Input::Move, Device::Pen, at(.15f + i * .027f, .25f));
        pointer(Input::Up, Device::Pen, at(.84f, .25f));
        layout();
        auto before = snapshot();
        require(before.size() == known.size() + 1, "new line was not written on the active vector plane");
        const auto added = std::ranges::find_if(before, [&](auto& line) {
            return std::ranges::find(known, line.line, &brush::NativeStroke::line) == known.end();
        });
        require(added != before.end() && !added->spans.empty(), "could not isolate the crossing stroke");
        auto extremes = [](const brush::NativeStroke& line) {
            std::pair<int, int> ends{INT_MAX, INT_MIN};
            for (const auto& s : line.spans) {
                ends.first = std::min({ends.first, s.x0, s.x1});
                ends.second = std::max({ends.second, s.x0, s.x1});
            }
            return ends;
        };
        const auto [start, end] = extremes(*added);
        const auto endpoint = [&](const auto& lines, int x) -> std::pair<int, int> {
            for (auto& line : lines) {
                for (const auto& span : line.spans) {
                    if (span.x0 == x)
                        return {x, span.y0};
                    if (span.x1 == x)
                        return {x, span.y1};
                }
            }
            throw std::runtime_error("missing source endpoint");
        };
        const auto probe = std::span(&*added, 1);
        const auto head = endpoint(probe, start), tail = endpoint(probe, end);
        for (auto tool : {Tool::Rectangle, Tool::SelectRegion}) {
            a.choose_tool(tool, tool == Tool::SelectRegion ? "studio/selectRegion/lasso" : "");
            layout();
            pointer(Input::Down, Device::Pen, at(.43f, .18f));
            pointer(Input::Move, Device::Pen, at(.56f, .18f));
            pointer(Input::Move, Device::Pen, at(.56f, .32f));
            if (tool == Tool::SelectRegion)
                pointer(Input::Move, Device::Pen, at(.43f, .32f));
            pointer(Input::Up, Device::Pen, tool == Tool::SelectRegion ? at(.43f, .18f) : at(.56f, .32f));
            layout();
            require(d.region_selection.active(), "gesture did not create selection");
            // A populated drawing may contain other complete lines inside
            // the mask. Check the indexed edit against a full owner edit
            // and check both ends of the new horizontal stroke separately.
            auto expected = d.data;
            auto flags = d.application_vector_selection_flags.value_or(d.region_selection.vector_flags);
            auto measure = Clock::now();
            auto clear = apply_vector_clear_menu(expected, {(flags | 0x101u) & ~0x14u, true}, d.region_selection);
            std::cout << "Full graph clear "
                      << std::chrono::duration<double, std::milli>(Clock::now() - measure).count() << " ms"
                      << std::endl;
            measure = Clock::now();
            require(clear.storage_changed && clear.error.empty(), "full selection clear failed");
            if (tool == Tool::SelectRegion)
                key(Key::Delete);
            else
                key(Key::Backspace, ui::Command);
            std::cout << "Shortcut to indexed publication "
                      << std::chrono::duration<double, std::milli>(Clock::now() - measure).count() << " ms"
                      << std::endl;
            auto after = snapshot();
            std::cout << "DGA " << w << 'x' << h << " from " << before.size() << " to " << after.size() << " "
                      << a.status << '\n';
            auto expected_lines = brush::drawing_strokes(expected.layers.at(vector->first), vector->second);
            require(after.size() == expected_lines.size(), "indexed selection changed a different number of strokes");
            // A lasso cuts in discrete mask space. Compare the actual
            // retained endpoints in owner units with the full edit instead
            // of assuming that a mask follows its bounding rectangle.
            auto parts = [&](const auto& lines) {
                std::array<std::optional<int>, 2> result{};
                const auto center = std::midpoint(start, end);
                for (const auto& line : lines) {
                    auto [l, r] = extremes(line);
                    auto touches = [&](const auto& end) {
                        return std::ranges::any_of(line.spans, [&](auto& seg) {
                            return std::pair{seg.x0, seg.y0} == end || std::pair{seg.x1, seg.y1} == end;
                        });
                    };
                    if (l == start && r < center && touches(head))
                        result[0] = r;
                    if (r == end && l > center && touches(tail))
                        result[1] = l;
                }
                return result;
            };
            auto pieces = parts(after);
            require(pieces[0] && pieces[1], "selection did not preserve both outside fragments");
            require(pieces == parts(expected_lines), "indexed and full selection boundaries differ");
            std::cout << "Cut at " << *pieces[0] << " and " << *pieces[1] << " owner units\n";
            auto frame = PreviewScene(d.data).render_layers({0, 0, w, h});
            auto reference = PreviewScene(expected).render_layers({0, 0, w, h});
            if (frame.pixels() != reference.pixels()) {
                int l = w, r = 0, t = h, b = 0;
                std::size_t diff = 0;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (frame.pixel(x, y) != reference.pixel(x, y)) {
                            ++diff;
                            l = std::min(x, l);
                            t = std::min(y, t);
                            r = std::max(r, x);
                            b = std::max(b, y);
                        }
                std::cerr << diff << " different pixels in " << l << "," << t << "-" << r << "," << b << "\n";
            }
            require(frame.pixels() == reference.pixels(), "indexed and full selection pixels differ");
            require(a.command(RETAS_UNDO) == RETAS_OK, "clear undo unavailable");
            auto restored = snapshot();
            require(restored == before, "undo did not restore exact native geometry");
            d.set_region_selection(cleared_selection());
        }
        activate(*raster);
        require(a.supports(Tool::Brush) && a.supports(Tool::Pencil), "raster tools unavailable in Stylos mode");
        activate(*vector);
    }
    void close_tab() {
        {
            auto saved = a.keys;
            a.keys.command_alt = a.keys.command_control = false;
            for (auto key : {Key('M'), Key('J')}) {
                auto matches = [&](const auto& b) {
                    return b.key == native_key(key) && b.modifiers == a.keys.modifiers(ui::Command | ui::Alt);
                };
                std::erase_if(a.keys.menu, matches);
                std::erase_if(a.keys.tools, matches);
            }
            const auto mods = ui::Command | ui::Alt;
            a.keys.menu.push_back({"SCORE_MOTIONCHECK", native_key(Key('M')), a.keys.modifiers(mods)});
            require(a.claims_shortcut(Key('M'), mods) && !a.claims_shortcut(Key('J'), mods),
                    "native shortcut ownership ignored the active motion chord");
            a.keys.menu.back().key = native_key(Key('J'));
            require(!a.claims_shortcut(Key('M'), mods) && a.claims_shortcut(Key('J'), mods),
                    "native shortcut stayed reserved after the binding moved");
            a.keys = std::move(saved);
        }
        {
            const auto original = a.options;
            const auto tools = a.keys;
            const auto preferred = a.preferred_tools;
            const auto pen = brush::builtins().at(0);
            a.keys.add_brush(pen, a.options);
            a.choose_tool(Tool::Ink, pen.id);
            a.select_tool(Tool::Eraser);
            a.keys.tools = {{tool_code(Tool::Pen), native_key(Key('J')), 0}};
            std::erase_if(a.keys.menu, [](const auto& b) { return b.key == native_key(Key('J')); });
            key(Key('J'));
            require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == pen.id,
                    "unified group shortcut lost the last material pen after erasing");
            a.options = original;
            a.keys = tools;
            a.preferred_tools = preferred;
            layout();
        }
        stage = "close view without closing the cut";
        const auto first = a.project.active_id();
        auto count = a.project.drawings().size();
        stroke(Device::Pen, .5f);
        key(Key('W'), ui::Command);
        require(a.closed_tabs.contains(first) && a.project.active_id() != first && !a.cut.visible(),
                "Command-W did not close the drawing");
        auto second = a.project.active_id();
        require(a.project.drawings().size() == count && a.project.drawing(first).document->can_undo(),
                "closing a tab discarded the drawing or history");
        key(Key('W'), ui::Control);
        require(a.closed_tabs.contains(second), "Control-W did not close the drawing");
        while (!a.project.blank())
            a.close_drawing();
        layout();
        require(a.closed_tabs.size() == count && s().contains(Canvas), "last tab closed the app");
        a.activate(first);
        layout();
        require(!a.closed_tabs.contains(first) && a.command(RETAS_UNDO) == RETAS_OK && this->count() == 0,
                "timeline did not recover original undo");
        a.closed_tabs.clear();
        layout();
    }
    void compact_keys() {
        stage = "toggle compact view and its top menu";
        auto previous = a.keys;
        a.set_compact(false);
        a.keys = InputProfile::read({}, a.options);
        layout();
        auto id = a.project.active_id();
        require(a.keys.command(Key::Tab, ui::Shift) == "STUDIO_COMPACT" &&
                    a.keys.command(Key::Tab, 0, "compact") == "STUDIO_TOP_MENU" &&
                    a.keys.command(Key::Tab, 0) == "STUDIO_FOCUS",
                "compact bindings missing from defaults");
        key(Key::Tab, ui::Shift);
        require(a.panels.layout.liquid && !s().contains(TopMenu), "enter compact view");
        key(Key::Tab);
        require(a.liquid.menu && s().contains(TopMenu) && !a.hide_panels && s().contains(LiquidExit),
                "compact Tab did not open the menu");
        image("compact-top");
        ui::Event held{Input::KeyDown, Device::Keyboard};
        held.key = Key::Tab;
        held.repeat = true;
        a.keyboard(held);
        require(a.liquid.menu, "holding a key closed the menu");
        key(Key::Tab);
        require(!a.liquid.menu && !s().contains(TopMenu), "second Tab did not close the menu");
        key(Key::Tab, ui::Shift);
        require(!a.panels.layout.liquid && !a.hide_panels && a.project.active_id() == id,
                "same key did not leave compact view");

        const auto file = tmp / "compact-shortcuts.json";
        write_file_atomic(file, ascii(R"({"editableBindings":true,"commands":[["STUDIO_FOCUS",9,0],
            ["STUDIO_COMPACT",0,0],["STUDIO_TOP_MENU",0,0]],"tools":[]})"));
        a.keys = InputProfile::read(file, a.options);
        key(Key::Tab, ui::Shift);
        key(Key::Tab);
        require(a.panels.layout.liquid && s().contains(TopMenu), "upgrade of unassigned commands");
        auto action = [&](std::string_view name) -> Binding& {
            auto it = std::ranges::find(a.keys.menu, name, &Binding::name);
            require(it != a.keys.menu.end(), "missing compact command");
            return *it;
        };
        action("STUDIO_COMPACT").key = 'J';
        action("STUDIO_TOP_MENU").key = 'Q';
        a.keys.save(file, a.options);
        a.keys = InputProfile::read(file, a.options);
        key(Key::Tab);
        require(a.liquid.menu && !a.hide_panels, "unbound Tab ran the underlying workspace shortcut");
        key(Key('Q'));
        require(!a.liquid.menu, "menu shortcut not editable");
        key(Key('J'), ui::Shift);
        require(!a.panels.layout.liquid, "exit shortcut not editable");
        key(Key('J'), ui::Shift);
        require(a.panels.layout.liquid, "entry shortcut not editable");
        action("STUDIO_COMPACT").key = 0;
        action("STUDIO_TOP_MENU").key = 0;
        a.keys.save(file, a.options);
        a.keys = InputProfile::read(file, a.options);
        require(!action("STUDIO_COMPACT").key && !action("STUDIO_TOP_MENU").key, "cleared bindings were restored");
        write_file_atomic(file, ascii(R"({"editableBindings":true,"commands":[["FILE_SAVE",9,2],
            ["STUDIO_FOCUS",9,0],["STUDIO_TOP_MENU",75,2]],"tools":[]})"));
        a.keys = InputProfile::read(file, a.options);
        require(!action("STUDIO_COMPACT").key && action("STUDIO_TOP_MENU").key == 75 &&
                    a.keys.command(Key::Tab, ui::Shift) == "FILE_SAVE",
                "upgrade overwrote an existing shortcut");
        a.keys = std::move(previous);
        a.set_compact(false);
        layout();
    }
    void camera_controls() {
        stage = "track grouping, camera handles, keyframe undo and preview filters";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        CutSpec spec;
        spec.width = 320;
        spec.height = 180;
        spec.frames = 24;
        spec.hold = 6;
        spec.drawings = 4;
        spec.tracks = 3;
        spec.vector = false;
        auto initial = Project::create_cut(spec);
        for (auto& d : initial.drawings()) {
            auto* plane = d.document->data.active_plane();
            for (int i = 0; i < 140; ++i)
                for (int j = 0; j < 60; ++j)
                    plane->raster->set_pixel(57 + i, 40 + j, Pixel::rgba8(85, 130, 224));
            plane->pixels_changed = true;
        }
        a.load(std::move(initial));
        a.seek(0);
        layout();
        wait_for_drawings();
        const auto backup = a.preferences_.history;
        a.preferences_.history.enabled = false;
        a.edits.configure(a.preferences_.history);
        const auto tree = a.stage_listing().tree;
        auto track0 = tree.track(animation, 0)->id, track1 = tree.track(animation, 1)->id;
        a.stage_group(std::array{track0, track1}, false);
        layout();
        auto folder = a.stage_options().focused;
        require(a.project.stage().under(track0, folder) && a.project.stage().under(track1, folder) &&
                    a.visual_tracks() == 4,
                "folder did not keep drawing children");
        auto timing = a.panels.layout.first(Panel::Timing);
        auto control = a.panels.control(timing, TimeStart).value();
        auto box = s().bounds(control);
        auto pos = P{box.x + 38, box.y + 31};
        image("group-expanded");
        pointer(Input::Down, Device::Mouse, pos);
        pointer(Input::Up, Device::Mouse, pos);
        layout();
        require(a.stage_options().folded.contains(folder) && a.visual_tracks() == 2 &&
                    a.project.stage().under(track0, folder),
                "folding a folder changed exposure");
        pointer(Input::Down, Device::Touch, pos);
        pointer(Input::Up, Device::Touch, pos);
        layout();
        require(a.visual_tracks() == 4, "touch did not unfold a folder");
        a.stage_group(std::array{folder}, true);
        layout();
        require(s().modal() == StageTool && s().contains(StageCurve) && s().contains(StageGate) && a.stage_editor,
                "camera tool and curves did not open");
        auto camera = a.stage_editor->target;
        auto& edit = *a.stage_editor;
        auto gate = s().bounds(StageGate);
        wait_for_drawings();
        image("camera-new");
        click(StageKey);
        auto slider = s().bounds(StageFrame);
        auto last = P{slider.x + slider.w - 4, slider.y + slider.h * .5f};
        pointer(Input::Down, Device::Pen, last);
        pointer(Input::Up, Device::Pen, last);
        layout();
        require(edit.cursor == 23, "camera slider did not reach final frame");
        auto drag = [&](P start, P end) {
            pointer(Input::Down, Device::Mouse, start);
            pointer(Input::Move, Device::Mouse, end);
            pointer(Input::Up, Device::Mouse, end);
            layout();
        };
        gate = s().bounds(StageGate);
        auto mid = center(gate);
        auto target = P{mid.x + 37, mid.y - 10};
        drag(mid, target);
        auto before = edit.draft.find(camera)->motion;
        require(before[StageAxis::PositionX].keys.size() == 2 && before[StageAxis::PositionX].at(23) > 160,
                "camera drag did not write position keys");
        auto area = fit(gate.inset(std::min({gate.w * .18f, gate.h * .18f, 35.f})), 320, 180);
        P corner{target.x + area.w * .5f, target.y + area.h * .5f};
        drag(corner, {target.x + area.w * .37f, target.y + area.h * .37f});
        auto moved = edit.draft.find(camera);
        double scale = moved->motion[StageAxis::Scale].at(23) / 100.;
        require(scale > .69 && scale < .79 && moved->motion.uniform && moved->motion[StageAxis::ScaleY].keys.empty(),
                "camera corner drag changed position or introduced shear");
        P knob{target.x, target.y - float(area.h * .5 * scale) - 21};
        drag(knob, {knob.x + 53, knob.y + 6});
        require(std::abs(edit.draft.find(camera)->motion[StageAxis::Angle].at(23)) > 5,
                "camera rotation handle missed");
        click(StageValue + 16 + unsigned(StageAxis::PositionX));
        image("camera-curve");
        click(StageCamera);
        image("camera-preview");
        click(StageApply);
        require(!a.stage_editor && a.project.stage().camera() && a.edits.active(),
                "camera not committed to main history");
        auto pose = a.project.stage();
        require(a.replay_edit(false) && a.project.stage().camera() && !a.project.stage().camera()->motion.keyed(),
                "undo failed with optional history disabled");
        require(a.replay_edit(true) && a.project.stage() == pose, "redo lost transform or keyframes");
        const std::array list{MotionTrack{animation, 0}};
        auto sampling = MotionPlan::capture(a.project, list, 0, 5, false);
        require(sampling.result.unique.size() > 1 && sampling.result.frames.front() != sampling.result.frames.back(),
                "moving camera reused a single exposure");
        layout();
        auto view = a.panels.layout.first(Panel::Timing);
        control = a.panels.control(view, TimeStart).value();
        a.select_stage(control, center(s().bounds(control)));
        layout();
        require(s().contains(StageRowsRight) && s().contains(StageRowsLeft), "two-column track selector unavailable");
        click(StageFolders);
        image("stage-filter");
        const auto n = a.stage_selector->selection.size();
        auto right = s().bounds(StageRowsRight);
        P remove{right.x + right.w - 13, right.y + 16};
        pointer(Input::Down, Device::Touch, remove);
        pointer(Input::Up, Device::Touch, remove);
        layout();
        require(n && a.stage_selector->selection.size() == n - 1, "remove selected track did not shrink the list");
        click(StageAccept);
        require(a.stage_filtered() && a.stage_options().included->size() == n - 1, "display filter failed");
        const auto archived = tmp / "grouped.star";
        auto score = encode_score(a.project.sheet()->data());
        a.project.finish_cut(a.project.publish_cut(archived, animation, true).get());
        auto again = Project::open(archived);
        require(again.stage() == pose && encode_score(again.sheet()->data()) == score,
                "project lost groups or altered SXF");
        a.preferences_.history = backup;
        a.edits.configure(backup);
        a.load(cut());
        a.choose_layout(StudioLayout::standard());
        layout();
        wait_for_drawings();
    }
    void interactive_controls() {
        stage = "live layer transparency, stable visibility and one-click shadow";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        a.mode_change(Mode::Stylos);
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        s().paint();
        auto& doc = *a.project.active().document;
        auto& d = doc.data;
        auto panel = a.panels.target(Panel::Layers);
        auto control = [&](ui::Id id) { return a.panels.control(panel, id).value(); };
        auto original = s().bounds(control(27201));
        const auto layer = std::size_t(d.current_layer);
        auto alpha = [&] { return d.layers.at(layer).common.opacity; };
        stroke(Device::Pen, .5f);
        wait_for_drawings();
        auto initial = alpha();
        auto initial_history = doc.history_revision();
        auto slider = s().bounds(control(25603));
        auto at = [&](float x) { return P{slider.x + 8 + x * (slider.w - 16), center(slider).y}; };
        auto preview = [&](float q) {
            pointer(Input::Move, Device::Mouse, at(q));
            const auto deadline = Clock::now() + 5s;
            while (a.slider_job.valid() && Clock::now() < deadline) {
                a.slider_job.wait();
                a.poll_slider();
            }
            require(a.slider_preview && a.slider_preview->patch && alpha() == initial,
                    "layer preview not available or changed drawing before release");
            return a.slider_preview->patch->image;
        };
        pointer(Input::Down, Device::Mouse, at(.85f));
        auto opaque = preview(.75f);
        auto faded = preview(.20f);
        require(opaque->rgba != faded->rgba, "moving opacity slider kept the original picture");
        s().cancel_capture();
        require(!a.slider_preview && alpha() == initial, "cancelled layer opacity was committed");
        pointer(Input::Down, Device::Mouse, at(.92f));
        preview(.5f);
        pointer(Input::Up, Device::Mouse, at(.5f));
        require(!a.slider_preview && std::abs(alpha() - 50) <= 1, "opacity did not commit on release");
        auto depth = doc.history_revision();
        doc.undo();
        if (alpha() != initial || depth != initial_history + 1)
            throw std::runtime_error("opacity undo initial=" + std::to_string(initial) + " restored=" +
                                     std::to_string(alpha()) + " stack=" + std::to_string(initial_history) + "->" +
                                     std::to_string(depth) + " after=" + std::to_string(doc.history_revision()));
        a.refresh();
        layout();
        wait_for_drawings();
        a.cut_page(CutPage::Layer);
        layout();
        slider = s().bounds(15604);
        pointer(Input::Down, Device::Mouse, at(.75f));
        preview(.32f);
        pointer(Input::Up, Device::Mouse, at(.32f));
        a.poll_slider();
        require(a.slider_preview && alpha() == initial, "layer dialog committed opacity before OK");
        click(15607);
        require(!a.slider_preview && alpha() == initial, "cancel retained a provisional opacity");
        for (int i = 0; i < 2; ++i) {
            auto b = s().bounds(control(27201));
            auto pos = P{b.x + 14, b.y + 14};
            auto eye = s().hit(pos);
            require(eye && s().get(eye).tip == tr(i ? "layers.show" : "layers.hide"), "visibility icon moved");
            click(eye, Device::Mouse);
            require(s().contains(control(15724)) && s().bounds(control(27201)).y == original.y,
                    "shadow control displaced layer list");
        }
        auto new_shadow = control(15726);
        require(s().get(new_shadow).enabled, "cannot create a fresh shadow");
        click(new_shadow, Device::Mouse);
        wait_shadows();
        layout();
        wait_for_drawings();
        auto paint = std::size_t(d.current_layer);
        require(d.layers.at(paint).family == 0x10040000 && a.options.tool == Tool::Bucket &&
                    !s().get(control(15726)).enabled,
                "creating shadow did not target paint and bucket");
        a.preferences_.shadow_tool.clear();
        a.select_art_plane(1, d.layers.at(1).planes.size() - 1);
        a.select_tool(Tool::Pen);
        a.select_art_plane(paint, 0);
        require(a.options.tool == Tool::Pen, "disabled enter-shadow override changed tool");
        a.preferences_.shadow_tool = std::string(a.keys.current(Tool::Eraser));
        a.select_art_plane(paint, 0);
        require(a.options.tool == Tool::Eraser, "named shadow tool was ignored");
        a.preferences_.shadow_tool = tool_code(Tool::Bucket);
        a.select_art_plane(paint, 0);
        require(a.options.tool == Tool::Bucket, "reselecting shadow ignored enabled tool");
        auto old = a.preferences_.liquid.favorites;
        a.preferences_.liquid.favorites = {0x112277, 0xe66799};
        auto& shadow = d.layers.at(paint);
        shadow.planes.front().raster->set_pixel(62, 43, Pixel::rgba8(225, 100, 149));
        shadow.planes.back().raster->set_pixel(62, 43, Pixel::rgba8(17, 34, 119));
        ProcessSettings cfg;
        cfg.input = Form::Point;
        cfg.diameter = 3;
        a.pick_planes(ToolPath{{62.5, 43.5}}, cfg);
        require(a.ink_colors[a.ink_index] == 0xe66799 && std::size_t(d.current_layer) == paint &&
                    d.layers[paint].current_plane == 0,
                "picked boundary composite instead of closest favorite");
        a.preferences_.liquid.favorites = old;
        stage = "pen double tap, repeat shortcut and selection modifier choices";
        a.load(cut());
        auto rotate_id = a.keys.ensure_slot(Tool::Rotate, a.options)->id;
        a.choose_tool(Tool::Rotate, rotate_id);
        layout();
        wait_for_drawings();
        s().paint();
        auto pos = center(s().bounds(Canvas));
        a.rotate(25);
        auto tip = [&](Input phase, int ms, float dx) {
            ui::Event ev{phase, Device::Pen, 11};
            ev.position = {pos.x + dx, pos.y};
            ev.time_ns = std::uint64_t(ms) * 1000000;
            ev.button = 1;
            s().dispatch(ev);
        };
        tip(Input::Down, 1000, 0);
        tip(Input::Move, 1045, 2);
        tip(Input::Up, 1080, 3);
        tip(Input::Down, 1270, 7);
        tip(Input::Up, 1310, 8);
        require(a.angle == 0, "tablet double tap did not restore rotation");
        const auto shortcut = Key('J');
        const auto mods = ui::Alt | ui::Shift;
        a.keys.tools.insert(
            a.keys.tools.begin(),
            Binding{tool_code(Tool::Rotate), native_key(shortcut), a.keys.modifiers(mods), {}, rotate_id});
        auto press = [&](bool repeat = false) {
            ui::Event e{Input::KeyDown, Device::Keyboard};
            e.key = shortcut;
            e.modifiers = mods;
            e.repeat = repeat;
            a.profile_key(e);
            if (a.rebuild)
                layout();
        };
        a.rotate(30);
        press();
        press(true);
        require(a.angle == 30, "auto-repeat reset rotation");
        press();
        require(a.angle == 0, "double shortcut ignored rotate tool");
        a.keys.edit_slot(rotate_id)->options.process.view.reset_on_repeat = false;
        a.rotate(17);
        press();
        press();
        require(a.angle == 17, "disabled double shortcut still reset rotation");
        a.reset_view();
        a.choose_tool(Tool::SelectRegion, "studio/selectRegion/lasso");
        a.preferences_.modifier_scope = 2;
        a.open_shortcuts(true);
        a.key_editor->mask = a.keys.modifiers(ui::Alt);
        layout();
        auto& items = s().get(933).items;
        auto entry = std::ranges::find(items, tr("selection.intersect"));
        require(entry != items.end(), "modifier editor missed selection output");
        s().set_value(933, entry - items.begin());
        s().get(933).on_event(s(), 933, ui::Event{Input::Change});
        a.commit_bindings(false);
        layout();
        auto* rule = a.modifier_rule(a.keys.modifiers(ui::Alt));
        require(rule && rule->action == SelectIntersect, "modifier application not retained");
        a.select_tool(Tool::Pen);
        require(!a.modifier_rule(a.keys.modifiers(ui::Alt)) ||
                    !selection_effect(a.modifier_rule(a.keys.modifiers(ui::Alt))->action),
                "selection chord reached a nonselection tool");
        stage = "compact arcs and edge gestures";
        a.keys = InputProfile::read({}, a.options);
        a.set_compact(true);
        layout();
        const auto view = ball(Panel::Tools);
        auto& orb = a.panels.layout.orbs.at(view);
        orb.relative = {.45f, .54f};
        for (auto t : {Tool::Liquify, Tool::Eraser, Tool::Curve}) {
            a.select_tool(t);
            if (auto* sub = a.keys.edit_slot(a.keys.current(t)))
                sub->size_metric = true;
            else
                a.keys.native_units[t] = true;
            layout();
            wait_for_drawings();
            s().paint();
            a.update_liquid(Clock::now() + 1s);
            require(!a.liquid.arcs.empty(), "compact tool has no size arc");
            auto [host, arc] = *a.liquid.arcs.begin();
            require(s().get(arc).tip.find("mm") != std::string::npos, "arc tooltip ignored tool unit");
            auto knob = a.arc_point(host, 0, .42);
            require(s().hit(knob) == arc, "inaccessible size arc");
            pointer(Input::Down, Device::Touch, knob);
            pointer(Input::Up, Device::Touch, knob);
            require(a.width_caption(t, a.brush_width(t, 1), 1).ends_with(" mm"), "mobile drag changed width unit");
            if (t == Tool::Liquify) {
                knob = a.arc_point(host, 1, .56);
                pointer(Input::Down, Device::Touch, knob);
                pointer(Input::Up, Device::Touch, knob);
                require(std::abs(int(a.keys.slot(a.keys.current(t))->options.process.strength) - 56) < 2,
                        "liquify outer arc did not change power");
            }
        }
        a.select_tool(Tool::Pen);
        layout();
        s().paint();
        a.update_liquid(Clock::now() + 1s);
        auto widget = a.liquid.handles.at(view);
        const auto centre = center(s().bounds(widget));
        auto r = orb.radius;
        for (int i = 0; i < 4; ++i) {
            auto a1 = i * std::numbers::pi_v<float> * .25f;
            auto next = P{centre.x + (r - 2) * std::cos(a1), centre.y + (r - 2) * std::sin(a1)};
            pointer(Input::Move, Device::Mouse, next);
            auto arrow = a.resize_direction();
            require(arrow && arrow->diagonal == bool(i % 2) &&
                        arrow->axis == (i < 2 ? ui::Axis::Horizontal : ui::Axis::Vertical),
                    "orb rim resize direction");
        }
        pointer(Input::Move, Device::Mouse, centre);
        require(!a.resize_direction(), "orb interior kept resize cursor");
        auto throw_orb = [&](Input action, int ms, float dx) {
            ui::Event e{action, Device::Mouse, 18};
            e.button = 1;
            e.position = {centre.x + dx, centre.y};
            e.time_ns = std::uint64_t(ms) * 1000000;
            s().dispatch(e);
        };
        throw_orb(Input::Down, 1500, 0);
        throw_orb(Input::Move, 1540, -85);
        throw_orb(Input::Up, 1560, -130);
        require(a.liquid.flights.contains(view) && orb.relative.x == 0, "release did not send orb to screen edge");
        const auto began = a.liquid.flights.at(view).launch;
        layout();
        a.update_liquid(began + 50ms);
        require(a.liquid.poses.at(view).anchor.x > r + a.liquid.free.x, "throw snapped instantly");
        a.update_liquid(began + 1s);
        require(!a.liquid.flights.contains(view), "throw never landed");
        pointer(Input::Move, Device::Mouse, centre);
        key(Key::Tab);
        a.update_liquid(Clock::now() + 2s);
        require(a.liquid.menu && !a.liquid.fold_edges && a.liquid.poses.at(view).submerged < .05f,
                "Tab opened the menu without restoring the edge controls");
        key(Key::Tab);
        a.update_liquid(Clock::now() + 3s);
        require(!a.liquid.menu && a.liquid.fold_edges && a.liquid.poses.at(view).submerged > .95f,
                "Tab did not hide the menu and edge orb together");
        auto& pose = a.liquid.poses.at(view);
        require(pose.contour.count > 1 && pose.contour.bounds().w < r, "edge contour remained a detached circle");
        image("edge-tucked");
        const auto edge_point = P{a.liquid.walls.x + 2, pose.anchor.y};
        pointer(Input::Move, Device::Mouse, edge_point);
        a.update_liquid(Clock::now() + 4s);
        require(pose.submerged < .05f && pose.contour.contains(edge_point), "edge hover did not expand orb");
        image("edge-hover");
        for (auto device : {Device::Touch, Device::Pen}) {
            pointer(Input::Move, Device::Mouse, centre);
            auto test_time = Clock::now() + (device == Device::Touch ? 5s : 9s);
            a.update_liquid(test_time);
            require(a.liquid.poses.at(view).submerged > .95f, "hover did not end");
            const P target{edge_point.x + 12, pose.anchor.y};
            pointer(Input::Down, device, target);
            pointer(Input::Move, device, {target.x + 3, target.y - 1});
            pointer(Input::Up, device, target);
            require(a.liquid.recalled == view && !a.liquid.reveal_contact && !a.gesture,
                    "direct contact missed the tucked target or painted under it");
            layout();
            a.update_liquid(test_time + 1s);
            require(a.liquid.poses.at(view).submerged < .05f && !a.liquid.tap,
                    "recall vanished after touch-up or invoked the tool");
            auto revealed = center(s().bounds(a.liquid.handles.at(view)));
            if (device == Device::Pen)
                pointer(Input::Move, device, revealed);
            pointer(Input::Down, device, revealed);
            pointer(Input::Up, device, revealed);
            require(a.liquid.tap && a.liquid.tap->first == view && !a.liquid.ring, "revealed orb missed a tap");
            a.liquid.tap.reset();
            pointer(Input::Down, device, centre);
            pointer(Input::Cancel, device, centre);
            require(!a.liquid.recalled, "outside press kept a recalled orb pinned");
        }
        key(Key::Tab);
        a.update_liquid(Clock::now() + 9s);
        require(a.liquid.menu && !a.liquid.fold_edges, "Tab did not reopen both");
        a.place_orb(Panel::Layers, centre);
        const auto layer_orb = a.liquid.active;
        a.place_orb(Panel::Timing, centre);
        const auto timing = a.liquid.active;
        for (auto id : {layer_orb, timing}) {
            auto& anchor = a.panels.layout.orbs.at(id);
            anchor.relative = {1.f, id == layer_orb ? .25f : .72f};
            anchor.open = true;
        }
        layout();
        auto showing_timeline = [&] {
            return std::ranges::any_of(a.liquid.strips, [=](const auto& strip) { return strip.id == timing; });
        };
        require(a.liquid.panel_homes.contains(layer_orb) && showing_timeline(),
                "missing open edge panel before folding");
        key(Key::Tab);
        require(a.liquid.fold_edges && !a.liquid.menu && !a.liquid.panel_homes.contains(layer_orb) &&
                    !showing_timeline() && !a.panels.control(layer_orb, 27201) &&
                    a.panels.layout.orbs.at(layer_orb).open,
                "tucked panel retained its controls, pressure box or lost its saved state");
        key(Key::Tab);
        require(a.liquid.panel_homes.contains(layer_orb) && showing_timeline() && a.panels.control(layer_orb, 27201),
                "edge panel did not return with its owner");
        a.set_compact(false);
        layout();
    }
    void desk_tests() {
        stage = "gallery number and folder rule";
        BrowserRules rules;
        rules.load(tmp / "gallery.json");
        std::vector<BrowserItem> items(4);
        items[0].name = "A10_总作.png";
        items[1].name = "A2_总作.png";
        items[2].name = "A1_总作.png";
        items[3].name = "A3_作监.png";
        auto& rule = rules.entries["S/A"];
        rule.prefix = "a";
        rule.contains = "_";
        rule.suffix = "总作";
        rule.follow = true;
        rules.sort(items, rules.lookup("S/A/line"));
        require(items.size() == 3 && items[0].name == "A1_总作.png" && items[2].name == "A10_总作.png" &&
                    BrowserRules::number("A0002_总作") == BrowserRules::number("A2"),
                "natural sort / filter");
        rules.reorder("S/A", items, 2, 0);
        rules.save();
        BrowserRules saved;
        saved.load(tmp / "gallery.json");
        saved.sort(items, saved.lookup("S/A"));
        require(items[0].name == "A10_总作.png" && saved.lookup("S/A").follow && !saved.lookup("S").follow,
                "custom order and per folder follow");
        stage = "shared color wheel";
        auto pen = a.options.color;
        unsigned ink = 0x993311;
        a.choose_color(ink, true, [&](unsigned value) { ink = value; });
        layout();
        require(s().contains(ColorPickDial) && s().modal() == ColorChooser, "missing color wheel");
        image("art-color-chooser");
        auto ring = s().bounds(ColorPickDial);
        P sample{ring.x + .43f * ring.w, ring.y + .33f * ring.h};
        pointer(Input::Down, Device::Pen, sample);
        pointer(Input::Up, Device::Pen, sample);
        click(ColorPickCancel);
        require(ink == 0x993311 && a.options.color == pen, "cancel changed the drawing color");
        a.choose_color(ink, false, [&](unsigned value) { ink = value; });
        layout();
        pointer(Input::Down, Device::Touch, sample);
        pointer(Input::Up, Device::Touch, sample);
        click(ColorPickOK);
        require(ink != 0x993311 && a.options.color == pen, "preference color leaked into drawing ink");
        stage = "switch planes by sampled area";
        CutSpec spec;
        spec.width = 300;
        spec.height = 180;
        spec.vector = false;
        a.load(Project::create_single(spec));
        layout();
        wait_for_drawings();
        auto& d = *a.project.active().document;
        auto layer = make_layer(d.data.base, {});
        layer.common.name = ascii("Top");
        d.insert_layer(1, std::move(layer), "Top");
        d.transact("Spots", [](auto& d) {
            for (int y = 18; y < 60; ++y)
                for (int x = 30; x < 80; ++x)
                    d.layers[0].planes[0].raster->set_pixel(x, y, Pixel::rgba8(35, 85, 50));
            d.layers[1].planes[0].raster->set_pixel(36, 32, Pixel::rgba8(9, 150, 82));
        });
        a.choose_tool(Tool::LayerPick, "studio/pickLayer/plane");
        auto* slot = a.keys.edit_slot("studio/pickLayer/plane");
        require(slot && slot->output() && slot->output()->output == Output::PickPlane, "switch plane subtool");
        auto& cfg = slot->options.process;
        cfg.all_layers = true;
        cfg.input = Form::Box;
        a.pick_planes(ToolPath{{20, 10}, {100, 64}}, cfg);
        require(!d.data.current_layer, "pick did not favor covered area");
        cfg.input = Form::Point;
        a.pick_planes(ToolPath{{36.25, 32.5}}, cfg);
        require(d.data.current_layer == 1, "point pick missed top layer");
        cfg.omit_draft = true;
        d.data.layers[1].appearance.draft = true;
        a.pick_planes(ToolPath{{36.25, 32.5}}, cfg);
        require(!d.data.current_layer, "pick included draft");
        a.select_tool(Tool::Pen);
        a.load(cut());
        layout();
        wait_for_drawings();
        stage = "select the closest trace plane from a placed light-table reference";
        {
            auto& drawing = *a.project.active().document;
            a.cut_page(CutPage::NewLayer);
            a.cut.trace_colors = {0xff0000, 0xff9090, 0x008000};
            a.cut.trace_selected = 3;
            layout();
            require(s().contains(TracePreset), "vector drawing color setup is missing");
            click(15608);
            auto at = std::size_t(drawing.data.current_layer);
            auto& tint = drawing.data.layers.at(at);
            require(tint.planes.size() == 4 && tint.current_plane == 3, "custom trace list lost the main line");
            auto ref = a.project.drawings()[1].id;
            auto& external = *a.project.drawing(ref).document;
            auto color = make_layer(external.data.base, {});
            color.planes.front().raster->set_pixel(62, 49, Pixel::rgba8(255, 144, 144));
            external.insert_layer(external.data.layers.size(), std::move(color), "Pale red reference");
            a.add_reference(ref, ReferenceScope::Drawing);
            auto placed = *a.project.reference_info(ref, ReferenceScope::Drawing);
            placed.pose = {1, 0, 12, 7};
            placed.mode = PreviewReferenceMode::Monotone;
            placed.tint = 0x009900;
            a.project.configure_reference(placed);
            a.refresh();
            layout();
            wait_for_drawings();
            ProcessSettings reference;
            reference.input = Form::Point;
            reference.plane_light = true;
            reference.diameter = 2;
            reference.all_layers = false;
            a.pick_planes(ToolPath{{74.5, 56.5}}, reference);
            require(drawing.data.current_layer == int(at) && drawing.data.layers[at].current_plane == 1,
                    "light-table tint or normalization changed the original pastel line color");
        }
        a.load(cut());
        layout();
        wait_for_drawings();
        stage = "drop gallery illustration into light table gap";
        auto first = a.project.active_id(), next = a.project.drawings()[1].id;
        a.add_reference(next, ReferenceScope::Drawing);
        layout();
        wait_for_drawings();
        auto canvas = s().bounds(Canvas);
        auto pos = P{canvas.x + canvas.w * .5f, canvas.y + canvas.h * .78f};
        for (unsigned k = 0; k < 3; ++k) {
            auto slot = a.light_slot({pos.x, canvas.y + canvas.h * (.22f + k * .28f)}, 0);
            require(slot && slot->on_canvas && slot->visual_gap == 2 - k && slot->above == (k == 2),
                    "lower screen slots must be in front of upper ones after turning the pages");
        }
        auto pic = tmp / "test-reference.png";
        Raster source(34, 22);
        source.set_pixel(5, 7, Pixel::rgba8(200, 25, 40));
        write_file_atomic(pic, encode_png(source));
        ui::Event gallery_drag{Input::Move, Device::Mouse};
        gallery_drag.position = pos;
        BrowserItem gallery_picture{utf8(pic.filename()), "external", pic};
        require(a.drag_reference(gallery_drag, false, 0, &gallery_picture), "gallery drag missed the canvas");
        require(a.paper_deck && a.paper_deck->slot.gap == 0 && a.paper_deck->pages.size() == 2, "no insertion hint");
        a.paper_deck->started -= 300ms;
        a.update_deck();
        image("paper-turn");
        gallery_drag.type = Input::Up;
        require(a.drag_reference(gallery_drag, true, 0, &gallery_picture), "gallery drop missed the canvas");
        a.update_deck();
        require(a.pinning.valid(), "file drop not dispatched");
        a.pinning.wait();
        a.update_deck();
        layout();
        auto lights = a.project.references(ReferenceScope::Drawing);
        require(a.project.active_id() == first && lights.size() == 2 && lights.back().id == next &&
                    a.project.drawing(lights.front().id).pinned.has_value(),
                "drop missed chosen light table gap");
        auto out = tmp / "page-turn.msgpack";
        require(SessionArchive::save(a.project, {}, out, false).get().published, "save pasted image");
        auto restored = SessionArchive::read(out);
        auto refs = restored.project.references(ReferenceScope::Drawing);
        require(refs.size() == 2 &&
                    restored.project.drawing(refs.front().id).document->data.active_plane()->raster->pixel(5, 7).a,
                "reopen lost image reference");
        stage = "drop from filmstrip into the layers panel";
        auto layer_panel = a.panels.layout.first(Panel::Layers);
        auto port = a.panels.control(layer_panel, 27201);
        require(port && s().contains(*port), "layers panel is missing");
        auto other = a.project.drawings()[2].id;
        ui::Event move{Input::Move, Device::Pen};
        move.position = center(s().bounds(*port));
        a.move_film(other, move, false);
        require(a.paper_deck && !a.paper_deck->slot.on_canvas && a.paper_deck->moving == other,
                "dragging a film over layers skipped the insertion preview");
        auto gap = a.paper_deck->slot.gap;
        move.type = Input::Up;
        a.move_film(other, move, true);
        lights = a.project.references(ReferenceScope::Drawing);
        require(lights.size() == 3 && lights.at(gap).id == other && a.project.active_id() == first,
                "drop on layers did not keep the selected sheet and insert the reference in order");
    }
    void workspace_swipe() {
        stage = "command bar and four-finger workspace swipe";
        a.set_compact(false);
        a.touch_policy(TouchPolicy::PenOnly);
        const bool reduce = std::exchange(a.preferences_.liquid.reduce_motion, false);
        layout();
        const auto key = a.project.key(a.project.active_id());
        auto swipe = [&](float dx, float dy, int moving = 4, bool cancel = false) {
            auto at = center(s().bounds(Canvas));
            std::array<P, 4> points;
            for (unsigned i = 0; i < points.size(); ++i) {
                points[i] = {at.x + (i - 1.5f) * 23, at.y};
                pointer(Input::Down, Device::Touch, points[i], 40 + i);
            }
            for (int i = 0; i < moving; ++i) {
                points[i].x += dx;
                points[i].y += dy;
                pointer(Input::Move, Device::Touch, points[i], 40 + i);
            }
            for (unsigned i = 0; i < points.size(); ++i)
                pointer(cancel ? Input::Cancel : Input::Up, Device::Touch, points[i], 40 + i);
            if (a.rebuild)
                layout();
        };
        auto transition = [&] {
            require(a.liquid.reveal && !a.liquid.reveal->previous.draws.empty(), "no workspace animation");
            const auto scale = a.liquid.reveal->previous.scale;
            s().invalidate();
            auto frame = s().paint(scale);
            a.prepare_frame(frame);
            require(!frame.draws.empty() && a.liquid.reveal, "empty first workspace frame");
            const auto start = a.liquid.reveal->start;
            a.update_liquid(start + 112ms);
            frame = s().paint(scale);
            a.prepare_frame(frame);
            const auto h = frame.viewport.h;
            bool upper = false, lower = false;
            for (auto& draw : frame.draws) {
                upper |= draw.clip.y == 0 && std::abs(draw.clip.h - h / 2) < 9;
                lower |= std::abs(draw.clip.y - h / 2) < 9 && std::abs(draw.clip.y + draw.clip.h - h) < 2;
            }
            require(upper && lower, "intermediate frame did not show both workspaces");
            a.update_liquid(start + 250ms);
            require(!a.liquid.reveal && s().dirty(), "workspace transition did not finish");
        };
        const auto bar = a.panels.target(Panel::Commands);
        require(a.panels.control(bar, LiquidEnter).has_value(), "missing enter compact command");
        click(*a.panels.control(bar, LiquidEnter));
        require(a.panels.layout.liquid && !a.liquid.reveal && s().contains(CompactHomeOrb),
                "compact command animation or missing exit");
        a.toggle_top_menu();
        layout();
        click(HomeButton, Device::Touch);
        a.update_liquid(Clock::now() + 200ms);
        require(a.home.visible && s().contains(21005) && a.liquid.handles.empty() && a.liquid.satellites.empty(),
                "compact controls displaced or replaced the Home actions");
        click(21005, Device::Touch);
        require(!a.home.visible && s().contains(CompactHomeOrb) && a.project.current(key),
                "returning from Home did not restore the compact workspace");
        click(CompactHomeOrb);
        require(!a.panels.layout.liquid && !a.liquid.reveal, "orb did not exit immediately");
        swipe(0, 80);
        transition();
        swipe(0, -80);
        require(!a.panels.layout.liquid && !a.hide_panels && !a.liquid.reveal,
                "upward swipe did not restore docked panels");
        swipe(100, 66);
        swipe(0, 112, 2);
        swipe(0, 3, 4, true);
        swipe(0, 10, 3, true);
        swipe(0, -74);
        require(!a.panels.layout.liquid && !a.hide_panels, "invalid swipe changed modes or was handled as tap");
        // Once motion is unambiguous, the OS can end a multi-touch sequence
        // with Cancel instead of Up. A partial gesture must still do nothing.
        a.preferences_.liquid.workspace_swipe = false;
        swipe(0, 105, 4, true);
        require(!a.panels.layout.liquid, "workspace swipe switch ignored");
        a.preferences_.liquid.workspace_swipe = true;
        swipe(0, 9, 4, true);
        require(a.panels.layout.liquid, "iPadOS cancellation swallowed a short coherent four-finger swipe");
        swipe(0, -9, 4, true);
        require(!a.panels.layout.liquid, "four-finger cancellation could not leave the compact workspace");
        swipe(0, 105, 4, true);
        require(a.panels.layout.liquid, "late platform cancellation lost a completed downward swipe");
        swipe(0, -105, 4, true);
        require(!a.panels.layout.liquid, "late platform cancellation lost an upward exit");
        a.preferences_.liquid.reduce_motion = true;
        swipe(4, 80);
        require(a.panels.layout.liquid && !a.liquid.reveal && !a.liquid.menu && a.project.current(key),
                "reduced motion swipe had side effects");
        a.touch_policy(TouchPolicy::Off);
        swipe(0, -96);
        require(a.panels.layout.liquid, "disabled touch switched workspaces");
        a.preferences_.liquid.reduce_motion = reduce;
        a.touch_policy(TouchPolicy::PenOnly);
        a.set_compact(false);
        layout();
    }
    void gesture_tests() {
        stage = "compact gestures";
        a.set_compact(true);
        // Check the pinch factor from a known fit after the workspace switch.
        a.reset_view();
        layout();
        require(!s().contains(Info) && !s().contains(Top) && s().contains(Canvas), "compact chrome");
        stroke(Device::Touch, .5f);
        require(count() == 0, "palm rejection");
        stroke(Device::Pen, .45f, true);
        require(count() == 1 && a.options.tool == Tool::Eraser, "Pencil toggle on stroke end");
        const auto& held = a.cache.at(a.project.active_id());
        require(!held.updates.empty() && a.project.current(held.updated_key),
                "committed stroke lost before worker reply");
        auto ink = held.updates.back().image;
        const auto painted_key = held.updated_key;
        auto frame = s().paint(1);
        require(std::ranges::any_of(frame.draws, [&](auto& d) { return d.image == ink; }),
                "first frame after release exposed the old cache");
        a.pencil_tap();
        layout();
        require(a.options.tool == Tool::Pen, "Pencil returns to pen");
        tap(2);
        const auto after = s().paint();
        require(!a.project.current(painted_key) &&
                    std::ranges::none_of(after.draws, [&](const auto& item) { return item.image == ink; }),
                "undo kept the released stroke overlay");
        require(count() == 0, "two-finger undo");
        tap(3);
        require(count() == 1, "three-finger redo");
        auto before = a.project.key(a.project.active_id());
        pointer(Input::Down, Device::Touch, {460, 420}, 1);
        pointer(Input::Down, Device::Touch, {540, 420}, 2);
        pointer(Input::Move, Device::Touch, {570, 310}, 1);
        pointer(Input::Move, Device::Touch, {570, 470}, 2);
        pointer(Input::Up, Device::Touch, {570, 470}, 2);
        pointer(Input::Up, Device::Touch, {570, 310}, 1);
        require(std::abs(a.angle - 90) < .001 && a.zoom == 2 && a.project.current(before),
                "combined pinch and rotation");
        auto pose = a.pan;
        a.position_paper(s().bounds(Canvas));
        pointer(Input::Down, Device::Touch, {430, 360}, 1);
        pointer(Input::Down, Device::Touch, {630, 360}, 2);
        pointer(Input::Move, Device::Touch, {495, 360}, 1);
        pointer(Input::Move, Device::Touch, {565, 360}, 2);
        pointer(Input::Up, Device::Touch, {495, 360}, 1);
        pointer(Input::Up, Device::Touch, {565, 360}, 2);
        require(a.zoom == 1 && a.angle == 0, "quick pinch to fit");
        pointer(Input::Down, Device::Touch, {495, 360}, 1);
        pointer(Input::Down, Device::Touch, {565, 360}, 2);
        pointer(Input::Move, Device::Touch, {430, 360}, 1);
        pointer(Input::Move, Device::Touch, {630, 360}, 2);
        pointer(Input::Up, Device::Touch, {430, 360}, 1);
        pointer(Input::Up, Device::Touch, {630, 360}, 2);
        require(a.zoom == 2 && std::abs(a.angle - 90) < .001 && pose.x == a.pan.x && pose.y == a.pan.y,
                "restore view after pinch");
        a.reset_view();
        layout();
        a.touch_policy(TouchPolicy::Off);
        tap(2);
        tap(4);
        require(!a.liquid.menu && count() == 1, "touch disabled");
        stroke(Device::Pen, .58f);
        require(count() == 2, "touch lock blocked Pencil");
        a.touch_policy(TouchPolicy::Draw);
        stroke(Device::Touch, .66f);
        require(count() == 3, "finger drawing");
        tap(2);
        require(count() == 2, "tentative finger should not commit a dot");
        a.touch_policy(TouchPolicy::PenOnly);
        tap(4);
        require(a.liquid.menu && s().contains(TopMenu), "four-finger menu");
        click(105);
        click(105);
        require(a.liquid.menu && s().contains(TopMenu) && count() == 0, "menu closed upon undo");
        click(106);
        click(106);
        click(14812);
        require(a.liquid.menu && a.frame == 3, "next drawing from persistent menu");
        click(14811);
        require(a.frame == 0 && count() == 2, "previous drawing");
        image("compact");
        click(110);
        require(!a.liquid.menu, "hide top menu");
    }
    void surface() {
        stage = "continuous droplet surface";
        const ui::Rect walls{0, 0, 1366, 934}, safe = walls.inset(12);
        OrbPlacement ball{{.01f, .01f}, 36};
        DropPose pose;
        auto now = Clock::now();
        pose.advance(now, safe, walls, ball, false);
        require(pose.contour.contains({2, 34}) && pose.contour.contains({32, 2}) && !pose.contour.contains({0, 0}) &&
                    pose.contour.circles[0].radius > ball.radius,
                "corner adhesion and meniscus");
        ball.relative = {.5f, .5f};
        pose.advance(now + 16ms, safe, walls, ball, false);
        require(pose.adhesion.x < 0 && pose.velocity.x > 0, "droplet should relax after release");
        pose.advance(now + 1s, safe, walls, ball, false);
        require(pose.adhesion.x == 0 && pose.adhesion.y == 0 && pose.contour.circles[0].radius == ball.radius,
                "free circle did not recover");
        auto first = ball;
        first.relative = {.9f, .5f};
        pose.advance(now + 2s, safe, walls, first, true);
        auto prior = pose.direction;
        for (unsigned i = 1; i <= 360; ++i) {
            auto a = i * std::numbers::pi_v<float> / 180;
            first.relative = {.5f + .4f * std::cos(a), .5f + .4f * std::sin(a)};
            pose.advance(now + 2s + i * 8ms, safe, walls, first, false);
            require(std::abs(pose.direction - prior) < std::numbers::pi / 2, "satellite heading jumped quadrants");
            prior = pose.direction;
        }
        auto id = this->ball(Panel::Tools);
        auto saved = a.panels.layout.orbs.at(id);
        a.panels.layout.orbs.at(id).relative = {0, 0};
        layout();
        a.update_liquid(Clock::now() + 1s);
        auto widget = a.liquid.handles.at(id);
        const auto b = s().bounds(widget);
        require(s().hit({b.x + 2, b.y + b.h * .5f}) == widget && s().hit({b.x, b.y}) != widget,
                "touch frame must follow flattened surface and rounded corner");
        auto arc = a.liquid.arcs.at(id);
        auto handle_at = [&](float offset) { return a.arc_point(id, offset == 24 ? 0 : 1, .5); };
        require(s().hit(handle_at(24)) == arc && s().hit(handle_at(61)) == arc, "corner pen arcs obscured");
        auto old_width = a.options.pen.width_px;
        pointer(Input::Down, Device::Touch, handle_at(61));
        pointer(Input::Up, Device::Touch, handle_at(61));
        require(std::abs(a.ink_opacity - .5f) < .001 && a.options.pen.width_px == old_width,
                "opacity arc changed size");
        a.ink_opacity = 1;
        layout();
        image("edge");
        a.panels.layout.orbs.at(id) = saved;
        layout();
        a.update_liquid(Clock::now() + 1s);
    }
    void edge_scroll(Id timing) {
        auto& panel = a.panels.layout.panels.at(timing);
        auto grid = s().bounds(*a.panels.control(timing, TimeStart));
        const bool vertical = panel.vertical;
        const auto last = vertical ? P{grid.x + 10, grid.y + grid.h - 1} : P{grid.x + grid.w - 1, grid.y + 8};
        const auto first = vertical ? P{grid.x + 10, grid.y + 24} : P{grid.x + 61, grid.y + 8};
        const auto middle = vertical ? P{grid.x + 10, grid.y + grid.h / 2} : P{grid.x + grid.w / 2, grid.y + 8};
        const auto saved = a.frame;
        ui::Event precise{Input::Pan, Device::Trackpad};
        precise.position = middle;
        precise.wheel = vertical ? P{0, -2.5f} : P{-2.5f, 0};
        const auto prior = double(panel.page) + panel.pan.x;
        require(s().dispatch(precise), "timeline trackpad pan rejected");
        const auto next = double(panel.page) + panel.pan.x;
        require(next > prior && next - prior < 1 && a.frame == saved, "sub-cell motion snapped or changed playhead");
        precise.wheel = vertical ? P{0, 2.5f} : P{2.5f, 0};
        s().dispatch(precise);
        require(std::abs(double(panel.page) + panel.pan.x - prior) < .00001, "trackpad return drift");
        pointer(Input::Down, Device::Pen, middle);
        pointer(Input::Move, Device::Pen, last);
        auto page = panel.page, current = a.frame;
        a.scroll_playhead(Clock::now() + 1s);
        require(panel.page > page && a.frame > current, "playhead parked at far edge did not scroll");
        pointer(Input::Move, Device::Pen, first);
        page = panel.page;
        a.scroll_playhead(Clock::now() + 1s);
        require(panel.page < page, "playhead parked at near edge did not scroll back");
        auto released = a.frame;
        pointer(Input::Up, Device::Pen, first);
        a.scroll_playhead(Clock::now() + 3s);
        require(!a.grid_drag && released == a.frame, "release reverted or kept scrolling the playhead");
        a.seek(0);
        layout();
    }
    void bubbles() {
        stage = "orb expansion";
        auto id = ball(Panel::Tools);
        auto handle = a.liquid.handles.at(id);
        auto down = center(s().bounds(handle));
        pointer(Input::Down, Device::Touch, down);
        a.update_liquid(Clock::now() + 600ms);
        pointer(Input::Up, Device::Touch, down);
        a.animate_picker(Clock::now() + 1s);
        layout();
        require(a.liquid.ring && a.liquid.ring->kind == RingKind::Tool && a.liquid.ring->visible == 5,
                "long press should open tool groups");
        auto& r = *a.liquid.ring;
        require(r.items[0].selected && r.items[0].tool == Tool::Pen && r.items.back().glyph == Glyph::More,
                "tool group roles");
        auto tool = r.bubbles()[0];
        require(distance_to(tool.center, down) > 38, "original tool not popped out");
        image("tools");
        auto press = [&](P pos) {
            pointer(Input::Down, Device::Touch, pos);
            pointer(Input::Up, Device::Touch, pos);
        };
        auto group = std::ranges::find(r.items, Glyph::Width, &RingItem::glyph);
        require(group != r.items.end() && group->choices.size() >= 3 &&
                    std::ranges::none_of(
                        r.items, [](auto& entry) { return entry.tool == Tool::Join || entry.tool == Tool::Smooth; }),
                "line correction must be one first-level group");
        auto subIndex = std::size_t(group - r.items.begin());
        auto corrections = r.bubbles().at(subIndex).center;
        press(corrections);
        require(r.child && r.child->parent_index == subIndex && distance_to(r.child->center, corrections) < 1,
                "subtools did not open from their group");
        a.animate_picker(r.child->started + 90ms);
        image("separating");
        a.animate_picker(Clock::now() + 1s);
        image("corrections");
        require(r.child->items.front().tool == Tool::Width && r.child->items.at(1).tool == Tool::Join &&
                    r.child->items.at(2).tool == Tool::Smooth,
                "line correction subtools");
        press(tool.center);
        require(r.child->closing && r.child->parent_index == subIndex && r.next_child == 0,
                "second branch opened over first");
        a.animate_picker(Clock::now() + 1s);
        a.animate_picker(Clock::now() + 2s);
        require(r.child && r.child->parent_index == 0 && !r.child->items[0].slot.empty(),
                "pen presets on second level");
        image("pens");
        press(tool.center);
        a.animate_picker(Clock::now() + 1s);
        require(!r.child, "parent did not fold its own branch");
        auto held_edge = [&](Ring& row) {
            auto slots = row.bubbles(1, false);
            require(row.items.size() > slots.size(), "test needs more items than slots");
            const auto first = slots.front().index;
            auto at = slots[1].center;
            pointer(Input::Down, Device::Pen, at);
            pointer(Input::Move, Device::Pen, slots[2].center);
            auto lifted = row.bubbles()[2];
            require(row.hovered == slots[2].index && lifted.radius > slots[2].radius &&
                        distance_to(lifted.center, slots[2].center) > 5 && row.first == first,
                    "sliding the pen did not lift the item in place");
            auto tail = slots.back().center;
            pointer(Input::Move, Device::Pen, tail);
            auto now = Clock::now();
            a.animate_picker(now + 170ms);
            require(row.first == first, "a quick tap shifted the picker");
            a.animate_picker(now + 350ms);
            require(row.first == first + 1 && row.hovered == slots.back().index + 1,
                    "stationary tip did not bring in another item");
            a.animate_picker(now + 540ms);
            require(row.first == std::min(first + 2, row.items.size() - row.visible), "edge did not keep advancing");
            image(row.kind == RingKind::Tool ? "slide-tools" : "slide-members");
            auto stop = row.first;
            pointer(Input::Move, Device::Pen, at);
            a.animate_picker(now + 700ms);
            require(row.first == stop && !row.edge, "picker scrolled after returning to an interior slot");
            pointer(Input::Move, Device::Pen, slots.front().center);
            a.animate_picker(now + 1100ms);
            require(row.first + 1 == stop, "opposite edge did not bring previous item back");
        };
        held_edge(r);
        auto here = r.bubbles(1, false)[1];
        auto expected = r.items[here.index].tool;
        pointer(Input::Move, Device::Pen, here.center);
        pointer(Input::Up, Device::Pen, here.center);
        a.animate_picker(Clock::now() + 2s);
        require(expected && !a.liquid.ring && a.options.tool == *expected,
                "slide did not choose the item under the tip");
        a.select_tool(Tool::Pen);
        layout();
        a.show_ring(id, down, RingKind::Tool);
        layout();
        a.animate_picker(Clock::now() + 1s);
        auto& reopened = *a.liquid.ring;
        // More subtools than fit on screen. Give each a distinct action.
        auto& options = reopened.items.front().choices;
        int chosen = -1;
        while (options.size() < 9)
            options.push_back(options.front());
        for (std::size_t i = 0; i < options.size(); ++i)
            options[i].action = [i, &chosen] { chosen = int(i); };
        a.expand_group(0);
        a.animate_picker(Clock::now() + 1s);
        auto& branch = *reopened.child;
        held_edge(branch);
        auto member = branch.bubbles(1, false)[2];
        pointer(Input::Move, Device::Pen, member.center);
        pointer(Input::Up, Device::Pen, member.center);
        a.animate_picker(Clock::now() + 2s);
        require(chosen == int(member.index) && !a.liquid.ring, "subtool did not follow the pen");
        layout();
        a.show_ring(id, down, RingKind::Tool);
        layout();
        a.animate_picker(Clock::now() + 1s);
        auto& root = *a.liquid.ring;
        a.set_picker_focus(float(root.items.size() - 1), true);
        auto others = root.bubbles().back().center;
        pointer(Input::Down, Device::Touch, others);
        pointer(Input::Up, Device::Touch, others);
        require(a.liquid.ring && a.liquid.ring->closing, "expected fusion transition");
        a.update_liquid(Clock::now() + 1s);
        layout();
        require(a.liquid.ring && a.liquid.ring->kind == RingKind::Orb, "others opens parent menu");
        a.animate_picker(Clock::now() + 1s);
        auto back = a.liquid.ring->bubbles()[0].center;
        pointer(Input::Down, Device::Touch, back);
        pointer(Input::Up, Device::Touch, back);
        a.update_liquid(Clock::now() + 1s);
        layout();
        require(a.liquid.ring && a.liquid.ring->kind == RingKind::Tool, "return from root to tool group");
        a.animate_picker(Clock::now() + 1s);
        pointer(Input::Down, Device::Touch, down);
        pointer(Input::Up, Device::Touch, down);
        a.update_liquid(Clock::now() + 1s);
        layout();
        require(!a.liquid.ring, "collapse orb");
        a.pencil_tap();
        layout();
        const auto color = a.ink_colors[0];
        a.toggle_favorite();
        require(Preferences::read(a.opts.settings).liquid.favorites == std::vector{color}, "favorite color");
        a.toggle_favorite();
        require(Preferences::read(a.opts.settings).liquid.favorites.empty(), "remove favorite color");
        const auto home = a.panels.layout.orbs.at(id).relative;
        const auto stationary = s().bounds(a.liquid.handles.at(id));
        auto timing = ball(Panel::Timing);
        auto pos = center(s().bounds(a.liquid.handles.at(timing)));
        pointer(Input::Down, Device::Touch, pos);
        pointer(Input::Move, Device::Touch, {65, 335});
        pointer(Input::Up, Device::Touch, {65, 335});
        layout();
        require(a.panels.layout.orbs.at(timing).open && a.panels.layout.panels.at(timing).vertical, "side timeline");
        a.update_liquid(Clock::now() + 1s);
        const auto strip = s().bounds(a.liquid.panel_frames.at(timing));
        auto after = s().bounds(a.liquid.handles.at(id));
        require(strip.x == a.liquid.safe.x && after.clipped(strip).empty() &&
                    a.panels.layout.orbs.at(id).relative == home,
                "edge strip obscured a tool or changed its saved anchor");
        if (!stationary.clipped(strip).empty())
            require(after.x > stationary.x, "edge panel did not displace an overlapping orb");
        auto control = [&](Id local) {
            auto button = a.panels.control(timing, local);
            require(button && s().contains(*button), "side timeline lost its view or zoom controls");
            require(s().hit(center(s().bounds(*button))) == *button, "side timeline control covered");
            return *button;
        };
        control(20740);
        control(20741);
        auto toggle = control(20742);
        click(toggle);
        require(a.panels.layout.panels.at(timing).play_visible, "side timeline scope did not turn on");
        click(control(20742));
        require(!a.panels.layout.panels.at(timing).play_visible, "side timeline scope did not turn off");
        image("side-timeline");
        auto grid = s().bounds(TimeStart);
        auto cell = P{grid.x + 70, grid.y + grid.h * .8f};
        if (s().hit(cell) != TimeStart)
            std::cerr << "grid hit " << s().hit(cell) << " at " << cell.x << "," << cell.y << " in " << grid.w << "x"
                      << grid.h << "\n";
        require(s().hit(cell) == TimeStart, "timeline grid covered after displacement");
        pointer(Input::Down, Device::Touch, cell);
        pointer(Input::Move, Device::Touch, {cell.x, cell.y - 130});
        pointer(Input::Up, Device::Touch, {cell.x, cell.y - 130});
        require(a.panels.layout.panels.at(timing).page > 0, "drag timeline cells to pan");
        edge_scroll(timing);
        auto old = center(s().bounds(a.liquid.handles.at(timing)));
        pointer(Input::Down, Device::Touch, old);
        pointer(Input::Move, Device::Touch, {550, 72});
        pointer(Input::Up, Device::Touch, {550, 72});
        layout();
        require(!a.panels.layout.panels.at(timing).vertical, "top timeline");
        edge_scroll(timing);
        a.orb_action(timing);
        layout();
        a.update_liquid(Clock::now() + 1s);
        require(s().bounds(a.liquid.handles.at(id)) == stationary,
                "closing timeline did not restore the original anchor");
    }
    static float distance_to(P x, P y) { return std::hypot(x.x - y.x, x.y - y.y); }
    void cue_edits() {
        stage = "Xsheet dialogue, direction and motion";
        auto& sheet = *a.project.sheet();
        a.focus_cell({animation, 0, 12});
        layout();
        auto& d = a.xview;
        require(a.dispatch_shortcut("STUDIO_CUES"), "cue shortcut");
        layout();
        require(d.cue && s().contains(15416), "cue input unavailable");
        s().set_text(15416, "ACROSS7||NEXT");
        s().get(15416).on_event(s(), 15416, ui::Event{Input::Change});
        click(15422);
        layout();
        require(!d.cue && sheet.data().voice.at(12)[0] == 'A' && sheet.data().voice.at(13)[0] == '7' &&
                    !sheet.data().voice.at(14)[0] && sheet.data().voice.at(15)[0] == 'N',
                "voice split or held cell");
        a.sheet_history(false);
        require(!sheet.data().voice.at(12)[0] && !sheet.data().voice.at(15)[0], "split voice undo");
        a.sheet_history(true);
        a.focus_cell({animation, 0, 11});
        a.show_cue();
        layout();
        d.cue->text = "NEXT|TAKE";
        a.edit_cue();
        layout();
        require(d.cue && d.cue->overwrite && sheet.data().voice[12][0] == 'A',
                "overrun must ask before replacing later cells");
        click(15421);
        a.focus_cell({animation, 0, 12});
        a.focus_cell({animation, 0, 18}, true);
        a.show_cue(CuePage::Camera);
        layout();
        d.cue->text = "PAN";
        a.edit_cue();
        layout();
        require(!d.cue && sheet.typed_objects().motion.size() == 1, "add camera motion");
        auto& m = sheet.typed_objects().motion.front();
        require(m.common.frame0 == 12 && m.common.frame1 == 18 && m.common.field6 == 16 &&
                    std::get<ScoreTextAttributes>(m.attributes).text == ascii("PAN"),
                "wrong camera lane, text or selected range");
        a.show_cue(CuePage::Camera);
        layout();
        require(d.cue->index == 0 && d.cue->text == "PAN", "click existing motion");
        click(15420);
        layout();
        require(sheet.typed_objects().motion.empty(), "remove camera motion");
        a.sheet_history(false);
        a.show_cue(CuePage::Direction);
        layout();
        d.cue->text = "B.G.";
        a.edit_cue();
        require(sheet.data().direction == ascii("B.G."), "direction saved in wrong lane");
        a.show_cue(CuePage::Audio);
        layout();
        require(s().contains(15415), "audio lane cannot open media");
        click(15421);
        layout();
        image("voice-and-cues");
        a.sheet_history(false);
        a.sheet_history(false);
        a.sheet_history(false);
        require(sheet.typed_objects().motion.empty() && !sheet.data().voice.at(12)[0], "sheet cue undo scope");
    }
    void xsheet() {
        stage = "main Xsheet";
        tap(4);
        click(14813);
        require(a.xview.open && s().contains(SheetGrid) && !s().contains(Canvas), "sheet in canvas");
        click(110);
        cue_edits();
        layout();
        {
            auto grid = s().bounds(SheetGrid);
            P begin{grid.x + grid.w * .4f, grid.y + grid.h * .7f};
            P end{begin.x, begin.y - 120};
            const auto first = a.xview.first_frame;
            pointer(Input::Down, Device::Touch, begin);
            pointer(Input::Move, Device::Touch, end);
            s().tick(Clock::now() + std::chrono::seconds(1));
            require(a.xview.drag && a.xview.drag->moved && !s().popup(), "sheet drag lost to hold");
            pointer(Input::Up, Device::Touch, end);
            require(!a.xview.drag && !s().contacts_active() && a.xview.first_frame > first,
                    "sheet did not release a touch scroll");
            a.xview.first_frame = first;
            layout();
        }
        image("xsheet");
        a.focus_cell({animation, 1, 3});
        layout();
        key(Key('7'));
        key(Key::Return);
        auto& sheet = *a.project.sheet();
        auto label = [&](int t, int f) {
            return held_label(sheet.data(), animation, t, f, a.project.encoding()).value_or("");
        };
        require(a.track == 1 && a.frame == 5 && label(1, 4) == "7", "number input advances by two");
        tap(2);
        require(label(1, 4).empty(), "sheet history contact");
        tap(3);
        require(label(1, 4) == "7", "sheet redo contact");
        a.focus_cell({animation, 1, 8});
        key(Key::Down, ui::Shift);
        require(a.xview.anchor.frame == 8 && a.xview.cursor.frame == 9, "range extension");
        a.sheet_fill(FillMode::Sequence);
        layout();
        auto& x = a.xview;
        x.fields = {"9", "26", "5", "1", "3", "2", "2"};
        a.apply_fill();
        layout();
        for (int i = 0; i < 18; ++i)
            require(label(1, 8 + i) == std::to_string(5 - (i / 3 % 3) * 2), "descending triplets");
        a.sheet_history(false);
        require(label(1, 8) == "7" && label(1, 25) == "7", "one undo for sequence");
        a.sheet_history(true);
        a.focus_cell({animation, 1, 8});
        a.focus_cell({animation, 1, 16}, true);
        a.sheet_clipboard("EDIT_COPY");
        a.focus_cell({animation, 2, 16});
        a.sheet_clipboard("EDIT_PASTE");
        require(label(2, 16) == "5" && label(2, 23) == "1", "copy rectangular strip");
        a.sheet_fill(FillMode::Repeat);
        a.apply_fill();
        require(label(2, 25) == "5" && label(2, 33) == "1", "repeat range");
        a.focus_cell({keybank, 0, 0});
        x.entry = "1";
        a.edit_cells(Mark::Drawing);
        a.sheet_fill(FillMode::Inbetweens);
        x.fields = {"3", "2", "2", "", "2"};
        a.apply_fill();
        require(sheet.data().primary_layers[0].cells[2].marker == 2 &&
                    sheet.data().primary_layers[0].cells[4].marker == 2,
                "inbetween placement");
        auto old = sheet.data().derived_layers;
        a.focus_cell({keybank, 0, 0});
        a.focus_cell({keybank, 0, 7}, true);
        a.sheet_fill(FillMode::Transfer);
        a.apply_fill();
        require(x.overwrite && sheet.data().derived_layers == old, "transfer needs confirmation on conflicts");
        a.apply_fill();
        layout();
        require(label(0, 0) == "1" && label(0, 2) == "2" && label(0, 4) == "3" && label(0, 6) == "4",
                "transferred numbers");
        require(sheet.data().derived_layers.at(1) == old.at(1) && label(0, 9) == "4", "isolated transfer range");
        a.sheet_history(false);
        require(sheet.data().derived_layers == old, "undo transfer");
        a.focus_cell({animation, 0, 3});
        layout();
        a.toggle_sheet();
        layout();
        require(a.project.active().number == "2" && !a.project.blank() && !a.xview.open, "return to selected drawing");
        a.step(-1);
        require(count() == 2, "sheet changes touched drawing history");
        a.set_compact(false);
        a.toggle_sheet();
        layout();
        auto before = a.project.key(a.project.active_id());
        auto commands = a.panels.layout.first(Panel::Commands);
        require(commands && s().contains(SheetGrid), "desktop Xsheet in the main viewport");
        auto wide_view = s().viewport();
        s().resize(850, 640);
        layout();
        require(s().contains(15037), "narrow Xsheet hides advanced commands");
        auto& menu = s().get(15037);
        auto item = std::ranges::find(menu.items, tr("xsheet.make"));
        require(item != menu.items.end(), "no way to create cels in a narrow workspace");
        auto selected = std::size_t(item - menu.items.begin());
        click(15037, Device::Mouse);
        for (std::size_t i = 0; i < selected; ++i)
            key(Key::Down);
        key(Key::Return);
        require(a.xview.dialog && a.xview.operation == FillMode::Drawings, "Xsheet overflow routing");
        click(15310, Device::Mouse);
        s().resize(wide_view.w, wide_view.h);
        layout();
        auto redo = sheet.content_revision();
        click(*a.panels.control(commands, 105), Device::Mouse);
        require(sheet.content_revision() != redo && a.project.current(before), "desktop toolbar undid ink from Xsheet");
        click(*a.panels.control(commands, 106), Device::Mouse);
        require(sheet.content_revision() == redo && a.project.current(before), "desktop toolbar lost sheet redo");
        a.toggle_sheet();
        layout();
    }
    void wait_for_drawings() {
        while (!a.requested.empty()) {
            a.update_previews();
            std::this_thread::yield();
        }
    }
    void wait_motion() {
        while (a.motion && (a.clip.frames.empty() || !a.playing_picture)) {
            a.motion_tick();
            a.media_tick();
            std::this_thread::yield();
        }
        if (a.rebuild)
            layout();
        if (!a.motion || a.motion_keys.empty())
            throw std::runtime_error("Empty motion preview: " + a.status);
    }
    void present_exposure(std::size_t frame) {
        a.playing = false;
        a.motion_seek(frame);
        while (a.motion && a.visible_motion_frame != frame) {
            a.motion_tick();
            a.media_tick();
            std::this_thread::yield();
        }
        require(a.motion, "could not present exposure from cache");
        s().invalidate();
        (void)s().paint(1);
        a.frame_presented();
        require(a.displayed_exposure == frame, "submitted frame lost its exposure number");
    }
    void onion_registrations() {
        stage = "custom onion registration";
        const auto timing = a.panels.layout.first(Panel::Timing);
        const auto old = a.onion_steps;
        auto open = [&](bool before) {
            auto id = a.panels.control(timing, before ? 892 : 893);
            require(id && s().contains(*id), "missing timeline onion registration");
            click(*id, Device::Mouse);
            require(s().focused() == 896 && a.onion_side == (before ? -1 : 1), "onion number field focus");
        };
        open(true);
        s().set_text(896, "10");
        key(Key::Return);
        require(a.onion_steps.contains(-10) && !a.timing_options, "Enter did not register previous onion");
        open(false);
        s().set_text(896, "20");
        click(897, Device::Mouse);
        require(a.onion_steps.contains(20) && a.onion_steps.contains(-10), "second side replaced first onion");
        for (auto n : {11, 12}) {
            open(true);
            s().set_text(896, std::to_string(n));
            click(897);
        }
        open(true);
        s().set_text(896, "17");
        click(897);
        require(!a.onion_steps.contains(-17) && s().get(898).text == tr("onion.full"), "extra onion count ignored");
        a.preferences_.extra_onions = 4;
        click(897);
        require(a.onion_steps.contains(-17), "extra onion limit could not be raised");
        auto settings = tmp / "onions.json";
        a.preferences_.save(settings);
        auto read = Preferences::read(settings);
        require(read.extra_onions == 4 && read.onion_steps == a.onion_steps, "onion settings round trip");
        open(true);
        image("onion-register");
        key(Key::Escape);
        a.onion_steps = old;
        a.preferences_.extra_onions = 3;
        a.composition.clear();
        layout();
    }
    void film_drop() {
        stage = "drag film to split light table, canvas and timeline";
        auto p = cut();
        p.activate(p.drawings()[1].id);
        const VectorBrushStrokeSample arc[]{
            {{25, 113}, .2}, {{56, 64}, .8}, {{85, 106}, 1.}, {{111, 57}, .6}, {{140, 124}, .2}};
        StylosPenSettings pen;
        pen.width_px = 8;
        pen.sampling = false;
        require(p.stroke(p.key(p.active_id()), pen, 0xffff000000000000ull, arc), "reference stroke");
        auto original = p.add_drawing(keybank, 0, 0, "12", true);
        p.seek(animation, 0, 0);
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(std::move(p));
        layout();
        wait_for_drawings();
        auto& desktop = a.panels.layout;
        auto film = desktop.first(Panel::Filmstrip), timeline = desktop.first(Panel::Timing);
        auto light = desktop.make(Panel::LightTable);
        desktop.dock.float_view(light, {37, 72, 348, 480});
        layout();
        const auto id = [&](Id view, Id local) { return a.panels.control(view, local).value(); };
        auto owner = a.project.active_id();
        auto first = a.project.active().document;
        auto second = a.project.drawings()[1].id, third = a.project.drawings()[2].id;
        auto drag = [&](unsigned index, P to, App::FilmDrop::Target expected, Device device = Device::Mouse,
                        bool cancel = false) {
            auto strip = id(film, ThumbStart);
            auto r = s().bounds(strip);
            P from{r.x + 66 + 94 * index + 30, r.y + 20};
            require(s().hit(from) == strip, "film source hit");
            pointer(Input::Down, device, from);
            pointer(Input::Move, device, to);
            require(a.film_drop && a.film_drop->target == expected &&
                        a.film_drop->drawing == a.project.drawings()[index].id,
                    "wrong film drop preview");
            if (cancel) {
                s().cancel_capture();
                layout();
                require(!a.film_drop, "drop did not cancel");
                return;
            }
            pointer(Input::Up, device, to);
            layout();
            wait_for_drawings();
            require(!a.film_drop && !s().captured(), "stale film capture");
        };
        using enum App::FilmDrop::Target;
        drag(1, center(s().bounds(id(light, 18460))), LocalLight);
        drag(2, center(s().bounds(id(light, 18461))), SharedLight, Device::Pen);
        const auto local = ReferenceScope::Drawing, shared = ReferenceScope::Shared;
        auto scoped = [&](auto scope, DrawingId ref) {
            auto list = a.project.references(scope);
            return std::ranges::find(list, ref, &Reference::id) != list.end();
        };
        require(a.project.active_id() == owner && scoped(local, second) && scoped(shared, third) &&
                    !scoped(local, third),
                "local and shared references leaked");
        click(id(light, 18457));
        require(a.project.following() && scoped(local, original) && !scoped(shared, original),
                "tracked original landed in shared table");
        a.menu_action("STUDIO_TRACK_ORIGINAL");
        layout();
        require(!a.project.following() && !scoped(local, original) && scoped(local, second) && scoped(shared, third),
                "turning off key tracking removed a manual reference");
        click(id(light, 18472));
        layout();
        auto manualKey = a.project.reference_info(original, local);
        require(manualKey && !manualKey->tracked && !a.project.following() && !scoped(shared, original),
                "one-time key command enabled tracking or leaked to another scope");
        a.project.unreference(original, local);
        click(id(light, 18457));
        layout();
        require(a.project.following() && a.project.reference_info(original, local)->tracked,
                "follow original did not start again");
        stage = "light-table selection, direct opacity and registration settings";
        a.choose_reference(*a.project.reference_info(second, local));
        layout();
        click(id(light, 20405));
        require(!a.panels.control(light, 20407) && s().contains(id(light, 20403)),
                "fold should leave opacity controls");
        click(id(light, 20405));
        auto adjust = [&](int delta) {
            auto start = center(s().bounds(id(light, 20403)));
            pointer(Input::Down, Device::Pen, start);
            pointer(Input::Move, Device::Pen, {start.x + delta, start.y});
            pointer(Input::Up, Device::Pen, {start.x + delta, start.y});
            layout();
        };
        adjust(20);
        require(a.project.reference_info(second, local)->opacity == 60 && a.project.table_opacity() == 100,
                "row opacity scrub");
        click(id(light, 20402));
        adjust(-50);
        click(id(light, 20404));
        require(a.project.table_opacity() == 50 && a.project.reference_info(second, local)->opacity == 60 &&
                    s().get(id(light, 20406)).value == 50,
                "overall opacity changed reference value");
        wait_for_drawings();
        auto layers = a.references();
        auto source = std::ranges::find_if(layers, [&](auto& ref) { return ref.owner.id == second; });
        require(source != layers.end() && source->options.effective_opacity_percent == 30,
                "row and set opacity product");
        stage = "per-reference light table tint";
        const auto saved_ink = a.options.color;
        const auto original_light = a.project.reference_info(second, local).value();
        const auto untouched = a.project.reference_info(third, shared);
        auto change_tint = [&](std::string_view text) {
            s().set_text(15610, std::string(text));
            auto notify = s().get(15610).on_event;
            notify(s(), 15610, ui::Event{Input::Change});
        };
        auto rendered_tint = [&](PreviewReferenceMode mode, Pixel expected) {
            auto refs = a.references();
            auto view = std::ranges::find_if(refs, [&](auto& r) { return r.owner.id == second; });
            require(view != refs.end() && view->options.monotone_color == expected && view->options.mode == mode &&
                        view->options.effective_opacity_percent == 30,
                    "light preview did not follow the selected tint and opacity");
        };
        auto composited = [&] {
            auto refs = a.references();
            auto at = std::ranges::find_if(refs, [&](auto& r) { return r.owner.id == second; });
            require(at != refs.end(), "lost light table image");
            std::vector<PreviewPixel> dst(std::size_t(at->width) * at->height);
            layer_references(dst, {0, 0, at->width, at->height}, std::span(&*at, 1));
            return dst;
        };
        const auto baseline = composited();
        click(id(light, 20425), Device::Pen);
        require(a.cut.page == CutPage::LightTint, "missing light tint picker");
        change_tint("#127FDB");
        rendered_tint(PreviewReferenceMode::Monotone, Pixel::rgba8(18, 127, 219));
        require(composited() != baseline, "tinted preview left pixels unchanged");
        require(a.project.reference_info(second, local) == original_light, "preview wrote project metadata");
        click(15607);
        require(composited() == baseline, "cancel did not restore original pixels");
        require(a.project.reference_info(second, local) == original_light && a.options.color == saved_ink,
                "cancel changed the reference or drawing ink");
        click(id(light, 20425));
        click(15662);
        change_tint("xy");
        require(!s().get(15608).enabled, "invalid tint accepted");
        change_tint("#4CD079");
        require(s().get(15608).enabled, "tint did not recover from bad input");
        rendered_tint(PreviewReferenceMode::Halftone, Pixel::rgba8(76, 208, 121));
        image("light-color");
        click(15608);
        auto saved_color = original_light;
        saved_color.mode = PreviewReferenceMode::Halftone;
        saved_color.tint = 0x4cd079;
        require(a.project.reference_info(second, local) == saved_color && a.options.color == saved_ink &&
                    a.project.reference_info(third, shared) == untouched,
                "reference tint changed another row");
        for (auto mode : {0, 1, 2}) {
            auto select = id(light, 20417);
            s().set_value(select, mode);
            auto handle = s().get(select).on_event;
            handle(s(), select, ui::Event{Input::Change});
            layout();
            require(a.selected_reference()->tint == saved_color.tint, "switching modes reset the reference tint");
            rendered_tint(PreviewReferenceMode(mode), Pixel::rgba8(76, 208, 121));
        }
        image("light-swatch");
        click(id(light, 20404));
        click(id(light, 20401));
        click(id(light, 20415));
        click(id(light, 20416));
        require(a.project.reference_info(second)->flip_x && a.project.reference_info(second)->flip_y && !a.flip_x &&
                    !a.flip_y,
                "reference flip affected active canvas");
        click(id(light, 20414));
        require(!a.project.reference_info(second)->flip_x && !a.project.reference_info(second)->flip_y,
                "reference reset");
        click(id(light, 20411));
        require(a.project.active_id() == owner && a.selected_reference()->id == third &&
                    a.selected_reference()->opacity == 60,
                "next cel changed the working drawing or reset opacity");
        click(id(light, 20410));
        require(a.selected_reference()->id == second, "previous cel");
        click(id(light, 20409));
        image("light-preferences");
        click(20520);
        click(20531);
        click(SettingsDiscard);
        require(!a.preferences_.table.clear && !a.light_editor, "cancel changed light settings");
        click(id(light, 20409));
        click(20523);
        click(20532);
        require(a.preferences_.table.quality && Preferences::read(a.opts.settings).table.quality,
                "persist light settings");
        click(id(light, 20409));
        click(20523);
        click(20532);
        a.project.table_opacity(100);
        layout();
        image("split-light");
        auto page = s().bounds(Canvas);
        auto front = P{page.x + page.w * .6f, page.y + page.h * .92f};
        drag(1, front, CanvasView);
        require(a.project.active_id() == owner && scoped(local, second) && scoped(shared, third) &&
                    first == a.project.drawing(owner).document,
                "canvas drop switched the active drawing");
        drag(0, center(page), CanvasView, Device::Touch);
        require(a.project.active_id() == owner && scoped(local, second) && scoped(local, original) &&
                    !scoped(local, owner),
                "canvas drop registered the active cel");
        auto time = s().bounds(id(timeline, TimeStart));
        auto before = a.project.sheet()->data();
        auto& state = desktop.panels.at(timeline);
        state.manual_page = true;
        state.pan.x = .4f;
        state.page = 5;
        layout();
        time = s().bounds(id(timeline, TimeStart));
        auto at = P{time.x + 60 + 36, time.y + 32};
        drag(2, at, TimelineCell, Device::Mouse, true);
        require(a.project.sheet()->data() == before, "cancelled timeline drop wrote a number");
        drag(2, at, TimelineCell);
        require(a.frame == 6 && a.project.active_id() == third, "fractional timeline drop position");
        drag(1, at, TimelineCell);
        require(a.project.active_id() == second && a.project.resolve(animation, 0, 6) == second,
                "timeline did not take selected number");
        a.sheet_history(false);
        require(a.project.sheet()->data().derived_layers == before.derived_layers, "timeline drop undo failed");
        a.seek(0);
        layout();
        auto selected = *a.project.reference_info(second, local);
        selected.pose = {.75, .125, 10, -14};
        selected.flip_x = true;
        a.project.configure_reference(selected);
        a.project.table_opacity(53);
        auto path = tmp / "light-recovery.msgpack";
        auto saved = SessionArchive::save(a.project, {}, path, false).get();
        require(saved.published, "failed to checkpoint light tables");
        auto loaded = SessionArchive::read(path);
        auto& project = loaded.project;
        project.seek(animation, 0, 0);
        require(project.references(local).size() == 2 && project.references(shared).size() == 1 &&
                    project.references(local).front().id == project.drawings()[1].id,
                "lost scoped light references on recovery");
        require(project.table_opacity() == 53 && project.references(local).front().pose == selected.pose &&
                    project.references(local).front().flip_x && project.references(local).front().tint == 0x4cd079 &&
                    project.references(local).front().mode == PreviewReferenceMode::Halftone,
                "lost light-table transforms or tint");
        a.remove_light(true);
        layout();
        a.keys = InputProfile::read({}, a.options);
        a.preferences_.table.neighbors = 2;
        key(Key::F9);
        require(scoped(local, second) && scoped(local, third) && a.project.reference_info(second)->opacity == 40 &&
                    a.project.reference_info(third)->opacity == 30,
                "register previous/next using F9");
        a.preferences_.table.neighbors = 1;
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void film_tracks() {
        stage = "scroll filmstrip rows";
        CutSpec spec;
        spec.tracks = 2;
        spec.width = 120;
        spec.height = 80;
        spec.drawings = 10;
        auto fixture = Project::create_cut(spec);
        for (int i = 0; i < 10; ++i)
            fixture.add_drawing(animation, 1, i, std::to_string(i + 1), true);
        fixture.add_drawing(keybank, 1, 0, "P1", true);
        fixture.seek(animation, 0, 0);
        a.load(std::move(fixture));
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto& l = a.panels.layout;
        auto film = l.first(Panel::Filmstrip);
        l.dock.float_view(film, {300, 260, 452, 226});
        layout();
        auto first = a.project.active_id();
        auto& state = l.panels.at(film);
        require(state.visible_tracks == 2, "two film rows");
        auto range = s().bounds(a.panels.control(film, ThumbStart).value());
        ui::Event scroll{Input::Wheel, Device::Mouse};
        scroll.position = {range.x + 113, range.y + 26};
        scroll.wheel.x = 1;
        s().dispatch(scroll);
        require(state.film_offsets.at("D/A") == 1, "right wheel did not scroll the filmstrip to the next cel");
        scroll.type = Input::Pan;
        scroll.device = Device::Trackpad;
        scroll.wheel.x = 94;
        s().dispatch(scroll);
        require(state.film_offsets.at("D/A") == 0, "rightward content pan did not return to the previous cel");
        auto drag = [&](int row) {
            const float y = range.y + (row + 1) * range.h / 2 - 7;
            pointer(Input::Down, Device::Mouse, {range.x + 75, y});
            pointer(Input::Move, Device::Mouse, {range.x + range.w - 6, y});
            pointer(Input::Up, Device::Mouse, {range.x + range.w - 6, y});
        };
        drag(0);
        auto x = state.film_offsets.at("D/A");
        require(x > 0 && state.film_offsets.at("D/B") == 0 && a.frame == 0 && a.project.active_id() == first,
                "film slider moved the playhead or another row");
        drag(1);
        require(state.film_offsets.at("D/A") == x && state.film_offsets.at("D/B") > 0 && a.frame == 0 &&
                    a.project.active_id() == first,
                "second film slider changed first row or drawing");
        click(*a.panels.control(film, 18621));
        require(state.film_category == "key" && state.visible_tracks == 1 && a.project.active_id() == first,
                "switching film bank selected a drawing");
        click(*a.panels.control(film, 18622));
        require(state.film_category == "inbetween" && state.film_offsets.at("D/A") == x &&
                    a.project.active_id() == first,
                "returning to film bank reset its slider");
        image("film-tracks");
        auto check_arrow = [&](Id local, Glyph expected) {
            auto id = a.panels.control(film, local).value();
            auto b = s().bounds(id);
            ui::Frame actual, reference;
            ui::Painter p(actual, b), q(reference, b);
            s().get(id).paint(p, b);
            glyph(q, b, expected, ui::Color::rgb(0xffffff), 18);
            require(!actual.draws.empty() && !reference.draws.empty() &&
                        actual.draws.front().image->rgba == reference.draws.front().image->rgba,
                    "wrong film navigation glyph");
        };
        check_arrow(201, Glyph::Back);
        check_arrow(202, Glyph::Forward);
        // A trailing offset is clamped when more films fit after rotation.
        state.film_offsets["D/A"] = x * .5;
        click(a.panels.control(film, PanelOrientation).value());
        require(state.vertical && a.project.active_id() == first && state.film_offsets.at("D/A") == x * .5,
                "rotating a floating filmstrip changed the drawing or its lane");
        check_arrow(201, Glyph::Up);
        check_arrow(202, Glyph::Down);
        auto up = s().bounds(*a.panels.control(film, 201)), down = s().bounds(*a.panels.control(film, 202));
        require(up.y < down.y && up.x == down.x, "vertical filmstrip controls not aligned");
        click(*a.panels.control(film, 202));
        require(a.project.active_id() != first, "down did not advance a film");
        click(*a.panels.control(film, 201));
        require(a.project.active_id() == first, "up did not return to the original film");
        image("vertical-filmstrip", 2);
        click(*a.panels.control(film, PanelOrientation));
        require(!state.vertical && l.dock.stack(film) == l.dock.state().floats.back().root,
                "rotating filmstrip redocked it");
        for (auto type : {Panel::Filmstrip, Panel::Timing}) {
            a.show_popup_panel(type);
            layout();
            const auto popup = a.popup_view;
            require(popup && s().contains(Dlg), "popup did not open");
            click(*a.panels.control(popup, PanelOrientation));
            require(l.panels.at(popup).vertical && s().bounds(Dlg).h > s().bounds(Dlg).w &&
                        a.project.active_id() == first,
                    "popup orientation lost current drawing or window");
            click(966);
        }
    }
    void line_batch() {
        stage = "batch thickness, fixed line colors and per-drawing history";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto fixture = cut();
        const std::array<VectorBrushStrokeSample, 3> shape{{{{10, 30}, 1}, {{120, 130}, 1}, {{210, 80}, 1}}};
        for (auto& film : fixture.drawings()) {
            fixture.activate(film.id);
            require(fixture.stroke(fixture.key(film.id), {}, pack_ink(0), shape), "line fixture stroke");
        }
        set_exposure(*fixture.sheet(), animation, 0, 13, {Mark::Drawing, "1"}, fixture.encoding());
        fixture.seek(animation, 0, 0);
        fixture.drawings()[2].document->data.active_plane()->common.flags[0] = 1;
        a.load(std::move(fixture));
        layout();
        wait_for_drawings();
        auto line = [&](unsigned i) {
            auto& d = a.project.drawings()[i].document->data;
            const auto& owner = d.layers.at(d.current_layer);
            return brush::drawing_strokes(owner, owner.current_plane).at(0);
        };
        auto editable = a.project.drawings();
        auto first = editable.front().id;
        const auto before = line(0);
        a.menu_action("STUDIO_BATCH_LINES");
        layout();
        auto id = a.panels.layout.first(Panel::Batch);
        require(id && a.panels.control(id, 23905) && a.panels.control(id, 23909), "line batch controls");
        require(!a.batch.lines.width && !a.panels.control(id, 23940), "visibility must be opt-in");
        click(*a.panels.control(id, 23916));
        require(a.batch.lines.visibility && a.panels.control(id, 23940) && a.panels.control(id, 23942),
                "plane visibility switches missing");
        click(*a.panels.control(id, 23941));
        click(*a.panels.control(id, 23943));
        require(!a.batch.lines.show && a.batch.lines.except, "hide non-matching planes");
        image("batch-plane-visibility");
        auto& active = *a.project.active().document;
        auto& planes = active.data.layers.front().planes;
        const auto ref = std::size_t(std::ranges::find(planes, 0x21220001u, &Plane::family) - planes.begin());
        require(ref < planes.size() && planes[ref].common.flags[1], "trace visibility fixture");
        auto shown = [&] { return active.data.layers.front().planes[ref].common.flags[1]; };
        auto run_visibility = [&] {
            a.batch_start();
            require(a.batch.job.valid(), "visibility-only preview did not start");
            a.batch.job.wait();
            a.poll_batch();
            require(a.batch.ready && a.batch.ready->edits.size() == 1 && a.batch.ready->planes,
                    "visibility preview omitted selected cel");
            a.batch_apply();
            layout();
        };
        run_visibility();
        require(!shown() && active.data.active_plane()->common.flags[1] && line(0) == before,
                "except affected main visibility or ink");
        require(a.command(RETAS_UNDO) == RETAS_OK && shown() && a.command(RETAS_REDO) == RETAS_OK && !shown(),
                "visibility batch was not reversible");
        click(*a.panels.control(id, 23940));
        run_visibility();
        require(shown() && line(0) == before, "show skipped a hidden trace plane");
        click(*a.panels.control(id, 23942));
        click(*a.panels.control(id, 23941));
        run_visibility();
        require(shown() && !active.data.active_plane()->common.flags[1], "targeted visibility changed its complement");
        click(*a.panels.control(id, 23940));
        run_visibility();
        require(active.data.active_plane()->common.flags[1] && line(0) == before, "restore hidden main plane");
        click(*a.panels.control(id, 23916));
        click(*a.panels.control(id, 23905));
        a.timeline_selection = {{0, 0}, {0, 1}, {0, 3}, {0, 6}, {0, 13}};
        a.batch.scope = 1;
        a.batch.lines.type = LineBatch::Thickness::Scale;
        a.batch.lines.value = "150";
        a.batch.lines.target = LineBatch::Target::Main;
        a.batch.lines.color = true;
        a.batch.lines.destination = "#3D4A92";
        layout();
        image("batch-lines");
        auto run = [&] {
            a.batch_start();
            require(a.batch.job.valid(), "line batch did not start");
            a.batch.job.wait();
            a.poll_batch();
            if (!a.batch.ready)
                throw std::runtime_error("line batch: " + a.batch.notice);
            layout();
        };
        run();
        require(a.batch.ready->edits.size() == 2 && a.batch.ready->skipped == 1 && line(0) == before &&
                    line(1) == before,
                "preview mutated ink, included locked plane or counted holds twice");
        a.batch_apply();
        layout();
        auto edited = line(0);
        require(edited.color == pack_ink(0x3d4a92) && line(1) == edited && line(2) == before && line(3) == before &&
                    std::bit_cast<float>(edited.half_width_bits) == std::bit_cast<float>(before.half_width_bits) * 1.5f,
                "batch did not edit precisely the selected unlocked lines");
        require(a.project.active_id() == first && a.command(RETAS_UNDO) == RETAS_OK && line(0) == before &&
                    line(1) == edited,
                "batch undo leaked to another cel or lost color");
        require(a.command(RETAS_REDO) == RETAS_OK && line(0) == edited, "batch redo");
        a.selection = {first, editable[3].id};
        a.batch.scope = 4;
        a.batch.lines.width = false;
        a.batch.lines.target = LineBatch::Target::Color;
        a.batch.lines.source = "#3D4A92";
        a.batch.lines.destination = "#FFFF00";
        run();
        require(a.batch.ready->edits.size() == 1, "film selection or source color ignored");
        a.batch_apply();
        require(line(0).color == pack_ink(0xffff00) && line(1) == edited && line(3) == before,
                "color rule did not isolate the film");
        a.batch.lines.source = "#FFFF00";
        a.batch.lines.destination = "#FF0000";
        run();
        a.command(RETAS_UNDO);
        a.batch_apply();
        require(line(0) == edited && !a.batch.ready, "stale color preview replaced later work");
        auto& doc = *a.project.active().document;
        auto copy = doc;
        LineBatch options;
        options.width = true;
        options.type = LineBatch::Thickness::Constant;
        options.value = "2";
        require(prepare_lines(copy, options, "constant", {}) == 1 &&
                    std::bit_cast<float>(brush::drawing_strokes(copy.data.layers[0], copy.data.layers[0].current_plane)
                                             .front()
                                             .half_width_bits) == 16,
                "constant pixel width");
        options.width = false;
        options.smooth = true;
        (void)prepare_lines(copy, options, "smooth", {});
        a.batch.lines = {};
        a.batch.line_mode = false;
        a.batch.scope = 0;
        a.selection.clear();
    }
    void production_tools() {
        stage = "chart, native RCC/CCF and draft recovery";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        CutSpec cfg;
        cfg.width = 80;
        cfg.height = 60;
        cfg.frames = 12;
        cfg.drawings = 3;
        cfg.hold = 3;
        cfg.vector = false;
        auto fixture = Project::create_cut(cfg);
        auto red = Pixel::rgba8(255, 0, 0);
        for (auto& d : fixture.drawings()) {
            auto& data = d.document->data;
            data.active_plane()->raster->set_pixel(13, 14, red);
            data.active_plane()->pixels_changed = true;
            data.active_plane()->common.flags[2] = data.layers.at(data.current_layer).common.flags[2] = 1;
        }
        a.load(std::move(fixture));
        layout();
        wait_for_drawings();
        a.show_panel(Panel::Chart);
        layout();
        auto chart = a.panels.layout.first(Panel::Chart);
        require(chart && a.panels.control(chart, 21912), "chart controls");
        a.set_color(0xff0000);
        a.charts.name = "test";
        a.chart_register();
        auto& item = a.charts.current().data.at({0, 0});
        require(item.name == ascii("test") && item.color == red, "register drawing color");
        auto earlier = std::move(a.charts);
        a.charts = {};
        a.chart_read_drafts();
        require(a.charts.current().modified() && a.charts.current().data.at({0, 0}) == item,
                "chart drafts lost a swatch");
        a.charts = std::move(earlier);
        a.charts.current().undo();
        require(item.name.empty(), "chart undo changed the wrong document");
        a.charts.current().redo();
        auto rcc = tmp / "color.rcc", ccf = tmp / "chart.ccf";
        a.chart_file(true, rcc);
        require(load_color_chart(rcc).data.at({0, 0}) == item, "RCC color round trip");
        a.chart_file(true, ccf);
        require(load_color_chart(ccf).data.at({0, 0}).color == red, "CCF conversion");
        stage = "preview selected distinct batch inputs and undo";
        a.dispatch_shortcut("WINDOW_BATCH");
        layout();
        auto panel = a.panels.layout.first(Panel::Batch);
        require(panel && a.panels.control(panel, 21939), "batch palette controls");
        auto edit = [&](ui::Id control) {
            auto id = a.panels.control(panel, control).value();
            auto fn = s().get(id).on_event;
            fn(s(), id, ui::Event{Input::Action});
            if (a.rebuild)
                layout();
        };
        a.batch.add = 0;
        edit(21939);
        require(a.batch.recipe() && a.batch.recipe()->items.size() == 3 && a.batch.recipe()->items[1].kind == 11,
                "append invert operation");
        auto recipe = tmp / "BatchSet";
        a.batch_file(true, recipe);
        a.batch.reset();
        a.batch_file(false, recipe);
        require(a.batch.recipe() && a.batch.recipe()->items.at(1).kind == 11, "batch list did not reload");
        a.timeline_selection = {{0, 0}, {0, 1}, {0, 3}};
        a.batch.scope = 1;
        auto run = [&] {
            a.batch_start();
            require(a.batch.job.valid(), "missing background batch job");
            a.batch.job.wait();
            a.poll_batch();
            if (!a.batch.ready)
                throw std::runtime_error("batch: " + a.batch.notice);
        };
        run();
        auto sample = [&](int i) {
            return a.project.drawings()[i].document->data.active_plane()->raster->pixel(13, 14);
        };
        require(a.batch.ready->edits.size() == 2 && sample(0) == red && sample(1) == red,
                "batch preview changed the drawing");
        a.batch_apply();
        require(sample(0) != red && sample(1) != red && sample(2) == red,
                "batch modified a drawing outside the selected range");
        require(a.command(RETAS_UNDO) == RETAS_OK && sample(0) == red && sample(1) != red,
                "batch undo not per-drawing");
        run();
        a.project.drawings()[1].document->set_region_selection(full_selection(80, 60));
        a.project.drawings()[1].document->undo();
        a.batch_apply();
        require(sample(0) == red && sample(1) == red && !a.batch.ready, "stale batch result published");
        stage = "print jobs on a snapshot";
        a.open_print(true);
        layout();
        require(a.printer.visible && s().contains(21812), "print settings from artwork");
        auto result = tmp / "print.pdf";
        a.printer.file = result;
        a.print_start(true);
        require(a.printer.prepare.valid(), "missing page job");
        a.printer.prepare.wait();
        a.poll_print();
        require(fs::is_regular_file(result) && fs::file_size(result) > 100, "drawing PDF was not saved");
        a.batch.reset();
        a.choose_layout(StudioLayout::standard());
    }
    void paper_actions() {
        stage = "text plane through edit, undo, and render worker";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        a.load(Project::create(168, 100, 144, 1, true));
        layout();
        wait_for_drawings();
        auto initial_group = a.group_visible("VIEW_LAYER_DRAW");
        require(initial_group && *initial_group, "drawing layer menu visibility");
        require(a.dispatch_shortcut("VIEW_LAYER_DRAW") && a.group_visible("VIEW_LAYER_DRAW") == false,
                "drawing visibility group did not hide");
        a.dispatch_shortcut("VIEW_LAYER_DRAW");
        require(a.group_visible("VIEW_LAYER_DRAW") == true, "drawing visibility group restore");
        layout();
        wait_for_drawings();
        a.select_tool(Tool::Text);
        layout();
        auto& doc = *a.project.active().document;
        auto point = P{a.paper.x + a.paper.w * .12f, a.paper.y + a.paper.h * .25f};
        pointer(Input::Down, Device::Mouse, point);
        pointer(Input::Up, Device::Mouse, point);
        layout();
        require(a.cut.page == CutPage::Type && s().contains(21702), "click text placement");
        auto input = [&](std::string value) {
            s().set_text(21702, value);
            auto select = s().get(21702).on_event;
            select(s(), 21702, ui::Event{Input::Change});
            click(21716, Device::Mouse);
            if (a.cut.visible())
                throw std::runtime_error("Text edit: " + a.cut.error);
            wait_for_drawings();
        };
        input("STAR");
        auto text = [&] {
            auto& p = *doc.data.active_plane();
            require(p.family == 0x40000004 && text_raster_cache(p), "missing editable glyphs");
            return decode_text_parameters(p.specific).text;
        };
        require(text() == ascii("STAR"), "native text payload");
        a.type_at({}, true);
        layout();
        input("TAKE 2");
        require(text() == ascii("TAKE 2"), "edit text in place");
        require(a.command(RETAS_UNDO) == RETAS_OK && text() == ascii("STAR"), "text edit undo");
        require(a.command(RETAS_REDO) == RETAS_OK && text() == ascii("TAKE 2"), "text edit redo");
        auto file = tmp / "type.dga";
        a.project.save(a.project.active_id(), file);
        auto again = Project::open(file);
        auto& typed = *again.active().document;
        require(typed.data.active_plane()->family == 0x40000004 && text_raster_cache(*typed.data.active_plane()) &&
                    decode_text_parameters(typed.data.active_plane()->specific).text == ascii("TAKE 2"),
                "text DGA reopen");
        RenderService renderer(a.opts.worker, 2);
        for (bool playback : {false, true}) {
            RenderKey key{again.key(again.active_id()), {0, 0, 168, 100}};
            key.motion_check = playback;
            renderer.submit(key, typed, true);
            auto result = renderer.wait();
            if (!result.error.empty())
                throw std::runtime_error(result.error);
            require(
                std::ranges::any_of(result.pixels, [](auto p) { return p.a && (p.r < 255 || p.g < 255 || p.b < 255); }),
                "glyphs lost in worker");
        }
        stage = "recover selected pixels and whole drawing without clearing history";
        auto source = Project::create(64, 52, 144, 1, false);
        auto& initial = *source.active().document;
        const auto blue = Pixel::rgba8(0, 0, 255), red = Pixel::rgba8(255, 0, 0);
        initial.data.active_plane()->raster->set_pixel(14, 15, blue);
        initial.data.active_plane()->raster->set_pixel(46, 15, blue);
        initial.data.active_plane()->pixels_changed = true;
        auto path = tmp / "saved.cel";
        source.save(source.active_id(), path);
        a.load(Project::open(path));
        layout();
        wait_for_drawings();
        auto& live = *a.project.active().document;
        auto at = [&](int x) { return live.data.active_plane()->raster->pixel(x, 15); };
        live.transact("replace", [&](DocumentData& d) {
            for (int x : {14, 46})
                d.active_plane()->raster->set_pixel(x, 15, red);
            d.active_plane()->pixels_changed = true;
        });
        live.set_region_selection(rectangle_selection({10, 5, 10, 15}, {}, {64, 52}));
        require(a.dispatch_shortcut("FILE_LAYERREVERT"), "recover menu");
        layout();
        click(21716, Device::Mouse);
        if (a.cut.visible())
            throw std::runtime_error("restore region: " + a.cut.error);
        require(at(14) == blue && at(46) == red, "region-only restore affected outside pixels");
        require(a.command(RETAS_UNDO) == RETAS_OK && at(14) == red, "undo region restore");
        require(a.dispatch_shortcut("FILE_REVERT"), "recover file");
        layout();
        click(21716, Device::Mouse);
        require(at(14) == blue && at(46) == blue && !live.modified(), "restore saved revision");
        require(a.command(RETAS_UNDO) == RETAS_OK && at(14) == red && live.modified(), "undo drawing restore");
        stage = "convert paste";
        live.set_region_selection(rectangle_selection({10, 5, 10, 15}, {}, {64, 52}));
        require(a.edit_command("EDIT_COPY") && a.clipboard, "copy for conversion");
        require(a.dispatch_shortcut("EDIT_CONVERTPASTE"), "convert paste dialog");
        layout();
        click(21716, Device::Mouse);
        if (a.cut.visible())
            throw std::runtime_error("convert paste: " + a.cut.error);
        require(live.data.layers.size() == 2 && !live.has_floating_selection(),
                "conversion did not publish a new layer");
        require(a.command(RETAS_UNDO) == RETAS_OK && live.data.layers.size() == 1, "undo converted layer");
    }
    void advanced_selection() {
        stage = "wand, brush selection, guides, transform and dust";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        CutSpec cfg;
        cfg.width = 80;
        cfg.height = 60;
        cfg.frames = 8;
        cfg.drawings = 1;
        cfg.hold = 8;
        cfg.vector = false;
        auto fixture = Project::create_cut(cfg);
        auto& data = fixture.active().document->data;
        auto& layer = data.layers.at(data.current_layer);
        auto& plane = *data.active_plane();
        layer.common.flags[2] = plane.common.flags[2] = 1;
        const auto red = Pixel::rgba8(255, 0, 0);
        for (int y = 17; y < 31; ++y)
            for (int x = 13; x < 28; ++x)
                plane.raster->set_pixel(x, y, red);
        plane.raster->set_pixel(64, 23, red);
        plane.pixels_changed = true;
        a.load(std::move(fixture));
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        auto sample = [&](int x, int y) { return doc.data.active_plane()->raster->pixel(x, y); };
        auto stroke = [&](Tool tool, P begin, P end) {
            require(a.supports(tool), "requested selection tool cannot operate on the test plane");
            a.select_tool(tool);
            layout();
            wait_for_drawings();
            auto screen = [&](P p) {
                return a.paper_transform.map({a.paper.x + a.paper.w * p.x / 80, a.paper.y + a.paper.h * p.y / 60});
            };
            auto pos = screen(begin), dest = screen(end);
            require(s().hit(pos) == Canvas, "selection seed not on paper");
            pointer(Input::Down, Device::Mouse, pos);
            pointer(Input::Move, Device::Mouse, dest);
            pointer(Input::Up, Device::Mouse, dest);
            layout();
            wait_for_drawings();
        };
        stage = "wand contiguous target";
        stroke(Tool::Wand, {18, 20}, {18, 20});
        require(doc.region_selection.contains_document(16, 23) && !doc.region_selection.contains_document(64, 23),
                "wand joined disconnected islands of the same color");
        stage = "trace adds without damaging drawing";
        a.keys.wand.create_type = 1;
        a.keys.trace.width_px = 5;
        a.options.physical_width = false;
        stroke(Tool::Trace, {51, 23}, {68, 23});
        require(doc.region_selection.contains_document(56, 23) && doc.region_selection.contains_document(16, 23),
                "selection brush did not retain the seed selection");
        require(a.command(RETAS_UNDO) == RETAS_OK && !doc.region_selection.contains_document(56, 23),
                "brush undo lost the wand");
        stage = "move mask only";
        a.keys.transform_mode = 3;
        stroke(Tool::Transform, {18, 20}, {25, 20});
        require(!doc.region_selection.contains_document(16, 23) && sample(16, 23) == red,
                "mask move changed source pixels");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.region_selection.contains_document(16, 23), "mask move undo");
        stage = "move selected artwork";
        a.keys.transform_mode = 0;
        stroke(Tool::Transform, {18, 20}, {45, 20});
        require(sample(16, 23) != red && sample(43, 23) == red, "selection move failed to relocate pixels");
        require(a.command(RETAS_UNDO) == RETAS_OK && sample(16, 23) == red,
                "moving selection must undo in one operation");
        doc.set_region_selection(cleared_selection());
        stage = "movable reference lines";
        stroke(Tool::Object, {13, 37}, {24, 37});
        require(doc.guide.records.size() == 1, "create guide");
        const auto original = doc.guide.records.front();
        stroke(Tool::Object, {22, 37}, {30, 42});
        require(doc.guide.records.size() == 1 && doc.guide.records.front() != original,
                "drag guide instead of duplicating");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.guide.records.front() == original, "undo guide move");
        stage = "dust removal";
        a.keys.dust.range.pen_width_px = 14;
        a.keys.dust.size_px = 4;
        stroke(Tool::Dust, {62, 23}, {67, 23});
        require(sample(64, 23) != red && sample(16, 23) == red, "dust brush scope");
        require(a.command(RETAS_UNDO) == RETAS_OK && sample(64, 23) == red, "undo dust");
        require(a.dispatch_shortcut("FILTER_DUST") && sample(64, 23) != red && sample(16, 23) == red,
                "ordinary dust command");
        require(a.command(RETAS_UNDO) == RETAS_OK && sample(64, 23) == red, "ordinary dust history");
    }
    void browse_project_images() {
        stage = "browse images without changing the drawing";
        if (a.modal_mapping)
            click(569, Device::Mouse);
        const auto id = a.panels.layout.first(Panel::Subview);
        auto sub = [&](Id key) { return a.panels.control(id, key).value(); };
        const auto frame = a.frame;
        const auto drawing = a.project.active_id();
        const auto personal = a.gallery.library.entries().size();
        auto ready = [&] {
            auto& jobs = a.browser_images;
            for (;;) {
                a.poll_picture_browser();
                if (a.rebuild)
                    layout();
                wait_for_drawings();
                if (!jobs.task.valid()) {
                    a.poll_picture_browser();
                    if (!jobs.task.valid())
                        break;
                }
                jobs.task.wait();
            }
            for (auto& [key, image] : jobs.loaded)
                require(image.picture && image.error.empty(), "unreadable project image preview");
        };
        click(sub(20802), Device::Mouse);
        ready();
        auto& browser = a.browsers.at(id);
        auto& grids = a.browser_images.grids;
        require(browser.grid && grids.contains(id), "no image grid in subview");
        auto entries = grids.at(id).items;
        require(entries->size() == a.project.image_files().size() + personal, "missing image(s) from current cut");
        const auto& grid = grids.at(id);
        auto rect = s().bounds(grid.host);
        std::cout << "BROWSER " << entries->size() << " entries, " << grid.columns << " columns, "
                  << s().get(sub(BrowserFolders)).items.size() << " folders" << std::endl;
        image("project-images");
        if (grid.row * ((entries->size() + grid.columns - 1) / grid.columns) > rect.h) {
            ui::Event e{Input::Wheel, Device::Mouse};
            e.position = center(rect);
            e.wheel.y = -2;
            s().dispatch(e);
            require(s().scroll_y(grid.host) > 0, "thumbnail sheet would not scroll");
            ready();
            image("project-scrolled");
        }
        auto filter = sub(BrowserFolders);
        const auto labels = s().get(filter).items;
        auto directory = a.project.root();
        std::string folder = tr("browser.root");
        if (!std::ranges::any_of(*entries, [&](const auto& e) { return e.file.parent_path() == directory; })) {
            auto nested = std::ranges::find_if(*entries, [](const auto& e) { return e.group.starts_with("project/"); });
            require(nested != entries->end(), "no cut folder available");
            directory = nested->file.parent_path();
            folder = nested->group.substr(8);
        }
        auto choice =
            std::ranges::find_if(labels, [&](const auto& label) { return label.find(folder) != std::string::npos; });
        require(choice != labels.end(), "missing cut image group");
        s().set_value(filter, choice - labels.begin());
        s().get(filter).on_event(s(), filter, {Input::Change});
        layout();
        ready();
        auto selected = grids.at(id).items;
        require(!selected->empty() && s().scroll_y(grids.at(id).host) == 0, "switching folder kept stale scroll");
        require(std::ranges::all_of(*selected,
                                    [&](const BrowserItem& item) { return item.file.parent_path() == directory; }),
                "folder included nested images");
        auto body = s().bounds(grids.at(id).canvas);
        auto position = P{body.x + 18, body.y + 16};
        pointer(Input::Down, Device::Touch, position, 7);
        pointer(Input::Up, Device::Touch, position, 7);
        layout();
        ready();
        auto pic = a.subview_source(id, 0);
        require(!browser.grid && browser.file == selected->front().file && pic,
                "thumbnail did not open the matching original");
        auto full = media::decode_image(browser.file);
        require(pic->width == full.picture->width && pic->height == full.picture->height,
                "subview used the cached thumbnail for detailed sampling");
        const auto centerPoint = center(s().bounds(sub(SubviewImage)));
        std::array<P, 2> close{{{centerPoint.x - 14, centerPoint.y}, {centerPoint.x + 14, centerPoint.y}}};
        std::array<P, 2> far{{{centerPoint.x - 28, centerPoint.y}, {centerPoint.x + 28, centerPoint.y}}};
        const auto mainZoom = a.zoom;
        require(a.touch_gesture({Input::Down, close, close, 0ms}) && a.touch_gesture({Input::Move, close, far, 20ms}) &&
                    a.touch_gesture({Input::Up, close, far, 33ms}) && a.panels.layout.panels.at(id).zoom == 2 &&
                    a.zoom == mainZoom,
                "pinching a picture failed to isolate the subview");
        click(sub(844), Device::Touch);
        require(a.panels.layout.panels.at(id).zoom == 1, "fit in subview did not reset pinch");
        image("project-detail");
        if (selected->size() > 1) {
            click(sub(841), Device::Mouse);
            ready();
            require(browser.file == (*selected)[1].file, "next image escaped the selected folder");
        }
        click(sub(BrowserToggle), Device::Mouse);
        ready();
        require(browser.grid && grids.contains(id) && !a.browser_images.detail.contains(id),
                "image list did not release the full-size view");
        image("project-selection");
        require(a.frame == frame && a.project.active_id() == drawing && a.gallery.library.entries().size() == personal,
                "examining project images selected a cel or imported a private copy");
        click(sub(20800), Device::Mouse);
        ready();
        require(a.browser_images.loaded.empty(), "closed grid retained original files");
    }
    void first_clip_timeline() {
        stage = "create the first timeline directly from the CLIP header";
        ImportedAnimation book;
        book.still = make_document(160, 96);
        book.still->active_plane()->raster->set_pixel(30, 30, Pixel::rgba8(10, 55, 168));
        const auto file = tmp / "illustration-header.clip";
        write_file_atomic(file, media::encode_clip(book, {65001}));
        a.load(Project::open(file));
        StudioLayout only;
        const auto panel = only.make(Panel::Timing);
        only.dock.dock(panel, ui::DockLayout::document, ui::DockEdge::Below, .26f);
        a.choose_layout(std::move(only));
        layout();
        require(!a.project.sheet() && a.project.clip_file(), "still file already has an Xsheet");
        const auto film = a.project.active_id();
        auto create = [&] {
            auto id = a.panels.control(panel, TimelineCreate).value();
            require(s().get(id).enabled, "CLIP timeline button disabled");
            click(id, Device::Mouse);
            require(a.cut.page == CutPage::Timeline, "new timeline dialog did not open");
            click(15904, Device::Mouse);
        };
        create();
        require(a.project.timeline_count() == 1 && a.project.active_id() == film && !a.project.blank(),
                "adding an initial page did not expose the original film");
        create();
        require(a.project.timeline_count() == 2 && a.project.current_timeline() == 1,
                "a second timeline could not be added from the header");
        a.project.finish_cut(a.project.publish_clip(file, animation, true).get());
        auto saved = Project::open(file);
        require(saved.timeline_count() == 2 && saved.drawings().size() == 1 && saved.current_timeline() == 1,
                "reopen lost a page or duplicated the still");
        saved.select_timeline(0);
        require(saved.resolve(animation, 0, 0) && saved.drawings().front().document->data.active_plane()->raster->pixel(
                                                      30, 30) == Pixel::rgba8(10, 55, 168),
                "switching back lost the original CLIP art");
    }
    void dual_gallery(const fs::path& file) {
        stage = "open a second subview gallery above a layered CLIP preview";
        auto start = Clock::now();
        auto report = [&](const auto& label) {
            std::cout << label << " " << std::chrono::duration<double>(Clock::now() - start).count() << "s"
                      << std::endl;
            start = Clock::now();
        };
        StudioLayout desk;
        const auto first = desk.make(Panel::Subview);
        desk.dock.dock(first, ui::DockLayout::document, ui::DockEdge::Left, .36f);
        const auto second = desk.make(Panel::Subview);
        desk.dock.dock(second, ui::DockLayout::document, ui::DockEdge::Right, .35f);
        a.choose_layout(std::move(desk));
        layout();
        a.gallery = {};
        a.gallery.library = media::Gallery::open(tmp / "two-references");
        auto entry = a.gallery.library.import_file(file, false);
        a.gallery.images[entry.id] = std::move(entry.image);
        report("Import");
        auto draw = [&] {
            if (a.rebuild)
                layout();
            s().invalidate();
            auto frame = s().paint(1);
            a.prepare_frame(frame);
        };
        auto drain = [&] {
            for (int i = 0; i < 24; ++i) {
                draw();
                if (a.gallery.task.valid())
                    a.gallery.task.wait();
                if (a.browser_images.task.valid())
                    a.browser_images.task.wait();
                a.poll_gallery();
                a.poll_picture_browser();
                if (!a.gallery.task.valid() && !a.browser_images.task.valid() && !a.rebuild) {
                    draw();
                    return;
                }
            }
            throw std::runtime_error("subview preview queue did not settle");
        };
        const BrowserItem item{utf8(file.filename()), "library", file, entry.id};
        a.browsers[first].group = "library";
        a.browsers[first].tree_open = true;
        a.choose_picture(first, item);
        drain();
        auto picture = a.subview_source(first, 0);
        require(picture && a.browsers.at(first).scrub, "first CLIP preview missing");
        std::cout << "Dimensions " << picture->width << "x" << picture->height << std::endl;
        report("Composite");
        stage = "paint the frame between a second subview's picture button release and layout";
        const auto mode = a.panels.control(second, 20802).value();
        auto at = center(s().bounds(mode));
        require(s().hit(at) == mode, "picture switch obstructed");
        pointer(Input::Down, Device::Mouse, at);
        pointer(Input::Up, Device::Mouse, at);
        require(a.panels.layout.panels.at(second).subview_mode == SubviewMode::Picture, "gallery tab missed");
        require(a.browsers.contains(second), "picture mode published without a browser");
        s().invalidate();
        (void)s().paint(1);
        a.browsers[second].group = "library";
        drain();
        require(a.browser_images.grids.contains(second) && a.subview_source(first, 0) == picture,
                "gallery replaced the first view");
        report("Second gallery");
        a.choose_picture(second, item);
        drain();
        require(a.browsers.at(second).scrub && a.subview_source(second, 0), "second picture missing");
        report("Second preview");
        if (auto it = a.browser_images.loaded.find({file, entry.id, 0, -1});
            it != a.browser_images.loaded.end() && it->second.layers->playback->pages.front().tree.camera()) {
            stage = "toggle camera on just the second subview";
            click(a.panels.control(second, BrowserFilter).value(), Device::Mouse);
            click(StageApplyCamera, Device::Mouse);
            click(StageAccept, Device::Mouse);
            drain();
            auto full = a.subview_source(second, 0);
            require(full && full != picture && !a.browsers.at(second).apply_camera &&
                        a.browsers.at(first).apply_camera && a.subview_source(first, 0) == picture,
                    "second subview camera moved the first one");
            std::cout << "Full canvas " << full->width << "x" << full->height << std::endl;
            report("No camera");
        }
        a.open_browser(first, true);
        a.open_browser(second, true);
        drain();
        require(a.browser_images.grids.size() == 2, "galleries shared controls");
        report("Two grids");
    }
    void browse_layered_reference() {
        stage = "expand a CLIP folder and preview its unexposed children in the subview";
        const auto view = a.panels.layout.first(Panel::Subview);
        auto sub = [&](Id key) { return a.panels.control(view, key).value(); };
        ImportedAnimation book;
        book.name = "Reference";
        auto cel = [](unsigned red) {
            auto art = make_document(300, 135);
            art.layers[0].common.name = ascii("Ink");
            art.active_plane()->raster->set_pixel(296, 122, Pixel::rgba8(red, 20, 50));
            return art;
        };
        book.tracks.push_back({"A", true, {{"one", cel(176), true}, {"two", cel(43)}}});
        book.timelines.push_back({"Preview", 24, 0, 0, 0, {{"one", "two"}}});
        const auto file = tmp / "subview.clip";
        write_file_atomic(file, media::encode_clip(book, {65001}));
        const auto catalog = media::layer_catalog(file);
        require(!catalog.items.empty() && catalog.items[0].folder, "missing animation folder");
        auto saved = std::move(a.gallery);
        a.gallery = {};
        a.gallery.library = media::Gallery::open(tmp / "references");
        auto item = a.gallery.library.import_file(file, false);
        a.gallery.images[item.id] = std::move(item.image);
        a.browsers[view].group = "library";
        a.choose_picture(view, {"subview.clip", "library", file, item.id});
        auto refresh = [&] {
            layout();
            for (int i = 0; i < 12; ++i) {
                if (a.gallery.task.valid())
                    a.gallery.task.wait();
                if (a.browser_images.task.valid())
                    a.browser_images.task.wait();
                a.poll_gallery();
                a.poll_picture_browser();
                if (a.rebuild)
                    layout();
                if (!a.gallery.task.valid() && !a.browser_images.task.valid() && a.subview_source(view, 0))
                    return;
            }
            throw std::runtime_error("layer did not finish rendering");
        };
        refresh();
        auto red = [&] {
            auto pic = a.subview_source(view, 0);
            require(pic && pic->width == 300 && pic->height == 135, "selected layer was a thumbnail");
            return pic->rgba[4 * (122 * 300 + 296)];
        };
        require(red() == 176, "composite ignored the playhead");
        require(a.browsers.at(view).scrub && s().contains(sub(BrowserScrub)), "missing side timeline");
        auto bar = s().bounds(sub(BrowserScrub));
        auto scrub = [&](float x) {
            P at{bar.x + bar.w * x, bar.y + .5f * bar.h};
            pointer(Input::Down, Device::Touch, at);
            pointer(Input::Up, Device::Touch, at);
            refresh();
        };
        scrub(.95f);
        require(red() == 43, "scrubbing CLIP did not advance the exposure");
        click(sub(BrowserFilter));
        image("clip-filter");
        click(StageNone);
        click(StageAccept);
        refresh();
        require(a.subview_source(view, 0)->rgba[(122 * 300 + 296) * 4 + 3] == 0, "unselected CLIP track leaked");
        click(sub(BrowserFilter));
        click(StageAll);
        click(StageAccept);
        refresh();
        scrub(.05f);
        require(red() == 176, "selecting the CLIP track did not expose saved art");
        click(sub(BrowserLayers));
        auto& state = a.browsers.at(view);
        auto tree = [&] { return s().bounds(sub(BrowserLayerTree)); };
        auto choose = [&](std::size_t i, float x) {
            auto b = tree();
            auto host = sub(BrowserLayerHost);
            s().set_vertical_scroll(host, b.h, i * 31.f, 31.f);
            const auto pos = P{tree().x + x, tree().y + i * 31.f + 15};
            require(s().hit(pos) == sub(BrowserLayerTree), "layer tree row was covered");
            pointer(Input::Down, Device::Touch, pos);
            pointer(Input::Up, Device::Touch, pos);
            refresh();
        };
        const auto closed = tree().h;
        choose(1, 15);
        require(tree().h > closed && !state.layer, "expanding a group changed the selection");
        choose(1, 64);
        require(state.layer == catalog.items[0].id && red() == 176, "animation folder did not follow saved exposure");
        choose(2, 75);
        require(state.layer == catalog.items[1].id && red() == 43, "unexposed cel did not render in isolation");
        image("layered-reference");
        choose(1, 15);
        require(tree().h == closed && red() == 43, "collapse discarded the layer preview");
        choose(0, 55);
        require(!state.layer && red() == 176, "returning to composite kept a hidden child");
        stage = "clear a filtered CLIP preview and follow matching reference numbers";
        auto& rule = a.picture_rules.entries["library"];
        rule.contains = "no-such-picture";
        layout();
        require(!a.subview_source(view, 0) && !state.scrub && !a.panels.control(view, BrowserScrub),
                "an excluded CLIP was still visible after the filter removed the last image");
        rule.contains.clear();
        rule.follow = true;
        rule.suffix = "_总作";
        std::vector<std::uint64_t> records;
        for (auto name : {"A10_总作.png", "A2_作监.png", "A0002_总作.png", "A1_总作.png"}) {
            auto path = tmp / path_of(name);
            Raster image(24, 12);
            image.set_pixel(0, 0, Pixel::rgba8(235, 50, 100));
            write_file_atomic(path, encode_png(image));
            auto added = a.gallery.library.import_file(path, false);
            records.push_back(added.id);
            a.gallery.images[added.id] = std::move(added.image);
        }
        a.activate(a.project.drawings().front().id);
        layout();
        auto& side = a.panels.layout.panels.at(view);
        require(side.image_id == records.back(), "reference folder missed A1 in natural order");
        a.activate(a.project.drawings()[1].id);
        refresh();
        require(side.image_id == records.at(2), "gallery followed another role or mistook A10 for A2");
        require(a.subview_source(view, 0) && a.subview_source(view, 0)->width == 24, "gallery kept a stale preview");
        a.picture_rules.entries.erase("library");
        click(sub(20800));
        a.gallery = std::move(saved);
        a.browsers.erase(view);
        a.panels.layout.panels.at(view).image_id = 0;
        layout();
    }
    void gallery_folders() {
        stage = "filter direct pictures at the external folder root";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        const auto view = a.panels.layout.first(Panel::Subview);
        auto& gallery_state = a.browsers[view];
        gallery_state.directory = tmp / "loose-refs";
        gallery_state.linked = {gallery_state.directory / "root.png", gallery_state.directory / "A/1.png",
                                gallery_state.directory / "A/B/2.png", gallery_state.directory / "AA/3.png"};
        a.browse_group(view, "external");
        layout();
        auto grid = [&] { return a.browser_images.grids.at(view).items; };
        require(grid()->size() == 4, "missing external images");
        click(a.panels.control(view, BrowserRulesButton).value());
        click(BrowserRuleNested);
        require(!s().get(BrowserRuleNested).selected, "subfolder switch did not turn off");
        click(BrowserRuleCancel);
        require(grid()->size() == 4, "cancel hid the contents of subfolders");
        click(a.panels.control(view, BrowserRulesButton).value());
        click(BrowserRuleNested);
        click(BrowserRuleApply);
        layout();
        require(grid()->size() == 1 && grid()->front().name == "root.png", "root ignored Include subfolder contents");
        a.browse_group(view, "external/A");
        layout();
        require(grid()->size() == 1 && grid()->front().name == "1.png", "sibling leaked into folder");
        a.gallery_action(view, "nested");
        layout();
        require(grid()->size() == 2, "subfolder toggle ignored descendants or included a sibling");
        a.browsers.erase(view);
        a.panels.layout.panels.at(view).subview_mode = SubviewMode::Drawing;
        layout();
        stage = "persistent folders and directory import";
        auto dir = tmp / "loose-refs";
        fs::create_directory(dir);
        auto make = [&](const fs::path& path, unsigned width) {
            Raster pixels(width, 8);
            pixels.set_pixel(0, 1, Pixel::rgba8(25, 230, 121));
            write_file_atomic(path, encode_png(pixels));
        };
        make(dir / "001.png", 51);
        make(dir / "002.png", 41);
        make(dir / ".ignored.png", 29);
        auto root = tmp / "file-library";
        auto gallery = media::Gallery::open(root);
        auto name = gallery.import_folder(dir, false);
        require(gallery.entries().size() == 2 && gallery.entries()[0].folder == name,
                "import did not create one folder or included hidden files");
        auto id = gallery.entries()[0].id;
        gallery.add_folder("Notes");
        gallery.move_to(id, "Notes");
        gallery = media::Gallery::open(root);
        require(gallery.find(id)->folder == "Notes" && gallery.load(id).image.picture->width == 51,
                "persistent folder lost a linked image");
        refused([&] { gallery.add_folder("Notes"); }, "duplicate folder accepted");
        refused([&] { gallery.add_folder("../lost"); }, "unsafe folder accepted");
        gallery.dissolve("Notes");
        require(gallery.find(id)->folder.empty() && fs::exists(dir / "001.png"),
                "dissolving an album removed its source");
        auto owned = gallery.import_folder(dir, true);
        fs::remove(dir / "001.png");
        auto fresh = media::Gallery::open(root);
        auto item = std::ranges::find(fresh.entries(), owned, &media::ReferenceRecord::folder);
        require(item != fresh.entries().end() && item->stored && fresh.load(item->id).image.picture->width == 51,
                "owned folder lost its independent copy");
        const auto parent = owned;
        auto copyId = item->id;
        fresh.add_folder(parent + "/Draft");
        fresh.add_folder("Colors");
        fresh.move_to(std::array{copyId}, parent + "/Draft", true);
        fresh.move_folder(parent, "Colors/" + parent);
        auto moved = "Colors/" + parent;
        refused([&] { fresh.move_folder("Colors", moved + "/Colors"); }, "cyclic album");
        auto library = fresh.relocated(tmp / "elsewhere", true);
        require(library.find(copyId)->folder == moved &&
                    library.find(copyId)->albums == std::vector{moved + "/Draft"} &&
                    library.load(copyId).image.picture->width == 51,
                "relocation lost album membership or owned image");
        library.rename(copyId, "A2");
        library.dissolve(moved);
        require(library.find(copyId)->name == "A2.png" && library.find(copyId)->folder == "Colors" &&
                    library.find(copyId)->albums == std::vector<std::string>{"Colors/Draft"},
                "renaming or dissolving folder lost children");
        auto small = media::thumbnail(library.find(copyId)->file, 21);
        require(small.picture && small.picture->width == 21 && small.picture->height <= 21,
                "thumbnail did not respect requested extent");
    }
    void sheet_image_controls() {
        stage = "sheet grid and independent scanned pages";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        layout();
        wait_for_drawings();
        if (a.modal_mapping)
            click(569, Device::Mouse);
        const auto pages = a.project.sheet_images();
        require(pages.size() >= 2, "need two paper images for page controls");
        const auto view = a.panels.layout.first(Panel::Subview);
        auto sub = [&](Id role) {
            auto found = a.panels.control(view, role);
            if (!found)
                throw std::runtime_error("Missing subview control " + std::to_string(role) + " in " +
                                         std::to_string(view));
            return *found;
        };
        auto ready = [&] {
            a.poll_sheet_images();
            while (a.page_images.loading.valid()) {
                a.page_images.loading.wait();
                a.poll_sheet_images();
            }
            for (const auto& [key, page] : a.page_images.cache) {
                if (!page.image)
                    throw std::runtime_error("failed to decode " + utf8(pages[key].file.filename()) + ": " +
                                             page.error);
            }
        };
        if (!a.project.sheet()) {
            stage = "standalone sheet image without a digital Xsheet";
            const auto drawing = a.project.active_id();
            click(SheetToggle);
            ready();
            require(!s().contains(SheetGrid) && s().contains(SheetImageBox) && a.page_images.cache.contains(0),
                    "no sheet reader without electronic grid");
            stage = "side-by-side paper readers";
            click(sub(20801));
            ready();
            require(s().contains(sub(SubviewSheetBox)) && !a.panels.control(view, SubviewGrid),
                    "paper-only subview opened an empty grid");
            stage = "turn main paper image";
            click(SheetImageBox + 3);
            ready();
            require(a.xview.readers.at(0).page == 1 && a.xview.readers.at(view).page == 0,
                    "independent scan controls without a grid");
            image("sheet-no-grid");
            stage = "close main paper view";
            click(SheetImageBox + 7);
            ready();
            require(!a.xview.open && a.project.active_id() == drawing && !a.project.sheet(),
                    "paper view generated an Xsheet or changed the drawing");
            click(sub(SubviewSheetBox + 7));
            ready();
            require(a.page_images.cache.empty(), "closing paper-only view retained scans");
            std::cout << "Scanned pages without electronic data: " << pages.size() << std::endl;
            return;
        }
        auto& sheet = *a.project.sheet();
        auto before = encode_score(sheet.data());
        const auto frame = a.frame;
        if (!a.xview.open)
            click(SheetToggle, Device::Mouse);
        require(s().contains(SheetGrid) && s().contains(SheetOriginal), "missing original page entry");
        click(SheetOriginal, Device::Mouse);
        ready();
        require(!s().contains(SheetGrid) && s().contains(SheetImageBox) && a.page_images.cache.contains(0),
                "open original from xsheet");
        std::cout << "ORIGINALS " << pages.size() << "   " << a.project.drawings().size() << " drawings\n";
        for (const auto& page : pages)
            std::cout << (page.slip ? "SLIP " : "SHEET ") << utf8(page.file.filename()) << '\n';
        auto& first = a.page_images.cache.at(0).image;
        std::cout << "FIRST " << first->width << 'x' << first->height << std::endl;
        image("sheet-full");
        click(sub(20801), Device::Mouse);
        click(sub(SubviewOriginal), Device::Mouse);
        ready();
        require(a.page_images.cache.size() == 1 && a.page_images.canvases.size() == 2,
                "two readers decoded the same image twice");
        const auto main = s().bounds(SheetImageBox);
        auto middle = center(main);
        ui::Event wheel{Input::Wheel, Device::Mouse};
        wheel.wheel.y = 6;
        wheel.position = middle;
        s().dispatch(wheel);
        auto& readers = a.xview.readers;
        require(readers.at(0).pose.zoom > 1 && readers.at(view).pose.zoom == 1, "mouse wheel changed both readers");
        click(sub(SubviewSheetBox + 3), Device::Mouse);
        ready();
        require(readers.at(view).page == 1 && readers.at(0).page == 0 && a.page_images.cache.size() == 2,
                "subview navigation moved the main original");
        const auto b = center(s().bounds(sub(SubviewSheetBox)));
        std::array<P, 2> fingers{{{b.x - 14, b.y}, {b.x + 14, b.y}}}, spread{{{b.x - 42, b.y}, {b.x + 42, b.y}}};
        require(a.touch_gesture({Input::Down, fingers, fingers, 0ms}) &&
                    a.touch_gesture({Input::Move, fingers, spread, 16ms}) &&
                    a.touch_gesture({Input::Up, fingers, spread, 33ms}) && readers.at(view).pose.zoom == 3,
                "pinch did not zoom the correct paper image");
        click(sub(SubviewSheetBox + 6), Device::Mouse);
        require(readers.at(view).pose.zoom == 1, "fit page");
        image("sheet-two-pages");
        if (s().contains(SheetCompare)) {
            click(SheetCompare, Device::Mouse);
            ready();
            require(s().contains(SheetGrid) && s().contains(SheetImageBox), "comparison split not visible");
            image("sheet-compare");
        }
        click(SheetOriginal, Device::Mouse);
        click(SheetImageBox + 3, Device::Mouse);
        ready();
        require(readers.at(0).page == 1 && readers.at(0).pose.zoom == 1 && a.page_images.cache.size() == 1,
                "page turn retained inactive pixels or old zoom");
        click(SheetImageBox + 1, Device::Mouse);
        ready();
        click(SheetImageBox + 7, Device::Mouse);
        require(s().contains(SheetGrid) && !s().contains(SheetImageBox) && readers.at(view).page == 1 &&
                    s().contains(sub(SubviewSheetBox)),
                "return to editable grid disturbed the subview");
        click(sub(SubviewSheetBox + 7), Device::Mouse);
        ready();
        require(a.page_images.cache.empty() && !a.page_images.loading.valid(), "hidden scans retained decoded pages");
        require(encode_score(sheet.data()) == before && a.frame == frame && !sheet.modified(),
                "viewing original pages changed exposures");
        click(SheetToggle, Device::Mouse);
    }
    void stage_library(const fs::path& input) {
        stage = "source folder, linked animation tracks and real cel lookup";
        const auto original = a.project.active_id();
        const auto count = a.project.drawings().size();
        const auto dirty = a.project.modified();
        auto old = a.preferences_.write_back;
        a.preferences_.write_back = false;
        StudioLayout l;
        auto time = l.make(Panel::Timing);
        auto view = l.make(Panel::Versions);
        l.dock.dock(view, ui::DockLayout::document, ui::DockEdge::Right, .38f);
        l.dock.dock(time, ui::DockLayout::document, ui::DockEdge::Below, .41f);
        a.choose_layout(std::move(l));
        layout();
        wait_for_drawings();
        auto& state = a.revisions;
        auto settle = [&] {
            for (int pass = 0; pass < 12; ++pass) {
                if (state.indexing.valid())
                    state.indexing.wait();
                if (state.inserting.valid())
                    state.inserting.wait();
                if (state.loading.valid())
                    state.loading.wait();
                a.poll_versions(a);
                if (a.rebuild)
                    layout();
                if (!state.error.empty())
                    throw std::runtime_error(state.error);
                if (!state.indexing.valid() && !state.inserting.valid() && !state.loading.valid() && !state.deferred &&
                    (!state.views.at(view).wanted || state.find(*state.views.at(view).wanted)))
                    return;
            }
            throw std::runtime_error("stage index failed to settle");
        };
        settle();
        a.link_artwork(view, input);
        layout();
        settle();
        auto& v = state.views.at(view);
        require(!state.catalog.files.empty(), "folder was not linked");
        auto control = [&](Id panel, Id id) { return a.panels.control(panel, id).value(); };
        auto& files = state.catalog.files;
        auto count_books = std::ranges::count_if(files, [](const auto& b) { return !b.layers.timeline.empty(); });
        if (count_books) {
            require(!a.project.sheet() && s().contains(control(time, 27863)), "missing linked timing on scan-only cut");
            auto grid = control(time, 27863);
            auto target = s().bounds(grid);
            auto click_cell = [&](std::size_t pos) {
                auto& book = files[state.time_file].layers;
                const auto w = std::min((target.w + 2) * .32f, 96.f);
                const auto span = std::min(book.frames, std::max(1u, unsigned((target.w + 2 - w) / 26.f)));
                P place{target.x + w + (pos + .5f) * (target.w - 1 - w) / span, target.y + 12};
                pointer(Input::Down, Device::Touch, place);
                pointer(Input::Up, Device::Touch, place);
                layout();
                settle();
                require(state.time_frame == pos && v.frame == pos && v.file == state.time_file,
                        "reference grid did not drive source view");
            };
            click_cell(0);
            click_cell(3);
            require(v.wanted && state.find(*v.wanted) && state.find(*v.wanted)->image, "missing CLIP cel");
            image("linked-reference");
            auto f = state.time_frame;
            for (std::size_t n = 0; n < std::size_t(count_books); ++n) {
                auto id = control(time, 27860);
                auto action = s().get(id).on_event;
                s().set_value(id, double(n));
                action(s(), id, ui::Event{Input::Change});
                layout();
                settle();
                auto& page = files[v.file];
                require(v.wanted == state.catalog.exposure(v.file, v.lane, f) && v.frame == f &&
                            v.lane < page.layers.timeline.size(),
                        "file switch changed held exposure");
                if (v.wanted) {
                    auto preview = state.find(*v.wanted);
                    require(preview && preview->image, "linked CLIP image not ready");
                    std::cout << "LINK " << page.title << " lane=" << v.lane + 1 << " time=" << v.frame + 1
                              << " size=" << preview->image->width << "x" << preview->image->height << '\n';
                }
            }
        }
        require(a.project.active_id() == original && a.project.drawings().size() == count &&
                    a.project.modified() == dirty && !a.project.light_modified(),
                "viewing linked artwork changed source cut");
        require(v.wanted && state.find(*v.wanted)->image, "no snapshot to register");
        auto id = control(view, 27847);
        auto action = s().get(id).on_event;
        action(s(), id, ui::Event{Input::Action});
        layout();
        settle();
        require(a.project.film_versions().size() == 1 && a.project.main_version(original, v.role) &&
                    a.project.drawings().size() == count + 1 && a.project.light_modified() && !a.project.modified(),
                "embedded snapshot has wrong owner or dirtied primary drawing");
        auto recent = tmp / "linked.msgpack";
        auto cp = SessionArchive::save(a.project, {}, recent, false).get();
        require(cp.error.empty(), "private checkpoint for linked film failed");
        auto reopened = SessionArchive::read(recent);
        require(reopened.project.film_versions().size() == 1, "version did not survive recovery");
        a.preferences_.write_back = old;
    }
    void add_sheets_to_scans(const fs::path& folder) {
        stage = "editable pages beside an original timing scan";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(Project::open(folder));
        layout();
        wait_for_drawings();
        require(!a.project.sheet() && !a.project.editable() && !a.project.sheet_images().empty(),
                "unusable scan fixture");
        const auto pages = a.project.sheet_images();
        const auto first = a.project.drawings()[0].id;
        const auto second = a.project.drawings()[1].id;
        auto view = a.panels.layout.first(Panel::Subview);
        a.panels.layout.panels.at(view).subview_mode = SubviewMode::Sheet;
        layout();
        require(a.panels.control(view, TimelineCreate).has_value(), "no add command beside the scanned sheet");
        a.toggle_sheet();
        layout();
        require(a.xview.open && s().contains(TimelineCreate) && s().get(TimelineCreate).enabled,
                "cannot add first sheet on original view");
        click(TimelineCreate);
        require(a.cut.page == CutPage::Timeline, "original scan add command did not open timeline dialog");
        a.cut.fields[0] = "Main";
        layout();
        click(15904);
        require(a.project.timeline_count() == 1 && a.xview.open && s().contains(SheetGrid) &&
                    a.project.place_exposure(animation, 0, 0, first),
                "first worksheet did not open in editable view");
        auto choose = [&](double n) {
            require(s().contains(27982), "no worksheet selector");
            s().set_value(27982, n);
            auto select = s().get(27982).on_event;
            select(s(), 27982, {Input::Change});
            layout();
        };
        a.sheet_display(SheetDisplay::Original);
        layout();
        choose(1);
        require(a.cut.page == CutPage::Timeline, "cannot add another sheet from original scan");
        a.cut.fields[0] = "Alternative";
        layout();
        click(15904);
        require(a.project.timeline_count() == 2 && !a.project.resolve(animation, 0, 0) &&
                    a.project.place_exposure(animation, 0, 0, second),
                "second sheet shared first exposure");
        choose(0);
        require(a.project.resolve(animation, 0, 0) == first, "wrong exposure after switching sheets");
        a.save_all();
        require(a.cut.job.valid(), "multisheet save did not start");
        a.cut.job.wait();
        a.finish_publish();
        auto q = Project::open(folder);
        require(q.timeline_count() == 2 && q.timeline_info(0).name == "Main" && q.current_timeline() == 0 &&
                    q.resolve(animation, 0, 0) == q.drawings()[0].id && q.sheet_images().size() == pages.size(),
                "main sheet was not preserved beside original");
        q.select_timeline(1);
        require(q.resolve(animation, 0, 0) == q.drawings()[1].id && q.timeline_info(1).name == "Alternative",
                "edited alternative timing did not survive reopen");
        a.toggle_sheet();
        layout();
    }
    void sheet_image_fixture() {
        stage = "discover loose sheet images and export a cut";
        const auto folder = tmp / "scan-fixture";
        auto seed = cut();
        seed.finish_cut(seed.publish_cut(folder, animation, true).get());
        Raster source(64, 96);
        source.set_pixel(1, 3, Pixel::rgba8(34, 119, 250));
        auto tga = encode_tga(source), png = encode_png(source);
        auto scans = tmp / "scans-without-sxf";
        fs::create_directories(scans / "_sheet");
        fs::create_directories(scans / "A");
        write_file_atomic(scans / "_sheet/SHEET0022.tga", tga);
        write_file_atomic(scans / "A/A0001.tga", tga);
        write_file_atomic(scans / "A/A0002.png", png);
        add_sheets_to_scans(scans);
        write_file_atomic(folder / "_sheet01.tga", tga);
        write_file_atomic(folder / "Cut.TGA", tga);
        write_file_atomic(folder / "worksheet.png", png);
        write_file_atomic(folder / "_cut_TS_11.png", png);
        write_file_atomic(folder / "scene_SHEET_10.png", png);
        fs::create_directories(folder / "sheet");
        write_file_atomic(folder / "sheet" / "02.png", png);
        auto p = Project::open(seed.sheet_path());
        require(p.drawings().size() == seed.drawings().size() && p.sheet_images().size() == 5,
                "direct SXF did not isolate reference pages from drawings");
        const auto pages = p.sheet_images();
        require(pages[0].file.filename() == "_sheet01.tga" && pages[1].file.filename() == "02.png" &&
                    pages[2].file.filename() == "scene_SHEET_10.png" && pages[3].file.filename() == "_cut_TS_11.png" &&
                    pages.back().slip,
                "sheet pages are not in numeric order followed by the cut slip");
        const auto zip = tmp / "scans.star";
        (void)p.publish_cut(zip, animation).get();
        auto packed = Project::open(zip);
        require(packed.sheet_images().size() == 5 && read_file(packed.sheet_images()[0].file) == tga &&
                    read_file(packed.sheet_images()[1].file) == png && !fs::exists(packed.root() / "worksheet.png"),
                "packaging lost loose pages or copied an unrelated file");
        a.load(std::move(packed));
        sheet_image_controls();
        browse_project_images();
        browse_layered_reference();
        gallery_folders();
    }
    void root_artwork() {
        stage = "open JPEG, PSD and CLIP from folder and ZIP roots";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        const auto folder = tmp / "cut-root", zip = tmp / "cut-root.zip";
        auto source = cut();
        source.finish_cut(source.publish_cut(folder, animation, true).get());
        (void)source.publish_clip(folder / "Board.clip", animation, false).get();
        auto page = make_document(64, 40);
        auto codecs = default_batch_image_codecs();
        const auto* jpeg = codecs.find("jpg");
        require(jpeg && jpeg->encode, "missing JPEG encoder");
        write_file_atomic(folder / "Cover.JPG", jpeg->encode("jpg", page, {}, {}));
        Writer psd;
        psd.raw(ascii("8BPS"));
        psd.u16(1);
        psd.data.resize(12);
        psd.u16(3);
        psd.u32(8);
        psd.u32(16);
        psd.u16(8);
        psd.u16(3);
        psd.u32(0);
        psd.u32(0);
        psd.u32(0);
        psd.u16(0);
        for (auto channel : {230, 50, 10})
            psd.data.insert(psd.data.end(), 8 * 16, std::uint8_t(channel));
        write_file_atomic(folder / "Sketch.psd", psd.data);
        StarPackage::create(zip)->publish(folder);
        for (const auto& path : {folder, zip}) {
            const bool packed = path == zip;
            a.load(Project::open(path, a.opts.open));
            const auto original = a.project_serial;
            const auto id = a.project.active_id();
            layout();
            wait_for_drawings();
            click(FileMode);
            for (auto file : {"Cover.JPG", "Sketch.psd", "Board.clip"}) {
                const auto name = fs::path(file);
                stage = "double-click " + utf8(path.filename() / name);
                for (unsigned i = 0; i < 4 && (a.file_view.scan.valid() || a.file_view.dirty); ++i) {
                    if (a.file_view.scan.valid())
                        a.file_view.scan.wait();
                    a.poll_file_views();
                    layout();
                }
                auto rows = a.file_view.rows;
                require(rows && a.file_view.directory.empty(), "root directory not displayed");
                const auto found = std::ranges::find(*rows, name, &ProjectFiles::Entry::name);
                require(found != rows->end(), "missing loose file");
                for (unsigned tap : {1u, 2u}) {
                    const auto box = s().bounds(FileRows);
                    P pt{box.x + 53, box.y + 18 + 37 * float(found - rows->begin())};
                    require(s().hit(pt) == FileRows, "file not in visible rows");
                    for (auto phase : {Input::Down, Input::Up}) {
                        // Touch may have no click count. Some mouse backends
                        // only supply the double-click on the second press.
                        ui::Event e{phase, packed ? Device::Touch : Device::Mouse, 22};
                        e.position = pt;
                        e.button = 1;
                        e.clicks = packed ? 0 : phase == Input::Down ? tap : 1;
                        s().dispatch(e);
                    }
                    if (tap == 1) {
                        layout();
                        require(!a.opening.valid() && a.file_view.selected == name, "single tap opened the file");
                    }
                }
                require(a.opening.valid(), "root double-click did not dispatch an open");
                a.opening.wait();
                a.idle();
                layout();
                if (a.project_serial == original)
                    throw std::runtime_error("Root file failed to open: " + a.status);
                wait_for_drawings();
                require(!a.file_view.open && a.project.editable(), "root file was not editable in main canvas");
                if (name.extension() == ".clip") {
                    require(a.project.clip_file() && a.project.sheet() && a.project.frame_count() == 93,
                            "CLIP lost its timeline");
                    require(packed ? a.project.requires_clip_copy() && a.project.source_path().empty()
                                   : a.project.source_path() == fs::canonical(folder / name),
                            "CLIP save target did not match its storage");
                    if (packed) {
                        a.save(false);
                        layout();
                        require(a.cut.page == CutPage::ClipSave && !a.cut.job.valid(),
                                "save wrote into the ZIP extraction directory");
                        a.cut_page(CutPage::None);
                        layout();
                    }
                } else {
                    const auto& data = a.project.active().document->data;
                    require(!a.project.sheet() && data.active_plane()->raster &&
                                data.active_plane()->raster->depth == 32 &&
                                data.base.width() == (name.extension() == ".psd" ? 16 : 64) &&
                                (!packed || a.project.import_origin().empty()),
                            "root image decoded incorrectly");
                }
                a.close_session();
                a.focus_project(original);
                layout();
                require(a.project_serial == original && a.project.active_id() == id && a.file_view.open,
                        "closing the child did not return to the original file manager");
            }
            click(FileMode);
        }
    }
    void project_files() {
        stage = "project files, drop targets, conflict dialogs and cel numbers";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto source = cut();
        auto path = tmp / "inbox.zip";
        source.finish_cut(source.publish_cut(path, animation, true).get());
        a.load(std::move(source));
        layout();
        wait_for_drawings();
        const auto id = a.project.active_id();
        const auto sheet = encode_score(a.project.sheet()->data());
        a.seek(4);
        a.select_tool(Tool::Pen);
        layout();
        stroke(Device::Pen, .45f);
        a.menu_action("EDIT_SELECTALL");
        auto selected = a.project.active_id();
        const auto selection = a.project.key(selected);
        require(count() == 1 && a.project.active().document->region_selection.active(), "file mode ink fixture");
        auto& state = a.file_view;
        auto settle = [&] {
            for (int step = 0; step < 10; ++step) {
                if (state.scan.valid())
                    state.scan.wait();
                if (state.second.scan.valid())
                    state.second.scan.wait();
                if (state.writing.valid())
                    state.writing.wait();
                a.poll_file_views();
                if (a.rebuild)
                    layout();
                if (state.conflict() ||
                    (!state.writing.valid() && !state.scan.valid() && state.pending.empty() && !state.dirty &&
                     (!state.split || (!state.second.scan.valid() && !state.second.dirty))))
                    return;
            }
            throw std::runtime_error("File browser did not settle: " + state.status);
        };
        auto pos = [&](const fs::path& name, bool number = false) {
            require(state.rows != nullptr, "no folder results");
            auto it = std::ranges::find(*state.rows, name, &ProjectFiles::Entry::name);
            if (it == state.rows->end())
                throw std::runtime_error("file not found " + utf8(name) + ": " + state.status);
            auto box = s().bounds(FileRows);
            const auto x = number ? box.w - (box.w + 25 > 430 ? 87 : 0) - 52 : 63;
            P at{box.x + x, box.y + 18 + 37 * float(it - state.rows->begin())};
            require(s().hit(at) == FileRows, "row outside the project file browser");
            return at;
        };
        auto tap = [&](P at) {
            pointer(Input::Down, Device::Touch, at, 7);
            pointer(Input::Up, Device::Touch, at, 7);
            if (a.rebuild)
                layout();
            settle();
        };
        auto text = [&](std::string name) {
            s().set_text(FileName, name);
            s().get(FileName).on_event(s(), FileName, {Input::Change});
        };
        click(FileMode);
        settle();
        require(!s().contains(Canvas) && s().contains(FileRows), "file mode did not replace the canvas");
        a.menu_action("EDIT_CLEAR");
        a.menu_action("EDIT_UNDO");
        key(Key::Backspace, ui::Command);
        require(a.project.key(selected) == selection && count() == 1 &&
                    a.project.active().document->region_selection.active(),
                "file browser commands edited a hidden drawing");
        click(SheetToggle);
        require(a.xview.open && a.xview.cursor.frame == 4 && a.frame == 4, "file to sheet lost the playhead");
        click(SheetToggle);
        a.seek(0);
        layout();
        click(FileMode);
        settle();
        click(FileNew);
        text("Color");
        click(FileConfirm);
        settle();
        auto picture = tmp / "25.png";
        Raster pixels(48, 48);
        pixels.set_pixel(20, 3, Pixel::rgba8(255, 82, 61));
        write_file_atomic(picture, encode_png(pixels));
        a.drop_file({utf8(picture), pos("Color")});
        settle();
        require(read_file(a.project.root() / "Color" / "25.png") == read_file(picture), "drop missed the folder row");
        tap(pos("Key Animation"));
        a.drop_file({utf8(picture), pos("A")});
        settle();
        tap(pos("A"));
        require(a.project.drawings().size() == 5 && a.project.drawings().back().reference_only, "image not registered");
        tap(pos("25.png", true));
        require(s().contains(FileName), "missing number editor");
        text("a0.5");
        click(FileConfirm);
        settle();
        require(a.project.drawings().back().number == "a0.5" && a.project.drawings().back().name == "25.png",
                "number edit changed the physical filename");
        a.drop_file({utf8(picture), center(s().bounds(FileRoot))});
        settle();
        require(fs::exists(a.project.root() / "25.png"), "root drop incorrectly followed the open folder");
        auto host = s().bounds(FileList);
        P empty{host.x + 12, host.y + host.h - 12};
        a.drop_file({utf8(picture), empty});
        settle();
        require(state.conflict() && s().get(FileConfirm).selected && !s().get(FileReplace).enabled,
                "film conflict did not default to keeping both");
        click(FileConfirm);
        settle();
        require(fs::exists(a.project.root() / "Key Animation" / "A" / "25 (2).png"),
                "retry did not import another copy");
        a.drop_file({utf8(picture), empty});
        settle();
        click(FileSkip);
        settle();
        require(a.project.drawings().size() == 6 && a.project.active_id() == id &&
                    encode_score(a.project.sheet()->data()) == sheet,
                "skipped duplicate touched drawing or exposures");
        stage = "split file view, drag moves and recoverable deletion";
        click(FileRoot);
        settle();
        require(s().get(FilePath).accessible_name == utf8(fs::canonical(path)),
                "file manager leaked extraction directory");
        stage = "open a loose image from the ZIP root in the main workspace";
        const auto serial_before = a.project_serial;
        for (unsigned tap : {1u, 2u}) {
            for (auto phase : {Input::Down, Input::Up}) {
                ui::Event e{phase, Device::Mouse, 49};
                e.position = pos("25.png");
                e.button = 1;
                e.clicks = tap;
                s().dispatch(e);
            }
            if (tap == 1) {
                layout();
                require(!a.opening.valid() && state.selected == "25.png", "first click did not just select");
            }
        }
        require(a.opening.valid(), "double-click at archive root did not open a document");
        a.opening.wait();
        a.idle();
        layout();
        wait_for_drawings();
        require(a.project_serial != serial_before && a.project.editable() && !a.file_view.open &&
                    a.project.active().document->data.active_plane()->raster->pixel(20, 3) == Pixel::rgba8(255, 82, 61),
                "root image did not open as editable RGB art");
        a.close_session();
        a.focus_project(serial_before);
        layout();
        settle();
        require(a.project_serial == serial_before && a.file_view.open && a.project.key(selected) == selection,
                "opening the root file lost the cut or its unsaved ink");
        click(FileNew);
        text("Target");
        click(FileConfirm);
        settle();
        click(FileSplit);
        settle();
        auto right_pos = [&](const fs::path& item) {
            const auto& rows = *state.second.rows;
            auto found = std::ranges::find(rows, item, &ProjectFiles::Entry::name);
            require(found != rows.end(), "right-hand file missing");
            auto b = s().bounds(FileRowsRight);
            return P{b.x + 50, b.y + 18 + 37 * float(found - rows.begin())};
        };
        require(state.split && s().bounds(FileList).x < s().bounds(FileListRight).x &&
                    s().get(FilePath).accessible_name == s().get(FilePathRight).accessible_name,
                "new pane did not open alongside the current folder");
        tap(right_pos("Target"));
        require(state.directory.empty() && state.second.directory == "Target" && state.right &&
                    s().get(FilePathRight).accessible_name.ends_with("Target"),
                "right-hand navigation changed both panes");
        auto move = [&](P from, P to, Device device = Device::Mouse) {
            pointer(Input::Down, device, from, 8);
            pointer(Input::Move, device, to, 8);
            require(state.drag && state.drag->moving && state.drag->target, "missing live file drop target");
            image("files-drag");
            pointer(Input::Up, device, to, 8);
            if (a.rebuild)
                layout();
            settle();
        };
        auto empty_right = center(s().bounds(FileListRight));
        move(pos("Color"), empty_right);
        require(!fs::exists(a.project.root() / "Color") &&
                    fs::is_regular_file(a.project.root() / "Target/Color/25.png") && state.second.selected == "Color",
                "directory did not move into the opposite pane");
        auto icon = pos("25.png");
        icon.x = s().bounds(FileRows).x + 18;
        auto other = right_pos("Color");
        // A duplicate must leave both files alone, even when dragged by touch.
        move(icon, other, Device::Touch);
        require(fs::exists(a.project.root() / "25.png") && fs::exists(a.project.root() / "Target/Color/25.png") &&
                    state.status.find(tr("files.duplicate")) != std::string::npos,
                "duplicate silently replaced a file");
        move(pos("25.png"), empty_right);
        require(!fs::exists(a.project.root() / "25.png") && fs::exists(a.project.root() / "Target/25.png"),
                "cross-pane file move did not update source and destination");
        tap(right_pos("25.png"));
        key(Key::Delete);
        layout();
        require(state.editor == FileView::Editor::Delete && s().focused() == FileSkip,
                "delete did not open a safe confirmation");
        key(Key::Return);
        layout();
        settle();
        require(!state.modal() && fs::exists(a.project.root() / "Target/25.png"), "default action deleted the file");
        click(FileDelete);
        click(FileConfirm);
        settle();
        require(!fs::exists(a.project.root() / "Target/25.png"), "explicit file deletion did not commit");
        tap(right_pos("Color"));
        image("files-split", 1.5f);
        auto selected_icon = pos("Target");
        selected_icon.x = s().bounds(FileRows).x + 16;
        tap(selected_icon);
        require(state.selected == "Target" && !state.right, "icon did not select the folder");
        click(FileDelete);
        click(FileConfirm);
        settle();
        require(!fs::exists(a.project.root() / "Target") && state.second.directory.empty() &&
                    a.project.active_id() == id && a.project.current(selection) &&
                    encode_score(a.project.sheet()->data()) == sheet,
                "removed folder left a stale pane or lost live ink");
        stage = "file selection, copy modifier and rename preview";
        for (auto name : {"Source", "Dest"}) {
            click(FileNew);
            text(name);
            click(FileConfirm);
            settle();
        }
        for (auto name : {"C_0001.txt", "C_0002.txt", "C_0003.txt", "C_0004.txt"}) {
            write_file_atomic(tmp / name, ascii(name));
            a.import_file_item("Source", tmp / name);
        }
        settle();
        tap(pos("Source"));
        tap(right_pos("Dest"));
        auto emit = [&](Input type, P where, unsigned mods) {
            ui::Event e{type, Device::Mouse, 3};
            e.position = where;
            e.modifiers = mods;
            e.button = 1;
            s().dispatch(e);
        };
        auto chooseFile = [&](const fs::path& name, unsigned mods) {
            auto at = pos(name);
            emit(Input::Down, at, mods);
            emit(Input::Up, at, mods);
            if (a.rebuild)
                layout();
        };
        chooseFile("C_0001.txt", 0);
        chooseFile("C_0003.txt", ui::Command);
        require(state.count() == 2 && state.contains("C_0001.txt") && !state.contains("C_0002.txt"),
                "nonadjacent Command selection");
        chooseFile("C_0001.txt", ui::Control);
        require(state.count() == 1 && state.selected == "C_0003.txt", "Control toggle");
        chooseFile("C_0001.txt", 0);
        chooseFile("C_0003.txt", ui::Shift);
        require(state.count() == 3 && state.contains("C_0002.txt") && state.second.count() == 0,
                "shift did not select a pane-local range");
        key(Key::Down, ui::Shift);
        require(state.count() == 4, "shift arrow lost its anchor");
        key(Key::Up, ui::Shift);
        require(state.count() == 3, "shrinking the selection did not release the end");
        auto right = center(s().bounds(FileListRight));
        emit(Input::Down, pos("C_0002.txt"), 0);
        emit(Input::Move, right, 0);
        key(Key::Alt, ui::Alt);
        require(state.drag && state.drag->copy && state.count() == 3, "copy modifier did not update during drag");
        image("files-copy-selection");
        emit(Input::Up, right, ui::Alt);
        if (a.rebuild)
            layout();
        settle();
        require(state.second.count() == 3 && state.second.rows->size() == 3 && state.rows->size() == 4 &&
                    read_file(a.project.root() / "Dest/C_0002.txt") == ascii("C_0002.txt"),
                "copying the selection lost source files");
        key(Key::F2);
        require(state.rename.has_value() && s().contains(RenameMatch), "open batch rename");
        auto field = [&](Id id, std::string value) {
            s().set_text(id, value);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        auto select = [&](Id id, int index) {
            s().set_value(id, index);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        field(RenameMatch, "C_");
        field(RenameText, "Cr_");
        select(RenameNumbers, 1);
        field(RenameStart, "4");
        require(state.rename->preview.changed == 3 && state.rename->preview.rows.front().name == "Cr_0005.txt" &&
                    state.rename->preview.rows.back().name == "Cr_0007.txt",
                "numeric offset preview incorrect");
        image("files-rename");
        select(RenameNumbers, 2);
        require(!s().get(FileConfirm).enabled && state.rename->preview.conflicts == 3, "duplicate target accepted");
        image("files-conflict");
        select(RenameNumbers, 1);
        click(FileConfirm);
        settle();
        require(state.second.count() == 3 && state.second.contains("Cr_0006.txt") &&
                    read_file(a.project.root() / "Dest/Cr_0005.txt") == ascii("C_0001.txt") &&
                    read_file(a.project.root() / "Dest/Cr_0007.txt") == ascii("C_0003.txt"),
                "batch action disagreed with preview");
        key(Key('A'), ui::Control);
        require(state.current().count() == 3, "select all");
        click(FileDelete);
        click(FileConfirm);
        settle();
        require(state.second.rows->empty() && state.rows->size() == 4, "multi-delete touched the wrong pane");
        click(FileRoot);
        settle();
        click(FileRootRight);
        settle();
        click(FileSplit);
        settle();
        require(!state.split && !s().contains(FileRowsRight), "closing split left an interactive pane");
        click(SheetToggle);
        require(a.xview.open && !state.open && s().contains(SheetGrid), "file to grid");
        click(FileMode);
        settle();
        click(FileDone);
        require(s().contains(Canvas) && !state.open && !a.xview.open, "file to drawing");
        auto project = Project::open(path);
        require(project.drawings().size() == 6 && project.drawings()[4].number == "a0.5" &&
                    encode_score(project.sheet()->data()) == sheet,
                "file actions failed to persist in ZIP");
    }
    void frame_guides() {
        stage = "camera guides and peg holes follow the editing view";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto project = Project::create(1500, 1000, 144, 1, true);
        auto& data = project.active().document->data;
        auto& paper = data.base;
        paper.frame_mode = 1;
        paper.lengths[4].value = 1260;
        paper.lengths[5].value = 750;
        for (int i = 6; i <= 9; ++i)
            paper.lengths[i].value = 65;
        for (int i = 10; i <= 13; ++i)
            paper.lengths[i].value = 50;
        LayerCreateOptions options;
        options.family = 0x40001000;
        auto owner = make_layer(paper, options);
        auto camera = make_plane(owner, 0x40002008);
        camera.specific = encode_frame_parameters({{743, 528}, 72, 12});
        owner.planes.push_back(std::move(camera));
        data.layers.push_back(std::move(owner));
        a.load(std::move(project));
        a.reset_view();
        layout();
        wait_for_drawings();
        s().paint();
        const auto key = a.project.key(a.project.active_id());
        auto guides = [&] {
            ui::Frame f;
            ui::Painter paint(f, {-10000, -10000, 20000, 20000});
            a.paint_guides(paint);
            return f;
        };
        auto check = [&] {
            auto f = guides();
            auto hit = [&](float x, float y) {
                auto pos = a.paper_transform.map({a.paper.x + x * a.paper.w / 1500, a.paper.y + y * a.paper.h / 1000});
                return std::ranges::any_of(f.draws, [&](auto& draw) {
                    return std::hypot(draw.transform.offset.x - pos.x, draw.transform.offset.y - pos.y) < .9f;
                });
            };
            const auto c = frame_geometry(data, {1, 1}).corners.front();
            require(hit(65, 65) && hit(120, 125) && hit(750, 472) && hit(c.x, c.y),
                    "missing crop, origin, center tick or camera");
            require(hit(750, 68) && hit(138, 76) && hit(1362, 76),
                    "peg layout does not follow paper DPI and frame origin");
            require(hit(184, 175), "missing rounded safe area");
        };
        check();
        image("paper-guides");
        a.menu_action("VIEW_LAYER_CAMERAFRAME");
        layout();
        require(guides().draws.empty() && !Preferences::read(a.opts.settings).paper_guides && a.project.current(key) &&
                    data.layers[1].common.flags[1],
                "view command edited drawing or failed to hide guides");
        a.menu_action("VIEW_LAYER_CAMERAFRAME");
        a.mirror(true);
        a.rotate(25);
        layout();
        s().paint();
        check();
        image("paper-guides-rotated");
        require(a.project.current(key) && Preferences::read(a.opts.settings).paper_guides,
                "view toggle dirtied artwork or did not persist");
        a.mirror(true);
        a.reset_view();
        layout();
    }
    void drawing_proof() {
        stage = "sample drawing, playback and zoomed export profiles";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.reset_view();
        layout();
        wait_for_drawings();
        s().paint();
        image("drawing-canvas", 2);
        a.preview_cel();
        wait_motion();
        a.playing = false;
        image("drawing-motion", 2);
        a.leave_motion();
        layout();
        wait_for_drawings();
        a.open_finish();
        layout();
        click(23819);
        auto& dialog = a.finishing;
        auto render = [&] {
            a.poll_finish();
            if (dialog.preview.valid())
                dialog.preview.wait();
            a.poll_finish();
            for (int i = 0; i < 3; ++i) {
                for (auto& part : dialog.detail)
                    if (part.rendering.valid())
                        part.rendering.wait();
                a.poll_finish();
            }
            if (a.rebuild)
                layout();
            if (!a.finish_pictures[1])
                throw std::runtime_error("no finished output " + dialog.error);
        };
        render();
        image("proof-fit", 2);
        click(23863);
        click(23863);
        click(23863);
        for (auto mode : {1, 2, 0}) {
            auto handler = s().get(23831).on_event;
            s().set_value(23831, mode);
            handler(s(), 23831, {Input::Change});
            layout();
            render();
            image("proof-" + std::to_string(mode), 2);
        }
        click(23870);
        click(SettingsDiscard);
        click(23870);
    }
    void local_browser() {
        stage = "no-project browser and native file actions";
        auto root = fs::canonical(tmp) / "Desktop";
        fs::create_directories(root / "Other");
        const auto native = root / "Shot";
        auto source = cut();
        (void)source.publish_cut(native, animation).get();
        write_file_atomic(root / "X0001.txt", ascii("one"));
        write_file_atomic(root / "X0002.txt", ascii("two"));
        a.set_compact(false);
        a.preferences_.history = {true, HistoryOptions::all};
        a.configure_history();
        while (a.project_serial) {
            require(!a.busy(), "test fixture still writing");
            a.close_session();
        }
        layout();
        require(a.home.visible && s().contains(HomeFiles), "no browser on startup");
        image("home-files");
        a.home_files.directory = root;
        click(HomeFiles);
        auto& files = a.file_view;
        auto settle = [&] {
            for (int n = 0; n < 14; ++n) {
                if (files.scan.valid())
                    files.scan.wait();
                if (files.second.scan.valid())
                    files.second.scan.wait();
                if (files.writing.valid())
                    files.writing.wait();
                a.poll_file_views();
                if (a.rebuild)
                    layout();
                if (files.conflict() ||
                    (files.pending.empty() && !files.writing.valid() && !files.scan.valid() && !files.dirty &&
                     (!files.split || (!files.second.scan.valid() && !files.second.dirty))))
                    return;
            }
            throw std::runtime_error("native file operation did not settle " + files.status);
        };
        settle();
        require(!a.project_serial && files.standalone && files.rows && files.rows->size() == 4 &&
                    !s().contains(FileChange) && s().contains(FileExternal),
                "opening files created a project");
        click(FileSplit);
        a.browse_pane(true, root / "Other");
        layout();
        settle();
        files.right = false;
        files.choose("X0001.txt");
        files.choose("X0002.txt", ui::Shift);
        layout();
        image("home-browser");
        key(Key::F2);
        auto edit = [&](Id id, std::string value) {
            s().set_text(id, std::move(value));
            auto handler = s().get(id).on_event;
            handler(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        edit(RenameMatch, "X");
        edit(RenameText, "Y_");
        click(FileConfirm);
        settle();
        require(fs::exists(root / "Y_0001.txt") && files.count() == 2 && !fs::exists(root / "cfinfo.cf6"),
                "browser modified registrations or lost multi-selection");
        a.menu_action("EDIT_UNDO");
        settle();
        require(fs::exists(root / "X0001.txt") && !fs::exists(root / "Y_0001.txt"), "home browser undo");
        a.menu_action("EDIT_REDO");
        settle();
        require(read_file(root / "Y_0002.txt") == ascii("two"), "home browser redo");
        files.choose("Other");
        layout();
        click(FileRename);
        edit(RenameText, "Archive");
        click(FileConfirm);
        settle();
        require(fs::is_directory(root / "Archive") && files.second.directory == root / "Archive" && files.second.rows &&
                    files.second.rows->empty(),
                "other pane retained renamed directory");
        a.menu_action("EDIT_UNDO");
        settle();
        require(files.second.directory == root / "Other", "other pane did not follow undo");
        click(FileDone);
        require(a.home.visible && !a.project_serial && !files.standalone && s().contains(HomeFiles),
                "leaving browser did not return home");
        a.menu_action("STUDIO_FILES");
        settle();
        require(files.standalone && root == files.directory, "file menu lost the native path");
        auto it = std::ranges::find(*files.rows, "Shot", &ProjectFiles::Entry::name);
        require(it != files.rows->end(), "missing project folder");
        auto box = s().bounds(FileRows);
        ui::Event context{Input::Down, Device::Mouse, 8};
        context.position = {box.x + 66, box.y + 18 + 37 * float(it - files.rows->begin())};
        context.button = 3;
        s().dispatch(context);
        require(s().popup() == FileRows, "no native folder context menu");
        image("home-open-folder");
        key(Key::Down);
        key(Key::Return);
        require(a.opening.valid(), "Open folder as project did not use the project reader");
        a.opening.wait();
        if (a.home.reading.valid())
            a.home.reading.wait();
        a.idle();
        layout();
        require(!a.home.visible && a.project_serial && a.project.root() == native && a.project.drawings().size() == 4,
                "folder action did not open the selected cut");
        a.show_files();
        a.split_files(true);
        a.browse_pane(true, root / "Other");
        settle();
        require(files.second.external() && !files.external(), "project and OS pane locations are not independent");
        a.browse_pane(false, native / "Inbetween/A");
        settle();
        require(files.directory == "Inbetween/A", "native project path bypassed the registration-aware route");
        auto item = std::ranges::find(*files.rows, "A1.dga", &ProjectFiles::Entry::name);
        require(item != files.rows->end(), "unavailable source drawing");
        a.move_file_item(false, *item, {true, files.second.directory, {}});
        settle();
        require(read_file(root / "Other/A1.dga") == read_file(native / "Inbetween/A/A1.dga") &&
                    a.project.drawings().size() == 4,
                "a cross-boundary drop lost a project file");
        image("project-local-panes");
        a.show_files(false);
        layout();
    }
    void export_names() {
        stage = "preview, override and apply export names";
        a.set_compact(false);
        a.load(cut());
        layout();
        wait_for_drawings();
        const auto original = a.project.active().name;
        auto field = [&](Id id, std::string text) {
            s().set_text(id, std::move(text));
            auto handler = s().get(id).on_event;
            handler(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        auto edit = [&](Id button) {
            click(button);
            require(a.export_rename && a.export_rename->preview.rows.size() == 4, "no preview for selected films");
            field(RenameMatch, "A");
            field(RenameText, "Cr_");
            auto rows = s().bounds(RenamePreviewRows);
            P pt{rows.x + rows.w * .65f, rows.y + 45};
            pointer(Input::Down, Device::Mouse, pt);
            pointer(Input::Up, Device::Mouse, pt);
            if (a.rebuild)
                layout();
            require(s().contains(RenameIndividual), "missing single result override");
            field(RenameIndividual, button == RenameFinish ? "Cr_0001" : "Cr_1");
            require(!s().get(FileConfirm).enabled && a.export_rename->preview.conflicts == 2,
                    "conflicting export names accepted");
            field(RenameIndividual, "Cover_0199");
            image(button == RenameFinish ? "finish-names" : "delivery-names");
            click(FileConfirm);
            require(!a.export_rename && s().get(button).selected, "export names did not return to export panel");
            click(button);
            click(RenameReset);
            require(!a.export_rename->preview.changed, "reset failed");
            click(FileSkip);
            require(s().get(button).selected, "cancelling changed saved rules");
        };
        a.menu_action("FILE_EXPORT_FINISH");
        layout();
        edit(RenameFinish);
        a.finishing.parent = tmp;
        a.finishing.name = "renamed-finish";
        a.start_finish();
        if (!a.finish_job.writing.valid())
            throw std::runtime_error(a.finishing.error);
        a.finish_job.writing.wait();
        a.poll_finish();
        require(fs::exists(tmp / "renamed-finish/A/Cr_0001.tga") && fs::exists(tmp / "renamed-finish/A/Cover_0199.tga"),
                "finish export ignored preview");
        a.cut_page(CutPage::Export);
        layout();
        edit(RenameDelivery);
        a.cut.fields[0] = "renamed-copy";
        a.cut.parent = tmp;
        a.publish_cut();
        a.cut.job.wait();
        a.finish_publish();
        require(fs::exists(tmp / "renamed-copy/Inbetween/A/Cr_1.dga") &&
                    fs::exists(tmp / "renamed-copy/Inbetween/A/Cover_0199.dga") && a.project.active().name == original,
                "delivery names differed from preview");
        a.cut_page(CutPage::None);
        layout();
    }
    void finish_controls() {
        stage = "finished cut profiles and background snapshot";
        a.choose_layout(StudioLayout::standard());
        a.set_compact(false);
        a.load(cut());
        a.choose_tool(Tool::Pen, {});
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .48f);
        auto key = a.project.key(a.project.active_id());
        a.menu_action("FILE_EXPORT_FINISH");
        layout();
        auto& d = a.finishing;
        require(d.visible && d.draft.format == finish::Format::Tga && s().get(23825).selected, "finish defaults");
        d.parent = tmp;
        d.name = "Finish";
        layout();
        image("finish-options");
        click(23819);
        require(d.details && d.group == finish::Group::Animation, "animation export settings");
        click(23850);
        click(23852);
        click(23863);
        for (unsigned i = 0; i < 6 && !a.finish_pictures[1]; ++i) {
            a.poll_finish();
            if (d.preview.valid())
                d.preview.wait();
            a.poll_finish();
            if (a.rebuild)
                layout();
        }
        if (!a.finish_pictures[0] || !a.finish_pictures[1])
            throw std::runtime_error("finish preview: " + d.error);
        require(s().get(23862).kind == ui::Kind::Slider && a.finish_zoom == 2, "finish zoom slider or plus");
        const auto zoom = s().bounds(23862);
        auto drag_zoom = [&](float fraction, double expected) {
            P pt{zoom.x + 8 + (zoom.w - 16) * fraction, zoom.y + zoom.h / 2};
            pointer(Input::Down, Device::Mouse, pt);
            require(std::abs(a.finish_zoom - expected) < .0001, "exponential zoom did not update during drag");
            pointer(Input::Up, Device::Mouse, pt);
        };
        drag_zoom(0, .5);
        require(a.finish_pan == P{} && s().get(23864).text == "50%", "small zoom pan or label");
        drag_zoom(1, 32);
        require(s().get(23864).text == "3200%", "zoom maximum");
        a.poll_finish();
        auto& detail = d.detail[0];
        require(detail.rendering.valid() && !d.detail[1].rendering.valid(),
                "only the original vector drawing should redraw above native resolution in binary mode");
        for (int i = 0; i < 3 && detail.rendering.valid(); ++i) {
            detail.rendering.wait();
            a.poll_finish();
        }
        require(detail.image && detail.image->width == unsigned(detail.region.area.width * detail.region.scale) &&
                    detail.region.area.width < a.project.active().document->data.base.width(),
                "zoom did not re-render the visible vector region");
        drag_zoom(.5, 4);
        auto left = center(s().bounds(23858)), right = center(s().bounds(23859));
        ui::Event wheel{Input::Wheel, Device::Mouse};
        wheel.position = {right.x + 34, right.y};
        wheel.wheel.y = 2;
        const auto scroll = s().scroll_y(23802);
        s().dispatch(wheel);
        require(a.finish_zoom > 4 && s().scroll_y(23802) == scroll &&
                    std::abs((34 - a.finish_pan.x) / a.finish_zoom - 34. / 4) < .001,
                "wheel lost cursor anchor or scrolled the dialog");
        ui::Event magnify{Input::Magnify, Device::Trackpad};
        magnify.position = left;
        magnify.wheel.y = .5f;
        const auto prior = a.finish_zoom;
        s().dispatch(magnify);
        require(a.finish_zoom == prior * .5 && s().get(23858).accepts_trackpad && s().get(23859).accepts_trackpad,
                "trackpad magnification missed a preview pane");
        click(23865);
        auto touch = [&](Input phase, int pointer_id, float dx) {
            pointer(phase, Device::Touch, {right.x + dx, right.y}, pointer_id);
        };
        touch(Input::Down, 911, -25);
        touch(Input::Down, 912, 25);
        touch(Input::Move, 911, -75);
        touch(Input::Move, 912, 75);
        touch(Input::Up, 911, -75);
        touch(Input::Up, 912, 75);
        require(std::abs(a.finish_zoom - 3) < .001 && !d.pinch, "touch pinch did not update zoom");
        pointer(Input::Down, Device::Touch, left, 913);
        pointer(Input::Move, Device::Touch, {left.x + 16, left.y + 15}, 913);
        pointer(Input::Up, Device::Touch, {left.x + 16, left.y + 15}, 913);
        require(a.finish_pan == P{16, 15}, "synchronised touch pan");
        click(23865);
        require(a.finish_zoom == 1 && a.finish_pan == P{}, "fit did not reset both views");
        const auto original = a.finish_pictures[0], old_result = a.finish_pictures[1];
        auto width = s().bounds(23833);
        auto pt = P{width.x + width.w - 8, width.y + width.h * .5f};
        pointer(Input::Down, Device::Mouse, pt);
        a.poll_finish();
        require(s().captured() == 23833 && d.preview.valid(), "preview deferred until slider release");
        d.preview.wait();
        a.poll_finish();
        require(a.finish_pictures[0] == original && a.finish_pictures[1] && a.finish_pictures[1] != old_result &&
                    d.draft.style[2].vector_level == 255 && s().captured() == 23833,
                "live width preview reset the source or capture");
        auto wide = a.finish_pictures[1];
        pointer(Input::Move, Device::Mouse, {width.x + 8, pt.y});
        a.poll_finish();
        pointer(Input::Move, Device::Mouse, {width.x + width.w * .45f, pt.y});
        pointer(Input::Move, Device::Mouse, pt);
        pointer(Input::Up, Device::Mouse, pt);
        for (int i = 0; i < 3 && (d.preview.valid() || d.preview_pending); ++i) {
            if (d.preview.valid())
                d.preview.wait();
            a.poll_finish();
        }
        require(!d.preview_pending && !d.preview.valid() &&
                    a.finish_pictures[1]->levels[0]->rgba == wide->levels[0]->rgba,
                "an older width result replaced the final drag position");
        click(23863);
        image("finish-compare");
        click(23871);
        require(!d.details && d.draft.style[2].change_main && !d.draft.style[1].change_main,
                "settings leaked between groups");
        click(23819);
        click(23850);
        click(23870);
        click(SettingsDiscard);
        require(d.draft.style[2].change_main, "cancelled changes remained in profile");
        click(23871);
        if (!a.finish_job.writing.valid())
            throw std::runtime_error("no background finish task: " + d.error);
        a.show_panel(Panel::Tasks);
        layout();
        require(!a.panels.all(23890).empty(), "no finish status");
        a.finish_job.writing.wait();
        a.poll_finish();
        if (!a.finish_job.result)
            throw std::runtime_error(a.finish_job.error);
        require(a.finish_job.result->pictures == 4 && fs::exists(tmp / "Finish/A/A0001.tga") &&
                    fs::exists(tmp / "Finish/C-001-0001.tsf") && a.project.current(key) &&
                    a.project.active().document->can_undo(),
                "background export lost a drawing, sheet or unsaved edits");
        require(Preferences::read(a.opts.settings).finish_export == d.draft, "finish preferences did not round-trip");
        a.finish_job = {};
    }
    void movie_controls() {
        stage = "background video settings and export interval";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        layout();
        wait_for_drawings();
        const auto previous = a.preferences_.video_export;
        a.preferences_.video_export = {};
        a.preferences_.video_export.directory = tmp;
        a.range_begin = 3;
        a.range_end = 11;
        a.open_motion_options();
        layout();
        click(23631);
        require(s().get(23624).selected && s().get(23606).selected && !s().get(23608).selected,
                "video default must be original timing, full and silent");
        click(23607);
        click(23625);
        require(a.movie_dialog.draft.timeline && s().get(23607).selected && a.movie_dialog.first == 3 &&
                    a.movie_dialog.last == 11 && a.movie_dialog.draft.show_shadow == a.draft_shadow,
                "changing movie source lost playback range or live shadow choice");
        image("movie-playback-source");
        click(23604);
        click(23616);
        click(23611);
        click(23613);
        s().set_text(23610, "Preview");
        s().get(23610).on_event(s(), 23610, {Input::Change});
        click(23622);
        auto job = a.movies.status();
        require(job && job->total == 9 && job->file.extension() == ".avi" &&
                    job->file.filename().string().find("Preview_LO") != std::string::npos,
                "movie range or name");
        require(Preferences::read(a.opts.settings).video_export == a.preferences_.video_export,
                "movie preferences lost on read");
        a.show_panel(Panel::Tasks);
        layout();
        auto controls = a.panels.all(23641);
        require(!controls.empty(), "missing export cancellation in background tasks");
        click(controls.front());
        while (a.movies.busy()) {
            a.poll_movies();
            std::this_thread::yield();
        }
        require(job->state == MovieStatus::State::Cancelled || job->state == MovieStatus::State::Complete,
                "cancellation race left an incomplete job");
        a.preferences_.video_export = previous;
        a.preferences_.save(a.opts.settings);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void reference_library() {
        stage = "reference gallery, subview selection and color replacement";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        CutSpec spec;
        spec.width = 64;
        spec.height = 48;
        spec.frames = 12;
        spec.drawings = 3;
        spec.hold = 3;
        spec.vector = false;
        auto fixture = Project::create_cut(spec);
        const auto red = Pixel::rgba8(255, 20, 50), green = Pixel::rgba8(50, 235, 22);
        for (const auto& drawing : fixture.drawings()) {
            auto* plane = drawing.document->data.active_plane();
            plane->raster->set_pixel(1, 2, red);
            plane->pixels_changed = true;
        }
        a.load(std::move(fixture));
        layout();
        wait_for_drawings();
        auto& desk = a.panels.layout;
        auto id = desk.first(Panel::Subview);
        require(id && a.panels.control(id, SubviewImage), "reference subview missing");
        auto wait_gallery = [&] {
            while (a.gallery.task.valid()) {
                a.gallery.task.wait();
                a.poll_gallery();
                if (a.rebuild)
                    layout();
            }
        };
        wait_gallery();
        auto& v = desk.panels.at(id);
        // Start with one finger already panning. The second finger must
        // anchor a new pinch to the current drawing subview, never the main one.
        v.subview_mode = SubviewMode::Drawing;
        v.zoom = 1;
        v.pan = {};
        v.pick_color = false;
        layout();
        const auto canvas = a.panels.control(id, SubviewImage).value();
        const auto anchor = center(s().bounds(canvas));
        const auto original_view = a.zoom;
        const auto original_angle = a.angle;
        pointer(Input::Move, Device::Mouse, anchor);
        a.dispatch_shortcut("VIEW_ZOOMIN");
        a.dispatch_shortcut("VIEW_ROTATE_RIGHT_5");
        require(v.zoom == 1.25 && v.rotation == 5 && a.zoom == original_view && a.angle == original_angle,
                "view commands escaped the hovered subview");
        ui::Event turn{Input::Rotate, Device::Trackpad};
        turn.rotation = 25;
        turn.position = anchor;
        s().dispatch(turn);
        require(v.rotation == 30 && a.angle == original_angle, "trackpad rotation escaped the subview");
        s().focus(canvas);
        pointer(Input::Move, Device::Mouse, center(a.canvas_view));
        a.dispatch_shortcut("VIEW_ROTATE_LEFT_5");
        require(v.rotation == 30 && a.angle == original_angle - 5, "focus incorrectly retained subview navigation");
        a.set_view_angle(original_angle);
        pointer(Input::Move, Device::Mouse, anchor);
        a.dispatch_shortcut("VIEW_WHOLE");
        require(v.rotation == 0 && v.zoom == 1 && v.pan == P{}, "fit did not reset only the hovered subview");
        key(Key::Space);
        pointer(Input::Down, Device::Mouse, anchor);
        pointer(Input::Move, Device::Mouse, {anchor.x + 14, anchor.y + 5});
        pointer(Input::Up, Device::Mouse, {anchor.x + 14, anchor.y + 5});
        ui::Event release_hand{Input::KeyUp, Device::Keyboard};
        release_hand.key = Key::Space;
        a.keyboard(release_hand);
        require(v.pan == P{14, 5}, "space hand did not pan subview");
        v.pan = {};
        auto finger = [&](Input phase, unsigned pointer_id, float dx) {
            pointer(phase, Device::Touch, {anchor.x + dx, anchor.y}, pointer_id);
        };
        finger(Input::Down, 1, -32);
        finger(Input::Move, 1, -24);
        require(v.pan.x == 8, "single finger failed to pan drawing subview");
        finger(Input::Down, 2, 24);
        finger(Input::Move, 1, -48);
        finger(Input::Move, 2, 48);
        finger(Input::Up, 2, 48);
        finger(Input::Up, 1, -48);
        require(v.zoom == 2 && v.pan.x == 16 && a.zoom == original_view && !a.page_images.pinch &&
                    !s().contacts_active(),
                "drawing pinch rejected or changed the main viewport");
        v.pan = {};
        v.zoom = 1;
        s().focus(canvas);
        auto before_focus_change = a.status;
        layout();
        require(a.status == before_focus_change, "subview focus loss reported a rendering error");
        auto drop = [&](fs::path path, bool copy) {
            a.preferences_.store_references = copy;
            auto target = a.panels.control(id, SubviewImage).value();
            auto center_at = center(s().bounds(target));
            require(s().hit(center_at) == target, "reference image is not visible");
            auto name = path.u8string();
            a.drop_file({std::string(name.begin(), name.end()), center_at, 0, {}});
            wait_gallery();
            require(v.subview_mode == SubviewMode::Picture && v.image_id, "drop did not select imported image");
            return v.image_id;
        };
        Raster image(8, 8);
        for (int i = 0; i < 64; ++i)
            image.set_pixel(i % 8, i / 8, i % 8 >= 4 ? red : green);
        auto f = tmp / fs::path(u8"测试-01.png"), g = tmp / "other.png";
        write_file_atomic(f, encode_png(image));
        write_file_atomic(g, encode_png(image));
        auto link = drop(f, false);
        auto copy = drop(g, true);
        require(copy != link && a.gallery.library.entries().size() == 2, "two dropped images must be retained");
        fs::remove(g);
        auto again = media::Gallery::open(a.opts.settings.parent_path());
        require(again.entries().size() == 2 && again.find(copy)->stored && !again.find(link)->stored &&
                    again.load(copy).image.picture->rgba.at(4 * 5) == 255,
                "stored original did not survive relaunch");
        click(a.panels.control(id, 845).value(), Device::Mouse);
        require(v.pick_color, "sample switch");
        auto hit = center(s().bounds(a.panels.control(id, SubviewImage).value()));
        v.zoom = 1.5;
        v.pan = {17, 9};
        hit.x += 32;
        hit.y += 12;
        pointer(Input::Down, Device::Mouse, hit);
        pointer(Input::Up, Device::Mouse, hit);
        require(a.ink_colors[a.ink_index] == 0xff1432, "zoomed sample missed source pixel");
        layout();
        click(*a.panels.control(id, 840), Device::Mouse);
        wait_gallery();
        require(v.image_id == link && a.gallery.images.contains(link) && !a.gallery.images.contains(copy),
                "previous image navigation retained unused pixels");
        click(*a.panels.control(id, 20801), Device::Mouse);
        require(v.subview_mode == SubviewMode::Sheet && !a.xview.open, "subview switched main editor");
        click(SheetToggle, Device::Mouse);
        click(*a.panels.control(id, 20802), Device::Mouse);
        wait_gallery();
        require(a.xview.open && v.subview_mode == SubviewMode::Picture, "main editor switched subview");
        click(SheetToggle, Device::Mouse);
        a.timeline_selection = {{0, 0}, {0, 1}, {0, 3}};
        a.open_replace();
        layout();
        require(a.replacement && !a.replacement->selected, "incorrect default range");
        click(20844, Device::Mouse);
        a.replacement->source = "#FF1432";
        a.replacement->destination = "#32EB16";
        a.replace_preview();
        require(a.replacement->job.valid(), "no replacement preview");
        a.replacement->job.wait();
        a.poll_replace();
        auto pixel = [&](int n) { return a.project.drawings()[n].document->data.active_plane()->raster->pixel(1, 2); };
        require(a.replacement->preview && a.replacement->drawings.size() == 2 && pixel(0) == red && pixel(1) == red,
                "selection deduplication or preview modified a source");
        a.publish_replacement();
        layout();
        wait_for_drawings();
        require(!a.replacement && pixel(0) == green && pixel(1) == green && pixel(2) == red, "replacement scope");
        a.project.drawings()[0].document->undo();
        require(pixel(0) == red && pixel(1) == green, "per-drawing undo after bulk replacement");
        auto file = tmp / "recolored.star";
        (void)a.project.publish_cut(file, animation).get();
        auto copy_project = Project::open(file);
        require(copy_project.drawings()[1].document->data.active_plane()->raster->pixel(1, 2) == green,
                "reopen replaced color");
        again.remove(link);
        require(fs::is_regular_file(f) && !again.find(link), "removing link deleted original file");
        again.remove(copy);
        a.preferences_.store_references = false;
        stage = "multi-item gallery popover and temporary provider folders";
        a.gallery.library = std::move(again);
        const auto folder = tmp / "staged-sources";
        const auto child = folder / "LO" / "A1.png";
        fs::create_directories(child.parent_path());
        fs::copy_file(f, child);
        fs::copy_file(f, folder / ".hidden.png");
        fs::copy_file(f, folder / "unrelated.bin");
        auto stored = media::StageCatalog::keep_source(folder, tmp / "stage-copy");
        require(fs::is_regular_file(stored / "LO" / "A1.png") && !fs::exists(stored / ".hidden.png") &&
                    !fs::exists(stored / "unrelated.bin"),
                "temporary stage source copied non-artwork");
        refused([&] { media::StageCatalog::keep_source(folder, tmp / "stage-copy"); },
                "provider overwrote a previous stage source");
        auto lease = std::make_shared<int>(7);
        a.open_reference_image(id);
        layout();
        require(s().modal() == ImageFlyout && s().contains(ImageFolder), "gallery chooser lacked a folder source");
        const auto zone = center(s().bounds(ImageDrop));
        a.drop_file({utf8(folder), zone, 0, lease, ui::DroppedFile::Phase::File, 2, 0});
        require(a.image_chooser && !a.gallery.task.valid(), "partial gallery drop started an import");
        a.drop_file({utf8(f), zone, 0, lease, ui::DroppedFile::Phase::File, 2, 1});
        require(!a.image_chooser && a.gallery.task.valid() && lease.use_count() > 1, "mixed drop lost its provider");
        wait_gallery();
        fs::remove_all(folder);
        auto reloaded = media::Gallery::open(a.opts.settings.parent_path());
        require(reloaded.entries().size() == 2 && lease.use_count() == 1 &&
                    std::ranges::any_of(reloaded.entries(),
                                        [](const auto& entry) { return entry.folder == "staged-sources/LO"; }),
                "gallery did not finish both items or lost the subfolder");
        for (const auto& entry : reloaded.entries())
            require(entry.stored && reloaded.load(entry.id).image.picture->width == 8,
                    "temporary source was linked after the provider closed");
        auto stages = media::StageCatalog::scan({{stored}}, {});
        require(stages.files.size() == 1 && stages.files[0].role == FilmStage::Layout,
                "staged reference did not retain its role");
        a.choose_layout(StudioLayout::standard());
    }
    void checked_fill() {
        stage = "reference the checked vector plane without including its siblings";
        auto p = Project::create(400, 200, 144, 1, true);
        auto& doc = *p.active().document;
        auto& data = doc.data;
        auto vi = std::size_t(data.current_layer);
        auto& drawing = data.layers.at(vi);
        const auto main = std::size_t(drawing.current_plane);
        auto color = std::ranges::find(drawing.planes, 0x21220001u, &Plane::family);
        require(color != drawing.planes.end(), "no trace color plane");
        const auto red = std::size_t(color - drawing.planes.begin());
        auto draw = [&](auto plane, double x) {
            p.select_plane(vi, plane);
            StrokeOptions box;
            box.tool = Tool::Figure;
            box.process = ProcessSettings::from(*recipe("studio/figures/box"));
            box.process.diameter = 6;
            box.input_path = std::make_shared<const std::vector<ToolPoint>>(
                std::initializer_list<ToolPoint>{{x, 62}, {x + 83, 139}});
            Gesture ink(p, box, {{x, 62}, 1});
            require(ink.finish({{x + 83, 139}, 1}), "reference outline missing");
        };
        draw(main, 64);
        draw(red, 232);
        doc.insert_layer(0, make_layer(data.base, {}), "Underpaint");
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        a.load(std::move(p));
        a.toggle_art(vi + 1, red);
        a.choose_tool(Tool::FillRegion, "studio/fillRegion/checked");
        a.set_color(0x345678);
        layout();
        wait_for_drawings();
        s().paint();
        auto at = [&](float x, float y) { return P{a.paper.x + x * a.paper.w / 400, a.paper.y + y * a.paper.h / 200}; };
        auto loop = [&] {
            pointer(Input::Down, Device::Pen, at(22, 14));
            for (auto p : {at(378, 14), at(378, 183), at(22, 183)})
                pointer(Input::Move, Device::Pen, p);
            pointer(Input::Up, Device::Pen, at(22, 14));
            layout();
            wait_for_drawings();
            s().paint();
        };
        loop();
        auto alpha = [&](int x) { return data.active_plane()->raster->pixel(x, 92).a; };
        image("ink-selected");
        require(alpha(265) && !alpha(97) && !alpha(190), "fill ignored a checked colour plane");
        a.command(RETAS_UNDO);
        a.toggle_art(vi + 1, {});
        layout();
        wait_for_drawings();
        s().paint();
        loop();
        require(alpha(265) && alpha(97) && !alpha(190), "whole layer did not include both contours");
        a.command(RETAS_UNDO);
        a.reset_art_checks();
        layout();
    }
    void ink_history_preview() {
        stage = "undo and redo present the correct pixels before a fresh renderer result";
        const auto prior_policy = a.opts.cache_bytes;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& item : brush::builtins())
            a.keys.add_brush(item, a.options);
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        constexpr int w = 640, h = 360;
        const Rect page{0, 0, w, h};
        for (bool vector : {true, false}) {
            auto p = Project::create(w, h, 144, 2, vector);
            auto& layer = p.active().document->data.layers.front();
            if (vector) {
                layer.family = 0x24400000;
                layer.common.flags[4] = 1;
                layer.common.opacity = 50;
                layer.common.color = 0xffffffffffffcb20ull;
            } else {
                layer.appearance.group = 22;
                p.active().document->data.groups = {{21, 0, 0, "Outer", 0, 58}, {22, 21, 0, "Inner", 0, 67}};
            }
            auto owner = p.active_id(), ref = p.drawings().back().id;
            p.activate(ref);
            if (vector) {
                Gesture pen(p, StrokeOptions{}, {{36, 150}, .6});
                for (int x = 40; x < 604; x += 7)
                    pen.feed({{double(x), 160}, 1});
                require(pen.finish({{610, 160}, .8}), "reference stroke failed");
            }
            p.activate(owner);
            p.reference(std::array{ref}, ReferenceScope::Drawing);
            a.load(std::move(p));
            a.reset_view();
            a.set_canvas_antialias(true);
            a.select_tool(vector ? Tool::Pen : Tool::Brush);
            layout();
            wait_for_drawings();
            s().paint();
            auto& c = a.cache.at(owner);
            auto& doc = *a.project.active().document;
            auto oracle = [&]() {
                PreviewOptions options;
                options.drawing_vector_antialias = a.preferences_.canvas_antialias;
                PreviewScene rendered(doc.data, nullptr, nullptr, options);
                auto all = rendered.render_layers(page).pixels();
                layer_references(all, page, a.references());
                return picture(all, w, h, rendered.background());
            };
            auto shown = [&]() {
                if (a.rebuild)
                    layout();
                s().invalidate(Canvas);
                s().paint();
                auto bytes = a.assembled->rgba;
                if (c.updated_key == a.project.key(owner))
                    for (auto& part : c.updates) {
                        const auto r = part.area;
                        for (int y = 0; y < r.height; ++y)
                            std::copy_n(part.image->rgba.data() + std::size_t(y) * r.width * 4, r.width * 4,
                                        bytes.data() + 4 * (std::size_t(r.y + y) * w + r.x));
                    }
                return bytes;
            };
            auto verify = [&](const char* reason) {
                auto actual = shown();
                auto expected = oracle();
                if (actual != expected->rgba) {
                    auto at =
                        std::mismatch(actual.begin(), actual.end(), expected->rgba.begin()).first - actual.begin();
                    std::cerr << "history " << reason << " vector=" << vector << " index=" << at
                              << " expected=" << int(expected->rgba.at(at)) << " actual=" << int(actual.at(at))
                              << " patches=" << c.updates.size() << std::endl;
                    throw std::runtime_error(reason);
                }
            };
            auto step = [&](bool redo) {
                require(a.command(redo ? RETAS_REDO : RETAS_UNDO) == RETAS_OK, "history operation rejected");
                require(a.project.current(c.updated_key) && !c.updates.empty(), "waiting for full render");
                verify(redo ? "stale redo frame" : "stale undo frame");
            };
            verify("wrong initial worker image");
            stroke(Device::Pen, .43f);
            verify("native stroke preview");
            a.choose_tool(Tool::Ink, "ink-pen");
            layout();
            s().paint();
            require(a.options.tool == Tool::Ink, "material stroke was not selected");
            if (!vector)
                a.set_color(0x305cab);
            stroke(Device::Pen, .52f);
            verify("mixed material stroke preview");
            require(a.paint_history_bytes() && a.paint_history_bytes() < std::size_t(w * h) * 4,
                    "short strokes retained full frames");
            step(false);
            step(false);
            step(true);
            step(true);
            wait_for_drawings();
            verify("worker changed image");
            step(false);
            if (vector) {
                a.project.set_reference_opacity(ref, 19, ReferenceScope::Drawing);
                a.composition.clear();
                verify("undo restored an old reference opacity");
            }
            step(true);
            step(false);
            stroke(Device::Pen, .66f);
            require(!doc.can_redo(), "new stroke did not replace redo");
            verify("old redo leaked across a branch");
            step(false);
            wait_for_drawings();
            verify("worker changed undo");
            a.opts.cache_bytes = 64;
            stroke(Device::Pen, .22f);
            require(!a.paint_history_bytes() && a.command(RETAS_UNDO) == RETAS_OK,
                    "preview budget discarded document history");
            a.opts.cache_bytes = prior_policy;
            wait_for_drawings();
            verify("low-memory undo");
            a.set_canvas_antialias(false);
            wait_for_drawings();
            stroke(Device::Pen, .76f);
            step(false);
            a.set_canvas_antialias(true);
            require(!a.paint_history_bytes(), "display-mode change retained stale AA tiles");
            wait_for_drawings();
        }
        a.load(cut());
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
    }
    void outside_paper() {
        stage = "start a stroke on the pasteboard";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        for (auto& item : brush::builtins())
            a.keys.add_brush(item, a.options);
        auto at = [&](float x, float y) {
            auto pt = a.paper_transform.map({a.paper.x + x * a.paper.w / 300, a.paper.y + y * a.paper.h / 180});
            require(s().hit(pt) == Canvas, "off-paper input hit a panel");
            return pt;
        };
        for (bool vector : {true, false}) {
            a.load(Project::create(300, 180, 144, 1, vector));
            a.reset_view();
            a.zoom = .43;
            a.angle = 21;
            a.flip_x = vector;
            a.pan = {12, -7};
            a.select_tool(vector ? Tool::Pen : Tool::Brush);
            layout();
            wait_for_drawings();
            s().paint();
            auto& doc = *a.project.active().document;
            auto drag = [&](Device device, P from, P to, int steps) {
                pointer(Input::Down, device, from);
                require(bool(a.gesture), "gray press did not capture");
                for (int i = 1; i < steps; ++i)
                    pointer(Input::Move, device,
                            {std::lerp(from.x, to.x, float(i) / steps), std::lerp(from.y, to.y, float(i) / steps)});
                pointer(Input::Up, device, to);
                layout();
                wait_for_drawings();
                s().paint();
                require(!a.gesture && !s().captured(), "edge stroke lost its release");
            };
            const auto blank = doc.state_generation();
            drag(Device::Pen, at(-48, 50), at(-39, 126), 10);
            require(doc.state_generation() == blank && !doc.can_undo(), "off-paper stroke added hidden ink");
            for (auto device : {Device::Pen, Device::Mouse}) {
                drag(device, at(-27, 90), at(327, 90), device == Device::Pen ? 26 : 1);
                if (vector) {
                    auto& owner = doc.data.layers.at(doc.data.current_layer);
                    auto paths = brush::drawing_strokes(owner, std::size_t(owner.current_plane));
                    require(paths.size() == 1 && paths[0].spans.front().x0 <= 0 && paths[0].spans.back().x1 >= 300 * 16,
                            "edge crossing lost one end of a DGA stroke");
                } else {
                    auto& raster = *doc.data.active_plane()->raster;
                    for (int x : {0, 150, 299})
                        require(raster.pixel(x, 90).a || raster.pixel(x, 89).a, "brush skipped page crossing");
                }
                require(a.command(RETAS_UNDO) == RETAS_OK && !doc.can_undo(), "one crossing needs one undo");
                layout();
                wait_for_drawings();
                s().paint();
            }
            a.choose_tool(Tool::Ink, "ink-pen");
            layout();
            wait_for_drawings();
            s().paint();
            require(a.options.tool == Tool::Ink, "material fixture not selected");
            pointer(Input::Down, Device::Pen, at(-35, 48));
            for (int x = -31; x <= 332; x += 4)
                pointer(Input::Move, Device::Pen, at(x, 48));
            for (int y = 52; y < 128; y += 4)
                pointer(Input::Move, Device::Pen, at(332, y));
            for (int x = 332; x >= 32; x -= 4)
                pointer(Input::Move, Device::Pen, at(x, 128));
            pointer(Input::Up, Device::Pen, at(30, 128));
            layout();
            wait_for_drawings();
            s().paint();
            auto ink = brush::ink_layer(doc.data);
            require(ink && ink->strokes.size() == 1 && ink->rendered.pixel(100, 48).a &&
                        ink->rendered.pixel(100, 128).a && !ink->rendered.pixel(299, 87).a,
                    "out and back drew on the margin or split the material stroke");
            image(vector ? "outside-ink" : "outside-raster");
            a.select_tool(Tool::Eraser);
            layout();
            wait_for_drawings();
            s().paint();
            auto generation = doc.state_generation();
            drag(Device::Pen, at(100, -30), at(100, 75), 32);
            require(doc.state_generation() != generation, "eraser starting outside missed the line");
            require(a.command(RETAS_UNDO) == RETAS_OK && a.command(RETAS_UNDO) == RETAS_OK && !doc.can_undo(),
                    "stroke and eraser history");
            layout();
            wait_for_drawings();
            s().paint();
        }
        a.reset_view();
    }
    void correction_clear() {
        stage = "delete and cut on a half-opacity vector correction";
        const bool saved = a.preferences_.implicit_canvas;
        a.preferences_.implicit_canvas = true;
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto p = Project::create(300, 180, 144, 1, true);
        auto& doc = *p.active().document;
        auto& paper = doc.data.layers.at(0);
        paper.family = 0x24400000;
        paper.common.opacity = 50;
        paper.common.opacity_mode = 1;
        paper.common.flags[4] = 1;
        paper.common.color = 0xffffffffffffcb20ull;
        p.select_plane(0, paper.planes.size() - 1);
        std::vector<VectorBrushStrokeSample> line;
        for (int x = 12; x < 280; x += 8)
            line.push_back({{double(x), 90}, .8});
        StylosPenSettings pen;
        pen.sampling = false;
        require(p.stroke(p.key(p.active_id()), pen, 0xffff000000000000ull, line), "correction fixture");
        a.load(std::move(p));
        a.keys = InputProfile::read({}, a.options);
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        auto strokes = [](const DocumentData& d) {
            auto& layer = d.layers.at(d.current_layer);
            require(layer.common.flags[4] && layer.common.color == 0xffffffffffffcb20ull &&
                        layer.common.opacity == 50 && layer.common.opacity_mode == 1,
                    "delete changed correction paper");
            return brush::drawing_strokes(layer, std::size_t(layer.current_plane));
        };
        const auto intact = strokes(doc.data);
        require(intact.size() == 1, "missing test line");
        for (auto selection :
             {cleared_selection(), full_selection(300, 180), rectangle_selection({125, 56, 44, 61}, {}, {300, 180})}) {
            doc.set_region_selection(selection);
            for (auto k : {Key::Delete, Key::Backspace}) {
                const bool split = selection.active() && selection != full_selection(300, 180);
                key(k, k == Key::Backspace ? ui::Command : 0);
                wait_for_drawings();
                const auto after = strokes(doc.data);
                require(after.size() == (split ? 2u : 0u) && doc.region_selection == selection,
                        "correction delete ignored the selected area");
                require(strokes(decode_cel(encode_cel(doc.data))) == after, "correction deletion lost on reload");
                require(a.command(RETAS_UNDO) == RETAS_OK && strokes(doc.data) == intact &&
                            a.command(RETAS_REDO) == RETAS_OK && strokes(doc.data) == after &&
                            a.command(RETAS_UNDO) == RETAS_OK && strokes(doc.data) == intact &&
                            doc.region_selection == selection,
                        "correction deletion or selection history");
                layout();
                wait_for_drawings();
            }
        }
        doc.set_region_selection(cleared_selection());
        a.clipboard.reset();
        require(a.edit_command("EDIT_COPY") && a.clipboard && strokes(doc.data) == intact,
                "half-opacity correction copy");
        a.toggle_art(0, std::size_t(doc.data.layers.at(0).current_plane));
        require(a.edit_command("EDIT_CUT") && a.clipboard && strokes(doc.data).empty() &&
                    !doc.region_selection.active(),
                "checked plane cut on correction");
        require(a.command(RETAS_UNDO) == RETAS_OK && strokes(doc.data) == intact, "correction cut undo");
        a.reset_art_checks();
        a.preferences_.implicit_canvas = saved;
        layout();
    }
    void line_selection_modes() {
        stage = "live line selection and paste destinations";
        auto saved = a.keys;
        auto previous = a.options;
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        a.set_compact(false);
        a.mode_change(Mode::Stylos);
        StudioLayout panels;
        const auto props = panels.make(Panel::Properties);
        panels.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .28f);
        a.choose_layout(std::move(panels));
        auto project = Project::create(300, 180, 144, 1, true);
        project.select_plane(0, project.active().document->data.layers[0].planes.size() - 1);
        auto line = [&](double left, double right, double y) {
            StylosPenSettings pen;
            pen.width_px = 3;
            pen.sampling = false;
            std::vector<VectorBrushStrokeSample> path;
            for (double x = left; x < right; x += 6)
                path.push_back({{x, y}, 1});
            path.push_back({{right, y}, 1});
            require(project.stroke(project.key(project.active_id()), pen, pack_ink(0), path), "line selection fixture");
        };
        line(25, 250, 55);
        line(106, 145, 82);
        line(30, 200, 137);
        a.load(std::move(project));
        a.select_tool(Tool::Rectangle);
        a.show_selection = true;
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        const auto main = std::size_t(doc.data.layers[0].current_plane);
        const auto source = brush::drawing_strokes(doc.data.layers[0], main);
        auto spot = [&](float x, float y) {
            return a.paper_transform.map({a.paper.x + a.paper.w * x / 300.f, a.paper.y + a.paper.h * y / 180.f});
        };
        auto choose = [&](unsigned index) {
            auto id = a.panels.control(props, 21629);
            require(id && s().get(*id).items.size() == 3, "three line selection choices missing");
            s().set_value(*id, index);
            auto dispatch = s().get(*id).on_event;
            dispatch(s(), *id, {Input::Change});
            layout();
        };
        auto highlight = [&](int x, int y) {
            ui::Frame frame;
            ui::Painter painter(frame, s().viewport());
            a.paint_line_highlight(painter);
            return std::ranges::any_of(frame.draws, [&](const auto& draw) { return draw.clip.contains(spot(x, y)); });
        };
        for (auto tool : {Tool::Rectangle, Tool::SelectRegion}) {
            a.choose_tool(tool, tool == Tool::SelectRegion ? "studio/selectRegion/lasso" : "");
            layout();
            wait_for_drawings();
            pointer(Input::Down, Device::Pen, spot(80, 32));
            pointer(Input::Move, Device::Pen, spot(165, 32));
            pointer(Input::Move, Device::Pen, spot(165, 108));
            if (tool == Tool::SelectRegion)
                pointer(Input::Move, Device::Pen, spot(80, 108));
            pointer(Input::Up, Device::Pen, tool == Tool::SelectRegion ? spot(80, 32) : spot(165, 108));
            layout();
            const auto mask = doc.region_selection;
            const auto serial = doc.state_generation();
            require(mask.active(), "empty selection");
            choose(0);
            require(!highlight(50, 55) && highlight(125, 55) && highlight(122, 82) && !highlight(125, 137),
                    "clip highlight ignored the original selection");
            require(a.edit_command("EDIT_COPY") && a.clipboard && a.clipboard->layers, "clipped line clipboard");
            const auto clipped = brush::drawing_strokes(a.clipboard->layers->front(), 0);
            require(clipped.size() == 2, "clipboard omitted clipped lines");
            for (const auto& line : clipped)
                for (const auto& span : line.spans)
                    require(std::min(span.x0, span.x1) >= 78 * 16 && std::max(span.x0, span.x1) <= 167 * 16,
                            "clipboard retained a line beyond the selection");
            choose(1);
            require(highlight(50, 55) && highlight(125, 55) && highlight(122, 82) && !highlight(125, 137),
                    "whole intersecting line highlight did not extend past the mask");
            if (tool == Tool::SelectRegion)
                image("selection-touch");
            choose(2);
            require(!highlight(50, 55) && !highlight(125, 55) && highlight(122, 82) && !highlight(125, 137),
                    "enclosed selection highlighted a crossing line");
            if (tool == Tool::SelectRegion)
                image("selection-contained");
            require(doc.region_selection == mask && doc.state_generation() == serial &&
                        brush::drawing_strokes(doc.data.layers[0], main) == source,
                    "changing line selection edited the drawing or replaced the selection");
            require(a.edit_command("EDIT_COPY") && a.clipboard && a.clipboard->layers &&
                        vector_line_plane_references(a.clipboard->layers->front().planes.front()).size() == 1,
                    "copy ignored fully enclosed selection");
            require(a.edit_command("EDIT_CLEAR") && count() == 2, "clear ignored fully enclosed selection");
            doc.undo();
            a.refresh();
            layout();
            wait_for_drawings();
            choose(1);
            require(a.edit_command("EDIT_CUT") && count() == 1 && a.clipboard &&
                        vector_line_plane_references(a.clipboard->layers->front().planes.front()).size() == 2,
                    "whole-line cut trimmed a crossing stroke");
            doc.undo();
            a.refresh();
            layout();
            wait_for_drawings();
            require(count() == 3 && doc.region_selection == mask, "line selection undo lost the original mask");
        }
        const auto before = doc.data.layers[0].planes.size();
        key(Key('V'), ui::Control);
        require(doc.data.layers[0].planes.size() == before + 1 && count() == 2 &&
                    brush::drawing_strokes(doc.data.layers[0], main) == source && !doc.has_floating_selection(),
                "Ctrl+V did not isolate the pasted lines on a new plane");
        doc.undo();
        require(doc.data.layers[0].planes.size() == before && !doc.has_floating_selection(),
                "new-plane paste took multiple undos");
        doc.redo();
        require(doc.data.layers[0].planes.size() == before + 1 && count() == 2 && !doc.has_floating_selection(),
                "new-plane paste redo");
        doc.undo();
        const auto& planes = doc.data.layers[0].planes;
        auto trace = std::size_t(std::ranges::find(planes, 0x21220001u, &Plane::family) - planes.begin());
        a.project.select_plane(0, trace);
        a.refresh();
        layout();
        wait_for_drawings();
        doc.data.active_plane()->common.flags[0] = 1;
        const auto key_before = a.project.key(a.project.active_id());
        refused([&] { a.edit_command("EDIT_SELECTPASTE"); }, "pasted onto a locked plane");
        require(count() == 0 && a.project.current(key_before) && !doc.has_floating_selection(),
                "failed paste published content or history");
        doc.data.active_plane()->common.flags[0] = 0;
        key(Key('V'), ui::Control | ui::Shift);
        require(doc.data.layers.size() == 1 && doc.data.layers[0].planes.size() == before && count() == 2 &&
                    doc.data.layers[0].current_plane == int(trace) && !doc.has_floating_selection(),
                "Ctrl+Shift+V changed the layer count or missed the target plane");
        for (auto& stroke : brush::drawing_strokes(doc.data.layers[0], trace))
            require(stroke.color == doc.data.active_plane()->common.color, "targeted paste retained the source color");
        doc.undo();
        require(count() == 0 && !doc.has_floating_selection(), "targeted paste undo left floating ink");
        a.project.select_plane(0, main);
        a.refresh();
        layout();
        wait_for_drawings();
        a.begin_transform(false);
        await_transform();
        require(a.free_transform && a.free_transform->preview.source, "whole-line transform preview unavailable");
        const auto& preview = a.free_transform->preview;
        for (const auto& span : source[0].spans)
            for (int x : {span.x0, span.x1})
                require(x >= 16 * preview.bounds.x && x < 16 * (preview.bounds.x + preview.bounds.width),
                        "transform preview omitted a crossing line endpoint");
        if (!(preview.bounds.x <= 50 && preview.bounds.x + preview.bounds.width >= 225 &&
              preview.source->rgba.at(4 * ((55 - preview.bounds.y) * preview.bounds.width + 50 - preview.bounds.x) +
                                      3) > 0))
            throw std::runtime_error("whole-line transform missing at (50,55), bounds " +
                                     std::to_string(preview.bounds.x) + "," + std::to_string(preview.bounds.y) + " " +
                                     std::to_string(preview.bounds.width) + "x" +
                                     std::to_string(preview.bounds.height) + " flags " +
                                     std::to_string(a.free_transform->area.vector_flags));
        a.cancel_transform();
        const auto transform = a.keys.transform_mode;
        a.keys.transform_mode = 0;
        a.transform_selection({120, 64}, {131, 64});
        auto moved = brush::drawing_strokes(doc.data.layers[0], main);
        require(moved.size() == 3 && moved[0].spans.front().x0 == source[0].spans.front().x0 + 11 * 16 &&
                    moved[1].spans.front().x0 == source[1].spans.front().x0 + 11 * 16 && moved[2] == source[2],
                "move did not follow the whole-line highlight");
        doc.undo();
        a.keys.transform_mode = transform;
        choose(0);
        a.keys = std::move(saved);
        a.options = std::move(previous);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void implicit_canvas() {
        stage = "no selection, whole-canvas commands and mixed targets";
        require(!Preferences::read({}).implicit_canvas, "whole canvas must be opt-in");
        auto last = a.preferences_.implicit_canvas;
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.preferences_.implicit_canvas = false;
        a.load(Project::create(132, 93, 144, 1, false));
        layout();
        wait_for_drawings();
        auto& doc = *a.project.active().document;
        auto pixel = [](auto& d, int x) { return d.data.active_plane()->raster->pixel(x, 16).a; };
        auto draw = [](auto& d) {
            auto& plane = *d.data.active_plane();
            plane.raster->set_pixel(8, 16, Pixel::rgba8(69, 15, 30));
            plane.raster->set_pixel(115, 16, Pixel::rgba8(39, 181, 25));
            plane.pixels_changed = true;
        };
        draw(doc);
        require(!a.edit_command("EDIT_COPY") && a.edit_command("EDIT_CLEAR") && pixel(doc, 8) &&
                    !doc.region_selection.active(),
                "disabled implicit selection deleted content");
        a.preferences_.implicit_canvas = true;
        a.preferences_.save(tmp / "whole.json");
        require(Preferences::read(tmp / "whole.json").implicit_canvas, "setting not saved");
        auto original = doc.state_generation();
        require(a.edit_command("EDIT_COPY") && a.clipboard && doc.state_generation() == original &&
                    !doc.region_selection.active(),
                "copy dirtied document");
        require(a.edit_command("EDIT_CUT") && !pixel(doc, 8) && !pixel(doc, 115) && !doc.region_selection.active(),
                "implicit cut did not clear full raster");
        doc.undo();
        require(pixel(doc, 8) && !doc.region_selection.active(), "undo cut retained synthetic selection");
        doc.redo();
        require(!pixel(doc, 8), "cut redo");
        require(a.edit_command("EDIT_PASTE"), "paste full raster");
        require(doc.data.layers.size() == 2 && pixel(doc, 8) && pixel(doc, 115) &&
                    !doc.data.layers.front().planes[0].raster->pixel(8, 16).a,
                "paste did not create an independent raster");
        if (doc.region_selection.active())
            doc.set_region_selection(cleared_selection());
        doc.set_region_selection(rectangle_selection({3, 10, 22, 19}, {}, {132, 93}));
        require(a.edit_command("EDIT_CLEAR") && !pixel(doc, 8) && pixel(doc, 115), "fallback overrode a real area");
        a.load(Project::create(350, 190, 144, 1, true));
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .4);
        auto& vector = *a.project.active().document;
        require(count() == 1 && !vector.region_selection.active(), "vector fixture");
        require(a.edit_command("EDIT_COPY") && a.clipboard && !vector.region_selection.active(),
                "vector implicit copy");
        a.edit_command("EDIT_CLEAR");
        settle_ink();
        require(!count() && !vector.region_selection.active(), "clear vector through synthetic whole canvas");
        vector.undo();
        require(count() == 1 && !vector.region_selection.active(), "vector delete undo");
        a.begin_transform(false);
        require(a.free_transform && a.free_transform->keep_selection && a.free_transform->area.active(),
                "whole-canvas transform required persistent selection");
        a.cancel_transform();
        const auto layer = std::size_t(vector.data.current_layer);
        const auto plane = std::size_t(vector.data.layers[layer].current_plane);
        a.toggle_art(layer, plane);
        require(a.checked_art().planes.size() == 1, "check a single vector plane");
        a.toggle_art(layer, {});
        require(a.checked_art().layers.size() == 1 && a.checked_art().planes.empty(),
                "whole layer should include all planes");
        a.toggle_art(layer, plane);
        auto checked = selected_art(vector.data, a.checked_art(), ArtUse::Clear);
        require(!checked.contains(layer) || std::ranges::find(checked[layer], plane) == checked[layer].end(),
                "refining selected layer did not exclude a plane");
        a.reset_art_checks();
        a.preferences_.implicit_canvas = last;
        layout();
    }
    void unlink_files_and_cancel_exposures() {
        stage = "file manager unlinks, sheet cancellation and relink";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        auto source = cut();
        const auto dest = tmp / "unlink-interface.star";
        source.finish_cut(source.publish_cut(dest, animation, true).get());
        a.load(std::move(source));
        a.timing_edit = true;
        layout();
        wait_for_drawings();
        const auto drawing = a.project.active_id();
        const auto sheet = encode_score(a.project.sheet()->data());
        auto& files = a.file_view;
        auto settle = [&] {
            for (int step = 0; step < 20; ++step) {
                for (bool side : {false, true})
                    if (files.pane(side).scan.valid())
                        files.pane(side).scan.wait();
                if (files.writing.valid())
                    files.writing.wait();
                a.poll_file_views();
                if (a.rebuild)
                    layout();
                if (!files.writing.valid() && files.pending.empty() && !files.scan.valid() && !files.dirty &&
                    (!files.split || (!files.second.scan.valid() && !files.second.dirty)))
                    return;
            }
            throw std::runtime_error("file link operation did not settle: " + files.status);
        };
        auto row_at = [&](bool right, const fs::path& name) {
            const auto& entries = *files.pane(right).rows;
            auto found = std::ranges::find(entries, name, &ProjectFiles::Entry::name);
            require(found != entries.end(), "file link row missing");
            auto b = s().bounds(right ? FileRowsRight : FileRows);
            return P{b.x + 16, b.y + 18 + 37 * float(found - entries.begin())};
        };
        auto menu = [&](P point, Id owner) {
            auto event = ui::Event{Input::Down, Device::Mouse, 17};
            event.position = point;
            event.button = 3;
            s().dispatch(event);
            require(s().popup() == owner, "expected a context menu");
        };
        click(FileMode);
        settle();
        click(FileSplit);
        settle();
        a.browse_pane(true, "Inbetween/A");
        layout();
        settle();
        stage = "assign a whole folder and choose its target";
        a.browse_pane(true, "Inbetween");
        layout();
        settle();
        menu(row_at(true, "A"), FileRowsRight);
        for (int i = 0; i < 3; ++i)
            key(Key::Down);
        key(Key::Return);
        layout();
        const FilmTrack target{animation, "A"};
        require(a.revisions.track_edit && a.revisions.track_edit->source == target && s().contains(28435),
                "folder menu chose a different bank");
        click(28435);
        click(28447);
        require(a.project.track_stage(a.project.active()) == FilmStage::Cover, "self role lost on apply");
        a.assign_track_role({keybank, "B"});
        layout();
        click(28433);
        const auto& choices = s().get(28440).items;
        auto to = std::ranges::find(choices, tr("film.inbetween") + "  ·  A");
        require(to != choices.end(), "missing target in track menu");
        s().set_value(28440, to - choices.begin());
        auto change = s().get(28440).on_event;
        change(s(), 28440, {Input::Change});
        layout();
        require(s().get(28441).selected && !s().get(28442).selected, "the initial pairing must use the exposed frame");
        click(28442);
        image("track-assign");
        click(28447);
        require(a.project.track_roles().at({keybank, "B"}) == TrackRole{FilmStage::Supervisor, target, true} &&
                    encode_score(a.project.sheet()->data()) == sheet,
                "track assignment edited timing or ignored number matching");
        for (const auto& t : {target, FilmTrack{keybank, "B"}}) {
            a.assign_track_role(t);
            layout();
            click(28445);
        }
        a.browse_pane(true, "Inbetween/A");
        layout();
        settle();
        auto item = row_at(true, "A1.dga");
        stage = "file manager unlinks, sheet cancellation and relink";
        menu(item, FileRowsRight);
        key(Key::Down);
        key(Key::Down);
        key(Key::Return);
        layout();
        require(files.editor == FileView::Editor::Unlink && s().focused() == FileSkip &&
                    files.confirmation->links->films == 1 && files.confirmation->links->exposures == 1,
                "right-hand item did not preview unlink");
        image("unlink-file");
        key(Key::Return);
        layout();
        settle();
        require(a.project.resolve(animation, 0, 2) == drawing && !files.modal(),
                "default unlink action did not cancel");
        click(FileUnlink);
        click(FileConfirm);
        settle();
        require(a.project.unlinked(animation, 0, 0) && !a.project.resolve(animation, 0, 2) && a.project.blank() &&
                    encode_score(a.project.sheet()->data()) == sheet && a.project.drawings().size() == 4,
                "unlink changed the live sheet or failed to refresh the current drawing");
        auto persisted = Project::open(dest);
        require(!persisted.resolve(animation, 0, 0) && persisted.resolve(animation, 0, 3) &&
                    encode_score(persisted.sheet()->data()) == sheet,
                "file unlink failed to persist");
        auto folder = row_at(false, "Inbetween");
        pointer(Input::Down, Device::Mouse, folder);
        pointer(Input::Up, Device::Mouse, folder);
        layout();
        click(FileUnlink);
        require(files.confirmation->links->films == 3 && files.confirmation->links->exposures == 3,
                "left pane did not include all linked descendants");
        click(FileSkip);
        click(FileSplit);
        click(FileDone);
        a.seek(1);
        layout();
        require(!a.modal_mapping && a.project.blank(), "intentional unlink triggered a missing-file popup");
        a.toggle_sheet();
        layout();
        auto point = [&](int f) {
            const auto grid = s().bounds(SheetGrid);
            const auto tracks = a.xview.visible_tracks;
            float room = grid.w - 56 - 8;
            if (a.xview.show_cues && room >= 460)
                room -= std::clamp(room * .32f, 187.f, 325.f);
            return P{grid.x + 56 + room * .5f + room * .25f / tracks,
                     grid.y + 54 +
                         (f + .5f - a.xview.first_frame) * std::min(29.f, (grid.h - 54) / a.xview.visible_frames)};
        };
        menu(point(1), SheetGrid);
        key(Key::Down);
        key(Key::Return);
        layout();
        require(a.film_assignment && a.candidate == drawing && a.film_assignment->number == "1",
                "sheet relink lost number or candidate");
        click(570);
        require(a.project.resolve(animation, 0, 0) == drawing && a.project.resolve(animation, 0, 2) == drawing &&
                    !(a.project.sheet()->data().derived_layers[0].cells[1].marker & 1),
                "sheet relink split the hold");
        menu(point(4), SheetGrid);
        image("sheet-remove-menu");
        key(Key::Return);
        layout();
        if (!a.xview.open || a.frame != 4 || a.track != 0 || a.bank != animation)
            throw std::runtime_error("sheet cancel targeted " + std::to_string(a.track) + "," +
                                     std::to_string(a.frame) + " offset " + std::to_string(a.xview.first_frame) +
                                     " bank " + std::to_string(int(a.bank)) + " view " + std::to_string(a.xview.open));
        require(a.project.resolve(animation, 0, 2) == drawing && !a.project.resolve(animation, 0, 3) &&
                    !a.project.resolve(animation, 0, 5) && a.project.resolve(animation, 0, 6) &&
                    a.project.drawings().size() == 4,
                "sheet cancellation changed neighboring exposures");
        a.sheet_history(false);
        layout();
        require(a.project.resolve(animation, 0, 5) && a.xview.cursor.frame == 4, "sheet cancellation did not undo");
        if (s().contains(SheetCancelExposure))
            click(SheetCancelExposure);
        else {
            auto& extra = s().get(15037);
            const auto command = std::ranges::find(extra.items, tr("timing.cancel"));
            require(command != extra.items.end(), "missing Remove exposure on a narrow Xsheet");
            s().set_value(15037, command - extra.items.begin());
            extra.on_event(s(), 15037, ui::Event{Input::Change});
            layout();
        }
        require(!a.project.resolve(animation, 0, 4) && a.project.resolve(animation, 0, 6),
                "sheet action did not honor the exposure at the cursor");
        a.sheet_history(false);
        layout();
        a.toggle_sheet();
        layout();
        stage = "move a live exposure and bind it from the opposite file pane";
        a.seek(4);
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .54f);
        const auto live = a.project.active_id();
        auto doc = a.project.active().document;
        const auto expected = a.project.key(live);
        require(doc->modified() && doc->can_undo(), "missing unsaved pen stroke");
        click(FileMode);
        settle();
        if (!files.split)
            click(FileSplit);
        a.browse_pane(false, "Inbetween/A");
        a.browse_pane(true, "Key Animation/B");
        layout();
        settle();
        const auto start = row_at(false, "A2.dga"), end = center(s().bounds(FileListRight));
        pointer(Input::Down, Device::Mouse, start);
        pointer(Input::Move, Device::Mouse, end);
        pointer(Input::Up, Device::Mouse, end);
        if (a.rebuild)
            layout();
        settle();
        require(a.project.current(expected) && a.project.active().document == doc && doc->modified() &&
                    doc->path == a.project.root() / "Key Animation/B/A2.dga" && files.second.selected == "A2.dga" &&
                    a.project.resolve(animation, 0, 4) == live && !a.unbound,
                "cross-pane move displaced the open hold or lost its undo state");
        files.choose("A1.dga");
        menu(row_at(true, "A2.dga"), FileRowsRight);
        for (int i = 0; i < 3; ++i)
            key(Key::Down);
        key(Key::Return);
        layout();
        require(a.revisions.assignment && a.revisions.assignment->owner == drawing &&
                    a.revisions.assignment->image == live && s().contains(28413) && s().contains(28414),
                "file context menu reversed the target and correction");
        click(28406);
        wait_for_drawings();
        image("version-file-chief");
        click(28418);
        auto& p = a.project;
        require(p.main_version(drawing, FilmStage::Chief) && p.main_version(drawing, FilmStage::Chief)->image == live &&
                    p.active_id() == live,
                "wrong cross-track chief correction");
        click(FileDone);
        a.toggle_sheet();
        layout();
        stage = "add a correction from within a held exposure";
        const auto authored = p.sheet()->data().derived_layers;
        menu(point(1), SheetGrid);
        key(Key::Down);
        key(Key::Down);
        key(Key::Return);
        layout();
        require(a.revisions.assignment && a.revisions.assignment->owner == drawing &&
                    a.revisions.assignment->stage == FilmStage::Supervisor && a.xview.cursor.frame == 1,
                "sheet menu did not follow the held exposure");
        click(28412);
        image("version-sheet-new");
        click(28418);
        wait_for_drawings();
        auto created = p.main_version(drawing, FilmStage::Supervisor);
        require(created && !a.xview.open && p.active_id() == created->image && p.editable() &&
                    p.reference_info(drawing, ReferenceScope::Drawing) && p.sheet()->data().derived_layers == authored,
                "new correction did not open over the original or changed the hold");
        a.select_tool(Tool::Pen);
        layout();
        stroke(Device::Pen, .4f);
        require(p.active().document->modified() && p.active().document->can_undo(), "new correction isn't writable");
        a.assign_version_at({animation, 0, 1}, FilmStage::Direction);
        require(a.revisions.assignment.has_value(), "cannot assign imported image");
        auto& v = *a.revisions.assignment;
        v.source = VersionAssignment::Source::File;
        v.file = tmp / "external.png";
        Raster picture(40, 30);
        picture.set_pixel(12, 4, Pixel::rgba8(10, 43, 140));
        write_file_atomic(v.file, encode_png(picture));
        layout();
        click(28418);
        require(a.revisions.inserting.valid(), "missing external correction import");
        a.revisions.inserting.wait();
        a.poll_versions(a);
        const auto external = p.main_version(drawing, FilmStage::Direction);
        require(external && p.drawing(external->image).pinned && p.sheet()->data().derived_layers == authored,
                "import did not create an independent snapshot");
        stage = "clear and restore light tables without dropping versions";
        StudioLayout layout_only;
        auto table = layout_only.make(Panel::LightTable);
        layout_only.dock.dock(table, ui::DockLayout::document, ui::DockEdge::Right, .26f);
        layout_only.panels.at(table).light_expanded = false;
        const auto sub = layout_only.make(Panel::Subview);
        layout_only.dock.dock(sub, ui::DockLayout::document, ui::DockEdge::Left, .24f);
        layout_only.panels.at(sub).subview_mode = SubviewMode::Sheet;
        a.choose_layout(std::move(layout_only));
        layout();
        (void)s().paint(1);
        auto subgrid = *a.panels.control(sub, SubviewImage);
        auto box = s().bounds(subgrid);
        menu({box.x + 48, box.y + 24 + 22 * 4 + 11}, subgrid);
        key(Key::Down);
        key(Key::Return);
        layout();
        require(a.revisions.assignment && a.revisions.assignment->stage == FilmStage::Chief &&
                    a.revisions.assignment->owner == live && a.revisions.assignment->cell->frame == 4,
                "sub view used the active drawing instead of the clicked exposure");
        click(28417);
        stage = "standard light pager and shared visibility toggle";
        const auto board = *a.panels.control(table, 20423);
        click(board, Device::Mouse);
        const auto pager = a.panels.layout.standard_pager;
        require(pager && a.panels.layout.orbs.at(pager).role == OrbRole::LightPager &&
                    a.panels.layout.orbs.at(pager).open && s().get(board).selected,
                "standard light-table panel did not open its pager");
        click(board);
        require(!a.panels.layout.orbs.at(pager).open && !s().get(board).selected, "light pager did not close");
        const bool old = a.light_hidden;
        const auto eye = a.panels.control(table, 20427).value();
        require(s().get(eye).enabled && s().get(eye).selected == !old, "eye visibility state");
        click(eye, Device::Mouse);
        require(a.light_hidden != old, "eye did not control visibility");
        require(a.keys.command(Key('T'), ui::Control) == "STUDIO_LIGHT_TOGGLE", "toggle binding missing");
        key(Key('T'), ui::Control);
        require(a.light_hidden == old && p.has_light_tables(),
                "toggle removed a reference or failed to restore visibility");
        stage = "clear and restore light tables without dropping versions";
        image("version-light-tables");
        auto clear = *a.panels.control(table, 20426);
        click(clear);
        require(!p.has_light_tables() && p.can_restore_references() && p.film_versions().size() == 3,
                "quick clear did not remove all tables or removed film versions");
        click(clear);
        require(p.reference_info(drawing, ReferenceScope::Drawing).has_value(), "quick restore lost the original");
        require(a.dispatch_shortcut("STUDIO_LIGHT_CLEAR_ALL") && !p.has_light_tables() &&
                    a.dispatch_shortcut("STUDIO_LIGHT_RESTORE_ALL") && p.has_light_tables(),
                "light-table shortcuts did not follow the panel");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void splitter_cursors() {
        stage = "native resize cursors on horizontal and vertical dividers";
        a.set_compact(false);
        StudioLayout layout_state;
        auto& dock = layout_state.dock;
        dock.dock(layout_state.make(Panel::Layers), ui::DockLayout::document, ui::DockEdge::Right, .23f);
        dock.dock(layout_state.make(Panel::Timing), ui::DockLayout::document, ui::DockEdge::Below, .28f);
        a.choose_layout(std::move(layout_state));
        a.load(cut());
        layout();
        wait_for_drawings();
        for (auto axis : {ui::Axis::Horizontal, ui::Axis::Vertical}) {
            auto found = std::ranges::find_if(a.panels.split_handles, [&](const auto& entry) {
                return a.panels.display.state().nodes.at(entry.first).axis == axis;
            });
            require(found != a.panels.split_handles.end(), "missing divider");
            auto id = found->second;
            auto point = center(s().bounds(id));
            require(s().hit(point) == id, "divider is not reachable");
            pointer(Input::Move, Device::Mouse, point);
            a.sync_cursor();
            require(a.resize_cursor == axis && !a.cursor, "hover used the wrong divider cursor");
            pointer(Input::Down, Device::Mouse, point);
            auto to = point;
            if (axis == ui::Axis::Horizontal)
                to.x -= 55;
            else
                to.y -= 45;
            pointer(Input::Move, Device::Mouse, to);
            a.sync_cursor();
            require(a.resize_cursor == axis && a.panels.drag && a.panels.drag->moved,
                    "divider lost its resize cursor outside the hit area");
            pointer(Input::Up, Device::Mouse, to);
            layout();
            pointer(Input::Move, Device::Mouse, center(s().bounds(Canvas)));
            a.sync_cursor();
            require(!a.resize_cursor && a.cursor, "resize cursor leaked onto the canvas");
        }
    }
    void drag_time() {
        stage = "timeline rows, draft, collisions and locking";
        a.set_compact(false);
        StudioLayout desk;
        auto main = desk.make(Panel::Timing);
        desk.dock.dock(main, ui::DockLayout::document, ui::DockEdge::Below, .395f);
        a.choose_layout(std::move(desk));
        a.keys = InputProfile::read({}, a.options);
        CutSpec spec;
        spec.tracks = 2;
        spec.frames = 20;
        spec.drawings = 5;
        spec.hold = 2;
        spec.width = 180;
        spec.height = 114;
        auto scene = Project::create_cut(spec);
        scene.add_drawing(animation, 1, 0, "1", true);
        scene.add_drawing(animation, 1, 2, "2", true);
        scene.add_drawing(animation, 1, 4, "4", true);
        scene.mark_blank(animation, 1, 6);
        scene.mark_blank(animation, 0, 10);
        scene.seek(animation, 0, 0);
        a.load(std::move(scene));
        a.select_tool(Tool::Pen);
        auto& p = a.project;
        auto view = a.panels.layout.first(Panel::Timing);
        auto& state = a.panels.layout.panels.at(view);
        state.frame_span = 16;
        a.timing_edit = true;
        layout();
        wait_for_drawings();
        auto grid = [&] { return s().bounds(a.panels.control(view, TimeStart).value()); };
        auto point = [&](int r, int f) {
            auto rect = grid();
            auto step = std::min(34.f, (rect.h - 33.f) / state.visible_tracks);
            return P{rect.x + 60 + (f - state.pan.x + .5f - state.page) * (rect.w - 60) / 16,
                     rect.y + 20 + (r + .5f - state.track_page) * step};
        };
        auto drag = [&](P from, P to, bool copy = false) {
            auto id = a.panels.control(view, TimeStart).value();
            require(s().hit(from) == id && s().hit(to) == id, "dragged timeline cells not visible");
            ui::Event e{Input::Down, Device::Mouse, 66};
            e.position = from;
            e.button = 1;
            if (copy)
                e.modifiers = ui::Alt;
            s().dispatch(e);
            e.type = Input::Move;
            e.position = to;
            s().dispatch(e);
            require(a.grid_drag && a.grid_drag->moved, "missing timing drag");
            if (copy)
                require(a.grid_drag->preview && a.grid_drag->preview->copy, "Alt did not select Copy");
            image("moving-timing");
            e.type = Input::Up;
            s().dispatch(e);
            layout();
        };
        auto first = *p.resolve(animation, 0, 0), third = *p.resolve(animation, 0, 4);
        auto handle = [&](int f, bool left) {
            auto at = point(0, f);
            at.x += (left ? -1 : 1) * ((grid().w - 60) / 32 - 2);
            return at;
        };
        for (auto at : {handle(4, true), handle(5, false)}) {
            pointer(Input::Move, Device::Mouse, at);
            a.sync_cursor();
            require(a.resize_cursor == ui::Axis::Horizontal, "missing horizontal exposure-end arrow");
        }
        pointer(Input::Move, Device::Mouse, point(0, 5));
        a.sync_cursor();
        require(!a.resize_cursor, "interior move shows a trim arrow");
        p.lock_track(animation, 0, true);
        pointer(Input::Move, Device::Mouse, handle(4, true));
        a.sync_cursor();
        require(!a.resize_cursor, "locked track advertises a resize handle");
        p.lock_track(animation, 0, false);
        a.timing_edit = false;
        pointer(Input::Move, Device::Mouse, handle(4, true));
        a.sync_cursor();
        require(!a.resize_cursor, "disabled timing edit left a resize cursor");
        a.timing_edit = true;
        auto copy_hover = ui::Event{Input::Move, Device::Mouse, 1};
        copy_hover.position = handle(4, true);
        copy_hover.modifiers = ui::Alt;
        s().dispatch(copy_hover);
        a.sync_cursor();
        require(!a.resize_cursor, "copy modifier still advertised a trim");
        pointer(Input::Down, Device::Mouse, handle(4, true));
        pointer(Input::Move, Device::Mouse, point(1, 8));
        a.sync_cursor();
        require(a.resize_cursor == ui::Axis::Horizontal, "captured trim lost the horizontal cursor");
        s().cancel_capture();
        a.sync_cursor();
        require(!a.resize_cursor && !a.grid_drag && p.resolve(animation, 0, 4) == third,
                "canceling a drag left a resize cursor or timing edit");
        auto cancel_menu = ui::Event{Input::Down, Device::Mouse, 4};
        cancel_menu.position = point(0, 5);
        cancel_menu.button = 3;
        s().dispatch(cancel_menu);
        require(s().popup() == a.panels.control(view, TimeStart), "timeline context menu missing");
        image("timeline-remove-menu");
        for (int i = 0; i < 5; ++i)
            key(Key::Down);
        key(Key::Return);
        layout();
        require(!p.resolve(animation, 0, 4) && !p.resolve(animation, 0, 5) && p.resolve(animation, 0, 3) &&
                    p.resolve(animation, 0, 6) && a.frame == 5 && a.timeline_focus,
                "timeline context removed the wrong exposure");
        a.sheet_history(false);
        layout();
        require(p.resolve(animation, 0, 4) == third, "timeline cancellation did not undo");
        drag(handle(4, true), handle(5, true));
        require(!p.resolve(animation, 0, 4) && p.resolve(animation, 0, 5) == third && a.frame == 5,
                "head trim moved the exit frame");
        a.sheet_history(false);
        layout();
        drag(handle(5, false), handle(4, false));
        require(p.resolve(animation, 0, 4) == third && !p.resolve(animation, 0, 5) && a.frame == 4,
                "tail trim moved the entry frame");
        a.sheet_history(false);
        layout();
        drag(handle(5, false), handle(6, false));
        require(a.replace_exposures && a.replace_exposures->edge == TimelineEdge::Last,
                "overlap did not request confirmation");
        click(27924);
        require(p.resolve(animation, 0, 6) != third, "canceled trim changed a neighbor");
        auto context = ui::Event{Input::Down, Device::Mouse, 5};
        context.position = point(0, 12);
        context.button = 3;
        s().dispatch(context);
        key(Key::Down);
        key(Key::Down);
        key(Key::Down);
        key(Key::Return);
        layout();
        require(a.film_assignment && a.film_assignment->at.frame == 12 && s().get(562).items.size() == 5,
                "context assignment did not use the blank cell under the pointer");
        s().set_value(562, 2);
        s().get(562).on_event(s(), 562, ui::Event{Input::Change});
        image("assign-film");
        click(570);
        require(!a.film_assignment && p.resolve(animation, 0, 12) == third && p.resolve(animation, 0, 13) == third &&
                    !p.resolve(animation, 0, 11) && a.frame == 12 && a.timeline_row() == 0,
                "assigned the wrong film");
        a.sheet_history(false);
        layout();
        require(!p.resolve(animation, 0, 12), "assignment did not undo");
        context.position = {grid().x + 29, point(1, 0).y};
        s().dispatch(context);
        key(Key::Return);
        layout();
        require(a.film_assignment && a.film_assignment->at.track == 1 && a.film_assignment->at.frame == 12,
                "row assignment ignored the clicked track or current frame");
        click(569);
        require(a.frame == 12 && a.track == 0 && !p.resolve(animation, 1, 12),
                "canceling assignment moved the playhead");
        a.seek(0);
        layout();
        a.timeline_selection = {{0, 0}, {0, 4}};
        drag(point(0, 0), point(1, 7));
        require(p.resolve(animation, 1, 7) == first && p.resolve(animation, 1, 11) == third &&
                    p.drawing(first).number == "3" && p.drawing(third).number == "5" && !p.resolve(animation, 1, 9) &&
                    !p.resolve(animation, 0, 0),
                "move selection lost spacing or numbering");
        image("moved-timing");
        a.sheet_history(false);
        layout();
        require(p.resolve(animation, 0, 0) == first && p.resolve(animation, 0, 4) == third, "cross-track undo");
        drag(point(0, 2), point(1, 1));
        require(a.replace_exposures && s().contains(27924) && p.resolve(animation, 0, 2), "overwrite did not prompt");
        key(Key::Return);
        layout();
        require(!a.replace_exposures && p.resolve(animation, 0, 2), "default overwrite action must cancel");
        drag(point(0, 4), point(1, 7), true);
        require(p.resolve(animation, 0, 4) == third && p.resolve(animation, 1, 7) &&
                    p.resolve(animation, 1, 7) != third,
                "Alt drag was a move or shared the same drawing");
        a.timeline_action("draft", 0, 0);
        layout();
        require(p.timeline_tracks() == 3 && p.sheet()->data().derived_layers.size() == 2, "draft entered the sheet");
        require(state.visible_tracks >= 3, "too few visible tracks in wide test window");
        drag(point(0, 6), point(2, 9));
        require(p.displayed(animation, 2, 9) && !p.resolve(animation, 0, 6) && a.timeline_row() == 2, "draft drop");
        image("draft-track");
        a.timeline_action("lock", 2, 9);
        layout();
        drag(point(2, 9), point(1, 11));
        require(!p.resolve(animation, 1, 11) && p.track_locked(animation, 2), "locked draft was moved");
        a.timeline_action("lock", 2, 9);
        drag(point(2, 9), point(1, 11));
        require(p.resolve(animation, 1, 11) && !p.displayed(animation, 2, 9), "move out of draft");
        a.timeline_action("blank", 1, 12);
        layout();
        require(!p.displayed(animation, 1, 12) && p.displayed(animation, 1, 11), "blank did not end a hold");
        a.timeline_action("board", 1, 12);
        layout();
        a.timeline_action("blank", 1, 11);
        require(p.sheet_locked() && p.resolve(animation, 1, 11), "blank wrote through sheet lock");
        a.timeline_action("board", 1, 12);
        layout();
        state.manual_page = true;
        state.page = 3;
        state.pan = {.42f, 0};
        layout();
        image("blank-viewport", 1.5f);
        // Hold a selected exposure near both edges, then release outside.
        for (int i = 0; i < 12; ++i)
            p.add_draft("lane " + std::to_string(i));
        state.page = state.track_page = 0;
        state.pan = {};
        state.manual_page = true;
        layout();
        auto bounds = grid();
        auto rowHeight = std::min(34.f, (bounds.h - 33.f) / state.visible_tracks);
        auto from = point(0, 4);
        auto edge = P{bounds.x + bounds.w - 1, bounds.y + 20 + state.visible_tracks * rowHeight - 1};
        const auto frame = a.frame;
        a.timeline_selection = {{0, 4}};
        pointer(Input::Down, Device::Touch, from, 58);
        pointer(Input::Move, Device::Touch, edge, 58);
        require(a.grid_drag && a.grid_drag->moved, "selected cell did not start a drag");
        auto target = a.grid_drag->target;
        auto now = Clock::now();
        for (int i = 1; i < 6; ++i)
            a.scroll_playhead(now + i * 90ms);
        require(a.grid_drag && a.grid_drag->target.first > target.first && a.grid_drag->target.second > target.second &&
                    p.resolve(animation, 0, 4) && a.frame == frame,
                "edge drag failed to move the target independently");
        pointer(Input::Up, Device::Touch, {bounds.x - 4, bounds.y - 4}, 58);
        require(!a.grid_drag && p.resolve(animation, 0, 4), "releasing outside the timeline committed an edit");
    }
    void workspace_appearance() {
        stage = "background, independent sheet colors, and session-only display changes";
        const auto original = a.appearance;
        const auto prefs = a.preferences_;
        const auto profile = a.opts.settings;
        const auto theme = s().theme();
        const auto tab = a.settings_page;
        const auto scroll = a.display_scroll;
        a.opts.settings = tmp / "appearance/settings.json";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        layout();
        wait_for_drawings();
        const auto drawing = a.project.key(a.project.active_id());
        const auto sheet = encode_score(a.project.sheet()->data());
        auto display = [&] {
            a.display_scroll = 0;
            a.modal_settings = true;
            a.settings_page = 7;
            layout();
        };
        auto value = [&](Id id, double n) {
            s().set_value(id, n);
            auto action = s().get(id).on_event;
            action(s(), id, ui::Event{Input::Change});
            if (a.rebuild)
                layout();
        };
        auto color = [&](std::string text) {
            s().set_text(SheetHex, std::move(text));
            s().get(SheetHex).on_event(s(), SheetHex, ui::Event{Input::Change});
        };
        auto load = [&](const fs::path& file, bool restoring = false) {
            a.load_background(file, restoring);
            a.background_job.wait();
            a.poll_background();
            layout();
        };
        using Tone = WorkspaceAppearance::Sheet;
        for (auto t : {ui::Theme::Light, ui::Theme::Dark}) {
            s().set_theme(t);
            require(a.sheet_colors().background == ui::palette(t).background,
                    "default sheet stopped following app appearance");
        }
        display();
        value(SheetTone, 1);
        require(a.sheet_theme() == ui::Theme::Light && s().theme() == ui::Theme::Dark,
                "sheet theme changed the global controls");
        value(SheetTone, 3);
        color("#x7");
        click(341);
        require(a.modal_settings && !s().get(SheetColorError).text.empty(), "invalid paper color saved");
        color("#D9F5EA");
        require(a.sheet_colors().background == ui::Color::rgb(0xd9f5ea) && s().get(SheetGreen).value == 245,
                "hex did not update the swatch and sliders");
        value(SheetBlue, 234);
        value(SheetRed, 223);
        require(s().get(SheetHex).text == "#DFF5EA" && a.appearance.paper == 0xdff5ea,
                "RGB edit did not update the hex label");
        const auto source = tmp / "wallpaper.png";
        Raster photo(160, 90);
        for (int y = 0; y < 90; ++y)
            for (int x = 0; x < 160; ++x)
                photo.set_pixel(x, y, Pixel::rgba8(21 + x, 65 + y, 150 + ((x + y) % 60)));
        write_file_atomic(source, encode_png(photo));
        if (s().contains(24810)) {
            const auto field = s().bounds(ChooseBackdrop), list = s().bounds(24810);
            if (field.y + field.h > list.y + list.h)
                s().set_vertical_scroll(24810, field.y + field.h - list.y, field.y - list.y - 100);
        }
        click(ChooseBackdrop);
        require(a.image_chooser && s().modal() == ImageFlyout && s().contains(ImageFiles) &&
                    !s().contains(ImageFolder) && !a.dialog,
                "the background source card did not open above preferences");
        const auto drop = center(s().bounds(ImageDrop));
        const auto outside = P{1, 1};
        using Phase = ui::DroppedFile::Phase;
        image("image-picker");
        a.drop_file({{}, outside, 0, {}, Phase::Hover});
        require(a.image_chooser->dragging && !a.image_chooser->inside, "drop on the window missed the blue outline");
        image("image-picker-near");
        a.drop_file({utf8(source), outside});
        require(!a.opening.valid() && !a.background_job.valid(), "unrelated window drop reached the canvas");
        a.drop_file({{}, drop, 0, {}, Phase::Hover});
        require(a.image_chooser->inside && !a.paper_deck, "drop on the source card offered a page instead");
        image("image-picker-over");
        a.drop_file({{}, drop, 0, {}, Phase::Leave});
        require(!a.image_chooser->dragging, "stale drop highlight");
        a.drop_file({utf8(tmp), drop});
        require(!a.background_job.valid() && !a.image_chooser->issue.empty(), "single-image picker accepted a folder");
        for (std::size_t i = 0; i < 2; ++i)
            a.drop_file({utf8(source), drop, 0, {}, Phase::File, 2, i});
        require(a.image_chooser && !a.background_job.valid(), "single-image picker took the first file from a batch");
        ui::DroppedFile delayed{utf8(source), drop};
        delayed.accepted_at = Clock::now();
        require(!a.close_requested(), "closing a picker quit the workspace");
        layout();
        require(!a.image_chooser && a.modal_settings && !a.background_job.valid(),
                "closing a source card also closed the parent dialog");
        click(ChooseBackdrop);
        a.drop_file(std::move(delayed));
        require(a.image_chooser && !a.background_job.valid(), "a delayed provider delivery entered the next picker");
        a.drop_file({utf8(source), center(s().bounds(ImageDrop))});
        require(!a.image_chooser && a.background_job.valid(), "choosing one photo did not start the background job");
        a.background_job.wait();
        a.poll_background();
        layout();
        require(a.wallpaper.image && !a.wallpaper.png.empty() && a.background_error.empty(),
                "picture selection failed");
        const auto picture = a.wallpaper.image;
        value(BackdropOpacity, 69);
        ui::Frame frame;
        ui::Rect viewport{40, 10, 150, 200};
        ui::Painter painter(frame, viewport);
        a.paint_background(painter, viewport);
        const auto& draw = frame.draws.back();
        require(draw.image == picture && draw.rect.w > viewport.w && draw.rect.h == viewport.h &&
                    std::abs(center(draw.rect).x - center(viewport).x) < .01f && draw.clip == viewport &&
                    std::abs(draw.fill.a - .69f) < .001f,
                "background did not cover and center within the viewport");
        image("workspace-appearance", 1.5f);
        click(347);
        a.preferences_.save(a.opts.settings);
        require(Preferences::read(a.opts.settings).appearance == original,
                "session-only choices leaked into an unrelated save");
        display();
        click(341);
        const auto saved = Preferences::read(a.opts.settings).appearance;
        require(saved.sheet == Tone::Custom && saved.paper == 0xdff5ea && saved.opacity == 69 &&
                    WorkspaceAppearance::managed_image(saved.background),
                "display choices were not persisted");
        auto asset = a.opts.settings.parent_path() / path_of(saved.background);
        fs::remove(source);
        load(asset, true);
        require(a.wallpaper.image && a.wallpaper.image->rgba == picture->rgba && a.wallpaper.png.empty(),
                "stored background was linked to a temporary source or changed pixels");
        image("workspace-wallpaper");
        const auto placement = a.preferences_.placement;
        a.open_shelf();
        a.preferences_.placement = GlassPlacement::Panels;
        layout();
        const auto original_view = s().bounds(Canvas);
        const auto glass_view = a.panels.target(Panel::Subtools);
        const auto under = s().bounds(s().get(a.panels.tab_handles.at(glass_view)).parent);
        const auto at = center(under);
        a.zoom = 1.7;
        a.pan = {at.x - center(a.canvas_view).x, at.y - center(a.canvas_view).y};
        a.set_view_angle(-10);
        s().invalidate(Canvas);
        const auto behind = s().paint(1);
        auto paper = std::ranges::find_if(
            behind.draws, [&](auto& d) { return d.image && d.image == a.assembled && d.clip.contains(at); });
        auto glass = std::ranges::find_if(behind.draws, [&](auto& d) {
            return d.kind == ui::Primitive::Glass && d.rect == under && d.glass_base.a == 0;
        });
        require(!original_view.contains(at) && s().hit(at) != Canvas && paper != behind.draws.end() && paper < glass &&
                    glass != behind.draws.end() && a.paper_transform.bounds(a.paper).contains(at) &&
                    s().bounds(Canvas) == original_view,
                "glass obscured the panned paper or canvas stole panel input");
        image("canvas-under-glass");
        const auto old_paper = a.paper;
        const auto old_pose = a.paper_transform;
        auto aligned = [&] {
            auto before = old_pose.map({old_paper.x, old_paper.y});
            auto now = a.paper_transform.map({a.paper.x, a.paper.y});
            return std::hypot(before.x - now.x, before.y - now.y) < .002 && std::abs(a.paper.w - old_paper.w) < .002 &&
                   std::abs(a.paper.h - old_paper.h) < .002;
        };
        key(Key::Tab);
        require(a.hide_panels && aligned() && s().hit(at) == Canvas, "Tab failed to uncover the same area");
        image("canvas-focused");
        require(aligned(), "position jumped on first focus frame");
        key(Key::Tab);
        require(!a.hide_panels && aligned() && s().hit(at) != Canvas, "leaving focus moved the image under panels");
        a.reset_view();
        s().invalidate(Canvas);
        s().paint(1);
        require(!a.paper_transform.bounds(a.paper).contains(at), "reset used the full window as the paper viewport");
        for (auto option : {GlassPlacement::Panels, GlassPlacement::Overlays, GlassPlacement::Off}) {
            a.preferences_.placement = option;
            layout();
            s().invalidate();
            const auto frame = s().paint(1);
            for (auto type : {Panel::Layers, Panel::Subtools, Panel::Properties}) {
                auto view = a.panels.target(type);
                const auto handle = a.panels.tab_handles.at(view);
                const auto parent = s().get(handle).parent;
                const auto rect = s().bounds(parent);
                const bool glass = std::ranges::any_of(frame.draws, [&](auto& d) {
                    return d.kind == ui::Primitive::Glass && d.rect == rect && d.glass_base.a == 0;
                });
                require(glass == (option == GlassPlacement::Panels),
                        "docked shelf did not respect wallpaper placement");
            }
        }
        a.preferences_.placement = placement;
        a.show_panel(Panel::Subview);
        layout();
        a.toggle_sheet();
        layout();
        const auto& widget = s().get(SheetGrid);
        ui::Frame sheet_frame;
        auto bounds = s().bounds(SheetGrid);
        ui::Painter paint(sheet_frame, bounds);
        widget.paint(paint, bounds);
        require(!sheet_frame.draws.empty() && sheet_frame.draws.front().fill == ui::Color::rgb(saved.paper) &&
                    std::ranges::none_of(sheet_frame.draws, [&](auto& d) { return d.image == a.wallpaper.image; }),
                "sheet view ignored the paper color or painted the wallpaper over the sheet");
        image("workspace-sheet");
        a.toggle_sheet();
        layout();
        display();
        load(source);
        require(!a.background_error.empty() && a.wallpaper.image && a.appearance == saved,
                "an unavailable image replaced the last usable background");
        click(ClearBackdrop);
        value(SheetTone, 0);
        click(341);
        require(!a.wallpaper.image && !fs::exists(asset) &&
                    Preferences::read(a.opts.settings).appearance.background.empty() &&
                    a.sheet_theme() == s().theme() && a.project.current(drawing) &&
                    encode_score(a.project.sheet()->data()) == sheet,
                "reset left an asset behind or touched artwork or exposure data");
        a.appearance = original;
        a.preferences_ = prefs;
        a.settings_page = tab;
        a.display_scroll = scroll;
        a.opts.settings = profile;
        s().set_theme(theme);
        layout();
    }
    void dense_timeline() {
        stage = "floating timing orientation and dense multi-frame exposure labels";
        a.set_compact(false);
        StudioLayout desk;
        auto view = desk.make(Panel::Timing);
        auto root = desk.dock.float_view(view, {210, 145, 466, 240});
        a.choose_layout(std::move(desk));
        CutSpec spec;
        spec.frames = 180;
        spec.drawings = 28;
        spec.hold = 3;
        spec.width = 84;
        spec.height = 72;
        spec.tracks = 1;
        a.load(Project::create_cut(spec));
        a.project.mark_blank(animation, 0, 84);
        a.select_tool(Tool::Pen);
        auto& state = a.panels.layout.panels.at(view);
        state.frame_span = 83;
        state.manual_page = true;
        state.page = 0;
        a.timing_edit = true;
        layout();
        auto grid = [&] { return s().bounds(*a.panels.control(view, TimeStart)); };
        auto check = [&](bool portrait) {
            stage = portrait ? "dense portrait timing" : "dense horizontal timing";
            auto b = grid();
            require(state.vertical == portrait && state.frame_span == 83 && a.frame == 0 &&
                        a.panels.layout.dock.stack(view) == root,
                    "orientation changed the timing window or frame");
            auto step = (portrait ? b.h - 23 : b.w - 60) / 83;
            ui::Frame frame;
            ui::Painter painter(frame, b);
            s().get(*a.panels.control(view, TimeStart)).paint(painter, b);
            bool found = false;
            for (const auto& d : frame.draws)
                if (!d.text.empty() && d.rect.x >= b.x + (portrait ? 35 : 60) &&
                    d.rect.y >= b.y + (portrait ? 23 : 20)) {
                    require(d.clip.h >= d.font_size * 1.36f && d.clip.w >= d.font_size * .65f * d.text.size(),
                            "painted a cropped exposure number");
                    if (d.text == "2") {
                        const auto along = portrait ? d.rect.y - b.y - 23 : d.rect.x - b.x - 60;
                        const auto extent = portrait ? d.rect.h : d.rect.w;
                        require(along >= 3 * step - .1f && along + extent <= 6 * step + .1f && extent > step,
                                "number did not fit into its own hold");
                        found = true;
                    }
                }
            require(found, "three-frame exposure was not used for its label");
            image(portrait ? "dense-timeline-vertical" : "dense-timeline-horizontal", 2);
        };
        check(false);
        auto dense = grid();
        const auto pitch = (dense.w - 60) / 83;
        P start{dense.x + 60 + pitch * 3 + 1.5f, dense.y + 36};
        P end{start.x + pitch, start.y};
        pointer(Input::Down, Device::Mouse, start);
        pointer(Input::Move, Device::Mouse, end);
        pointer(Input::Up, Device::Mouse, end);
        require(!a.project.resolve(animation, 0, 3) && a.project.resolve(animation, 0, 4) &&
                    a.project.resolve(animation, 0, 5) && a.frame == 4,
                "dense three-frame key has no draggable head");
        a.sheet_history(false);
        a.seek(0);
        layout();
        click(*a.panels.control(view, PanelOrientation));
        require(grid().h > grid().w, "standalone floating timeline did not rotate around its center");
        a.panels.layout.dock.move_float(root, {225, 80, 225, 550});
        layout();
        check(true);
        state.frame_span = 12;
        layout();
        auto b = grid();
        auto head = P{b.x + 35 + 25, b.y + 23 + (b.h - 23) * 3 / 12 + 2};
        auto next = head;
        next.y += (b.h - 23) / 12;
        pointer(Input::Move, Device::Mouse, head);
        a.sync_cursor();
        require(a.resize_cursor == ui::Axis::Vertical, "missing vertical exposure-end arrow");
        pointer(Input::Down, Device::Mouse, head);
        pointer(Input::Move, Device::Mouse, next);
        a.sync_cursor();
        require(a.resize_cursor == ui::Axis::Vertical, "vertical trim changed cursor during capture");
        pointer(Input::Up, Device::Mouse, next);
        require(!a.project.resolve(animation, 0, 3) && a.project.resolve(animation, 0, 4) && a.frame == 4,
                "vertical head trim did not follow the time axis");
        a.sheet_history(false);
        a.seek(0);
        state.frame_span = 83;
        layout();
        click(*a.panels.control(view, PanelOrientation));
        check(false);
        a.panels.layout.dock.move_float(root, {210, 145, 466, 240});
        state.frame_span = 180;
        layout();
        b = grid();
        ui::Frame frame;
        ui::Painter painter(frame, b);
        s().get(*a.panels.control(view, TimeStart)).paint(painter, b);
        require(std::ranges::none_of(
                    frame.draws,
                    [&](const auto& d) { return !d.text.empty() && d.rect.x >= b.x + 60 && d.rect.y >= b.y + 20; }),
                "too-small exposures should omit their numbers");
    }
    void timeline_navigation() {
        stage = "timeline slider, view range, context actions and two-finger zoom";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        CutSpec spec;
        spec.frames = 21;
        spec.drawings = 7;
        spec.hold = 3;
        spec.width = 110;
        spec.height = 70;
        a.load(Project::create_cut(spec));
        auto view = a.panels.layout.first(Panel::Timing);
        auto& state = a.panels.layout.panels.at(view);
        state.frame_span = 11;
        layout();
        wait_for_drawings();
        auto grid = s().bounds(a.panels.control(view, TimeStart).value());
        require(state.shown == 11 && !state.page, "initial eleven-frame window");
        auto at = P{grid.x + 60 + (grid.w - 60) * .5f, grid.y + grid.h - 6};
        pointer(Input::Down, Device::Mouse, at);
        pointer(Input::Up, Device::Mouse, at);
        layout();
        require(a.frame == 10 && state.page == 5 && state.shown == 11, "slider midpoint must show 6..16 at frame 11");
        // Observe actual ruler geometry while the pointer still owns the slider.
        // There is intentionally no layout() between Down and these paints.
        const auto scale = a.panels.control(view, 20740).value();
        const auto slider = s().bounds(scale);
        auto zoom_at = [&](std::size_t count) {
            return P{slider.x + 8 + float((1 - std::log(double(count)) / std::log(21.)) * (slider.w - 16)),
                     slider.y + slider.h * .5f};
        };
        const auto red_bounds = [&] {
            auto picture = s().paint();
            for (const auto& row : picture.draws)
                if (row.text == "11" && std::abs(row.rect.y - grid.y) < 1 && row.rect.h == 20)
                    return row.rect;
            throw std::runtime_error("no fresh ruler while zoom slider is down");
        };
        auto check_pitch = [&](std::size_t count) {
            require(s().captured() == scale && state.shown == count && a.frame == 10 &&
                        s().get(a.panels.control(view, 20741).value()).text == std::to_string(count),
                    "slider did not publish visible count while dragging");
            auto r = red_bounds();
            require(std::abs(r.w - (grid.w - 60) / count) < .01f &&
                        std::abs(r.x + r.w / 2 - (grid.x + 60 + (grid.w - 60) / 2)) < .01f,
                    "ruler zoom was deferred to Up or centered on a stale viewport");
        };
        state.manual_page = true;
        state.page = 2;
        pointer(Input::Down, Device::Mouse, zoom_at(7));
        check_pitch(7);
        pointer(Input::Move, Device::Mouse, zoom_at(4));
        check_pitch(4);
        pointer(Input::Move, Device::Mouse, zoom_at(11));
        check_pitch(11);
        pointer(Input::Up, Device::Mouse, zoom_at(11));
        layout();
        require(state.page == 5 && state.pan.x == 0 && a.frame == 10, "zoom release shifted the playhead");
        a.open_motion_options();
        layout();
        a.motion_from = "4";
        a.motion_to = "8";
        a.draft_loop = false;
        a.playback_slot = 3;
        layout();
        click(21731, Device::Mouse);
        require(a.playback.at(3) && !a.playback.at(3)->loop && a.playback.at(3)->first == 3 &&
                    a.playback.at(3)->last == 7,
                "quick playback save");
        click(862, Device::Mouse);
        click(SettingsDiscard, Device::Mouse);
        require(a.dispatch_shortcut("VIEW_QUICKMOTION_4"), "quick motion routing");
        wait_motion();
        require(a.clip.first == 3 && a.clip.frames.size() == 5 && !a.motion_looping(),
                "quick playback read ordinary range");
        a.motion_stop();
        layout();
        require(a.range_begin == 0 && a.range_end == 20 && a.loop_motion, "preset overwrote ordinary motion settings");
        auto toggle_scope = [&] {
            if (auto item = a.panels.control(view, 20742))
                click(*item, Device::Mouse);
            else {
                a.timing_view = view;
                a.timing_options = true;
                layout();
                a.play_visible_range(view, !state.play_visible);
                a.timing_options = false;
                layout();
            }
        };
        toggle_scope();
        require(state.play_visible, "enable viewport playback");
        a.motion_start(false);
        wait_motion();
        require(a.clip.first == 5 && a.clip.frames.size() == 11 && a.motion_frame == 10,
                "visible playback should start at frame 11 without moving its 6..16 range");
        present_exposure(9);
        require(a.dispatch_shortcut("STUDIO_PLAY_HUD"), "hide playback timeline");
        layout();
        require(!a.motion_timeline && !a.panels.control(view, TimeStart), "timeline is still on screen");
        a.motion_toggle();
        wait_motion();
        require(a.playing && a.motion_frame == 9 && a.clip.first == 5 && a.clip.frames.size() == 11 &&
                    !a.motion_timeline,
                "resuming with the timeline hidden overwrote the visible range");
        a.motion_toggle();
        layout();
        require(!a.motion && a.frame == 9 && a.motion_timeline && a.panels.control(view, TimeStart) &&
                    state.play_visible,
                "hidden timeline forgot playback state");
        toggle_scope();
        require(!a.motion && !state.play_visible, "playback range switch reopened player");
        a.motion_start(false);
        wait_motion();
        require(!state.play_visible && !a.playing && !a.visible_playback && a.clip.frames.size() == 21 &&
                    a.motion_frame == 9,
                "disabling the switch must release a paused viewport");
        toggle_scope();
        wait_motion();
        require(a.clip.first == 5 && a.clip.frames.size() == 11 && a.motion_frame == 9, "restart a paused viewport");
        a.motion_toggle();
        require(a.playing, "resume viewport");
        toggle_scope();
        wait_motion();
        require(a.playing && !state.play_visible && a.clip.first == 0 && a.clip.frames.size() == 21,
                "disabling the switch during playback kept old endpoints");
        a.motion_toggle();
        require(!a.motion && !a.playing && !a.motion_autoplay, "paused preview retained autoplay intent");
        toggle_scope();
        a.motion_start(false);
        wait_motion();
        present_exposure(15);
        a.leave_motion();
        require(a.range_begin == 0 && a.range_end == 20 && a.frame == 15, "visible playback changed stored endpoints");
        require(state.play_visible, "leaving preview should preserve the user's switch");
        layout();
        grid = s().bounds(a.panels.control(view, TimeStart).value());
        auto cell = [&](int i) { return P{grid.x + 60 + (i + .5f) * (grid.w - 60) / 11, grid.y + 30}; };
        {
            const auto at = cell(5);
            const auto first = state.page;
            auto end = at;
            end.x -= ui::TapOptions{}.travel + 1;
            pointer(Input::Down, Device::Touch, at);
            pointer(Input::Move, Device::Touch, end);
            s().tick(Clock::now() + std::chrono::seconds(1));
            require(a.grid_drag && a.grid_drag->moved && !s().popup(), "slow pan opened a context menu");
            pointer(Input::Up, Device::Touch, end);
            s().tick(Clock::now() + std::chrono::seconds(1));
            require(!a.grid_drag && !s().popup() && !s().contacts_active(), "touch pan did not release the grid");
            const auto tip = s().get(a.panels.control(view, TimeStart).value()).tip;
            const auto painted = s().paint();
            require(!tip.empty() && std::ranges::none_of(painted.draws, [&](auto& d) { return d.text == tip; }),
                    "timeline tooltip appeared after tap release");
            const auto before_layout = a.status;
            state.page = first;
            state.pan = {};
            layout();
            require(a.status == before_layout, "releasing a timeline after a pan replaced the status message");
        }
        pointer(Input::Down, Device::Mouse, cell(2));
        pointer(Input::Up, Device::Mouse, cell(2));
        layout();
        require(a.timeline_selection.contains({0, 7}) && a.frame == 15, "single click moves only the selection");
        auto extend_to = [&](int i) {
            ui::Event e{Input::Down, Device::Mouse, 1};
            e.position = cell(i);
            e.modifiers = ui::Shift;
            e.button = 1;
            s().dispatch(e);
            e.type = Input::Up;
            s().dispatch(e);
            layout();
        };
        extend_to(5);
        require(a.timeline_selection.size() == 4 && a.timeline_selection.contains({0, 10}),
                "range selection includes both endpoints");
        extend_to(1);
        require(a.timeline_selection == std::set<App::TimelineCell>{{0, 6}, {0, 7}} && a.frame == 15,
                "reverse range selection must preserve anchor and playhead");
        extend_to(2);
        key(Key('I'), ui::Alt);
        require(a.range_begin == 7 && a.range_end == 20 && !a.flip_y && !state.play_visible,
                "manual in point was overridden by the viewport switch");
        auto mouse = ui::Event{Input::Down, Device::Mouse, 4};
        mouse.position = cell(7);
        mouse.button = 3;
        s().dispatch(mouse);
        require(s().popup() == a.panels.control(view, TimeStart), "missing secondary click menu");
        key(Key::Down);
        key(Key::Return);
        require(!s().popup() && a.range_end == 12, "out point must use context location");
        mouse.position = cell(3);
        s().dispatch(mouse);
        key(Key::Down);
        key(Key::Down);
        key(Key::Return);
        require(a.cut.page == CutPage::Add && a.cut.fields[1] == "9" && a.track == 0, "new drawing context start");
        a.cut_page(CutPage::None);
        layout();
        // With a previously saved manual range, the visible switch must
        // still let the user move the viewport anywhere on the sheet.
        toggle_scope();
        grid = s().bounds(a.panels.control(view, TimeStart).value());
        auto right = P{grid.x + grid.w - 3, grid.y + grid.h - 6};
        pointer(Input::Down, Device::Mouse, right);
        pointer(Input::Up, Device::Mouse, right);
        layout();
        require(a.frame == 20 && state.page == 10 && a.range_begin == 7 && a.range_end == 12,
                "the old manual end point blocked scrolling a visible interval");
        a.open_motion_options();
        layout();
        require(s().get(21733).selected && s().get(861).text.find("11 – 21") != std::string::npos,
                "the selected visible range was not explained in playback settings");
        auto endpoints = [&](std::string start, std::string end) {
            require(s().get(853).text == start && s().get(854).text == end,
                    "endpoint fields disagree with playback scope");
        };
        endpoints("11", "21");
        click(21733);
        endpoints("8", "13");
        click(21733);
        endpoints("11", "21");
        s().focus(853);
        ui::Event select{Input::KeyDown, Device::Keyboard};
        select.key = Key('A');
        select.modifiers = ui::Command;
        s().dispatch(select);
        ui::Event text{Input::Text, Device::Keyboard};
        text.text = "14";
        s().dispatch(text);
        endpoints("14", "21");
        require(!s().get(21733).selected && !a.draft_visible, "editing an endpoint should release the view");
        click(21733);
        endpoints("11", "21");
        click(21733);
        endpoints("14", "21");
        click(862);
        click(SettingsDiscard);
        require(a.range_begin == 7 && a.range_end == 12 && state.play_visible,
                "dismissal published the draft endpoints");
        a.open_motion_options();
        layout();
        image("visible-playback");
        // A partly edited manual value should not invalidate a visible
        // range or a preset explicitly saved from the timeline.
        s().set_text(853, "");
        a.playback_slot = 5;
        click(21731, Device::Mouse);
        require(a.playback[5] && a.playback[5]->first == 10 && a.playback[5]->last == 20,
                "invalid manual fields overrode a visible preset");
        s().set_text(853, "");
        click(863, Device::Mouse);
        require(a.motion && !a.motion_options, "unable to start visible playback with an unused in point");
        a.play_visible_range(view, false);
        a.play_visible_range(view, true);
        a.play_visible_range(view, false);
        wait_motion();
        require(!state.play_visible && a.clip.first == 7 && a.clip.frames.size() == 6 && a.playback_first() == 7 &&
                    a.playback_last() == 12,
                "a superseded preparation restored the previous playback interval");
        a.motion_stop();
        layout();
        auto& desk = a.panels.layout;
        auto other = desk.duplicate(view);
        auto& copy = desk.panels.at(other);
        copy.frame_span = 4;
        copy.page = 12;
        copy.manual_page = true;
        copy.play_visible = true;
        desk.dock.float_view(other, {25, 48, 480, 188});
        layout();
        a.active_timeline = other;
        a.motion_start(false);
        wait_motion();
        require(a.clip.first == 12 && a.clip.frames.size() == 4, "a second timeline ignored its own viewport");
        a.play_visible_range(view, true);
        wait_motion();
        require(a.playback_origin == view && a.clip.first == state.page && a.clip.frames.size() == 11,
                "independent timeline failed to take over playback");
        a.play_visible_range(other, false);
        wait_motion();
        require(state.play_visible && !copy.play_visible && a.clip.first == 7 && a.clip.frames.size() == 6,
                "turning off a second timeline modified the first one");
        a.motion_stop();
        desk.close(other);
        a.play_visible_range(view, false);
        layout();
        // Return to an eleven-frame viewport for a separate pinch check.
        grid = s().bounds(a.panels.control(view, TimeStart).value());
        auto start = std::array{cell(2), cell(5)};
        auto expanded = std::array{cell(1), cell(7)};
        auto old = a.frame;
        require(a.touch_gesture({Input::Down, start, start, 0ms}) &&
                    a.touch_gesture({Input::Move, start, expanded, 16ms}),
                "timeline did not own pinch");
        a.touch_gesture({Input::Up, start, expanded, 32ms});
        layout();
        require(state.shown < 11 && a.frame == old, "pinch should preserve playhead");
        auto square = center(a.paper);
        pointer(Input::Down, Device::Mouse, square);
        pointer(Input::Cancel, Device::Mouse, square);
        key(Key('I'), ui::Alt);
        require(a.flip_y && a.range_begin == 7, "context binding stole the canvas flip");
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        layout();
        a.touch_policy(TouchPolicy::PenOnly);
        auto origin = center(s().bounds(Canvas));
        auto prior = count();
        pointer(Input::Down, Device::Touch, origin, 73);
        s().tick(Clock::now() + 1s);
        pointer(Input::Up, Device::Touch, origin, 73);
        require(a.liquid.ring && a.liquid.ring->kind == RingKind::Add && a.liquid.ring->origin == origin &&
                    count() == prior,
                "holding canvas should expand the droplet at the finger without adding ink");
        a.liquid.ring.reset();
        a.set_compact(false);
        layout();
    }
    void video_holds() {
        stage = "media timing on held drawing and stale decoder replies";
        CutSpec spec;
        spec.width = spec.height = 64;
        spec.frames = 8;
        spec.hold = 4;
        spec.drawings = 2;
        a.load(Project::create_cut(spec));
        a.motion_start(false);
        wait_motion();
        require(a.visible_motion_frame == 0 && a.clip.frames[1] == a.clip.frames[0],
                "expected a held cel for movie alignment");
        auto first = a.playing_picture;
        MediaClip track;
        track.file = tmp / "reference.mov";
        track.info = {1., 64, 64, false};
        auto id = a.project.media().add(track);
        auto make = [&](std::size_t frame) {
            auto f = std::make_shared<media::VideoFrames>();
            f->serial = a.project_serial;
            f->revision = a.project.media().revision();
            f->fps = spec.fps;
            f->frame = frame;
            f->pictures[id] = std::make_shared<ui::Image>(1, 1);
            return f;
        };
        a.video_frame = make(0);
        a.motion_seek(1);
        require(a.visible_motion_frame == 0 && a.media_ready() && a.playing_picture == first,
                "a hold advanced before its movie frame arrived");
        auto stale = make(1);
        a.pending_video = stale;
        ++stale->fps;
        require(!a.poll_playback_frame() && a.visible_motion_frame == 0, "wrong movie playback rate");
        stale->fps = spec.fps;
        ++stale->revision;
        require(!a.poll_playback_frame() && a.visible_motion_frame == 0, "stale offset or track change");
        a.pending_video = make(1);
        require(a.poll_playback_frame() && a.visible_motion_frame == 1 && a.video_frame->frame == 1 &&
                    !a.pending_video && a.playing_picture == first,
                "movie did not advance independently of the held cel");
        a.motion_seek(4);
        require(a.visible_motion_frame == 1 && a.video_frame->frame == 1 && a.playing_picture == first,
                "the next drawing was shown over the previous video");
        a.motion_seek(5);
        a.pending_video = make(4);
        require(!a.poll_playback_frame() && a.visible_motion_frame == 1, "late seek was published");
        a.pending_video = make(5);
        require(a.poll_playback_frame() && a.visible_motion_frame == 5 && a.video_frame->frame == 5,
                "the requested picture pair was not displayed");
        a.motion_stop();
        a.project.media().remove(id);
        a.media_change();
        layout();
    }
    void playback_defaults() {
        stage = "playhead startup and back-paint preferences";
        CutSpec spec;
        spec.frames = 12;
        spec.hold = 3;
        spec.drawings = 4;
        spec.width = 64;
        spec.height = 60;
        a.load(Project::create_cut(spec));
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.bank = animation;
        a.seek(7);
        layout();
        a.open_motion_options();
        layout();
        require(s().get(21734).selected && s().get(21735).selected, "initial playback preferences");
        click(21734);
        click(23631);
        require(!s().get(23623).selected, "video export ignored the draft back-paint switch");
        click(23621);
        click(862);
        click(SettingsDiscard);
        require(a.preferences_.motion_shadow && a.preferences_.motion_playhead, "cancel changed defaults");
        a.open_motion_options();
        layout();
        click(21734);
        click(21735);
        click(863);
        wait_motion();
        auto saved = Preferences::read(a.opts.settings);
        require(!saved.motion_shadow && !saved.motion_playhead && !a.playback_output.show_shadow && a.play_start == 0,
                "disabled motion switches did not persist");
        a.motion_stop();
        a.seek(11);
        layout();
        a.open_motion_options();
        layout();
        click(21734);
        click(21735);
        if (a.draft_loop)
            click(858);
        click(863);
        wait_motion();
        require(a.play_start == 11 && a.motion_frame == 11 && a.playback_output.show_shadow,
                "initial playback at a non-looping final frame jumped to the range start");
        a.motion_stop();
        a.loop_motion = true;
        a.range_begin = 2;
        a.range_end = 8;
        a.motion_start(false);
        wait_motion();
        require(a.motion_frame == 2, "out-of-range playhead escaped the selected interval");
        a.motion_stop();
        layout();
    }
    void evicted_playback() {
        stage = "playback when the display frame exceeds the exposure cache";
        const auto previous = a.preferences_.cache_policy;
        CutSpec spec;
        spec.frames = 12;
        spec.drawings = 4;
        spec.hold = 3;
        spec.width = 110;
        spec.height = 70;
        a.load(Project::create_cut(spec));
        auto& policy = a.preferences_.cache_policy;
        policy.disk = false;
        policy.exposures = 1;
        a.configure_cache();
        layout();
        auto at = a.panels.layout.first(Panel::Timing);
        auto& timeline = a.panels.layout.panels.at(at);
        timeline.play_visible = false;
        a.active_timeline = at;
        a.range_begin = 1;
        a.range_end = 10;
        a.motion_start(false);
        wait_motion();
        require(a.motion_frame == 1 && a.clip.frames.size() == 10 && a.motion_keys.size() == 4,
                "failed to present an uncached first exposure");
        const auto original = a.playing_picture;
        const auto frames_before = a.clip.frames;
        auto seek_to = [&](std::size_t f) {
            a.motion_seek(f);
            while (a.motion && a.visible_motion_frame != f) {
                a.motion_tick();
                require(a.clip.frames == frames_before && a.playing_picture,
                        "an evicted frame discarded the entire motion check");
                std::this_thread::yield();
            }
            require(a.motion && a.visible_motion_frame == f && !a.playing && a.playback_first() == 1 &&
                        a.playback_last() == 10,
                    "restoring a frame changed playback position or bounds");
        };
        seek_to(6);
        seek_to(10);
        seek_to(1);
        require(a.playing_picture->rgba == original->rgba && a.frames->stats().exposures <= policy.exposures &&
                    !a.frames->stats().writes,
                "active exposure pin exceeded the budget or changed pixels");
        a.motion_stop();
        a.preferences_.cache_policy = previous;
        a.configure_cache();
        layout();
    }
    void playback_tests() {
        stage = "multi-track playback and exposure cache";
        auto fixture = cut();
        auto first = fixture.active_id();
        auto other = fixture.add_drawing(animation, 1, 0, "3", true);
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 3;
        const std::array<VectorBrushStrokeSample, 5> path{
            {{{5, 20}, .3}, {{5, 20}, .7}, {{12, 20}, 1}, {{30, 20}, .8}, {{43, 20}, .25}}};
        require(fixture.stroke(fixture.key(other), pen, 0xffff000000000000ull, path), "second-track ink");
        const auto original = fixture.add_drawing(keybank, 1, 0, "5", true);
        set_exposure(*fixture.sheet(), animation, 0, 6, {Mark::Blank, {}}, fixture.encoding());
        fixture.seek(animation, 0, 0);
        a.load(std::move(fixture));
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        layout();
        wait_for_drawings();
        onion_registrations();
        const auto sparse_id = a.project.drawings()[3].id;
        require(a.cache.at(sparse_id).thumb && !a.cache.at(sparse_id).picture,
                "unselected cel needs a compact preview");
        a.seek(9);
        require(a.cache.at(sparse_id).picture && !a.requested.contains(sparse_id),
                "scrubbing an already rendered cel repeated the render");
        a.seek(0);
        wait_for_drawings();
        a.dispatch_shortcut("SCORE_MOTIONCHECK");
        wait_motion();
        require(a.clip.unique[a.clip.frames[0]].drawings == std::vector<DrawingId>{first, other},
                "quick play must include the other unvisited animation track only");
        const auto playing_since = a.start_time;
        {
            const auto placement = a.preferences_.placement;
            a.preferences_.placement = GlassPlacement::Panels;
            layout();
            const auto dock = a.panels.layout.first(Panel::Timing);
            const auto panel = s().get(a.panels.tab_handles.at(dock)).parent;
            const auto under = s().bounds(panel);
            const auto at = center(under);
            const auto pan = a.pan;
            const auto zoom = a.zoom;
            a.zoom = 1.5;
            a.pan = {at.x - center(a.canvas_view).x, at.y - center(a.canvas_view).y};
            s().invalidate(Canvas);
            const auto output = s().paint(1);
            auto paper = std::ranges::find_if(
                output.draws, [&](auto& d) { return d.image && d.image == a.playing_picture && d.clip.contains(at); });
            auto glass = std::ranges::find_if(output.draws, [&](auto& d) {
                return d.kind == ui::Primitive::Glass && d.rect == under && d.glass_base.a == 0;
            });
            require(paper != output.draws.end() && glass != output.draws.end() && paper < glass &&
                        !s().bounds(Canvas).contains(at) && s().hit(at) != Canvas && a.playing,
                    "playback left the glass backdrop or captured the timeline");
            image("playback-behind-glass");
            a.pan = pan;
            a.zoom = zoom;
            a.preferences_.placement = placement;
            layout();
        }
        a.dispatch_shortcut("EDIT_PREFERENCE");
        layout();
        click(3670);
        image("performance");
        require(s().contains(20100) && s().contains(20117), "cache options missing from performance");
        click(347);
        a.dispatch_shortcut("EDIT_PREFERENCE");
        layout();
        require(a.modal_settings && a.playing && a.start_time == playing_since, "preferences paused playback");
        click(347);
        auto timing = a.panels.layout.first(Panel::Timing);
        click(a.panels.menus.at(timing), Device::Mouse);
        require(a.panels.menu_view && a.playing && a.start_time == playing_since, "panel menu paused playback");
        key(Key::Escape);
        require(!a.panels.menu_view && a.playing, "dismissing a panel canceled playback");
        auto tab = center(s().bounds(a.panels.tab_handles.at(timing)));
        pointer(Input::Down, Device::Mouse, tab);
        require(a.playing && a.panels.drag, "tab capture paused playback");
        pointer(Input::Move, Device::Mouse, {tab.x + 4, tab.y + 1});
        require(a.panels.drag && !a.panels.drag->moved, "mouse jitter undocked the panel");
        pointer(Input::Up, Device::Mouse, tab);
        if (a.rebuild)
            layout();
        tab = center(s().bounds(a.panels.tab_handles.at(timing)));
        pointer(Input::Down, Device::Pen, tab);
        pointer(Input::Move, Device::Pen, {tab.x + 8, tab.y + 2});
        require(a.panels.drag && !a.panels.drag->moved, "pen jitter undocked a panel");
        pointer(Input::Move, Device::Pen, {tab.x + 10, tab.y + 2});
        require(a.panels.drag && a.panels.drag->moved, "panel did not cross the press radius");
        pointer(Input::Cancel, Device::Pen, tab);
        require(!a.panels.drag, "panel drag survived cancellation");
        if (a.rebuild)
            layout();
        const auto picture = a.playing_picture;
        require(std::ranges::find(picture->rgba, std::uint8_t(0)) != picture->rgba.end(),
                "unvisited track ink did not reach the composed image");
        present_exposure(4);
        const auto resumed = a.playing_picture;
        a.motion_seek(7);
        key(Key::Escape);
        require(!a.motion && a.frame == 4 && a.project.active_id() == a.project.resolve(animation, 0, 4),
                "escape should follow the displayed hold instead of a pending seek");
        a.motion_start(false);
        wait_motion();
        require(a.motion_frame == 4 && a.playing_picture == resumed, "restart should reuse the cached playhead frame");
        present_exposure(7);
        ui::Event click_canvas{Input::Down, Device::Mouse, 1};
        click_canvas.button = 1;
        click_canvas.position = center(s().bounds(Canvas));
        if (auto hit = s().hit(click_canvas.position); hit != Canvas)
            throw std::runtime_error("Playback center hit " + std::to_string(hit) + " instead of " +
                                     std::to_string(Canvas));
        click_canvas.clicks = 1;
        s().dispatch(click_canvas);
        pointer(Input::Up, Device::Mouse, click_canvas.position);
        require(a.motion && a.motion_tap, "single click failed to arm motion exit");
        click_canvas.clicks = 2;
        s().dispatch(click_canvas);
        pointer(Input::Up, Device::Mouse, click_canvas.position);
        require(!a.motion, "double click did not leave motion");
        require(a.frame == 7 && a.project.blank(), "double click should retain a blank exposure");
        a.seek(0);
        a.open_motion_options();
        layout();
        click(868);
        require(a.motion_draft.mode == MotionSelection::Mode::Solo, "solo preset");
        click(862);
        click(SettingsDiscard);
        require(a.motion_selection.mode == MotionSelection::Mode::Sheet, "cancel committed a draft track set");
        a.open_motion_options();
        layout();
        click(867);
        auto b = a.track_buttons.at({animation, 1});
        require(s().get(b).selected && s().get(a.track_buttons.at({keybank, 1})).selected, "both banks preset");
        click(b);
        require(a.motion_draft.mode == MotionSelection::Mode::Custom && !s().get(b).selected,
                "editing a preset should produce a custom set");
        image("motion-options");
        click(863);
        wait_motion();
        require(a.clip.unique[a.clip.frames[0]].drawings == std::vector<DrawingId>{original, first},
                "custom playback selected the wrong bank or row");
        a.leave_motion();
        a.motion_selection = {};
        a.motion_start(false);
        wait_motion();
        a.leave_motion();
        layout();
        a.project.drawing(other).document->undo();
        a.motion_start(false);
        wait_motion();
        require(a.playing_picture != picture &&
                    std::ranges::find(a.playing_picture->rgba, std::uint8_t(0)) == a.playing_picture->rgba.end(),
                "editing a second track left stale ink in a cached exposure");
        a.leave_motion();
        layout();
    }
    void sheet_playback(std::size_t target) {
        stage = "whole sheet playback";
        while (!a.media_ready()) {
            a.media_tick();
            std::this_thread::yield();
        }
        a.bank = animation;
        a.open_motion_options();
        layout();
        image("motion-options");
        click(863);
        wait_motion();
        require(target && target <= a.clip.frames.size(), "frame outside shot");
        const auto channels = a.motion_selection.resolve(a.project.sheet()->data(), a.bank, a.track);
        auto longest = std::ranges::max_element(a.clip.unique, {}, [](const auto& e) { return e.drawings.size(); });
        std::cout << "PLAYBACK " << a.clip.frames.size() << " frames, " << a.motion_keys.size() << " mixtures, "
                  << channels.size() << " tracks, max " << longest->drawings.size() << " simultaneous sources"
                  << std::endl;
        present_exposure(target - 1);
        require(a.media_ready(), "exposure published before the reference movie");
        if (a.video_frame)
            std::cout << "VIDEO " << a.video_frame->frame + 1 << " pictures=" << a.video_frame->pictures.size()
                      << std::endl;
        image("motion-current");
        for (auto id : a.clip.unique.at(a.clip.frames.at(target - 1)).drawings)
            std::cout << "LAYER " << a.project.drawing(id).name << std::endl;
        key(Key::Escape);
        require(!a.motion && a.frame + 1 == target, "escape lost the presented frame");
        if (!a.project.blank()) {
            auto id = a.project.active_id();
            auto key = a.project.key(id);
            auto hint = a.preview_hint(id);
            std::cout << "ACTIVE " << a.project.drawing(id).name << " preview=" << bool(hint) << std::endl;
            require(a.project.current(key), "preview changed the active revision");
        }
        std::cout << "RESUMED " << a.frame + 1 << std::endl;
        const auto stats = a.frames->stats();
        std::cout << "CACHE " << stats.memory_hits << " memory " << stats.disk_hits << " disk " << stats.writes
                  << " writes " << stats.errors << " errors" << std::endl;
        require(!stats.errors, "cache I/O error");
    }
    void alignment() {
        stage = "inbetween alignment";
        a.set_compact(true);
        a.step(1);
        layout();
        auto before = a.project.key(a.project.active_id());
        a.preferences_.four_point = true;
        require(InbetweenRatios::canonical(" 2 / 6 ") == "1/3" && InbetweenRatios::canonical("0/10") == "0/1" &&
                    !InbetweenRatios::canonical("2/1") && !InbetweenRatios::canonical("1/0") &&
                    !InbetweenRatios::canonical("1/10001"),
                "invalid registration ratio handling");
        auto light = ball(Panel::LightTable);
        require(a.liquid.satellites.at(light).size() == 2, "compact light controls missing");
        click(a.liquid.satellites.at(light)[0]);
        layout();
        wait_for_drawings();
        require(a.alignment && s().contains(15810), "alignment input");
        auto& pair = *a.alignment;
        pair.points = {{{5, 8}, {30, 8}, {25, 10}, {50, 10}}};
        pair.count = 4;
        a.alignment_preview();
        layout();
        require(pair.poses[0].x == 10 && pair.poses[1].x == -10, "alignment midpoint");
        click(15815);
        require(std::lround(pair.poses[0].x * 3) == 20, "one third preset");
        click(15812);
        require(a.project.references().size() == 2 && a.project.current(before), "reference alignment altered artwork");
        auto registered = a.project.references();
        require(registered.size() == 2, "registered key pair");
        a.preferences_.four_point = false;
        layout();
        click(a.liquid.satellites.at(light)[1]);
        require(a.free_transform && a.free_transform->lighting(), "quick transform did not open the light proxy");
        a.cancel_transform();
        a.select_tool(Tool::Pen);
        a.orb_action(light);
        layout();
        auto entry = [&](Id which) { return a.panels.control(light, which).value(); };
        click(entry(20405));
        require(!a.panels.layout.panels.at(light).light_expanded && s().bounds(entry(18456)).h >= 40,
                "collapsed controls hid the inbetween action");
        stage = "resize a compact light table";
        auto sizer = entry(PanelSizer);
        auto parent = s().get(sizer).parent;
        const auto box = s().bounds(parent);
        auto start = center(s().bounds(sizer));
        require(s().hit(start) == sizer, "compact resize grip obstructed");
        auto end = P{start.x + 34, start.y - 40};
        pointer(Input::Down, Device::Touch, start);
        pointer(Input::Move, Device::Touch, end);
        require(s().bounds(parent).w == box.w - 34 && s().bounds(parent).h == box.h - 40,
                "compact resize failed to follow the touch");
        pointer(Input::Up, Device::Touch, end);
        layout();
        auto resized = a.panels.layout.orbs.at(light).panel_size;
        require(resized.x == box.w - 34 && resized.y == box.h - 40, "compact window dropped its dimensions");
        a.orb_action(light);
        layout();
        a.orb_action(light);
        layout();
        require(s().bounds(s().get(entry(PanelSizer)).parent).w == resized.x, "reopened panel resized");
        stage = "inbetween alignment";
        const auto first = registered.front().id, last = registered.back().id;
        auto front = *a.project.reference_info(first), back = *a.project.reference_info(last);
        front.pose = {1, 0, 27, 3};
        back.pose = {1, 0, 11, -5};
        a.project.configure_reference(front);
        a.project.configure_reference(back);
        click(entry(18456));
        layout();
        require(a.alignment && !a.alignment->four && !s().contains(15810), "manual command forced landmark picking");
        image("align-current");
        click(15816);
        require(!a.alignment && a.project.reference_info(first)->pose.x == 8 &&
                    a.project.reference_info(last)->pose.y == -4,
                "wrong current-pose midpoint");
        a.preferences_.direct_half = true;
        a.project.configure_reference(front);
        a.project.configure_reference(back);
        a.start_alignment();
        require(!a.alignment && a.project.reference_info(first)->pose.x == 8 &&
                    a.project.reference_info(last)->pose.y == -4 && a.project.current(before),
                "one-tap alignment did not use current poses at half");
        a.preferences_.four_point = true;
        a.start_alignment();
        layout();
        require(a.alignment && a.alignment->four && !a.alignment->count && s().contains(15810) && !s().contains(15820),
                "midpoint shortcut must still request landmarks");
        key(Key::Escape);
        a.preferences_.four_point = false;
        a.preferences_.inbetween.values.insert(a.preferences_.inbetween.values.begin(), "2/7");
        a.preferences_.save(tmp / "registration.json");
        auto stored = Preferences::read(tmp / "registration.json");
        require(stored.direct_half && stored.inbetween.values == a.preferences_.inbetween.values,
                "ratio preferences lost");
        a.preferences_.direct_half = false;
        a.start_alignment();
        layout();
        require(s().get(15815).text == "2/7" && s().get(15827).items.size() == stored.inbetween.values.size() + 1,
                "custom ratios absent from the registration dialog");
        key(Key::Escape);
        a.preferences_.inbetween = {};
        std::vector<DrawingId> extra;
        for (auto& d : a.project.drawings())
            if (d.id != before.id && d.id != first && d.id != last)
                extra.push_back(d.id);
        require(!extra.empty(), "third light reference fixture");
        a.project.reference(std::array{extra[0]});
        a.start_alignment();
        layout();
        require(a.alignment && a.alignment->choosing && !s().get(15812).enabled,
                "multiple references implicitly chosen");
        auto pick = [&](Id field, std::size_t item) {
            s().set_value(field, item);
            s().get(field).on_event(s(), field, {Input::Change});
        };
        pick(15804, 3);
        pick(15805, 3);
        require(!s().get(15812).enabled && !a.alignment->chosen[0], "same sheet selected twice");
        pick(15804, 1);
        image("align-pair");
        click(15812);
        require(a.alignment && a.alignment->refs == std::array{first, extra[0]}, "wrong light table selection");
        click(15816);
        require(!a.alignment && a.project.references().size() == 3 && a.project.reference_info(last)->pose.y == -4 &&
                    a.project.current(before),
                "unselected reference or target changed");
        a.project.unreference(extra[0]);
        if (a.panels.layout.orbs.at(light).open)
            a.orb_action(light);
        a.dispatch_shortcut("STUDIO_RESET_ALIGNMENT");
        a.step(-1);
        layout();
    }
    void layers() {
        stage = "layer edits";
        a.set_compact(true);
        layout();
        auto& doc = *a.project.active().document;
        auto n = doc.data.layers.size();
        auto color = doc.data.active_plane()->common.color;
        a.set_color(0xfe7257);
        a.layer_command("STUDIO_USE_PLANE_INK");
        require(doc.data.active_plane()->common.color == a.options.color, "fixed ink property");
        a.command(RETAS_UNDO);
        require(doc.data.active_plane()->common.color == color && count() == 2, "fixed ink undo");
        const auto foreground = a.options.color;
        a.layer_command("STUDIO_PLANE");
        layout();
        click(15623);
        require(a.cut.plane_color == pack_ink(0x00ff00) && a.options.color == foreground &&
                    doc.data.active_plane()->common.color == color,
                "plane swatch edited outside the dialog");
        click(15607);
        require(doc.data.active_plane()->common.color == color && a.options.color == foreground, "cancel changed ink");
        a.layer_command("STUDIO_PLANE");
        layout();
        auto type_hex = [&](std::string text) {
            s().set_text(15610, std::move(text));
            s().get(15610).on_event(s(), 15610, ui::Event{Input::Change});
        };
        type_hex("#FF00");
        require(!s().get(15608).enabled, "short hex accepted");
        type_hex("#639AC1");
        require(s().get(15608).enabled && s().get(15613).value == 154, "valid RGB did not update picker");
        image("trace-ink");
        click(15608);
        require(doc.data.active_plane()->common.color == pack_ink(0x639ac1) && a.options.color == foreground,
                "direct fixed plane color did not apply");
        a.command(RETAS_UNDO);
        require(doc.data.active_plane()->common.color == color && count() == 2, "direct color undo");
        a.menu_action("CEL_LAYER_NEW");
        layout();
        click(15608);
        require(doc.data.layers.size() == n + 1 && a.supports(Tool::Pen), "new drawing layer");
        a.choose_tool(Tool::Pen, {});
        layout();
        stroke(Device::Pen, .4f);
        require(count() == 1, "pen on new layer");
        auto layer_id = doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
        const auto children = doc.data.layers.at(doc.data.current_layer).planes.size();
        a.menu_action("CEL_PLANE_DELETE");
        require(doc.data.layers.size() == n + 1 &&
                    doc.data.layers.at(doc.data.current_layer).planes.size() == children - 1,
                "delete plane removed a complete layer");
        require(a.command(RETAS_UNDO) == RETAS_OK && count() == 1, "undo plane deletion lost strokes");
        a.menu_action("CEL_LAYER_DELETE");
        require(doc.data.layers.size() == n && count() == 2, "delete current layer left the wrong layer");
        require(a.command(RETAS_UNDO) == RETAS_OK && doc.data.layers.size() == n + 1 &&
                    doc.data.layers.at(doc.data.current_layer).common.runtime_identity == layer_id && count() == 1,
                "undo layer deletion lost drawing or selection");
        require(a.command(RETAS_REDO) == RETAS_OK && doc.data.layers.size() == n, "redo layer delete");
        a.command(RETAS_UNDO);
        auto path = tmp / "layers.dga";
        a.project.save(a.project.active_id(), path);
        auto reopened = Project::open(path);
        require(reopened.active().document->data.layers.size() == n + 1 &&
                    vector_line_plane_references(*reopened.active().document->data.active_plane()).size() == 1,
                "drawing layers persisted");
        a.command(RETAS_UNDO);
        a.command(RETAS_UNDO);
        a.layer_command("CEL_LAYER_DELETE");
        require(doc.data.layers.size() == n && count() == 2, "layer undo");
        a.layer_command("STUDIO_LAYER");
        layout();
        a.cut.fields[0] = "Ink";
        click(15608);
        require(a.layer_title(0) == "Ink", "rename");
        a.command(RETAS_UNDO);
    }
    void wait_shadows() {
        auto stop = Clock::now() + 30s;
        while (a.shadows.busy()) {
            if (Clock::now() > stop)
                throw std::runtime_error("shadow boundary did not complete");
            a.poll_shadows(a);
            if (a.shadows.job.valid())
                a.shadows.job.wait();
        }
        layout();
        wait_for_drawings();
    }
    void typed_layers() {
        stage = "native drawing, back-paint and correction roles";
        a.load(cut());
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.show_panel(Panel::Layers);
        layout();
        auto make = [&](int choice, unsigned expected) {
            a.menu_action("CEL_LAYER_NEW");
            layout();
            require(s().contains(15604) && choice < int(s().get(15604).items.size()), "missing native layer kind");
            s().set_value(15604, choice);
            auto select = s().get(15604).on_event;
            select(s(), 15604, {Input::Change});
            layout();
            require(a.cut.layer_family == expected, "wrong new-layer type");
            a.cut.fields[0] = "Custom";
            click(15608);
            require(!a.cut.visible(), "new native layer refused");
            wait_for_drawings();
        };
        auto& d = a.project.active().document->data;
        make(3, 0x14002000);
        auto index = d.current_layer;
        auto plane = d.layers[index].current_plane;
        require(d.layers[index].common.flags[4] && d.layers[index].common.color == 0xffffffffffffcb20ull &&
                    d.layers[index].common.opacity == 50,
                "first correction paper not initialized");
        image("correction-paper");
        if (!captures.empty())
            a.project.save(a.project.active_id(), captures / "RasterPaper.dga");
        require(a.supports(Tool::Pen) && a.supports(Tool::Ink) && a.supports(Tool::Eraser) &&
                    a.layer_title(index).starts_with(tr("layers.raster_correction")) &&
                    a.plane_title(index, plane).find("8×") != std::string::npos &&
                    a.plane_title(index, plane).find(tr("layers.binary")) != std::string::npos &&
                    d.active_plane()->raster->width == d.base.width() * 8,
                "8x 1-bit correction was an ordinary raster");
        a.choose_tool(Tool::Pen, {});
        layout();
        stroke(Device::Pen, .5f);
        wait_for_drawings();
        const auto ink = *d.active_plane()->raster;
        require(!ink.tiles.empty() && a.supports(Tool::Liquify), "liquify disabled on a painted correction plane");
        a.choose_tool(Tool::Liquify, "studio/liquify/push");
        layout();
        require(a.options.tool == Tool::Liquify, "toolbar did not activate liquify on correction paper");
        auto at = P{a.paper.x + a.paper.w * .4f, a.paper.y + a.paper.h * .5f};
        pointer(Input::Down, Device::Pen, at);
        for (int n = 1; n <= 5; ++n)
            pointer(Input::Move, Device::Pen, {at.x, at.y + 2 * n});
        pointer(Input::Up, Device::Pen, {at.x, at.y + 10});
        wait_for_drawings();
        require(d.current_layer == index && d.layers[index].current_plane == plane &&
                    !ink.same_pixels(*d.active_plane()->raster) && d.active_plane()->raster->depth == 1,
                "liquify pointer gesture did not update the same binary correction plane");
        a.command(RETAS_UNDO);
        require(ink.same_pixels(*d.active_plane()->raster), "liquify undo did not restore native samples");
        a.command(RETAS_UNDO);
        a.choose_tool(Tool::Pen, {});
        layout();
        wait_for_drawings();
        a.layer_command("STUDIO_LAYER");
        layout();
        require(s().get(15602).text == "Custom", "display type contaminated the layer name");
        click(15607);
        auto old = d.active_plane()->common.name;
        a.layer_command("STUDIO_PLANE");
        layout();
        click(15608);
        require(d.active_plane()->common.name == old, "display pitch leaked into the wire title");
        make(5, 0x10040000);
        wait_shadows();
        auto shadow = d.current_layer;
        require(a.plane_title(shadow, 0).starts_with(tr("layers.shadow_fill")) &&
                    a.plane_title(shadow, 1).starts_with(tr("layers.shadow_edge")) &&
                    a.layer_title(shadow).starts_with(tr("layers.shadow")) &&
                    d.layers[shadow].planes[0].raster->tiles.empty() &&
                    d.layers[shadow].planes[1].raster->tiles.empty(),
                "back-paint role or empty boundary lost");
        a.menu_action("CEL_LAYER_NEW");
        layout();
        require(s().get(15604).items.size() == 5, "ambiguous second shadow offered");
        click(15607);
        image("typed-layers");
        auto path = tmp / "corrections.dga";
        a.project.save(a.project.active_id(), path);
        auto saved = Project::open(path);
        const auto& real = saved.active().document->data;
        require(real.layers[shadow].family == 0x10040000 && real.layers[shadow].planes[0].family == 0x12400001 &&
                    real.layers[shadow].planes[1].family == 0x11410001 &&
                    real.layers[shadow + 1].family == 0x14002000 &&
                    real.layers[shadow + 1].planes[plane].raster->depth == 1,
                "DGA changed the new back-paint or correction family on reload");
        make(4, 0x24400000);
        auto paper = d.current_layer;
        require(d.layers[paper].common.color == 0xffffffffdea8ffffull && d.layers[paper].common.opacity == 50,
                "vector and raster corrections need a shared color counter");
        a.layer_command("STUDIO_LAYER");
        layout();
        image("pick-paper");
        click(15653);
        click(15608);
        require(d.layers[paper].common.color == 0xffffabe0ffffffffull, "change correction paper");
        if (!captures.empty())
            a.project.save(a.project.active_id(), captures / "VectorPaper.dga");
        a.layer_command("STUDIO_LAYER");
        layout();
        click(15650);
        click(15608);
        require(!d.layers[paper].common.flags[4], "cannot disable paper");
        a.project.active().document->undo();
        require(d.layers[paper].common.flags[4], "paper undo");
        make(4, 0x24400000);
        require(d.layers[d.current_layer].common.color == 0xffffabe0ffffffffull, "third correction paper");
        make(3, 0x14002000);
        require(d.layers[d.current_layer].common.color == 0xffffffffffffcb20ull, "cycle correction paper");
        auto path2 = tmp / "papers.dga";
        a.project.save(a.project.active_id(), path2);
        auto round = Project::open(path2);
        auto& data = round.active().document->data;
        require(data.layers.at(data.current_layer).common.color == 0xffffffffffffcb20ull &&
                    data.layers.at(data.current_layer).common.flags[4],
                "native DGA lost paper enable or color");
    }
    void add_plane() {
        stage = "new plane, registered colors and drawing history";
        a.load(cut());
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.show_panel(Panel::Layers);
        a.choose_tool(Tool::Pen, {});
        layout();
        wait_for_drawings();
        const auto& data = a.project.active().document->data;
        const auto n = data.layers.front().planes.size();
        const auto initial = data.active_plane()->common.runtime_identity;
        const auto before = a.options.color;
        auto controls = a.panels.all(15723);
        require(!controls.empty(), "new plane not available in layers");
        click(controls.front());
        require(a.cut.plane_family == 0x21220001 && s().contains(15630), "expected a trace plane");
        click(15626);
        require(a.cut.plane_color == pack_ink(0xffff00), "yellow trace swatch");
        click(15627);
        require(a.cut.plane_color == pack_ink(0x00ffff), "cyan trace swatch");
        s().set_text(15610, "#4276A1");
        s().get(15610).on_event(s(), 15610, ui::Event{Input::Change});
        click(15631);
        require(Preferences::read(a.opts.settings).trace_colors == std::vector<unsigned>{0x4276a1},
                "custom trace color not stored");
        click(15607);
        require(data.layers.front().planes.size() == n && data.active_plane()->common.runtime_identity == initial,
                "cancel changed the drawing");
        a.menu_action("CEL_PLANE_NEW");
        layout();
        click(15634);
        image("new-trace");
        click(15608);
        require(data.active_plane()->family == 0x21220001 && data.layers.front().planes.size() == n + 1 &&
                    data.active_plane()->common.color == pack_ink(0x4276a1) && a.options.color == before,
                "new plane changed foreground or selected wrong color");
        require(a.command(RETAS_UNDO) == RETAS_OK && data.layers.front().planes.size() == n &&
                    data.active_plane()->common.runtime_identity == initial,
                "new plane undo");
        require(a.command(RETAS_REDO) == RETAS_OK && data.active_plane()->family == 0x21220001, "new plane redo");
        layout();
        stroke(Device::Pen, .36f);
        require(count() == 1, "new trace did not receive stroke");
        auto path = tmp / "trace-color.dga";
        a.project.save(a.project.active_id(), path);
        auto reopened = Project::open(path);
        auto& layer = reopened.active().document->data.layers.front();
        require(layer.planes.size() == n + 1 && layer.planes.front().common.color == pack_ink(0x4276a1) &&
                    vector_line_plane_references(layer.planes.front()).size() == 1,
                "trace color or stroke lost");
        a.menu_action("STUDIO_PLANE");
        layout();
        click(15631);
        require(Preferences::read(a.opts.settings).trace_colors.empty() &&
                    data.active_plane()->common.color == pack_ink(0x4276a1),
                "removing swatch recolored the plane");
        click(15607);
        a.command(RETAS_UNDO);
        a.command(RETAS_UNDO);
        require(data.layers.front().planes.size() == n, "stroke and plane history not independent");
    }
    void settings_controls() {
        stage = "find shortcuts across groups and capture an additional binding";
        a.poll_input_settings(true);
        const auto previous_file = a.opts.settings;
        const auto previous_prefs = a.preferences_;
        const auto previous_profile = a.keys;
        const auto previous_options = a.options;
        const auto previous_page = a.settings_page;
        a.opts.settings = tmp / "settings-controls" / "settings.json";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        a.keys = InputProfile::read({}, a.options);
        for (const auto& preset : brush::builtins())
            a.keys.add_brush(preset, a.options);
        a.keys.command_alt = true;
        a.keys.command_control = false;
        auto ink = std::ranges::find(a.keys.tools, "ink-pen", &Binding::subtool);
        require(ink != a.keys.tools.end(), "missing material pen for shortcut search");
        ink->key = native_key(Key::F12);
        ink->modifiers = a.keys.modifiers(ui::Alt);
        a.keys.save(a.binding_path(), a.options);
        a.preferences_.save(a.opts.settings);
        auto change = [&](Id id, unsigned n) {
            s().set_value(id, n);
            auto callback = s().get(id).on_event;
            callback(s(), id, ui::Event{Input::Change});
            layout();
        };
        auto outside = [&] {
            const auto owner = s().modal();
            const auto r = s().bounds(owner);
            const P pt{r.x - 3, r.y + 4};
            require(s().hit(pt) == owner, "modal let an outside click through");
            pointer(Input::Down, Device::Mouse, pt);
            pointer(Input::Up, Device::Mouse, pt);
            if (a.rebuild)
                layout();
        };
        auto send = [&](Key k, unsigned mods = 0, Input type = Input::KeyDown, bool repeat = false) {
            ui::Event event{type, Device::Keyboard};
            event.key = k;
            event.modifiers = mods;
            event.repeat = repeat;
            s().dispatch(event);
            if (a.rebuild)
                layout();
        };
        auto row = [&] {
            for (Id id = DynamicStart; id < a.dynamic_id; ++id) {
                if (!s().contains(id) || s().get(id).parent != 910 || !s().get(id).selected)
                    continue;
                const auto point = center(s().bounds(id));
                require(s().bounds(910).contains(point) && s().hit(point) == id, "shortcut result is offscreen");
                return id;
            }
            throw std::runtime_error("no selected shortcut row");
        };
        auto find = [&](Key k, unsigned mods = 0) {
            click(905, Device::Mouse);
            require(a.claims_shortcut(k, mods) && s().get(905).selected, "shortcut search did not capture keys");
            send(k, mods);
            require(!a.key_editor->listening(), "shortcut search did not finish");
        };
        auto review = [&] {
            a.menu_action("STUDIO_SESSION_SETTINGS");
            layout();
            require(s().modal() == config::Panel && a.configuration && a.configuration->comparison,
                    "temporary settings menu did not open");
        };
        auto decision = [&](SettingsArea area, bool save) {
            auto& changes = *a.configuration;
            auto it =
                std::ranges::find_if(changes.rows, [&](const auto& row) { return row.area == area && row.different; });
            require(it != changes.rows.end(), "temporary settings group missing");
            auto i = std::size_t(it - changes.rows.begin());
            click(config::RowStart + 3 * i + (save ? 2 : 1), Device::Mouse);
            require(changes.ready(), "one-sided comparison choice was not staged");
            click(config::Apply, Device::Mouse);
        };
        a.open_shortcuts();
        layout();
        change(911, 0);
        require(a.key_editor->collapsed_groups.contains(tr("key_manager.edit")) && !s().contains(909),
                "fresh main menu did not start collapsed");
        click(26880, Device::Mouse);
        require(s().focused() == 26881, "command search did not focus the text field");
        ui::Event input{Input::Text, Device::Keyboard};
        input.text = "FILE_SAVE";
        s().dispatch(input);
        click(26882, Device::Mouse);
        require(a.key_editor->category == 0 && !a.key_editor->collapsed_groups.contains(tr("key_manager.file")) &&
                    !a.key_editor->dirty && s().get(row()).selected,
                "command name search did not reveal a menu item");
        click(26883, Device::Mouse);
        auto stored_row = s().get(row()).tip;
        const auto stored_offset = s().scroll_y(910);
        click(907, Device::Mouse);
        a.poll_input_settings(true);
        StrokeOptions reopened;
        a.keys = InputProfile::read(a.binding_path(), reopened);
        for (const auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        a.open_shortcuts();
        layout();
        require(s().get(911).value == 0 && s().get(row()).tip == stored_row &&
                    a.key_editor->collapsed_groups.contains(tr("key_manager.edit")) &&
                    std::abs(s().scroll_y(910) - stored_offset) < 1.f,
                "shortcut browser did not retain its category, disclosures and scroll");
        const auto original_commands = a.key_editor->profile.menu;
        const auto original_tools = a.key_editor->profile.tools;
        a.key_editor->expanded.clear();
        a.key_editor->collapsed_groups.insert(tr("key_manager.edit"));
        find(Key::F12, ui::Alt);
        require(s().get(911).value == 3 && a.key_editor->expanded.contains(tool_code(Tool::Pen)) &&
                    s().get(row()).tip.starts_with(display_title(a.keys.slot("ink-pen")->title)),
                "material subtool was hidden under the combined pen group");
        find(Key('['));
        require(s().get(911).value == 2 && s().get(row()).tip.starts_with(tr("key_manager.decrease_brush_size")),
                "shortcut search missed the tool options");
        find(Key::Right);
        const auto first = s().get(row()).tip;
        require(s().contains(958) && a.key_editor->match_count >= 2, "scoped shortcut matches missing");
        image("shortcut-find");
        click(958, Device::Mouse);
        require(s().get(row()).tip != first, "next match stayed on the first scoped command");
        find(Key::Escape);
        require(a.shortcuts_open && a.key_editor->match_count > 1, "searching Escape closed the editor");
        find(Key::Tab, ui::Shift);
        require(s().get(row()).tip.starts_with(tr("liquid.toggleView")), "Tab moved focus during search");
        const auto position = a.key_editor->chosen;
        find(Key::F10, ui::Control | ui::Alt | ui::Shift);
        require(s().get(908).text.ends_with(tr("input.unassigned")) && position == a.key_editor->chosen,
                "unassigned lookup changed the selected command");
        click(905);
        send(Key::Control, ui::Control);
        send(Key('V'), ui::Control, Input::KeyDown, true);
        require(a.key_editor->listening(), "a modifier or repeated key ended the search");
        send(Key('V'), ui::Control);
        require(s().get(row()).tip.starts_with(tr("drawing_tools.paste_new")) &&
                    a.key_editor->profile.menu == original_commands && a.key_editor->profile.tools == original_tools &&
                    !a.key_editor->dirty,
                "search changed a binding or failed to expand Edit");
        const auto new_mods = ui::Control | ui::Shift;
        auto add = [&] {
            for (unsigned count : {1u, 2u}) {
                auto pt = center(s().bounds(row()));
                for (auto type : {Input::Down, Input::Up}) {
                    ui::Event ev{type, Device::Mouse, 6};
                    ev.button = 1;
                    ev.position = pt;
                    ev.clicks = count;
                    s().dispatch(ev);
                }
                if (a.rebuild)
                    layout();
            }
            require(s().get(914).selected && !s().get(909).selected, "double click did not start Add");
            send(Key::F11, new_mods);
            require(a.key_editor->profile.command(Key('V'), ui::Control) == "EDIT_PASTE" &&
                        a.key_editor->profile.command(Key::F11, new_mods) == "EDIT_PASTE",
                    "adding a shortcut replaced the original binding");
        };
        add();
        find(Key::F11, new_mods);
        require(s().get(row()).tip.ends_with("F11"), "search ignored the current draft");
        click(SettingsClose, Device::Mouse);
        require(s().modal() == SettingsPrompt && s().get(SettingsOnce).enabled, "missing shortcut exit decision");
        image("settings-exit");
        send(Key::Escape);
        require(a.shortcuts_open && !a.settings_prompt && a.key_editor->dirty, "back lost shortcut changes");
        outside();
        click(SettingsOnce);
        require(!a.shortcuts_open && a.keys.command(Key::F11, new_mods) == "EDIT_PASTE", "temporary binding not live");
        auto saved = [&] {
            StrokeOptions opt;
            return InputProfile::read(a.binding_path(), opt);
        };
        a.queue_input_settings();
        a.poll_input_settings(true);
        require(saved().command(Key::F11, new_mods).empty(), "background save published a session shortcut");

        stage = "modifier chords, scope persistence and independent temporary settings";
        a.open_shortcuts(true);
        layout();
        change(920, 0);
        send(Key::Command);
        require(s().get(927).selected && a.key_editor->mask == 4, "Command-as-Alt mapping ignored");
        send(Key::Shift, ui::Command | ui::Shift);
        send(Key::Shift, ui::Command, Input::KeyUp);
        send(Key::Command, 0, Input::KeyUp);
        require(a.key_editor->mask == 6 && s().get(926).selected, "key release lost a held chord");
        send(Key::Space);
        send(Key::Control, ui::Control);
        require(a.key_editor->mask == 9 && !a.space_held, "Space and Ctrl failed in the modifier panel");
        send(Key::Space, 0, Input::KeyUp);
        send(Key('2'), ui::Shift);
        require(a.key_editor->mask == 18 && s().get(930).selected, "modifier plus digit not recognized");
        image("modifier-chord-settings");
        outside();
        require(!a.settings_prompt && !a.shortcuts_open && !Preferences::read(a.opts.settings).modifier_scope,
                "browsing modifiers created unsaved changes or lost Common");
        a.open_shortcuts();
        layout();
        click(956);
        require(s().get(920).value == 0 && !s().contains(922), "modifier scope reset on reopening");
        click(956);
        require(s().contains(911), "could not return to shortcuts");
        click(SettingsClose);
        require(!a.shortcuts_open && !a.settings_prompt, "clean shortcut panel asked to save");

        a.settings_page = 2;
        a.modal_settings = true;
        layout();
        const auto bridge = a.preferences_.bridge_drag_gaps;
        click(3658);
        click(SettingsClose);
        click(SettingsOnce);
        a.preferences_.save(a.opts.settings);
        require(!a.modal_settings && a.preferences_.bridge_drag_gaps != bridge &&
                    Preferences::read(a.opts.settings).bridge_drag_gaps == bridge,
                "temporary preferences leaked into a subsequent save");
        review();
        image("session-settings");
        decision(SettingsArea::Environment, true);
        require(Preferences::read(a.opts.settings).bridge_drag_gaps != bridge &&
                    saved().command(Key::F11, new_mods).empty(),
                "saving one group wrote another");
        decision(SettingsArea::Input, false);
        require(!a.configuration && a.keys.command(Key::F11, new_mods).empty() &&
                    a.preferences_.bridge_drag_gaps != bridge,
                "reverting one group reverted a saved preference");
        a.open_shortcuts();
        layout();
        find(Key('V'), ui::Control);
        add();
        send(Key::Escape);
        click(SettingsOnce);
        review();
        decision(SettingsArea::Input, true);
        require(saved().command(Key::F11, new_mods) == "EDIT_PASTE", "saved session shortcut did not survive reload");

        stage = "discard live appearance changes and ignore net zero settings edits";
        a.settings_page = 0;
        a.modal_settings = true;
        layout();
        const auto theme = s().theme();
        const auto direction = a.vertical;
        change(332, theme == ui::Theme::Dark);
        change(334, !direction);
        outside();
        click(SettingsDiscard);
        require(s().theme() == theme && a.vertical == direction && !a.modal_settings,
                "discard failed to roll back the working theme and layout");
        a.modal_settings = true;
        layout();
        click(3650);
        click(3658);
        click(3658);
        send(Key::Escape);
        require(!a.modal_settings && !a.settings_prompt, "reverted changes triggered a prompt");
        a.modal_settings = true;
        layout();
        click(3658);
        click(347);
        review();
        decision(SettingsArea::Environment, false);
        require(a.preferences_.bridge_drag_gaps != bridge &&
                    Preferences::read(a.opts.settings).bridge_drag_gaps != bridge,
                "failed to restore saved setting");
        stage = "named configuration versions, two-way staging and per-chord conflict resolutions";
        auto open_backups = [&]() {
            a.menu_action("STUDIO_CONFIG_BACKUPS");
            layout();
            require(s().modal() == config::Panel && a.configuration && s().contains(config::Capture),
                    "backup manager menu is not reachable");
            return a.configuration;
        };
        auto field = [&](Id id, std::string text) {
            s().set_text(id, std::move(text));
            auto callback = s().get(id).on_event;
            callback(s(), id, {Input::Change});
        };
        auto double_version = [&] {
            require(a.configuration && !a.configuration->versions.empty(), "backup list is empty");
            const auto id = config::RowStart + a.configuration->selected.value_or(0);
            for (unsigned count : {1u, 2u}) {
                const auto pt = center(s().bounds(id));
                require(s().hit(pt) == id, "version row unavailable");
                for (auto type : {Input::Down, Input::Up}) {
                    ui::Event ev{type, Device::Mouse, 3};
                    ev.position = pt;
                    ev.button = 1;
                    ev.clicks = count;
                    s().dispatch(ev);
                }
                layout();
            }
            if (!s().contains(config::Apply))
                throw std::runtime_error("preview failed: " + a.configuration->notice);
        };
        auto incoming = open_backups();
        field(config::Title, "A - selected settings");
        click(config::Capture, Device::Mouse);
        if (incoming->versions.size() != 1 || incoming->selected != 0)
            throw std::runtime_error("no named configuration backup: " + incoming->notice);
        const auto archive = incoming->versions.front().path;
        const auto external = tmp / "export" / "exported.starbackup";
        incoming->export_file(external);
        require(read_file(archive) == read_file(external), "backup export changed the payload");
        field(config::Title, "comparison");
        click(config::Rename);
        require(!fs::exists(archive) && incoming->versions.front().title == "comparison", "backup rename failed");
        incoming->import_file(a, external);
        layout();
        require(incoming->versions.size() == 2, "backup import did not create a version");
        click(config::Remove);
        click(config::CancelDelete);
        require(incoming->versions.size() == 2 && fs::exists(external), "deleting without confirmation");
        click(config::Remove);
        click(config::ConfirmDelete);
        require(incoming->versions.size() == 1 && fs::exists(external), "deletion removed the external file");
        auto bad = read_file(external);
        bad[bad.size() / 2] ^= 1;
        auto damaged = tmp / "bad.starbackup";
        write_file_atomic(damaged, bad);
        bool invalid = false;
        try {
            incoming->import_file(a, damaged);
        } catch (const std::exception&) {
            invalid = true;
        }
        require(invalid && incoming->versions.size() == 1, "corrupt backup was accepted");
        image("backup-manager");
        double_version();
        require(std::ranges::none_of(incoming->rows, [](const auto& r) { return r.different; }),
                "an unmodified backup differs from the captured settings");
        click(config::Back);
        click(config::Close);

        auto binding = [&](const char* name) -> Binding& {
            auto it = std::ranges::find(a.keys.menu, name, &Binding::name);
            require(it != a.keys.menu.end(), "missing test command");
            return *it;
        };
        binding("EDIT_COPY").key = native_key(Key::F10);
        binding("EDIT_COPY").modifiers = 0;
        binding("FILE_SAVE").key = native_key(Key('C'));
        binding("FILE_SAVE").modifiers = a.keys.modifiers(ui::Control);
        a.keys.assign({0, 0, 2, Disable});
        a.preferences_.bridge_drag_gaps = bridge;
        const auto saved_reopen = a.preferences_.reopen;
        a.preferences_.reopen = !saved_reopen;
        a.preferences_.save(a.opts.settings);
        a.write_input_settings(a.keys, a.options);
        incoming = open_backups();
        double_version();
        auto choice_row = [&](std::string_view label) {
            auto& items = a.configuration->rows;
            auto it = std::ranges::find_if(items, [&](const auto& row) { return row.title == label && row.different; });
            require(it != items.end(), "option missing in comparison");
            return config::RowStart + 3 * std::size_t(it - items.begin());
        };
        const auto copy = choice_row(tr("key_manager.copy"));
        const auto env = choice_row(tr("pen.bridge"));
        const auto reopen = choice_row(tr("session.reopen"));
        image("backup-preview");
        click(config::Left);
        require(incoming->picked >= 5 && incoming->ready() && a.keys.command(Key('C'), ui::Control) == "FILE_SAVE",
                "bulk-left applied early");
        click(config::Right);
        require(incoming->ready() &&
                    std::ranges::none_of(incoming->rows, [](auto& r) { return r.selected == config::Side::Left; }),
                "bulk right left old choices behind");
        click(config::Clear);
        require(!incoming->picked && !s().get(config::Apply).enabled, "clear staged rows");
        click(env + 1);
        click(reopen + 2);
        click(copy + 1);
        require(incoming->conflicts.size() == 1 && !s().get(config::Apply).enabled &&
                    s().get(config::ConflictChoice).items.size() >= 4,
                "shortcut conflict was not reported");
        image("backup-conflict");
        auto solutions = s().get(config::ConflictChoice).items;
        auto it = std::ranges::find_if(solutions, [](auto& s) { return s.ends_with(tr("key_manager.copy")); });
        require(it != solutions.end(), "missing reassign option");
        change(config::ConflictChoice, unsigned(it - solutions.begin()));
        require(incoming->ready() && a.keys.command(Key('C'), ui::Control) == "FILE_SAVE" &&
                    saved().command(Key('C'), ui::Control) == "FILE_SAVE" && a.preferences_.bridge_drag_gaps == bridge,
                "staging a solution wrote the active profile");
        image("backup-compare");
        click(config::Apply);
        require(!a.configuration && a.keys.command(Key('C'), ui::Control) == "EDIT_COPY" &&
                    saved().command(Key('C'), ui::Control) == "EDIT_COPY" && !binding("FILE_SAVE").key &&
                    a.preferences_.bridge_drag_gaps != bridge && a.preferences_.reopen != saved_reopen &&
                    a.keys.resolve(0, 0, 2)->action == Disable,
                "apply ignored a staged side, conflict or unselected row");

        stage = "mixed save and revert within one preference group";
        a.modal_settings = true;
        a.settings_page = 2;
        layout();
        image("environment-header");
        const auto oldPan = a.preferences_.trackpad_pan, oldZoom = a.preferences_.trackpad_zoom;
        click(3658);
        click(3720);
        click(3721);
        click(SettingsClose);
        click(SettingsOnce);
        review();
        click(choice_row(tr("pen.pan")) + 2);
        click(choice_row(tr("pen.zoom")) + 1);
        image("session-mixed");
        click(config::Apply);
        const auto disk = Preferences::read(a.opts.settings);
        require(a.configuration && disk.trackpad_pan != oldPan && disk.trackpad_zoom == oldZoom &&
                    disk.bridge_drag_gaps != bridge && a.preferences_.bridge_drag_gaps == bridge &&
                    a.preferences_.trackpad_zoom == oldZoom,
                "partial session decision affected an unselected field");
        click(config::Left);
        click(config::Apply);
        require(!a.configuration && a.temporary_settings.empty() && a.preferences_.bridge_drag_gaps != bridge &&
                    a.preferences_.trackpad_pan != oldPan,
                "final revert lost a previously saved choice");
        auto all = [&](Id side) {
            review();
            click(side);
            if (!a.configuration->ready()) {
                std::string error = "No applicable changes for";
                for (auto area : a.temporary_settings)
                    error += " " + config::area_title(area);
                throw std::runtime_error(error + " " + a.configuration->notice);
            }
            click(config::Apply);
            if (a.configuration)
                throw std::runtime_error("session settings still open: " + a.configuration->notice);
        };
        stage = "capture and restore pending bindings without publishing a draft";
        a.open_shortcuts();
        layout();
        find(Key('C'), ui::Control);
        click(909);
        send(Key::F9, ui::Control | ui::Shift);
        click(config::Open);
        field(config::Title, "draft");
        click(config::Capture);
        require(a.configuration->selected && a.configuration->kind == config::Kind::Shortcuts,
                "the draft was not captured in its own category");
        click(config::Close);
        click(SettingsClose);
        click(SettingsDiscard);
        a.open_shortcuts();
        layout();
        click(config::Open);
        auto draft = std::ranges::find(a.configuration->versions, "draft", &config::Version::title);
        auto draft_index = std::size_t(draft - a.configuration->versions.begin());
        click(config::RowStart + draft_index);
        click(config::Preview);
        click(config::Left);
        click(config::Apply);
        require(!a.configuration && a.key_editor && a.key_editor->profile.command(Key::F9, new_mods) == "EDIT_COPY" &&
                    saved().command(Key('C'), ui::Control) == "EDIT_COPY" &&
                    a.keys.command(Key('C'), ui::Control) == "EDIT_COPY",
                "restoring the draft bypassed confirmation");
        click(SettingsClose);
        click(SettingsSave);
        require(saved().command(Key::F9, new_mods) == "EDIT_COPY", "save-and-exit skipped the draft binding");

        stage = "restore a single native pen property from a tool backup";
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        const auto width = a.options.pen.width_px;
        const auto pressure = a.options.pen.pressure;
        incoming = open_backups();
        change(config::Filter, unsigned(config::Kind::Tools));
        field(config::Title, "Pen options");
        click(config::Capture);
        click(config::Close);
        a.options.pen.width_px = width + 3;
        a.options.pen.pressure = !pressure;
        a.keys.store_tools(a.options);
        a.write_input_settings(a.keys, a.options);
        incoming = open_backups();
        change(config::Filter, unsigned(config::Kind::Tools));
        auto tools = std::ranges::find(incoming->versions, "Pen options", &config::Version::title);
        auto index = std::size_t(tools - incoming->versions.begin());
        click(config::RowStart + index);
        click(config::Preview);
        click(choice_row(tr("brush.size") + " (px)") + 1);
        click(config::Apply);
        require(!a.configuration && a.options.pen.width_px == width && a.options.pen.pressure != pressure &&
                    saved().slot("pen/thin")->options.pen.width_px == width &&
                    saved().slot("pen/thin")->options.pen.pressure != pressure,
                "restoring a pen width also replaced the pressure control");

        stage = "tool groups: editor draft, session rollback, saved material and palette order";
        auto original_book = std::move(a.brush_book);
        a.brush_book = {};
        a.brush_book.start({}, a.opts.settings);
        const auto palette_before = a.preferences_.liquid;
        const auto input_before = a.keys;
        const auto before_tools = a.options;
        const auto line_before = a.preferences_.line_selection;
        const auto gap_before = a.preferences_.bucket.close_gap_distance_px;
        const auto next_line = line_before == 0x324u ? 0x322u : 0x324u;
        const auto before_ink = a.keys.slot("ink-pen")->as_preset();
        auto tip = std::make_shared<brush::Mask>();
        tip->width = 4;
        tip->height = 3;
        tip->pixels = {0, 32, 180, 0, 45, 183, 255, 78, 0, 55, 45, 0};
        auto ink_style = std::make_shared<brush::Style>(*before_ink.style);
        ink_style->paper = tip;
        ink_style->size += 4;
        a.keys.add_brush({"ink-pen", before_ink.title, ink_style}, a.options);
        const std::string custom = "portable/round";
        auto imported = std::make_shared<brush::Style>();
        imported->tips = {tip};
        imported->size = 13.75;
        a.keys.add_brush({custom, "Travel pen", imported}, a.options);
        a.keys.edit_slot(custom)->toolbox = Tool::Brush;
        a.keys.edit_slot(custom)->shelf_group = "Travel";
        const std::string travel_box = toolbox_id(Tool::Brush, "Travel");
        a.keys.custom_classes["#class/81"] = "Travel class";
        a.keys.box_parent[travel_box] = "#class/81";
        a.keys.tool_symbols[travel_box] = {Tool::Pencil, 0x1b8271};
        a.keys.last_choice[travel_box] = "preset/" + custom;
        a.keys.populate_tool_bindings();
        a.keys.edit_slot(custom)->quick["pressure"] = false;
        a.keys.select(custom, a.options);
        a.keys.select("pen/pressure", a.options);
        a.options.pen.width_px = width + 7;
        a.keys.store_tools(a.options);
        a.keys.assign({tool_tag(Tool::Ink), 0, 3, Disable, custom});
        a.preferences_.liquid.group_order = {"brush", "fill", "pen"};
        a.preferences_.liquid.child_order["brush"] = {"preset/" + custom, "tool/BRSH"};
        a.preferences_.liquid.subtools = true;
        a.preferences_.liquid.presets = {custom, "pen/pressure", "ink-pen"};
        a.preferences_.line_selection = next_line;
        a.preferences_.bucket.close_gap_distance_px = gap_before + 1;
        const auto wanted_palette = a.preferences_.liquid;
        incoming = open_backups();
        change(config::Filter, unsigned(config::Kind::Tools));
        field(config::Title, "Portable palette");
        click(config::Capture);
        require(incoming->selected && incoming->versions[*incoming->selected].details == tr("backup.tool_groups"),
                "tool group version missing in the catalog");
        image("tool-group-catalog");
        click(config::Close);
        a.preferences_.liquid = palette_before;
        a.preferences_.line_selection = line_before;
        a.preferences_.bucket.close_gap_distance_px = gap_before;
        a.keys = input_before;
        a.options = before_tools;
        a.preferences_.save(a.opts.settings);
        a.publish_input(a.keys, a.options);
        auto show_group = [&](bool editor, std::string_view name = "Portable palette") {
            if (editor) {
                a.open_tool_manager();
                layout();
                click(config::Open);
                require(a.configuration->kind == config::Kind::Tools, "tool editor opened the wrong backup kind");
            } else {
                open_backups();
                change(config::Filter, unsigned(config::Kind::Tools));
            }
            auto& versions = a.configuration->versions;
            auto entry = std::ranges::find(versions, name, &config::Version::title);
            require(entry != versions.end(), "tool group backup missing");
            click(config::RowStart + std::size_t(entry - versions.begin()));
            click(config::Preview);
            if (!s().contains(config::Apply))
                throw std::runtime_error("cannot compare group: " + a.configuration->notice);
        };
        auto draft_group = [&] {
            show_group(true);
            if (!captures.empty()) {
                click(choice_row("Travel pen"));
                image("tool-group-tips");
                click(config::DetailClose);
            }
            click(config::Left);
            image("tool-group-compare");
            click(config::Apply);
            if (a.configuration)
                throw std::runtime_error("cannot stage tool group: " + a.configuration->notice);
            require(a.key_editor && a.key_editor->profile.slot(custom) && !a.keys.slot(custom) &&
                        a.key_editor->profile.slot("ink-pen")->options.ink_style->paper &&
                        a.preferences_.liquid.groups() == palette_before.groups() && !saved().slot(custom),
                    "tool group editor published before confirmation");
            click(SettingsClose);
            require(a.settings_prompt.has_value(), "restored tool draft skipped the close prompt");
        };
        draft_group();
        click(SettingsDiscard);
        require(!a.keys.slot(custom) && a.preferences_.line_selection == line_before && !fs::exists(a.brush_book.path),
                "discarded tool group created a library");
        draft_group();
        click(SettingsOnce);
        require(a.keys.slot(custom) && a.keys.current(Tool::Ink) == custom &&
                    a.keys.parent_of(Tool::Brush, "Travel") == "#class/81" &&
                    a.keys.tool_symbols.at(travel_box).background == 0x1b8271 &&
                    a.keys.last_choice.at(travel_box) == "preset/" + custom &&
                    a.keys.current(Tool::Pen) == "pen/pressure" && a.options.pen.width_px == width + 7 &&
                    a.preferences_.liquid.groups() == wanted_palette.groups() &&
                    a.preferences_.line_selection == next_line &&
                    a.preferences_.bucket.close_gap_distance_px == gap_before + 1,
                "temporary palette lost selection, property, material or order");
        a.preferences_.save(a.opts.settings);
        a.queue_input_settings();
        a.poll_input_settings(true);
        auto persistent_prefs = Preferences::read(a.opts.settings);
        require(!saved().slot(custom) && !saved().custom_classes.contains("#class/81") &&
                    !saved().tool_symbols.contains(travel_box) && saved().current(Tool::Pen) == "pen/thin" &&
                    saved().slot("pen/thin")->options.pen.width_px == width &&
                    persistent_prefs.liquid.groups() == palette_before.groups() &&
                    persistent_prefs.line_selection == line_before &&
                    persistent_prefs.bucket.close_gap_distance_px == gap_before && !fs::exists(a.brush_book.path),
                "a session-only palette reached automatic saves");
        all(config::Left);
        require(!a.keys.slot(custom) && a.keys.current(Tool::Pen) == "pen/thin" && a.options.pen.width_px == width &&
                    a.preferences_.liquid.groups() == palette_before.groups() &&
                    a.keys.slot("ink-pen")->options.ink_style->size == before_ink.style->size &&
                    a.preferences_.line_selection == line_before &&
                    a.preferences_.bucket.close_gap_distance_px == gap_before,
                "group rollback lost the previous registered tools");
        draft_group();
        click(SettingsOnce);
        all(config::Right);
        auto library = brush::read_library(a.brush_book.path);
        auto portable = std::ranges::find(library, custom, &brush::Preset::id);
        require(portable != library.end() && portable->style->tips.at(0)->pixels == tip->pixels &&
                    saved().slot(custom) && saved().current(Tool::Pen) == "pen/pressure" &&
                    Preferences::read(a.opts.settings).liquid.groups() == wanted_palette.groups(),
                "saving a temporary group lost its material or selection on disk");
        show_group(false);
        for (auto& r : a.configuration->rows)
            if (r.different)
                throw std::runtime_error("saved palette differs in " + r.section + " / " + r.title);
        click(config::Back);
        click(config::Close);
        stage = "tool group restore rolls back the settings files when the brush library rejects a write";
        show_group(false, "Pen options");
        click(config::Left);
        a.brush_book.protected_file = true;
        click(config::Apply);
        require(a.configuration && !a.configuration->notice.empty() && a.keys.slot(custom) && saved().slot(custom) &&
                    Preferences::read(a.opts.settings).liquid.groups() == wanted_palette.groups() &&
                    Preferences::read(a.opts.settings).line_selection == next_line,
                "a failed library write published a partial group");
        a.brush_book.protected_file = false;
        click(config::Apply);
        if (a.configuration)
            throw std::runtime_error("cannot retry tool group: " + a.configuration->notice);
        library = brush::read_library(a.brush_book.path);
        require(!a.keys.slot(custom) && !saved().slot(custom) &&
                    std::ranges::find(library, custom, &brush::Preset::id) == library.end() &&
                    a.preferences_.liquid.groups() == palette_before.groups() &&
                    a.preferences_.line_selection == line_before,
                "removing a tool group left a brush that would reappear on restart");
        stage = "saving a restored group from the input editor";
        draft_group();
        click(SettingsSave);
        library = brush::read_library(a.brush_book.path);
        require(!a.settings_prompt && !a.key_editor && !a.configuration && saved().slot(custom) &&
                    std::ranges::find(library, custom, &brush::Preset::id) != library.end() &&
                    a.preferences_.line_selection == next_line &&
                    Preferences::read(a.opts.settings).liquid.groups() == wanted_palette.groups(),
                "the tool editor did not save its restored palette and brush library");
        a.preferences_.liquid = palette_before;
        a.preferences_.line_selection = line_before;
        a.preferences_.bucket.close_gap_distance_px = gap_before;
        a.keys = input_before;
        a.options = before_tools;
        a.brush_book = std::move(original_book);
        a.preferences_.save(a.opts.settings);
        a.publish_input(a.keys, a.options);
        layout();

        stage = "temporary modifier rules and nested tablet preferences";
        a.open_shortcuts(true);
        layout();
        send(Key::Shift, ui::Shift);
        change(933, 1);
        outside();
        click(SettingsOnce);
        require(a.keys.resolve(0, 0, 2)->action == Native && saved().resolve(0, 0, 2)->action == Disable,
                "temporary modifier replaced the saved rule");
        all(config::Left);
        require(a.keys.resolve(0, 0, 2)->action == Disable, "rule rollback failed");
        a.modal_settings = true;
        a.settings_page = 2;
        layout();
        const auto before = a.preferences_.bridge_drag_gaps;
        click(3658);
        click(3659);
        const auto model = a.calibration->model;
        const auto button = (a.preferences_.side_eraser(model) + 1) % 4;
        change(3756, button);
        click(SettingsClose);
        click(SettingsSave);
        require(a.modal_settings && Preferences::read(a.opts.settings).bridge_drag_gaps == before,
                "tablet save published the parent draft");
        click(SettingsClose);
        click(SettingsDiscard);
        require(a.preferences_.bridge_drag_gaps == before && a.preferences_.side_eraser(model) == button &&
                    Preferences::read(a.opts.settings).side_eraser(model) == button,
                "parent discard lost tablet settings");

        stage = "temporary brush parameters, previews and export settings";
        a.choose_tool(Tool::Ink, "ink-pen");
        a.open_brushes();
        layout();
        const auto original_size = a.brush_editor->style.size;
        const auto active = a.brush_editor->id;
        const auto original_name = a.keys.slot(active)->title;
        a.brush_editor->style.size = original_size + 1;
        field(3805, "Temporary Pen");
        outside();
        click(SettingsOnce);
        require(!a.brush_editor && a.keys.slot(active)->options.ink_style->size == original_size + 1,
                "session brush parameters did not apply");
        a.update_brush([](auto& brush) { brush.size += 2; });
        a.queue_input_settings();
        a.poll_input_settings(true);
        require(saved().slot(active)->title == original_name, "temporary brush name leaked into input file");
        all(config::Left);
        require(a.keys.slot(active)->title == original_name &&
                    a.keys.slot(active)->options.ink_style->size == original_size,
                "brush rollback did not restore both the name and the size");
        stage = "temporary print and finish settings";
        a.open_print(false);
        layout();
        const auto prev_page = a.preferences_.page;
        field(21806, "107");
        click(SettingsClose);
        click(SettingsSave);
        require(a.printer.visible && !a.printer.error.empty(), "a bad print margin was accepted");
        field(21806, "23");
        click(SettingsClose);
        click(SettingsOnce);
        require(!a.printer.visible && !a.printer.prepare.valid() && a.preferences_.page.margin_mm == 23 &&
                    Preferences::read(a.opts.settings).page == prev_page,
                "closing print settings started a print action");
        all(config::Left);
        a.open_finish();
        layout();
        const bool white = a.finishing.draft.white;
        click(23809);
        click(23801);
        click(SettingsOnce);
        require(!a.finishing.visible && !a.finish_job.writing.valid() && a.preferences_.finish_export.white != white,
                "closing the finish panel queued output or missed changes");
        all(config::Right);
        require(Preferences::read(a.opts.settings).finish_export.white != white, "finish options failed to persist");
        stage = "discard the movie configuration without exporting";
        a.open_movie(false);
        layout();
        click(23608);
        click(23601);
        click(SettingsDiscard);
        require(!a.movie_dialog.visible && !a.movies.busy(), "discarding a movie dialog queued an export");
        stage = "revert temporary light table settings";
        a.open_light_settings();
        layout();
        const auto old_light = a.preferences_.table;
        const auto persistent_light = a.project.light_version();
        click(20520);
        click(20526);
        click(20501);
        click(SettingsOnce);
        require(!a.light_editor && a.preferences_.table.clear != old_light.clear &&
                    a.project.light_version() == persistent_light,
                "temporary light table settings reached storage");
        all(config::Left);
        require(a.preferences_.table == old_light, "failed to revert light table preferences");
        a.liquid.settings = true;
        layout();
        click(14612);
        const auto old_rotation = a.preferences_.liquid.rotate;
        click(14620);
        click(14601);
        click(SettingsOnce);
        all(config::Left);
        require(a.preferences_.liquid.rotate == old_rotation, "compact gesture rollback");
        a.open_pager_settings();
        layout();
        const auto old_policy = a.preferences_.liquid.page_return;
        change(25202, (unsigned(old_policy) + 1) % 3);
        outside();
        click(SettingsOnce);
        all(config::Left);
        require(a.preferences_.liquid.page_return == old_policy, "pager rollback");

        stage = "playback, timeline and project color session review";
        const auto old_play = a.playback_settings();
        a.open_motion_options();
        layout();
        click(858);
        click(21734);
        click(852);
        click(SettingsOnce);
        require(!a.motion && !a.motion_options && a.loop_motion != old_play.loop, "closing settings started motion");
        all(config::Left);
        require(a.playback_settings() == old_play, "motion range rollback");
        const auto view = a.panels.layout.first(Panel::Timing);
        const auto prior_timing = a.timing_values(view);
        const bool editing = a.timing_edit;
        a.timing_view = view;
        a.timing_options = true;
        layout();
        click(874);
        click(876);
        click(878);
        click(872);
        click(SettingsOnce);
        require(!a.timing_options && a.timing_edit != editing && a.project.light_version() == persistent_light,
                "temporary timeline flags were lost or changed the saved display");
        all(config::Left);
        require(a.timing_edit == editing && a.timing_values(view) == prior_timing, "timeline flags did not roll back");
        const auto color = a.profile;
        a.open_color_panel();
        layout();
        click(13017);
        click(13002);
        click(SettingsOnce);
        require(!a.modal_color && a.profile != color && a.stored_profile() == color,
                "temporary proof setting leaked into project publication");
        all(config::Left);
        require(a.profile == color && !a.temporary_color, "working color configuration not restored");
        a.preferences_ = previous_prefs;
        a.settings_page = previous_page;
        a.opts.settings = previous_file;
        a.keys = previous_profile;
        a.options = previous_options;
        layout();
    }
    void input() {
        stage = "shortcut scopes";
        auto& profile = a.keys;
        for (auto code : {'B', 'N', 'M'})
            std::erase_if(profile.tools, [&](auto& b) { return b.key == unsigned(code); });
        for (unsigned i = 0; i < 3; i++) {
            auto slot = profile.subtools.at(i).id;
            auto bound = std::ranges::find(profile.tools, slot, &Binding::subtool);
            require(bound != profile.tools.end(), "shortcut manager hides a pen");
            bound->key = unsigned("BNM"[i]);
        }
        for (unsigned i = 0; i < 3; i++) {
            key(Key("BNM"[i]));
            require(profile.current(Tool::Pen) == profile.subtools.at(i).id, "key activates exact pen");
        }
        profile.assign({tool_tag(Tool::Pen), 0, 2, tool_tag(Tool::Eraser), {}, "eraser/line"});
        profile.assign({tool_tag(Tool::Pen), 0, 2, tool_tag(Tool::Eraser), "pen/thin", "eraser/part"});
        auto resolve = [&](std::string s) { return profile.resolve(tool_tag(Tool::Pen), 0, 2, s)->target; };
        require(resolve("pen/thin") == "eraser/part" && resolve("pen/normal") == "eraser/line", "subtool override");
        auto temporary_eraser = [&](char keycode, std::string_view slot) {
            key(Key(keycode));
            auto prior = a.project.key(a.project.active_id());
            ui::Event down{Input::Down, Device::Pen, 1};
            down.position = center(a.paper);
            down.pressure = .7f;
            down.button = 1;
            down.modifiers = ui::Shift;
            s().dispatch(down);
            require(a.gesture && a.effective_tool == Tool::Eraser && a.contact_subtool == slot,
                    "wrong held eraser variant");
            ui::Event escape{Input::KeyDown, Device::Keyboard};
            escape.key = Key::Escape;
            require(a.keyboard(escape) && !s().captured(), "cancel binding did not release the pen");
            require(!a.gesture && a.project.current(prior) && a.options.tool == Tool::Pen,
                    "temporary eraser changed the selected pen");
            layout();
        };
        temporary_eraser('B', "eraser/line");
        temporary_eraser('N', "eraser/part");
        profile.inherit(tool_tag(Tool::Pen), 0, 2, "pen/thin");
        require(resolve("pen/thin") == "eraser/line", "restore tool inheritance");
        temporary_eraser('N', "eraser/line");
        key(Key('M'));
        auto remapped = profile;
        remapped.command_alt = true;
        remapped.command_control = false;
        remapped.select_mask = 32;
        require(remapped.hint("timeline.select_multiple_drawings").find("⌥") != std::string::npos,
                "selection hint ignored the user's mapping");
        auto focus = std::ranges::find(remapped.menu, "STUDIO_FOCUS", &Binding::name);
        require(focus != remapped.menu.end(), "missing focus shortcut");
        focus->key = 'R';
        focus->modifiers = 4;
        require(remapped.hint("layout.show_panels_tab").find("⌘ + R") != std::string::npos,
                "focus tooltip did not refresh after rebinding");
        auto original = a.project.active_id();
        auto other = a.project.drawings()[1].id;
        a.project.reference(std::array{other});
        profile.assign({tool_tag(Tool::Pen), 0, 2 | 16, InspectLight, "pen/pressure"});
        key(Key('2'), ui::Shift);
        require(a.preview_source == original && a.project.active_id() == other, "per-pen light-table chord");
        require(!a.contact_modifiers(ui::Shift) && a.contact_modifiers(ui::Control | ui::Shift) == 1,
                "preview consumed other modifiers or left a drawing shortcut active");
        ui::Event up{Input::KeyUp, Device::Keyboard};
        up.key = Key::Shift;
        a.keyboard(up);
        require(a.project.active_id() == original && !a.preview_source && a.contact_modifiers(ui::Shift) == 2,
                "release light-table chord");
        a.project.unreference(other);
        layout();
        key(Key('K'), ui::Command | ui::Alt | ui::Shift);
        require(a.shortcuts_open && a.key_editor, "editable shortcut command");
        image("keys");
        a.commit_bindings();
        layout();
        StrokeOptions restored{};
        auto reopened = InputProfile::read(a.binding_path(), restored);
        require(reopened.current(Tool::Pen) == "pen/pressure" &&
                    reopened.match_tools(Key('M'), 0)[0].subtool == "pen/pressure",
                "saved exact shortcuts");
    }
    void roll_window(Id view, ui::Point move) {
        auto& dock = a.panels.layout.dock;
        auto root = dock.stack(view);
        auto expanded = a.panels.cell(root)->area;
        auto control = [&](Id local) { return a.panels.control(view, local).value(); };
        auto send = [&](Input type, P pos) {
            ui::Event ev{type, Device::Mouse, 4};
            ev.surface = s().surface_of(control(PanelMore));
            ev.button = 1;
            ev.position = pos;
            require(s().dispatch(ev), "floating title event was not dispatched");
        };
        auto toggle = [&] {
            auto pos = center(s().bounds(control(PanelCollapse)));
            send(Input::Down, pos);
            send(Input::Up, pos);
            layout();
        };
        auto icons = [&] {
            return std::array{s().bounds(control(PanelCollapse)), s().bounds(control(PanelMore)),
                              s().bounds(control(PanelClose))};
        };
        const auto positions = icons();
        toggle();
        require(dock.state().nodes.at(root).fold == ui::DockFold::Icons, "window did not fold");
        require(icons() == positions, "collapsed window moved title actions");
        auto grab = s().bounds(control(PanelCollapse));
        P at{grab.x - 30, grab.y + 10};
        send(Input::Down, at);
        send(Input::Move, {at.x + move.x, at.y + move.y});
        send(Input::Up, {at.x + move.x, at.y + move.y});
        layout();
        require(dock.state().nodes.at(root).fold == ui::DockFold::Icons, "drag expanded the window");
        toggle();
        auto after = a.panels.cell(root)->area;
        require(after.h == expanded.h && after.w == expanded.w && after.x == expanded.x + move.x &&
                    after.y == expanded.y + move.y,
                "rolled window lost expanded geometry");
    }
    Id external_view{}, external_light{}, external_document{};
    void native_panels(unsigned step) {
        // Native panel activation normally precedes pointer dispatch. This
        // driver injects the entire gesture directly without a system click.
        s().dispatch({Input::WindowFocus});
        stage = "desktop floating window";
        auto& desk = a.panels.layout;
        auto& dock = desk.dock;
        if (a.window->desktop().compositor_positions && step < 4) {
            if (step == 0) {
                a.set_compact(false);
                a.choose_layout(StudioLayout::standard());
                layout();
                external_view = desk.first(Panel::Wheel);
                a.position_panel(external_view, 5);
                layout();
            } else if (step == 1) {
                const auto root = dock.stack(external_view);
                auto tab = a.panels.tab_handles.at(external_view);
                require(a.panels.detached.contains(root) && s().surface_of(tab) == root &&
                            s().get(tab).system_drag_handle,
                        "managed window missing compositor drag region");
                a.position_panel(external_view, 1);
                layout();
            } else if (step == 2) {
                require(a.panels.detached.empty() && !s().surface_of(a.panels.tab_handles.at(external_view)),
                        "re-docking a compositor-placed window failed");
                a.new_document(true);
                external_document = a.active_view;
                layout();
            } else {
                require(s().surface_of(Canvas) == dock.stack(external_document),
                        "new window stayed inside the primary");
                std::cout << "COMPOSITOR WINDOW AND REDOCK" << std::endl;
            }
            return;
        }
        if (!step) {
            a.set_compact(false);
            a.choose_layout(StudioLayout::standard());
            layout();
            auto desktop = a.window->desktop();
            require(!desktop.work_areas.empty(), "no desktop positioning");
            a.show_panel(Panel::Wheel);
            layout();
            auto view = external_view = desk.first(Panel::Wheel);
            auto handle = a.panels.tab_handles.at(view);
            auto pos = center(s().bounds(handle));
            auto first = desktop.work_areas.front();
            std::cout << "ORIGIN " << desktop.origin.x << " " << desktop.origin.y << std::endl;
            for (auto r : desktop.work_areas) {
                std::cout << "SCREEN " << r.x << " " << r.y << " " << r.w << " " << r.h << std::endl;
                if (r.x > first.x)
                    first = r;
            }
            if (std::getenv("RETAS_TEST_LEFT"))
                for (auto r : desktop.work_areas)
                    if (r.x < first.x)
                        first = r;
            P outside{first.x + first.w * .40f - desktop.origin.x, first.y + 415 - desktop.origin.y};
            if (s().viewport().contains(outside))
                outside.x = first.x + 80 - desktop.origin.x;
            require(!s().viewport().contains(outside), "test requires space beside the main window");
            pointer(Input::Down, Device::Mouse, pos);
            pointer(Input::Move, Device::Mouse, outside);
            pointer(Input::Up, Device::Mouse, outside);
            layout();
            const auto id = dock.stack(view);
            require(a.panels.detached.contains(id) && s().surface_of(a.panels.tab_handles.at(view)) == id,
                    "release outside window did not create a native surface");
            auto stored = a.panels.detached.at(id);
            std::cout << "REQUESTED " << stored.x + desktop.origin.x << "," << stored.y + desktop.origin.y << " "
                      << stored.w << "x" << stored.h << std::endl;
            std::cout << "DETACHED " << id << std::endl;
        } else if (step == 1) {
            auto id = dock.stack(external_view);
            roll_window(external_view, {0, 23});
            a.remember_layout();
            auto saved = Layouts::read(a.opts.settings);
            require(saved.session && saved.session->dock.state().floats == dock.state().floats,
                    "desktop placement was not saved");
            require(a.panels.detached.contains(id), "rolled window lost native surface");
            std::cout << "ROLLED AND MOVED " << id << std::endl;
        } else if (step == 2) {
            auto id = dock.stack(external_view);
            stage = "locate main layers target";
            auto dest = desk.first(Panel::Layers);
            auto tab = a.panels.tab_handles.at(external_view);
            require(a.panels.tab_handles.contains(dest), "missing main layer tab");
            auto end = center(s().bounds(a.panels.tab_handles.at(dest)));
            stage = "translate detached input";
            auto at = a.panels.detached.at(id);
            ui::Event e{Input::Down, Device::Mouse, 1};
            e.button = 1;
            e.surface = id;
            e.position = center(s().bounds(tab));
            require(s().hit(e.position, id) == tab, "title outside surface hit bounds");
            require(s().dispatch(e) && a.panels.drag, "panel did not receive pointer down");
            e.type = Input::Move;
            e.position = {end.x - at.x, end.y - at.y};
            a.preferences_.snap = DockSnap::Immediate;
            require(s().dispatch(e) && a.panels.drag, "panel lost capture");
            std::cout << "TARGET " << a.panels.drag->target << " wanted=" << dock.stack(dest) << " coords=" << end.x
                      << ',' << end.y << " motion=" << a.panels.drag->last.x << ',' << a.panels.drag->last.y
                      << " origin=" << at.x << ',' << at.y << std::endl;
            e.type = Input::Up;
            s().dispatch(e);
            layout();
            std::cout << "POST detached=" << a.panels.detached.size() << " destination=" << dock.stack(dest)
                      << " placed=" << dock.stack(external_view) << std::endl;
            stage = "check docked tab";
            require(a.panels.tab_handles.contains(external_view), "docked view disappeared after dropping on a tab");
            require(a.panels.detached.empty() && dock.stack(dest) == dock.stack(external_view) &&
                        !s().surface_of(a.panels.tab_handles.at(external_view)),
                    "drag back to dock");
            std::cout << "REDOCKED" << std::endl;
            auto areas = a.window->desktop().work_areas;
            auto another = std::ranges::max_element(areas, {}, &ui::Rect::x);
            if (std::getenv("RETAS_TEST_LEFT"))
                another = std::ranges::min_element(areas, {}, &ui::Rect::x);
            const auto display = *another;
            external_light = desk.make(Panel::LightTable);
            auto light = dock.float_view(external_light, {32, 34, 370, 510});
            dock.move_float(light, {32, 34, 370, 510}, P{display.x + 32, display.y + 30});
            layout();
        } else if (step == 3) {
            stage = "film across native surfaces";
            auto light = dock.stack(external_light);
            auto target = a.panels.control(external_light, 18460).value();
            auto dest = center(s().bounds(target));
            auto at = a.panels.detached.at(light);
            dest.x += at.x;
            dest.y += at.y;
            auto source = desk.first(Panel::Filmstrip);
            auto strip = a.panels.control(source, ThumbStart).value();
            auto r = s().bounds(strip);
            P from{r.x + 66 + 94 + 19, r.y + 14};
            require(s().hit(from) == strip && !s().viewport().contains(dest), "detached light target");
            pointer(Input::Down, Device::Pen, from);
            pointer(Input::Move, Device::Pen, dest);
            require(a.film_drop && a.film_drop->surface == light && a.film_drop->target == App::FilmDrop::LocalLight,
                    "cross-screen drag target");
            pointer(Input::Up, Device::Pen, dest);
            layout();
            auto local = a.project.references(ReferenceScope::Drawing);
            require(local.size() == 1 && local.front().id == a.project.drawings()[1].id,
                    "wrong cross-display registration");
            std::cout << "FILM TO EXTERNAL LIGHT" << std::endl;
            a.new_document(true);
            external_document = a.active_view;
            auto window = dock.stack(external_document);
            auto desk = a.window->desktop();
            dock.move_float(window, {34, 35, 560, 540}, P{desk.origin.x + at.x + 400, desk.origin.y + at.y});
            layout();
        } else if (step == 4) {
            stage = "detached drawing and Xsheet";
            auto window = dock.stack(external_document);
            require(s().surface_of(Canvas) == window, "external drawing has no native canvas");
            auto point = center(s().bounds(Canvas));
            require(s().hit(point, window) == Canvas, "external canvas input");
            ui::Event hover{Input::Move, Device::Pen, 1};
            hover.surface = window;
            hover.position = point;
            s().dispatch(hover);
            a.sync_cursor();
            require(a.cursor && *a.cursor == point, "detached canvas lost its hover cursor");
            require(a.canvas_surface(window) && !a.canvas_surface(0), "wrong display drives detached playback");
            auto scope = a.exposure_scope(false);
            auto pixels =
                std::ceil(s().bounds(Canvas).w * double(a.window->surface_scale(window)) * std::max(1., a.zoom));
            require(scope.bounds.width == pixels, "exposure did not use canvas backing pixels");
            ui::Event ev{Input::Down, Device::Pen, 1};
            ev.button = 1;
            ev.surface = window;
            ev.position = point;
            ev.pressure = .78;
            s().dispatch(ev);
            ev.position.x += 22;
            ev.type = Input::Move;
            s().dispatch(ev);
            ev.position.x += 20;
            ev.type = Input::Up;
            s().dispatch(ev);
            settle_ink();
            require(count() == 1, "pen in separate native view");
            a.toggle_sheet();
            layout();
            require(s().surface_of(SheetGrid) == window, "Xsheet stayed on the primary screen");
            std::cout << "DETACHED PEN AND SHEET" << std::endl;
            a.close_float(window);
            layout();
            require(!a.active_view && s().surface_of(Canvas) == 0 && count() == 1,
                    "closing the separate drawing lost history");
            a.command(RETAS_UNDO);
            require(!count(), "undo from the original view");
            std::cout << "UNDO IN ORIGINAL VIEW" << std::endl;
        }
    }
    void fractional_screen() {
        stage = "1366 x 768 desktop at 150 percent";
        const auto saved = s().viewport();
        const auto expanded = a.panels.expanded;
        constexpr float dpi = 1.5f;
        for (auto height : {768, 678}) {
            s().resize(1366.f / dpi, height / dpi);
            layout();
            auto first = s().paint(dpi);
            require(first.damage == std::vector<ui::Rect>{first.viewport}, "partial first frame after resize");
            require(s().contains(Canvas) && s().hit(center(s().bounds(Canvas))) == Canvas,
                    "small desktop canvas is not accessible");
            require(s().contains(SheetToggle) && s().hit(center(s().bounds(SheetToggle))) == SheetToggle,
                    "small desktop cannot open the Xsheet");
            auto timeline = a.panels.layout.first(Panel::Timing);
            auto grid = a.panels.control(timeline, TimeStart);
            image("fractional-desktop-" + std::to_string(height), dpi);
            if (!grid) {
                const auto node = a.panels.display.stack(timeline);
                const auto& rows = a.panels.cells;
                const auto row = std::ranges::find(rows, node, &ui::DockCell::node);
                require(row != rows.end(), "folded timeline missing its rail");
                auto arrow = s().hit({row->area.x + row->area.w - 62, row->area.y + 14});
                require(arrow && s().get(arrow).tip == tr("docking.expand_panel_group"),
                        "folded timeline cannot be expanded");
                click(arrow, Device::Mouse);
                grid = a.panels.control(timeline, TimeStart);
                image("fractional-expanded", dpi);
            }
            require(grid && s().hit(center(s().bounds(*grid))) == *grid, "small desktop timeline is not accessible");
            click(SheetToggle, Device::Mouse);
            require(s().contains(SheetGrid) && s().hit(center(s().bounds(SheetGrid))) == SheetGrid,
                    "small desktop cannot edit sheet cells");
            a.toggle_sheet();
            layout();
        }
        a.panels.expanded = expanded;
        s().resize(saved.w, saved.h);
        layout();
    }
    void panels() {
        stage = "multi-view layout";
        a.set_compact(false);
        layout();
        auto& desk = a.panels.layout;
        const auto layers = desk.first(Panel::Layers);
        const auto floating = desk.duplicate(layers);
        a.position_panel(floating, 0);
        layout();
        auto& dock = desk.dock;
        const auto stack = dock.stack(floating);
        const auto frame = dock.state().floats.back();
        stage = "pin floating group in focus mode";
        click(a.panels.control(floating, PanelPin).value());
        auto previous = dock.state();
        key(Key::Tab);
        require(a.hide_panels && a.panels.shown(floating) && !a.panels.shown(layers) && dock.state() == previous,
                "focus lost the pinned window or changed the dock tree");
        click(a.panels.control(floating, PanelCollapse).value());
        require(a.panels.control(floating, PanelPin).has_value(), "collapsed pin missing");
        click(a.panels.control(floating, PanelCollapse).value());
        click(a.panels.control(floating, PanelPin).value());
        require(!a.panels.shown(floating) && a.hide_panels, "unpinning left a focused window open");
        key(Key::Tab);
        require(dock.state() == previous && a.panels.shown(floating) && a.panels.shown(layers),
                "leaving focus did not restore the window");
        stage = "multi-view layout";
        const auto bindings = a.keys.menu;
        a.keys.menu.insert(a.keys.menu.begin(), Binding{"WINDOW_LAYER", unsigned('Y'), 0});
        click(a.panels.control(floating, PanelCollapse).value());
        require(!a.panels.shown(floating) && a.panels.control(floating, PanelMore),
                "rolled title should not count as visible panel contents");
        key(Key('Y'));
        require(a.panels.shown(floating) && a.panels.shown(layers) && dock.state().floats.back() == frame,
                "shortcut did not reopen the same rolled floating layer panel");
        key(Key('Y'));
        require(dock.state().nodes.at(stack).fold == ui::DockFold::Icons && a.panels.shown(layers),
                "shortcut folded the docked duplicate");
        const auto other = desk.duplicate(desk.first(Panel::Channels));
        dock.dock(other, stack, ui::DockEdge::Tab);
        a.fold(stack, ui::DockFold::Hidden);
        layout();
        key(Key('Y'));
        require(a.panels.shown(floating) && !a.panels.shown(other) && dock.state().floats.back() == frame,
                "shortcut did not restore the requested hidden tab");
        desk.close(other);
        desk.close(floating);
        a.keys.menu = bindings;
        layout();
        auto channel = desk.first(Panel::Channels);
        auto second = desk.duplicate(channel);
        a.position_panel(second, 0);
        layout();
        roll_window(second, {12, 19});
        auto color = a.options.color;
        a.pick_channel_model(channel, ColorModel::RGB);
        a.pick_channel_model(second, ColorModel::Lab);
        layout();
        require(a.options.color == color, "model switch modified drawing color");
        a.set_channel(ColorModel::RGB, 0, 238, true);
        require(a.color_values(ColorModel::RGB)[0] == 238 && a.options.color != color, "RGB change");
        auto root = *a.panels.control(second, PanelMore);
        root = s().get(root).parent;
        require(s().get(a.panels.tab_handles.at(second)).translucent, "floating title skipped the glass material");
        require(s().get(root).translucent, "floating palette lacks glass");
        const auto which = desk.dock.stack(second);
        const auto* dst = a.panels.cell(desk.dock.stack(desk.first(Panel::Layers)));
        auto title = s().bounds(a.panels.tab_handles.at(second));
        a.drag_event({Input::Down, Device::Pen, 1, 0, center(title)}, Grip::Tab, second, which, which);
        a.drag_event({Input::Move, Device::Pen, 1, 0, center(dst->area)}, Grip::Tab, second, which, which);
        require(!a.panels.drag->target && !a.panels.drag->waiting, "floating palette snapped to contents");
        auto top = center(dst->area);
        top.y = dst->area.y + 12;
        a.drag_event({Input::Move, Device::Pen, 1, 0, top}, Grip::Tab, second, which, which);
        require(a.panels.drag->waiting && !a.panels.drag->target, "crossing a header immediately docked");
        a.panels.drag->proposed_since -= 1s;
        a.drag_preview(top);
        require(a.panels.drag->target == dst->node, "paused title drag did not dock");
        a.panels.drag.reset();
        // A single floating tab keeps its original pointer offset. Several
        // queued moves need one feedback update and Up uses its own position.
        const auto floatingBox = a.panels.cell(which)->area;
        auto previousSnap = a.preferences_.snap;
        a.preferences_.snap = DockSnap::Free;
        P grab{title.x + 8, title.y + 18};
        auto send = [&](Input type, P delta) {
            a.drag_event({type, Device::Mouse, 1, 0, {grab.x + delta.x, grab.y + delta.y}}, Grip::Tab, second, which,
                         which);
        };
        send(Input::Down, {});
        send(Input::Move, {5, 8});
        send(Input::Move, {18, 21});
        a.update_liquid(Clock::now());
        require(s().bounds(DockGhost) == ui::Rect{floatingBox.x + 18, floatingBox.y + 21, floatingBox.w, floatingBox.h},
                "floating title jumped to a fixed grab point");
        send(Input::Up, {24, 33});
        require(!a.panels.drag && s().bounds(DockGhost).empty() && desk.dock.stack(second) == which &&
                    desk.dock.state().floats.back().bounds.x == floatingBox.x + 24 &&
                    desk.dock.state().floats.back().bounds.y == floatingBox.y + 33,
                "floating drop lost the release point or changed surface");
        a.preferences_.snap = previousSnap;
        a.remember_layout();
        auto saved = Layouts::read(a.opts.settings);
        require(saved.session && saved.session->panels.at(channel).model == ColorModel::RGB &&
                    saved.session->panels.at(second).model == ColorModel::Lab,
                "independent models survive reopen");
        a.switch_language("ja");
        layout();
        require(tr("xsheet.title") == "シート", "Japanese switch");
        a.switch_language("en");
        layout();
        require(tr("xsheet.title") == "Xsheet", "English switch");
        a.switch_language("zh-Hans");
        layout();
        image("desktop");
    }
    void delivery() {
        stage = "working and delivery dialogs";
        a.save_all();
        layout();
        require(a.cut.page == CutPage::Save, "save new cut as working directory");
        a.cut.parent = tmp;
        a.cut.fields[0] = "my-cut";
        a.publish_cut();
        a.cut.job.wait();
        a.finish_publish();
        layout();
        require(!a.project.modified() && a.project.working_cut() && a.project.packed() &&
                    fs::is_regular_file(tmp / "my-cut.star") && fs::exists(a.project.sheet_path()),
                "published working cut");
        a.cut_page(CutPage::Export);
        layout();
        a.cut.parent = tmp;
        a.cut.fields[0] = "delivery";
        a.publish_cut();
        a.cut.job.wait();
        a.finish_publish();
        layout();
        require(a.cut.page == CutPage::Complete && fs::exists(tmp / "delivery" / "delivery.xdts"), "published handoff");
        auto result = Project::open(tmp / "delivery");
        require(result.drawings().size() == 4 && result.seek(animation, 0, 0) &&
                    vector_line_plane_references(*result.active().document->data.active_plane()).size() == 2,
                "moving delivery lost drawing");
        a.cut_page(CutPage::None);
        layout();
    }
    void transfer_order() {
        stage = "actual numbering dialog and backslash input";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        a.keys = InputProfile::read({}, a.options);
        a.toggle_sheet();
        auto& x = a.xview;
        x.step = 1;
        a.focus_cell({keybank, 0, 0});
        layout();
        for (auto text : {"1", "\\", "\\", "4", "3", "2"}) {
            if (std::string_view(text) == "\\")
                key(Key('\\'));
            else {
                x.entry = text;
                a.edit_cells(Mark::Drawing);
                layout();
            }
        }
        require(a.frame == 6, "backslash did not enter inbetweens");
        a.focus_cell({keybank, 0, 0});
        a.sheet_fill(FillMode::Transfer);
        layout();
        require(s().get(15311).selected, "order default not film");
        click(15307);
        require(x.overwrite, "previous animation overwritten without warning");
        click(15312);
        require(!x.overwrite && x.numbering == NumberingOrder::KeyNumber, "changed order retained confirmation");
        image("key-order");
        click(15307);
        click(15307);
        auto labels = [&] {
            std::string out;
            for (auto& c : a.project.sheet()->data().derived_layers.at(0).cells)
                if (c.marker & 1)
                    out += exposure(c, a.project.encoding()).label;
            return out;
        };
        require(labels() == "123654", "key-number transfer from UI");
        require(Preferences::read(a.opts.settings).numbering == NumberingOrder::KeyNumber,
                "transfer order not retained");
        a.sheet_history(false);
        a.sheet_fill(FillMode::Transfer);
        layout();
        click(15311);
        image("film-order");
        click(15307);
        click(15307);
        require(labels() == "123456", "film transfer from UI");
    }
    void independent_document() {
        stage = "Opt+N editing with the panels attached to the original drawing";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        a.keys = InputProfile::read({}, a.options);
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        const auto source = a.project_serial;
        const auto initial = a.project.active_id();
        const auto timing = a.panels.layout.first(Panel::Timing);
        const auto sub = a.panels.layout.first(Panel::Subview);
        auto current = [&] { return s().get(a.panels.control(timing, 211).value()).text; };
        const auto initial_label = current();
        key(Key('N'), ui::Alt);
        auto extra = a.active_view;
        require(extra && s().contains(DocumentIndependent), "new window has no independent control");
        click(DocumentIndependent, Device::Mouse);
        require(a.independent_view(extra), "window did not opt out of panel following");
        a.seek(6);
        layout();
        wait_for_drawings();
        auto next = a.project.active_id();
        require(next != initial && current() == initial_label, "timeline followed the extra canvas");
        a.advance_switches(Clock::now() + 300ms);
        image("window-independent");
        auto ink = center(s().bounds(Canvas));
        pointer(Input::Down, Device::Pen, ink);
        pointer(Input::Move, Device::Pen, {ink.x + 13, ink.y});
        pointer(Input::Up, Device::Pen, {ink.x + 34, ink.y + 4});
        layout();
        require(a.active_view == extra && a.project.active_id() == next && count() == 1 &&
                    !a.project.drawing(initial).document->can_undo() && current() == initial_label,
                "ink landed on the panel owner");
        click(a.panels.control(timing, 216).value(), Device::Mouse);
        require(a.active_view == 0 && a.frame == 3 && a.documents.at(extra).frame == 6,
                "timeline action targeted the unlinked view");
        auto owner_label = current();
        a.browse_group(sub, "project");
        layout();
        a.focus_document(extra);
        layout();
        auto other = Project::create(121, 77, 144, 2, false);
        const auto other_id = other.active_id();
        a.open_project(std::move(other));
        layout();
        s().paint();
        const auto other_serial = a.project_serial;
        const auto original_generation = a.parked.at(source).project.sheet()->state_generation();
        for (unsigned i = 0; i < 3; ++i) {
            a.idle();
            layout();
            s().invalidate();
            s().paint();
        }
        require(a.parked.at(source).project.sheet()->state_generation() == original_generation,
                "rendering linked panels edited the original sheet");
        require(a.active_view == extra && other_serial != source && a.project.active_id() == other_id &&
                    current() == owner_label && a.browser_images.grids.contains(sub),
                "opening a different project changed the linked timeline or gallery");
        auto& grid = a.browser_images.grids.at(sub);
        require(grid.items->size() == 4 && grid.items->front().serial == source, "wrong project in bound subview");
        // The first click must dispatch against the owner even across cuts.
        click(a.panels.control(timing, 216).value(), Device::Mouse);
        require(!a.active_view && a.project_serial == source && a.frame == 6,
                "cross-project timeline action went to the editor");
        a.focus_document(extra);
        layout();
        click(DocumentIndependent, Device::Mouse);
        require(!a.independent_view(extra) && current() != owner_label && a.project_serial == other_serial,
                "relink did not immediately follow the new document");
        stage = "current versus all projects in the gallery";
        a.browse_group(sub, "project");
        layout();
        auto visible = [&] { return a.browser_images.grids.at(sub).items; };
        require(visible()->size() == 2, "current-project filter included parked drawings");
        click(a.panels.control(sub, BrowserRulesButton).value());
        require(s().contains(BrowserRuleNested) && s().get(BrowserRuleNested).selected,
                "missing subfolder switch in gallery settings");
        click(BrowserRuleAll);
        a.advance_switches(Clock::now() + 300ms);
        image("gallery-scope");
        click(BrowserRuleApply);
        layout();
        const auto list = visible();
        require(list->size() == 6, "gallery did not list both open cuts");
        image("gallery-open-projects");
        auto foreign = std::ranges::find(*list, next, &BrowserItem::drawing);
        require(foreign != list->end() && foreign->serial == source, "cross-project gallery lost its source");
        a.choose_picture(sub, *foreign);
        layout();
        auto until = Clock::now() + 5s;
        while (a.parked.at(source).requested.contains(next) && Clock::now() < until) {
            a.update_previews();
            std::this_thread::yield();
        }
        auto picture = a.browser_source(sub);
        require(picture && picture->width == 300 && picture->height == 180 && a.project_serial == other_serial,
                "viewing a parked file changed the active cut or lost the full preview");
        a.drop_picture({other_id, ReferenceScope::Drawing}, *foreign, {}, {});
        a.update_deck();
        require(a.pinning.valid(), "foreign drawing was attached as a local ID");
        a.pinning.wait();
        a.update_deck();
        const auto pinned = a.project.references(ReferenceScope::Drawing);
        require(pinned.size() == 1 && pinned.front().id != next &&
                    vector_line_plane_references(*a.project.drawing(pinned.front().id).document->data.active_plane())
                            .size() == 1,
                "reference from another project lost unsaved ink");
        const auto unseen = std::ranges::find(*list, initial, &BrowserItem::drawing);
        require(unseen != list->end(), "missing non-visible drawing from parked project");
        a.choose_picture(sub, *unseen);
        layout();
        until = Clock::now() + 5s;
        while (a.parked.at(source).requested.contains(initial) && Clock::now() < until) {
            a.update_previews();
            std::this_thread::yield();
        }
        require(a.browser_source(sub) && a.browser_source(sub)->width == 300,
                "parked drawing with no document window did not get a full preview");
        a.browse_group(sub, "library");
        layout();
        a.update_previews();
        require(!a.parked.at(source).cache.at(initial).picture,
                "returning to the grid retained a full-size parked drawing");
        click(a.panels.control(sub, BrowserRulesButton).value());
        click(BrowserRuleCurrent);
        click(BrowserRuleApply);
        require(visible()->size() == 2 &&
                    std::ranges::all_of(*visible(), [&](const auto& entry) { return entry.serial == other_serial; }),
                "current-project filter kept foreign cels");
        a.browse_group(sub, "library");
        layout();
        require(a.gallery_action(sub, "currentProject"), "current project not reachable from a library");
        layout();
        require(a.browsers.at(sub).group == "project" && visible()->size() == 2,
                "project menu selected a scope but left an unrelated library visible");
        a.close_session();
        layout();
        require(a.project_serial == source, "closing a view lost its panel owner");
        a.focus_document(0);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void documents() {
        stage = "multiple projects, drawing and sheet views";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        auto left = cut(), right = cut();
        auto la = tmp / "left", rb = tmp / "right";
        left.finish_cut(left.publish_cut(la, animation, true).get());
        right.finish_cut(right.publish_cut(rb, animation, true).get());
        a.load(std::move(left));
        a.choose_tool(Tool::Pen, {});
        layout();
        wait_for_drawings();
        auto serial = a.project_serial;
        auto leftId = a.project.active_id();
        auto first = a.project.active().document;
        a.zoom = 1.53;
        a.pan = {-13, 16};
        a.angle = 13;
        key(Key('N'), ui::Alt);
        require(a.active_view && a.documents.size() == 2 && a.project.active_id() == leftId,
                "Option N did not create another view");
        auto extra = a.active_view;
        image("floating-canvas");
        const auto modes = a.document_switches.at(0);
        require(modes[0] && modes[1] && modes[2], "missing original window tabs");
        auto original = std::ranges::find_if(a.passive_documents, [](const auto& item) { return item.second == 0; });
        require(original != a.passive_documents.end(), "no original paper after Option N");
        auto pen = center(s().bounds(original->first));
        require(s().hit(pen) == original->first, "new window covers the center of the original paper");
        pointer(Input::Down, Device::Pen, pen);
        require(!a.active_view && a.gesture && a.project.active_id() == leftId,
                "first pen-down missed the original view");
        pointer(Input::Move, Device::Pen, {pen.x + 10, pen.y + 10});
        pointer(Input::Up, Device::Pen, {pen.x + 15, pen.y + 16});
        layout();
        require(count() == 1 && a.command(RETAS_UNDO) == RETAS_OK && count() == 0, "original ink was not editable");
        a.focus_document(extra);
        layout();
        click(a.document_switches.at(0)[1]);
        require(!a.active_view && a.xview.open && s().contains(SheetGrid), "original Xsheet target lost");
        a.focus_cell({animation, 0, 4});
        layout();
        a.focus_document(extra);
        layout();
        require(!a.xview.open && a.frame == 0, "floating drawing followed the original Xsheet cursor");
        click(a.document_switches.at(0)[2]);
        require(!a.active_view && a.file_view.open && s().contains(FileList) && a.frame == 4,
                "original files unavailable");
        a.browse_folder("Inbetween");
        for (int i = 0; i < 4; ++i) {
            a.poll_file_views();
            if (a.file_view.scan.valid())
                a.file_view.scan.wait();
            a.poll_file_views();
            if (a.rebuild)
                layout();
        }
        require(a.file_view.rows && !a.file_view.rows->empty(), "file rows not ready");
        click(FileSplit);
        a.browse_pane(true, "Key Animation");
        a.poll_file_views();
        if (a.file_view.second.scan.valid())
            a.file_view.second.scan.wait();
        a.poll_file_views();
        layout();
        a.focus_document(extra);
        layout();
        require(!a.file_view.open && a.documents.at(0).folder == "Inbetween" && a.documents.at(0).file_rows &&
                    a.documents.at(0).split_files && a.documents.at(0).other_files.directory == "Key Animation",
                "focus switch lost main browser state");
        image("floating-files");
        a.focus_document(0);
        layout();
        require(a.file_view.current().directory == "Key Animation" && a.file_view.directory == "Inbetween" &&
                    s().contains(FileListRight),
                "reactivating a document lost its independent folders");
        click(FileSplit);
        a.focus_document(extra);
        layout();
        click(a.document_switches.at(0)[0]);
        require(!a.active_view && !a.file_view.open && !a.xview.open && a.frame == 4,
                "cannot return to original canvas");
        a.seek(0);
        layout();
        a.focus_document(extra);
        layout();
        a.panels.layout.dock.dock(extra, ui::DockLayout::document, ui::DockEdge::Right, .44f);
        layout();
        a.zoom = .77;
        a.pan = {-2, -14};
        a.angle = -19;
        a.seek(6);
        layout();
        wait_for_drawings();
        require(a.project.active_id() != leftId && a.frame == 6 && s().contains(Canvas),
                "second view did not switch drawing");
        auto second = a.project.active_id();
        a.toggle_sheet();
        layout();
        require(a.xview.open && s().contains(SheetGrid), "sheet in docked view");
        image("two-views");
        auto main = std::ranges::find_if(a.passive_documents, [](auto& x) { return !x.second; });
        require(main != a.passive_documents.end(), "missing original view");
        auto at = center(s().bounds(main->first));
        pointer(Input::Down, Device::Pen, at);
        require(a.active_view == 0 && a.project.active_id() == leftId && !a.xview.open && a.gesture,
                "focusing the original canvas lost the pen-down");
        pointer(Input::Move, Device::Pen, {at.x + 15, at.y + 3});
        pointer(Input::Up, Device::Pen, {at.x + 24, at.y});
        layout();
        wait_for_drawings();
        require(count() == 1 && a.frame == 0 && a.zoom == 1.53 && a.angle == 13 && a.pan.x == -13,
                "view state or first ink was not isolated");
        a.focus_document(extra);
        layout();
        require(a.xview.open && a.frame == 6 && a.project.active_id() == second && a.zoom == .77 && a.pan.x == -2 &&
                    a.angle == -19,
                "timeline failed to follow sheet focus");
        a.focus_cell({animation, 0, 3});
        a.edit_cells(Mark::Blank);
        require(a.project.sheet()->modified(), "fixture sheet did not change");
        const auto cursor_after_entry = a.frame;
        a.focus_document(0);
        layout();
        wait_for_drawings();
        // A real open completes before the next layout pass. Keep a drawing
        // preview visible when switching cuts and run that intervening tick.
        const auto sub = a.panels.layout.first(Panel::Subview);
        a.open_browser(sub, true);
        layout();
        auto list = a.browser_images.grids.at(sub).items;
        auto item = std::ranges::find(*list, second, &BrowserItem::drawing);
        require(item != list->end(), "saved drawing absent from browser");
        a.choose_picture(sub, *item);
        layout();
        require(a.browser_images.detail.at(sub).drawing == second, "wrong detail picture");
        a.save_all();
        require(a.writing(), "missing original project save");
        a.open_project(std::move(right));
        a.update_previews();
        require(!a.requested.contains(second), "previous project requested from the new preview queue");
        auto other = a.project_serial;
        require(a.parked.contains(serial) && a.project.root() == fs::canonical(rb) && a.project.active_id() != leftId,
                "workspace did not keep background save");
        auto begin = Clock::now();
        while (a.parked.at(serial).busy()) {
            a.service_parked();
            std::this_thread::yield();
            require(Clock::now() - begin < 20s, "background save did not drain");
        }
        auto reopened = Project::open(la);
        require(!a.parked.at(serial).project.modified() && !reopened.resolve(animation, 0, 3) &&
                    reopened.seek(animation, 0, 0) &&
                    !vector_line_plane_references(*reopened.active().document->data.active_plane()).empty(),
                "pending drawing or score written to wrong project");
        require(a.project_serial == other && count() == 0 && a.project.resolve(animation, 0, 3),
                "background result published into current project");
        layout();
        wait_for_drawings();
        {
            auto& background = a.parked.at(serial);
            const auto old_policy = a.preferences_.cache_policy;
            const auto c = a.project.active_id();
            auto active_thumb = a.cache.at(c).thumb;
            require(bool(active_thumb), "no active film thumbnail");
            a.preferences_.cache_policy.thumbnails = active_thumb->rgba.size();
            a.configure_cache();
            a.trim_thumbnails();
            require(a.cache.at(c).thumb == active_thumb &&
                        std::ranges::none_of(background.cache,
                                             [](const auto& entry) { return entry.second.thumb || entry.second.hint; }),
                    "a parked cut exceeded the shared thumbnail limit or evicted the active thumbnail");
            a.preferences_.cache_policy = old_policy;
            a.configure_cache();
        }
        image("two-projects");
        require(a.checkpoint(true), "group checkpoint did not start");
        a.group_job.wait();
        a.poll_group();
        auto saved = SessionArchive::read(a.session_path());
        require(saved.project.root() == fs::canonical(rb) && saved.others.size() == a.parked.size() && !saved.partial,
                "workspace omitted a project or restored the wrong foreground");
        require(saved.view.windows.size() == 1 && saved.view.windows.front().active,
                "lost foreground view in group checkpoint");
        auto restored = std::ranges::find_if(
            saved.others, [&](auto& session) { return session.project.root() == fs::canonical(la); });
        require(restored != saved.others.end() && restored->view.windows.size() == 1 &&
                    restored->view.windows.front().sheet && restored->view.windows.front().frame == cursor_after_entry,
                "background Xsheet view missing");
        require(!a.group_saving && !a.has_background_writes(), "workspace left a save gate open");
        a.focus_document(extra);
        a.update_previews();
        layout();
        require(a.browser_images.detail.at(sub).drawing == second, "switching projects lost the selected image");
        require(a.project_serial == serial && a.xview.open && a.parked.contains(other), "wrong project on sheet focus");
        a.sheet_history(false);
        require(a.project.resolve(animation, 0, 3).has_value(), "lost per-project timing undo");
        a.focus_document(0);
        layout();
        require(a.project_serial == other && a.project.root() == fs::canonical(rb), "main view lost competing project");
        auto old_recent = a.home.recent;
        auto image_path = la / "Inbetween" / "A" / "A1.dga";
        a.home.recent = {{image_path, "A1"}, {rb / "Inbetween" / "A" / "A1.dga", "A1"}};
        auto submenu = a.recent_menu();
        require(submenu.children.size() == 2 && submenu.children[0].title != submenu.children[1].title,
                "duplicate filenames are ambiguous in File / Open Recent");
        std::swap(a.home.recent[0], a.home.recent[1]);
        a.menu_action(submenu.children[0].action);
        layout();
        require(a.project_serial == serial && a.project.active().document == first && first->can_undo(),
                "recent-menu click used a stale row number or discarded resident drawing history");
        a.home.recent.clear();
        a.menu_action(submenu.children[1].action);
        require(!a.opening.valid() && a.project_serial == serial && !a.recent_menu().children.front().enabled,
                "forgotten item remained executable");
        a.home.recent = std::move(old_recent);
        a.focus_project(other);
        layout();
        a.open(la / "Inbetween" / "A" / "A1.dga");
        layout();
        wait_for_drawings();
        require(!a.opening.valid() && a.project_serial == serial && a.project.active().document == first &&
                    count() == 1 && first->can_undo(),
                "reopening a resident cel duplicated the document");
        a.command(RETAS_UNDO);
        require(count() == 0, "lost undo after switching away");
        a.focus_project(other);
        layout();
        a.panels.layout.close(extra);
        layout();
        require(!a.documents.contains(extra) && !a.active_view, "closed secondary view stayed active");
        require(s().contains(20304), "missing close project button");
        click(20304);
        require(a.cut.page == CutPage::Close && s().contains(15904), "close bypassed the active project prompt");
        click(15902);
        require(a.project_serial == other && a.parked.contains(serial), "cancel closed another project");
        click(20304);
        click(15904);
        layout();
        require(a.project_serial == serial && first->can_redo(), "close did not return to a live project");
        require(!a.parked.contains(other) && !a.panels.all(20305).empty(),
                "close left an inactive cut or hid the command");
        image("after-close");
        click(a.panels.all(20305).front());
        require(a.cut.page == CutPage::Close && s().contains(15911), "toolbar did not protect unsaved changes");
        click(15902);
        require(a.project_serial == serial && first->can_redo(), "cancel after closing a sibling lost history");
        if (a.retiring.valid())
            a.retiring.get();
    }
    void assignments() {
        stage = "drawing assignment board";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        auto& p = a.project;
        set_exposure(*p.sheet(), animation, 0, 15, {Mark::Drawing, "1"}, p.encoding());
        set_exposure(*p.sheet(), animation, 1, 4, {Mark::Drawing, "9"}, p.encoding());
        p.finish_cut(p.publish_cut(tmp / "assigned", animation, true).get());
        layout();
        a.menu_action("STUDIO_ASSIGNMENTS");
        layout();
        auto view = a.panels.layout.first(Panel::Assignments);
        auto id = [&](ui::Id control) { return a.panels.control(view, control).value(); };
        auto change = [&](Id control, std::size_t item) {
            auto actual = id(control);
            s().set_value(actual, item);
            s().get(actual).on_event(s(), actual, {Input::Change});
            layout();
        };
        auto finish = [&] {
            require(a.work_job.valid(), "assignment write was not queued");
            a.work_job.wait();
            a.finish_work();
            layout();
            if (!a.work_notice.empty())
                throw std::runtime_error(a.work_notice);
        };
        click(id(20201));
        finish();
        require(p.production() && p.production()->tasks(p.sheet()->data(), p.encoding()).size() == 5,
                "board did not deduplicate by ID");
        click(id(20212));
        auto text = id(20233);
        s().set_text(text, "青");
        s().get(text).on_event(s(), text, {Input::Change});
        click(id(20251));
        click(id(20236));
        finish();
        require(p.production()->people().size() == 1 && p.production()->people()[0].name == "青", "add person");
        click(id(20230));
        change(20208, 1);
        click(id(20211));
        require(a.panels.layout.panels.at(view).work.selected.size() == 4, "wrong filtered assignment count");
        change(20215, 2);
        change(20216, 2);
        click(id(20219));
        finish();
        auto tasks = p.production()->tasks(p.sheet()->data(), p.encoding());
        require(std::ranges::count_if(tasks, [](auto& t) { return t.drawing.complete && t.drawing.assignee; }) == 4 &&
                    !tasks.back().drawing.assignee,
                "bulk assignment crossed tracks");
        auto board_layout = a.panels.layout;
        a.choose_layout(StudioLayout::standard());
        a.bank = animation;
        a.track = 0;
        a.seek(1);
        a.timeline_selection = {{0, 3}, {0, 6}};
        layout();
        require(s().contains(CanvasCompletion) && s().get(CanvasCompletion).selected,
                "current held drawing lacks completion");
        const auto active = p.active_id();
        click(CanvasCompletion, Device::Pen);
        finish();
        require(!a.completion_at(0, 0)->complete && !a.completion_at(0, 15)->complete &&
                    a.completion_at(0, 3)->complete && a.completion_at(0, 6)->complete && p.active_id() == active &&
                    a.timeline_selection.size() == 2,
                "canvas completion did not isolate the active drawing");
        a.set_compact(true);
        layout();
        click(CanvasCompletion);
        finish();
        require(a.completion_at(0, 0)->complete && s().get(CanvasCompletion).selected, "compact completion");
        a.set_compact(false);
        a.timeline_selection.clear();
        layout();
        const auto strip = a.panels.layout.first(Panel::Filmstrip);
        auto film = [&](Id role) { return a.panels.control(strip, role).value(); };
        auto cel = [&](int n, bool check) {
            const auto box = s().bounds(film(ThumbStart));
            P hit{box.x + std::min(66.f, box.w * .23f) + n * 94 + (check ? 81.f : 46.f), box.y + 14};
            require(s().hit(hit) == film(ThumbStart), "expected film hit");
            pointer(Input::Down, Device::Touch, hit);
            pointer(Input::Up, Device::Touch, hit);
            if (a.rebuild)
                layout();
        };
        cel(1, true);
        finish();
        require(a.completion_at(0, 0)->complete && !a.completion_at(0, 3)->complete && a.frame == 1 &&
                    p.active_id() == active,
                "single film check moved or edited another drawing");
        click(film(FilmMultiple));
        cel(0, false);
        cel(1, false);
        require(a.selection.size() == 2 && a.frame == 1 && s().contains(film(FilmCompletion)),
                "selecting films changed playhead");
        click(film(FilmCompletion));
        finish();
        require(a.completion_at(0, 0)->complete && a.completion_at(0, 3)->complete, "mixed film selection");
        cel(0, true);
        finish();
        require(!a.completion_at(0, 0)->complete && !a.completion_at(0, 3)->complete &&
                    a.completion_at(0, 6)->complete && a.frame == 1,
                "selected film toggle escaped selection");
        click(film(FilmCompletion));
        finish();
        click(film(FilmMultiple));
        require(a.selection.empty() && !a.film_multiple && p.active_id() == active, "film selection did not finish");
        a.choose_layout(std::move(board_layout));
        layout();
        auto& layout_state = a.panels.layout;
        auto other = layout_state.duplicate(view);
        layout_state.dock.float_view(other, {12, 156, 318, 514});
        layout();
        change(20210, 1);
        require(s().contains(id(20221)) && s().get(*a.panels.control(other, 20210)).value == 0 &&
                    s().contains(*a.panels.control(other, 20218)),
                "two boards shared a filter");
        change(20210, 0);
        image("work");
        auto tap_row = [&](int row, bool timing) {
            auto list = id(20218);
            auto area = s().bounds(list);
            auto pos = P{area.x + (timing ? area.w - 16 : 54), area.y + 17 + row * 34.f};
            require(s().hit(pos) == list, "work navigation hit");
            pointer(Input::Down, Device::Touch, pos);
            pointer(Input::Up, Device::Touch, pos);
            layout();
        };
        tap_row(2, true);
        require(a.xview.open && a.track == 0 && a.frame == 6, "work to sheet");
        tap_row(1, false);
        require(!a.xview.open && a.frame == 3 && p.active().number == "2", "work to drawing");
        click(id(20211));
        change(20216, 1);
        click(id(20219));
        finish();
        require(s().get(*a.panels.control(other, 20203)).text.ends_with("0"), "second panel kept stale progress");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void reference_controls(bool layer_tool) {
        stage = layer_tool ? "O tool image material properties" : "L tool light table properties";
        a.set_compact(false);
        a.keys = InputProfile::read({}, a.options);
        a.preferences_.reference_controls = {};
        StudioLayout desk;
        auto properties = desk.make(Panel::Properties);
        desk.dock.dock(properties, ui::DockLayout::document, ui::DockEdge::Right, .32f);
        a.choose_layout(std::move(desk));
        a.reset_view();
        layout();
        wait_for_drawings();
        (void)s().paint(1);
        s().focus(0);
        a.timeline_focus = false;
        key(Key(layer_tool ? 'O' : 'L'));
        layout();
        require(a.free_transform && a.free_transform->lighting() && a.free_transform->material_frame == layer_tool,
                "shortcut did not enter reference placement");
        auto id = [&](Id local) {
            auto w = a.panels.control(properties, local);
            if (!w || !s().contains(*w))
                throw std::runtime_error("Missing placement control " + std::to_string(local));
            return *w;
        };
        auto choose = [&](Id number, double value) {
            const auto which = id(number);
            s().set_value(which, value);
            auto fn = s().get(which).on_event;
            fn(s(), which, {Input::Change});
            layout();
        };
        auto enter = [&](Id number, std::string value) {
            const auto which = id(number);
            s().set_text(which, std::move(value));
            ui::Event event{Input::KeyDown, Device::Keyboard};
            event.key = Key::Return;
            const auto fn = s().get(which).on_event;
            fn(s(), which, event);
            layout();
        };
        auto values = [&] { return a.reference_values(*a.free_transform); };
        require(!s().get(id(29500)).items.empty(), "missing transform target name");
        const auto initial = values();
        const auto old_zoom = a.zoom;
        auto center_at = center(a.canvas_view);
        center_at.x += 53;
        center_at.y += 37;
        const auto expected = a.transform_view().inverse().map({center_at.x, center_at.y});
        pointer(Input::Down, Device::Mouse, center_at);
        pointer(Input::Up, Device::Mouse, center_at);
        layout();
        auto pivot = a.free_transform->box.pivot;
        require(std::hypot(pivot.x - expected.x, pivot.y - expected.y) < .05 &&
                    a.free_transform->box.content == Homography{},
                "a click moved the reference instead of its pivot");
        click(id(29505));
        auto second = P{center_at.x - 35, center_at.y - 27};
        pointer(Input::Down, Device::Pen, second);
        pointer(Input::Up, Device::Pen, second);
        layout();
        require(a.free_transform->box.pivot == pivot, "click-none moved center");
        click(id(29506));
        choose(29517, 2);
        const auto& page = a.project.active().document->data.base;
        pivot = a.free_transform->box.pivot;
        require(std::abs(pivot.x - page.width() / 2.) < .01 && std::abs(pivot.y - page.height() / 2.) < .01,
                "canvas pivot");
        enter(29532, "112.5");
        require(std::abs(values().scale_x - 112.5) < .001 && std::abs(values().scale_y - initial.scale_y) < .001,
                "independent horizontal scale");
        enter(29536, "87.5");
        enter(29540, "-8.1");
        require(std::abs(values().angle + 8.1) < .001 && std::abs(values().scale_y - 87.5) < .001,
                "independent vertical scale and angle");
        click(id(29515));
        choose(29531, std::log2(2.25));
        require(std::abs(values().scale_x - 225) < .001 && std::abs(values().scale_y - 175) < .001,
                "aspect link ignored the existing ratio");
        click(id(29515));
        auto before = a.free_transform->box.content;
        for (auto local : {29512, 29513}) {
            click(id(local));
            require(a.free_transform->box.content != before, "mirror did not affect the reference");
            if (!layer_tool) {
                const auto& placed = a.free_transform->placed.front();
                require(placed.flip_x == (local == 29512) && placed.flip_y == (local == 29513),
                        "mirror state disagrees with the light table");
                const auto& source = a.project.drawing(placed.id).document->data.base;
                const auto point = placed.matrix().map(
                    {placed.flip_x ? source.width() - 17. : 17., placed.flip_y ? source.height() - 12. : 12.});
                const auto expected = a.free_transform->box.content.map({17., 12.});
                require(std::hypot(point.x - expected.x, point.y - expected.y) < .001,
                        "light table applied the mirror twice");
            }
            click(id(local));
            for (int i = 0; i < 9; ++i)
                require(std::abs(a.free_transform->box.content.m[i] - before.m[i]) < 1e-6,
                        "mirror twice changed reference");
        }
        choose(29519, 2);
        for (auto p : values().corners)
            require(p.x >= -.01 && p.y >= -.01 && p.x <= page.width() + .01 && p.y <= page.height() + .01,
                    "fit canvas");
        if (layer_tool) {
            choose(29517, 1);
            auto shrink = [&](bool locked) {
                const auto before = values();
                const auto handles = a.transform_handles();
                const auto from = handles[5];
                const P to{(from.x + handles[10].x) / 2, (from.y + handles[10].y) / 2};
                require(s().hit(from) == Canvas, "material right grip hidden");
                pointer(Input::Down, Device::Pen, from);
                pointer(Input::Move, Device::Pen, to);
                pointer(Input::Up, Device::Pen, to);
                layout();
                require(std::abs(values().scale_x - before.scale_x * .5) < .01 &&
                            std::abs(values().scale_y - before.scale_y * (locked ? .5 : 1.)) < .01,
                        "dragging a rotated material edge ignored Keep ratio");
            };
            shrink(false);
            click(id(29515));
            shrink(true);
            click(id(29515));
        }
        enter(29544, "124.5");
        enter(29548, "117");
        require(std::abs(values().center.x - 124.5) < .01 && std::abs(values().center.y - 117.) < .01, "reference XY");
        click(id(29511));
        require(a.free_transform->box.content == Homography{}, "reset reference");
        choose(29517, 2);
        click(id(29503));
        const auto p = center(a.canvas_view);
        auto from = P{p.x + 36, p.y + 18}, to = P{p.x - 18, p.y + 36};
        pointer(Input::Down, Device::Pen, from);
        pointer(Input::Move, Device::Pen, to);
        pointer(Input::Up, Device::Pen, to);
        layout();
        require(std::abs(a.free_transform->box.content.m[3] - 1.) < .002,
                "drag-rotate did not rotate around the pivot");
        click(id(29502));
        click(id(29511));
        for (auto control : {29508, 29509, 29510})
            click(id(control));
        const std::array<P, 2> start{{{p.x - 40, p.y}, {p.x + 40, p.y}}};
        const std::array<P, 2> moved{{{p.x + 17, p.y - 22}, {p.x + 17, p.y + 38}}};
        require(a.touch_gesture({Input::Down, start, start, 0ms}) &&
                    a.touch_gesture({Input::Move, start, moved, 30ms}) &&
                    a.touch_gesture({Input::Up, start, moved, 50ms}),
                "two-finger reference input not claimed");
        layout();
        const auto result = a.free_transform->box.content;
        require(std::abs(result.m[3] - .75) < .002 && std::abs(result.m[0]) < .002 && a.zoom == old_zoom,
                "two-finger drag changed canvas or ignored image rotation and scale");
        wait_for_drawings();
        image(layer_tool ? "move-O-properties" : "move-L-properties");
        click(id(29511));
        key(Key::Escape);
        a.preferences_.reference_controls = {};
        require(!a.free_transform, "reference controls did not close");
        std::cout << (layer_tool ? "O" : "L") << " placement controls OK" << std::endl;
    }
    void pan_every_track() {
        stage = "hand pan on a layer name, a video clip, its lock and the timeline ruler";
        StudioLayout desk;
        const auto time = desk.make(Panel::Timing);
        desk.dock.dock(time, ui::DockLayout::document, ui::DockEdge::Below, .42f);
        a.set_compact(false);
        a.choose_layout(std::move(desk));
        CutSpec spec;
        spec.frames = 144;
        spec.tracks = 2;
        spec.vector = false;
        spec.width = 160;
        spec.height = 90;
        spec.drawings = 2;
        a.load(Project::create_cut(spec));
        a.bank = animation;
        a.select_tool(Tool::Hand);
        a.seek(0);
        MediaClip sample;
        sample.file = tmp / "Pan A.mov";
        sample.info = {6, 160, 90, false};
        const auto movie = a.project.media().add(sample);
        sample.file = tmp / "Pan B.mov";
        const auto other = a.project.media().add(sample);
        const auto version = a.project.media().revision();
        const auto timing = encode_score(a.project.sheet()->data());
        auto& panel = a.panels.layout.panels.at(time);
        auto prior = a.appearance.timeline_size;
        a.appearance.timeline_size = 100;
        auto grab = [&](P local) {
            panel.page = 0;
            panel.track_page = 0;
            panel.pan = {};
            panel.manual_page = true;
            panel.frame_span = 10;
            layout();
            auto id = a.panels.control(time, TimeStart).value();
            auto b = s().bounds(id);
            auto at = P{b.x + local.x, b.y + local.y};
            require(s().hit(at) == id, "timeline navigation fixture did not hit the grid");
            pointer(Input::Down, Device::Mouse, at);
            require(a.grid_drag && a.grid_drag->type == App::GridDrag::Hand && !a.row_drag && !a.media_drag,
                    "timeline hand lost capture to a clip, track label or lock");
            at.x -= panel.vertical ? 0 : 146;
            at.y -= panel.vertical ? 121 : 0;
            pointer(Input::Move, Device::Mouse, at);
            pointer(Input::Up, Device::Mouse, at);
            require(!a.grid_drag && (panel.page > 0 || panel.pan.x > 0), "timeline hand did not scroll");
            require(a.project.media().revision() == version && encode_score(a.project.sheet()->data()) == timing,
                    "panning edited timing or media");
        };
        auto lines = a.stage_listing().lines;
        auto lane = std::ranges::find(lines, movie, &StageLine::media);
        require(lane != lines.end(), "missing video lane");
        const auto row = std::size_t(lane - lines.begin());
        grab({46, 37});
        grab({205, 9});
        grab({11, 37 + row * 34.f});
        grab({217, 37 + row * 34.f});
        grab({350, 260});
        panel.vertical = true;
        grab({76, 10});
        grab({77 + 85.f * row, 78});
        panel.vertical = false;
        a.move_display_row(lane->id, row + 2);
        require(a.preview_media().size() == 2 && a.preview_media()[0].id == other &&
                    a.project.media().tracks()[0].id == movie && a.project.media().revision() == version,
                "video display order changed the media list or did not follow the timeline");
        a.reset_display_order();
        require(a.preview_media()[0].id == movie, "video order did not reset");
        a.appearance.timeline_size = prior;
        a.select_tool(Tool::Pen);
        stage = "keep wheel and palette at a common anchor in compact mode";
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        layout();
        const auto centerpoint = center(a.liquid.free);
        a.show_ring(0, centerpoint, RingKind::Color);
        layout();
        require(a.liquid.ring.has_value(), "no color ring");
        auto anchor = a.liquid.ring->center;
        ui::Event event{Input::Up, Device::Mouse};
        event.position = anchor;
        a.ring_input(event);
        layout();
        require(a.popup_view && s().contains(Dlg), "color ring did not open the wheel");
        auto origin = s().bounds(Dlg);
        require(std::abs(center(origin).x - anchor.x) < 1 && std::abs(center(origin).y + 14.5f - anchor.y) < 1,
                "color wheel followed the pointer instead of the ring");
        for (auto panel : {Panel::Palette, Panel::Wheel, Panel::Palette}) {
            click(15729, Device::Mouse);
            require(a.panels.layout.panels.at(a.popup_view).kind == panel && s().bounds(Dlg) == origin,
                    "wheel/palette switch displaced the popup");
        }
        click(966);
        a.set_compact(false);
        layout();
    }
    void glyph_grid() {
        stage = "distinct small artwork, timeline and toolbox controls";
        for (const int pixels : {14, 17, 22, 32}) {
            constexpr int columns = 16;
            const auto glyphs = unsigned(Glyph::CinemaCamera) + 1;
            const auto cell = pixels + 12;
            const unsigned width = cell * columns, height = cell * ((glyphs + columns - 1) / columns);
            std::map<std::vector<unsigned char>, unsigned> signatures;
            std::vector<unsigned char> grey(width * height, 30);
            for (unsigned i = 0; i < glyphs; ++i) {
                ui::Frame frame;
                frame.scale = 1;
                ui::Rect box{0, 0, float(pixels), float(pixels)};
                ui::Painter painter(frame, box);
                glyph(painter, box, Glyph(i), ui::Color::rgb(0xffffff), float(pixels));
                require(frame.draws.size() == 1 && frame.draws.front().image, "missing glyph");
                const auto& pic = *frame.draws.front().image;
                require(pic.width == unsigned(pixels) && pic.height == unsigned(pixels), "wrong icon scale");
                std::vector<unsigned char> alpha;
                for (unsigned y = 0; y < pic.height; ++y)
                    for (unsigned x = 0; x < pic.width; ++x) {
                        auto a = pic.rgba[(y * pic.width + x) * 4 + 3];
                        alpha.push_back(a);
                        grey[((i / columns) * cell + y + 6) * width + (i % columns) * cell + x + 6] =
                            30 + a * 209 / 255;
                    }
                require(std::ranges::count_if(alpha, [](auto a) { return a >= 96; }) >= pixels / 2, "invisible icon");
                if (auto [entry, inserted] = signatures.emplace(alpha, i); !inserted)
                    throw std::runtime_error("indistinguishable icons " + std::to_string(i) + " / " +
                                             std::to_string(entry->second));
            }
            if (!captures.empty()) {
                auto out = ascii("P5\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n");
                out.insert(out.end(), grey.begin(), grey.end());
                write_file_atomic(captures / ("controls-" + std::to_string(pixels) + ".pgm"), out);
            }
        }
    }
    void image_open_routes() {
        stage = "external PNG and CLIP drop routes, clipboard document";
        a.set_compact(false);
        StudioLayout desk;
        const auto lamp = desk.make(Panel::LightTable);
        const auto layers = desk.make(Panel::Layers);
        desk.dock.dock(lamp, ui::DockLayout::document, ui::DockEdge::Left, .26f);
        desk.dock.dock(layers, ui::DockLayout::document, ui::DockEdge::Right, .30f);
        desk.panels.at(lamp).light_expanded = false;
        a.choose_layout(std::move(desk));
        a.load(cut());
        layout();
        wait_for_drawings();
        const auto path = tmp / "external-image.png";
        const auto docfile = tmp / "external-card.clip";
        Raster frame(34, 22);
        frame.set_pixel(5, 7, Pixel::rgba8(200, 25, 40));
        frame.set_pixel(6, 7, Pixel::rgba8(200, 25, 40, 128));
        const auto bytes = encode_png(frame);
        write_file_atomic(path, bytes);
        (void)a.project.publish_clip(docfile, animation, false).get();
        const auto initial = a.project_serial;
        auto finish_pin = [&] {
            if (!a.pinning.valid()) a.update_deck();
            require(a.pinning.valid(), "panel drop missed image task");
            a.pinning.wait();
            a.update_deck();
            layout();
            wait_for_drawings();
        };
        const auto layer_body = a.panels.control(layers, 27201).value();
        const auto dest = center(s().bounds(layer_body));
        auto& original = *a.project.active().document;
        const auto was = original.data.layers.size();
        click(a.panels.control(layers, LayerImport).value(), Device::Mouse);
        require(s().modal() == ImageFlyout && !s().contains(ImageFolder), "layer image source card missing");
        auto here = center(s().bounds(ImageDrop));
        auto token = std::make_shared<int>(1);
        for (std::size_t i = 0; i < 2; ++i) {
            a.drop_file({utf8(path), here, 0, token, ui::DroppedFile::Phase::File, 2, i});
            if (!i)
                require(a.image_pins.empty() && a.image_chooser, "first file arrived before the whole drop");
        }
        require(!a.image_chooser && a.image_pins.size() == 2 && !a.opening.valid() && token.use_count() > 1,
                "dropping two photos did not keep both providers alive");
        while (!a.image_pins.empty())
            finish_pin();
        require(original.data.layers.size() == was + 2 && !a.project.has_light_tables() && token.use_count() == 1,
                "layer batch inserted the wrong number of images or retained a temporary file");
        original.undo();
        original.undo();
        a.refresh();
        layout();
        wait_for_drawings();
        a.drop_file({utf8(path), dest});
        finish_pin();
        require(a.project_serial == initial && original.data.layers.size() == was + 1 &&
                    original.data.active_plane()->raster &&
                    original.data.active_plane()->raster->pixel(5, 7) == frame.pixel(5, 7) &&
                    !a.project.has_light_tables(),
                "external drop onto Layers did not insert an editable raster");
        original.undo();
        require(original.data.layers.size() == was, "inserted image could not be undone");
        a.refresh();
        layout();
        wait_for_drawings();
        auto panel = std::ranges::find_if(a.light_drop_targets, [&](const auto& entry) {
            return entry.second.first == lamp && entry.second.second == ReferenceScope::Drawing;
        });
        require(panel != a.light_drop_targets.end(), "missing local lamp target");
        const auto lamp_position = center(s().bounds(panel->first));
        a.drop_file({utf8(path), lamp_position, 0, {}, ui::DroppedFile::Phase::Hover});
        require(a.paper_deck && !a.paper_deck->slot.fan, "OS light-table hover triggered page fan");
        a.drop_file({utf8(path), lamp_position});
        finish_pin();
        require(a.project.references(ReferenceScope::Drawing).size() == 1 && a.project_serial == initial,
                "drop onto light table opened another document");
        auto finish_open = [&] {
            if (!a.opening.valid())
                throw std::runtime_error("No document task: " + a.status);
            a.opening.wait();
            a.idle();
            layout();
            wait_for_drawings();
        };
        for (auto file : {docfile, path}) {
            auto at = center(s().bounds(Canvas));
            a.drop_file({utf8(file), at, 0, {}, ui::DroppedFile::Phase::Hover});
            require(!a.paper_deck || !a.paper_deck->slot.on_canvas, "external canvas hover offered a new light");
            a.drop_file({utf8(file), at});
            finish_open();
            require(a.project.clip_file() == (file == docfile) && !a.project.has_light_tables() &&
                        a.project_serial != initial,
                    "external drop on canvas pinned an image");
        }
        require(a.project.editable() && !a.project.sheet() && a.project.active().document->path.empty(),
                "opened image still an external reference");
        a.preferences_.implicit_canvas = true;
        require(a.edit_command("EDIT_COPY") && a.clipboard, "copy an imported RGB image");
        require(a.dispatch_shortcut("STUDIO_NEW_CLIPBOARD"), "new from clipboard unavailable");
        finish_open();
        const auto& doc = a.project.active().document->data;
        require(doc.base.width() == 34 && doc.base.height() == 22 && doc.layers.size() == 2 && doc.current_layer == 1 &&
                    doc.layers.front().common.flags[0] &&
                    doc.layers.front().planes.front().raster->pixel(2, 4) == Pixel::rgba8(255, 255, 255) &&
                    doc.active_plane()->raster->pixel(5, 7) == frame.pixel(5, 7) &&
                    !doc.active_plane()->raster->pixel(0, 0).a &&
                    doc.active_plane()->raster->pixel(6, 7).a == 128 * 257 && read_file(path) == bytes,
                "clipboard canvas lost alpha, extent, content or bottom paper");
        image("pasted-page");
    }
    void compact_progress() {
        stage = "compact timeline slider and playhead, both orientations";
        a.load(cut());
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        a.keys = InputProfile::read({}, a.options);
        a.choose_tool(Tool::Pen, "pen/normal");
        const auto id = ball(Panel::Timing);
        auto& desk = a.panels.layout;
        auto& v = desk.panels.at(id);
        desk.orbs.at(id).open = true;
        v.frame_span = 11;
        v.play_visible = false;
        for (bool vertical : {false, true}) {
            desk.orbs.at(id).edge = vertical ? ui::DockEdge::Right : ui::DockEdge::Below;
            a.seek(0);
            layout();
            wait_for_drawings();
            require(v.vertical == vertical, "wrong compact dock axis");
            const auto grid = a.panels.control(id, TimeStart).value();
            const auto box = s().bounds(grid);
            auto point = [&](float t) {
                if (vertical)
                    return P{box.x + (v.slider_left ? 6.f : box.w - 6), box.y + 28 + (box.h - 33) * t};
                return P{box.x + 65 + (box.w - 70) * t, box.y + box.h - 6};
            };
            if (s().hit(point(.5f)) != grid)
                throw std::runtime_error("compact scrubber obstructed in " +
                                         std::string(vertical ? "portrait" : "landscape"));
            pointer(Input::Down, Device::Pen, point(.5f));
            require(a.grid_drag && a.grid_drag->type == App::GridDrag::Slider && a.frame == 46 && v.page == 41,
                    "slider down did not center the playhead");
            pointer(Input::Move, Device::Pen, point(.75f));
            require(a.frame == 69 && v.page == 62, "ticking progress bar did not pan proportionally");
            pointer(Input::Up, Device::Pen, point(.75f));
            layout();
            // Recreate a scrub that lands on a hidden correction layer.
            a.seek(0);
            auto& doc = a.project.active().document->data;
            auto& hidden = doc.layers.at(doc.current_layer).common.flags[1];
            const auto was_visible = std::exchange(hidden, 0);
            a.resolve_tool();
            layout();
            require(a.options.tool == Tool::Pen && !a.supports(Tool::Pen) && a.cursor_blocked(Tool::Pen),
                    "hidden plane changed the current pen or kept the drawing cursor");
            const auto before = a.project.key(a.project.active_id());
            for (auto tool : {Tool::Bucket, Tool::Pen}) {
                a.select_tool(tool);
                layout();
                auto at = center(s().bounds(Canvas));
                pointer(Input::Move, Device::Pen, at);
                a.sync_cursor();
                require(a.options.tool == tool && a.cursor && !a.native_cursor && a.cursor_blocked(a.cursor_tool()),
                        "blocked tool could not be selected or did not show a prohibition cursor");
                ui::Frame cursor_frame{s().viewport()};
                ui::Painter painter(cursor_frame, cursor_frame.viewport);
                a.paint_cursor(painter);
                require(cursor_frame.draws.size() >= 4 && cursor_frame.draws.front().radius >= 9,
                        "missing ring and slash on a blocked layer");
                pointer(Input::Down, Device::Pen, at);
                pointer(Input::Up, Device::Pen, at);
                require(!a.gesture && a.project.current(before), "unavailable drawing tool modified the document");
            }
            auto cells = [&](float t) {
                auto pt = point(t);
                if (vertical)
                    pt.x = box.x + (v.slider_left ? 13 : 0) + 52;
                else
                    pt.y = box.y + 37;
                return pt;
            };
            auto drag = [&](P from, P to, Device device, App::GridDrag::Type expected) {
                pointer(Input::Down, device, from);
                if (!a.grid_drag || a.grid_drag->type != expected)
                    throw std::runtime_error("wrong timeline contact: wanted " + std::to_string(expected) + " got " +
                                             std::to_string(a.grid_drag ? int(a.grid_drag->type) : -1) + " at " +
                                             std::to_string(from.x) + "," + std::to_string(from.y) + " hit " +
                                             std::to_string(s().hit(from)) + " modal " + std::to_string(s().modal()));
                pointer(Input::Move, device, to);
                pointer(Input::Up, device, to);
                require(!a.grid_drag && !s().captured(), "timeline did not release pointer");
            };
            const auto timing = std::exchange(a.timing_edit, false);
            for (int i = 0; i < 2; ++i)
                drag(cells(.45f), cells(.36f), Device::Mouse, App::GridDrag::Cell);
            a.timing_edit = timing;
            auto ruler = cells(.4f);
            if (vertical)
                ruler.x -= 32;
            else
                ruler.y -= 27;
            auto finish = ruler;
            (vertical ? finish.y : finish.x) += 39;
            drag(ruler, finish, Device::Mouse, App::GridDrag::Ruler);
            require(a.frame != 0, "ruler did not move the playhead");
            for (auto device : {Device::Mouse, Device::Pen, Device::Touch}) {
                a.seek(0);
                layout();
                drag(point(.5f), point(.75f), device, App::GridDrag::Slider);
                require(a.frame == 69 && v.page == 62, "scrubber moved the viewport without seeking");
            }
            hidden = was_visible;
            a.seek(0);
            require(a.options.tool == Tool::Pen && !a.cursor_blocked(Tool::Pen),
                    "returning to an editable plane did not restore drawing with the same pen");
            v.manual_page = true;
            v.page = 0;
            a.seek(70);
            layout();
            require(v.page == 62 && v.followed_frame == 70, "compact playhead stayed behind a manual page");
            a.motion_start(false);
            wait_motion();
            a.motion_seek(23);
            require(v.page == 21 && v.followed_frame == 23, "compact playback did not scroll");
            a.leave_motion();
            layout();
            auto paper = a.panels.control(id, TimelinePaper);
            require(paper.has_value(), "no paper-color footer on compact grid");
            const auto old = a.project.paper_color();
            click(*paper, Device::Mouse);
            require(s().contains(ColorPickDial), "timeline paper has no color picker");
            auto dial = s().bounds(ColorPickDial);
            P sample{dial.x + .43f * dial.w, dial.y + .33f * dial.h};
            pointer(Input::Down, Device::Pen, sample);
            pointer(Input::Up, Device::Pen, sample);
            if (vertical)
                click(ColorPickCancel);
            else
                click(ColorPickOK);
            require(vertical ? a.project.paper_color() == old : a.project.paper_color() != old,
                    "paper picker ignored confirm or cancel");
            image(vertical ? "compact-vertical" : "compact-horizontal");
        }
        a.set_compact(false);
    }
    void light_stack_controls() {
        stage = "place a film above the working sheet, hide and move the sheet";
        a.set_compact(false);
        StudioLayout desk;
        auto view = desk.make(Panel::LightTable);
        desk.dock.dock(view, ui::DockLayout::document, ui::DockEdge::Right, .30f);
        desk.panels.at(view).light_expanded = false;
        a.choose_layout(std::move(desk));
        constexpr int page_w = 819, page_h = 463;
        auto p = Project::create(page_w, page_h, 144, 3, false);
        auto first = p.drawings()[0].id, second = p.drawings()[1].id, third = p.drawings()[2].id;
        auto colors = std::array{Pixel::rgba8(0, 255, 255), Pixel::rgba8(255, 255, 0), Pixel::rgba8(255, 0, 255)};
        for (std::size_t n = 0; n < 3; ++n) {
            auto& sheet = p.drawings()[n].document->data;
            for (int y = 10; y < page_h - 6; ++y)
                for (int x = 10; x < 150; ++x)
                    sheet.active_plane()->raster->set_pixel(x, y, colors[n]);
        }
        p.activate(first);
        a.load(std::move(p));
        a.onion = false;
        a.light_hidden = false;
        auto remembered = a.preferences_.table;
        a.preferences_.table.automatic = false;
        a.preferences_.table.multiply = true;
        a.preferences_.table.see_through = false;
        auto& project = a.project;
        project.table_opacity(100);
        constexpr auto local = ReferenceScope::Drawing;
        a.add_reference(second, local);
        layout();
        a.update_previews();
        wait_for_drawings();
        auto control = [&](unsigned section, Id off) {
            auto base = (Id{1} << 40) + (Id(section) << 32);
            return a.panels.control(view, base + off).value();
        };
        auto sample = [&] {
            std::array<PreviewPixel, 1> pixel{{{0, 255, 255, 255}}};
            layer_references(pixel, {38, 38, 1, 1}, a.references());
            return pixel[0];
        };
        constexpr PreviewPixel yellow{255, 255, 0, 255}, cyan{0, 255, 255, 255}, green{0, 255, 0, 255};
        require(project.light_rows(local).front().id == first && sample() == green,
                "working row or default multiply missing");
        auto paint = [&] {
            if (a.rebuild)
                layout();
            a.update_previews();
            wait_for_drawings();
            s().invalidate(Canvas);
            s().paint(1);
            return a.assembled;
        };
        const auto original_green = paint();
        const auto compare = [&] {
            auto composed = paint();
            auto pixels = a.cache.at(first).pixels;
            layer_references(pixels, {0, 0, page_w, page_h}, a.references());
            auto expected = picture(pixels, page_w, page_h, a.cache.at(first).background);
            require(composed && composed->rgba == expected->rgba, "striped exposure across reference bands");
        };
        compare();
        const auto source = a.cache.at(second).picture;
        click(control(0, 0));
        const auto bare = paint();
        require(source && a.cache.at(second).picture == source && bare != original_green && sample() == cyan,
                "hiding a lamp row destroyed its full image or kept its pixels");
        click(control(0, 0), Device::Pen);
        require(paint() == original_green && sample() == green, "restoring a light rerendered its composite");
        a.dispatch_shortcut("STUDIO_LIGHT_TOGGLE");
        require(paint() == bare && sample() == cyan, "master visibility used stale light pixels");
        a.dispatch_shortcut("STUDIO_LIGHT_TOGGLE");
        require(paint() == original_green && sample() == green, "master visibility lost its warm composite");
        click(control(2, 0));
        require(paint() != original_green && sample() == yellow, "hidden working drawing leaked into playback");
        click(control(2, 0));
        require(paint() == original_green && sample() == green, "restoring this drawing lost the previous composite");
        auto tilted = *project.reference_info(second, local);
        auto unturned = tilted;
        tilted.pose = {std::cos(.174), std::sin(.174), -90.25, 9.25};
        tilted.flip_x = true;
        project.configure_reference(tilted);
        a.refresh_light();
        compare();
        project.configure_reference(unturned);
        a.refresh_light();
        layout();
        click(control(3, 0), Device::Mouse);
        require(sample() == cyan && project.reference_info(second, local)->multiply == false,
                "per-reference normal composition");
        click(control(2, 0));
        require(sample() == yellow, "hiding this sheet hid the stack");
        click(control(2, 0));
        click(control(2, 2));
        require(project.working_sheet().half && sample().r > 110 && sample().r < 150, "working halftone");
        auto slide = control(2, 4);
        auto region = s().bounds(slide);
        P pos{region.x + region.w * .35f, region.y + region.h * .5f};
        pointer(Input::Down, Device::Mouse, pos);
        pointer(Input::Move, Device::Mouse, {pos.x + 12, pos.y});
        auto opacity = project.working_sheet().opacity;
        require(opacity > 0 && opacity < 100 && sample().r > 150, "working opacity did not update before release");
        pointer(Input::Up, Device::Mouse, {pos.x + 12, pos.y});
        layout();
        auto at = center(s().bounds(control(2, 1)));
        auto row = s().bounds(control(0, 1));
        auto end = P{row.x + 5, row.y + row.h + 10};
        pointer(Input::Down, Device::Mouse, at);
        pointer(Input::Move, Device::Mouse, end);
        pointer(Input::Up, Device::Mouse, end);
        if (a.rebuild)
            layout();
        require(project.working_sheet().above == 1 && sample() == yellow,
                "moving this sheet below an opaque reference");
        a.add_reference(third, local);
        layout();
        auto rows = project.light_rows(local);
        require(rows.size() == 3 && rows[0].id == second && rows[1].id == first && rows[2].id == third,
                "a new reference did not land just behind the working drawing");
        auto own = project.working_sheet();
        project.activate(second);
        require(project.working_sheet() == WorkingSheet{}, "display position leaked to next drawing");
        project.activate(first);
        require(project.working_sheet() == own, "switching drawings lost the page order");
        a.update_previews();
        wait_for_drawings();
        layout();
        image("light-current");
        ui::Event over{Input::Move, Device::Pen};
        over.position = center(s().bounds(control(2, 1)));
        a.move_film(third, over, false);
        require(a.paper_deck && !a.paper_deck->slot.fan && a.paper_deck->pages.empty(),
                "light-table panel triggered a page turn");
        image("light-panel-drop");
        a.clear_film_drop();
        require(!a.paper_deck, "panel drop left a closing page turn");
        a.pan = {42, -11};
        a.angle = -26;
        a.zoom = 1.4f;
        a.flip_x = true;
        s().invalidate();
        (void)s().paint(1);
        auto before = a.paper_transform;
        auto bounds = a.paper;
        auto space = s().bounds(Canvas);
        over.position = {space.x + space.w * .5f, space.y + space.h * .90f};
        a.move_film(third, over, false);
        require(a.paper_deck && a.paper_deck->slot.fan && a.paper_deck->slot.above && !a.paper_deck->slot.visual_gap,
                "no canvas target ahead of the front sheet");
        a.paper_deck->started -= 420ms;
        a.update_deck();
        image("light-front-gap");
        a.clear_film_drop();
        require(a.paper_deck && a.paper_deck->ended != Clock::time_point{}, "cancel snapped instead of closing");
        a.paper_deck->ended -= 360ms;
        a.update_deck();
        s().invalidate();
        (void)s().paint(1);
        require(!a.paper_deck && a.paper == bounds && a.paper_transform == before && project.working_sheet() == own,
                "cancel changed the canvas pose or page order");
        a.reset_view();
        a.flip_x = false;
        auto file = tmp / "light-stack.star";
        project.finish_cut(project.publish_cut(file, animation, true).get());
        auto reopened = Project::open(file);
        require(reopened.working_sheet() == own && reopened.light_rows(local).size() == 3 &&
                    reopened.light_rows(local).at(1).id == reopened.active_id() &&
                    reopened.references(local).front().multiply == false,
                "saved light stack order or blend lost");
        project.clear_all_references();
        own.above = 0;
        require(project.working_sheet() == own && project.light_rows(local).size() == 1,
                "clear deleted the working page");
        require(project.restore_cleared_references() && project.working_sheet().above == 1,
                "restore forgot the working position");
        a.preferences_.table = remembered;
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void light_properties() {
        a.load(example_cut());
        const auto selected = a.project.active_id();
        const auto drawing = a.project.key(selected);
        a.project.reference(std::array{a.project.drawings()[1].id}, ReferenceScope::Drawing);
        const auto original = a.project.references();
        reference_controls(false);
        require(a.project.current(drawing) && a.project.references() == original, "light controls changed the drawing");
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void material_layers() {
        stage = "changing the selected layer with the O tool active";
        auto project = Project::create(320, 200, 144, 1, false);
        auto& page = project.active().document->data;
        for (int i = 0; i < 2; ++i) {
            auto layer = make_layer(page.base, {});
            auto& pixels = *layer.planes.front().raster;
            pixels.set_pixel(70 + i, 40, Pixel::rgba8(36, 95, 135));
            layer.appearance.material = std::make_shared<ImageMaterial>(
                ImageMaterial{std::make_shared<Raster>(pixels), pixels, Homography::scale(320, 200).m});
            page.layers.push_back(std::move(layer));
        }
        project.select_plane(1, 0);
        a.load(std::move(project));
        reference_controls(true);
        key(Key('O'));
        auto selected = [&](std::size_t layer) {
            return a.free_transform && a.free_transform->material_frame && a.transform_current() &&
                   a.free_transform->placement->target.layer == layer;
        };
        require(selected(1), "O lost the selected image");
        a.change_reference(ReferenceChange::FlipX, 0);
        a.select_art_plane(2, 0);
        layout();
        require(selected(2) && !a.free_transform->flip_horizontal, "O stayed on the previous material");
        a.select_art_plane(1, 0);
        layout();
        require(selected(1) && a.free_transform->flip_horizontal &&
                    std::abs(a.reference_values(*a.free_transform).angle) < .001,
                "reopening a flipped material reported a half turn");
        a.select_art_plane(0, 0);
        layout();
        require(a.layer_move_tool() && !a.free_transform && !a.layer_move_target(),
                "ordinary layer selection still moved another reference");
        a.select_tool(Tool::Pen);
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    Homography move_reference_material() {
        require(a.free_transform && a.free_transform->placement && s().contains(24307),
                "missing reference target picker");
        auto move = [&](P from, P to, bool interrupted = false) {
            require(s().hit(from) == Canvas, "material handle obscured");
            pointer(Input::Down, Device::Pen, from);
            require(a.free_transform && a.free_transform->drag, "material handle did not capture");
            pointer(Input::Move, Device::Pen, to);
            (void)s().paint(1);
            require(a.free_transform->placement->above && a.free_transform->placement->below,
                    "material not isolated from its old location");
            if (interrupted)
                s().cancel_capture();
            else
                pointer(Input::Up, Device::Pen, to);
            require(a.free_transform && !a.free_transform->drag && a.transform_current() &&
                        a.free_transform->placement->applied == a.free_transform->box.content,
                    "reference placement lost its last visible position");
            layout();
        };
        auto h = a.transform_handles();
        auto inside = h[10];
        inside.x += (h[10].y - h[8].y) * .42f;
        move(inside, {inside.x + 13, inside.y - 7}, true);
        auto shift = a.free_transform->box.content;
        require(shift.m[2] > 0 && shift.m[5] < 0, "lost interrupted reference movement");
        click(24304);
        require(a.free_transform->box.content == Homography{} && a.free_transform->placement->applied == Homography{},
                "explicit reset failed");
        move(inside, {inside.x + 11, inside.y + 7});
        click(24306);
        h = a.transform_handles();
        const auto radius = h[10].y - h[8].y;
        move(h[8], {h[10].x, h[10].y - .8f * radius});
        require(std::abs(a.free_transform->box.content.m[0] - .8) < .001, "media ring scale");
        click(24306);
        h = a.transform_handles();
        const auto r = h[10].y - h[8].y;
        move(h[8], {h[10].x + .6f * r, h[10].y - .8f * r});
        const auto result = a.free_transform->box.content;
        require(std::abs(result.m[0] - .64) < .001 && std::abs(result.m[3] - .48) < .001,
                "media rotation changed scale");
        wait_for_drawings();
        image("placed-reference");
        key(Key::Escape);
        require(!a.free_transform, "reference tool did not close");
        return result;
    }
    void clip_image_material() {
        stage = "CSP image material and light-table move tool";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.change_tracks(true, 100, false);
        auto& project = a.project;
        if (project.sheet()) {
            bool selected = false;
            const auto& rows = retas::studio::layers(project.sheet()->data(), a.bank);
            for (std::size_t t = 0; t < rows.size() && !selected; ++t)
                for (int f = 0; f < project.frame_count(); ++f) {
                    auto id = project.resolve(a.bank, t, f);
                    if (!id)
                        continue;
                    const auto& art = project.drawing(*id).document->data;
                    if (std::ranges::any_of(art.layers, [](const auto& layer) {
                            return layer.image_material() && layer.common.flags[1];
                        })) {
                        a.track = t;
                        a.seek(f);
                        selected = true;
                        break;
                    }
                }
            require(selected, "no CSP image material in a cel");
        }
        layout();
        wait_for_drawings();
        (void)s().paint(1);
        const auto targets = a.placement_targets();
        const auto found = std::ranges::find_if(targets, [&](const auto& target) {
            return target.first.kind == ReferenceTarget::Kind::Image && target.first.id == project.active_id();
        });
        require(found != targets.end(), "material not available on current cel");
        a.select_tool(Tool::LightMove);
        a.begin_transform(true, found->first);
        layout();
        auto& doc = *project.active().document;
        const auto index = found->first.layer;
        auto initial = doc.data.layers.at(index).appearance.material;
        const auto previous = project.timeline_revision();
        const auto delta = move_reference_material();
        const auto matrix = delta * Homography{initial->from_unit};
        auto changed = doc.data.layers.at(index).appearance.material;
        require(changed->from_unit == matrix.m && changed->source == initial->source &&
                    project.timeline_revision() == previous,
                "image material lost source pixels or changed timing");
        require(doc.can_undo(), "no image material undo history");
        doc.undo();
        require(doc.data.layers.at(index).appearance.material->from_unit != matrix.m, "image material undo");
        doc.redo();
        require(doc.data.layers.at(index).appearance.material->from_unit == matrix.m, "image material redo");
        const auto path = tmp / "placed-material.clip";
        (void)project.publish_clip(path, a.bank, true).get();
        auto copy = Project::open(path);
        auto* restored = copy.active().document->data.layers.at(index).image_material();
        require(restored && restored->from_unit == matrix.m && restored->source->same_pixels(*initial->source),
                "placed image lost original or transform after save");
        std::cout << "Image placement, undo, redo and save OK" << std::endl;
        reference_controls(true);
    }
    // Optional caller-supplied CLIP containing overlapping movie tracks.
    // Work on the in-memory project and publish only to the test directory.
    void clip_media_controls() {
        stage = "CLIP background, solo and video tint";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.change_tracks(true, 100, false);
        layout();
        wait_for_drawings();
        auto wait_video = [&] {
            const auto start = Clock::now();
            while (!a.video_frame || !a.matches_video(a.video_frame, a.frame)) {
                a.media_tick();
                require(Clock::now() - start < 20s, "CLIP movie timed out");
                std::this_thread::yield();
            }
            require(a.video_frame->error.empty(), "CLIP movie could not decode");
        };
        wait_video();
        const auto origin = a.frame;
        if (a.project.frame_count() > 12) {
            stage = "paired reference frames during timeline scrubbing";
            // Drive seeks without routing through the movie inspector or
            // depending on an extra mouse movement to present the last one.
            for (auto target : {std::size_t(1), std::size_t(8), std::size_t(3), origin}) {
                const auto previous = a.video_frame;
                a.seek(target);
                a.media_tick();
                require(a.video_frame && (a.video_frame == previous || a.matches_video(a.video_frame, target)),
                        "timeline cleared the footage before receiving a replacement");
                wait_video();
                for (const auto& t : a.project.media().tracks())
                    if (t.at(target, a.project.frame_rate()))
                        require(a.video_frame->pictures.contains(t.id), "seek left a visible video lane behind");
            }
            layout();
            wait_for_drawings();
        }
        auto view = a.panels.layout.first(Panel::Timing);
        auto control = [&](Id local) {
            auto id = a.panels.control(view, local);
            require(id && s().contains(*id), "missing control on CLIP timeline");
            return *id;
        };
        const auto count = a.media_lane_count();
        auto media_count = [&] {
            return std::size_t(
                std::ranges::count_if(a.stage_listing().lines, [](auto& row) { return row.kind == StageKind::Video; }));
        };
        require(count > 1 && media_count() == count, "movie or sound row missing from drawing timeline");
        control(TimeStart);
        image("clip-tracks");
        const auto& project = a.project;
        const auto& source = project.media().tracks();
        auto movie = std::ranges::find_if(
            source, [&](const auto& c) { return c.info.video() && a.video_frame->pictures.contains(c.id); });
        require(movie != source.end(), "need a visible movie at the saved frame");
        const auto index = std::size_t(std::count_if(
            source.begin(), movie, [](const auto& c) { return c.info.video() && c.view == MediaView::Underlay; }));
        const auto row = TrackFlyoutRow +
                         (retas::studio::layers(project.sheet()->data(), a.bank).size() + index) * TrackFlyoutStride;
        const auto frame = a.frame;
        auto pixels = [&] {
            const auto& base = project.active().document->data.base;
            std::vector<PreviewPixel> data(48 * 48);
            a.apply_media(data, {base.width() / 2 - 24, base.height() / 2 - 24, 48, 48});
            return data;
        };
        const auto empty = std::vector<PreviewPixel>(48 * 48);
        const auto original = pixels();
        require(original != empty, "missing initial footage");
        const auto transform = a.paper_transform;
        const auto& base = project.active().document->data.base;
        for (const auto rotate : {false, true}) {
            if (rotate)
                a.paper_transform = {{.8f, .6f}, {-.6f, .8f}, {340, 0}};
            ui::Frame check;
            ui::Painter paint(check, s().viewport());
            a.paint_footage(paint, base.width(), base.height());
            require(check.draws.size() > 1, "missing reference movie in motion check");
            for (const auto& draw : check.draws) {
                const auto box = rotate ? draw.rect : draw.clip;
                const auto sheet = rotate ? a.paper : a.paper_transform.bounds(a.paper);
                require(box.x >= sheet.x - .01f && box.y >= sheet.y - .01f &&
                            box.x + box.w <= sheet.x + sheet.w + .01f && box.y + box.h <= sheet.y + sheet.h + .01f,
                        "motion video outside paper");
            }
        }
        a.paper_transform = transform;
        click(control(20601), Device::Mouse);
        require(!a.preferences_.all_tracks && pixels() == empty && a.other_exposures().empty(), "CLIP solo");
        click(control(20601), Device::Mouse);
        click(control(TimelineBackground), Device::Mouse);
        require(!a.timeline_background() && pixels() == empty, "CLIP background remained visible");
        click(control(TimelineBackground), Device::Mouse);
        require(pixels() == original, "CLIP background did not return");
        click(control(TrackDisplay), Device::Mouse);
        require(s().contains(row + 1) && s().contains(TrackFlyoutBackground), "video not in overlay inspector");
        click(row + 1);
        require(pixels() != original, "eye did not affect video");
        click(row + 1);
        auto level = [&](Id id, int percent) {
            s().set_value(id, percent);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        level(TrackFlyoutMaster, 52);
        const auto master = pixels();
        require(master != original && master != empty, "master opacity ignored on footage");
        level(row + 2, 42);
        const auto faint = pixels();
        require(faint != master, "video opacity ignored");
        // A pale frame at 4% effective opacity can quantize two tints
        // to the same byte. Check the color modes at full preview strength.
        level(TrackFlyoutMaster, 100);
        level(row + 2, 100);
        require(pixels() == original, "opacity reset changed the source colors");
        a.ink_colors[a.ink_index] = 0x0000ff;
        click(row + 5);
        const auto mono = pixels();
        require(mono != original, "monotone did not affect video pixels");
        click(row + 6);
        require(pixels() != mono, "halftone did not affect video pixels");
        click(row + 7);
        click(TrackFlyoutSwatches + 1);
        image("clip-overlay");
        click(TrackFlyoutBackground);
        require(pixels() == empty, "flyout background remained visible");
        click(TrackFlyoutReset);
        level(TrackFlyoutMaster, 100);
        click(TrackFlyoutClose);
        require(!project.modified() && pixels() == original, "preview edits mutated the CLIP or failed to reset");
        stage = "CLIP media rows in both orientations";
        StudioLayout desk;
        view = desk.make(Panel::Timing);
        const auto root = desk.dock.float_view(view, {130, 260, 970, 335});
        a.choose_layout(std::move(desk));
        auto& panel = a.panels.layout.panels.at(view);
        panel.frame_span = std::size_t(project.frame_count());
        panel.manual_page = true;
        auto check = [&](bool vertical) {
            layout();
            const auto widget = control(TimeStart);
            auto b = s().bounds(widget);
            require(panel.vertical == vertical && media_count() == count, "lost media while rotating timeline");
            const auto cross = std::min((vertical ? 85.f : 34.f) * a.appearance.timeline_size / 100,
                                        ((vertical ? b.w : b.h) - (vertical ? 48.f : 33.f)) / panel.visible_tracks);
            auto label = vertical ? 23.f : std::min(panel.track_label, std::max(60.f, b.w * .34f));
            auto pitch = ((vertical ? b.h : b.w) - label) / panel.frame_span;
            image(vertical ? "clip-vertical" : "clip-horizontal");
            for (const auto& item : source) {
                for (bool audio : {false, true}) {
                    if (!(audio ? item.info.audio : item.info.video()))
                        continue;
                    auto& rows = a.stage_listing().lines;
                    auto entry = std::ranges::find_if(
                        rows, [&](auto& row) { return row.media == item.id && row.audio == audio; });
                    require(entry != rows.end(), "missing shared timeline row");
                    auto i = std::size_t(entry - rows.begin());
                    panel.track_page = std::min(i, rows.size() - panel.visible_tracks);
                    panel.manual_page = true;
                    panel.pan = {};
                    layout();
                    b = s().bounds(widget);
                    const auto along = label + (frame + .5f) * pitch;
                    const auto across =
                        (vertical ? 35.f + (panel.slider_left ? 13 : 0) : 20.f) + (i - panel.track_page + .5f) * cross;
                    P pos{b.x + (vertical ? across : along), b.y + (vertical ? along : across)};
                    require(s().hit(pos) == widget, "media strip behind another widget");
                    pointer(Input::Down, Device::Mouse, pos);
                    pointer(Input::Up, Device::Mouse, pos);
                    require(a.media_open && a.media_editor.draft && a.media_editor.draft->id == item.id,
                            "media click selected a different source");
                    layout();
                    click(20711, Device::Mouse);
                }
            }
        };
        check(false);
        click(control(PanelOrientation));
        a.panels.layout.dock.move_float(root, {235, 42, 388, 734});
        check(true);
        a.panels.layout.dock.move_float(root, {235, 42, 173, 600});
        layout();
        if (panel.visible_tracks < a.visual_tracks()) {
            panel.track_page = 0;
            auto area = s().bounds(control(TimeStart));
            ui::Event event{Input::Wheel, Device::Mouse};
            event.position = {area.x + 80, area.y + 10};
            event.wheel.y = -1;
            s().dispatch(event);
            require(panel.track_page == 1 && a.frame == frame, "media scrolling moved the drawing cursor");
            image("clip-compact");
        }
        std::cout << "CLIP " << project.drawings().size() << " drawings, " << count << " lanes, "
                  << a.video_frame->pictures.size() << " movies at frame " << frame + 1 << std::endl;
        const auto file = movie->file;
        const auto selected = movie->id;
        stage = "moving reference video with light-table handles";
        a.choose_layout(StudioLayout::standard());
        layout();
        a.open_media(selected);
        layout();
        click(20760, Device::Mouse);
        wait_video();
        layout();
        require(a.free_transform && a.free_transform->placement && a.free_transform->placement->target.id == selected,
                "movie editor selected another transform target");
        const auto available = a.placement_targets();
        const auto pick = std::size_t(available.size() - 1);
        if (available.size() > 1) {
            s().set_value(24307, pick);
            auto choose = s().get(24307).on_event;
            choose(s(), 24307, {Input::Change});
            layout();
        }
        const auto target = available[pick].first;
        require(target.kind == ReferenceTarget::Kind::Video && a.free_transform->placement->target == target,
                "could not choose an overlapping video");
        auto original_track = *project.media().find(target.id);
        auto saved_tracks = project.media().tracks();
        const auto change = move_reference_material();
        const auto* edited = project.media().find(target.id);
        require(edited && edited->transform == change * original_track.transform &&
                    edited->trim == original_track.trim && edited->start == original_track.start &&
                    edited->file == original_track.file,
                "moving video changed its clock or source");
        for (const auto& t : saved_tracks)
            if (t.id != target.id)
                require(*project.media().find(t.id) == t, "transform moved another reference");
        const auto placed = tmp / "placed-movie.clip";
        (void)project.publish_clip(placed, a.bank, true).get();
        auto loaded = Project::open(placed);
        auto* moved = loaded.media().find(target.id);
        auto verify_movie = [](const MediaClip& before, const MediaClip& after, int w, int h) {
            require(after.info.video() && before.info.width == after.info.width &&
                        before.info.height == after.info.height && before.start == after.start &&
                        before.trim == after.trim && std::abs(before.trim_fraction - after.trim_fraction) < 1e-7,
                    "reopening a CLIP changed the source size or video timing");
            // CSP stores the four positioned corners. On read their bounding
            // box absorbs part of the translation and scale.
            const auto expected = before.placement(w, h), actual = after.placement(w, h);
            for (auto point : Quadrilateral{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}) {
                const auto a = expected.map(point), b = actual.map(point);
                require(std::hypot(a.x - b.x, a.y - b.y) < 1e-6, "reopening a CLIP displaced a movie corner");
            }
        };
        require(moved, "reopening CLIP lost the moved video");
        const auto& paper = project.active().document->data.base;
        verify_movie(*edited, *moved, paper.width(), paper.height());
        std::cout << "Movie transform and save OK" << std::endl;
        reference_controls(true);
        stage = "adding and dragging multiple movies on separate CLIP timelines";
        CutSpec spec;
        spec.width = 240;
        spec.height = 160;
        spec.frames = 40;
        auto new_clip = Project::create_cut(spec);
        const auto working = tmp / "videos.clip";
        new_clip.finish_cut(new_clip.publish_clip(working, animation, true).get());
        a.load(std::move(new_clip));
        a.choose_layout(StudioLayout::standard());
        view = a.panels.layout.first(Panel::Timing);
        layout();
        auto add = [&](int start) {
            a.seek(start);
            layout();
            a.open_media();
            a.pick_media(file);
            require(a.media_editor.importing_file.valid(), "reference importer did not start");
            a.media_editor.importing_file.wait();
            a.poll_media();
            layout();
            require(a.media_editor.draft && a.media_editor.draft->info.video(), "movie import failed");
            click(20723, Device::Mouse);
            click(20735, Device::Mouse);
            require(!a.media_open && a.media_selection && project.media().find(a.media_selection),
                    "new video was not added");
            return a.media_selection;
        };
        const auto first = add(0), second = add(5);
        require(first != second && project.media().tracks().size() == 2, "new movie replaced first source");
        const auto has_sound = project.media().find(first)->info.audio;
        auto& current = a.panels.layout.panels.at(view);
        current.frame_span = spec.frames;
        current.page = 0;
        current.track_page = 0;
        current.manual_page = true;
        layout();
        const auto& lines = a.stage_listing().lines;
        const auto found = std::ranges::find_if(lines, [&](auto& item) { return item.media == second && !item.audio; });
        require(found != lines.end(), "second video outside common timeline");
        const auto index2 = std::size_t(found - lines.begin());
        current.track_page = std::min(index2, lines.size() - current.visible_tracks);
        layout();
        const auto box = s().bounds(control(TimeStart));
        const auto label = std::min(current.track_label, std::max(60.f, box.w * .34f));
        const auto step = (box.w - label) / spec.frames;
        const auto cross = std::min(34.f * a.appearance.timeline_size / 100, (box.h - 33) / current.visible_tracks);
        const P down{box.x + label + step * 7.5f, box.y + 20 + cross * (index2 - current.track_page + .5f)};
        const P end{down.x + step * 3, down.y};
        pointer(Input::Down, Device::Mouse, down);
        pointer(Input::Move, Device::Mouse, end);
        pointer(Input::Up, Device::Mouse, end);
        layout();
        require(project.media().find(first)->start == 0 && project.media().find(second)->start == 8,
                "dragging the second movie moved another track");
        a.project.add_timeline("Alternate media", 24, 24, true, animation);
        a.select_timeline(project.current_timeline(), true);
        layout();
        require(project.media().tracks().empty() && !a.video_frame, "new page inherited another movie");
        const auto third = add(2);
        require(project.media().tracks().size() == 1 && !project.media().find(first), "new page mixed movie tracks");
        a.select_timeline(0);
        layout();
        require(project.media().tracks().size() == 2 && !project.media().find(third),
                "page switch kept the other movie");
        click(control(TimelineBackground), Device::Mouse);
        require(!a.timeline_background(), "background toggle not applied to first page");
        a.select_timeline(1);
        layout();
        require(a.timeline_background(), "canvas visibility leaked into second timeline");
        a.select_timeline(0);
        layout();
        require(!a.timeline_background(), "page switch lost local background settings");
        click(control(TimelineBackground), Device::Mouse);
        const auto originals = project.media().all_tracks();
        a.project.finish_cut(project.publish_clip(working, animation, true).get());
        auto saved = Project::open(working);
        auto verify_page = [&](std::size_t page, std::size_t movies) {
            const auto& tracks = saved.media().tracks();
            // A native CLIP gives the soundtrack its own timed object.
            require(!saved.media().incomplete() && saved.current_timeline() == page &&
                        tracks.size() == movies * (has_sound ? 2 : 1),
                    "wrong number of native movie or audio objects");
            for (const auto& before : originals) {
                if (before.timeline != page)
                    continue;
                const auto movie = std::ranges::find_if(
                    tracks, [&](const auto& t) { return t.info.video() && !t.info.audio && t.start == before.start; });
                require(movie != tracks.end(), "movie did not keep its page and start frame");
                verify_movie(before, *movie, spec.width, spec.height);
                if (has_sound)
                    require(std::ranges::any_of(tracks,
                                                [&](const auto& t) {
                                                    return t.info.audio && !t.info.video() &&
                                                           t.start == before.sound_start.value_or(before.start) &&
                                                           t.trim == before.trim;
                                                }),
                            "movie soundtrack is missing or out of sync");
            }
        };
        verify_page(0, 2);
        saved.select_timeline(1);
        verify_page(1, 1);
        std::cout << "Independent movie import, drag, page switch and save OK" << std::endl;
    }
    void paper_presets() {
        stage = "paper dimensions, expression and portable presets";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.show_home();
        layout();
        click(21013);
        auto choose = [&](Id key, std::size_t value) {
            require(s().contains(key) && value < s().get(key).items.size(), "missing paper option");
            s().set_value(key, value);
            auto event = s().get(key).on_event;
            event(s(), key, {Input::Change});
            layout();
        };
        auto edit = [&](Id key, std::string value) {
            s().set_text(key, std::move(value));
            auto event = s().get(key).on_event;
            event(s(), key, {Input::Change});
        };
        auto extent = [&](int x, int y) {
            auto spec = a.cut.single_preset().spec();
            require(spec.width == x && spec.height == y, "measured page does not match pixel extent");
        };
        choose(30300, 8);
        choose(30306, 3);
        extent(1920, 1080);
        choose(30302, 4);
        extent(2480, 3508);
        for (auto n : {1u, 3u, 4u, 2u})
            choose(30303, n);
        extent(2480, 3508);
        click(30312);
        extent(3508, 2480);
        choose(30306, 5);
        extent(7016, 4961);
        choose(30303, 3);
        edit(15943, "2.5");
        edit(15944, "1.25");
        edit(15945, "144");
        extent(360, 180);
        choose(30307, 1);
        choose(30314, 1);
        choose(15907, 1);
        choose(15906, 1);
        edit(30305, "#337799");
        edit(30301, "Wide postcard");
        image("single-paper");
        click(30308);
        const auto chosen = a.cut.paper.preset;
        const auto saved = PaperForm::read(PaperForm::path(a.opts.settings));
        require(saved.size() == 1 && saved.front().name == "Wide postcard" && saved.front().unit == 3 &&
                    saved.front().width == 2.5 && saved.front().color == 0x337799 && !saved.front().vector &&
                    saved.front().layers == PaperTemplate::SketchAndInk &&
                    saved.front().expression == ExpressionColor::Gray,
                "registering a paper preset dropped settings");
        PaperForm::write(tmp / "paper-export.json", saved);
        auto copy = PaperForm::read(tmp / "paper-export.json");
        require(copy.size() == 1 && copy.front().spec().height == 180, "paper preset file import");
        click(15902);
        click(21013);
        choose(30300, chosen);
        extent(360, 180);
        require(a.cut.films.format == FilmPicker::clip_format && a.cut.paper.hex == "#337799",
                "reopening the single dialog forgot the selected preset");
        a.cut.fields[0] = "postcard";
        a.cut.parent = tmp;
        layout();
        click(15904);
        require(a.opening.valid(), "the paper dialog did not create its file");
        a.opening.wait();
        a.idle();
        layout();
        wait_for_drawings();
        auto reopened = Project::open(tmp / "postcard.clip");
        const auto& art = reopened.active().document->data;
        require(!reopened.sheet() && art.base.width() == 360 && art.base.height() == 180 &&
                    art.base.lengths[0].unit == 3 && art.layers.size() == 2 && reopened.clip_paper() &&
                    reopened.clip_paper()->color[0] == 0x33333333u && reopened.expression() == ExpressionColor::Gray,
                "CLIP lost physical units, paper, expression or initial layers");
        auto pic = a.cache.at(a.project.active_id()).picture;
        require(pic && pic->rgba[0] == 0x33 && pic->rgba[1] == 0x77 && pic->rgba[2] == 0x99, "wrong paper on canvas");
        a.cut_page(CutPage::Single);
        layout();
        choose(30300, chosen);
        click(30309);
        click(30309);
        require(PaperForm::read(PaperForm::path(a.opts.settings)).empty(), "deleted paper preset returned");
        click(30313);
        edit(15943, "0");
        click(15904);
        require(a.cut.page == CutPage::Single && !a.cut.error.empty() && !a.opening.valid(), "created invalid paper");
        edit(15943, "0.5");
        edit(15944, "0.25");
        auto blank = Project::create_single(a.cut.single_preset().spec());
        auto output = tmp / "no-paper.clip";
        blank.finish_cut(blank.publish_clip(output, animation, true).get());
        auto no_paper = Project::open(output);
        auto transparent = media::read_clip_image(output).native;
        require(!no_paper.clip_paper() && transparent && transparent->width == 72 && transparent->height == 36 &&
                    transparent->rgba[3] == 0,
                "transparent CLIP gained paper on reopen");
        click(15902);
        stage = "a standalone colored sheet survives native save and reopen";
        for (bool vector : {false, true}) {
            auto preset = saved.front();
            preset.clip = false;
            preset.vector = vector;
            preset.layers = PaperTemplate::Blank;
            auto native = Project::create_single(preset.spec());
            auto path = tmp / (vector ? "paper.dga" : "paper.cel");
            native.save(native.active_id(), path);
            auto copy = Project::open(path);
            const auto& data = copy.active().document->data;
            require(data.layers.size() == 2 && data.current_layer == 1 && data.layers.front().common.flags[0] &&
                        data.layers.front().planes.front().raster->pixel(359, 179) == Pixel::rgba8(0x33, 0x77, 0x99) &&
                        data.base.width() == 360 && data.base.lengths[0].unit == 3,
                    "native page lost the paper layer, size, or drawing selection");
        }
    }
    void clip_workflow() {
        stage = "single drawing and shared CLIP timelines";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.show_home();
        layout();
        click(21013);
        require(a.cut.page == CutPage::Single && !s().contains(15947), "single form asked for a duration");
        a.cut.fields[0] = "one";
        a.cut.fields[3] = "320";
        a.cut.fields[4] = "180";
        a.cut.vector = true;
        layout();
        click(15904);
        require(!a.project.sheet() && a.project.editable() && a.project.drawings().size() == 1,
                "single form opened an animation");
        const auto drawing = a.project.active_id();
        auto add = [&](std::string name, int frames) {
            require(a.dispatch_shortcut("STUDIO_NEW_TIMELINE"), "new timeline command");
            a.cut.fields[0] = std::move(name);
            a.cut.fields[7] = std::to_string(frames);
            layout();
            click(15904);
        };
        add("Main", 20);
        require(a.project.timeline_count() == 1 && !a.project.blank() && a.project.active_id() == drawing &&
                    a.range_end == 19,
                "first timeline failed to expose the existing drawing");
        const auto view = a.panels.layout.first(Panel::Timing);
        const auto create = a.panels.control(view, TimelineCreate);
        require(create && s().contains(*create), "missing timeline title add button");
        a.seek(14);
        layout();
        click(*a.panels.control(view, TimelineCreate));
        a.cut.fields[0] = "Alternate";
        a.cut.fields[7] = "9";
        layout();
        click(15904);
        const auto picker = a.panels.control(view, TimelineChoice);
        require(picker && s().hit(center(s().bounds(*picker))) == *picker && s().get(*picker).items.size() == 3,
                "timeline selector hidden behind tab or grid");
        require(a.project.timeline_count() == 2 && a.range_end == 8 && a.frame == 0 && a.project.blank(),
                "new page inherited a cursor or exposure");
        a.toggle_sheet();
        layout();
        require(s().contains(27982) && s().get(27982).items.size() == 3, "missing sheet picker");
        s().set_value(27982, 0);
        auto choose = s().get(27982).on_event;
        choose(s(), 27982, {Input::Change});
        layout();
        require(a.project.current_timeline() == 0 && a.frame == 14 && a.xview.cursor.frame == 14 &&
                    a.project.active_id() == drawing && !a.project.blank(),
                "timeline switch lost the current film");
        a.toggle_sheet();
        layout();
        auto publish = [&](const char* command, const char* filename) {
            require(a.dispatch_shortcut(command), "CLIP menu command");
            a.cut.fields[0] = filename;
            a.cut.parent = tmp;
            layout();
            click(15904);
            require(a.cut.job.valid(), "no asynchronous CLIP writer");
            a.cut.job.wait();
            a.finish_publish();
            layout();
        };
        publish("STUDIO_SAVE_CLIP", "edit");
        auto dest = tmp / "edit.clip";
        require(a.project.clip_file() && a.project.source_path() == dest && !a.project.modified(),
                "save as CLIP did not bind the document");
        a.project.mark_blank(a.bank, 0, 15);
        a.save(false);
        require(a.cut.job.valid(), "Save after Save As did not target the open CLIP");
        a.cut.job.wait();
        a.finish_publish();
        publish("STUDIO_EXPORT_CLIP", "copy.clip");
        auto copy = Project::open(tmp / "copy.clip");
        require(a.project.source_path() == dest && copy.timeline_count() == 2 && !copy.resolve(animation, 0, 15) &&
                    copy.resolve(animation, 0, 14),
                "CLIP export lost the hold or changed save target");
        click(15904);
        a.new_dialog();
        a.cut.fields = {"direct", "1", "1", "175", "132", "150", "24", "14", "1", "3", "2"};
        a.cut.parent = tmp;
        layout();
        s().set_value(15906, 1);
        auto format = s().get(15906).on_event;
        format(s(), 15906, {Input::Change});
        layout();
        click(15904);
        require(a.opening.valid(), "create CLIP command did not start");
        a.opening.wait();
        a.idle();
        layout();
        require(a.project.clip_file() && a.project.source_path().filename() == "direct.clip" &&
                    a.project.drawings().size() == 3,
                "new CLIP animation opened a different container");
        a.cut_page(CutPage::Export);
        a.cut.parent = tmp;
        a.cut.fields[0] = "from-export";
        layout();
        s().set_value(24821, FilmPicker::clip_format);
        format = s().get(24821).on_event;
        format(s(), 24821, {Input::Change});
        layout();
        click(15904);
        require(a.cut.job.valid(), "project export CLIP option");
        a.cut.job.wait();
        a.finish_publish();
        layout();
        require(a.project.source_path().filename() == "direct.clip" &&
                    Project::open(tmp / "from-export.clip").drawings().size() == 3,
                "project export did not preserve source and films");
        click(15904);
        for (const bool vector : {true, false}) {
            a.cut_page(CutPage::Single);
            a.cut.parent = tmp;
            a.cut.fields[0] = vector ? "line.clip" : "paint";
            a.cut.fields[3] = "192";
            a.cut.fields[4] = "128";
            a.cut.vector = vector;
            layout();
            s().set_value(15906, 1);
            format = s().get(15906).on_event;
            format(s(), 15906, {Input::Change});
            layout();
            require(s().contains(15912) && !s().contains(15947), "missing single CLIP destination");
            click(15904);
            require(a.opening.valid(), "create single CLIP did not start");
            a.opening.wait();
            a.idle();
            layout();
            auto file = tmp / (vector ? "line.clip" : "paint.clip");
            require(a.project.source_path() == file && a.project.clip_file() && !a.project.sheet() &&
                        a.project.editable() && !a.project.modified(),
                    "single CLIP was not bound directly");
            auto reopened = Project::open(file);
            require(!reopened.sheet() && reopened.drawings().size() == 1 &&
                        reopened.active().document->data.dga == vector,
                    "reopening a single CLIP changed the drawing type or added a sheet");
        }
        stage = "new single drawing suggests a free name without overwriting an existing CLIP";
        auto base = tr("cut.untitled");
        auto occupied = tmp / path_of(base + ".clip");
        fs::copy_file(tmp / "line.clip", occupied);
        a.cut_page(CutPage::Single);
        require(a.cut.fields[0] == base + "-2", "new single drawing reused the previous default filename");
        a.cut.films.format = FilmPicker::clip_format;
        a.cut.fields[0] = base;
        layout();
        click(15904);
        require(a.cut.page == CutPage::Single && a.cut.error == tr("clip.exists") && !a.opening.valid() &&
                    read_file(occupied) == read_file(tmp / "line.clip"),
                "duplicate single CLIP lost the original or reported a folder conflict");
        click(15902);
    }
    void new_working_cut() {
        stage = "new shot creates and attaches a complete working project";
        a.load(cut());
        a.new_dialog();
        a.cut.parent = tmp;
        a.cut.fields = {"my-cut", "2", "7a", "300", "180", "144", "25", "12", "2", "3", "2"};
        a.cut.bank = keybank;
        a.cut.vector = true;
        layout();
        const auto before = a.project.active_id();
        click(15904);
        require(a.cut.page == CutPage::Create && !a.opening.valid() && a.project.active_id() == before &&
                    a.cut.error == tr("cut.exists"),
                "duplicate shot replaced the current project or erased its settings");
        a.cut.fields[0] = "new-shot";
        a.cut.parent = tmp / "no-parent";
        layout();
        click(15904);
        a.opening.wait();
        a.idle();
        require(!a.cut.error.empty() && a.cut.page == CutPage::Create && a.cut.fields[0] == "new-shot" &&
                    a.project.active_id() == before,
                "failed new project erased the old cut or lost its form");
        a.cut.parent = tmp;
        a.cut.error.clear();
        layout();
        image("new-shot");
        click(15904);
        a.opening.wait();
        a.idle();
        layout();
        const auto file = fs::canonical(tmp / "new-shot.star");
        const auto root = a.project.root();
        require(a.project.packed() && a.project.source_path() == file, "new cut is not a STAR project");
        require(!a.cut.visible() && a.project.working_cut() && !a.project.modified() && a.project.root() == root &&
                    a.project.sheet_path() == root / "new-shot.sxf" &&
                    a.project.active().document->path == root / "Key Animation/A/A1.dga" && a.bank == keybank &&
                    a.project.drawings().size() == 3 && fs::is_regular_file(root / "new-shot.sxf.retas.msgpack") &&
                    fs::is_regular_file(root / "Inbetween/B/cfinfo.cf6") && fs::is_directory(root / "Layout") &&
                    fs::is_directory(root / "BG"),
                "incomplete project immediately after Create");
        auto reopened = Project::open(file);
        require(reopened.sheet()->data().general.fps == 25 && reopened.seek(keybank, 0, 5) &&
                    reopened.active().name == "A3.dga",
                "new native project cannot be reopened");
        wait_for_drawings();
        a.choose_tool(Tool::Pen, {});
        a.set_compact(true);
        layout();
        (void)s().paint(1);
        stroke(Device::Pen, .38f);
        set_exposure(*a.project.sheet(), keybank, 0, 7, {Mark::Blank, {}}, a.project.encoding());
        a.save_all();
        while (a.writing() || a.cut.job.valid()) {
            a.poll_checkpoint();
            a.finish_saves();
            a.finish_publish();
            std::this_thread::yield();
        }
        reopened = Project::open(file);
        require(!a.cut.visible() && !a.project.modified() && !reopened.resolve(keybank, 0, 7) &&
                    reopened.seek(keybank, 0, 0) &&
                    !vector_line_plane_references(*reopened.active().document->data.active_plane()).empty(),
                "new project did not save its first stroke and timing in place");
    }
    void edit_saves() {
        stage = "custom autosave interval and save after every edit";
        auto prior = a.preferences_;
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto path = tmp / "coalesce.zip";
        auto p = cut();
        p.finish_cut(p.publish_cut(path, animation, true).get());
        a.load(std::move(p));
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        wait_for_drawings();
        a.modal_settings = true;
        a.settings_page = 3;
        layout();
        s().set_text(3667, "7");
        auto field = s().get(3667).on_event;
        field(s(), 3667, {Input::Change});
        click(341, Device::Mouse);
        require(!a.modal_settings && a.preferences_.autosave_seconds == 7 &&
                    Preferences::read(a.opts.settings).autosave_seconds == 7,
                "custom autosave interval was lost");
        a.modal_settings = true;
        a.settings_page = 3;
        layout();
        auto all = s().get(3661).items;
        auto at = std::ranges::find(all, tr("session.each"));
        require(at != all.end(), "save-each-edit mode unavailable");
        s().set_value(3661, at - all.begin());
        auto select = s().get(3661).on_event;
        select(s(), 3661, {Input::Change});
        layout();
        a.preferences_.write_back = true;
        click(341);
        require(a.preferences_.every_step && Preferences::read(a.opts.settings).every_step,
                "per-edit preference not persisted");
        auto start = Clock::now();
        auto drain = [&] {
            do {
                a.poll_shadows(a);
                a.poll_group();
                a.poll_checkpoint();
                if (Clock::now() - start > 15s)
                    throw std::runtime_error("autosave failed to settle");
                std::this_thread::yield();
            } while (a.busy());
        };
        auto saved = [&] {
            auto copy = Project::open(path);
            require(copy.seek(animation, 0, 0), "no exposure at the start of the saved sheet");
            return vector_line_plane_references(*copy.active().document->data.active_plane()).size();
        };
        stroke(Device::Pen, .31f);
        a.poll_checkpoint();
        require(a.autosave.job.valid() || a.group_job.valid(), "did not schedule save on stroke completion");
        // Do not acknowledge the first snapshot while two more edits land.
        stroke(Device::Pen, .43f);
        stroke(Device::Pen, .61f);
        require(count() == 3 && (a.autosave.job.valid() || a.group_job.valid()),
                "a writer blocked or replaced newer input");
        drain();
        require(!a.project.modified() && saved() == 3, "latest stroke was not flushed");
        a.command(RETAS_UNDO);
        drain();
        require(count() == 2 && saved() == 2, "undo was coalesced with other history steps");
        a.command(RETAS_REDO);
        drain();
        require(count() == 3 && saved() == 3, "redo did not update the original package");
        set_exposure(*a.project.sheet(), animation, 0, 9, {Mark::Drawing, "2"}, a.project.encoding());
        drain();
        auto after = Project::open(path);
        require(after.resolve(animation, 0, 9) == after.resolve(animation, 0, 3), "sheet edit did not save");
        a.pan.x += 7;
        a.refresh();
        a.poll_checkpoint();
        require(!a.autosave.job.valid(), "pan on a clean cel re-encoded the project");
        a.preferences_.write_back = false;
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .78f);
        drain();
        auto local = SessionArchive::read(a.session_path());
        require(local.recovered && saved() == 3 && count() == 4 &&
                    vector_line_plane_references(*local.project.active().document->data.active_plane()).size() == 4,
                "local recovery lost pending revisions or overwrote the package");
        a.preferences_ = prior;
        a.preferences_.save(a.opts.settings);
        a.load(cut());
        layout();
    }
    void save_during_contact() {
        stage = "save between the final motion packet and pen lift";
        auto prior = a.keys;
        a.keys = InputProfile::read({}, a.options);
        const auto shortcut = Key('J');
        a.keys.menu.insert(a.keys.menu.begin(), {"FILE_SAVE", native_key(shortcut), a.keys.modifiers(ui::Control)});
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        for (bool packed : {true, false}) {
            auto target = tmp / (packed ? "fast-save.zip" : "fast-save");
            auto p = cut();
            p.finish_cut(p.publish_cut(target, animation, true).get());
            a.load(std::move(p));
            a.choose_tool(Tool::Pen, "pen/thin");
            layout();
            wait_for_drawings();
            s().paint();
            const auto id = a.project.active_id();
            const auto b = a.paper;
            auto at = [&](float x, float y) { return P{b.x + x * b.w, b.y + y * b.h}; };
            auto paint = [&](float y, bool menu) {
                pointer(Input::Down, Device::Pen, at(.27f, y));
                pointer(Input::Move, Device::Pen, at(.38f, y));
                require(bool(a.gesture), "missing live stroke");
                if (menu)
                    a.menu_action("STUDIO_SAVE_ALL");
                else {
                    ui::Event e{Input::KeyDown, Device::Keyboard};
                    e.key = shortcut;
                    e.modifiers = ui::Control;
                    require(a.keyboard(e), "save shortcut dropped before the end of a stroke");
                }
                pointer(Input::Move, Device::Pen, at(.62f, y));
                pointer(Input::Up, Device::Pen, at(.78f, y));
                require(!a.gesture, "stroke stayed active");
            };
            paint(.37f, false);
            require(count() == 1 && a.busy(), "queued shortcut did not save on release");
            paint(.51f, true);
            require(count() == 2, "menu save interrupted the next stroke");
            a.select_tool(Tool::Line);
            layout();
            wait_for_drawings();
            s().paint();
            pointer(Input::Down, Device::Pen, at(.26f, .61f));
            pointer(Input::Move, Device::Pen, at(.51f, .63f));
            ui::Event save{Input::KeyDown, Device::Keyboard};
            save.key = shortcut;
            save.modifiers = ui::Control;
            require(a.helper_drag && a.keyboard(save) && a.contact_save == App::ContactSave::Drawing,
                    "save was lost while placing a line");
            pointer(Input::Up, Device::Pen, at(.72f, .66f));
            require(count() == 3 && a.contact_save == App::ContactSave::None, "line did not flush its save");
            auto expected = vector_line_plane_references(*a.project.active().document->data.active_plane());
            a.seek(3);
            require(id != a.project.active_id(), "save fixture did not switch drawing");
            const auto until = Clock::now() + 15s;
            while (a.busy() && Clock::now() < until) {
                a.poll_shadows(a);
                a.finish_saves();
                a.finish_publish();
                std::this_thread::yield();
            }
            auto reopened = Project::open(target);
            require(!a.busy() && !a.project.drawing(id).document->modified() && reopened.seek(animation, 0, 0) &&
                        vector_line_plane_references(*reopened.active().document->data.active_plane()) == expected,
                    "queued save skipped a stroke before switching drawing");
        }
        a.keys = std::move(prior);
    }
    void save_drawing_and_mapping() {
        stage = "save new mapping and ink with unchanged timing";
        a.set_compact(true);
        a.load(cut());
        layout();
        auto& project = a.project;
        set_exposure(*project.sheet(), animation, 1, 7, {Mark::Drawing, "9"}, project.encoding());
        auto folder = tmp / "incremental";
        project.finish_cut(project.publish_cut(folder, animation, true).get());
        auto timing = read_file(project.sheet_path());
        auto target = project.active_id();
        project.map_exposure(animation, 1, 7, target);
        std::array<VectorBrushStrokeSample, 4> path{{{{10, 20}, .4}, {{12, 20}, 1}, {{30, 20}, .7}, {{50, 20}, .5}}};
        require(project.stroke(project.key(target), a.options.pen, a.options.color, path), "incremental edit");
        require(project.active().document->modified() && !project.sheet()->modified(), "expected ink and mapping only");
        a.save_all();
        while (!a.saving.empty()) {
            a.saving.begin()->second.job.wait();
            a.finish_saves();
        }
        auto copy = Project::open(folder);
        require(!project.modified() && read_file(project.sheet_path()) == timing &&
                    copy.manual_mapping(animation, 1, 7) == copy.resolve(animation, 0, 0) &&
                    copy.seek(animation, 1, 7) &&
                    !vector_line_plane_references(*copy.active().document->data.active_plane()).empty(),
                "save all skipped the final drawing or its manual exposure mapping");
    }
    void playback_key_scope() {
        stage = "motion-only pause key and space modifiers";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(cut());
        a.keys = InputProfile::read({}, a.options);
        layout();
        wait_for_drawings();
        std::uint64_t stamp = 1000000000;
        auto space = [&](Input type, bool repeat = false, unsigned elapsed = 40) {
            ui::Event event{type, Device::Keyboard};
            event.key = Key::Space;
            event.time_ns = stamp += std::uint64_t(elapsed) * 1000000;
            event.repeat = repeat;
            if (!a.keyboard(event))
                s().dispatch(event);
        };
        a.open_shortcuts(false);
        layout();
        s().set_value(911, 0);
        auto category = s().get(911).on_event;
        category(s(), 911, {Input::Change});
        a.key_editor->collapsed_groups.clear();
        layout();
        auto reveal = [&](const char* item, const char* output) {
            auto locate = [&] {
                for (Id widget = DynamicStart; widget < a.dynamic_id; ++widget)
                    if (s().contains(widget) && s().get(widget).parent == 910 &&
                        s().get(widget).tip.starts_with(tr(item) + "   "))
                        return widget;
                return Id{};
            };
            auto widget = locate();
            require(widget != 0, "playback command missing from the shortcut editor");
            a.key_editor->scroll = std::max(0.f, s().get(widget).bounds.y - 3 * 29.f);
            layout();
            click(locate(), Device::Mouse);
            image(output);
        };
        reveal("key_manager.start_playback", "start-key");
        reveal("key_manager.playback_pause_or_resume", "pause-key");
        click(907);
        require(a.keys.command(Key::Space, 0).empty() && a.keys.command(Key::Space, 0, "motion") == "STUDIO_PLAY_PAUSE",
                "global and scoped playback keys collide");
        a.keys.flags |= 16u;
        a.keys.menu.insert(a.keys.menu.begin(), {"SCORE_MOTIONCHECK", native_key(Key::Space), 0});
        space(Input::KeyDown);
        require(a.space_held && !a.motion, "hold modifier ignored");
        space(Input::KeyDown, true);
        space(Input::KeyUp, false, 101);
        require(!a.space_held && !a.motion, "releasing space as a modifier started playback");
        a.keys.menu.erase(a.keys.menu.begin());
        // Keyboard adapters without platform timestamps use the same limit.
        space(Input::KeyDown);
        require(a.space_playback.has_value(), "untimed space test did not arm");
        a.space_playback->stamp = 0;
        a.space_playback->down = Clock::now() - 101ms;
        space(Input::KeyUp);
        require(!a.motion && !a.space_held, "untimed hold toggled playback");
        a.keys.flags &= ~16u;
        auto timeline = a.panels.layout.first(Panel::Timing);
        auto play = a.panels.control(timeline, 214);
        if (play)
            s().focus(*play);
        space(Input::KeyDown);
        space(Input::KeyUp, false, 101);
        require(!a.motion, "long space activated a focused workspace button");
        a.keys.flags |= 16u;
        a.keys.assign({0, 0, 8, tool_tag(Tool::Hand)});
        a.keys.assign({0, 0, 10, DragRotate});
        a.choose_tool(Tool::Pen, "pen/normal");
        a.preferences_.trackpad_pan = true;
        a.preferences_.trackpad_zoom = true;
        a.reset_view();
        layout();
        space(Input::KeyDown);
        require(!a.motion && a.space_held, "space-down started playback");
        space(Input::KeyUp, false, 100);
        wait_motion();
        require(a.playing, "short tap did not start playback");
        s().paint();
        a.frame_presented();
        const auto at = center(s().bounds(Canvas));
        const P dest{at.x + 27, at.y - 13};
        auto before = a.pan;
        ui::Event smooth{Input::Pan, Device::Trackpad};
        smooth.position = at;
        smooth.wheel = {12, -5};
        s().dispatch(smooth);
        require(a.playing && a.pan == P{before.x + 12, before.y - 5}, "two finger pan swallowed by playback");
        const auto last_zoom = a.zoom;
        smooth.type = Input::Magnify;
        smooth.wheel = {0, 1.2f};
        s().dispatch(smooth);
        require(a.zoom > last_zoom && a.playing, "playback ignored pinch zoom");
        before = a.pan;
        space(Input::KeyDown);
        pointer(Input::Down, Device::Pen, at);
        require(a.dragging && a.navigation == App::Navigation::Pan, "space hand lost to playback");
        space(Input::KeyUp);
        pointer(Input::Move, Device::Pen, dest);
        pointer(Input::Up, Device::Pen, dest);
        require(!a.dragging && a.playing && a.pan == P{before.x + 27, before.y - 13},
                "short space hand drag paused playback");
        space(Input::KeyDown);
        ui::Event turn{Input::Down, Device::Mouse, 11};
        turn.position = at;
        turn.button = 1;
        turn.modifiers = ui::Shift;
        s().dispatch(turn);
        require(a.navigation == App::Navigation::Rotate, "custom chord did not rotate during playback");
        turn.type = Input::Up;
        turn.position = dest;
        s().dispatch(turn);
        space(Input::KeyUp);
        require(a.playing && !a.dragging, "custom view chord stopped playback");
        space(Input::KeyDown);
        space(Input::KeyUp, false, 101);
        require(a.playing && !a.space_held, "long space paused playback");
        present_exposure(4);
        a.playing = true;
        a.motion_seek(7);
        space(Input::KeyDown);
        space(Input::KeyDown, true);
        require(a.playing, "keydown or repeat paused playback");
        space(Input::KeyUp);
        require(!a.motion && !a.playing && !a.space_held && a.frame == 4 &&
                    a.project.active_id() == a.project.resolve(animation, 0, 4),
                "pause did not immediately select the last presented hold");
        layout();
        wait_for_drawings();
        s().paint();
        const auto was = a.project.key(a.project.active_id());
        pointer(Input::Down, Device::Pen, at);
        pointer(Input::Move, Device::Pen, dest);
        pointer(Input::Up, Device::Pen, dest);
        require(!a.project.current(was) && !a.motion, "first pen stroke after pause was lost");
        space(Input::KeyDown);
        space(Input::KeyUp);
        wait_motion();
        require(a.playing && !a.space_held && a.motion_frame == 4, "resume did not start at the edited hold");
        a.motion_step(1, false);
        require(!a.motion && !a.playing && a.frame == 5, "single step left a read-only player");
        layout();
        key(Key('M'), ui::Control);
        wait_motion();
        require(a.playing, "explicit start shortcut failed");
        const bool old_loop = std::exchange(a.loop_motion, false);
        a.start_time = Clock::now() - std::chrono::seconds(30);
        const auto last = a.playback_last();
        a.motion_tick();
        require(!a.motion && a.frame == last, "end of range did not return to editing");
        a.loop_motion = old_loop;
        layout();
    }
    void folders_and_mattes() {
        stage = "layer folder header, clipping sources and drag-copy";
        auto p = Project::create(340, 240, 144, 2, false);
        auto first = p.active_id(), second = p.drawings()[1].id;
        auto& dest = p.active().document->data;
        auto& src = *p.drawing(second).document;
        src.transact("Sample",
                     [](auto& d) { d.layers[0].planes[0].raster->set_pixel(22, 22, Pixel::rgba8(160, 245, 40)); });
        a.load(std::move(p));
        a.set_compact(false);
        a.hide_panels = false;
        a.keys = InputProfile::read({}, a.options);
        a.mode_change(Mode::Stylos);
        StudioLayout desk;
        auto view = desk.make(Panel::Layers);
        desk.dock.dock(view, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        layout();
        wait_for_drawings();
        s().paint();
        auto host = [&](Id id) { return a.panels.control(view, id).value(); };
        auto ctl = [&](Id id) { click(host(id), Device::Pen); };
        auto wait = [&] {
            auto end = Clock::now() + 10s;
            do {
                a.poll_masks(a);
                if (a.masks.work.valid())
                    a.masks.work.wait();
                if (a.rebuild)
                    layout();
                if (Clock::now() > end)
                    throw std::runtime_error("link did not settle");
            } while (a.masks.busy());
            wait_for_drawings();
        };
        auto row = [&](const char* k) -> Id {
            for (auto& [_, id] : a.panels.controls.at(view))
                if (s().get(id).tip == tr(k))
                    return id;
            return 0;
        };
        auto select = [&](Id id, std::size_t n) {
            s().set_value(id, n);
            auto change = s().get(id).on_event;
            change(s(), id, {Input::Change});
            layout();
        };
        ctl(25628);
        require(a.mask_picker && a.mask_picker->edit.live && s().get(27404).items.size() == 1,
                "source picker did not default to the other drawing");
        select(27406, 2);
        click(27407);
        image("mask-source");
        click(27413);
        wait();
        auto coverage = [&]() { return dest.layers[0].appearance.coverage(22, 22); };
        require(coverage() == 95 && dest.layers[0].appearance.mask_source && dest.layers[0].appearance.mask_inverted &&
                    s().contains(host(25629)),
                "inverted red channel not registered");
        a.activate(second);
        src.transact("Edit",
                     [](auto& d) { d.layers[0].planes[0].raster->set_pixel(22, 22, Pixel::rgba8(90, 50, 10)); });
        a.refresh();
        wait();
        a.activate(first);
        layout();
        wait();
        require(coverage() == 165, "source change did not propagate to the linked drawing");
        ctl(25629);
        wait();
        src.undo();
        a.refresh();
        wait();
        require(!dest.layers[0].appearance.mask_source && coverage() == 165, "baked mask is not independent");
        ctl(25620);
        wait();
        ctl(25610);
        wait();
        require(dest.groups.size() == 1 && row("layers.fold_group"), "group has no selectable header");
        const auto group_eye = s().bounds(row("layers.groupVisible"));
        const auto layer_eye = s().bounds(row("layers.hide"));
        const auto group_check = s().bounds(row("area.group"));
        const auto layer_check = s().bounds(row("area.layer"));
        require(group_eye.x == layer_eye.x && group_check.x == layer_check.x && group_eye.x < group_check.x &&
                    s().bounds(row("layers.fold_group")).x > group_check.x + 32,
                "folder/child eye and check columns shifted with indentation");
        auto find_group = row("layers.drag_group");
        click(find_group);
        layout();
        auto name = host(27241);
        s().set_text(name, "Paint");
        auto edit = s().get(name).on_event;
        edit(s(), name, {Input::Change});
        ctl(27242);
        wait();
        require(dest.groups[0].name == "Paint", "folder name not changed");
        click(row("layers.fold_group"));
        layout();
        require(!row("layers.drag_owner") && row("layers.expand_group"), "fold did not hide folder contents");
        click(row("layers.expand_group"));
        layout();
        ctl(27243);
        require(row("layers.drag_owner") && !row("layers.fold_planes"), "ordinary raster should have one row");
        auto b = s().bounds(row("layers.drag_owner"));
        auto start = center(b), end = start;
        end.y = b.y + 1;
        for (auto type : {Input::Down, Input::Move, Input::Up}) {
            ui::Event e{type, Device::Pen, 9};
            e.button = 1;
            e.position = type == Input::Down ? start : end;
            e.modifiers = ui::Alt;
            s().dispatch(e);
        }
        layout();
        wait();
        require(dest.layers.size() == 2 &&
                    dest.layers[1].common.runtime_identity != dest.layers[0].common.runtime_identity &&
                    dest.layers[0].appearance.group == dest.layers[1].appearance.group,
                "Alt drag failed to copy layer in place");
        require(a.command(RETAS_UNDO) == RETAS_OK && dest.layers.size() == 1, "duplicate not undoable in one step");
        layout();
        wait();
        ctl(27205);
        wait();
        require(dest.groups.size() == 2 && dest.layers.size() == 1, "empty folder added native artwork");
        a.load(cut());
        layout();
        wait_for_drawings();
        auto& d = a.project.active().document->data;
        for (int k = 0; k < 32; ++k)
            a.project.active().document->insert_layer(d.layers.size(), make_layer(d.base, {}), "Add raster");
        a.refresh();
        layout();
        wait_for_drawings();
        const auto top = s().bounds(host(25602)).y;
        auto list = host(27201);
        ui::Event scroll{Input::Wheel, Device::Mouse};
        scroll.position = center(s().bounds(list));
        scroll.wheel.y = -15;
        s().dispatch(scroll);
        require(s().scroll_y(list) > 0 && s().bounds(host(25602)).y == top, "layer list scrolled its toolbar");
        image("fixed-layer-tools");
        auto folded = row("layers.fold_planes");
        require(folded != 0, "vector owner has no fold affordance");
        auto center_fold = center(s().bounds(folded));
        if (s().hit(center_fold) != folded) {
            scroll.wheel.y = -100;
            s().dispatch(scroll);
        }
        click(folded);
        layout();
        require(row("layers.expand_planes") && !row("layers.fold_planes"), "planes cannot collapse");
        a.load(cut());
        layout();
    }
    void layer_controls() {
        stage = "direct layer palette changes and editable mask";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.mode_change(Mode::Stylos);
        a.load(Project::create(320, 200, 144, 1, false));
        a.mode_change(Mode::Stylos);
        a.reset_view();
        StudioLayout desk;
        auto layers = desk.make(Panel::Layers);
        desk.dock.dock(layers, ui::DockLayout::document, ui::DockEdge::Right, .25f);
        a.choose_layout(std::move(desk));
        a.choose_tool(Tool::Pen, "pen/normal");
        layout();
        wait_for_drawings();
        auto control = [&](Id id) { return a.panels.control(layers, id).value(); };
        auto& doc = *a.project.active().document;
        auto owner = [&]() -> Layer& { return doc.data.layers.at(doc.data.current_layer); };
        auto apply = [&](Id local) {
            click(control(local), Device::Pen);
            wait_for_drawings();
        };
        auto focus = center(s().bounds(control(25602)));
        ui::Event wheel{Input::Wheel, Device::Mouse};
        wheel.position = focus;
        wheel.wheel.y = -1;
        s().dispatch(wheel);
        layout();
        wait_for_drawings();
        require(owner().appearance.blend == 1, "closed blend selector ignored mouse wheel");
        apply(25604);
        apply(25605);
        apply(25607);
        apply(25608);
        require(owner().appearance.reference && owner().appearance.draft && owner().appearance.lock_alpha &&
                    owner().appearance.monochrome,
                "layer quick actions");
        apply(25607);
        apply(25613);
        require(owner().appearance.mask && a.painting_mask(Tool::Pen), "mask was not selected on creation");
        apply(25618);
        require(!owner().appearance.coverage(151, 100), "mask invert");
        auto before = *doc.data.active_plane()->raster;
        stroke(Device::Pen, .5f);
        wait_for_drawings();
        auto sample = [&] {
            unsigned n = 0;
            for (int y = 97; y < 104; ++y)
                for (int x = 115; x < 153; ++x)
                    n += owner().appearance.coverage(x, y);
            return n;
        };
        require(sample() > 0 && before.same_pixels(*doc.data.active_plane()->raster),
                "mask stroke escaped onto drawing");
        apply(25616);
        require(!a.painting_mask(Tool::Pen), "mask paint target stuck");
        image("layer-options");
        apply(25620);
        require(!owner().appearance.mask, "drop layer mask");
        apply(25606);
        require(owner().common.flags[0] && !a.supports(Tool::Pen), "paint lock ignored");
        apply(25606);
        require(!owner().common.flags[0] && a.supports(Tool::Pen), "layer did not unlock");
    }
    void tip_size_feedback() {
        stage = "brush size follows the nib and expires without stamping";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& brush : brush::builtins())
            a.keys.add_brush(brush, a.options);
        a.choose_layout(StudioLayout::standard());
        a.load(Project::create(340, 180, 200, 1, false));
        auto tip = std::make_shared<brush::Mask>();
        tip->width = 90;
        tip->height = 45;
        tip->pixels.resize(90 * 45);
        for (int y = 0; y < 45; ++y)
            for (int x = 0; x < 90; ++x)
                if (std::abs(y - 22) * 2 < x / 2)
                    tip->pixels[y * 90 + x] = 255;
        auto style = std::make_shared<brush::Style>();
        style->tips = {tip};
        style->size = 64;
        style->angle = 90;
        a.keys.add_brush({"probe/nib", "Nib", style}, a.options);
        a.choose_tool(Tool::Ink, "probe/nib");
        a.reset_view();
        layout();
        wait_for_drawings();
        s().paint();
        auto at = center(s().bounds(Canvas));
        at.x -= 34;
        at.y += 27;
        pointer(Input::Move, Device::Pen, at);
        auto state = a.project.key(a.project.active_id());
        auto painted = [&]() {
            ui::Frame f;
            f.viewport = s().viewport();
            ui::Painter p(f, f.viewport);
            require(a.paint_size_preview(p), "missing cursor-size overlay");
            auto it = std::ranges::find(f.draws, ui::Primitive::MaskOutline, &ui::Draw::kind);
            require(it != f.draws.end() && it->image && it->image->width == 90 && it->image->height == 45 &&
                        it->transform.offset == at && std::abs(it->transform.x.y - 1) < .0001f &&
                        it->image->rgba.at(3) == 0 && it->image->rgba.at((22 * 90 + 83) * 4 + 3) == 255,
                    "nib shape, rotation or preview hotspot lost");
            return *it;
        };
        a.option_command("OPTION_LARGER");
        a.sync_cursor();
        auto large = painted();
        require(large.rect.w > 64 * a.paper.w / 340 && large.rect.w == 2 * large.rect.h,
                "material aspect ratio or zoom ignored");
        layout();
        a.sync_cursor();
        image("nib-size");
        a.option_command("OPTION_SMALLER");
        a.sync_cursor();
        auto small = painted();
        require(small.rect.w < large.rect.w && small.image == large.image, "tip mask was rebaked on size change");
        a.clear_cursor();
        a.set_brush_width(Tool::Ink, 42, a.paper.w / 340);
        require(std::abs(painted().rect.w - 42 * a.paper.w / 340) < .01f, "palette lacked last pointer preview");
        a.size_preview.until = Clock::now() - std::chrono::seconds(2);
        a.sync_cursor();
        require(a.size_preview.until == Clock::time_point{} && a.project.current(state),
                "size preview persisted or touched the drawing");
        a.keys.rules.clear();
        a.keys.assign({0, 0, 2, BrushSize});
        auto drag = [&](Input type, P pos) {
            ui::Event e{type, Device::Pen, 70};
            e.modifiers = ui::Shift;
            e.position = pos;
            e.button = 1;
            s().dispatch(e);
        };
        drag(Input::Down, at);
        at.x += 81;
        drag(Input::Move, at);
        require(a.navigation == App::Navigation::Resize && painted().transform.offset == at,
                "held size control painted at an unrelated pivot");
        drag(Input::Up, at);
        require(!a.gesture && a.project.current(state), "size drag drew a stroke");
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
    }
    void modifier_orb() {
        stage = "momentary modifier contacts and pen priority";
        auto saved = a.keys;
        a.set_compact(false);
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.keys.rules.clear();
        a.keys.flags |= 16;
        const auto eraser = std::string(a.keys.current(Tool::Eraser));
        const auto primary = a.keys.modifiers(ModifierPad::primary);
        a.keys.assign({0, 0, primary, tool_tag(Tool::Eraser), {}, eraser});
        a.keys.assign({0, 0, 8, tool_tag(Tool::Hand)});
        a.keys.assign({0, 0, 10, DragRotate});
        a.load(Project::create(320, 200, 144, 1, true));
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        a.touch_policy(TouchPolicy::PenOnly);
        a.choose_tool(Tool::Pen, "pen/normal");
        a.reset_view();
        layout();
        wait_for_drawings();
        s().paint();
        auto contact = [&](Input t, Id button, unsigned finger) {
            auto p = center(s().bounds(button));
            if (t == Input::Down)
                require(s().hit(p) == button, "modifier key unreachable");
            pointer(t, Device::Touch, p, finger);
        };
        const auto middle = center(s().bounds(Canvas));
        require(s().hit(middle) == Canvas, "test stroke obstructed");
        contact(Input::Down, 14524, 11);
        require(!s().captured() && s().get(14524).selected && a.contact_modifiers(0) == 8 && !a.space_held && !a.motion,
                "space should only be a touch modifier");
        auto origin = a.pan;
        pointer(Input::Down, Device::Pen, middle, 11);
        require(a.dragging && a.navigation == App::Navigation::Pan, "held space did not reach pen");
        pointer(Input::Move, Device::Pen, {middle.x + 12, middle.y + 9}, 11);
        pointer(Input::Up, Device::Pen, {middle.x + 12, middle.y + 9}, 11);
        require(a.pan == P{origin.x + 12, origin.y + 9} && a.contact_modifiers(0) == 8,
                "pen priority dropped held space");
        contact(Input::Down, 14523, 12);
        require(a.contact_modifiers(0) == 10 && a.contact_modifiers(ui::Alt) == (10u | a.keys.modifiers(ui::Alt)),
                "touch chord did not combine with hardware keys");
        image("modifier-chord");
        pointer(Input::Down, Device::Pen, middle);
        require(a.navigation == App::Navigation::Rotate && a.dragging, "shift + space did not rotate");
        // Releasing a finger while the pen owns capture must not release the pen.
        pointer(Input::Up, Device::Touch, middle, 12);
        require(a.dragging && s().captured() == Canvas && a.contact_modifiers(0) == 8,
                "a modifier stole the active pen contact");
        pointer(Input::Up, Device::Pen, middle);
        contact(Input::Cancel, 14524, 11);
        require(!a.contact_modifiers(0) && !a.motion && !a.playing, "space release triggered playback");
        // A single finger can collect a chord before the pen touches the
        // canvas. Revisiting a key never toggles it out of the chord.
        contact(Input::Down, 14523, 25);
        contact(Input::Move, 14524, 25);
        require(a.contact_modifiers(0) == 10 && !s().captured(), "swept chord did not collect space");
        contact(Input::Move, 14523, 25);
        require(a.contact_modifiers(0) == 10, "backtracking removed a modifier");
        pointer(Input::Down, Device::Pen, middle, 26);
        require(a.dragging && a.navigation == App::Navigation::Rotate, "swipe chord missed pen");
        pointer(Input::Up, Device::Pen, middle, 26);
        auto combo_at = center(s().bounds(14523));
        combo_at.x += 33;
        pointer(Input::Move, Device::Touch, combo_at, 25);
        contact(Input::Down, 14521, 27);
        contact(Input::Up, 14521, 27);
        require(a.contact_modifiers(0) == (10 | primary), "donor tap released combo");
        contact(Input::Down, 14522, 28);
        contact(Input::Up, 14522, 28);
        require(a.contact_modifiers(0) == (10 | primary | a.keys.modifiers(ui::Alt)),
                "second donor did not join the first chord");
        a.advance_modifier_pad(Clock::now() + std::chrono::milliseconds(300));
        image("modifier-combo");
        pointer(Input::Up, Device::Touch, middle, 25);
        require(!a.contact_modifiers(0) && !a.motion && !a.playing,
                "lifting the drag owner did not release the whole chord");
        a.advance_modifier_pad(Clock::now() + std::chrono::milliseconds(300));
        // Regular held keys do not become a drag on normal touch jitter.
        contact(Input::Down, 14523, 31);
        auto start = center(s().bounds(14523));
        pointer(Input::Move, Device::Touch, {start.x + 1, start.y - 1}, 31);
        contact(Input::Down, 14524, 32);
        contact(Input::Up, 14524, 32);
        require(a.contact_modifiers(0) == 2, "stationary hold latched a donor");
        contact(Input::Up, 14523, 31);
        contact(Input::Down, 14521, 33);
        contact(Input::Move, 14522, 33);
        contact(Input::Move, 14523, 33);
        contact(Input::Move, 14524, 33);
        require(a.contact_modifiers(0) == (10 | primary | a.keys.modifiers(ui::Alt)),
                "one finger could not slide across all four keys");
        contact(Input::Cancel, 14524, 33);
        require(!a.contact_modifiers(0) && a.liquid.modifiers.contacts.empty(), "cancel latched the chain");
        contact(Input::Down, 14521, 13);
        pointer(Input::Down, Device::Pen, middle);
        require(a.gesture && a.effective_tool == Tool::Eraser && a.contact_subtool == eraser,
                "modifier missed a configured eraser");
        s().cancel_capture();
        contact(Input::Up, 14521, 13);
        require(a.options.tool == Tool::Pen && !a.contact_modifiers(0), "modifier changed persistent tool");
        contact(Input::Down, 14522, 14);
        contact(Input::Down, 14522, 15);
        pointer(Input::Up, Device::Touch, middle, 14);
        require(a.contact_modifiers(0) == a.keys.modifiers(ui::Alt), "one finger released both key owners");
        s().dispatch({Input::WindowBlur});
        s().dispatch({Input::WindowFocus});
        require(!a.contact_modifiers(0), "focus loss latched a touch modifier");
        contact(Input::Down, 14521, 16);
        a.set_compact(false);
        layout();
        require(!a.contact_modifiers(0) && !s().contains(14521), "compact exit retained a modifier");
        a.set_compact(true);
        layout();
        click(14520);
        require(a.shortcuts_open && a.show_modifiers, "orb center did not open modifier settings");
        a.shortcuts_open = false;
        a.key_editor.reset();
        auto disk = tmp / "pad-test.json";
        Layouts saved_layout;
        saved_layout.session = a.panels.layout;
        saved_layout.save(disk);
        auto reopened = *Layouts::read(disk).session;
        auto find_pad = [](const StudioLayout& layout) {
            return std::ranges::find_if(layout.orbs, [](const auto& e) { return e.second.role == OrbRole::Modifiers; });
        };
        auto pad = find_pad(reopened);
        require(pad != reopened.orbs.end(), "saved modifier pad missing");
        reopened.close(pad->first);
        saved_layout.session = reopened;
        saved_layout.save(disk);
        reopened = *Layouts::read(disk).session;
        require(find_pad(reopened) == reopened.orbs.end(), "removed modifier pad respawned");
        a.keys = std::move(saved);
        a.set_compact(false);
        layout();
    }
    void pick_by_sweeping() {
        stage = "sweep a line in compact mode and recover the prior brush";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (auto& item : brush::builtins())
            a.keys.add_brush(item, a.options);
        a.load(Project::create(320, 200, 144, 1, true));
        a.choose_layout(StudioLayout::standard());
        a.mode_change(Mode::Stylos);
        a.set_compact(true);
        a.reset_view();
        auto& doc = *a.project.active().document;
        auto& d = doc.data;
        auto first = d.layers[0].current_plane;
        auto target = std::ranges::find(d.layers[0].planes, 0x21220001u, &Plane::family);
        require(target != d.layers[0].planes.end(), "color drawing plane");
        int red = int(target - d.layers[0].planes.begin());
        a.project.select_plane(0, red);
        a.choose_tool(Tool::Ink, "ink-pen");
        a.refresh();
        layout();
        wait_for_drawings();
        s().paint();
        stroke(Device::Pen, .53f);
        wait_for_drawings();
        a.project.select_plane(0, std::size_t(first));
        a.set_color(0xff0000);
        require(d.layers[0].current_plane == first, "palette selected a drawing plane");
        a.refresh();
        layout();
        wait_for_drawings();
        s().paint();
        auto q = [&](float y) { return P{a.paper.x + .425f * a.paper.w, a.paper.y + y * a.paper.h}; };
        auto hidden = [&] {
            a.toggle_auto_pick();
            layout();
            s().paint();
            require(a.liquid.picking, "hidden line test did not enter auto-pick");
            pointer(Input::Down, Device::Pen, q(.3f));
            pointer(Input::Move, Device::Pen, q(.71f));
            pointer(Input::Up, Device::Pen, q(.73f));
            require(!a.liquid.picking && d.layers[0].current_plane == first, "a hidden line won the auto-pick");
        };
        auto& look = d.layers[0].appearance;
        look.group = 1;
        look.group_visible = false;
        hidden();
        look.group = 0;
        look.group_visible = true;
        look.mask = std::make_shared<Raster>(320, 200, 8, 144);
        hidden();
        look.mask.reset();
        require(d.layers[0].appearance.visible() && !d.layers[0].appearance.mask, "auto-pick setup still hidden");
        a.refresh();
        layout();
        wait_for_drawings();
        s().paint();
        auto active = a.project.key(a.project.active_id());
        auto which =
            std::ranges::find_if(a.panels.layout.orbs, [](auto& kv) { return kv.second.role == OrbRole::ColorPick; });
        require(which != a.panels.layout.orbs.end(), "no default sweep orb");
        auto button = a.liquid.handles.at(which->first);
        click(button, Device::Touch);
        a.update_hands(Clock::now() + 1s);
        layout();
        s().paint();
        require(a.liquid.picking, "sweep orb did not latch");
        pointer(Input::Down, Device::Pen, q(.3f));
        pointer(Input::Move, Device::Pen, q(.71f));
        require(d.layers[0].current_plane == first, "pick changed plane before release");
        require(a.color_sweep && a.color_sweep->plane == red, "live sweep did not highlight the visible plane");
        image("line-color-sweep");
        pointer(Input::Up, Device::Pen, q(.73f));
        require(!a.liquid.picking && d.layers[0].current_plane == red && a.keys.current(Tool::Ink) == "ink-pen" &&
                    a.options.tool == Tool::Ink && a.project.current(active),
                "sweep painted, lost pen or missed crossed color plane");
        a.set_compact(false);
        layout();
    }
    void editable_processing() {
        stage = "change input/output on a registered tool";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.mode_change(Mode::Stylos);
        a.load(Project::create(350, 200, 144, 1, false));
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        const auto key = a.keys.duplicate_tool("studio/fillRegion/closed", "Fill A");
        a.choose_tool(Tool::FillRegion, key);
        layout();
        wait_for_drawings();
        s().paint();
        auto control = [&](Id id) { return a.panels.control(props, id).value(); };
        auto change = [&](Id local, std::string text) {
            auto id = control(local);
            auto& widget = s().get(id);
            auto it = std::ranges::find_if(widget.items, [&](auto& value) { return value.ends_with(text); });
            if (it == widget.items.end())
                throw std::runtime_error("missing processing option " + text);
            s().set_value(id, double(it - widget.items.begin()));
            auto apply = widget.on_event;
            apply(s(), id, ui::Event{Input::Change});
            layout();
        };
        auto shape = [&] {
            auto at = [&](float x, float y) { return P{a.paper.x + x * a.paper.w, a.paper.y + y * a.paper.h}; };
            auto from = at(.36f, .39f), to = at(.67f, .62f);
            require(s().hit(from) == Canvas && s().hit(to) == Canvas, "shape gesture outside paper");
            pointer(Input::Down, Device::Pen, from);
            pointer(Input::Move, Device::Pen, at(.52f, .48f));
            pointer(Input::Up, Device::Pen, to);
            layout();
            wait_for_drawings();
        };
        a.poll_input_settings(true);
        change(25511, tr(input_name(Form::Box)));
        require(a.input_save_due.has_value(), "changing input did not queue a profile save");
        a.input_save_due = Clock::now() - 1s;
        a.poll_input_settings();
        require(a.input_save.valid() && !a.input_save_due, "profile snapshot was not started at idle");
        a.keys.edit_slot(key)->options.process.gap = 7;
        change(25510, tr("shelf.select"));
        require(a.options.tool == Tool::FillRegion && a.keys.current(Tool::FillRegion) == key &&
                    a.keys.target(Tool::FillRegion) == Tool::SelectRegion,
                "routing changed family or shortcut identity");
        auto& d = *a.project.active().document;
        shape();
        require(d.region_selection.contains_document(175, 100) && !d.region_selection.contains_document(53, 43) &&
                    !d.data.active_plane()->raster->pixel(175, 100).a,
                "registered fill still paints after changing output");
        change(25511, tr(input_name(Form::Ellipse)));
        a.poll_input_settings(true);
        {
            StrokeOptions temp;
            auto restored = InputProfile::read(a.binding_path(), temp);
            auto* slot = restored.slot(key);
            require(slot && slot->target() == Tool::SelectRegion && slot->options.process.input == Form::Ellipse &&
                        slot->stored.at("studio/fillRegion/closed").gap == 7,
                    "a second tool edit was lost on backgrounding");
        }
        auto file = tmp / "tool-routing.json";
        a.keys.save(file, a.options);
        a.keys = InputProfile::read(file, a.options);
        layout();
        require(a.keys.slot(key)->title == "Fill A" && a.keys.slot(key)->options.process.input == Form::Ellipse &&
                    a.keys.target(Tool::FillRegion) == Tool::SelectRegion,
                "edited subtool failed to reload");
        change(25510, tr("shelf.fill"));
        change(26670, tr("studioTools.method.enclose"));
        require(a.keys.slot(key)->options.process.input == Form::Box && a.keys.slot(key)->options.process.gap == 7,
                "previous input or gap settings lost");
        change(26670, tr("studioTools.method.fill"));
        shape();
        require(d.data.active_plane()->raster->pixel(175, 100).a, "shape to region output");
        image("process-routing");
        click(control(25512), Device::Mouse);
        require(a.keys.slot(key)->output()->output == Output::Enclose &&
                    a.keys.slot(key)->options.process.input == Form::Lasso,
                "restore original recipe");
        a.load(Project::create(350, 200, 144, 1, true));
        a.reset_view();
        layout();
        wait_for_drawings();
        a.choose_tool(Tool::Pen, "pen/normal");
        layout();
        s().paint();
        change(25511, tr(input_name(Form::Box)));
        shape();
        require(count() == 1, "box input did not create a native pen path");
        a.keys.save(file, a.options);
        StrokeOptions reloaded;
        auto restored = InputProfile::read(file, reloaded);
        require(restored.slot("pen/normal")->options.process.input == Form::Box &&
                    restored.slot("pen/thin")->options.process.input == Form::Brush,
                "default pen override leaked across presets");
        const auto pens = brush::builtins();
        auto custom = std::make_shared<brush::Style>();
        custom->size = 5.5;
        custom->opacity = .82;
        a.keys.add_brush(pens.front(), a.options);
        a.keys.add_brush({"custom/calligraphy", "Calligraphy", custom}, a.options);
        const auto original = a.options.eraser.width_px;
        change(25510, tr("shelf.erase"));
        require(a.keys.target(Tool::Pen) == Tool::Eraser, "existing pen could not switch to eraser output");
        a.options.physical_width = false;
        a.set_brush_width(Tool::Eraser, 17, 1);
        a.option_command("OPTION_LARGER");
        a.option_command("OPTION_PRESSURE");
        auto routed = a.options;
        a.keys.contact("pen/normal", routed);
        require(routed.eraser.width_px == 18 && routed.eraser.pressure_on && a.options.eraser.width_px == original,
                "routed eraser settings modified an unrelated active eraser");
        change(25510, tr("shelf.draw"));
        change(26670, tr("studioTools.output.ink"));
        change(25564, "Calligraphy");
        require(a.brush_width(Tool::Ink, 1) == 5.5 && a.brush_width(Tool::Pen, 1) == 5.5,
                "routed input ignored its selected drawing brush");
        a.set_brush_width(Tool::Pen, 13.5, 1);
        a.option_command("OPTION_OPACITY_DOWN");
        auto active_ink = a.keys.current(Tool::Ink);
        a.keys.contact("pen/normal", routed);
        require(routed.ink_style && routed.ink_style->size == 13.5 && routed.ink_style->opacity == .82 &&
                    routed.process.opacity == 95 && routed.ink_title == "Calligraphy" && custom->size == 5.5 &&
                    active_ink == pens.front().id,
                "routed size overwrote a shared preset");
        shape();
        require(count() == 2, "material binding failed to paint native geometry");
        a.keys.save(file, a.options);
        auto checks = InputProfile::read(file, reloaded);
        checks.contact("pen/normal", routed);
        require(!routed.ink_style, "unavailable material silently painted with a different tip");
        checks.add_brush({"custom/calligraphy", "Calligraphy", custom}, reloaded);
        checks.contact("pen/normal", routed);
        require(routed.ink_style && routed.ink_style->size == 13.5 && routed.process.opacity == 95 &&
                    checks.slot("pen/normal")->material == "custom/calligraphy",
                "routed tip not restored after shelf load");
        change(25510, tr("shelf.erase"));
        a.keys.contact("pen/normal", routed);
        require(routed.eraser.width_px == 18 && routed.eraser.pressure_on, "previous output lost its own size");
        change(25510, tr("shelf.draw"));
        change(26670, tr("studioTools.output.ink"));
        click(control(25565), Device::Mouse);
        require(a.brush_width(Tool::Ink, 1) == 5.5, "revert linked material size");
        click(control(25512), Device::Mouse);
        require(a.keys.target(Tool::Pen) == Tool::Pen &&
                    a.keys.slot("pen/normal")->options.process.input == Form::Brush,
                "restore did not recover original pen after several output changes");
        a.select_tool(Tool::Line);
        layout();
        change(25511, tr(input_name(Form::Ellipse)));
        auto src = std::string(a.keys.current(Tool::Line));
        require(!src.empty() && a.keys.target(Tool::Line) == Tool::Figure &&
                    a.keys.slot(src)->options.process.input == Form::Ellipse,
                "native line did not adopt ellipse input");
        shape();
        require(count() == 3, "converted native line failed to draw an ellipse");
        a.keys.save(file, a.options);
        a.keys = InputProfile::read(file, a.options);
        layout();
        require(a.keys.current(Tool::Line) == src && a.keys.target(Tool::Line) == Tool::Figure,
                "lost singleton tool override on reload");
        click(control(25512), Device::Mouse);
        require(a.keys.target(Tool::Line) == Tool::Line, "native line did not restore");
        a.select_tool(Tool::Rectangle);
        layout();
        change(25511, tr(input_name(Form::Ellipse)));
        shape();
        auto& doc = *a.project.active().document;
        require(doc.region_selection.contains_document(175, 100) && !doc.region_selection.contains_document(127, 79),
                "marquee input still selected the bounding box corners");
        click(control(25512), Device::Mouse);
        require(a.keys.target(Tool::Rectangle) == Tool::Rectangle, "marquee did not restore");
        // An incompatible output attached to one pen cannot disable its
        // siblings or divert their shortcuts to the previous pen.
        a.choose_tool(Tool::Pen, "pen/normal");
        layout();
        change(25510, tr("shelf.fill"));
        require(!a.supports(Tool::Pen) && a.keys.target(Tool::Pen) == Tool::FillRegion, "incompatible output fixture");
        auto previousProfile = a.keys;
        auto previousCycle = a.preferences_.liquid;
        a.keys.tools = {{tool_code(Tool::Pen), native_key(Key('J')), 0, {}, "pen/thin"}};
        std::erase_if(a.keys.menu, [](const auto& binding) { return binding.key == native_key(Key('J')); });
        a.select_tool(Tool::Eraser);
        layout();
        this->key(Key('J'));
        require(a.options.tool == Tool::Pen && a.keys.current(Tool::Pen) == "pen/thin",
                "named pen shortcut inherited a sibling's unavailable output");
        a.keys.select("pen/normal", a.options);
        a.select_tool(Tool::Eraser);
        a.preferences_.liquid.subtools = true;
        a.preferences_.liquid.presets = {"pen/normal", "pen/thin"};
        a.toggle_tool(1);
        layout();
        require(a.options.tool == Tool::Pen && a.keys.current(Tool::Pen) == "pen/normal" &&
                    a.cursor_blocked(a.cursor_tool()),
                "orb cycle skipped a configured tool on an incompatible plane");
        a.toggle_tool(1);
        layout();
        require(a.keys.current(Tool::Pen) == "pen/thin", "orb cycle could not reach the next sibling");
        a.preferences_.liquid = std::move(previousCycle);
        a.keys = std::move(previousProfile);
        a.keys.edit_slot("pen/normal")->restore_output();
        a.choose_tool(Tool::Pen, "pen/normal");
        layout();
        change(25511, tr(input_name(Form::Line)));
        a.options.pen.width_px = 34;
        a.options.pen.pressure = false;
        auto contact = a.options;
        a.keys.contact("pen/normal", contact);
        require(contact.pen.width_px == 34 && !contact.pen.pressure,
                "changing the input form restored stale pen parameters");
        a.load(Project::create(350, 200, 144, 1, false));
        a.reset_view();
        layout();
        wait_for_drawings();
        a.select_tool(Tool::Bucket);
        layout();
        change(25511, tr(input_name(Form::Box)));
        shape();
        auto& bitmap = *a.project.active().document->data.active_plane()->raster;
        require(bitmap.pixel(160, 100).a && !bitmap.pixel(30, 11).a, "shape-to-fill ignored bounds");
        a.select_tool(Tool::Pencil);
        layout();
        change(25511, tr(input_name(Form::Line)));
        a.keys.save(file, a.options);
        auto single = InputProfile::read(file, reloaded);
        require(single.slot(single.current(Tool::Pencil))->options.process.input == Form::Line &&
                    single.target(Tool::Bucket) == Tool::FillRegion &&
                    single.target(Tool::Rectangle) == Tool::Rectangle,
                "independent native tool profiles collided");
        stage = "editing gradient stops on an existing drawing pen";
        a.load(Project::create(350, 200, 144, 1, false));
        a.reset_view();
        a.mode_change(Mode::Stylos);
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        wait_for_drawings();
        s().paint();
        require(a.options.tool == Tool::Pen && a.keys.current(Tool::Pen) == "pen/thin", "wrong pen for a color raster");
        change(25510, tr("studioTools.gradient"));
        change(26670, tr("studioTools.gradient.linear"));
        change(25511, tr(input_name(Form::Line)));
        change(26803, tr("studioTools.gradient"));
        change(25710, tr("gradient.reflect"));
        change(25711, tr("gradient.lab"));
        a.set_color(0x0bc0a9);
        click(control(25701));
        auto bar = s().bounds(control(25700));
        auto from = center(bar), to = P{bar.x + .72f * bar.w, from.y};
        pointer(Input::Down, Device::Pen, from);
        pointer(Input::Move, Device::Pen, to);
        pointer(Input::Up, Device::Pen, to);
        layout();
        const auto& gradient = a.keys.slot("pen/thin")->options.process.ramp;
        require(gradient.stops.size() == 3 && gradient.stops[1].at > .68 && gradient.stops[1].at < .76 &&
                    gradient.stops[1].rgb[0] == 0x0b0b && gradient.stops[1].rgb[2] == 0xa9a9,
                "could not add or drag a color node");
        auto graph = s().bounds(control(25722));
        auto pos = center(graph);
        require(s().hit(pos) == control(25722), "mixing curve not in view");
        pointer(Input::Down, Device::Pen, pos);
        pointer(Input::Move, Device::Pen, {pos.x - 13, pos.y - 27});
        pointer(Input::Up, Device::Pen, {pos.x - 13, pos.y - 27});
        require(gradient.stops[1].rate.size() == 3 && gradient.stops[1].rate[1].y > .7,
                "per-stop curve did not follow the pen drag");
        image("gradient-stops");
        const auto stop_position = gradient.stops[1].at;
        click(control(25712));
        shape();
        auto& color = *a.project.active().document->data.active_plane()->raster;
        require(color.pixel(105, 95).a && color.pixel(215, 95).a, "pen did not issue gradient operation");
        change(26803, tr("shelf.all"));
        change(25510, tr("shelf.select"));
        a.keys.save(file, a.options);
        auto roundtrip = InputProfile::read(file, reloaded);
        auto slot = roundtrip.edit_slot("pen/thin");
        require(slot && slot->target() == Tool::SelectRegion, "missing current output");
        slot->configure(*recipe("studio/gradient/linear"), Form::Line);
        const auto& ramp = slot->options.process.ramp;
        require(ramp.stops.size() == 3 && ramp.stops[1].at == stop_position && ramp.stops[1].rate[1].y > .7 &&
                    ramp.reverse && ramp.edge == RampEdge::Reflect && ramp.mix == RampMix::OKLab,
                "saved tool lost gradient ramp or ink binding");
        refused([&] { restored.edit_slot(key)->configure(*recipe("studio/liquify/push"), Form::Flood); },
                "a seed without a trace was routed to a deform brush");
    }
    void tool_manager() {
        stage = "change any registered subtool without changing the drawing plane";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        for (const auto& p : brush::builtins())
            a.keys.add_brush(p, a.options);
        a.load(Project::create(320, 180, 144, 1, true));
        a.reset_view();
        a.choose_layout(StudioLayout::standard());
        a.mode_change(Mode::Stylos);
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        wait_for_drawings();
        s().paint();
        auto open = [&] {
            require(a.dispatch_shortcut("STUDIO_TOOL_IO"), "missing route command");
            layout();
            require(a.shortcuts_open && a.key_editor->target == 3 && s().contains(25810) && s().contains(25811),
                    "tool processing manager");
        };
        auto change = [&](Id id, const std::string& name) {
            auto& w = s().get(id);
            auto it = std::ranges::find_if(w.items, [&](auto& title) { return title.ends_with(name); });
            require(it != w.items.end(), "missing choice in full tool settings");
            s().set_value(id, it - w.items.begin());
            auto handler = w.on_event;
            handler(s(), id, ui::Event{Input::Change});
            layout();
        };
        auto text = [&](Id id, const std::string& name) {
            s().set_text(id, name);
            auto apply = s().get(id).on_event;
            apply(s(), id, ui::Event{Input::Change});
        };
        auto selected = [&] { return a.key_editor->profile.slot(a.key_editor->editing_subtool); };
        auto stamp = a.project.key(a.project.active_id());
        open();
        change(25810, tr("shelf.fill"));
        change(25811, tr(input_name(Form::Ellipse)));
        require(selected()->target() == Tool::FillRegion && selected()->options.process.input == Form::Ellipse &&
                    a.keys.slot("pen/thin")->target() == Tool::Pen,
                "draft changed the selected drawing tool");
        click(907);
        click(SettingsDiscard);
        require(!a.shortcuts_open && a.keys.target(Tool::Pen) == Tool::Pen, "cancel applied draft");
        a.queue_input_settings();
        a.input_save_due = Clock::now() - 1s;
        a.poll_input_settings();
        require(a.input_save.valid(), "writer not retained for an overlapping explicit save");
        open();
        change(25810, tr("shelf.fill"));
        change(25811, tr(input_name(Form::Ellipse)));
        text(25815, "Oval paint");
        click(25816);
        auto copy = a.key_editor->editing_subtool;
        require(copy != "pen/thin" && selected()->title == "Oval paint" &&
                    selected()->registered()->tool == Tool::FillRegion && selected()->initial_form() == Form::Ellipse,
                "a registered copy lost its own reset point");
        change(25810, tr("shelf.select"));
        change(25811, tr(input_name(Form::Lasso)));
        click(25812);
        require(selected()->target() == Tool::FillRegion && selected()->options.process.input == Form::Ellipse,
                "reset reverted to the tool the copy was based on");
        text(25803, "oVal PaINt");
        click(25804);
        require(s().get(25802).items.size() == 1 && a.key_editor->editing_subtool == copy, "search in inactive slots");
        image("tool-input-output");
        click(919);
        require(a.project.current(stamp) && !a.project.active().document->can_undo() &&
                    a.keys.slot("pen/thin")->target() == Tool::FillRegion && !a.supports(*a.keys.slot(copy)),
                "configuring a raster-only output on a vector drawing altered the drawing");
        StrokeOptions state;
        require(!a.input_save.valid() && !a.input_save_due, "settings applied before prior writer drained");
        auto profile = InputProfile::read(a.binding_path(), state);
        auto* saved = profile.edit_slot(copy);
        require(saved && saved->registered()->tool == Tool::FillRegion && saved->initial_form() == Form::Ellipse &&
                    saved->options.process.input == Form::Ellipse,
                "registered combination not saved");
        open();
        change(25802, display_title(a.keys.slot("pen/thin")->title));
        click(25812);
        click(919);
        require(a.keys.slot("pen/thin")->target() == Tool::Pen && a.keys.slot(copy)->target() == Tool::FillRegion,
                "restoring a blocked tool changed its sibling");
        open();
        change(25801, tool_name(Tool::Pencil));
        change(25811, tr(input_name(Form::Box)));
        click(919);
        require(a.keys.slot(a.keys.current(Tool::Pencil))->options.process.input == Form::Box,
                "native tool without an initial slot cannot be configured");
    }
    void standard_flipper() {
        stage = "standard and compact pager size and placement";
        a.load(example_cut());
        a.choose_layout(StudioLayout::standard());
        a.set_compact(false);
        layout();
        wait_for_drawings();
        auto& desk = a.panels.layout;
        auto& pages = a.liquid.pages;
        auto display = [&] {
            layout();
            s().paint();
        };
        auto menu = [&] {
            a.menu_action("SHOW/pager");
            display();
        };
        menu();
        const auto id = desk.standard_pager;
        require(id && pages.handles.contains(id) && !desk.liquid, "panel menu did not open a normal pager");
        auto bounds = [&](Id view) { return s().bounds(pages.handles.at(view)); };
        auto original = bounds(id);
        const auto home = a.project.active_id();
        auto tap = [&](P at) {
            pointer(Input::Down, Device::Touch, at, 63);
            pointer(Input::Up, Device::Touch, at, 63);
            display();
        };
        tap({original.x + 62, original.y + original.h - 15});
        require(a.project.active_id() != home && !pages.drag, "standard next button did not flip");
        tap({original.x + 20, original.y + original.h - 15});
        require(a.project.active_id() == home, "standard previous button did not return");
        auto resize = [&](Id view, P delta) {
            auto box = bounds(view);
            const P press{box.x + box.w - 13, box.y + box.h - 15}, end{press.x + delta.x, press.y + delta.y};
            pointer(Input::Down, Device::Touch, press, 67);
            pointer(Input::Move, Device::Touch, end, 67);
            s().paint();
            require(s().captured() == pages.handles.at(view), "resize lost its contact");
            require(pages.drag && pages.drag->axis == PageDrag::Resize &&
                        std::abs(bounds(view).w - box.w - delta.x) < .001f &&
                        std::abs(bounds(view).h - box.h - delta.y) < .001f,
                    "the resize grip did not track the finger");
            pointer(Input::Up, Device::Touch, end, 67);
            display();
            auto resized = bounds(view);
            require(!pages.drag && std::abs(resized.w - box.w - delta.x) < .001f &&
                        std::abs(resized.h - box.h - delta.y) < .001f,
                    "release discarded the pager size");
            return resized;
        };
        stage = "fill the flipper, crop at its bounds and identify light-table references";
        const auto previous_thumbs = std::exchange(a.preferences_.timeline_thumbnails, true);
        a.register_neighbors();
        display();
        wait_for_drawings();
        auto check_film = [&](bool vertical, bool overflow) {
            a.pager_tick(Clock::now() + 1s);
            s().invalidate();
            const auto frame = s().paint();
            const auto box = bounds(id);
            const auto thumb = a.preview_hint(home, a.appearance.crop_film);
            const auto current = std::ranges::find_if(
                frame.draws, [&](auto& op) { return op.image == thumb && op.clip.contains(center(box)); });
            require(thumb && current != frame.draws.end(), "missing flipper thumbnail");
            const auto r = current->rect;
            require(std::abs(r.w / r.h - float(thumb->width) / thumb->height) < .001f, "flipper distorted the cel");
            require(std::abs(vertical ? r.w - (box.w - 10) : r.h - (box.h - 70)) < .01f,
                    "flipper reduced the cel to reserve space for its neighbors");
            if (overflow)
                require(vertical ? current->clip.h < r.h && std::abs(current->clip.h - (box.h - 70)) < .01f
                                 : current->clip.w < r.w && std::abs(current->clip.w - (box.w - 10)) < .01f,
                        "oversize cel was squeezed to fit");
            auto badge = [&](ui::Rect region) {
                return std::ranges::any_of(frame.draws, [&](const auto& op) {
                    return op.fill == ui::Color::rgb(0xffe431) && op.border == ui::Color::rgb(0xd25f00) &&
                           op.stroke >= 1 && region.contains(center(op.rect));
                });
            };
            if (!overflow)
                require(badge(box), "no filled light-table mark on adjacent cels");
            require(badge(s().bounds(a.panels.control(desk.first(Panel::Timing), TimeStart).value())),
                    "missing light-table mark on normal timeline");
        };
        check_film(false, false);
        const auto cropped = resize(id, {0, 68});
        check_film(false, true);
        image("pager-full-width");
        const auto near_edge = P{cropped.x + 11, center(cropped).y};
        tap(near_edge);
        require(a.project.active_id() == home, "tap inside a cropped cel picked an invisible neighbor");
        stage = "resize and rotate the standard pager";
        auto large = resize(id, {47, -41});
        tap({large.x + large.w - 57, large.y + 17});
        auto vertical = bounds(id);
        require(vertical.w == large.h && vertical.h == large.w, "rotation changed the chosen pager dimensions");
        const auto short_strip = resize(id, {25, 190 - vertical.h});
        check_film(true, true);
        image("pager-full-height");
        auto final = resize(id, {-16, vertical.h + 12 - short_strip.h});
        check_film(true, false);
        image("panel-pager");
        a.preferences_.timeline_thumbnails = previous_thumbs;
        tap({final.x + final.w - 19, final.y + 17});
        require(!pages.handles.contains(id), "standard pager did not close");
        menu();
        require(bounds(id) == final, "reopening the pager lost the saved location");
        stage = "restore the standard pager";
        Layouts saved;
        saved.session = desk;
        auto file = tmp / "standard-pager.json";
        saved.save(file);
        const auto loaded = *Layouts::read(file).session;
        require(loaded.standard_pager == id && loaded.orbs.at(id).open && loaded.orbs.at(id).pager_vertical &&
                    loaded.orbs.at(id).panel_size == P{final.h, final.w},
                "saved pager lost its size or orientation");
        a.set_compact(true);
        display();
        stage = "matched pager sizes from the timeline and long press";
        require(!pages.handles.contains(id), "the workspace pager covered the compact view");
        auto time = ball(Panel::Timing);
        auto attached = a.add_quick_orb(OrbRole::TrackPager, center(a.liquid.free), time);
        display();
        auto held = bounds(attached);
        auto free = a.finish_timing_drag(time, center(a.liquid.free), desk.panels.at(time).vertical, Id{});
        display();
        auto pulled = bounds(free);
        require(pulled.w == held.w && pulled.h == held.h, "long-press and pulled pagers opened at different sizes");
        auto resized = resize(free, {18, 22});
        auto page = bounds(attached);
        tap({page.x + page.w - 19, page.y + 17});
        a.add_quick_orb(OrbRole::TrackPager, center(a.liquid.free), time);
        display();
        require(bounds(attached).w == resized.w && bounds(attached).h == resized.h,
                "reopened long-press pager lost the chosen size");
        a.set_compact(false);
        display();
        require(bounds(id) == final && pages.handles.size() == 1, "compact pager overwrote the standard pager");
        menu();
        require(pages.handles.empty(), "panel menu did not hide the pager");
    }
    void temporary_light_drawing() {
        stage = "paint on a smaller, registered raster cel with a temporary shortcut";
        auto project = Project::create(360, 240, 144, 2, false);
        const auto owner = project.active_id(), ref = project.drawings().back().id;
        auto& target = *project.drawing(ref).document;
        target = Document(make_document(128, 96, 32, 144));
        project.reference(std::array{ref});
        auto registration = project.reference_info(ref).value();
        registration.pose = {0, 1.5, 235, 24};
        require(project.configure_reference(registration), "set shared registration");
        a.load(std::move(project));
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.reset_view();
        a.select_tool(Tool::Brush);
        a.options.brush.sampling_on = false;
        a.options.brush.width_px = 5;
        layout();
        wait_for_drawings();
        s().paint();
        const auto view = a.transform_view();
        auto at = [&](double x) {
            // y=32 in the raster becomes x=187 on the table after a 90° turn.
            auto p = view.map({187, 24 + x * 1.5});
            return P{float(p.x), float(p.y)};
        };
        a.light_page(1, true);
        require(a.preview_source == owner && a.project.active_id() == ref, "temporary preview target");
        wait_for_drawings();
        require(std::abs(a.paper.w / 128 - a.last_fit_scale * 1.5) < .001, "refitted the reference as a new canvas");
        pointer(Input::Down, Device::Pen, at(28), 25);
        pointer(Input::Move, Device::Pen, at(52), 25);
        a.return_preview();
        require(a.pending_return && a.project.active_id() == ref, "modifier release interrupted a stroke");
        pointer(Input::Move, Device::Pen, at(75), 25);
        pointer(Input::Up, Device::Pen, at(92), 25);
        require(a.project.active_id() == owner && !a.in_light_page() && !a.pending_return &&
                    a.transform_view() == view && !a.project.active().document->can_undo(),
                "temporary flip did not restore its original view");
        auto& pixels = *target.data.active_plane()->raster;
        require(target.can_undo() && pixels.pixel(44, 32).a && pixels.pixel(68, 32).a && !pixels.pixel(32, 68).a,
                "raster stroke missed the registration before or after modifier release");

        // A small video marker below the drawing stays fixed on the table.
        MediaClip under;
        under.file = tmp / "table-mark.mov";
        under.info = {1., 8, 8, false};
        under.x = 184;
        under.y = 80;
        under.width = under.height = 8;
        auto id = a.project.media().add(under);
        auto frame = std::make_shared<media::VideoFrames>();
        frame->serial = a.project_serial;
        frame->revision = a.project.media().revision();
        frame->fps = a.project.frame_rate();
        frame->frame = a.frame;
        auto mark = std::make_shared<ui::Image>(1, 1);
        mark->rgba = {255, 0, 0, 255};
        frame->pictures[id] = mark;
        a.video_frame = frame;
        auto red = [&](int x, int y) {
            std::array<PreviewPixel, 1> patch{};
            a.apply_media(patch, {x, y, 1, 1});
            return patch[0].a && patch[0].r > patch[0].g;
        };
        require(red(187, 84), "missing table mark before flipping");
        a.light_page(1, true);
        require(red(40, 32), "reference movie moved with a flipped sheet");
        a.project.media().remove(id);
        a.video_frame.reset();
        layout();
        wait_for_drawings();
        s().paint();
        const auto navigator = a.panels.control(a.panels.layout.first(Panel::Navigator), NavigatorImage);
        require(navigator && s().contains(*navigator), "missing navigation view");
        const auto point = center(s().bounds(*navigator));
        pointer(Input::Down, Device::Mouse, point);
        pointer(Input::Up, Device::Mouse, point);
        s().paint();
        const auto centered = a.transform_view().map({64, 48});
        const auto goal = center(a.canvas_view);
        require(std::hypot(centered.x - goal.x, centered.y - goal.y) < .001,
                "navigator ignored the displayed registration offset");
        a.return_preview();
        a.reset_view();
    }
    void compact_flipper() {
        stage = "compact track and reference flipper";
        a.load(example_cut());
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        a.preferences_.liquid.page_return = PageReturn::Sequential;
        a.keys = InputProfile::read({}, a.options);
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        s().paint();
        auto& project = a.project;
        auto& state = a.liquid.pages;
        const auto home = project.active_id();
        auto start = a.frame;
        auto& desk = a.panels.layout;
        auto time = ball(Panel::Timing), lamp = ball(Panel::LightTable);
        const auto main_timing = time;
        time = a.finish_timing_drag(time, {a.liquid.safe.w * .47f, a.liquid.safe.h * .20f}, false);
        layout();
        s().paint();
        auto id = state.handles.at(time);
        require(!a.panels.control(time, TimeStart) && desk.orbs[time].role == OrbRole::TrackPager,
                "moving the timeline off its edge did not make a single-track strip");
        auto strip = s().bounds(id);
        auto mid = center(strip);
        auto scrub = [&](float units) { return P{mid.x - units * (strip.w - 10) / 3, mid.y}; };
        require(s().hit(mid) == id, "pager center not reachable");
        pointer(Input::Down, Device::Touch, mid, 6);
        pointer(Input::Move, Device::Touch, scrub(1), 6);
        require(state.drag && project.active_id() != home, "slow drag did not reach another page");
        state.drag->began -= 2500ms;
        a.pager_tick(Clock::now() + 2s);
        pointer(Input::Up, Device::Touch, scrub(1), 6);
        require(!state.drag && project.active_id() == home, "waiting on a cel disabled the spring");
        layout();
        auto assert_latch = [&](Id tab, bool keep) {
            a.advance_switches(Clock::now() + 300ms);
            const auto segment = s().bounds(tab);
            const auto bounds = s().bounds(s().get(s().get(tab).parent).parent);
            const auto yellow = ui::Color::rgb(0xffce36);
            auto gold = [&](ui::Color c) { return c.r == yellow.r && c.g == yellow.g && c.b == yellow.b; };
            bool active = false, outlined = false;
            for (const auto& op : s().paint().draws) {
                if (gold(op.fill) && segment.contains(center(op.rect)))
                    active = true;
                if (gold(op.border) && op.stroke > 0 && op.rect.contains(center(bounds)))
                    outlined = true;
                require(!(op.stroke && op.rect.contains(center(bounds)) && op.rect.h >= bounds.h - 4 &&
                          op.rect.w >= bounds.w - 4 && bounds.contains(center(op.rect)) &&
                          std::abs(center(op.rect).y - center(bounds).y) < 1 && op.rect.w < bounds.w + 2),
                        "flipper drew a whole-panel outline");
            }
            require(active == keep, "selected flipper mode did not indicate keep on release");
            require(outlined == keep, "current cel did not indicate keep on release");
        };
        const auto selected_mode = center(s().bounds(14512));
        const auto other_mode = center(s().bounds(14513));
        pointer(Input::Down, Device::Touch, selected_mode, 36);
        pointer(Input::Move, Device::Touch, other_mode, 36);
        pointer(Input::Up, Device::Touch, selected_mode, 36);
        if (a.rebuild)
            layout();
        assert_latch(14512, false);
        click(14512);
        assert_latch(14512, true);
        pointer(Input::Down, Device::Touch, mid, 6);
        pointer(Input::Move, Device::Touch, scrub(1), 6);
        image("pager-keep");
        pointer(Input::Move, Device::Touch, scrub(2), 6);
        require(state.drag && a.frame == start + 2, "kept flipper stopped accepting new pages");
        state.drag->began -= 1600ms;
        const auto target = project.active_id();
        pointer(Input::Up, Device::Touch, scrub(2), 6);
        require(!state.drag && state.back.empty() && project.active_id() == target, "selected page sprang back");
        layout();
        click(14512);
        assert_latch(14512, false);
        a.seek(start);
        layout();
        s().paint();
        pointer(Input::Down, Device::Touch, mid, 7);
        pointer(Input::Move, Device::Touch, scrub(.27f), 7);
        require(project.active_id() == home && state.drag && std::abs(state.drag->offset + .27f) < .01f,
                "thumbnail strip did not follow partial drags");
        image("flipper-partial");
        pointer(Input::Move, Device::Touch, scrub(3), 7);
        require(project.active_id() != home && a.frame == start + 3 && state.drag, "scrub did not reach last drawing");
        auto far = project.active_id();
        pointer(Input::Move, Device::Touch, scrub(2), 7);
        const auto visited = project.active_id();
        require(a.frame == start + 2 && visited != far && visited != home, "drag reversal");
        s().paint();
        auto paper = a.paper;
        P first{paper.x + paper.w * .34f, paper.y + paper.h * .55f};
        require(s().hit(first) == Canvas, "flipper covered pen test");
        const auto original = count();
        pointer(Input::Down, Device::Pen, first, 88);
        pointer(Input::Move, Device::Pen, {first.x + 41, first.y + 24}, 88);
        require(a.gesture && state.drag && s().captured() == Canvas, "pen cancelled auxiliary finger hold");
        pointer(Input::Up, Device::Touch, scrub(2), 7);
        require(a.gesture && project.active_id() == visited, "spring switched drawings while the pen was down");
        pointer(Input::Up, Device::Pen, {first.x + 60, first.y + 15}, 88);
        require(count() == original + 1 && project.active_id() == visited, "drawing was not committed on the held cel");
        const auto now = Clock::now();
        a.pager_tick(now);
        require(a.frame == start + 1 && project.active_id() != far && project.active_id() != visited &&
                    state.back.size() == 1,
                "return followed a detour instead of the next page toward the origin");
        a.pager_tick(now + 1s);
        require(state.back.empty(), "extra bounce after returning to origin");
        require(project.active_id() == home && a.frame == start && !project.active().document->can_undo(),
                "spring did not restore origin and independent undo stack");
        a.activate(visited);
        require(project.active().document->can_undo(), "held cel lost undo");
        project.active().document->undo();
        require(count() == original, "wrong undo target");
        a.activate(home);
        layout();
        s().paint();
        a.register_neighbors();
        layout();
        s().paint();
        auto before = project.references();
        require(before.size() == 2, "missing neighbor pair");
        auto bulb = center(s().bounds(a.liquid.handles.at(lamp)));
        a.finish_timing_drag(time, bulb, false);
        layout();
        s().paint();
        require(desk.orbs.at(time).role == OrbRole::LightPager && desk.orbs.at(time).attached == lamp,
                "strip did not switch to a reference list on attachment");
        auto page = state.handles.at(time);
        auto line = s().bounds(page);
        auto at = center(line);
        const auto prev_table = a.preferences_.table;
        auto through = center(s().bounds(14515));
        require(!project.light_display().show_all, "new cuts should opt in to through paging");
        pointer(Input::Down, Device::Touch, through, 28);
        pointer(Input::Up, Device::Touch, through, 28);
        require(project.light_display().show_all, "through button on a light pager");
        // Independent table and canvas rotations. The second cel is also
        // mirrored and has different horizontal and vertical magnification.
        a.zoom = 1.12;
        a.pan = {12, -9};
        a.angle = -11;
        a.flip_x = true;
        a.position_paper(a.canvas_view);
        const auto owner_view = a.transform_view();
        a.preferences_.table.original = false;
        before.front().pose = {.64, .48, 320, -160};
        before.back().pose = {.72, -.54, -48, 315};
        before.back().flip_x = true;
        before.back().warp = {{1, 0, 0, 0, .85, 40.5, 0, 0, 1}};
        require(project.configure_references(before), "set the neighbors' registration");
        auto position = [&](double x, double y) {
            const auto& ref = project.active_id() == before.front().id ? before.front() : before.back();
            if (ref.flip_x)
                x = 960 - x;
            auto dest = owner_view.map(ref.pose.map(ref.warp.map({x, y})));
            return P{float(dest.x), float(dest.y)};
        };
        auto check_registration = [&] {
            wait_for_drawings();
            s().invalidate(Canvas);
            const auto frame = s().paint();
            const auto draw = std::ranges::find(frame.draws, a.assembled, &ui::Draw::image);
            require(a.assembled && draw != frame.draws.end(), "flipped sheet not painted");
            for (auto q : {P{300, 220}, P{480, 360}, P{550, 175}}) {
                const auto placed = position(q.x, q.y);
                const auto shown = draw->transform.map(
                    {draw->rect.x + q.x * draw->rect.w / 960, draw->rect.y + q.y * draw->rect.h / 540});
                require(std::hypot(placed.x - shown.x, placed.y - shown.y) < .001,
                        "the flipped cel lost its light-table rotation or position");
            }
        };
        a.keys.paging_enabled = true;
        a.dispatch_shortcut("STUDIO_TOGGLE_PAGING");
        a.dispatch_shortcut("STUDIO_DIGIT_2");
        require(project.active_id() == before.front().id && a.reference_targets().size() == 2,
                "F paging omitted original or registered neighbor");
        s().paint();
        check_registration();
        a.toggle_page_others();
        require(a.reference_targets().empty() && project.active_id() == before.front().id,
                "F single-sheet paging affected front drawing");
        check_registration();
        a.dispatch_shortcut("STUDIO_DIGIT_3");
        require(project.active_id() == before.back().id, "numeric paging skipped the second registration");
        check_registration();
        a.toggle_page_others();
        a.dispatch_shortcut("STUDIO_LIGHT_EXIT");
        require(project.active_id() == home && project.references() == before, "F did not restore original table");
        auto right = P{at.x - line.w * .23f, at.y};
        pointer(Input::Down, Device::Touch, at, 11);
        pointer(Input::Move, Device::Touch, right, 11);
        require(state.drag && project.active_id() != home, "light strip did not enter a reference");
        state.drag->began -= 1s;
        auto other = a.reference_targets();
        require(other.size() == 2 && std::ranges::find(other, home, &Reference::id) != other.end() &&
                    std::ranges::find(other, project.active_id(), &Reference::id) == other.end(),
                "through scrub active identity");
        auto held = project.active_id();
        // The touch and pen may arrive in one batch, before a repaint.
        const auto first_pt = position(430, 320);
        const auto last_pt = position(510, 345);
        const auto prior = count();
        const auto pen_options = a.options.pen;
        a.options.pen.sampling = a.options.pen.magnet = false;
        pointer(Input::Down, Device::Pen, first_pt, 24);
        require(a.gesture && a.guide_start && std::hypot(a.guide_start->x - 430, a.guide_start->y - 320) < .001,
                "first pen event used the previous sheet's coordinates");
        check_registration();
        // With smoothing off, Stylos starts the stored span at the first
        // distinct drag coordinate. The press was checked above.
        pointer(Input::Move, Device::Pen, position(432, 321), 24);
        pointer(Input::Move, Device::Pen, position(470, 332.5), 24);
        pointer(Input::Up, Device::Pen, last_pt, 24);
        a.options.pen = pen_options;
        const auto& data = project.active().document->data;
        const auto& layer = data.layers.at(data.current_layer);
        const auto paths = brush::drawing_strokes(layer, std::size_t(layer.current_plane));
        require(paths.size() == prior + 1 && !paths.back().spans.empty(), "one pen contact must add one line");
        const auto& ink = paths.back().spans;
        require(std::abs(ink.front().x0 - 432 * 16) <= 1 && std::abs(ink.front().y0 - 321 * 16) <= 1 &&
                    std::abs(ink.back().x1 - 510 * 16) <= 1 && std::abs(ink.back().y1 - 345 * 16) <= 1,
                "registered screen positions were recorded in the wrong drawing coordinates");
        require(project.drawing(held).document->can_undo() && s().captured() == page,
                "pen up cancelled the held light-table reference");
        pointer(Input::Up, Device::Touch, right, 11);
        a.preferences_.table = prev_table;
        require(project.active_id() == home && project.references() == before, "light-table spring lost registrations");
        require(a.transform_view() == owner_view && !project.active().document->can_undo(),
                "spring return changed the owner's view or ink");
        // Pick a previous neighbor from the timeline. It has a table of its
        // own, even though it still appears in the preceding flipper list.
        a.activate(held);
        project.reference(std::array{home}, ReferenceScope::Drawing);
        auto reversed = *project.reference_info(home, ReferenceScope::Drawing);
        reversed.pose = {1, 0, 56, -12};
        require(project.configure_reference(reversed), "configure reverse registration");
        layout();
        s().paint();
        const auto left = P{at.x + line.w * .23f, at.y};
        pointer(Input::Down, Device::Touch, at, 16);
        pointer(Input::Move, Device::Touch, left, 16);
        require(a.paging_source == held && project.active_id() == home,
                "the light pager reused a previous drawing's table");
        const auto landed = a.transform_view().map({200, 150});
        const auto expected = owner_view.map({256, 138});
        require(std::hypot(landed.x - expected.x, landed.y - expected.y) < .001, "stale reverse registration");
        pointer(Input::Up, Device::Touch, left, 16);
        a.dispatch_shortcut("STUDIO_LIGHT_EXIT");
        a.activate(home);
        layout();
        s().paint();
        click(14513);
        assert_latch(14513, true);
        pointer(Input::Down, Device::Touch, at, 13);
        pointer(Input::Move, Device::Touch, right, 13);
        require(state.drag && project.active_id() != home, "light-table drag did not reach a reference");
        state.drag->began -= 500ms;
        const auto reference = project.active_id();
        pointer(Input::Up, Device::Touch, right, 13);
        require(!a.paging_source && state.back.empty() && project.active_id() == reference,
                "reference did not become the working drawing");
        require(a.transform_view() == owner_view, "promoted cel retained a temporary light-table pose");
        layout();
        click(14513);
        assert_latch(14513, false);
        a.reset_view();
        a.activate(home);
        layout();
        s().paint();
        a.finish_timing_drag(time, {a.liquid.safe.w * .45f, a.liquid.safe.h * .43f}, true);
        layout();
        s().paint();
        require(desk.orbs.at(time).role == OrbRole::LightPager && !desk.orbs.at(time).attached,
                "detaching a flipper changed its content");
        click(14512);
        require(desk.orbs.at(time).role == OrbRole::TrackPager && a.liquid.handles.contains(main_timing),
                "mode switch did not select timeline or lost its parent orb");
        auto rect = s().bounds(state.handles.at(time));
        require(rect.h > rect.w, "pager orientation");
        auto rotate_strip = [&](ui::Rect box) {
            P flip{box.x + box.w - 57, box.y + 17};
            pointer(Input::Down, Device::Touch, flip, 33);
            pointer(Input::Up, Device::Touch, flip, 33);
            layout();
            s().paint();
            auto turned = s().bounds(state.handles.at(time));
            require((turned.w > turned.h) != (box.w > box.h) && center(turned) == center(box),
                    "orientation control moved or rotation shifted the center");
            return turned;
        };
        auto horizontal = rotate_strip(rect);
        auto handle = P{horizontal.x + 22, horizontal.y + 17};
        auto new_handle = P{handle.x + 30, handle.y + 37};
        pointer(Input::Down, Device::Pen, handle, 34);
        pointer(Input::Move, Device::Pen, new_handle, 34);
        require(state.drag && state.drag->axis == PageDrag::Move && a.project.active_id() == home,
                "grip movement turned a page");
        pointer(Input::Up, Device::Pen, new_handle, 34);
        layout();
        s().paint();
        auto moved = s().bounds(state.handles.at(time));
        require(std::abs(moved.x - horizontal.x - 30) < .01 && std::abs(moved.y - horizontal.y - 37) < .01,
                "dragged strip lost its position");
        rotate_strip(moved);
        const auto bg_prior = a.preferences_.liquid.show_background;
        a.open_pager_settings();
        layout();
        click(25209);
        click(25213);
        click(SettingsDiscard);
        require(a.preferences_.liquid.show_background == bg_prior, "cancel changed background mode");
        auto lanes = a.pager_lanes(false);
        require(!lanes->empty() && a.pager_lanes(false) == lanes, "rebuilding the scene rescanned the film");
        a.orb_action(lamp);
        layout();
        click(a.panels.control(lamp, 20423).value());
        s().paint();
        auto child = a.liquid.active;
        const auto orb_count = desk.orbs.size();
        require(!desk.orbs.at(lamp).open && state.handles.contains(child) &&
                    s().hit(center(s().bounds(a.liquid.handles.at(lamp)))) == a.liquid.handles.at(lamp),
                "opening the attached strip obscured the parent or its popup");
        auto child_bounds = s().bounds(state.handles.at(child));
        P collapse{child_bounds.x + child_bounds.w - 16, child_bounds.y + 14};
        pointer(Input::Down, Device::Touch, collapse, 73);
        pointer(Input::Up, Device::Touch, collapse, 73);
        layout();
        s().paint();
        require(!state.handles.contains(child) &&
                    s().hit(center(s().bounds(a.liquid.handles.at(lamp)))) == a.liquid.handles.at(lamp),
                "a collapsed strip left an extra timeline ball on its parent");
        a.orb_action(lamp);
        layout();
        click(a.panels.control(lamp, 20423).value());
        s().paint();
        require(desk.orbs.size() == orb_count && state.handles.contains(child), "reopening duplicated the strip");
        a.orb_action(lamp);
        layout();
        require(!state.handles.contains(child) && a.panels.control(lamp, 20423),
                "the strip blocked the light table controls");
        a.orb_action(lamp);
        layout();
        require(state.handles.contains(child), "closing the popup failed to restore its strip");
        auto sample = project.active();
        sample.bank = ScoreBank::Primary;
        for (auto [name, stage] :
             std::array<std::pair<const char*, FilmStage>, 7>{{{"A2r.jpg", FilmStage::Key},
                                                               {"A2R.dga", FilmStage::Key},
                                                               {"A10_sR.jpg", FilmStage::Supervisor},
                                                               {"B003z_r.cel", FilmStage::Supervisor},
                                                               {"A10_ssr.dga", FilmStage::Chief},
                                                               {"A2-XX-R.png", FilmStage::Chief},
                                                               {"Bup16a.dga", FilmStage::Key}}}) {
            sample.name = name;
            require(film_stage(sample, a.preferences_.liquid) == stage, "retake stage suffix");
        }
        auto suffixes = a.preferences_.liquid;
        suffixes.suffixes[2] = "ens,dir";
        sample.name = "A21_dir.tga";
        require(film_stage(sample, suffixes) == FilmStage::Direction, "final r inside a configured suffix");
        sample.name = "A21_dirR.tga";
        require(film_stage(sample, suffixes) == FilmStage::Direction, "custom direction suffix");
        a.set_compact(false);
        layout();
    }
    void flipper_targets() {
        stage = "floating film to an independent reference strip";
        a.load(cut());
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        layout();
        wait_for_drawings();
        s().paint();
        auto& desk = a.panels.layout;
        auto& pages = a.liquid.pages;
        const auto home = a.project.active_id();
        const auto lamp = ball(Panel::LightTable), time = ball(Panel::Timing);
        const auto free = a.liquid.free;
        auto spot = [&](float x, float y) { return P{free.x + x * free.w, free.y + y * free.h}; };
        const auto page = a.finish_timing_drag(time, spot(.44f, .32f), false);
        layout();
        s().paint();
        require(page != time && desk.orbs.at(page).role == OrbRole::TrackPager && a.liquid.handles.contains(time),
                "timeline lost its main orb");
        auto bounds = [&] { return s().bounds(pages.handles.at(page)); };
        auto grip = [&](P to, Id target) {
            auto box = bounds();
            P press{box.x + 22, box.y + 17};
            require(s().hit(press) == pages.handles.at(page), "flipper grip inaccessible");
            pointer(Input::Down, Device::Touch, press, 71);
            if (target) {
                // Exercise the avoidance animation between the grip and the
                // release, as with a slow finger drag on the tablet.
                auto now = Clock::now();
                for (int i = 1; i <= 20; ++i) {
                    const float t = float(i) / 20;
                    pointer(Input::Move, Device::Touch, {std::lerp(press.x, to.x, t), std::lerp(press.y, to.y, t)}, 71);
                    a.update_liquid(now + 45ms * i);
                }
            }
            pointer(Input::Move, Device::Touch, to, 71);
            require(pages.drag && pages.drag->axis == PageDrag::Move && pages.snap_target == target,
                    "snap cue did not match the drop");
            pointer(Input::Up, Device::Touch, to, 71);
            layout();
            s().paint();
            require(!pages.snap_target && !pages.drag && desk.orbs.at(page).attached == target,
                    "release left an obsolete target");
        };
        auto orb = [&](Id which) { return center(s().bounds(a.liquid.handles.at(which))); };
        auto near_lamp = orb(lamp);
        near_lamp.x += near_lamp.x > free.w * .5f ? -38 : 38;
        grip(near_lamp, lamp);
        require(desk.orbs.at(page).role == OrbRole::LightPager, "grip near lamp did not attach");
        grip(spot(.37f, .28f), 0);
        require(desk.orbs.at(page).role == OrbRole::LightPager, "detaching changed pager mode");
        a.place_orb(Panel::Filmstrip, spot(.12f, .83f));
        const auto film = a.liquid.active;
        desk.orbs.at(film).open = true;
        layout();
        s().paint();
        click(*a.panels.control(film, PanelOrientation));
        require(desk.panels.at(film).vertical &&
                    s().bounds(*a.panels.control(film, ThumbStart)).h >
                        s().bounds(*a.panels.control(film, ThumbStart)).w &&
                    a.project.active_id() == home,
                "compact floating filmstrip did not turn");
        click(*a.panels.control(film, PanelOrientation));
        layout();
        s().paint();
        const auto ref = a.project.drawings()[1].id;
        for (auto device : {Device::Touch, Device::Pen}) {
            const auto strip = a.panels.control(film, ThumbStart).value();
            const auto box = s().bounds(strip);
            const P from{box.x + 66 + 94 + 30, box.y + 22};
            auto to = device == Device::Touch ? center(bounds()) : center(s().bounds(14515));
            require(s().hit(from) == strip, "floating film strip inaccessible");
            pointer(Input::Down, device, from, 45);
            pointer(Input::Move, device, to, 45);
            require(a.film_drop && a.film_drop->target == App::FilmDrop::LocalLight && a.film_drop->view == page &&
                        a.film_drop->drawing == ref,
                    "floating film did not target the light flipper");
            if (device == Device::Touch)
                image("flipper-drop");
            pointer(Input::Up, device, to, 45);
            layout();
            wait_for_drawings();
            s().paint();
            auto local = a.project.references(ReferenceScope::Drawing);
            require(a.project.active_id() == home && local.size() == 1 && local.front().id == ref &&
                        !a.project.reference_info(ref, ReferenceScope::Shared) && !a.film_drop,
                    "drop duplicated or switched the artwork");
            if (device == Device::Touch)
                a.project.set_reference_opacity(ref, 27, ReferenceScope::Drawing);
            else
                require(local.front().opacity == 27, "repeated drop reset the reference opacity");
        }
        desk.orbs.at(film).open = false;
        layout();
        s().paint();
        grip(orb(time), time);
        require(desk.orbs.at(page).role == OrbRole::TrackPager, "could not snap back to timeline");
        grip(spot(.34f, .32f), 0);
        const auto n = desk.orbs.size();
        P close{bounds().x + bounds().w - 17, bounds().y + 15};
        pointer(Input::Down, Device::Pen, close, 81);
        pointer(Input::Up, Device::Pen, close, 81);
        layout();
        s().paint();
        require(!desk.orbs.contains(page) && !pages.handles.contains(page) && desk.orbs.size() + 1 == n &&
                    a.liquid.handles.contains(time) && a.liquid.handles.contains(lamp),
                "closing left an extra orb or removed its parent");
        a.set_compact(false);
        layout();
    }
    void flipper_exposures() {
        stage = "switch pager banks at the same held frame";
        CutSpec spec;
        spec.frames = 14;
        spec.drawings = 7;
        spec.hold = 2;
        spec.width = 340;
        spec.height = 240;
        auto cut = Project::create_cut(spec);
        a.preferences_.liquid.single_stage = false;
        const auto k2 = cut.add_drawing(ScoreBank::Primary, 0, 0, "2", true);
        const auto k6 = cut.add_drawing(ScoreBank::Primary, 0, 4, "6", true);
        set_exposure(*cut.sheet(), ScoreBank::Primary, 0, 10, {Mark::Blank, {}}, cut.encoding());
        const auto a4 = *cut.resolve(ScoreBank::Derived, 0, 7);
        cut.seek(ScoreBank::Derived, 0, 7);
        a.load(std::move(cut));
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        a.bank = ScoreBank::Derived;
        a.track = 0;
        a.seek(7);
        layout();
        wait_for_drawings();
        auto time = ball(Panel::Timing);
        time = a.finish_timing_drag(time, center(a.liquid.free), false);
        layout();
        s().paint();
        auto& state = a.liquid.pages;
        auto flick = [&](int direction) {
            auto box = s().bounds(state.handles.at(time));
            auto m = center(box);
            P dest{m.x, m.y + direction * (box.h - 65)};
            pointer(Input::Down, Device::Pen, m, 72);
            pointer(Input::Move, Device::Pen, {m.x, m.y + direction * 24.f}, 72);
            require(state.drag && state.drag->axis == PageDrag::Lane && std::abs(state.drag->across) > .1f,
                    "stage did not move under the pen");
            pointer(Input::Move, Device::Pen, dest, 72);
            pointer(Input::Up, Device::Pen, dest, 72);
            layout();
            wait_for_drawings();
            s().paint();
        };
        flick(1);
        require(a.bank == ScoreBank::Primary && a.frame == 7 && a.project.active_id() == k6 && !a.unbound,
                "animation number overrode original at the held frame");
        flick(-1);
        require(a.bank == ScoreBank::Derived && a.frame == 7 && a.project.active_id() == a4 && !a.unbound,
                "return from key did not restore exact animation exposure");
        a.seek(2);
        layout();
        wait_for_drawings();
        flick(1);
        require(a.frame == 2 && a.project.active_id() == k2, "first original exposure");
        flick(-1);
        a.seek(11);
        layout();
        wait_for_drawings();
        const auto a6 = a.project.active_id();
        flick(1);
        require(a.frame == 11 && a.project.active_id() == a6 && a.bank == ScoreBank::Derived,
                "blank corresponding cell picked unrelated same-numbered art");
        a.seek(7);
        layout();
        wait_for_drawings();
        auto once = center(s().bounds(14514));
        pointer(Input::Down, Device::Pen, once, 73);
        pointer(Input::Up, Device::Pen, once, 73);
        layout();
        require(a.preferences_.liquid.single_stage, "single-exposure switch");
        auto scope = a.exposure_scope(false);
        flick(1);
        require(a.bank == animation && a.frame == 7 && !a.unbound && a.project.active_id() == k6 &&
                    a.project.resolve(animation, 0, 7) == a4 && a.project.displayed(animation, 0, 6) == k6 &&
                    a.project.displayed(animation, 0, 8) != k6 && a.exposure_scope(false) != scope,
                "local key flip changed bank, ignored hold or reused previous exposure cache");
        image("keyframe-hold");
        auto turn = [&](int direction) {
            auto place = s().bounds(state.handles.at(time));
            auto spot = P{place.x + (direction < 0 ? 21.f : 63.f), place.y + place.h - 15};
            pointer(Input::Down, Device::Touch, spot, 99);
            pointer(Input::Up, Device::Touch, spot, 99);
            layout();
            wait_for_drawings();
        };
        turn(1);
        require(a.frame == 8 && a.project.active_id() == a.project.resolve(animation, 0, 8) && a.bank == animation,
                "single key choice leaked to the next animation");
        turn(-1);
        require(a.frame == 6 && a.project.active_id() == k6 && a.bank == animation, "returning to a chosen hold");
        flick(-1);
        require(!a.project.display_at(animation, 0, 7) && a.project.active_id() == a4, "return to animation");
        auto version = std::make_shared<const Bytes>(encode_cel(make_document(340, 240)));
        auto first = a.project.bind_image(a4, FilmStage::Chief, "A4-1.png", version);
        auto preferred = a.project.bind_image(a4, FilmStage::Chief, "A4-2.png", version);
        auto record = *a.project.film_version(preferred);
        record.primary = true;
        require(a.project.edit_version(record), "switch preferred revision");
        layout();
        flick(1);
        require(a.bank == animation && a.project.active_id() == record.image && a.version_owner() == a4 &&
                    !a.project.editable() && a.project.display_at(animation, 0, 7)->version == preferred,
                "flipper did not choose preferred chief artwork");
        image("chief-hold");
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        layout();
        auto rail = a.panels.layout.first(Panel::Timing);
        auto popup = a.panels.control(rail, 20608);
        require(popup && s().contains(*popup), "left-click film picker");
        click(*popup, Device::Mouse);
        require(s().popup() == *popup, "left click did not open the film picker");
        image("stage-picker");
        key(Key::Escape);
        a.switch_display(0, 7, {FilmStage::Chief, a.project.film_version(first)->image, first});
        require(a.project.active_id() == a.project.film_version(first)->image &&
                    a.project.main_version(a4, FilmStage::Chief)->id == preferred,
                "local alternate promoted itself");
        a.show_versions();
        layout();
        wait_for_drawings();
        auto panel = a.panels.target(Panel::Versions);
        auto control = [&](Id id) { return a.panels.control(panel, id).value(); };
        auto& edit = a.revisions.views[panel];
        require(edit.selected == first && edit.owner == a4, "panel follows alternate instead of authored owner");
        click(control(27826));
        click(control(27825));
        auto input = control(27821);
        s().set_text(input, "Iro");
        s().get(input).on_event(s(), input, ui::Event{Input::Change});
        click(control(27822));
        require(a.project.film_version(first)->name == "Iro" && a.project.film_version(first)->complete &&
                    !a.project.film_version(preferred)->complete,
                "version assignee or completion crossed over");
        image("versions-assigned");
        click(control(27804));
        require(!a.project.display_at(animation, 0, 7) && a.project.active_id() == a4, "reset local preview");
        a.preferences_.liquid.single_stage = false;
        a.set_compact(false);
        layout();
    }

    void local_tools() {
        stage = "select and export a copy from the installed CSP catalog";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(Project::create(180, 120, 200, 1, false));
        layout();
        wait_for_drawings();
        auto& shelf = a.brush_book;
        require(bool(shelf.installed), "CSP absent");
        a.select_tool(Tool::Brush);
        a.open_shelf();
        layout();
        const auto panel = a.panels.target(Panel::Subtools);
        auto button = a.panels.control(panel, 26706);
        require(bool(button), "local library button missing");
        click(*button, Device::Mouse);
        if (shelf.listing.valid())
            shelf.listing.wait();
        a.poll_brushes();
        layout();
        require(!shelf.choices.empty() && shelf.picker && s().contains(26770), "empty CSP catalog");
        image("catalog");
        auto import = [&](int input, int output) {
            auto it = std::ranges::find_if(shelf.choices,
                                           [&](const auto& e) { return e.input == input && e.output == output; });
            require(it != shelf.choices.end(), "catalog has no matching sub tool");
            if (!shelf.picker) {
                a.open_local_tools({});
                shelf.listing.wait();
                a.poll_brushes();
                layout();
                it = std::ranges::find_if(shelf.choices,
                                          [&](const auto& e) { return e.input == input && e.output == output; });
            }
            auto title = it->title;
            s().set_text(26770, title);
            auto search = s().get(26770).on_event;
            search(s(), 26770, {Input::Change});
            layout();
            require(!shelf.picker->chosen.empty(), "search returned no match");
            auto selected = shelf.picker->chosen;
            click(26774, Device::Mouse);
            require(shelf.importing.valid(), "local tool did not start import");
            shelf.importing.wait();
            a.poll_brushes();
            layout();
            auto* slot = a.keys.slot(selected);
            require(slot && slot->source, "source not preserved");
            auto exchange = a.exchange_subtool({slot->tool, slot->id, title});
            const auto file = tmp / ("catalog-" + std::to_string(output) + ".sut");
            write_file_atomic(file, brush::sut::encode(exchange, 200.));
            auto result = brush::sut::read_collection(file, false, 200.);
            if (output == 11)
                require(!result.brushes.empty() && result.brushes.at(0).title == title, "native pen round trip");
            else {
                StrokeOptions values;
                auto profile = InputProfile::decode(a.keys.encoded(a.options), values);
                const auto* read = profile.slot(selected);
                require(read && read->source && read->source->records == slot->source->records && read->defaults &&
                            result.tools.size() == 1 && result.tools.at(0).title == title,
                        "native region registration did not persist");
            }
        };
        import(11, 11);
        import(31, 51);
        std::cout << "Catalog import, profile reload and re-export passed (" << shelf.choices.size() << ")\n";
    }
    void tool_detail() {
        stage = "live advanced brush settings";
        a.set_compact(false);
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        for (const auto& preset : brush::builtins())
            a.keys.add_brush(preset, a.options);
        a.load(Project::create(340, 210, 144, 1, false));
        a.choose_tool(Tool::Ink, "ink-pen");
        StudioLayout desk;
        auto properties = desk.make(Panel::Properties);
        desk.dock.dock(properties, ui::DockLayout::document, ui::DockEdge::Left, .23f);
        a.choose_layout(std::move(desk));
        layout();
        wait_for_drawings();
        auto ctl = [&](Id view, Id local) {
            auto result = a.panels.control(view, local);
            if (!result)
                throw std::runtime_error("missing detail id " + std::to_string(local));
            return *result;
        };
        auto find = [&](Id view, std::string_view key, ui::Kind kind) {
            auto text = tr(key);
            for (auto [local, id] : a.panels.controls.at(view)) {
                const auto& item = s().get(id);
                if (item.kind == kind && (item.accessible_name == text || item.text == text))
                    return id;
            }
            return Id{};
        };
        auto change = [&](Id id, double value) {
            require(id != 0, "no property");
            s().set_value(id, value);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        click(ctl(properties, 25807), Device::Mouse);
        layout();
        auto detail = a.panels.target(Panel::ToolDetail);
        require(detail && detail != properties && !a.brush_editor && !s().modal() && a.panels.shown(properties) &&
                    a.panels.shown(detail),
                "wrench replaced properties");
        const auto choose = [&](std::string key) {
            if (auto id = find(detail, key, ui::Kind::Button)) {
                auto fn = s().get(id).on_event;
                fn(s(), id, {Input::Action});
                layout();
                return;
            }
            auto id = ctl(detail, 26803);
            const auto& items = s().get(id).items;
            auto it = std::ranges::find(items, tr(key));
            if (it == items.end())
                throw std::runtime_error("no section " + key);
            change(id, it - items.begin());
        };
        auto value = [&](std::string key, double n) {
            auto id = find(detail, key, ui::Kind::Slider);
            if (!id)
                id = find(detail, key, ui::Kind::Dropdown);
            if (!id)
                throw std::runtime_error("no detail property " + key);
            change(id, n);
        };
        const auto base = a.options.ink_style;
        choose("detail.dualShape");
        value("brush.dual", 1);
        value("brush.second_size", 16.5);
        value("brush.aa", 3);
        require(a.options.ink_style->dual_enabled && a.options.ink_style->dual &&
                    std::abs(a.options.ink_style->dual->size - 16.5) < .001 && a.options.ink_style->dual->aa == 3,
                "not editing secondary nib");
        choose("detail.dualTip");
        value("brush.thickness", 61.);
        value("brush.angle", -41);
        choose("detail.dualSpray");
        value("brush.spray", 1);
        value("brush.particle", 3.5);
        value("brush.count", 8);
        choose("detail.dualStroke");
        value("brush.spacing", 0);
        value("brush.interval", 35);
        choose("detail.dualTexture");
        value("brush.texture", 1);
        value("brush.texture_strength", 52);
        choose("detail.dualDynamics");
        value("brush.driver", 0);
        value("brush.input", 0);
        value("brush.enabled", 1);
        value("brush.floor", 17.);
        require(!find(detail, "brush.tilt_max", ui::Kind::Slider), "pressure exposed the tilt limit");
        value("brush.input", 1);
        value("brush.enabled", 1);
        value("brush.floor", 100.);
        value("brush.tilt_max", 400.);
        choose("brush.dynamics");
        value("brush.input", 1);
        value("brush.enabled", 1);
        value("brush.tilt_max", 175.);
        const auto& size = a.options.ink_style->control(brush::Channel::Size);
        require(size.tilt_max == 1.75 && size.tilt.value(0) > size.tilt.value(1) &&
                    a.options.ink_style->dual->control(brush::Channel::Size).tilt_max == 4.,
                "tilt size limit affected the other nib or grew with an upright pen");
        image("tilt-dynamics");
        value("brush.input", 0);
        const auto child = a.options.ink_style->dual;
        require(child->thickness == .61 && child->angle == -41 && child->spray && child->particles == 8 &&
                    child->particle_size == 3.5 && child->spacing == 0 && child->interval == .35 && child->paper &&
                    child->texture_strength == .52 && child->control(brush::Channel::Size).minimum == .17 &&
                    a.options.ink_style->angle == base->angle && a.options.ink_style->paper == base->paper &&
                    a.options.ink_style->thickness == base->thickness && !base->dual_enabled,
                "second brush edits lost or changed the main brush");
        choose("detail.dualShape");
        value("brush.dual", 0);
        value("brush.dual", 1);
        require(a.options.ink_style->dual == child, "re-enabling dual reset secondary");
        choose("shelf.correction");
        value("brush.stabilization", 13);
        auto quick = find(properties, "brush.stabilization", ui::Kind::Slider);
        require(quick && s().get(quick).value == 13 && a.options.ink_style->stabilization == 13,
                "detail did not update quick properties");
        change(quick, 7);
        require(a.options.ink_style->stabilization == 7 && a.options.ink_style->dual == child &&
                    s().get(find(detail, "brush.stabilization", ui::Kind::Slider)).value == 7,
                "quick properties used stale material");
        for (int i = 0; i < 4; ++i) {
            s().invalidate();
            (void)s().paint();
            a.poll_shelf_samples();
            if (a.sampling.valid())
                a.sampling.wait();
        }
        image("detail-brush");
        // The two actions live on the detail window and take a snapshot of
        // the whole configuration, including the independently edited nib.
        click(ctl(detail, 26815), Device::Mouse);
        layout();
        value("brush.stabilization", 22);
        require(a.options.ink_style->stabilization == 22, "editing after registration failed");
        click(ctl(detail, 26814), Device::Mouse);
        layout();
        require(a.options.ink_style->stabilization == 7 && a.options.ink_style->dual == child,
                "tool detail reset lost its registration");
        auto readDefault = [&] {
            StrokeOptions live;
            auto profile = InputProfile::decode(a.keys.encoded(a.options), live);
            for (auto& v : a.brush_book.edited)
                profile.add_brush(v, live);
            auto* item = profile.slot("ink-pen");
            require(item && item->defaults && item->initial_style && item->initial_style->dual &&
                        item->initial_style->stabilization == 7,
                    "registered style disappeared after profile reload");
        };
        readDefault();
        choose("detail.dualTexture");
        image("detail-secondary");
        const auto original = a.keys.slot("ink-pen")->options.ink_style;
        a.choose_tool(Tool::Figure, "studio/figures/box");
        layout();
        choose("brush.tip");
        value("brush.thickness", 37.);
        choose("brush.size");
        value("brush.size", 12.5);
        const auto* boxpen = a.keys.slot("studio/figures/box");
        require(boxpen && boxpen->options.process.outline && boxpen->options.process.outline->thickness == .37 &&
                    boxpen->options.process.outline->size == 12.5 &&
                    a.keys.slot("ink-pen")->options.ink_style == original,
                "editing the figure pen modified an unrelated brush");
        click(ctl(detail, 26815), Device::Mouse);
        layout();
        value("brush.size", 20.5);
        StrokeOptions temp;
        auto profile = InputProfile::decode(a.keys.encoded(a.options), temp);
        auto saved = profile.slot("studio/figures/box");
        require(saved && saved->options.process.outline && saved->options.process.outline->size == 20.5 &&
                    saved->defaults && saved->defaults->options.process.outline &&
                    saved->defaults->options.process.outline->size == 12.5,
                "active / registered contour style collapsed");
        auto box_export = a.exchange_subtool({Tool::Figure, "studio/figures/box", "STAR Shape"});
        Temporary figureDir;
        auto filename = figureDir.path / "contour.sut";
        write_file_atomic(filename, brush::sut::encode(box_export, 144.));
        auto shape = brush::sut::read_collection(filename, false, 144.);
        require(shape.brushes.empty() && shape.tools.size() == 1 && shape.tools.front().settings.outline &&
                    shape.tools.front().settings.outline->size == 20.5 &&
                    shape.tools.front().settings.outline->thickness == .37 && shape.tools.front().initial &&
                    shape.tools.front().initial->settings.outline &&
                    shape.tools.front().initial->settings.outline->size == 12.5,
                "shape nib lost or exported as a drawing pen");
        choose("detail.group.shape");
        image("detail-figure");
        a.choose_tool(Tool::FillRegion, "studio/fillRegion/silhouette");
        layout();
        require(!a.panels.control(detail, 26808) && a.panels.control(detail, 25542),
                "detail panel failed to follow tool");
        choose("shelf.closed");
        image("detail-fill");
        change(ctl(detail, 25544), 17);
        auto apply_action = [&](ui::Id id) {
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Action});
            layout();
        };
        apply_action(ctl(detail, 25543));
        auto* closed = a.keys.slot("studio/fillRegion/silhouette");
        require(!s().get(ctl(detail, 25544)).enabled && closed->options.process.grow == 0 &&
                    closed->options.process.dormant_grow == 17,
                "disabling area scaling discarded the amount");
        change(ctl(detail, 25547), 20.7);
        auto fill = a.exchange_subtool({Tool::FillRegion, "studio/fillRegion/silhouette", "STAR Test Fill"});
        Temporary exportDir;
        auto path = exportDir.path / "detail-fill.sut";
        write_file_atomic(path, brush::sut::encode(fill, 144.));
        auto decoded = brush::sut::read_collection(path, false, 144.);
        require(decoded.tools.size() == 1 && decoded.tools.front().title == "STAR Test Fill" &&
                    decoded.tools.front().settings.closed == ClosedTarget::Silhouette &&
                    decoded.tools.front().settings.dormant_grow == 17 &&
                    std::abs(decoded.tools.front().settings.margin_percent() - 20.7) < 1.e-6,
                "detail export lost the active fill");
        apply_action(ctl(detail, 25543));
        require(a.keys.slot("studio/fillRegion/silhouette")->options.process.grow == 17 &&
                    s().get(ctl(detail, 25544)).enabled,
                "re-enabled area scaling did not restore its amount");
        a.choose_tool(Tool::SelectRegion, "studio/selectRegion/lasso");
        layout();
        require(a.panels.control(detail, 25483) && a.panels.control(properties, 25483), "lasso combination UI missing");
        a.set_compact(true);
        layout();
        a.open_shelf(true);
        layout();
        auto panel = a.liquid.active;
        require(a.panels.layout.panels.at(panel).kind == Panel::ToolDetail && a.panels.shown(panel) && !s().modal(),
                "compact detail did not open separately");
        image("detail-compact");
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        layout();
        std::cout << "Live brush + independent panels OK" << std::endl;
    }
    void shelf_tools() {
        stage = "independent subtool panels and shared satellite order";
        const auto prior = a.preferences_.liquid;
        const auto bindings = a.keys;
        auto old_options = a.options;
        a.set_compact(false);
        a.mode_change(Mode::Stylos);
        a.load(Project::create(420, 240, 144, 1, false));
        a.keys = InputProfile::read({}, a.options);
        for (auto preset : brush::builtins())
            a.keys.add_brush(preset, a.options);
        a.preferences_.liquid = LiquidSettings{};
        StudioLayout desk;
        const auto right = desk.make(Panel::Properties), source = desk.make(Panel::Subtools),
                   pen = desk.make(Panel::Subtools), toolbar = desk.make(Panel::Tools);
        auto doc = ui::DockLayout::document;
        desk.dock.dock(right, doc, ui::DockEdge::Right, .26f);
        desk.dock.dock(source, doc, ui::DockEdge::Left, .256f);
        desk.dock.dock(pen, doc, ui::DockEdge::Left, .35f);
        desk.dock.dock(toolbar, doc, ui::DockEdge::Left, .1f);
        desk.panels.at(source).toolbox = orb_group(Tool::FillRegion).tag;
        desk.panels.at(pen).toolbox = orb_group(Tool::Pen).tag;
        a.choose_layout(std::move(desk));
        const auto key = std::string("studio/fillRegion/closed");
        auto shortcut = std::ranges::find(a.keys.tools, key, &Binding::subtool);
        require(shortcut != a.keys.tools.end(), "no preset shortcut");
        shortcut->key = native_key(Key('B'));
        a.choose_tool(Tool::FillRegion, key);
        layout();
        wait_for_drawings();
        s().paint();
        auto ctl = [&](Id view, Id id) {
            auto found = a.panels.control(view, id);
            if (!found)
                throw std::runtime_error("missing shelf control " + std::to_string(id));
            return *found;
        };
        auto at = [&](Id view, const std::string& slot) {
            auto group = a.shelf_family(a.panels.layout.panels.at(view));
            auto entries = a.orb_choices(group, true);
            auto it = std::ranges::find(entries, slot, &OrbTool::slot);
            if (it == entries.end())
                throw std::runtime_error("missing member " + slot + " in " + group.tag);
            for (auto& [widget, hit] : a.shelf_targets)
                if (hit.gap == std::size_t(it - entries.begin()) && s().get(widget).parent == ctl(view, 26700))
                    return widget;
            throw std::runtime_error("no palette row for " + slot);
        };
        auto move = [&](Id from, Id dest, unsigned mods) {
            auto start = center(s().bounds(from)), end = center(s().bounds(dest));
            require(s().hit(start) == from && s().hit(end) == dest, "cannot hit toolbox item");
            for (auto t : {Input::Down, Input::Move, Input::Up}) {
                ui::Event e{t, Device::Pen, 9};
                e.button = 1;
                e.position = t == Input::Down ? start : end;
                e.modifiers = mods;
                s().dispatch(e);
            }
            layout();
            s().paint();
        };
        const auto count = a.keys.subtools.size();
        const auto toolBefore = s().bounds(ctl(toolbar, ToolStart + unsigned(Tool::Bucket)));
        const auto rest = ctl(toolbar, ToolStart + unsigned(Tool::Pen));
        move(at(source, key), rest, 0);
        require(a.keys.slot(key)->tool == Tool::FillRegion && a.keys.slot(key)->shelf() == Tool::Pen &&
                    a.keys.slot(key)->output()->output == Output::Enclose && a.keys.subtools.size() == count,
                "moving to Pen changed the recipe or created a second slot");
        auto left = a.orb_choices(orb_group(Tool::FillRegion), true);
        auto icons = a.orb_choices(orb_group(Tool::Pen));
        require(std::ranges::find(left, key, &OrbTool::slot) == left.end() &&
                    std::ranges::find(icons, key, &OrbTool::slot) != icons.end() &&
                    a.orb_member(orb_group(Tool::Pen)).slot == key,
                "ring differs from shelf");
        require(std::ranges::find(a.keys.tools, key, &Binding::subtool)->key == native_key(Key('B')),
                "moving a subtool broke its direct shortcut");
        auto alternate = at(source, a.orb_choices(orb_group(Tool::FillRegion), true).front().slot);
        move(at(pen, key), alternate, ui::Alt);
        auto copy = std::string(a.keys.current(Tool::FillRegion));
        require(copy != key && a.keys.subtools.size() == count + 1 && a.keys.slot(copy)->shelf() == Tool::FillRegion &&
                    a.keys.slot(key)->shelf() == Tool::Pen && a.keys.slot(copy)->options.process.input == Form::Lasso,
                "Option-drag did not copy the closed fill back to its own palette");
        a.keys.edit_slot(copy)->options.process.gap = 9;
        require(a.keys.slot(key)->options.process.gap != 9, "copy changed the original");
        click(at(pen, key));
        layout();
        require(a.keys.current(Tool::FillRegion) == key && a.options.tool == Tool::FillRegion,
                "cross-family choice switched to a pen instead of filling");
        require(!a.panels.control(right, 25510), "quick view still lists all processing types");
        click(ctl(right, 25807));
        layout();
        auto details = a.panels.target(Panel::ToolDetail);
        require(details && a.panels.shown(right) && a.panels.shown(details) && !a.panels.control(right, 25510) &&
                    a.panels.control(details, 25510) && a.panels.control(details, 26670),
                "wrench did not open a separate detail panel");
        auto change = [&](Id local, std::string name) {
            if (!a.panels.control(details, local)) {
                for (const auto& [key, actual] : a.panels.controls.at(details)) {
                    if (key >= 26830 && key < 26900 && s().get(actual).text == name) {
                        click(actual);
                        return;
                    }
                }
            }
            auto id = ctl(details, local);
            auto& widget = s().get(id);
            auto found = std::ranges::find(widget.items, name);
            if (found == widget.items.end())
                throw std::runtime_error("missing property section " + name);
            s().set_value(id, double(found - widget.items.begin()));
            auto choose = widget.on_event;
            choose(s(), id, {Input::Change});
            layout();
        };
        change(26803, tr("shelf.closed"));
        require(a.panels.control(details, 25542) && !a.panels.control(details, 25540),
                "closed area and reference categories are mixed");
        auto eye = std::ranges::find_if(a.panels.controls.at(details), [&](auto& kv) {
            return kv.first >= 26900 && kv.first < 27100 &&
                   s().get(kv.second).tip.find(tr("studioTools.target")) != std::string::npos;
        });
        require(eye != a.panels.controls.at(details).end(), "no visibility control for target colors");
        click(eye->second);
        layout();
        require(a.panels.control(details, 25542) && !a.panels.control(right, 25542),
                "eye should affect only the quick properties");
        a.panels.layout.close(details);
        layout();
        require(!a.panels.control(right, 25542) && a.panels.control(right, 25547),
                "hiding target also hid unrelated fields");
        click(at(source, copy));
        layout();
        require(a.panels.control(right, 25542).has_value(), "pinned properties leaked across copies");
        click(ctl(source, 26763));
        auto text = ctl(source, 26703);
        s().set_text(text, "Closed fill 2");
        auto change_name = s().get(text).on_event;
        change_name(s(), text, {Input::Change});
        click(ctl(source, 26704));
        layout();
        require(a.keys.slot(copy)->title == "Closed fill 2", "subtool was not renamed");
        auto tab = [&](const std::string& title) {
            for (Id local = 26720; local < 26760; ++local)
                if (auto id = a.panels.control(pen, local); id && s().get(*id).accessible_name == title)
                    return *id;
            throw std::runtime_error("missing toolbox tab " + title);
        };
        click(tab(tr("shelf.inkBrush")));
        require(a.options.tool == Tool::Ink && s().get(tab(tr("shelf.inkBrush"))).selected &&
                    s().get(at(pen, std::string(a.keys.current(Tool::Ink)))).selected,
                "ink tab did not select its own brush");
        auto deadline = Clock::now() + 10s;
        s().invalidate();
        (void)s().paint();
        do {
            a.poll_shelf_samples();
            if (a.sampling.valid())
                a.sampling.wait();
        } while (Clock::now() < deadline && (a.sampling.valid() || !a.sample_queue.empty()));
        require(!a.shelf_samples.empty() &&
                    std::ranges::any_of(a.shelf_samples, [](auto& v) { return bool(v.second.picture); }),
                "material sample did not become ready");
        image("subtools-quick");
        click(at(pen, "ink-mix"));
        click(tab(tr("shelf.pen")));
        click(tab(tr("shelf.inkBrush")));
        require(a.keys.current(Tool::Ink) == "ink-mix", "switching boxes lost the last selected material");
        click(ctl(pen, 26702));
        click(ctl(toolbar, ToolStart + unsigned(Tool::Bucket)));
        require(a.options.tool == Tool::Bucket && a.panels.layout.panels.at(pen).toolbox.empty() &&
                    a.shelf_family(a.panels.layout.panels.at(pen)).tag == orb_group(Tool::Bucket).tag &&
                    !a.panels.layout.panels.at(source).toolbox.empty(),
                "toolbar did not update the following panel independently of the pinned one");
        click(ctl(toolbar, ToolStart + unsigned(Tool::Pen)));
        require(a.options.tool == Tool::Ink && s().get(at(pen, "ink-mix")).selected, "lost last drawing tool");
        click(tab(tr("shelf.pencil")));
        require(a.options.tool == Tool::Pencil && s().get(tab(tr("shelf.pencil"))).selected &&
                    s().get(ctl(toolbar, ToolStart + unsigned(Tool::Pen))).selected,
                "pencil is not reachable from the drawing class");
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        require(s().get(tab(tr("shelf.inkBrush"))).selected && s().get(at(pen, "ink-pen")).selected,
                "direct tool selection did not update the material tab");
        a.keys.edit_slot("ink-pencil")->shelf_group = "Pens / Soft";
        a.choose_tool(Tool::Ink, "ink-pencil");
        layout();
        require(s().get(tab("Pens / Soft")).selected && s().get(at(pen, "ink-pencil")).selected,
                "custom toolbox name split or list not filtered");
        auto file = tmp / "shelf-settings.json";
        a.keys.save(file, a.options);
        StrokeOptions restored;
        auto profile = InputProfile::read(file, restored);
        require(profile.slot("ink-pencil")->shelf_group == "Pens / Soft" && profile.slot(key)->shelf() == Tool::Pen &&
                    !profile.slot(key)->quick.empty() && profile.slot(copy)->title == "Closed fill 2" &&
                    profile.slot(copy)->options.process.gap == 9,
                "tool shelf identity, parameters or pin did not survive reopening");
        stage = "whole toolbox drag, new toolbar class and independent box shortcut";
        const auto soft = toolbox_id(Tool::Ink, "Pens / Soft");
        auto bindings_before = a.keys.subtools.size();
        auto* soft_tip = a.keys.slot("ink-pencil")->options.ink_style.get();
        auto receiver = [&] {
            auto area = s().bounds(ctl(toolbar, ToolsBody));
            for (auto& [id, tag] : a.class_targets)
                if (tag.empty() && s().get(id).parent == ctl(toolbar, ToolsBody)) {
                    if (!area.contains(center(s().bounds(id)))) {
                        ui::Event ev{Input::Wheel, Device::Mouse};
                        ev.wheel.y = -55;
                        ev.position = center(area);
                        s().dispatch(ev);
                    }
                    return id;
                }
            throw std::runtime_error("no toolbar class drop slot");
        };
        auto drop = receiver();
        move(tab("Pens / Soft"), drop, ui::Alt);
        require(a.keys.custom_classes.size() == 1 && a.keys.box_parent.contains(soft) &&
                    a.keys.subtools.size() == bindings_before &&
                    a.keys.slot("ink-pencil")->options.ink_style.get() == soft_tip,
                "whole-box move cloned or replaced a brush");
        auto custom = a.keys.box_parent.at(soft);
        require(a.tool_family(Tool::Ink, "ink-pencil").tag == custom &&
                    a.shelf_family(a.panels.layout.panels.at(pen)).tag == custom &&
                    std::ranges::none_of(a.orb_choices(orb_group(Tool::Pen), true),
                                         [](auto& row) { return row.slot == "ink-pencil"; }),
                "moved toolbox stayed in its old class");
        image("custom-tool-class");
        {
            auto area = s().bounds(ctl(toolbar, ToolsBody));
            ui::Event ev{Input::Wheel, Device::Mouse};
            ev.wheel.y = 55;
            ev.position = center(area);
            s().dispatch(ev);
        }
        a.keys.tool_symbols[soft] = {Tool::Pencil, 0x55aabb};
        a.open_shortcuts();
        layout();
        click(26880, Device::Mouse);
        auto query = s().get(26881).on_event;
        s().set_text(26881, soft);
        query(s(), 26881, {Input::Change});
        click(26882, Device::Mouse);
        require(a.key_editor->match_count == 1, "box identifier is not unique");
        require(a.key_editor->expanded.contains(custom), "command search left a toolbox hidden in a new class");
        click(26883, Device::Mouse);
        click(909, Device::Mouse);
        const auto chord = ui::Control | ui::Alt | ui::Shift;
        ui::Event edit{Input::KeyDown, Device::Keyboard};
        edit.key = Key::F10;
        edit.modifiers = chord;
        s().dispatch(edit);
        layout();
        if (a.key_editor->replace)
            click(916, Device::Mouse);
        auto found = a.key_editor->profile.match_tools(Key::F10, chord);
        if (found.size() != 1 || found.front().name != soft)
            throw std::runtime_error(
                "expected shortcut for " + soft + " got " +
                (found.empty() ? a.key_editor->hint : found.front().name + ":" + found.front().subtool));
        click(919, Device::Mouse);
        layout();
        a.select_tool(Tool::Eraser);
        layout();
        this->key(Key::F10, chord);
        require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == "ink-pencil",
                "shortcut did not restore the chosen member of the box");
        move(ctl(pen, 26701), ctl(toolbar, ToolStart + unsigned(Tool::Bucket)), 0);
        require(a.keys.custom_classes.empty() &&
                    a.keys.parent_of(Tool::Ink, "Pens / Soft") == orb_group(Tool::Bucket).tag &&
                    a.keys.subtools.size() == bindings_before,
                "drop on existing toolbar class kept a copy");
        a.select_tool(Tool::Eraser);
        layout();
        this->key(Key::F10, chord);
        require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == "ink-pencil" &&
                    a.shelf_family(a.panels.layout.panels.at(pen)).tag == orb_group(Tool::Bucket).tag,
                "box shortcut did not follow a move to an existing class");
        a.keys.save(file, a.options);
        profile = InputProfile::read(file, restored);
        require(profile.box_parent == a.keys.box_parent && profile.tool_symbols.at(soft).background == 0x55aabb &&
                    profile.match_tools(Key::F10, chord).at(0).name == soft,
                "toolboxes did not reopen");
        move(tab("Pens / Soft"), ctl(toolbar, ToolStart + unsigned(Tool::Pen)), 0);
        require(a.keys.box_parent.empty(), "moving back did not remove the class override");
        stage = "subtool removal and restore";
        click(ctl(source, 26765));
        click(ctl(source, 26704));
        layout();
        require(!a.keys.slot(copy) && a.keys.slot(key), "delete also removed the source");
        auto first = a.orb_choices(orb_group(Tool::FillRegion), true).front().slot;
        click(at(source, first));
        layout();
        click(ctl(source, 26765));
        click(ctl(source, 26704));
        layout();
        a.keys.save(file, a.options);
        profile = InputProfile::read(file, restored);
        require(!profile.slot(first), "removed stock fill returned on launch");
        a.load(cut());
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        wait_for_drawings();
        const auto toolAfter = s().bounds(ctl(toolbar, ToolStart + unsigned(Tool::Bucket)));
        require(toolBefore.x == toolAfter.x && toolBefore.y == toolAfter.y,
                "fill tool changed position when switching to vector artwork");
        auto& box = orb_group(Tool::Mix);
        auto members = a.orb_choices(box, true);
        require(!members.empty(), "mix presets missing");
        for (auto& preset : members)
            a.shelf_drop(preset, orb_group(Tool::Pen), SIZE_MAX, false);
        require(a.orb_choices(box, true).empty(), "last moved subtool still appears in original box");
        a.rename_shelf_item({Tool::Mix, {}, {}}, "Fresh mix", true);
        auto added = a.orb_choices(box, true);
        require(added.size() == 1 && added.front().title == "Fresh mix" &&
                    a.keys.slot(added.front().slot)->target() == Tool::Mix,
                "new subtool appeared outside empty box");
        a.key_editor.reset();
        a.shortcuts_open = false;
        a.set_compact(true);
        a.choose_tool(Tool::Ink, "ink-pen");
        layout();
        a.open_shelf();
        layout();
        const auto floating = a.popup_view;
        require(floating && s().modal() == Dlg, "missing compact subtool popup");
        click(ctl(floating, 26720));
        require(a.popup_view == floating && a.panels.control(floating, 26706),
                "changing a toolbox closed the compact subtool popup");
        auto installed = std::exchange(a.brush_book.installed, {});
        click(ctl(floating, 26706));
        require(!a.popup_view && a.brush_book.picker && s().contains(26777) && s().get(26778).enabled,
                "compact library picker requires a previously installed catalog");
        click(26775);
        a.brush_book.installed = std::move(installed);
        a.set_compact(false);
        a.keys = bindings;
        a.options = old_options;
        a.preferences_.liquid = prior;
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void scroll_satellites() {
        stage = "slide to pick a brush, dwell to reveal adjacent choices";
        a.load(example_cut());
        const auto settings = a.preferences_.liquid;
        a.preferences_.liquid = LiquidSettings{};
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        a.keys = InputProfile::read({}, a.options);
        auto item = brush::builtins().front();
        for (int i = 0; i < 9; ++i) {
            item.id = "qa-brush-" + std::to_string(i);
            item.title = "Ink " + std::to_string(i);
            a.keys.add_brush(item, a.options);
        }
        a.choose_tool(Tool::Ink, "qa-brush-3");
        layout();
        wait_for_drawings();
        s().paint();
        const auto orb = ball(Panel::Tools);
        const auto choices = a.orb_choices(a.orb_family(orb));
        auto slots = a.liquid.satellites.at(orb);
        auto slot = slots.at(1);
        auto b = s().bounds(slot);
        auto at = center(b);
        auto& wheel = a.liquid.wheels.at(orb);
        require(choices.size() >= 9 && s().hit(at) == slot && !wheel.moving() && slots.size() < choices.size(),
                "missing brush ring");
        const auto original = wheel.shift;
        auto begin = a.keys.current(a.options.tool);
        pointer(Input::Down, Device::Pen, at, 30);
        auto next = center(s().bounds(slots.at(2)));
        pointer(Input::Move, Device::Pen, next, 30);
        require(wheel.moving() && wheel.shift == original && wheel.slot == 2 && a.keys.current(a.options.tool) == begin,
                "motion under the nib scrolled the ring or selected before release");
        const auto forward = std::size_t(original) + slots.size() < choices.size();
        auto last = forward ? slots.size() - 1 : 0u;
        next = center(s().bounds(slots.at(last)));
        pointer(Input::Move, Device::Pen, next, 30);
        const auto due = wheel.advance;
        require(wheel.slot == last && wheel.edge == (forward ? 1 : -1), "edge did not arm automatic advance");
        a.advance_satellites(due - 5ms);
        require(wheel.shift == original, "no edge dwell");
        a.advance_satellites(due + 1ms);
        a.advance_satellites(due + 61ms);
        require(wheel.shift != original && wheel.shift != wheel.target && wheel.slot == last,
                "automatic advance did not animate in place");
        image("orb-swipe");
        a.advance_satellites(due + 150ms);
        require(wheel.shift == wheel.target && wheel.target == original + (forward ? 1 : -1),
                "edge advance skipped an item or reversed direction");
        const auto chosen = choices.at(std::size_t(wheel.target) + last);
        pointer(Input::Up, Device::Pen, next, 30);
        layout();
        require(a.options.tool == chosen.tool && a.keys.current(chosen.tool) == chosen.slot,
                "release did not choose the brush under the pen");
        a.advance_satellites(Clock::now() + 1s);
        require(!a.liquid.wheels.at(orb).moving(), "ring did not settle");
        a.preferences_.liquid = settings;
        a.set_compact(false);
        layout();
    }
    void persistent_satellites() {
        stage = "persistent group satellites, custom order, corner resize and tool memory";
        a.load(example_cut());
        a.keys = InputProfile::read({}, a.options);
        a.choose_layout(StudioLayout::standard());
        a.set_compact(true);
        auto prior = a.preferences_.liquid;
        a.preferences_.liquid = LiquidSettings{};
        auto test_brush = brush::builtins().at(0);
        a.keys.add_brush(test_brush, a.options);
        a.choose_tool(Tool::Ink, test_brush.id);
        layout();
        wait_for_drawings();
        auto id = ball(Panel::Tools);
        require(!a.liquid.satellites[id].empty() && a.liquid.arcs.contains(id),
                "brush controls replaced first-level presets");
        a.orb_action(id);
        require(a.options.tool == Tool::Eraser, "tap did not choose eraser from a material brush");
        a.orb_action(id);
        require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == test_brush.id,
                "tap lost last material pen");
        a.pencil_tap();
        a.pencil_tap();
        require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == test_brush.id,
                "Pencil lost specific material");
        a.pin_orb(orb_group(Tool::Hand), {a.liquid.free.w * .935f, a.liquid.free.h * .4f});
        auto hand = a.liquid.active;
        a.pin_orb(orb_group(Tool::Width), {a.liquid.free.w * .93f, a.liquid.free.h * .69f});
        auto correction = a.liquid.active;
        layout();
        auto tap_member = [&](Id owner, std::size_t index) {
            auto satellite = a.liquid.satellites.at(owner).at(index);
            auto pos = center(s().bounds(satellite));
            require(s().hit(pos) == satellite, "orb child hidden by another widget");
            pointer(Input::Down, Device::Touch, pos);
            pointer(Input::Up, Device::Touch, pos);
            layout();
        };
        require(a.liquid.satellites.at(hand).size() == 3 && a.liquid.satellites.at(correction).size() >= 3,
                "view or correction actions missing");
        image("pinned-groups");
        tap_member(hand, 2);
        require(a.options.tool == Tool::Rotate && a.orb_family(id).tag == "pen",
                "hand group did not choose rotation or replaced the pen ball");
        a.orb_action(id);
        layout();
        require(a.options.tool == Tool::Ink && a.keys.current(Tool::Ink) == test_brush.id,
                "tap on the main brush from a pinned tool chose the eraser");
        const auto nodes = a.orb_choices(orb_group(Tool::Inspect));
        require(std::ranges::any_of(nodes, [](const auto& item) { return item.slot == "studio/node/add"; }) &&
                    std::ranges::any_of(nodes, [](const auto& item) { return item.slot == "studio/node/split"; }),
                "control point operations not accessible in compact mode");
        // The four core line corrections stay directly accessible.
        const auto& ring = a.liquid.satellites.at(correction);
        auto join = std::ranges::find_if(
            ring, [&](Id button) { return s().get(button).accessible_name == tool_name(Tool::Join); });
        require(join != ring.end(), "join missing from the correction ring");
        tap_member(correction, std::size_t(join - ring.begin()));
        require(a.options.tool == Tool::Join && a.orb_family(hand).tag == "hand", "pin followed the other tool");
        a.orb_action(hand);
        layout();
        require(a.options.tool == Tool::Rotate, "fixed group forgot its last subtool");
        auto first = a.liquid.satellites.at(hand).front(), last = a.liquid.satellites.at(hand).back();
        pointer(Input::Down, Device::Touch, center(s().bounds(first)));
        pointer(Input::Move, Device::Touch, center(s().bounds(last)));
        pointer(Input::Up, Device::Touch, center(s().bounds(last)));
        require(a.options.tool == Tool::Rotate, "satellite sweep did not select destination");
        a.liquid.settings = true;
        layout();
        click(14640);
        require(s().contains(14641), "orb ordering preferences hidden");
        auto order = [&](int slot) {
            s().set_value(14641, slot);
            auto handler = s().get(14641).on_event;
            handler(s(), 14641, {Input::Change});
            layout();
        };
        auto move_first = [&] {
            auto row = s().bounds(14642);
            auto at = P{row.x + 65, row.y + 21};
            require(s().get(s().hit(at)).parent == 14642, "missing reorder row");
            pointer(Input::Down, Device::Mouse, at);
            pointer(Input::Move, Device::Mouse, {at.x, at.y + 54});
            pointer(Input::Up, Device::Mouse, {at.x, at.y + 54});
            layout();
        };
        move_first();
        require(orb_groups(a.preferences_.liquid)[0]->tag == "eraser", "category order ignored");
        order(1);
        move_first();
        require(a.preferences_.liquid.tools[0] == tool_code(Tool::Eraser), "tap order coupled to groups");
        order(5);
        move_first();
        require(a.orb_choices(orb_group(Tool::Width), true).front().tool == Tool::Join,
                "group-local child order unavailable");
        image("orb-order");
        click(14610);
        auto saved = Layouts::read(a.opts.settings);
        require(saved.session && saved.session->orbs.at(hand).tool_group == "hand" &&
                    saved.session->orbs.at(correction).tool_group == "correct",
                "pinned groups lost on reload");
        auto restored = Preferences::read(a.opts.settings);
        require(restored.liquid.group_order == a.preferences_.liquid.group_order &&
                    restored.liquid.child_order == a.preferences_.liquid.child_order &&
                    restored.liquid.tools == a.preferences_.liquid.tools,
                "three orders were not persisted separately");
        a.preferences_.liquid = prior;
        a.select_tool(Tool::Pen);
        a.panels.layout.close(hand);
        a.panels.layout.close(correction);
        a.preferences_.liquid.reduce_motion = true;
        for (float sx : {-1.f, 1.f})
            for (float sy : {-1.f, 1.f}) {
                auto& placement = a.panels.layout.orbs.at(id);
                placement.relative = {sx > 0 ? 0.f : 1.f, sy > 0 ? 0.f : 1.f};
                placement.radius = 36;
                layout();
                auto& contour = a.liquid.poses.at(id).contour;
                auto cap = contour.circles.front();
                auto delta = (cap.radius - 3) / std::sqrt(2.f);
                P start{cap.center.x + sx * delta, cap.center.y + sy * delta};
                auto widget = a.liquid.handles.at(id);
                require(s().hit(start) == widget, "corner resizing edge not accessible");
                pointer(Input::Down, Device::Touch, start);
                require(a.liquid.contact && a.liquid.contact->resize, "edge starts translation");
                for (float travel : {19.f, 41.f, 23.f, 0.f}) {
                    P at{start.x + sx * travel, start.y + sy * travel};
                    pointer(Input::Move, Device::Touch, at);
                    auto wet = a.liquid.poses.at(id).contour.circles.front();
                    require(std::lround(wet.radius - distance_to(wet.center, at)) == 3,
                            "visible rim outran the finger");
                }
                pointer(Input::Up, Device::Touch, start);
                layout();
                require(std::lround(placement.radius) == 36, "corner resize accumulated an offset");
            }
        a.preferences_.liquid = prior;
        a.select_tool(Tool::Pen);
    }
    void display_controls() {
        stage = "raw canvas pixels, antialiasing and process memory";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(example_cut());
        layout();
        wait_for_drawings();
        auto id = a.project.active_id();
        auto before = a.project.key(id);
        auto smooth = a.cache.at(id).pixels;
        require(!smooth.empty(), "example canvas has no pixels");
        a.keys = InputProfile::read({}, a.options);
#ifdef __APPLE__
        constexpr unsigned chord = ui::Command | ui::Shift | ui::Alt;
#else
        constexpr unsigned chord = ui::Control | ui::Shift | ui::Alt;
#endif
        key(Key('Y'), chord);
        require(a.shortcuts_open && a.show_modifiers, "factory modifier shortcut");
        image("modifier-settings");
        click(907);
        key(Key('K'), chord);
        require(a.shortcuts_open && !a.show_modifiers, "shortcut editor collided with modifier editor");
        click(907);
        auto custom = a.keys;
        auto row = std::ranges::find(custom.menu, "STUDIO_MODIFIERS", &Binding::name);
        require(row != custom.menu.end(), "modifier shortcut cannot be edited");
        row->key = 0;
        auto profile = tmp / "manual-modifiers.json";
        custom.save(profile, a.options);
        auto copy = InputProfile::read(profile, a.options);
        require(copy.command(Key('Y'), chord) != "STUDIO_MODIFIERS", "explicitly removed modifier chord came back");
        a.active_modifiers = 0;
        a.modal_settings = true;
        layout();
        click(3695);
        auto select = [&](bool aa) {
            s().set_value(3696, aa ? 1 : 0);
            auto apply = s().get(3696).on_event;
            apply(s(), 3696, ui::Event{Input::Change});
            layout();
            wait_for_drawings();
        };
        select(false);
        auto raw = a.cache.at(id).pixels;
        require(!a.options.live_antialias && !a.preferences_.canvas_antialias && raw.size() == smooth.size() &&
                    raw != smooth,
                "AA control failed to refresh final drawing");
        const auto& doc = a.project.active().document->data;
        PreviewOptions recipe;
        recipe.drawing_vector_antialias = false;
        auto plain = PreviewScene(doc, nullptr, {}, recipe).render_layers({0, 0, doc.base.width(), doc.base.height()});
        require(plain.pixels() == raw && a.project.current(before), "raw preview differs from actual pixel lines");
        auto set_glass = [&](Id id, double value) {
            s().set_value(id, value);
            auto apply = s().get(id).on_event;
            apply(s(), id, {Input::Change});
        };
        set_glass(338, 3.3);
        set_glass(340, .115);
        set_glass(344, .25);
        set_glass(345, 13);
        set_glass(28854, .62);
        set_glass(28855, 2);
        require(s().glass().frost == 3.3f && s().glass().dispersion == .115f && s().glass().caustic == .25f &&
                    s().glass().bevel == 13.f && s().glass().tension == .62f && s().glass().wavelengths == 15,
                "display settings were not applied to the glass material");
        click(346);
        require(s().glass() == Preferences{}.glass && !a.preferences_.canvas_antialias,
                "glass reset also changed artwork display");
        set_glass(28855, 1);
        image("pixel-settings");
        click(341);
        require(!Preferences::read(a.opts.settings).canvas_antialias, "canvas display preference was not stored");
        require(Preferences::read(a.opts.settings).glass.wavelengths == 5, "daylight spectrum was not stored");
        a.modal_settings = true;
        layout();
        select(true);
        click(341);
        require(a.cache.at(id).pixels == smooth && a.project.current(before), "AA toggle changed stored ink");
        a.memory_tick = {};
        a.sample_memory();
        require(a.usage.application.value_or(0) > 0 && a.usage.total().value_or(0) >= *a.usage.application &&
                    s().get(MemoryUsage).text == a.memory_text(),
                "process memory is missing from status bar");
        std::cout << "Process memory " << a.memory_text() << " including " << a.usage.worker_count << " renderer(s)\n";
        click(MemoryUsage);
        auto task = a.panels.target(Panel::Tasks);
        require(a.panels.shown(task) && a.panels.control(task, 18412), "status did not open process details");
        image("memory-status");
        a.panels.layout.close(task);
        a.settings_page = 0;
        layout();
    }
    void sync_and_order() {
        stage = "apply vector art to a shadow boundary";
        a.set_compact(false);
        a.keys = InputProfile::read({}, a.options);
        a.mode_change(Mode::Stylos);
        auto desk = StudioLayout{};
        auto view = desk.make(Panel::Layers);
        desk.dock.dock(view, ui::DockLayout::document, ui::DockEdge::Right, .27f);
        a.choose_layout(std::move(desk));
        a.load(cut());
        a.preferences_.auto_shadow = true;
        a.select_tool(Tool::Pen);
        layout();
        wait_for_drawings();
        stroke(Device::Pen, .35f);
        auto id = a.project.active_id();
        auto& doc = *a.project.active().document;
        auto& d = doc.data;
        require(!a.shadows.busy() && d.layers.size() == 1, "plain ink added a shadow layer");
        click(a.panels.control(view, 15724).value(), Device::Mouse);
        wait_shadows();
        auto edge = [&]() -> const Raster& { return *d.layers.at(0).planes.at(1).raster; };
        require(d.layers.size() == 2 && d.layers[0].family == 0x10040000 &&
                    d.layers[0].planes[1].family == 0x11410001 && !edge().tiles.empty(),
                "manual action did not generate visible line art");
        auto one = edge();
        auto original = d.layers[1].specific;
        auto tint = Pixel::rgba8(235, 98, 118);
        d.layers[0].planes[0].raster->set_pixel(8, 9, tint);
        d.layers[0].planes[0].pixels_changed = true;
        a.project.select_plane(1, d.layers[1].current_plane);
        a.select_tool(Tool::Pen);
        layout();
        stroke(Device::Pen, .48f);
        require(a.shadows.contains(id), "vector stroke did not enqueue an automatic boundary");
        a.poll_shadows(a);
        const auto second = d.layers[1].specific;
        stroke(Device::Pen, .60f);
        wait_shadows();
        require(!edge().same_pixels(one) && d.layers[0].planes[0].raster->pixel(8, 9) == tint,
                "background update lost paint or did not follow vectors");
        auto compare = [&] {
            auto expected = d;
            ShadowLayerOptions opt;
            opt.visible_vectors_only = true;
            create_shadow_layer(expected, opt);
            require(edge().same_pixels(*expected.layers[0].planes[1].raster), "stale boundary replaced current ink");
        };
        compare();
        require(a.command(RETAS_UNDO) == RETAS_OK && d.layers[1].specific == second,
                "automatic boundary inserted a separate undo step");
        wait_shadows();
        compare();
        require(a.command(RETAS_UNDO) == RETAS_OK && d.layers[1].specific == original, "second stroke undo");
        wait_shadows();
        compare();
        require(a.command(RETAS_REDO) == RETAS_OK && d.layers[1].specific == second, "shadow redo changed vectors");
        wait_shadows();
        compare();
        auto final = tmp / "shadow-save.dga";
        stroke(Device::Pen, .73f);
        a.queue_save(id, final);
        require(!fs::exists(final) && a.shadows.saves.contains(id), "save passed pending auto-update");
        wait_shadows();
        while (!a.saving.empty()) {
            a.saving.begin()->second.job.wait();
            a.finish_saves();
        }
        auto saved = decode_cel(read_file(final));
        require(edge().same_pixels(*saved.layers.at(0).planes.at(1).raster) &&
                    saved.layers.at(0).planes.at(0).raster->pixel(8, 9) == tint,
                "DGA save did not contain both boundary and authored back paint");
        click(a.panels.control(view, 15725).value(), Device::Mouse);
        require(!a.preferences_.auto_shadow, "auto toggle ignored");
        auto still = edge();
        stroke(Device::Pen, .24f);
        require(!a.shadows.busy() && edge().same_pixels(still), "disabled boundary mode ran anyway");
        a.menu_action("SHADOW_CREATE");
        wait_shadows();
        require(!edge().same_pixels(still), "explicit refresh disabled with automatic mode");
        compare();
        stage = "layer and plane drag handles";
        image("shadow-layers");
        const auto identity = d.layers.at(1).common.runtime_identity;
        const auto active = d.active_plane()->common.runtime_identity;
        auto drag = [&](const ui::Rect& from, const ui::Rect& to, Device device) {
            P start{from.x + from.w - 12, from.y + from.h * .5f}, end{to.x + to.w - 12, to.y + 2};
            require(s().hit(start) != 0 && s().hit(end) != 0, "drag controls not hit-testable");
            pointer(Input::Down, device, start);
            pointer(Input::Move, device, end);
            pointer(Input::Up, device, end);
            layout();
            wait_for_drawings();
        };
        auto layer_rows = [&] {
            std::vector<ui::Rect> owners, planes;
            const auto port = a.panels.control(view, 27201).value();
            for (auto& [_, real] : a.panels.controls.at(view)) {
                const auto& cell = s().get(real);
                if (cell.parent != port || cell.kind != ui::Kind::Button)
                    continue;
                if (cell.tip == tr("layers.drag_owner"))
                    owners.push_back(s().bounds(real));
                else if (cell.accessible_name.starts_with("1."))
                    planes.push_back(s().bounds(real));
            }
            return std::pair{owners, planes};
        };
        auto owners = layer_rows().first;
        require(owners.size() == 2, "layer grips missing");
        drag(owners[1], owners[0], Device::Touch);
        require(d.layers[0].common.runtime_identity == identity && d.active_plane()->common.runtime_identity == active,
                "touch layer drag changed the selected content");
        auto children = layer_rows().second;
        require(children.size() >= 3, "line planes not visible");
        const auto n = d.layers[0].planes.size();
        auto third = d.layers[0].planes[n - 3].common.runtime_identity;
        const auto second_name = std::string("1.") + std::to_string(n - 1) + " ";
        const auto second_pos = center(children[1]);
        require(s().get(s().hit(second_pos)).accessible_name.starts_with(second_name),
                "layer panel does not put the frontmost plane first");
        const auto selected_plane = d.layers[0].current_plane;
        pointer(Input::Down, Device::Pen, second_pos);
        pointer(Input::Move, Device::Pen, {second_pos.x + 8, second_pos.y + 2});
        pointer(Input::Up, Device::Pen, {second_pos.x + 8, second_pos.y + 2});
        require(d.layers[0].current_plane == int(n - 2) && d.layers[0].planes[n - 3].common.runtime_identity == third,
                "a small pen wobble swallowed a plane click or started a reorder");
        a.project.select_plane(0, selected_plane);
        layout();
        drag(children[2], children[1], Device::Pen);
        require(d.layers[0].planes[n - 2].common.runtime_identity == third &&
                    d.active_plane()->common.runtime_identity == active,
                "pen reorder failed");
        require(a.command(RETAS_UNDO) == RETAS_OK && d.layers[0].planes[n - 3].common.runtime_identity == third,
                "plane reorder did not undo separately");
        require(a.command(RETAS_UNDO) == RETAS_OK && d.layers[1].common.runtime_identity == identity,
                "layer reorder undo");
        a.preferences_.auto_shadow = true;
    }
    void await_transform() {
        const auto start = Clock::now();
        while (!a.transform_jobs.empty()) {
            a.poll_transform();
            if (Clock::now() - start > std::chrono::seconds(20))
                throw std::runtime_error("transform worker timeout");
            std::this_thread::yield();
        }
        layout();
        wait_for_drawings();
    }
    void choose_delivery_tracks() {
        stage = "delivery chooser, same-name pairs, and independent banks";
        auto p = cut();
        auto& sheet = *p.sheet();
        require(sheet.rename_layer(2, ascii("Bup")) && sheet.rename_layer(3, ascii("B_go")), "rename fixture tracks");
        p.add_drawing(animation, 1, 0, "3", true);
        p.add_drawing(keybank, 1, 0, "1", true);
        p.add_drawing(animation, 2, 2, "1", true);
        p.add_drawing(animation, 3, 0, "1", true);
        p.seek(animation, 0, 0);
        a.load(std::move(p));
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        layout();
        wait_for_drawings();
        auto original = a.project.key(a.project.active_id());
        const auto timing = a.project.sheet()->data();
        a.menu_action("STUDIO_EXPORT_CUT");
        layout();
        require(a.cut.page == CutPage::Export &&
                    a.cut.films.totals(nullptr) == std::pair<std::size_t, std::size_t>{5, 8},
                "export menu lost film rows");
        s().set_value(24821, 1);
        auto format = s().get(24821).on_event;
        format(s(), 24821, {Input::Change});
        layout();
        click(24824);
        click(24835);
        require(a.cut.films.draft == FilmSelection{{animation, "A"}},
                "current film selection picked more than its bank");
        click(24836);
        require(!s().get(24846).enabled, "empty export remained available");
        click(27009);
        require(a.cut.films.draft == FilmSelection{{keybank, "B"}, {animation, "B"}},
                "pair also selected another name or only one bank");
        click(27009);
        click(27006);
        click(27017);
        const FilmSelection expected{{keybank, "B"}, {animation, "Bup"}};
        require(a.cut.films.draft == expected, "separate primary and derived checkboxes not independent");
        image("export-tracks");
        click(24846);
        click(24824);
        click(24834);
        click(24845);
        require(a.cut.films.selection == expected && a.cut.films.format == 1,
                "cancel or editing a draft lost the selection");
        a.cut.fields[0] = "Selected";
        layout();
        image("export-scope");
        a.cut.parent = tmp;
        layout();
        click(15904);
        require(a.cut.job.valid(), "filtered publication did not start");
        a.cut.job.wait();
        a.finish_publish();
        layout();
        require(a.cut.page == CutPage::Complete && a.project.current(original) && a.project.sheet()->data() == timing &&
                    !a.project.working_cut() && !a.project.packed(),
                "export moved the source or changed its cursor");
        const auto file = tmp / "Selected.star";
        auto exported = Project::open(file);
        require(exported.drawings().size() == 2 && exported.resolve(animation, 2, 2) &&
                    exported.resolve(keybank, 1, 0) && !exported.resolve(animation, 1, 0) &&
                    exported.sheet()->data() == timing,
                "export did not match choices");
        click(15904);
        a.cut_page(CutPage::Save);
        layout();
        click(24824);
        click(24835);
        click(24846);
        require(a.cut.films.selection == FilmSelection{{animation, "A"}}, "Save As did not allow selected tracks");
        click(24823);
        require(!a.cut.films.selection, "could not return to whole-project saving");
        click(15902);
        a.load(std::move(exported));
        layout();
        wait_for_drawings();
        require(!a.project.blank() && !a.candidate && a.project.active().bank == keybank &&
                    a.project.active().track == "B",
                "a partial delivery opened on an omitted track");
    }
    void automatic_originals() {
        stage = "automatic key drawing opacity across cels, settings and recovery";
        const auto old = a.preferences_.table;
        auto fixture = cut();
        const auto k1 = fixture.add_drawing(keybank, 0, 0, "11", true);
        const auto k2 = fixture.add_drawing(keybank, 0, 3, "12", true);
        const auto k3 = fixture.add_drawing(keybank, 0, 6, "13", true);
        fixture.seek(animation, 0, 0);
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(std::move(fixture));
        a.bank = animation;
        a.track = 0;
        a.seek(0);
        layout();
        wait_for_drawings();
        auto apply = [&](bool automatic, unsigned percent) {
            a.open_light_settings();
            layout();
            if (a.light_editor->options.automatic != automatic)
                click(20521);
            if (automatic) {
                s().set_text(20511, std::to_string(percent));
                auto change = s().get(20511).on_event;
                change(s(), 20511, {Input::Change});
            }
            click(20532);
            require(!a.light_editor && a.preferences_.table.automatic == automatic &&
                        (!automatic || a.preferences_.table.initial == percent),
                    "light-table settings were not applied");
        };
        apply(true, 37);
        constexpr auto local = ReferenceScope::Drawing;
        const auto manual = a.project.drawings()[3].id;
        a.add_reference(manual, local);
        a.project.set_reference_opacity(manual, 68, local);
        a.project.table_opacity(50);
        a.show_original(true);
        layout();
        a.update_previews();
        wait_for_drawings();
        auto first = a.project.reference_info(k1, local);
        require(first && first->tracked && first->opacity == 37 &&
                    a.project.reference_info(manual, local)->opacity == 68,
                "initial follow overwrote manual opacity or ignored 37%");
        auto render = a.references();
        auto key = std::ranges::find_if(render, [&](const auto& layer) { return layer.owner.id == k1; });
        // The same rtMulDiv as an ordinary light row rounds the 18.5 tie down.
        require(key != render.end() && key->options.effective_opacity_percent == 18,
                "automatic opacity was not multiplied once by the light-table master");
        a.seek(3);
        require(a.project.reference_info(k2, local)->opacity == 37, "next cel fell back to full opacity");
        a.project.set_reference_opacity(k2, 64, local);
        a.seek(0);
        apply(true, 52);
        require(a.project.reference_info(k1, local)->opacity == 52, "new opacity not applied to current tracked row");
        a.seek(3);
        require(a.project.reference_info(k2, local)->opacity == 64, "tracked manual override lost on return");
        auto file = tmp / "follow-opacity.msgpack";
        require(SessionArchive::save(a.project, {}, file, false).get().published, "follow checkpoint");
        auto reloaded = SessionArchive::read(file);
        auto& recovered = reloaded.project;
        recovered.set_original_opacity(29);
        recovered.seek(animation, 0, 3);
        require(recovered.reference_info(*recovered.resolve(keybank, 0, 3), local)->opacity == 64,
                "reopening lost the explicit tracked opacity");
        recovered.seek(animation, 0, 0);
        require(recovered.reference_info(*recovered.resolve(keybank, 0, 0), local)->opacity == 29,
                "reopening pinned automatic opacity to a stale preference");
        apply(false, 0);
        a.seek(6);
        require(a.project.reference_info(k3, local)->opacity == 100, "automatic opacity applied with option off");
        apply(true, 0);
        require(a.project.reference_info(k3, local)->opacity == 0, "a zero initial opacity was treated as off");
        a.show_original(true);
        require(!a.project.following() && !a.project.reference_info(k3, local), "disable follow retained its own row");
        a.seek(0);
        require(a.project.reference_info(manual, local).has_value(), "disable follow removed a manual registration");
        a.preferences_.table = old;
        a.preferences_.save(a.opts.settings);
        layout();
    }
    void track_preview_controls() {
        stage = "per-track edit overlays and actual composited pixels";
        auto example = example_cut();
        CutSpec spec;
        spec.name = "Preview";
        spec.frames = 12;
        spec.tracks = 3;
        spec.width = 960;
        spec.height = 540;
        auto fixture = Project::create_cut(spec);
        fixture.active().document->data = example.drawings()[3].document->data;
        for (std::size_t i = 1; i < 3; ++i) {
            fixture.add_drawing(animation, i, 0, "1", true);
            fixture.active().document->data = example.drawings()[i == 1 ? 1 : 5].document->data;
        }
        fixture.add_drawing(keybank, 1, 0, "K1", true);
        fixture.seek(animation, 0, 0);
        const auto file = tmp / "preview.star";
        fixture.finish_cut(fixture.publish_cut(file, animation, true).get());
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.load(Project::open(file));
        const bool prior_onion = a.onion, all = a.preferences_.all_tracks;
        const auto alpha = a.preferences_.background_opacity, ink = a.ink_colors[a.ink_index];
        a.onion = false;
        a.change_tracks(true, 100, false);
        a.bank = animation;
        a.track = 0;
        a.seek(0);
        layout();
        a.update_previews();
        wait_for_drawings();
        auto timing = a.panels.layout.first(Panel::Timing);
        const auto b = a.project.resolve(animation, 1, 0).value();
        const auto c = a.project.resolve(animation, 2, 0).value();
        const auto before = encode_score(a.project.sheet()->data());
        const auto current = a.project.key(a.project.active_id());
        const auto motion = a.motion_selection.resolve(a.project.sheet()->data(), a.bank, a.track);
        auto open = [&] {
            auto id = a.panels.control(timing, TrackDisplay);
            require(id.has_value(), "missing track inspector on the timeline");
            click(*id, Device::Mouse);
            require(s().modal() == TrackFlyout && s().contains(TrackFlyoutScroll), "track inspector did not open");
        };
        auto set = [&](Id id, unsigned percent) {
            s().set_value(id, percent);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        auto find = [&](DrawingId id) {
            auto refs = a.references();
            auto found = std::ranges::find_if(refs, [&](const auto& item) { return item.owner.id == id; });
            require(found != refs.end() && found->blend == ReferenceBlend::Under, "missing track in assembled preview");
            return *found;
        };
        open();
        const auto rowB = TrackFlyoutRow + TrackFlyoutStride, rowC = rowB + TrackFlyoutStride;
        require(a.other_exposures().size() == 2 && s().get(rowB + 4).selected, "initial visibility or color mode");
        set(TrackFlyoutMaster, 50);
        set(rowB + 2, 40);
        require(find(b).options.effective_opacity_percent == 20 && find(c).options.effective_opacity_percent == 50,
                "master and per-row opacities did not multiply independently");
        auto testPixel = [&](PreviewPixel expected) {
            std::array<PreviewPixel, 2> out{PreviewPixel{}, PreviewPixel{8, 19, 32, 255}};
            const std::array<PreviewPixel, 2> black{PreviewPixel{0, 0, 0, 255}, PreviewPixel{0, 0, 0, 255}};
            auto ref = find(b);
            ref.width = 2;
            ref.height = 1;
            ref.pixels = black;
            layer_references(out, {0, 0, 2, 1}, std::span(&ref, 1));
            require(out.front() == expected && out.back() == PreviewPixel{8, 19, 32, 255},
                    "track tint or opacity altered foreground or underlay pixels");
        };
        testPixel({204, 204, 204, 51});
        a.ink_colors[a.ink_index] = 0xff0000;
        click(rowB + 5);
        testPixel({255, 204, 204, 51});
        click(rowB + 6);
        testPixel({229, 204, 204, 51});
        click(rowB + 7);
        click(TrackFlyoutSwatches + 3);
        testPixel({204, 204, 229, 51});
        require(a.ink_colors[a.ink_index] == 0xff0000, "track tint changed the active ink");
        click(rowC + 5);
        click(rowC + 1);
        require(a.other_exposures().size() == 1 && a.other_exposures().front().id == b,
                "hidden track still requested an underlay");
        click(rowC + 1);
        image("track-overlay");
        click(rowB + 7);
        click(TrackFlyoutAll);
        require(a.other_exposures().empty(), "solo with overrides still stacked tracks");
        click(TrackFlyoutAll);
        require(a.other_exposures().size() == 2 && find(b).options.mode == PreviewReferenceMode::Halftone,
                "switching the master lost the track style");
        set(rowC + 2, 0);
        require(a.other_exposures().size() == 1 && a.other_exposures().front().id == b, "zero-opacity layer present");
        set(rowC + 2, 100);
        click(TrackFlyoutRow + 1);
        require(a.project.current(current) && a.project.editable(), "hiding a track masked its active drawing");
        key(Key::Escape);
        require(!a.track_popover && !s().modal() && a.project.current(current) &&
                    encode_score(a.project.sheet()->data()) == before && !a.project.modified() &&
                    a.motion_selection.resolve(a.project.sheet()->data(), a.bank, a.track) == motion,
                "preview controls edited the sheet, drawing or playback selection");
        a.track = 1;
        a.seek(0);
        layout();
        require(a.project.active_id() == b && a.other_exposures().size() == 1 && a.other_exposures().front().id == c,
                "track visibility did not follow the editing target");
        a.bank = keybank;
        a.track = 0;
        require(a.other_exposures().size() == 1 && a.other_exposures().front().mode == PreviewReferenceMode::Color &&
                    a.other_exposures().front().opacity == 50,
                "same named primary track took the derived track settings");
        a.bank = animation;
        a.track = 0;
        a.seek(0);
        a.home.flush();
        Home reopened;
        reopened.start(a.opts.settings, {});
        reopened.flush();
        require(!reopened.read_error && !a.track_appearances().empty() &&
                    reopened.preview(a.project.source_path()) == a.track_appearances(),
                "local preview settings missing after reopening");
        a.load(cut());
        layout();
        require(a.track_appearances().empty(), "new cut inherited another cut's overrides");
        a.load(Project::open(file));
        layout();
        wait_for_drawings();
        require(a.track_appearances() == reopened.preview(a.project.source_path()),
                "reopened cut lost its track colors");
        timing = a.panels.layout.first(Panel::Timing);
        open();
        click(TrackFlyoutReset);
        require(a.track_appearances().empty() && a.preferences_.background_opacity == 50,
                "track reset changed master opacity or kept styles");
        const auto outside = P{6, 6};
        pointer(Input::Down, Device::Mouse, outside);
        pointer(Input::Up, Device::Mouse, outside);
        if (a.rebuild)
            layout();
        require(!a.track_popover && !s().modal(), "outside press did not dismiss popover");
        click(a.panels.control(timing, 217).value());
        click(TrackDisplayInSettings);
        require(s().modal() == TrackFlyout, "timeline options could not open the track inspector");
        click(TrackFlyoutClose);
        require(a.timing_options && s().contains(872), "inspector lost parent timeline settings");
        click(872);
        a.onion = prior_onion;
        a.ink_colors[a.ink_index] = ink;
        a.change_tracks(all, alpha, true);
        layout();
    }
    void combined_timeline() {
        stage = "combined timeline, independent banks and live layers";
        const auto all = a.preferences_.all_tracks;
        const auto alpha = a.preferences_.background_opacity, ink = a.ink_colors[a.ink_index];
        const auto selection = a.motion_selection;
        a.set_compact(false);
        StudioLayout desk;
        auto time = desk.make(Panel::Timing);
        desk.dock.dock(time, ui::DockLayout::document, ui::DockEdge::Below, .43f);
        a.choose_layout(std::move(desk));
        CutSpec spec;
        spec.width = 120;
        spec.height = 96;
        spec.frames = 12;
        spec.hold = 3;
        spec.tracks = 2;
        spec.vector = false;
        auto p = Project::create_cut(spec);
        auto paint = [&](Pixel color, int left) {
            auto& doc = p.active().document->data;
            doc = make_document(spec.width, spec.height, 32);
            auto* plane = doc.active_plane();
            for (int y = 10; y < 86; ++y)
                for (int x = left; x < 110; ++x)
                    plane->raster->set_pixel(x, y, color);
            plane->pixels_changed = true;
            return p.active_id();
        };
        const auto cel = paint(Pixel::rgba8(0, 255, 255), 10);
        p.add_drawing(keybank, 0, 0, "1", true);
        const auto original = paint(Pixel::rgba8(255, 255, 0), 40);
        p.add_drawing(keybank, 1, 0, "1", true);
        const auto upper = paint(Pixel::rgba8(255, 0, 255), 80);
        p.seek(animation, 0, 0);
        const auto file = tmp / "combined-view.star";
        p.finish_cut(p.publish_cut(file, animation, true).get());
        a.load(std::move(p));
        a.bank = animation;
        a.motion_selection = {};
        a.onion = false;
        a.track = 0;
        a.seek(0);
        a.change_tracks(false, 100, false);
        layout();
        a.request(original, false, true);
        a.request(upper, false, true);
        wait_for_drawings();
        require(a.prepared.size() == a.project.drawings().size() && a.cache.at(original).thumb,
                "thumbnail set did not finish before bringing the original bank into view");
        const auto saved = encode_score(a.project.sheet()->data());
        auto deliver = [&](const fs::path& folder) {
            auto plan = finish::Plan::capture(a.project, {});
            require(plan.films.size() == 1, "unexpected finished track count");
            const auto art = folder / plan.films.front().relative;
            const auto score = folder / (plan.stem + ".sxf");
            finish::Progress progress;
            auto result = std::move(plan).write(folder, progress);
            require(result.pictures == 1 && result.core, "no artwork or timing in the finished cut");
            return std::pair{read_file(art), read_file(score)};
        };
        const auto expected_delivery = deliver(tmp / "before-combined");
        auto grid = [&] { return *a.panels.control(time, TimeStart); };
        const auto b = s().bounds(grid());
        auto press = [&](P at) {
            pointer(Input::Down, Device::Mouse, at);
            pointer(Input::Up, Device::Mouse, at);
            if (a.rebuild)
                layout();
        };
        press({b.x + 26, b.y + 9});
        require(a.stage_selector && s().modal() == StageSelect, "track selector did not open");
        click(StageAll);
        click(StageAccept);
        layout();
        require(a.both_banks && a.visual_tracks() == 4 && a.logical_row(2) == MotionTrack{animation, 0} &&
                    a.logical_row(0) == MotionTrack{keybank, 0} && b.h >= 169,
                "combined timeline did not show both groups");
        auto pixel = [&](int x) {
            a.update_previews();
            wait_for_drawings();
            const auto active = a.project.active_id();
            auto& image = a.cache.at(active);
            require(image.picture && image.pixels.size() == 120 * 96, "missing full-resolution edit surface");
            std::array<PreviewPixel, 1> patch{image.pixels[120 * 40 + x]};
            auto refs = a.references();
            layer_references(patch, {x, 40, 1, 1}, refs);
            return patch.front();
        };
        constexpr PreviewPixel green{0, 255, 0, 255}, blue{0, 0, 255, 255}, cyan{0, 255, 255, 255};
        require(a.project.active_id() == cel && pixel(24) == cyan && pixel(60) == green && pixel(90) == blue,
                "key drawings were multiplied separately or live animation was omitted");
        stage = "drag row headers, eye visibility and restore the native order";
        const auto revisions = a.project.timing_revision();
        const auto original_bank = a.bank;
        const auto original_track = a.track;
        auto move_row = [&](float x, float from, float to) {
            pointer(Input::Down, Device::Mouse, {b.x + x, b.y + from});
            require(a.row_drag.has_value(), "row header did not start a drag");
            pointer(Input::Move, Device::Mouse, {b.x + x, b.y + to});
            pointer(Input::Up, Device::Mouse, {b.x + x, b.y + to});
            if (a.rebuild)
                layout();
        };
        move_row(39, 37, 71);
        require(a.preview_ordered() && a.bank == original_bank && a.track == original_track &&
                    a.logical_row(0) == MotionTrack{keybank, 1} && a.logical_row(1) == MotionTrack{keybank, 0},
                "dragging a header changed the edit target or missed its gap");
        require(pixel(90) == green, "timeline drag did not reverse the key group on the canvas");
        PlaybackLayers playback;
        a.collect_playback_layers(playback, MotionSelection{}, nullptr);
        auto live =
            MotionPlan::capture(a.project, playback.tracks, 0, 0, false, MotionSource::Display, playback.styles);
        auto& draw = live.result.unique.front().drawings;
        require(std::ranges::find(draw, upper) < std::ranges::find(draw, original) &&
                    std::ranges::find(draw, original) != draw.end(),
                "motion playback did not use the dragged order");
        press({b.x + 8, b.y + 71});
        require(!a.track_eye(a.stage_listing().lines.at(1)) && pixel(90) == blue,
                "row eye did not suppress the reordered layer");
        click(a.panels.control(time, TrackDisplay).value(), Device::Mouse);
        click(TrackRestoreOrder, Device::Mouse);
        click(TrackFlyoutClose, Device::Mouse);
        require(!a.preview_ordered() && a.logical_row(0) == MotionTrack{keybank, 0} &&
                    !a.track_eye(a.stage_listing().lines.front()),
                "reset changed visibility or lost the Xsheet order");
        press({b.x + 8, b.y + 37});
        require(pixel(90) == blue && a.track_eye(a.stage_listing().lines.front()) &&
                    a.project.timing_revision() == revisions && encode_score(a.project.sheet()->data()) == saved,
                "a preview action edited the source sheet");
        a.open_pager_settings();
        layout();
        require(s().contains(25216) && s().get(25216).items.size() >= 5, "missing pager track choices");
        auto choose_track = [&](int index) {
            s().set_value(25216, index);
            auto f = s().get(25216).on_event;
            f(s(), 25216, {Input::Change});
            click(25214, Device::Mouse);
        };
        const auto active_frame = a.frame;
        choose_track(4);
        require(a.track == 1 && a.bank == keybank && a.frame == active_frame && a.project.active_id() == upper,
                "pager track choice did not keep the frame");
        a.open_pager_settings();
        layout();
        choose_track(1);
        require(a.track == 0 && a.bank == animation && a.frame == active_frame, "pager did not return to animation");
        stage = "combined timeline, independent banks and live layers";
        press({b.x + 38, b.y + 37});
        require(a.bank == keybank && a.both_banks && a.project.active_id() == original && pixel(90) == blue &&
                    pixel(60) == green,
                "choosing a key track changed the composite");
        press({b.x + 38, b.y + 105});
        require(a.bank == animation && a.project.active_id() == cel, "could not reselect the animation bank");
        image("combined-timeline");
        a.home.remember_drawing(a);
        a.home.flush();
        Home reopened;
        reopened.start(a.opts.settings, {});
        reopened.flush();
        auto from_disk = Project::open(file);
        auto where = reopened.restore_drawing(from_disk);
        require(where && where->both_banks && where->bank == animation, "last view lost the combined track mode");
        auto play = [&](int x, PreviewPixel expected) {
            a.motion_start(false);
            wait_motion();
            const auto& image = *a.playing_picture;
            auto i = (40 * image.width + x) * 4;
            require(image.width == 120 && image.height == 96 && image.rgba[i] == expected.r &&
                        image.rgba[i + 1] == expected.g && image.rgba[i + 2] == expected.b,
                    "motion check differs from the displayed track mixture");
            auto id = a.motion_keys.front();
            a.leave_motion();
            layout();
            return id;
        };
        stage = "combined track settings affect live preview and playback but preserve delivery";
        const auto full = play(90, blue);
        const Id row = TrackFlyoutRow, other = row + TrackFlyoutStride, current = other + TrackFlyoutStride;
        auto inspector = [&] { click(*a.panels.control(time, TrackDisplay), Device::Mouse); };
        inspector();
        click(other + 1);
        require(a.other_exposures().size() == 1 && a.other_exposures().front().id == original &&
                    std::ranges::none_of(a.other_exposures(), [&](const auto& ref) { return ref.id == upper; }),
                "hidden second original still queued");
        click(TrackFlyoutClose);
        a.open_motion_options();
        layout();
        require(s().get(a.track_buttons.at({keybank, 0})).selected &&
                    !s().get(a.track_buttons.at({keybank, 1})).selected &&
                    s().get(a.track_buttons.at({animation, 0})).selected,
                "motion option rows hid the original bank");
        click(862);
        require(pixel(90) == green && play(90, green) != full, "playback reused the former group");
        inspector();
        click(current + 1);
        require(a.project.active_id() == cel && a.project.editable() && pixel(60) == PreviewPixel{255, 255, 0, 255},
                "hidden active animation stayed in the composite or became read-only");
        a.ink_colors[a.ink_index] = 0xff0000;
        click(row + 5);
        s().set_value(row + 2, 53);
        auto changed = s().get(row + 2).on_event;
        changed(s(), row + 2, {Input::Change});
        if (a.rebuild)
            layout();
        image("combined-inspector");
        click(TrackFlyoutClose);
        auto tinted = pixel(60);
        require(tinted.a == 135 && tinted.r == 255 && tinted.b == tinted.g && tinted.g < 255,
                "tint and per-track opacity were not applied exactly once");
        play(60, tinted);
        const auto scope = a.exposure_scope(true);
        const auto old_export = a.preferences_.video_export;
        a.preferences_.video_export.timeline = false;
        a.open_movie();
        layout();
        click(23625);
        const auto& actual = a.movie_dialog.source();
        require(actual.tracks == scope.tracks && actual.styles == scope.styles,
                "timeline export disagreed with the live track mix");
        const auto shown = actual.visible_tracks();
        require(std::ranges::find(shown, MotionTrack{keybank, 0}) != shown.end() &&
                    std::ranges::find(shown, MotionTrack{keybank, 1}) == shown.end() &&
                    std::ranges::find(shown, MotionTrack{animation, 0}) == shown.end(),
                "hidden tracks in movie name");
        auto preview =
            MoviePlan::capture(a.project, actual.tracks, 0, 0, a.movie_dialog.draft, a.frames, {}, actual.styles);
        const auto& exposure = preview.artwork.result.unique.front();
        require(exposure.drawings == std::vector<DrawingId>{original} && exposure.styles.size() == 1 &&
                    exposure.styles.front().opacity == 53 && exposure.styles.front().tint == 0xff0000,
                "movie capture ignored visibility, tint or opacity");
        click(23624);
        require(a.movie_dialog.source().styles.empty(), "authored source inherited live display overrides");
        a.movie_dialog = {};
        a.preferences_.video_export = old_export;
        layout();
        const std::array tracks{MotionTrack{animation, 0}};
        auto authored = MotionPlan::capture(a.project, tracks, 0, 0, false);
        require(authored.result.unique.front().styles.empty() &&
                    authored.result.unique.front().drawings == std::vector<DrawingId>{cel} &&
                    encode_score(a.project.sheet()->data()) == saved,
                "display settings altered the authored track");
        require(deliver(tmp / "after-combined") == expected_delivery,
                "tinting keys or hiding the active inbetween changed finished TGA or SXF bytes");
        a.show_banks(keybank, false);
        layout();
        require(!a.both_banks && a.bank == keybank && a.visual_tracks() == 2, "single bank did not return");
        a.show_banks(animation, false);
        a.motion_selection = selection;
        a.ink_colors[a.ink_index] = ink;
        a.change_tracks(all, alpha, false);
        a.choose_layout(StudioLayout::standard());
        stage = "number-matched key lane follows cover order";
        auto arranged = cut();
        arranged.add_drawing(keybank, 1, 0, "2", true);
        const auto two = arranged.active_id();
        arranged.add_drawing(keybank, 1, 6, "1", true);
        const auto one = arranged.active_id();
        arranged.mark_blank(keybank, 1, 6);
        const FilmTrack owner{animation, "A"};
        arranged.assign_track(owner, TrackRole{FilmStage::Cover});
        arranged.assign_track({keybank, "B"}, TrackRole{FilmStage::Key, owner, true});
        arranged.seek(animation, 0, 0);
        a.load(std::move(arranged));
        a.bank = animation;
        a.track = 0;
        a.seek(0);
        layout();
        auto lanes = a.pager_lanes(false);
        auto lane = std::ranges::find(*lanes, FilmStage::Key, &PagerLane::stage);
        require(lane != lanes->end() && lane->frames.size() == 2 && lane->frames[0].id == one &&
                    lane->frames[1].id == two && lane->frames[1].place && lane->frames[1].place->frame == 3,
                "flipper followed source file order or skipped an unexposed key");
        a.pager_activate(lane->frames[1]);
        require(a.project.active_id() == two && a.frame == 3 && a.unbound,
                "flipping to a linked key moved the target exposure");
        a.load(cut());
        layout();
    }
    void correction_tools() {
        stage = "line correction properties, presets, and range gestures";
        a.set_compact(false);
        a.hide_panels = false;
        a.options = StrokeOptions{};
        a.keys = InputProfile::read({}, a.options);
        a.mode_change(Mode::Stylos);
        a.load(cut());
        a.reset_view();
        StudioLayout desk;
        auto props = desk.make(Panel::ToolDetail);
        desk.dock.dock(props, ui::DockLayout::document, ui::DockEdge::Right, .24f);
        auto strip = desk.make(Panel::Tools);
        desk.dock.dock(strip, ui::DockLayout::document, ui::DockEdge::Left, .06f);
        a.choose_layout(std::move(desk));
        layout();
        wait_for_drawings();
        auto use = [&](Tool tool) {
            a.select_tool(tool);
            layout();
            require(a.options.tool == tool, "correction tool unavailable");
        };
        auto control = [&](Id id) { return a.panels.control(props, id).value(); };
        auto toggle = [&](Id local) {
            const auto id = control(local);
            const auto list = s().get(id).parent;
            const auto viewport = s().bounds(list);
            // On shorter work areas the last rows start below the detail panel's help strip.
            while (!viewport.contains(center(s().bounds(id)))) {
                const auto before = s().scroll_y(list);
                ui::Event wheel{Input::Wheel, Device::Mouse};
                wheel.position = center(viewport);
                wheel.wheel.y = center(s().bounds(id)).y < viewport.y ? 1 : -1;
                s().dispatch(wheel);
                require(s().scroll_y(list) != before, "correction setting cannot scroll into view");
            }
            click(id, Device::Mouse);
        };
        auto enter = [&](Id local, std::string text) {
            auto id = control(local);
            require(s().get(id).enabled, "parameter disabled");
            s().focus(id);
            s().set_text(id, std::move(text));
            key(Key::Return);
            s().focus(0);
        };
        auto set = [&](Id local, double v) {
            auto id = control(local);
            s().set_value(id, v);
            auto fn = s().get(id).on_event;
            fn(s(), id, {Input::Change});
            layout();
        };
        auto& d = *a.project.active().document;
        use(Tool::Pen);
        a.options.pen.sampling = false;
        a.options.pen.pressure = false;
        a.options.pen.magnet = false;
        a.options.pen.width_px = 3;
        stroke(Device::Mouse, .35f);
        stroke(Device::Mouse, .8f);
        wait_for_drawings();
        auto lines = [&] {
            const auto& layer = d.data.layers.at(d.data.current_layer);
            return brush::drawing_strokes(layer, layer.current_plane);
        };
        const auto original = lines();
        require(original.size() == 2, "correction range fixture");
        use(Tool::Join);
        toggle(24600);
        enter(24612, "38");
        enter(24618, "8");
        enter(24622, "3");
        toggle(24607);
        toggle(24608);
        require(!s().get(control(24626)).enabled && !s().get(control(24627)).enabled,
                "width blend distance active before enabling");
        toggle(24624);
        enter(24627, "7");
        toggle(24629);
        toggle(24614);
        require(!s().get(control(24618)).enabled && !s().get(control(24621)).enabled && a.keys.joint.gap_px == 8 &&
                    a.keys.joint.line_width_px == 3,
                "gather did not retain standard values");
        toggle(24601);
        toggle(24614);
        enter(24618, "1.3");
        enter(24622, "0.5");
        enter(24627, "2.1");
        require(a.keys.joint.gap_px == 8 && a.keys.joint.gap_mm == 1.3 && a.keys.joint.line_width_mm == .5 &&
                    a.keys.joint.smooth_dist_mm == 2.1 && a.keys.joint.smooth_line &&
                    a.keys.joint.range.sync_view_scale && a.keys.joint.range.pressure_on &&
                    a.keys.joint.range.pen_width_px == 38,
                "join parameter changed the inactive unit");
        image("join-options");
        toggle(24691);
        enter(24694, "3.2");
        enter(24698, "6");
        require(a.keys.joint.correct_join && a.keys.joint.correction_mm == 3.2 && a.keys.joint.endpoint_weight == 6 &&
                    a.keys.joint.gap_mm == 1.3,
                "curve fitting overwrote the reach between lines");
        toggle(24600);
        enter(24694, "27");
        require(a.keys.joint.correction_px == 27 && a.keys.joint.correction_mm == 3.2,
                "correction length did not preserve both units");
        image("weighted-join");
        toggle(24601);
        toggle(24691);
        toggle(24605);
        require(!a.panels.control(props, 24611), "polygon still offered the range brush");
        use(Tool::Smooth);
        toggle(24607);
        toggle(24608);
        enter(24632, "12");
        toggle(24634);
        toggle(24635);
        toggle(24606);
        require(a.keys.smooth.smooth_level == 12 && a.keys.smooth.smooth_corner && a.keys.smooth.whole_line &&
                    a.keys.smooth.pen_type == 3,
                "smooth configuration");
        image("smooth-options");
        use(Tool::Push);
        require(!a.keys.size_unit(Tool::Push) && a.keys.size_unit(Tool::Join) == true,
                "changing the join unit leaked to push");
        toggle(24601);
        enter(24652, "1.7");
        enter(24656, "11");
        set(175, 3);
        require(!s().get(control(24655)).enabled && a.options.push.power == 11, "translate should ignore power");
        set(175, 1);
        image("push-options");
        use(Tool::Width);
        toggle(24601);
        set(176, 2);
        enter(24642, "1.37");
        set(176, 3);
        enter(24642, "0.73");
        set(176, 0);
        enter(24642, "0.09");
        toggle(24600);
        set(176, 4);
        enter(24642, "9");
        if (!a.options.width.whole_line)
            toggle(180);
        toggle(24603);
        enter(24612, "22");
        image("width-options");
        require(a.options.width.const_px == 9 && a.options.width.mult == 1.37 && a.options.width.div == .73 &&
                    a.options.width.add_mm == .09,
                "width amount or factors lost");
        StrokeOptions saved;
        auto loaded = InputProfile::read(a.binding_path(), saved);
        require(loaded.joint == a.keys.joint && loaded.smooth == a.keys.smooth && saved.width == a.options.width &&
                    saved.push.power == 11 && saved.push.area_mm == a.options.push.area_mm &&
                    saved.push.mode == LinePushMode::FixedFarEnd,
                "line properties did not survive a fresh profile read");
        auto pt = [&](float x, float y) {
            auto r = a.paper;
            return a.paper_transform.map({r.x + x * r.w, r.y + y * r.h});
        };
        auto vertex = [&](P p) {
            pointer(Input::Down, Device::Mouse, p);
            pointer(Input::Up, Device::Mouse, p);
            if (a.rebuild)
                layout();
        };
        for (int mode = 0; mode < 4; ++mode) {
            toggle(24603 + mode);
            auto first = pt(.2f, .2f), last = pt(.7f, .5f);
            if (mode == 0) {
                pointer(Input::Down, Device::Pen, pt(.39f, .25f));
                pointer(Input::Move, Device::Pen, pt(.39f, .35f));
                pointer(Input::Up, Device::Pen, pt(.39f, .47f));
            } else if (mode == 1) {
                pointer(Input::Down, Device::Mouse, first);
                pointer(Input::Move, Device::Mouse, last);
                pointer(Input::Up, Device::Mouse, last);
            } else if (mode == 2) {
                vertex(first);
                vertex(pt(.25f, .7f));
                key(Key::Escape);
                require(a.polygon_pending() && lines() == original, "polygon backstep committed geometry");
                vertex(pt(.7f, .2f));
                vertex(last);
                vertex(pt(.2f, .5f));
                require(a.polygon_pending() && lines() == original, "polygon committed before closure");
                image("polygon-options");
                key(Key::Return);
            } else {
                pointer(Input::Down, Device::Pen, first);
                pointer(Input::Move, Device::Pen, pt(.7f, .2f));
                pointer(Input::Move, Device::Pen, last);
                pointer(Input::Up, Device::Pen, pt(.2f, .5f));
            }
            layout();
            wait_for_drawings();
            const auto result = lines();
            require(!a.correction && result.size() == 2 &&
                        std::ranges::count_if(
                            result, [](const auto& s) { return s.half_width_bits == std::bit_cast<unsigned>(72.f); }) ==
                            1,
                    "range did not change exactly the selected stroke to nine pixels");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
            auto restored = lines();
            require(restored.size() == 2 && std::ranges::all_of(restored,
                                                                [&](const auto& item) {
                                                                    return item.half_width_bits ==
                                                                           original.front().half_width_bits;
                                                                }),
                    "range edit lost per-drawing undo");
        }
        stage = "independent range gestures on registered corrections";
        auto method = [&](Id local, const std::string& label) {
            auto& widget = s().get(control(local));
            const auto item = std::ranges::find_if(widget.items, [&](auto& text) { return text.ends_with(label); });
            if (item == widget.items.end())
                throw std::runtime_error("missing correction output " + label);
            set(local, double(item - widget.items.begin()));
        };
        auto selected_method = [&](Id id) {
            auto& field = s().get(control(id));
            return field.items.at(std::size_t(field.value));
        };
        method(25511, tr(input_name(Form::Box)));
        auto boxID = std::string(a.keys.current(Tool::Width));
        require(!boxID.empty(), "missing native width registration");
        auto fineID = a.keys.duplicate_tool(boxID, "Fine brush");
        a.choose_tool(Tool::Width, fineID);
        layout();
        toggle(24603);
        enter(24642, "6");
        enter(24612, "16");
        require(selected_method(25511) == tr(input_name(Form::Brush)), "range buttons and input field disagree");
        a.choose_tool(Tool::Width, boxID);
        layout();
        require(selected_method(25511) == tr(input_name(Form::Box)) && !a.panels.control(props, 24611),
                "the copy changed the original width gesture");
        auto verify_width = [&](int pixels, bool rectangular) {
            if (rectangular) {
                pointer(Input::Down, Device::Pen, pt(.2f, .2f));
                pointer(Input::Move, Device::Pen, pt(.31f, .25f));
                pointer(Input::Up, Device::Pen, pt(.7f, .5f));
            } else {
                pointer(Input::Down, Device::Pen, pt(.39f, .25f));
                pointer(Input::Move, Device::Pen, pt(.39f, .35f));
                pointer(Input::Up, Device::Pen, pt(.39f, .47f));
            }
            layout();
            wait_for_drawings();
            const auto result = lines();
            require(!a.correction && result.size() == 2 &&
                        std::ranges::count_if(result,
                                              [&](const auto& s) {
                                                  return s.half_width_bits == std::bit_cast<unsigned>(pixels * 8.f);
                                              }) == 1,
                    "configured range did not write its own width to the selected stroke");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
        };
        verify_width(9, true);
        auto configured = tmp / "registered-corrections.json";
        a.keys.save(configured, a.options);
        a.keys = InputProfile::read(configured, a.options);
        a.choose_tool(Tool::Width, fineID);
        layout();
        require(a.brush_width(Tool::Width, 1) == 16 && selected_method(25511) == tr(input_name(Form::Brush)),
                "registered range lost brush width or input on reload");
        verify_width(6, false);
        toggle(25512);
        require(selected_method(25511) == tr(input_name(Form::Box)), "copy did not restore its initial box");
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        method(25510, tr("shelf.correction"));
        method(26670, tr("layout.line_width"));
        method(25511, tr(input_name(Form::Box)));
        set(176, 4);
        enter(24642, "7");
        verify_width(7, true);
        method(26670, tr("layout.smooth_line"));
        toggle(24606);
        enter(24632, "17");
        method(26670, tr("layout.connect_lines"));
        toggle(24603);
        enter(24612, "23");
        method(26670, tr("layout.push_line"));
        enter(24652, "21");
        enter(24656, "14");
        a.keys.save(configured, a.options);
        a.keys = InputProfile::read(configured, a.options);
        layout();
        require(a.brush_width(Tool::Pen, 1) == 21, "brush resize ignored the routed line-push radius");
        method(26670, tr("layout.connect_lines"));
        require(a.brush_width(Tool::Join, 1) == 23 && a.keys.joint.range.pen_width_px == 38,
                "a routed join overwrote the base join radius or did not reload");
        method(26670, tr("layout.smooth_line"));
        require(s().get(control(24632)).text == "17" && selected_method(25511) == tr(input_name(Form::Lasso)) &&
                    a.keys.smooth.smooth_level == 12,
                "smoothing and joining shared a gesture or strength");
        method(26670, tr("layout.line_width"));
        verify_width(7, true);
        a.choose_tool(Tool::Width, boxID);
        layout();
        verify_width(9, true);
        a.choose_tool(Tool::Pen, "pen/thin");
        layout();
        toggle(25512);
        require(a.keys.target(Tool::Pen) == Tool::Pen, "routed correction did not restore pen");
        a.choose_tool(Tool::Pen, "pen/normal");
        layout();
        stage = "connect two new endpoints through each range shape";
        use(Tool::Pen);
        auto pen_segment = [&](float start, float end) {
            pointer(Input::Down, Device::Pen, pt(start, .6f));
            for (int i = 1; i <= 8; ++i)
                pointer(Input::Move, Device::Pen, pt(start + (end - start) * float(i) / 8, .6f));
            pointer(Input::Up, Device::Pen, pt(end, .6f));
            layout();
            wait_for_drawings();
        };
        pen_segment(.15f, .41f);
        pen_segment(.78f, .43f);
        require(lines().size() == 4, "separate endpoints for the join gesture");
        use(Tool::Join);
        toggle(24600);
        if (!a.keys.joint.gather_vector_edge)
            toggle(24614);
        for (int mode = 0; mode < 4; ++mode) {
            toggle(24603 + mode);
            const auto first = pt(.37f, .52f), last = pt(.48f, .69f);
            if (mode == 0) {
                pointer(Input::Down, Device::Pen, pt(.42f, .54f));
                pointer(Input::Move, Device::Pen, pt(.42f, .60f));
                pointer(Input::Up, Device::Pen, pt(.42f, .67f));
            } else if (mode == 2) {
                vertex(first);
                vertex(pt(.48f, .52f));
                vertex(last);
                vertex(pt(.37f, .69f));
                vertex(first);
            } else {
                pointer(Input::Down, Device::Pen, first);
                if (mode == 3)
                    pointer(Input::Move, Device::Pen, pt(.48f, .52f));
                pointer(Input::Move, Device::Pen, last);
                pointer(Input::Up, Device::Pen, mode == 3 ? pt(.37f, .69f) : last);
            }
            layout();
            wait_for_drawings();
            require(!a.correction && lines().size() == 3, "join did not merge the selected endpoints");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
            require(lines().size() == 4, "undo did not separate the joined strokes");
        }
        for (int i = 0; i < 2; ++i) {
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
        }
        stage = "smooth and push the selected jagged line";
        use(Tool::Pen);
        pointer(Input::Down, Device::Pen, pt(.16f, .6f));
        for (int i = 1; i <= 22; ++i)
            pointer(Input::Move, Device::Pen, pt(.16f + .025f * i, i % 2 ? .63f : .57f));
        pointer(Input::Up, Device::Pen, pt(.75f, .6f));
        layout();
        wait_for_drawings();
        auto shape = [&] {
            std::vector<std::array<int, 6>> points;
            for (const auto& stroke : lines())
                for (const auto& c : stroke.spans)
                    points.push_back({c.x0, c.y0, c.control_x, c.control_y, c.x1, c.y1});
            return points;
        };
        const auto jagged = shape();
        require(lines().size() == 3 && jagged.size() > 6, "zigzag fixture");
        use(Tool::Smooth);
        for (int mode = 0; mode < 4; ++mode) {
            toggle(24603 + mode);
            const auto first = pt(.28f, .48f), last = pt(.64f, .71f);
            if (mode == 0) {
                pointer(Input::Down, Device::Pen, pt(.32f, .60f));
                pointer(Input::Move, Device::Pen, pt(.47f, .60f));
                pointer(Input::Up, Device::Pen, pt(.62f, .60f));
            } else if (mode == 2) {
                vertex(first);
                vertex(pt(.64f, .48f));
                vertex(last);
                vertex(pt(.28f, .71f));
                click(24662, Device::Touch);
            } else {
                pointer(Input::Down, Device::Pen, first);
                if (mode == 3)
                    pointer(Input::Move, Device::Pen, pt(.64f, .48f));
                pointer(Input::Move, Device::Pen, last);
                pointer(Input::Up, Device::Pen, mode == 3 ? pt(.28f, .71f) : last);
            }
            layout();
            wait_for_drawings();
            require(!a.correction && lines().size() == 3 && shape() != jagged, "smooth range did not update the line");
            a.command(RETAS_UNDO);
            layout();
            wait_for_drawings();
            require(shape() == jagged, "smooth undo did not restore the original points");
        }
        use(Tool::Push);
        set(175, 3);
        const auto middle = pt(.435f, .63f);
        pointer(Input::Down, Device::Pen, middle);
        pointer(Input::Move, Device::Pen, pt(.45f, .66f));
        pointer(Input::Up, Device::Pen, pt(.46f, .67f));
        layout();
        wait_for_drawings();
        require(lines().size() == 3 && shape() != jagged, "push did not move the selected line");
        a.command(RETAS_UNDO);
        layout();
        wait_for_drawings();
        require(shape() == jagged, "push undo did not restore line placement");
        use(Tool::Pen);
        a.choose_layout(StudioLayout::standard());
        layout();
        stage = "transform gesture configuration";
        a.open_shortcuts(false);
        layout();
        click(957);
        s().set_vertical_scroll(901, 663, 261);
        require(s().hit(center(s().bounds(14735))) == 14735, "last transform mapping is not reachable");
        image("transform-mapping");
        auto remap = [&](Id id, unsigned index) {
            s().set_value(id, index);
            auto change = s().get(id).on_event;
            change(s(), id, {Input::Change});
            layout();
        };
        remap(14731, 2);
        remap(14733, 3);
        remap(14735, 0);
        click(919);
        auto profile = InputProfile::read(a.binding_path(), saved);
        require(profile.transform_frame_mask == 2 && profile.transform_points_mask == 4 &&
                    !profile.transform_ring_mask && profile.joint == a.keys.joint,
                "saving transform modifiers lost mappings or correction settings");
    }
    void non_canvas_history() {
        stage = "independent edit categories";
        const auto saved_options = a.preferences_.history;
        const auto settings = a.opts.settings;
        a.opts.settings = tmp / "mixed-history/settings.json";
        a.edits.configure({});
        a.preferences_.history = {true, HistoryOptions::all};
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        for (const auto& preset : a.brush_book.factory)
            a.keys.add_brush(preset, a.options);
        a.load(cut());
        a.choose_tool(Tool::Pen, {});
        layout();
        wait_for_drawings();
        a.configure_history();
        auto act = [&](EditKind expected, bool redo = false) {
            a.observe_edits();
            const auto* next =
                a.edits.top(redo, {a.project_serial, a.project.active_id(), a.project.current_timeline()},
                            !a.xview.open && !a.file_view.open);
            if (!next || next->kind != expected)
                throw std::runtime_error("unexpected undo route for " + std::to_string(unsigned(expected)) + " got " +
                                         (next ? std::to_string(unsigned(next->kind)) : "none"));
            a.menu_action(redo ? "EDIT_REDO" : "EDIT_UNDO");
            layout();
        };
        a.seek(3);
        a.seek(0);
        a.pan = {15, 27};
        a.set_view_angle(12);
        layout();
        require(!a.can_replay(false), "browsing and panning entered history");
        a.choose_tool(Tool::Eraser, {});
        layout();
        a.choose_tool(Tool::Pen, {});
        layout();
        require(!a.can_replay(false), "tool selection added a history step");
        stage = "undo tool values and shortcut changes";
        const auto pen = a.options.pen.width_px;
        a.option_command("OPTION_LARGER");
        layout();
        const auto larger = a.options.pen.width_px;
        require(pen < larger, "pen size fixture");
        act(EditKind::Tools);
        require(a.options.pen.width_px == pen, "undo pen size");
        act(EditKind::Tools, true);
        require(a.options.pen.width_px == larger, "redo pen size");
        require(a.brush_book.ready && a.keys.slot("ink-pen"), "brush history fixture missing");
        {
            a.choose_tool(Tool::Ink, "ink-pen");
            layout();
            const auto width = a.active_tip()->options.ink_style->size;
            a.update_brush([&](auto& tip) { tip.size = width + 1; }, false);
            layout();
            act(EditKind::Tools);
            require(a.active_tip()->options.ink_style->size == width, "material brush history");
            act(EditKind::Tools, true);
            require(a.active_tip()->options.ink_style->size == width + 1, "material brush redo");
            act(EditKind::Tools);
            a.choose_tool(Tool::Pen, {});
            layout();
        }
        a.open_shortcuts();
        const bool mask = a.keys.ordinary_digits;
        a.key_editor->profile.ordinary_digits = !mask;
        a.commit_bindings(false);
        layout();
        act(EditKind::Bindings);
        require(a.keys.ordinary_digits == mask && a.options.pen.width_px == larger && !a.temporary_input,
                "temporary input undo changed a tool preset");
        act(EditKind::Bindings, true);
        require(a.keys.ordinary_digits != mask && a.temporary_input, "redo temporary input");
        act(EditKind::Bindings);
        stage = "undo layout, satellite position and material placement";
        auto& desk = a.panels.layout;
        auto light = desk.make(Panel::LightTable);
        const auto floats = desk.dock.state().floats.size();
        desk.dock.float_view(light, {30, 110, 266, 244});
        layout();
        act(EditKind::Panels);
        require(desk.dock.state().floats.size() == floats, "undo panel relocation");
        act(EditKind::Panels, true);
        require(desk.dock.state().floats.size() == floats + 1, "redo panel relocation");
        desk.seed_orbs();
        a.reset_history_observers();
        const auto orb = desk.orbs.begin()->first;
        const auto where = desk.orbs.at(orb).relative;
        desk.orbs.at(orb).relative = {.22f, .61f};
        layout();
        act(EditKind::Orbs);
        require(desk.orbs.at(orb).relative == where, "orb history changed another layout");
        act(EditKind::Orbs, true);
        require(desk.orbs.at(orb).relative == P{.22f, .61f}, "orb move redo");
        MediaClip film;
        film.file = tmp / "reference.mov";
        film.info = {1, 120, 90, false};
        film.visible = false;
        const auto movie = a.project.media().add(film);
        layout();
        film = *a.project.media().find(movie);
        film.x = 42;
        require(a.project.media().update(film), "reference move fixture");
        layout();
        act(EditKind::Material);
        require(a.project.media().find(movie)->x == 0, "undo media placement");
        act(EditKind::Material, true);
        require(a.project.media().find(movie)->x == 42, "redo media placement");
        stage = "display and environment edits";
        auto& doc = *a.project.active().document;
        doc.set_visibility(0, 0, false);
        a.refresh();
        layout();
        act(EditKind::Display);
        require(doc.data.layers[0].planes[0].common.flags[1], "undo plane visibility");
        act(EditKind::Display, true);
        require(!doc.data.layers[0].planes[0].common.flags[1], "redo plane visibility");
        const auto original = a.preferences_.brush_size_base;
        a.begin_environment();
        a.preferences_.brush_size_base = 1.74;
        require(a.finish_environment(SettingsChoice::Session), "session preference fixture");
        layout();
        act(EditKind::Environment);
        require(a.preferences_.brush_size_base == original && !a.temporary_environment, "temporary preferences undo");
        act(EditKind::Environment, true);
        require(a.preferences_.brush_size_base == 1.74 && a.temporary_environment, "temporary preferences redo");
        act(EditKind::Environment);
        a.begin_environment();
        a.preferences_.brush_size_base = 1.65;
        require(a.finish_environment(SettingsChoice::Save), "saved preference fixture");
        layout();
        act(EditKind::Environment);
        require(a.preferences_.brush_size_base == original &&
                    Preferences::read(a.opts.settings).brush_size_base == original,
                "saved preferences were only restored in memory");
        act(EditKind::Environment, true);
        require(Preferences::read(a.opts.settings).brush_size_base == 1.65, "saved preferences redo");
        stage = "sheet history order and page switching";
        a.toggle_sheet();
        layout();
        auto* sheet = a.project.sheet();
        const auto first = sheet->content_revision();
        set_exposure(*sheet, animation, 0, 23, {Mark::Drawing, "3"}, a.project.encoding());
        const auto second = sheet->content_revision();
        set_exposure(*sheet, animation, 0, 24, {Mark::Drawing, "4"}, a.project.encoding());
        layout();
        act(EditKind::Timeline);
        require(sheet->content_revision() == second, "sheet undo conflated adjacent edits");
        act(EditKind::Timeline);
        require(sheet->content_revision() == first, "second sheet undo");
        act(EditKind::Timeline, true);
        a.project.add_timeline("Alt", 40, 24, false, animation);
        a.select_timeline(a.project.current_timeline(), true);
        layout();
        auto* page = a.edits.top(false, {a.project_serial, 0, a.project.current_timeline()}, false);
        require(!page || !page->scope.page || *page->scope.page == a.project.current_timeline(),
                "wrong sheet owns page undo");
        a.select_timeline(0);
        layout();
        act(EditKind::Timeline);
        require(sheet->content_revision() == first, "returning to sheet lost its undo route");
        a.toggle_sheet();
        a.opts.settings = settings;
        a.preferences_.brush_size_base = original;
        a.preferences_.history = saved_options;
        a.edits.configure({});
        a.configure_history();
        a.choose_layout(StudioLayout::standard());
        layout();
    }
    void canvas_and_records() {
        stage = "non-drawing history configuration";
        const auto previous = a.preferences_.history;
        const auto file = a.opts.settings;
        const auto old_tab = a.settings_page;
        a.opts.settings = tmp / "drawing-work/settings.json";
        a.set_compact(false);
        a.hide_panels = false;
        a.choose_layout(StudioLayout::standard());
        a.mode_change(Mode::Stylos);
        a.options = {};
        a.keys = InputProfile::read({}, a.options);
        a.preferences_.history = {};
        a.configure_history();
        a.load(cut());
        a.choose_tool(Tool::Pen, {});
        a.reset_view();
        layout();
        wait_for_drawings();
        a.modal_settings = true;
        layout();
        click(38900);
        require(!a.preferences_.history.enabled && !a.edits.active(), "history enabled by default");
        click(38902);
        click(38904);
        require(!a.preferences_.history.classes && !a.edits.active(), "draft settings cleared live history");
        click(38903);
        a.advance_switches(Clock::now() + 1s);
        image("history-options");
        click(341);
        require(a.edits.active() && Preferences::read(a.opts.settings).history.classes == HistoryOptions::all,
                "enable edit history");
        auto record = a.recording;
        auto await = [&] {
            const auto start = Clock::now();
            for (;;) {
                a.update_previews();
                a.poll_recording();
                if (!record->busy() && !record->waiting())
                    break;
                if (Clock::now() - start > 20s)
                    throw std::runtime_error("recorder did not finish");
                std::this_thread::yield();
            }
            if (a.rebuild)
                layout();
        };
        await();
        require(record && record->ready() && !record->enabled(), "recording default");
        a.menu_action("RECORD/enable");
        a.menu_action("RECORD/keep");
        await();
        require(record->enabled() && !record->keep_undone() && a.recording_menu().children[0].selected,
                "file menu recording switches");
        stage = "ordered light table and stroke history";
        const auto cel = a.project.active_id(), light = a.project.drawings()[1].id;
        a.project.reference(std::span(&light, 1), ReferenceScope::Shared);
        a.refresh_light();
        layout();
        auto draw = [&](double y) {
            const VectorBrushStrokeSample samples[]{{{8, y}, .5}, {{65, y}, 1}, {{182, y}, .7}};
            require(a.project.stroke(a.project.key(cel), {}, 0xffff000000000000ull, samples), "recorded line");
            a.refresh();
            layout();
            wait_for_drawings();
            await();
        };
        auto action = [&](bool redo = false) {
            require(a.command(redo ? RETAS_REDO : RETAS_UNDO) == RETAS_OK, "history route failed");
            a.poll_recording();
            layout();
            wait_for_drawings();
            await();
        };
        draw(30);
        auto original = *a.project.reference_info(light, ReferenceScope::Shared);
        a.transform_lights(original, 1.4, 23);
        layout();
        auto shifted = *a.project.reference_info(light, ReferenceScope::Shared);
        require(shifted.pose != original.pose, "reference did not move");
        draw(55);
        require(record->count() == 2 && count() == 2, "pan, reference or partial changes entered video");
        action();
        require(count() == 1 && a.project.reference_info(light, ReferenceScope::Shared) == shifted &&
                    record->count() == 1,
                "first undo should remove only the last stroke");
        action();
        require(count() == 1 && a.project.reference_info(light, ReferenceScope::Shared) == original,
                "second undo should restore reference geometry");
        action();
        require(!count() && !record->count(), "third undo should restore empty drawing");
        action(true);
        action(true);
        action(true);
        require(count() == 2 && a.project.reference_info(light, ReferenceScope::Shared) == shifted &&
                    record->count() == 2,
                "redo order or restored cel recording");
        stage = "recording suppresses a reverted visibility step";
        auto& actor = *a.project.active().document;
        const auto plane = actor.data.layers.front().current_plane;
        actor.set_visibility(0, plane, false);
        a.refresh();
        layout();
        wait_for_drawings();
        await();
        require(record->count() == 3, "visibility not recorded");
        action();
        require(record->count() == 2 && actor.data.active_plane()->common.flags[1], "display undo lost a stroke");
        action(true);
        require(record->count() == 3 && !actor.data.active_plane()->common.flags[1], "redo display was not recorded");
        action();
        require(record->count() == 2 && actor.data.active_plane()->common.flags[1], "redo visibility identity stale");
        stage = "disabling one class drops only those undo entries";
        a.modal_settings = true;
        layout();
        click(38900);
        click(38911);
        click(341);
        action();
        action();
        require(!count() && a.project.reference_info(light, ReferenceScope::Shared) == shifted,
                "disabled class swallowed a painting step or changed the light table");
        action(true);
        action(true);
        stage = "space hand and edge drag under rotated canvas resize";
        a.set_view_angle(9);
        layout();
        require(a.dispatch_shortcut("STUDIO_CANVAS_SIZE") && a.canvas_size, "canvas size command");
        layout();
        auto frame = a.canvas_size->bounds;
        const auto at = center(a.canvas_view);
        const auto pan = a.pan;
        key(Key::Space);
        require(a.space_held, "space at resize did not reach the temporary hand tool");
        require(s().hit(at) == Canvas, "canvas unavailable at centre while sizing");
        pointer(Input::Down, Device::Mouse, at);
        require(a.canvas_size->drag && a.canvas_size->drag->handle == 32,
                "hand did not capture the canvas before resize");
        pointer(Input::Move, Device::Mouse, {at.x - 27, at.y + 11});
        pointer(Input::Up, Device::Mouse, {at.x - 27, at.y + 11});
        ui::Event up{Input::KeyUp, Device::Keyboard};
        up.key = Key::Space;
        a.keyboard(up);
        require(std::hypot(a.pan.x - pan.x + 27, a.pan.y - pan.y - 11) < .01 && a.canvas_size->bounds == frame &&
                    !a.gesture,
                "space moved the resize boundary or started a stroke");
        layout();
        auto edge = a.paper_transform.map({a.paper.x + a.paper.w, a.paper.y + a.paper.h * .5f});
        auto resized = a.paper_transform.map({a.paper.x + a.paper.w * (1 - 20 / 300.f), a.paper.y + a.paper.h * .5f});
        require(s().hit(edge) == Canvas, "resize handle outside canvas");
        pointer(Input::Down, Device::Mouse, edge);
        pointer(Input::Move, Device::Mouse, resized);
        pointer(Input::Up, Device::Mouse, resized);
        require(a.canvas_size->bounds.width == 280 && a.canvas_size->bounds.height == 180,
                "right edge changed opposite edge or ignored view rotation");
        image("canvas-boundary");
        auto apply = [&] {
            click(39026);
            if (a.canvas_size && a.canvas_size->task.valid())
                a.canvas_size->task.wait();
            a.poll_canvas_size();
            layout();
            wait_for_drawings();
            await();
            require(!a.canvas_size, "resize did not end");
        };
        apply();
        require(a.project.active().document->data.base.width() == 280 &&
                    a.project.drawing(light).document->data.base.width() == 300,
                "wrong canvas resized");
        action();
        require(a.project.active().document->data.base.width() == 300 && count() == 2, "canvas undo lost drawing");
        action();
        require(count() == 1, "erase across resize");
        action(true);
        action(true);
        require(a.project.active().document->data.base.width() == 280 && count() == 2, "canvas redo order");
        stage = "one atomic resize for the cut";
        a.dispatch_shortcut("STUDIO_ALL_CANVAS_SIZES");
        layout();
        s().set_text(39021, "352");
        s().set_text(39022, "240");
        apply();
        for (const auto& d : a.project.drawings())
            require(d.document->data.base.width() == 352 && d.document->data.base.height() == 240, "missed cel");
        action();
        require(a.project.active().document->data.base.width() == 280 &&
                    a.project.drawing(light).document->data.base.width() == 300,
                "did not restore per-cel sizes");
        stage = "drawing record export across resolution changes";
        a.export_recording(tmp / "recording.mp4");
        const auto job = a.movies.status();
        while (a.movies.busy()) {
            a.poll_movies();
            std::this_thread::yield();
        }
        require(job && job->state == MovieStatus::State::Complete && job->frames == record->count() &&
                    fs::exists(job->file),
                "recording export failed");
        a.menu_action("RECORD/clear");
        layout();
        click(15902);
        require(record->count() > 0, "dismissing clear erased the video");
        a.menu_action("RECORD/clear");
        layout();
        click(15904);
        await();
        require(!record->count() && count() == 2, "clearing video affected drawing");
        a.menu_action("RECORD/enable");
        await();
        a.preferences_.history = previous;
        a.configure_history();
        a.settings_page = old_tab;
        a.opts.settings = file;
    }
    void create_formats() {
        stage = "new cut timebase, formats and animation paper";
        auto select = [&](Id id, double n) {
            s().set_value(id, n);
            auto callback = s().get(id).on_event;
            callback(s(), id, {Input::Change});
            if (a.rebuild)
                layout();
        };
        auto type = [&](Id id, std::string value) {
            s().set_text(id, std::move(value));
            auto callback = s().get(id).on_event;
            callback(s(), id, {Input::Change});
        };
        for (auto format : {2, 3, 1}) {
            a.new_dialog();
            a.cut.fields = {"New-" + std::to_string(format), "1", "1", "320", "180", "200", "24", "180", "1", "2", "2"};
            a.cut.parent = tmp;
            layout();
            select(15906, format);
            select(15953, 1);
            require(a.cut.fields[11] == "7" && a.cut.fields[12] == "12", "seconds-plus-frames conversion");
            type(15946, "30");
            require(a.cut.duration_frames() == 222, "fps did not change timecode");
            type(15946, "24");
            type(15951, "0");
            type(15952, "12");
            select(15953, 0);
            require(a.cut.fields[7] == "12", "fractional second lost");
            select(15953, 1);
            if (format == 2)
                image("new-seconds-frames");
            click(15955);
            click(39107);
            type(39122, "400");
            type(39123, "190");
            type(39126, "30");
            type(39127, "40");
            type(39128, "30");
            type(39129, "20");
            click(39108);
            a.advance_switches(Clock::now() + 1s);
            if (format == 2)
                image("paper-frames");
            click(39102);
            require(a.cut.page == CutPage::Create && a.cut.frames_on_paper, "frame settings not returned to new cut");
            click(15904);
            require(a.opening.valid(), "new format rejected");
            a.opening.wait();
            a.idle();
            layout();
            wait_for_drawings();
            auto file = a.project.source_path();
            require(a.project.sheet() && a.project.frame_count() == 12 && a.project.animation_paper() &&
                        a.project.active().document->data.base.width() == 460 &&
                        a.project.active().document->data.base.height() == 250 &&
                        (format == 3 ? fs::is_directory(file) : file.extension() == (format == 2 ? ".zip" : ".clip")),
                    "created wrong paper size or kind");
            auto result = Project::open(file);
            require(result.animation_paper() && result.animation_paper()->action &&
                        result.animation_paper()->margins[1] == 40 && result.animation_paper()->width == 320 &&
                        result.animation_paper()->drawing_width == 400,
                    "paper frames lost after reopening");
            require(a.dispatch_shortcut("STUDIO_ANIMATION_PAPER"), "open animation settings");
            layout();
            type(39127, "41");
            click(39102);
            if (a.canvas_size && a.canvas_size->task.valid())
                a.canvas_size->task.wait();
            a.poll_canvas_size();
            require(a.project.animation_paper()->margins[1] == 41 &&
                        a.project.active().document->data.base.height() == 251,
                    "margin edit did not resize");
            a.save_all();
            while (a.writing() || a.cut.job.valid()) {
                a.poll_checkpoint();
                a.finish_saves();
                a.finish_publish();
                std::this_thread::yield();
            }
            auto updated = Project::open(file);
            require(updated.animation_paper() && updated.animation_paper()->margins[1] == 41 &&
                        updated.active().document->data.base.height() == 251,
                    "edited margin not saved to original");
            layout();
        }
    }
    void save_vector_move() {
        stage = "save during a staged vector transform";
        auto file = tmp / "moving-lines.dga";
        auto example = example_cut();
        example.save(example.active_id(), file);
        a.load(Project::open(file));
        layout();
        wait_for_drawings();
        auto& d = *a.project.active().document;
        auto area = rectangle_selection({253, 100, 450, 274}, {}, {960, 540});
        d.set_region_selection(area);
        a.begin_transform(false);
        await_transform();
        require(a.free_transform.has_value(), "transform not open");
        auto box = a.free_transform->original;
        box.content = Homography::translate(9, 5);
        a.set_transform_box(box);
        a.accept_transform();
        a.menu_action("FILE_SAVE");
        require(a.free_transform && a.free_transform->committing && !a.writing(),
                "save captured the pre-transform image");
        await_transform();
        while (a.writing() || a.shadows.busy()) {
            a.poll_shadows(a);
            a.finish_saves();
            std::this_thread::yield();
        }
        const auto reopened = Project::open(file);
        require(!d.modified() && a.save_error.empty() && d.can_undo() &&
                    reopened.active().document->data.layers.at(d.data.current_layer).specific ==
                        d.data.layers.at(d.data.current_layer).specific,
                "queued save missed the accepted transform");
    }
    void projected_canvas() {
        stage = "interactive selection perspective";
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        a.load(example_cut());
        a.hide_panels = true;
        a.reset_view();
        layout();
        wait_for_drawings();
        auto& d = *a.project.active().document;
        const auto before = d.data.layers.at(d.data.current_layer).specific;
        const auto first = a.project.key(a.project.active_id());
        const auto area = rectangle_selection({253, 100, 450, 274}, {}, {960, 540});
        d.set_region_selection(area);
        a.menu_action("STUDIO_FREE_TRANSFORM");
        await_transform();
        require(a.free_transform && a.free_transform->preview.mask && a.free_transform->preview.source,
                "missing selection preview");
        const auto controls = a.transform_handles();
#ifdef __APPLE__
        constexpr unsigned primary = ui::Command;
#else
        constexpr unsigned primary = ui::Control;
#endif
        require(a.keys.transform_frame_mask == a.keys.modifiers(ui::Alt) &&
                    a.keys.transform_points_mask == a.keys.modifiers(primary) &&
                    a.keys.transform_ring_mask == a.keys.modifiers(primary),
                "incorrect platform transform modifiers");
        const auto eraser = std::string(a.keys.current(Tool::Eraser));
        a.keys.assign({0, 0, a.keys.modifiers(primary), tool_tag(Tool::Eraser), {}, eraser});
        a.keys.assign({0, 0, 8, tool_tag(Tool::Hand)});
        auto body = controls[10];
        body.x += 48;
        auto beforePan = a.pan;
        key(Key::Space);
        pointer(Input::Down, Device::Mouse, body);
        require(a.dragging && a.navigation == App::Navigation::Pan && !a.free_transform->drag,
                "selection swallowed the global hand modifier");
        pointer(Input::Move, Device::Mouse, {body.x + 35, body.y + 15});
        pointer(Input::Up, Device::Mouse, {body.x + 35, body.y + 15});
        ui::Event upSpace{Input::KeyUp, Device::Keyboard};
        upSpace.key = Key::Space;
        a.keyboard(upSpace);
        require(a.pan == P{beforePan.x + 35, beforePan.y + 15} && !a.space_held &&
                    a.free_transform->box.content == Homography{},
                "hand drag altered the selected art");
        a.pan = beforePan;
        ui::Event press{Input::Down, Device::Pen, 1};
        press.position = body;
        press.modifiers = primary;
        press.button = 1;
        press.pressure = .75f;
        s().dispatch(press);
        require(a.gesture && a.effective_tool == Tool::Eraser && a.contact_subtool == eraser && !a.free_transform->drag,
                "modified body drag did not reach the configured eraser subtool");
        s().cancel_capture();
        require(!a.gesture && a.free_transform && a.project.current(first),
                "cancelled temporary eraser changed selection");
        auto move = [&](P start, P end, Device device = Device::Mouse, unsigned modifiers = 0) {
            require(s().hit(start) == Canvas, "transform handle is covered");
            ui::Event down{Input::Down, device, 1};
            down.button = 1;
            down.position = start;
            down.modifiers = modifiers;
            s().dispatch(down);
            require(a.free_transform && a.free_transform->drag, "no transform drag");
            // The key can be released before the pen leaves the tablet.
            pointer(Input::Move, device, end);
            pointer(Input::Up, device, end);
            require(a.free_transform && !a.free_transform->drag, "transform drag did not release");
        };
        for (unsigned i = 0; i < 8; ++i) {
            auto at = controls[i];
            move(at, {at.x + 18, at.y + 9}, Device::Touch);
            const auto& m = a.free_transform->box.content.m;
            require(m[0] != 1 && m[0] == m[4] && !m[1] && !m[3] && !m[6] && !m[7],
                    "plain handle drag must scale both axes uniformly");
            click(24304);
        }
        move(controls[10], {controls[10].x + 27, controls[10].y + 33});
        require(a.transform_handles()[0] == controls[0] && a.transform_handles()[10] != controls[10] &&
                    a.free_transform->box.content == Homography{},
                "ordinary pivot changed the selection frame");
        click(24304);
        move(controls[0], {controls[0].x + 37, controls[0].y + 22}, Device::Pen, ui::Alt);
        require(a.transform_handles()[0] != controls[0] && a.free_transform->box.content == Homography{},
                "Alt let go before the pen changed selected art");
        click(24304);
        click(24305);
        move(controls[0], {controls[0].x + 37, controls[0].y + 22}, Device::Touch);
        require(a.transform_handles()[1] == controls[1] && a.transform_handles()[3] == controls[3],
                "touch handle editing scaled the entire box");
        click(24304);
        auto knob = controls[9];
        move(knob, {knob.x - 89, knob.y - 8});
        require(a.free_transform->box.content == Homography{} && a.transform_handles()[0] != controls[0],
                "frame orientation changed the paper");
        auto blue = a.transform_handles()[8];
        move(blue, {blue.x + 55, blue.y + 12});
        require(a.free_transform->box.content != Homography{}, "blue handle did not rotate contents");
        click(24304);
        click(24301);
        auto pick = controls[10];
        pick.x += 50;
        move(pick, {pick.x + 52, pick.y + 30});
        require(a.free_transform->box.content == Homography{} && a.transform_handles()[10].x > controls[10].x,
                "frame only changed contents or lost pivot");
        key(Key::Escape);
        require(!a.free_transform && a.project.current(first) && d.region_selection == area &&
                    d.data.layers.at(d.data.current_layer).specific == before,
                "cancel changed the drawing");
        a.keys.transform_mode = 4;
        a.select_tool(Tool::Transform);
        await_transform();
        require(a.free_transform && a.free_transform->preview.hull.size() == 4, "tool did not create box");
        auto tl = a.transform_handles()[0];
        move(tl, {tl.x + 115, tl.y + 60}, Device::Mouse, primary);
        auto data = a.free_transform->preview.source;
        require(std::ranges::any_of(data->rgba, [](auto n) { return n != 0; }), "empty preview of nonempty drawing");
        auto perspective = a.free_transform->box.content;
        require(perspective.m[6] || perspective.m[7], "independent corner lost perspective");
        auto target = a.transform_handles()[2];
        move(target, {target.x - 34, target.y + 20}, Device::Mouse, primary);
        require(data == a.free_transform->preview.source && a.project.current(first),
                "moving recomputed frozen artwork or committed early");
        image("free-selection");
        // A change of pose while a calculation is running must invalidate
        // only that result. The source selection stays usable for the retry.
        const auto final_pose = a.free_transform->box;
        a.free_transform->settle_after = Clock::now() - 1ms;
        a.poll_transform();
        require(a.free_transform->calculating.has_value(), "idle handle did not prepare the selection");
        a.set_transform_box(a.free_transform->original);
        await_transform();
        require(!a.free_transform->staged.valid() && a.project.current(first), "abandoned pose became live");
        a.set_transform_box(final_pose);
        a.free_transform->settle_after = Clock::now() - 1ms;
        a.poll_transform();
        await_transform();
        require(a.free_transform->staged.valid() && a.project.current(first) && d.region_selection == area &&
                    d.data.layers.at(d.data.current_layer).specific == before,
                "preparing a settled pose modified the drawing");
        click(24303);
        require(!a.transform_jobs.empty() && a.transform_jobs.back().render.wait_for(0ms) == std::future_status::ready,
                "applying a settled pose started another calculation");
        a.poll_transform();
        layout();
        s().invalidate();
        auto applying = s().paint(1);
        require(a.applied_transform && std::ranges::any_of(applying.draws, [&](auto& op) { return op.image == data; }),
                "last preview vanished before the new drawing arrived");
        wait_for_drawings();
        s().invalidate();
        auto finished = s().paint(1);
        require(!a.applied_transform &&
                    std::ranges::none_of(finished.draws, [&](auto& op) { return op.image == data; }),
                "preview stayed over the final drawing");
        require(!a.free_transform && d.data.layers.at(d.data.current_layer).specific != before &&
                    d.region_selection != area && d.can_undo(),
                "accept did not transform artwork and mask");
        const auto changed = d.data.layers.at(d.data.current_layer).specific;
        auto restored = decode_cel(encode_cel(d.data, SavePolicy::LegacyCanonical, false));
        auto& layer = restored.layers.at(restored.current_layer);
        require(!vector_line_plane_references(layer.planes.at(layer.current_plane)).empty(),
                "DGA round trip lost projected lines");
        a.command(RETAS_UNDO);
        require(d.data.layers.at(d.data.current_layer).specific == before && d.region_selection == area,
                "one undo did not restore original geometry and selection");
        a.command(RETAS_REDO);
        require(d.data.layers.at(d.data.current_layer).specific == changed, "perspective redo failed");
        a.command(RETAS_UNDO);
        layout();
        stage = "editable subtool after an unapplied transform";
        wait_for_drawings();
        a.begin_transform(false);
        await_transform();
        move(body, {body.x + 12, body.y + 15});
        const auto& art = a.free_transform->preview;
        std::optional<P> mark;
        for (int y = 0; !mark && y < art.bounds.height; ++y)
            for (int x = 0; x < art.bounds.width; ++x) {
                if (!art.source->rgba[4 * (y * art.bounds.width + x) + 3])
                    continue;
                auto p = (a.transform_view() * a.free_transform->box.content)
                             .map({art.bounds.x + x + .5, art.bounds.y + y + .5});
                press.position = {float(p.x), float(p.y)};
                if (a.transform_target(press) == TransformBox::Handle::Translate) {
                    mark = press.position;
                    break;
                }
            }
        require(mark.has_value(), "no visible transformed stroke to erase");
        s().dispatch(press);
        require(a.releasing() && a.free_transform->after_commit, "first edit packet not held during projection");
        pointer(Input::Move, Device::Pen, {mark->x + 8, mark->y + 4});
        pointer(Input::Up, Device::Pen, {mark->x + 16, mark->y + 7});
        require(!a.releasing() && !a.free_transform && !s().captured() && a.deferred.empty() &&
                    a.effective_tool == Tool::Eraser && a.contact_subtool == eraser,
                "modifier handoff lost the eraser or left a stuck capture");
        auto erased = d.data.layers.at(d.data.current_layer).specific;
        a.command(RETAS_UNDO);
        require(d.data.layers.at(d.data.current_layer).specific != erased && d.region_selection != area,
                "temporary tool did not erase the displayed stroke in a separate edit");
        a.command(RETAS_UNDO);
        require(d.region_selection == area && d.data.layers.at(d.data.current_layer).specific == before,
                "undo after temporary tool did not restore the original selected art");
        layout();
        a.begin_transform(false);
        await_transform();
        move(tl, {tl.x + 30, tl.y + 10});
        a.accept_transform();
        a.cancel_transform();
        await_transform();
        require(d.data.layers.at(d.data.current_layer).specific == before, "late completion overwrote a cancel");
        d.set_region_selection(cleared_selection());
        stage = "light table proxy, ring controls and reordering";
        const auto cells = a.project.drawings();
        a.project.reference(std::array{cells[1].id, cells[2].id}, ReferenceScope::Drawing);
        a.project.reference(std::array{cells[4].id}, ReferenceScope::Shared);
        auto local = a.project.references(ReferenceScope::Drawing);
        auto shared = a.project.references(ReferenceScope::Shared);
        a.check_light(local[0]);
        a.check_light(shared[0]);
        const auto serial = a.project.light_revision();
        a.pan = {43, 32};
        layout();
        key(Key('L'));
        await_transform();
        require(a.options.tool == Tool::LightMove && a.free_transform && a.free_transform->lighting() &&
                    !s().contains(24305) && s().contains(24306),
                "L did not select the constrained light table tool");
        auto q = a.transform_handles();
        require(std::hypot(q[10].x - center(a.canvas_view).x, q[10].y - center(a.canvas_view).y) < .01f,
                "reference proxy not centered in the viewport");
        move(q[10], {q[10].x + 30, q[10].y - 16}, Device::Pen);
        auto shifted = a.transform_handles();
        require(std::abs(shifted[0].x - q[0].x - 30) < .01f && std::abs(shifted[0].y - q[0].y + 16) < .01f &&
                    a.free_transform->box.content == Homography{},
                "moving proxy cross changed reference contents");
        auto at = shifted[10];
        at.x += 42;
        move(at, {at.x - 30, at.y + 16}, Device::Pen, ui::Alt);
        auto h = a.transform_handles();
        require(std::hypot(h[10].x - q[10].x, h[10].y - q[10].y) < .01f &&
                    a.free_transform->box.content == Homography{},
                "Alt proxy drag lost the linked center");
        auto* light_slot = a.keys.ensure_slot(Tool::LightMove, a.options);
        light_slot->configure(*recipe("view/light"), Form::Horizontal);
        auto grab = q[10];
        grab.x += 42;
        move(grab, {grab.x + 15, grab.y + 29}, Device::Pen);
        auto limited = a.transform_handles();
        require(std::abs(limited[10].x - q[10].x - 15) < .01 && std::abs(limited[10].y - q[10].y) < .01,
                "reference tool ignored horizontal motion");
        move({grab.x + 15, grab.y}, {grab.x, grab.y + 19}, Device::Pen);
        light_slot->restore_output();
        const auto radius = q[10].y - q[8].y;
        move(q[8], {q[10].x, q[10].y - radius * .79f}, Device::Pen, primary);
        const auto scaled = a.free_transform->box.content;
        require(std::abs(scaled.m[0] - .79) < .0001 && !scaled.m[1] && scaled.m[4] == scaled.m[0],
                "modified rim drag must use radius, without rotation");
        auto smaller = a.transform_handles();
        move(smaller[8], {smaller[8].x + 50, smaller[8].y + 9}, Device::Touch);
        auto rotated = a.free_transform->box.content;
        require(rotated.m[1] && rotated.m[1] == -rotated.m[3] &&
                    std::abs(std::hypot(rotated.m[0], rotated.m[1]) - .79) < .0001,
                "rim rotation also scaled the image");
        auto corner = a.transform_handles()[0];
        move(corner, {corner.x + 18, corner.y + 8}, Device::Pen, primary);
        const auto combined = a.free_transform->box.content.m;
        require(combined[0] == combined[4] && combined[1] == -combined[3] && !combined[6] && !combined[7],
                "light table accepted a perspective or nonuniform resize");
        image("free-light");
        auto placed = a.project.light_revision();
        require(placed > serial && a.project.references(ReferenceScope::Drawing).front() ==
                                       local.front().transformed(a.free_transform->box.content),
                "light proxy did not update live reference properties");
        require(!s().contains(24303), "placement should not require an Apply button");
        key(Key::Escape);
        require(!a.free_transform && a.project.light_revision() == placed, "Escape undid a completed reference drag");
        auto mapped = a.project.references(ReferenceScope::Drawing);
        require(mapped[0].pose != local[0].pose && mapped[0].warp == local[0].warp && mapped[1] == local[1] &&
                    a.project.references(ReferenceScope::Shared).front().pose == mapped.front().pose &&
                    d.data.layers.at(d.data.current_layer).specific == before,
                "group transformed a nonmember or source");
        a.hide_panels = false;
        a.reset_view();
        a.select_tool(Tool::Pen);
        StudioLayout layout_only;
        auto table = layout_only.make(Panel::LightTable);
        layout_only.dock.dock(table, ui::DockLayout::document, ui::DockEdge::Right, .31f);
        a.choose_layout(std::move(layout_only));
        layout();
        auto field = [&](ui::Id local_id) { return a.panels.control(table, local_id).value(); };
        const ui::Id row = ui::Id{1} << 40;
        auto drag = [&](P from, P to) {
            pointer(Input::Down, Device::Touch, from);
            pointer(Input::Move, Device::Touch, to);
            pointer(Input::Up, Device::Touch, to);
            layout();
        };
        auto from = center(s().bounds(field(row + 1)));
        auto dest = center(s().bounds(field(row + 17)));
        dest.y += 14;
        drag(from, dest);
        auto result = a.project.references(ReferenceScope::Drawing);
        require(result.size() == 2 && result[1] == mapped[0] && result[0] == mapped[1],
                "reference reorder dropped pose");
        auto to = center(s().bounds(field(18467)));
        drag(center(s().bounds(field(row + 17))), to);
        auto both = a.project.references(ReferenceScope::Shared);
        require(both.size() == 2 && both.back().id == mapped[0].id && both.back().warp == mapped[0].warp &&
                    a.checked_lights.contains({ReferenceScope::Shared, mapped[0].id}) &&
                    a.project.references(ReferenceScope::Drawing).size() == 1,
                "light table cross-list transfer");
        click(field(20422));
        require(a.free_transform && a.free_transform->lights.size() == 2, "light panel shortcut lost checked group");
        a.panels.layout.panels.at(table).light_detail[1] = both.front().id;
        layout();
        constexpr auto shared_row = (ui::Id{1} << 40) + (ui::Id{1} << 32);
        auto center_point = a.transform_handles()[10];
        auto inside = center_point;
        inside.x += 41;
        const auto dx = 21.f;
        pointer(Input::Down, Device::Pen, inside);
        pointer(Input::Move, Device::Pen, {inside.x + dx, inside.y + 18});
        auto live = a.project.references(ReferenceScope::Shared);
        require(live[0].pose.x != both[0].pose.x && live[0].pose.y != both[0].pose.y &&
                    live[1].pose.x != both[1].pose.x && live[1].pose.y != both[1].pose.y &&
                    std::abs(std::stod(s().get(field(shared_row + 14)).text) - live[0].pose.x) < .001 &&
                    std::abs(std::stod(s().get(field(shared_row + 15)).text) - live[0].pose.y) < .001,
                "X/Y fields did not follow both live placements");
        pointer(Input::Up, Device::Pen, {inside.x + dx, inside.y + 18});
        require(std::abs(a.transform_handles()[10].x - center_point.x - dx) < .01,
                "moving the proxy left the rotation center behind");
        layout();
        auto rim = a.transform_handles()[8];
        click(24306);
        move(rim, {rim.x, rim.y + 20}, Device::Touch);
        require(std::abs(std::stod(s().get(field(shared_row + 7)).text) -
                         100 * std::hypot(a.project.references(ReferenceScope::Shared)[0].pose.a,
                                          a.project.references(ReferenceScope::Shared)[0].pose.b)) < .001,
                "touch rim scale did not update numeric scale");
        image("light-values");
        const auto scaled_refs = a.project.references(ReferenceScope::Shared);
        require(scaled_refs != both && !s().contains(24303), "light drag was not applied on release");
        click(24302);
        require(!a.free_transform && a.project.references(ReferenceScope::Shared) == scaled_refs,
                "dismissing the proxy lost live placement");
        a.choose_layout(StudioLayout::standard());
        layout();
        const auto toolbar = a.panels.layout.first(Panel::Tools);
        const auto button = a.panels.control(toolbar, ToolStart + unsigned(Tool::LightMove));
        require(button && s().get(*button).enabled, "L tool missing from the tool strip");
        click(*button, Device::Mouse);
        require(a.free_transform && a.free_transform->lighting(), "toolbar did not enter the L tool");
        auto center2 = a.transform_handles()[10];
        center2.y += 38;
        move(center2, {center2.x + 23, center2.y + 18});
        auto changedRefs = a.project.references(ReferenceScope::Shared);
        a.select_tool(Tool::Pen);
        require(!a.free_transform && changedRefs != scaled_refs &&
                    a.project.references(ReferenceScope::Shared) == changedRefs,
                "switching back to the pen lost the light placement");
    }
    void quick_drafts() {
        stage = "quick draft from the playhead";
        a.load(cut());
        a.set_compact(true);
        layout();
        wait_for_drawings();
        const auto at = a.frame, count = a.project.drawings().size();
        const auto original = a.project.resolve(animation, 0, at);
        auto& prefs = a.preferences_.liquid;
        prefs.draft = DraftAction::Switch;
        key(Key('D'), ui::Shift);
        layout();
        wait_for_drawings();
        require(a.draft_row && a.project.draft_only(a.project.active_id()) && a.frame == at &&
                    a.project.drawings().size() == count + 1,
                "shortcut did not create a draft");
        const auto id = a.project.active_id();
        auto& doc = *a.project.active().document;
        const auto layers = doc.data.layers.size();
        a.seek_timeline(0, at);
        layout();
        auto orb = a.add_quick_orb(OrbRole::Draft, center(a.canvas_view));
        a.orb_action(orb);
        layout();
        require(a.project.active_id() == id && doc.data.layers.size() == layers,
                "orb did not return to existing draft");
        prefs.draft = DraftAction::Layer;
        a.quick_draft(at);
        layout();
        require(doc.data.layers.size() == layers + 1 && a.project.active_id() == id, "quick draft layer not created");
        prefs.draft = DraftAction::Track;
        prefs.draft_swipe = true;
        auto p = center(a.canvas_view);
        p.y += 100;
        std::array<P, 3> fingers{{p, {p.x + 25, p.y}, {p.x - 25, p.y}}};
        auto up = fingers;
        for (auto& point : up)
            point.y -= 70;
        a.touch_gesture({Input::Down, fingers, fingers, 0ms});
        a.touch_gesture({Input::Move, fingers, up, 60ms});
        a.touch_gesture({Input::Up, fingers, up, 120ms});
        layout();
        require(a.project.draft_tracks().size() == 2 && a.project.active_id() != id &&
                    a.project.resolve(animation, 0, at) == original,
                "three-finger swipe missed the new draft track");
        prefs.draft_swipe = false;
        a.touch_gesture({Input::Down, fingers, fingers, 0ms});
        a.touch_gesture({Input::Up, fingers, up, 120ms});
        require(a.project.draft_tracks().size() == 2, "turned-off draft gesture still ran");
        prefs.draft_swipe = true;
        prefs.draft = DraftAction::Switch;
    }
    void exercise() {
        welcome();
        brush_layers();
        brush_tests();
        pressure_tests();
        tablet_switching();
        pen_diagnostics();
        physical_width();
        dock_navigation();
        gesture_view_anchor();
        navigation_input();
        clear_keys();
        outline_tests();
        close_tab();
        compact_keys();
        workspace_swipe();
        gesture_tests();
        surface();
        bubbles();
        xsheet();
        input();
        fractional_screen();
        panels();
        delivery();
        alignment();
        layers();
        typed_layers();
        add_plane();
        new_working_cut();
        edit_saves();
        save_during_contact();
        save_drawing_and_mapping();
        film_drop();
        film_tracks();
        line_batch();
        production_tools();
        paper_actions();
        advanced_selection();
        sheet_image_fixture();
        project_files();
        unlink_files_and_cancel_exposures();
        splitter_cursors();
        movie_controls();
        frame_guides();
        finish_controls();
        reference_library();
        timeline_navigation();
        drag_time();
        dense_timeline();
        checked_fill();
        ink_history_preview();
        outside_paper();
        correction_clear();
        implicit_canvas();
        line_selection_modes();
        video_holds();
        playback_defaults();
        evicted_playback();
        playback_tests();
        assignments();
        transfer_order();
        documents();
        choose_delivery_tracks();
        automatic_originals();
        track_preview_controls();
        combined_timeline();
        correction_tools();
        point_controls();
        view_routes();
        eraser_controls();
        eraser_materials();
        positioned_input();
        special_drawing_tools();
        save_vector_move();
        projected_canvas();
        display_controls();
        workspace_appearance();
        sync_and_order();
        playback_key_scope();
        folders_and_mattes();
        layer_controls();
        tip_size_feedback();
        modifier_orb();
        pick_by_sweeping();
        editable_processing();
        tool_manager();
        standard_flipper();
        compact_flipper();
        flipper_targets();
        flipper_exposures();
        shelf_tools();
        scroll_satellites();
        persistent_satellites();
        settings_controls();
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        a.keys = InputProfile::read({}, a.options);
        quick_drafts();
        a.set_compact(false);
        a.choose_layout(StudioLayout::standard());
        auto fixture = cut();
        auto path = tmp / "roundtrip.dga";
        fixture.save(fixture.active_id(), path);
        a.load(Project::open(path));
        layout();
        wait_for_drawings();
        drawing_targets();
        paper_presets();
        clip_workflow();
    }
};
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc < 2)
            return 2;
        Temporary temp;
        Options o;
        o.worker = fs::absolute(argv[1]);
        o.settings = temp.path / "settings.json";
        if (argc == 5 && std::string_view(argv[2]) == "--brushes")
            o.brushes = fs::absolute(argv[3]);
        const bool windows = argc == 3 && std::string_view(argv[2]) == "--windows";
        unsigned window_step{};
        auto next_window_step = Clock::now();
        const bool measure_open = argc == 4 && std::string_view(argv[2]) == "--open";
        Clock::time_point start;
        bool loaded{}, first_frame{}, first_ink{};
        auto report = [&](const char* milestone) {
            std::cout << milestone << " " << std::chrono::duration<double, std::milli>(Clock::now() - start).count()
                      << " ms" << std::endl;
        };
        const bool on_sheet = argc == 6 && std::string_view(argv[2]) == "--motion";
        const bool on_dual = argc == 4 && std::string_view(argv[2]) == "--dual-gallery";
        const bool on_clip_media = argc == 5 && std::string_view(argv[2]) == "--clip-media";
        const bool on_material = argc == 5 && std::string_view(argv[2]) == "--clip-material";
        const bool on_erasers = argc >= 5 && std::string_view(argv[2]) == "--eraser-tools";
        const bool on_objects = argc == 4 && std::string_view(argv[2]) == "--objects";
        const bool on_views = (argc == 4 || argc == 5) && std::string_view(argv[2]) == "--view-tools";
        const bool on_catalog = argc == 4 && std::string_view(argv[2]) == "--catalog";
        const bool on_files = argc == 4 && std::string_view(argv[2]) == "--files";
        const bool on_text = argc == 4 && std::string_view(argv[2]) == "--text";
        const bool on_paths = argc == 4 && std::string_view(argv[2]) == "--paths";
        const bool on_detail = argc == 4 && std::string_view(argv[2]) == "--detail";
        const bool on_edits = (argc == 3 || argc == 4) && std::string_view(argv[2]) == "--edits";
        const bool on_stage = argc == 4 && std::string_view(argv[2]) == "--stage-ui";
        const bool on_open_ui = argc == 4 && std::string_view(argv[2]) == "--open-ui";
        const bool on_play_ui = argc == 4 && std::string_view(argv[2]) == "--play-ui";
        const bool on_controls = argc == 4 && std::string_view(argv[2]) == "--controls";
        const bool on_orbs = argc == 4 && std::string_view(argv[2]) == "--orbs";
        const bool on_desk = argc == 4 && std::string_view(argv[2]) == "--desk";
        const bool on_workspace = argc == 4 && std::string_view(argv[2]) == "--workspace";
        const bool on_vectors = argc == 5 && std::string_view(argv[2]) == "--vector-tools";
        const bool on_tools = argc == 5 && std::string_view(argv[2]) == "--tools";
        const bool on_sut = argc >= 5 && std::string_view(argv[2]) == "--sut";
        const bool on_links = argc == 6 && std::string_view(argv[2]) == "--stage-library";
        const bool on_pages = argc == 5 && std::string_view(argv[2]) == "--sheet-pages";
        const bool on_sample = argc == 5 && std::string_view(argv[2]) == "--drawing";
        const bool on_proof = argc == 5 && std::string_view(argv[2]) == "--proof";
        if (on_sample)
            o.input = fs::absolute(argv[4]);
        App app(o);
        if (const char* limit = std::getenv("RETAS_TEST_CACHE_MIB"); limit && on_sheet) {
            auto& policy = app.preferences_.cache_policy;
            policy.film = policy.exposures = policy.thumbnails = std::stoull(limit) * 1024 * 1024;
            policy.directory = temp.path;
        }
        Run r{app, temp.path,
              (on_edits && argc == 3) || on_dual                     ? fs::path{}
              : on_sheet || on_links                                 ? fs::path(argv[5])
              : on_pages || on_proof || on_clip_media || on_material ? fs::path(argv[4])
              : on_open_ui || on_play_ui || on_controls || on_orbs || on_sut || on_tools || on_vectors || on_views || on_objects ||
                      on_erasers || on_workspace || on_desk || on_stage || on_edits || on_files || on_detail ||
                      on_catalog || on_paths || on_text
                  ? fs::path(argv[3])
              : !o.brushes.empty()     ? fs::path(argv[4])
              : argc > 2 && !on_sample ? fs::path(argv[2])
                                       : fs::path{}};
        ui::Callbacks cb;
        cb.start = [&](auto& w) {
            app.initialize_window(w);
            if (measure_open) {
                start = Clock::now();
                app.open(argv[3]);
                return;
            }
            app.load(on_sheet || on_sample || on_pages || on_links || on_proof || on_clip_media || on_material
                         ? Project::open(argv[3])
                         : cut());
#ifdef __APPLE__
            if (windows) {
                auto cfg = app.profile;
                cfg.working = stock_profile(StockProfile::DisplayP3);
                app.apply_color_profile(std::move(cfg));
            }
#endif
        };
        if (windows) {
            cb.prepare_panel_frame = [&](auto& win, ui::Id id, ui::Frame& frame, bool changed) {
                require(win.surface_scale(id) == frame.scale, "wrong detached backing scale");
                app.prepare_frame(frame, id, changed);
                if (changed) {
                    std::cout << "PANEL " << id << " DENSITY " << frame.scale;
#ifdef __APPLE__
                    auto monitor = win.surface_profile(id);
                    std::cout << " SCREEN " << icc_name(monitor);
                    require(app.surface_colors.at(id).monitor == monitor, "external panel has main monitor ICC");
#endif
                    std::cout << std::endl;
                }
            };
        }
        cb.layout = [&](auto&) { app.rebuild = true; };
        if (measure_open)
            cb.presented = [&](auto&, const auto&) {
                if (!loaded || first_frame)
                    return;
                report("PRESENTED");
                first_frame = true;
            };
        cb.idle = [&](auto& w) {
            app.idle();
            if (measure_open) {
                if (app.opening.valid())
                    return;
                if (!loaded) {
                    if (!app.project.sheet())
                        throw std::runtime_error(app.status);
                    loaded = true;
                    report("OPEN");
                    auto list = app.project.drawings();
                    std::cout << "DRAWINGS " << list.size() << " REFERENCES "
                              << std::ranges::count_if(list, [](auto& d) { return d.reference_only; }) << std::endl;
                    if (app.project.blank()) {
                        auto count = std::size_t(app.project.sheet()->data().general.frame_count);
                        for (std::size_t f = 0; f < count; ++f) {
                            if (app.project.resolve(app.bank, app.track, f)) {
                                app.seek(f);
                                break;
                            }
                        }
                    }
                }
                if (!first_ink && app.project.active_id() && app.cache.at(app.project.active_id()).picture) {
                    first_ink = true;
                    report("FULL_RESOLUTION");
                }
                if (first_frame && app.requested.empty() && app.prepared.size() == app.project.drawings().size()) {
                    report("WARM");
                    std::cout << "ERRORS " << app.preview_usage().errors << std::endl;
                    w.close();
                }
                return;
            }
            if (!app.brush_book.ready || translations().pending() || !app.requested.empty() || app.rebuild ||
                (!on_sheet && !on_pages && app.paper.empty()))
                return;
            try {
                if (windows) {
                    if (Clock::now() < next_window_step)
                        return;
                    r.native_panels(window_step++);
                    next_window_step = Clock::now() + 500ms;
                    if (window_step < 5)
                        return;
                } else if (argc == 3 && std::string_view(argv[2]) == "--clip") {
                    r.captures.clear();
                    r.track_preview_controls();
                    r.dense_timeline();
                    r.projected_canvas();
                    r.light_properties();
                    r.material_layers();
                    r.paper_presets();
                    r.clip_workflow();
                } else if (on_dual)
                    r.dual_gallery(fs::absolute(path_of(argv[3])));
                else if (on_clip_media)
                    r.clip_media_controls();
                else if (on_material)
                    r.clip_image_material();
                else if (on_proof)
                    r.drawing_proof();
                else if (on_links)
                    r.stage_library(fs::absolute(path_of(argv[4])));
                else if (on_sheet)
                    r.sheet_playback(std::stoul(argv[4]));
                else if (on_erasers)
                    r.eraser_materials({argv + 4, std::size_t(argc - 4)});
                else if (on_objects) {
                    r.point_controls();
                    r.vector_owners();
                    r.advanced_selection();
                    r.object_targets();
                } else if (on_views)
                    r.view_routes(argc == 5 ? argv[4] : nullptr);
                else if (on_catalog)
                    r.local_tools();
                else if (on_text) {
                    r.special_drawing_tools();
                    r.styled_letters();
                } else if (on_paths) {
                    r.positioned_input();
                    r.layer_motion();
                    r.light_properties();
                    r.material_layers();
                } else if (on_files) {
                    r.root_artwork();
                    r.project_files();
                    r.unlink_files_and_cancel_exposures();
                    r.combined_timeline();
                } else if (on_detail) {
                    r.tool_detail();
                    r.shelf_tools();
                    r.line_selection_modes();
                    app.load(cut());
                    r.layout();
                    r.wait_for_drawings();
                    r.outline_tests();
                } else if (on_edits) {
                    r.canvas_and_records();
                    r.non_canvas_history();
                    r.create_formats();
                    r.reference_library();
                    r.export_names();
                    r.line_batch();
                    r.local_browser();
                } else if (on_stage) {
                    r.camera_controls();
                    r.browse_layered_reference();
                    r.dual_gallery(r.tmp / "subview.clip");
                    r.first_clip_timeline();
                } else if (on_open_ui) {
                    r.documents();
                    r.independent_document();
                    r.compact_progress();
                    r.image_open_routes();
                } else if (on_play_ui) {
                    r.playback_key_scope();
                    r.timeline_navigation();
                    r.playback_defaults();
                    r.evicted_playback();
                    r.playback_tests();
                } else if (on_orbs) {
                    r.compact_keys();
                    r.workspace_swipe();
                    r.gesture_tests();
                    r.surface();
                    r.bubbles();
                    r.scroll_satellites();
                    r.persistent_satellites();
                } else if (on_controls) {
                    r.glyph_grid();
                    app.load(cut());
                    app.choose_layout(StudioLayout::standard());
                    app.set_compact(false);
                    app.keys = InputProfile::read({}, app.options);
                    app.choose_tool(Tool::Pen, "pen/normal");
                    r.layout();
                    r.pen_diagnostics();
                    r.folders_and_mattes();
                    r.interactive_controls();
                    r.standard_flipper();
                    r.compact_flipper();
                    r.temporary_light_drawing();
                    r.combined_timeline();
                    r.pan_every_track();
                    r.sync_and_order();
                } else if (on_desk) {
                    r.workspace_swipe();
                    r.desk_tests();
                    r.gallery_folders();
                    r.film_drop();
                    r.flipper_targets();
                    r.light_stack_controls();
                } else if (on_workspace) {
                    r.welcome();
                    r.physical_width();
                    r.save_vector_move();
                    r.movie_controls();
                    r.correction_tools();
                    r.settings_controls();
                    r.frame_guides();
                    r.finish_controls();
                    r.line_selection_modes();
                    r.film_tracks();
                    r.dense_timeline();
                    r.drag_time();
                    r.project_files();
                    r.unlink_files_and_cancel_exposures();
                    r.combined_timeline();
                    r.splitter_cursors();
                    r.workspace_appearance();
                } else if (on_vectors)
                    r.imported_corrections(argv[4]);
                else if (on_tools)
                    r.imported_regions(argv[4]);
                else if (on_sut)
                    r.imported_tools({argv + 4, std::size_t(argc - 4)});
                else if (on_pages) {
                    r.sheet_image_controls();
                    r.browse_project_images();
                } else if (on_sample)
                    r.drawing_targets();
                else
                    r.exercise();
                w.close();
            } catch (...) {
                std::cerr << "During " << r.stage << ", " << app.status << "\n";
                throw;
            }
        };
        ui::WindowOptions w;
        w.width = 1366;
        w.height = 934;
        w.hidden = !windows;
        if (windows) {
            w.low_latency = true;
            w.title = "STAR · Panel Test";
            w.width = 1050;
            w.height = 710;
        }
        return ui::run(w, std::move(cb));
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
