#pragma once
#include "retas/document.hpp"
#include <stop_token>

namespace retas::studio {
// A thumbnail gesture samples full-resolution content. Snapshot only the
// chosen layer or subtree before handing the read to a worker.
class LayerSelection {
    DocumentData source_;
    std::optional<Raster> alpha_;
    int left_{}, top_{};
    bool inverted_{};

public:
    LayerSelection(const DocumentData&, std::size_t layer, std::uint64_t folder, bool mask);
    bool small() const;
    RegionSelection read(std::stop_token stop = {}) const;
};
}  // namespace retas::studio
