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
// Folder projects have two independent hierarchies. The filmstrip uses
// storage folders, while the flipper follows the workspace composition.
// CLIP and unsaved drawings use their stage when no folder tree exists.
enum class FilmGrouping { Storage, Timeline };
struct StageListing;
std::vector<FilmGroup> film_groups(const Project&, const StageListing* workspace = nullptr,
                                   FilmGrouping = FilmGrouping::Storage);
std::optional<TimelineStage> directory_stage(const Project&, const StageListing&);
}  // namespace retas::studio
