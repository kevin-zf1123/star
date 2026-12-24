#include "retas/effect_stack.hpp"
#include "photospider/compiler/workflow_document.hpp"
#include "process.hpp"
#include "parallel.hpp"
#include "raster/native_storage.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace retas::fx {
namespace {
constexpr Definition definitions[]{
    {Op::Brightness, Group::Tone, "Brightness", 2, {{{"brightness", -100, 100, 0}, {"contrast", -100, 100, 0}}}},
    {Op::HSL,
     Group::Tone,
     "HSL",
     3,
     {{{"hue", -180, 180, 0}, {"saturation", -100, 100, 0}, {"lightness", -100, 100, 0}}}},
    {Op::Exposure, Group::Tone, "Exposure", 2, {{{"exposure", -6, 6, 0, 0.01f}, {"gamma", 0.1, 5, 1, 0.01f}}}},
    {Op::Levels,
     Group::Tone,
     "Levels",
     6,
     {{{"inputBlack", 0, 254, 0},
       {"inputWhite", 1, 255, 255},
       {"gamma", 0.1, 5, 1, 0.01f},
       {"black", 0, 255, 0},
       {"white", 0, 255, 255},
       {"channel", 0, 3, 0}}}},
    {Op::AutoLevels, Group::Tone, "AutoLevels", 1, {{{"clip", 0, 10, 0.5, 0.1f}}}},
    {Op::Curve, Group::Tone, "Curve", 1, {{{"channel", 0, 3, 0}}}},
    {Op::Balance,
     Group::Tone,
     "Balance",
     5,
     {{{"cyanRed", -100, 100, 0},
       {"magentaGreen", -100, 100, 0},
       {"yellowBlue", -100, 100, 0},
       {"range", 0, 3, 0},
       {"keepLight", 0, 1, 1}}}},
    {Op::Posterize, Group::Tone, "Posterize", 1, {{{"steps", 2, 64, 6}}}},
    {Op::Invert, Group::Tone, "Invert", 0, {{}}},
    {Op::Threshold, Group::Tone, "Threshold", 1, {{{"threshold", 0, 255, 128}}}},
    {Op::Gradient, Group::Tone, "Gradient", 1, {{{"reverse", 0, 1, 0}}}},
    {Op::Match,
     Group::Tone,
     "Match",
     4,
     {{{"targetR", 0, 255, 170}, {"targetG", 0, 255, 151}, {"targetB", 0, 255, 135}, {"variation", 0, 200, 100}}}},
    {Op::Grayscale, Group::Tone, "Grayscale", 3, {{{"red", 0, 100, 21}, {"green", 0, 100, 72}, {"blue", 0, 100, 7}}}},
    {Op::Sepia, Group::Tone, "Sepia", 0, {{}}},
    {Op::Blur, Group::Blur, "Blur", 0, {{}}},
    {Op::SoftBlur, Group::Blur, "SoftBlur", 0, {{}}},
    {Op::Gaussian, Group::Blur, "Gaussian", 1, {{{"radius", 0, 128, 4, 0.1f}}}},
    {Op::Box, Group::Blur, "Box", 1, {{{"radius", 0, 128, 3}}}},
    {Op::Lens,
     Group::Blur,
     "Lens",
     6,
     {{{"radius", 0, 64, 6},
       {"highlights", 0, 100, 20},
       {"blades", 3, 12, 6},
       {"angle", -180, 180, 0},
       {"roundness", 0, 100, 50},
       {"samples", 5, 63, 9}}}},
    {Op::Motion,
     Group::Blur,
     "Motion",
     4,
     {{{"distance", 0, 200, 12}, {"angle", -180, 180, 0}, {"offset", -100, 100, 0}, {"samples", 5, 63, 9}}}},
    {Op::Radial,
     Group::Blur,
     "Radial",
     4,
     {{{"amount", -100, 100, 14}, {"x", 0, 100, 50}, {"y", 0, 100, 50}, {"samples", 5, 63, 9}}}},
    {Op::Spin,
     Group::Blur,
     "Spin",
     4,
     {{{"angle", -90, 90, 6, 0.1f}, {"x", 0, 100, 50}, {"y", 0, 100, 50}, {"samples", 5, 63, 9}}}},
    {Op::Smooth, Group::Blur, "Smooth", 1, {{{"threshold", 0, 255, 48}}}},
    {Op::Sharpen, Group::Detail, "Sharpen", 0, {{}}},
    {Op::SharpMore, Group::Detail, "SharpMore", 0, {{}}},
    {Op::Unsharp,
     Group::Detail,
     "Unsharp",
     3,
     {{{"radius", 0, 64, 3, 0.1f}, {"amount", 0, 400, 100}, {"threshold", 0, 255, 3}}}},
    {Op::HighPass, Group::Detail, "HighPass", 1, {{{"radius", 0, 64, 4, 0.1f}}}},
    {Op::Dust, Group::Detail, "Dust", 3, {{{"radius", 1, 12, 1}, {"threshold", 0, 255, 100}, {"lightDust", 0, 1, 0}}}},
    {Op::LineWidth, Group::Detail, "LineWidth", 1, {{{"radius", -32, 32, 1}}}},
    {Op::Median, Group::Detail, "Median", 1, {{{"radius", 1, 3, 1}}}},
    {Op::Jpeg, Group::Detail, "Jpeg", 1, {{{"threshold", 1, 96, 16}}}},
    {Op::Edge, Group::Detail, "Edge", 1, {{{"amount", 0, 400, 100}}}},
    {Op::Emboss, Group::Detail, "Emboss", 2, {{{"angle", -180, 180, 135}, {"amount", 0, 400, 100}}}},
    {Op::Mosaic, Group::Art, "Mosaic", 1, {{{"size", 1, 256, 12}}}},
    {Op::Crystal, Group::Art, "Crystal", 2, {{{"size", 2, 128, 14}, {"seed", 0, 999, 3}}}},
    {Op::Noise, Group::Art, "Noise", 3, {{{"amount", 0, 100, 12}, {"monochrome", 0, 1, 1}, {"seed", 0, 999, 3}}}},
    {Op::Perlin,
     Group::Art,
     "Perlin",
     4,
     {{{"size", 2, 1024, 128}, {"octaves", 1, 8, 4}, {"persistence", 0, 100, 50}, {"seed", 0, 999, 3}}}},
    {Op::Aberration,
     Group::Art,
     "Aberration",
     3,
     {{{"distance", 0, 64, 4}, {"angle", -180, 180, 0}, {"radial", 0, 1, 0}}}},
    {Op::Normal, Group::Art, "Normal", 2, {{{"amount", 1, 500, 100}, {"flip", 0, 1, 0}}}},
    {Op::Pencil, Group::Art, "Pencil", 3, {{{"amount", 0, 400, 130}, {"texture", 0, 100, 16}, {"colored", 0, 1, 0}}}},
    {Op::Artistic,
     Group::Art,
     "Artistic",
     3,
     {{{"steps", 2, 32, 8}, {"outline", 0, 200, 85}, {"saturation", -100, 100, 16}}}},
    {Op::Film, Group::Art, "Film", 3, {{{"fade", 0, 100, 25}, {"grain", 0, 100, 8}, {"vignette", 0, 100, 42}}}},
    {Op::Pinch,
     Group::Distort,
     "Pinch",
     4,
     {{{"amount", -95, 150, 30}, {"radius", 1, 150, 70}, {"x", 0, 100, 50}, {"y", 0, 100, 50}}}},
    {Op::Ripple,
     Group::Distort,
     "Ripple",
     5,
     {{{"amplitude", -100, 100, 6},
       {"wavelength", 1, 512, 38},
       {"x", 0, 100, 50},
       {"y", 0, 100, 50},
       {"phase", -180, 180, 0}}}},
    {Op::Surface, Group::Distort, "Surface", 2, {{{"horizontal", -100, 100, 22}, {"vertical", -100, 100, 0}}}},
    {Op::Panorama,
     Group::Distort,
     "Panorama",
     3,
     {{{"angle", 10, 165, 90}, {"pan", -180, 180, 0}, {"tilt", -85, 85, 0}}}},
    {Op::Geometric,
     Group::Distort,
     "Geometric",
     3,
     {{{"amount", -100, 100, 20}, {"x", 0, 100, 50}, {"y", 0, 100, 50}}}},
    {Op::Polar, Group::Distort, "Polar", 2, {{{"reverse", 0, 1, 0}, {"angle", -180, 180, 0}}}},
    {Op::Zigzag,
     Group::Distort,
     "Zigzag",
     3,
     {{{"amount", -100, 100, 8}, {"waves", 1, 48, 6}, {"radius", 1, 150, 85}}}},
    {Op::Wave,
     Group::Distort,
     "Wave",
     4,
     {{{"amplitude", -100, 100, 6}, {"wavelength", 1, 512, 48}, {"phase", -180, 180, 0}, {"angle", -180, 180, 0}}}},
    {Op::Twirl,
     Group::Distort,
     "Twirl",
     4,
     {{{"angle", -720, 720, 90}, {"radius", 1, 150, 75}, {"x", 0, 100, 50}, {"y", 0, 100, 50}}}},
    {Op::Fisheye,
     Group::Distort,
     "Fisheye",
     4,
     {{{"amount", -95, 100, 42}, {"radius", 1, 150, 95}, {"x", 0, 100, 50}, {"y", 0, 100, 50}}}},
    {Op::Border,
     Group::Layer,
     "Border",
     5,
     {{{"width", .25, 64, 3, .25f},
       {"red", 0, 255, 255},
       {"green", 0, 255, 255},
       {"blue", 0, 255, 255},
       {"antialias", 0, 1, 1}}}},
    {Op::Tone,
     Group::Layer,
     "Tone",
     5,
     {{{"frequency", 1, 240, 60},
       {"density", 0, 100, 50},
       {"angle", 0, 179, 45},
       {"shape", 0, 3, 0},
       {"densityMode", 0, 2, 1}}}},
    {Op::Extract,
     Group::Layer,
     "Extract",
     6,
     {{{"width", 1, 10, 1},
       {"threshold", 0, 255, 22},
       {"amount", 0, 400, 150},
       {"blackFill", 0, 255, 0},
       {"antialias", 0, 1, 1},
       {"directions", 0, 15, 15}}}},
    {Op::Texture,
     Group::Layer,
     "Texture",
     3,
     {{{"amount", 0, 1000, 30}, {"middle", 0, 255, 128}, {"reverse", 0, 1, 0}}}},
    {Op::Watercolor,
     Group::Layer,
     "Watercolor",
     4,
     {{{"width", 1, 32, 5}, {"darken", 0, 100, 50}, {"amount", 0, 100, 50}, {"soft", 0, 100, 25}}}},
    {Op::LayerColor,
     Group::Layer,
     "LayerColor",
     6,
     {{{"red", 0, 255, 66},
       {"green", 0, 255, 134},
       {"blue", 0, 255, 212},
       {"paperR", 0, 255, 255},
       {"paperG", 0, 255, 255},
       {"paperB", 0, 255, 255}}}},
};
void require(bool valid) {
    if (!valid)
        throw std::invalid_argument("fx.invalid");
}
std::string operation(std::string_view key) {
    return "star.fx." + std::string(key);
}
ps::WorkflowDocument workflow(const Stack& stack, std::uint64_t binding) {
    validate(stack);
    require(binding && binding <= INT64_MAX);
    ps::WorkflowDocument graph;
    auto& source = graph.nodes.emplace_back();
    source.id = 1;
    source.operation = "star.storage.rgba8";
    source.parameters = {{"binding", std::int64_t(binding)}, {"backdrop", stack.adjustment}};
    for (auto& fx : stack.nodes) {
        auto& node = graph.nodes.emplace_back();
        node.id = graph.nodes.size();
        node.operation = operation(describe(fx.op).key);
        node.inputs.emplace_back(ps::WorkflowNodeOutput{node.id - 1});
        auto& fields = node.parameters;
        fields["enabled"] = fx.enabled;
        fields["opacity"] = double(fx.opacity);
        const auto& def = describe(fx.op);
        for (unsigned i = 0; i < def.count; ++i)
            fields[std::string(def.fields[i].label)] = double(fx.p[i]);
        for (std::size_t i = 0; i < fx.stops.size(); ++i) {
            auto key = "stop." + std::to_string(i);
            fields[key + ".at"] = double(fx.stops[i].position);
            fields[key + ".rgb"] = std::int64_t(fx.stops[i].color);
        }
    }
    graph.outputs.push_back({"image", graph.nodes.back().id});
    return graph;
}
Stack lower(const ps::WorkflowDocument& doc, std::uint64_t binding) {
    require(doc.schema_version == 7 && doc.inputs.empty() && !doc.nodes.empty() && doc.nodes.size() <= max_nodes + 1 &&
            doc.outputs.size() == 1 && doc.outputs[0].name == "image" && doc.outputs[0].port == "value" &&
            doc.outputs[0].node_id == doc.nodes.size());
    const auto& source = doc.nodes[0];
    require(source.id == 1 && source.inputs.empty() && source.operation == "star.storage.rgba8" &&
            source.parameters.size() == 2 && binding && binding <= INT64_MAX &&
            std::get<std::int64_t>(source.parameters.at("binding")) == std::int64_t(binding));
    Stack stack;
    stack.adjustment = std::get<bool>(source.parameters.at("backdrop"));
    for (std::size_t i = 1; i < doc.nodes.size(); ++i) {
        const auto& n = doc.nodes[i];
        require(n.id == i + 1 && n.inputs.size() == 1);
        const auto& link = std::get<ps::WorkflowNodeOutput>(n.inputs[0]);
        require(link.source_node == i && link.source_port == "value");
        auto def =
            std::ranges::find_if(definitions, [&](const Definition& d) { return operation(d.key) == n.operation; });
        require(def != std::end(definitions));
        auto& node = stack.nodes.emplace_back();
        node.op = def->op;
        auto& fields = n.parameters;
        node.enabled = std::get<bool>(fields.at("enabled"));
        node.opacity = float(std::get<double>(fields.at("opacity")));
        for (unsigned j = 0; j < def->count; ++j)
            node.p[j] = float(std::get<double>(fields.at(std::string(def->fields[j].label))));
        require(fields.size() >= def->count + 2);
        const auto stops = fields.size() - def->count - 2;
        require(stops % 2 == 0 && stops <= 128);
        for (std::size_t j = 0; j < stops / 2; ++j) {
            const auto name = "stop." + std::to_string(j);
            const auto rgb = std::get<std::int64_t>(fields.at(name + ".rgb"));
            require(rgb >= 0 && rgb <= 0xffffff);
            node.stops.push_back({float(std::get<double>(fields.at(name + ".at"))), std::uint32_t(rgb)});
        }
    }
    validate(stack);
    return stack;
}
}  // namespace
std::span<const Definition> catalog() noexcept {
    return definitions;
}
const Definition& describe(Op op) {
    auto i = unsigned(op) - 1;
    require(i < std::size(definitions) && definitions[i].op == op);
    return definitions[i];
}
bool Stack::active() const noexcept {
    return std::ranges::any_of(nodes, [](const Node& n) { return n.enabled && n.opacity > 0; });
}
bool Stack::texture() const noexcept {
    return std::ranges::any_of(nodes, [](const Node& n) { return n.enabled && n.opacity > 0 && n.op == Op::Texture; });
}
Node make(Op op) {
    auto& def = describe(op);
    Node n;
    n.op = op;
    for (unsigned j = 0; j < def.count; ++j)
        n.p[j] = def.fields[j].initial;
    if (op == Op::Curve)
        n.stops = {{0, 0}, {1, 0xffffff}};
    if (op == Op::Gradient)
        n.stops = {{0, 0x1c2350}, {.52f, 0xd47468}, {1, 0xfff4cf}};
    return n;
}
void validate(const Stack& s) {
    require(s.nodes.size() <= max_nodes);
    for (auto& n : s.nodes) {
        auto& d = describe(n.op);
        if (n.mask)
            require(n.mask->depth == 8 && n.mask->color_order == 0 && n.mask->width > 0 && n.mask->height > 0);
        if (n.mask_source) {
            auto& m = *n.mask_source;
            require(n.mask && m.kind <= MaskSource::Kind::Drawing && m.channel <= MaskSource::Channel::Blue &&
                    m.bank >= -1 && m.bank <= 1 &&
                    (m.kind == MaskSource::Kind::Drawing ? !m.id && !m.drawing.empty()
                                                         : m.id && !m.track.size() && m.drawing.empty()));
        }
        require(n.opacity >= 0 && n.opacity <= 1);
        for (unsigned i = 0; i < 8; ++i)
            require(i >= d.count ? n.p[i] == 0 : n.p[i] >= d.fields[i].low && n.p[i] <= d.fields[i].high);
        if (n.op == Op::Levels)
            require(n.p[1] > n.p[0]);
        if (n.op == Op::Curve || n.op == Op::Gradient) {
            require(n.stops.size() >= 2 && n.stops.size() <= 64);
            float last = -1;
            for (auto& p : n.stops) {
                require(p.position >= 0 && p.position <= 1 && p.position > last && p.color <= 0xffffff);
                last = p.position;
            }
        } else
            require(n.stops.empty());
    }
}
void change(Node& n, unsigned field, float value) {
    const auto& def = describe(n.op);
    require(field < def.count && std::isfinite(value));
    const auto& f = def.fields[field];
    n.p[field] = std::clamp(std::round(value / f.step) * f.step, f.low, f.high);
    if (n.op == Op::Levels) {
        if (field == 0)
            n.p[0] = std::min(n.p[0], n.p[1] - 1.f);
        if (field == 1)
            n.p[1] = std::max(n.p[1], n.p[0] + 1.f);
    }
}
std::size_t Grid::count() const {
    require(width > 0 && height > 0 && width <= 131072 && height <= 131072 &&
            std::uint64_t(width) * height <= std::min<std::uint64_t>(UINT32_MAX / 4, SIZE_MAX / sizeof(Word)) &&
            scale > 0 && scale <= 1024 && std::isfinite(scale) && dpi > 0 && dpi <= 1000000 && std::isfinite(dpi));
    return std::size_t(width) * height;
}
Bytes encode_graph(const Stack& stack, std::uint64_t binding) {
    auto doc = workflow(stack, binding);
    Writer w(Endian::Little);
    w.raw(ascii("PDAG"));
    w.u32(doc.schema_version);
    w.u32(unsigned(doc.nodes.size()));
    for (auto& node : doc.nodes) {
        w.u64(node.id);
        w.string(node.operation);
        w.u64(node.inputs.empty() ? 0 : std::get<ps::WorkflowNodeOutput>(node.inputs.front()).source_node);
        w.u32(unsigned(node.parameters.size()));
        for (auto& [key, value] : node.parameters) {
            w.string(key);
            if (auto* i = std::get_if<std::int64_t>(&value)) {
                w.u8(0);
                w.u64(std::bit_cast<std::uint64_t>(*i));
            } else if (auto* f = std::get_if<double>(&value)) {
                w.u8(1);
                w.f64(*f);
            } else {
                w.u8(2);
                w.u8(std::get<bool>(value));
            }
        }
    }
    w.u64(doc.outputs.front().node_id);
    // Host-owned coverage is a graph resource, not an operator parameter
    // or executable code. Retain hidden, inverted and linked masks as well.
    if (std::ranges::any_of(stack.nodes, [](const Node& n) { return bool(n.mask); })) {
        w.raw(ascii("MSK1"));
        for (unsigned i = 0; i < stack.nodes.size(); ++i) {
            const auto& n = stack.nodes[i];
            if (!n.mask)
                continue;
            w.u32(i);
            w.u8(unsigned(n.mask_enabled) | unsigned(n.mask_inverted) << 1 | unsigned(n.mask_source.has_value()) << 2);
            if (n.mask_source) {
                const auto& m = *n.mask_source;
                w.u8(unsigned(m.kind));
                w.u8(unsigned(m.channel));
                w.u8(unsigned(m.bank + 1));
                w.u64(m.id);
                w.string(m.track);
                w.string(m.drawing);
            }
            w.section(storage_detail::encode_live_offscreen(*n.mask));
        }
    }
    require(w.data.size() <= 128 * 1024 * 1024);
    return std::move(w.data);
}
Stack decode_graph(std::span<const std::uint8_t> bytes, std::uint64_t binding) try {
    require(bytes.size() <= 128 * 1024 * 1024);
    Reader r(bytes, Endian::Little);
    require(r.bytes(4) == ascii("PDAG"));
    ps::WorkflowDocument doc;
    doc.schema_version = r.u32();
    auto text = [&] {
        auto name = r.string();
        require(!name.empty() && name.size() <= 128);
        return std::string(name.begin(), name.end());
    };
    const auto count = r.u32();
    require(count && count <= max_nodes + 1);
    for (unsigned i = 0; i < count; ++i) {
        auto& node = doc.nodes.emplace_back();
        node.id = r.u64();
        node.operation = text();
        if (auto source = r.u64())
            node.inputs.emplace_back(ps::WorkflowNodeOutput{source});
        auto size = r.u32();
        require(size <= 138);
        for (unsigned j = 0; j < size; ++j) {
            auto [it, fresh] = node.parameters.try_emplace(text());
            require(fresh);
            switch (r.u8()) {
            case 0:
                it->second = std::bit_cast<std::int64_t>(r.u64());
                break;
            case 1:
                it->second = r.f64();
                break;
            case 2: {
                auto v = r.u8();
                require(v <= 1);
                it->second = bool(v);
                break;
            }
            default:
                require(false);
            }
        }
    }
    doc.outputs.push_back({"image", r.u64()});
    auto stack = lower(doc, binding);
    if (r.remaining()) {
        require(r.bytes(4) == ascii("MSK1") && r.remaining());
        unsigned first = 0;
        auto name = [&] {
            auto b = r.string();
            return std::string(b.begin(), b.end());
        };
        while (r.remaining()) {
            const auto ordinal = r.u32();
            require(ordinal >= first && ordinal < stack.nodes.size());
            first = ordinal + 1;
            auto& n = stack.nodes[ordinal];
            auto flags = r.u8();
            require(flags < 8);
            n.mask_enabled = flags & 1;
            n.mask_inverted = flags & 2;
            if (flags & 4) {
                auto& m = n.mask_source.emplace();
                m.kind = MaskSource::Kind(r.u8());
                m.channel = MaskSource::Channel(r.u8());
                auto bank = r.u8();
                require(bank <= 2);
                m.bank = std::int8_t(int(bank) - 1);
                m.id = r.u64();
                m.track = name();
                m.drawing = name();
            }
            auto blob = r.take(r.u32());
            Reader section(blob);
            n.mask = std::make_shared<const Raster>(decode_offscreen(section));
            require(!section.remaining());
        }
    }
    validate(stack);
    return stack;
} catch (const std::bad_variant_access&) {
    throw std::invalid_argument("fx.invalid");
} catch (const std::out_of_range&) {
    throw std::invalid_argument("fx.invalid");
}

struct Host::State {
    struct Buffer {
        std::size_t size{};
        std::shared_ptr<std::uint8_t> pixels;
        std::span<Word> writable(std::size_t count) {
            if (size < count) {
                pixels = canvas::allocate_plane_bytes(count * sizeof(Word));
                size = count;
            }
            return {reinterpret_cast<Word*>(pixels.get()), count};
        }
    };
    std::array<Buffer, 3> scratch;
    std::array<Buffer, 2> cache;
    std::unique_ptr<ps::GraphContext> graph;
    Grid grid{};
    Stack stack;
    std::uint64_t revision{};
    std::size_t reusable{}, hits{};
    unsigned next{};
};
Host::Host() : state_(std::make_unique<State>()) {
}
Host::~Host() = default;
void Host::clear() {
    state_ = std::make_unique<State>();
}
std::size_t Host::bytes() const {
    std::size_t amount = 0;
    for (auto& buf : state_->cache)
        amount += buf.size;
    for (auto& buf : state_->scratch)
        amount += buf.size;
    return amount * sizeof(Word);
}
std::size_t Host::reused() const {
    return state_->hits;
}
void Host::run(Grid g, const Stack& stack, std::span<const Word> input, std::span<Word> out, std::uint64_t revision,
               std::stop_token stop) {
    auto& s = *state_;
    const auto count = g.count();
    require(input.size() == count && out.size() == count);
    validate(stack);
    if (stop.stop_requested())
        throw std::runtime_error("fx.cancelled");
    std::size_t same = 0;
    if (revision && revision == s.revision && g == s.grid && s.stack.adjustment == stack.adjustment)
        while (same < std::min(stack.nodes.size(), s.stack.nodes.size()) && s.stack.nodes[same] == stack.nodes[same])
            ++same;
    if (!s.graph)
        s.graph = std::make_unique<ps::GraphContext>(workflow(stack, 1));
    else if (stack != s.stack)
        s.graph->replace(workflow(stack, 1));
    auto snapshot = s.graph->snapshot();
    auto requested = lower(snapshot.document(), 1);
    require(requested.nodes.size() == stack.nodes.size());
    for (std::size_t i = 0; i < stack.nodes.size(); ++i) {
        const auto& src = stack.nodes[i];
        auto& n = requested.nodes[i];
        n.mask = src.mask;
        n.mask_source = src.mask_source;
        n.mask_enabled = src.mask_enabled;
        n.mask_inverted = src.mask_inverted;
    }
    s.hits = 0;
    if (s.reusable && s.reusable <= same) {
        input = s.cache[s.next].writable(count);
        s.hits = s.reusable;
    }
    const bool cacheable = revision && count <= 24u * 1024 * 1024;
    const auto checkpoint = cacheable && requested.nodes.size() > 1 ? requested.nodes.size() - 1 : 0;
    bool checkpoint_saved = false;
    const auto start = s.hits;
    s.revision = 0;
    s.reusable = 0;
    s.stack = std::move(requested);
    s.grid = g;
    for (std::size_t i = start; i < s.stack.nodes.size(); ++i) {
        if (stop.stop_requested())
            throw std::runtime_error("fx.cancelled");
        const auto& node = s.stack.nodes[i];
        if (node.enabled && node.opacity > 0) {
            const auto plan = prepare(g, Stack{{node}, false}, input);
            std::array<std::span<const Word>, 4> slots{};
            slots[0] = input;
            for (const auto& step : plan.steps) {
                auto a = slots[step.input], b = slots[step.base];
                auto use = std::ranges::find_if(s.scratch, [&](auto& buf) {
                    auto data = reinterpret_cast<Word*>(buf.pixels.get());
                    return !data || (data != a.data() && data != b.data() && data != input.data());
                });
                const bool direct = &step == &plan.steps.back() && i + 1 == s.stack.nodes.size() &&
                                    out.data() != a.data() && out.data() != b.data() && out.data() != input.data();
                if (!direct && use == s.scratch.end())
                    throw std::logic_error("fx.storage");
                std::span<Word> dst = direct ? out : use->writable(count);
                run_pass(step, g, a, b, dst, stop);
                if (&step == &plan.steps.back() && node.mask && node.mask_enabled) {
                    canvas::parallel_tiles(g.height, count >= 32768, stop, [&](std::size_t y) {
                        for (int x = 0; x < g.width; ++x) {
                            auto at = y * g.width + x;
                            auto cover = unsigned(node.mask->pixel(x, int(y)).a) / 257;
                            if (node.mask_inverted)
                                cover = 255 - cover;
                            if (!cover)
                                dst[at] = input[at];
                            else if (cover != 255) {
                                Word v = 0;
                                for (unsigned shift = 0; shift < 32; shift += 8) {
                                    const auto base = (input[at] >> shift) & 255u;
                                    const auto result = (dst[at] >> shift) & 255u;
                                    v |= ((base * (255 - cover) + result * cover + 127) / 255) << shift;
                                }
                                dst[at] = v;
                            }
                        }
                    });
                }
                slots.at(step.output) = dst;
            }
            if (!plan.steps.empty())
                input = slots.at(plan.steps.back().output);
        }
        if (checkpoint && i + 1 == checkpoint) {
            auto dst = s.cache[1 - s.next].writable(count);
            std::ranges::copy(input, dst.begin());
            checkpoint_saved = true;
        }
    }
    if (!snapshot.current() || stop.stop_requested())
        throw std::runtime_error("fx.cancelled");
    if (input.data() != out.data())
        std::ranges::copy(input, out.begin());
    if (checkpoint_saved)
        s.next = 1 - s.next;
    s.reusable = checkpoint_saved || start == checkpoint ? checkpoint : 0;
    s.revision = revision;
}
}  // namespace retas::fx
