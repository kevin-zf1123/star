#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
class SymmetryStroke {
    struct Packet {
        VectorBrushStrokeSample s;
        PenAxes axes;
    };
    StrokeOptions options_;
    SnapGuide guide_;
    Project working_;
    std::shared_ptr<const PreviewScene> base_;
    std::vector<Packet> input_;
    std::vector<std::unique_ptr<Gesture>> arms_;
    std::vector<std::optional<Patch>> last_;
    Packet transform(Packet, unsigned) const;

public:
    SymmetryStroke(const Document&, const StrokeOptions&, VectorBrushStrokeSample, PenAxes,
                   std::shared_ptr<StrokeSurface>);
    void feed(VectorBrushStrokeSample, PenAxes);
    std::optional<Patch> preview();
    bool finish(Document&, VectorBrushStrokeSample, PenAxes, std::optional<Patch>*);
};
}  // namespace retas::studio
