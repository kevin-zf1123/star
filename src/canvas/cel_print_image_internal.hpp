#pragma once
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "raster/resolution_raster_internal.hpp"
#include <functional>

namespace retas::cel_print_detail {
struct FrameColors {
    std::uint64_t standard{0xffff646464646464ull}, camera{0xffff919126262a2aull};
};
struct FrameSegment {
    FramePoint first, last;
    Pixel color;
    bool behind{};
};
// Scale the unfinished complement image before stamping Frames, retaining
// output-space one-pixel lines and the content's original alpha.
struct PreparedImage {
    Raster pixels;
    resolution_detail::Budget budget;
    std::vector<FrameSegment> frames;
};
std::optional<PreparedImage> prepare(const DocumentData&, CelPrintTextFonts, FrameColors, std::stop_token = {});
std::optional<PreparedImage> prepare(const DocumentData&, CelPrintTextFonts, FrameColors, CelPrintPlaneMode,
                                     std::stop_token);
std::optional<PreparedImage> prepare(const DocumentData&, CelPrintTextFonts, FrameColors, CelPrintPlaneMode,
                                     std::span<const std::uint32_t>, std::stop_token);
void draw_frames(std::span<const FrameSegment>, int document_width, int document_height, int width, int height,
                 resolution_detail::Budget&, const std::function<Pixel(int, int)>&,
                 const std::function<void(int, int, Pixel)>&);
void finish(Raster&, resolution_detail::Budget&);
}  // namespace retas::cel_print_detail
