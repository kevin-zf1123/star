#pragma once
#include "../media/gallery.hpp"
#include <spiderui/window.hpp>
#include <future>
#include <deque>
#include <set>

namespace retas::studio {
struct GalleryView {
    enum Operation {
        Open,
        Import,
        Load,
        Remove,
        ImportFolder,
        NewFolder,
        Move,
        Dissolve,
        RenameFile,
        MoveFolder,
        Location,
        Browse
    };
    struct Job {
        Operation operation{};
        spiderui::Id view{};
        std::uint64_t id{};
        fs::path file;
        bool copy{};
        std::shared_ptr<void> lease;
        std::string folder;
        std::vector<std::uint64_t> selection;
        std::string from, before;
    };
    struct Result {
        media::Gallery library;
        media::LibraryImage image;
        std::string folder;
        std::vector<fs::path> linked;
        std::shared_ptr<void> scope;
    };
    media::Gallery library;
    fs::path settings;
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
    enum class Edit { Folder, Child, Rename, Picture, Selection };
    Edit edit{};
    std::string edit_target;
    std::uint64_t edit_image{};
    std::set<std::uint64_t> selection;
    std::optional<std::size_t> anchor;
    std::set<std::string> collapsed;
    bool albums_open{true};
    float album_scroll{};
    std::string album_hover, dragging_folder;
    std::optional<spiderui::Rect> album_insertion;
    std::vector<fs::path> linked;
    fs::path directory;
    std::shared_ptr<void> directory_lease;
    fs::path file;
    std::uint64_t drawing{};
    std::int64_t layer{};
    fs::path layer_source;
    struct Scrub {
        std::size_t page{};
        unsigned frame{};
        std::set<std::uint64_t> included;
        spiderui::Picture last;
        std::string error;
    };
    std::optional<Scrub> scrub;
    std::set<std::int64_t> expanded;
    bool grid{true}, editing{}, tree_open{}, reveal_layer{}, apply_camera{true};
    float scroll{}, tile{}, tree_scroll{};
    std::uint64_t followed{};
    std::string follow_label;
    std::optional<std::size_t> reorder_hover;
};
struct BrowserItem {
    std::string name, group;
    fs::path file;
    std::uint64_t record{}, drawing{};
    std::string folder;
    std::vector<std::string> aliases;
    std::uint64_t serial{};
};
enum class PictureOrder { Numeric, Name, Created, Modified, Custom };
struct BrowserRule {
    PictureOrder order{};
    bool descending{}, follow{};
    std::string prefix, suffix, contains;
    std::vector<std::string> manual;
    bool matches(std::string_view filename) const;
    bool operator==(const BrowserRule&) const = default;
};
struct BrowserRules {
    std::map<std::string, BrowserRule, std::less<>> entries;
    std::map<fs::path, std::pair<std::int64_t, std::int64_t>> dates;
    fs::path file;
    Bytes original;
    void load(const fs::path&);
    void save();
    BrowserRule lookup(std::string scope) const;
    void sort(std::vector<BrowserItem>&, const BrowserRule&);
    void reorder(const std::string&, const std::vector<BrowserItem>&, std::size_t from, std::size_t to);
    static std::string number(std::string_view name);
    static std::string identity(const BrowserItem&);
};
struct BrowserEditor {
    spiderui::Id view{};
    std::string scope;
    BrowserRule value;
    bool inherit{}, nested{}, all_projects{};
};
struct BrowserImages {
    struct Key {
        fs::path file;
        std::uint64_t record{};
        unsigned thumbnail{};
        std::int64_t layer{};  // -1 catalog, 0 composite, positive source id
        bool crop{};
        std::size_t page{};
        unsigned frame{};
        std::set<std::uint64_t> included;
        bool apply_camera{true};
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
    struct AlbumRow {
        std::string key, title;
        unsigned level{};
        std::size_t count{};
        bool children{}, collapsed{};
    };
    struct Shelf {
        spiderui::Id host{}, canvas{};
        std::vector<AlbumRow> folders;
        float row{};
    };
    std::map<spiderui::Id, Shelf> shelves;
    std::map<spiderui::Id, Grid> grids;
    std::map<spiderui::Id, spiderui::Id> trees;
    std::map<spiderui::Id, BrowserItem> detail;
    std::uint64_t panel_owner{};
    std::set<std::pair<std::uint64_t, std::uint64_t>> borrowed;
    std::map<Key, Image> loaded;
    std::map<spiderui::Id, std::set<Key>> filmstrip;
    Key pending;
    std::uint64_t serial{}, launch{};
    std::future<media::ReferenceImage> task;
};
}  // namespace retas::studio
