#include "retas/capacity.hpp"
#include "text_render.hpp"

#include "retas/legacy_text.hpp"
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <cmath>
namespace paintman {
namespace {
QString text(const retas::Bytes& bytes){return QString::fromStdString(retas::decode_cp936(bytes)).replace("\r\n","\n").replace('\r','\n');}
QFont font(const retas::TextParameters& p,double dpi){
    if(p.font_size<1||p.font_size>4096||!std::isfinite(dpi)||dpi<=0||dpi>9600)throw std::invalid_argument("文字字号或分辨率超出支持范围。");
    if(p.font_size*int(dpi)/72.0>8192)throw std::length_error("文字像素字号超过8192限制。");
    QFont f(text(p.font_name));f.setPixelSize(std::max(1,int(std::round(p.font_size*int(dpi)/72.0))));f.setStyleStrategy(QFont::NoAntialias);return f;
}
QColor color(std::uint32_t c){return QColor(c&255,(c>>8)&255,(c>>16)&255);}
}
TextLayout text_layout(const retas::Plane& plane){
    const auto p=retas::decode_text_parameters(plane.specific);const QFontMetricsF fm(font(p,plane.common.resolution));
    const QPointF a(p.text_anchor[0],p.text_anchor[1]),b(p.line_anchor[0],p.line_anchor[1]);
    auto bounds=fm.boundingRect(QRectF(0,0,100000,100000),Qt::AlignLeft|Qt::AlignTop,text(p.text));bounds.moveTopLeft(a);
    return {bounds,a,b};
}
retas::Raster render_text_plane(const retas::Plane& plane){
    const auto& c=plane.common;
    if(c.width<=0||c.height<=0||c.width>retas::capacity::extent||c.height>retas::capacity::extent||((std::uint64_t(c.width)+255)/256)*((std::uint64_t(c.height)+255)/256)*65536>retas::capacity::pixels)throw std::length_error("文字缓存尺寸超出可表示范围。");
    const auto p=retas::decode_text_parameters(plane.specific);const auto f=font(p,c.resolution);
    QImage image(c.width,c.height,QImage::Format_ARGB32);if(image.isNull())throw std::bad_alloc();image.fill(Qt::transparent);
    QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing,false);painter.setFont(f);
    if(p.line_enabled){painter.setPen(color(p.line_color));painter.drawLine(QPointF(p.text_anchor[0],p.text_anchor[1]),QPointF(p.line_anchor[0],p.line_anchor[1]));}
    painter.setPen(color(p.text_color));painter.drawText(QRectF(p.text_anchor[0],p.text_anchor[1],100000,100000),Qt::AlignLeft|Qt::AlignTop,text(p.text));painter.end();
    retas::Raster result(image.width(),image.height(),32,c.resolution);
    for(int y=0;y<image.height();++y){const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=0;x<image.width();++x)if(qAlpha(row[x]))result.set_pixel(x,y,retas::Pixel::rgba8(qRed(row[x]),qGreen(row[x]),qBlue(row[x]),qAlpha(row[x])));}
    return result;
}
void cache_text_raster(retas::Plane& p,QSize fallback,double target_dpi){
    auto resolved=p;const double dpi=target_dpi>0?target_dpi:p.common.resolution;
    if(!std::isfinite(p.common.resolution)||p.common.resolution<=0||!std::isfinite(dpi)||dpi<=0)throw std::invalid_argument("文字分辨率无效。");
    const double scale=dpi/p.common.resolution;
    const auto dimension=[&](int raw,int fallback_value){const double value=raw>0?std::trunc(raw*scale):fallback_value;if(!std::isfinite(value)||value<1||value>retas::capacity::extent)throw std::length_error("文字缓存尺寸无效。");return int(value);};
    resolved.common.width=dimension(p.common.width,fallback.width());resolved.common.height=dimension(p.common.height,fallback.height());resolved.common.resolution=dpi;
    if(scale!=1){auto parameters=retas::decode_text_parameters(p.specific);for(auto* point:{&parameters.text_anchor,&parameters.line_anchor})for(auto& value:*point){const double mapped=std::trunc(value*scale);if(!std::isfinite(mapped)||mapped<INT32_MIN||mapped>INT32_MAX)throw std::length_error("文字锚点超出支持范围。");value=int(mapped);}resolved.specific=retas::encode_text_parameters(parameters);}
    p.runtime_text_cache=std::make_shared<const retas::TextRasterCache>(retas::TextRasterCache{p.specific,p.common.width,p.common.height,p.common.resolution,render_text_plane(resolved)});
}
std::uint64_t text_cache_pixel_count(const retas::DocumentData& data){
    // Admit the entire requested population before any font work or allocation.
    std::uint64_t pixels{};
    for(const auto& l:data.layers)for(const auto& p:l.planes)if(!l.opaque&&!p.opaque&&p.family==0x40000004){
        const auto width=p.common.width>0?std::trunc(p.common.width*data.base.dpi/p.common.resolution):l.common.width>0?l.common.width:data.base.width();
        const auto height=p.common.height>0?std::trunc(p.common.height*data.base.dpi/p.common.resolution):l.common.height>0?l.common.height:data.base.height();
        if(!std::isfinite(width)||!std::isfinite(height)||width<1||height<1||width>retas::capacity::extent||height>retas::capacity::extent)throw std::length_error("文字缓存尺寸无效。");
        const auto count=((std::uint64_t(width)+255)/256)*((std::uint64_t(height)+255)/256)*65536;
        if(count>retas::capacity::pixels-pixels)throw std::length_error("文字缓存总像素数超出可表示范围。");pixels+=count;
    }
    return pixels;
}
void prepare_text_rasters(retas::DocumentData& data){
    (void)text_cache_pixel_count(data);
    for(auto& l:data.layers)for(auto& p:l.planes)if(!l.opaque&&!p.opaque&&p.family==0x40000004&&(!retas::text_raster_cache(p)||retas::text_raster_cache(p)->resolution!=data.base.dpi)){
        // A malformed retained helper remains available for common-property
        // editing and raw save. It must not acquire a fabricated glyph cache.
        try{(void)retas::decode_text_parameters(p.specific);}
        catch(const retas::FormatError&){p.runtime_text_cache.reset();continue;}
        cache_text_raster(p,{l.common.width>0?l.common.width:data.base.width(),l.common.height>0?l.common.height:data.base.height()},data.base.dpi);
    }
}
}
