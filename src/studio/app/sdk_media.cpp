#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/protocol.hpp"
#include "../../canvas/effect_render.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using sdk::Json;
bool active(const Plugins& plugins, const Contribution& item) {
    return std::ranges::any_of(plugins.contributions(item.kind), [&](const auto& entry) {
        return entry.plugin == item.plugin && entry.id == item.id && entry.version == item.version &&
               entry.activation == item.activation;
    });
}
star::Result call(App& app, const PluginCaller& actor, std::string_view method, const Json& args,
                  const std::vector<uint8_t>& bytes = {}) {
    return app.sdk_request(actor, {Json{{"method", method}, {"params", args}}.dump(), bytes});
}
Json response(const star::Result& r) {
    auto out = sdk::parse(r.packet.json);
    if (!r)
        throw std::runtime_error(out.value("message", "Extension error " + std::to_string(r.status)));
    return out;
}
PluginCaller process_owner(const Contribution& item) {
    // A user-selected operation has a narrow editor-side authority. Its worker
    // receives only the tile. It has no access to this host table.
    return {"star",
            unsigned(STAR_DOCUMENT_READ) | STAR_DOCUMENT_WRITE | STAR_FILTERS | STAR_FORMATS | STAR_FILE_READ |
                STAR_FILE_WRITE | STAR_JOBS | STAR_TIMELINE_READ,
            item.activation};
}
ui::Picture preview(DocumentData data, const std::vector<uint8_t>& pixels, bool smooth) {
    auto& raster = *data.active_plane()->raster;
    auto src = pixels.data();
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x, src += 4)
            raster.set_pixel(x, y, Pixel::rgba8(src[0], src[1], src[2], src[3]));
    data.active_plane()->pixels_changed = true;
    PreviewOptions options;
    options.drawing_plane_inks = true;
    options.drawing_vector_antialias = smooth;
    const int w = data.base.width(), h = data.base.height();
    auto image = PreviewScene(data, nullptr, {}, options).render_layers({0, 0, w, h});
    auto output = std::make_shared<ui::Image>(w, h);
    output->color_space = 1;
    canvas::effect_rgba(image, output->rgba, {});
    return output;
}
}  // namespace
struct App::ProviderPreview {
    Contribution item;
    DrawingKey key;
    uint64_t serial{};
    Json job, target;
    ui::Picture picture;
    std::future<ui::Picture> rendering;
    std::vector<uint8_t> pixels;
    size_t bytes{};
    bool show{true};
    std::chrono::steady_clock::time_point renew{};
};
void App::sdk_unload(uint64_t activation) {
    sdk_drop_preferences(activation);
    if (sdk_contact &&
        std::ranges::any_of(sdk_contact->stages, [&](auto& stage) { return stage.activation == activation; }))
        cancel();
    if (sdk_form && sdk_form->command.activation == activation)
        sdk_form.reset();
    if (sdk_timing && sdk_timing->item.activation == activation)
        sdk_timing.reset();
    if (sdk_filter && sdk_filter->item.activation == activation) {
        sdk_filter.reset();
        if (window && scene().contains(Canvas))
            scene().invalidate(Canvas);
    }
    if (sdk_session)
        sdk_session->unload(activation);
    for (auto& [_, cut] : parked)
        if (cut.sdk_session)
            cut.sdk_session->unload(activation);
    std::erase_if(sdk_stages, [&](const auto& c) { return c.activation == activation; });
    if (auto defaults = sdk_default_keys.find(activation); defaults != sdk_default_keys.end()) {
        for (auto& binding : defaults->second)
            std::erase(keys.menu, binding);
        sdk_default_keys.erase(defaults);
    }
    std::erase_if(sdk_failed_slots, [&](auto& s) { return s.first == activation; });
    command_ui.indexed = false;
    sdk_values.clear();
    rebuild = true;
}
bool App::sdk_media(std::string_view name) {
    if (sdk_filter || filter_editor || home.visible || !project.editable() || sdk_view().busy)
        return false;
    const auto slash = name.find('/');
    if (slash == name.npos)
        return false;
    auto suffix = name.substr(slash + 1);
    for (auto& item : plugins.contributions()) {
        if (item.plugin + "/" + item.id + "/" + std::to_string(item.version) != suffix)
            continue;
        auto actor = process_owner(item);
        const auto session = response(call(*this, actor, "project.get", Json::object())).at("session");
        auto target = response(call(*this, actor, "document.get", {{"session", session}})).at("target");
        auto request = Json{{"session", session}, {"plugin", item.plugin}, {"id", item.id}, {"version", item.version}};
        if (name.starts_with("SDK_FILTER/")) {
            if (item.grant != STAR_FILTERS)
                return false;
            auto& data = project.active().document->data;
            auto* plane = data.active_plane();
            if (!plane || !plane->raster || plane->raster->depth != 32 || plane->family != 0x10000001 ||
                uint64_t(data.base.width()) * data.base.height() > STAR_DATA_LIMIT / 4) {
                message(tr("layout.extension_did_not_run") + "RGBA8");
                return false;
            }
            const int w = plane->raster->width, h = plane->raster->height;
            auto draft = std::make_shared<ProviderPreview>();
            draft->serial = project_serial;
            draft->key = project.key(project.active_id());
            draft->item = item;
            draft->bytes = size_t(w) * h * 4;
            draft->target = target;
            request.update(Json{{"x", 0}, {"y", 0}, {"width", w}, {"height", h}, {"target", target}});
            request["parameters"] = sdk::parse(item.descriptor).value("parameters", Json::object());
            if (item.kind == "blend") {
                // Use the last different drawing, skipping repeated holds and blank cells.
                auto ctx = response(call(*this, actor, "project.get", Json::object()));
                std::optional<size_t> previous;
                if (project.sheet() && !unbound && track < layers(project.sheet()->data(), bank).size())
                    for (auto i = frame; i > 0; --i) {
                        auto id = project.resolve(bank, track, i - 1);
                        if (id && *id != project.active_id()) {
                            previous = i - 1;
                            break;
                        }
                    }
                if (!previous) {
                    message(tr("sdk.no_previous"));
                    return false;
                }
                Json source = {{"bank", ctx.at("bank")},
                               {"track", track},
                               {"frame", *previous},
                               {"surface", "composite"},
                               {"x", 0},
                               {"y", 0},
                               {"width", w},
                               {"height", h},
                               {"halo", 0}};
                request["inputs"] = {{"timeline", ctx.at("timeline")},
                                     {"revision", ctx.at("timingRevision")},
                                     {"sources", Json::array({source})}};
            }
            auto started = call(*this, actor, "image.start", request);
            if (!started) {
                message(tr("layout.extension_did_not_run") +
                        sdk::parse(started.packet.json).value("message", item.title));
                return false;
            }
            draft->job = response(started);
            draft->job["session"] = session;
            sdk_filter = std::move(draft);
            rebuild = true;
            return true;
        }
        if (item.kind != "codec" && item.kind != "format" && item.kind != "export")
            return false;
        const bool write = name.starts_with("SDK_EXPORT/");
        if (!write && item.kind == "export")
            return false;
        auto chosen = [this, request, actor, target, write, item](std::string path) mutable {
            dialog = false;
            if (path.empty())
                return;
            try {
                auto current = response(call(*this, actor, "document.get", {{"session", request.at("session")}}));
                if (!active(plugins, item) || current.at("target") != target)
                    throw std::runtime_error(tr("work.stale"));
                request["path"] = std::move(path);
                auto result = call(*this, actor, write ? "file.export" : "file.import", request);
                (void)response(result);
                message(write ? tr("export.done") : tr("work.saved"));
            } catch (const std::exception& ex) {
                message(ex.what());
            }
            rebuild = true;
        };
        dialog = true;
        if (write)
            window->save_file("drawing." + item.id, std::move(chosen));
        else
            window->open_file(std::move(chosen));
        return true;
    }
    return false;
}
void App::sdk_poll_filter() {
    if (!sdk_filter)
        return;
    auto& draft = *sdk_filter;
    if (project_serial != draft.serial || project.active_id() != draft.key.id || !project.current(draft.key) ||
        home.visible || motion || xview.open || file_view.open || !project.editable()) {
        sdk_finish_filter(false);
        return;
    }
    try {
        if (draft.picture) {
            auto now = std::chrono::steady_clock::now();
            if (now >= draft.renew) {
                auto request = draft.job;
                request["metadataOnly"] = true;
                auto status = response(call(*this, process_owner(draft.item), "job.poll", request));
                if (status.at("state") != "complete")
                    throw std::runtime_error(tr("work.stale"));
                draft.renew = now + std::chrono::seconds(60);
            }
            return;
        }
        if (draft.rendering.valid()) {
            if (draft.rendering.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return;
            draft.picture = draft.rendering.get();
            rebuild = true;
            if (scene().contains(Canvas))
                scene().invalidate(Canvas);
            return;
        }
        const auto actor = process_owner(draft.item);
        auto r = call(*this, actor, "job.poll", draft.job);
        auto status = response(r);
        if (status.at("state") == "running")
            return;
        if (status.at("status") != RETAS_OK || r.packet.data.size() != draft.bytes)
            throw std::runtime_error(tr("layout.extension_did_not_run") + draft.item.title);
        auto current = response(call(*this, actor, "document.get", {{"session", draft.job.at("session")}}));
        if (current.at("target") != draft.target)
            throw std::runtime_error(tr("work.stale"));
        draft.pixels = std::move(r.packet.data);
        draft.rendering = std::async(std::launch::async, preview, project.active().document->data, draft.pixels,
                                     options.live_antialias);
    } catch (const std::exception& ex) {
        sdk_finish_filter(false);
        message(ex.what());
    }
}
ui::Picture App::sdk_filter_picture(DrawingId id) const {
    if (!sdk_filter || !sdk_filter->show || sdk_filter->serial != project_serial || sdk_filter->key.id != id ||
        !project.current(sdk_filter->key))
        return {};
    return sdk_filter->picture;
}
void App::sdk_finish_filter(bool apply) {
    auto f = std::exchange(sdk_filter, {});
    if (!f)
        return;
    if (f->serial == project_serial) {
        auto actor = process_owner(f->item);
        bool consumed = false;
        if (apply && f->picture && active(plugins, f->item) && project.current(f->key)) {
            auto result = call(*this, actor, "image.apply", f->job);
            consumed = bool(result);
            if (!result)
                message(tr("layout.extension_did_not_run") + std::to_string(result.status));
        }
        if (!consumed && sdk_session && !f->job.is_null())
            sdk_session->discard(actor, f->job.at("job").get<std::string>());
    } else if (auto found = parked.find(f->serial);
               found != parked.end() && found->second.sdk_session && !f->job.is_null()) {
        found->second.sdk_session->discard(process_owner(f->item), f->job.at("job").get<std::string>());
    }
    rebuild = true;
    if (window && scene().contains(Canvas))
        scene().invalidate(Canvas);
}
void App::sdk_filter_panel(ui::Rect v) {
    if (!sdk_filter)
        return;
    const float w = std::min(362.f, v.w - 16);
    ui::Widget modal{Dlg, 0, ui::Kind::Modal, {v.x + v.w - w - 8, v.y + 44, w, 136}, 24};
    modal.radius = 12;
    settings_modal(std::move(modal), SettingsClose, [this] { sdk_finish_filter(false); });
    label(dynamic_id++, Dlg, {16, 8, w - 64, 30}, sdk_filter->item.title, 16);
    button(
        dynamic_id++, Dlg, {14, 44, w - 28, 32}, tr(sdk_filter->picture ? "fx.preview" : "tasks.preview"),
        [this] {
            if (sdk_filter) {
                sdk_filter->show = !sdk_filter->show;
                rebuild = true;
                scene().invalidate(Canvas);
            }
        },
        sdk_filter->show, bool(sdk_filter->picture));
    button(dynamic_id++, Dlg, {14, 88, (w - 36) / 2, 32}, tr("dialogs.cancel"), [this] { sdk_finish_filter(false); });
    button(
        dynamic_id++, Dlg, {22 + (w - 36) / 2, 88, (w - 36) / 2, 32}, tr("fx.apply"),
        [this] { sdk_finish_filter(true); }, true, bool(sdk_filter->picture));
}
}  // namespace retas::studio
#endif
