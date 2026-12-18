#pragma once
#include "retas/svd.hpp"
#include <zlib.h>

namespace wcel_fixture {
using namespace retas;
struct Line {
    int x1, y1, x2, y2;
    Pixel ink;
    Pixel reverse_face{};
    float radius{140};
};
inline void color(Writer &w, Pixel p) {
    w.u16(p.a);
    w.u16(p.r);
    w.u16(p.g);
    w.u16(p.b);
}
inline Bytes database(const std::vector<Line> &lines) {
    Writer db, meta, records;
    db.u16(2);
    db.u16(0);
    meta.u32(2 * lines.size());
    meta.u32(0);
    meta.i32(4800);
    db.section(meta.data);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto &line = lines[i];
        for (bool twin : {false, true}) {
            Writer edge;
            edge.u32(twin);
            if (!twin) {
                color(edge, line.ink);
                edge.i32(line.y1);
                edge.i32(line.y2);
                edge.f64(line.x1);
                edge.f64(line.x2);
                for (int j = 0; j < 4; ++j)
                    edge.f32(1);
                edge.f32(line.radius);
            }
            edge.u32(2 * i + 1 + int(twin));
            edge.u32(i + 1);
            color(edge, twin ? line.reverse_face : Pixel{});
            edge.i32(0);
            records.section(edge.data);
        }
    }
    if (!records.data.empty()) {
        uLongf n = compressBound(records.data.size());
        Bytes compressed(n);
        if (compress2(compressed.data(), &n, records.data.data(), records.data.size(), 6) != Z_OK)
            throw std::runtime_error("Cannot encode WCEL test vector stream");
        compressed.resize(n);
        db.u32(records.data.size());
        db.section(compressed);
    }
    return db.data;
}
inline Bytes file(const std::vector<Line> &artwork, const std::vector<Line> &direction = {}) {
    Writer body;
    for (double value : {1., 1., 2.54, 2.54, 100.})
        body.f64(value);
    body.i32(1);
    for (int i = 0; i < 4; ++i)
        body.f64(.254);
    body.f64(.1);
    body.f64(.1);
    for (int i = 0; i < 4; ++i)
        body.f64(.254);
    for (int i = 0; i < 6; ++i)
        body.i32(0);
    body.i32(0);
    body.i32(0);
    body.i32(0);
    body.i32(-1);
    body.i32(0);
    body.i32(0);
    body.section(database(artwork));
    Writer extra;
    extra.i32(0);
    extra.u32(0);
    body.section(extra.data);
    Writer file, base, layer;
    file.u32(0x5743454c);
    file.u16(0x100);
    file.u16(2);
    file.u16(1);
    file.section(body.data);
    file.u16(16);
    base.i32(0);
    file.section(base.data);
    // The import switch overrides the file's hidden direction layer.
    layer.i32(0);
    layer.i32(100);
    layer.section(database(direction));
    file.section(layer.data);
    return file.data;
}
} // namespace wcel_fixture
