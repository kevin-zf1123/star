#include "app.hpp"
#include "retas/raster_export.hpp"
#include <algorithm>
#include <utility>

namespace retas::studio {
namespace {
constexpr unsigned shadow = 0x10040000, shadow_fill = 0x12400001, edge = 0x11410001, vector_art = 0x22100000;

Layer* owner(DocumentData& data, std::uint64_t key) {
    for (auto& layer : data.layers)
        if (layer.family == shadow && layer.common.runtime_identity == key)
            return &layer;
    return nullptr;
}
bool writable(const Layer& layer) {
    if (layer.opaque || layer.common.flags[0])
        return false;
    for (auto& plane : layer.planes)
        if (plane.family == edge && (plane.opaque || plane.common.flags[0]))
            return false;
    return true;
}
bool valid_target(const ProjectSession& session, const ShadowSync::Update& update) {
    auto doc = update.document.lock();
    if (!doc)
        return false;
    auto entries = session.project.drawings();
    auto at = std::ranges::find(entries, update.id, &Drawing::id);
    if (at == entries.end() || at->document != doc || at->reference_only || doc->data.unrestored_external_content)
        return false;
    if (!update.owner)
        return update.explicit_apply &&
               std::ranges::none_of(doc->data.layers, [](auto& l) { return l.family == shadow; });
    auto* layer = owner(doc->data, update.owner);
    return layer && writable(*layer) && (update.explicit_apply || layer->runtime_shadow_pending);
}
ShadowSync::Result generate(DocumentData frozen, std::stop_token token) {
    const auto old = std::ranges::find(frozen.layers, shadow, &Layer::family);
    std::optional<Raster> previous;
    if (old != frozen.layers.end()) {
        auto plane = std::ranges::find(old->planes, edge, &Plane::family);
        if (plane != old->planes.end())
            previous = plane->raster;
    }
    ShadowLayerOptions settings;
    settings.visible_vectors_only = true;
    create_shadow_layer(frozen, settings, token);
    auto it = std::ranges::find(frozen.layers, shadow, &Layer::family);
    if (it == frozen.layers.end())
        throw std::runtime_error("shadow.unsupported");
    const auto plane = std::ranges::find(it->planes, edge, &Plane::family);
    if (plane == it->planes.end() || !plane->raster)
        throw std::runtime_error("shadow.unsupported");
    const bool changed = !previous || !previous->same_pixels(*plane->raster);
    it->runtime_shadow_pending = false;
    return {std::move(*it), changed};
}
bool publish(Document& doc, const ShadowSync::Update& update, ShadowSync::Result result, std::uint64_t generation) {
    if (doc.state_generation() != generation)
        throw std::invalid_argument("shadow.stale");
    if (!update.owner) {
        doc.insert_layer(0, std::move(result.layer), tr("shadow.apply"));
        return true;
    }
    auto* layer = owner(doc.data, update.owner);
    if (!layer || !writable(*layer))
        throw std::invalid_argument("shadow.stale");
    auto target = std::ranges::find(layer->planes, edge, &Plane::family);
    auto incoming = std::ranges::find(result.layer.planes, edge, &Plane::family);
    if (!result.changed) {
        layer->runtime_shadow_pending = false;
        return false;
    }
    if (incoming == result.layer.planes.end() || !incoming->raster)
        throw std::runtime_error("shadow.unsupported");
    // A derived update belongs to the vector edit. Do not create a second
    // command or replace the user's paint, selection, visibility or modifiers.
    if (!update.explicit_apply) {
        if (target == layer->planes.end())
            throw std::invalid_argument("shadow.unsupported");
        doc.publish_shadow_boundary(std::size_t(layer - doc.data.layers.data()),
                                    std::size_t(target - layer->planes.begin()), std::move(*incoming->raster),
                                    generation);
    } else if (target == layer->planes.end()) {
        doc.insert_plane(std::size_t(layer - doc.data.layers.data()), layer->planes.size(), std::move(*incoming),
                         tr("shadow.apply"));
    } else {
        auto before = doc.data;
        layer->runtime_shadow_pending = false;
        target->raster = std::move(incoming->raster);
        target->ink.reset();
        target->pixels_changed = target->raster_modified = true;
        try {
            doc.commit(std::move(before), tr("shadow.apply"), HistorySelection::PreserveCurrent);
        } catch (...) {
            doc.data = std::move(before);
            throw;
        }
    }
    return true;
}
}  // namespace
bool ShadowSync::contains(DrawingId id) const {
    return (active && active->id == id) || std::ranges::find(pending, id, &Update::id) != pending.end();
}
void ShadowSync::enqueue(Update update) {
    const auto same = [&](const Update& entry) { return entry.id == update.id && entry.owner == update.owner; };
    if (active && same(*active)) {
        update.explicit_apply |= active->explicit_apply;
        stop.request_stop();
    }
    auto old = std::ranges::find_if(pending, same);
    if (old != pending.end()) {
        update.explicit_apply |= old->explicit_apply;
        *old = std::move(update);
    } else
        pending.emplace_back(std::move(update));
}

void App::request_shadow(bool manual, bool resume) {
    if ((!manual && !preferences_.auto_shadow) || !project.editable() || motion || xview.open || file_view.open ||
        home.visible || opening.valid())
        return;
    const auto& item = project.active();
    if (resume && shadows.contains(item.id))
        return;
    auto& doc = *item.document;
    auto& data = doc.data;
    if (data.unrestored_external_content || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_frame_move() || doc.has_text_preview() || doc.has_vanishing_point_move()) {
        if (manual)
            message(tr("shadow.unsupported"));
        return;
    }
    const bool source = std::ranges::any_of(data.layers, [](const Layer& layer) {
        return layer.family == vector_art && layer.common.flags[1] && !layer.opaque;
    });
    if (!source) {
        if (manual)
            message(tr("shadow.no_vectors"));
        return;
    }
    auto add = [&](Layer& target) {
        if (!writable(target)) {
            if (manual)
                message(tr("shadow.locked"));
            return;
        }
        if (resume && !target.runtime_shadow_pending)
            return;
        if (!manual) {
            if (std::ranges::find(target.planes, edge, &Plane::family) == target.planes.end())
                return;
            target.runtime_shadow_pending = true;
        }
        shadows.enqueue({item.id, target.common.runtime_identity, manual, item.document});
    };
    if (manual) {
        auto target = std::ranges::find(data.layers, shadow, &Layer::family);
        if (data.current_layer >= 0 && data.layers.at(data.current_layer).family == shadow)
            target = data.layers.begin() + data.current_layer;
        if (target == data.layers.end())
            shadows.enqueue({item.id, 0, true, item.document});
        else
            add(*target);
        if (shadows.contains(item.id))
            message(tr("shadow.syncing"));
    } else {
        for (auto& target : data.layers)
            if (target.family == shadow)
                add(target);
    }
}

void App::toggle_shadow_sync() {
    preferences_.auto_shadow = !preferences_.auto_shadow;
    if (!modal_settings && !opts.settings.empty() && !settings_error)
        preferences_.save(opts.settings);
    if (preferences_.auto_shadow)
        request_shadow();
    else {
        auto stop = [](ProjectSession& state) {
            auto& queue = state.shadows;
            if (queue.active && !queue.active->explicit_apply)
                queue.stop.request_stop();
            std::erase_if(queue.pending, [](const auto& request) { return !request.explicit_apply; });
            for (auto& entry : state.project.drawings())
                for (auto& layer : entry.document->data.layers)
                    if (layer.family == shadow)
                        layer.runtime_shadow_pending = false;
        };
        stop(*this);
        for (auto& [_, other] : parked)
            stop(other);
    }
    rebuild = true;
}

bool App::shadow_waits_for_input() const {
    if (!project.editable() || !shadows.contains(project.active_id()))
        return false;
    const auto* current = project.active().document->data.active_plane();
    return current && current->family == shadow_fill && options.tool == Tool::Bucket;
}

void App::poll_shadows(ProjectSession& s) {
    auto& q = s.shadows;
    if (!q.busy() && q.saves.empty())
        return;
    const bool front = &s == static_cast<ProjectSession*>(this);
    auto tell = [&](const char* key) {
        s.last_notice = tr(key);
        if (front)
            message(s.last_notice);
    };
    if (q.active) {
        if (q.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        auto update = *q.active;
        const bool active = front && project.active_id() == update.id;
        if (active &&
            (gesture || helper_drag || free_transform || (update.explicit_apply && (scene().modal() || dialog))))
            return;
        q.active.reset();
        const bool live = !q.stop.stop_requested() && valid_target(s, update);
        try {
            auto result = q.job.get();
            if (live) {
                auto doc = update.document.lock();
                if (doc->state_generation() != q.generation) {
                    // A different edit won the race. Re-snapshot only if the
                    // restored layer still requests an automatic boundary.
                    q.enqueue(update);
                } else {
                    bool changed = publish(*doc, update, std::move(result), q.generation);
                    if (changed) {
                        s.prepared.erase(update.id);
                        s.requested.erase(update.id);
                        if (front && frames)
                            frames->observe(s.project.key(update.id));
                        if (front) {
                            composition.clear();
                            if (active) {
                                // A background boundary refresh must not undo the user's
                                // layer-specific bucket choice or a later manual switch.
                                if (!supports(options.tool))
                                    resolve_tool();
                                refresh();
                            } else
                                request(update.id, false);
                        }
                    }
                    if (update.explicit_apply)
                        tell(changed ? "shadow.applied" : "shadow.current");
                }
            }
        } catch (const std::exception&) {
            if (live) {
                if (auto doc = update.document.lock())
                    if (auto* item = owner(doc->data, update.owner))
                        item->runtime_shadow_pending = false;
                tell("shadow.failed");
            }
        }
    }
    while (!q.pending.empty() && !q.active) {
        auto update = q.pending.front();
        q.pending.pop_front();
        if (!valid_target(s, update))
            continue;
        auto doc = update.document.lock();
        try {
            DocumentData frozen;
            frozen.base = doc->data.base;
            frozen.dga = doc->data.dga;
            for (auto& layer : doc->data.layers)
                if ((layer.family == vector_art && layer.common.flags[1]) ||
                    (layer.family == shadow && layer.common.runtime_identity == update.owner))
                    frozen.layers.push_back(layer);
            if (std::ranges::find(frozen.layers, vector_art, &Layer::family) == frozen.layers.end()) {
                if (auto* item = owner(doc->data, update.owner))
                    item->runtime_shadow_pending = false;
                if (update.explicit_apply)
                    tell("shadow.no_vectors");
                continue;
            }
            q.generation = doc->state_generation();
            q.stop = std::stop_source{};
            q.job = std::async(std::launch::async, generate, std::move(frozen), q.stop.get_token());
            q.active = std::move(update);
        } catch (const std::exception&) {
            if (auto* item = owner(doc->data, update.owner))
                item->runtime_shadow_pending = false;
            tell("shadow.failed");
        }
    }
    if (front && !q.busy())
        rebuild = true;
    for (auto it = q.saves.begin(); it != q.saves.end();) {
        if (q.contains(it->first)) {
            ++it;
            continue;
        }
        auto [id, path] = *it;
        it = q.saves.erase(it);
        try {
            s.enqueue_save(id, std::move(path), preferences_.saved_minimum_width);
        } catch (const std::exception& e) {
            s.fail_saves(e);
        }
    }
}
}  // namespace retas::studio
