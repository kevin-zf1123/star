#include "retas/selection_color.hpp"
#include "retas/fill.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace allocation {
long fail_after = -1, stop_after = -1;
std::stop_source* stop{};
bool watch{};
std::size_t largest{};
}  // namespace allocation
void* operator new(std::size_t size) {
    if (allocation::watch)
        allocation::largest = std::max(allocation::largest, size);
    if (allocation::stop_after == 0) {
        allocation::stop_after = -1;
        allocation::stop->request_stop();
    } else if (allocation::stop_after > 0)
        --allocation::stop_after;
    if (allocation::fail_after == 0) {
        allocation::fail_after = -1;
        throw std::bad_alloc();
    }
    if (allocation::fail_after > 0)
        --allocation::fail_after;
    if (auto p = std::malloc(size ? size : 1))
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
namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void reject(F operation, const char* message) {
    bool rejected{};
    try {
        operation();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, message);
}
DocumentData line_source(std::uint32_t owner = 0x22100000, std::uint32_t plane = 0x21120001) {
    auto data = decode_cel(retas_test::vector_line_fixture(32, owner, plane));
    auto& layer = data.layers[0];
    auto a = decode_vector_line_archive(layer);
    a.models[0].value.flags = 0x20;
    a.models[0].value.subcurves.clear();
    a.subcurves[0].value.model = -1;
    auto other = a.models[0];
    other.index = 1;
    other.value.flags = 0x400;
    a.models.push_back(other);
    a.high_water[3] = 1;
    a.lines[0].value.members = {{0, 0}, {1, 7}};
    a.lines[0].value.color = 0xffff;
    a.lines[0].value.half_width_bits = 0x7fc12345;
    a.lines[0].value.archived_bounds = {5000, 7000, -1, -2};
    layer.specific = encode_vector_line_archive(a);
    if (plane == 0x21210001 || plane == 0x21220001) {
        Writer topology, refs, body;
        retas_test::vector_refs(topology, {0, 1});
        retas_test::vector_refs(topology, {0, 1});
        retas_test::vector_refs(refs, {0});
        body.section(topology.data);
        body.section(refs.data);
        layer.planes[0].specific = body.data;
    }
    return data;
}
RegionSelection selection() {
    auto mask = std::make_shared<BinaryMask>(9, 7);
    mask->set(1, 2);
    RegionSelection s{SelectionLayerState::VectorIndicated,
                      {1, 2, 2, 3},
                      {-4, 5},
                      mask,
                      {9, 7},
                      std::make_shared<Layer>(),
                      {17, -3},
                      0x340};
    s.carrier_dpi = 72;
    return s;
}
void line_marking() {
    for (auto owner : {0x22100000u, 0x24400000u, 0x20000200u})
        for (auto plane : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto data = line_source(owner, plane);
            auto& layer = data.layers[0];
            layer.common.flags[0] = 1;
            layer.common.flags[2] = 0;
            layer.common.runtime_operable = false;
            layer.planes[0].common.flags[0] = 1;
            layer.planes[0].common.flags[2] = 0;
            layer.common.resolution = std::numeric_limits<double>::quiet_NaN();
            layer.planes[0].common.resolution = 0;
            data.base.dpi = std::numeric_limits<double>::quiet_NaN();
            data.base.lengths[0].value = data.base.lengths[1].value = 100000;
            const auto before = data;
            const auto old = selection();
            allocation::watch = true;
            allocation::largest = 0;
            const auto result = prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::Color,
                                                                         {65535, 0, 0, 0});
            allocation::watch = false;
            const auto a = decode_vector_line_archive(result.indications.data.layers[0]);
            check(a.models[0].value.flags == 0x10020 && a.models[1].value.flags == 0x10400,
                  "matching LC marks all MCs independently of selector flags empty SC width bbox and alpha");
            check(result.indications.active && result.indications.redraw &&
                      result.indications.data.layers[0].common.flags[3] == 1 &&
                      result.indications.data.layers[0].planes[0].common.flags[3] == 1,
                  "LC hit sets plane owner and independent global summaries");
            check(!result.selection.active() && result.selection.origin == std::array<int, 2>{} &&
                      !result.selection.mask && !result.selection.vector_cache &&
                      result.selection.vector_cache_origin == std::array<int, 2>{} &&
                      result.selection.carrier_size == std::array<int, 2>{9, 7} && result.selection.carrier_dpi == 72 &&
                      result.selection.vector_flags == 0x340,
                  "Replace clears bitmap/cache/origin while retaining physical carrier and application flags");
            check(
                allocation::largest < 65536 && modal_detail::data_same(data, before) && old.active(),
                "primitive selection allocates no page scratch and preserves source despite unusable rendering metadata");
        }
    auto data = line_source();
    auto a = decode_vector_line_archive(data.layers[0]);
    a.lines[0].value.members.clear();
    for (auto& m : a.models)
        m.value.line = -1;
    data.layers[0].specific = encode_vector_line_archive(a);
    const auto empty =
        prepare_vector_color_primitive_selection(data, false, {}, SelectionColorCommand::Color, {65535, 0, 0, 0});
    check(empty.indications.data.layers[0].planes[0].common.flags[3] == 1 && empty.indications.active,
          "matching LC with no members still counts as a plane hit");
    const auto inverse = prepare_vector_color_primitive_selection(data, false, {}, SelectionColorCommand::NotColor, {});
    check(inverse.indications.data.layers[0].common.flags[3] == 1, "NotColor compares full LC Color64");
    data = line_source();
    auto expected = data;
    auto marked = decode_vector_line_archive(expected.layers[0]);
    marked.models[0].value.flags = 0x10020;
    marked.models[1].value.flags = 0x10400;
    expected.layers[0].specific = encode_vector_line_archive(marked);
    expected.layers[0].common.flags[3] = expected.layers[0].planes[0].common.flags[3] = 1;
    const auto result =
        prepare_vector_color_primitive_selection(data, false, {}, SelectionColorCommand::Color, {65535, 0, 0, 0});
    const auto wire = encode_cel(result.indications.data);
    check(wire == encode_cel(expected),
          "complete encoded CEL matches literal mark changes while retaining unrelated fields and unknown tails");
    check(encode_cel(decode_cel(wire)) == wire, "actual primitive indication flags survive CEL save and reopen");
}
void summary_and_clear() {
    auto data = line_source();
    auto a = decode_vector_line_archive(data.layers[0]);
    a.models[0].value.flags = 0x10004;
    data.layers[0].specific = encode_vector_line_archive(a);
    data.layers[0].common.flags[3] = data.layers[0].planes[0].common.flags[3] = 1;
    auto peer = data.layers[0];
    peer.common.flags[3] = 0;
    peer.planes[0].common.flags[3] = 1;
    data.layers.push_back(peer);
    const auto old = selection();
    const auto before = encode_cel(data);
    for (bool active : {false, true}) {
        const auto result = prepare_vector_color_primitive_selection(data, active, old, SelectionColorCommand::Color,
                                                                     {0, 65535, 0, 65535});
        const auto source = decode_vector_line_archive(result.indications.data.layers[0]);
        const auto peer_archive = decode_vector_line_archive(result.indications.data.layers[1]);
        check(source.models[0].value.flags == (active ? 4u : 0x10004u),
              "Replace clears old MC indications only when old global owner/member gates admit them");
        check(peer_archive.models[0].value.flags == 0x10004 &&
                  result.indications.data.layers[1].planes[0].common.flags[3] == 1,
              "unmarked peer owner preserves orphan child/model indications even during global clear");
        check(result.indications.active && result.indications.redraw &&
                  !result.indications.data.layers[0].common.flags[3] &&
                  !result.indications.data.layers[0].planes[0].common.flags[3],
              "zero-hit primitive Replace still activates global state while clearing current summaries");
    }
    const auto add = prepare_vector_color_primitive_selection(data, true, old, SelectionColorCommand::ColorAdd,
                                                              {0, 65535, 0, 65535});
    check(add.selection == old &&
              decode_vector_line_archive(add.indications.data.layers[0]).models[0].value.flags == 0x10004 &&
              !add.indications.data.layers[0].common.flags[3] &&
              !add.indications.data.layers[0].planes[0].common.flags[3] && add.indications.active,
          "Add miss keeps exact selection and old primitive mark but overwrites current summary with zero");
    check(encode_cel(add.indications.data) != before && encode_cel(data) == before,
          "returned marks change actual encoded fields while source wire remains unchanged");
    auto child = data.layers[0].planes[0];
    Writer empty;
    empty.i32(0);
    child.specific = empty.data;
    child.common.flags[1] = 0;
    child.common.flags[3] = -7;
    data.layers[0].planes.push_back(child);
    const auto hidden = prepare_vector_color_primitive_selection(data, true, old, SelectionColorCommand::ColorAdd,
                                                                 {0, 65535, 0, 65535});
    check(hidden.indications.data.layers[0].common.flags[3] == 1 &&
              hidden.indications.data.layers[0].planes[1].common.flags[3] == -7,
          "owner summary includes every nonzero sibling summary including hidden children");
    auto deferred = old;
    deferred.carrier_size = {};
    const auto cleared =
        prepare_vector_color_primitive_selection(data, false, deferred, SelectionColorCommand::Color, {});
    check(cleared.selection.carrier_size == std::array<int, 2>{9, 7},
          "Replace retains actual mask-defined dimensions when explicit carrier binding is deferred");
}
DocumentData face_source() {
    auto data = retas_test::vector_paint_line_fixture();
    auto& owner = data.layers[0];
    owner.current_plane = 0;
    auto a = decode_vector_paint_archive(owner);
    a.faces[0].value.flags = 1;
    a.faces[0].value.color = 0xffff;
    a.faces[0].value.region = -1;
    a.regions[0].value.faces.clear();
    a.base.models[0].value.flags = 0x200;
    a.base.models[1].value.flags = 0x400;
    owner.specific = encode_vector_paint_archive(a);
    owner.planes[1].common.flags[1] = 0;
    owner.planes[1].common.flags[2] = 1;
    return data;
}
void face_marking() {
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto alias : {0x22100001u, 0x22100002u}) {
            auto data = face_source();
            data.layers[0].family = family;
            data.layers[0].planes[0].family = alias;
            const auto old = selection();
            const auto result = prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::Color,
                                                                         {65535, 0, 0, 0});
            const auto a = decode_vector_paint_archive(result.indications.data.layers[0]);
            check(a.faces[0].value.flags == 0x10001 && a.faces[0].value.region == -1,
                  "matching solid Face marks without Region or geometry");
            check(a.base.models[0].value.flags == 0x200 && a.base.models[1].value.flags == 0x400 &&
                      result.indications.data.layers[0].planes[1].common.flags[3] == 0,
                  "Face color marking does not propagate to boundary or selected hidden Line plane");
            auto non_solid = decode_vector_paint_archive(data.layers[0]);
            non_solid.faces[0].value.flags = 0;
            data.layers[0].specific = encode_vector_paint_archive(non_solid);
            const auto inverse =
                prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::NotColor, {});
            check(decode_vector_paint_archive(inverse.indications.data.layers[0]).faces[0].value.flags == 0x10000,
                  "NotColor includes a non-solid Face");
        }
    auto data = face_source();
    auto a = decode_vector_paint_archive(data.layers[0]);
    a.faces[0].value.flags = 5;
    data.layers[0].specific = encode_vector_paint_archive(a);
    const auto unknown =
        prepare_vector_color_primitive_selection(data, false, {}, SelectionColorCommand::Color, {0, 0, 0, 0});
    check(decode_vector_paint_archive(unknown.indications.data.layers[0]).faces[0].value.flags == 0x10005,
          "unknown odd Face kind uses loader-initialized zero union for bit-zero color comparison");
}
void mixed_owners() {
    const auto old = selection();
    for (auto family : {0x21200000u, 0x20800000u})
        for (auto alias : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto data = retas_test::vector_paint_line_fixture(32, family, alias);
            auto a = decode_vector_paint_archive(data.layers[0]);
            const auto face_flags = a.faces[0].value.flags, border_flags = a.base.models[0].value.flags;
            a.base.lines[0].value.color = 0xffff;
            a.base.models[1].value.flags = 0x400;
            data.layers[0].specific = encode_vector_paint_archive(a);
            const auto result = prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::Color,
                                                                         {65535, 0, 0, 0});
            const auto marked = decode_vector_paint_archive(result.indications.data.layers[0]);
            check(
                marked.base.models[1].value.flags == 0x10400 && marked.base.models[0].value.flags == border_flags &&
                    marked.faces[0].value.flags == face_flags,
                "Paint/Select current LC marks its own MC while preserving Border and Face pools across all Line aliases");
        }
    auto data = retas_test::vector_paint_line_fixture();
    auto& owner = data.layers[0];
    owner.current_plane = 0;
    auto a = decode_vector_paint_archive(owner);
    a.faces[0].value.flags = 1;
    a.faces[0].value.color = 0xffff;
    a.base.models[0].value.line = 0;
    a.base.models[0].value.flags = 0x200;
    a.base.lines[0].value.members.push_back({0, 1});
    owner.specific = encode_vector_paint_archive(a);
    owner.planes[1].common.flags[2] = 1;
    const auto result =
        prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::Color, {65535, 0, 0, 0});
    const auto marked = decode_vector_paint_archive(result.indications.data.layers[0]);
    check(marked.faces[0].value.flags == 0x10001 && marked.faces[0].value.region == 0 &&
              marked.base.models[0].value.flags == 0x200 &&
              result.indications.data.layers[0].planes[1].common.flags[3] == 0,
          "valid Face Region with an LC-owned boundary and selected Line sibling receives no boundary propagation");
}
Bytes raw_image(const Raster& image) {
    Writer outer, header, extent, blocks, framed;
    header.u16(0x100);
    header.u32(image.width);
    header.u32(image.height);
    header.u32(image.depth);
    header.f64(image.resolution);
    header.u32(1);
    header.u8(image.color_order);
    outer.section(header.data);
    extent.i32(0);
    extent.i32(0);
    extent.i32(image.width);
    extent.i32(image.height);
    extent.u8(0);
    outer.section(extent.data);
    blocks.u8(1);
    blocks.u32(image.tile_bytes());
    blocks.raw(*image.tiles.begin()->second);
    outer.section(blocks.data);
    framed.section(outer.data);
    return framed.data;
}
void material_space() {
    auto data = face_source();
    auto a = decode_vector_paint_archive(data.layers[0]);
    a.faces[0].value.flags = 2;
    a.faces[0].value.material = 0;
    a.face_high_water[3] = 1;
    a.face_high_water[4] = 0;
    a.gradnodes = {{0, encode_vector_gradnode({0xffff, 0x7fc12345, {}}), {}},
                   {1, encode_vector_gradnode({0x00010000ffff0000ull, 0xff800000, {}}), {}}};
    a.gradations = {{0, encode_vector_gradation({0xdead0000, {0, 1}, {}, 0, 0, 0, 0, 0x7fc12345, {}}), {}}};
    data.layers[0].specific = encode_vector_paint_archive(a);
    const auto old = selection();
    const auto gradient =
        prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::ColorSpace, {});
    check(decode_vector_paint_archive(gradient.indications.data.layers[0]).faces[0].value.flags == 0x10002 &&
              !gradient.selection.active(),
          "Space tests raw WORD-alpha stops and ignores gradient positions axis and missing Face Region");
    const auto gradient_add = prepare_vector_color_primitive_selection(
        data, true, old, SelectionColorCommand::ColorSpace, {1, 2, 3, 4}, true);
    check(gradient_add.selection == old &&
              decode_vector_paint_archive(gradient_add.indications.data.layers[0]).faces[0].value.flags == 0x10002,
          "additive Space keeps complete state-four selection and ignores reference color");
    a.faces[0].value.material = -1;
    data.layers[0].specific = encode_vector_paint_archive(a);
    const auto missing =
        prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::ColorSpace, {});
    check(!missing.indications.data.layers[0].planes[0].common.flags[3] && missing.indications.active,
          "null gradient has no hit while primitive global state still becomes active");
    for (unsigned alpha : {255u, 256u}) {
        a.faces[0].value.flags = 4;
        a.faces[0].value.material = 0;
        a.face_high_water[5] = 0;
        Raster image(1, 1, 64, 72);
        image.set_pixel(0, 0, {0, 65535, 0, std::uint16_t(alpha)});
        VectorArchiveTexture t;
        t.offscreen = raw_image(image);
        t.rotation_bits = t.scale_x_bits = t.scale_y_bits = 0x7fc12345;
        a.textures = {{0, encode_vector_texture(t), {}}};
        data.layers[0].specific = encode_vector_paint_archive(a);
        const auto result =
            prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::ColorSpace, {});
        check(decode_vector_paint_archive(result.indications.data.layers[0]).faces[0].value.flags ==
                  (alpha == 255 ? 4u : 0x10004u),
              "texture Space uses Get32 byte alpha threshold independently of transform");
    }
    for (auto color : {0x00000000ffff0000ull, 0x00010000ffff0000ull, 0xffff000000000000ull}) {
        auto line = line_source();
        auto l = decode_vector_line_archive(line.layers[0]);
        l.lines[0].value.color = color;
        line.layers[0].specific = encode_vector_line_archive(l);
        const auto result =
            prepare_vector_color_primitive_selection(line, false, old, SelectionColorCommand::ColorSpace, {});
        check(bool(result.indications.data.layers[0].planes[0].common.flags[3]) == (color == 0x00010000ffff0000ull),
              "LC Space tests WORD alpha and unscaled RGB rather than rasterized bytes");
    }
}
void failures() {
    const auto data = line_source();
    const auto wire = encode_cel(data);
    const auto old = selection();
    int failures{};
    bool complete{};
    for (long n = 0; n < 600; ++n) {
        try {
            allocation::fail_after = n;
            const auto result = prepare_vector_color_primitive_selection(data, true, old, SelectionColorCommand::Color,
                                                                         {65535, 0, 0, 0});
            allocation::fail_after = -1;
            check(result.indications.active && failures > 0,
                  "real allocation sweep eventually prepares complete primitive state");
            complete = true;
            break;
        } catch (const std::bad_alloc&) {
            allocation::fail_after = -1;
            ++failures;
            check(encode_cel(data) == wire && old.active() && old.carrier_dpi == 72,
                  "allocation failure preserves source and immutable selection");
        }
    }
    check(complete, "allocation sweep completes within bounded fixture cost");
    std::stop_source stop;
    stop.request_stop();
    reject(
        [&] {
            prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand::Color, {}, false,
                                                     stop.get_token());
        },
        "pre-cancelled primitive selection rejects");
    std::stop_source late;
    allocation::stop = &late;
    allocation::stop_after = 0;
    reject(
        [&] {
            prepare_vector_color_primitive_selection(data, true, old, SelectionColorCommand::Color, {}, false,
                                                     late.get_token());
        },
        "stop during owning allocation rejects before returning prepared state");
    allocation::stop = nullptr;
    allocation::stop_after = -1;
    check(encode_cel(data) == wire && old.active(),
          "cancellation preserves source selection and old indication ownership");
    auto invalid = data;
    Writer refs;
    refs.i32(1);
    refs.i32(999);
    invalid.layers[0].planes[0].specific = refs.data;
    const auto before = encode_cel(invalid);
    reject([&] { prepare_vector_color_primitive_selection(invalid, false, old, SelectionColorCommand::Color, {}); },
           "dead LC references reject atomically");
    check(encode_cel(invalid) == before, "rejected member references preserve source wire");
    auto large = data;
    large.layers[0].specific.resize(8 * 1024 * 1024 + 1, 0x2d);
    const auto expanded =
        prepare_vector_color_primitive_selection(large, false, old, SelectionColorCommand::Color, {65535, 0, 0, 0});
    check(expanded.indications.active &&
              expanded.indications.data.layers[0].specific.size() == large.layers[0].specific.size() &&
              expanded.indications.data.layers[0].specific.back() == 0x2d,
          "large vector source retains extension data");
    Writer invalid_count;
    invalid_count.i32(std::numeric_limits<int>::max());
    large.layers[0].planes[0].specific = invalid_count.data;
    reject([&] { prepare_vector_color_primitive_selection(large, false, old, SelectionColorCommand::Color, {}); },
           "large source with an unrepresentable reference count fails before allocating the reference list");
    reject([&] { prepare_vector_color_primitive_selection(data, false, old, SelectionColorCommand(9), {}); },
           "unknown public color command rejects");
    for (int gate : {0, 1, 2, 3}) {
        auto hidden = data;
        if (gate == 0)
            hidden.layers[0].common.flags[1] = 0;
        if (gate == 1)
            hidden.layers[0].planes[0].common.flags[1] = 0;
        if (gate == 2)
            hidden.layers[0].family |= 0x40000000;
        if (gate == 3)
            hidden.layers[0].planes[0].common.opacity_mode = 4;
        const auto command = gate == 3 ? SelectionColorCommand::ColorSpace : SelectionColorCommand::Color;
        check(!can_select_vector_color_primitives(hidden, command),
              "native visibility auxiliary and Space-only mode gates reject");
        const auto result = prepare_vector_color_primitive_selection(hidden, true, old, command, {});
        check(result.selection == old && result.indications.active && !result.indications.redraw &&
                  modal_detail::data_same(hidden, result.indications.data),
              "unadmitted source preserves every field and performs no clear");
    }
}
}  // namespace
int main() {
    try {
        line_marking();
        summary_and_clear();
        face_marking();
        mixed_owners();
        material_space();
        failures();
        std::cout << checks << " vector primitive color checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation::fail_after = -1;
        allocation::watch = false;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
