#include "app.hpp"
#include "edit_history.hpp"
#include <algorithm>
#include <utility>

namespace retas::studio {
void EditHistory::Branch::erase(std::function<bool(const Route&)> remove) {
    std::erase_if(order, [&](const Route& item) {
        if (!remove(item))
            return false;
        if (item.kind != EditKind::Drawing)
            std::erase_if(stacks[unsigned(item.kind)], [&](auto& change) { return change.number == item.number; });
        return true;
    });
}
void EditHistory::configure(HistoryOptions options) {
    if (options_ == options)
        return;
    options_ = options;
    if ((!options.enabled || !options.classes) && !composition()) {
        past_ = {};
        future_ = {};
        cursor_.clear();
        return;
    }
    auto obsolete = [&](const Route& r) { return r.kind < EditKind::Composition && !options.accepts(r.kind); };
    past_.erase(obsolete);
    future_.erase(obsolete);
}
void EditHistory::leave(std::uint64_t serial) {
    if (!serial)
        return;
    auto mine = [&](const Route& r) { return r.scope.project == serial; };
    past_.erase(mine);
    future_.erase(mine);
    std::erase_if(cursor_, [](const auto& e) { return e.second.owner.expired(); });
}
void EditHistory::select_workspace(const std::string& name, bool rename, bool remove) {
    if (rename || remove) {
        if (remove) {
            const auto departing = [&](const Route& r) { return r.workspace && r.workspace == workspace_; };
            past_.erase(departing);
            future_.erase(departing);
        }
        std::erase_if(workspaces_, [&](const auto& item) { return item.second == workspace_; });
        if (rename && workspace_) {
            workspaces_[name] = workspace_;
            return;
        }
    }
    auto& id = workspaces_[name];
    if (!id)
        id = ++last_workspace_;
    workspace_ = id;
}
void EditHistory::push(EditKind kind, EditScope scope, Apply action) {
    const bool local = kind == EditKind::Panels || kind == EditKind::Orbs;
    Route entry{++next_, kind, scope, local ? workspace_ : 0};
    // Global controls are shared, but a new stroke on a different drawing
    // cannot invalidate an independent cel's redo history.
    future_.erase([&](const Route& r) {
        if (r.workspace && r.workspace != workspace_)
            return false;
        if (scope.page && r.scope.page && scope.page != r.scope.page)
            return false;
        if (r.kind == EditKind::Drawing && kind != EditKind::Drawing && kind != EditKind::Canvas)
            return false;
        return !scope.project || !r.scope.project ||
               (scope.project == r.scope.project &&
                (!scope.drawing || !r.scope.drawing || r.scope.drawing == scope.drawing));
    });
    if (kind != EditKind::Drawing)
        past_.stacks[unsigned(kind)].push_back({entry.number, std::move(action)});
    past_.order.push_back(entry);
}
void EditHistory::observe(std::uint64_t serial, const Drawing& d, bool seed) {
    if (((!options_.enabled || !options_.classes) && !composition()) || d.reference_only)
        return;
    auto& seen = cursor_[d.id];
    const auto position = d.document->history_revision();
    if (!seed && !replaying_ && seen.owner.lock() == d.document && position > seen.position) {
        // Most commits advance once. Grouped native commands may publish
        // several history items in a single refresh.
        for (auto p = seen.position; p < position; ++p)
            push(EditKind::Drawing, {serial, d.id}, {});
    }
    seen = {d.document, position};
}
void EditHistory::add(EditKind k, EditScope s, Apply apply) {
    if (accepts(k) && apply)
        push(k, s, std::move(apply));
}
const EditHistory::Route* EditHistory::top(bool redo, EditScope current, bool drawing) const {
    if (!active())
        return nullptr;
    const auto& order = (redo ? future_ : past_).order;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        if (it->workspace && it->workspace != workspace_)
            continue;
        if (it->scope.project && it->scope.project != current.project)
            continue;
        if (it->scope.page && it->scope.page != current.page)
            continue;
        if (it->scope.drawing && (!drawing || it->scope.drawing != current.drawing))
            continue;
        return &*it;
    }
    return nullptr;
}
void EditHistory::step(App& app, bool redo, Route route) {
    auto& src = redo ? future_ : past_;
    auto& dest = redo ? past_ : future_;
    dest.order.reserve(dest.order.size() + 1);
    replaying_ = true;
    try {
        if (route.kind == EditKind::Drawing) {
            if (app.command(redo ? RETAS_REDO : RETAS_UNDO) != RETAS_OK)
                throw std::runtime_error("history.unavailable");
        } else {
            auto& stack = src.stacks.at(unsigned(route.kind));
            auto& inverse = dest.stacks.at(unsigned(route.kind));
            inverse.reserve(inverse.size() + 1);
            auto found = std::ranges::find(stack, route.number, &Action::number);
            if (found == stack.end())
                throw std::logic_error("history.unavailable");
            found->apply(app, redo);
            inverse.push_back(std::move(*found));
            stack.erase(found);
        }
        dest.order.push_back(route);
        std::erase_if(src.order, [&](const auto& e) { return e.number == route.number; });
        replaying_ = false;
    } catch (...) {
        replaying_ = false;
        throw;
    }
}
bool App::can_replay(bool redo) const {
    if (file_view.standalone) {
        auto* item = edits.top(redo, {}, false);
        return item && item->kind == EditKind::Files;
    }
    const bool canvas = !file_view.open && project.editable() && !xview.open;
    if (const auto* next = edits.top(redo, {project_serial, project.active_id(), project.current_timeline()}, canvas);
        next && next->kind != EditKind::Drawing)
        return true;
    return canvas && (redo ? project.active().document->can_redo() : project.active().document->can_undo());
}
bool App::replay_edit(bool redo) {
    if (!edits.active())
        return false;
    observe_edits();
    auto* route = edits.top(
        redo,
        file_view.standalone ? EditScope{} : EditScope{project_serial, project.active_id(), project.current_timeline()},
        !file_view.open && project.editable() && !xview.open);
    if (file_view.standalone && route && route->kind != EditKind::Files)
        return false;
    if (!route)
        return false;
    try {
        const auto kind = route->kind;
        edits.step(*this, redo, *route);
        reset_history_observers();
        if (kind != EditKind::Drawing)
            message(tr(redo ? "history.redone" : "history.undone") +
                        tr(kind == EditKind::Composition ? "stage.title" : history_labels.at(unsigned(kind))),
                    false);
        rebuild = true;
    } catch (const std::exception& ex) {
        message(tr(ex.what()));
    }
    return true;
}
void App::configure_history() {
    if (edits.options() == preferences_.history)
        return;
    edits.configure(preferences_.history);
    if (project.active_id())
        edits.observe(project_serial, project.active(), true);
    reset_history_observers();
}
}  // namespace retas::studio
