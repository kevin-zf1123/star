#pragma once
#include "retas/brush/engine.hpp"
#include "retas/archive.hpp"
#include <nlohmann/json_fwd.hpp>

namespace retas::brush::sut {
struct MissingMaterial : std::runtime_error {
    MissingMaterial() : std::runtime_error("brush.sut_missing") {}
};
using View = std::span<const std::uint8_t>;
Image read_image_blocks(View parameter_and_tiles, bool tip);
std::vector<std::string> links(View input);
nlohmann::ordered_json unpack_material(View archive, std::string_view item, bool tip);
}  // namespace retas::brush::sut
