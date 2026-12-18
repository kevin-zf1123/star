#pragma once
#include "../media/gallery.hpp"
#include <spiderui/window.hpp>
#include <future>
#include <deque>
#include <set>

namespace retas::studio {
struct GalleryView {
    enum Operation { Open, Import, Load, Remove, ImportFolder, NewFolder, Move, Dissolve };
    struct Job {
        Operation operation{};
        spiderui::Id view{};
        std::uint64_t id{};
        fs::path file;
        bool copy{};
        std::shared_ptr<void> lease;
        std::string folder;
    };
    struct Result {
        media::Gallery library;
        media::LibraryImage image;
        std::string folder;
    };
    media::Gallery library;
    std::future<Result> task;
    std::deque<Job> queue;
    std::map<std::uint64_t, media::ReferenceImage> images;
    std::map<std::uint64_t, std::string> errors;
    std::string error;
    void start(fs::path root);
    void process();
    void request(Job);
};
struct BrowserView {
    // The group is a UI filter only. File operations always use a catalog
    // record or a discovered file and never interpolate this value in a path.
    std::string group, new_folder;
    fs::path file;
    std::uint64_t drawing{};
    std::int64_t layer{};
    fs::path layer_source;
    bool grid{true}, editing{};
    float scroll{}, tile{112};
};
struct BrowserItem {
    std::string name, group;
    fs::path file;
    std::uint64_t record{}, drawing{};
};
struct BrowserImages {
    struct Key {
        fs::path file;
        std::uint64_t record{};
        unsigned thumbnail{};
        std::int64_t layer{}; // -1 catalog, 0 composite, positive source id
        auto operator<=>(const Key&) const = default;
    };
    struct Grid {
        spiderui::Id host{}, canvas{};
        std::shared_ptr<const std::vector<BrowserItem>> items;
        std::size_t columns{};
        float row{};
        unsigned edge{};
    };
    struct Image {
        spiderui::Picture picture;
        std::string error;
        std::shared_ptr<const media::LayerCatalog> layers;
        bool saved_preview{};
    };
    std::map<spiderui::Id, Grid> grids;
    std::map<spiderui::Id, BrowserItem> detail;
    std::map<Key, Image> loaded;
    Key pending;
    std::uint64_t serial{}, launch{};
    std::future<media::ReferenceImage> task;
};
} // namespace retas::studio
