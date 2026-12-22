#pragma once
#include "retas/archive.hpp"
#include "retas/studio/stage.hpp"
#include <span>
#include <string>
#include <vector>

namespace retas::studio::media {
// A cel designation is a name within its animation folder. Empty names are
// explicit gaps and never select a neighboring layer by lexical order.
std::vector<std::string> cel_sequence(std::span<const std::uint8_t> mixer, double fps, int first, int count);
// Timeline and source coordinates are seconds, with an exclusive end.
struct MediaSpan {
    double first{}, end{}, source{}, length{}, gain{1};
    std::string object;
};
std::vector<MediaSpan> media_spans(std::span<const std::uint8_t> mixer);
bool read_motion(std::span<const std::uint8_t> mixer, double fps, int first, MotionCurves&);
}  // namespace retas::studio::media
