#pragma once
#include "retas/clipboard.hpp"
#include <map>
#include <set>

namespace retas::selection_copy_detail {
using PlaneTargets = std::map<std::size_t, std::vector<std::size_t>>;
using Checks = std::set<std::uint64_t>;
// The clipboard owns its layer array independently of the source document.
// Folder gaps are relative to that array, including gaps of empty subfolders.
struct LayerStack {
    std::shared_ptr<const std::vector<Layer>> layers;
    std::vector<LayerGroup> groups;
    std::vector<std::uint64_t> parents;
    Rect frame;
    bool whole{}, plane{};
};
// Whole layers append at the top. Undo and redo move just that suffix
// between the document and the inverse revision.
struct AppendedStack {
    std::size_t groups;
    int current;
    std::vector<std::int32_t> checked;
    explicit AppendedStack(const DocumentData& before);
    void exchange(DocumentData&, DocumentData& detached) const;
};
std::shared_ptr<const SelectionCopyPacket> copy_stack(const DocumentData&, const PlaneTargets&, const Checks& layers,
                                                      const Checks& groups);
std::shared_ptr<const SelectionCopyPacket> bind_selection(const DocumentData&, const Checks&,
                                                          std::shared_ptr<const SelectionCopyPacket>);
std::optional<Layer> paste_lines(const SelectionCopyPacket&, const DocumentData&, const FloatingTarget*);
struct PreparedPaste {
    static void publish(Document&, const SelectionCopyPacket&, std::optional<Layer>, const std::string& label);
};
bool can_paste_stack(const SelectionCopyPacket&, const DocumentData&);
RegionSelection stack_selection(const SelectionCopyPacket&, const DocumentData&, const RegionSelection&);
void append_stack(DocumentData&, const SelectionCopyPacket&);
}  // namespace retas::selection_copy_detail
