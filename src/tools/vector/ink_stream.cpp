#include "ink_stream.hpp"
#include "vector_brush_stroke.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include <algorithm>
#include <bit>
#include <utility>

namespace retas::ink_detail {
namespace {
using namespace vector_mask_detail;
using vector_graph_detail::Editor;
using vector_graph_detail::unite;

// The owner here contains only the new LC. Its typed pools are append-only.
// Work on a speculative release never mutates the permanent sampler or graph.
struct Line {
    Layer layer;
    VectorLineArchive graph;
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
    Editor edit;
    int line{}, model{-1}, endpoint{-1};
    bool variable{}, sharpen{};
    std::size_t origin{};
    std::deque<StrokeSample> critical;
    Line(Layer shell, const Parameters& p, std::uint64_t color)
        : layer(std::move(shell)), edit(graph, nullptr, layer, 0, wire, nodes, refs, storage, work, {}),
          variable(p.variable), sharpen(p.sharpen) {
        graph.high_water.fill(-1);
        edit.platform = p.input_platform;
        edit.indexed_lookup = true;
        VectorLine style;
        style.half_width_bits = std::bit_cast<unsigned>(p.radius);
        style.color = color;
        line = edit.new_line(style);
    }
    void consume(const StrokeStep& step) {
        if (variable)
            for (const auto& q : step.pressure_events)
                if (critical.empty() || critical.back().length != q.length)
                    critical.push_back(q);
        for (const auto& span : step.emitted)
            vector_eraser_stroke_detail::append_pen_span(
                edit, line, model, endpoint, span, critical, variable, sharpen);
    }
    std::size_t count() const { return graph.subcurves.size(); }
    void fork_head(Line& dst) {
        dst.critical = critical;
        if (!count())
            return;
        // Only the final native SC can acquire an end cap or an endpoint
        // profile at the next join. Clone its own knots and its start profile.
        dst.origin = count() - 1;
        const auto& tail = graph.subcurves.back();
        const auto& sc = tail.value;
        const auto& mc = edit.model(sc.model);
        auto& e = dst.edit;
        auto& a = dst.graph;
        auto add = [&](int id) {
            const auto& v = edit.vertex(id);
            int i = e.create(a.vertices, 0, VectorVertex{v.x, v.y, {}});
            e.owner.vertices.push_back(i);
            return i;
        };
        const int first = add(sc.vertex_a);
        dst.endpoint = add(sc.vertex_b);
        VectorModelCurve part;
        part.flags = mc.flags;
        part.line = dst.line;
        part.targets = part.crosspoints = {-1, -1};
        if (tail.index == mc.subcurves.front() && mc.crosspoints[0] >= 0)
            part.crosspoints[0] = e.create(a.crosspoints, 4, edit.value(graph.crosspoints, mc.crosspoints[0]));
        dst.model = e.create(a.models, 3, std::move(part));
        e.owner.models.push_back(dst.model);
        e.line(dst.line).members.push_back({dst.model, 1});
        VectorSubcurve end{first, dst.endpoint, sc.control_x, sc.control_y, dst.model, {}};
        for (auto id : sc.scales)
            end.scales.push_back(e.create(a.scales, 1, edit.value(graph.scales, id)));
        const int id = e.create(a.subcurves, 2, std::move(end));
        e.vertex(first).subcurves.push_back(id);
        e.vertex(dst.endpoint).subcurves.push_back(id);
        e.model(dst.model).subcurves.push_back(id);
    }
    vector_render_detail::StoredLinePlane slice(std::size_t begin, std::size_t end, bool closed) {
        vector_render_detail::StoredLinePlane out;
        if (begin >= end)
            return out;
        auto& stroke = out.lines.strokes.emplace_back();
        stroke.line_index = line;
        stroke.color = edit.line(line).color;
        out.color = layer.planes.front().common.color;
        VectorBounds combined{};
        for (auto i = begin; i < end; ++i) {
            const auto& rec = graph.subcurves.at(i);
            const auto& sc = rec.value;
            const auto& mc = edit.model(sc.model);
            const auto& a = edit.vertex(sc.vertex_a);
            const auto& b = edit.vertex(sc.vertex_b);
            auto& s = stroke.spans.emplace_back();
            s.model_index = sc.model;
            s.subcurve_index = rec.index;
            s.start = {double(a.x), double(a.y)};
            s.end = {double(b.x), double(b.y)};
            s.control = {double(sc.control_x), double(sc.control_y)};
            s.linear = (mc.flags & 1) || s.control == s.start || s.control == s.end;
            s.fixed_width = bool(mc.flags & 2);
            s.half_width = std::bit_cast<float>(edit.line(line).half_width_bits);
            s.round_start = origin + i == 0;
            s.round_end = closed && i + 1 == count();
            for (auto index : sc.scales) {
                const auto& n = edit.value(graph.scales, index);
                s.width_nodes.push_back(
                    {std::bit_cast<float>(n.parameter_bits), std::bit_cast<float>(n.scale_bits)});
            }
            if (!s.width_nodes.empty()) {
                s.width_nodes.front().parameter = 0;
                s.width_nodes.back().parameter = 1;
            }
            VectorSpanProfiles profiles;
            if (rec.index == mc.subcurves.front() && mc.crosspoints[0] >= 0)
                profiles.start =
                    vector_archive_detail::endpoint_profile(edit.value(graph.crosspoints, mc.crosspoints[0]));
            if (rec.index == mc.subcurves.back() && mc.crosspoints[1] >= 0)
                profiles.end =
                    vector_archive_detail::endpoint_profile(edit.value(graph.crosspoints, mc.crosspoints[1]));
            if (profiles.start || profiles.end) {
                out.line_profiles.resize(end - begin);
                out.line_profiles[i - begin] = profiles;
            }
            s.bounds = vector_archive_detail::span_bounds(s);
            auto gate = s.bounds;
            if (profiles.start || profiles.end) {
                for (int cp : mc.crosspoints)
                    if (cp >= 0) {
                        const auto& w = edit.value(graph.crosspoints, cp).words;
                        for (int k : {4, 6, 8, 10, 12}) {
                            if ((k == 6 && w[0] != 2) || (k == 10 && w[1] != 2))
                                continue;
                            if (k == 8 && w[0] != 1 && w[0] != 2 && w[0] != 4 && w[1] != 1 && w[1] != 2 &&
                                w[1] != 4)
                                continue;
                            const int x = std::bit_cast<int>(w[k]), y = std::bit_cast<int>(w[k + 1]);
                            if (x == INT32_MAX || y == INT32_MAX)
                                throw std::invalid_argument("Profile outside DGA coordinate domain");
                            unite(gate, {x, y, x + 1, y + 1});
                        }
                    }
            }
            unite(out.model_bounds[sc.model], gate);
            unite(combined, gate);
        }
        out.line_bounds.push_back(combined);
        return out;
    }
    Layer finish() {
        if (!count())
            throw std::logic_error("Empty line");
        edit.cache(line, true);
        edit.owner.publish(layer.planes.front(), nullptr);
        layer.specific = encode_vector_line_archive(graph);
        return std::move(layer);
    }
};
} // namespace
struct PenStream::State {
    Parameters params;
    Layer shell;
    Line current;
    vector_brush_detail::BrushInput input;
    vector_mask_detail::StrokeSampler sampler;
    std::size_t settled{};
    bool closed{};
    State(const DocumentData& data,
          const StylosPenSettings& settings,
          const VectorBrushStrokeView& view,
          std::uint64_t color,
          VectorBrushStrokeSample down)
        : params(parameters(data.layers.at(data.current_layer), settings, view)),
          shell(std::move(isolated_owner(data)->data.layers.front())), current(shell, params, color),
          input(shell,
                down,
                view,
                settings.pressure,
                params.mean,
                current.edit.budget,
                nullptr,
                params.input_platform,
                params.guides),
          sampler(params.sampling, current.storage, current.edit.budget) {
        if(outside_page(data.base,down.client))
            current.consume(sampler.append(input.begin_at_press()));
        move(down);
    }
    void move(VectorBrushStrokeSample q) {
        if (closed)
            throw std::logic_error("Pen stream closed");
        std::vector<vector_mask_detail::StrokeSample> accepted;
        input.move(q, accepted, current.edit.budget);
        for (const auto& p : accepted)
            current.consume(sampler.append(p));
    }
    Run extend(VectorBrushStrokeSample sample, bool tablet, bool release) {
        if (closed)
            throw std::logic_error("Pen stream closed");
        std::vector<vector_mask_detail::StrokeSample> accepted;
        auto terminal = input;
        if (tablet)
            terminal.move(sample, accepted, current.edit.budget);
        terminal.finish(sample, accepted, current.edit.budget);
        Run result;
        if (release) {
            closed = true;
            for (const auto& q : accepted)
                current.consume(sampler.append(q));
            result.tip = current.slice(settled, current.count(), true);
            result.total = result.settled = current.count();
        } else {
            auto until = current.count() ? current.count() - 1 : 0;
            result.frozen = current.slice(settled, until, false);
            settled = until;
            Line head(shell, params, current.edit.line(current.line).color);
            current.fork_head(head);
            auto hypothesis = sampler;
            for (const auto& q : accepted)
                head.consume(hypothesis.append(q));
            result.tip = head.slice(0, head.count(), true);
            result.settled = settled;
            result.total = settled + head.count();
        }
        return result;
    }
};
PenStream::PenStream(const DocumentData& d,
                     const StylosPenSettings& s,
                     const VectorBrushStrokeView& view,
                     std::uint64_t color,
                     VectorBrushStrokeSample press)
    : state_(std::make_unique<State>(d, s, view, color, press)) {
}
PenStream::~PenStream() = default;
void PenStream::move(VectorBrushStrokeSample sample) {
    state_->move(sample);
}
Run PenStream::extend(VectorBrushStrokeSample end, bool tablet, bool release) {
    return state_->extend(end, tablet, release);
}
Layer PenStream::finish() {
    return state_->current.finish();
}
} // namespace retas::ink_detail
