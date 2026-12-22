#include "app.hpp"
#include "../project/labels.hpp"
#include <algorithm>
#include <cstdio>

namespace retas::studio {
using Model = ui::TabletModel;
namespace {
std::string device_title(const ui::TabletInfo& item) {
    const auto id = item.model;
    // USB and Bluetooth IDs of the large second-generation Intuos Pro.
    if (id.vendor == 0x056a && (id.product == 0x0358 || id.product == 0x0361))
        return "Wacom Intuos Pro L (PTH-860)";
    // The Huion product ID is shared by several displays. Require the
    // actual model token rather than treating every 0x006b as a Pro 19.
    if (id.vendor == 0x256c && ascii_lower(item.name).find("gt1902") != std::string::npos)
        return "Huion Kamvas Pro 19 (GT1902)";
    return item.name;
}
}  // namespace

std::string App::tablet_name(Model model) const {
    if (auto it = std::ranges::find(tablets, model, &ui::TabletInfo::model); it != tablets.end() && !it->name.empty())
        return device_title(*it);
    if (model == Model{})
        return tr("pressure.all");
    if (model.vendor == 0x05ac)
        return "Apple Pencil";
    std::string label;
    if (model.vendor == 0x056a)
        label = tr("pen.wacom");
    if (model.vendor == 0x256c)
        label = tr("pen.huion");
    if (!label.empty() && !model.product)
        return label;
    if (label.empty())
        label = tr("pen.stylus");
    char code[28];
    std::snprintf(code, sizeof(code), "  %04X:%04X", model.vendor, model.product);
    return label + code;
}

Model App::tablet_model(const ui::Event& e) const {
    if (e.device != ui::Device::Pen && e.device != ui::Device::Eraser)
        return {};
    if (e.pen_product)
        return {e.pen_vendor, e.pen_product};
    // AppKit's tabletID is vendor-defined. Use it as a hint only when
    // corroborated by the registry. Do not identify a device by cursor ID.
    std::optional<Model> only;
    bool multiple = false;
    for (const auto& item : tablets) {
        if (e.pen_vendor && item.model.vendor != e.pen_vendor)
            continue;
        if (e.pen_vendor && e.pen_tablet && e.pen_tablet == item.model.product)
            return item.model;
        if (only && *only != item.model)
            multiple = true;
        only = item.model;
    }
    if (only && !multiple)
        return *only;
    return {e.pen_vendor, 0};
}

Model App::update_tablet(const ui::Event& e) {
    auto model = tablet_model(e);
    if (model != Model{} && model != last_tablet) {
        last_tablet = model;
        if (std::ranges::find(tablets, model, &ui::TabletInfo::model) == tablets.end())
            next_tablet_scan = {};
    }
    return model;
}

void App::tablets_changed(std::vector<ui::TabletInfo> current) {
    if (current == tablets)
        return;
    tablets = std::move(current);
    if (!calibration)
        return;
    auto& edit = *calibration;
    if (edit.automatic && !edit.pen_down && !edit.dragging) {
        const auto present = [&](Model m) {
            return std::ranges::find(tablets, m, &ui::TabletInfo::model) != tablets.end();
        };
        if (!present(edit.model)) {
            const auto model = present(last_tablet)  ? last_tablet
                               : tablets.size() == 1 ? tablets.front().model
                                                     : Model{};
            choose_tablet(model);
        }
    }
    rebuild = true;
}

void App::poll_tablets() {
    using namespace std::chrono_literals;
    const auto now = Clock::now();
    if (checking_tablets.valid()) {
        if (checking_tablets.wait_for(0s) != std::future_status::ready)
            return;
        try {
            tablets_changed(checking_tablets.get());
        } catch (const std::exception&) {
            // A temporary registry error should not evict a working profile.
        }
    }
    if (!calibration && next_tablet_scan != Clock::time_point{})
        return;
    if (now < next_tablet_scan)
        return;
    next_tablet_scan = now + 1s;
#if !defined(RETAS_IPAD)
    try {
        checking_tablets = std::async(std::launch::async, ui::connected_tablets);
    } catch (const std::system_error&) {
    }
#endif
}

void App::choose_tablet(Model model) {
    auto& edit = *calibration;
    if (edit.pen_down || edit.dragging || edit.model == model)
        return;
    auto& page = static_cast<PressureDraft&>(edit);
    edit.drafts.insert_or_assign(edit.model, std::move(page));
    edit.model = model;
    if (auto saved = edit.drafts.extract(model); saved)
        page = std::move(saved.mapped());
    else {
        page = PressureDraft{};
        page.curve = preferences_.response(model.vendor, edit.tilt, model.product);
        page.eraser_buttons = preferences_.side_eraser(model);
    }
    edit.signal.clear();
    if (auto found = std::ranges::find(edit.choices, model); found != edit.choices.end() && scene().contains(3744))
        scene().set_value(3744, double(found - edit.choices.begin()));
    if (scene().contains(3741))
        scene().invalidate(3741);
    if (scene().contains(3742))
        scene().invalidate(3742);
    rebuild = true;
}
}  // namespace retas::studio
