#include "mask_relocation.hpp"
#include <algorithm>

namespace retas {
const MaskRelocation::Address* MaskRelocation::destination(const Layer& layer) const {
    const auto& link = layer.appearance.mask_source;
    if (!link || link->kind != MaskSource::Kind::Drawing)
        return nullptr;
    auto it = moves.find({link->bank, link->track, link->drawing});
    return it == moves.end() ? nullptr : &it->second;
}

// Artwork snapshots and detached layers can restore a live link on a later
// undo. Typed pixel and curve edits only exchange the content of their owner.
bool MaskRelocation::needs_change(const std::vector<Document::Revision>& stack) const {
    auto matches = [this](const Layer& layer) { return destination(layer) != nullptr; };
    for (const auto& item : stack) {
        if (std::ranges::any_of(item.data.layers, matches))
            return true;
        if (auto* add = std::get_if<Document::AddLayerEdit>(&item.runtime)) {
            if (add->detached && matches(*add->detached))
                return true;
        } else if (auto* drop = std::get_if<Document::DeleteLayersEdit>(&item.runtime)) {
            if (std::ranges::any_of(drop->detached, matches))
                return true;
        } else if (auto* group = std::get_if<Group>(&item.runtime); group && *group) {
            if (needs_change((*group)->past) || needs_change((*group)->future))
                return true;
        }
    }
    return false;
}
void MaskRelocation::prepare_layer(Layer& layer) {
    if (auto* route = destination(layer))
        patches_.emplace_back(&*layer.appearance.mask_source, *route);
}
void MaskRelocation::prepare_history(std::vector<Document::Revision>& stack) {
    for (auto& item : stack) {
        for (auto& layer : item.data.layers)
            prepare_layer(layer);
        if (auto* add = std::get_if<Document::AddLayerEdit>(&item.runtime)) {
            if (add->detached)
                prepare_layer(*add->detached);
        } else if (auto* drop = std::get_if<Document::DeleteLayersEdit>(&item.runtime)) {
            for (auto& layer : drop->detached)
                prepare_layer(layer);
        } else if (auto* group = std::get_if<Group>(&item.runtime); group && *group) {
            if (!needs_change((*group)->past) && !needs_change((*group)->future))
                continue;
            auto next = std::make_shared<Document::CompoundEdit>(**group);
            prepare_history(next->past);
            prepare_history(next->future);
            groups_.emplace_back(group, std::move(next));
        }
    }
}
void MaskRelocation::prepare(Document& doc) {
    if (moves.empty())
        return;
    const auto before = patches_.size();
    for (auto& layer : doc.data.layers)
        prepare_layer(layer);
    if (before != patches_.size())
        dirty_.push_back(&doc);
    prepare_history(doc.undo_);
    prepare_history(doc.redo_);
}
void MaskRelocation::apply() noexcept {
    for (auto& [link, to] : patches_) {
        link->track.swap(to.track);
        link->drawing.swap(to.drawing);
        link->bank = std::int8_t(to.bank);
    }
    for (auto& [original, next] : groups_)
        original->swap(next);
    for (auto* doc : dirty_)
        doc->masks_updated();
}
}  // namespace retas
