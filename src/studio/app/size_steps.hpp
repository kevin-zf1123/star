#pragma once
#include <algorithm>
#include <cmath>

namespace retas::studio {
// Build the same ladder in both directions. Dividing a rounded size by
// the growth factor would skip e.g. 18 on the way back from 20.
inline double next_pixel_size(double size,bool larger,double maximum,bool integral=false) {
    const double step=integral?1.:.5;
    if(!std::isfinite(size) || !std::isfinite(maximum) || maximum<step)return size;
    if(larger && size>=maximum)return size;
    if(!larger && size<=step)return size;
    double prior=step;
    auto project=[integral](double v){return integral?std::max(1.,std::round(v)):v;};
    for(double value=.5;value<=maximum;) {
        const double candidate=project(value);
        if(larger && candidate>=size+step-1e-8)return std::min(maximum,candidate);
        if(!larger && candidate>size-step+1e-8)return prior;
        prior=candidate;
        double next=std::max(value+.5,std::round(value*1.2*2)*.5);
        if(next>=10) {
            const double decade=std::pow(10.,std::floor(std::log10(next)));
            for(const double multiple:{decade,decade*.5}) {
                const auto aligned=std::round(next/multiple)*multiple;
                if(aligned>value && std::abs(next-aligned)<=aligned*(multiple==decade?.08:.05)) {
                    next=aligned;
                    break;
                }
            }
        }
        if(next<=value || !std::isfinite(next))break;
        value=next;
    }
    return larger?maximum:prior;
}
inline double next_material_size(double size,int unit,bool larger) {
    if(unit)return std::max(.01,size+(larger?.01:-.01));
    return next_pixel_size(size,larger,std::max(2000.,size));
}
} // namespace retas::studio
