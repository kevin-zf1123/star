#pragma once
#include "psd_preview.hpp"
#include "../../io/cel/attached_effects.hpp"
#include <algorithm>
#include <zlib.h>

namespace retas::studio::media::psd_fx {
// Photoshop image resources 4000..4999 are plug-in data. Match the name
// and signature as well as the ID to leave other publishers' records alone.
using View = std::span<const std::uint8_t>;
constexpr unsigned id = 0x1212;
constexpr std::string_view name = "STAR Effects";
constexpr std::string_view signature = "STARFX01";
inline unsigned checksum(View data) {
    return unsigned(crc32_z(0, data.data(), data.size()));
}
inline bool ours(unsigned type, View label, View payload) {
    return type == id && std::ranges::equal(label, name) && payload.size() >= signature.size() &&
           std::ranges::equal(payload.first(signature.size()), signature);
}
inline void write(Writer& resources, const DocumentData& doc, View native) {
    if (!fx::attached(doc))
        return;
    Writer record;
    record.raw(ascii(signature));
    record.u32(checksum(native));
    record.u32(doc.base.width());
    record.u32(doc.base.height());
    record.u32(unsigned(doc.layers.size()));
    // PSD supplies a display name even when an internal layer is unnamed.
    // Preserve the original names that bind STAR's appearance data.
    for (auto& l : doc.layers)
        record.string(l.common.name);
    record.section(fx::encode_layers(doc));
    record.u32(checksum(record.data));
    resources.raw(ascii("8BIM"));
    resources.u16(id);
    resources.u8(std::uint8_t(name.size()));
    resources.raw(ascii(name));
    if (!(name.size() % 2))
        resources.u8(0);
    resources.section(record.data);
    if (record.data.size() % 2)
        resources.u8(0);
}
struct Binding {
    View data, native;
};
inline Binding find(View bytes) {
    Reader file(bytes);
    file.take(4);
    const auto version = file.u16();
    file.take(20);
    file.section();
    auto resources = file.section();
    while (resources.remaining()) {
        auto marker = resources.u32();
        const auto type = resources.u16();
        auto label = resources.take(resources.u8());
        if (!(label.size() % 2))
            resources.u8();
        auto payload = resources.take(resources.u32());
        if (payload.size() % 2)
            resources.u8();
        if (marker == 0x3842494d && ours(type, label, payload)) {
            const auto count = version == 2 ? file.u64() : file.u32();
            if (count > file.remaining())
                throw FormatError(file.offset(), "Invalid PSD layer section");
            return {payload, file.take(std::size_t(count))};
        }
    }
    return {};
}
inline void restore(View bytes, DocumentData& doc, bool& simplified) {
    auto [data, native] = find(bytes);
    if (data.empty())
        return;
    Reader r(data);
    r.take(signature.size());
    // A detached resource can survive a reorder by an external editor.
    // An unverified layer order must not redirect a mask or an adjustment.
    if (r.u32() != checksum(native) || r.u32() != unsigned(doc.base.width()) ||
        r.u32() != unsigned(doc.base.height()) || r.u32() != doc.layers.size()) {
        simplified = true;
        return;
    }
    auto next = doc;
    for (auto& l : next.layers)
        l.common.name = r.string();
    auto graph = r.section();
    if (r.remaining() != 4 || r.u32() != checksum(data.first(data.size() - 4)))
        throw FormatError(r.offset(), "Invalid STAR image resource");
    next.groups.clear();
    fx::read_layers(next, graph.take(graph.remaining()));
    for (std::size_t i = 0; i < next.layers.size(); ++i)
        next.layers[i].common.name = doc.layers[i].common.name;
    doc = std::move(next);
}
}  // namespace retas::studio::media::psd_fx
