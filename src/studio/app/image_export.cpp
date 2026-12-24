#include "image_export.hpp"
#include "display.hpp"
#include "../render/lettering.hpp"
#include "../media/bake.hpp"
#include "../../canvas/layer_composite.hpp"
#include "../../canvas/effect_render.hpp"
#include "../../canvas/parallel.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../../document/layer_groups.hpp"
#include "retas/batch_image_codec.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <stdexcept>
namespace retas::studio::still {
namespace {
void valid(bool ok) {
    if (!ok)
        throw std::invalid_argument("export.dimensions");
}
Rect area(const Source& s, const Options& o) {
    auto& b = s.drawing.base;
    Rect box{0, 0, b.width(), b.height()};
    if (o.area == Region::Selection) {
        if (!s.selection.active())
            throw std::invalid_argument("export.noSelection");
        box = s.selection.document_bounds();
    } else if (o.area >= Region::Base) {
        if (!s.paper || !s.paper->valid() || (o.area == Region::Action && !s.paper->action))
            throw std::invalid_argument("export.noFrame");
        const auto r = o.area == Region::Base      ? s.paper->base_box()
                       : o.area == Region::Drawing ? s.paper->drawing_box()
                                                   : s.paper->action_box();
        box = {int(std::round(r.x)), int(std::round(r.y)), int(std::round(r.width)), int(std::round(r.height))};
    }
    const int right = int(std::clamp<std::int64_t>(std::int64_t(box.x) + box.width, 0, b.width()));
    const int bottom = int(std::clamp<std::int64_t>(std::int64_t(box.y) + box.height, 0, b.height()));
    box.x = std::max(0, box.x);
    box.y = std::max(0, box.y);
    box.width = right - box.x;
    box.height = bottom - box.y;
    valid(box.width > 0 && box.height > 0);
    return box;
}
Rect tighten(const PreviewImage& image) {
    auto b = image.bounds();
    int min_x = b.width, max_x = -1, min_y = b.height, max_y = -1;
    for (int j = 0; j < b.height; ++j) {
        auto* p = image.pixels().data() + std::size_t(j) * b.width;
        for (int i = 0; i < b.width; ++i)
            if (p[i].a) {
                min_x = std::min(i, min_x);
                max_x = std::max(i, max_x);
                min_y = std::min(j, min_y);
                max_y = j;
            }
    }
    if (max_x < min_x)
        throw std::invalid_argument("export.empty");
    return {b.x + min_x, b.y + min_y, max_x - min_x + 1, max_y - min_y + 1};
}
}  // namespace
std::string_view suffix(Format f) {
    static constexpr std::string_view suffixes[]{".png", ".jpg", ".tiff", ".tga", ".bmp", ".webp", ".sgi", ".pic"};
    valid(unsigned(f) < std::size(suffixes));
    return suffixes[unsigned(f)];
}
Source Source::capture(const Project& project) {
    if (!project.active_id() || project.blank())
        throw std::invalid_argument("export.empty");
    auto& doc = *project.active().document;
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        throw std::logic_error("session.finish_tool");
    return {doc.data, doc.region_selection, project.animation_paper(), project.metadata().color(), project.encoding()};
}
Result process(const Source& source, const Options& o, std::stop_token stop) {
    auto data = source.drawing.encoded_reference ? source.drawing.materialize_reference(stop) : source.drawing;
    if (data.unrestored_external_content)
        throw std::invalid_argument("finish.unrestored");
    if (o.area == Region::Active) {
        valid(data.current_layer >= 0 && std::size_t(data.current_layer) < data.layers.size());
        auto layer = std::move(data.layers[data.current_layer]);
        layer.appearance.group = 0;
        layer.appearance.group_visible = true;
        layer.appearance.group_opacity = 100;
        layer.appearance.group_blend = LayerAppearance::pass_through;
        layer.appearance.clipped = false;
        layer.common.flags[1] = 1;
        data.groups.clear();
        data.layers.clear();
        data.layers.push_back(std::move(layer));
        data.current_layer = 0;
    }
    for (auto& l : data.layers) {
        if ((l.appearance.draft && !o.draft) ||
            (!o.lettering && (l.family == lettering::normal || l.family == lettering::indication)) ||
            (!o.frame && l.family == 0x40001000) || (!o.shadow && l.family == 0x10040000))
            l.common.flags[1] = 0;
    }
    if (o.binary && o.format == Format::Tga) {
        finish::Style style;
        style.vectors = finish::VectorMode::Binary;
        style.binary_raster = true;
        style.vector_level = o.vector_level;
        style.raster_level = o.raster_level;
        style.join = o.join;
        style.include[std::size_t(RasterExportCategory::Draft)] = o.draft;
        style.include[std::size_t(RasterExportCategory::Text)] = o.lettering;
        data = finish::prepare(media::bake_export(std::move(data), media::DeliveryKind::Drawing, source.code, stop),
                               style, true, source.code, stop);
    } else
        lettering::prepare(data, source.code);
    auto region = area(source, o);
    valid(std::uint64_t(region.width) * region.height <= 128 * 1024 * 1024);
    PreviewOptions view;
    view.drawing_plane_inks = true;
    view.drawing_vector_antialias = !o.binary || o.format != Format::Tga;
    view.edit_stop = view.reference_stop = stop;
    PreviewScene scene(data, nullptr, {}, view);
    auto image = scene.render_layers(region);
    auto b = o.area == Region::Content ? tighten(image) : region;
    for (auto n : o.crop)
        valid(n >= 0 && n <= 131072);
    b.x += o.crop[0];
    b.y += o.crop[1];
    b.width -= o.crop[0] + o.crop[2];
    b.height -= o.crop[1] + o.crop[3];
    valid(b.width > 0 && b.height > 0 && o.scale > 0 && o.scale <= 6400 && std::isfinite(o.scale) && o.width >= 0 &&
          o.height >= 0 && o.width <= 65535 && o.height <= 65535 && std::isfinite(o.dpi) && o.dpi >= 0 &&
          o.dpi <= 65535);
    int w = o.width, h = o.height;
    if (!w && !h) {
        w = int(std::lround(b.width * o.scale / 100));
        h = int(std::lround(b.height * o.scale / 100));
    } else if (!w || !h) {
        if (!w)
            w = int(std::clamp(std::round(double(h) * b.width / b.height), 1., 65536.));
        if (!h)
            h = int(std::clamp(std::round(double(w) * b.height / b.width), 1., 65536.));
    }
    valid(w > 0 && h > 0 && w <= 65535 && h <= 65535 && std::uint64_t(w) * h <= 128 * 1024 * 1024);
    Result out;
    out.width = w;
    out.height = h;
    out.dpi = o.dpi ? o.dpi : source.drawing.base.dpi;
    Bytes pixels(std::size_t(b.width) * b.height * 4);
    canvas::parallel_tiles(b.height, pixels.size() >= 131072, stop, [&](auto y) {
        auto* src = image.pixels().data() + (std::size_t(y) + b.y - region.y) * region.width + (b.x - region.x);
        auto* dst = pixels.data() + y * b.width * 4;
        for (int x = 0; x < b.width; ++x, dst += 4) {
            auto v = src[x];
            if (o.area == Region::Selection && !source.selection.contains_document(b.x + x, b.y + int(y)))
                v = PreviewPixel{};
            if (v.a != 255) {
                if (!v.a)
                    continue;
                auto q = canvas::straight_color(v);
                dst[0] = q.r >> 8;
                dst[1] = q.g >> 8;
                dst[2] = q.b >> 8;
            } else {
                dst[0] = v.r;
                dst[1] = v.g;
                dst[2] = v.b;
            }
            dst[3] = v.a;
        }
    });
    out.rgba = w == b.width && h == b.height ? std::move(pixels)
                                             : media::resize_rgba(pixels, b.width, b.height, w, h, o.sampler, stop);
    if (o.profile > 0) {
        valid(o.profile <= 5);
        ICC target = o.profile == 1 ? ICC{} : stock_profile(StockProfile(o.profile - 1));
        auto source_color = source.profile;
        source_color.proof.clear();
        source_color.preview = false;
        if (source_color.working != target) {
            DisplayColors converter;
            converter.reset(source_color, target);
            if (!converter.managed() && (!source_color.working.empty() || !target.empty()))
                throw std::invalid_argument("export.profileUnsupported");
            auto converted = converter.convert(out.rgba);
            out.rgba.assign(converted.begin(), converted.end());
        }
        out.profile = o.profile == 1 && o.embed ? stock_profile(StockProfile::SRGB) : std::move(target);
    } else
        out.profile = source.profile.working;
    if (!o.embed)
        out.profile.clear();
    const bool white = !o.alpha || o.format == Format::Jpeg || o.format == Format::Pic;
    if (o.color != Color::RGB || white)
        canvas::parallel_tiles(h, std::size_t(w) * h >= 65536, stop, [&](std::size_t y) {
            auto* p = out.rgba.data() + std::size_t(w) * y * 4;
            for (int x = 0; x < w; ++x, p += 4) {
                if (white) {
                    for (int j = 0; j < 3; ++j)
                        p[j] = 255 - ((255 - p[j]) * p[3] + 127) / 255;
                    p[3] = 255;
                }
                if (o.color != Color::RGB) {
                    auto v = (54 * p[0] + 183 * p[1] + 19 * p[2] + 128) / 256;
                    if (o.color == Color::Mono)
                        v = v < int(o.threshold) ? 0 : 255;
                    p[0] = p[1] = p[2] = std::uint8_t(v);
                }
            }
        });
    return out;
}
void write(const std::filesystem::path& file, const Source& input, const Options& options, std::stop_token stop) {
    auto output = process(input, options, stop);
    auto bytes = encode(output, options, stop);
    storage_detail::write_new_checked(file, bytes, [&] {
        if (stop.stop_requested())
            throw std::runtime_error("finish.cancelled");
    });
}
}  // namespace retas::studio::still
