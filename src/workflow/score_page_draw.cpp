#include "score_page_internal.hpp"
#include "../io/score/score_page_objects.hpp"
#include "retas/legacy_text.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace retas::score_page_detail {
namespace {
std::string text(std::span<const std::uint8_t> b) {
    return decode_cp936(b.first(std::find(b.begin(), b.end(), 0) - b.begin()));
}
// RCArchive::ReadString then RCString assignment. Cell labels and voice
// are fixed raw bytes and deliberately bypass this archive-string projection.
std::string archive_text(std::span<const std::uint8_t> wire, Budget& budget) {
    budget.allocate(wire.size() * 4 + 1);
    budget.visit(wire.size());
    Bytes live(wire.begin(), wire.end());
    live.resize(wire.size() + std::size_t(std::ranges::count(wire, '\r')) + 1, 0);
    std::size_t i{};
    for (; i < live.size() && live[i]; ++i) {
        budget.visit(1);
        if (live[i] != '\r')
            continue;
        if (i + 2 >= live.size())
            throw std::invalid_argument("Score archive string exceeds retained backing");
        if (live[i + 2]) {
            const auto end = std::find(live.begin() + i + 1, live.end(), 0);
            const auto n = std::size_t(end - (live.begin() + i + 1));
            if (n > live.size() - i - 2)
                throw std::invalid_argument("Score archive string move exceeds backing");
            budget.visit(n * 2);
            std::memmove(live.data() + i + 2, live.data() + i + 1, n);
        }
        live[i + 1] = '\n';
    }
    if (i == live.size())
        throw std::invalid_argument("Unterminated Score archive string");
    return text(std::span(live).first(i));
}
int rounded(double v) {
    const auto n = legacy_rt_double_to_int(v);
    if (!n)
        throw std::invalid_argument("Score annotation coordinate overflow");
    return *n;
}
int truncation(double v) {
    if (!std::isfinite(v) || v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
        throw std::invalid_argument("Score annotation coordinate overflow");
    return int(v);
}
int muldiv(int v, int a, int b) {
    const auto n = legacy_rt_mul_div(v, a, b);
    if (!n)
        throw std::invalid_argument("Score annotation coordinate overflow");
    return *n;
}
std::string number(const ScoreNumber& n) {
    const auto v = (std::uint32_t(n[0]) << 24) | (std::uint32_t(n[1]) << 16) | (std::uint32_t(n[2]) << 8) | n[3];
    return std::to_string(std::bit_cast<std::int32_t>(v)) + text(std::span(n).subspan(4));
}
struct Draw {
    Page page;
    Budget& budget;
    std::optional<Rect> clip;
    void add(Command c) {
        budget.visit(c.points.size() + c.text.size() + 1);
        budget.allocate(sizeof(Command) * 2 + c.points.size() * sizeof(Point) * 2 + c.text.size() * 2);
        c.clip = clip;
        page.commands.push_back(std::move(c));
    }
    void line(Point a, Point b, int width = 1, std::uint32_t color = 0, bool raw = false) {
        Command c;
        c.kind = Kind::Line;
        c.points = {a, b};
        c.width = width;
        c.color = color;
        c.raw_line = raw;
        add(std::move(c));
    }
    void frame(Rect r) {
        Command c;
        c.kind = Kind::Frame;
        c.rect = r;
        add(std::move(c));
    }
    void string(Rect r, std::string s, int points = 9, bool bold = false, bool wrap = false, std::uint32_t color = 0,
                int alignment = 1) {
        if (s.empty())
            return;
        Command c;
        c.kind = Kind::Text;
        c.rect = r;
        c.text = std::move(s);
        c.font_points = points;
        c.bold = bold;
        c.wrap = wrap;
        c.color = color;
        c.alignment = alignment;
        add(std::move(c));
    }
    void polygon(std::vector<Point> points, std::uint32_t color = 0) {
        Command c;
        c.kind = Kind::Polygon;
        c.points = std::move(points);
        c.fill = true;
        c.color = color;
        add(std::move(c));
    }
    Rect header(int lane, int column, bool three) const {
        const auto& p = page.layout;
        const int base = column ? p.first_right + 10 : 0, pr = 26 * (p.rounded_layers + 1), voice = pr + 1,
                  derived = voice + (three ? 64 : 32) + 1, camera = derived + 26 * p.rounded_layers + 2;
        switch (lane) {
        case 1:
            return {double(base), 250, double(base + pr), 298};
        case 2:
            return {double(base + derived), 250, double(base + derived + 26 * p.rounded_layers + 1), 298};
        case 4:
            return {double(base + voice), 250, double(base + voice + (three ? 64 : 32)), 298};
        default:
            return {double(base + camera), 250, double(base + camera + (three ? 384 : 192)), 298};
        }
    }
    Point map(int lane, int column, int layer, int frame, double x, double y, bool three) const {
        const auto h = header(lane, column, three);
        return {h.left + x + ((lane == 1 || lane == 2) ? 26. * layer : 0),
                h.bottom - 1 + 22. * (double(frame) - page.layout.first - column * page.layout.half_frames) + y};
    }
};
bool hold(const std::vector<ScoreCell>& cells, int frame) {
    int before = -1, after = -1;
    for (int i = frame - 1; i >= std::max(0, frame - 3); --i)
        if (cells[i].marker & 15) {
            before = i;
            break;
        }
    for (int i = frame + 1; i < std::min(int(cells.size()), frame + 4); ++i)
        if (cells[i].marker & 15) {
            after = i;
            break;
        }
    return before < 0 || after < 0 || after - before > 3;
}
Point rotate(Point p, Point origin, double angle) {
    if (angle > 180)
        angle -= 360;
    if (angle < -180)
        angle += 360;
    const double r = angle * 0.0174532925199433, c = std::cos(r), s = std::sin(r), x = p.x - origin.x,
                 y = p.y - origin.y;
    return {origin.x + truncation(c * x + s * y), origin.y + truncation(c * y - s * x)};
}
void motion(Draw& d, const ScoreMotionObject& o, Point a, Point b) {
    switch (o.kind()) {
    case ScoreMotionKind::Text: {
        const auto& v = std::get<ScoreTextAttributes>(o.attributes);
        auto projected = archive_text(v.text, d.budget);
        if (!projected.empty() && (v.field44 < -4096 || v.field44 > 4096))
            throw std::invalid_argument("Score annotation font size outside-4096..4096");
        const Rect r{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
        if (!v.field40) {
            Command c;
            c.kind = Kind::Frame;
            c.rect = r;
            c.fill = true;
            c.color = v.field38;
            d.add(std::move(c));
            d.frame(r);
        }
        d.string({r.left + 3, r.top + 3, r.right - 3, r.bottom - 3}, std::move(projected), v.field44, false, true,
                 v.field3c, 0);
        break;
    }
    case ScoreMotionKind::Arrow: {
        const auto& v = std::get<ScoreArrowAttributes>(o.attributes);
        if (v.field30 < 0 || v.field30 > 4096)
            throw std::invalid_argument("Score arrow width outside0..4096");
        const auto head = [&](Point tip, Point origin) {
            double theta = std::atan2(-(tip.y - origin.y), tip.x - origin.x) * 57.29577951308232;
            if (theta < 0)
                theta += 360;
            const auto aligned = rotate(tip, origin, -theta);
            const auto one = rotate({aligned.x - v.field30 - 11, aligned.y - v.field30 - 5}, origin, theta),
                       two = rotate({aligned.x - v.field30 - 11, aligned.y + v.field30 + 5}, origin, theta);
            d.polygon({tip, one, two}, v.field34);
            return Point{std::min(one.x, two.x) + std::trunc(std::abs(one.x - two.x) / 2),
                         std::min(one.y, two.y) + std::trunc(std::abs(one.y - two.y) / 2)};
        };
        auto start = a, end = b;
        if (v.field2c & 2)
            start = head(a, b);
        if (v.field2c & 4)
            end = head(b, a);
        d.line(start, end, v.field30, v.field34, true);
        break;
    }
    case ScoreMotionKind::FadeIn:
        d.polygon({{a.x + std::trunc((b.x - a.x) / 2), a.y}, b, {a.x, b.y}});
        break;
    case ScoreMotionKind::FadeOut:
        d.polygon({a, {b.x, a.y}, {a.x + std::trunc((b.x - a.x) / 2), b.y}});
        break;
    case ScoreMotionKind::Overlap:
        d.polygon({a, {b.x, a.y}, {a.x, b.y}, b});
        break;
    }
}
void annotations(Draw& d, const ScoreData& score, const ScoreObjects& objects, int lane, int column, int start, int end,
                 bool three) {
    const auto visibility = std::size_t(lane == 1 ? 0 : lane == 2 ? 1 : lane == 4 ? 2 : 4);
    if (score.general.visibility.size() <= visibility || !score.general.visibility[visibility])
        return;
    const auto h = d.header(lane, column, three);
    d.clip = Rect{h.left, h.bottom + 1, h.right - (lane == 1 ? 26 : 0), h.bottom + 2 + 22. * (end - start)};
    for (const auto& o : objects.motion) {
        d.budget.visit(1);
        const auto& c = o.common;
        if (c.field6 != lane || (c.frame0 < start && c.frame1 < start) || (c.frame0 >= end && c.frame1 >= end))
            continue;
        const auto a = d.map(lane, column, c.field8, c.frame0, muldiv(c.x0, 26, 32), double(muldiv(c.y0, 22, 14)) + 2,
                             three),
                   b = d.map(lane, column, c.field_c, c.frame1, muldiv(c.x1, 26, 32), double(muldiv(c.y1, 22, 14)) + 2,
                             three);
        motion(d, o, a, b);
    }
    for (const auto& s : objects.pencils) {
        d.budget.visit(1);
        if (s.mode != lane || s.points.size() < 2)
            continue;
        if (s.stroke_width < 0 || s.stroke_width > 4096)
            throw std::invalid_argument("Score pencil width outside0..4096");
        Command c;
        c.kind = Kind::Polyline;
        c.width = s.stroke_width;
        c.color = s.color;
        d.budget.allocate(s.points.size() * sizeof(Point));
        c.points.reserve(s.points.size());
        for (const auto& p : s.points) {
            d.budget.visit(1);
            const int row = p.y / 22, layer = (lane == 1 || lane == 2) ? p.x / 26 : 0;
            const double x =
                (lane == 1 || lane == 2) ? rounded((double(p.x) * 26) * (1. / 32) - double(layer) * 26 - 1) : p.x;
            const int y = rounded((double(p.y) * 22) * (1. / 14) - double(row) * 22 + 3);
            c.points.push_back(d.map(lane, column, layer, row, x, y, three));
        }
        for (std::size_t i = c.points.size() - 1; i > 0; --i) {
            const auto a = c.points[i - 1];
            auto& b = c.points[i];
            b.x += (b.x > a.x) - (b.x < a.x);
            b.y += (b.y > a.y) - (b.y < a.y);
        }
        d.add(std::move(c));
    }
    d.clip.reset();
}
void metadata(Draw& d, const ScoreData& score, int page, const ScorePageMetadata& m) {
    const int width = d.page.layout.width, part = (width - 1) / 8, half = (width - 1) / 2,
              title_right = half + 1 - half / 3;
    const std::array<Rect, 4> boxes{{{1, 1, double(title_right), 49},
                                     {double(title_right - 1), 1, double(title_right - 1 + part), 49},
                                     {double(title_right - 2 + part), 1, double(title_right - 2 + 2 * part), 49},
                                     {double(title_right - 3 + 2 * part), 1, double(title_right - 3 + 3 * part), 49}}};
    d.frame({1, 1, double(width), 240});
    const std::array<std::string, 4> labels{"标题", "场景/镜头", "秒数", "页面"};
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto r = boxes[i];
        d.frame(r);
        d.line({r.left, 16}, {r.right, 16});
        d.string({r.left, 3, r.right, 16}, labels[i]);
    }
    auto episode = text(m.episode), title = text(m.title);
    if (!episode.empty() && std::ranges::all_of(episode, [](char c) { return c >= '0' && c <= '9'; })) {
        std::uint64_t value{};
        for (char c : episode) {
            value = value * 10 + unsigned(c - '0');
            if (value > 2147483647)
                throw std::invalid_argument("Score episode exceeds native int32");
        }
        episode = "第 " + std::to_string(value) + " 话";
    }
    d.string({boxes[0].left, 20, boxes[0].right, 68}, (episode.empty() ? title : episode + " " + title), 18, false,
             true);
    const std::array<std::pair<std::string, std::string>, 3> values{
        {{number(score.general.scene), number(score.general.cut)},
         {std::to_string(score.general.frame_count / score.general.fps),
          std::to_string(score.general.frame_count % score.general.fps)},
         {std::to_string(page + 1), std::to_string(d.page.layout.pages)}}};
    for (int i = 1; i < 4; ++i) {
        const auto r = boxes[i];
        const double center = r.left + std::trunc((r.right - r.left) / 2), y = 32;
        if (i == 3)
            d.line({center + 10, 17}, {center - 10, 47});
        else {
            d.line({center - 10, y}, {center + 10, y});
            if (i == 2)
                d.line({center, y - 10}, {center, y + 10});
        }
        if (i == 3) {
            d.string({r.left + 20, 16, center - 5, 64}, values[i - 1].first, 18, false, true);
            d.string({center, 24, r.right - 20, 72}, values[i - 1].second, 18, false, true);
        } else {
            d.string({r.left, 19, center - 10, 67}, values[i - 1].first, 18, false, true);
            d.string({center + 10, 19, r.right, 67}, values[i - 1].second, 18, false, true);
        }
    }
    d.string({3, 51, double(width - 2), 238}, archive_text(score.direction, d.budget), 9, false, true, 0, 0);
}
}  // namespace
Page prepare(const ScoreData& score, int page, ScorePageSettings settings, const ScorePageMetadata& meta,
             Budget& budget) {
    budget.poll();
    if (meta.title.size() > 65535 || meta.episode.size() > 65535)
        throw std::length_error("Score page metadata exceeds native string domain");
    budget.allocate((meta.title.size() + meta.episode.size() + score.direction.size()) * 4);
    Draw d{{score_page_layout(score, page, settings), {}}, budget, {}};
    const auto p = d.page.layout;
    budget.allocate(score.objects.size() * 8);
    budget.visit(score.objects.size());
    const auto objects = decode_page_objects(score.objects);
    metadata(d, score, page, meta);
    for (int column = 0; column < (settings.three_seconds ? 1 : 2); ++column) {
        const int start = p.first + column * p.half_frames, end = std::min(start + p.half_frames, p.end);
        if (start >= end)
            continue;
        for (int lane : {1, 4, 2, 16}) {
            const auto h = d.header(lane, column, settings.three_seconds);
            d.frame(h);
            d.string({h.left, 254, h.right - 2, 268}, lane == 1   ? "原画"
                                                      : lane == 2 ? "动画"
                                                      : lane == 4 ? "台词"
                                                                  : "摄像机");
            const double bottom = 300 + 22. * (end - start);
            d.frame({h.left, 299, h.right, bottom});
            if (lane == 1 || lane == 2) {
                const auto& bank = lane == 1 ? score.primary_layers : score.derived_layers;
                for (int layer = 0; layer < score.general.layer_count; ++layer) {
                    const double left = h.left + 26. * layer;
                    d.frame({left, 268, left + 27, 298});
                    d.string({left, 271, left + 24, 298}, archive_text(bank[layer].name, budget));
                    d.line({left + 26, 300}, {left + 26, bottom});
                }
                if (lane == 1)
                    d.line({h.right - 26, 300}, {h.right - 26, bottom});
                for (int f = start; f < end; ++f) {
                    budget.visit(1);
                    const bool final = settings.all_frames && f + 1 == score.general.frame_count,
                               second = (f + 1) % score.general.fps == 0,
                               guide = (f + 1) % score.general.guide_line == 0;
                    const int weight = final ? 4 : second || guide ? 2 : 1;
                    const double right = lane == 2 || final || second ? h.right - 2
                                         : guide                      ? h.right - 27
                                                                      : h.right - 26;
                    const double y = 300 + 22. * (f - start);
                    d.line({h.left, y + 22}, {right, y + 22}, weight);
                    if (lane == 1 && (f + 1) % 2 == 0)
                        d.string({h.right - 26, y + 5, h.right, y + 22}, std::to_string(f + 1));
                }
                for (int layer = 0; layer < score.general.layer_count; ++layer) {
                    const auto& cells = bank[layer].cells;
                    bool carry = false;
                    for (int f = 0; f <= start && f < int(cells.size()); ++f) {
                        budget.visit(1);
                        if (cells[f].marker & 1)
                            carry = cells[f].label[0] != 0;
                        else if (cells[f].marker & 8)
                            carry = false;
                    }
                    for (int f = start; f < end && f < int(cells.size()); ++f) {
                        budget.visit(1);
                        const auto& cell = cells[f];
                        const double x = h.left + 26. * layer, y = 300 + 22. * (f - start);
                        if (cell.marker & 1) {
                            d.string({x, y + 5, x + 26, y + 22}, text(cell.label), 9, lane == 1);
                            carry = true;
                        } else if (lane == 1 && (cell.marker & 6)) {
                            Command c;
                            c.kind = Kind::Ellipse;
                            c.rect = {x + 6, y + 4, x + 20, y + 19};
                            c.fill = !(cell.marker & 2);
                            d.add(std::move(c));
                            carry = true;
                        } else if (cell.marker & 8) {
                            d.line({x, y}, {x + 26, y + 21}, 1, 0x282828);
                            d.line({x + 26, y}, {x, y + 21}, 1, 0x282828);
                            carry = false;
                        } else if (carry && hold(cells, f))
                            d.line({x + 13, y}, {x + 13, y + 22}, 1, 0x646464);
                    }
                }
            } else
                for (int f = start; f < end; ++f) {
                    budget.visit(1);
                    const double y = 300 + 22. * (f - start);
                    const bool final = settings.all_frames && f + 1 == score.general.frame_count,
                               second = (f + 1) % score.general.fps == 0,
                               guide = (f + 1) % score.general.guide_line == 0;
                    if (lane == 16 || second || final)
                        d.line({h.left, y + 22}, {h.right - 2, y + 22},
                               final                             ? 4
                               : second || (lane == 16 && guide) ? 2
                                                                 : 1);
                    if (lane == 4 && f < score.general.frame_count)
                        d.string({h.left, y + 5, h.right, y + 22}, text(std::span(score.voice[f]).first(6)));
                }
            annotations(d, score, objects, lane, column, start, end, settings.three_seconds);
        }
    }
    return std::move(d.page);
}
}  // namespace retas::score_page_detail
