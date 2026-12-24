#include "mask_links.hpp"
#include "../../canvas/process.hpp"
#include "../../document/layer_groups.hpp"
#include "../../document/mask_relocation.hpp"
#include "retas/preview.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

namespace retas::studio {
namespace {
using Kind = MaskSource::Kind;
using Film = std::tuple<int, std::string, std::string>;
using Target = std::tuple<DrawingId, std::uint64_t, fx::Target>;
template <class F> void visit_target(DocumentData& d, Layer& layer, fx::Target effect, F callback) {
    if (!effect) {
        callback(layer.appearance);
        return;
    }
    auto* n = effect_at(d, std::size_t(&layer - d.layers.data()), effect);
    if (!n)
        throw std::invalid_argument("matte.stale");
    callback(*n);
}
int bank(const Drawing& d) {
    return d.bank ? int(*d.bank) : -1;
}
Film key(const Drawing& d) {
    return {bank(d), d.track, d.name};
}
Film key(const MaskSource& src) {
    return {src.bank, src.track, src.drawing};
}
bool linked(const Drawing& d) {
    if (!d.document || d.reference_only || d.pinned)
        return false;
    bool found = false;
    visit_mask_sources(d.document->data, [&](const auto&) { found = true; });
    return found;
}
std::uint64_t next_id(const DocumentData& d) {
    std::set<std::uint64_t> used;
    for (auto& layer : d.layers) {
        auto& a = layer.appearance;
        used.insert(a.source_id);
    }
    visit_mask_sources(d, [&](const auto& link) {
        if (link.kind == Kind::Layer)
            used.insert(link.id);
    });
    std::uint64_t id = 1;
    while (used.contains(id))
        ++id;
    return id;
}
Layer& by_identity(DocumentData& d, std::uint64_t id) {
    auto i = std::ranges::find_if(d.layers, [&](auto& l) { return l.common.runtime_identity == id; });
    if (i == d.layers.end())
        throw std::invalid_argument("matte.stale");
    return *i;
}
void ready(const Document& d) {
    if (d.has_floating_selection() || d.has_text_preview() || d.has_frame_move() || d.has_vanishing_point_move() ||
        d.has_floating_transform())
        throw std::invalid_argument("session.finish_tool");
}
void stopped(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("fill.cancelled");
}

std::shared_ptr<const Raster> coverage(const DocumentData& source, const CommonElement& target,
                                       MaskSource::Channel channel, std::stop_token stop) {
    if (target.width <= 0 || target.height <= 0 || std::uint64_t(target.width) * target.height > capacity::pixels)
        throw std::length_error("layers.invalid_mask");
    auto out = std::make_shared<Raster>(target.width, target.height, 8, target.resolution);
    if (source.layers.empty() && !source.encoded_reference)
        return out;
    PreviewOptions opts;
    opts.edit_stop = stop;
    opts.reference_source = true;
    // Never switch a single raster to straight RGB while groups return
    // white-keyed preview values. Both paths must use identical coverage.
    opts.reference_direct_copy = false;
    opts.reference_stop = stop;
    opts.drawing_vector_antialias = true;
    PreviewScene scene(source, nullptr, nullptr, opts);
    const auto page = scene.page_bounds();
    auto limit = [](std::int64_t n, int length) { return int(std::clamp<std::int64_t>(n, 0, length)); };
    const auto left = limit(std::int64_t(page.x) - target.x, target.width);
    const auto top = limit(std::int64_t(page.y) - target.y, target.height);
    const auto right = limit(std::int64_t(page.x) + page.width - target.x, target.width);
    const auto bottom = limit(std::int64_t(page.y) + page.height - target.y, target.height);
    if (left >= right || top >= bottom)
        return out;
    constexpr int step = canvas::work_edge;
    constexpr int side = Raster::tile_side;
    std::array<float, step> red{}, green{}, blue{}, alpha{}, matte{};
    // Keep one stripe of unflattened source at a time. This avoids a
    // full-size RGB copy, especially when the target only covers a corner.
    for (int start = top; start < bottom; start += step) {
        stopped(stop);
        const int rows = std::min(step, bottom - start);
        auto image = scene.render_layers({target.x + left, target.y + start, right - left, rows});
        const auto& pixels = image.pixels();
        for (int row = 0; row < rows; ++row) {
            const int y = start + row;
            for (int x = left; x < right;) {
                const int n = std::min({step, right - x, side - (x % side)});
                const auto* src = pixels.data() + std::size_t(row) * (right - left) + (x - left);
                bool nonempty = false;
                for (int i = 0; i < n; ++i) {
                    const auto p = src[i];
                    auto straight = [&](int value) {
                        // Preview channels contain the complement of the
                        // premultiplied ink, including transparent white.
                        return p.a ? float(std::max(0, value + p.a - 255)) / float(p.a) : 0.f;
                    };
                    red[i] = straight(p.r);
                    green[i] = straight(p.g);
                    blue[i] = straight(p.b);
                    alpha[i] = p.a / 255.f;
                    nonempty |= p.a != 0;
                }
                if (nonempty) {
                    auto block = [n](auto& a) { return std::span(a).first(std::size_t(n)); };
                    canvas::matte(canvas::MatteChannel(channel), block(red), block(green), block(blue), block(alpha),
                                  block(matte));
                    auto* bytes = static_cast<std::uint8_t*>(nullptr);
                    for (int i = 0; i < n; ++i) {
                        auto sample = std::lround(255. * matte[i]);
                        if (!sample)
                            continue;
                        if (!bytes) {
                            auto& tile = out->tiles[{x / side, y / side}];
                            if (!tile)
                                tile = std::make_shared<Bytes>(side * side);
                            bytes = tile->data() + (y % side) * side + x % side;
                        }
                        bytes[i] = std::uint8_t(std::clamp(sample, 0L, 255L));
                    }
                }
                x += n;
            }
        }
    }
    return out;
}

struct Batch {
    MaskResult result;
    std::map<DrawingId, DocumentData> images;
    std::map<Film, DrawingId> films;
    std::map<Target, unsigned> state;
    std::stop_token stop;
    void evaluate(DrawingId id, Layer& layer, unsigned depth) {
        auto& a = layer.appearance;
        evaluate_item(id, layer, depth, a, {});
        for (unsigned i = 0; i < a.effects.nodes.size(); ++i)
            evaluate_item(id, layer, depth, a.effects.nodes[i], {0, i + 1});
    }
    void evaluate_folder(DrawingId id, LayerGroup& g, unsigned depth) {
        auto& data = images.at(id);
        if (data.layers.empty())
            return;
        auto& host = result.edit && result.edit->target.id == id && result.edit->effect.group == g.id
                         ? by_identity(data, result.edit->layer)
                         : data.layers.front();
        for (unsigned i = 0; i < g.effects.nodes.size(); ++i)
            evaluate_item(id, host, depth, g.effects.nodes[i], {g.id, i + 1});
    }
    template <class T> void evaluate_item(DrawingId id, Layer& layer, unsigned depth, T& style, fx::Target effect) {
        if (!style.mask_source)
            return;
        stopped(stop);
        auto token = Target{id, layer.common.runtime_identity, effect};
        auto& status = state[token];
        if (status == 2)
            return;
        if (status || depth >= 64)
            throw std::invalid_argument("matte.cycle");
        status = 1;
        const auto& link = *style.mask_source;
        auto requested = result.edit && result.edit->target.id == id &&
                         result.edit->layer == layer.common.runtime_identity && result.edit->effect == effect;
        auto source = id;
        if (link.kind == Kind::Drawing) {
            auto it = films.find(key(link));
            source = it == films.end() ? DrawingId{} : it->second;
        }
        if (link.kind == Kind::Drawing && source == id)
            throw std::invalid_argument("matte.cycle");
        auto missing = [&] {
            if (requested)
                throw std::invalid_argument("matte.unavailable");
            result.missing = true;
            status = 2;
        };
        if (!source || !images.contains(source))
            return missing();
        auto& doc = images.at(source);
        auto full = link.kind == Kind::Drawing;
        std::optional<folders::Tree> tree;
        if (link.kind == Kind::Group) {
            if (std::ranges::find(doc.groups, link.id, &LayerGroup::id) == doc.groups.end())
                return missing();
            tree.emplace(doc);
        }
        DocumentData subset;
        subset.base = doc.base;
        subset.dga = doc.dga;
        subset.encoded_reference = doc.encoded_reference;
        if (link.kind != Kind::Layer) {
            for (auto& g : doc.groups)
                if (full || tree->contains(link.id, g.id))
                    evaluate_folder(source, g, depth + 1);
            subset.groups = doc.groups;
        }
        if (tree) {
            // Isolate the chosen group from its ancestors. Explicitly
            // selecting a hidden source still uses its visible contents.
            auto& root = *std::ranges::find(subset.groups, link.id, &LayerGroup::id);
            root.visible = true;
            root.parent = 0;
        }
        for (auto& l : doc.layers) {
            const auto& a = l.appearance;
            bool include = full || (tree ? tree->contains(link.id, a.group) : a.source_id == link.id);
            if (!include)
                continue;
            if (&l == &layer && !effect.group)
                throw std::invalid_argument("matte.cycle");
            evaluate(source, l, depth + 1);
            auto& child = subset.layers.emplace_back(l);
            if (link.kind == Kind::Layer) {
                child.common.flags[1] = 1;
                auto& item = child.appearance;
                item.group = 0;
                item.group_visible = true;
                item.group_opacity = 100;
                item.group_blend = LayerAppearance::pass_through;
            }
        }
        if (link.kind == Kind::Layer && subset.layers.size() != 1)
            return missing();
        if (tree)
            folders::rebuild_effects(subset);
        if (full && subset.encoded_reference)
            subset = subset.materialize_reference(stop);
        CommonElement target;
        if (effect) {
            auto& base = images.at(id).base;
            target.width = base.width();
            target.height = base.height();
            target.resolution = base.dpi;
        }
        auto computed = coverage(subset, effect ? target : layer.common, link.channel, stop);
        if (requested || !style.mask || !computed->same_pixels(*style.mask)) {
            style.mask = computed;
            result.updates.push_back({id, layer.common.runtime_identity, std::move(computed), false, effect});
        }
        status = 2;
    }
    MaskResult run() {
        for (auto& [id, data] : images) {
            for (auto& layer : data.layers)
                evaluate(id, layer, 0);
            for (auto& g : data.groups)
                evaluate_folder(id, g, 0);
        }
        return std::move(result);
    }
};
}  // namespace

std::vector<MaskChoice> mask_choices(const Project& project, DrawingId current, std::size_t target,
                                     std::uint64_t group) {
    const auto& d = project.drawing(current).document->data;
    auto& dest = d.layers.at(target);
    std::vector<MaskChoice> result;
    for (std::size_t i = d.layers.size(); i-- > 0;) {
        auto& l = d.layers[i];
        if ((!group && i == target) || l.opaque)
            continue;
        result.push_back(
            {{Kind::Layer, MaskSource::Channel::Alpha, l.appearance.source_id}, l.common.runtime_identity, current});
    }
    if (!d.groups.empty()) {
        const folders::Tree tree(d);
        for (auto& folder : d.groups)
            if (!tree.contains(folder.id, group ? group : dest.appearance.group))
                result.push_back({{Kind::Group, MaskSource::Channel::Alpha, folder.id}, 0, current});
    }
    std::map<Film, int> counts;
    for (auto& other : project.drawings())
        if (!other.pinned)
            ++counts[key(other)];
    for (auto& other : project.drawings()) {
        if (other.id == current || other.pinned || other.name.empty() || !other.document || counts[key(other)] != 1)
            continue;
        result.push_back(
            {{Kind::Drawing, MaskSource::Channel::Alpha, 0, other.track, other.name, std::int8_t(bank(other))},
             0,
             other.id});
    }
    return result;
}

std::future<MaskResult> prepare_masks(const Project& p, std::optional<MaskEdit> edit, std::stop_token stop) {
    Batch plan;
    plan.stop = stop;
    std::set<DrawingId> needed;
    for (auto& item : p.drawings()) {
        if (item.pinned)
            continue;
        if (auto [f, new_entry] = plan.films.try_emplace(key(item), item.id); !new_entry)
            f->second = 0;
        if (linked(item))
            needed.insert(item.id);
    }
    if (edit) {
        if (!p.current(edit->target))
            throw std::invalid_argument("matte.stale");
        auto& target = p.drawing(edit->target.id);
        ready(*target.document);
        if (target.reference_only || target.pinned)
            throw std::invalid_argument("matte.stale");
        needed.insert(target.id);
        if (edit->source.link.kind == Kind::Drawing) {
            auto entry = plan.films.find(key(edit->source.link));
            if (entry == plan.films.end() || !entry->second || entry->second != edit->source.drawing)
                throw std::invalid_argument("matte.unavailable");
            needed.insert(entry->second);
        }
    }
    for (auto& item : p.drawings())
        if (needed.contains(item.id)) {
            visit_mask_sources(item.document->data, [&](const auto& link) {
                if (link.kind == Kind::Drawing) {
                    auto found = plan.films.find(key(link));
                    if (found != plan.films.end() && found->second)
                        needed.insert(found->second);
                }
            });
        }
    // Copy only consumers and their sources. The worker never sees a live
    // Document, UI-owned history, shared folder or mutable project registry.
    for (auto& d : p.drawings())
        if (needed.contains(d.id)) {
            plan.images.emplace(d.id, d.document->data);
            plan.result.versions.push_back(p.key(d.id));
        }
    if (edit) {
        auto& d = plan.images.at(edit->target.id);
        auto& dest = by_identity(d, edit->layer);
        if (dest.common.flags[0] || dest.opaque)
            throw std::invalid_argument("layers.reorder_locked");
        auto& src = edit->source;
        if (src.link.kind == Kind::Layer) {
            auto& source = by_identity(d, src.layer);
            if (!source.appearance.source_id)
                source.appearance.source_id = next_id(d);
            src.link.id = source.appearance.source_id;
        }
        visit_target(d, dest, edit->effect, [&](auto& target) {
            target.mask_source = src.link;
            target.mask_inverted = edit->invert;
            target.mask_enabled = true;
        });
        plan.result.edit = std::move(edit);
    }
    return std::async(std::launch::async, [work = std::move(plan)]() mutable { return work.run(); });
}

std::vector<DrawingId> publish_masks(Project& project, MaskResult result) {
    for (auto& key : result.versions)
        if (!project.current(key))
            throw std::logic_error("matte.stale");
    std::vector<DrawingId> changed;
    std::map<DrawingId, std::vector<MaskUpdate*>> by_drawing;
    for (auto& update : result.updates) {
        auto& doc = *project.drawing(update.drawing).document;
        ready(doc);
        visit_target(doc.data, by_identity(doc.data, update.layer), update.effect, [](auto&) {});
        by_drawing[update.drawing].push_back(&update);
    }
    changed.reserve(by_drawing.size());
    for (auto& [drawing, updates] : by_drawing) {
        auto& doc = *project.drawing(drawing).document;
        auto update = [&](DocumentData& d) {
            for (auto* change : updates) {
                visit_target(d, by_identity(d, change->layer), change->effect, [&](auto& a) {
                    a.mask = change->image;
                    if (auto& item = result.edit; item && drawing == item->target.id && item->layer == change->layer &&
                                                  item->effect == change->effect) {
                        auto& source = item->source;
                        if (item->live && source.link.kind == Kind::Layer)
                            by_identity(d, source.layer).appearance.source_id = source.link.id;
                        a.mask_source = item->live ? std::optional(source.link) : std::nullopt;
                        a.mask_enabled = true;
                        a.mask_inverted = item->invert;
                    }
                });
            }
        };
        if (result.edit && drawing == result.edit->target.id)
            doc.transact("@matte.bind", update, HistorySelection::PreserveCurrent);
        else {
            update(doc.data);
            doc.masks_updated();
        }
        changed.push_back(drawing);
    }
    return changed;
}
bool bake_mask(Document& doc, std::size_t index) {
    ready(doc);
    const auto& l = doc.data.layers.at(index);
    if (!l.appearance.mask_source || !l.appearance.mask || l.common.flags[0])
        return false;
    doc.transact(
        "@matte.bake", [&](DocumentData& d) { d.layers.at(index).appearance.mask_source.reset(); },
        HistorySelection::PreserveCurrent);
    return true;
}
void MaskSync::inspect(const Project& p) {
    enabled = std::ranges::any_of(p.drawings(), linked);
    pending = enabled;
    observed.clear();
}
void MaskSync::remember(const Project& p) {
    observed.clear();
    if (enabled)
        for (auto& d : p.drawings())
            observed.push_back({d.id, d.document->state_generation()});
}
bool MaskSync::changed(const Project& p) const {
    if (!enabled)
        return false;
    if (p.drawings().size() != observed.size())
        return true;
    std::size_t n = 0;
    for (auto& d : p.drawings())
        if (observed[n++] != DrawingKey{d.id, d.document->state_generation()})
            return true;
    return false;
}
}  // namespace retas::studio
