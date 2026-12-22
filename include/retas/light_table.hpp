#pragma once
#include "preview.hpp"
#include <array>
#include <span>

namespace retas {
enum class LightTableSourceMode { All, OnlyLine, OnlyPaint };
// 440500 default reference profile: 32-bit complement scratch, whole visible
// stack, no background fill, then profile-dependent straight-RGB conversion.
// Only filters retain All when the source has no material owner.
Raster prepare_light_table_source(const DocumentData&, LightTableSourceMode mode = LightTableSourceMode::All);
enum class LightTableTextFonts { None, Platform };
// Explicit independent positive-placement Text/Indication source generation.
// Hidden, filtered and empty Text does not
// initialize fonts; external display caches are ignored by this provider.
// Also admits Ruler/Shape owner32/64 caches at bounded actual owner DPI;
// nonmatching cache DPI retains preparation and omits transfer.
// Line/Vert-Line/Temp/Paint/Select use bounded mixed-DPI document-sized
// target32 redraws with consumer-specific geometry/material certificates,
// with effective density0..100/modes1..5, shared costs and root-copy semantics.
Raster prepare_light_table_source(const DocumentData&, LightTableSourceMode, LightTableTextFonts, std::stop_token = {});
enum class LightTableVectorQuality { Normal1, AA2 };
// Explicit platform reference quality for direct Line/Temp/Paint/Select redraws.
// Existing overloads retain Normal1; Ruler/Shape cache sampling is separate.
Raster prepare_light_table_source(const DocumentData&, LightTableSourceMode, LightTableTextFonts,
                                  LightTableVectorQuality, std::stop_token);
PreviewPixel light_table_straight(PreviewPixel cache) noexcept;
std::array<double, 6> light_table_matrix(Point source_center, Point destination_center, Point offset, int scale_percent,
                                         int angle_degrees, bool mirror_horizontal = false,
                                         bool mirror_vertical = false);
struct LightTableRow {
    std::uint64_t id{};
    std::shared_ptr<const Raster> source;
    // x'=m[0]*x+m[2]*y+m[4], y'=m[1]*x+m[3]*y+m[5].
    // The matrix locates the rounded AABB. The CPU row reads the original
    // cache at (destination - AABB origin), without inverse resampling.
    std::array<double, 6> source_to_document{1, 0, 0, 1, 0, 0};
    PreviewReferenceOptions options;
};

// Explicit internal 610910 target64 profile, including its byte[3] gate,
// 8-to-16 left shift and squared non-SeeThrough density in every color mode.
// Source is a prepared straight 32-bit sample; destination is a word cache.
Pixel light_table_reference_behind64(Pixel destination, PreviewPixel source, PreviewReferenceOptions options = {});

// 610100 dispatches on cache depth. Canonical BGRA32/BGRA64 storage only.
// Mixed depths retain the source's pixel step AND row stride on the target.
// Returns a COW candidate; an unsafe physical span is rejected atomically.
Raster light_table_cache_behind(const Raster& destination, const Raster& cache, Rect region);

// Immutable prepared sources, shared across placement/color/opacity changes.
// Preparation normalizes readable raster formats to straight BGRA32. Missing
// source tiles become transparent white through the Raster read contract.
// This is a safe preparation policy, not the native unchecked bitmap lock.
// Serialize preparation with source writes; use Raster COW mutators afterwards.
// Raw mutable tile aliases are outside the snapshot guarantee.
class LightTableScene {
    struct Impl;
    std::shared_ptr<const Impl> impl_;

public:
    explicit LightTableScene(std::span<const LightTableRow>, const LightTableScene* previous = nullptr);
    Rect row_bounds(std::size_t index) const;
    PreviewImage render(Rect region) const;
    // Page-sized requests can retain sparse coverage. Each result is clipped
    // to a 256-pixel document tile; all rows still compose in native order.
    std::vector<PreviewImage> render_sparse(Rect region) const;
    // Internal row-to-target profile; production PaintMan set caches are 32-bit.
    Raster render_rows(const Raster& destination, Rect region) const;
};
}  // namespace retas
