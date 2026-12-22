#pragma once
#include "retas/document.hpp"

namespace retas {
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
    const Address* destination(const Layer&) const;
    bool needs_change(const std::vector<Document::Revision>&) const;
    void prepare_history(std::vector<Document::Revision>&);
    void prepare_layer(Layer&);
};
}  // namespace retas
