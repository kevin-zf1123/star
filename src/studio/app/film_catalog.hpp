#pragma once
#include "retas/studio/motion.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace retas::studio {
struct FilmLane {
    std::string key, title, path;
    std::vector<DrawingId> ids;
    std::vector<std::filesystem::path> files;
    std::optional<MotionTrack> column;
    StageId node{};
    std::vector<std::string> ancestors;
    std::size_t size() const { return ids.size() + files.size(); }
};
struct FilmBranch {
    std::string key, name;
    std::vector<std::string> ancestors;
    bool camera{};
};
struct FilmGroup {
    std::string key, title;
    bool camera{};
    std::vector<FilmBranch> folders;
    std::vector<FilmLane> lanes;
};
// Shared file and native layer identities for the filmstrip and flipper.
// A loose image has a path only. Looking at it never registers a film.
struct StageListing;
std::vector<FilmGroup> film_groups(const Project&, const StageListing* workspace = nullptr);
}  // namespace retas::studio
