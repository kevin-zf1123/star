#pragma once
#include "retas/document.hpp"
#include <map>
#include <set>

namespace retas::studio {
// A live checkmark follows the object when it moves in the stack. Resolve
// indices once for the immutable snapshot used by a preview or stroke.
struct ArtChecks {
    std::set<std::uint64_t> layers, groups;
    std::set<std::pair<std::uint64_t, std::uint64_t>> planes;
    bool empty() const { return layers.empty() && planes.empty() && groups.empty(); }
    bool operator==(const ArtChecks&) const = default;
};
using ArtTargets = std::map<std::size_t, std::vector<std::size_t>>;
enum class ArtUse { Warp, Transform, Clipboard, Clear };
ArtTargets selected_art(const DocumentData&, const ArtChecks&, ArtUse);
void mark_art(DocumentData&, const ArtTargets&);
void restore_art_marks(DocumentData&, const DocumentData&);
}  // namespace retas::studio
