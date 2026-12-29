#include "app.hpp"
#ifndef RETAS_MOBILE
#include "../plugins/protocol.hpp"
#include "../media/image.hpp"
#include "../media/decoder.hpp"
#include <algorithm>

namespace retas::studio {
namespace sdk {
star::Result workspace(App&, const PluginCaller&, const std::string&, const star::Packet&);
}
sdk::View App::sdk_view() {
    sdk::View view{project, work_job, &plugins, bank, track, frame, unbound};
    view.desktop = true;
    view.busy = busy() || gesture || releasing() || dragging || helper_drag || dialog || opening.valid() || motion ||
                playing || home.visible || file_view.open || canvas_size || free_transform || point_path ||
                configuration || shortcuts_open || stage_editor || filter_editor || sdk_timing || sdk_form;
    view.coordinates = [this](sdk::View& view) {
        view.bank = bank;
        view.track = track;
        view.frame = frame;
        view.unbound = unbound;
        view.rectangle.reset();
        view.selection = &timeline_selection;
        if (xview.open) {
            const auto& a = xview.anchor;
            const auto& b = xview.cursor;
            view.rectangle = {{std::min(a.track, b.track), std::min(a.frame, b.frame), std::max(a.track, b.track),
                               std::max(a.frame, b.frame)}};
        }
    };
    view.coordinates(view);
    view.light_changed = [this] { refresh_light(); };
    if (!checking.valid())
        view.update_pin = [this](DrawingId id) { return update_pin(id); };
    view.decode_reference = [](const auto& path) { return media::reference_document(path); };
    view.inspect_media = [](const auto& path) { return media::inspect(path); };
    view.media_changed = [this] { media_change(); };
    view.paper_changed = [this](auto paper) { change_paper(std::move(paper)); };
    view.workbench = [this](const auto& caller, const auto& method, const auto& args) {
        return sdk::workspace(*this, caller, method, args);
    };
    view.activate = [this](DrawingId id) { activate(id); };
    view.seek = [this](Placement at) {
        bank = at.bank;
        track = at.track;
        seek(at.frame);
    };
    view.timeline = [this](size_t page, bool added) { select_timeline(page, added); };
    view.stage = [this](TimelineStage stage) { commit_composition(std::move(stage)); };
    view.command = [this](unsigned op) { return command(op); };
    view.history = [this](bool redo) { return sdk_history(redo); };
    view.timing_history = [this](bool redo) -> int {
        auto* sheet = project.sheet();
        if (!sheet || !(redo ? sheet->can_redo() : sheet->can_undo()))
            return RETAS_DENIED;
        observe_edits();
        const auto page = project.current_timeline();
        const auto* next =
            edits.top(redo, {project_serial, project.active_id(), page}, !xview.open && project.editable());
        if (next && (next->kind != EditKind::Timeline || next->scope.page != page))
            return RETAS_DENIED;
        auto before = sheet->content_revision();
        sheet_history(redo);
        return sheet->content_revision() != before ? RETAS_OK : RETAS_DENIED;
    };
    view.refresh = [this] {
        observe_edits();
        if (project.sheet())
            invalidate_stage();
        refresh();
    };
    view.attached = [this] {
        progress = {};
        for (auto& [_, panel] : panels.layout.panels)
            if (panel.kind == Panel::Assignments)
                panel.work = {};
    };
    if (!opts.settings.empty())
        view.preferences = opts.settings.parent_path();
    return view;
}
int App::sdk_history(bool redo) {
    if (file_view.open || xview.open || !project.editable())
        return RETAS_DENIED;
    observe_edits();
    auto& d = *project.active().document;
    if (!(redo ? d.can_redo() : d.can_undo()))
        return RETAS_DENIED;
    const auto* next = edits.top(redo, {project_serial, project.active_id(), project.current_timeline()}, true);
    if (next && (next->kind != EditKind::Drawing || next->scope.drawing != project.active_id()))
        return RETAS_DENIED;
    auto before = d.state_generation();
    if (next) {
        auto route = *next;
        edits.step(*this, redo, route);
        reset_history_observers();
    } else {
        // No routed item owns this step. Replay only this drawing's native history.
        auto key = project.key(project.active_id());
        strokes.history_step(project, redo ? StrokeQueue::HistoryStep::Redo : StrokeQueue::HistoryStep::Undo);
        replay_paint(key, redo);
        edits.observe(project_serial, project.active(), true);
        refresh();
    }
    return d.state_generation() != before ? RETAS_OK : RETAS_FAILED;
}
star::Result App::sdk_request(const PluginCaller& caller, const star::Packet& packet) {
    if (!sdk_session)
        sdk_session = std::make_shared<sdk::Session>();
    auto v = sdk_view();
    if (sdk_contact && sdk_contact->proposal)
        v.busy = true;
    if (home.visible || opening.valid() || !project_serial) {
        auto r = sdk::checked([&] {
            auto j = sdk::parse(packet.json);
            sdk::require(j.at("method") == "system.describe", "No focused cut", STAR_BUSY);
            return sdk_session->call(v, caller, packet);
        });
        return r;
    }
    auto writing = work_job.valid();
    auto answer = sdk_session->call(v, caller, packet);
    if (!writing && work_job.valid()) {
        work_view = 0;
        work_notice.clear();
        rebuild = true;
    }
    return answer;
}
void App::sdk_poll() {
    if (!sdk_endpoint && !sdk_session && plugins.contributions().empty())
        return;
    if (!sdk_session)
        sdk_session = std::make_shared<sdk::Session>();
    if (sdk_focus != project_serial) {
        sdk_focus = project_serial;
        sdk_session->focus();
    }
    if (!home.visible && !opening.valid() && project_serial && !gesture && !helper_drag) {
        auto v = sdk_view();
        sdk_session->poll(v);
    }
    if (sdk_endpoint)
        sdk_endpoint->poll([this](const PluginCaller& c, const star::Packet& p) { return sdk_request(c, p); });
    if (sdk_form && (sdk_form->serial != project_serial || home.visible || opening.valid())) {
        sdk_form.reset();
        rebuild = true;
    }
    sdk_commands();
    sdk_poll_filter();
    sdk_poll_timing();
}
void App::sdk_checkpoint() {
    if (!sdk_session || plugins.contributions("event").empty())
        return;
    auto view = sdk_view();
    if (!sdk_session->checkpoint(view))
        message(tr("layout.extension_did_not_run") + "checkpoint");
}
}  // namespace retas::studio
#endif
