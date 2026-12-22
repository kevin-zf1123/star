#pragma once
#include "movie_writer.hpp"
#include <memory>
#include <atomic>

namespace retas::studio::media {
inline constexpr unsigned recording_rate = 60;

// A sample belongs to a single cel version. A nonempty configuration is
// an HEVC decoder configuration record (hvcC) for length-prefixed packets.
// The portable encoder uses lossless QuickTime Animation inter-frame runs.
struct RecordedSample {
    unsigned width{}, height{};
    bool key{};
    Bytes configuration, data;
    bool hevc() const { return !configuration.empty(); }
};

class RecordingEncoder {
public:
    virtual ~RecordingEncoder() = default;
    virtual RecordedSample encode(spiderui::Picture, bool force_key) = 0;
};
class RecordingDecoder {
public:
    virtual ~RecordingDecoder() = default;
    virtual spiderui::Picture decode(const RecordedSample&) = 0;
};
std::unique_ptr<RecordingEncoder> recording_encoder(unsigned width, unsigned height, bool prefer_hevc = true);
std::unique_ptr<RecordingDecoder> recording_decoder(bool hevc);
#ifdef __APPLE__
std::unique_ptr<RecordingEncoder> hevc_encoder(unsigned width, unsigned height);
std::unique_ptr<RecordingDecoder> hevc_decoder();
#endif
// Stream directly into the MP4 sample table. No per-frame files or
// re-encoding are required when a cut has one canvas size and uses HEVC.
Bytes recording_header(const RecordedSample&);
Bytes recording_fragment(const RecordedSample&, std::uint32_t index);
using NextSample = std::function<RecordedSample()>;
using RecordingExport = std::function<void(const std::filesystem::path&, std::stop_token, std::atomic_size_t& frames,
                                           std::atomic_size_t& total)>;
void mux_hevc(const std::filesystem::path&, MovieSpec, const NextSample&, std::stop_token);
void export_recording(const std::filesystem::path&, MovieSpec, bool uniform_hevc, const NextSample&,
                      std::stop_token = {});
}  // namespace retas::studio::media
