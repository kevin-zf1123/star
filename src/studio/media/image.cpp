#include "image.hpp"
#include "clip.hpp"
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
} // namespace
const TimedImage* ImageTrack::at(unsigned frame) const {
    auto pos=std::ranges::upper_bound(holds,frame,{},&TimedImage::first);
    return pos==holds.begin()?nullptr:&*std::prev(pos);
}
LayerCatalog layer_catalog(const fs::path& path) {
    auto type=ascii_lower(utf8(path.extension()));
    if(type==".clip")return clip_catalog(path);
    LayerCatalog catalog;
    if(type!=".psd" && type!=".psb")return catalog;
    auto layers=psd_layers(read_file(path));
    unsigned level=0;
    for(std::size_t i=layers.size();i-->0;) {
        auto& item=layers[i];
        if(item.section==3) {
            if(level)--level;
            continue;
        }
        if(item.unicode_name.empty()) {
            for(auto page:{65001u,932u,936u,1252u}) {
                try {
                    item.unicode_name=decode_native_preference_text(item.name,NativePreferenceEncoding{page});
                    break;
                } catch(const std::invalid_argument&) {} catch(const std::runtime_error&) {}
            }
        }
        auto folder=item.section==1 || item.section==2;
        if(item.unicode_name.empty())item.unicode_name="#"+std::to_string(i+1);
        catalog.items.push_back({std::int64_t(i+1),std::move(item.unicode_name),level,item.visible,folder});
        if(folder)++level;
    }
    return catalog;
}
spiderui::Picture reference_layer(const fs::path& path,std::int64_t id) {
    auto type=ascii_lower(utf8(path.extension()));
    if(type==".clip")return clip_layer(path,id);
    check((type==".psd" || type==".psb") && id>0);
    auto bytes=read_file(path);
    auto table=psd_layers(bytes);
    check(std::uint64_t(id)<=table.size());
    std::size_t k=std::size_t(id-1);
    if(!table[k].section)return pixels(decode_psd(bytes,int(k)));
    check(table[k].section==1 || table[k].section==2);
    std::vector<std::size_t> children;
    std::vector<bool> shown{true};
    while(k>0){
        const auto& layer=table[--k];
        if(layer.section==3){
            shown.pop_back();
            if(shown.empty())break;
        } else if(layer.section)shown.push_back(shown.back() && layer.visible && layer.opacity);
        else if (shown.back() && layer.visible && layer.opacity && layer.width && layer.height)children.push_back(k);
    }
    check(!children.empty());
    std::reverse(children.begin(),children.end());
    auto result=decode_psd(bytes,int(children.front()));
    for(std::size_t i=1;i<children.size();++i) {
        const auto& bounds=table[children[i]];
        auto data=decode_psd(bytes,int(children[i]));
        const auto last=std::min<std::int64_t>(result.width,std::int64_t(bounds.x)+bounds.width);
        const auto bottom=std::min<std::int64_t>(result.height,std::int64_t(bounds.y)+bounds.height);
        for(int y=std::max(0,bounds.y);y<bottom;++y)
            for(int x=std::max(0,bounds.x);x<last;++x)
                if(auto src=data.pixel(x,y);src.a)result.blend_pixel(x,y,src);
    }
    return pixels(result);
}
ReferenceImage decode_image(const fs::path& file) {
    if (!file.is_absolute() || !fs::is_regular_file(file))
        throw std::runtime_error("reference.missing");
    auto ext = ascii_lower(utf8(file.extension()));
    check(image_extension(file));
    if (ext == ".cel" || ext == ".dga") {
        auto source = decode_cel(read_file(file));
        auto side = brush::ink_path(file);
        if (fs::is_regular_file(fs::symlink_status(side))) {
            if (!brush::attach_ink(source, read_file(side)))
                throw std::runtime_error("brush.stale");
        }
        lettering::prepare(source,{65001});
        return {drawing(source)};
    }
#ifdef STAR_USE_OPENEXR
    if (ext == ".exr")
        return {exr_image(file)};
#endif
    const bool clip = ext == ".clip";
    if (!clip)
        if (auto img = system_image(file))
            return {std::move(img)};
    Bytes bytes;
    if (clip) {
        auto result = read_clip_image(file);
        if (result.native)
            return {std::move(result.native), false};
        bytes = std::move(result.preview);
    } else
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
DocumentData reference_document(const fs::path& path) {
    return reference_pixels(*decode_image(path).picture);
}
DocumentData reference_pixels(const spiderui::Image& image) {
    check(image.width && image.height && image.width<=INT_MAX && image.height<=INT_MAX &&
          std::uint64_t(image.width)*image.height*4==image.rgba.size());
    auto data=make_document(int(image.width),int(image.height));
    auto& plane=*data.active_plane();
    for(unsigned y=0;y<image.height;++y) {
        auto* row=image.rgba.data()+std::size_t(y)*image.width*4;
        for(unsigned x=0;x<image.width;++x,row+=4)
            plane.raster->set_pixel(int(x),int(y),Pixel::rgba8(row[0],row[1],row[2],row[3]));
    }
    plane.pixels_changed=true;
    return data;
}
ReferenceImage thumbnail(const fs::path& file, unsigned edge) {
    check(edge > 0);
#ifdef __APPLE__
    const auto type = ascii_lower(utf8(file.extension()));
    if (type != ".clip" && type != ".cel" && type != ".dga")
        if (auto image = system_thumbnail(file, edge))
            return {std::move(image)};
#endif
    auto result = decode_image(file);
    auto& original = *result.picture;
    const unsigned extent = std::max(original.width, original.height);
    if (extent <= edge)
        return result;
    auto image =
        std::make_shared<spiderui::Image>(std::max(1u, unsigned(std::uint64_t(original.width) * edge / extent)),
                                          std::max(1u, unsigned(std::uint64_t(original.height) * edge / extent)));
    image->color_space = original.color_space;
    for (unsigned y = 0; y < image->height; ++y) {
        const auto src_y = (std::uint64_t(y) * 2 + 1) * original.height / (2 * image->height);
        for (unsigned x = 0; x < image->width; ++x) {
            const auto src_x = (std::uint64_t(x) * 2 + 1) * original.width / (2 * image->width);
            std::copy_n(original.rgba.data() + 4 * (src_y * original.width + src_x),
                        4,
                        image->rgba.data() + 4 * (std::size_t(y) * image->width + x));
        }
    }
    result.picture = std::move(image);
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
} // namespace retas::studio::media
