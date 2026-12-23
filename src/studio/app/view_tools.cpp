#include "app.hpp"
#include "../../tools/layer_reference.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
struct SampleRegion {
    Rect box;
    bool ellipse{};
};
struct Average {
    std::uint64_t r{}, g{}, b{}, weight{};
    void add(unsigned red, unsigned green, unsigned blue, unsigned alpha = 255) {
        // PreviewPixel stores colour blended towards white. Keep fully
        // transparent pixels out of the average, including paper margins.
        if (!alpha)
            return;
        auto component = [alpha](unsigned v) { return v + alpha > 255 ? v + alpha - 255 : 0u; };
        r += component(red);
        g += component(green);
        b += component(blue);
        weight += alpha;
    }
    std::optional<unsigned> result() const {
        if (!weight)
            return {};
        auto channel = [&](std::uint64_t v) { return unsigned((v * 255 + weight / 2) / weight); };
        return (channel(r) << 16) | (channel(g) << 8) | channel(b);
    }
};
}  // namespace
struct App::PickState {
    DrawingKey drawing;
    std::uint64_t project{}, layer{}, expected{};
    bool aa{}, released{};
    ui::Picture screen;
    std::optional<DocumentData> isolated;
    bool plane_pick{};
    std::uint64_t plane{};
    std::optional<DocumentData> stack;
    std::optional<ToolParameters> object_options;
    std::vector<std::pair<std::size_t, std::size_t>> hits;
    std::optional<PreviewScene> source;
    std::optional<SampleRegion> next;
    std::stop_source cancel;
    // The worker owns these fields until its future is ready. The UI owns
    // next and released, and coalesces pointer changes during preparation.
    bool awaiting{};
    std::optional<unsigned> answer;
    void search(SampleRegion query) {
        if (!stack)
            return;
        const auto& data = *stack;
        PreviewOptions opts;
        opts.drawing_vector_antialias = aa;
        opts.edit_stop = cancel.get_token();
        for (std::size_t i = data.layers.size(); i-- > 0;) {
            const auto& layer = data.layers[i];
            if (layer.opaque || !layer.common.flags[1] || !layer.common.opacity || !layer.appearance.visible())
                continue;
            DocumentData view;
            view.dga = data.dga;
            view.base = data.base;
            view.current_layer = 0;
            view.layers.push_back(layer);
            auto& owner = view.layers.front();
            for (auto& p : owner.planes)
                p.common.flags[1] = 0;
            for (std::size_t j = layer.planes.size(); j-- > 0;) {
                if (opts.edit_stop.stop_requested())
                    return;
                const auto& p = layer.planes[j];
                if (p.opaque || !p.common.flags[1] || !p.common.opacity)
                    continue;
                owner.planes[j].common.flags[1] = 1;
                owner.current_plane = int(j);
                source.emplace(view, nullptr, nullptr, opts);
                // The same tile scan and ellipse test as the eyedropper,
                // stopping at the first painted pixel on the highest plane.
                const bool hit = sample(query).has_value();
                source.reset();
                if (hit) {
                    hits.emplace_back(i, j);
                    if (!object_options)
                        return;
                    break;
                }
                owner.planes[j].common.flags[1] = 0;
            }
        }
    }
    std::optional<unsigned> sample(SampleRegion query) {
        const auto& area = query.box;
        auto stop = cancel.get_token();
        Average sum;
        if (!screen && !source && isolated) {
            PreviewOptions o;
            o.drawing_vector_antialias = aa;
            o.edit_stop = stop;
            source.emplace(*isolated, nullptr, nullptr, o);
            isolated.reset();
        }
        if (!source && !screen)
            return {};
        int w = screen ? int(screen->width) : source->page_bounds().width;
        int h = screen ? int(screen->height) : source->page_bounds().height;
        auto l = std::max(0, area.x), t = std::max(0, area.y);
        auto right = std::min(w, area.x + area.width), bottom = std::min(h, area.y + area.height);
        if (right <= l || bottom <= t)
            return {};
        int step = std::clamp(262144 / (right - l), 1, 128);
        for (int y0 = t; y0 < bottom; y0 += step) {
            if (stop.stop_requested())
                return {};
            const int end = std::min(y0 + step, bottom);
            std::optional<PreviewImage> patch;
            if (source)
                patch = source->render_layers({l, y0, right - l, end - y0});
            for (int y = y0; y < end; ++y) {
                const auto* row = screen ? screen->rgba.data() + 4 * std::size_t(y) * w : nullptr;
                int from = l, to = right;
                if (query.ellipse) {
                    const double q = 2. * (y + .5 - area.y) / area.height - 1.;
                    const double radius = .5 * area.width * std::sqrt(std::max(0., 1. - q * q));
                    const double centre = area.x + .5 * area.width;
                    from = std::max(from, int(std::ceil(centre - radius - .5)));
                    to = std::min(to, int(std::floor(centre + radius - .5)) + 1);
                }
                for (int x = from; x < to; ++x) {
                    if (row)
                        sum.add(row[x * 4], row[x * 4 + 1], row[x * 4 + 2]);
                    else {
                        const auto p = patch->pixel(x, y);
                        if (plane_pick && p.a)
                            return 0u;
                        sum.add(p.r, p.g, p.b, p.a);
                    }
                }
            }
        }
        return sum.result();
    }
};

void App::discard_pick() {
    if (pick_state)
        pick_state->cancel.request_stop();
    pick_state.reset();
    pick_start.reset();
    pick_preview.reset();
}
void App::pick_area(ToolPoint a, ToolPoint b, Form form) {
    discard_pick();
    const auto& data = project.active().document->data;
    const auto* plane = data.active_plane();
    if (!plane)
        return;
    auto bound = [](double v, int n) { return int(std::clamp(std::floor(v), 0., double(n - 1))); };
    auto x = bound(a.x, data.base.width()), y = bound(a.y, data.base.height());
    auto u = bound(b.x, data.base.width()), v = bound(b.y, data.base.height());
    auto& s = *(pick_state = std::make_shared<PickState>());
    s.drawing = project.key(project.active_id());
    s.project = project_serial;
    s.layer = data.layers.at(data.current_layer).common.runtime_identity;
    s.plane = plane->common.runtime_identity;
    s.expected = options.color;
    s.aa = options.live_antialias;
    s.plane_pick = true;
    s.stack = data;
    if (effective_tool == Tool::Object && view_config.output == Output::EditObject) {
        s.object_options = view_config.parameters;
        filter_references(*s.stack, view_config);
    } else
        filter_references(*s.stack, process_for(Tool::LayerPick));
    s.released = true;
    s.next =
        SampleRegion{{std::min(x, u), std::min(y, v), std::abs(x - u) + 1, std::abs(y - v) + 1}, form == Form::Ellipse};
    poll_pick();
}
void App::pick_move(ui::Point doc, bool initial, bool release) {
    const auto& d = project.active().document->data;
    const auto& layer = d.layers.at(d.current_layer);
    if (initial) {
        discard_pick();
        auto& state = *(pick_state = std::make_shared<PickState>());
        state.drawing = project.key(project.active_id());
        state.layer = layer.common.runtime_identity;
        state.project = project_serial;
        state.expected = options.color;
        state.aa = options.live_antialias;
        pick_start = doc;
        bool active = view_config.output == Output::PickActive;
        const bool filtered = view_config.output == Output::PickFiltered;
        if (!active && !filtered) {
            // The visible image can include the light table and other tracks.
            if (assembled && !composition.sources.empty() && composition.sources.front().key == state.drawing)
                state.screen = assembled;
            else if (auto it = cache.find(state.drawing.id); it != cache.end() && it->second.key == state.drawing)
                state.screen = it->second.picture;
        }
        if (!state.screen) {
            if (active) {
                auto& item = state.isolated.emplace();
                item.base = d.base;
                item.dga = d.dga;
                item.current_layer = 0;
                item.layers.push_back(layer);
            } else {
                state.isolated = d;
                if (filtered)
                    filter_references(*state.isolated, view_config);
            }
        }
    }
    if (!pick_state || !pick_start)
        return;
    auto& state = *pick_state;
    const auto x = std::clamp(int(std::floor(doc.x)), 0, d.base.width() - 1);
    const auto y = std::clamp(int(std::floor(doc.y)), 0, d.base.height() - 1);
    const bool extent = view_config.input == Form::Box || view_config.input == Form::Ellipse;
    if (extent && !release)
        return;
    const int size = std::clamp(view_config.diameter, 1, 1024);
    SampleRegion region{{x - size / 2, y - size / 2, size, size}, false};
    if (extent) {
        auto x0 = std::clamp(int(std::floor(pick_start->x)), 0, d.base.width() - 1);
        auto y0 = std::clamp(int(std::floor(pick_start->y)), 0, d.base.height() - 1);
        region = {{std::min(x, x0), std::min(y, y0), std::abs(x - x0) + 1, std::abs(y - y0) + 1},
                  view_config.input == Form::Ellipse};
    }
    if (state.screen && std::int64_t(region.box.width) * region.box.height <= 16384) {
        if (auto rgb = state.sample(region)) {
            set_color(*rgb, release);
            state.expected = options.color;
            pick_preview = *rgb;
        }
        if (release)
            discard_pick();
        return;
    }
    state.next = region;
    state.released = release;
    poll_pick();
}
void App::poll_pick() {
    using namespace std::chrono_literals;
    if (pick_job.valid()) {
        if (pick_job.wait_for(0ms) != std::future_status::ready)
            return;
        try {
            pick_job.get();
        } catch (const std::exception&) {
            if (pick_state && pick_state->awaiting) {
                discard_pick();
                message(tr("viewTool.failed"));
            }
        }
    }
    if (!pick_state)
        return;
    auto& state = *pick_state;
    const auto live = project.active_id();
    if (state.project != project_serial || !live || live != state.drawing.id || project.blank() ||
        !project.current(state.drawing) || state.expected != options.color) {
        discard_pick();
        return;
    }
    const auto& data = project.active().document->data;
    if (data.layers.at(data.current_layer).common.runtime_identity != state.layer) {
        discard_pick();
        return;
    }
    if (state.awaiting) {
        state.awaiting = false;
        if (state.plane_pick) {
            auto hits = std::move(state.hits);
            const auto objects = state.object_options;
            const auto* active = data.active_plane();
            const bool current = active && active->common.runtime_identity == state.plane && project.editable();
            discard_pick();
            if (!current)
                return;
            if (objects) {
                select_objects(hits, *objects);
            } else if (!hits.empty()) {
                auto [layer, plane] = hits.front();
                project.select_plane(layer, plane);
                message(plane_title(layer, plane));
                resolve_tool();
                rebuild = true;
            } else
                message(tr("viewTool.empty"));
            return;
        }
        if (!state.next || !state.released) {
            if (auto rgb = state.answer) {
                set_color(*rgb, state.released);
                state.expected = options.color;
                pick_preview = *rgb;
                if (scene().contains(Canvas))
                    scene().invalidate(Canvas);
            } else if (state.released)
                message(tr("viewTool.empty"));
            if (state.released) {
                discard_pick();
                return;
            }
        }
    }
    if (state.next) {
        const auto region = *state.next;
        state.next.reset();
        state.awaiting = true;
        pick_job = std::async(std::launch::async, [state = pick_state, region, wake = window->waker()] {
            if (state->plane_pick)
                state->search(region);
            else
                state->answer = state->sample(region);
            if (wake)
                wake();
        });
    }
}
void App::draw_picker(ui::Painter& p) {
    if (!dragging)
        return;
    const bool picking = navigation == Navigation::Pick;
    if (!picking && navigation != Navigation::Zoom)
        return;
    if (view_config.input == Form::Box || view_config.input == Form::Ellipse) {
        auto a = drag_start, b = previous;
        const auto blue = ui::Color::rgb(0x5b8ce5);
        const bool ellipse = view_config.input == Form::Ellipse;
        if (picking && pick_start) {
            auto v = paper_transform.unmap(previous);
            const auto& d = project.active().document->data;
            a = {paper.x + pick_start->x * paper.w / d.base.width(),
                 paper.y + pick_start->y * paper.h / d.base.height()};
            b = v;
        }
        auto point = [&](float x, float y) {
            auto v = ui::Point{std::lerp(a.x, b.x, x), std::lerp(a.y, b.y, y)};
            return picking ? paper_transform.map(v) : v;
        };
        auto prev = ellipse ? point(1, .5) : point(0, 0);
        if (ellipse) {
            for (int i = 1; i <= 64; ++i) {
                double t = 2 * std::numbers::pi * i / 64.;
                auto q = point(float(.5 + .5 * std::cos(t)), float(.5 + .5 * std::sin(t)));
                p.line(prev, q, blue, 1.6f);
                prev = q;
            }
        } else
            for (auto q : {point(1, 0), point(1, 1), point(0, 1), point(0, 0)}) {
                p.line(prev, q, blue, 1.6f);
                prev = q;
            }
    }
    if (picking && pick_preview && view_config.view.preview)
        p.box({previous.x - 18, previous.y - 59, 36, 36}, ui::Color::rgb(*pick_preview), 18, ui::Color::rgb(0xffffff),
              2);
}
void App::scrub_move(ui::Point pos, bool release) {
    if (!project.sheet())
        return;
    auto n = std::size_t(project.sheet()->data().general.frame_count);
    if (!n)
        return;
    double travel = view_config.input == Form::Vertical ? pos.y - drag_start.y : pos.x - drag_start.x;
    if (view_config.view.reverse)
        travel = -travel;
    const auto delta = std::llround(travel / std::max(view_config.view.stride, 1u));
    std::size_t target = scrub_origin;
    if (delta) {
        if (view_config.output == Output::CelScrub && !scrub_exposures.empty()) {
            auto it = std::ranges::upper_bound(scrub_exposures, scrub_origin);
            auto i = static_cast<long long>(it - scrub_exposures.begin()) - 1;
            auto index = std::clamp(i + delta, 0ll, static_cast<long long>(scrub_exposures.size()) - 1);
            target = scrub_exposures[std::size_t(index)];
        } else
            target = std::size_t(
                std::clamp(static_cast<long long>(scrub_origin) + delta, 0ll, static_cast<long long>(n) - 1));
    }
    if (target != frame || release)
        seek_grid(target, release);
    if (release) {
        dragging = false;
        navigation = Navigation::None;
        scrub_exposures.clear();
        rebuild = true;
    }
}

void App::pick_filters(Tool family, const ProcessSettings& cfg, float w, float& y) {
    const auto current = std::string(keys.current(family));
    const bool layers = cfg.output == Output::PickLayer;
    property_group("detail.group.refs");
    auto exclude = [&](ui::Id id, const char* key, bool ProcessSettings::* field) {
        property_key(layers ? "native/4200" : "native/4111");
        button(
            id, PropertyBody, {12, y, w, 30}, tr(key),
            [this, current, family, field] {
                if (gesture || dragging || helper_drag || current != keys.current(family))
                    return;
                if (auto* slot = keys.ensure_slot(family, options)) {
                    auto& target = slot->options.process.*field;
                    target = !target;
                    queue_input_settings();
                    rebuild = true;
                }
            },
            cfg.*field);
        y += 35;
    };
    exclude(25916, "studioTools.omitDraft", &ProcessSettings::omit_draft);
    exclude(25917, "studioTools.omitLocked", &ProcessSettings::omit_locked);
    exclude(25918, "studioTools.omitText", &ProcessSettings::omit_text);
    exclude(25919, layers ? "studioTools.omitSolid" : "studioTools.omitPaper", &ProcessSettings::omit_paper);
    if (!layers)
        exclude(25915, "studioTools.omitBalloon", &ProcessSettings::omit_balloons);
}
void App::view_options(Tool family, const ToolRecipe& entry, float w, float& y) {
    const auto id = std::string(keys.current(family));
    auto* slot = keys.slot(id);
    const auto cfg = slot ? slot->options.process : ProcessSettings::from(entry);
    const auto action = cfg.output;
    auto mutate = [this, id, family](auto fn) {
        if (gesture || dragging || helper_drag || keys.current(family) != id)
            return;
        auto* found = id.empty() ? keys.ensure_slot(family, options) : keys.edit_slot(id);
        if (!found)
            return;
        fn(found->options.process);
        queue_input_settings();
        rebuild = true;
    };
    auto check = [&](ui::Id control, const char* name, bool ProcessSettings::View::* field) {
        button(
            control, PropertyBody, {12, y, w, 30}, tr(name),
            [mutate, field] { mutate([field](auto& cfg) { cfg.view.*field = !(cfg.view.*field); }); }, cfg.view.*field);
        y += 36;
    };
    auto note = [&](const char* key) {
        label(25911, PropertyBody, {13, y, w - 2, 38}, tr(key), 12);
        y += 43;
    };
    auto number = [&](const char* key, unsigned amount, unsigned maximum, auto set) {
        const auto caption = tr(key) + "   ";
        label(25900, PropertyBody, {13, y, w - 2, 23}, caption + std::to_string(amount), 12);
        slider(25901, PropertyBody, {12, y + 23, w, 25}, 1, maximum, amount, [this, caption, mutate, set](double v) {
            auto n = unsigned(std::round(v));
            mutate([&](auto& cfg) { set(cfg, n); });
            sync_text(25900, caption + std::to_string(n));
        });
        y += 53;
    };
    if (timeline_drag(action)) {
        number("viewTool.step", cfg.view.stride, 128, [](auto& cfg, auto n) { cfg.view.stride = n; });
        check(25902, "viewTool.reverse", &ProcessSettings::View::reverse);
        note("viewTool.frameHint");
    } else if (entry.tool == Tool::Rotate) {
        check(25903, "viewTool.snap", &ProcessSettings::View::snap);
        if (cfg.view.snap)
            number("viewTool.angle", cfg.view.degrees, 180, [](auto& cfg, auto n) { cfg.view.degrees = n; });
        check(25904, "viewTool.resetAngle", &ProcessSettings::View::reset_on_double);
        check(25907, "viewTool.repeatAngle", &ProcessSettings::View::reset_on_repeat);
    } else if (entry.tool == Tool::Zoom)
        note(cfg.input == Form::Box     ? "viewTool.zoomBox"
             : cfg.input == Form::Point ? "viewTool.zoomTap"
                                        : "viewTool.zoomDrag");
    else if (entry.tool == Tool::Dropper) {
        if (cfg.input == Form::Point)
            number("viewTool.sampling", unsigned(cfg.diameter), 128, [](auto& cfg, auto n) { cfg.diameter = int(n); });
        check(25905, "viewTool.preview", &ProcessSettings::View::preview);
        if (action == Output::PickFiltered)
            pick_filters(family, cfg, w, y);
        if (cfg.input != Form::Point)
            note("viewTool.pickBox");
        else if (action == Output::PickActive)
            note("viewTool.sourceLayer");
        swatches(w, y);
    } else if (action == Output::GridMove || action == Output::ToneMove)
        pattern_options(action, w, y);
    else if (entry.tool == Tool::Move)
        check(25906, "viewTool.active", &ProcessSettings::View::pick_under_pointer);
    else if (entry.tool == Tool::Hand)
        note("viewTool.panHint");
}
}  // namespace retas::studio
