#include "retas/brush/engine.hpp"
#include "reference.hpp"
#include "vector_ink.hpp"
#include "line_bitmap.hpp"
#include "../../studio/drawing_planes.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas::brush {
namespace {
bool ready(const DocumentData& data, std::size_t i, std::size_t j) {
    const auto& layer = data.layers.at(i);
    const auto& p = layer.planes.at(j);
    return !layer.opaque && !p.opaque && !p.common.flags[0] && !layer.common.flags[0] && p.common.flags[1] &&
           layer.common.flags[1] && p.ink &&
           (p.ink->vector ? vector_ink::supported(layer, p)
                          : p.raster && p.raster->can_edit() && p.raster->same_pixels(p.ink->rendered));
}
void settled(const Document& doc) {
    if (doc.has_frame_move() || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_vanishing_point_move() || doc.has_text_preview())
        throw std::logic_error("session.finish_tool");
}
void capture_selection(Stroke& line, const RegionSelection& region, const Raster& raster, int x, int y) {
    if (!region.active() || region.state == SelectionLayerState::FullPlane)
        return;
    auto projected = project_selection(region, {x, y}, raster.width, raster.height);
    if (!projected || !projected->has_materialized_mask())
        throw std::invalid_argument("brush.selection");
    auto bounds = projected->extent({0, 0, raster.width, raster.height});
    if (bounds.width <= 0 || bounds.height <= 0)
        throw std::invalid_argument("brush.selection");
    line.clip = bounds;
    if (region.state == SelectionLayerState::Rectangle)
        return;
    auto mask = std::make_shared<Mask>();
    mask->width = bounds.width;
    mask->height = bounds.height;
    mask->pixels.resize(std::size_t(bounds.width) * bounds.height);
    for (int v = 0; v < bounds.height; ++v)
        for (int u = 0; u < bounds.width; ++u)
            mask->pixels[std::size_t(v) * bounds.width + u] = projected->contains(bounds.x + u, bounds.y + v) ? 255 : 0;
    line.stencil = std::move(mask);
}
void publish(Plane& p, std::shared_ptr<const InkLayer> ink) {
    if (!ink->vector) {
        p.raster = ink->rendered;
        p.pixels_changed = p.raster_modified = true;
    }
    p.ink = ink->strokes.empty() ? nullptr : std::move(ink);
}
}  // namespace
std::optional<DrawingTarget> editable_ink(const DocumentData& data) {
    auto* plane = data.active_plane();
    if (!plane)
        return {};
    auto i = std::size_t(data.current_layer);
    const auto& layer = data.layers[i];
    auto j = std::size_t(layer.current_plane);
    if (ready(data, i, j))
        return DrawingTarget{i, j, false};
    return {};
}
const InkLayer* ink_layer(const DocumentData& data) {
    auto where = editable_ink(data);
    return where ? data.layers[where->layer].planes[where->plane].ink.get() : nullptr;
}
struct Contact::State {
    Document& document;
    std::uint64_t generation, selection, owner_id, plane_id;
    DocumentData edit;
    std::shared_ptr<Stroke> line;
    std::shared_ptr<InkLayer> ink;
    DrawingTarget target;
    std::shared_ptr<ReferenceTiles> boundaries;
    std::optional<LineBitmap> bitmap;
    std::unique_ptr<Engine> engine;
    int x{}, y{};
    bool closed{};
    State(Document& doc, Stroke input)
        : document(doc), generation(doc.state_generation()), selection(doc.region_selection_generation()),
          edit(doc.data), line(std::make_shared<Stroke>(std::move(input))) {
        settled(doc);
        const Plane* active = doc.data.active_plane();
        if (!active || !line->style || !line->samples.empty())
            throw std::invalid_argument("brush.target");
        const auto i = std::size_t(doc.data.current_layer);
        const auto& original = doc.data.layers[i];
        if (original.opaque || active->opaque || original.common.flags[0] || active->common.flags[0] ||
            !original.common.flags[1] || !active->common.flags[1])
            throw std::invalid_argument("brush.target");
        owner_id = original.common.runtime_identity;
        plane_id = active->common.runtime_identity;
        target = {i, std::size_t(original.current_plane), false};
        const bool vector = doc.data.dga && vector_ink::supported(original, *active);
        const auto pitch = studio::line_bitmap_scale(original, *active);
        if (!vector && !pitch && (!active->raster || !active->raster->can_edit()))
            throw std::invalid_argument("brush.target");
        if (vector && (line->style->blend == Composite::Erase || line->style->blend == Composite::CompareErase))
            throw std::invalid_argument("brush.no_ink");
        if (pitch) {
            if (original.appearance.lock_alpha)
                throw std::invalid_argument("layers.alpha_locked");
            bitmap.emplace(original, *active->raster, doc.region_selection, pitch, *line);
            ink = std::make_shared<InkLayer>();
            ink->rendered = Raster(active->raster->width, active->raster->height, 32, active->raster->resolution);
        } else if (ready(doc.data, i, target.plane)) {
            ink = std::make_shared<InkLayer>(*active->ink);
        } else {
            // A fill, native pen or paste may have changed the raster since
            // its last recorded stroke. The selected pixels remain the base.
            ink = std::make_shared<InkLayer>();
            ink->vector = vector;
            ink->base = vector ? Raster(original.common.width, original.common.height, 32, original.common.resolution)
                               : *active->raster;
            ink->rendered = ink->base;
        }
        ink->owner = owner_id;
        ink->plane = plane_id;
        x = original.common.x;
        y = original.common.y;
        if (original.appearance.lock_alpha && vector)
            throw std::invalid_argument("layers.alpha_locked");
        line->keep_alpha = original.appearance.lock_alpha;
        line->fixed_ink = vector || bitmap || active->common.flags[4];
        if (line->fixed_ink) {
            auto color = active->common.color;
            line->color = {std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), 65535};
            if (vector && active->common.flags[4])
                line->secondary = line->color;
        }
        if (!bitmap)
            capture_selection(*line, doc.region_selection, ink->rendered, x, y);
        if (line->style->limit_reference && line->sampler != Sampler::Legacy) {
            boundaries = capture_references(doc.data, *line->style);
            if (bitmap && boundaries)
                boundaries = bitmap->references(std::move(boundaries));
            line->references = boundaries;
        }
        engine = std::make_unique<Engine>(ink->rendered, *line, vector);
        line->pressure_response.reset();
    }
    void validate() const {
        auto& d = document.data;
        if (closed || document.state_generation() != generation ||
            document.region_selection_generation() != selection || !d.active_plane() ||
            d.active_plane()->common.runtime_identity != plane_id ||
            d.layers.at(d.current_layer).common.runtime_identity != owner_id)
            throw std::logic_error("brush.stale");
        settled(document);
    }
    void append(Sample q) {
        validate();
        q.x -= x;
        q.y -= y;
        if (bitmap) {
            q.x *= bitmap->pitch;
            q.y *= bitmap->pitch;
        }
        engine->append(q);
        line->samples.push_back(q);
    }
    const DocumentData& drawing() {
        validate();
        auto& plane = edit.layers[target.layer].planes[target.plane];
        if (bitmap) {
            bitmap->paint(*engine, plane);
        } else if (ink->vector) {
            ink->rendered = engine->result();
            plane.ink = ink;
        } else {
            plane.raster = engine->result();
            plane.pixels_changed = true;
        }
        return edit;
    }
    bool finish(Sample sample, const std::string& label) {
        append(sample);
        engine->finish();
        if (boundaries)
            boundaries->freeze();
        closed = true;
        if (bitmap) {
            auto& plane = edit.layers[target.layer].planes[target.plane];
            if (!bitmap->finish(*engine, plane))
                return false;
            document.transact(label, [&](auto& d) { d = std::move(edit); }, HistorySelection::PreserveCurrent);
            return true;
        }
        ink->rendered = engine->result();
        const auto& before = ink->strokes.empty() ? ink->base : document.data.active_plane()->ink->rendered;
        if (ink->rendered.same_pixels(before) && (!ink->vector || !engine->dirty().width))
            return false;
        if (ink->vector) {
            auto path = std::make_shared<VectorStroke>(engine->path());
            vector_ink::insert(edit, *path);
            ink->footprints.push_back(engine->dirty());
            ink->textured_lines.push_back(path->geometry.line);
            line->path = std::move(path);
        }
        ink->strokes.push_back(line);
        publish(edit.layers[target.layer].planes[target.plane], ink);
        document.transact(label, [&](auto& d) { d = std::move(edit); }, HistorySelection::PreserveCurrent);
        return true;
    }
};
Contact::Contact(Document& doc, Stroke line) : state_(std::make_unique<State>(doc, std::move(line))) {
}
Contact::~Contact() = default;
void Contact::append(Sample q) {
    state_->append(q);
}
const DocumentData& Contact::drawing() {
    return state_->drawing();
}
Rect Contact::damage() const {
    auto r = state_->engine->dirty();
    if (state_->bitmap)
        r = state_->bitmap->to_page(r);
    r.x += state_->x;
    r.y += state_->y;
    return r;
}
Rect Contact::take_damage() {
    if (state_->bitmap && !state_->closed)
        state_->drawing();
    auto r = state_->bitmap ? state_->bitmap->take_damage() : state_->engine->take_damage();
    r.x += state_->x;
    r.y += state_->y;
    return r;
}
bool Contact::finish(Sample q, const std::string& label) {
    return state_->finish(q, label);
}
bool replace_stroke(Document& doc, std::size_t index, std::shared_ptr<const Stroke> replacement,
                    const std::string& label) {
    settled(doc);
    auto target = editable_ink(doc.data);
    if (!target)
        return false;
    auto previous = doc.data.layers[target->layer].planes[target->plane].ink;
    auto ink = std::make_shared<InkLayer>(*previous);
    if (index >= ink->strokes.size())
        return false;
    doc.transact(
        label,
        [&](DocumentData& d) {
            if (ink->vector) {
                vector_ink::erase(d, ink->strokes[index]->path->geometry.line);
                if (replacement) {
                    auto edited = std::make_shared<Stroke>(*replacement);
                    edited->path.reset();
                    Engine builder(ink->base, *edited, true);
                    for (auto sample : edited->samples)
                        builder.append(sample);
                    builder.finish();
                    auto path = std::make_shared<VectorStroke>(builder.path());
                    vector_ink::insert(d, *path);
                    edited->path = std::move(path);
                    replacement = std::move(edited);
                }
            }
            if (replacement)
                ink->strokes[index] = std::move(replacement);
            else
                ink->strokes.erase(ink->strokes.begin() + std::ptrdiff_t(index));
            if (ink->vector)
                vector_ink::repaint(*ink, *previous);
            else
                vector_ink::update(*ink);
            publish(d.layers[target->layer].planes[target->plane], ink);
        },
        HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::brush
