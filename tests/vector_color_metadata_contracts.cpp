#include "vector_load_expectations.hpp"
#include "retas/vector_color_metadata.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <cstdlib>
#include <new>
#include <stdexcept>

namespace {

int checks{};
long fail_after = -1;

void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}

template <class Action>
void rejects_unchanged(retas::Bytes bytes, Action corrupt, const retas::ColorReplaceRules& rules, const char* message) {
    corrupt(bytes);
    const auto before = bytes;
    bool rejected = false;
    try {
        retas::replace_vector_color_metadata(bytes, rules);
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected && bytes == before, message);
}

std::uint64_t native(retas::Pixel color) {
    return (std::uint64_t(color.a) << 48) | (std::uint64_t(color.b) << 32) | (std::uint64_t(color.g) << 16) | color.r;
}

bool ends_with(const retas::Bytes& value, const retas::Bytes& suffix) {
    return value.size() >= suffix.size() && std::equal(suffix.rbegin(), suffix.rend(), value.rbegin());
}

retas::Bytes curve_payload(std::uint64_t color, retas::Bytes suffix = {}) {
    retas::Writer writer;
    writer.i32(1);
    writer.i32(7);
    writer.i32(-9);
    writer.u32(0x7fc12345);  // retained raw binary32 bits
    writer.u64(color);
    writer.i32(-1);
    writer.i32(2);
    writer.i32(30);
    writer.i32(40);
    writer.raw(suffix);
    return std::move(writer.data);
}

retas::Bytes face_payload(std::uint32_t flags, std::uint64_t value, retas::Bytes suffix = {}) {
    retas::Writer writer;
    writer.i32(4);
    writer.u32(flags);
    switch (flags & 0x0f) {
    case 1:
        writer.u64(value);
        break;
    case 2:
    case 4:
        writer.i32(static_cast<std::int32_t>(value));
        break;
    default:
        break;
    }
    writer.raw(suffix);
    return std::move(writer.data);
}

retas::Bytes pool(std::initializer_list<std::pair<std::int32_t, retas::Bytes>> records) {
    retas::Writer writer;
    for (const auto& [index, payload] : records) {
        writer.i32(index);
        writer.section(payload);
    }
    return std::move(writer.data);
}

retas::Bytes specific(retas::Bytes curves, retas::Bytes faces, std::int32_t curve_high_water = 0,
                      std::int32_t face_high_water = 0) {
    retas::Writer base_headers, face_headers;
    for (int index = 0; index < 6; ++index)
        base_headers.i32(index == 5 ? curve_high_water : -1);
    for (int index = 0; index < 6; ++index)
        face_headers.i32(index == 2 ? face_high_water : -1);
    base_headers.u32(0xbad0c0de);
    face_headers.u32(0xfacecafe);

    retas::Writer base_bodies, face_bodies;
    for (int index = 0; index < 6; ++index)
        base_bodies.section(index == 5 ? curves : retas::Bytes{});
    for (int index = 0; index < 6; ++index)
        face_bodies.section(index == 2 ? faces : retas::Bytes{});
    base_bodies.u32(0x11223344);
    face_bodies.u32(0x55667788);

    retas::Writer envelope;
    envelope.section(base_headers.data);
    envelope.section(face_headers.data);
    envelope.section(base_bodies.data);
    envelope.section(face_bodies.data);
    envelope.u32(0x90abcdef);

    retas::Writer result;
    result.section(envelope.data);
    result.u32(0x01020304);  // embedded border-plane bytes remain opaque here
    result.u32(0xa1b2c3d4);  // retained outer suffix
    return std::move(result.data);
}

retas::Bytes owner_specific(std::uint32_t family, const retas::Bytes& curves, const retas::Bytes& models = {}) {
    const bool face = family == 0x21200000u || family == 0x20800000u || family == 0x40002000u;
    const bool extension = family == 0x40004000u || family == 0x40002000u;
    retas::Writer base_header, face_header, extra_header, base_body, face_body, extra_records, extra_body;
    for (int i = 0; i < 6; ++i) {
        base_header.i32(i == 5 ? 4096 : i == 3 && !models.empty() ? 4096 : -1);
        face_header.i32(-1);
        base_body.section(i == 5 ? curves : i == 3 ? models : retas::Bytes{});
        face_body.section({});
    }
    base_header.raw(retas::Bytes{0x81});
    face_header.raw(retas::Bytes{0x82});
    extra_header.i32(-1);
    extra_header.raw(retas::Bytes{0x83});
    base_body.raw(retas::Bytes{0x84});
    face_body.raw(retas::Bytes{0x85});
    extra_body.section(extra_records.data);
    extra_body.raw(retas::Bytes{0x86});
    retas::Writer core;
    core.section(base_header.data);
    if (face)
        core.section(face_header.data);
    if (extension)
        core.section(extra_header.data);
    core.section(base_body.data);
    if (face)
        core.section(face_body.data);
    if (extension)
        core.section(extra_body.data);
    core.raw(retas::Bytes{0x87});
    if (!face)
        return core.data;
    retas::Writer border, border_specific, topology, outer;
    topology.i32(0);
    topology.i32(0);
    border_specific.section(topology.data);
    border_specific.i32(0);
    border_specific.raw(retas::Bytes{0x89});
    border.section(retas::Bytes{0x91, 0x92});  // opaque common body: framing-only fixture
    border.section(border_specific.data);
    border.raw(retas::Bytes{0x93});
    outer.section(core.data);
    outer.section(border.data);
    outer.raw(retas::Bytes{0x94});
    return outer.data;
}

retas::Bytes model_payload(std::int32_t parent) {
    retas::Writer record;
    record.i32(0);
    record.u32(0xaabbccdd);
    record.i32(parent);
    for (int i = 0; i < 14; ++i)
        record.i32(-1);
    record.raw(retas::Bytes{0xa1, 0xb2});
    return record.data;
}
retas::Bytes line_members(std::uint64_t color, std::initializer_list<std::pair<std::int32_t, std::int32_t>> members) {
    retas::Writer record;
    record.i32(int(members.size()));
    for (const auto& [index, selector] : members) {
        record.i32(index);
        record.i32(selector);
    }
    record.u32(0x7fc12345);
    record.u64(color);
    for (int i = 0; i < 4; ++i)
        record.i32(i * 7);
    record.raw(retas::Bytes{0x91, 0x82});
    return record.data;
}
retas::Plane line_plane(std::uint32_t family, std::initializer_list<std::int32_t> indices) {
    retas::Writer list;
    list.i32(int(indices.size()));
    for (auto index : indices)
        list.i32(index);
    list.raw(retas::Bytes{0x71});
    retas::Writer topology;
    topology.i32(0);
    topology.i32(0);
    topology.raw(retas::Bytes{0x72});
    retas::Writer payload;
    if (family == 0x21110001 || family == 0x21120001)
        payload.raw(list.data);
    else if (family == 0x40000002) {
        retas::Writer border, paint;
        border.section(topology.data);
        border.i32(0);
        border.raw(retas::Bytes{0x73});
        for (int i = 0; i < 3; ++i)
            paint.i32(0);
        paint.raw(retas::Bytes{0x74});
        payload.section(border.data);
        payload.section(list.data);
        payload.section(paint.data);
        payload.i32(0);
    } else {
        retas::Writer bundle;
        bundle.section(topology.data);
        bundle.section(list.data);
        bundle.raw(retas::Bytes{0x75});
        if (family == 0x40000001) {
            payload.section(bundle.data);
            payload.i32(0);
        } else
            payload.raw(bundle.data);
    }
    payload.raw(retas::Bytes{0x76});
    retas::Plane plane;
    plane.family = family;
    plane.common.color = 0x1234;
    plane.specific = payload.data;
    return plane;
}

struct TargetPools {
    retas::Bytes curves;
    retas::Bytes faces;
};

TargetPools target_pools(const retas::Bytes& bytes) {
    retas::Reader specific_reader(bytes);
    auto envelope = specific_reader.section();
    envelope.section();
    envelope.section();
    auto base = envelope.section();
    auto face = envelope.section();
    TargetPools result;
    for (int index = 0; index < 6; ++index) {
        auto child = base.section().rest();
        if (index == 5)
            result.curves = std::move(child);
    }
    for (int index = 0; index < 6; ++index) {
        auto child = face.section().rest();
        if (index == 2)
            result.faces = std::move(child);
    }
    return result;
}

retas::Bytes first_record(const retas::Bytes& bytes) {
    retas::Reader reader(bytes);
    reader.i32();
    return reader.section().rest();
}

std::uint64_t curve_color(const retas::Bytes& payload) {
    retas::Reader reader(payload);
    const auto count = reader.i32();
    reader.take(static_cast<std::size_t>(count) * 8);
    reader.u32();
    return reader.u64();
}

std::pair<std::uint32_t, std::uint64_t> face_color(const retas::Bytes& payload) {
    retas::Reader reader(payload);
    reader.i32();
    const auto flags = reader.u32();
    return {flags, reader.u64()};
}

}  // namespace

void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}

int main() {
    using namespace retas;
    try {
        const auto source = Pixel{0x1111, 0x2222, 0x3333, 0x4444};
        const auto destination = Pixel{0xaaaa, 0xbbbb, 0xcccc, 0x1234};
        const auto earlier = Pixel{0x0101, 0x0202, 0x0303, 0x0404};
        const ColorReplaceRules rules{{source, destination, 1}};

        auto none = specific(pool({{0, curve_payload(native(source))}}), pool({{0, face_payload(1, native(source))}}));
        const auto none_before = none;
        const auto no_match =
            replace_vector_color_metadata(none, ColorReplaceRules{{Pixel::rgba8(1, 2, 3), destination, 1}});
        check(!no_match.modified() && none == none_before, "no-match metadata rewrite must preserve every source byte");

        auto both = none_before;
        const auto both_before = both;
        const auto changed = replace_vector_color_metadata(both, rules);
        check(changed.line_colors_changed == 1 && changed.face_colors_changed == 1 && changed.records_changed() == 2,
              "line and face metadata changes are counted independently");
        auto targets = target_pools(both);
        check(curve_color(first_record(targets.curves)) == (native(destination) | 0xffff000000000000ull),
              "RVLCurve replacement forces the destination alpha word opaque");
        check(face_color(first_record(targets.faces)) ==
                  std::pair<std::uint32_t, std::uint64_t>{1, native(destination)},
              "RVFace solid replacement retains the destination alpha word");
        check(both.size() == both_before.size() && both[0] == both_before[0] &&
                  both[both.size() - 1] == both_before.back(),
              "fixed-size recolor retains outer framing and opaque tail bytes");

        auto precedence = specific(pool({{0, curve_payload(native(source), {0xde, 0xad})}}), {});
        const ColorReplaceRules duplicates{{source, earlier, 1}, {source, destination, 1}, {source, Pixel{}, 0}};
        const auto precedence_result = replace_vector_color_metadata(precedence, duplicates);
        targets = target_pools(precedence);
        const auto precedence_payload = first_record(targets.curves);
        check(precedence_result.line_colors_changed == 1 &&
                  curve_color(precedence_payload) == (native(earlier) | 0xffff000000000000ull) &&
                  ends_with(precedence_payload, Bytes{0xde, 0xad}),
              "earliest enabled normalized key wins and curve suffix survives");

        auto empty_face = specific({}, pool({{0, face_payload(0xa5a50001, 0x0000123456789abcull, {0x91, 0x92})}}));
        const ColorReplaceRules empty_rule{{Pixel{1, 2, 3, 0}, destination, 1}};
        const auto empty_result = replace_vector_color_metadata(empty_face, empty_rule);
        targets = target_pools(empty_face);
        auto empty_payload = first_record(targets.faces);
        check(empty_result.face_colors_changed == 1 &&
                  face_color(empty_payload) == std::pair<std::uint32_t, std::uint64_t>{1, native(destination)} &&
                  ends_with(empty_payload, Bytes{0x91, 0x92}),
              "alpha-zero face uses the normalized empty rule and canonical flags");

        auto zero_face = specific({}, pool({{0, face_payload(1, 0x0000111122223333ull)}}));
        const auto zero_result = replace_vector_color_metadata(zero_face, ColorReplaceRules{});
        targets = target_pools(zero_face);
        check(zero_result.face_colors_changed == 1 && face_color(first_record(targets.faces)).second == 0,
              "active no-color face canonicalizes to zero without an empty rule");

        auto odd_face = specific({}, pool({{0, face_payload(0xabc00003, 0, {0xfa, 0xfb, 0xfc})}}));
        const auto odd_before_size = odd_face.size();
        const auto odd_result = replace_vector_color_metadata(odd_face, ColorReplaceRules{});
        targets = target_pools(odd_face);
        const auto odd_payload = first_record(targets.faces);
        check(odd_result.face_colors_changed == 1 && odd_face.size() == odd_before_size + 8 &&
                  face_color(odd_payload) == std::pair<std::uint32_t, std::uint64_t>{1, 0} &&
                  ends_with(odd_payload, Bytes{0xfa, 0xfb, 0xfc}),
              "unknown odd face becomes solid while retaining its bounded suffix");

        auto even_face = specific({}, pool({{0, face_payload(0xa0000002, 7, {0xee})}}));
        const auto even_before = even_face;
        check(!replace_vector_color_metadata(even_face, empty_rule).modified() && even_face == even_before,
              "inactive gradation face remains byte-identical");

        auto malformed = specific(pool({{0, curve_payload(native(source))}}), {}, -1, -1);
        rejects_unchanged(
            malformed, [](Bytes&) {}, rules, "live record above an empty high-water marker must reject atomically");

        malformed = specific(pool({{0, curve_payload(native(source))}, {0, curve_payload(native(source))}}), {}, 0, -1);
        rejects_unchanged(malformed, [](Bytes&) {}, rules, "duplicate pool index must reject atomically");

        auto truncated_curve = curve_payload(native(source));
        truncated_curve.resize(7);
        malformed = specific(pool({{0, truncated_curve}}), {}, 0, -1);
        rejects_unchanged(malformed, [](Bytes&) {}, rules, "truncated RVLCurve must reject atomically");

        malformed = specific({}, pool({{0, Bytes{0, 0, 0, 0, 0, 0, 0, 1}}}), -1, 0);
        rejects_unchanged(malformed, [](Bytes&) {}, rules, "truncated solid RVFace must reject atomically");

        malformed = none_before;
        rejects_unchanged(
            malformed,
            [](Bytes& bytes) {
                bytes[0] = 0x7f;
                bytes[1] = 0xff;
                bytes[2] = 0xff;
                bytes[3] = 0xff;
            },
            rules, "oversized outer section must reject atomically");

        {
            const std::uint64_t exact = 0x123456789abcdef0ull;
            auto bytes = pool({{4096, curve_payload(0xffff00000000ffffull, {0xde, 0xad})},
                               {0, curve_payload(0x9999888877776666ull)},
                               {4095, curve_payload(0, {0x81})}});
            const auto original = bytes;
            const auto expected = pool({{4096, curve_payload(exact, {0xde, 0xad})},
                                        {0, curve_payload(0x9999888877776666ull)},
                                        {4095, curve_payload(exact, {0x81})}});
            const std::array<std::int32_t, 2> refs{4095, 4096};
            check(
                set_vector_line_pool_color(bytes, 4096, refs, exact) == 2 && bytes == expected,
                "targeted propagation crosses chunk boundaries, preserves record order and suffixes, and writes all 64 bits without alpha normalization");
            check(set_vector_line_pool_color(bytes, 4096, refs, exact) == 0 && bytes == expected,
                  "equal line colors are an exact byte no-op");
            int failures = 0;
            bool succeeded = false;
            for (long allocation = 0; allocation < 64; ++allocation) {
                auto candidate = original;
                try {
                    fail_after = allocation;
                    set_vector_line_pool_color(candidate, 4096, refs, exact);
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(candidate == original, "allocation failure leaves every vector pool byte unchanged");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                check(candidate == expected && failures > 0,
                      "allocation sweep reaches one fully published targeted color update");
                succeeded = true;
                break;
            }
            check(succeeded, "targeted color allocation sweep reaches success");
            const auto reject = [&](Bytes malformed, std::int32_t high, std::vector<std::int32_t> target) {
                const auto before = malformed;
                bool threw = false;
                try {
                    set_vector_line_pool_color(malformed, high, target, exact);
                } catch (const std::exception&) {
                    threw = true;
                }
                check(threw && malformed == before,
                      "invalid targeted vector update rejects before writing any pool bytes");
            };
            reject(bytes, 4096, {1});
            reject(bytes, 4096, {-1});
            reject(bytes, 4096, {4095, 4095});
            reject(bytes, 4095, {4095});
            reject(pool({{0, curve_payload(0)}, {0, curve_payload(0)}}), 0, {0});
            auto bad = pool({{0, curve_payload(0)}, {1, Bytes{0, 0, 0, 0}}});
            reject(bad, 1, {0});
            bad = bytes;
            bad.push_back(0);
            reject(bad, 4096, {4095});
            bad = pool({{0, curve_payload(0)}});
            bad[8] = 0x7f;
            reject(bad, 0, {0});
            reject({}, -2, {});
            Bytes empty;
            check(set_vector_line_pool_color(empty, -1, {}, exact) == 0, "empty native pool has high-water minus one");
        }
        {
            Writer list;
            list.i32(2);
            list.i32(4096);
            list.i32(7);
            list.raw(Bytes{0xde, 0xad});
            Writer topology;
            topology.i32(1);
            topology.i32(2);
            topology.i32(1);
            topology.i32(3);
            topology.raw(Bytes{0x91});
            Writer bundle;
            bundle.section(topology.data);
            bundle.section(list.data);
            bundle.raw(Bytes{0x82});
            Writer ruler;
            ruler.section(bundle.data);
            ruler.i32(1);
            ruler.i32(5);
            ruler.raw(Bytes{0x73});
            for (auto family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u, 0x40000001u}) {
                Plane p;
                p.family = family;
                p.specific = family == 0x40000001u
                                 ? ruler.data
                                 : (family == 0x21110001u || family == 0x21120001u ? list.data : bundle.data);
                const auto original = p.specific;
                check(vector_line_plane_references(p) == std::vector<std::int32_t>({4096, 7}) && p.specific == original,
                      "plane wrappers expose ordered line references and retain all suffix scopes");
            }
            const auto reject = [&](Plane p) {
                const auto before = p.specific;
                bool threw = false;
                try {
                    (void)vector_line_plane_references(p);
                } catch (const std::exception&) {
                    threw = true;
                }
                check(threw && p.specific == before, "invalid line-reference wrapper rejects without mutation");
            };
            Plane p;
            p.family = 0x21110001;
            p.specific = {0xff, 0xff, 0xff, 0xff};
            reject(p);
            p.specific = {0, 0, 0, 1};
            reject(p);
            p.specific = {0, 0, 0, 1, 0xff, 0xff, 0xff, 0xff};
            reject(p);
            Writer duplicate;
            duplicate.i32(2);
            duplicate.i32(7);
            duplicate.i32(7);
            p.specific = duplicate.data;
            reject(p);
            p.family = 0x21210001;
            p.specific = list.data;
            reject(p);
            p.family = 0x40000001;
            p.specific = bundle.data;
            reject(p);
            p.family = 0x10000001;
            p.specific = list.data;
            reject(p);
            p.family = 0x21110001;
            p.opaque = true;
            reject(p);
        }
        for (auto family :
             {0x22100000u, 0x24400000u, 0x20000200u, 0x40004000u, 0x21200000u, 0x20800000u, 0x40002000u}) {
            const auto old_pool = pool({{4096, curve_payload(0x1111222233334444ull, {0xa1})},
                                        {7, curve_payload(0x5555666677778888ull, {0xa2})}});
            const auto new_pool = pool({{4096, curve_payload(0x123456789abcdef0ull, {0xa1})},
                                        {7, curve_payload(0x5555666677778888ull, {0xa2})}});
            Layer layer;
            layer.family = family;
            layer.current_plane = -1;
            layer.specific = owner_specific(family, old_pool);
            const auto before = layer.specific;
            const auto expected = owner_specific(family, new_pool);
            const std::array<std::int32_t, 1> targets{4096};
            check(
                set_vector_layer_line_colors(layer, targets, 0x123456789abcdef0ull) == 1 && layer.specific == expected,
                "all seven owner envelopes update only the requested line color and preserve wrappers, border and suffixes");
            check(set_vector_layer_line_colors(layer, targets, 0x123456789abcdef0ull) == 0 &&
                      layer.specific == expected,
                  "owner-level same-color update preserves exact bytes");
            auto data = make_document(1, 1);
            data.layers[0] = layer;
            auto decoded = decode_cel(encode_cel(data));
            check(decoded.layers[0].family == family &&
                      encode_cel(decoded) == retas_test::load_expectation::from_document(data),
                  "updated owner-specific envelope survives native CEL save and reload");
            int failures = 0;
            bool succeeded = false;
            for (long allocation = 0; allocation < 64; ++allocation) {
                auto candidate = layer;
                candidate.specific = before;
                try {
                    fail_after = allocation;
                    set_vector_layer_line_colors(candidate, targets, 0x123456789abcdef0ull);
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(candidate.specific == before,
                          "owner update allocation failure preserves the whole original envelope");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                check(candidate.specific == expected && failures > 0,
                      "owner allocation sweep reaches complete publication");
                succeeded = true;
                break;
            }
            check(succeeded, "owner allocation sweep reaches success");
            auto malformed = layer;
            malformed.specific = before;
            malformed.specific.resize(3);
            bool rejected = false;
            try {
                set_vector_layer_line_colors(malformed, targets, 0);
            } catch (const FormatError&) {
                rejected = true;
            }
            check(rejected && malformed.specific.size() == 3, "truncated owner header cannot publish a color change");
            {
                const bool face = family == 0x21200000u || family == 0x20800000u || family == 0x40002000u;
                const bool extension = family == 0x40004000u || family == 0x40002000u;
                Reader outer(before);
                auto core = face ? outer.section() : outer;
                std::vector<std::size_t> bad_lengths;
                (void)core.section();
                if (face)
                    (void)core.section();
                if (extension)
                    (void)core.section();
                (void)core.section();
                if (face) {
                    bad_lengths.push_back(core.offset());
                    auto body = core.section();
                    bad_lengths.push_back(body.offset());
                }
                if (extension) {
                    bad_lengths.push_back(core.offset());
                    auto body = core.section();
                    bad_lengths.push_back(body.offset());
                }
                if (face) {
                    auto border = outer.section();
                    bad_lengths.push_back(border.offset());
                    (void)border.section();
                    bad_lengths.push_back(border.offset());
                }
                for (auto offset : bad_lengths) {
                    malformed = layer;
                    malformed.specific = before;
                    malformed.specific[offset] = 0x7f;
                    malformed.specific[offset + 1] = 0xff;
                    malformed.specific[offset + 2] = 0xff;
                    malformed.specific[offset + 3] = 0xff;
                    const auto raw = malformed.specific;
                    rejected = false;
                    try {
                        set_vector_layer_line_colors(malformed, targets, 0);
                    } catch (const FormatError&) {
                        rejected = true;
                    }
                    check(
                        rejected && malformed.specific == raw,
                        "late derived body or border child boundary failure cannot publish the valid earlier line pool");
                }
            }
            if (family == 0x21200000u || family == 0x20800000u || family == 0x40002000u) {
                malformed = layer;
                malformed.specific = before;
                Reader reader(malformed.specific);
                (void)reader.section();
                malformed.specific.resize(reader.offset() + 3);
                const auto raw = malformed.specific;
                rejected = false;
                try {
                    set_vector_layer_line_colors(malformed, targets, 0);
                } catch (const FormatError&) {
                    rejected = true;
                }
                check(rejected && malformed.specific == raw,
                      "late truncated embedded border prevents publication after an otherwise valid line pool");
            }
        }
        {
            Layer layer;
            layer.family = 0x22100000;
            layer.specific = owner_specific(layer.family, pool({{0, curve_payload(0)}}));
            const auto before = layer.specific;
            layer.opaque = true;
            bool rejected = false;
            try {
                set_vector_layer_line_colors(layer, {}, 0);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && layer.specific == before, "opaque vector owner is rejected without mutation");
            layer.opaque = false;
            layer.family = 0x10000100;
            rejected = false;
            try {
                set_vector_layer_line_colors(layer, {}, 0);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && layer.specific == before, "ordinary raster layer is not guessed to be a vector envelope");
        }
        {
            const auto models = pool({{7, model_payload(4096)}, {8, model_payload(0)}, {9, model_payload(-7)}});
            const auto lines = pool({{4096, line_members(0x1111, {{7, -9}, {7, 12}})},
                                     {0, line_members(0x2222, {{8, 1}})},
                                     {11, line_members(0x3333, {})}});
            const auto new_lines = pool({{4096, line_members(0xabcdef0123456789ull, {{7, -9}, {7, 12}})},
                                         {0, line_members(0x2222, {{8, 1}})},
                                         {11, line_members(0x3333, {})}});
            Layer owner;
            owner.family = 0x22100000;
            owner.specific = owner_specific(owner.family, lines, models);
            owner.planes = {line_plane(0x21210001, {4096}), line_plane(0x21110001, {0})};
            const auto original = owner;
            check(validated_vector_plane_line_references(owner, 0) == std::vector<std::int32_t>{4096},
                  "line graph admits same-line pointer-node duplicates, nullable orphan models and unowned live lines");
            check(set_vector_plane_line_color(owner, 0, 0xabcdef0123456789ull) &&
                      owner.specific == owner_specific(owner.family, new_lines, models) &&
                      owner.planes[0].common.color == 0xabcdef0123456789ull &&
                      owner.planes[1].common.color == original.planes[1].common.color,
                  "validated propagation updates common color and exactly the selected plane's owned lines");
            check(!set_vector_plane_line_color(owner, 0, 0xabcdef0123456789ull),
                  "validated same-color propagation is a no-op");
            auto data = make_document(1, 1);
            data.layers[0] = owner;
            auto reloaded = decode_cel(encode_cel(data));
            check(encode_cel(reloaded) == retas_test::load_expectation::from_document(data) &&
                      reloaded.layers[0].planes[0].common.color == owner.planes[0].common.color &&
                      validated_vector_plane_line_references(reloaded.layers[0], 0) == std::vector<std::int32_t>{4096},
                  "validated line/common colors and their reciprocal graph survive CEL save and reload");
            auto empty = original;
            empty.planes[0] = line_plane(0x21210001, {});
            const auto raw = empty.specific;
            check(set_vector_plane_line_color(empty, 0, 0x5678) && empty.planes[0].common.color == 0x5678 &&
                      empty.specific == raw,
                  "native propagation updates common color even with no owned lines");
            int failures = 0;
            bool succeeded = false;
            for (long allocation = 0; allocation < 128; ++allocation) {
                auto candidate = original;
                try {
                    fail_after = allocation;
                    set_vector_plane_line_color(candidate, 0, 0xabcdef0123456789ull);
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(candidate.specific == original.specific &&
                              candidate.planes[0].common.color == original.planes[0].common.color,
                          "graph or propagation allocation failure cannot split common color from pool bytes");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                check(candidate.specific == owner.specific &&
                          candidate.planes[0].common.color == owner.planes[0].common.color && failures > 0,
                      "validated plane-color allocation sweep reaches full publication");
                succeeded = true;
                break;
            }
            check(succeeded, "validated plane-color allocation sweep reaches success");
            const auto reject = [&](Layer malformed) {
                const auto before = malformed.specific;
                const auto color = malformed.planes[0].common.color;
                bool threw = false;
                try {
                    set_vector_plane_line_color(malformed, 0, 0);
                } catch (const std::exception&) {
                    threw = true;
                }
                check(threw && malformed.specific == before && malformed.planes[0].common.color == color,
                      "invalid ownership graph rejects before common or pool mutation");
            };
            auto bad = original;
            bad.planes[1] = line_plane(0x21110001, {4096});
            reject(bad);
            bad = original;
            bad.planes[1] = line_plane(0x40000002, {4096});
            reject(bad);
            bad = original;
            bad.planes[1] = line_plane(0x21110001, {12});
            reject(bad);
            bad = original;
            bad.planes[1].opaque = true;
            reject(bad);
            bad = original;
            bad.planes[1].family = 0xdeadbeef;
            reject(bad);
            for (auto wrong_models :
                 {pool({{7, model_payload(-1)}, {8, model_payload(0)}}),
                  pool({{7, model_payload(0)}, {8, model_payload(0)}}),
                  pool({{7, model_payload(4096)}, {8, model_payload(0)}, {9, model_payload(11)}}),
                  pool({{7, model_payload(4096)}, {8, model_payload(0)}, {9, model_payload(123)}}),
                  pool({{7, model_payload(4096)}}), pool({{7, Bytes{0, 0, 0, 0}}, {8, model_payload(0)}})}) {
                bad = original;
                bad.specific = owner_specific(bad.family, lines, wrong_models);
                reject(bad);
            }
            bad = original;
            bad.specific = owner_specific(
                bad.family, pool({{4096, line_members(1, {{7, 0}})}, {0, line_members(2, {{7, 1}})}}), models);
            reject(bad);
            bad = original;
            bad.specific = owner_specific(
                bad.family, pool({{4096, line_members(1, {{-1, 0}})}, {0, line_members(2, {{8, 1}})}}), models);
            reject(bad);
            for (auto family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u, 0x40000001u, 0x40000002u}) {
                auto candidate = original;
                candidate.planes[0] = line_plane(family, {4096});
                const auto raw = candidate.planes[0].specific;
                check(validated_vector_plane_line_references(candidate, 0) == std::vector<std::int32_t>{4096} &&
                          candidate.planes[0].specific == raw,
                      "all line-owning plane wrappers participate in global line ownership validation");
            }
        }
        std::cout << checks << " vector color metadata checks passed (synthetic specification contracts).\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
