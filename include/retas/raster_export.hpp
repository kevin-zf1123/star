#pragma once
#include "document.hpp"
#include <stop_token>

namespace retas {
enum class RasterExportSize { Original, Pixels, Resolution };
enum class RasterExportTextFonts { None, Qt };
enum class RasterExportCategory {
    Draw, Paint, RasterNormal, Draft, Modify, Indicate, Shadow, Select,
    Mask, Text, CameraFrame, Shape, Ruler, Grid, Guide, VanishingPoint
};
struct RasterExportOptions {
    RasterExportSize size{RasterExportSize::Original};
    // Zero uses the corresponding source-document dialog initial value.
    int width{},height{};
    double dpi{};
    bool whole{};
    std::array<bool,16> include{true,true,true,false,false,true,true,false,
        true,true,true,true,false,false,false,false};
    int trace_type{1},trace_value{100};
    bool change_main_line_color{};
    std::uint64_t main_line_color{0xffff000000000000ull};
    // Created lazily after category/visibility admission. Uses the native
    // Text mask terminal, independently of ordinary display caches.
    // An admitted Qt request requires the application main thread and the
    // optional offscreen font runtime. Existing QCore-only hosts are rejected;
    // borrowed GUI applications must remain alive throughout the call.
    RasterExportTextFonts text_fonts{RasterExportTextFonts::None};
    // Finish output thresholds the resolved coverage of each vector line
    // plane independently. The ordinary raster-export command leaves it unset.
    std::optional<unsigned> vector_binary_level;
};
struct RasterExportPage {
    BaseInfo base;
    std::array<int,2> offset{};
};
RasterExportPage raster_export_page(const BaseInfo&, const RasterExportOptions&);
struct ShadowLayerOptions {
    int density{40};
    bool joint_line{},include_normal{};
    double joint_gap_px{5};
    bool visible_vectors_only{};
};
// Rebuild the first shadow boundary while retaining the shadow paint plane.
void create_shadow_layer(DocumentData&,const ShadowLayerOptions&,std::stop_token={});
// FILE_EXPORT_RASTER's independently owned32-bit export document. Source
// artwork and derived caches are borrowed synchronously and remain unchanged.
// Throws on invalid/unsupported consumed content, cancellation or cumulative
// resource exhaustion. Callers serialize access against source mutation.
DocumentData prepare_raster_export(const DocumentData&,
    const RasterExportOptions& = {},std::stop_token = {});
}
