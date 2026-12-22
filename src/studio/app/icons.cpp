#include "icons.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <numbers>

namespace retas::studio {
Glyph symbol(Tool t) {
    using enum Glyph;
    constexpr Glyph list[] = {Pen,       Eraser,     Brush,   Pencil,   Bucket, Pan,     Push,  Width,     Inspect,
                              Zoom,      Rotate,     Dropper, Join,     Smooth, Line,    Curve, Rectangle, Move,
                              LightMove, SelectLine, Shape,   Polyline, Brush,  Wand,    Trace, Object,    Dust,
                              Transform, Text,       Brush,   Push,     Bucket, Palette, Lasso, Ruler,     Duplicate,
                              Grid,      Shape,      Grid,    Line,     Curve,  Layers};
    static_assert(std::size(list) == unsigned(Tool::Last) + 1);
    return list[unsigned(t)];
}
Glyph symbol(Panel t) {
    using enum Glyph;
    constexpr Glyph list[] = {Keyboard,  Pen,    Palette,  Sliders, Swatches, History,  Screen, Sliders,
                              Navigator, File,   Sheet,    Layers,  Film,     Timeline, Light,  History,
                              Check,     Screen, Swatches, Sliders, Brush,    Link,     Wrench};
    static_assert(std::size(list) == unsigned(Panel::ToolDetail) + 1);
    return list[unsigned(t)];
}
namespace {
using ui::Point;
struct Ink {
    unsigned side;
    float scale;
    std::shared_ptr<ui::Image> image;
    explicit Ink(unsigned pixels) : side(pixels), scale(pixels / 24.f), image(std::make_shared<ui::Image>(side, side)) {
        // White RGB outside the glyph prevents dark halos under linear sampling.
        for (std::size_t i = 0; i < image->rgba.size(); i += 4)
            image->rgba[i] = image->rgba[i + 1] = image->rgba[i + 2] = 255;
    }
    void edge(Point a, Point b, float width = 1.75f) {
        const auto dx = b.x - a.x, dy = b.y - a.y;
        const float n = dx * dx + dy * dy;
        auto bound = [this](float f) { return std::clamp(int(std::floor(f * scale)), 0, int(side) - 1); };
        const auto l = bound(std::min(a.x, b.x) - width), r = bound(std::max(a.x, b.x) + width);
        const auto t = bound(std::min(a.y, b.y) - width), bottom = bound(std::max(a.y, b.y) + width);
        for (int j = t; j <= bottom; ++j)
            for (int i = l; i <= r; ++i) {
                const float x = (i + .5f) / scale - a.x, y = (j + .5f) / scale - a.y;
                float f = n ? std::clamp((x * dx + y * dy) / n, 0.f, 1.f) : 0;
                const float coverage =
                    std::clamp((width * .5f - std::hypot(x - dx * f, y - dy * f)) * scale + .5f, 0.f, 1.f);
                auto p = image->rgba.data() + (j * side + i) * 4;
                p[0] = p[1] = p[2] = 255;
                p[3] = std::max(p[3], std::uint8_t(std::lround(255 * coverage)));
            }
    }
    void line(std::initializer_list<Point> path, float w = 1.75f) {
        auto p = *path.begin();
        for (auto it = path.begin() + 1; it != path.end(); ++it) {
            edge(p, *it, w);
            p = *it;
        }
    }
    void dot(float x, float y, float size = 3) { edge({x, y}, {x, y}, size); }
    void arc(float x, float y, float radius, float from = 0, float to = 360, float width = 1.75f) {
        auto at = [&](float deg) {
            auto a = deg * std::numbers::pi_v<float> / 180;
            return Point{x + radius * std::cos(a), y + radius * std::sin(a)};
        };
        // Subdivide circular paths in device space rather than retaining a
        // fixed polygon when the user enlarges the orb on a Retina screen.
        const auto arc_length = std::abs(to - from) * std::numbers::pi_v<float> / 180 * radius * scale;
        const int n = std::max(1, int(std::ceil(arc_length)));
        auto p = at(from);
        for (int i = 1; i <= n; ++i) {
            auto q = at(std::lerp(from, to, float(i) / n));
            edge(p, q, width);
            p = q;
        }
    }
    void rect(float x, float y, float w, float h, float r = 1.6f) {
        arc(x + r, y + r, r, 180, 270);
        arc(x + w - r, y + r, r, 270, 360);
        arc(x + w - r, y + h - r, r, 0, 90);
        arc(x + r, y + h - r, r, 90, 180);
        edge({x + r, y}, {x + w - r, y});
        edge({x + w, y + r}, {x + w, y + h - r});
        edge({x + r, y + h}, {x + w - r, y + h});
        edge({x, y + r}, {x, y + h - r});
    }
    ui::Picture make(Glyph g) {
        using enum Glyph;
        switch (g) {
        case Wand:
            line({{4, 19}, {15, 8}, {17, 10}, {6, 21}, {4, 19}});
            edge({12, 11}, {14, 13});
            for (auto pt : {Point{8, 5}, Point{18, 4}, Point{20, 16}}) {
                edge({pt.x - 2, pt.y}, {pt.x + 2, pt.y}, 1.3f);
                edge({pt.x, pt.y - 2}, {pt.x, pt.y + 2}, 1.3f);
            }
            break;
        case Trace:
            arc(9, 14, 6);
            line({{9, 15}, {11, 10}, {18, 3}, {21, 6}, {14, 13}, {9, 15}});
            arc(11, 13, 10, 0, 35);
            arc(11, 13, 10, -142, -97);
            break;
        case Object:
            line({{5, 3}, {5, 19}, {10, 15}, {14, 22}, {17, 20}, {13, 13}, {20, 12}, {5, 3}});
            break;
        case Dust:
            line({{3, 18}, {8, 10}, {14, 15}, {10, 21}, {6, 21}, {3, 18}});
            line({{10, 11}, {16, 4}, {20, 6}, {13, 14}});
            dot(4, 8, 1.7f);
            dot(17, 18, 2);
            dot(21, 15, 2);
            break;
        case Transform:
            rect(5, 5, 14, 14, .1f);
            for (auto x : {5, 19})
                for (auto y : {5, 19})
                    rect(x - 2, y - 2, 4, 4, .5f);
            break;
        case LayerLock:
        case AlphaLock:
            rect(4, 10, 15, 11, 2);
            arc(11.5, 9, 4.5, 180, 360);
            dot(11.5, 15, 3);
            edge({11.5, 16}, {11.5, 18}, 1.4f);
            if (g == AlphaLock) {
                rect(17, 3, 5, 5, .6f);
                dot(19.5, 5.5, 1.6f);
            }
            break;
        case ReferenceLayer:
            arc(12, 8, 4);
            line({{5, 21}, {12, 7}, {19, 21}});
            line({{3, 14}, {12, 17}, {21, 14}});
            break;
        case DraftLayer:
            line({{3, 21}, {6, 15}, {18, 3}, {21, 6}, {9, 18}, {3, 21}});
            edge({6, 15}, {9, 18});
            line({{12, 20}, {15, 18}, {18, 20}, {21, 18}});
            break;
        case Mask:
        case MaskBake:
        case MaskInvert:
            rect(2.5, 4, 19, 16, 2);
            arc(12, 12, 4.5);
            if (g == MaskBake)
                line({{9, 12}, {11, 14}, {15, 10}}, 1.3f);
            if (g == MaskInvert)
                edge({10.5, 9}, {10.5, 15}, 2.7f);
            break;
        case Tint:
            rect(3, 3, 13, 13, 1.5);
            rect(9, 9, 12, 12, 1.5);
            edge({5, 5}, {14, 5}, 3);
            edge({5, 6}, {5, 13}, 3);
            break;
        case Merge:
        case Transfer:
            rect(3, 15, 18, 6, 1);
            if (g == Transfer)
                rect(3, 3, 18, 5, 1);
            else
                line({{3, 5}, {3, 3}, {21, 3}, {21, 5}});
            line({{12, 6}, {12, 13}});
            line({{8, 10}, {12, 13}, {16, 10}});
            break;
        case Text:
            line({{4, 8}, {4, 4}, {20, 4}, {20, 8}});
            edge({12, 5}, {12, 20}, 2.3f);
            edge({8, 20}, {16, 20});
            break;
        case Link:
            line({{10, 8}, {14, 4}, {18, 4}, {21, 7}, {21, 10}, {16, 15}, {12, 15}});
            line({{14, 16}, {10, 20}, {6, 20}, {3, 17}, {3, 14}, {8, 9}, {12, 9}});
            edge({9, 15}, {15, 9}, 2);
            break;
        case Photo:
            rect(2, 4, 20, 16, 3);
            dot(8, 9, 1.9f);
            line({{3, 17}, {9, 12}, {12, 15}, {16, 10}, {21, 16}});
            break;
        case Movie:
            rect(2, 5, 20, 15, 3);
            line({{10, 9}, {15, 12.5f}, {10, 16}, {10, 9}});
            break;
        case Sound:
            for (int i = 0; i < 5; ++i) {
                const float x = 4.f + i * 4, h = i == 2 ? 9.f : i == 1 ? 6.f : i == 3 ? 5.f : 2.f;
                edge({x, 12 - h}, {x, 12 + h}, 2);
            }
            break;
        case File:
        case New:
            line({{14, 3}, {6, 3}, {5, 4}, {5, 20}, {6, 21}, {18, 21}, {19, 20}, {19, 8}, {14, 3}, {14, 8}, {19, 8}});
            line({{9, 14}, {15, 14}});
            if (g == New)
                edge({12, 11}, {12, 17});
            else
                edge({9, 17}, {13, 17});
            break;
        case Glyph::Home:
            line({{2, 11}, {12, 3}, {22, 11}});
            line({{5, 9}, {5, 20}, {10, 20}, {10, 14}, {14, 14}, {14, 20}, {19, 20}, {19, 9}});
            break;
        case CloseProject:
            line({{3, 19}, {3, 6}, {4, 5}, {10, 5}, {12, 7}, {20, 7}, {21, 8}, {21, 19}, {20, 20}, {4, 20}, {3, 19}});
            edge({9, 10.5f}, {15, 16.5f}, 1.9f);
            edge({15, 10.5f}, {9, 16.5f}, 1.9f);
            break;
        case Folder:
            line({{3, 18},
                  {3, 6},
                  {4, 5},
                  {10, 5},
                  {12, 7},
                  {20, 7},
                  {21, 8},
                  {21, 18},
                  {20, 19},
                  {4, 19},
                  {3, 18},
                  {3, 10},
                  {21, 10}});
            break;
        case Save:
        case SaveAs:
            line({{6, 12}, {3, 12}, {3, 19}, {4, 20}, {20, 20}, {21, 19}, {21, 12}, {18, 12}});
            line({{8, 10}, {12, 14}, {16, 10}});
            edge({12, 3}, {12, 14});
            if (g == SaveAs) {
                edge({18, 5}, {22, 5});
                edge({20, 3}, {20, 7});
            }
            break;
        case Undo:
            line({{8, 4}, {3, 9}, {8, 14}});
            edge({3, 9}, {15, 9});
            arc(15, 14, 5, -90, 90);
            edge({15, 19}, {9, 19});
            break;
        case Redo:
            line({{16, 4}, {21, 9}, {16, 14}});
            edge({21, 9}, {9, 9});
            arc(9, 14, 5, 90, 270);
            edge({9, 19}, {15, 19});
            break;
        case Plugin:
            line({{4, 9}, {4, 5}, {5, 4}, {10, 4}, {10, 3}});
            arc(12, 3, 2, 180, 360);
            line({{14, 3}, {14, 4}, {19, 4}, {20, 5}, {20, 10}});
            arc(20, 12, 2, -90, 90);
            line({{20, 14}, {20, 19}, {19, 20}, {14, 20}});
            arc(12, 20, 2, 180, 360);
            line({{10, 20}, {5, 20}, {4, 19}, {4, 15}});
            arc(4, 12, 3, -90, 90);
            break;
        case Wrench:
            line({{5, 3},
                  {10, 8},
                  {8, 10},
                  {3, 5},
                  {2, 9},
                  {5, 13},
                  {9, 13},
                  {17, 21},
                  {20, 21},
                  {22, 19},
                  {22, 17},
                  {14, 9},
                  {14, 6},
                  {10, 2},
                  {5, 3}},
                 1.55f);
            dot(18.5f, 18, 1.5f);
            break;
        case Settings:
            arc(12, 12, 3.3f);
            arc(12, 12, 8);
            for (int i = 0; i < 8; ++i) {
                float a = i * std::numbers::pi_v<float> / 4;
                edge({12 + 8 * std::cos(a), 12 + 8 * std::sin(a)}, {12 + 10 * std::cos(a), 12 + 10 * std::sin(a)},
                     2.6f);
            }
            break;
        case Layout:
        case Dock:
            rect(2.5f, 4, 19, 16);
            edge({8, 4}, {8, 20});
            edge({16, 4}, {16, 20});
            if (g == Layout)
                edge({8, 15}, {16, 15});
            break;
        case Keyboard:
            rect(2, 5, 20, 14, 3);
            for (int i = 0; i < 5; ++i)
                for (int j = 0; j < 2; ++j)
                    dot(float(i * 3.25 + 5.5f), float(j * 3 + 9), 1.6f);
            edge({8, 15.5f}, {16, 15.5f});
            break;
        case Ruler:
            line({{2, 16}, {16, 2}, {22, 8}, {8, 22}, {2, 16}});
            for (int i = 0; i < 4; ++i) {
                float x = 5 + i * 3, y = 18 - x, t = i % 2 ? 3 : 2;
                edge({x, y}, {x + t, y + t}, 1.4f);
            }
            break;
        case Fit:
        case Focus:
            line({{8, 4}, {4, 4}, {4, 8}});
            line({{16, 4}, {20, 4}, {20, 8}});
            line({{8, 20}, {4, 20}, {4, 16}});
            line({{16, 20}, {20, 20}, {20, 16}});
            if (g == Fit)
                rect(8, 9, 8, 6, 1);
            break;
        case Pan:
            line({{6, 13},       {6, 6},      {7, 5},      {8.5f, 6}, {8.5f, 11}, {8.5f, 3.5f},   {10, 2.5f},
                  {11.5f, 3.5f}, {11.5f, 11}, {11.5f, 3},  {13, 2},   {14.5f, 3}, {14.5f, 11.5f}, {14.5f, 5},
                  {16, 4},       {17.5f, 5},  {17.5f, 13}, {20, 10},  {22, 11},   {21, 13},       {16, 20},
                  {14, 21},      {8, 21},     {5, 18},     {2, 12},   {3, 11},    {6, 13}},
                 1.55f);
            break;
        case Zoom:
            arc(10.5f, 10.5f, 7.5f);
            edge({16, 16}, {21, 21}, 2.3f);
            break;
        case Rotate:
            arc(12, 12, 8.5f, -57, 233);
            line({{3, 3}, {7, 5.5f}, {4, 9}});
            dot(12, 12);
            break;
        case Pen:
            line({{3, 21}, {6, 9}, {15, 5}, {19, 9}, {15, 18}, {3, 21}, {10, 14}});
            arc(11.7f, 12.3f, 2.2f);
            line({{14, 4}, {16, 2}, {22, 8}, {20, 10}});
            break;
        case Brush:
            line({{9, 13}, {17, 3}, {20, 2}, {21, 5}, {12, 15}, {9, 13}});
            line({{9, 13}, {6, 13}, {4, 15}, {4, 18}, {2, 21}, {8, 20}, {11, 18}, {12, 15}});
            break;
        case Pencil:
            line({{3, 21}, {4, 16}, {17, 3}, {19, 3}, {21, 5}, {21, 7}, {8, 20}, {3, 21}});
            edge({14, 6}, {18, 10});
            edge({4, 16}, {8, 20});
            break;
        case Eraser:
            line({{3, 14}, {14, 3}, {16, 3}, {21, 8}, {21, 10}, {11, 20}, {8, 20}, {3, 15}, {3, 14}});
            edge({8, 9}, {16, 17});
            edge({11, 20}, {21, 20});
            break;
        case Push:
            line({{3, 20}, {7, 19}, {11, 17}, {14, 13}, {16, 8}, {16, 3}});
            line({{2, 10}, {10, 10}, {7, 7}});
            edge({10, 10}, {7, 13});
            break;
        case Width:
            line({{3, 19}, {20, 3}, {10, 19}, {3, 19}}, 2.3f);
            edge({6, 18}, {15, 10}, 2.7f);
            break;
        case Inspect:
        case Curve:
        case SelectLine:
            line({{3, 19}, {5, 13}, {8, 9}, {12, 7}, {16, 7}, {21, 9}});
            arc(4, 18, 2);
            arc(20, 9, 2);
            if (g == Inspect) {
                line({{4, 16}, {8, 3}, {19, 8}}, 1.3f);
                rect(6, 1, 4, 4, .7f);
            } else if (g == SelectLine)
                line({{12, 12}, {14, 21}, {16, 17}, {21, 16}, {12, 12}});
            else
                dot(12, 7);
            break;
        case Bucket:
            line({{3, 13}, {12, 4}, {20, 12}, {11, 21}, {3, 13}});
            edge({4, 3}, {12, 11});
            edge({5, 14}, {18, 14});
            dot(20, 19, 3.5f);
            break;
        case Dropper:
            line({{3, 21}, {4, 16}, {15, 5}, {19, 9}, {8, 20}, {3, 21}});
            edge({12, 5}, {19, 12});
            edge({16, 7}, {20, 3}, 4);
            break;
        case Join:
            arc(8, 13, 5, 45, 315);
            arc(16, 11, 5, -135, 135);
            edge({8, 13}, {16, 11});
            break;
        case Smooth:
            line({{2, 17}, {5, 12}, {8, 9}, {10, 9}, {14, 15}, {16, 16}, {19, 14}, {22, 8}});
            line({{3, 10}, {5, 6}, {8, 5}, {11, 5}, {14, 8}}, 1.4f);
            break;
        case Line:
            edge({3, 20}, {20, 3});
            dot(3, 20);
            dot(20, 3);
            break;
        case Rectangle:
        case Shape:
            rect(3, 5, 18, 14, 2);
            if (g == Shape)
                arc(12, 12, 4);
            break;
        case Polyline:
            line({{3, 17}, {9, 5}, {14, 16}, {21, 7}});
            dot(9, 5);
            dot(14, 16);
            break;
        case Lasso:
            arc(12, 11, 8, 0, 360);
            arc(6.5f, 17, 2.5f);
            line({{8, 19}, {11, 21}, {17, 22}});
            break;
        case Move:
        case LightMove:
            for (int i = 0; i < 4; ++i) {
                float x = i == 0 ? 1.f : i == 1 ? -1.f : 0, y = i == 2 ? 1.f : i == 3 ? -1.f : 0;
                edge({12, 12}, {12 + 9 * x, 12 + 9 * y});
                line({{12 + 6 * x - 3 * y, 12 + 6 * y + 3 * x},
                      {12 + 9 * x, 12 + 9 * y},
                      {12 + 6 * x + 3 * y, 12 + 6 * y - 3 * x}});
            }
            if (g == LightMove)
                arc(12, 12, 4);
            break;
        case Palette:
            arc(12, 12, 9, -50, 265);
            line({{11, 3}, {15, 3}, {18, 5}, {15, 10}, {17, 13}, {21, 13}});
            dot(7, 10);
            dot(9, 6);
            dot(9, 16);
            dot(14, 17);
            break;
        case Layers:
        case Onion:
            line({{2, 8}, {12, 3}, {22, 8}, {12, 13}, {2, 8}});
            line({{2, 12}, {12, 17}, {22, 12}});
            if (g == Layers)
                line({{2, 16}, {12, 21}, {22, 16}});
            break;
        case Navigator:
            arc(12, 12, 9.5f);
            line({{16, 7}, {13, 14}, {8, 17}, {11, 10}, {16, 7}});
            break;
        case Timeline:
            rect(2, 5, 20, 14);
            edge({5, 9}, {15, 9});
            edge({10, 14}, {19, 14});
            edge({8, 3}, {8, 21});
            break;
        case Film:
            rect(2, 4, 20, 16);
            for (int i = 0; i < 4; ++i) {
                dot(6 + i * 4, 6.7f, 1.7f);
                dot(6 + i * 4, 17.3f, 1.7f);
            }
            edge({2, 9}, {22, 9});
            edge({2, 15}, {22, 15});
            break;
        case Bulb:
            arc(12, 9, 7, -225, 45);
            line({{7, 14}, {9, 17}, {9, 18}, {15, 18}, {15, 17}, {17, 14}});
            edge({10, 21}, {14, 21}, 2.2f);
            line({{10, 9}, {12, 11}, {14, 9}}, 1.6f);
            break;
        case Light:
            rect(3, 4, 14, 13);
            line({{8, 20}, {20, 20}, {21, 19}, {21, 9}});
            arc(10, 10.5f, 3.3f);
            break;
        case Orientation:
            rect(3, 3, 7, 18);
            rect(13, 14, 9, 7);
            line({{14, 4}, {19, 4}, {19, 10}, {16, 7}});
            edge({19, 10}, {22, 7});
            break;
        case Play:
            line({{6, 3}, {20, 12}, {6, 21}, {6, 3}});
            break;
        case Pause:
            edge({8, 4}, {8, 20}, 3);
            edge({16, 4}, {16, 20}, 3);
            break;
        case Up:
            line({{5, 15}, {12, 8}, {19, 15}}, 2);
            break;
        case Down:
            line({{5, 9}, {12, 16}, {19, 9}}, 2);
            break;
        case Back:
        case Fold:
        case Collapse:
            line({{15, 5}, {8, 12}, {15, 19}}, 2);
            if (g == Collapse)
                line({{22, 5}, {15, 12}, {22, 19}}, 2);
            break;
        case Forward:
        case Expand:
        case Unfold:
            line({{9, 5}, {16, 12}, {9, 19}}, 2);
            if (g == Unfold)
                line({{2, 5}, {9, 12}, {2, 19}}, 2);
            break;
        case More:
            dot(5, 12, 3.2f);
            dot(12, 12, 3.2f);
            dot(19, 12, 3.2f);
            break;
        case Remove:
        case RemoveAll:
            line({{6, 7}, {7, 20}, {17, 20}, {18, 7}});
            edge({4, 6}, {20, 6});
            line({{9, 5}, {9, 3}, {15, 3}, {15, 5}});
            if (g == RemoveAll) {
                line({{4, 9}, {5, 22}, {15, 22}}, 1.4f);
                line({{9, 11}, {15, 16}}, 1.6f);
                line({{15, 11}, {9, 16}}, 1.6f);
            } else {
                edge({10, 10}, {10, 17}, 1.5f);
                edge({14, 10}, {14, 17}, 1.5f);
            }
            break;
        case Reset:
            arc(12, 12, 8, 213, 505);
            line({{5, 3}, {5, 8}, {10, 8}});
            rect(9, 9, 6, 6, 1);
            break;
        case Close:
            edge({6, 6}, {18, 18}, 2);
            edge({18, 6}, {6, 18}, 2);
            break;
        case Pin:
            line({{12, 3}, {21, 12}, {16, 12}, {10, 18}, {6, 14}, {12, 8}, {12, 3}});
            edge({8, 16}, {3, 21});
            break;
        case Duplicate:
        case Float:
            rect(8, 3, 13, 13);
            line({{5, 8}, {3, 8}, {3, 20}, {4, 21}, {16, 21}, {16, 19}});
            break;
        case Add:
            edge({4, 12}, {20, 12});
            edge({12, 4}, {12, 20});
            break;
        case History:
            arc(12, 12, 9, -147, 150);
            line({{3, 4}, {4, 8}, {8, 7}});
            line({{12, 7}, {12, 12}, {16, 14}});
            break;
        case Sliders:
            for (int i = 0; i < 3; ++i) {
                float y = i * 6 + 6, x = i == 1 ? 16 : 8;
                edge({3, y}, {x - 2, y});
                arc(x, y, 2);
                edge({x + 2, y}, {21, y});
            }
            break;
        case Swatches:
        case Grid:
            for (int i = 0; i < 2; ++i)
                for (int j = 0; j < 2; ++j)
                    rect(3 + i * 10, 3 + j * 10, 7.6f, 7.6f);
            break;
        case Drag:
            for (int i = 0; i < 2; ++i)
                for (int j = 0; j < 3; ++j)
                    dot(9 + 6 * i, 5 + 7 * j, 3);
            break;
        case Sheet:
            rect(5, 2, 14, 20);
            edge({5, 8}, {19, 8});
            edge({5, 14}, {19, 14});
            edge({11, 2}, {11, 22});
            break;
        case Screen:
            rect(2, 4, 20, 15, 2);
            line({{3, 16}, {9, 10}, {14, 15}, {16, 13}, {21, 17}});
            dot(16, 8, 3);
            break;
        case Hide:
            edge({5, 12}, {19, 12});
            break;
        case Check:
            line({{3, 12}, {9, 18}, {21, 5}}, 2.2f);
            break;
        case Info:
            arc(12, 12, 9);
            dot(12, 7, 2.2f);
            edge({12, 11}, {12, 17});
            break;
        case Eye:
        case EyeOff:
            line({{2, 12},
                  {5, 8.5f},
                  {8.5f, 6.5f},
                  {12, 6},
                  {15.5f, 6.5f},
                  {19, 8.5f},
                  {22, 12},
                  {19, 15.5f},
                  {15.5f, 17.5f},
                  {12, 18},
                  {8.5f, 17.5f},
                  {5, 15.5f},
                  {2, 12}});
            arc(12, 12, 3);
            if (g == EyeOff)
                edge({4, 3}, {20, 21}, 2.25f);
            break;
        case LeftFlip:
            line({{9, 4}, {9, 20}, {2, 20}, {9, 4}});
            line({{15, 4}, {15, 20}, {22, 20}, {15, 4}});
            break;
        case UpFlip:
            line({{4, 9}, {20, 9}, {20, 2}, {4, 9}});
            line({{4, 15}, {20, 15}, {20, 22}, {4, 15}});
            break;
        }
        return image;
    }
};
}  // namespace
void glyph(ui::Painter& p, ui::Rect b, Glyph g, ui::Color c, float size) {
    const auto s = std::min({b.w, b.h, size});
    const float pixels = std::round(s * p.scale());
    if (!(pixels >= 1 && pixels <= float(INT_MAX) / 2))
        return;
    const auto side = unsigned(pixels);
    struct Images {
        ui::Picture current;
        std::map<unsigned, std::weak_ptr<const ui::Image>> sizes;
    };
    static thread_local std::map<Glyph, Images> icons;
    auto& active = icons[g];
    auto& versions = active.sizes;
    auto img = versions[side].lock();
    if (!img) {
        std::erase_if(versions, [](const auto& entry) { return entry.second.expired(); });
        img = Ink(side).make(g);
        versions[side] = img;
    }
    active.current = img;
    const auto dpi = p.scale();
    const auto x = std::round((b.x + b.w * .5f) * dpi - pixels * .5f) / dpi;
    const auto y = std::round((b.y + b.h * .5f) * dpi - pixels * .5f) / dpi;
    p.transformed_image({x, y, pixels / dpi, pixels / dpi}, img, {}, c);
}
}  // namespace retas::studio
