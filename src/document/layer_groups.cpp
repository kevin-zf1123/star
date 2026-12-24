#include "layer_groups.hpp"
#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>

namespace retas::folders {
namespace {
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("layers.invalid_appearance");
}
bool blend_mode(unsigned mode) {
    return mode <= 26 || mode == 36 || mode == LayerAppearance::pass_through;
}
}  // namespace

bool valid_name(std::string_view value) {
    if (value.size() > 65535)
        return false;
    // Folder names are UTF-8 even in a document using a legacy code page.
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<unsigned char>(value[i++]);
        if (first < 32 || first == 127)
            return false;
        if (first < 128)
            continue;
        if (first < 0xc2 || first > 0xf4)
            return false;
        unsigned more = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (more > value.size() - i)
            return false;
        auto second = static_cast<unsigned char>(value[i]);
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second > 0x9f) || (first == 0xf0 && second < 0x90) ||
            (first == 0xf4 && second > 0x8f))
            return false;
        for (unsigned n = 0; n < more; ++n)
            if ((static_cast<unsigned char>(value[i++]) & 0xc0) != 0x80)
                return false;
    }
    return true;
}

void validate(std::span<const LayerGroup> groups) {
    check(groups.size() <= max_groups);
    std::map<Id, Id> parents;
    for (auto& g : groups) {
        check(g.id && g.id != UINT64_MAX && blend_mode(g.blend) && g.opacity <= 100 && valid_name(g.name) &&
              (!g.label || *g.label <= 0xffffff) && (!g.mask || (g.mask->depth == 8 && !g.mask->color_order)) &&
              parents.try_emplace(g.id, g.parent).second);
    }
    for (auto& g : groups) {
        unsigned depth = 0;
        for (Id id = g.id; id;) {
            auto found = parents.find(id);
            check(found != parents.end() && ++depth <= max_depth);
            id = found->second;
        }
    }
}

Tree::Tree(const DocumentData& d) {
    validate(d.groups);
    nodes_.try_emplace(0);
    for (auto& g : d.groups) {
        nodes_[g.id].value = g;
        next_ = std::max(next_, g.id + 1);
    }
    // Older appearance records store the group's settings on every member.
    // Seed one folder per identity when reading such a drawing.
    std::vector<Id> legacy;
    std::map<Id, std::size_t> first;
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        const auto& style = d.layers[i].appearance;
        auto id = style.group;
        if (id && !nodes_.contains(id)) {
            check(id != UINT64_MAX && nodes_.size() <= max_groups);
            legacy.push_back(id);
            nodes_[id].value = {id, 0, i, {}, style.group_blend, style.group_opacity, style.group_visible};
            next_ = std::max(next_, id + 1);
        }
        nodes_.at(id).children.push_back({0, i});
        for (; id && first.try_emplace(id, i).second; id = nodes_.at(id).value.parent) {
        }
    }
    auto link = [&](const LayerGroup& g) {
        auto& node = nodes_.at(g.id);
        auto found = first.find(g.id);
        node.value.gap = found == first.end() ? std::min(g.gap, d.layers.size()) : found->second;
        nodes_.at(g.parent).children.push_back({g.id, 0});
    };
    for (auto& g : d.groups)
        link(g);
    for (auto id : legacy)
        link(nodes_.at(id).value);
    for (auto& [_, n] : nodes_) {
        // Empty folders at gap i precede native layer i. Stable sorting
        // preserves the order of two empty folders occupying the same gap.
        auto key = [&](Item child) {
            if (!child.folder)
                return std::pair{child.layer, 2};
            return std::pair{at(child.folder).value.gap, first.contains(child.folder) ? 1 : 0};
        };
        if (n.children.size() > 1)
            std::stable_sort(n.children.begin(), n.children.end(), [&](Item a, Item b) { return key(a) < key(b); });
    }
}
Id Tree::parent(Item item, const DocumentData& d) const {
    return item.folder ? at(item.folder).value.parent : d.layers.at(item.layer).appearance.group;
}
std::vector<Id> Tree::ancestors(Id id) const {
    std::vector<Id> result;
    for (; id; id = at(id).value.parent) {
        check(result.size() < max_depth);
        result.push_back(id);
    }
    std::ranges::reverse(result);
    return result;
}
bool Tree::contains(Id group, Id id) const {
    unsigned depth = 0;
    for (; id; id = at(id).value.parent) {
        if (id == group)
            return true;
        check(++depth <= max_depth);
    }
    return false;
}
Id Tree::add(Id parent, std::string name) {
    check(next_ != UINT64_MAX && nodes_.contains(parent) && nodes_.size() <= max_groups && valid_name(name));
    auto id = next_++;
    nodes_[id].value = {id, parent, 0, std::move(name)};
    return id;
}
void Tree::ungroup(Id id) {
    check(id != 0);
    const auto& folder = at(id);
    auto parent_id = folder.value.parent;
    auto& siblings = at(parent_id).children;
    auto it = std::ranges::find(siblings, Item{id, 0});
    check(it != siblings.end());
    it = siblings.erase(it);
    for (auto entry : folder.children)
        if (entry.folder)
            at(entry.folder).value.parent = parent_id;
    siblings.insert(it, folder.children.begin(), folder.children.end());
    nodes_.erase(id);
}

void rebuild_effects(DocumentData& d) {
    if (d.groups.empty())
        return;
    validate(d.groups);
    std::map<Id, const LayerGroup*> groups;
    for (auto& f : d.groups)
        groups.emplace(f.id, &f);
    for (auto& layer : d.layers) {
        auto& a = layer.appearance;
        a.group_locked = false;
        if (!a.group)
            continue;
        auto id = a.group;
        check(groups.contains(id));
        a.group_opacity = groups.at(id)->opacity;
        a.group_blend = groups.at(id)->blend;
        a.group_visible = true;
        for (; id; id = groups.at(id)->parent) {
            auto g = groups.at(id);
            a.group_locked |= g->locked;
            if (!g->visible || !g->opacity)
                a.group_visible = false;
        }
    }
}
void Tree::publish(DocumentData& d) const {
    std::vector<LayerGroup> groups;
    std::vector<std::pair<std::size_t, Id>> order;
    std::vector<bool> used(d.layers.size());
    std::set<Id> visited;
    auto visit = [&](auto&& self, Id id, unsigned depth) -> void {
        check(depth <= max_depth && visited.insert(id).second);
        for (auto item : at(id).children) {
            if (item.folder) {
                auto& out = groups.emplace_back(at(item.folder).value);
                out.parent = id;
                out.gap = order.size();
                self(self, item.folder, depth + 1);
            } else {
                check(item.layer < used.size() && !used[item.layer]);
                used[item.layer] = true;
                order.emplace_back(item.layer, id);
            }
        }
    };
    visit(visit, 0, 0);
    check(visited.size() == nodes_.size() && order.size() == d.layers.size());
    validate(groups);
    std::vector<Layer> output;
    output.reserve(order.size());
    auto active = d.current_layer;
    for (auto [i, id] : order) {
        if (active == int(i))
            d.current_layer = int(output.size());
        auto& a = d.layers[i].appearance;
        a.group = id;
        a.group_blend = LayerAppearance::pass_through;
        a.group_opacity = 100;
        a.group_locked = false;
        a.group_visible = true;
        output.push_back(std::move(d.layers[i]));
    }
    d.groups = std::move(groups);
    d.layers = std::move(output);
    rebuild_effects(d);
}
}  // namespace retas::folders
