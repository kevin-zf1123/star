#include "retas/document.hpp"
#include "retas/layer_plane.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "native_storage_fixture.hpp"
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <chrono>

namespace {
using namespace retas;
long fail_after = -1;
Bytes* mutate_backing{};
int tile_trigger{};
int checks{};
thread_local Document* late_document{};
thread_local std::size_t late_allocation{};
thread_local bool measuring_save{};
thread_local int late_hits{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
Raster raster(int depth, int w = 1, int h = 1) {
    Raster r(w, h, depth);
    r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes());
    return r;
}
std::vector<Raster> vectors(bool keep) {
    std::vector<Raster> result;
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto r = raster(depth);
        auto& b = *r.tiles.at({0, 0});
        if (depth == 1)
            b[0] = keep ? 0x81 : 1;
        else if (depth == 2)
            b[0] = keep ? 0x41 : 1;
        else if (depth == 8) {
            b[0] = keep ? 1 : 0;
            b[1] = 99;
        } else if (depth == 16) {
            b[0] = keep ? 1 : 0;
            b[1] = 127;
            b[2] = 99;
        } else if (depth == 24) {
            if (keep)
                b[0] = b[1] = b[2] = 255;
            b[3] = 99;
        } else if (depth == 32) {
            b[0] = 0x12;
            b[1] = 0x34;
            b[2] = 0x56;
            b[3] = keep ? 1 : 0;
            b[7] = 99;
        } else {
            b[0] = 1;
            b[1] = 0x12;
            b[2] = 3;
            b[3] = 0x34;
            b[4] = 5;
            b[5] = 0x56;
            b[6] = keep ? 1 : 0;
            b[14] = 99;
        }
        b.back() = 0xab;
        result.push_back(std::move(r));
    }
    return result;
}
void drawing_plane_compression() {
    auto d = make_document(64, 64, 32, 144);
    d.dga = true;
    d.layers = {make_stylos_vector_drawing_layer(d.base, default_application_preferences())};
    auto& owner = d.layers.front();
    auto detail = make_plane(owner, 0x11240001, ascii("Detail"), 0xffff000000000000ull);
    auto ink = std::make_shared<Bytes>(detail.raster->tile_bytes(), 0);
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 200; ++x)
            if ((x + y) % 7 < 3)
                (*ink)[32 * y + x / 8] |= std::uint8_t(0x80u >> (x % 8));
    detail.raster->tiles[{0, 0}] = ink;
    const Bytes suffix{0x61, 0x65};
    const auto payload = [&](int level) {
        auto bytes = encode_offscreen(*detail.raster, level);
        bytes.insert(bytes.end(), suffix.begin(), suffix.end());
        return bytes;
    };
    detail.specific = payload(1);
    const auto expected = payload(-1);
    check(detail.specific != expected, "the input Detail backing uses a distinguishable compression level");
    owner.planes.push_back(detail);
    const auto saved = [&](std::optional<int> level) {
        return decode_cel(encode_cel(d, SavePolicy::LegacyCanonical, false, level, NativePreviewOptions{true, true}));
    };
    const auto low = saved(1), high = saved(9), implicit = saved({});
    for (const auto* file : {&low, &high, &implicit}) {
        const auto& plane = file->layers.front().planes.back();
        check(plane.specific == expected && plane.raster->same_pixels(*detail.raster),
              "canonical DGA regenerates the Detail backing with the writer default and retains its suffix");
    }
    check(low.preview != high.preview, "the DGA preview honors the requested compression level");
}
void direct() {
    for (bool keep : {false, true})
        for (auto r : vectors(keep)) {
            const auto backing = r.tiles.at({0, 0});
            const auto original = *backing;
            auto separate = r;
            check(r.optimize_storage() != keep, "Native Optimize changes topology iff logical material is empty");
            check(r.tiles.empty() != keep && *backing == original && separate.tiles.at({0, 0}) == backing,
                  "Optimize preserves all survivor/alias bytes and never changes shared backing");
            const auto encoded = encode_offscreen(separate);
            Reader input(encoded);
            auto decoded = decode_offscreen(input);
            check(decoded.tiles.empty() != keep, "Canonical offscreen encoder applies native logical Optimize");
            if (keep)
                check(*decoded.tiles.at({0, 0}) == original,
                      "Surviving offscreen encoding retains full physical padding bytes");
            check(separate.tiles.size() == 1 && *separate.tiles.at({0, 0}) == original,
                  "Pure offscreen encoder leaves caller storage unchanged");
        }
    for (const std::array<int, 2> dims : {std::array<int, 2>{256, 256}, {255, 256}, {256, 255}}) {
        auto r = raster(2, dims[0], dims[1]);
        (*r.tiles.at({0, 0}))[0] = 0x40;
        const bool keep = dims[0] != 256 || dims[1] != 256;
        r.optimize_storage();
        check(r.tiles.empty() != keep, "Code1 is empty only in native Optimize2 complete-tile branch");
    }
    auto empty = raster(8);
    empty.tiles.emplace(TileCoord{1, 0}, nullptr);
    const auto before = empty.tiles;
    rejects([&] { empty.optimize_storage(); }, "Malformed later tile refuses before any node deletion");
    check(empty.tiles == before, "Malformed Optimize leaves complete original topology");
    auto unsupported = raster(32);
    unsupported.color_order = 4;
    check(!unsupported.optimize_storage() && unsupported.tiles.size() == 1,
          "Unmodeled high-depth order is retained without reinterpretation");
    auto low_order = raster(8);
    low_order.color_order = 9;
    check(low_order.optimize_storage() && low_order.color_order == 9,
          "Raw low-depth packing is independent of retained archive order field");
    Raster sparse(769, 1, 8);
    sparse.tiles[{0, 0}] = std::make_shared<Bytes>(sparse.tile_bytes());
    sparse.tiles[{3, 0}] = std::make_shared<Bytes>(sparse.tile_bytes());
    (*sparse.tiles.at({3, 0}))[0] = 1;
    sparse.optimize_storage();
    check(sparse.tiles.size() == 1 && sparse.tiles.contains({3, 0}),
          "Optimize deletes only empty nodes and never materializes sparse holes");
}
void canonical_roundtrip(const std::filesystem::path& dir) {
    for (bool keep : {false, true})
        for (const auto& r : vectors(keep)) {
            const auto bytes = retas_test::raw_cel(r);
            auto decoded = decode_cel(bytes);
            const auto raw = *decoded.active_plane()->raster->tiles.at({0, 0});
            check(!decoded.active_plane()->pixels_changed && decoded.active_plane()->raster->tiles.size() == 1,
                  "Primitive CEL fixture retains unedited noncanonical physical backing");
            const auto encoded = encode_cel(decoded);
            auto saved = decode_cel(encoded);
            check(saved.active_plane()->raster->tiles.empty() != keep,
                  "Canonical CEL normalizes even an unedited offscreen");
            if (keep)
                check(*saved.active_plane()->raster->tiles.at({0, 0}) == raw &&
                          saved.active_plane()->specific == decoded.active_plane()->specific,
                      "Topology-surviving fast path preserves original offscreen extensions and full backing");
            else
                check(saved.active_plane()->specific.back() == 0xa3,
                      "Topology normalization preserves post-offscreen family extension");
            check(saved.active_plane()->suffix == Bytes{0xa4} && saved.layers[0].specific == Bytes{0xa6} &&
                      saved.trailing == Bytes{0xaa},
                  "Canonical Normalize preserves plane/owner/document opaque tails");
            check(decoded.active_plane()->raster->tiles.size() == 1 &&
                      *decoded.active_plane()->raster->tiles.at({0, 0}) == raw,
                  "Pure CEL encoding leaves live caller topology/backing unchanged");
            check(encode_cel(decoded, SavePolicy::ExactRaw, true) == bytes,
                  "Explicit ExactRaw preserves noncanonical input bytes");
            Document doc(decoded);
            const auto generation = doc.state_generation();
            const auto path = dir / ("native-" + std::to_string(r.depth) + (keep ? "-keep.cel" : "-empty.cel"));
            doc.save(path);
            check(doc.data.active_plane()->raster->tiles.empty() != keep && doc.state_generation() == generation + 1 &&
                      !doc.modified(),
                  "Successful live Save adopts native Optimize topology without adding a dirty revision");
            check(doc.can_save_exact() && doc.data.original && *doc.data.original == read_file(path),
                  "Optimized live Save adopts a matching immutable exact byte baseline");
            const auto exact = dir / ("exact-" + std::to_string(r.depth) + ".cel");
            doc.save(exact, SavePolicy::ExactRaw);
            check(read_file(exact) == read_file(path), "Subsequent ExactRaw writes accepted optimized baseline bytes");
            if (keep && r.depth == 32) {
                auto alias = doc.data.active_plane()->raster->tiles.at({0, 0});
                (*alias)[0] ^= 0x55;
                check(!doc.can_save_exact(),
                      "Saved immutable raw baseline cannot share externally mutable live backing");
            }
            if (!keep && r.depth == 24) {
                const auto file_bytes = read_file(path);
                Reader file(file_bytes);
                file.take(6);
                auto preview = file.section();
                check(preview.u16() == 1, "Save preview has native small discriminator");
                auto image = decode_offscreen(preview);
                check(image.pixel(0, 0) == Pixel::rgba8(255, 255, 255),
                      "Canonical preview is rendered after native24-bit black-node removal");
            }
        }
    auto input = vectors(true)[5];
    auto changed = decode_cel(retas_test::raw_cel(input));
    changed.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(7, 11, 13, 17));
    check(!changed.active_plane()->pixels_changed, "Live Raster editing fixture has no caller-maintained dirty flag");
    auto reopened = decode_cel(encode_cel(changed));
    check(reopened.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(7, 11, 13, 17),
          "Canonical Save writes actual live backing even when topology and caller dirty flag are unchanged");
    check(reopened.active_plane()->specific.back() == 0xa3,
          "Changed live backing rewrite preserves post-offscreen family extension");
}
void failure(const std::filesystem::path& dir) {
    const auto source = retas_test::raw_cel(vectors(false)[5]);
    const auto out = dir / "protected.cel";
    const Bytes protected_bytes{9, 8, 7};
    int failures{};
    bool complete{};
    for (long n = 0; n < 512; ++n) {
        Document doc(decode_cel(source));
        write_file_atomic(out, protected_bytes);
        const auto raw = *doc.data.active_plane()->raster->tiles.at({0, 0});
        const auto generation = doc.state_generation();
        try {
            fail_after = n;
            doc.save(out);
            fail_after = -1;
            complete = true;
            check(doc.data.active_plane()->raster->tiles.empty(),
                  "Uncancelled Save allocation sweep installs optimized candidate");
            break;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(doc.data.active_plane()->raster->tiles.size() == 1 &&
                      *doc.data.active_plane()->raster->tiles.at({0, 0}) == raw &&
                      doc.state_generation() == generation && doc.path.empty() && !doc.modified() &&
                      read_file(out) == protected_bytes,
                  "Every failed Save allocation preserves original live topology/path/dirty and protected file");
        }
    }
    check(complete && failures > 0, "Save allocation sweep reaches successful file and live publication");
    Document rejected(decode_cel(source));
    const auto generation = rejected.state_generation();
    rejects([&] { rejected.save(dir / "missing" / "out.cel"); },
            "Failed filesystem Save refuses optimized publication");
    check(rejected.data.active_plane()->raster->tiles.size() == 1 && rejected.state_generation() == generation &&
              !rejected.modified(),
          "Filesystem error leaves live noncanonical storage intact");
    Document stale(decode_cel(source));
    auto backing = stale.data.active_plane()->raster->tiles.at({0, 0});
    mutate_backing = backing.get();
    tile_trigger = 2;
    write_file_atomic(out, protected_bytes);
    rejects([&] { stale.save(out); }, "Mutable source backing changed after baseline capture invalidates candidate");
    mutate_backing = nullptr;
    check(stale.data.active_plane()->raster->tiles.size() == 1 && read_file(out) == protected_bytes &&
              !stale.modified(),
          "Stale Save candidate preserves foreign bytes and existing output without publication");
    // Identify the final allocation on this path with the active filesystem
    // implementation. Windows builds a wide file name, POSIX uses a byte path.
    const auto long_target = dir / (std::string(123, 'x') + ".cel");
    Document probe(decode_cel(source));
    write_file_atomic(long_target, protected_bytes);
    late_allocation = 0;
    measuring_save = true;
    probe.save(long_target);
    measuring_save = false;
    check(late_allocation > 0, "Save preparation must allocate a candidate");
    Document late(decode_cel(source));
    write_file_atomic(long_target, protected_bytes);
    bool mutation_rejected = false;
    {
        // Disarm before the assertion allocates an exception or the document
        // is destroyed, even if an unexpected allocator path is taken.
        struct Disarm {
            ~Disarm() { late_document = nullptr; }
        } disarm;
        late_document = &late;
        late_hits = 0;
        try {
            late.save(long_target);
        } catch (const std::logic_error& error) {
            mutation_rejected = std::string_view(error.what()) == "Document changed during save preparation";
        }
    }
    check(mutation_rejected, "Reentrant mutation in save preparation is rejected before final rename");
    check(late_hits == 1 && late.data.layers[0].common.opacity == 42 &&
              late.data.active_plane()->raster->tiles.size() == 1 && read_file(long_target) == protected_bytes,
          "Late Save guard preserves foreign metadata and original output without publishing optimized candidate");
}
}  // namespace
void* operator new(std::size_t n) {
    if (measuring_save)
        ++late_allocation;
    if (late_document && late_allocation && --late_allocation == 0) {
        ++late_hits;
        late_document->data.layers[0].common.opacity = 42;
    }
    if (n == 262144 && tile_trigger > 0 && --tile_trigger == 0 && mutate_backing)
        (*mutate_backing)[0] ^= 0x55;
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    const auto dir =
        std::filesystem::temp_directory_path() /
        ("retas-native-storage-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        std::filesystem::create_directory(dir);
        drawing_plane_compression();
        direct();
        canonical_roundtrip(dir);
        failure(dir);
        std::filesystem::remove_all(dir);
        std::cout << checks << " native storage contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        std::filesystem::remove_all(dir);
        std::cerr << "Native storage contract " << checks << " failed: " << e.what() << '\n';
        return 1;
    }
}
