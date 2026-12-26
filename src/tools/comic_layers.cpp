#include "process_geometry.hpp"
#include "process_area.hpp"
#include "layer_actions.hpp"
#include "../document/layer_groups.hpp"
#include "retas/layer_plane.hpp"
#include "retas/mask_geometry.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using Purpose = LayerAppearance::Purpose;
using Item = folders::Item;
void poll(std::stop_token token) {
    if (token.stop_requested())
        throw std::runtime_error("fill.cancelled");
}
std::size_t append(DocumentData& data, Purpose role, std::string_view name) {
    auto layer = make_layer(data.base, {.name = ascii(name)});
    layer.appearance.purpose = role;
    data.layers.push_back(std::move(layer));
    return data.layers.size() - 1;
}
std::size_t current(const DocumentData& data) {
    return std::size_t(data.current_layer);
}
auto sibling(std::vector<Item>& list, Item item) {
    auto it = std::ranges::find(list, item);
    if (it == list.end())
        throw std::invalid_argument("layers.invalid_appearance");
    return it;
}
void activate(DocumentData& data, std::size_t index) {
    data.current_layer = int(index);
    for (std::size_t n = 0; n < data.layers.size(); ++n)
        data.layers[n].common.flags[2] = n == index;
}
void set_mask(Raster& r, int x, int y, unsigned coverage) {
    if (!coverage)
        return;
    constexpr int n = Raster::tile_side;
    auto& tile = r.tiles[{x / n, y / n}];
    if (!tile)
        tile = std::make_shared<Bytes>(n * n);
    (*tile)[std::size_t(y % n) * n + x % n] = std::uint8_t(coverage);
}
std::shared_ptr<Raster> frame_mask(const BaseInfo& page, const ToolPath& path, std::stop_token stop) {
    BinaryMask bits(page.width(), page.height());
    std::vector<MaskPoint> vertices;
    vertices.reserve(path.size());
    for (auto p : path) {
        if (!(std::abs(p.x) <= INT_MAX / 16 && std::abs(p.y) <= INT_MAX / 16))
            throw std::invalid_argument("brush.target");
        vertices.push_back({int(std::lround(p.x)), int(std::lround(p.y))});
    }
    if (vertices.size() < 3)
        return {};
    mask_polygon(bits, vertices, 1u << 24, PolygonEdgeMode::HalfOpen);
    auto area = bits.extent({0, 0, page.width(), page.height()});
    if (!area.width || !area.height)
        return {};
    auto mask = std::make_shared<Raster>(page.width(), page.height(), 8, page.dpi);
    for (int y = area.y; y < area.y + area.height; ++y) {
        poll(stop);
        for (int x = area.x; x < area.x + area.width; ++x)
            if (bits.test(x, y))
                set_mask(*mask, x, y, 255);
    }
    return mask;
}
bool frame_role(Purpose role) {
    return role == Purpose::Frame || role == Purpose::FramePaper || role == Purpose::FrameBase;
}
bool make_frame(Document& doc, const StrokeOptions& op) {
    auto& data = doc.data;
    const auto& settings = op.process.parameters;
    auto shapes = construct_paths(*op.input_path, op.process);
    if (shapes.empty())
        return false;
    auto mask = frame_mask(data.base, shapes.front(), op.cancellation);
    if (!mask)
        return false;
    const auto origin = current(data);
    folders::Tree tree(data);
    const auto parent = data.layers[origin].appearance.group;
    auto& siblings = tree.at(parent).children;
    auto group = parent;
    if (!parent || !settings.frame_insert) {
        group = tree.add(parent, "Frame");
        siblings.insert(sibling(siblings, {0, origin}) + 1, {group, 0});
    }
    auto& list = tree.at(group).children;
    std::optional<std::size_t> paper, base, border;
    auto create = [&](Purpose role, std::string_view name) {
        auto i = append(data, role, name);
        data.layers[i].appearance.mask = mask;
        list.push_back({0, i});
        return i;
    };
    if (settings.frame_fill)
        paper = create(Purpose::FramePaper, "Frame background");
    if (settings.make_base) {
        base = create(Purpose::FrameBase, "Artwork");
        auto& a = data.layers[*base].appearance;
        a.monochrome = settings.base_channel != 0;
        if (settings.base_channel == 2)
            a.tint = 0;
    }
    if (settings.frame_border || (!paper && !base))
        border = create(Purpose::Frame, "Frame border");
    const auto target = base ? *base : border ? *border : *paper;
    if (paper) {
        activate(data, *paper);
        StrokeOptions fill = op;
        fill.tool = Tool::FillRegion;
        fill.guide.reset();
        fill.process = ProcessSettings::from(*recipe("studio/fillRegion/lasso"));
        fill.color = UINT64_MAX;
        fill.input_path = std::make_shared<const ToolPath>(shapes.front());
        apply_region(doc, fill);
    }
    if (border && settings.frame_border) {
        activate(data, *border);
        draw_paths_on_plane(doc, op);
    }
    activate(data, target);
    tree.publish(data);
    return true;
}
// Classify a pixel using the two actual gutter edges. Interpolate by scan
// line and extend the end tangents outside the gesture. This also handles
// an oblique cut whose endpoints lie just inside a frame.
struct Gutter {
    bool horizontal{};
    std::vector<std::array<double, 2>> edges;
    Gutter(const BaseInfo& page, const std::vector<ToolPath>& paths) {
        if (paths.size() != 2 || paths[0].size() < 2 || paths[1].size() < 2)
            throw std::invalid_argument("brush.target");
        const auto start = paths[0].front(), end = paths[0].back();
        horizontal = std::abs(end.x - start.x) > std::abs(end.y - start.y);
        edges.resize(horizontal ? page.width() : page.height());
        const auto along = [&](auto p) { return horizontal ? p.x : p.y; };
        const auto across = [&](auto p) { return horizontal ? p.y : p.x; };
        for (unsigned k = 0; k < 2; ++k) {
            auto path = paths[k];
            if (along(path.front()) > along(path.back()))
                std::ranges::reverse(path);
            std::size_t i = 1;
            for (std::size_t line = 0; line < edges.size(); ++line) {
                double t = line + .5;
                while (i + 1 < path.size() && along(path[i]) < t)
                    ++i;
                auto a = path[i - 1], b = path[i];
                double size = along(b) - along(a);
                edges[line][k] =
                    std::abs(size) < 1.e-8 ? across(a) : std::lerp(across(a), across(b), (t - along(a)) / size);
            }
        }
        for (auto& line : edges)
            if (line[0] > line[1])
                std::swap(line[0], line[1]);
    }
    int side(int x, int y) const {
        const auto u = horizontal ? x : y;
        if (u < 0 || std::size_t(u) >= edges.size())
            return 0;
        auto t = (horizontal ? y : x) + .5;
        return t < edges[u][0] ? -1 : t >= edges[u][1] ? 1 : 0;
    }
};
bool divide(Document& doc, const StrokeOptions& op) {
    auto& data = doc.data;
    auto origin = current(data);
    auto group = data.layers[origin].appearance.group;
    if (!group || std::ranges::none_of(data.layers, [&](auto& l) {
            return l.appearance.group == group && frame_role(l.appearance.purpose);
        }))
        return draw_paths_on_plane(doc, op);
    auto paths = construct_paths(*op.input_path, op.process);
    if (paths.size() < 2 || paths[0].size() < 2)
        return false;
    const Gutter gap(data.base, paths);
    const int mode = op.process.parameters.division;
    // Draw the new edges on the border layer before copying. Each branch
    // then gets a separate mask and independent editable layer identities.
    if (auto it = std::ranges::find_if(
            data.layers,
            [&](auto& l) { return l.appearance.group == group && l.appearance.purpose == Purpose::Frame; });
        it != data.layers.end()) {
        activate(data, std::size_t(it - data.layers.begin()));
        draw_paths_on_plane(doc, op);
        activate(data, origin);
    }
    std::uint64_t second = 0;
    if (mode != 2) {
        folders::Tree before(data);
        auto parent = before.at(group).value.parent;
        auto& list = before.at(parent).children;
        auto gap_at = std::size_t(sibling(list, {group, 0}) - list.begin()) + 1;
        if (!mode) {
            move_layer_entry(doc, group, 0, parent, gap_at, true);
            folders::Tree after(data);
            second = after.at(parent).children.at(gap_at).folder;
        } else {
            second = before.add(parent, "Frame");
            list.insert(list.begin() + gap_at, {second, 0});
            auto& children = before.at(second).children;
            for (auto child : before.at(group).children) {
                if (child.folder)
                    continue;
                auto& source = data.layers[child.layer];
                if (!frame_role(source.appearance.purpose))
                    continue;
                auto role = source.appearance.purpose;
                if (role == Purpose::FrameBase)
                    continue;
                auto clone = source;
                clone.provider_object.reset();
                clone.common.runtime_identity = next_element_identity();
                clone.appearance.source_id = 0;
                for (auto& p : clone.planes) {
                    p.common.runtime_identity = next_element_identity();
                    if (p.ink) {
                        auto history = std::make_shared<brush::InkLayer>(*p.ink);
                        history->owner = clone.common.runtime_identity;
                        history->plane = p.common.runtime_identity;
                        p.ink = std::move(history);
                    }
                }
                children.push_back({0, data.layers.size()});
                data.layers.push_back(std::move(clone));
            }
            before.publish(data);
        }
    }
    bool left = false, right = false;
    const auto old = data.layers.at(origin).common.runtime_identity;
    std::map<std::pair<const Raster*, int>, std::shared_ptr<const Raster>> masks;
    for (auto& l : data.layers) {
        auto& a = l.appearance;
        if (a.group != group && (!second || a.group != second))
            continue;
        const int side = mode == 2 ? 0 : a.group == group ? -1 : 1;
        if (a.mask_source)
            throw std::invalid_argument("layers.invalid_mask");
        const bool same_grid = l.common.x == 0 && l.common.y == 0 && l.common.width == data.base.width() &&
                               l.common.height == data.base.height() && !a.mask_inverted && a.mask_enabled && a.mask;
        auto key = std::pair{a.mask.get(), side};
        if (same_grid && masks.contains(key)) {
            a.mask = masks.at(key);
            continue;
        }
        auto mask = std::make_shared<Raster>(l.common.width, l.common.height, 8, l.common.resolution);
        for (int y = 0; y < l.common.height; ++y) {
            poll(op.cancellation);
            for (int x = 0; x < l.common.width; ++x) {
                auto alpha = a.coverage(x, y);
                if (!alpha)
                    continue;
                int part = gap.side(x + l.common.x, y + l.common.y);
                if (!part || (side && part != side))
                    continue;
                left |= part < 0;
                right |= part > 0;
                set_mask(*mask, x, y, alpha);
            }
        }
        if (same_grid)
            masks[key] = mask;
        a.mask = mask;
        a.mask_enabled = true;
        a.mask_inverted = false;
    }
    for (std::size_t i = 0; i < data.layers.size(); ++i)
        if (data.layers[i].common.runtime_identity == old) {
            activate(data, i);
            break;
        }
    return left && right;
}
bool draw_lines(Document& doc, const StrokeOptions& input) {
    auto& data = doc.data;
    auto op = input;
    const auto& v = op.process.parameters;
    const bool focus = op.process.output == Output::Focus;
    const bool balloon = op.process.output == Output::Balloon;
    const auto role = balloon ? Purpose::Balloon : focus ? Purpose::FocusLines : Purpose::SpeedLines;
    auto origin = current(data);
    const auto& layer = data.layers[origin];
    const bool text = std::ranges::any_of(layer.planes, [](const auto& p) { return p.family == 0x40000004; });
    int mode = balloon ? (v.balloon_insert ? 2 : 1) : focus ? v.focus_layer : v.speed_layer;
    bool create = mode == 1 || (mode == 2 && layer.appearance.purpose != role);
    if (create) {
        folders::Tree tree(data);
        const auto parent = layer.appearance.group;
        auto& siblings = tree.at(parent).children;
        const bool attach = balloon && v.attach_text && text;
        auto target = append(data, role, balloon ? "Balloon" : focus ? "Focus lines" : "Speed lines");
        auto at = sibling(siblings, {0, origin});
        if (attach) {
            auto folder = tree.add(parent, "Balloon");
            tree.at(folder).children = {{0, target}, {0, origin}};
            *at = {folder, 0};
        } else
            siblings.insert(at + 1, {0, target});
        activate(data, target);
        tree.publish(data);
    }
    if (mode && v.tone) {
        data.layers[current(data)].appearance.tone.enabled = true;
        op.color = 0xffff777777777777ull;
    }
    return draw_paths_on_plane(doc, op);
}
}  // namespace
bool apply_panel_paths(Document& doc, const StrokeOptions& op) {
    Document draft(doc.data);
    draft.region_selection = doc.region_selection;
    draft.set_history_limit(1);
    poll(op.cancellation);
    bool changed = false;
    switch (op.process.output) {
    case Output::Frame:
        changed = make_frame(draft, op);
        break;
    case Output::Divide:
        changed = divide(draft, op);
        break;
    case Output::Balloon:
    case Output::Focus:
    case Output::Speed:
        changed = draw_lines(draft, op);
        break;
    default:
        changed = draw_paths_on_plane(draft, op);
        break;
    }
    if (!changed)
        return false;
    poll(op.cancellation);
    doc.transact(
        op.tool == Tool::Effects ? "@studioTools.effects" : "@studioTools.comic",
        [&](DocumentData& d) { d = std::move(draft.data); }, HistorySelection::RestoreSnapshot, op.cancellation);
    return true;
}
}  // namespace retas::studio
