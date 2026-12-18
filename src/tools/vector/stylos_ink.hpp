#pragma once
#include "retas/stylos_pen.hpp"

namespace retas::ink_detail {
// A revision is an actual edited DGA owner, including selection clipping, join,
// width knots and final colour. It can be rendered and then moved into history
// without tracing a display mask or running a second, release-only brush.
struct Revision {
    DocumentData data;
    VectorBounds coverage{}, damage{};
    std::unique_ptr<vector_draw_history_detail::EncodedDrawing> encoded;
    Revision();
    ~Revision();
    void publish(Document&, std::uint64_t generation, const std::function<bool()>& current);
};
std::unique_ptr<Revision> compile(Document&,
                                  const StylosPenSettings&,
                                  std::uint64_t color,
                                  std::span<const VectorBrushStrokeSample>,
                                  const VectorBrushStrokeView&);
} // namespace retas::ink_detail
