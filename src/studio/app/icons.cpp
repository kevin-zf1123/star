#include "icons.hpp"
#include "symbol_ink.hpp"
#include "peg_paper.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <numbers>

namespace retas::studio {
Glyph symbol(Tool t) {
    using enum Glyph;
    constexpr Glyph list[] = {Pen,      Eraser,   Brush,       Pencil,       Bucket,       Pan,        Push,
                              Width,    Inspect,  Zoom,        Rotate,       Dropper,      Join,       Smooth,
                              Line,     Curve,    Rectangle,   Move,         LightMove,    SelectLine, Shape,
                              Polyline, InkTip,   Wand,        Trace,        Object,       Dust,       Transform,
                              Text,     ColorMix, Liquify,     FillArea,     GradientRamp, Lasso,      Ruler,
                              Stamp,    PixelPen, FigureTools, SpeechBubble, Starburst,    Retrace,    PickLayer};
    static_assert(std::size(list) == unsigned(Tool::Last) + 1);
    return list[unsigned(t)];
}
Glyph symbol(Panel t) {
    using enum Glyph;
    constexpr Glyph list[] = {CommandBar,  Pen,       DropPalette, ColorChannels,   Swatches,   History,    FilmGallery,
                              Sliders,     Navigator, File,        Sheet,           Layers,     Film,       Timeline,
                              Light,       TaskList,  Check,       DocumentView,    ColorChart, BatchStack, BrushSet,
                              VersionTree, Wrench,    Plugin,      PressureResponse};
    static_assert(std::size(list) == unsigned(Panel::PressureIR) + 1);
    return list[unsigned(t)];
}
namespace {
using ui::Point;
// The glyph uses the same drawing at rest on the mode switch and playback
// buttons. Rasterize only the finite set of loop phases at each active size.
struct PaperIcon : symbols::Ink {
    using symbols::Ink::Ink;
    ui::Picture make(std::pair<unsigned, bool> key) {
        using namespace peg_paper;
        const auto heights_now = heights(float(key.first) / frames);
        const float stroke = side < 21 ? 1.68f : 1.44f;
        for (unsigned i = 0; i < 3; ++i) {
            if (i < 2 && heights_now[i] == heights_now[i + 1])
                continue;
            const auto profile = fold(heights_now[i]);
            const auto vertex = [](Vertex v) { return Point{v.x(), v.y()}; };
            const auto opacity = std::array{.55f, .77f, 1.f}[i];
            // The three sheets can share the punched edge. Take the brightest
            // coverage at overlaps to keep the outline weight steady.
            symbols::Ink sheet(side);
            auto a = vertex(profile.back());
            for (auto v : profile) {
                const auto b = vertex(v);
                sheet.edge(a, b, stroke);
                a = b;
            }
            for (std::size_t j = 3; j < image->rgba.size(); j += 4)
                image->rgba[j] = std::max(image->rgba[j], std::uint8_t(std::lround(opacity * sheet.image->rgba[j])));
        }
        edge({center - 6, hole_y}, {center - 3.6f, hole_y}, 1.58f);
        dot(center, hole_y, 1.96f);
        edge({center + 3.6f, hole_y}, {center + 6, hole_y}, 1.58f);
        return image;
    }
};
struct Icon : symbols::Ink {
    using symbols::Ink::Ink;
    ui::Picture make(Glyph g) {
        using enum Glyph;
        switch (g) {
        case ImportIn:
        case ExportOut: {
            const bool out = g == ExportOut;
            line({{6, 11}, {3, 11}, {3, 20}, {21, 20}, {21, 11}, {18, 11}}, 1.95f);
            edge({12, 3}, {12, 15}, 2.25f);
            const float apex = out ? 3.f : 15.f, wing = out ? 7.7f : 10.3f;
            line({{7.4f, wing}, {12, apex}, {16.6f, wing}}, 2.25f);
            break;
        }
        case FollowSheet:
            rect(2.75f, 3, 13.75f, 18, 1.3f);
            edge({3, 8}, {16, 8}, 1.6f);
            edge({8, 3}, {8, 21}, 1.6f);
            edge({3, 14}, {8, 14}, 1.6f);
            line({{22, 7}, {22, 14}, {11, 14}}, 2.15f);
            line({{14, 11}, {11, 14}, {14, 17}}, 1.9f);
            break;
        case CelPager:
        case LightPager:
            rect(6, 3, 15, 17, 2);
            line({{2, 8}, {2, 19}, {5, 22}, {16, 22}});
            if (g == CelPager) {
                line({{10, 7}, {12, 7}}, 1.6f);
                dot(16.5f, 7, 2.2f);
                line({{11, 16}, {16, 12}, {16, 18}});
            } else {
                arc(13.5f, 11, 3.5f);
                edge({12, 16.5f}, {15, 16.5f});
            }
            break;
        case SelectPage:
        case InvertArea:
        case Deselect: {
            // A perforated marquee distinguishes changing the selection
            // from clearing or deleting the artwork under it.
            for (float side : {3.f, 21.f}) {
                for (float at : {3.f, 10.5f, 18.f}) {
                    if (g == Deselect && ((at == 3 && side == 3) || (at == 18 && side == 21)))
                        continue;
                    edge({side, at}, {side, at + 3}, 1.75f);
                    edge({at, side}, {at + 3, side}, 1.75f);
                }
            }
            if (g == Deselect)
                edge({2.7f, 2.7f}, {21.3f, 21.3f}, 2.15f);
            else if (g == InvertArea) {
                for (int y = 7; y <= 17; ++y)
                    edge({float(24 - y), float(y)}, {17.f, float(y)}, 1.35f);
                edge({6.2f, 16.9f}, {16.9f, 6.2f}, 1.25f);
            }
            break;
        }
        case CommandBar:
            rect(2, 6, 20, 12, 3);
            for (float x : {6.5f, 12.f, 17.5f})
                edge({x, 10}, {x, 14}, 2.5f);
            break;
        case ColorChannels:
            arc(12, 8, 5.6f);
            arc(7.8f, 15.5f, 5.6f);
            arc(16.2f, 15.5f, 5.6f);
            break;
        case FilmGallery:
            rect(6, 3, 16, 14, 1.6f);
            dot(11, 7.4f, 2.4f);
            line({{7, 14}, {10, 11}, {13, 13}, {17, 9}, {21, 14}});
            line({{2, 7}, {2, 20}, {3, 21}, {18, 21}});
            break;
        case TaskList:
            for (float y : {5.f, 12.f, 19.f}) {
                edge({10, y}, {21, y}, 2.f);
                if (y == 19)
                    dot(5, y, 3.1f);
                else
                    line({{2, y}, {4.3f, y + 2}, {7, y - 2}}, 1.9f);
            }
            break;
        case ColorChart:
            rect(3, 3, 18, 18);
            for (float x : {9.f, 15.f}) {
                edge({x, 3}, {x, 21}, 1.5f);
                edge({3, x}, {21, x}, 1.5f);
            }
            edge({11, 6}, {13, 6}, 3);
            edge({17, 12}, {19, 12}, 3);
            break;
        case BatchStack:
            rect(3, 3, 18, 11);
            line({{3, 17.5f}, {21, 17.5f}});
            edge({5, 21}, {19, 21});
            line({{10, 6}, {15, 8.5f}, {10, 11}, {10, 6}}, 1.65f);
            break;
        case BrushSet:
            line({{4, 14}, {3, 21}, {9, 18}, {17, 5}, {14, 3}, {4, 14}});
            edge({4, 14}, {9, 18});
            edge({13, 15}, {21, 15});
            edge({12, 20}, {21, 20});
            break;
        case DocumentView:
            rect(3, 3, 18, 18, 2);
            edge({3, 8}, {21, 8});
            line({{6, 16}, {12, 11}, {18, 16}});
            break;
        case VersionTree:
            arc(6, 5, 2.5f);
            arc(6, 19, 2.5f);
            arc(18, 5, 2.5f);
            edge({6, 7.5f}, {6, 16.5f});
            line({{18, 7.5f}, {18, 10}, {15, 13}, {9, 13}, {6, 16}});
            break;
        case InkTip:
            line({{8, 14}, {10, 7}, {20, 2}, {22, 4}, {17, 14}, {10, 16}, {4, 21}, {8, 14}});
            edge({10, 7}, {17, 14});
            edge({7, 17}, {12, 12});
            dot(12, 12, 2.7f);
            break;
        case ColorMix:
            line({{10, 3}, {4, 11}, {3, 15}, {4, 18}, {7, 20}, {11, 20}, {14, 17}, {14, 13}, {10, 3}});
            arc(15.5f, 13.5f, 5.9f, -118, 114);
            edge({6.5f, 14}, {7.5f, 16});
            break;
        case Liquify:
            arc(11.5, 12.5, 9, 35, 238);
            arc(14, 11, 7.5, -135, 75);
            arc(11.5, 11.5, 5, 60, 316);
            line({{15, 8}, {15.5f, 11}, {13, 13}, {11, 12}});
            break;
        case FillArea:
            arc(12, 11, 9, 43, 255, 1.8f);
            arc(12, 11, 9, -82, 30, 1.8f);
            line({{12, 5.5f}, {8, 11}, {8, 14}, {10, 16}, {14, 16}, {16, 14}, {16, 11}, {12, 5.5f}});
            edge({10, 13}, {14, 13}, 2.8f);
            break;
        case GradientRamp:
            rect(2, 5, 20, 14);
            for (int i = 0; i < 4; ++i) {
                float x = 4 + 4 * i;
                edge({x, 7}, {x, 17}, 3.5f - i * .9f);
            }
            break;
        case Stamp:
            line({{4, 13},
                  {8, 13},
                  {9, 10},
                  {8, 6},
                  {9, 3},
                  {15, 3},
                  {16, 6},
                  {15, 10},
                  {16, 13},
                  {20, 13},
                  {21, 18},
                  {3, 18},
                  {4, 13}});
            edge({5, 21}, {19, 21}, 2);
            break;
        case PixelPen:
            line({{3, 20},
                  {3, 15},
                  {7, 15},
                  {7, 11},
                  {11, 11},
                  {11, 7},
                  {15, 7},
                  {15, 3},
                  {20, 3},
                  {20, 9},
                  {16, 9},
                  {16, 13},
                  {12, 13},
                  {12, 17},
                  {8, 17},
                  {8, 20},
                  {3, 20}});
            break;
        case FigureTools:
            arc(9, 9, 6.2f);
            line({{12, 21}, {17, 10}, {22, 21}, {12, 21}});
            line({{4, 16}, {4, 21}, {9, 21}});
            break;
        case SpeechBubble:
            line({{3, 6},
                  {5, 4},
                  {19, 4},
                  {21, 6},
                  {21, 15},
                  {19, 17},
                  {12, 17},
                  {7, 21},
                  {7, 17},
                  {5, 17},
                  {3, 15},
                  {3, 6}});
            for (float x : {7.5f, 12.f, 16.5f})
                dot(x, 10.5f, 2);
            break;
        case Starburst:
            line({{12, 2}, {14, 9}, {21, 11}, {14, 14}, {12, 22}, {9, 14}, {2, 11}, {9, 9}, {12, 2}});
            dot(19, 5, 3);
            dot(5, 19, 3);
            break;
        case Retrace:
            line({{2, 19}, {4, 12}, {7, 8}, {11, 6}, {15, 6}}, 1.7f);
            line({{6, 21}, {7, 16}, {11, 12}, {16, 12}, {21, 15}}, 2.25f);
            line({{14, 2}, {18, 6}, {14, 9}});
            break;
        case PickLayer:
            line({{2, 7}, {12, 2}, {22, 7}, {16, 10}});
            line({{2, 7}, {8, 10}});
            line({{2, 12}, {8, 15}});
            line({{11, 9}, {11, 21}, {15, 17}, {20, 17}, {11, 9}});
            break;
        case ShadowLayer:
            line({{2, 8}, {11, 3}, {20, 8}, {11, 13}, {2, 8}});
            line({{2, 13}, {11, 18}, {13, 17}});
            for (float i : {0.f, 4.f, 8.f})
                edge({6 + i, 8}, {9 + i, 6.5f}, 1.6f);
            edge({15, 18}, {22, 18}, 2);
            edge({18.5f, 14.5f}, {18.5f, 21.5f}, 2);
            break;
        case PasteImage:
            rect(4, 5, 16, 17);
            rect(8, 2, 8, 5, 1.3f);
            dot(9, 11, 2.6f);
            line({{7, 18}, {11, 14}, {13, 16}, {16, 13}});
            break;
        case Scissors:
            arc(6, 6, 3.1f);
            arc(6, 18, 3.1f);
            edge({8, 8}, {21, 20}, 1.9f);
            edge({8, 16}, {21, 4}, 1.9f);
            break;
        case NewFolder:
            line({{3, 19}, {3, 5}, {10, 5}, {12, 7}, {21, 7}, {21, 19}, {3, 19}});
            edge({9, 13}, {15, 13}, 2);
            edge({12, 10}, {12, 16}, 2);
            break;
        case PressureResponse:
            line({{3, 4}, {3, 20}, {22, 20}});
            line({{5, 15}, {7, 15}, {9, 5}, {11, 7}, {14, 10}, {16, 14}, {18, 16}, {21, 17}}, 1.8f);
            break;
        case DockCanvas:
            rect(2, 4, 20, 16, 2);
            edge({3, 9}, {21, 9}, 1.6f);
            edge({11, 4}, {11, 9});
            line({{9, 14}, {12, 11}, {15, 14}}, 2);
            edge({12, 12}, {12, 17}, 2);
            break;
        case BreakLink:
            line({{6, 11}, {3, 14}, {3, 17}, {7, 21}, {10, 21}, {13, 18}});
            line({{11, 6}, {14, 3}, {17, 3}, {21, 7}, {21, 10}, {18, 13}});
            edge({4, 4}, {20, 20}, 2.3f);
            break;
        case RangeStart:
        case RangeEnd: {
            const float x = g == RangeStart ? 4 : 20;
            const float d = g == RangeStart ? 1 : -1;
            edge({x, 3}, {x, 21}, 2.4f);
            edge({x + d * 4, 12}, {x + d * 17, 12}, 2);
            line({{x + 9 * d, 7}, {x + 4 * d, 12}, {x + 9 * d, 17}}, 2);
            break;
        }
        case LoopPlayback:
            line({{4, 12}, {4, 9}, {7, 6}, {19, 6}, {16, 3}}, 2);
            line({{20, 12}, {20, 15}, {17, 18}, {5, 18}, {8, 21}}, 2);
            line({{16, 3}, {19, 6}, {16, 9}}, 2);
            line({{8, 15}, {5, 18}, {8, 21}}, 2);
            break;
        case AlignCels:
            line({{3, 17}, {3, 6}, {9, 6}, {9, 17}, {3, 17}}, 1.7f);
            line({{15, 17}, {15, 6}, {21, 6}, {21, 17}, {15, 17}}, 1.7f);
            edge({12, 2}, {12, 22}, 1.6f);
            edge({6, 12}, {18, 12}, 1.6f);
            line({{7, 10}, {5, 12}, {7, 14}}, 1.5f);
            line({{17, 10}, {19, 12}, {17, 14}}, 1.5f);
            break;
        case Refresh:
            arc(12, 12, 8.6f, -177, -21);
            arc(12, 12, 8.6f, 3, 159);
            line({{20, 3}, {20, 9}, {14, 9}});
            line({{4, 21}, {4, 15}, {10, 15}});
            break;
        case TunePlayback:
            line({{4, 3}, {4, 14}, {14, 8.5}, {4, 3}});
            edge({3, 19}, {13, 19});
            edge({19, 19}, {22, 19});
            arc(16, 19, 2.6f);
            break;
        case AddTrack:
            rect(2, 3, 19, 5, 1);
            rect(2, 12, 9, 5, 1);
            edge({18, 12}, {18, 22}, 2);
            edge({13, 17}, {23, 17}, 2);
            break;
        case FilmAscending:
        case FilmDescending: {
            const bool reverse = g == FilmDescending;
            for (int i = 0; i < 3; ++i) {
                const float y = 5 + i * 7;
                edge({2, y}, {float(6 + 4 * (reverse ? 2 - i : i)), y}, 2);
            }
            edge({19, 4}, {19, 20}, 2);
            if (reverse)
                line({{15, 8}, {19, 4}, {23, 8}}, 2);
            else
                line({{15, 16}, {19, 20}, {23, 16}}, 2);
            break;
        }
        case ReelSize:
            rect(2, 4, 14, 12);
            dot(9, 7, 2);
            line({{6, 19}, {20, 19}, {20, 7}});
            line({{15, 14}, {20, 19}, {15, 19}});
            break;
        case MovePaper:
            rect(2, 6, 11, 13);
            line({{8, 6}, {8, 3}, {21, 3}, {21, 16}, {17, 16}});
            line({{7, 13}, {18, 13}, {15, 10}}, 2);
            edge({18, 13}, {15, 16}, 2);
            break;
        case SearchText:
            edge({3, 4}, {19, 4}, 1.8f);
            edge({3, 9}, {9, 9});
            edge({3, 14}, {7, 14});
            arc(15, 13, 4.8f);
            edge({18, 17}, {22, 21}, 2.1f);
            break;
        case RenameItem:
        case CurrentLayer:
            line({{4, 17}, {5, 12}, {15, 2}, {17, 2}, {19, 4}, {19, 6}, {9, 16}, {4, 17}});
            edge({12, 5}, {16, 9});
            edge({5, 12}, {9, 16});
            if (g == RenameItem)
                edge({3, 21}, {21, 21}, 2);
            else
                line({{3, 21}, {7, 20}, {10, 21}, {13, 22}, {17, 20}, {21, 19}}, 2);
            break;
        case CommandCopy:
            rect(9, 7, 12, 14);
            line({{16, 4}, {16, 2}, {3, 2}, {3, 16}, {6, 16}});
            edge({12, 12}, {18, 12});
            edge({12, 16}, {16, 16});
            break;
        case TimelineSettings:
            line({{2, 5}, {21, 5}});
            edge({4, 9}, {11, 9});
            edge({8, 2}, {8, 12}, 2);
            edge({2, 17}, {12, 17});
            edge({18, 17}, {22, 17});
            arc(15, 17, 3);
            break;
        case DropPalette:
            arc(12, 12, 9.7f);
            line({{12, 2}, {12, 12}, {20, 17}});
            edge({12, 12}, {4, 17});
            dot(12, 12, 4);
            break;
        case AddCel:
            line({{20, 12}, {20, 4}, {2, 4}, {2, 20}, {12, 20}});
            edge({6, 8}, {8, 8});
            dot(12, 8, 2.6f);
            edge({14, 17}, {22, 17}, 2.3f);
            edge({18, 13}, {18, 21}, 2.3f);
            break;
        case SelectCels:
            rect(3, 4, 17, 14);
            dot(7, 7, 2);
            dot(12, 7, 2);
            line({{9, 14}, {13, 18}, {22, 10}}, 2.6f);
            break;
        case PlaneStack:
            for (float y : {4.f, 11.f, 18.f})
                rect(3, y, 18, 3.3f, 1);
            break;
        case PrintSheet:
            rect(2, 8, 20, 10, 2);
            line({{6, 8}, {6, 3}, {18, 3}, {18, 8}});
            rect(6, 14, 12, 8, .6f);
            dot(18, 11, 2);
            break;
        case Opacity:
            line({{12, 2}, {5, 12}, {5, 17}, {8, 21}, {16, 21}, {19, 17}, {19, 12}, {12, 2}});
            edge({12, 8}, {12, 18}, 1.8f);
            edge({14, 12}, {14, 18}, 3);
            break;
        case ShadeAuto:
            line({{2, 6}, {10, 2}, {18, 6}, {10, 10}, {2, 6}});
            line({{2, 11}, {10, 15}, {13, 13}});
            line({{18, 10}, {14, 17}, {19, 16}, {17, 22}, {22, 14}, {18, 15}, {18, 10}}, 1.35f);
            break;
        case AddLight:
            arc(9, 9.5f, 6.8f, 140, 407);
            line({{4, 14}, {7, 17}, {7, 19}, {11, 19}});
            edge({6, 22}, {11, 22});
            edge({15, 17}, {22, 17}, 2);
            edge({18.5f, 13.5f}, {18.5f, 20.5f}, 2);
            break;
        case CinemaCamera:
            rect(2, 6, 13, 12, 2.2f);
            line({{15, 10}, {22, 6}, {22, 18}, {15, 14}});
            break;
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
        case LockOpen:
            rect(4, 10, 15, 11, 2);
            edge({8, 10}, {8, 6});
            arc(12.5, 6, 4.5, 180, 360);
            dot(11.5, 15, 3);
            edge({11.5, 16}, {11.5, 18}, 1.4f);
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
            line({{3, 3}, {17, 3}, {21, 7}, {21, 11}});
            line({{3, 3}, {3, 21}, {10, 21}});
            line({{7, 3}, {7, 9}, {16, 9}, {16, 3}});
            if (g == Save) {
                line({{10, 21}, {21, 21}, {21, 11}});
                line({{7, 21}, {7, 13}, {17, 13}, {17, 21}});
            } else {
                line({{11, 21}, {12, 17}, {19, 10}, {22, 13}, {15, 20}, {11, 21}});
                edge({17, 12}, {20, 15});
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
            // Three offset cels. Leave the occluded edges out at small sizes.
            line({{2, 12}, {2, 4}, {3, 3}, {14, 3}});
            line({{6, 16}, {6, 8}, {7, 7}, {18, 7}});
            rect(10, 11, 12, 10, 1.5f);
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
        case StandCamera:
            // Front view of a rostrum camera. Flat magazine, square body
            // and stepped lens barrel remain distinct at switch size.
            rect(2, 5, 20, 16.5f, 2);
            edge({7, 2}, {17, 2}, 2.5f);
            arc(12, 13.25f, 5.9f, 0, 360, 1.8f);
            arc(12, 13.25f, 3.1f, 0, 360, 1.55f);
            dot(10.6f, 11.8f, 1.8f);
            break;
        case Play:
            return PaperIcon(side).make({0, false});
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
            line({{11, 5}, {4, 12}, {11, 19}}, 2);
            edge({5, 12}, {21, 12}, 2);
            break;
        case Fold:
        case Collapse:
            line({{15, 5}, {8, 12}, {15, 19}}, 2);
            if (g == Collapse)
                line({{22, 5}, {15, 12}, {22, 19}}, 2);
            break;
        case Forward:
            line({{13, 5}, {20, 12}, {13, 19}}, 2);
            edge({3, 12}, {19, 12}, 2);
            break;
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
        case Multiply:
            arc(12, 12, 9.5f);
            edge({8.5f, 8.5f}, {15.5f, 15.5f}, 2);
            edge({15.5f, 8.5f}, {8.5f, 15.5f}, 2);
            break;
        case Close:
            edge({6, 6}, {18, 18}, 2);
            edge({18, 6}, {6, 18}, 2);
            break;
        case Pin:
            line({{12, 3}, {21, 12}, {16, 12}, {10, 18}, {6, 14}, {12, 8}, {12, 3}});
            edge({8, 16}, {3, 21});
            break;
        case Float:
            line({{10, 4}, {3, 4}, {3, 21}, {20, 21}, {20, 14}});
            line({{14, 3}, {21, 3}, {21, 10}});
            edge({21, 3}, {10, 14}, 2);
            break;
        case Duplicate:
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
            rect(3, 3, 7, 18, 1.5f);
            edge({3, 9}, {10, 9});
            edge({3, 15}, {10, 15});
            line({{11, 11}, {15, 5}, {20, 9}, {11, 20}});
            line({{15, 15}, {21, 15}, {21, 21}, {6, 21}});
            break;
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
void light_table_badge(ui::Painter& p, ui::Rect b) {
    // A registration mark, distinct from the monochrome bulb action. Keep
    // the orange rim at least one device pixel thick over a bright drawing.
    constexpr auto yellow = ui::Color::rgb(0xffe431), orange = ui::Color::rgb(0xd25f00);
    const auto side = std::min(b.w, b.h);
    const auto pixel = 1.f / p.scale();
    if (side < 6 * pixel)
        return;
    const auto x = b.x + b.w * .5f;
    const auto y = b.y + (b.h - side) * .5f;
    const auto rim = std::max(pixel, side * .095f);
    const auto head = p.pixel_bounds({x - side * .365f, y + side * .035f, side * .73f, side * .73f});
    p.box(p.pixel_bounds({x - .18f * side, y + .57f * side, .36f * side, side * .27f}), orange, rim);
    p.box(head, yellow, head.w * .5f, orange, rim);
    p.box(p.pixel_bounds({x - .145f * side, y + .89f * side, .29f * side, rim}), orange, rim * .5f);
    if (side >= 12 * pixel) {
        const auto apex = ui::Point{x, y + side * .52f};
        p.line({x - side * .11f, y + side * .4f}, apex, orange, rim * .82f);
        p.line(apex, {x + side * .11f, y + side * .4f}, orange, rim * .82f);
    }
}
void playback_glyph(ui::Painter& p, ui::Rect b, ui::Color c, float size, unsigned frame) {
    // Keep separate live sizes for the toolbar and the larger playback orb.
    symbols::symbol_image<PaperIcon>(p, b, std::pair{frame % peg_paper::frames, size > 24.f}, c, size);
}
void glyph(ui::Painter& p, ui::Rect b, Glyph g, ui::Color c, float size) {
    symbols::symbol_image<Icon>(p, b, g, c, size);
}
}  // namespace retas::studio
