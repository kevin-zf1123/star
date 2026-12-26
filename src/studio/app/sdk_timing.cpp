#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/protocol.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using sdk::Json;
Json timing_call(App& app, const Contribution& item, std::string_view method, Json args) {
    auto reply = app.sdk_request({"star", STAR_TIMELINE_READ, item.activation},
                                 {Json{{"method", method}, {"params", std::move(args)}}.dump(), {}});
    auto body = sdk::parse(reply.packet.json);
    if (!reply)
        throw std::runtime_error(body.value("message", tr("work.stale")));
    return body;
}
std::string frame_label(size_t f) {
    return tr("commands.frame") + std::to_string(f + 1);
}
}  // namespace
bool App::sdk_show_timing(std::string_view name) {
    if (sdk_view().busy || !project.sheet() || sdk_filter || work_job.valid() || !project.frame_count() ||
        track >= layers(project.sheet()->data(), bank).size())
        return false;
    for (const auto& item : plugins.contributions()) {
        if (item.grant != STAR_TIMELINE_READ ||
            name != "SDK_TIMING/" + item.plugin + "/" + item.id + "/" + std::to_string(item.version))
            continue;
        try {
            auto ctx = timing_call(*this, item, "project.get", Json::object());
            auto preview = std::make_shared<TimingPreview>();
            preview->item = item;
            preview->serial = project_serial;
            preview->revision = ctx.at("timingRevision").get<uint64_t>();
            preview->session = ctx.at("session").get<std::string>();
            preview->page = project.current_timeline();
            preview->track = track;
            preview->bank = bank;
            auto total = size_t(project.frame_count());
            const size_t first = total <= 512 || frame <= 256 ? 0 : std::min(frame - 256, total - 512);
            auto out = timing_call(*this, item, "timeline.preview",
                                   {{"session", preview->session},
                                    {"timeline", preview->page},
                                    {"revision", preview->revision},
                                    {"bank", ctx.at("bank")},
                                    {"track", track},
                                    {"first", first},
                                    {"count", std::min<size_t>(total, 512)},
                                    {"plugin", item.plugin},
                                    {"id", item.id},
                                    {"version", item.version},
                                    {"options", {{"focus", frame}}}});
            const auto& data = out.at("preview");
            auto& rows = preview->rows;
            if (item.kind == "playback") {
                for (auto& f : data.at("frames"))
                    rows.emplace_back(f.get<size_t>(), frame_label(f.get<size_t>()));
            } else if (item.kind == "interpolation") {
                size_t f = first;
                for (auto& value : data.at("values")) {
                    rows.emplace_back(f, frame_label(f) + "  ·  " + value.dump());
                    ++f;
                }
            } else {
                auto key = item.kind == "onion" ? "references" : item.kind == "inbetween" ? "proposals" : "markers";
                for (auto& row : data.at(key)) {
                    auto f = row.at("frame").get<size_t>();
                    std::string label = frame_label(f);
                    if (row.contains("last") && row.at("last") != f)
                        label += "–" + std::to_string(row.at("last").get<size_t>() + 1);
                    if (row.contains("label"))
                        label += "  ·  " + row.at("label").get<std::string>();
                    if (row.contains("opacity"))
                        label += "  ·  " + std::to_string(std::lround(100. * row.at("opacity").get<double>())) + "%";
                    if (row.contains("drawing"))
                        label += "  ·  #" + row.at("drawing").dump();
                    rows.emplace_back(f, std::move(label));
                }
            }
            sdk_timing = std::move(preview);
            rebuild = true;
            return true;
        } catch (const std::exception& ex) {
            message(ex.what());
            return false;
        }
    }
    return false;
}
bool App::sdk_timing_seek(size_t row) {
    auto preview = sdk_timing;
    if (!preview || row >= preview->rows.size())
        return false;
    try {
        const auto ctx = timing_call(*this, preview->item, "project.get", Json::object());
        if (preview->serial != project_serial || ctx.at("session") != preview->session ||
            ctx.at("timingRevision") != preview->revision || ctx.at("timeline") != preview->page || motion ||
            home.visible || gesture || helper_drag || dialog || work_job.valid() || file_view.open)
            throw std::runtime_error(tr("work.stale"));
        bank = preview->bank;
        track = preview->track;
        // Preview navigation never opens the missing-mapping editor on a blank cell.
        struct Restore {
            bool& flag;
            bool value;
            ~Restore() { flag = value; }
        } restore{suppress_mapping, suppress_mapping};
        suppress_mapping = true;
        seek(preview->rows[row].first);
        preview->position = row;
        rebuild = true;
        return true;
    } catch (const std::exception& ex) {
        sdk_timing.reset();
        rebuild = true;
        message(ex.what());
        return false;
    }
}
void App::sdk_poll_timing() {
    auto preview = sdk_timing;
    if (!preview)
        return;
    if (preview->serial != project_serial || motion || home.visible || file_view.open || opening.valid() ||
        project.current_timeline() != preview->page || !project.sheet()) {
        sdk_timing.reset();
        rebuild = true;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!preview->play || now < preview->next || preview->rows.empty())
        return;
    const auto row = (preview->position + 1) % preview->rows.size();
    if (sdk_timing_seek(row)) {
        preview->next =
            now + std::chrono::microseconds(int64_t(1000000. / std::clamp(double(project.frame_rate()), 1., 120.)));
        if (row < preview->offset || row >= preview->offset + 6)
            preview->offset = row;
    }
}
void App::sdk_timing_panel(ui::Rect v) {
    auto model = sdk_timing;
    if (!model)
        return;
    const float w = std::min(330.f, v.w - 16);
    const size_t visible = std::clamp(int((v.h - 132) / 32), 1, 8);
    const float h = 94 + visible * 32;
    ui::Widget modal{
        Dlg, 0, ui::Kind::Modal, {v.x + v.w - w - 8, v.y + std::min(44.f, std::max(0.f, v.h - h - 4)), w, h}, 24};
    modal.radius = 12;
    settings_modal(std::move(modal), SettingsClose, [this] {
        sdk_timing.reset();
        rebuild = true;
    });
    label(dynamic_id++, Dlg, {14, 8, w - 68, 30}, model->item.title, 16);
    if (model->rows.empty())
        label(dynamic_id++, Dlg, {14, 44, w - 28, 28}, tr("cursor.none"), 13);
    auto offset = model->offset;
    for (size_t i = 0; i < visible && i + offset < model->rows.size(); ++i) {
        auto row = i + offset;
        const auto& [f, text] = model->rows[row];
        button(
            dynamic_id++, Dlg, {12, 44 + float(i) * 32, w - 24, 28}, text,
            [this, model, row] {
                if (model == sdk_timing) {
                    model->play = false;
                    sdk_timing_seek(row);
                }
            },
            model->play ? row == model->position : frame == f, true, text);
    }
    icon(
        dynamic_id++, Dlg, {12, h - 43, 36, 31}, Glyph::Back, tr("key_manager.previous_drawing"),
        [this, model, visible] {
            model->offset = model->offset > visible ? model->offset - visible : 0;
            rebuild = true;
        },
        false, offset > 0);
    icon(
        dynamic_id++, Dlg, {w - 48, h - 43, 36, 31}, Glyph::Forward, tr("key_manager.next_drawing"),
        [this, model, visible] {
            if (model->offset + visible < model->rows.size())
                model->offset += visible;
            rebuild = true;
        },
        false, offset + visible < model->rows.size());
    if (model->item.kind == "playback") {
        button(
            dynamic_id++, Dlg, {54, h - 43, w - 108, 31}, tr(model->play ? "top.pause" : "key_manager.start_playback"),
            [this, model] {
                if (sdk_timing != model)
                    return;
                model->play = !model->play;
                if (model->play && sdk_timing_seek(model->position))
                    model->next = std::chrono::steady_clock::now() +
                                  std::chrono::microseconds(
                                      int64_t(1000000. / std::clamp(double(project.frame_rate()), 1., 120.)));
                rebuild = true;
            },
            model->play, !model->rows.empty());
    } else {
        auto count = model->rows.size();
        label(dynamic_id++, Dlg, {58, h - 43, w - 116, 31},
              std::to_string(count ? offset + 1 : 0) + "–" + std::to_string(std::min(offset + visible, count)) + " / " +
                  std::to_string(count),
              13);
    }
}
}  // namespace retas::studio
#endif
