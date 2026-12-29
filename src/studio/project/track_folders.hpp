#pragma once
#include "../paths.hpp"
#include "retas/studio/project.hpp"
#include <map>

namespace retas::studio::track_folders {
using Moves = std::map<fs::path, fs::path>;
void publish_clip_and_tasks(CutDelivery&, std::shared_ptr<const Bytes> prior, std::shared_ptr<const Bytes> updated,
                            const fs::path& tasks, const Production& before, const Production& after,
                            const std::shared_ptr<StarPackage>&);

// Both directions use cut-relative directories. Filenames and nested assets
// keep their spelling even when the whole track changes its name.
inline fs::path renamed(const fs::path& root, const fs::path& path, const Moves& moves) {
    if (path.empty() || moves.empty())
        return path;
    const auto member = path.lexically_relative(root);
    for (const auto& [dest, original] : moves) {
        if (original.empty())
            continue;
        const auto suffix = member.lexically_relative(original);
        if (!suffix.empty() && *suffix.begin() != "..")
            return suffix == "." ? root / dest : root / dest / suffix;
    }
    return path;
}
inline fs::path original(const fs::path& path, const Moves& moves) {
    for (auto folder = path.parent_path(); !folder.empty(); folder = folder.parent_path())
        if (auto it = moves.find(folder); it != moves.end() && !it->second.empty())
            return it->second / path.lexically_relative(folder);
    return path;
}
}  // namespace retas::studio::track_folders
