#include "movie_writer.hpp"
#include "../../canvas/parallel.hpp"
#include <webp/encode.h>
#include <webp/mux.h>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>

namespace retas::studio::media {
namespace {
using Data = std::span<const std::uint8_t>;
using RGB = std::array<std::uint8_t, 3>;
void put(std::ofstream& file, Data bytes) {
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    encoded(file.good());
}
void png_chunk(std::ofstream& stream, std::string_view tag, Data data) {
    encoded(data.size() <= UINT32_MAX && tag.size() == 4);
    Writer head;
    head.u32(unsigned(data.size()));
    head.raw(ascii(tag));
    auto checksum = crc32(0, head.data.data() + 4, 4);
    if (!data.empty())
        checksum = crc32(checksum, data.data(), unsigned(data.size()));
    put(stream, head.data);
    put(stream, data);
    Writer tail;
    tail.u32(unsigned(checksum));
    put(stream, tail.data);
}
class AnimationWriter : public MovieWriter {
    std::size_t seen{}, begin{};
    Bytes pending;

protected:
    MovieSpec spec;
    std::stop_token stop;
    std::ofstream output;
    virtual void frame(Data, std::size_t, std::size_t) = 0;
    virtual void end() = 0;
    std::uint64_t clock(std::size_t i, unsigned rate) const {
        return (std::uint64_t(i) * rate + spec.fps / 2) / spec.fps;
    }

public:
    AnimationWriter(const std::filesystem::path& path, MovieSpec s, std::stop_token t)
        : spec(std::move(s)), stop(t), output(path, std::ios::binary | std::ios::trunc) {
        encoded(output.good() && spec.fps <= 1000 && !spec.audio &&
                std::uint64_t(spec.width) * spec.height <= 128 * 1024 * 1024);
    }
    void append(Data rgba, bool hold) final {
        poll_export(stop);
        encoded(seen < spec.count && rgba.size() == std::size_t(spec.width) * spec.height * 4);
        // One coded image per held exposure. Cumulative timestamps retain
        // fractional frame times at 24 fps without per-frame drift.
        if (!hold || pending.empty() || seen - begin >= 60000) {
            if (!pending.empty())
                frame(pending, begin, seen);
            pending.assign(rgba.begin(), rgba.end());
            begin = seen;
        }
        ++seen;
    }
    void finish() final {
        encoded(seen == spec.count && !pending.empty());
        poll_export(stop);
        frame(pending, begin, seen);
        end();
        output.close();
        encoded(!output.fail());
    }
};
class APng final : public AnimationWriter {
    unsigned sequence{}, frames{};
    std::streampos control;
    void acTL() {
        Writer w;
        w.u32(frames);
        w.u32(0);
        png_chunk(output, "acTL", w.data);
    }
    void frame(Data rgba, std::size_t begin, std::size_t end) override {
        auto pitch = std::size_t(spec.width) * 4;
        Bytes raw(std::size_t(spec.height) * (pitch + 1));
        canvas::parallel_tiles(spec.height, spec.height >= 128, stop, [&](std::size_t y) {
            auto* in = rgba.data() + y * pitch;
            auto* out = raw.data() + y * (pitch + 1);
            *out++ = 1;
            std::copy_n(in, 4, out);
            for (std::size_t i = 4; i < pitch; ++i)
                out[i] = std::uint8_t(in[i] - in[i - 4]);
        });
        auto size = compressBound(uLong(raw.size()));
        const unsigned prefix = frames ? 4 : 0;
        Bytes data(size + prefix);
        const auto level = std::clamp<int>(int(spec.output.quality / 12), 1, 9);
        encoded(compress2(data.data() + prefix, &size, raw.data(), uLong(raw.size()), level) == Z_OK);
        data.resize(size + prefix);
        Writer fc;
        fc.u32(sequence++);
        fc.u32(spec.width);
        fc.u32(spec.height);
        fc.u32(0);
        fc.u32(0);
        fc.u16(std::uint16_t(end - begin));
        fc.u16(std::uint16_t(spec.fps));
        fc.u8(0);
        fc.u8(0);
        png_chunk(output, "fcTL", fc.data);
        if (frames) {
            for (int j = 0; j < 4; ++j)
                data[j] = std::uint8_t(sequence >> (24 - 8 * j));
            ++sequence;
        }
        png_chunk(output, frames ? "fdAT" : "IDAT", data);
        ++frames;
    }
    void end() override {
        png_chunk(output, "IEND", {});
        output.seekp(control);
        acTL();
    }

public:
    APng(const std::filesystem::path& file, MovieSpec s, std::stop_token t) : AnimationWriter(file, s, t) {
        put(output, Bytes{137, 80, 78, 71, 13, 10, 26, 10});
        Writer header;
        header.u32(s.width);
        header.u32(s.height);
        header.u8(8);
        header.u8(6);
        header.u8(0);
        header.u8(0);
        header.u8(0);
        png_chunk(output, "IHDR", header.data);
        control = output.tellp();
        acTL();
    }
};
class WebAnimation final : public AnimationWriter {
    std::unique_ptr<WebPAnimEncoder, decltype(&WebPAnimEncoderDelete)> encoder{nullptr, WebPAnimEncoderDelete};
    WebPConfig config{};
    int time(std::size_t position) {
        auto ms = clock(position, 1000);
        encoded(ms <= INT_MAX);
        return int(ms);
    }
    void frame(Data rgba, std::size_t start, std::size_t) override {
        WebPPicture image;
        encoded(WebPPictureInit(&image));
        struct Release {
            WebPPicture& image;
            ~Release() { WebPPictureFree(&image); }
        } release{image};
        image.use_argb = 1;
        image.width = spec.width;
        image.height = spec.height;
        encoded(WebPPictureImportRGBA(&image, rgba.data(), spec.width * 4));
        image.user_data = &stop;
        image.progress_hook = [](int, const WebPPicture* pic) -> int {
            return !static_cast<const std::stop_token*>(pic->user_data)->stop_requested();
        };
        encoded(WebPAnimEncoderAdd(encoder.get(), &image, time(start), &config));
    }
    void end() override {
        encoded(WebPAnimEncoderAdd(encoder.get(), nullptr, time(spec.count), nullptr));
        WebPData data{};
        struct Free {
            WebPData& bytes;
            ~Free() { WebPDataClear(&bytes); }
        } release{data};
        encoded(WebPAnimEncoderAssemble(encoder.get(), &data));
        put(output, Data(data.bytes, data.size));
    }

public:
    WebAnimation(const std::filesystem::path& path, MovieSpec s, std::stop_token token)
        : AnimationWriter(path, s, token) {
        WebPAnimEncoderOptions settings;
        encoded(WebPAnimEncoderOptionsInit(&settings) && WebPConfigInit(&config));
        settings.anim_params.loop_count = 0;
        settings.anim_params.bgcolor = 0;
        config.lossless = s.output.lossless;
        config.quality = float(s.output.quality);
        config.method = 2;
        config.thread_level = 1;
        encoded(WebPValidateConfig(&config));
        encoder.reset(WebPAnimEncoderNew(s.width, s.height, &settings));
        encoded(bool(encoder));
    }
};
// Quantize in a bounded RGB histogram. Retain each occupied bin's average
// rather than replacing pure line colors by the bin centre.
struct Palette {
    struct Bin {
        std::uint64_t r{}, g{}, b{};
        unsigned count{};
        std::uint8_t index{};
    };
    std::vector<Bin> bins = std::vector<Bin>(32768);
    std::array<RGB, 256> colors{};
    static unsigned key(const std::uint8_t* p) {
        return (unsigned(p[0] >> 3) << 10) | (unsigned(p[1] >> 3) << 5) | (p[2] >> 3);
    }
    explicit Palette(Data pixels) {
        std::vector<unsigned> used;
        for (std::size_t k = 0; k < pixels.size(); k += 4) {
            auto p = pixels.data() + k;
            if (p[3] < 128)
                continue;
            auto id = key(p);
            auto& b = bins[id];
            if (!b.count++)
                used.push_back(id);
            b.r += p[0];
            b.g += p[1];
            b.b += p[2];
        }
        if (used.empty())
            return;
        struct Range {
            std::size_t first, last;
            unsigned shift;
            std::uint64_t score;
        };
        auto box = [&](std::size_t a, std::size_t b) {
            Range out{a, b, 0, 0};
            std::uint64_t count = 0;
            unsigned lo[] = {32, 32, 32}, hi[] = {0, 0, 0};
            for (auto i = a; i < b; ++i) {
                unsigned id = used[i];
                count += bins[id].count;
                for (unsigned c = 0; c < 3; ++c) {
                    unsigned v = id >> (5 * c) & 31u;
                    lo[c] = std::min(lo[c], v);
                    hi[c] = std::max(hi[c], v);
                }
            }
            for (unsigned c = 0; c < 3; ++c) {
                auto v = (hi[c] - lo[c]) * (hi[c] - lo[c]) * count;
                if (v > out.score) {
                    out.score = v;
                    out.shift = 5 * c;
                }
            }
            return out;
        };
        std::vector<Range> regions{box(0, used.size())};
        while (regions.size() < 255) {
            auto n = std::ranges::max_element(regions, {}, &Range::score);
            if (!n->score)
                break;
            auto a = n->first, b = n->last, mid = (a + b) / 2;
            std::nth_element(used.begin() + a, used.begin() + mid, used.begin() + b, [&](unsigned x, unsigned y) {
                auto key = [&](unsigned z) { return ((z >> n->shift & 31u) << 16) | z; };
                return key(x) < key(y);
            });
            *n = box(a, mid);
            regions.push_back(box(mid, b));
        }
        unsigned palette = 1;
        for (auto& r : regions) {
            Bin sum;
            for (auto i = r.first; i < r.last; ++i) {
                auto& b = bins[used[i]];
                b.index = std::uint8_t(palette);
                sum.r += b.r;
                sum.g += b.g;
                sum.b += b.b;
                sum.count += b.count;
            }
            auto mean = [&](std::uint64_t n) { return std::uint8_t((n + sum.count / 2) / sum.count); };
            colors[palette++] = {mean(sum.r), mean(sum.g), mean(sum.b)};
        }
    }
    unsigned index(const std::uint8_t* p) const { return p[3] < 128 ? 0 : bins[key(p)].index; }
};
class Gif final : public AnimationWriter {
    void frame(Data data, std::size_t begin, std::size_t end) override {
        Palette palette(data);
        Writer h(Endian::Little);
        auto duration = std::max<std::uint64_t>(1, clock(end, 100) - clock(begin, 100));
        encoded(duration <= 65535);
        h.raw(Bytes{0x21, 0xf9, 4, 9});
        h.u16(std::uint16_t(duration));
        h.u8(0);
        h.u8(0);
        h.u8(0x2c);
        h.u32(0);
        h.u16(spec.width);
        h.u16(spec.height);
        h.u8(0x87);
        for (auto& value : palette.colors)
            h.raw(value);
        h.u8(8);
        put(output, h.data);
        // GIF LZW codes are packed least-significant bit first. The decoder
        // creates the corresponding dictionary entry one code later.
        constexpr unsigned clear = 256, done = 257;
        std::array<unsigned, 8192> table{};
        unsigned next = 258, width = 9, bits = 0, used = 0, n = 0;
        std::array<std::uint8_t, 256> block{};
        auto flush = [&] {
            if (n) {
                block[0] = std::uint8_t(n);
                put(output, Data(block).first(n + 1));
                n = 0;
            }
        };
        auto byte = [&](unsigned value) {
            block[++n] = std::uint8_t(value);
            if (n == 255)
                flush();
        };
        auto send = [&](unsigned code) {
            bits |= code << used;
            used += width;
            while (used >= 8) {
                byte(bits);
                bits >>= 8;
                used -= 8;
            }
            if (next == (1u << width) && width < 12)
                ++width;
        };
        send(clear);
        unsigned prefix = palette.index(data.data());
        for (std::size_t p = 4; p < data.size(); p += 4) {
            if (!(p & 0xfffff))
                poll_export(stop);
            auto c = palette.index(data.data() + p);
            unsigned key = (prefix << 8) | c;
            auto i = (key * 2654435761u) >> 19;
            while (table[i] && table[i] >> 12 != key)
                i = (i + 1) & 8191;
            if (table[i])
                prefix = table[i] & 4095;
            else {
                send(prefix);
                if (next < 4096)
                    table[i] = (key << 12) | next++;
                else {
                    send(clear);
                    table.fill(0);
                    next = 258;
                    width = 9;
                }
                prefix = c;
            }
        }
        send(prefix);
        send(done);
        if (used)
            byte(bits);
        flush();
        output.put(0);
    }
    void end() override { output.put(0x3b); }

public:
    Gif(const std::filesystem::path& path, MovieSpec s, std::stop_token t) : AnimationWriter(path, s, t) {
        Writer h(Endian::Little);
        h.raw(ascii("GIF89a"));
        h.u16(s.width);
        h.u16(s.height);
        h.u8(0x70);
        h.u8(0);
        h.u8(0);
        h.raw(Bytes{0x21, 0xff, 11});
        h.raw(ascii("NETSCAPE2.0"));
        h.raw(Bytes{3, 1, 0, 0, 0});
        put(output, h.data);
    }
};
}  // namespace
std::unique_ptr<MovieWriter> animated_image_writer(const std::filesystem::path& path, MovieFormat format, MovieSpec s,
                                                   std::stop_token t) {
    switch (format) {
    case MovieFormat::Gif:
        return std::make_unique<Gif>(path, s, t);
    case MovieFormat::APng:
        return std::make_unique<APng>(path, s, t);
    case MovieFormat::WebP:
        return std::make_unique<WebAnimation>(path, s, t);
    default:
        throw std::invalid_argument("movie.format_error");
    }
}
}  // namespace retas::studio::media
