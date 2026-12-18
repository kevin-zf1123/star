#pragma once
#include "../../io/brush/sut.hpp"
#include "retas/brush/archive.hpp"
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
struct BrushBook {
    std::filesystem::path path;
    brush::Library factory, edited;
    std::future<InstalledBrushes> loading;
    struct Incoming {
        std::filesystem::path file;
        std::shared_ptr<void> lease;
        bool sut{}, normalize{};
        std::string shelf;
    };
    std::deque<Incoming> imports;
    std::string importing_name,importing_shelf;
    bool importer_busy() const { return !imports.empty() || importing.valid(); }
    std::future<brush::sut::Collection> importing;
    std::future<brush::Style> baking;
    std::string baking_id;
    std::uint64_t baking_revision{};
    std::future<void> saving;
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
} // namespace retas::studio
