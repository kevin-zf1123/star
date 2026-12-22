#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
class WarpSampler;
class WarpStroke {
    struct State;
    std::unique_ptr<State> s_;

public:
    WarpStroke(const Document&, const StrokeOptions&, VectorBrushStrokeSample, std::weak_ptr<WarpSampler> = {});
    ~WarpStroke();
    bool append(VectorBrushStrokeSample, bool stationary = false);
    // Resolve the newest displacement image at preview or release time.
    // The same target is used for both, without re-sampling prior previews.
    std::vector<Rect> flush(bool release = false);
    const DocumentData& data() const;
    Rect damage() const;
    bool commit(Document&);
    bool accelerated() const;
};
}  // namespace retas::studio
