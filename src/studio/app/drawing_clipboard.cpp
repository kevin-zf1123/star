#include "app.hpp"
#include "../media/image.hpp"
#include "../project/movement.hpp"
#include "../../document/layer_plane_internal.hpp"
#include "../../document/selection/clipboard_stack.hpp"
#include "../../tools/vector/drawing_eraser.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "../../vector/edit/vector_ordinary_vert_clear.hpp"
#include "retas/vector_color_metadata.hpp"

namespace retas::studio {
namespace {
using Packet = std::shared_ptr<const SelectionCopyPacket>;
using Index = drawing_edit::Index;
constexpr std::size_t background_bytes = 256 * 1024;

bool settled(const Document& doc) {
    return !doc.has_floating_selection() && !doc.has_floating_transform() && !doc.has_frame_move() &&
           !doc.has_vanishing_point_move() && !doc.has_text_preview() && !doc.vector_indication_active;
}
std::uint64_t mask_generation(const Document& doc) {
    return doc.region_selection.mask ? doc.region_selection.mask->mutation_generation() : 0;
}
}  // namespace

// Only the window thread reads the live project. The worker owns a single
// drawing layer, a frozen selection and (when ready) an immutable pen index.
struct App::ClipboardWork {
    DrawingKey key;
    std::uint64_t serial{}, layer{}, plane{}, selection{}, mask{}, revision{};
    std::weak_ptr<Document> owner;
    bool cutting{}, pasting{}, to_current{};
    ArtChecks checks;
    std::vector<std::size_t> planes;
    Packet packet;
    std::optional<Layer> changed;

    void capture(DocumentData data, RegionSelection area, std::shared_ptr<const Index> index) {
        auto& current = data.layers.front();
        const auto slot = std::size_t(current.current_plane);
        const ArtTargets targets{{0, planes}};
        if (area.state == SelectionLayerState::FullPlane) {
            const bool single = planes.size() == 1 && index;
            if (cutting) {
                changed = current;
                const bool isolated = single && !current.planes.at(planes.front()).ink &&
                                      !vector_line_plane_references(current.planes.at(planes.front())).empty() &&
                                      index->isolate(*changed, planes.front(), false);
                if (!isolated && !stack_detail::clear_drawing_planes(*changed, planes))
                    changed.reset();
            }
            if (single)
                index->isolate(current, planes.front(), true);
            packet = selection_copy_detail::copy_stack(data, targets, checks.layers, {});
            return;
        }

        const auto flags = area.vector_flags;
        Document source(std::move(data));
        source.region_selection = std::move(area);
        source.application_vector_selection_flags = flags;
        auto& layer = source.data.layers.front();
        std::optional<drawing_edit::Workspace> part;
        if (index && (flags & 1u)) {
            // The spatial tree uses owner-local sixteenths. Resolve complete
            // connected strokes even when only one span crosses the selection.
            auto box = source.region_selection.document_bounds();
            box.x = int(std::clamp<std::int64_t>(std::int64_t(box.x) - layer.common.x, INT_MIN, INT_MAX));
            box.y = int(std::clamp<std::int64_t>(std::int64_t(box.y) - layer.common.y, INT_MIN, INT_MAX));
            auto lines = index->region(drawing_edit::grid(box, 1));
            std::erase_if(lines, [&](int id) { return index->at(id).plane != slot; });
            if (lines.empty())
                return;
            part = index->extract(source, std::move(lines));
        }
        auto& edit = part ? *part->doc : source;
        auto& selected = edit.data.layers.front();
        mark_art(edit.data, targets);
        if (!(flags & 1u)) {
            selected = marked_drawing(edit.data.base, std::move(selected), targets.at(0), edit.region_selection);
            edit.vector_indication_active = selected.common.flags[3] != 0;
        }
        auto copy = [snapshot = edit]() mutable {
            SelectionCopyOptions how;
            how.explicit_planes = true;
            return snapshot.copy_selection(how, {});
        };
        // Both computations use the original immutable selection. A failed
        // export must leave the previous clipboard and the source untouched.
        std::future<Packet> export_job;
        if (cutting && part && selected.specific.size() >= background_bytes)
            export_job = std::async(std::launch::async | std::launch::deferred, std::move(copy));
        else
            packet = selection_copy_detail::bind_selection(source.data, {}, copy());
        if (!cutting || (!export_job.valid() && (!packet || !packet->layers)))
            return;
        std::map<int, int> parents;
        const auto clear =
            vector_clear_detail::clear_with_parents(edit.data, {flags, true}, edit.region_selection, parents, {});
        if (export_job.valid())
            packet = selection_copy_detail::bind_selection(source.data, {}, export_job.get());
        if (!clear.error.empty())
            throw std::runtime_error(clear.error);
        if (!clear.handled || clear.cancelled)
            throw std::runtime_error("drawing_tools.operation_unavailable_on_this_plane");
        if (!clear.storage_changed)
            return;
        if (part) {
            part->sources = std::move(parents);
            part->append_fragments = true;
            index->publish(layer, *part);
        } else if (edit.vector_indication_active)
            edit.clear_vector_indications();
        changed = std::move(layer);
    }

    bool current(const App& app) const {
        const auto& p = app.project;
        if (app.project_serial != serial || p.active_id() != key.id || !p.current(key) || !p.editable() ||
            p.active().document != owner.lock() || app.checked_art() != checks)
            return false;
        const auto& doc = *p.active().document;
        return settled(doc) && doc.region_selection_generation() == selection && mask_generation(doc) == mask &&
               doc.data.active_plane() && doc.data.active_plane()->common.runtime_identity == plane &&
               doc.data.layers.at(doc.data.current_layer).common.runtime_identity == layer;
    }
};

bool App::queue_clipboard(std::string_view command) {
    const bool paste = command == "EDIT_PASTE" || command == "EDIT_SELECTPASTE";
    const bool cut = command == "EDIT_CUT";
    if ((!paste && !cut && command != "EDIT_COPY") || !window)
        return false;
    auto& doc = *project.active().document;
    const auto& data = doc.data;
    const auto* p = data.active_plane();
    if (!data.dga || !settled(doc) || !p || p->raster || !p->common.runtime_operable ||
        p->common.opacity_mode == 4 || data.unrestored_external_content)
        return false;
    const auto& layer = data.layers.at(data.current_layer);
    if (!layer.common.runtime_operable || layer.common.resolution != data.base.dpi || !Index::supported(layer) ||
        layer.common.flags[3] || std::ranges::any_of(layer.planes, [](const auto& q) {
            return q.raster || q.common.flags[3] || !q.common.runtime_operable;
        }))
        return false;
    RegionSelection area;
    std::vector<std::size_t> planes;
    const auto& checks = checked_art();
    if (paste) {
        if (!clipboard || !clipboard->stack || !clipboard->stack->plane || !clipboard->layers ||
            clipboard->layers->size() != 1 ||
            std::max(layer.specific.size(), clipboard->layers->front().specific.size()) < background_bytes)
            return false;
    } else {
        if (layer.specific.size() < background_bytes || !drawing_edit::indexed_selection(doc) || !checks.groups.empty())
            return false;
        auto targets = selected_art(data, checks, cut ? ArtUse::Clear : ArtUse::Clipboard);
        if (targets.size() != 1 || targets.begin()->first != std::size_t(data.current_layer) ||
            targets.begin()->second.empty())
            return false;
        planes = std::move(targets.begin()->second);
        area = doc.region_selection;
        if (!area.active()) {
            if (!preferences_.implicit_canvas && (cut || checks.empty()))
                return false;
            area = full_selection(data.base.width(), data.base.height());
        }
        if (area.state == SelectionLayerState::FullPlane &&
            (area.origin != std::array<int, 2>{} || area.bounds != Rect{0, 0, data.base.width(), data.base.height()}))
            return false;
        if (area.state != SelectionLayerState::FullPlane && (!checks.empty() || p->ink))
            return false;
        area.vector_flags = preferences_.line_selection;
        if (area.mask)
            area.mask = std::make_shared<BinaryMask>(*area.mask);
    }
    DocumentData view;
    view.base = data.base;
    view.dga = true;
    view.layers.push_back(layer);
    view.current_layer = 0;
    auto job = std::make_shared<ClipboardWork>();
    job->key = project.key(project.active_id());
    job->serial = project_serial;
    job->owner = project.active().document;
    job->checks = checks;
    job->planes = std::move(planes);
    job->layer = layer.common.runtime_identity;
    job->plane = p->common.runtime_identity;
    job->selection = doc.region_selection_generation();
    job->mask = mask_generation(doc);
    job->pasting = paste;
    job->to_current = command == "EDIT_SELECTPASTE";
    job->cutting = cut;
    if (paste)
        job->packet = clipboard;
    else
        job->revision = media::clipboard_revision();
    std::shared_future<StrokeQueue::Spatial> pending;
    auto index = paste ? nullptr : strokes.spatial(project, &pending);
    clipboard_work = std::async(std::launch::async, [job, data = std::move(view), area = std::move(area),
                                                     index = std::move(index), pending = std::move(pending)]() mutable {
        if (job->pasting) {
            FloatingTarget target{0, std::size_t(data.layers.front().current_plane)};
            job->changed = selection_copy_detail::paste_lines(*job->packet, data, job->to_current ? &target : nullptr);
        } else {
            // Selection immediately after pen-up may arrive before the
            // indexer finishes. Only the clipboard worker may wait for it.
            if (!index && pending.valid() && area.state != SelectionLayerState::FullPlane) {
                try {
                    index = pending.get();
                } catch (const std::future_error&) {
                    // A superseded index job has no result. The private
                    // document still supports the unindexed operation.
                }
            }
            job->capture(std::move(data), std::move(area), index);
        }
        return job;
    });
    return true;
}

void App::poll_clipboard() {
    if (!clipboard_work.valid() || clipboard_work.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto job = clipboard_work.get();
        if (!job->current(*this)) {
            message(tr("work.stale"));
            return;
        }
        auto& doc = *project.active().document;
        if (!job->packet || !job->packet->layers || job->packet->layers->empty()) {
            message(tr("drawing_tools.this_area_cannot_be_copied"));
            return;
        }
        if (job->pasting) {
            const auto label = tr(job->to_current ? "drawing_tools.paste_to_current_plane" : "drawing_tools.paste_new");
            if (job->changed)
                selection_copy_detail::PreparedPaste::publish(doc, *job->packet, std::move(job->changed), label);
            else {
                FloatingTarget target{std::size_t(doc.data.current_layer),
                                      std::size_t(doc.data.layers.at(doc.data.current_layer).current_plane)};
                doc.paste_settled(*job->packet, label, job->to_current ? &target : nullptr);
            }
            if (!job->to_current)
                art_checks.erase(project.active_id());
            resolve_tool();
        } else {
            if (job->changed) {
                auto& prior = doc.data.layers.at(doc.data.current_layer);
                job->changed->common.flags[2] = prior.common.flags[2];
                for (std::size_t i = 0; i < prior.planes.size(); ++i)
                    job->changed->planes.at(i).common.flags[2] = prior.planes[i].common.flags[2];
                doc.transact(
                    tr("drawing_tools.cut"), [&](auto& d) { d.layers.at(d.current_layer) = std::move(*job->changed); },
                    HistorySelection::PreserveCurrent);
            }
            clipboard = std::move(job->packet);
            clipboard_at_copy = job->revision;
            message(tr("drawing_tools.selection_copied_paste_into_another_drawing_to_transfer"));
        }
        refresh();
    } catch (const std::exception& error) {
        message(tr(error.what()));
    }
}
}  // namespace retas::studio
