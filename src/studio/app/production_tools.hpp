#pragma once
#include "retas/color_chart.hpp"
#include "retas/batch_set_archive.hpp"
#include "retas/studio/project.hpp"
#include <atomic>
#include <future>
namespace retas::studio {
struct Charts {
    std::vector<std::shared_ptr<ColorChartDocument>> open;
    std::size_t active{};
    ColorChartPosition index{};
    std::string name, notice;
    std::optional<ColorChartItem> copied;
    Bytes original;
    bool initialized{};
    ColorChartDocument& current();
    void select(ColorChartPosition);
};
struct BatchRevision {
    DrawingKey key;
    std::shared_ptr<Document> target;
    std::shared_ptr<const Bytes> saved;
    std::filesystem::path path;
    Document prepared;
};
struct BatchPreview {
    std::vector<BatchRevision> edits;
    std::size_t skipped{};
    std::size_t planes{}, protected_drawings{};
};
struct LineBatch {
    enum class Target { Main, Trace, Color, All, Position };
    enum class Thickness { Add, Subtract, Scale, Constant };
    Target target{Target::Main};
    Thickness type{Thickness::Scale};
    std::string value{"120"}, source{"#FF0000"}, destination{"#000000"};
    bool visibility{}, show{true}, except{};
    bool width{}, metric{}, color{}, smooth{}, corners{}, corrections{};
    bool edits_ink() const { return width || color || smooth; }
    unsigned smoothing{5};
    std::size_t layer{}, plane{};
};
std::size_t prepare_lines(Document&, const LineBatch&, const std::string& label, std::stop_token);
struct BatchPanel {
    BatchSetArchive archive;
    std::size_t list{}, add{}, selected{}, scope{};
    std::uint64_t project{};
    std::string notice, field;
    std::future<BatchPreview> job;
    std::stop_source cancel;
    std::optional<BatchPreview> ready;
    std::shared_ptr<std::atomic_size_t> progress;
    std::size_t total{};
    bool recording{};
    bool line_mode{};
    LineBatch lines;
    BatchList* recipe();
    void reset();
    void change();
};
}  // namespace retas::studio
