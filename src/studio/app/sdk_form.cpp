#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/protocol.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using sdk::Json;
std::string display_value(const Json& value) {
    return value.is_string() ? value.get<std::string>() : value.dump();
}
}  // namespace
App::PromptResult App::sdk_prompt(const Contribution& cmd, const Contribution& control, const std::string& input) {
    auto schema = sdk::parse(cmd.descriptor).value("arguments", Json::object());
    auto args = sdk::parse(input);
    bool missing = false;
    for (auto& [name, field] : schema.items()) {
        if (!args.contains(name) && field.contains("default"))
            args[name] = field.at("default");
        if (!args.contains(name) && field.value("required", false))
            missing = true;
    }
    if (!missing)
        return PromptResult::Execute;
    if (sdk_form || sdk_filter || sdk_timing || scene().modal() || sdk_contact) {
        message(tr("layout.extension_did_not_run") + cmd.title);
        return PromptResult::Blocked;
    }
    auto form = std::make_shared<ExtensionForm>();
    form->serial = project_serial;
    form->view = project.view_epoch();
    if (project.active_id())
        form->key = project.key(project.active_id());
    form->command = cmd;
    form->control = control;
    for (auto& [name, field] : schema.items()) {
        auto& value = form->values[name];
        if (args.contains(name))
            value = display_value(args.at(name));
        else if (field.value("required", false)) {
            if (field.contains("choices"))
                value = display_value(field.at("choices").front());
            else if (field.at("type") == "boolean")
                value = "false";
        }
    }
    sdk_form = std::move(form);
    rebuild = true;
    return PromptResult::Opened;
}
void App::sdk_submit() {
    auto form = sdk_form;
    if (!form)
        return;
    rebuild = true;
    if (project_serial != form->serial || project.view_epoch() != form->view || project.active_id() != form->key.id ||
        (form->key.id && !project.current(form->key)) || home.visible || dialog || gesture || helper_drag ||
        sdk_contact || opening.valid()) {
        sdk_form.reset();
        message(tr("work.stale"));
        return;
    }
    auto validated = sdk::checked([&] {
        auto schema = sdk::parse(form->command.descriptor).at("arguments");
        Json args = Json::object();
        for (auto& [name, field] : schema.items()) {
            const auto& value = form->values.at(name);
            const auto title = field.value("title", name);
            if (value.empty()) {
                sdk::require(!field.value("required", false), title + " *");
                continue;
            }
            if (field.at("type") == "string")
                args[name] = value;
            else if (field.at("type") == "boolean")
                args[name] = value == "true";
            else {
                auto numeric = sdk::parse("{\"value\":" + value + "}");
                sdk::fields(numeric, {"value"});
                sdk::require(numeric.at("value").is_number(), title + " · " + tr("sdk.invalid_value"));
                args[name] = numeric.at("value");
            }
        }
        auto checked = sdk::arguments(form->command, std::move(args));
        auto& control = form->control;
        auto spec = sdk::parse(control.descriptor);
        if (control.kind == "dropdown")
            sdk::number(checked.at("value"), spec.at("items").size() - 1);
        else if (control.kind == "slider")
            sdk::real(checked.at("value"), spec.at("min").get<double>(), spec.at("max").get<double>());
        else if (control.kind == "toggle")
            sdk::boolean(checked.at("value"));
        return sdk::result(checked);
    });
    if (!validated) {
        form->error = sdk::parse(validated.packet.json).value("message", tr("sdk.invalid_value"));
        return;
    }
    // Release the modal before invoking. A failed or interrupted command is
    // never retried automatically, even if it published earlier edits.
    sdk_form.reset();
    auto reply = plugins.invoke(form->command, validated.packet, ~0u);
    auto details = sdk::parse(reply.packet.json);
    if (!reply) {
        sdk_failed(form->control);
        message(tr("layout.extension_did_not_run") + details.value("message", std::to_string(reply.status)));
    } else {
        auto args = sdk::parse(validated.packet.json);
        auto& c = form->control;
        if (args.contains("value")) {
            const auto& value = args.at("value");
            if ((c.kind == "slider" || c.kind == "dropdown") && value.is_number())
                sdk_values[{c.plugin, c.id}] = value.get<double>();
            else if (c.kind == "toggle" && value.is_boolean())
                sdk_values[{c.plugin, c.id}] = value.get<bool>() ? 1. : 0.;
        }
        if (details.contains("message") && details.at("message").is_string())
            message(details.at("message").get<std::string>().substr(0, 512));
    }
}
void App::sdk_form_panel(ui::Rect v) {
    auto form = sdk_form;
    if (!form)
        return;
    const auto schema = sdk::parse(form->command.descriptor).at("arguments");
    float w = std::min(488.f, v.w - 20), h = std::min(130.f + 44 * schema.size(), v.h - 20);
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, {v.x + (v.w - w) / 2, v.y + (v.h - h) / 2, w, h}, 34};
    modal.radius = 14;
    auto close = [this] {
        sdk_form.reset();
        rebuild = true;
    };
    settings_modal(std::move(modal), SettingsClose, close);
    label(dynamic_id++, Dlg, {16, 8, w - 72, 32}, form->command.title, 17);
    const auto body = dynamic_id++;
    put({body, Dlg, ui::Kind::Group, {12, 48, w - 24, h - 126}});
    float y = 1;
    const float left = std::min(164.f, w * .38f);
    for (auto& [name, field] : schema.items()) {
        if (name == "value" &&
            (form->control.kind == "slider" || form->control.kind == "toggle" || form->control.kind == "dropdown"))
            continue;
        bool optional = !field.value("required", false);
        auto title = field.value("title", name);
        label(dynamic_id++, body, {4, y, left - 10, 32}, title + (optional ? "" : " *"), 13);
        auto id = dynamic_id++;
        form->fields[name] = id;
        ui::Rect area{left, y, w - left - 40, 32};
        auto& value = form->values.at(name);
        if (field.contains("choices") || field.at("type") == "boolean") {
            std::vector<std::string> choices;
            if (optional)
                choices.emplace_back();
            if (field.contains("choices"))
                for (auto& option : field.at("choices"))
                    choices.push_back(display_value(option));
            else {
                choices.push_back("false");
                choices.push_back("true");
            }
            auto selected = std::ranges::find(choices, value);
            auto labels = choices;
            for (auto& option : labels) {
                if (option.empty())
                    option = tr("cursor.none");
                else if (field.at("type") == "boolean")
                    option = tr(option == "true" ? "dialogs.on" : "dialogs.off");
            }
            auto index = selected == choices.end() ? 0 : size_t(selected - choices.begin());
            dropdown(id, body, area, std::move(labels), index,
                     [form, name, choices](size_t n) { form->values.at(name) = choices.at(n); });
        } else {
            ui::Widget control{id, body, ui::Kind::TextField, area, 0, value};
            control.accessible_name = title;
            control.on_event = [this, form, name](auto& tree, ui::Id key, const ui::Event& event) {
                if (form != sdk_form)
                    return;
                if (event.type == ui::Input::Change)
                    form->values.at(name) = tree.get(key).text;
                if (event.type == ui::Input::Action)
                    sdk_submit();
            };
            put(std::move(control));
        }
        y += 44;
    }
    scene().set_vertical_scroll(body, y, 0);
    label(dynamic_id++, Dlg, {16, h - 78, w - 32, 26}, form->error, 12);
    button(dynamic_id++, Dlg, {14, h - 46, (w - 36) * .5f, 32}, tr("dialogs.cancel"), close);
    form->submit = dynamic_id++;
    button(
        form->submit, Dlg, {22 + (w - 36) * .5f, h - 46, (w - 36) * .5f, 32}, tr("key_manager.ok"),
        [this, form] {
            if (form == sdk_form)
                sdk_submit();
        },
        true);
}
}  // namespace retas::studio
#endif
