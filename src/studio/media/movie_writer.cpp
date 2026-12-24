#include "movie_writer.hpp"
#include "recording_codec.hpp"
#ifdef STAR_MOVIE_JPEG
#include "../../io/image/batch_image_native.h"
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace retas::studio::media {
std::string_view movie_extension(MovieFormat format) {
    switch (format) {
    case MovieFormat::Gif:
        return ".gif";
    case MovieFormat::APng:
        return ".apng";
    case MovieFormat::WebP:
        return ".webp";
    case MovieFormat::Mp4:
        return ".mp4";
    case MovieFormat::Avi:
        return ".avi";
    case MovieFormat::Mkv:
        return ".mkv";
    }
    throw std::invalid_argument("movie.format_error");
}

namespace {
using Path = std::filesystem::path;
using Data = std::span<const std::uint8_t>;
std::uint32_t narrow(std::uint64_t n) {
    if (n > UINT32_MAX)
        throw std::length_error("movie.too_large");
    return static_cast<std::uint32_t>(n);
}
struct Buffer : Bytes {
    void zeros(std::size_t n) { resize(size() + n); }
    void text(std::string_view s) { insert(end(), s.begin(), s.end()); }
    void data_from(Data s) { insert(end(), s.begin(), s.end()); }
    void le(std::uint32_t n, int bytes = 4) {
        for (int i = 0; i < bytes; ++i)
            push_back(std::uint8_t(n >> (8 * i)));
    }
    void be(std::uint64_t n, int bytes = 4) {
        while (bytes)
            push_back(std::uint8_t(n >> (8 * --bytes)));
    }
    void box(std::string_view type, Data payload) {
        be(narrow(payload.size() + 8));
        text(type);
        data_from(payload);
    }
};
class Sink {
    std::ofstream file;

public:
    explicit Sink(const Path& path) {
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path, std::ios::binary | std::ios::trunc);
    }
    std::uint64_t at() { return std::uint64_t(file.tellp()); }
    void write(Data data) {
        if (!data.empty())
            file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    }
    void tag(std::string_view s) { file.write(s.data(), std::streamsize(s.size())); }
    void patch(std::uint64_t where, Data value) {
        auto back = file.tellp();
        file.seekp(std::streamoff(where));
        write(value);
        file.seekp(back);
    }
    void close() { file.close(); }
};

// Intra-frame formats use one JPEG per frame and little-endian stereo PCM.
// A held exposure can reuse its compressed bytes, but has its own timeline entry.
class JpegMovie : public MovieWriter {
    std::stop_token stop;
    Bytes rgb;
    Buffer pcm;
    Bytes jpeg;
    int quality{94};

protected:
    MovieSpec spec;
    Sink file;
    std::size_t frame{};
    std::uint64_t samples{};
    virtual void packet(Data image, Data sound) = 0;
    virtual void trailer() = 0;

public:
    JpegMovie(const Path& path, MovieSpec format, std::stop_token token) : stop(token), spec(format), file(path) {}
    void append(Data rgba, bool hold) final {
        poll_export(stop);
        auto audio = spec.audio ? spec.audio(frame) : std::span<const float>{};
        encoded(frame < spec.count && rgba.size() == std::size_t(spec.width) * spec.height * 4 &&
                (audio.empty() != bool(spec.audio)));
        if (!hold || jpeg.empty()) {
#ifdef STAR_MOVIE_JPEG
            rgb.resize((rgba.size() / 4) * 3);
            for (std::size_t i = 0, j = 0; i < rgba.size(); i += 4, j += 3) {
                rgb[j] = rgba[i];
                rgb[j + 1] = rgba[i + 1];
                rgb[j + 2] = rgba[i + 2];
            }
            retas_image_buffer result{};
            // This is an encoder setting, independent of the artwork and its previews.
            if (spec.output.kbps && !frame) {
                const auto bpp = spec.output.kbps * 1000. / spec.fps / spec.width / spec.height;
                quality = std::clamp(int(60 + 18 * std::log2(std::max(.01, bpp))), 5, 98);
            }
            encoded(retas_write_jpeg(rgb.data(), spec.width, spec.height, quality, &result));
            if (spec.output.kbps && result.size) {
                const double ratio = spec.output.kbps * 125. / (spec.fps * double(result.size));
                quality = std::clamp(quality + std::clamp(int(std::round(9 * std::log2(ratio))), -12, 12), 1, 99);
            }
            std::unique_ptr<unsigned char, decltype(&std::free)> memory(result.data, &std::free);
            jpeg.assign(result.data, result.data + result.size);
#else
            throw std::runtime_error("movie.no_jpeg");
#endif
        }
        pcm.clear();
        pcm.reserve(audio.size() * 2);
        for (auto v : audio)
            pcm.le(std::uint16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f)), 2);
        poll_export(stop);
        packet(jpeg, pcm);
        samples += audio.size() / channels;
        ++frame;
    }
    void finish() final {
        poll_export(stop);
        encoded(frame == spec.count);
        trailer();
        file.close();
    }
};

class Avi final : public JpegMovie {
    Buffer index;
    std::uint64_t riff{}, movi{}, audio_length{};
    void number(std::uint32_t value) {
        Buffer b;
        b.le(value);
        file.write(b);
    }
    std::uint64_t begin(std::string_view name) {
        file.tag(name);
        auto pos = file.at();
        number(0);
        return pos;
    }
    void end(std::uint64_t start) {
        auto length = file.at() - start - 4;
        Buffer b;
        b.le(narrow(length));
        file.patch(start, b);
        if (length % 2)
            file.tag(std::string_view("\0", 1));
    }
    void stream(bool audio) {
        auto list = begin("LIST");
        file.tag("strl");
        auto h = begin("strh");
        Buffer b;
        if (audio) {
            b.text("auds");
            b.zeros(4);
        } else
            b.text("vidsMJPG");
        b.zeros(12);  // flags, priority/language, initial frames
        b.le(audio ? 4 : 1);
        b.le(audio ? rate * 4 : spec.fps);
        b.le(0);
        if (audio)
            audio_length = file.at() + b.size();
        b.le(audio ? 0 : narrow(spec.count));
        b.le(audio ? rate * 4 : narrow(std::uint64_t(spec.width) * spec.height * 3));
        b.le(UINT32_MAX);
        b.le(audio ? 4 : 0);
        b.zeros(4);
        b.le(audio ? 0 : spec.width, 2);
        b.le(audio ? 0 : spec.height, 2);
        file.write(b);
        end(h);
        auto f = begin("strf");
        b.clear();
        if (audio) {
            b.le(1, 2);
            b.le(channels, 2);
            b.le(rate);
            b.le(rate * 4);
            b.le(4, 2);
            b.le(16, 2);
        } else {
            b.le(40);
            b.le(spec.width);
            b.le(spec.height);
            b.le(1, 2);
            b.le(24, 2);
            b.text("MJPG");
            b.le(narrow(std::uint64_t(spec.width) * spec.height * 3));
            b.zeros(16);
        }
        file.write(b);
        end(f);
        end(list);
    }
    void indexed(std::string_view type, Data data) {
        index.text(type);
        index.le(0x10);
        index.le(narrow(file.at() - movi - 4));
        index.le(narrow(data.size()));
        file.tag(type);
        number(narrow(data.size()));
        file.write(data);
        if (data.size() % 2)
            file.tag(std::string_view("\0", 1));
    }
    void packet(Data image, Data sound) override {
        indexed("00dc", image);
        if (spec.audio)
            indexed("01wb", sound);
    }
    void trailer() override {
        end(movi);
        file.tag("idx1");
        number(narrow(index.size()));
        file.write(index);
        if (spec.audio) {
            Buffer b;
            b.le(narrow(samples));
            file.patch(audio_length, b);
        }
        end(riff);
    }

public:
    Avi(const Path& path, MovieSpec size, std::stop_token token) : JpegMovie(path, size, token) {
        riff = begin("RIFF");
        file.tag("AVI ");
        auto list = begin("LIST");
        file.tag("hdrl");
        auto h = begin("avih");
        number(std::uint32_t(std::lround(1e6 / spec.fps)));
        number(0);
        number(0);
        number(spec.audio ? 0x110 : 0x10);
        number(narrow(spec.count));
        number(0);
        number(spec.audio ? 2 : 1);
        number(0);
        number(spec.width);
        number(spec.height);
        for (int i = 0; i < 4; i++)
            number(0);
        end(h);
        stream(false);
        if (spec.audio)
            stream(true);
        end(list);
        movi = begin("LIST");
        file.tag("movi");
    }
};

struct Ebml : Buffer {
    static int width(std::uint64_t n) { return std::max(1, int((std::bit_width(n) + 7) / 8)); }
    void length(std::uint64_t n) {
        int w = 1;
        while (w < 8 && n >= ((std::uint64_t(1) << (7 * w)) - 1))
            ++w;
        encoded(n < (std::uint64_t(1) << 56) - 1);
        be(n | (std::uint64_t(1) << (7 * w)), w);
    }
    void head(unsigned id, std::uint64_t count) {
        be(id, width(id));
        length(count);
    }
    void element(unsigned id, Data payload) {
        head(id, payload.size());
        data_from(payload);
    }
    void value(unsigned id, std::uint64_t n) {
        int w = width(n);
        head(id, w);
        be(n, w);
    }
    void name(unsigned id, std::string_view text_value) {
        head(id, text_value.size());
        text(text_value);
    }
    void real(unsigned id, double n) {
        head(id, 8);
        be(std::bit_cast<std::uint64_t>(n), 8);
    }
};
class Matroska final : public JpegMovie {
    std::uint64_t base{};
    Ebml cues;
    Ebml track(bool audio) {
        Ebml item, details;
        item.value(0xd7, audio ? 2 : 1);
        item.value(0x73c5, audio ? 2 : 1);
        item.value(0x83, audio ? 2 : 1);
        item.value(0x9c, 0);
        if (audio) {
            item.name(0x86, "A_PCM/INT/LIT");
            details.real(0xb5, rate);
            details.value(0x9f, channels);
            details.value(0x6264, 16);
            item.element(0xe1, details);
        } else {
            item.name(0x86, "V_MJPEG");
            item.value(0x23e383, std::uint64_t(std::llround(1e9 / spec.fps)));
            details.value(0xb0, spec.width);
            details.value(0xba, spec.height);
            item.element(0xe0, details);
        }
        return item;
    }
    static Ebml block(int track, std::size_t bytes) {
        Ebml head;
        head.head(0xa3, 4 + bytes);
        head.push_back(std::uint8_t(0x80 | track));
        head.zeros(2);
        head.push_back(0x80);
        return head;
    }
    void packet(Data image, Data sound) override {
        // Absolute microsecond timestamps avoid accumulating frame rounding.
        const auto t = (std::uint64_t(frame) * 1000000 + spec.fps / 2) / spec.fps;
        Ebml cue, position;
        cue.value(0xb3, t);
        position.value(0xf7, 1);
        position.value(0xf1, file.at() - base);
        cue.element(0xb7, position);
        cues.element(0xbb, cue);
        Ebml cluster, time;
        time.value(0xe7, t);
        auto video = block(1, image.size());
        auto audio = spec.audio ? block(2, sound.size()) : Ebml{};
        cluster.head(0x1f43b675, time.size() + video.size() + image.size() + audio.size() + sound.size());
        file.write(cluster);
        file.write(time);
        file.write(video);
        file.write(image);
        file.write(audio);
        file.write(sound);
    }
    void trailer() override {
        Ebml tail;
        tail.element(0x1c53bb6b, cues);
        file.write(tail);
        const auto n = file.at() - base;
        encoded(n < (std::uint64_t(1) << 56) - 1);
        Ebml size;
        size.be(n | (std::uint64_t(1) << 56), 8);
        file.patch(base - 8, size);
    }

public:
    Matroska(const Path& path, MovieSpec size, std::stop_token token) : JpegMovie(path, size, token) {
        Ebml header, out, info, tracks;
        header.value(0x4286, 1);
        header.value(0x42f7, 1);
        header.value(0x42f2, 4);
        header.value(0x42f3, 8);
        header.name(0x4282, "matroska");
        header.value(0x4287, 4);
        header.value(0x4285, 2);
        out.element(0x1a45dfa3, header);
        out.be(0x18538067);
        out.be(std::uint64_t(1) << 56, 8);
        base = out.size();
        info.value(0x2ad7b1, 1000);
        info.real(0x4489, double(spec.count) * 1e6 / spec.fps);
        info.name(0x4d80, "STAR");
        info.name(0x5741, "STAR");
        out.element(0x1549a966, info);
        tracks.element(0xae, track(false));
        if (spec.audio)
            tracks.element(0xae, track(true));
        out.element(0x1654ae6b, tracks);
        file.write(out);
    }
};

Buffer video_entry(unsigned w, unsigned h, Data config, bool animation) {
    const bool hevc = !config.empty();
    Buffer sample;
    sample.zeros(6);
    sample.be(1, 2);
    sample.zeros(16);
    sample.be(hevc ? (w + 1) & ~1u : w, 2);
    sample.be(hevc ? (h + 1) & ~1u : h, 2);
    sample.be(72 << 16);
    sample.be(72 << 16);
    sample.zeros(4);
    sample.be(1, 2);
    sample.zeros(32);
    sample.be(24, 2);
    sample.be(65535, 2);
    if (hevc && ((w | h) & 1)) {
        Buffer aperture;
        for (auto dim : {w, h}) {
            aperture.be(dim);
            aperture.be(1);
        }
        // 4:2:0 needs a whole chroma sample. Exclude only the replicated
        // edge at the right and bottom of odd paper.
        for (auto dim : {w, h}) {
            aperture.be(dim & 1 ? UINT32_MAX : 0);
            aperture.be(2);
        }
        sample.box("clap", aperture);
    }
    if (hevc) {
        sample.box("hvcC", config);
        Buffer color;
        color.text("nclx");
        color.be(1, 2);
        color.be(13, 2);
        color.be(1, 2);
        color.zeros(1);
        sample.box("colr", color);
    }
    if (animation)
        sample.be(0);
    return sample;
}
void movie_matrix(Buffer& b) {
    for (auto n : {65536, 0, 0, 0, 65536, 0, 0, 0, 0x40000000})
        b.be(n);
}
// A JPEG track preserves the exact aperture when a 4:2:0 encoder would
// round down. Lossless stereo uses ALAC's direct (uncompressed) sample mode.
class PacketMp4 final : public JpegMovie {
    std::vector<std::uint64_t> video, audio;
    std::vector<std::uint32_t> sizes, counts;
    std::vector<Bytes> configurations;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> changes;
    std::vector<std::uint32_t> sync;
    std::uint64_t media_start{};
    Buffer track(bool sound) const {
        Buffer tr, t, md, m, handler, info, header, dinf, ref, url, stbl, descriptions, sample, timing, chunk,
            sizes_box, offsets;
        const auto duration = narrow(sound ? samples : spec.count);
        t.be(7);
        t.zeros(8);
        t.be(sound ? 2 : 1);
        t.zeros(4);
        t.be(spec.count);
        t.zeros(12);
        t.be(sound ? 256 : 0, 2);
        t.zeros(2);
        movie_matrix(t);
        t.be(sound ? 0 : spec.width, 2);
        t.zeros(2);
        t.be(sound ? 0 : spec.height, 2);
        t.zeros(2);
        tr.box("tkhd", t);
        m.zeros(12);
        m.be(sound ? rate : spec.fps);
        m.be(duration);
        m.be(0x55c4, 2);
        m.zeros(2);
        md.box("mdhd", m);
        handler.zeros(8);
        handler.text(sound ? "soun" : "vide");
        handler.zeros(12);
        handler.text("STAR");
        handler.zeros(1);
        md.box("hdlr", handler);
        header.be(sound ? 0 : 1);
        header.zeros(sound ? 4 : 8);
        info.box(sound ? "smhd" : "vmhd", header);
        url.be(1);
        ref.zeros(4);
        ref.be(1);
        ref.box("url ", url);
        dinf.box("dref", ref);
        info.box("dinf", dinf);
        descriptions.zeros(4);
        const bool hevc = !sound && !configurations.empty();
        descriptions.be(hevc ? configurations.size() : 1);
        sample.zeros(6);
        sample.be(1, 2);
        if (sound) {
            sample.zeros(8);
            sample.be(channels, 2);
            sample.be(16, 2);
            sample.zeros(4);
            sample.be(rate, 2);
            sample.zeros(2);
            Buffer config;
            config.zeros(4);
            config.be(packet_capacity);
            for (auto n : {0, 16, 40, 10, 14, channels})
                config.push_back(std::uint8_t(n));
            config.be(255, 2);
            config.be(0);
            config.be(rate * channels * 16);
            config.be(rate);
            sample.box("alac", config);
            descriptions.box("alac", sample);
        } else {
            if (!hevc)
                descriptions.box("jpeg", video_entry(spec.width, spec.height, {}, false));
            else
                for (const auto& data : configurations)
                    descriptions.box("hvc1", video_entry(spec.width, spec.height, data, false));
        }
        stbl.box("stsd", descriptions);
        Buffer durations;
        if (sound) {
            for (std::size_t i = 0; i < counts.size();) {
                auto end = i + 1;
                while (end < counts.size() && counts[end] == counts[i])
                    ++end;
                durations.be(end - i);
                durations.be(counts[i]);
                i = end;
            }
        } else {
            durations.be(duration);
            durations.be(1);
        }
        timing.zeros(4);
        timing.be(durations.size() / 8);
        timing.data_from(durations);
        stbl.box("stts", timing);
        if (hevc) {
            Buffer keys;
            keys.zeros(4);
            keys.be(sync.size());
            for (auto number : sync)
                keys.be(number);
            stbl.box("stss", keys);
        }
        chunk.zeros(4);
        if (hevc) {
            chunk.be(changes.size());
            for (auto [index, config] : changes) {
                chunk.be(index);
                chunk.be(1);
                chunk.be(config);
            }
        } else
            for (int i = 0; i < 4; i++)
                chunk.be(1);
        stbl.box("stsc", chunk);
        sizes_box.zeros(8);
        const auto& packet_sizes = sound ? sound_sizes : sizes;
        sizes_box.be(packet_sizes.size());
        for (auto n : packet_sizes)
            sizes_box.be(n);
        stbl.box("stsz", sizes_box);
        auto& positions = sound ? audio : video;
        offsets.zeros(4);
        offsets.be(positions.size());
        for (auto pos : positions)
            offsets.be(pos, 8);
        stbl.box("co64", offsets);
        info.box("stbl", stbl);
        md.box("minf", info);
        tr.box("mdia", md);
        return tr;
    }
    static constexpr std::size_t packet_capacity = 4096;
    std::vector<std::uint32_t> sound_sizes;
    void audio_packet(Data interleaved) {
        Buffer packet;
        const auto n = narrow(interleaved.size() / 4);
        unsigned used{};
        auto put = [&](std::uint32_t value, unsigned bits) {
            while (bits) {
                if (used == 0)
                    packet.push_back(0);
                auto take = std::min(bits, 8 - used);
                bits -= take;
                packet.back() |= std::uint8_t(((value >> bits) & ((1u << take) - 1)) << (8 - used - take));
                used = (used + take) % 8;
            }
        };
        put(1, 3);   // channel pair
        put(0, 16);  // instance and reserved fields
        put(9, 4);   // explicit sample count, 16-bit raw stereo
        put(n, 32);
        for (std::size_t i = 0; i < interleaved.size(); i += 2)
            put(unsigned(interleaved[i]) | (unsigned(interleaved[i + 1]) << 8), 16);
        put(7, 3);  // end element, zero-padded to a byte
        audio.push_back(file.at());
        counts.push_back(n);
        sound_sizes.push_back(narrow(packet.size()));
        file.write(packet);
    }
    void packet(Data image, Data pcm) override {
        video.push_back(file.at());
        sizes.push_back(narrow(image.size()));
        file.write(image);
        while (!pcm.empty()) {
            const auto bytes = std::min(pcm.size(), packet_capacity * 4);
            audio_packet(pcm.first(bytes));
            pcm = pcm.subspan(bytes);
        }
    }
    void trailer() override {
        Buffer length, movie, h, out;
        length.be(file.at() - media_start, 8);
        file.patch(media_start + 8, length);
        h.zeros(12);
        h.be(spec.fps);
        h.be(spec.count);
        h.be(65536);
        h.be(256, 2);
        h.zeros(10);
        movie_matrix(h);
        h.zeros(24);
        h.be(spec.audio ? 3 : 2);
        movie.box("mvhd", h);
        movie.box("trak", track(false));
        if (spec.audio)
            movie.box("trak", track(true));
        out.box("moov", movie);
        file.write(out);
    }

public:
    void hevc_sample(RecordedSample sample) {
        encoded(sample.hevc() && !sample.data.empty() && sample.width == unsigned(spec.width) &&
                sample.height == unsigned(spec.height) && (frame || sample.key));
        const auto number = narrow(++frame);
        if (sample.key)
            sync.push_back(number);
        if (changes.empty() || configurations[changes.back().second - 1] != sample.configuration) {
            encoded(sample.key);
            const auto index = std::ranges::find(configurations, sample.configuration) - configurations.begin();
            if (std::size_t(index) == configurations.size())
                configurations.push_back(std::move(sample.configuration));
            changes.emplace_back(number, narrow(index + 1));
        }
        packet(sample.data, {});
    }
    PacketMp4(const Path& path, MovieSpec size, std::stop_token token) : JpegMovie(path, size, token) {
        Buffer f, h;
        f.text("isom");
        f.be(512);
        f.text("isomiso2mp41mp42");
        h.box("ftyp", f);
        media_start = h.size();
        h.be(1);
        h.text("mdat");
        h.zeros(8);
        file.write(h);
    }
};
}  // namespace
// The initial movie has no flat sample table. Each completed event appends
// a self-contained fragment, so the last complete prefix is playable even
// when the project is still open.
Bytes recording_header(const RecordedSample& first) {
    encoded(first.key && first.width && first.height && first.width <= 65535 && first.height <= 65535);
    Buffer out, ftyp, movie, mvhd, track, tkhd, mdia, mdhd, hdlr, minf, vmhd, dinf, ref, url, stbl, stsd, empty, sizes,
        mvex, trex;
    ftyp.text(first.hevc() ? "iso6" : "qt  ");
    ftyp.be(512);
    ftyp.text(first.hevc() ? "iso6isomhvc1mp41" : "qt  ");
    out.box("ftyp", ftyp);
    mvhd.zeros(12);
    mvhd.be(recording_rate);
    mvhd.be(0);
    mvhd.be(65536);
    mvhd.be(256, 2);
    mvhd.zeros(10);
    movie_matrix(mvhd);
    mvhd.zeros(24);
    mvhd.be(2);
    movie.box("mvhd", mvhd);
    tkhd.be(7);
    tkhd.zeros(8);
    tkhd.be(1);
    tkhd.zeros(24);
    movie_matrix(tkhd);
    tkhd.be(first.width << 16);
    tkhd.be(first.height << 16);
    track.box("tkhd", tkhd);
    mdhd.zeros(12);
    mdhd.be(recording_rate);
    mdhd.be(0);
    mdhd.be(0x55c4, 2);
    mdhd.zeros(2);
    mdia.box("mdhd", mdhd);
    hdlr.zeros(8);
    hdlr.text("vide");
    hdlr.zeros(12);
    hdlr.text("STAR");
    hdlr.zeros(1);
    mdia.box("hdlr", hdlr);
    vmhd.be(1);
    vmhd.zeros(8);
    minf.box("vmhd", vmhd);
    url.be(1);
    ref.zeros(4);
    ref.be(1);
    ref.box("url ", url);
    dinf.box("dref", ref);
    minf.box("dinf", dinf);
    stsd.zeros(4);
    stsd.be(1);
    stsd.box(first.hevc() ? "hvc1" : "rle ",
             video_entry(first.width, first.height, first.configuration, !first.hevc()));
    stbl.box("stsd", stsd);
    empty.zeros(8);
    sizes.zeros(12);
    stbl.box("stts", empty);
    stbl.box("stsc", empty);
    stbl.box("stsz", sizes);
    stbl.box("stco", empty);
    minf.box("stbl", stbl);
    mdia.box("minf", minf);
    track.box("mdia", mdia);
    movie.box("trak", track);
    trex.be(0);
    trex.be(1);
    trex.be(1);
    trex.be(1);
    trex.zeros(8);
    mvex.box("trex", trex);
    movie.box("mvex", mvex);
    out.box("moov", movie);
    return out;
}
Bytes recording_fragment(const RecordedSample& frame, std::uint32_t index) {
    encoded((index || frame.key) && index < UINT32_MAX && !frame.data.empty());
    Buffer out, moof, mfhd, traf, tfhd, tfdt, trun;
    mfhd.be(0);
    mfhd.be(index + 1);
    moof.box("mfhd", mfhd);
    tfhd.be(0x020000);  // default-base-is-moof
    tfhd.be(1);
    traf.box("tfhd", tfhd);
    tfdt.be(0x01000000);
    tfdt.be(index, 8);
    traf.box("tfdt", tfdt);
    trun.be(0x701);  // data offset, duration, size and dependency flags
    trun.be(1);
    trun.be(moof.size() + traf.size() + 4 * 8 + 6 * 4);
    trun.be(1);
    trun.be(frame.data.size());
    trun.be(frame.key ? 0x02000000 : 0x01010000);
    traf.box("trun", trun);
    moof.box("traf", traf);
    out.box("moof", moof);
    out.be(narrow(frame.data.size() + 8));
    out.text("mdat");
    return out;
}
void mux_hevc(const std::filesystem::path& file, MovieSpec size, const NextSample& next, std::stop_token stop) {
    encoded(size.width > 0 && size.height > 0 && size.width <= 65534 && size.height <= 65534 &&
            size.fps == recording_rate && size.count && size.count <= UINT32_MAX && !size.audio);
    PacketMp4 writer(file, size, stop);
    for (std::size_t i = 0; i < size.count; ++i) {
        poll_export(stop);
        writer.hevc_sample(next());
    }
    writer.finish();
}
namespace {
class ScaledMovie final : public MovieWriter {
    std::unique_ptr<MovieWriter> out;
    MovieSpec source;
    std::stop_token stop;
    Bytes last;

public:
    ScaledMovie(std::unique_ptr<MovieWriter> sink, MovieSpec size, std::stop_token t)
        : out(std::move(sink)), source(std::move(size)), stop(t) {}
    void append(std::span<const std::uint8_t> rgba, bool hold) override {
        poll_export(stop);
        if (!hold || last.empty())
            last = resize_rgba(rgba, source.width, source.height, source.output.width, source.output.height,
                               source.output.filter, stop);
        out->append(last, hold);
    }
    void finish() override { out->finish(); }
};
}  // namespace
std::unique_ptr<MovieWriter> movie_writer(const std::filesystem::path& file, MovieFormat format, MovieSpec size,
                                          std::stop_token stop) {
    poll_export(stop);
    encoded(size.width > 0 && size.height > 0 && size.width <= 65535 && size.height <= 65535 && size.fps &&
            size.count && size.count <= UINT32_MAX);
    auto& opt = size.output;
    if (opt.width > 65535 || opt.height > 65535 || bool(opt.width) != bool(opt.height) ||
        std::uint64_t(opt.width) * opt.height > 128 * 1024 * 1024 || opt.kbps > 1000000 || opt.quality > 100 ||
        opt.encoder > Encoder::Hardware || opt.filter > ScaleFilter::Mitchell)
        throw std::invalid_argument("export.dimensions");
    if (opt.width && (int(opt.width) != size.width || int(opt.height) != size.height)) {
        auto dest = size;
        dest.width = int(opt.width);
        dest.height = int(opt.height);
        return std::make_unique<ScaledMovie>(movie_writer(file, format, dest, stop), std::move(size), stop);
    }
    if (animation(format))
        return animated_image_writer(file, format, size, stop);
    if (format != MovieFormat::Mp4 && opt.encoder == Encoder::Hardware)
        throw std::invalid_argument("movie.hardwareUnavailable");
    switch (format) {
    case MovieFormat::Gif:
    case MovieFormat::WebP:
    case MovieFormat::APng:
        break;
    case MovieFormat::Mp4:
#if defined(__APPLE__) || defined(_WIN32)
        // The system 4:2:0 path needs even dimensions. Keep the film's
        // original pixel extent when either side has an odd length.
        if (opt.encoder != Encoder::Cpu && !((size.width | size.height) & 1)) {
            if (auto writer = native_mp4(file, size, stop))
                return writer;
            // Stream negotiation failed before any frame or audio was consumed.
            poll_export(stop);
        }
#endif
        if (opt.encoder == Encoder::Hardware)
            throw std::runtime_error("movie.hardwareUnavailable");
        return std::make_unique<PacketMp4>(file, size, stop);
    case MovieFormat::Avi:
        return std::make_unique<Avi>(file, size, stop);
    case MovieFormat::Mkv:
        return std::make_unique<Matroska>(file, size, stop);
    }
    throw std::invalid_argument("movie.format_error");
}
}  // namespace retas::studio::media
