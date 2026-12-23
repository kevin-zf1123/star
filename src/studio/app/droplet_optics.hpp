#pragma once
#include <spiderui/ui.hpp>
#include <algorithm>

namespace retas::studio {
// Small controls sit close to the paper. A gap intended for a floating
// window would refract distant strokes into an unrelated button, and a
// stationary handle would have to redraw for ink several controls away.
inline ui::Glass droplet_glass(ui::Glass lens, float radius) {
    lens.bevel = std::min(lens.bevel, std::max(.5f, radius));
    lens.distance = std::min(lens.distance, lens.bevel * .10f);
    return lens;
}
}  // namespace retas::studio
