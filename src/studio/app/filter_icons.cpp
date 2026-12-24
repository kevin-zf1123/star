#include "filter_icons.hpp"
#include "symbol_ink.hpp"

namespace retas::studio::symbols {
namespace {
struct Symbol : Ink {
    using Ink::Ink;
    void rays(float inner, float outer, unsigned count, float start = 0) {
        for (unsigned j = 0; j < count; ++j) {
            auto theta = (start + 360.f * j / count) * std::numbers::pi_v<float> / 180;
            auto point = [&](float r) { return Point{12 + r * std::cos(theta), 12 + r * std::sin(theta)}; };
            edge(point(inner), point(outer));
        }
    }
    void blocks(float x, float y, float spacing, float pitch, unsigned n) {
        for (unsigned i = 0; i < n; ++i)
            for (unsigned j = 0; j < n; ++j)
                edge({x + i * spacing, y + j * spacing}, {x + i * spacing + pitch, y + j * spacing}, pitch + 1);
    }
    void photo() {
        rect(2, 4, 20, 16, 2.5f);
        dot(8, 9, 3.5f);
        line({{3, 17}, {8, 13}, {11, 16}, {16, 9}, {21, 16}});
    }
    void wave(float y, float amount = 3) {
        line({{2, y}, {5, y - amount}, {8, y - amount}, {16, y + amount}, {19, y + amount}, {22, y}});
    }
    void sliders() {
        for (int i = 0; i < 3; ++i) {
            auto x = std::array{8, 16, 11}[i] * 1.f, y = 5.f + i * 7;
            edge({3, y}, {x - 3, y});
            edge({x + 3, y}, {21, y});
            arc(x, y, 2.3f);
        }
    }
    void glitter(float x, float y, float r) {
        line({{x - r, y},
              {x - r / 4, y - r / 4},
              {x, y - r},
              {x + r / 4, y - r / 4},
              {x + r, y},
              {x + r / 4, y + r / 4},
              {x, y + r},
              {x - r / 4, y + r / 4},
              {x - r, y}},
             1.6f);
    }
    void curve() {
        line({{4, 17}, {5, 13}, {7, 9}, {11, 6}, {15, 5}, {20, 5}});
        rect(2, 16, 4, 4, .65f);
        rect(17, 3, 4, 4, .65f);
        dot(9, 7, 3.8f);
    }
    void plus(float x, float y, float r) {
        edge({x - r, y}, {x + r, y}, 2);
        edge({x, y - r}, {x, y + r}, 2);
    }
    void gradient() {
        rect(2, 5, 20, 14);
        for (int i = 0; i < 4; ++i)
            edge({5.f + 4 * i, 8}, {5.f + 4 * i, 16}, 3.6f - i * .95f);
    }
    ui::Picture make(LayerKind kind) {
        using enum LayerKind;
        switch (kind) {
        case Image:
            rect(2, 2, 20, 20, 3);
            rect(5, 5, 5, 5, .3f);
            rect(14, 14, 5, 5, .3f);
            edge({15, 7.5f}, {18, 7.5f}, 4);
            edge({6, 16.5f}, {9, 16.5f}, 4);
            break;
        case Vector:
            curve();
            break;
        case LineBitmap:
            line({{2, 19}, {7, 19}, {7, 13}, {12, 13}, {12, 7}, {17, 7}, {17, 3}, {22, 3}}, 2.6f);
            dot(18, 14, 4);
            dot(12, 20, 3.8f);
            break;
        case CorrectBitmap:
            line({{2, 18}, {6, 18}, {6, 12}, {11, 12}, {11, 6}, {16, 6}, {16, 3}}, 2.4f);
            plus(17, 17, 4);
            break;
        case CorrectVector:
            curve();
            plus(17, 17, 4);
            break;
        case Trace:
            arc(12, 12, 9);
            arc(12, 12, 5);
            dot(12, 12, 3);
            break;
        case Shadow:
            line({{2, 10}, {12, 4}, {22, 10}, {12, 16}, {2, 10}});
            line({{3, 15}, {12, 21}, {21, 15}}, 2.7f);
            edge({7, 10}, {15, 10}, 3);
            break;
        case Draft:
            wave(7, 2.5f);
            wave(15, 3);
            edge({2, 21}, {10, 21});
            break;
        case Selection:
            line({{3, 8}, {3, 3}, {8, 3}});
            line({{16, 3}, {21, 3}, {21, 8}});
            line({{3, 16}, {3, 21}, {8, 21}});
            dot(12, 3, 2);
            dot(3, 12, 2);
            line({{11, 11}, {21, 15}, {16, 17}, {15, 21}, {11, 11}});
            break;
        case Guide:
            edge({3, 7}, {21, 7});
            edge({3, 17}, {21, 17});
            edge({7, 3}, {7, 21});
            edge({17, 3}, {17, 21});
            break;
        case Text:
            line({{4, 8}, {4, 4}, {20, 4}, {20, 8}});
            edge({12, 4}, {12, 20}, 2.6f);
            edge({7, 20}, {17, 20});
            break;
        case Note:
            rect(3, 3, 17, 18);
            edge({7, 8}, {16, 8});
            edge({7, 12}, {16, 12});
            edge({7, 16}, {12, 16});
            break;
        case Frame:
            rect(2, 5, 20, 14, 1);
            rect(6, 8, 12, 8, 1);
            edge({12, 3}, {12, 6});
            edge({12, 18}, {12, 21});
            break;
        case Fill:
            line({{3, 12}, {12, 3}, {20, 11}, {12, 19}, {3, 12}});
            edge({5, 11}, {17, 11}, 3);
            edge({8, 14}, {15, 14}, 3);
            edge({7, 3}, {12, 8});
            dot(20, 18, 4);
            break;
        case Ramp:
            gradient();
            break;
        case Material:
            photo();
            break;
        case Balloon:
            line({{5, 3}, {19, 3}, {22, 6}, {22, 14}, {19, 17}, {12, 17}, {6, 22}, {6, 17}, {2, 14}, {2, 6}, {5, 3}});
            break;
        case Focus:
            rays(5, 10, 12);
            break;
        case Speed:
            edge({2, 6}, {18, 6}, 2);
            edge({6, 12}, {22, 12}, 3);
            edge({3, 18}, {15, 18}, 2);
            break;
        case Paper:
            line({{4, 2}, {20, 2}, {20, 15}, {13, 22}, {4, 22}, {4, 2}});
            line({{13, 21}, {13, 15}, {20, 15}});
            break;
        case Adjustment:
            sliders();
            break;
        case Other:
            line({{2, 8}, {12, 3}, {22, 8}, {12, 14}, {2, 8}});
            line({{2, 14}, {12, 20}, {22, 14}});
            break;
        }
        return image;
    }
    ui::Picture make(fx::Op op) {
        using enum fx::Op;
        switch (op) {
        case Brightness:
            arc(12, 12, 5);
            rays(8, 10, 8);
            break;
        case HSL:
            arc(12, 8, 5);
            arc(7.5f, 15, 5);
            arc(16.5f, 15, 5);
            break;
        case Exposure:
            edge({3, 21}, {21, 3}, 2);
            plus(7, 7, 3.5f);
            edge({13, 17}, {21, 17}, 2.5f);
            break;
        case Levels:
            edge({2, 21}, {22, 21});
            for (int j = 0; j < 5; ++j)
                edge({4.f + 4 * j, 18}, {4.f + 4 * j, std::array{13.f, 7.f, 11.f, 3.f, 15.f}[j]}, 2.5f);
            break;
        case AutoLevels:
            line({{3, 6}, {3, 20}, {21, 20}});
            edge({7, 16}, {7, 12}, 2.6f);
            edge({11, 16}, {11, 9}, 2.6f);
            glitter(17, 7, 5);
            break;
        case Curve:
            line({{3, 3}, {3, 21}, {21, 21}});
            line({{6, 17}, {10, 16}, {12, 13}, {14, 7}, {16, 5}, {21, 4}}, 2);
            dot(13, 10, 4);
            break;
        case Balance:
            edge({12, 3}, {12, 21});
            edge({7, 21}, {17, 21});
            edge({3, 8}, {21, 5});
            line({{6, 8}, {2, 15}, {10, 15}, {6, 8}});
            line({{18, 6}, {14, 13}, {22, 13}, {18, 6}});
            break;
        case Posterize:
            line({{3, 20}, {8, 20}, {8, 14}, {14, 14}, {14, 9}, {20, 9}, {20, 3}}, 2.8f);
            edge({3, 3}, {3, 12});
            break;
        case Invert:
            arc(12, 12, 9);
            edge({12, 3}, {12, 21});
            for (int j = 0; j < 4; ++j)
                edge({12, 9.f + j * 2}, {19, 9.f + j * 2}, 2.2f);
            break;
        case Threshold:
            line({{2, 18}, {12, 18}, {12, 6}, {22, 6}}, 2.8f);
            dot(5, 11, 2);
            dot(18, 13, 2);
            break;
        case Gradient:
            gradient();
            break;
        case Match:
            arc(7, 8, 4.5f);
            arc(17, 16, 4.5f);
            line({{14, 4}, {20, 4}, {20, 9}});
            line({{10, 20}, {4, 20}, {4, 15}});
            break;
        case Grayscale:
            for (int j = 0; j < 4; ++j)
                edge({4.f + 5 * j, 5}, {4.f + 5 * j, 19}, 4.2f - j);
            break;
        case Sepia:
            rect(3, 3, 18, 18, 2);
            arc(12, 10, 3.4f);
            arc(12, 19, 5, 195, 345);
            break;
        case Blur:
            dot(11, 12, 8);
            for (int i = 0; i < 6; ++i) {
                auto a = i * 1.0472f;
                dot(11 + 8 * std::cos(a), 12 + 8 * std::sin(a), 2.7f);
            }
            break;
        case SoftBlur:
            arc(9, 12, 6);
            arc(15, 12, 6);
            dot(12, 12, 2);
            break;
        case Gaussian:
            line({{2, 19}, {5, 18}, {8, 14}, {10, 6}, {12, 4}, {14, 6}, {16, 14}, {19, 18}, {22, 19}}, 2.2f);
            break;
        case Box:
            rect(3, 3, 18, 18);
            blocks(8, 8, 7, 1, 2);
            break;
        case Lens:
            arc(10, 10, 7.5f);
            arc(10, 10, 4, 200, 285);
            edge({15, 15}, {21, 21}, 3);
            break;
        case Motion:
            edge({2, 8}, {10, 8});
            edge({5, 12}, {9, 12});
            edge({2, 16}, {10, 16});
            arc(16, 12, 5.5f);
            break;
        case Radial:
            rays(4.5f, 10, 9);
            dot(12, 12, 3);
            break;
        case Spin:
            arc(12, 12, 9, 20, 160);
            arc(12, 12, 9, 200, 340);
            arc(12, 12, 4.5f, 100, 260);
            arc(12, 12, 4.5f, -80, 80);
            break;
        case Smooth:
            line({{2, 12}, {6, 12}, {8, 6}, {12, 18}, {15, 11}, {18, 12}, {22, 12}});
            break;
        case Sharpen:
            line({{2, 20}, {12, 3}, {22, 20}, {2, 20}});
            edge({12, 4}, {12, 16}, 2.5f);
            break;
        case SharpMore:
            line({{3, 19}, {12, 10}, {21, 19}});
            line({{3, 12}, {12, 3}, {21, 12}}, 2.5f);
            break;
        case Unsharp:
            arc(12, 12, 9);
            line({{6, 15}, {12, 7}, {18, 15}});
            break;
        case HighPass:
            line({{2, 12}, {8, 12}, {11, 4}, {14, 20}, {17, 12}, {22, 12}}, 2.3f);
            break;
        case Dust:
            dot(5, 7, 4);
            dot(10, 16, 3);
            dot(4, 19, 2.5f);
            glitter(16, 8, 5.5f);
            dot(19, 19, 3);
            break;
        case LineWidth:
            edge({4, 6}, {20, 6}, 1.8f);
            edge({4, 12}, {20, 12}, 3.2f);
            edge({4, 19}, {20, 19}, 4.8f);
            break;
        case Median:
            rect(3, 3, 18, 18);
            dot(12, 12, 6);
            dot(6, 6, 2);
            dot(18, 18, 2);
            break;
        case Jpeg:
            rect(3, 3, 18, 18);
            line({{3, 15}, {9, 15}, {9, 9}, {15, 9}, {15, 3}});
            edge({12, 18}, {18, 12}, 2);
            break;
        case Edge:
            line({{4, 21}, {4, 8}, {16, 8}, {16, 3}});
            line({{9, 21}, {9, 13}, {21, 13}, {21, 3}}, 2.4f);
            break;
        case Emboss:
            line({{3, 8}, {12, 3}, {21, 8}, {21, 16}, {12, 21}, {3, 16}, {3, 8}, {12, 13}, {21, 8}});
            edge({12, 13}, {12, 21});
            break;
        case Mosaic:
            rect(3, 3, 8, 8, 1);
            rect(13, 3, 8, 8, 1);
            rect(3, 13, 8, 8, 1);
            edge({16, 17}, {19, 17}, 6);
            break;
        case Crystal:
            line({{7, 3}, {17, 3}, {22, 10}, {12, 21}, {2, 10}, {7, 3}, {12, 10}, {17, 3}});
            edge({2, 10}, {22, 10});
            edge({12, 10}, {12, 21});
            break;
        case Noise:
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                    if ((i + 2 * j) % 5 != 1)
                        dot(4.f + 5 * i, 4.f + 5 * j, float(2 + (i + j * 3) % 3));
            break;
        case Perlin:
            arc(9, 12, 6, 55, 310);
            arc(16, 11, 6, 225, 510);
            arc(12, 12, 2.5f, 0, 285);
            break;
        case Aberration:
            arc(12, 12, 6.5f);
            arc(8, 12, 6, -270, -90);
            arc(16, 12, 6, -90, 90);
            break;
        case Normal:
            arc(12, 12, 9);
            arc(12, 12, 5.5f, 188, 265);
            edge({12, 12}, {19, 5});
            dot(12, 12, 3.2f);
            break;
        case Pencil:
            line({{3, 21}, {5, 14}, {16, 3}, {21, 8}, {10, 19}, {3, 21}});
            edge({13, 6}, {18, 11});
            edge({5, 14}, {10, 19});
            break;
        case Artistic:
            line({{7, 15}, {16, 4}, {21, 3}, {20, 8}, {10, 17}});
            arc(6, 17, 4, -90, 200);
            dot(15, 20, 2.8f);
            break;
        case Film:
            rect(2, 4, 20, 16);
            edge({7, 4}, {7, 20});
            edge({17, 4}, {17, 20});
            for (float y : {9, 15}) {
                edge({2, y}, {7, y});
                edge({17, y}, {22, y});
            }
            break;
        case Pinch:
            line({{3, 3}, {9, 9}, {15, 9}, {21, 3}});
            line({{3, 21}, {9, 15}, {15, 15}, {21, 21}});
            edge({9, 9}, {9, 15});
            edge({15, 9}, {15, 15});
            break;
        case Ripple:
            arc(12, 12, 3);
            arc(12, 12, 6.5f, 25, 155);
            arc(12, 12, 6.5f, 205, 335);
            arc(12, 12, 10, 35, 145);
            arc(12, 12, 10, 215, 325);
            break;
        case Surface:
            wave(6, 2);
            wave(12, 2);
            wave(18, 2);
            break;
        case Panorama:
            line({{2, 5}, {7, 7}, {17, 7}, {22, 5}, {22, 19}, {17, 17}, {7, 17}, {2, 19}, {2, 5}});
            edge({12, 7}, {12, 17});
            break;
        case Geometric:
            line({{3, 5}, {21, 5}, {16, 19}, {8, 19}, {3, 5}});
            edge({5, 11}, {19, 11});
            edge({12, 5}, {12, 19});
            break;
        case Polar:
            arc(12, 12, 9);
            arc(12, 12, 4);
            edge({12, 12}, {12, 3});
            edge({12, 12}, {21, 12});
            break;
        case Zigzag:
            line({{2, 10}, {7, 5}, {12, 10}, {17, 5}, {22, 10}});
            line({{2, 19}, {7, 14}, {12, 19}, {17, 14}, {22, 19}});
            break;
        case Wave:
            wave(12, 6.5f);
            break;
        case Twirl:
            arc(12, 12, 9, -90, 210);
            arc(12, 10, 7, 210, 450);
            arc(12, 13, 4, 90, 360);
            dot(16, 13, 2.3f);
            break;
        case Fisheye:
            arc(12, 12, 10);
            arc(12, 12, 5.5f);
            dot(12, 12, 4);
            break;
        case Border:
            rect(2, 2, 20, 20, 6);
            rect(7, 7, 10, 10, 2);
            break;
        case Tone:
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i)
                    dot(5 + 7.f * i, 5 + 7.f * j, 2.f + i + j);
            break;
        case Extract:
            line({{2, 20}, {8, 4}, {12, 15}, {17, 8}, {22, 19}});
            edge({3, 21}, {21, 21});
            break;
        case Texture:
            for (int j = 0; j < 3; ++j) {
                edge({3.f + j * 5, 3}, {10.f + j * 5, 21});
                edge({11.f + j * 5, 3}, {4.f + j * 5, 21});
            }
            break;
        case Watercolor:
            line({{4, 14}, {6, 9}, {12, 2}, {18, 9}, {20, 14}});
            arc(12, 14, 8, 0, 180);
            arc(12, 14, 4, 30, 150);
            break;
        case LayerColor:
            arc(8, 12, 6);
            edge({13, 6}, {21, 6}, 2.2f);
            edge({13, 18}, {21, 18}, 2.2f);
            dot(19, 12, 5);
            break;
        }
        return image;
    }
};
}  // namespace
LayerIcon describe(const Layer& layer) {
    using enum LayerKind;
    const auto& a = layer.appearance;
    if (a.effects.adjustment) {
        for (auto& node : a.effects.nodes)
            if (node.enabled)
                return {Adjustment, node.op};
        if (!a.effects.nodes.empty())
            return {Adjustment, a.effects.nodes.front().op};
        return {Adjustment, {}};
    }
    if (layer.image_material())
        return {Material, {}};
    using Purpose = LayerAppearance::Purpose;
    switch (a.purpose) {
    case Purpose::SolidFill:
        return {Fill, {}};
    case Purpose::Gradient:
        return {Ramp, {}};
    case Purpose::FramePaper:
        return {Paper, {}};
    case Purpose::Frame:
    case Purpose::FrameBase:
        return {Frame, {}};
    case Purpose::Balloon:
        return {Balloon, {}};
    case Purpose::FocusLines:
        return {Focus, {}};
    case Purpose::SpeedLines:
        return {Speed, {}};
    default:
        break;
    }
    switch (layer.family) {
    case 0x10000100:
        return {Image, {}};
    case 0x12000200:
        return {LineBitmap, {}};
    case 0x14002000:
        return {CorrectBitmap, {}};
    case 0x22100000:
        return {Vector, {}};
    case 0x24400000:
        return {CorrectVector, {}};
    case 0x10040000:
        return {Shadow, {}};
    case 0x10000400:
        return {Draft, {}};
    case 0x10008000:
        return {Selection, {}};
    case 0x18004000:
        return {Guide, {}};
    case 0x40000800:
        return {Text, {}};
    case 0x48040800:
        return {Note, {}};
    case 0x40001000:
        return {Frame, {}};
    default:
        return {Other, {}};
    }
}
void draw(ui::Painter& p, ui::Rect b, LayerIcon icon, ui::Color c) {
    if (icon.correction)
        symbol_image<Symbol>(p, b, *icon.correction, c, 19);
    else
        symbol_image<Symbol>(p, b, icon.kind, c, 19);
}
void draw(ui::Painter& p, ui::Rect b, fx::Op op, ui::Color c) {
    symbol_image<Symbol>(p, b, op, c, 20);
}
}  // namespace retas::studio::symbols
