#pragma once
#include "retas/score_page_export.hpp"
#include <array>
#include <optional>

namespace retas::score_page_detail {
struct Point {
    double x{}, y{};
};
struct Rect {
    double left{}, top{}, right{}, bottom{};
};
enum class Kind { Line, Frame, Ellipse, Polygon, Polyline, Text };
struct Command {
    Kind kind{};
    Rect rect{};
    std::vector<Point> points;
    std::string text;
    std::uint32_t color{};
    int width{1}, font_points{9}, alignment{1};
    bool fill{}, bold{}, wrap{}, raw_line{};
    std::optional<Rect> clip;
};
struct Budget {
    std::stop_token stop;
    std::uint64_t bytes{}, work{};
    void poll() const;
    void allocate(std::uint64_t);
    void visit(std::uint64_t);
};
struct Page {
    ScorePageLayout layout;
    std::vector<Command> commands;
};
Page prepare(const ScoreData&, int, ScorePageSettings, const ScorePageMetadata&, Budget&);
void validate_font(const ScorePageFont&);
int font_height(int points, const ScorePageFont&);
DocumentData rasterize(const Page&, const ScorePageFont&, Budget&);
}  // namespace retas::score_page_detail
