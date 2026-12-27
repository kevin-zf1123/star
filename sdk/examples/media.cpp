#include <retas/star_provider.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
using Json = nlohmann::json;
using Bytes = std::vector<uint8_t>;
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("Invalid stream");
}
star::Result reply(const Json& fields, Bytes bytes = {}) {
    return {RETAS_OK, {fields.dump(), std::move(bytes)}};
}
void put(Bytes& out, uint32_t word, unsigned n = 4) {
    for (unsigned i = 0; i < n; ++i)
        out.push_back(uint8_t(word >> (i * 8)));
}
uint32_t get(const Bytes& bytes, size_t at, unsigned n = 4) {
    uint32_t value = 0;
    for (unsigned i = 0; i < n; ++i)
        value |= uint32_t(bytes.at(at + i)) << (8 * i);
    return value;
}
bool signature(const Bytes& data, bool audio) {
    if (audio)
        return data.size() >= 44 && std::equal(data.begin(), data.begin() + 4, "RIFF") &&
               std::equal(data.begin() + 8, data.begin() + 16, "WAVEfmt ") &&
               std::equal(data.begin() + 36, data.begin() + 40, "data");
    return data.size() >= 16 && std::equal(data.begin(), data.begin() + 4, "SRV1");
}
// Canonical 44-byte PCM WAV or a 16-byte SRV1 header followed by RGBA frames.
// One helper per stream means this module never needs a process-wide handle map.
struct Stream {
    bool active{}, audio{}, writing{};
    uint32_t width{}, height{}, rate{}, channels{}, stride{}, want{};
    uint64_t frames{};
    explicit Stream(const star_host_v2&) {}
    Bytes header() const {
        if (!audio) {
            Bytes bytes{'S', 'R', 'V', '1'};
            put(bytes, width);
            put(bytes, height);
            put(bytes, rate);
            return bytes;
        }
        check(frames <= (UINT32_MAX - 36) / stride);
        auto n = uint32_t(frames * stride);
        Bytes bytes{'R', 'I', 'F', 'F'};
        put(bytes, n + 36);
        bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
        put(bytes, 16);
        put(bytes, 1, 2);
        put(bytes, channels, 2);
        put(bytes, rate);
        put(bytes, rate * stride);
        put(bytes, stride, 2);
        put(bytes, 16, 2);
        bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
        put(bytes, n);
        return bytes;
    }
    star::Result open(const Json& a, const Bytes& data, uint32_t block_frames) {
        check(!active);
        frames = 0;
        writing = a.at("mode") == "encode";
        if (!writing && !signature(data, audio))
            return {STAR_UNSUPPORTED, {}};
        if (audio) {
            if (writing) {
                const auto& spec = a.at("spec");
                check(spec.at("media") == "audio" && spec.at("format") == "pcm_s16le");
                channels = spec.at("channels").get<uint32_t>();
                rate = spec.at("rate").get<uint32_t>();
            } else {
                channels = get(data, 22, 2);
                rate = get(data, 24);
            }
            check(channels > 0 && channels <= 32 && rate > 0 && rate <= 768000);
            stride = channels * 2;
            check(block_frames == 1024 || block_frames == 2048 || block_frames == 4096);
            want = block_frames * stride;
            if (!writing) {
                const auto size = a.at("size").get<uint64_t>();
                check(size >= 44 && size - 8 <= UINT32_MAX && (size - 44) % stride == 0);
                frames = (size - 44) / stride;
                auto expected = header();
                check(std::equal(expected.begin(), expected.end(), data.begin()));
                frames = 0;
            }
        } else {
            if (writing) {
                const auto& spec = a.at("spec");
                check(spec.at("media") == "video" && spec.at("format") == "rgba8");
                width = spec.at("width").get<uint32_t>();
                height = spec.at("height").get<uint32_t>();
                auto fps = spec.at("rate").get<double>();
                check(fps >= 1 && fps <= 1000 && std::floor(fps) == fps);
                rate = uint32_t(fps);
            } else {
                width = get(data, 4);
                height = get(data, 8);
                rate = get(data, 12);
            }
            check(width && height && width <= STAR_DATA_LIMIT / 4 / height && rate && rate <= 1000);
            stride = want = width * height * 4;
            if (!writing) {
                const auto size = a.at("size").get<uint64_t>();
                check(size >= 16 && (size - 16) % stride == 0);
            }
        }
        active = true;
        if (writing)
            return reply({{"handle", "sample"}}, header());
        Json spec =
            audio ? Json{{"media", "audio"}, {"format", "pcm_s16le"}, {"channels", channels}, {"rate", rate}}
                  : Json{{"media", "video"}, {"format", "rgba8"}, {"width", width}, {"height", height}, {"rate", rate}};
        return reply({{"handle", "sample"}, {"spec", spec}, {"consumed", audio ? 44 : 16}, {"want", want}});
    }
    star::Result invoke(star::Packet request) {
        auto params = Json::parse(request.json).at("params");
        const auto& a = params.at("input");
        auto op = a.at("operation").get<std::string>();
        auto& data = request.data;
        bool wave = params.at("id") == "wave";
        if (op == "probe")
            return reply({{"confidence", signature(data, wave) ? 1 : 0}});
        if (op == "open") {
            check(!active);
            audio = wave;
            return open(a, data, params.at("settings").at("values").at("blockFrames").get<uint32_t>());
        }
        check(active && audio == wave && a.at("handle") == "sample");
        if (op == "close") {
            active = false;
            if (writing && audio)
                return reply({{"replaceHeader", true}}, header());
            return {};
        }
        if (op == "read" && data.empty() && a.at("eof") == true && !writing)
            return reply({{"state", "end"}});
        check(!data.empty() && data.size() % stride == 0 && (audio || data.size() == stride));
        auto samples = data.size() / stride;
        auto pts = frames;
        if (writing) {
            check(op == "write" && a.at("pts") == pts && a.at("samples") == samples);
            if (audio)
                check(frames + samples <= (UINT32_MAX - 36) / stride);
            frames += samples;
            return reply(Json::object(), std::move(data));
        }
        check(op == "read");
        frames += samples;
        return reply({{"state", "packet"}, {"pts", pts}, {"samples", samples}, {"want", want}}, std::move(data));
    }
};
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    return star::load<Stream>(host, out);
}
