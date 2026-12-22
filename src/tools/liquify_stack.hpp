#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
// Captures the editable layer/plane set once, at pen-down. All participants
// share one trajectory and publish one history item on release.
class LiquifyStack {
    struct State;
    std::unique_ptr<State> state_;

public:
    LiquifyStack(const Document&, const StrokeOptions&, VectorBrushStrokeSample, std::shared_ptr<StrokeSurface>);
    ~LiquifyStack();
    bool append(VectorBrushStrokeSample, bool stationary);
    std::vector<Rect> flush(bool final);
    const DocumentData& data() const;
    bool commit(Document&);
};
}  // namespace retas::studio
