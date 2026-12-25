#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_extension_archive.hpp"
#include "retas/document_geometry.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace {
using namespace retas;
using namespace retas_test;
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* stopping{};
void check(bool v, const char* s) {
    ++checks;
    if (!v)
        throw std::runtime_error(s);
}
template <class F> void rejects(F f, const char* s) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, s);
}
ImageResolutionRequest request(int w = 64, int h = 72) {
    return {{double(w), 0, 288}, {double(h), 0, 288}, 288, w, h, true};
}
Bytes encoded(const Layer& l) {
    return l.family == 0x40004000 ? encode_vector_ruler_archive(decode_vector_ruler_archive(l))
                                  : encode_vector_shape_archive(decode_vector_shape_archive(l));
}
void replace_extra_body(Layer& l, const Bytes& eb) {
    Reader outer(l.specific);
    Writer out;
    if (l.family == 0x40002000) {
        auto core = outer.section();
        Writer c;
        for (int i = 0; i < 5; ++i) {
            auto part = core.section();
            c.section(part.take(part.remaining()));
        }
        core.section();
        c.section(eb);
        c.raw(core.take(core.remaining()));
        out.section(c.data);
    } else {
        for (int i = 0; i < 3; ++i) {
            auto part = outer.section();
            out.section(part.take(part.remaining()));
        }
        outer.section();
        out.section(eb);
    }
    out.raw(outer.take(outer.remaining()));
    l.specific = std::move(out.data);
}
Bytes extra_plane(bool shape, std::initializer_list<int> ids, std::initializer_list<int> regions = {}) {
    Writer out, bundle, topology, lines, paint;
    vector_refs(topology, {});
    vector_refs(topology, {});
    bundle.section(topology.data);
    vector_refs(lines, {});
    if (shape) {
        vector_refs(bundle, regions);
        out.section(bundle.data);
        out.section(lines.data);
        vector_refs(paint, {});
        vector_refs(paint, {});
        vector_refs(paint, {});
        out.section(paint.data);
    } else {
        bundle.section(lines.data);
        out.section(bundle.data);
    }
    vector_refs(out, ids);
    return out.data;
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (stop_after == 0) {
        stop_after = -1;
        stopping->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        for (bool shape : {false, true})
            for (int depth : {32, 64}) {
                Document d(decode_cel(vector_extension_fixture(shape, depth)));
                auto& l = d.data.layers[0];
                const auto wire = l.specific, plane = l.planes[0].specific;
                check(encoded(l) == wire,
                      "primitive extension source roundtrips exact native envelope and every suffix");
                const auto refs = vector_extension_plane_references(l.planes[0]);
                check(refs.extensions == std::vector<int>{64} &&
                          (shape ? refs.faces == std::vector<int>{0} : refs.lines == std::vector<int>{0}),
                      "combined plane extracts independent identity domains");
                check(!d.data.has_unrendered_content(),
                      "supported Ruler Lines and solid Shape Faces render from native archives");
                const auto result = d.change_image_resolution(request());
                check(result.geometry_changed && result.metadata_changed && d.modified() && !d.can_undo(),
                      "public Resolution publishes native extra graph and clears history");
                const auto& updated = d.data.layers[0];
                if (shape) {
                    const auto a = decode_vector_shape_archive(updated);
                    const auto& v = a.shapes[0].value;
                    check(v.x == -6 && v.y == 15 && v.length_24 == 14 && v.length_28 == -18 &&
                              v.angle_bits == 0x41f00000 && v.field_30 == 101,
                          "Shape anisotropic xy and both horizontal F32 lengths");
                    check(a.shapes[1].value.angle_bits == 0x43b40000 && a.shapes[1].value.x == -6,
                          "orphan Shape participates and wraps720 once");
                    check(a.paint.border.common.resolution == 2304 && a.paint.border.common.width == 512 &&
                              a.paint.base.vertices[0].value.x == 256 &&
                              a.paint.regions[0].value.outer.archived_bounds == VectorBounds{256, 384, 769, 1153},
                          "Shape dispatches inherited Face geometry and separate Border");
                    check(a.shapes[0].index == 64 && a.shapes[1].index == 2 && v.flags == 0xa5f10001 && v.line == -17 &&
                              v.region == 0 && a.shapes[0].suffix == Bytes{0xe1} && a.header_suffix == Bytes{0xe3} &&
                              a.body_suffix == Bytes{0xe4},
                          "Shape keeps sparse order, flags, nullable ordinary refs and all extra suffixes");
                } else {
                    const auto a = decode_vector_ruler_archive(updated);
                    const auto& v = a.rulers[0].value;
                    check(v.x == -6 && v.y == 15 && v.length_20 == 14 && v.length_24 == -18 &&
                              v.angle_bits == 0x41f00000 && v.length_30 == 22 && v.length_34 == -26 &&
                              v.field_2c == 101,
                          "Ruler point, F32 primary lengths and F64 extra lengths");
                    check(a.rulers[1].value.angle_bits == 0x43b40000 && a.rulers[1].value.length_30 == 22,
                          "orphan Ruler transforms too");
                    check(a.base.vertices[0].value.x == 256 && a.base.lines[0].value.half_width_bits == 0x42000000 &&
                              a.rulers[0].suffix == Bytes{0xe1} && a.header_suffix == Bytes{0xe3} &&
                              a.body_suffix == Bytes{0xe4},
                          "Ruler inherits base Line transform and retains extra suffixes");
                }
                check(updated.planes[0].specific == plane && !updated.planes[0].raster &&
                          updated.planes[0].common.width == 1024 && updated.planes[0].common.height == 1152,
                      "combined plane bytes stay exact while Common uses16x DPI");
                const auto saved = encode_cel(d.data);
                const auto reopened = decode_cel(saved);
                check(encode_cel(reopened) == saved && reopened.composite(depth).same_pixels(d.data.composite(depth)),
                      "production canonical CEL preserves extension geometry and stable saved fields");
                if (shape) {
                    const auto a = decode_vector_shape_archive(reopened.layers[0]);
                    check(a.shapes[0].index == 2 && a.shapes[1].index == 64 && a.shapes[1].value.flags == 1 &&
                              a.shapes[1].value.line == -1 && a.shapes[1].suffix == Bytes{0xe1},
                          "Shape save normalizes flags/pointers/order while retaining record suffix ownership");
                } else {
                    const auto a = decode_vector_ruler_archive(reopened.layers[0]);
                    check(a.rulers[0].index == 2 && a.rulers[1].index == 64 && a.rulers[1].value.flags == 0x00f00001 &&
                              a.rulers[1].suffix == Bytes{0xe1},
                          "Ruler save applies its native mask while retaining record suffix ownership");
                }
                Document crop(decode_cel(vector_extension_fixture(shape, depth, 99, -77)));
                crop.trim_document(TrimPacket{{2, -1, 24, 18}, {0, 1}, 1});
                const auto& cl = crop.data.layers[0];
                if (shape) {
                    const auto a = decode_vector_shape_archive(cl);
                    const auto& v = a.shapes[0].value;
                    check(v.x == -35 && v.y == 21 && v.length_24 == 7 && v.length_28 == -9 &&
                              v.angle_bits == 0x41f00000 && a.shapes[1].value.angle_bits == 0x44340000,
                          "Shape Crop changes all xy only");
                    check(a.paint.border.common.width == 384 && a.paint.border.common.height == 288,
                          "Shape Crop resizes Border");
                } else {
                    const auto a = decode_vector_ruler_archive(cl);
                    const auto& v = a.rulers[0].value;
                    check(v.x == -35 && v.y == 21 && v.length_20 == 7 && v.length_24 == -9 && v.length_30 == 11 &&
                              v.angle_bits == 0x41f00000,
                          "Ruler Crop global delta ignores old root xy");
                }
                check(cl.planes[0].specific == plane && cl.common.x == 0 && cl.common.y == 0 && cl.common.width == 24,
                      "Crop resets root and preserves combined topology suffixes");
            }
        for (bool shape : {false, true})
            for (int kind = 0; kind < 4; ++kind) {
                auto data = decode_cel(vector_extension_fixture(shape));
                auto& l = data.layers[0];
                Writer pool, body;
                pool.i32(kind == 0 ? -1 : 64);
                pool.section(Bytes((shape ? 36 : 40) - (kind == 2 ? 1 : 0), 0));
                if (kind == 1) {
                    pool.i32(64);
                    pool.section(Bytes(shape ? 36 : 40, 0));
                }
                body.section(pool.data);
                replace_extra_body(l, body.data);
                if (kind == 3) {
                    l = decode_cel(vector_extension_fixture(shape)).layers[0];
                    Reader r(l.specific);
                    auto part = r.section();
                    (void)part;
                    l.specific[0] = 0x7f;
                }
                rejects([&] { encoded(l); }, "untrusted extension leaf truncation, identity and owner framing reject");
            }
        for (bool shape : {false, true})
            for (int kind = 0; kind < 3; ++kind) {
                Document d(decode_cel(vector_extension_fixture(shape)));
                auto& l = d.data.layers[0];
                if (kind == 0) {
                    auto sibling = l.planes[0];
                    sibling.specific = extra_plane(shape, {64});
                    sibling.common.flags[1] = 0;
                    l.planes.push_back(sibling);
                }
                if (kind == 1)
                    l.planes[0].specific = extra_plane(shape, {99});
                if (kind == 2)
                    l.planes[0].specific = extra_plane(shape, {64, 64});
                const auto before = encode_cel(d.data);
                rejects([&] { d.change_image_resolution(request()); },
                        "extra identity domain rejects hidden competing, dead or duplicate intrusive member");
                check(encode_cel(d.data) == before && !d.modified(),
                      "extra-only ownership failure has no inherited publication");
            }
        {
            Document d(decode_cel(vector_extension_fixture(true)));
            d.data.layers[0].planes[0].specific = extra_plane(true, {64}, {0});
            const auto before = encode_cel(d.data);
            rejects([&] { d.change_image_resolution(request()); },
                    "combined Shape Border and independent Border cannot own same Region");
            check(encode_cel(d.data) == before, "shared Border Region rejection is atomic");
        }
        {
            auto layer = decode_cel(vector_extension_fixture()).layers[0];
            auto a = decode_vector_ruler_archive(layer);
            const auto original = layer.specific.size();
            constexpr std::size_t padding = 65537;
            auto& suffix = a.rulers.front().suffix;
            suffix.resize(suffix.size() + padding, 0x51);
            layer.specific = encode_vector_ruler_archive(a);
            check(layer.specific.size() == original + padding &&
                      decode_vector_ruler_archive(layer).rulers.front().suffix == suffix,
                  "Ruler framing includes both the inherited body and the full extension suffix");
            // A four-byte declared length can exceed the remaining data by
            // gigabytes. Reject the declaration without allocating that payload.
            Writer record, pool;
            record.i32(a.rulers.front().index);
            record.u32(UINT32_MAX);
            pool.section(record.data);
            replace_extra_body(layer, pool.data);
            rejects([&] { (void)decode_vector_ruler_archive(layer); },
                    "Ruler accepted an extension length beyond its enclosing section");
        }
        for (bool shape : {false, true}) {
            Document d(decode_cel(vector_extension_fixture(shape)));
            auto& l = d.data.layers[0];
            d.data.base.lengths[0] = {96, 0, 144};
            if (shape) {
                auto a = decode_vector_shape_archive(l);
                a.shapes[0].value.length_24 = 33554432;
                a.shapes[0].value.angle_bits = std::bit_cast<std::uint32_t>(-721.0f);
                l.specific = encode_vector_shape_archive(a);
            } else {
                auto a = decode_vector_ruler_archive(l);
                a.rulers[0].value.length_20 = a.rulers[0].value.length_30 = 33554432;
                a.rulers[0].value.angle_bits = std::bit_cast<std::uint32_t>(-721.0f);
                l.specific = encode_vector_ruler_archive(a);
            }
            d.change_image_resolution(request(64, 24));
            if (shape) {
                auto v = decode_vector_shape_archive(d.data.layers[0]).shapes[0].value;
                check(v.length_24 == 22369622 && v.angle_bits == std::bit_cast<std::uint32_t>(-361.0f),
                      "Shape F32 scale and negative single wrap literals");
            } else {
                auto v = decode_vector_ruler_archive(d.data.layers[0]).rulers[0].value;
                check(v.length_20 == 22369622 && v.length_30 == 22369621 &&
                          v.angle_bits == std::bit_cast<std::uint32_t>(-361.0f),
                      "Ruler F32 versus F64 precision literal");
            }
        }
        for (bool shape : {false, true})
            for (int invalid = 0; invalid < 5; ++invalid) {
                Document d(decode_cel(vector_extension_fixture(shape)));
                auto& l = d.data.layers[0];
                if (shape) {
                    auto a = decode_vector_shape_archive(l);
                    if (invalid == 0) {
                        a.shapes[0].value.line = 99;
                        rejects([&] { encode_vector_shape_archive(a); }, "dead Shape Line fails writer");
                        continue;
                    }
                    if (invalid == 1) {
                        a.shapes[0].value.region = 99;
                        rejects([&] { encode_vector_shape_archive(a); }, "dead Shape Region fails writer");
                        continue;
                    }
                    if (invalid == 2)
                        a.shapes[0].value.angle_bits = 0x7fc12345;
                    if (invalid == 3)
                        a.shapes[0].value.length_24 = 2147483647;
                    l.specific = encode_vector_shape_archive(a);
                } else {
                    auto a = decode_vector_ruler_archive(l);
                    if (invalid == 0) {
                        a.rulers[0].value.line = 99;
                        rejects([&] { encode_vector_ruler_archive(a); }, "dead Ruler Line fails writer");
                        continue;
                    }
                    if (invalid == 1) {
                        a.rulers.push_back(a.rulers[0]);
                        rejects([&] { encode_vector_ruler_archive(a); }, "duplicate Ruler identity fails writer");
                        continue;
                    }
                    if (invalid == 2)
                        a.rulers[0].value.angle_bits = 0x7fc12345;
                    if (invalid == 3)
                        a.rulers[0].value.length_20 = 2147483647;
                    l.specific = encode_vector_ruler_archive(a);
                }
                if (invalid == 4) {
                    l.planes.push_back(l.planes[0]);
                    l.planes.back().common.flags[1] = 0;
                }
                const auto before = encode_cel(d.data);
                const auto generation = d.state_generation();
                rejects([&] { d.change_image_resolution(request()); },
                        "NaN/overflow/hidden ownership rejects public Resolution");
                check(encode_cel(d.data) == before && d.state_generation() == generation && !d.modified(),
                      "extension failure preserves full state atomically");
                if (invalid == 2) {
                    d.trim_document(TrimPacket{{0, 0, 24, 18}, {0, 0}, 1});
                    const auto bits = shape ? decode_vector_shape_archive(d.data.layers[0]).shapes[0].value.angle_bits
                                            : decode_vector_ruler_archive(d.data.layers[0]).rulers[0].value.angle_bits;
                    check(bits == 0x7fc12345, "Crop preserves inactive NaN angle");
                }
            }
        for (bool shape : {false, true}) {
            int failed{};
            bool completed{};
            for (long n = 0; n < 3000; ++n) {
                Document d(decode_cel(vector_extension_fixture(shape)));
                const auto before = encode_cel(d.data);
                try {
                    fail_after = n;
                    d.change_image_resolution(request());
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failed;
                    check(encode_cel(d.data) == before && !d.modified(),
                          "allocation fault rolls back inherited and extra graphs");
                    continue;
                }
                completed = true;
                break;
            }
            check(completed && failed > 100, "allocation sweep reaches final publisher");
            int cancelled{};
            completed = false;
            for (long n = 0; n < 3000; ++n) {
                Document d(decode_cel(vector_extension_fixture(shape)));
                const auto before = encode_cel(d.data);
                std::stop_source stop;
                stopping = &stop;
                stop_after = n;
                bool rejected{};
                try {
                    d.change_image_resolution(request(), true, stop.get_token());
                } catch (const std::exception&) {
                    rejected = true;
                }
                stop_after = -1;
                stopping = nullptr;
                if (stop.stop_requested()) {
                    ++cancelled;
                    check(rejected && encode_cel(d.data) == before && !d.modified(),
                          "late cancellation rolls back entire extension graph");
                } else {
                    check(!rejected, "uncancelled extension publish succeeds");
                    completed = true;
                    break;
                }
            }
            check(completed && cancelled > 100, "cancellation sweep covers encode and final publisher");
        }
        std::cout << checks << " vector extension archive contract checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = stop_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
