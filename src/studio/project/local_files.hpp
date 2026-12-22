#pragma once
#include "files.hpp"
#include <memory>
#include <vector>

namespace retas::studio {
// Only explicit filesystem requests cross this boundary. ProjectFiles still
// resolves all of its own operations relative to the cut or package root.
struct LocalFiles {
    using Guard = std::vector<fs::path>;
    static bool handles(const ProjectFiles::Change& c) { return c.directory.is_absolute() || c.item.is_absolute(); }
    static std::future<std::vector<ProjectFiles::Entry>> list(fs::path, std::shared_ptr<void> access = {});
    static std::future<ProjectFiles::Receipt> write(ProjectFiles::Change, Guard, bool history);
    static std::vector<ProjectFiles::Item> replay(LocalFileHistory&, const Guard&);
};
}  // namespace retas::studio
