#pragma once
#include "image.hpp"
#include "retas/studio/project.hpp"
#include <optional>

namespace retas::studio::media {
// Paths and security-scoped bookmarks stay in the local profile. The project
// may carry a frame snapshot, but can never request a new directory scan.
struct StageLink {
    fs::path file;
    Bytes bookmark;
    std::optional<FilmStage> role;
};
struct StageFile {
    std::size_t link{};
    Access access;
    std::string title;
    FilmStage role{};
    LayerCatalog layers;
};
struct StagePage {
    std::size_t file{};
    std::int64_t layer{};
    bool operator==(const StagePage&) const = default;
};
struct StageCatalog {
    std::vector<StageLink> links;
    std::vector<StageFile> files;
    std::vector<std::string> unavailable;
    std::optional<StagePage> exposure(std::size_t file, std::size_t lane, std::size_t frame, unsigned fps = 0) const;
    static std::vector<StageLink> read_links(const fs::path& folder, const fs::path& cut);
    static void save_links(const fs::path& folder, const fs::path& cut, std::span<const StageLink>);
    // Temporary provider files must survive the lifetime of the chooser.
    static fs::path keep_source(const fs::path& source, const fs::path& destination);
    static StageCatalog scan(std::vector<StageLink>, const std::array<std::string, 3>& suffixes);
    static FilmStage classify(const fs::path&, const std::array<std::string, 3>& suffixes);
    static spiderui::Picture load(const Access&, std::int64_t layer);
};
}  // namespace retas::studio::media
