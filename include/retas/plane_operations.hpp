#pragma once

#include "document.hpp"

#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

namespace retas {

// PaintMan persists these exact category values in BatchSplit/PlaneType.
enum class PlaneSplitTarget : std::uint32_t {
    MaskCurrent = 0,
    MainLine = 0x01000000,
    Color = 0x02000000,
};

struct PlaneSplitColor {
    Pixel color{65535, 65535, 65535, 65535};
    std::int32_t done{};
    auto operator<=>(const PlaneSplitColor&) const = default;
};

struct PlaneSplitSettings {
    std::vector<PlaneSplitColor> colors;
    Pixel specify_color{65535, 65535, 65535, 65535};
    std::int32_t specify_color_enabled{};
    PlaneSplitTarget target{PlaneSplitTarget::MaskCurrent};
    std::int32_t other_colors{};
};

PlaneSplitSettings default_plane_split_settings();

// PFF stores RTCOLORREF64 as four little-endian u16 words in R,G,B,A order.
std::uint64_t pack_plane_split_pff_color(Pixel color);
Pixel unpack_plane_split_pff_color(std::uint64_t value);
bool plane_split_color_can_enable(Pixel color);

struct PlaneSplitResult {
    bool handled{true};
    bool changed{};
    bool cancelled{};
    bool topology_changed{};
    std::uint64_t moved_pixels{};
    std::uint64_t cleared_pixels{};
    std::uint64_t recolored_pixels{};
    std::string error;

    bool modified() const { return changed; }
};

// Operates on the current layer. The operation is atomic: cancellation,
// validation failure, and worker failure leave document byte-for-byte
// unchanged at the DocumentData level. Undo/redo ownership remains with the
// caller's Document transaction.
PlaneSplitResult split_document(DocumentData& document,
                                const PlaneSplitSettings& settings,
                                std::stop_token stop = {},bool batch = false,std::array<std::uint64_t,2>* cumulative = nullptr);

// Modern preparation used by the flat-image UI workflow. PaintMan's original
// BatchSplit send modes are a no-op until this binary-color pair already
// exists, so conversion is exposed separately and can be grouped with the
// subsequent BatchSplit call in one caller-owned undo transaction.
PlaneSplitResult prepare_binary_color_layer(DocumentData& document,
                                            std::stop_token stop = {});

} // namespace retas
