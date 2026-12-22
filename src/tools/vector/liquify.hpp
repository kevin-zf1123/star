#pragma once
#include "warp_curve.hpp"
#include "retas/studio/gesture.hpp"
#include <map>
#include <set>

namespace retas::drawing_edit {
class LiquidLayer {
    struct State;
    std::unique_ptr<State> state_;

public:
    LiquidLayer(const Document&, std::size_t layer, std::set<std::size_t> planes, std::shared_ptr<const Index>,
                const studio::StrokeOptions&);
    ~LiquidLayer();
    bool append(const studio::Deformation&);
    // Only the final call publishes new native records into the candidate.
    // Output coordinates belong to the document, not to the active layer.
    bool flush(DocumentData&, bool final, std::shared_ptr<const PreviewScene>&, std::vector<Rect>&,
               std::shared_ptr<const Index>&);
    std::size_t visited() const;
};
}  // namespace retas::drawing_edit
