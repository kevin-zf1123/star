#include "retas/vector_extension_archive.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_menu_pure_line_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/io/cel/native_vector_canonical.hpp"
#include "../src/document/selection/selection_extension.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>

namespace {
using namespace retas;
std::size_t checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
void length(Writer& w, Length v) {
    w.f64(v.value);
    w.i32(v.unit);
    w.f64(v.reference);
}
Bytes common(const CommonElement& c) {
    Writer w;
    w.i32(c.width);
    w.i32(c.height);
    w.i32(c.depth);
    w.f64(c.resolution);
    w.string(c.name);
    for (int n : c.flags)
        w.i32(n);
    w.u64(c.color);
    w.i32(c.x);
    w.i32(c.y);
    for (auto v : c.position)
        length(w, v);
    w.i32(c.opacity);
    w.i32(c.opacity_mode);
    w.i32(c.field_14);
    w.raw(c.suffix);
    return w.data;
}
// An independent framing writer constructs source files without invoking the
// production canonical encoder or its load adapter.
Bytes wire(const DocumentData& d) {
    Writer base;
    for (int i = 0; i < 2; ++i)
        length(base, d.base.lengths[i]);
    base.i32(d.base.frame_mode);
    for (int i = 2; i < 14; ++i)
        length(base, d.base.lengths[i]);
    base.f64(d.base.scale);
    for (int i = 14; i < 16; ++i)
        length(base, d.base.lengths[i]);
    base.f64(d.base.dpi);
    base.f64(d.base.dialog_dpi);
    base.i32(d.base.flags);
    base.raw(d.base.suffix);
    Writer layers;
    layers.i32(int(d.layers.size()));
    layers.i32(d.current_layer);
    for (const auto& l : d.layers) {
        Writer owner, planes;
        owner.section(common(l.common));
        owner.section(l.specific);
        planes.i32(int(l.planes.size()));
        planes.i32(l.current_plane);
        for (const auto& p : l.planes) {
            Writer child;
            child.section(common(p.common));
            child.section(p.specific);
            child.raw(p.suffix);
            planes.u32(p.family);
            planes.section(child.data);
        }
        planes.raw(l.plane_suffix);
        owner.section(planes.data);
        owner.raw(l.suffix);
        layers.u32(l.family);
        layers.section(owner.data);
    }
    layers.raw(d.layer_suffix);
    Writer w;
    w.raw(ascii(d.dga ? "CDGA" : "CCEL"));
    w.u16(d.version);
    w.section(d.preview);
    w.section(base.data);
    w.section(layers.data);
    w.raw(d.trailing);
    return w.data;
}
Layer raw_owner(const Bytes& bytes) {
    Reader r(bytes);
    r.bytes(4);
    r.u16();
    r.section();
    r.section();
    auto owners = r.section();
    owners.i32();
    owners.i32();
    Layer l;
    l.family = owners.u32();
    auto o = owners.section();
    o.section();
    l.specific = o.section().rest();
    return l;
}
std::array<Length, 2> raw_position(const Bytes& bytes) {
    Reader r(bytes);
    r.bytes(4);
    r.u16();
    r.section();
    r.section();
    auto owners = r.section();
    owners.i32();
    owners.i32();
    owners.u32();
    auto owner = owners.section(), c = owner.section();
    for (int i = 0; i < 3; ++i)
        c.i32();
    c.f64();
    c.string();
    for (int i = 0; i < 5; ++i)
        c.i32();
    c.u64();
    c.i32();
    c.i32();
    std::array<Length, 2> out;
    for (auto& p : out) {
        p.value = c.f64();
        p.unit = c.i32();
        p.reference = c.f64();
    }
    return out;
}
template <class T> const T& record(const std::vector<VectorPoolRecord<T>>& p, int id) {
    return std::ranges::find(p, id, &VectorPoolRecord<T>::index)->value;
}
void line_matrix() {
    for (unsigned family : {0x22100000u, 0x24400000u, 0x20000200u})
        for (bool singleton : {false, true}) {
            auto seed = decode_cel(retas_test::vector_line_fixture());
            seed.dga = singleton;
            auto& l = seed.layers[0];
            l.family = family;
            auto a = decode_vector_line_archive(l);
            a.high_water.fill(4095);
            a.vertices[0].value.subcurves = {0, -17, 0};
            std::ranges::reverse(a.vertices);
            a.models[0].value.flags = 0xa5f30003u;
            a.models[0].value.target_kinds = {9, -3};
            a.models[0].value.targets = {-17, -19};
            a.models[0].value.crosspoints = {-9, -10};
            a.scales = {{7, {0x3f800000, 0x7fc12345}, {0xa7}},
                        {3, {0x40000000, 0x3e800000}, {0xa3}},
                        {91, {0x40400000, 0x7f800000}, {0xa9}},
                        {99, {0x7fc54321, 0x80000000}, {0xae}}};
            a.subcurves[0].value.scales = singleton ? std::vector<int>{7} : std::vector<int>{91, 3, 7};
            l.specific = encode_vector_line_archive(a);
            const auto input = wire(seed);
            auto raw = raw_owner(input);
            check(encode_vector_line_archive(decode_vector_line_archive(raw)) == raw.specific,
                  "standalone Line codec retains raw H, flags, width bits, nullable refs and order");
            auto loaded = decode_cel(input);
            check(loaded.dga == singleton, "load-effective vector adapter preserves CEL/DGA document kind");
            const auto live = decode_vector_line_archive(loaded.layers[0]);
            check(live.high_water == std::array<int, 6>{1, 99, 0, 0, -1, 0},
                  "document load reconstructs each pool H from every active identity");
            check(live.models[0].value.flags == 0xa5f30003u && live.vertices[0].index == 1 &&
                      live.models[0].value.targets[0] == -17,
                  "document load leaves writer-only flags, nullable sentinels and pool order live");
            check(record(live.scales, 7).parameter_bits == 0x3f800000u &&
                      (singleton || record(live.scales, 91).parameter_bits == 0) &&
                      record(live.scales, 3).parameter_bits == 0x3e800000u &&
                      record(live.scales, 99).parameter_bits == 0x80000000u,
                  "load normalizes only SC endpoints including singleton and preserves orphan/interior bits");
            check(encode_cel(loaded, SavePolicy::ExactRaw, true) == input,
                  "ExactRaw bypass preserves complete original noncanonical document");
            auto edited = live;
            for (auto& p : edited.scales)
                if (p.index == 7)
                    p.value.parameter_bits = 0x3f400000;
            loaded.layers[0].specific = encode_vector_line_archive(edited);
            loaded.layers[0].runtime_vector_high_water[0] = 77;
            const auto before = modal_detail::frozen(loaded, {});
            const auto saved = encode_cel(loaded);
            const auto out = decode_vector_line_archive(raw_owner(saved));
            check(out.high_water[0] == 77 && out.high_water[1] == 99,
                  "save retains explicit live allocator H above maxlive");
            check(record(out.scales, 7).parameter_bits == 0x3f400000,
                  "writer never repeats endpoint load normalization after live edit");
            check(out.models[0].value.flags == 3 && out.models[0].value.targets == std::array<int, 2>{-1, -1} &&
                      out.models[0].value.target_kinds == std::array<int, 2>{0, 0} &&
                      out.models[0].value.crosspoints == std::array<int, 2>{-1, -1},
                  "canonical Line writer masks transient flags and writes null tagged references");
            check(out.vertices[0].index == 0 && out.scales[0].index == 3 &&
                      out.vertices[0].value.subcurves == std::vector<int>{0, -1, 0} &&
                      out.scales[1].suffix == Bytes{0xa7},
                  "pool output is packed-ID order while pointer occurrences and record suffixes retain ownership");
            check(modal_detail::data_same(loaded, before),
                  "pure canonical save leaves every live vector field and hint unchanged");
            const auto reopened = decode_cel(saved);
            check(decode_vector_line_archive(reopened.layers[0]).high_water[0] == 1 &&
                      record(decode_vector_line_archive(reopened.layers[0]).scales, 7).parameter_bits == 0x3f800000,
                  "reopen performs fresh load H and endpoint reconstruction once");
            const auto stable = encode_cel(reopened);
            check(encode_cel(decode_cel(stable)) == stable,
                  "loaded canonical save reaches a stable byte representation");
        }
}
void paint_matrix() {
    for (unsigned family : {0x21200000u, 0x20800000u}) {
        auto d = decode_cel(pure_clear_research_v2::source(32, 0x21110001, pure_clear_research_v2::Case::NoMark));
        auto& l = d.layers[0];
        l.family = family;
        auto a = decode_vector_paint_archive(l);
        a.base.high_water.fill(999);
        a.face_high_water.fill(999);
        for (auto& m : a.base.models) {
            m.value.flags |= 0xf0000000u;
            for (unsigned i = 0; i < 2; ++i)
                if (m.value.target_kinds[i])
                    m.value.target_kinds[i] = 9;
        }
        for (auto& f : a.faces)
            f.value.flags |= 0xabcd0000u;
        auto g = decode_vector_gradation(a.gradations[0].value);
        g.faces = {-19, 1, 1};
        g.flags = 0x98760001;
        a.gradations[0].value = encode_vector_gradation(g);
        auto t = decode_vector_texture(a.textures[0].value);
        t.faces = {-27, 2, 2};
        t.flags = 0x87650001;
        const auto image = t.offscreen, metadata = t.metadata;
        a.textures[0].value = encode_vector_texture(t);
        a.regions[0].value.faces = {-77, 0, 1, 2, 0};
        std::ranges::reverse(a.faces);
        l.specific = encode_vector_paint_archive(a);
        const auto input = wire(d);
        check(encode_vector_paint_archive(decode_vector_paint_archive(raw_owner(input))) == l.specific,
              "raw Paint codec retains complete noncanonical known leaves");
        auto loaded = decode_cel(input);
        loaded.layers[0].runtime_vector_face_colors = std::make_shared<const std::map<int, std::uint64_t>>(
            std::map<int, std::uint64_t>{{1, 0x123456789abcdef0ull}, {2, 0xffff111122223333ull}});
        const auto before = modal_detail::frozen(loaded, {});
        const auto saved = encode_cel(loaded);
        const auto out = decode_vector_paint_archive(raw_owner(saved));
        check(out.base.high_water == std::array<int, 6>{6, -1, 5, 5, -1, 0} &&
                  out.face_high_water == std::array<int, 6>{1, 1, 2, 1, 0, 0},
              "Paint load rebuilds all twelve H lanes independently");
        check(out.faces[0].index == 0 && out.faces[0].value.flags == 1 && out.faces[1].value.flags == 2 &&
                  out.faces[2].value.flags == 4 && out.base.models[0].value.flags == 0x43,
              "canonical Paint masks flags without changing material discriminator");
        check(out.base.models[0].value.target_kinds[1] == 1 &&
                  out.regions[0].value.faces == std::vector<int>{-1, 0, 1, 2, 0},
              "canonical tagged Region and nullable repeated Face nodes retain meaning and order");
        const auto gradient = decode_vector_gradation(out.gradations[0].value);
        const auto texture = decode_vector_texture(out.textures[0].value);
        check(gradient.flags == 1 && gradient.faces == std::vector<int>{-1, 1, 1} &&
                  gradient.minor_ratio_bits == 0x7fc12345,
              "Gradation masks flags and pointers while retaining raw Float32 bits");
        check(texture.flags == 1 && texture.faces == std::vector<int>{-1, 2, 2} && texture.offscreen == image &&
                  texture.metadata == metadata,
              "Texture canonical fields preserve framed image, raw RCString and padding without Optimize");
        g.flags = 1;
        g.faces = {-1, 1, 1};
        t.flags = 1;
        t.faces = {-1, 2, 2};
        check(
            gradient == g && texture == t,
            "all Gradation endpoints and Texture transforms, image, metadata and suffix fields survive write normalization");
        check(modal_detail::data_same(loaded, before),
              "Paint save preserves transient flags and live non-solid colors");
    }
}
void extensions() {
    for (bool shape : {false, true}) {
        const auto input = retas_test::vector_extension_fixture(shape);
        auto raw = raw_owner(input);
        check((shape ? encode_vector_shape_archive(decode_vector_shape_archive(raw))
                     : encode_vector_ruler_archive(decode_vector_ruler_archive(raw))) == raw.specific,
              "raw extension codec retains preallocation H and original record order");
        const auto d = decode_cel(input);
        check((shape ? decode_vector_shape_archive(d.layers[0]).high_water
                     : decode_vector_ruler_archive(d.layers[0]).high_water) == 64,
              "loaded extension H comes from sparse active IDs");
        const auto saved = encode_cel(d);
        raw = raw_owner(saved);
        if (shape) {
            const auto a = decode_vector_shape_archive(raw);
            check(a.shapes[0].index == 2 && a.shapes[1].index == 64 && a.shapes[0].value.flags == 1 &&
                      a.shapes[0].value.line == -1 && a.shapes[0].value.angle_bits == 0x44340000,
                  "Shape writer sorts identities, masks flags and normalizes nullable Line only");
        } else {
            const auto a = decode_vector_ruler_archive(raw);
            check(a.rulers[0].index == 2 && a.rulers[1].index == 64 && a.rulers[0].value.flags == 0x00f00001 &&
                      a.rulers[0].value.angle_bits == 0x44340000,
                  "Ruler writer uses distinct00f0ffff mask without wrapping raw angle");
        }
        check(encode_cel(decode_cel(saved)) == saved, "canonical extension save/reopen is stable");
    }
}
void positions_and_save() {
    auto d = decode_cel(retas_test::vector_paint_fixture());
    auto& owner = d.layers[0];
    const auto nan = std::bit_cast<double>(0x7ff8000000000042ull);
    owner.common.position = {Length{nan, -2, nan}, Length{-0.0, 7, INFINITY}};
    owner.planes[0].common.position = {Length{12, -2, -5}, Length{4, 3, -0.0}};
    auto a = decode_vector_paint_archive(owner);
    a.border.common.position[0] = {23, -2, -1};
    a.faces[0].value.flags |= 0x12340000;
    owner.specific = encode_vector_paint_archive(a);
    const auto input = wire(d);
    auto loaded = decode_cel(input);
    check(loaded.layers[0].common.position[0].unit == -1 && loaded.layers[0].common.position[0].reference == 0 &&
              std::bit_cast<std::uint64_t>(loaded.layers[0].common.position[0].value) == 0x7ff8000000000042ull &&
              std::isinf(loaded.layers[0].common.position[1].reference),
          "Common load uses native constructor and setter rules with unchanged value bits and positive infinity");
    check(loaded.layers[0].planes[0].common.position[0].unit == -1 &&
              loaded.layers[0].planes[0].common.position[0].reference == 0 &&
              decode_vector_paint_archive(loaded.layers[0]).border.common.position[0] == Length{23, -1, 0},
          "child and separate Border load apply the same Length rule");
    loaded.layers[0].common.position = {Length{0, -2, -7}, Length{0, -1, 0}};
    Document doc(loaded);
    const auto before = doc.data.layers[0].specific;
    const auto dir = std::filesystem::temp_directory_path() /
                     ("retas-canonical-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(dir);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{dir};
    const auto path = dir / "save.cel";
    doc.save(path);
    const auto saved = read_file(path);
    check(doc.data.layers[0].specific == before && doc.data.layers[0].common.position[0] == Length{0, -2, -7} &&
              doc.can_save_exact(),
          "Document save keeps live flags and Length while binding new saved bytes");
    check(raw_position(saved)[0] == Length{0, -2, -7} &&
              decode_vector_paint_archive(raw_owner(saved)).faces[0].value.flags == 1,
          "live edited Length is written as-is while writer masks Face flags");
    doc.save(dir / "raw.cel", SavePolicy::ExactRaw);
    check(read_file(dir / "raw.cel") == saved, "ExactRaw after canonical Document save reproduces the saved file");
    doc.data.layers[0].runtime_vector_high_water[0] =
        decode_vector_paint_archive(doc.data.layers[0]).base.high_water[0];
    check(doc.can_save_exact(), "materializing an equivalent allocator hint preserves ExactRaw eligibility");
    doc.data.layers[0].runtime_vector_high_water[0] = 100;
    check(!doc.can_save_exact(), "changing a serialized live allocator hint invalidates ExactRaw eligibility");
}
void released_extension_high() {
    for (bool shape : {false, true})
        for (bool sparse : {false, true}) {
            auto d = decode_cel(retas_test::vector_extension_fixture(shape));
            auto& l = d.layers[0];
            const int last = sparse ? 64 : 1;
            Writer topology, bundle, lines, paints, child;
            retas_test::vector_refs(topology, {});
            retas_test::vector_refs(topology, {});
            bundle.section(topology.data);
            if (shape) {
                VectorShapeArchive a;
                a.paint.base.high_water.fill(-1);
                a.paint.face_high_water.fill(-1);
                a.paint.border.common = l.common;
                a.paint.base.lines = {{0, {{}, 0x3f800000, 0xffff000000000000ull, {}}, {}}};
                a.paint.base.high_water[5] = 0;
                a.high_water = last;
                a.shapes = {{0, {-1, -1, 0, 0, 0, 0, 0, 0, 0}, {}}, {last, {0, -1, 0x10000, 0, 0, 0, 0, 0, 0}, {}}};
                l.specific = encode_vector_shape_archive(a);
                retas_test::vector_refs(bundle, {});
                child.section(bundle.data);
                retas_test::vector_refs(lines, {0});
                child.section(lines.data);
                for (int i = 0; i < 3; ++i)
                    retas_test::vector_refs(paints, {});
                child.section(paints.data);
            } else {
                VectorRulerArchive a;
                a.base.high_water.fill(-1);
                a.high_water = last;
                a.rulers = {{0, {-1, 4, 0, 0, 0, 0, 0, 0, 0, 0}, {}},
                            {last, {-1, 0x10004, 0, 0, 0, 0, 0, 0, 0, 0}, {}}};
                l.specific = encode_vector_ruler_archive(a);
                retas_test::vector_refs(lines, {});
                bundle.section(lines.data);
                child.section(bundle.data);
            }
            retas_test::vector_refs(child, {last});
            l.planes[0].specific = child.data;
            const auto source = l;
            auto remainder = l;
            std::uint64_t bytes = 512ull * 1024 * 1024, work = 128ull * 1024 * 1024;
            bool captured{};
            const auto payload = selection_detail::capture_extension_move(
                remainder, source, {0}, full_selection(32, 24), 144, bytes, work, captured);
            const int high = shape ? decode_vector_shape_archive(remainder).high_water
                                   : decode_vector_ruler_archive(remainder).high_water;
            check(
                captured && high == (sparse ? 64 : 0),
                "actual extension capture retains sparse live H or lowers contiguous highest slot by native cursor rule");
            check(source.specific == l.specific, "extension capture preserves immutable live input");
            d.layers[0] = remainder;
            const auto saved = raw_owner(encode_cel(d));
            check((shape ? decode_vector_shape_archive(saved).high_water
                         : decode_vector_ruler_archive(saved).high_water) == high,
                  "canonical writer preserves live extension release high-water");
            check((shape ? decode_vector_shape_archive(payload).high_water
                         : decode_vector_ruler_archive(payload).high_water) == 0,
                  "capture initializes fresh target allocator");
        }
}
void opaque_transport() {
    auto d = decode_cel(retas_test::vector_line_fixture());
    d.layers[0].specific.assign(32u * 1024 * 1024, 0);
    const auto input = wire(d);
    auto loaded = decode_cel(input);
    check(loaded.layers[0].specific == d.layers[0].specific && encode_cel(loaded, SavePolicy::ExactRaw, true) == input,
          "large malformed known-family payload remains loadable for ExactRaw transport");
    check(native_vector_detail::canonical_owner(loaded.layers[0]) == d.layers[0].specific,
          "invalid large typed envelope keeps raw canonical transport path");
    Layer outside;
    outside.family = 0x21200000u;
    outside.specific.assign(64u * 1024 * 1024 + 1, 0x5a);
    native_vector_detail::load_owner(outside);
    check(outside.specific.size() == 64u * 1024 * 1024 + 1 &&
              native_vector_detail::canonical_owner(outside) == outside.specific,
          "payload outside existing typed-codec wire domain bypasses both load and writer normalization");
}

}  // namespace
int main() {
    try {
        line_matrix();
        paint_matrix();
        extensions();
        positions_and_save();
        released_extension_high();
        opaque_transport();
        std::cout << checks << " vector canonical save checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
