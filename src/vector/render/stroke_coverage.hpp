#pragma once
#include "../../canvas/planar_tile.hpp"
#include "vector_stored_line.hpp"

namespace retas::vector_render_detail {
// Preserve all four native AA2 samples. Reusing a resolved alpha for another
// stroke would give the wrong result at crossings and along fractional edges.
struct PlaneCoverage {
    using Block = canvas::Tile<std::uint8_t, 4>;
    std::map<TileCoord, std::shared_ptr<Block>> samples;
    Raster alpha;
    std::uint64_t color{};
    // Material coverage and native line samples are independent. The
    // former cannot be folded into AA samples without changing crossings.
    std::shared_ptr<const Raster> material;
    std::optional<std::size_t> child;
};
struct DrawingCoverage {
    std::vector<PlaneCoverage> planes;
    std::size_t slot{};
    // A single-sample drawing retains the exact byte mask alone. AA2 needs
    // the four original samples to compose future strokes at crossings.
    unsigned oversample{2};
    bool detail{};
};
Raster capture_cache(std::span<const StoredLinePlane>,
                     const VectorRenderContext&,
                     std::span<const std::uint8_t>,
                     StoredLineCacheCosts&,
                     std::stop_token,
                     DrawingCoverage*,
                     std::span<const std::shared_ptr<const Raster>> materials={});
void composite_material(Raster& destination,const Raster& material,std::uint64_t color,
                        Rect local,std::stop_token,std::uint64_t& work);
Raster capture_mask(
    const StoredLinePlane&, const VectorRenderContext&, std::stop_token, StoredLineCacheCosts&, PlaneCoverage&);
void append_mask(PlaneCoverage&,
                 const StoredLinePlane&,
                 const VectorRenderContext&,
                 std::vector<TileCoord>& changed);
} // namespace retas::vector_render_detail
