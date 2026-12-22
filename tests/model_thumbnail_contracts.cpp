#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/model_thumbnail.hpp"
#include "retas/document.hpp"
#include "retas/image_codecs.hpp"
#include "retas/tga.hpp"
#include "retas/retas_resources.hpp"
#include "retas/pict.hpp"
#include <algorithm>
#include <array>
#include <cfenv>
#include <cstdlib>
#include <iostream>
#include <new>

namespace allocation_hook {
std::stop_source* stop{};
std::size_t cancel_size{}, forbidden_min{};
bool fired{};
}  // namespace allocation_hook
void* operator new(std::size_t n) {
    if (allocation_hook::forbidden_min && n >= allocation_hook::forbidden_min) {
        allocation_hook::fired = true;
        throw std::bad_alloc();
    }
    if (allocation_hook::stop && n == allocation_hook::cancel_size) {
        allocation_hook::fired = true;
        allocation_hook::stop->request_stop();
        allocation_hook::stop = nullptr;
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {
using namespace retas;
using Path = std::filesystem::path;
using Bgra = std::array<std::uint16_t, 4>;
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class E = std::exception, class F> void rejects(F action, const char* why) {
    bool caught{};
    try {
        action();
    } catch (const E&) {
        caught = true;
    }
    check(caught, why);
}
Bytes hex(const char* text) {
    const auto bytes = test_cli::unhex(text);
    return {bytes.begin(), bytes.end()};
}
Raster raster(int w, int h, int d, std::initializer_list<Bgra> values) {
    Raster image(w, h, d, 72);
    auto tile = std::make_shared<Bytes>(image.tile_bytes(), 0);
    image.tiles[{0, 0}] = tile;
    std::size_t n{};
    for (const auto& p : values) {
        const int x = int(n % w), y = int(n / w);
        const auto at = (std::size_t(y) * 256 + x) * (d / 8);
        ++n;
        for (int c = 0; c < d / 8; ++c)
            (*tile)[at + c] = d == 64 ? std::uint8_t(p[c / 2] >> (8 * (c % 2))) : std::uint8_t(p[c]);
    }
    return image;
}
void pixels(const Raster& image, std::initializer_list<Bgra> expected) {
    check(std::size_t(image.width) * image.height == expected.size(), "literal pixel count");
    std::size_t i{};
    for (const auto& p : expected) {
        const auto actual = image.pixel(int(i % image.width), int(i / image.width));
        ++i;
        check(actual == Pixel::rgba8(p[2], p[1], p[0], p[3]), "independent BGRA pixel literal");
    }
}
Bytes payload(int w, int h, int d, Bytes packets, int descriptor = 0) {
    Writer header(Endian::Little);
    header.u8(17);
    header.u8(99);
    header.u8(42);
    for (int i = 0; i < 9; ++i)
        header.u8(0xff);
    header.u16(std::uint16_t(w));
    header.u16(std::uint16_t(h));
    header.u8(std::uint8_t(d));
    header.u8(std::uint8_t(descriptor));
    header.raw(packets);
    return std::move(header.data);
}
void little(Bytes& bytes, std::size_t at, std::uint32_t value, unsigned n) {
    for (unsigned i = 0; i < n; ++i)
        bytes.at(at + i) = std::uint8_t(value >> (8 * i));
}
Bytes generic(const Bytes& thumb, bool canonical = true) {
    Bytes bytes = ascii("source!!");
    bytes.push_back(0xff);
    bytes.push_back(7);
    bytes.insert(bytes.end(), thumb.begin(), thumb.end());
    const auto at = bytes.size();
    bytes.resize(at + 0xa08);
    const auto magic = ascii("RETAS");
    std::copy(magic.begin(), magic.end(), bytes.begin() + std::ptrdiff_t(at));
    bytes[at + 5] = canonical ? 0 : 0xff;
    bytes[at + 6] = canonical ? 1 : 0xfe;
    bytes[at + 7] = canonical ? 0 : 0xfd;
    little(bytes, at + 8, 0xff07, 2);
    little(bytes, at + 10, std::uint32_t(thumb.size()), 4);
    little(bytes, at + 14, 8, 4);
    return bytes;
}
void fitting_and_sampling() {
    struct Fit {
        int w, h, dw, dh;
    };
    for (const auto& f : std::initializer_list<Fit>{{16, 9, 128, 72},
                                                    {2, 2, 96, 96},
                                                    {128, 95, 128, 96},
                                                    {127, 96, 128, 96},
                                                    {1000, 1, 128, 0},
                                                    {6272, 49, 128, 0},
                                                    {9, 16, 54, 96},
                                                    {1, 1000, 0, 96},
                                                    {128, 96, 128, 96},
                                                    {3, 2, 128, 86},
                                                    {7, 5, 128, 92},
                                                    {1, 1, 96, 96}})
        check(fit_model_thumbnail_size(f.w, f.h) == ModelThumbnailSize{f.dw, f.dh}, "independent RN53 fit literal");
    rejects<std::invalid_argument>([] { fit_model_thumbnail_size(0, 1); }, "fit rejects nonpositive source");
    const auto old = std::fegetround();
    check(std::fesetround(FE_DOWNWARD) == 0, "set test rounding");
    rejects<std::invalid_argument>([] { fit_model_thumbnail_size(16, 9); }, "fit rejects a changed FPU rounding mode");
    check(std::fesetround(old) == 0, "restore rounding");
    const auto a =
        raster(5, 1, 32, {{0, 1, 2, 3}, {10, 11, 12, 13}, {50, 51, 52, 53}, {90, 91, 92, 93}, {150, 151, 152, 153}});
    const auto down = make_model_thumbnail(a, {3, 1});
    pixels(*down.image, {{0, 1, 2, 3}, {30, 31, 32, 33}, {120, 121, 122, 123}});
    check(down.image->resolution == 144, "generated DPI uses144 rather than source72");
    pixels(*make_model_thumbnail(raster(3, 1, 32, {{0, 1, 2, 3}, {10, 11, 12, 13}, {50, 51, 52, 53}}), {5, 1}).image,
           {{0, 1, 2, 3}, {0, 1, 2, 3}, {10, 11, 12, 13}, {10, 11, 12, 13}, {50, 51, 52, 53}});
    pixels(*make_model_thumbnail(raster(2, 1, 32, {{200, 10, 100, 0}, {0, 110, 200, 255}}), {1, 1}).image,
           {{100, 60, 150, 127}});
    pixels(*make_model_thumbnail(raster(5, 1, 8, {{0}, {1}, {64}, {128}, {255}}), {3, 1}).image,
           {{0, 0, 0, 0}, {0, 0, 0, 32}, {0, 0, 0, 191}});
    pixels(*make_model_thumbnail(
                raster(5, 1, 24, {{0, 10, 20}, {10, 30, 50}, {50, 70, 90}, {90, 110, 130}, {150, 170, 190}}), {3, 1})
                .image,
           {{0, 10, 20, 255}, {30, 50, 70, 255}, {120, 140, 160, 255}});
    pixels(*make_model_thumbnail(raster(2, 1, 64, {{255, 511, 65535, 0}, {257, 513, 256, 65535}}), {1, 1}).image,
           {{0, 1, 128, 127}});
    pixels(*make_model_thumbnail(raster(3, 3, 32,
                                        {{0, 0, 0, 0},
                                         {1, 2, 3, 4},
                                         {2, 4, 6, 8},
                                         {10, 20, 30, 40},
                                         {11, 22, 33, 44},
                                         {12, 24, 36, 48},
                                         {20, 40, 60, 80},
                                         {21, 42, 63, 84},
                                         {22, 44, 66, 88}}),
                                 {2, 2})
                .image,
           {{0, 0, 0, 0}, {1, 3, 4, 6}, {15, 30, 45, 60}, {16, 33, 49, 66}});
    pixels(
        *make_model_thumbnail(
             raster(
                 2, 3, 32,
                 {{0, 0, 0, 0}, {1, 2, 3, 4}, {10, 20, 30, 40}, {11, 22, 33, 44}, {20, 40, 60, 80}, {21, 42, 63, 84}}),
             {3, 2})
             .image,
        {{0, 0, 0, 0}, {0, 0, 0, 0}, {1, 2, 3, 4}, {15, 30, 45, 60}, {15, 30, 45, 60}, {16, 32, 48, 64}});
    for (const int depth : {1, 2, 16})
        pixels(*make_model_thumbnail(Raster(1, 1, depth), {1, 1}).image, {{0, 0, 0, 0}});
    const auto empty = make_model_thumbnail(Raster(6272, 49));
    check(empty.width == 128 && empty.height == 0 && empty.depth == 32 && !empty.image,
          "zero extent is a present thumbnail");
    rejects<std::invalid_argument>([&] { encode_model_thumbnail(empty); },
                                   "zero generation cannot enter unsafe native encoding domain");
    auto bad = a;
    bad.tiles[{0, 0}] = nullptr;
    rejects<std::invalid_argument>([&] { make_model_thumbnail(bad, {1, 1}); }, "null source tile rejects");
    bad = a;
    bad.color_order = 4;
    rejects<std::invalid_argument>([&] { make_model_thumbnail(bad, {1, 1}); }, "wrong source order rejects");
    bad = a;
    bad.tiles[{2, 0}] = a.tiles.at({0, 0});
    rejects<std::invalid_argument>([&] { make_model_thumbnail(bad, {1, 1}); }, "out of range source backing rejects");
    rejects<std::invalid_argument>([&] { make_model_thumbnail(a, {129, 1}); },
                                   "target stays inside native root domain");
    const auto sparse = make_model_thumbnail(Raster(100000, 100000, 1), {1, 1});
    pixels(*sparse.image, {{0, 0, 0, 0}});
    CelFolderBudget memory{0, PTRDIFF_MAX - 262271};
    rejects<std::length_error>([&] { make_model_thumbnail(a, {1, 1}, {&memory, {}}); },
                               "shared memory budget charges a physical256 tile");
    CelFolderBudget work{UINT64_MAX, 0};
    rejects<std::length_error>([&] { make_model_thumbnail(a, {1, 1}, {&work, {}}); }, "shared work exhaustion rejects");
    std::stop_source cancelled;
    cancelled.request_stop();
    rejects([&] { make_model_thumbnail(a, {0, 0}, {nullptr, cancelled.get_token()}); }, "cancel precedes zero result");
}
void generic_reading() {
    const auto raw = payload(2, 2, 24, hex("01010203040506010708090a0b0c"));
    auto decoded = decode_model_thumbnail(raw);
    check(decoded && decoded->depth == 24 && decoded->image->resolution == 144,
          "fixed FF07 header ignores type/id/palette and sets144DPI");
    pixels(*decoded->image, {{7, 8, 9, 255}, {10, 11, 12, 255}, {1, 2, 3, 255}, {4, 5, 6, 255}});
    for (int descriptor : {8, 16, 32, 48, 255})
        check(!decode_model_thumbnail(payload(2, 2, 24, {}, descriptor)),
              "public wholeword depth rejects every nonzero descriptor before pixels");
    check(!decode_model_thumbnail(payload(2, 2, 16, {})), "unsupported depth returns null");
    pixels(*decode_model_thumbnail(payload(2, 1, 8, hex("8105")))->image, {{0, 0, 0, 250}, {0, 0, 0, 250}});
    pixels(*decode_model_thumbnail(payload(2, 1, 8, hex("010506")))->image, {{0, 0, 0, 255}, {0, 0, 0, 255}});
    pixels(*decode_model_thumbnail(payload(2, 2, 24, hex("02010203040506eeeff0010708090a0b0c")))->image,
           {{7, 8, 9, 255}, {10, 11, 12, 255}, {1, 2, 3, 255}, {4, 5, 6, 255}});
    pixels(*decode_model_thumbnail(payload(2, 2, 24, hex("82010203010708090a0b0c")))->image,
           {{7, 8, 9, 255}, {10, 11, 12, 255}, {1, 2, 3, 255}, {1, 2, 3, 255}});
    rejects<FormatError>([] { decode_model_thumbnail(payload(0, 1, 32, {})); },
                         "zero FF07 wire width is unsafe rather than normal empty");
    rejects<FormatError>([] { decode_model_thumbnail(payload(32768, 1, 32, {})); }, "signed FF07 width rejects");
    for (std::size_t n = 0; n < raw.size(); ++n)
        rejects<FormatError>([&] { decode_model_thumbnail(std::span(raw).first(n)); },
                             "every truncated raw fixture rejects");
    const auto container = ModelThumbnailContainer::Generic;
    auto file = generic(raw, false);
    check(read_model_thumbnail(file, container).has_value(), "reader accepts noncanonical native RETAS header");
    const auto dir = file.size() - 0xa08;
    little(file, dir + 18, 0xabcd, 2);
    little(file, dir + 20, 0xffffffff, 4);
    little(file, dir + 24, 0xffffffff, 4);
    check(read_model_thumbnail(file, container).has_value(), "malformed unrelated resource is ignored");
    little(file, dir + 18, 0xff07, 2);
    little(file, dir + 20, std::uint32_t(raw.size()), 4);
    little(file, dir + 24, 8, 4);
    check(read_model_thumbnail(file, container).has_value(), "later duplicate does not replace a valid first hit");
    little(file, dir + 14, 0xffffffff, 4);
    check(!read_model_thumbnail(file, container),
          "invalid first selected record returns null without duplicate fallback");
    file = generic(raw);
    file[8] = 0;
    check(!read_model_thumbnail(file, container), "selected BE record prefix mismatch returns null");
    file = generic(raw);
    const auto inside = file.size() - 0xa08 + 40;
    std::copy_n(file.begin() + 8, raw.size() + 2, file.begin() + std::ptrdiff_t(inside));
    little(file, file.size() - 0xa08 + 14, std::uint32_t(inside), 4);
    check(read_model_thumbnail(file, container).has_value(), "native resource range may overlap the directory");
    check(!read_model_thumbnail(Bytes(0xa08), container), "directory-only file is absent");
    const auto encoded = encode_model_thumbnail(*decoded);
    check(encoded[2] == 10 && encoded[16] == 32 && encoded[17] == 0, "export is canonical RLE32 descriptor0");
    pixels(*decode_model_thumbnail(encoded)->image,
           {{7, 8, 9, 255}, {10, 11, 12, 255}, {1, 2, 3, 255}, {4, 5, 6, 255}});
    const auto eight = decode_model_thumbnail(payload(2, 1, 8, hex("8105")));
    pixels(*decode_model_thumbnail(encode_model_thumbnail(*eight))->image, {{0, 0, 0, 250}, {0, 0, 0, 250}});
    const auto stored = store_model_thumbnail(ascii("source!!"), *decoded);
    check(std::equal(stored.begin(), stored.begin() + 8, ascii("source!!").begin()),
          "store retains original file prefix");
    pixels(*read_model_thumbnail(stored, container)->image,
           {{7, 8, 9, 255}, {10, 11, 12, 255}, {1, 2, 3, 255}, {4, 5, 6, 255}});
    rejects<FormatError>([&] { store_model_thumbnail(generic(raw, false), *decoded); },
                         "explicit rewrite uses canonical publication admission");
    std::stop_source cancelled;
    cancelled.request_stop();
    rejects([&] { read_model_thumbnail({}, container, {nullptr, cancelled.get_token()}); },
            "cancel before generic missing shortcut");
}
void cel_reading() {
    const auto fixture =
        hex("4343454c01000000002500010000001f0000001b010000000001000000010000002040620000000000000000000003");
    check(fixture.size() == 47, "independent CEL preview fixture size");
    auto bytes = fixture;
    bytes.insert(bytes.end(), {0xff, 0});
    auto image = read_model_thumbnail(bytes, ModelThumbnailContainer::Cel);
    check(image && image->width == 1 && image->height == 1 && image->depth == 32 && image->image->tiles.empty(),
          "CEL reads sparse key1 without Base/layers or later junk");
    bytes = fixture;
    bytes[1] = 'D';
    bytes[2] = 'G';
    bytes[3] = 'A';
    check(read_model_thumbnail(bytes, ModelThumbnailContainer::Dga).has_value(), "DGA matching magic reads preview");
    rejects<FormatError>([&] { read_model_thumbnail(bytes, ModelThumbnailContainer::Cel); },
                         "extension-selected CEL magic remains strict");
    bytes = fixture;
    bytes[11] = 2;
    check(!read_model_thumbnail(bytes, ModelThumbnailContainer::Cel), "missing key1 has no full image fallback");
    bytes = fixture;
    bytes.insert(bytes.begin() + 10, {0, 2, 0, 0, 0, 1, 0xff});
    bytes[9] += 7;
    check(read_model_thumbnail(bytes, ModelThumbnailContainer::Cel).has_value(),
          "nonmatching preview skips invalid offscreen content");
    bytes = fixture;
    bytes.insert(bytes.end(), {0, 1, 0xff});
    bytes[9] += 3;
    check(read_model_thumbnail(bytes, ModelThumbnailContainer::Cel).has_value(),
          "valid first key1 ignores corrupt later duplicate");
    bytes = fixture;
    bytes.insert(bytes.begin() + 10, {0, 1, 0, 0, 0, 1, 0xff});
    bytes[9] += 7;
    rejects<FormatError>([&] { read_model_thumbnail(bytes, ModelThumbnailContainer::Cel); },
                         "invalid first key1 does not fall through to good duplicate");
    rejects<FormatError>([] { read_model_thumbnail(hex("4343454c01000000000100"), ModelThumbnailContainer::Cel); },
                         "single trailing preview byte attempts u16 and rejects");
    for (std::size_t n = 0; n < fixture.size(); ++n)
        rejects([&] { read_model_thumbnail(std::span(fixture).first(n), ModelThumbnailContainer::Cel); },
                "every truncated CEL fixture rejects");
    Writer file;
    file.raw(ascii("CCEL"));
    file.u16(0x100);
    Writer preview;
    preview.u16(1);
    const auto source = raster(1, 1, 32, {{7, 9, 11, 13}});
    preview.raw(encode_offscreen(source));
    file.section(preview.data);
    const auto present = read_model_thumbnail(file.data, ModelThumbnailContainer::Cel);
    pixels(*present->image, {{7, 9, 11, 13}});
    check(present->image->resolution == 72, "CEL offscreen retains stored DPI");
    CelFolderBudget budget{UINT64_MAX - 100, 0};
    rejects<std::length_error>([&] { read_model_thumbnail(file.data, ModelThumbnailContainer::Cel, {&budget, {}}); },
                               "compressed preview work charged before decompression");
}
void delegated_boundaries() {
    const auto image = raster(1, 1, 32, {{1, 2, 3, 4}});
    const ModelThumbnail thumb{1, 1, 32, image};
    auto cancelled = [&](std::size_t size, auto action) {
        std::stop_source stop;
        allocation_hook::fired = false;
        allocation_hook::cancel_size = size;
        allocation_hook::stop = &stop;
        rejects([&] { action(stop.get_token()); }, "cancellation during delegated allocation rejects before returning");
        allocation_hook::stop = nullptr;
        check(allocation_hook::fired, "delegated allocation hook was actually reached");
    };
    cancelled(32, [&](std::stop_token stop) { encode_model_thumbnail(thumb, {nullptr, stop}); });
    Writer file;
    file.raw(ascii("CCEL"));
    file.u16(0x100);
    Writer preview;
    preview.u16(1);
    preview.raw(encode_offscreen(image));
    file.section(preview.data);
    cancelled(262144, [&](std::stop_token stop) {
        read_model_thumbnail(file.data, ModelThumbnailContainer::Cel, {nullptr, stop});
    });
    const Bytes source(100000, 0);
    cancelled(source.size(), [&](std::stop_token stop) { store_model_thumbnail(source, thumb, {nullptr, stop}); });
    // Canonical directory with individually valid but overlapping records.
    // A large payload allocation must never precede complete range checking.
    Bytes overlap(100000 + 0xa08, 0);
    const auto dir = overlap.size() - 0xa08;
    const auto magic = ascii("RETAS");
    std::copy(magic.begin(), magic.end(), overlap.begin() + std::ptrdiff_t(dir));
    overlap[dir + 6] = 1;
    for (unsigned i = 0; i < 2; ++i) {
        const auto key = 0x100 + i;
        overlap[8 + i * 2] = 1;
        overlap[9 + i * 2] = std::uint8_t(i);
        little(overlap, dir + 8 + i * 10, key, 2);
        little(overlap, dir + 10 + i * 10, 90000, 4);
        little(overlap, dir + 14 + i * 10, 8 + i * 2, 4);
    }
    allocation_hook::fired = false;
    allocation_hook::forbidden_min = 90000;
    rejects<FormatError>([&] { decode_retas_resource_archive(overlap); }, "overlap rejects before copying payloads");
    allocation_hook::forbidden_min = 0;
    check(!allocation_hook::fired, "resource preflight made no large payload copy");
}
void source_decoders() {
    const auto image = raster(1, 1, 32, {{51, 34, 17, 68}});
    for (const auto& [name, bytes] :
         std::initializer_list<std::pair<const char*, Bytes>>{{".bmp", encode_bmp(image, false)},
                                                              {".tga", encode_tga(image, {true, 32})},
                                                              {".tif", encode_tiff(image)},
                                                              {".sgi", encode_sgi(image)},
                                                              {".pic", encode_pic(image)},
                                                              {".pict", encode_pict(image)}}) {
        CelFolderBudget budget;
        const auto decoded = decode_model_thumbnail_source(bytes, name, {&budget, {}});
        pixels(decoded, {{51, 34, 17, 68}});
        check(budget.work > 0 && budget.allocation_bytes >= 262144, "fallback source decoder shares admission ledger");
        CelFolderBudget exhausted{0, PTRDIFF_MAX};
        rejects<std::length_error>([&] { decode_model_thumbnail_source(bytes, name, {&exhausted, {}}); },
                                   "fallback rejects exhausted memory before decoding");
    }
    // Independent minimal files for the formats without an encoder.
    Writer lif(Endian::Little);
    lif.u32(0x4c494646);
    lif.u32(0);
    lif.data.resize(52);
    lif.u32(1);
    lif.u32(1);
    lif.u32(32);
    lif.u32(5);
    lif.data.resize(112);
    lif.raw(hex("0044332211"));
    pixels(decode_model_thumbnail_source(lif.data, ".lif"), {{51, 34, 17, 68}});
    Writer psd;
    psd.u32(0x38425053);
    psd.u16(1);
    psd.data.resize(12);
    psd.u16(3);
    psd.u32(1);
    psd.u32(1);
    psd.u16(8);
    psd.u16(3);
    psd.u32(0);
    psd.u32(0);
    psd.u32(0);
    psd.u16(0);
    psd.raw(hex("112233"));
    pixels(decode_model_thumbnail_source(psd.data, ".psd"), {{51, 34, 17, 255}});
    Writer rla;
    rla.data.resize(740);
    rla.u32(744);
    for (const auto value : {17, 34, 51}) {
        rla.u16(2);
        rla.u8(0);
        rla.u8(std::uint8_t(value));
    }
    pixels(decode_model_thumbnail_source(rla.data, ".rla"), {{51, 34, 17, 255}});
    Writer skf, body;
    skf.u32(0x57534b46);
    skf.u16(4);
    skf.u16(1);
    skf.u16(1);
    body.f64(1);
    body.f64(1);
    body.i32(0);
    body.f64(1);
    body.f64(1);
    body.f64(1);
    body.f64(100);
    body.i32(0);
    for (int i = 0; i < 4; ++i)
        body.f64(0);
    body.data.resize(body.data.size() + 48 + 24);
    body.i32(0);
    body.i32(0);
    const auto packed = hex("789cfbff9f34000093d42fd1");
    for (int i = 0; i < 2; ++i) {
        body.u32(std::uint32_t(packed.size()));
        body.raw(packed);
    }
    body.data.resize(body.data.size() + 8);
    body.i32(100);
    body.i32(100);
    body.i32(1);
    body.i32(1);
    skf.section(body.data);
    pixels(decode_model_thumbnail_source(skf.data, ".skf"), {{255, 255, 255, 0}});
    // The compressed80Mpx LIF header must reject without attempting scratch
    // or dense tile allocation; the payload is intentionally absent.
    Bytes huge_lif = lif.data;
    little(huge_lif, 4, 0x10000, 4);
    little(huge_lif, 52, 10000, 4);
    little(huge_lif, 56, 8000, 4);
    allocation_hook::fired = false;
    allocation_hook::forbidden_min = 1000000;
    rejects<FormatError>([&] { decode_model_thumbnail_source(huge_lif, ".lif"); },
                         "large compressed LIF rejects in preflight");
    allocation_hook::forbidden_min = 0;
    check(!allocation_hook::fired, "large LIF preflight allocates no scratch");
    const auto pict = encode_pict(image);
    std::optional<PictReadContext> holder(std::in_place);
    std::array<unsigned char, 4096> capture{};
    capture.back() = 77;
    int admissions{};
    holder->admit = [&, capture](std::uint64_t, std::size_t) {
        if (!admissions++)
            holder.reset();
        check(capture.back() == 77, "PICT callback owns its frozen capture after caller holder destruction");
    };
    pixels(decode_pict(pict, *holder), {{51, 34, 17, 68}});
    check(admissions > 1 && !holder, "PICT continues using its callback snapshot");
    CelFolderBudget budget{UINT64_MAX - pict.size() - 1, 0};
    rejects<std::length_error>([&] { decode_model_thumbnail_source(pict, ".pict", {&budget, {}}); },
                               "PICT callback shares work admission");
    check(budget.allocation_bytes >= 262144, "PICT work exhaustion occurs after frame callback admission");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { decode_model_thumbnail_source(psd.data, ".psd", {nullptr, stop.get_token()}); },
            "fallback cancellation precedes header/decode");
}
void cli(const std::string& executable, const Path& parent) {
    const auto q = [](const Path& p) { return std::string(p.string()); };
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto process = test_cli::invoke(executable, args);
        check((process.code == 0) == success, process.error.c_str());
        const auto bytes = process.out;
        if (!success) {
            check(bytes.empty(), "failed CLI publishes no JSON");
            return nlohmann::json{};
        }
        const auto json = nlohmann::json::parse(bytes);
        check(json.is_object(), "CLI emits complete JSON");
        return json;
    };
    const auto input = parent / "source.tga", output = parent / "thumb.tga", store = parent / "stored.tga";
    const auto source = raster(16, 9, 32, {{200, 10, 100, 0}});
    const auto original = encode_tga(source, {true, 32});
    write_file_atomic(input, original);
    const auto info = run({q(input), "-", "model-thumbnail-info"});
    check(info["source"] == "generated" && info["width"] == 128 && info["height"] == 72 && !info["empty"].get<bool>(),
          "CLI generation fits native box");
    check(read_file(input) == original, "inspection leaves source file unchanged");
    run({q(input), q(output), "model-thumbnail"});
    const auto thumb = decode_model_thumbnail(read_file(output));
    check(thumb && thumb->width == 128 && thumb->height == 72, "CLI publishes readable FF07 payload");
    run({q(input), q(store), "model-thumbnail-store"});
    check(read_file(input) == original, "store explicit output leaves source unchanged");
    check(run({q(store), "-", "model-thumbnail-info"})["source"] == "ff07",
          "CLI reopens stored resource before full decoder");
    const auto first_store = read_file(store);
    run({q(store), q(store), "model-thumbnail-store"});
    check(read_file(store) == first_store, "valid existing FF07 is retained byte for byte on same-path store");
    const auto unknown = parent / "source.unknown";
    write_file_atomic(unknown, generic(payload(2, 1, 8, hex("8105")), false));
    check(run({q(unknown), "-", "model-thumbnail-info"})["depth"] == 8,
          "FF07 works without a full decoder for the source extension");
    run({q(unknown), q(store), "model-thumbnail-store"});
    check(read_file(store) == read_file(unknown), "valid noncanonical resources copy without canonical rewrite");
    const auto cel = parent / "source.cel";
    write_file_atomic(
        cel, hex("4343454c01000000002500010000001f0000001b010000000001000000010000002040620000000000000000000003ffff"));
    check(run({q(cel), "-", "model-thumbnail-info"})["source"] == "cel-preview",
          "CLI CEL quick read ignores full archive body");
    run({q(cel), q(output), "model-thumbnail"});
    const auto before = read_file(output);
    run({q(cel), q(output), "model-thumbnail-store"}, false);
    check(read_file(output) == before, "rejected CEL store preserves prior output");
    const auto zero = parent / "zero.tga";
    write_file_atomic(zero, encode_tga(Raster(1000, 1), {true, 32}));
    check(run({q(zero), "-", "model-thumbnail-info"})["empty"].get<bool>(), "CLI represents generated zero extent");
    run({q(zero), q(output), "model-thumbnail"}, false);
    check(read_file(output) == before, "zero export preserves prior artifact");
    run({q(input), q(output), "model-thumbnail-info"}, false);
    run({q(input), "-", "model-thumbnail"}, false);
    run({q(input), q(output), "model-thumbnail", "--layer", "0"}, false);
    const auto invalid = parent / "invalid.tga";
    write_file_atomic(invalid, ascii("bad"));
    run({q(invalid), q(output), "model-thumbnail-store"}, false);
    check(read_file(output) == before, "decode error preserves prior artifact");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        fitting_and_sampling();
        generic_reading();
        cel_reading();
        delegated_boundaries();
        source_decoders();
        test_cli::TemporaryDirectory temp;
        if (argc > 1)
            cli(test_cli::executable(argv[1]), temp.path());
        std::cout << checks << " model thumbnail checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        allocation_hook::stop = nullptr;
        allocation_hook::forbidden_min = 0;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
