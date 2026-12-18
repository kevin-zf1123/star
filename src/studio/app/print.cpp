#include "print.hpp"
#include "../render/lettering.hpp"
#include "retas/studio/render.hpp"
#include "retas/frame_move.hpp"
#include <spiderui/text.hpp>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace retas::studio::print {
namespace {
constexpr double pt = 72. / 25.4;
Book make_book(const Settings& s) {
    std::array<std::array<double, 2>, 4> sizes{{{210, 297}, {297, 420}, {257, 364}, {215.9, 279.4}}};
    auto [w, h] = sizes.at(std::size_t(s.paper));
    if (s.landscape)
        std::swap(w, h);
    if (2. * s.margin_mm >= std::min(w, h))
        throw std::invalid_argument("print.margin_error");
    return {w * pt, h * pt};
}
struct Surface {
    int w, h;
    Bytes rgb;
    Surface(int w, int h) : w(w), h(h) {
        if (w <= 0 || h <= 0 || std::uint64_t(w) * h > rgb.max_size() / 3)
            throw std::invalid_argument("print.dimensions");
        rgb.assign(std::size_t(w) * h * 3, 255);
    }
    std::uint8_t* pixel(int x, int y) { return rgb.data() + (std::size_t(y) * w + x) * 3; }
    void mark(int x, int y, unsigned ink) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return;
        auto* d = pixel(x, y);
        d[0] = ink >> 16;
        d[1] = ink >> 8;
        d[2] = ink;
    }
    void rule(int x0, int y0, int x1, int y1, unsigned ink = 0x6483ac) {
        const double dx = double(x1) - x0, dy = double(y1) - y0;
        double a = 0, b = 1;
        auto trim = [&](int x, double len, int max) {
            if (len == 0)
                return x >= 0 && x < max;
            auto lo = -double(x) / len, hi = (max - 1. - x) / len;
            if (lo > hi)
                std::swap(lo, hi);
            a = std::max(a, lo);
            b = std::min(b, hi);
            return a <= b;
        };
        if (!trim(x0, dx, w) || !trim(y0, dy, h))
            return;
        int count = std::max(1, int(std::ceil(std::max(std::abs(dx), std::abs(dy)) * (b - a))));
        for (int i = 0; i <= count; ++i) {
            auto t = std::lerp(a, b, double(i) / count);
            mark(int(std::round(x0 + dx * t)), int(std::round(y0 + dy * t)), ink);
        }
    }
    void label(const std::string& text, int left, int top, int width, int height, int em) {
        if (text.empty() || width <= 2 || height <= 2)
            return;
        auto mask = spiderui::rasterize_text(text, float(em));
        const double scale = std::min({1., double(width - 2) / mask->width, double(height - 2) / mask->height});
        int nx = std::max(1, int(mask->width * scale)), ny = std::max(1, int(mask->height * scale));
        left += (width - nx) / 2;
        top += (height - ny) / 2;
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                auto offset =
                    (std::size_t(y) * mask->height / ny * mask->width + std::size_t(x) * mask->width / nx) * 4;
                auto a = mask->rgba[offset + 3];
                if (a)
                    mark(left + x, top + y, (255 - a) * 0x010101u);
            }
    }
    Page compress(const Book& book, const Settings& s, double dpi, bool fit) const {
        double m = s.margin_mm * pt;
        auto scale = fit ? std::min((book.width - 2 * m) / w, (book.height - 2 * m) / h) : 72. / dpi;
        if (!std::isfinite(scale) || scale <= 0)
            throw std::invalid_argument("print.dimensions");
        Page page{w, h, (book.width - w * scale) / 2, (book.height - h * scale) / 2, w * scale, h * scale};
        if (rgb.size() > std::numeric_limits<uLong>::max())
            throw std::length_error("print.dimensions");
        auto size = compressBound(uLong(rgb.size()));
        page.deflated.resize(size);
        if (compress2(page.deflated.data(), &size, rgb.data(), uLong(rgb.size()), Z_BEST_SPEED) != Z_OK)
            throw std::runtime_error("print.compression");
        page.deflated.resize(size);
        return page;
    }
};
std::string marker(const ScoreCell& cell, NativePreferenceEncoding encoding) {
    auto value = exposure(cell, encoding);
    switch (value.mark) {
    case Mark::Drawing:
        return value.label;
    case Mark::Hold:
        return "│";
    case Mark::Blank:
        return "×";
    case Mark::Inbetween:
        return "○";
    case Mark::Reverse:
        return "●";
    }
    return {};
}
} // namespace
Bytes Page::rgb() const {
    Bytes data(std::size_t(width) * height * 3);
    uLongf size = data.size();
    if (uncompress(data.data(), &size, deflated.data(), uLong(deflated.size())) != Z_OK || size != data.size())
        throw std::runtime_error("print.compression");
    return data;
}
Book drawing(const DocumentData& data, const Settings& s) {
    auto book = make_book(s);
    auto copy = lettering::worker_copy(data);
    const auto& target = copy ? *copy : data;
    PreviewOptions options;
    options.drawing_vector_antialias = true;
    PreviewScene scene(target, nullptr, {}, options);
    Surface surface(data.base.width(), data.base.height());
    for (int y = 0; y < surface.h; y += 256) {
        auto rows = std::min(256, surface.h - y);
        auto band = scene.render_layers({0, y, surface.w, rows});
        std::vector<std::uint8_t> rgba(std::size_t(surface.w) * rows * 4);
        display_rgba(band.pixels(), rgba, scene.background());
        auto* dest = surface.pixel(0, y);
        for (std::size_t i = 0; i < rgba.size(); i += 4)
            for (int c = 0; c < 3; ++c)
                *dest++ = std::uint8_t(255 - ((255u - rgba[i + c]) * rgba[i + 3] + 127) / 255);
    }
    if (s.frames)
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            const auto& owner = data.layers[i];
            if (owner.family != 0x40001000 || owner.opaque || !owner.common.flags[1])
                continue;
            for (std::size_t j = 0; j < owner.planes.size(); ++j) {
                auto& p = owner.planes[j];
                if (!p.common.flags[1] || p.opaque || (p.family != 0x40001008 && p.family != 0x40002008))
                    continue;
                const auto frame = frame_print_geometry(data, {i, j});
                auto line = [&](FramePoint a, FramePoint b) { surface.rule(a.x, a.y, b.x, b.y); };
                auto stroke = [&](const auto& pts) {
                    for (std::size_t k = 0; k < pts.size(); ++k)
                        line(pts[k], pts[(k + 1) % pts.size()]);
                };
                stroke(frame.outline);
                stroke(frame.safe_area);
                for (auto& pair : frame.marks)
                    line(pair.front(), pair.back());
            }
        }
    book.pages.push_back(surface.compress(book, s, data.base.dpi, s.fit));
    return book;
}
Book sheet(const ScoreData& data,
           ScoreBank bank,
           NativePreferenceEncoding enc,
           const Settings& s,
           const std::string& title,
           const CueLegend& legend) {
    auto book = make_book(s);
    auto& tracks = layers(data, bank);
    if (!s.rows || !s.tracks || tracks.empty() || data.general.frame_count <= 0)
        throw std::invalid_argument("print.dimensions");
    auto total = std::size_t(data.general.frame_count);
    auto height = int(std::round((book.height - 2 * pt * s.margin_mm) * 2));
    auto width = int(std::round((book.width - 2 * pt * s.margin_mm) * 2));
    auto row_count = std::min<std::size_t>(total, s.rows),
         col_count = std::min<std::size_t>(tracks.size(), s.tracks);
    const bool voices = std::ranges::any_of(data.voice, [](auto& v) { return !v.empty() && v.front() != 0; });
    const bool audio = std::ranges::any_of(legend.media, [](const MediaClip& clip) { return clip.info.audio; });
    const auto objects = decode_score_objects(data.objects);
    const bool camera = !objects.motion.empty();
    const std::size_t columns = 1 + col_count + std::size_t(voices) + std::size_t(camera) + std::size_t(audio);
    if (height <= 60 || (height - 60) / (row_count + 1) < 3 || width <= 0 || width / columns < 3)
        throw std::invalid_argument("print.dimensions");
    auto x = [&](std::size_t i) { return int(i * (width - 1) / columns); };
    auto y = [&](std::size_t i) { return int(60 + i * (height - 61) / (row_count + 1)); };
    auto cell = [&](Surface& surface, const std::string& text, std::size_t col, std::size_t row) {
        surface.label(text, x(col), y(row), x(col + 1) - x(col), y(row + 1) - y(row), 22);
    };
    auto n_pages = ((tracks.size() + col_count - 1) / col_count) * ((total + row_count - 1) / row_count);
    for (std::size_t first = 0; first < total; first += row_count)
        for (std::size_t col = 0; col < tracks.size(); col += col_count) {
            Surface surface(width, height);
            auto rows = std::min(total - first, row_count), cols = std::min(tracks.size() - col, col_count);
            auto heading = title;
            if (!data.direction.empty())
                heading += "   " + decode_native_preference_text(data.direction, enc);
            surface.label(heading + "    " + std::to_string(data.general.fps) + " fps    " +
                              std::to_string(first + 1) + " – " + std::to_string(first + rows) + "     " +
                              std::to_string(book.pages.size() + 1) + " / " + std::to_string(n_pages),
                          0,
                          0,
                          width,
                          54,
                          26);
            for (std::size_t i = 0; i <= columns; ++i)
                surface.rule(x(i), y(0), x(i), y(rows + 1), 0x77828d);
            for (std::size_t j = 0; j <= rows + 1; ++j) {
                auto strong =
                    !j || j == 1 || j == rows + 1 || (data.general.fps && (first + j - 1) % data.general.fps == 0);
                surface.rule(0, y(j), x(columns), y(j), strong ? 0x162538 : 0xc6cbd1);
            }
            cell(surface, "#", 0, 0);
            for (std::size_t f = 0; f < rows; ++f)
                cell(surface, std::to_string(first + f + 1), 0, f + 1);
            for (std::size_t t = 0; t < cols; ++t) {
                auto& track = tracks[col + t];
                cell(surface, decode_native_preference_text(track.name, enc), t + 1, 0);
                for (std::size_t f = 0; f < rows; ++f)
                    cell(surface, marker(track.cells.at(first + f), enc), t + 1, f + 1);
            }
            auto extra = col_count + 1;
            if (voices) {
                cell(surface, legend.dialogue, extra, 0);
                for (std::size_t i = 0; i < rows; ++i) {
                    const auto& v = data.voice.at(first + i);
                    auto it = std::find(v.begin(), v.begin() + std::min<std::size_t>(6, v.size()), 0);
                    if (it != v.begin())
                        cell(surface, decode_native_preference_text({v.begin(), it}, enc), extra, i + 1);
                }
                ++extra;
            }
            if (camera) {
                cell(surface, legend.camera, extra, 0);
                std::vector<std::string> instructions(rows);
                for (auto& m : objects.motion) {
                    auto& c = m.common;
                    auto start = std::max<int>(int(first), std::min(c.frame0, c.frame1));
                    auto end = std::min<int>(int(first + rows) - 1, std::max(c.frame0, c.frame1));
                    if (end < start)
                        continue;
                    if ((c.field6 == 1 && bank != ScoreBank::Primary) ||
                        (c.field6 == 2 && bank != ScoreBank::Derived))
                        continue;
                    std::string name;
                    switch (m.kind()) {
                    case ScoreMotionKind::Text:
                        name = decode_native_preference_text(std::get<ScoreTextAttributes>(m.attributes).text, enc);
                        break;
                    case ScoreMotionKind::Arrow:
                        name = legend.kinds[1];
                        break;
                    case ScoreMotionKind::FadeIn:
                        name = legend.kinds[2];
                        break;
                    case ScoreMotionKind::FadeOut:
                        name = legend.kinds[3];
                        break;
                    case ScoreMotionKind::Overlap:
                        name = legend.kinds[4];
                        break;
                    }
                    auto& caption = instructions[start - first];
                    if (!caption.empty())
                        caption += " / ";
                    caption += name;
                    if (end > start) {
                        int lhs = x(extra) + 4, lo = y(start - first + 2), hi = y(end - first + 2) - 2;
                        surface.rule(lhs, lo, lhs, hi, 0x293846);
                        surface.rule(lhs, hi, lhs + 4, hi, 0x293846);
                    }
                }
                for (std::size_t i = 0; i < rows; ++i)
                    cell(surface, instructions[i], extra, i + 1);
                ++extra;
            }
            if (audio) {
                cell(surface, legend.audio, extra, 0);
                for (std::size_t i = 0; i < rows; ++i) {
                    std::string name;
                    for (auto& clip : legend.media) {
                        if (!clip.position(first + i, data.general.fps, true))
                            continue;
                        if (!name.empty())
                            name += " / ";
                        name += (!i || !clip.position(first + i - 1, data.general.fps, true)) ? clip.name : "│";
                    }
                    cell(surface, name, extra, i + 1);
                }
            }
            book.pages.push_back(surface.compress(book, s, 144, true));
        }
    return book;
}
Bytes Book::pdf() const {
    if (pages.empty())
        throw std::invalid_argument("print.dimensions");
    std::ostringstream out(std::ios::binary | std::ios::out);
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(5);
    out << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::streamoff> offsets;
    auto obj = [&] {
        offsets.push_back(out.tellp());
        out << offsets.size() << " 0 obj\n";
    };
    obj();
    out << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
    obj();
    out << "<< /Type /Pages /Count " << pages.size() << " /Kids [";
    for (std::size_t i = 0; i < pages.size(); ++i)
        out << 3 + 3 * i << " 0 R ";
    out << "] >>\nendobj\n";
    for (const auto& page : pages) {
        obj();
        auto id = offsets.size();
        out << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << width << " " << height
            << "] /Resources << /XObject << /Im " << id + 1 << " 0 R >> >> /Contents " << id + 2
            << " 0 R >>\nendobj\n";
        obj();
        out << "<< /Type /XObject /Subtype /Image /Width " << page.width << " /Height " << page.height
            << " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length " << page.deflated.size()
            << " >>\nstream\n";
        out.write(reinterpret_cast<const char*>(page.deflated.data()), page.deflated.size());
        out << "\nendstream\nendobj\n";
        obj();
        std::ostringstream body;
        body.imbue(std::locale::classic());
        body << std::fixed << std::setprecision(5) << "q " << page.w << " 0 0 " << page.h << " " << page.x << " "
             << height - page.y - page.h << " cm /Im Do Q\n";
        auto value = body.str();
        out << "<< /Length " << value.size() << " >>\nstream\n" << value << "endstream\nendobj\n";
    }
    auto xref = out.tellp();
    out << "xref\n0 " << offsets.size() + 1 << "\n0000000000 65535 f \n";
    for (auto at : offsets) {
        if (at < 0 || std::uint64_t(at) > 9999999999ull)
            throw std::length_error("print.dimensions");
        out << std::setw(10) << std::setfill('0') << at << " 00000 n \n";
    }
    out << "trailer\n<< /Size " << offsets.size() + 1 << " /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    if (!out)
        throw std::runtime_error("print.compression");
    auto data = std::move(out).str();
    return {data.begin(), data.end()};
}
} // namespace retas::studio::print
