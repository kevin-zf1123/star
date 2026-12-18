#pragma once
#include "retas/studio/process.hpp"
#include "retas/vector_geometry.hpp"
#include <vector>
#include <algorithm>
#include <cmath>

namespace retas::studio {
// A stamp maps pixel centres in document coordinates. For the raster branch
// pull() finds a source location. For a vector curve push() evaluates the
// inverse of that same stamp, in the opposite order of composition.
struct Deformation {
    enum Kind { Translation, Radial, Rotation };
    Kind kind{};
    VectorPoint center{}, shift{};
    double radius{},feather{},power{};
    double weight(double distance) const {return std::clamp((radius-distance)/feather,0.,1.);}
    VectorPoint push(VectorPoint) const;
    VectorPoint pull(VectorPoint) const;
    Deformation local(double x,double y,double scale) const;
    double travel() const;
};
std::vector<Deformation> deformation_steps(const ProcessSettings&,ToolPoint,ToolPoint,
                                            bool pulse,Rect viewport);
bool radial_tool(Output);
} // namespace retas::studio
