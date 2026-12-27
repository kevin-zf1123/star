#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/protocol.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using sdk::Json;
std::string command_name(const Contribution& c) {
    return "SDK/" + c.plugin + "/" + c.id + "/" + std::to_string(c.version);
}
Json widget_input(ui::Rect b, float scale, std::string_view phase, ui::Point pos = {}, unsigned mods = 0) {
    return {{"bounds", {0, 0, b.w, b.h}}, {"scale", scale},   {"phase", phase},
            {"x", pos.x - b.x},           {"y", pos.y - b.y}, {"modifiers", mods}};
}
void primitives(ui::Painter& painter, ui::Rect b, const Json& input) {
    auto p = painter.clipped(b);
    const auto& shapes = input.at("primitives");
    sdk::require(shapes.is_array() && shapes.size() <= 1024, "Invalid primitive list");
    for (const auto& shape : shapes) {
        auto& pts = shape.at("points");
        sdk::require(pts.is_array() && pts.size() == 4, "Invalid primitive");
        auto color = unsigned(sdk::number(shape.at("rgba"), UINT32_MAX));
        auto ink = ui::Color::rgb(color >> 8, float(color & 255) / 255);
        auto x = b.x + float(sdk::real(pts[0], -65536, 65536)), y = b.y + float(sdk::real(pts[1], -65536, 65536));
        auto x2 = b.x + float(sdk::real(pts[2], -65536, 65536)), y2 = b.y + float(sdk::real(pts[3], -65536, 65536));
        if (shape.at("kind") == "line")
            p.line({x, y}, {x2, y2}, ink);
        else if (shape.at("kind") == "rect")
            p.box({std::min(x, x2), std::min(y, y2), std::abs(x - x2), std::abs(y - y2)}, ink);
        else
            throw std::invalid_argument("Unknown widget primitive");
    }
}
}  // namespace
bool App::sdk_stage_selected(const Contribution& c) const {
    return std::ranges::any_of(sdk_stages, [&](auto& s) { return s.activation == c.activation && s.id == c.id; });
}
bool App::sdk_toggle_stage(std::string_view name) {
    if (gesture || sdk_contact || helper_drag || dialog || opening.valid())
        return false;
    auto rank = [](const Contribution& c) {
        return c.kind == "input" ? 0 : c.kind == "processor" ? 1 : c.kind == "ruler" ? 2 : 3;
    };
    for (auto& c : plugins.contributions()) {
        if (c.grant != STAR_TOOLS || name != "SDK_TOOL/" + c.plugin + "/" + c.id + "/" + std::to_string(c.version))
            continue;
        const bool remove = sdk_stage_selected(c);
        std::erase_if(sdk_stages, [&](auto& item) {
            return (rank(c) != 1 && rank(item) == rank(c)) || (item.id == c.id && item.activation == c.activation);
        });
        if (!remove) {
            if (sdk_stages.size() >= 16)
                return false;
            sdk_stages.push_back(c);
            std::stable_sort(sdk_stages.begin(), sdk_stages.end(), [&](auto& a, auto& b) { return rank(a) < rank(b); });
        }
        rebuild = true;
        return true;
    }
    return false;
}
star::Result App::sdk_route_contact(const ExtensionContact& contact, std::string_view phase) {
    if (!sdk_session || contact.stages.empty())
        return {RETAS_STALE, {}};
    Json request = {{"session", contact.session}, {"phase", phase}};
    if (phase != "cancel") {
        auto refs = Json::array(), points = Json::array(), axes = Json::array();
        for (auto& item : contact.stages)
            refs.push_back({{"plugin", item.plugin}, {"id", item.id}, {"version", item.version}});
        for (auto& [sample, axis] : contact.pending) {
            points.push_back({sample.client.x, sample.client.y, sample.pressure});
            axes.push_back({axis.tilt_x, axis.tilt_y, axis.rotation, axis.time_ns});
        }
        request.update(Json{{"points", std::move(points)},
                            {"axes", std::move(axes)},
                            {"modifiers", contact.modifiers},
                            {"parameters", Json::object()},
                            {"chain", std::move(refs)},
                            {"target", sdk::parse(contact.target)},
                            {"color", contact.color},
                            {"width", std::clamp(contact.width, 1, 100)}});
    }
    PluginCaller actor{"star", STAR_TOOLS | STAR_DOCUMENT_READ | STAR_DOCUMENT_WRITE, contact.stages.back().activation};
    auto v = sdk_view();
    return sdk_session->call(v, actor, {Json{{"method", "tools.run"}, {"params", std::move(request)}}.dump(), {}});
}
void App::sdk_cancel_contact() {
    if (!sdk_contact)
        return;
    auto old = std::exchange(sdk_contact, {});
    if (old->proposal) {
        (void)sdk_route_contact(*old, "cancel");
        return;
    }
    const auto payload = Json{
        {"phase", "cancel"},
        {"interaction", old->interaction},
        {"points", Json::array()},
        {"axes", Json::array()},
        {"parameters",
         Json::object()}}.dump();
    for (auto& item : old->stages)
        (void)plugins.invoke(item, {payload, {}}, ~0u);
}
bool App::sdk_input(std::string_view phase, VectorBrushStrokeSample* first, StrokeOptions* brush) {
    try {
        // The helper may disconnect synchronously and cancel the contact.
        auto owned = sdk_contact;
        auto& contact = *owned;
        if (phase == "begin") {
            contact.interaction = Production::new_id();
            const auto& terminal = contact.stages.back().kind;
            contact.proposal = terminal == "selection" || terminal == "vector";
            const PluginCaller reader{"star", STAR_DOCUMENT_READ};
            auto ctx = sdk_request(reader, {R"({"method":"project.get","params":{}})", {}});
            sdk::require(bool(ctx), "Missing focused cut");
            contact.session = sdk::parse(ctx.packet.json).at("session").get<std::string>();
            auto doc = sdk_request(
                reader, {Json{{"method", "document.get"}, {"params", {{"session", contact.session}}}}.dump(), {}});
            sdk::require(bool(doc), "Missing target");
            contact.target = sdk::parse(doc.packet.json).at("target").dump();
        }
        if (contact.proposal) {
            auto result = sdk_route_contact(contact, phase);
            sdk::require(bool(result), "Tool proposal failed", result.status);
            if (sdk_contact != owned)
                return false;
            if (phase != "end") {
                auto out = sdk::parse(result.packet.json).at("preview");
                contact.selection.reset();
                contact.path.clear();
                if (out.contains("selection") && out.at("selection").at("op") == "rectangle") {
                    auto& box = out.at("selection");
                    contact.selection = ui::Rect{box.at("x").get<float>(), box.at("y").get<float>(),
                                                 box.at("width").get<float>(), box.at("height").get<float>()};
                } else if (out.contains("points")) {
                    for (auto& point : out.at("points"))
                        contact.path.push_back({point.at(0).get<float>(), point.at(1).get<float>()});
                }
            }
            contact.pending.clear();
            if (window && scene().contains(Canvas))
                scene().invalidate(Canvas);
            return true;
        }
        Json points = Json::array(), axes = Json::array();
        for (auto& [point, axis] : contact.pending) {
            points.push_back({point.client.x, point.client.y, point.pressure});
            axes.push_back({axis.tilt_x, axis.tilt_y, axis.rotation, axis.time_ns});
        }
        Json input = {
            {"phase", phase},
            {"target", sdk::parse(contact.target)},
            {"interaction", contact.interaction},
            {"paper", {project.active().document->data.base.width(), project.active().document->data.base.height()}},
            {"points", points},
            {"axes", axes},
            {"parameters", Json::object()},
            {"modifiers", contact.modifiers},
            {"color", contact.color},
            {"width", contact.width}};
        for (auto& c : contact.stages) {
            auto reply = plugins.invoke(c, {input.dump(), {}}, ~0u);
            if (sdk_contact != owned)
                return false;
            sdk::require(bool(reply), "Tool callback failed", reply.status);
            auto out = sdk::parse(reply.packet.json);
            sdk::require(reply.packet.data.empty(), "Live sample processors must return JSON");
            if (c.kind == "output" || c.kind == "brush")
                sdk::fields(out, {"points", "color", "width"});
            else
                sdk::fields(out, {"points"});
            auto& list = out.at("points");
            sdk::require(list.is_array() && list.size() == contact.pending.size(),
                         "Live input requires one output per sample");
            for (size_t i = 0; i < list.size(); i++) {
                auto& item = list.at(i);
                auto& point = contact.pending.at(i).first;
                sdk::require(item.is_array() && item.size() == 3, "Invalid live sample");
                point.client = {sdk::real(item.at(0), -1000000, 1000000), sdk::real(item.at(1), -1000000, 1000000)};
                point.pressure = sdk::real(item.at(2), 0, 1);
            }
            input["points"] = std::move(list);
            if (c.kind == "output" || c.kind == "brush") {
                auto color = sdk::number(out.at("color"));
                auto width = int(std::round(sdk::real(out.at("width"), 1, 100)));
                if (brush) {
                    contact.color = brush->color = color;
                    contact.width = brush->pen.width_px = width;
                    brush->physical_width = false;
                    brush->pencil_px = width;
                } else
                    sdk::require(contact.color == color && contact.width == width,
                                 "Cannot change the live pen during a stroke");
            }
        }
        if (first)
            *first = contact.pending.front().first;
        else
            for (size_t i = 0; i < contact.pending.size(); i++) {
                auto& [point, axis] = contact.pending.at(i);
                if (phase == "end" && i + 1 == contact.pending.size())
                    gesture->end(point, axis);
                else
                    gesture->feed(point, axis);
                ++submitted_packets;
            }
        if (stationary && !contact.pending.empty() && phase == "update") {
            const auto& [last, axis] = contact.pending.back();
            stationary = StationaryBrush{last, axis, Clock::now() + StationaryBrush::interval};
        }
        contact.pending.clear();
        return true;
    } catch (const std::exception& e) {
        cancel();
        message(tr("layout.extension_did_not_run") + e.what());
        return false;
    }
}
void App::sdk_commands() {
    auto commands = plugins.contributions("command");
    for (const auto& c : commands) {
        auto name = command_name(c);
        if (std::ranges::find(keys.menu, name, &Binding::name) != keys.menu.end())
            continue;
        Binding binding{name};
        for (const auto& shortcut : plugins.contributions("shortcut")) {
            if (shortcut.plugin != c.plugin || shortcut.command != c.id)
                continue;
            auto spec = sdk::parse(shortcut.descriptor);
            auto key = spec.at("key").get<std::string>();
            if (key.size() != 1 || !spec.value("modifiers", 0u))
                continue;
            auto mods = spec.value("modifiers", 0u);
            auto taken = [&](const Binding& b) { return b.key == unsigned(key.front()) && b.modifiers == mods; };
            if (!std::ranges::any_of(keys.menu, taken) && !std::ranges::any_of(keys.tools, taken)) {
                binding.key = unsigned(key.front());
                binding.modifiers = mods;
            }
        }
        sdk_default_keys[c.activation].push_back(binding);
        keys.menu.push_back(std::move(binding));
        command_ui.indexed = false;
        rebuild = true;
    }
}
bool App::sdk_shortcut(std::string_view name) {
    if (gesture || helper_drag || dialog || opening.valid() || home.visible)
        return false;
    for (const auto& cmd : plugins.contributions("command")) {
        if (command_name(cmd) != name)
            continue;
        auto prompt = sdk_prompt(cmd, cmd, "{}");
        if (prompt != PromptResult::Execute)
            return prompt == PromptResult::Opened;
        auto r = plugins.invoke(cmd, {}, ~0u);
        if (!r)
            message(tr("layout.extension_did_not_run") + std::to_string(r.status));
        else {
            auto reply = sdk::parse(r.packet.json);
            if (reply.contains("message") && reply.at("message").is_string())
                message(reply.at("message").get<std::string>().substr(0, 512));
        }
        rebuild = true;
        return bool(r);
    }
    return false;
}
void App::sdk_command(const Contribution& control, std::optional<double> value) {
    if (gesture || helper_drag || dialog || opening.valid() || home.visible)
        return;
    if (control.kind == "button" && control.command.empty()) {
        if (sdk_contact || sdk_form || sdk_timing || sdk_filter || scene().modal())
            return;
        for (const auto& button : plugins.contributions("button")) {
            if (button.plugin != control.plugin || button.activation != control.activation || button.id != control.id)
                continue;
            auto spec = sdk::parse(button.descriptor);
            if (!spec.contains("settingsPanel"))
                return;
            sdk_open_preferences(button.plugin);
            sdk_preferred_panel = sdk::identifier(spec.at("settingsPanel"));
            return;
        }
        return;
    }
    for (auto& cmd : plugins.contributions("command")) {
        if (cmd.activation != control.activation || cmd.plugin != control.plugin ||
            cmd.id != (control.kind == "command" ? control.id : control.command))
            continue;
        auto spec = sdk::parse(control.descriptor);
        auto args = spec.value("args", Json::object());
        if (value) {
            if (control.kind == "toggle")
                args["value"] = *value != 0;
            else if (control.kind == "dropdown") {
                if (!std::isfinite(*value) || *value < 0 || *value >= spec.at("items").size() ||
                    std::trunc(*value) != *value)
                    return;
                args["value"] = unsigned(*value);
            } else
                args["value"] = *value;
        }
        if (sdk_prompt(cmd, control, args.dump()) != PromptResult::Execute)
            return;
        auto r = plugins.invoke(cmd, {args.dump(), {}}, ~0u);
        if (!r) {
            sdk_failed(control);
            message(tr("layout.extension_did_not_run") + std::to_string(r.status));
        } else {
            if (value)
                sdk_values[{control.plugin, control.id}] = *value;
            auto response = sdk::parse(r.packet.json);
            if (response.contains("message") && response["message"].is_string())
                message(response["message"].get<std::string>().substr(0, 512));
        }
        rebuild = true;
        return;
    }
}
void App::sdk_failed(const Contribution& c) {
    if (c.replace && sdk_failed_slots.emplace(c.activation, c.slot).second)
        rebuild = true;
}
bool App::sdk_replace(std::string_view slot) const {
    return std::ranges::any_of(plugins.contributions(), [&](auto& c) {
        return c.replace && c.slot == slot && !sdk_failed_slots.contains({c.activation, c.slot});
    });
}
bool App::sdk_controls(std::string_view slot, ui::Id parent, float& y, float width, std::string_view owner) {
    bool added = false;
    if (width < 42)
        return false;
    for (auto& c : plugins.contributions()) {
        if (c.slot != slot || (!owner.empty() && c.plugin != owner) || c.grant != RETAS_UI ||
            (c.replace && sdk_failed_slots.contains({c.activation, c.slot})))
            continue;
        auto spec = sdk::parse(c.descriptor);
        const float w = width - 16;
        auto value = [&](double fallback) {
            auto it = sdk_values.find({c.plugin, c.id});
            return it == sdk_values.end() ? fallback : it->second;
        };
        if (c.kind == "widget") {
            float height = float(spec.value("height", 80.));
            sdk_widget(c, parent, {8, y, w, height});
            y += height + 4;
        } else if (c.kind == "slider") {
            label(dynamic_id++, parent, {8, y, w, 19}, c.title, 12);
            y += 20;
            slider(dynamic_id++, parent, {8, y, w, 25}, spec.at("min").get<double>(), spec.at("max").get<double>(),
                   value(spec.at("value").get<double>()), [this, c](double n) { sdk_command(c, n); });
            y += 30;
        } else if (c.kind == "dropdown") {
            dropdown(dynamic_id++, parent, {8, y, w, 28}, spec.at("items").get<std::vector<std::string>>(),
                     size_t(value(spec.at("value").get<double>())), [this, c](size_t n) { sdk_command(c, double(n)); });
            y += 33;
        } else if (c.kind == "button" || c.kind == "toggle" || c.kind == "toolbar" || c.kind == "menu") {
            bool toggle = c.kind == "toggle";
            bool on = toggle && value(spec.at("value").get<bool>() ? 1 : 0) != 0;
            button(
                dynamic_id++, parent, {8, y, w, 28}, c.title,
                [this, c, toggle, on] { sdk_command(c, toggle ? std::optional<double>(on ? 0 : 1) : std::nullopt); },
                on, true, c.title);
            y += 33;
        } else
            continue;
        added = true;
    }
    return added;
}
void App::sdk_widget(const Contribution& c, ui::Id parent, ui::Rect b) {
    ui::Widget w{dynamic_id++, parent, ui::Kind::Canvas, b};
    w.tip = w.accessible_name = c.title;
    w.paint = [this, c](ui::Painter& p, ui::Rect r) {
        auto result = plugins.invoke(c, {widget_input(r, p.scale(), "paint").dump(), {}}, ~0u);
        if (!result) {
            sdk_failed(c);
            return;
        }
        try {
            primitives(p, r, sdk::parse(result.packet.json));
        } catch (const std::exception&) {
            sdk_failed(c);
        }
    };
    w.on_event = [this, c](ui::Scene& scene, ui::Id id, const ui::Event& e) {
        using enum ui::Input;
        if (e.type != Down && e.type != Move && e.type != Up && e.type != Cancel)
            return;
        auto r = scene.bounds(id);
        if (e.type == Down && !r.contains(e.position))
            return;
        if (e.type == Move && scene.captured() != id)
            return;
        auto phase = e.type == Down ? "down" : e.type == Move ? "move" : e.type == Up ? "up" : "cancel";
        auto answer = plugins.invoke(c, {widget_input(r, 1, phase, e.position, e.modifiers).dump(), {}}, ~0u);
        if (!answer) {
            sdk_failed(c);
            if (e.type != Cancel && scene.captured() == id)
                scene.cancel_capture();
            return;
        }
        auto value = sdk::parse(answer.packet.json);
        if (e.type == Down && !value.value("capture", false) && scene.captured() == id)
            scene.cancel_capture();
        if (e.type == Up && value.contains("command")) {
            auto request = c;
            request.command = sdk::identifier(value.at("command"));
            sdk_command(request);
        }
        scene.invalidate(id);
    };
    put(std::move(w));
}
void App::sdk_overlay(ui::Painter& painter, ui::Rect bounds) {
    if (sdk_contact && sdk_contact->proposal && project.active_id()) {
        const float unit = paper.w / project.active().document->data.base.width();
        auto map = [&](ui::Point p) { return paper_transform.map({paper.x + unit * p.x, paper.y + unit * p.y}); };
        auto pane = painter.clipped(bounds);
        auto line = [&](ui::Point a, ui::Point b) { pane.line(map(a), map(b), ui::Color::rgb(0x269ce5)); };
        if (sdk_contact->selection) {
            auto r = *sdk_contact->selection;
            ui::Point a{r.x, r.y}, b{r.x + r.w, r.y}, c{r.x + r.w, r.y + r.h}, d{r.x, r.y + r.h};
            line(a, b);
            line(b, c);
            line(c, d);
            line(d, a);
        }
        auto& path = sdk_contact->path;
        for (size_t i = 1; i < path.size(); ++i)
            line(path[i - 1], path[i]);
    }
    auto overlays = plugins.contributions("overlay");
    if (view_pointer && bounds.contains(*view_pointer)) {
        auto cursors = plugins.contributions("cursor");
        overlays.insert(overlays.end(), cursors.begin(), cursors.end());
    }
    for (auto& c : overlays) {
        const auto point = view_pointer.value_or(ui::Point{});
        auto input = widget_input(bounds, painter.scale(), "paint", point);
        input["paper"] = {paper.x - bounds.x, paper.y - bounds.y, paper.w, paper.h};
        input["angle"] = angle;
        input["flip"] = {flip_x, flip_y};
        auto r = plugins.invoke(c, {input.dump(), {}}, ~0u);
        if (!r)
            continue;
        try {
            primitives(painter, bounds, sdk::parse(r.packet.json));
        } catch (const std::exception&) {
        }
    }
}
}  // namespace retas::studio
#endif
