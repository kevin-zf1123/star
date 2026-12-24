#pragma once
#include "../media/clip_layout.hpp"
#include "../strict_json.hpp"

namespace retas::studio::clip_archive {
using exchange::Json;
Json write_composition(const TimelineStage&, bool recovery);
TimelineStage read_composition(const Json&);
Json frames(const AnimationPaper&);
AnimationPaper read_frames(const Json&);
inline Json paper(const ClipPaper& p) {
    return {{"name", p.name}, {"rgb", p.color}, {"visible", p.visible}, {"opacity", p.opacity}};
}
inline ClipPaper read_paper(const Json& raw) {
    ClipPaper p;
    p.name = raw.at("name").get<std::string>();
    p.color = raw.at("rgb").get<std::array<std::uint32_t, 3>>();
    p.opacity = raw.at("opacity").get<unsigned>();
    p.visible = raw.at("visible").get<bool>();
    if (p.opacity > 256)
        throw std::invalid_argument("clip.invalidDocument");
    return p;
}
}  // namespace retas::studio::clip_archive
