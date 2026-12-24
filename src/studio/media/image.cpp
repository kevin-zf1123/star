#include "preview_image.hpp"
#include "image.hpp"
#include "clip.hpp"
#include "spider.hpp"
#include "psd_preview.hpp"
#include "psd_effects.hpp"
#include "../render/lettering.hpp"
#include "../project/labels.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/brush/archive.hpp"
#include "retas/studio/render.hpp"
#include "retas/batch_image_codec.hpp"
#include <algorithm>

namespace retas::studio::media {
namespace {
void check(bool v) {
    if (!v)
        throw std::runtime_error("reference.invalid");
}
spiderui::Picture pixels(const Raster& raster) {
    auto img = std::make_shared<spiderui::Image>(raster.width, raster.height);
    img->color_space = 1;
    auto* p = img->rgba.data();
    if (raster.depth == 32 && raster.color_order == 3) {
        for (int y = 0; y < raster.height; ++y)
            for (int x = 0; x < raster.width;) {
                const auto row = raster.read_row8(x, y);
                x += row.count;
                if (!row.r) {
                    p += 4 * row.count;
                    continue;
                }
                for (int i = 0; i < row.count; ++i) {
                    const auto off = i * row.stride;
                    *p++ = row.r[off];
                    *p++ = row.g[off];
                    *p++ = row.b[off];
                    *p++ = row.a[off];
                }
            }
        return img;
    }
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x) {
            auto c = raster.pixel(x, y);
            *p++ = c.r >> 8;
            *p++ = c.g >> 8;
            *p++ = c.b >> 8;
            *p++ = c.a >> 8;
        }
    return img;
}
spiderui::Picture drawing(const DocumentData& data) {
    PreviewScene scene(data);
    auto area = scene.page_bounds();
    auto img = std::make_shared<spiderui::Image>(area.width, area.height);
    img->color_space = 1;
    auto contents = scene.render_layers(area);
    display_rgba(contents.pixels(), img->rgba, scene.background());
    return img;
}
}  // namespace
LayerCatalog layer_catalog(const fs::path& path) {
    auto type = ascii_lower(utf8(path.extension()));
    if (type == ".clip")
        return clip_catalog(path);
    LayerCatalog catalog;
    if (type != ".psd" && type != ".psb")
        return catalog;
    auto layers = psd_layers(read_file(path));
    unsigned level = 0;
    for (std::size_t i = layers.size(); i-- > 0;) {
        auto& item = layers[i];
        if (item.section == 3) {
            if (level)
                --level;
            continue;
        }
        if (item.unicode_name.empty()) {
            for (auto page : {65001u, 932u, 936u, 1252u}) {
                try {
                    item.unicode_name = decode_native_preference_text(item.name, NativePreferenceEncoding{page});
                    break;
                } catch (const std::invalid_argument&) {
                } catch (const std::runtime_error&) {
                }
            }
        }
        auto folder = item.section == 1 || item.section == 2;
        if (item.unicode_name.empty())
            item.unicode_name = "#" + std::to_string(i + 1);
        catalog.items.push_back({std::int64_t(i + 1), std::move(item.unicode_name), level, item.visible, folder});
        if (folder)
            ++level;
    }
    return catalog;
}
spiderui::Picture reference_layer(const fs::path& path, std::int64_t id) {
    auto type = ascii_lower(utf8(path.extension()));
    if (type == ".clip")
        return clip_layer(path, id);
    check((type == ".psd" || type == ".psb") && id > 0);
    return pixels(psd_reference(read_file(path), std::size_t(id - 1)));
}
namespace {
ReferenceImage load_image(const fs::path& file, ClipView view) {
    if (!file.is_absolute() || !fs::is_regular_file(file))
        throw std::runtime_error("reference.missing");
    auto ext = ascii_lower(utf8(file.extension()));
    check(image_extension(file));
    if (ext == ".spider") {
        if (view == ClipView::Thumbnail)
            if (auto hint = read_spider_thumbnail(file)) {
                auto pic = std::make_shared<spiderui::Image>(hint->width, hint->height);
                pic->color_space = 1;
                std::copy(hint->rgba.begin(), hint->rgba.end(), pic->rgba.begin());
                return {std::move(pic)};
            }
        auto stored = read_spider(file);
        lettering::prepare(stored.drawing, stored.info.encoding);
        return {drawing(stored.drawing)};
    }
    if (ext == ".cel" || ext == ".dga") {
        auto source = decode_cel(read_file(file));
        auto side = brush::ink_path(file);
        if (fs::is_regular_file(fs::symlink_status(side))) {
            if (!brush::attach_ink(source, read_file(side)))
                throw std::runtime_error("brush.stale");
        }
        lettering::prepare(source, {65001});
        return {drawing(source)};
    }
#ifdef STAR_USE_OPENEXR
    if (ext == ".exr")
        return {exr_image(file)};
#endif
    const bool clip = ext == ".clip";
    Bytes bytes;
    if (ext == ".psd" || ext == ".psb") {
        bytes = read_file(file);
        try {
            if (!psd_fx::find(bytes).data.empty()) {
                bool simplified = false;
                return {drawing(psd_drawing(bytes, {65001}, simplified))};
            }
        } catch (const FormatError&) {
        }
    }
    if (!clip)
        if (auto img = system_image(file))
            return {std::move(img)};
    if (clip) {
        auto result = read_clip_image(file, view);
        if (result.native)
            return {std::move(result.native), false};
        bytes = std::move(result.preview);
    } else if (bytes.empty())
        bytes = read_file(file);
    if (ext == ".psd" || ext == ".psb")
        return {pixels(decode_psd(bytes))};
    if (ext == ".rla")
        return {pixels(decode_rla(bytes).raster)};
    auto codecs = default_batch_image_codecs();
    const auto kind = clip ? "png" : ext.substr(1);
    auto codec = codecs.find(kind);
    if (!codec || !codec->decode)
        throw std::runtime_error("reference.unsupported");
    auto result = codec->decode(kind, bytes, {}).data;
    if (result.layers.size() == 1 && result.layers[0].planes.size() == 1 && result.layers[0].planes[0].raster)
        return {pixels(*result.layers[0].planes[0].raster), clip};
    return {drawing(result), clip};
}
}  // namespace
ReferenceImage decode_image(const fs::path& file) {
    return load_image(file, ClipView::Stored);
}
ReferenceImage subview_image(const fs::path& file) {
    return load_image(file, ClipView::Subview);
}
DocumentData editable_document(const fs::path& file, NativePreferenceEncoding encoding, bool& simplified) {
    const auto ext = ascii_lower(utf8(file.extension()));
    if (ext == ".spider")
        return read_spider(file).drawing;
    if (ext == ".psd" || ext == ".psb") {
        try {
            return psd_drawing(read_file(file), encoding, simplified);
        } catch (const FormatError&) {
            // ImageIO/WIC may still understand a flattened CMYK or indexed image.
            simplified = true;
        }
    }
    auto data = reference_document(file);
    auto name = utf8(file.stem());
    if (!name.empty() && name.size() <= 255)
        try {
            data.layers.front().common.name = encode_native_preference_text(name, encoding);
        } catch (const std::exception&) {
        }
    return data;
}
DocumentData reference_document(const fs::path& path) {
    return reference_pixels(*decode_image(path).picture);
}
DocumentData reference_pixels(const spiderui::Image& image) {
    check(image.width && image.height && image.width <= INT_MAX && image.height <= INT_MAX &&
          std::uint64_t(image.width) * image.height * 4 == image.rgba.size());
    auto data = make_document(int(image.width), int(image.height));
    auto& plane = *data.active_plane();
    for (unsigned y = 0; y < image.height; ++y) {
        auto* row = image.rgba.data() + std::size_t(y) * image.width * 4;
        for (unsigned x = 0; x < image.width; ++x, row += 4)
            plane.raster->set_pixel(int(x), int(y), Pixel::rgba8(row[0], row[1], row[2], row[3]));
    }
    plane.pixels_changed = true;
    return data;
}
ReferenceImage thumbnail(const fs::path& file, unsigned edge) {
    check(edge > 0);
#ifdef __APPLE__
    const auto type = ascii_lower(utf8(file.extension()));
    if (type != ".spider" && type != ".clip" && type != ".cel" && type != ".dga")
        if (auto image = system_thumbnail(file, edge))
            return {std::move(image)};
#endif
    auto result = load_image(file, ClipView::Thumbnail);
    result.picture = fit_image(result.picture, edge);
    return result;
}
#ifndef __APPLE__
Bytes bookmark(const fs::path&) {
    return {};
}
Access resolve(const fs::path& file, const Bytes&) {
    return {file, {}};
}
#endif
}  // namespace retas::studio::media
