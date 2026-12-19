#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Kind;
using ui::Widget;
using Box = ui::Rect;
std::string safe_name(const ICC& bytes) {
    try {
        return icc_name(bytes);
    } catch (const std::exception&) {
        return "ICC";
    }
}
} // namespace
void App::apply_color_profile(ColorProfile next) {
    validate_profile(next);
    DisplayColors change;
    auto output = window->display_profile();
    const bool direct = (!next.working.empty() || next.preview) && !output.empty();
    if (direct)
        change.reset(next, output);
    if (!direct || !window->set_output_profile(output)) {
        if (direct)
            output.clear();
        window->set_output_profile({});
        change.reset(next);
    }
    surface_colors.clear();
    screen_profile = std::move(output);
    display = std::move(change);
    profile = std::move(next);
    color_intent.reset();
    gradients.clear();
    proof_before.reset();
    proof_after.reset();
    scene().invalidate();
    rebuild = true;
}
void App::display_changed() {
    try {
        apply_color_profile(profile);
    } catch (const std::exception& ex) {
        window->set_output_profile({});
        screen_profile.clear();
        surface_colors.clear();
        display = {};
        try {
            display.reset(profile);
        } catch (const std::exception&) {
            display = {};
        }
        message(tr("icc.error") + tr(ex.what()));
        rebuild = true;
    }
}
bool App::canvas_surface(ui::Id id) const {
    return window && window->scene().contains(Canvas) && window->scene().surface_of(Canvas) == id;
}
void App::prepare_frame(ui::Frame& frame, ui::Id surface, bool monitor_changed) {
    if (canvas_surface(surface)) {
        presenting=Clock::now();
        submitted_ink.reset();
        if (trace_completed || pen_rate.active) {
            const auto& current=trace_completed ? *trace_completed : pen_rate;
            const auto area=scene().bounds(Canvas);
            const bool included=std::ranges::any_of(frame.damage,[&](auto damage) {
                return !area.clipped(damage).empty();
            });
            if (included)
                submitted_ink=PenPresentation{current.press_time,current.ink_received,bool(trace_completed)};
        }
    }
    if (monitor_changed) surface_colors.erase(surface);
    auto [it, created] = surface_colors.try_emplace(surface);
    auto& output = it->second;
    auto& active = surface ? output.colors : display;
    try {
        if (surface && created) {
            auto monitor = window->surface_profile(surface);
            if (!monitor.empty() && (!profile.working.empty() || profile.preview)) {
                try {
                    output.colors.reset(profile, monitor);
                    if (window->set_surface_profile(surface, monitor))
                        output.monitor = std::move(monitor);
                } catch (const std::exception&) {
                    // An unavailable or malformed monitor profile falls back
                    // to an sRGB presentation on this surface alone.
                }
            }
            if (output.monitor.empty()) {
                window->set_surface_profile(surface, {});
                output.colors.reset(profile);
            }
        }
        // A detached canvas may display a different project from the one
        // controlling the tool panels. Convert each source once to this screen.
        if (parked.empty()) {
            output.passive.clear();
            active.present(frame);
            return;
        }
        if (std::ranges::any_of(frame.damage, [&](auto r) { return r.clipped(frame.viewport) == frame.viewport; })) {
            std::erase_if(output.passive, [&](const auto& slot) {
                return !std::ranges::any_of(frame.draws, [&](const auto& d) {
                    return d.image && d.color_space == slot.first;
                });
            });
        }
        active.present(frame, [&](std::uint64_t serial) -> DisplayColors& {
            auto other = parked.find(serial);
            if (other == parked.end()) return active;
            auto [slot, inserted] = output.passive.try_emplace(serial);
            if (inserted) {
                const auto& monitor = surface ? output.monitor : screen_profile;
                if (active.managed()) slot->second.reset(other->second.profile, monitor);
                else slot->second.reset(other->second.profile);
            }
            return slot->second;
        });
    } catch (const std::exception& e) {
        active = {};
        output.passive.clear();
        window->set_surface_profile(surface, {});
        rebuild = true;
        message(tr("icc.error") + tr(e.what()));
    }
}
void App::open_color_panel() {
    modal_color = true;
    previous_profile = profile;
    profile_notice.clear();
    rebuild = true;
}
void App::choose_icc(bool proof) {
    if (dialog)
        return;
    dialog = true;
    window->open_file([this, proof](std::string name) {
        dialog = false;
        if (name.empty() || !modal_color)
            return;
        try {
            auto path = path_of(name);
            auto ext = utf8(path.extension());
            for (auto& ch : ext)
                if (ch >= 'A' && ch <= 'Z')
                    ch += 'a' - 'A';
            if (ext != ".icc" && ext != ".icm")
                throw std::invalid_argument(tr("icc.bad_file"));
            auto file = read_file(path);
            auto space = inspect_icc(file);
            if (!proof && space != ProfileSpace::RGB)
                throw std::invalid_argument(tr("icc.working_only"));
            auto config = profile;
            auto& target = proof ? config.proof : config.working;
            target.assign(file.begin(), file.end());
            if (proof)
                config.preview = true;
            apply_color_profile(std::move(config));
            profile_notice.clear();
        } catch (const std::exception& e) {
            profile_notice = tr("icc.error") + tr(e.what());
            rebuild = true;
        }
    });
}
void ProjectSession::save_color_settings(const ColorProfile& value) {
    auto dest = project.metadata().path();
    if (dest.empty()) {
        dest = project.sheet_path();
        if (dest.empty() && project.active_id()) dest = project.active().document->path;
        if (dest.empty()) throw std::invalid_argument("icc.save_first");
        dest += ".retas.msgpack";
    }
    if (writing() || cut.job.valid()) throw std::invalid_argument("cut.writing");
    project.save_profile(dest, value);
}
void App::color_panel(Box screen) {
    auto w = std::min(584.f, screen.w - 20), h = std::min(525.f, screen.h - 20);
    const auto cancel = [this] {
        apply_color_profile(previous_profile);
        modal_color = false;
        rebuild = true;
    };
    Widget modal{Dlg, 0, Kind::Modal, {(screen.w - w) / 2, (screen.h - h) / 2, w, h}, 35};
    modal.translucent = preferences_.placement != GlassPlacement::Off;
    modal.radius = 16;
    auto finish = [this, cancel](SettingsChoice choice) {
        if (choice == SettingsChoice::Discard) { cancel(); return; }
        if (choice == SettingsChoice::Save) {
            try {
                save_color_settings(profile);
            } catch (const std::exception& ex) {
                profile_notice = tr("icc.error") + tr(ex.what());
                rebuild = true;
                return;
            }
            temporary_color.reset();
            if (std::ranges::none_of(parked, [](auto& item) { return item.second.temporary_color.has_value(); }))
                temporary_settings.erase(SettingsArea::Color);
            message(tr("icc.saved") + utf8(project.metadata().path().filename()));
        } else if (profile != previous_profile) {
            if (!temporary_color) temporary_color = previous_profile;
            temporary_settings.insert(SettingsArea::Color);
            message(tr("settings.session_hint"));
        }
        modal_color = false;
        rebuild = true;
    };
    settings_modal(std::move(modal), 13002, [this, finish] {
        request_settings_exit(SettingsArea::Color, profile != previous_profile, finish);
    }, {w-47, 12, 30, 30});
    label(13001, Dlg, {19, 9, w - 71, 36}, tr("icc.settings"), 18);
    const auto width = w - 49;
    constexpr Id body = 13003;
    put({body, Dlg, Kind::Group, {16, 50, w - 25, h - 110}});
    label(13004, body, {3, 0, width, 22}, tr("icc.monitor") + "   " + safe_name(screen_profile), 12);
    auto update = [this](ColorProfile config) {
        try {
            apply_color_profile(std::move(config));
            profile_notice.clear();
        } catch (const std::exception& e) {
            profile_notice = tr("icc.error") + tr(e.what());
            rebuild = true;
        }
    };
    auto control = [&](bool proof, float y) {
        const Id id = proof ? 13010 : 13005;
        label(id, body, {3, y, 121, 31}, tr(proof ? "icc.proof" : "icc.working"));
        const auto& icc = proof ? profile.proof : profile.working;
        std::vector<std::string> items{tr(proof ? "icc.none" : "icc.srgb")};
        std::size_t selected = 0;
        std::vector<StockProfile> named;
#ifdef __APPLE__
        for (auto value : {StockProfile::SRGB,
                           StockProfile::DisplayP3,
                           StockProfile::AdobeRGB,
                           StockProfile::Rec709,
                           StockProfile::Rec2020,
                           StockProfile::GenericCMYK}) {
            if (!proof && value == StockProfile::GenericCMYK)
                continue;
            ICC stock;
            try {
                stock = stock_profile(value);
            } catch (const std::runtime_error&) {
                continue;
            } // Availability varies with the OS.
            if (icc == stock)
                selected = items.size();
            items.push_back(safe_name(stock));
            named.push_back(value);
        }
#endif
        if (!icc.empty() && !selected) {
            selected = items.size();
            items.push_back(safe_name(icc));
        }
        dropdown(id + 1,
                 body,
                 {125, y, width - 237, 31},
                 std::move(items),
                 selected,
                 [this, proof, named, update](auto n) {
                     if (n > named.size())
                         return;
                     auto next = profile;
                     auto& bytes = proof ? next.proof : next.working;
                     bytes = n ? stock_profile(named[n - 1]) : ICC{};
                     if (proof)
                         next.preview = n != 0;
                     update(std::move(next));
                 });
        button(id + 2, body, {width - 106, y, 106, 31}, tr("icc.pick"), [this, proof] { choose_icc(proof); });
    };
    control(false, 30);
    control(true, 70);
    label(13015, body, {3, 110, 121, 31}, tr("icc.render"));
    dropdown(13016,
             body,
             {125, 110, width - 125, 31},
             {tr("icc.relative"), tr("icc.perceptual"), tr("icc.saturation"), tr("icc.absolute")},
             unsigned(profile.intent),
             [this, update](auto i) {
                 auto c = profile;
                 c.intent = RenderingIntent(i);
                 update(std::move(c));
             });
    button(
        13017,
        body,
        {0, 151, width / 2 - 4, 31},
        tr("icc.bpc"),
        [this, update] {
            auto c = profile;
            c.compensate_black = !c.compensate_black;
            update(std::move(c));
        },
        profile.compensate_black);
    button(
        13018,
        body,
        {width / 2 + 3, 151, width / 2 - 3, 31},
        tr("icc.preview"),
        [this, update] {
            auto c = profile;
            c.preview = !c.preview;
            update(std::move(c));
        },
        profile.preview,
        !profile.proof.empty());
    if (!profile.proof.empty() && cache.contains(project.active_id()) && cache.at(project.active_id()).thumb) {
        auto thumb = cache.at(project.active_id()).thumb;
        if (!proof_before || !proof_after) {
            auto preview = [&](bool proof) {
                DisplayColors colors;
                auto config = profile;
                config.preview = proof;
                colors.reset(config, display.managed() ? screen_profile : ICC{});
                auto pic = std::make_shared<ui::Image>(thumb->width, thumb->height);
                pic->rgba = colors.convert(thumb->rgba);
                return pic;
            };
            proof_before = preview(false);
            proof_after = preview(true);
        }
        for (int i = 0; i < 2; ++i) {
            Widget pic{Id(13019 + i), body, Kind::Canvas, {i * width / 2, 194, width / 2 - 3, 111}};
            pic.paint = [this, i](auto& painter, Box r) {
                const auto& src = i ? proof_after : proof_before;
                if (!src)
                    return;
                auto factor = std::min(r.w / src->width, r.h / src->height);
                const float w = src->width * factor, h = src->height * factor;
                painter.image({r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}, src);
            };
            put(pic);
            label(13021 + i,
                  body,
                  {i * width / 2, 306, width / 2 - 3, 20},
                  tr(i ? "icc.simulate" : "icc.original"),
                  12,
                  ui::Align::Center);
        }
    } else {
        label(13023, body, {0, 209, width, 27}, tr("icc.compare"), 12, ui::Align::Center);
        Widget colors{13024, body, Kind::Canvas, {8, 251, width - 16, 48}};
        colors.paint = [](auto& p, auto r) {
            constexpr unsigned values[] = {0xff3311,
                                           0xff9124,
                                           0xfce431,
                                           0x2fd85a,
                                           0x2be7ee,
                                           0x275dde,
                                           0xc048cc,
                                           0x704433,
                                           0x101010,
                                           0x808080,
                                           0xf0f0f0};
            const auto step = r.w / std::size(values);
            for (std::size_t i = 0; i < std::size(values); ++i)
                p.box({r.x + i * step, r.y, step - 1, r.h}, ui::Color::rgb(values[i]), 2, {}, 0, 1);
        };
        put(colors);
    }
    label(13025, body, {2, 332, width, 22}, tr("icc.assign"), 12);
    label(13026, body, {2, 355, width, 22}, tr("icc.metadata"), 12);
    label(13027, body, {2, 380, width, 22}, profile_notice, 12);
    scene().set_vertical_scroll(body, 406, 0);
    button(13028, Dlg, {w - 409, h - 49, 90, 32}, tr("settings.close"), [this]{dismiss_settings();});
    button(13029, Dlg, {w - 310, h - 49, 148, 32}, tr("icc.session"), [finish] {
        finish(SettingsChoice::Session);
    });
    button(
        13030,
        Dlg,
        {w - 153, h - 49, 135, 32},
        tr("icc.file"),
        [finish] { finish(SettingsChoice::Save); },
        true);
}
} // namespace retas::studio
