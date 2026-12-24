#pragma once
#include "retas/document.hpp"

namespace retas {
// Keep mask dependency checks identical for the layer and its effects. The
// callback sees references (including constness) owned by the document.
template <class Owner, class F> void visit_owner_masks(Owner& owner, F&& callback) {
    auto visit = [&](auto& item) {
        if (item.mask_source)
            callback(*item.mask_source);
    };
    if constexpr (requires { owner.appearance; }) {
        visit(owner.appearance);
        for (auto& item : owner.appearance.effects.nodes)
            visit(item);
    } else
        for (auto& item : owner.effects.nodes)
            visit(item);
}
template <class Data, class F> void visit_mask_sources(Data& data, F&& callback) {
    for (auto& layer : data.layers)
        visit_owner_masks(layer, callback);
    for (auto& group : data.groups)
        visit_owner_masks(group, callback);
}
// A drawing address belongs to the cut. Rebase its occurrences in an
// artwork history without making a new drawing edit. Prepare all documents
// on the editor thread before applying the no-throw changes.
class MaskRelocation {
public:
    struct Address {
        int bank{};
        std::string track, drawing;
        auto operator<=>(const Address&) const = default;
    };
    std::map<Address, Address> moves;
    void prepare(Document&);
    void apply() noexcept;

private:
    using Group = std::shared_ptr<const Document::CompoundEdit>;
    std::vector<std::pair<MaskSource*, Address>> patches_;
    std::vector<std::pair<Group*, Group>> groups_;
    std::vector<Document*> dirty_;
    const Address* destination(const MaskSource&) const;
    bool needs_change(const std::vector<Document::Revision>&) const;
    void prepare_history(std::vector<Document::Revision>&);
    template <class T> void prepare_owner(T& owner) {
        visit_owner_masks(owner, [&](MaskSource& source) {
            if (auto* route = destination(source))
                patches_.emplace_back(&source, *route);
        });
    }
};
}  // namespace retas
