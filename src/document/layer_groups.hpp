#pragma once
#include "retas/document.hpp"
#include <map>

namespace retas::folders {
using Id = std::uint64_t;
inline constexpr unsigned max_depth = 32;
inline constexpr std::size_t max_groups = 65535;
struct Item {
    Id folder{};
    std::size_t layer{};
    bool operator==(const Item&) const = default;
};
struct Node {
    LayerGroup value;
    std::vector<Item> children;  // bottom to top, the same order as DocumentData::layers
};
// Edits are staged on a private tree, then flattened to the native layer order
// together with the independent folder nodes. Empty folders keep a gap.
class Tree {
    std::map<Id, Node> nodes_;
    Id next_{1};

public:
    explicit Tree(const DocumentData&);
    Node& at(Id id) { return nodes_.at(id); }
    const Node& at(Id id) const { return nodes_.at(id); }
    Id add(Id parent, std::string name);
    Id parent(Item, const DocumentData&) const;
    std::vector<Id> ancestors(Id) const;
    bool contains(Id group, Id direct_parent) const;
    void ungroup(Id);
    void publish(DocumentData&) const;
};
void validate(std::span<const LayerGroup> folders);
bool valid_name(std::string_view name);
void rebuild_effects(DocumentData&);
}  // namespace retas::folders
