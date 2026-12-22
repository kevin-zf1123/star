#include "text_layout.hpp"
#include "text_shape.hpp"
#include "../../io/brush/tool_values.hpp"
#include "retas/archive.hpp"
#include "retas/raster.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <vector>

namespace retas::studio::lettering {
namespace {
using Json = nlohmann::ordered_json;
using Byte = std::uint8_t;
constexpr std::array<Byte, 8> signature{'S', 'T', 'A', 'R', 'T', 'X', 'T', 1};
constexpr std::size_t max_cells = 32u << 20;
void require(bool valid) {
    if (!valid)
        throw std::invalid_argument("type.dimensions");
}
// Match only the final, length-delimited extension. A preexisting native
// suffix must survive a text edit, even if it contains a similar byte string.
std::optional<std::size_t> packet(const Bytes& suffix) {
    constexpr auto footer = signature.size() + 4;
    if (suffix.size() < footer || !std::ranges::equal(std::span(suffix).last(signature.size()), signature))
        return {};
    auto available = suffix.size() - footer;
    Reader n(std::span<const Byte>(suffix).subspan(available, 4));
    auto count = n.u32();
    require(count && count <= available && count <= 256u * 1024);
    return available - count;
}
struct Piece {
    spiderui::Picture image;
    double advance{}, width{}, height{};
    bool rotate{};
};
struct Line {
    std::vector<Piece> pieces;
    double length{};
    bool wrapped{};
};
struct Placed {
    Piece piece;
    double x{}, y{};
};
bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool punctuation(std::string_view text) {
    constexpr std::array marks{"、", "。", "，", "．", "！", "？", "」", "』", "）", "】", "：", "；"};
    return std::ranges::find(marks, text) != marks.end();
}
// The layout engine works in local, unrotated text coordinates. One
// transform at the end keeps the same frame for its edge and background.
struct Paragraph {
    const ToolParameters& v;
    double em;
    double xscale, yscale;
    bool vertical;
    std::string_view family;
    using Key = std::pair<std::string_view, bool>;
    std::map<Key, spiderui::Picture> glyphs;
    std::size_t budget = max_cells;
    double tracking(bool ruby) const { return (ruby ? v.ruby_space : v.letter_space) * em * .01; }
    Piece make(std::string_view cluster, bool ruby = false, bool inline_number = false) {
        const double size = ruby ? std::max(1., std::round(em * v.ruby_size * .01)) : em;
        const auto name = ruby && !v.ruby_font.empty() ? std::string_view(v.ruby_font) : family;
        auto [it, fresh] = glyphs.try_emplace({cluster, ruby});
        if (fresh) {
            require(cluster.size() <= 65535 && size <= 4096);
            it->second = shape_run(cluster, float(size), name, v);
            auto count = std::size_t(it->second->width) * it->second->height;
            require(count <= budget);
            budget -= count;
        }
        auto image = it->second;
        const bool rotate = vertical && !inline_number && cluster.size() == 1 &&
                            static_cast<unsigned char>(cluster[0]) < 128 && cluster != " ";
        double w = double(image->width) - (image->width > 2 ? 2 : 0);
        double h = double(image->height) - (image->height > 2 ? 2 : 0);
        const auto advance = vertical ? (v.punctuation && punctuation(cluster) ? size * .5 : size) : w;
        if (rotate)
            std::swap(w, h);
        if (inline_number)
            w = std::min(w, size);
        const auto spacing = ruby && v.ruby_mode != 4 ? 0. : tracking(ruby);
        auto step = std::max(.1, advance * (ruby ? 1. : 1. - .01 * v.condense) + spacing);
        return {std::move(image), step * (vertical ? yscale : xscale), (w + 2) * xscale, (h + 2) * yscale, rotate};
    }
    std::vector<Line> compose(std::string_view text, double bound) {
        std::vector<Line> lines(1);
        const bool shaped = !vertical && !v.wrap && !v.letter_space && !v.condense;
        while (!text.empty()) {
            if (text.front() == '\n' || text.front() == '\r') {
                text.remove_prefix(text.starts_with("\r\n") ? 2 : 1);
                lines.emplace_back();
                continue;
            }
            std::string_view part;
            bool digits = false;
            if (shaped) {
                auto length = std::min<std::size_t>(text.find_first_of("\r\n"), text.size());
                // Preserve platform shaping inside runs while keeping a single
                // unusually long line from allocating an unbounded image.
                auto room = std::max<std::size_t>(1, std::min<std::size_t>(4096, std::size_t(16000000. / (em * em))));
                auto view = text.substr(0, length);
                do {
                    next_cluster(view);
                } while (!view.empty() && length - view.size() < room);
                part = text.substr(0, length - view.size());
                text.remove_prefix(part.size());
            } else if (vertical && v.inline_digits && digit(text.front())) {
                std::size_t n = 0;
                while (n < text.size() && n < std::size_t(v.inline_digits) && digit(text[n]))
                    ++n;
                digits = true;
                part = text.substr(0, n);
                text.remove_prefix(n);
            } else
                part = next_cluster(text);
            auto p = make(part, false, digits);
            if (v.wrap && bound > 0 && !lines.back().pieces.empty() && lines.back().length + p.advance > bound) {
                lines.back().wrapped = true;
                lines.emplace_back();
            }
            lines.back().length += p.advance;
            lines.back().pieces.push_back(std::move(p));
        }
        return lines;
    }
};
struct Coverage {
    int w{}, h{};
    std::vector<Byte> values;
    Coverage(int w, int h) : w(w), h(h) {
        require(w > 0 && h > 0 && std::size_t(w) <= max_cells / std::size_t(h));
        values.resize(std::size_t(w) * h);
    }
    Byte at(int x, int y) const {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return 0;
        return values[std::size_t(y) * w + x];
    }
    double sample(double x, double y, bool crisp) const {
        if (x < -.5 || y < -.5 || x >= w + .5 || y >= h + .5)
            return 0;
        if (crisp)
            return at(int(std::floor(x)), int(std::floor(y))) >= 128 ? 1. : 0.;
        auto u = int(std::floor(x - .5)), v = int(std::floor(y - .5));
        auto a = x - u - .5, b = y - v - .5;
        return std::lerp(std::lerp(double(at(u, v)), double(at(u + 1, v)), a),
                         std::lerp(double(at(u, v + 1)), double(at(u + 1, v + 1)), a), b) /
               255.;
    }
    // Two monotone-window passes give linear time even for dense outlines.
    void expand(int radius, bool shrink = false) {
        if (radius < 1)
            return;
        std::vector<Byte> work(values.size());
        for (bool vertical : {false, true}) {
            const int extent = vertical ? h : w;
            for (int line = 0; line < (vertical ? w : h); ++line) {
                auto at = [&](int n) { return vertical ? std::size_t(n) * w + line : std::size_t(line) * w + n; };
                std::deque<int> active;
                int right = 0;
                for (int n = 0; n < extent; ++n) {
                    while (right < std::min(n + radius + 1, extent)) {
                        while (!active.empty() && (shrink ? values[at(active.back())] >= values[at(right)]
                                                          : values[at(active.back())] <= values[at(right)]))
                            active.pop_back();
                        active.push_back(right++);
                    }
                    while (active.front() < n - radius)
                        active.pop_front();
                    work[at(n)] = shrink && (n < radius || n + radius >= extent) ? 0 : values[at(active.front())];
                }
            }
            values.swap(work);
        }
    }
};
Pixel ink_color(const ToolColor& c) {
    return Pixel::rgba8(c.channels[0] >> 24, c.channels[1] >> 24, c.channels[2] >> 24);
}
void stamp(Coverage& ink, const Placed& mark, double left, double top, std::size_t& budget) {
    const auto& p = mark.piece;
    auto a = mark.x - left, b = mark.y - top;
    const auto& mask = *p.image;
    auto x0 = int(std::clamp(std::floor(a), 0., double(ink.w))),
         x1 = int(std::clamp(std::ceil(a + p.width), 0., double(ink.w)));
    auto y0 = int(std::clamp(std::floor(b), 0., double(ink.h))),
         y1 = int(std::clamp(std::ceil(b + p.height), 0., double(ink.h)));
    auto count = std::size_t(x1 - x0) * (y1 - y0);
    require(count <= budget);
    budget -= count;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            auto u = (x + .5 - a) / p.width, v = (y + .5 - b) / p.height;
            if (p.rotate) {
                auto t = v;
                v = 1. - u;
                u = t;
            }
            if (!(u >= 0 && u < 1 && v >= 0 && v < 1))
                continue;
            auto alpha = mask.rgba[(std::size_t(v * mask.height) * mask.width + std::size_t(u * mask.width)) * 4 + 3];
            auto& dest = ink.values[std::size_t(y) * ink.w + x];
            dest = std::max(dest, alpha);
        }
}
}  // namespace

Layout layout_of(const TextParameters& params) {
    Layout layout;
    if (auto offset = packet(params.suffix)) {
        auto end = params.suffix.end() - std::ptrdiff_t(signature.size() + 4);
        auto data = Json::from_msgpack(params.suffix.begin() + std::ptrdiff_t(*offset), end);
        require(data.is_object() && data.at("size").size() == 2);
        for (auto& v : data.at("size"))
            require(v.is_number_integer() && v >= 0 && v <= 1000000);
        layout.width = data.at("size").at(0).get<int>();
        layout.height = data.at("size").at(1).get<int>();
        layout.reading = data.value("reading", std::string{});
        require(layout.reading.size() <= 65535 && layout.reading.find('\0') == layout.reading.npos);
        parameters::read(data.at("type"), layout.options);
    }
    return layout;
}
void set_layout(TextParameters& params, const Layout& layout) {
    require(layout.width >= 0 && layout.height >= 0 && layout.width <= 1000000 && layout.height <= 1000000 &&
            layout.reading.size() <= 65535 && layout.reading.find('\0') == layout.reading.npos);
    Writer out;
    out.raw(std::span(params.suffix).first(packet(params.suffix).value_or(params.suffix.size())));
    if (layout != Layout{}) {
        auto type = parameters::write(layout.options, recipe("view/text"), Form::Point);
        auto payload = Json::to_msgpack(
            {{"size", {layout.width, layout.height}}, {"type", std::move(type)}, {"reading", layout.reading}});
        require(payload.size() <= 256u * 1024);
        out.raw(payload);
        out.u32(unsigned(payload.size()));
        out.raw(signature);
    }
    params.suffix = std::move(out.data);
}
Axes text_axes(const ToolParameters& opt) {
    const double angle = opt.rotation * std::numbers::pi / 180;
    const double co = std::cos(angle), si = std::sin(angle);
    const double kx = std::tan(opt.skew_x * std::numbers::pi / 180), ky = std::tan(opt.skew_y * std::numbers::pi / 180);
    // Apply horizontal and vertical shears in sequence so the transform
    // remains invertible even when both controls are set to 45 degrees.
    double m00 = (co - si * ky) * (opt.flip_x ? -1 : 1), m10 = (si + co * ky) * (opt.flip_x ? -1 : 1);
    double m01 = (co * kx - si * (1. + kx * ky)) * (opt.flip_y ? -1 : 1),
           m11 = (si * kx + co * (1. + kx * ky)) * (opt.flip_y ? -1 : 1);
    return {m00, m01, m10, m11};
}
namespace {
struct Typeset {
    Paragraph typesetter;
    std::vector<Line> lines;
    double longest, stride, block, along, depth;
    Dimensions size;
};
Typeset compose(const Raster& target, const TextParameters& params, const Layout& layout, std::string_view text,
                std::string_view family, double x, double y, double scale) {
    const auto& opt = layout.options;
    const auto pt =
        std::max(1l, std::lround(opt.font_size)) == params.font_size ? opt.font_size : double(params.font_size);
    const double em = std::max(1., std::round(pt * target.resolution / 72.));
    require(em <= 4096 && std::isfinite(em));
    const auto sx = opt.text_width * .01, sy = opt.text_height * .01;
    const bool vertical = opt.vertical != 0;
    Paragraph typesetter{opt, em, sx, sy, vertical, family.empty() ? std::string_view(opt.font_name) : family};
    auto fw = layout.width * scale, fh = layout.height * scale;
    if (opt.wrap) {
        if (!fw)
            fw = std::max(1., target.width - x);
        if (!fh)
            fh = std::max(1., target.height - y);
    }
    auto lines = typesetter.compose(text, vertical ? fh : fw);
    double longest = 0;
    for (auto& line : lines)
        longest = std::max(longest, line.length);
    auto stride =
        (opt.line_space_type ? em * opt.line_spacing * .01 : em + opt.line_space * scale) * (vertical ? sx : sy);
    stride = std::max(.1, stride);
    const double block = (lines.size() - 1) * stride + em * (vertical ? sx : sy);
    const double along = (vertical ? fh : fw) > 0 ? (vertical ? fh : fw) : longest;
    const double depth = (vertical ? fw : fh) > 0 ? (vertical ? fw : fh) : block;
    auto width = vertical ? depth : along, height = vertical ? along : depth;
    return {std::move(typesetter), std::move(lines), longest, stride, block, along, depth, {width, height}};
}
}  // namespace
Dimensions measure(const Raster& target, const TextParameters& params, const Layout& layout, std::string_view text,
                   std::string_view family, double scale) {
    if (layout.width && layout.height)
        return {layout.width * scale, layout.height * scale};
    return compose(target, params, layout, text, family, std::round(params.text_anchor[0] * scale),
                   std::round(params.text_anchor[1] * scale), scale)
        .size;
}
void render_layout(Raster& target, const TextParameters& params, const Layout& layout, std::string_view text,
                   std::string_view family, double x, double y, double scale) {
    if (text.empty())
        return;
    const auto& opt = layout.options;
    auto [typesetter, lines, longest, stride, block, along, depth, size] =
        compose(target, params, layout, text, family, x, y, scale);
    auto [width, height] = size;
    const auto em = typesetter.em, sx = typesetter.xscale, sy = typesetter.yscale;
    const auto vertical = typesetter.vertical;
    double left = 0, top = 0, right = width, bottom = height;
    std::vector<Placed> glyphs;
    auto place = [&](const Piece& piece, double l, double t) {
        left = std::min(left, l);
        top = std::min(top, t);
        right = std::max(right, l + piece.width);
        bottom = std::max(bottom, t + piece.height);
        glyphs.push_back({piece, l, t});
    };
    const auto down = std::max(0., depth - block) * opt.frame_alignment * .5;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (line.pieces.empty())
            continue;
        const auto free = std::max(0., along - line.length);
        const bool distribute = opt.wrap && (line.wrapped || opt.justify == 3) && line.pieces.size() > 1;
        auto gap = distribute ? free / (line.pieces.size() - 1) : 0.;
        auto pen = distribute ? 0. : .5 * free * (opt.wrap ? opt.justify : opt.alignment);
        const auto offset = down + stride * i;
        if (offset >= depth && opt.wrap)
            break;
        for (auto& piece : line.pieces) {
            if (vertical)
                place(piece, width - offset - .5 * (em * sx + piece.width), pen + .5 * (piece.advance - piece.height));
            else
                place(piece, pen, offset);
            pen += piece.advance + gap;
        }
    }
    if (!layout.reading.empty()) {
        std::vector<Piece> ruby;
        auto rest = std::string_view(layout.reading);
        double run = 0;
        while (!rest.empty()) {
            auto cluster = next_cluster(rest);
            if (cluster == "\n" || cluster == "\r")
                continue;
            const auto& glyph = ruby.emplace_back(typesetter.make(cluster, true));
            run += glyph.advance;
        }
        if (!ruby.empty()) {
            const double slack = std::max(0., longest - run);
            const double n = double(ruby.size());
            double pen = opt.ruby_position * scale, gap = 0;
            if (opt.ruby_mode == 4 || ruby.size() == 1)
                pen += .5 * slack * opt.ruby_alignment;
            else if (opt.ruby_mode == 0) {
                gap = slack / n;
                pen += gap * .5;
            } else if (opt.ruby_mode == 1) {
                gap = slack / (n + 1);
                pen += gap;
            } else if (opt.ruby_mode == 2) {
                gap = slack / (n - .5);
                pen += gap * .25;
            } else
                gap = slack / (n - 1.);
            for (const auto& piece : ruby) {
                if (vertical)
                    place(piece, width + opt.ruby_distance * scale, pen);
                else
                    place(piece, pen, -piece.height - opt.ruby_distance * scale);
                pen += piece.advance + gap;
            }
        }
    }
    if (glyphs.empty())
        return;
    const auto edge = opt.text_edge ? opt.edge_width.pixels(target.resolution) : 0.;
    require(edge >= 0 && edge <= 8192);
    const int outline = opt.outline_text && opt.outline_style
                            ? std::max(1, int(std::round(em * (opt.outline_style == 1 ? .025 : .055))))
                            : 0;
    const auto margin = 1 + int(std::ceil(edge)) + outline;
    left = std::floor(left) - margin;
    top = std::floor(top) - margin;
    const double cw = std::ceil(right) - left + margin, ch = std::ceil(bottom) - top + margin;
    require(cw > 0 && ch > 0 && cw <= max_cells && ch <= max_cells && cw * ch <= max_cells);
    Coverage ink{int(cw), int(ch)};
    std::size_t work = max_cells * 4;
    for (const auto& glyph : glyphs)
        stamp(ink, glyph, left, top, work);
    if (outline) {
        auto interior = ink;
        interior.expand(outline, true);
        ink.expand(outline);
        for (std::size_t i = 0; i < ink.values.size(); ++i)
            ink.values[i] = Byte(ink.values[i] - std::min(ink.values[i], interior.values[i]));
    }
    std::optional<Coverage> border;
    if (edge > 0) {
        border.emplace(ink);
        border->expand(int(std::ceil(edge)));
    }
    const auto [m00, m01, m10, m11] = text_axes(opt);
    const auto det = m00 * m11 - m01 * m10;
    require(std::abs(det) > 1.e-6 && std::isfinite(det));
    const auto cx = .5 * width, cy = .5 * height;
    double l = target.width, t = target.height, r = 0, b = 0;
    for (double i : {left, left + cw})
        for (double j : {top, top + ch}) {
            auto u = x + cx + m00 * (i - cx) + m01 * (j - cy), v = y + cy + m10 * (i - cx) + m11 * (j - cy);
            l = std::min(l, u);
            t = std::min(t, v);
            r = std::max(r, u);
            b = std::max(b, v);
        }
    if (!(l < r && t < b))
        return;
    const auto x0 = int(std::max(0., std::floor(l))), y0 = int(std::max(0., std::floor(t)));
    const auto x1 = int(std::min(double(target.width), std::ceil(r))),
               y1 = int(std::min(double(target.height), std::ceil(b)));
    if (x1 <= x0 || y1 <= y0)
        return;
    require(std::size_t(x1 - x0) * (y1 - y0) <= 4 * max_cells);
    const auto primary =
        Pixel::rgba8(params.text_color & 255, (params.text_color >> 8) & 255, (params.text_color >> 16) & 255);
    auto edge_ink = ink_color(opt.edge_color), paper = ink_color(opt.background);
    auto crisp = opt.text_aa == 2;
    for (int row = y0; row < y1; ++row)
        for (int col = x0; col < x1; ++col) {
            auto u = col + .5 - x - cx, v = row + .5 - y - cy;
            auto px = (m11 * u - m01 * v) / det + cx, py = (m00 * v - m10 * u) / det + cy;
            if (px < left || py < top || px >= left + cw || py >= top + ch)
                continue;
            const bool background = opt.text_bg && px >= 0 && py >= 0 && px < width && py < height;
            auto a = ink.sample(px - left, py - top, crisp);
            auto e = border ? border->sample(px - left, py - top, crisp) : 0.;
            if (!a && !e && !background)
                continue;
            auto pixel = target.pixel(col, row);
            if (background)
                pixel = over(pixel, paper, std::uint16_t(std::lround(65535 * .01 * opt.bg_alpha)));
            if (e)
                pixel = over(pixel, edge_ink, std::uint16_t(std::lround(e * 65535)));
            if (a)
                pixel = over(pixel, primary, std::uint16_t(std::lround(a * 65535)));
            target.set_pixel(col, row, pixel);
        }
}
}  // namespace retas::studio::lettering
