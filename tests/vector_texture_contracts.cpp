#include "retas/vector_texture.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace {
using namespace retas;
int checks{};
bool reject_copy{}, attempted_copy{};
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
template <class F> void rejects(F f, const char* text) {
    bool failed = false;
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, text);
}
VectorTextureMaterial material(int depth = 32) {
    VectorTextureMaterial m;
    m.flags = 0xa5a50001;
    m.scale_x_bits = m.scale_y_bits = 0x41800000;
    m.image = Raster(2, 2, depth, 72);
    if (depth == 1) {
        auto tile = std::make_shared<Bytes>(8192, 0);
        (*tile)[0] = 0x80;
        (*tile)[32] = 0x40;
        m.image.tiles.emplace(TileCoord{}, tile);
    } else {
        m.image.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
        m.image.set_pixel(1, 0, Pixel::rgba8(0, 255, 0));
        m.image.set_pixel(0, 1, Pixel::rgba8(0, 0, 255));
        m.image.set_pixel(1, 1, Pixel::rgba8(255, 255, 255));
    }
    return m;
}
}  // namespace
void* operator new(std::size_t size) {
    if (reject_copy && size > 128U * 1024U) {
        attempted_copy = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        for (int depth : {32, 64}) {
            auto m = material(depth);
            const auto before = m;
            VectorTextureSampler sample(m);
            sample.admit_rectangle(-64, -64, 64, 64);
            check(sample.sample(0, 0) == Pixel::rgba8(255, 0, 0) && sample.sample(16, 0) == Pixel::rgba8(0, 255, 0),
                  "scale16 reads native embedded source columns");
            check(sample.sample(0, 16) == Pixel::rgba8(0, 0, 255) &&
                      sample.sample(16, 16) == Pixel::rgba8(255, 255, 255),
                  "scale16 reads embedded source rows");
            check(sample.sample(-1, 0) == Pixel::rgba8(255, 0, 0) && sample.sample(-16, 0) == Pixel::rgba8(0, 255, 0),
                  "negative transformed coordinate truncates before repeat modulo");
            check(sample.sample(32, 32) == Pixel::rgba8(255, 0, 0) &&
                      sample.sample(-32, -32) == Pixel::rgba8(255, 0, 0),
                  "repeat signed remainders wrap both axes");
            check(m == before, "sampler construction and queries preserve complete source material");
            m.flags = 2;
            m.origin_x = 4;
            VectorTextureSampler shifted(m);
            check(shifted.sample(0, 0) == Pixel::rgba8(255, 0, 0) && shifted.sample(24, 0) == Pixel::rgba8(0, 255, 0),
                  "originX4 uses truncation after negative translation");
            check(shifted.sample(-100, -100) == Pixel::rgba8(255, 0, 0) &&
                      shifted.sample(100, 100) == Pixel::rgba8(255, 255, 255),
                  "clamp addresses complete image bounds");
            m = before;
            m.scale_x_bits = 0xc1800000;
            VectorTextureSampler flipped(m);
            check(flipped.sample(16, 0) == Pixel::rgba8(0, 255, 0),
                  "finite negative scale retains signed inverse and repeat");
            m = before;
            m.shear_x_bits = 0x3f000000;
            VectorTextureSampler shear(m);
            check(shear.sample(16, 16) == Pixel::rgba8(0, 0, 255),
                  "shear is native direct coefficient before inverse scale");
            auto alias = m.image.tiles.begin()->second;
            VectorTextureSampler frozen(m);
            const auto old = frozen.sample(0, 0);
            alias->clear();
            m.image.tiles.clear();
            m.flags = 0;
            m.scale_x_bits = 0;
            check(frozen.sample(0, 0) == old && frozen.sample(16, 16) == Pixel::rgba8(0, 0, 255),
                  "private deep snapshot ignores writable tile, map and scalar aliases");
        }
        {
            auto m = material(1);
            VectorTextureSampler s(m);
            check(s.sample(0, 0) == Pixel{0, 0, 0, 65535} && s.sample(16, 0) == Pixel{0, 0, 0, 0},
                  "native1bit accessor distinguishes opaque black from all-zero transparent");
            check(s.sample(0, 16) == Pixel{0, 0, 0, 0} && s.sample(16, 16) == Pixel{0, 0, 0, 65535},
                  "one-bit native MSB-first source row stride32");
        }
        {
            auto m = material(64);
            m.image.set_pixel(0, 0, {0x12ab, 0x34cd, 0x56ef, 0x0180});
            VectorTextureSampler s(m);
            check(s.sample(0, 0) == Pixel{0x12ab, 0x34cd, 0x56ef, 0x0180},
                  "64-bit accessor retains every source WORD low bit");
        }
        {
            auto m = material();
            m.scale_x_bits = m.scale_y_bits = 0x3f800000;
            VectorTextureSampler s(m);
            check(s.sample(std::numeric_limits<int>::min(), 0) == Pixel::rgba8(255, 0, 0) &&
                      s.sample(std::numeric_limits<int>::max(), 0) == Pixel::rgba8(0, 255, 0),
                  "exact signed ftol endpoint integers remain valid before repeat modulo");
        }
        for (auto bits : {0x61e52ee0u, 0xe1e52ee0u}) {
            auto m = material();
            m.rotation_bits = bits;
            VectorTextureSampler s(m);
            s.admit_rectangle(0, 0, 32, 32);
            check(
                vector_texture_storage(m) > 0,
                "adjacent positive/negative angle below native C2 limit remains admissible without claiming x87 trig pixels");
        }
        for (auto bits : {0x61e52ee1u, 0xe1e52ee1u, 0x7149f2cau, 0xf149f2cau}) {
            auto m = material();
            m.rotation_bits = bits;
            attempted_copy = false;
            reject_copy = true;
            bool failed = false;
            try {
                VectorTextureSampler s(m);
            } catch (const std::invalid_argument&) {
                failed = true;
            } catch (...) {
                reject_copy = false;
                throw;
            }
            reject_copy = false;
            check(failed && !attempted_copy,
                  "C2 out-of-range angle rejects before any deep texture snapshot allocation");
        }
        for (int kind = 0; kind < 10; ++kind) {
            auto m = material();
            switch (kind) {
            case 0:
                m.flags = 3;
                break;
            case 1:
                m.scale_x_bits = 0;
                break;
            case 2:
                m.scale_y_bits = 0x80000000;
                break;
            case 3:
                m.rotation_bits = 0x7fc01234;
                break;
            case 4:
                m.shear_x_bits = 0x7f800000;
                break;
            case 5:
                m.image.tiles.clear();
                break;
            case 6:
                m.image.tiles.begin()->second.reset();
                break;
            case 7:
                m.image.tiles.begin()->second->pop_back();
                break;
            case 8:
                m.image.color_order = 1;
                break;
            case 9:
                m.origin_x = std::numeric_limits<int>::min();
                break;
            }
            attempted_copy = false;
            reject_copy = true;
            bool failed = false;
            try {
                VectorTextureSampler s(m);
            } catch (const std::invalid_argument&) {
                failed = true;
            } catch (...) {
                reject_copy = false;
                throw;
            }
            reject_copy = false;
            check(failed && !attempted_copy,
                  "unsupported scalar/image admission rejects before any large snapshot allocation");
        }
        {
            auto m = material();
            VectorTextureSampler s(m);
            rejects([&] { s.admit_rectangle(1, 0, 0, 0); }, "invalid query rectangle rejects");
            m.scale_x_bits = 1;
            VectorTextureSampler tiny(m);
            rejects([&] { tiny.admit_rectangle(0, 0, 32, 32); },
                    "tiny nonzero scale cannot admit overflowing cursor conversions");
            rejects([&] { (void)tiny.sample(32, 0); }, "public direct sample checks signed conversion before modulo");
            std::stop_source stop;
            stop.request_stop();
            rejects([&] { VectorTextureSampler cancelled(m, stop.get_token()); },
                    "pre-cancel publishes no texture snapshot");
        }
        std::cout << checks << " vector texture sampler checks passed\n";
    } catch (const std::exception& e) {
        reject_copy = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
