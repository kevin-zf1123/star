#include "recording_codec.hpp"
#include <memory>
#include <utility>
#include <algorithm>

namespace retas::studio::media {
namespace {
using namespace spiderui;
std::size_t image_bytes(unsigned width, unsigned height) {
    encoded(width && height && width <= 65535 && height <= 65535 &&
            static_cast<std::uint64_t>(width) * height <= 128u * 1024 * 1024);
    return std::size_t(width) * height * 4;
}
// 24-bit QuickTime Animation is the lossless recording path on hosts without
// an HEVC encoder. Its skip runs refer only to the preceding decoded image.
class DeltaEncoder final : public RecordingEncoder {
    Picture last;
    unsigned predicted{};

public:
    RecordedSample encode(Picture image, bool force) override {
        encoded(image && image->rgba.size() == image_bytes(image->width, image->height));
        const bool key =
            force || !last || last->width != image->width || last->height != image->height || predicted >= 119;
        RecordedSample sample{image->width, image->height, key};
        auto& bytes = sample.data;
        bytes.resize(6);
        for (unsigned y = 0; y < image->height; ++y) {
            const auto offset = std::size_t(y) * image->width * 4;
            const auto* row = image->rgba.data() + offset;
            const auto* base = key ? nullptr : last->rgba.data() + offset;
            const auto w = image->width;
            auto same = [](const auto* a, const auto* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; };
            auto skip = [&](unsigned x) { return base && same(row + x * 4, base + x * 4); };
            auto repeat = [&](unsigned x) { return x + 1 < w && same(row + x * 4, row + (x + 1) * 4); };
            auto pixel = [&](unsigned x) { bytes.insert(bytes.end(), row + x * 4, row + x * 4 + 3); };
            bytes.push_back(1);
            unsigned x = 0;
            while (x < w) {
                auto start = x;
                if (skip(x)) {
                    while (x < w && x - start < 254 && skip(x))
                        ++x;
                    if (x == w)
                        break;
                    bytes.push_back(0);
                    bytes.push_back(std::uint8_t(1 + x - start));
                } else if (repeat(x)) {
                    ++x;
                    while (x < w && x - start < 127 && same(row + x * 4, row + start * 4))
                        ++x;
                    bytes.push_back(std::uint8_t(256 - (x - start)));
                    pixel(start);
                } else {
                    ++x;
                    while (x < w && x - start < 127 && !skip(x) && !repeat(x))
                        ++x;
                    bytes.push_back(std::uint8_t(x - start));
                    for (auto i = start; i < x; ++i)
                        pixel(i);
                }
            }
            bytes.push_back(255);
        }
        bytes.push_back(0);
        for (int i = 0; i < 4; ++i)
            bytes[i] = std::uint8_t(bytes.size() >> (24 - i * 8));
        last = std::move(image);
        predicted = key ? 0 : predicted + 1;
        return sample;
    }
};
class DeltaDecoder final : public RecordingDecoder {
    Picture last;

public:
    Picture decode(const RecordedSample& sample) override {
        image_bytes(sample.width, sample.height);
        const auto& bytes = sample.data;
        encoded(!sample.hevc() && bytes.size() >= 7 && !bytes[4] && !bytes[5] &&
                (sample.key || (last && last->width == sample.width && last->height == sample.height)));
        auto image = std::make_shared<Image>(sample.width, sample.height);
        if (!sample.key)
            image->rgba = last->rgba;
        std::size_t pos = 6;
        auto byte = [&]() {
            encoded(pos < bytes.size());
            return bytes[pos++];
        };
        for (unsigned y = 0; y < sample.height; ++y) {
            auto* row = image->rgba.data() + std::size_t(y) * sample.width * 4;
            encoded(byte() == 1);
            unsigned x = 0;
            for (;;) {
                const auto code = byte();
                if (code == 255)
                    break;
                if (code == 0) {
                    const auto run = byte();
                    encoded(!sample.key && run > 1 && x + run - 1 <= sample.width);
                    x += run - 1;
                    continue;
                }
                const unsigned count = code > 127 ? 256 - code : code;
                encoded(count <= sample.width - x);
                const auto start = pos;
                for (unsigned j = 0; j < count; ++j) {
                    if (code > 127)
                        pos = start;
                    row[4 * x] = byte();
                    row[4 * x + 1] = byte();
                    row[4 * x + 2] = byte();
                    row[4 * x + 3] = 255;
                    ++x;
                }
            }
            encoded(!sample.key || x == sample.width);
        }
        encoded(!byte() && pos == bytes.size());
        return last = std::move(image);
    }
};

Picture centered(Picture image, unsigned w, unsigned h) {
    encoded(image && image->width <= w && image->height <= h);
    if (image->width == w && image->height == h)
        return image;
    auto frame = std::make_shared<Image>(w, h);
    std::ranges::fill(frame->rgba, 255);
    const auto x = (w - image->width) / 2, y = (h - image->height) / 2;
    for (unsigned i = 0; i < image->height; ++i)
        std::copy_n(image->rgba.data() + std::size_t(i) * image->width * 4, image->width * 4,
                    frame->rgba.data() + (std::size_t(i + y) * w + x) * 4);
    return frame;
}
}  // namespace
std::unique_ptr<RecordingEncoder> recording_encoder(unsigned width, unsigned height, bool prefer_hevc) {
    image_bytes(width, height);
#ifdef __APPLE__
    if (prefer_hevc)
        if (auto encoder = hevc_encoder(width, height))
            return encoder;
#else
    (void)prefer_hevc;
#endif
    return std::make_unique<DeltaEncoder>();
}
std::unique_ptr<RecordingDecoder> recording_decoder(bool hevc) {
#ifdef __APPLE__
    if (hevc)
        return hevc_decoder();
#endif
    encoded(!hevc);
    return std::make_unique<DeltaDecoder>();
}
void export_recording(const std::filesystem::path& path, MovieSpec size, bool uniform_hevc, const NextSample& next,
                      std::stop_token stop) {
    image_bytes(size.width, size.height);
    encoded(size.count && size.count <= UINT32_MAX && size.fps == recording_rate && !size.audio);
    if (uniform_hevc && size.output.original())
        return mux_hevc(path, size, next, stop);
    // Mixed sizes retain every original pixel. Pad the smaller cels only at
    // export. Decoder references always remain in the original canvas size.
    std::unique_ptr<RecordingDecoder> input;
    bool hevc{};
    auto decode = [&](const RecordedSample& frame) {
        if (!input || frame.hevc() != hevc) {
            encoded(frame.key);
            hevc = frame.hevc();
            input = recording_decoder(hevc);
        }
        return centered(input->decode(frame), size.width, size.height);
    };
#ifdef __APPLE__
    if (size.output.original())
        if (auto encoder = hevc_encoder(size.width, size.height)) {
            bool passing{};
            return mux_hevc(
                path, size,
                [&] {
                    poll_export(stop);
                    auto sample = next();
                    const bool direct =
                        sample.hevc() && sample.width == unsigned(size.width) && sample.height == unsigned(size.height);
                    if (direct != passing) {
                        encoded(sample.key);
                        input.reset();
                        passing = direct;
                    }
                    if (direct)
                        return sample;
                    return encoder->encode(decode(sample), sample.key);
                },
                stop);
        }
#endif
    auto writer = movie_writer(path, MovieFormat::Mp4, size, stop);
    for (std::size_t i = 0; i < size.count; ++i) {
        poll_export(stop);
        writer->append(decode(next())->rgba, false);
    }
    writer->finish();
}
}  // namespace retas::studio::media
