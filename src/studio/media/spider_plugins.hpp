#pragma once
#include "spider_blocks.hpp"
#include <algorithm>
#include <set>

namespace retas::studio::media::spider {
constexpr Key object_table = 0x5354415253444b32ull;
constexpr uint32_t object_magic = fourcc("OBJ2");
constexpr size_t object_table_limit = 128u * 1024 * 1024;

// The reserved XTRA payload is a versioned, length-delimited table. An older
// editor retains unknown application records as opaque bytes. The current
// owner regenerates ordinals from the frozen layer order on every save.
inline void check_object(const ProviderObject& obj) {
    auto id = [](std::string_view s) {
        return !s.empty() && s.size() <= 128 &&
               s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == s.npos;
    };
    auto split = obj.owner.find(':');
    expect((obj.owner.starts_with("plugin:") || obj.owner.starts_with("client:")) &&
           id(std::string_view(obj.owner).substr(split + 1)) && id(obj.id) && id(obj.type) && obj.schema &&
           obj.width > 0 && obj.height > 0 && obj.source.size() <= 16777216 &&
           uint64_t(obj.width) * obj.height * 4 == obj.source.size() && obj.value.size() <= 262144);
}
inline bool valid_object_table(const DocumentData& data) {
    size_t size = 12;
    std::set<std::pair<std::string, std::string>> ids;
    for (const auto& l : data.layers) {
        if (!l.provider_object)
            continue;
        const auto& obj = *l.provider_object;
        check_object(obj);
        size += 30 + obj.owner.size() + obj.id.size() + obj.type.size() + obj.source.size() + obj.value.size();
        if (size > object_table_limit || !ids.emplace(obj.owner, obj.id).second)
            return false;
    }
    return true;
}
inline Bytes object_bytes(const DocumentData& data) {
    auto count = std::ranges::count_if(data.layers, [](const auto& l) { return bool(l.provider_object); });
    if (!count)
        return {};
    Writer w(Endian::Little);
    w.u32(object_magic);
    w.u32(1);
    w.u32(uint32_t(count));
    expect(valid_object_table(data));
    for (size_t i = 0; i < data.layers.size(); i++) {
        const auto& bound = data.layers[i].provider_object;
        if (!bound)
            continue;
        const auto& obj = *bound;
        w.u32(uint32_t(i));
        w.string(obj.owner);
        w.string(obj.id);
        w.string(obj.type);
        w.u32(obj.schema);
        w.i32(obj.width);
        w.i32(obj.height);
        w.section(ascii(obj.value));
        w.section(obj.source);
    }
    return std::move(w.data);
}
inline bool supported_objects(const Bytes& bytes) {
    if (bytes.size() < 12)
        return false;
    Reader r(bytes, Endian::Little);
    return r.u32() == object_magic && r.u32() == 1;
}
inline void restore_objects(DocumentData& data, const Bytes& bytes) {
    expect(supported_objects(bytes) && bytes.size() <= object_table_limit);
    Reader r(bytes, Endian::Little);
    r.take(8);
    const auto n = r.u32();
    expect(n && n <= data.layers.size());
    std::set<std::pair<std::string, std::string>> ids;
    const auto get_string = [&] {
        auto s = r.string();
        return std::string(s.begin(), s.end());
    };
    for (uint32_t i = 0; i < n; i++) {
        auto ordinal = r.u32();
        expect(ordinal < data.layers.size() && !data.layers[ordinal].provider_object);
        auto obj = std::make_shared<ProviderObject>();
        obj->owner = get_string();
        obj->id = get_string();
        obj->type = get_string();
        obj->schema = r.u32();
        obj->width = r.i32();
        obj->height = r.i32();
        auto value = r.section();
        expect(value.remaining() <= 262144);
        auto raw = value.take(value.remaining());
        obj->value.assign(raw.begin(), raw.end());
        auto pixels = r.section();
        expect(pixels.remaining() <= 16777216);
        obj->source = pixels.rest();
        check_object(*obj);
        expect(ids.emplace(obj->owner, obj->id).second);
        data.layers[ordinal].provider_object = std::move(obj);
    }
    expect(!r.remaining());
}
}  // namespace retas::studio::media::spider
