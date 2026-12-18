#pragma once
#include "retas/document.hpp"
#include <vector>

namespace paintman {
// Target activation and selection markers are runtime state and need not
// advance the content generation. Freeze them across notifying UI refreshes.
class EditTargetSnapshot {
    struct Layer {
        int selected{},current_plane{};
        std::vector<std::int32_t> planes;
    };
    int current_layer_{};
    std::vector<Layer> layers_;
    retas::RegionSelection selection_;
    std::uint64_t selection_generation_{};
public:
    explicit EditTargetSnapshot(const retas::Document& document)
        :current_layer_(document.data.current_layer),selection_(document.region_selection),
         selection_generation_(document.region_selection_generation()){
        layers_.reserve(document.data.layers.size());
        for(const auto& layer:document.data.layers){
            Layer target{layer.common.flags[2],layer.current_plane,{}};
            target.planes.reserve(layer.planes.size());
            for(const auto& plane:layer.planes)target.planes.push_back(plane.common.flags[2]);
            layers_.push_back(std::move(target));
        }
    }
    bool matches(const retas::Document& document) const noexcept{
        if(document.region_selection_generation()!=selection_generation_||document.region_selection!=selection_
            ||document.data.current_layer!=current_layer_||document.data.layers.size()!=layers_.size())return false;
        for(std::size_t i=0;i<layers_.size();++i){
            const auto& layer=document.data.layers[i];const auto& target=layers_[i];
            if(layer.common.flags[2]!=target.selected||layer.current_plane!=target.current_plane||layer.planes.size()!=target.planes.size())return false;
            for(std::size_t p=0;p<target.planes.size();++p)if(layer.planes[p].common.flags[2]!=target.planes[p])return false;
        }
        return true;
    }
};
}
