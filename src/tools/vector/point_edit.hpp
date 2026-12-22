#pragma once
#include "retas/studio/gesture.hpp"
#include <map>

namespace retas::studio {
// The line projection identifies the pressed span in stored direction.
// Split fragments retain their source brush through the returned parent map.
bool change_control(Document&, const brush::NativeStroke&, PointEdit, std::map<int, int>& parents, StylosInputPlatform,
                    std::stop_token);
bool change_material(Document&, const brush::NativeStroke&, const StrokeOptions&, Rect& damage);
double point_opacity(const Plane&, int line, int vertex);
}  // namespace retas::studio
