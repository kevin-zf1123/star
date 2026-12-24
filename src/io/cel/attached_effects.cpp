#include "attached_effects.hpp"
#include "layer_style.hpp"
#include <algorithm>
#include <limits>
#include <zlib.h>

namespace retas::fx {
namespace {
constexpr std::string_view magic = "STARFX01";
constexpr std::size_t limit = 256 * 1024 * 1024;
void require(bool valid) {
    if (!valid)
        throw std::invalid_argument("fx.invalid");
}
}  // namespace
bool attached(const DocumentData& d) noexcept {
    return std::ranges::any_of(d.groups, [](auto& g) { return !g.effects.nodes.empty(); }) ||
           std::ranges::any_of(d.layers, [](const auto& l) {
               const auto& effects = l.appearance.effects;
               return effects.adjustment || !effects.nodes.empty();
           });
}
bool visible(const DocumentData& d) noexcept {
    return std::ranges::any_of(d.groups, [](auto& g) { return g.visible && g.opacity && g.effects.active(); }) ||
           std::ranges::any_of(d.layers, [](const auto& l) {
               return l.common.flags[1] && l.appearance.visible() && l.appearance.effects.active();
           });
}
Bytes encode_layers(const DocumentData& d) {
    if (!attached(d))
        return {};
    Writer w;
    const bool folders = !d.groups.empty() || std::ranges::any_of(d.layers, [](auto& l) {
        return l.appearance.source_id || l.appearance.mask_source;
    });
    w.u32(folders ? 2 : 1);
    require(d.layers.size() <= INT32_MAX);
    w.u32(unsigned(d.layers.size()));
    if (folders) {
        // CEL has no native folder table. Bind the optional graphs to
        // exactly the same IDs as the editable drawing attachment.
        w.section(studio::encode_appearance(d));
        w.u32(unsigned(d.groups.size()));
        for (const auto& g : d.groups) {
            require(g.id && !g.effects.adjustment);
            w.u64(g.id);
            w.section(encode_graph(g.effects, g.id));
            require(w.data.size() <= limit);
        }
    }
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        const auto& layer = d.layers[i];
        const auto& stack = layer.appearance.effects;
        if (stack.nodes.empty() && !stack.adjustment)
            continue;
        w.u32(unsigned(i));
        w.u32(layer.family);
        w.section(encode_graph(stack, i + 1));
        require(w.data.size() <= limit);
    }
    return std::move(w.data);
}
void read_layers(DocumentData& d, std::span<const std::uint8_t> bytes) {
    require(bytes.size() <= limit);
    Reader r(bytes);
    auto version = r.u32();
    require((version == 1 || version == 2) && r.u32() == d.layers.size());
    if (version == 2) {
        auto look = r.section();
        if (d.groups.empty())
            studio::apply_appearance(d, look.take(look.remaining()));
        require(r.u32() == d.groups.size());
        for (auto& group : d.groups) {
            require(r.u64() == group.id);
            auto b = r.section();
            group.effects = decode_graph(b.take(b.remaining()), group.id);
            require(!group.effects.adjustment);
        }
    }
    std::size_t first = 0;
    while (r.remaining()) {
        const auto row = r.u32();
        require(row >= first && row < d.layers.size() && r.u32() == d.layers[row].family);
        auto graph = r.section();
        d.layers[row].appearance.effects = decode_graph(graph.take(graph.remaining()), row + 1);
        first = row + 1;
    }
}
void write_trailer(Writer& w, const DocumentData& d) {
    auto bytes = encode_layers(d);
    if (bytes.empty())
        return;
    w.raw(bytes);
    w.u32(unsigned(crc32(0, bytes.data(), unsigned(bytes.size()))));
    w.u32(unsigned(bytes.size()));
    w.raw(ascii(magic));
}
void read_trailer(DocumentData& d) {
    const auto size = d.trailing.size();
    if (size < 16 || !std::ranges::equal(std::span(d.trailing).last(8), magic))
        return;
    Reader r(std::span<const std::uint8_t>(d.trailing).last(16));
    const auto crc = r.u32(), length = r.u32();
    require(length <= limit && size - 16 >= length);
    const auto start = size - 16 - length;
    auto bytes = std::span<const std::uint8_t>(d.trailing).subspan(start, length);
    require(crc == crc32(0, bytes.data(), length));
    read_layers(d, bytes);
    d.trailing.resize(start);
}
}  // namespace retas::fx
