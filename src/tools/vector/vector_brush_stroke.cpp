#include "../../canvas/raster/witness_buffer.hpp"
#include "retas/capacity.hpp"
#include "../../vector/render/vector_line_output.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../vector/vector_native_mask_scope.hpp"
#include "retas/vector_brush_stroke.hpp"
#include "vector_brush_stroke.hpp"
#include "stylos_pen_magnet.hpp"
#include "../../vector/render/vector_square_mask_render.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/vector_polyline_paint.hpp"
#include "../../vector/vector_paint_graph_input.hpp"
#include "../../vector/geometry/vector_boundary_source_copy.hpp"
#include "../../vector/edit/vector_fill_boundary.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include "../../document/modal_document_guard.hpp"
#include "retas/vector_color_metadata.hpp"
#include <type_traits>

namespace retas::vector_brush_detail {
namespace {
using namespace vector_graph_detail;
using vector_material_detail::poll;
using vector_probe_detail::Budget;
using vector_mask_detail::StrokeSample;
P client_point(std::array<int, 2> origin, ContinuousViewPoint client, const VectorBrushStrokeView& view,
               bool truncate) {
    const auto q = view.mapper.map_continuous(
        {binary64(client.x - view.drawable_origin.x), binary64(client.y - view.drawable_origin.y)});
    const auto convert = [&](double q, int origin) {
        const double raw = binary64(binary64(q - origin) * 16);
        return integer(truncate ? std::trunc(raw) : std::floor(raw));
    };
    P out{convert(q.x, origin[0]), convert(q.y, origin[1])};
    for (int n : {out.x, out.y})
        if (std::abs(std::int64_t(n)) > 134217727)
            throw std::invalid_argument("Brush point exceeds raw domain");
    return out;
}
void validate_sample(VectorBrushStrokeSample q) {
    if (!std::isfinite(q.client.x) || !std::isfinite(q.client.y) || !std::isfinite(q.pressure) || q.pressure < 0 ||
        q.pressure > 1)
        throw std::invalid_argument("Invalid Brush client sample");
}
Rect rect(VectorBounds b) {
    return {b.left, b.top, integer(double(std::int64_t(b.right) - b.left)),
            integer(double(std::int64_t(b.bottom) - b.top))};
}
VectorBounds intersection(VectorBounds a, VectorBounds b) {
    VectorBounds r{std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right),
                   std::min(a.bottom, b.bottom)};
    return r.left < r.right && r.top < r.bottom ? r : VectorBounds{};
}
void counts(const VectorPaintArchive& a, const Layer& l, std::uint64_t& wire, std::uint64_t& nodes,
            std::uint64_t& refs) {
    wire = l.specific.size();
    nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
            a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
            a.gradnodes.size() + a.gradations.size() + a.textures.size();
    refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        refs += v.value.subcurves.size();
    for (const auto& s : a.base.subcurves)
        refs += s.value.scales.size();
    for (const auto& m : a.base.models) {
        refs += m.value.subcurves.size();
        for (int cp : m.value.crosspoints)
            refs += cp >= 0;
    }
    for (const auto& lc : a.base.lines)
        refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        refs += loop.value.members.size();
    for (const auto& r : a.regions)
        refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& p : l.planes) {
        charge(wire, p.specific.size(), retas::capacity::section, "Brush work wire size overflow");
        if (p.family == 0x22100001 || p.family == 0x22100002) {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                refs += ids.size();
        } else
            refs += vector_line_plane_references(p).size();
    }
}
}  // namespace
P click_point(const Layer& owner, ContinuousViewPoint client, const VectorBrushStrokeView& view) {
    return client_point({owner.common.x, owner.common.y}, client, view, true);
}
std::optional<std::uint64_t> click_color(const VectorPaintArchive& archive, const Layer& owner, P point,
                                         Budget budget) {
    if (owner.current_plane < 0 || std::size_t(owner.current_plane) >= owner.planes.size())
        throw std::invalid_argument("Brush ClickColor has no current child");
    const auto& plane = owner.planes[std::size_t(owner.current_plane)];
    if (plane.opaque || (plane.family != 0x22100001 && plane.family != 0x22100002))
        throw std::invalid_argument("Brush ClickColor requires typed Paint child");
    vector_fill_detail::validate_paint_owners(archive, owner, budget);
    budget.charge(4 * plane.specific.size() + 32);
    const vector_material_detail::PaintLists list(plane);
    for (int id : list.ids[0]) {
        budget.charge(archive.faces.size() + 1);
        const auto face = std::ranges::find(archive.faces, id, &VectorPoolRecord<VectorArchiveFace>::index);
        if (face == archive.faces.end())
            throw std::invalid_argument("Brush ClickColor references dead Face");
        if (!vector_fill_detail::region_contains(archive, face->value.region, {point.x, point.y}, budget))
            continue;
        if (!(face->value.flags & 1))
            return std::nullopt;
        return face->value.color;
    }
    return std::uint64_t{};
}
P BrushInput::local(ContinuousViewPoint client) const {
    return client_point(origin_, client, view_, false);
}
BrushInput::BrushInput(const Layer& layer, VectorBrushStrokeSample press, const VectorBrushStrokeView& view,
                       bool pressure, bool mean, Budget budget, PenMagnet* magnet, StylosInputPlatform input_platform,
                       std::shared_ptr<const StylosStrokeGuides> guides)
    : view_(view), origin_{layer.common.x, layer.common.y}, average_(input_platform),
      constraint_(std::move(guides), input_platform), variable_(pressure), mean_(mean), magnet_(magnet),
      pending_(mean ? 2 : 1) {
    validate_sample(press);
    budget.charge(16);
    if (view.mapper.zoom_units <= 0)
        throw std::invalid_argument("Brush requires positive zoom");
    down_ = constraint_.press({press.client.x - view.drawable_origin.x, press.client.y - view.drawable_origin.y},
                              local(press.client), budget);
    if (!constraint_.active() && magnet_)
        down_ = magnet_->press(down_, budget);
    previous_pressure_ = pressure ? f32(press.pressure) : 1.f;
    if (mean_)
        (void)filtered(down_, previous_pressure_, budget);
}
std::pair<P, float> StrokeAverage::add(P point, float pressure) {
    samples_[next_] = {point, pressure};
    next_ = (next_ + 1) % samples_.size();
    count_ = std::min(count_ + 1, samples_.size());
    std::int64_t x{}, y{};
    double sum{};
    const bool mac = profile_ == StylosInputPlatform::MacI386;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& [p, w] = samples_[(next_ + samples_.size() - 1 - i) % samples_.size()];
        x += p.x;
        y += p.y;
        sum = mac ? double(float(sum) + w) : binary64(sum + w);
    }
    const float mean = mac ? float(sum) / float(count_) : f32(binary64(sum / double(count_)));
    return {{int(x / std::int64_t(count_)), int(y / std::int64_t(count_))}, mean};
}
bool StrokeAverage::filled_with(VectorFaceVertex p, float pressure) const noexcept {
    return count_ == samples_.size() &&
           std::ranges::all_of(samples_, [&](const auto& q) { return q.first == p && q.second == pressure; });
}
StrokeSample BrushInput::begin_at_press() {
    previous_ = down_;
    pending_ = 0;
    return {down_, previous_pressure_, 0, 1, 0};
}
bool BrushInput::redundant_poll(VectorBrushStrokeSample sample) const {
    const auto raw = local(sample.client);
    const float weight = variable_ ? f32(sample.pressure) : 1.f;
    if (!previous_ || *previous_ != raw || (mean_ && !average_.filled_with(raw, weight)))
        return false;
    // accept returns before guide or magnet queries when a stable mean is off the down point.
    if (raw != down_)
        return true;
    if (magnet_ || constraint_.active() || constraint_.ruler())
        return false;
    auto mean = average_;
    return previous_pressure_ == (mean_ ? mean.add(raw, weight).second : weight);
}
std::pair<P, float> BrushInput::filtered(P point, float pressure, Budget budget) {
    if (!mean_)
        return {point, pressure};
    auto result = average_.add(point, pressure);
    budget.charge(32 * average_.count());
    return result;
}
void BrushInput::accept(P raw, float value, bool shift, std::vector<StrokeSample>& out, Budget budget) {
    budget.charge(64);
    auto [p, strength] = filtered(raw, value, budget);
    if (p != down_ && previous_ && p == *previous_)
        return;
    if (!previous_) {
        if (strength >= 1)
            strength = f32(binary64(double(strength) / 256));
        previous_ = p;
    }
    const auto advance = [&](P next, float w) {
        if (next != *previous_) {
            int mode = 0;
            if (pending_ && !--pending_)
                mode = 1;
            if (!pending_) {
                if (out.size() >= retas::capacity::count - 1)
                    throw std::length_error("Stroke packet count overflow");
                out.push_back({next, w, 0, mode, 0});
            }
        }
        previous_ = next;
        previous_pressure_ = w;
    };
    if (constraint_.ruler()) {
        const auto points = constraint_.trace(p, budget);
        if (points.size() < 2)
            return;
        const float step = f32(binary64((double(strength) - previous_pressure_) / (points.size() - 1)));
        float w = points.size() > 2 ? f32(binary64(double(previous_pressure_) + step)) : strength;
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (i > 1)
                w = f32(binary64(double(w) + step));
            advance(points[i], w);
        }
    } else {
        if (constraint_.active())
            p = constraint_.snap(p, p, budget);
        else if (magnet_)
            p = magnet_->move(p, shift, budget);
        advance(p, strength);
    }
}
void BrushInput::move(VectorBrushStrokeSample sample, std::vector<StrokeSample>& out, Budget budget) {
    validate_sample(sample);
    budget.charge(16);
    accept(local(sample.client), variable_ ? f32(sample.pressure) : 1.f, sample.shift, out, budget);
}
void BrushInput::finish(VectorBrushStrokeSample sample, std::vector<StrokeSample>& out, Budget budget,
                        std::size_t* release_begin) {
    validate_sample(sample);
    auto release = sample.client;
    auto last = local(release);
    float strength = variable_ ? 0.f : 1.f;
    if (last == down_) {
        release.x = binary64(release.x + .2);
        last = local(release);
        strength = previous_pressure_;
    }
    for (int i = 0; i < 4; ++i)
        accept(last, strength, sample.shift, out, budget);
    std::tie(last, strength) = filtered(last, strength, budget);
    if (constraint_.active())
        last = constraint_.snap(last, previous_.value_or(down_), budget);
    if (last == down_)
        last.x = integer(double(std::int64_t(last.x) + 2));
    if (release_begin)
        *release_begin = out.size();
    if (pending_)
        out.push_back({down_, strength, 0, 1, 0});
    out.push_back({last, strength, 0, 2, 0});
}
std::vector<StrokeSample> accepted_packets(const Layer& owner, std::span<const VectorBrushStrokeSample> input,
                                           const VectorBrushStrokeView& view, Budget budget, bool size_pressure,
                                           bool sampling_enabled, PenMagnet* magnet, StylosInputPlatform input_platform,
                                           std::shared_ptr<const StylosStrokeGuides> guides, std::size_t* release_begin,
                                           bool begin_at_press) {
    if (input.empty() || input.size() > retas::capacity::count)
        throw std::invalid_argument("Brush needs a representable number of samples");
    BrushInput stream(owner, input.front(), view, size_pressure, sampling_enabled, budget, magnet, input_platform,
                      std::move(guides));
    std::vector<StrokeSample> out;
    out.reserve(input.size() + 6);
    if (begin_at_press)
        out.push_back(stream.begin_at_press());
    for (std::size_t i = 1; i + 1 < input.size(); ++i)
        stream.move(input[i], out, budget);
    if (input.size() > 1)
        budget.charge(16);
    stream.finish(input.back(), out, budget, release_begin);
    return out;
}
PreparedBrush prepare(const Layer& owner, const BaseInfo& page, const RasterStrokeRuntime& runtime, std::uint64_t color,
                      std::span<const VectorBrushStrokeSample> input, const VectorBrushStrokeView& view,
                      const RegionSelection& selection, std::array<int, 2> carrier,
                      vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop) {
    if (runtime.sampling_enabled && (runtime.sampling_level < 1 || runtime.sampling_level > 20))
        throw std::invalid_argument("Brush SamplingLevel requires1..20");
    if (runtime.sampling_enabled)
        charge(costs.storage, sizeof(BrushInput), retas::capacity::bytes, "Brush sampling state size overflow");
    const auto packets =
        accepted_packets(owner, input, view, {costs.work, stop}, runtime.pressure_on, runtime.sampling_enabled);
    const auto accuracy = runtime.sampling_enabled ? f32(double(runtime.sampling_level * runtime.sampling_level)) : 0.f;
    const auto maximum = f32(binary64(64 + binary64(8. * accuracy)));
    const auto max_perp = view.mapper.zoom_units < 4096
                              ? f32(binary64(binary64(double(maximum) * 4096) / view.mapper.zoom_units))
                              : maximum;
    PreparedBrush out;
    out.temporary = vector_eraser_stroke_detail::temporary_stroke(owner, runtime.radius16, runtime.pressure_on, packets,
                                                                  {accuracy, max_perp}, costs, stop, true);
    costs = out.temporary.costs;
    vector_temporary_detail::retag(out.temporary.owner, owner.common, page);
    VectorRenderContext c;
    c.width = owner.common.width * 4;
    c.height = owner.common.height * 4;
    c.depth = 1;
    c.resolution = binary64(owner.common.resolution * 4);
    c.base_scale = binary64(binary64(page.dpi / c.resolution) * 16);
    c.oversample = 1;
    const auto b = out.temporary.dirty;
    const auto edge = [&](int n, int halo) {
        return integer(
            std::trunc(binary64(double(n) * binary64(c.resolution / out.temporary.owner.planes[0].common.resolution))) +
            halo);
    };
    c.clip = VectorBounds{edge(b.left, -1), edge(b.top, -1), edge(b.right, 1), edge(b.bottom, 1)};
    auto planes = vector_render_detail::decode_stored_line_planes(out.temporary.owner);
    if (planes.size() != 1)
        throw std::invalid_argument("Brush temporary source requires one Line plane");
    out.bitmap = vector_render_detail::render_stored_line_brush_pattern_mask_4x(
        planes[0], c, runtime.pattern == RasterStrokePattern::Circle, runtime.interval, costs, stop);
    costs = out.bitmap.costs;
    auto effective_clip = *c.clip;
    if (carrier != std::array<int, 2>{}) {
        const auto edge = [&](std::int64_t n) { return integer(double(n * 4)); };
        const auto dx = std::int64_t(selection.origin[0]) - out.temporary.owner.common.x,
                   dy = std::int64_t(selection.origin[1]) - out.temporary.owner.common.y;
        const VectorBounds selected{edge(dx + selection.bounds.x), edge(dy + selection.bounds.y),
                                    edge(dx + selection.bounds.x + selection.bounds.width),
                                    edge(dy + selection.bounds.y + selection.bounds.height)};
        effective_clip = intersection(*c.clip, selected);
        if (effective_clip == VectorBounds{})
            return out;
        const Rect working{c.clip->left / 4, c.clip->top / 4, c.clip->right / 4 - c.clip->left / 4,
                           c.clip->bottom / 4 - c.clip->top / 4};
        vector_eraser_detail::cleanup_region_selection(out.bitmap.mask, selection, carrier, out.temporary.owner.common,
                                                       working, 4, {costs.work, stop}, c.resolution,
                                                       selection_carrier_dpi(selection, page.dpi));
    }
    out.bitmap.trace_clip = effective_clip;
    // 5C76E0 ignores failed SDK intersection: retain the actual active extent.
    auto scope =
        vector_menu_scope_detail::mask(out.bitmap.mask, {0, 0}, rect(effective_clip), {costs.work, stop}, c.base_scale);
    auto traced = vector_mask_detail::trace(scope, costs.storage, {costs.work, stop},
                                            vector_mask_detail::ContourProfile::PolylineOutline);
    if (traced.lines.empty()) {
        out.bitmap.costs = costs;
        return out;
    }
    out.traced = true;
    auto& work = out.work;
    auto& layer = out.work_owner;
    layer.family = 0x21200000;
    layer.common.width = owner.common.width;
    layer.common.height = owner.common.height;
    layer.common.depth = 32;
    layer.common.resolution = page.dpi;
    layer.common.x = owner.common.x;
    layer.common.y = owner.common.y;
    layer.common.flags[1] = 1;
    layer.current_plane = 0;
    work.base = std::move(traced.graph);
    work.face_high_water.fill(-1);
    work.border.common.width = work.border.common.height = work.border.common.depth = 0;
    work.border.common.resolution = binary64(page.dpi * 16);
    work.border.common.flags[1] = 1;
    work.border.vertices = std::move(traced.vertices);
    work.border.models = std::move(traced.models);
    Plane paint, line;
    paint.family = 0x22100001;
    paint.common = work.border.common;
    Writer pw;
    for (int i = 0; i < 3; ++i)
        pw.i32(0);
    paint.specific = pw.data;
    line.family = 0x21110001;
    line.common = paint.common;
    line.common.color = 0xffff000000000000ull;
    Writer lw;
    lw.i32(int(traced.lines.size()));
    for (int id : traced.lines)
        lw.i32(id);
    line.specific = lw.data;
    layer.planes = {paint, line};
    std::uint64_t wire{}, nodes{}, refs{};
    counts(work, layer, wire, nodes, refs);
    {
        Editor e(work.base, &work, layer, BorderOwnerTag{}, wire, nodes, refs, costs.storage, costs.work, stop);
        e.owner.lines = traced.lines;
        vector_boundary_detail::Integrator context(e);
        if (context.create_region() != 0)
            throw std::invalid_argument("Brush work exterior must start at0");
        std::map<int, std::size_t> mapping;
        for (int id : traced.lines)
            mapping.emplace(id, 1);
        out.conversion = vector_mask_detail::materialize_samples(context, traced.lines, mapping, 0, color);
        context.publish();
    }
    store_vector_paint_archive(layer, work);
    counts(work, layer, wire, nodes, refs);
    out.bitmap.costs = costs;
    return out;
}
PreparedBrush prepare(const Layer& owner, const RasterStrokeRuntime& runtime, std::uint64_t color,
                      std::span<const VectorBrushStrokeSample> input, const VectorBrushStrokeView& view,
                      const RegionSelection& selection, std::array<int, 2> carrier,
                      vector_render_detail::StoredLineCacheCosts costs, std::stop_token stop) {
    return prepare(owner, make_document(owner.common.width, owner.common.height, 1, owner.common.resolution).base,
                   runtime, color, input, view, selection, carrier, costs, stop);
}

}  // namespace retas::vector_brush_detail

namespace retas {
namespace {
using vector_material_detail::poll;
using vector_material_detail::charge;
using vector_probe_detail::Budget;
using numeric_detail::binary64;
bool positive(VectorBounds b) {
    return b.left < b.right && b.top < b.bottom;
}
VectorBrushStrokeResult failure(std::stop_token stop, const std::exception& e) {
    VectorBrushStrokeResult r;
    r.cancelled = stop.stop_requested();
    r.error = r.cancelled ? std::string{} : e.what();
    return r;
}
// Allocation-free scalar capture precedes owning snapshots. A target switch or
// metadata/H update delivered by an allocation callback cannot become the
// newly accepted command's initial witness.
CommonElement scalar_common(const CommonElement& c) {
    CommonElement out;
    out.width = c.width;
    out.height = c.height;
    out.depth = c.depth;
    out.resolution = c.resolution;
    out.flags = c.flags;
    out.color = c.color;
    out.x = c.x;
    out.y = c.y;
    out.position = c.position;
    out.opacity = c.opacity;
    out.opacity_mode = c.opacity_mode;
    out.field_14 = c.field_14;
    return out;
}
struct InitialTarget {
    int layer, plane;
    unsigned family, child;
    CommonElement owner_common, plane_common;
    std::array<std::optional<std::int32_t>, 12> high;
    std::shared_ptr<const std::map<std::int32_t, std::uint64_t>> face_colors;
    explicit InitialTarget(const DocumentData& d)
        : layer(d.current_layer), plane(d.layers[std::size_t(layer)].current_plane),
          family(d.layers[std::size_t(layer)].family), child(d.active_plane()->family),
          owner_common(scalar_common(d.layers[std::size_t(layer)].common)),
          plane_common(scalar_common(d.active_plane()->common)),
          high(d.layers[std::size_t(layer)].runtime_vector_high_water),
          face_colors(d.layers[std::size_t(layer)].runtime_vector_face_colors) {}
    bool matches(const DocumentData& d) const {
        return d.current_layer == layer && std::size_t(layer) < d.layers.size() &&
               d.layers[std::size_t(layer)].current_plane == plane && d.layers[std::size_t(layer)].family == family &&
               d.active_plane() && d.active_plane()->family == child &&
               d.layers[std::size_t(layer)].runtime_vector_high_water == high &&
               d.layers[std::size_t(layer)].runtime_vector_face_colors == face_colors &&
               modal_detail::common(scalar_common(d.layers[std::size_t(layer)].common), owner_common) &&
               modal_detail::common(scalar_common(d.active_plane()->common), plane_common);
    }
};
// An allocation callback can change a Face before its first owning wire copy.
// Capture material-policy inputs inline, growing only for large owners.
// The public API requires stable externally serialized source ownership. This
// defense-in-depth witness is not structural reentrancy, raw-byte ABA or thread
// synchronization protection; allocation-hook tests cover only named fields.
struct InitialPaintWitness {
    struct Face {
        int id, region;
        std::uint32_t flags;
        std::uint64_t color;
        int material;
        bool operator==(const Face&) const = default;
    };
    struct Material {
        int kind, id;
        std::uint32_t flags;
        bool operator==(const Material&) const = default;
    };
    static constexpr std::size_t scratch_bytes = 4096 * sizeof(std::pair<int, int>);
    WitnessBuffer<Face, 4096> faces;
    WitnessBuffer<Material, 4096> materials;
    WitnessBuffer<int, 8192> order;
    WitnessBuffer<std::pair<std::size_t, int>, 1024> planes;
    std::array<int, 12> high{};
    std::size_t face_count{}, material_count{}, order_count{}, plane_count{};
    explicit InitialPaintWitness(const Layer& owner) {
        if (!inspect(owner, false))
            throw std::logic_error("Brush initial Paint witness failed");
    }
    bool matches(const Layer& owner) { return inspect(owner, true); }
    bool inspect(const Layer& owner, bool compare) {
        Reader outer(owner.specific);
        auto core = outer.section();
        auto base_header = core.section(), face_header = core.section();
        for (std::size_t i = 0; i < 12; ++i) {
            const int v = i < 6 ? base_header.i32() : face_header.i32();
            if (compare) {
                if (v != high[i])
                    return false;
            } else
                high[i] = v;
        }
        (void)core.section();
        auto body = core.section();
        (void)body.section();
        (void)body.section();
        auto fp = body.section();
        std::size_t nf{}, nm{}, no{}, np{};
        WitnessBuffer<std::pair<int, int>, 4096> active;
        while (fp.remaining()) {
            const int id = fp.i32();
            auto r = fp.section();
            Face f{id, r.i32(), r.u32(), 0, -1};
            const auto kind = f.flags & 15;
            if (kind == 1)
                f.color = r.u64();
            else if (kind == 2 || kind == 4)
                f.material = r.i32();
            if (kind != 1 && owner.runtime_vector_face_colors) {
                const auto i = owner.runtime_vector_face_colors->find(id);
                if (i != owner.runtime_vector_face_colors->end())
                    f.color = i->second;
            }
            if (compare) {
                if (nf >= face_count || f != faces[nf])
                    return false;
            } else
                faces.push_back(f);
            ++nf;
            if ((kind == 2 || kind == 4) && f.material >= 0)
                active.push_back({int(kind), f.material});
        }
        if (compare && nf != face_count)
            return false;
        std::sort(active.begin(), active.end());
        (void)body.section();
        for (int kind : {2, 4}) {
            auto pool = body.section();
            while (pool.remaining()) {
                const int id = pool.i32();
                auto r = pool.section();
                if (!std::binary_search(active.begin(), active.end(), std::pair{kind, id}))
                    continue;
                if (kind == 4) {
                    const auto image = r.u32();
                    (void)r.take(image);
                    const auto name = r.u16();
                    (void)r.take(name);
                }
                const Material m{kind, id, r.u32()};
                if (compare) {
                    if (nm >= material_count || m != materials[nm])
                        return false;
                } else
                    materials.push_back(m);
                ++nm;
            }
        }
        if (compare && nm != material_count)
            return false;
        for (std::size_t i = 0; i < owner.planes.size(); ++i) {
            const auto& p = owner.planes[i];
            if (p.family != 0x22100001 && p.family != 0x22100002)
                continue;
            Reader r(p.specific);
            const int n = r.i32();
            r.require_count(n, 4, retas::capacity::count);
            const auto marker = std::pair{i, n};
            if (compare) {
                if (np >= plane_count || marker != planes[np])
                    return false;
            } else
                planes.push_back(marker);
            ++np;
            for (int j = 0; j < n; ++j) {
                const int id = r.i32();
                if (compare) {
                    if (no >= order_count || id != order[no])
                        return false;
                } else
                    order.push_back(id);
                ++no;
            }
        }
        if (compare)
            return no == order_count && np == plane_count;
        face_count = nf;
        material_count = nm;
        order_count = no;
        plane_count = np;
        return true;
    }
};
bool same_selection(const RegionSelection& a, const RegionSelection& b, std::stop_token stop) {
    poll(stop);
    if (a.state != b.state || a.bounds != b.bounds || a.origin != b.origin || a.carrier_size != b.carrier_size ||
        !modal_detail::bits(a.carrier_dpi, b.carrier_dpi) || bool(a.mask) != bool(b.mask))
        return false;
    if (!a.mask)
        return true;
    if (a.mask->width() != b.mask->width() || a.mask->height() != b.mask->height())
        return false;
    for (int y = 0; y < a.mask->height(); ++y) {
        poll(stop);
        for (int x = 0; x < a.mask->width(); ++x)
            if (a.mask->test(x, y) != b.mask->test(x, y))
                return false;
    }
    for (int y = 0; y < (a.mask->height() + 255) / 256; ++y) {
        poll(stop);
        for (int x = 0; x < (a.mask->width() + 255) / 256; ++x)
            if (a.mask->block_present(x, y) != b.mask->block_present(x, y))
                return false;
    }
    return true;
}
struct Admission {
    RasterStrokeRuntime runtime;
    vector_render_detail::StoredLineCacheCosts costs;
    std::array<int, 2> selection_carrier{};
    bool color_mask{};
};
Admission admit(const DocumentData& d, const BrushToolSettings& s, std::span<const VectorBrushStrokeSample> input,
                const VectorBrushStrokeView& view, const RegionSelection& selection, std::stop_token stop) {
    poll(stop);
    if (!vector_polyline_detail::paint_target(d))
        throw std::invalid_argument("Brush requires Paint/Select current Paint child");
    const auto& owner = d.layers[std::size_t(d.current_layer)];
    const auto& p = *d.active_plane();
    const auto& c = owner.common;
    if (s.tool_kind != RasterStrokeTool::Brush || (s.sampling_on && (s.sampling_level < 1 || s.sampling_level > 20)) ||
        s.pressure_on_opacity || s.fade_on || s.hardness != 100 || s.auxiliary_54_raw ||
        (s.mask_mode_raw != 0 && s.mask_mode_raw != 1) || s.writeback_mode_raw || s.stationary_repeat)
        throw std::invalid_argument(
            "Brush profile requires SamplingOFF or level1..20, opacity-pressure/fadeOFF hard100 signed-int32 interval integer Circle/Square MaskMode0/1 Base");
    if (owner.opaque || p.opaque || p.raster || c.flags[0] || p.common.flags[0] || !c.flags[1] || !p.common.flags[1])
        throw std::invalid_argument("Brush target is hidden/locked/opaque");
    if (c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent / 4 ||
        c.height > retas::capacity::extent / 4 || (c.depth != 32 && c.depth != 64) ||
        std::uint64_t(c.width) * c.height > retas::capacity::pixels || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0 || p.common.resolution != binary64(c.resolution * 16) ||
        p.common.width || p.common.height || p.common.depth || view.mapper.zoom_units <= 0 || input.empty() ||
        input.size() > retas::capacity::count)
        throw std::invalid_argument("Brush requires bounded native16 owner carrier32/64 and client input");
    for (const auto& q : input) {
        poll(stop);
        if (!std::isfinite(q.client.x) || !std::isfinite(q.client.y) || !std::isfinite(q.pressure) || q.pressure < 0 ||
            q.pressure > 1)
            throw std::invalid_argument("Invalid Brush sample");
    }
    vector_tool_output_detail::admit_metadata(owner, vector_tool_output_detail::PaintProfile::Brush);
    std::uint64_t wire{};
    charge(wire, owner.specific.size(), retas::capacity::section, "Brush source wire size overflow");
    if (owner.planes.size() > retas::capacity::count)
        throw std::length_error("Brush target child limit");
    for (const auto& child : owner.planes)
        charge(wire, child.specific.size(), retas::capacity::section, "Brush source wire size overflow");
    Admission a;
    a.color_mask = s.mask_mode_raw != 0;
    vector_paint_input_detail::admit_graph_prefix(owner, a.costs.work, stop);
    std::uint64_t document_bytes{};
    modal_detail::data_charge(d, document_bytes);
    charge(a.costs.storage, 4 * document_bytes, modal_detail::max_bytes,
           "Brush complete current snapshots size overflow");
    charge(a.costs.work, 6 * document_bytes, modal_detail::max_work,
           "Brush complete snapshot/comparison work overflow");
    if (a.color_mask) {
        charge(a.costs.storage, sizeof(InitialPaintWitness) + InitialPaintWitness::scratch_bytes,
               modal_detail::max_bytes, "Brush initial material witness storage overflow");
        charge(a.costs.work, 6 * (wire + 4096 * 256), modal_detail::max_work,
               "Brush initial material witness work overflow");
    }
    charge(a.costs.storage, 16 * wire + input.size() * 4096, modal_detail::max_bytes,
           "Brush packets/source size overflow");
    charge(a.costs.work, 12 * wire + input.size() * 256, modal_detail::max_work, "Brush source work overflow");
    if (vector_render_detail::requires_native_paint_image(d) &&
        !vector_render_detail::supports_native_line_document(d,
                                                             vector_render_detail::LineDocumentOutput::StandardImage))
        throw std::invalid_argument("Brush owner metadata requires a supported native whole-document image profile");
    RasterStrokeTargetContext target;
    target.plane_family = p.family;
    target.owner_dpi = c.resolution;
    target.physical_width = view.physical_width;
    a.runtime = configure_raster_stroke(s, target);
    if (a.runtime.operation_mode != 1 || a.runtime.radius16 > 65536 || a.runtime.radius16 <= 0)
        throw std::invalid_argument("Brush runtime is outside mode1 bounded width");
    const auto w = std::uint64_t(c.width) * 4, h = std::uint64_t(c.height) * 4;
    charge(a.costs.storage, (w + 31) / 32 * 4 * h + (w + 255) / 256 * ((h + 255) / 256) + sizeof(BinaryMask),
           modal_detail::max_bytes, "Brush bitmap size overflow");
    if (selection.state != SelectionLayerState::Cleared && selection.state != SelectionLayerState::FullPlane) {
        if (selection.state != SelectionLayerState::Rectangle && selection.state != SelectionLayerState::Mask &&
            selection.state != SelectionLayerState::VectorIndicated)
            throw std::invalid_argument("Invalid Brush selection state");
        if (selection.bounds.width < 0 || selection.bounds.height < 0 ||
            (!selection.mask && selection.state != SelectionLayerState::Rectangle))
            throw std::invalid_argument("Brush selection requires actual raster backing");
        a.selection_carrier = selection_carrier_size(selection, d.base.width(), d.base.height());
        for (int axis = 0; axis < 2; ++axis) {
            const auto n = (std::int64_t(selection.origin[std::size_t(axis)]) - (axis ? c.y : c.x)) * 4;
            if (n < INT32_MIN || n > INT32_MAX)
                throw std::invalid_argument("Brush selection origin overflow");
        }
        charge(a.costs.work, 2 * w * h, modal_detail::max_work, "Brush selection cleanup size overflow");
    }
    // Bypass states still retain an immutable witness; their actual backing
    // belongs to the shared ledger even though cleanup is dormant.
    if (selection.mask) {
        const auto sw = std::uint64_t(selection.mask->width()), sh = std::uint64_t(selection.mask->height());
        charge(a.costs.work, 8 * (sw * sh + (sw + 255) / 256 * ((sh + 255) / 256)), modal_detail::max_work,
               "Brush immutable selection comparison size overflow");
        charge(a.costs.storage,
               2 * ((sw + 31) / 32 * 4 * sh + (sw + 255) / 256 * ((sh + 255) / 256) + sizeof(BinaryMask)),
               modal_detail::max_bytes, "Brush held and immutable selection size overflow");
    }
    return a;
}
void damage(VectorBrushStrokeResult& result, const CommonElement& owner) {
    VectorBounds box;
    if (positive(result.source_dirty)) {
        const auto b = result.source_dirty;
        box = {vector_graph_detail::integer(std::floor(double(b.left) / 16) - 1),
               vector_graph_detail::integer(std::floor(double(b.top) / 16) - 1),
               vector_graph_detail::integer(std::floor(double(b.right) / 16) + 1),
               vector_graph_detail::integer(std::floor(double(b.bottom) / 16) + 1)};
    }
    if (positive(result.context_dirty)) {
        const auto b = result.context_dirty;
        result.history_dirty = {vector_graph_detail::integer(double(std::int64_t(b.left) - 16)),
                                vector_graph_detail::integer(double(std::int64_t(b.top) - 16)),
                                vector_graph_detail::integer(double(std::int64_t(b.right) + 16)),
                                vector_graph_detail::integer(double(std::int64_t(b.bottom) + 16))};
        const auto h = result.history_dirty;
        // Native450C30 inflates RAW history; this modern publication damage
        // also covers fractional converter edges with floor/ceil. It is not
        // the original view repaint53FCA0, which belongs to the UI layer.
        vector_graph_detail::unite(box, {vector_graph_detail::integer(std::floor(double(h.left) / 16)),
                                         vector_graph_detail::integer(std::floor(double(h.top) / 16)),
                                         vector_graph_detail::integer(std::ceil(double(h.right) / 16)),
                                         vector_graph_detail::integer(std::ceil(double(h.bottom) / 16))});
    }
    if (!positive(box))
        return;
    result.dirty = {box.left, box.top, vector_graph_detail::integer(double(std::int64_t(box.right) - box.left)),
                    vector_graph_detail::integer(double(std::int64_t(box.bottom) - box.top))};
    result.document_damage = result.dirty;
    const auto x = std::int64_t(result.dirty.x) + owner.x, y = std::int64_t(result.dirty.y) + owner.y;
    for (auto v : {x, y, x + result.dirty.width, y + result.dirty.height})
        if (v < INT32_MIN || v > INT32_MAX)
            throw std::invalid_argument("Brush document damage exceeds signed32");
    result.document_damage.x = int(x);
    result.document_damage.y = int(y);
}
VectorBrushStrokeResult paint(DocumentData& d, std::uint64_t color, std::span<const VectorBrushStrokeSample> input,
                              const VectorBrushStrokeView& view, const RegionSelection& selection, Admission admission,
                              std::stop_token stop) {
    auto& costs = admission.costs;
    auto target = vector_polyline_detail::prepare_paint_target(d, costs.storage, costs.work, stop,
                                                               vector_tool_output_detail::PaintProfile::Brush);
    // Freeze ClickColor from the immutable initial target before Brush Work or
    // any target-region copy. Requested brush color remains independent.
    const auto frozen_color =
        admission.color_mask
            ? vector_brush_detail::click_color(
                  target.archive, target.layer,
                  vector_brush_detail::click_point(target.layer, input.front().client, view), {costs.work, stop})
            : std::nullopt;
    // 539D70/539EFA: alpha editing writes white RGB and luma into alpha.
    // This is distinct from the opaque-gray Fill/Line input projector.
    if (target.layer.planes[std::size_t(target.layer.current_plane)].common.opacity_mode == 4) {
        const auto y = (4897ull * std::uint16_t(color) + 9611ull * std::uint16_t(color >> 16) +
                        1876ull * std::uint16_t(color >> 32)) >>
                       14;
        color = (y << 48) | 0x0000ffffffffffffull;
    }
    auto prepared = vector_brush_detail::prepare(target.layer, d.base, admission.runtime, color, input, view, selection,
                                                 admission.selection_carrier, costs, stop);
    costs = prepared.bitmap.costs;
    VectorBrushStrokeResult result;
    result.handled = result.accepted = true;
    result.source_dirty = prepared.temporary.dirty;
    if (!prepared.traced) {
        damage(result, target.layer.common);
        return result;
    }
    result.performed = true;
    auto& a = target.archive;
    auto& layer = target.layer;
    {
        vector_graph_detail::Editor e(a.base, &a, layer, vector_graph_detail::BorderOwnerTag{}, target.wire,
                                      target.nodes, target.references, costs.storage, costs.work, stop);
        vector_boundary_detail::Integrator c(e);
        VectorBounds box;
        for (int id : prepared.work.border.regions) {
            e.budget.charge();
            const auto i = std::ranges::find(prepared.work.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index);
            if (i == prepared.work.regions.end())
                throw std::invalid_argument("Brush Work references dead Region");
            if (!i->value.outer.members.empty())
                continue;
            for (int h : i->value.holes) {
                const auto loop =
                    std::ranges::find(prepared.work.loops, h, &VectorPoolRecord<VectorArchiveLoop>::index);
                if (loop == prepared.work.loops.end())
                    throw std::invalid_argument("Brush Work references dead Loop");
                vector_graph_detail::unite(box, loop->value.archived_bounds);
            }
            break;
        }
        result.context_dirty = box;
        auto affected = vector_boundary_detail::query_candidates(c, box);
        vector_boundary_detail::SourceCopySettings options;
        options.planes = {{0, std::size_t(layer.current_plane)}};
        const auto copied = vector_boundary_detail::copy_source(c, prepared.work, prepared.work_owner, options);
        if (!affected.regions.empty()) {
            auto repair =
                vector_boundary_detail::run(e, vector_boundary_detail::source_pointer_ordered_models(copied),
                                            affected.models, affected.regions, c.line_planes(), c.face_planes());
            vector_graph_detail::unite(
                result.context_dirty,
                c.commit_regions(repair, copied.new_regions, affected.regions, true, nullptr, nullptr, frozen_color));
        }
        c.merge_exteriors_once(result.context_dirty);
        c.publish();
    }
    store_vector_paint_archive(layer, a);
    const auto& before = d.layers[std::size_t(d.current_layer)];
    result.storage_changed = layer.specific != before.specific ||
                             layer.runtime_vector_high_water != before.runtime_vector_high_water ||
                             !vector_runtime_detail::face_colors_equal(layer, before);
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        result.storage_changed |= layer.planes[i].specific != before.planes[i].specific;
    vector_tool_output_detail::admit_output(layer, &a, costs.storage, costs.work, stop,
                                            vector_tool_output_detail::PaintProfile::Brush);
    damage(result, layer.common);
    poll(stop);
    d.layers[std::size_t(d.current_layer)] = std::move(layer);
    if (vector_render_detail::requires_native_paint_image(d)) {
        // This is still the private candidate. Certify its whole image under
        // the same operation ledger before publishing geometry or history.
        if (!vector_render_detail::render_native_line_document(d, d.layers[std::size_t(d.current_layer)].common.depth,
                                                               vector_render_detail::LineDocumentOutput::StandardImage,
                                                               stop, &costs))
            throw std::invalid_argument(
                "Brush owner metadata requires a supported native whole-document image profile");
    }
    return result;
}
}  // namespace
VectorBrushStrokeResult apply_vector_brush_stroke(DocumentData& d, const BrushToolSettings& settings,
                                                  std::uint64_t color, std::span<const VectorBrushStrokeSample> input,
                                                  const VectorBrushStrokeView& view, const RegionSelection& selection,
                                                  std::stop_token stop) {
    bool stale{};
    try {
        poll(stop);
        if (!vector_polyline_detail::paint_target(d))
            throw std::invalid_argument("Brush requires Paint/Select current Paint child");
        const InitialTarget target(d);
        const auto selected_state = selection.state;
        const auto selected_bounds = selection.bounds;
        const auto selected_origin = selection.origin;
        const auto selected_carrier = selection.carrier_size;
        const auto selected_dpi = selection.carrier_dpi;
        const auto held_mask = selection.mask;
        const auto* selected_mask = held_mask.get();
        const auto mask_generation = held_mask ? held_mask->mutation_generation() : 0;
        auto admission = admit(d, settings, input, view, selection, stop);
        std::optional<InitialPaintWitness> paint_witness;
        if (admission.color_mask)
            paint_witness.emplace(d.layers[std::size_t(target.layer)]);
        auto captured = modal_detail::frozen(d, stop);
        auto frozen_selection = selection;
        if (frozen_selection.mask)
            frozen_selection.mask = std::make_shared<const BinaryMask>(*frozen_selection.mask);
        const auto current = [&] {
            return selection.mask.get() == held_mask.get() &&
                   (!held_mask || held_mask->mutation_generation() == mask_generation) && target.matches(d) &&
                   (!paint_witness || paint_witness->matches(d.layers[std::size_t(target.layer)])) &&
                   selection.state == selected_state && selection.bounds == selected_bounds &&
                   selection.origin == selected_origin && selection.carrier_size == selected_carrier &&
                   modal_detail::bits(selection.carrier_dpi, selected_dpi) && selection.mask.get() == selected_mask &&
                   modal_detail::data_same(d, captured) && same_selection(selection, frozen_selection, stop);
        };
        if (!current()) {
            stale = true;
            throw std::logic_error("Brush source changed during capture");
        }
        auto candidate = captured;
        auto result = paint(candidate, color, input, view, frozen_selection, admission, stop);
        poll(stop);
        if (!current()) {
            stale = true;
            throw std::logic_error("Brush source changed during preparation");
        }
        if (result.storage_changed)
            std::swap(d, candidate);
        return result;
    } catch (const std::exception& e) {
        auto result = failure(stop, e);
        result.stale = stale;
        return result;
    }
}
VectorBrushStrokeResult execute_vector_brush_stroke(Document& document, const BrushToolSettings& settings,
                                                    std::uint64_t color, std::span<const VectorBrushStrokeSample> input,
                                                    const VectorBrushStrokeView& view, std::stop_token stop) {
    bool stale{};
    try {
        poll(stop);
        const auto settled = [&] {
            return !document.has_floating_selection() && !document.has_floating_transform() &&
                   !document.has_frame_move() && !document.has_vanishing_point_move();
        };
        if (!settled())
            throw std::invalid_argument("Brush release requires settled document sessions");
        if (!vector_polyline_detail::paint_target(document.data))
            throw std::invalid_argument("Brush requires Paint/Select current Paint child");
        const auto generation = document.state_generation(),
                   selection_generation = document.region_selection_generation();
        const InitialTarget target(document.data);
        const auto selected_state = document.region_selection.state;
        const auto selected_bounds = document.region_selection.bounds;
        const auto selected_origin = document.region_selection.origin;
        const auto selected_carrier = document.region_selection.carrier_size;
        const auto selected_dpi = document.region_selection.carrier_dpi;
        const auto held_mask = document.region_selection.mask;
        const auto* selected_mask = held_mask.get();
        const auto mask_generation = held_mask ? held_mask->mutation_generation() : 0;
        auto admission = admit(document.data, settings, input, view, document.region_selection, stop);
        std::optional<InitialPaintWitness> paint_witness;
        if (admission.color_mask)
            paint_witness.emplace(document.data.layers[std::size_t(target.layer)]);
        auto captured = modal_detail::frozen(document.data, stop);
        auto selection = document.region_selection;
        if (selection.mask)
            selection.mask = std::make_shared<const BinaryMask>(*selection.mask);
        const auto current = [&] {
            return document.region_selection.mask.get() == held_mask.get() &&
                   (!held_mask || held_mask->mutation_generation() == mask_generation) && settled() &&
                   document.state_generation() == generation &&
                   document.region_selection_generation() == selection_generation && target.matches(document.data) &&
                   (!paint_witness || paint_witness->matches(document.data.layers[std::size_t(target.layer)])) &&
                   document.region_selection.state == selected_state &&
                   document.region_selection.bounds == selected_bounds &&
                   document.region_selection.origin == selected_origin &&
                   document.region_selection.carrier_size == selected_carrier &&
                   modal_detail::bits(document.region_selection.carrier_dpi, selected_dpi) &&
                   document.region_selection.mask.get() == selected_mask &&
                   modal_detail::data_same(document.data, captured) &&
                   same_selection(document.region_selection, selection, stop);
        };
        if (!current()) {
            stale = true;
            throw std::logic_error("Brush source changed during capture");
        }
        auto candidate = captured;
        auto result = paint(candidate, color, input, view, selection, admission, stop);
        poll(stop);
        if (!current()) {
            stale = true;
            throw std::logic_error("Brush source changed during preparation");
        }
        if (positive(result.context_dirty)) {
            const auto r = result.context_dirty;
            try {
                document.publish_vector_tool_content(std::move(candidate), "Brush", generation, current,
                                                     std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom},
                                                     stop);
            } catch (...) {
                stale = !current();
                throw;
            }
            result.history_recorded = true;
        } else if (result.storage_changed)
            document.publish_prepared_without_history(std::move(candidate), generation, stop);
        return result;
    } catch (const std::exception& e) {
        auto result = failure(stop, e);
        result.stale = stale;
        return result;
    }
}
}  // namespace retas
