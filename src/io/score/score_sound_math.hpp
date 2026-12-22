#pragma once
#include "retas/score_sound.hpp"

namespace retas::score_sound_detail {
// floor(frames * to / from). Splitting before multiplying keeps the
// remainder product below 2^64 even at the maximum unsigned 16.16 rate.
inline std::uint64_t convert_frames(std::uint64_t frames, std::uint32_t from, std::uint32_t to) {
    if (!from || !to)
        throw std::invalid_argument("Missing PCM sample rate");
    const auto whole = frames / from;
    const auto fraction = frames % from * to / from;
    if (whole > (UINT64_MAX - fraction) / to)
        throw std::length_error("Resampled frame count overflow");
    return whole * to + fraction;
}
inline std::uint32_t wave_riff_size(std::uint64_t bytes) {
    const auto pad = bytes & 1;
    // RIFF's size excludes its initial identifier and size field, but the
    // addressable output buffer contains both plus an optional pad byte.
    if (bytes > UINT32_MAX - 36 - pad || bytes > score_sound_max_file_bytes - 44 - pad)
        throw std::length_error("Score WAV container size overflow");
    return std::uint32_t(36 + bytes + pad);
}
inline std::uint64_t frame_bytes(const ScoreSoundMetadata& m) {
    if ((m.format != ScoreSoundFormat::Wave && m.format != ScoreSoundFormat::Aiff) ||
        (m.channels != 1 && m.channels != 2) || (m.bits_per_sample != 8 && m.bits_per_sample != 16))
        throw std::invalid_argument("Unsupported cached Score sound metadata");
    return std::uint64_t(m.channels) * (m.bits_per_sample / 8);
}
inline std::uint64_t byte_offset(std::uint32_t ticks, std::uint32_t rate, std::uint64_t alignment) {
    const auto bytes_per_second = std::uint64_t(rate) * alignment / 65536;
    auto offset = std::uint64_t(ticks / 600) * bytes_per_second + std::uint64_t(ticks % 600) * bytes_per_second / 600;
    return offset - offset % alignment;
}
}  // namespace retas::score_sound_detail
