#pragma once
#include "../../io/brush/sut_catalog.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/gesture.hpp"
#include <spiderui/ui.hpp>
#include <deque>
#include <future>
#include <map>
#include <optional>

namespace retas::studio {
struct InstalledBrushes {
    brush::Library bundled, edited;
    bool failed{};
};
struct ShelfBox {
    Tool owner{};
    std::string name;
    bool operator==(const ShelfBox&) const = default;
};
struct LocalToolPicker {
    std::string shelf, search, group, chosen, error;
    bool focus{true};
};
struct BrushBook {
    std::optional<brush::sut::Catalog> installed;
    std::future<std::vector<brush::sut::CatalogEntry>> listing;
    std::vector<brush::sut::CatalogEntry> choices;
    std::optional<LocalToolPicker> picker;
#ifdef __ANDROID__
    std::optional<bool> selecting_materials;
#endif
    std::filesystem::path path;
    brush::Library factory, edited;
    std::future<InstalledBrushes> loading;
    struct Incoming {
        std::filesystem::path file;
        std::shared_ptr<void> lease;
        bool sut{}, normalize{};
        std::optional<ShelfBox> target;
    };
    std::deque<Incoming> imports;
    std::optional<ShelfBox> importing_box;
    std::string importing_name, importing_shelf, importing_group;
    bool importer_busy() const { return !imports.empty() || importing.valid(); }
    std::future<brush::sut::Collection> importing;
    std::future<brush::Style> baking;
    std::string baking_id;
    std::uint64_t baking_revision{};
    std::future<void> saving;
    std::future<std::filesystem::path> exporting;
    std::string restore, notice;
    bool dirty{}, protected_file{}, quit{}, ready{};
    void start(const std::filesystem::path& bundle, const std::filesystem::path& settings);
    void save();
    const brush::Preset* initial(std::string_view) const;
};
struct BrushEditor {
    std::string id, name;
    brush::Style style;
    unsigned page{}, driver{}, input{}, taper_target{};
    std::optional<JoinParameter> join;
    bool dirty{}, confirm_delete{};
    float list_offset{}, property_offset{};
    std::optional<std::size_t> node;
    bool drag_node{};
    std::string notice;
    float caption_width{};
    std::map<std::string, std::string> captions;
    std::uint64_t preview_request{}, preview_active{};
    std::future<spiderui::Picture> rendering;
    spiderui::Picture sample;
};
spiderui::Picture material_sample(const brush::Style&);
std::vector<std::string> blend_labels();
std::size_t blend_row(brush::Composite);
brush::Composite blend_value(std::size_t row);
}  // namespace retas::studio
