#pragma once
#include "retas/capacity.hpp"
#include "retas/document.hpp"
#include "vector_material_edit.hpp"

namespace retas::vector_paint_input_detail {
// Borrowed native Paint framing admission, before any owning graph/snapshot or
// brush staging. Counts live records in all12 pools and serialized geometry,
// Border and vector-child reference occurrences (not unique IDs). Header H and
// opaque payload/tails are not live records. Identity/reciprocity and material
// semantics remain the typed decoder's responsibility. Successful admission
// allocates nothing; exception construction may allocate its small diagnostic.
inline void admit_graph_prefix(const Layer& owner, std::uint64_t& work, std::stop_token stop = {}) {
    using vector_material_detail::charge;
    std::uint64_t records{}, references{};
    const auto step = [&] {
        vector_material_detail::poll(stop);
        charge(work, 1, vector_material_detail::max_work, "Paint graph prefix work overflow");
    };
    const auto list = [&](Reader& r, std::size_t stride) {
        step();
        const auto count = r.i32();
        r.require_count(count, stride, retas::capacity::count);
        charge(references, std::uint64_t(count), retas::capacity::counter, "Paint source references overflow");
        (void)r.take(std::size_t(count) * stride);
    };
    step();
    Reader outer(owner.specific);
    auto core = outer.section();
    (void)core.section();
    (void)core.section();
    auto base = core.section(), paint = core.section();
    for (unsigned kind = 0; kind < 12; ++kind) {
        step();
        auto pool = kind < 6 ? base.section() : paint.section();
        while (pool.remaining()) {
            step();
            charge(records, 1, retas::capacity::counter, "Paint source records overflow");
            (void)pool.i32();
            auto body = pool.section();
            switch (kind) {
            case 0:
                (void)body.take(8);
                list(body, 4);
                break;
            case 2:
                (void)body.take(20);
                list(body, 4);
                break;
            case 3:
                list(body, 4);
                (void)body.take(56);
                for (int lane = 0; lane < 2; ++lane)
                    if (body.i32() >= 0)
                        charge(references, 1, retas::capacity::counter, "Paint source references overflow");
                break;
            case 5:
            case 6:
                list(body, 8);
                break;
            case 7: {
                auto loop = body.section();
                list(loop, 8);
                list(body, 4);
                list(body, 4);
                break;
            }
            default:
                break;
            }
        }
    }
    step();
    auto border = outer.section();
    (void)border.section();
    auto specific = border.section();
    auto topology = specific.section();
    list(topology, 4);
    list(topology, 4);
    list(specific, 4);
    for (const auto& child : owner.planes) {
        step();
        Reader r(child.specific);
        if (child.family == 0x22100001 || child.family == 0x22100002) {
            for (int lane = 0; lane < 3; ++lane)
                list(r, 4);
        } else if (child.family == 0x21110001 || child.family == 0x21120001)
            list(r, 4);
        else if (child.family == 0x21210001 || child.family == 0x21220001) {
            auto vertices = r.section();
            list(vertices, 4);
            list(vertices, 4);
            auto lines = r.section();
            list(lines, 4);
        }
    }
    step();
}
}  // namespace retas::vector_paint_input_detail
