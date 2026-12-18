#include "score_page_internal.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/numeric.hpp"
#include <cmath>
#include <bit>
#ifdef RETAS_HAS_QT_TEXT
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#endif

namespace retas::score_page_detail {
int font_height(int points,const ScorePageFont& f){
    if(points< -4096||points>4096||f.dpi<1||f.dpi>600||f.screen_dpi<96||f.screen_dpi>600)throw std::invalid_argument("Score font environment exceeds bounded profile");
    const auto scaled=legacy_rt_mul_div(points,f.dpi,72);if(!scaled)throw std::invalid_argument("Score font height overflow");
    int height=std::bit_cast<std::int16_t>(std::uint16_t(-*scaled));
    if(f.screen_dpi>96)height=(height<0?-1:1)*(std::abs(height)*96+f.screen_dpi/2)/f.screen_dpi;
    return std::bit_cast<std::int16_t>(std::uint16_t(height));
}
void validate_font(const ScorePageFont& selected){
    if(selected.family.empty()||selected.family.size()>1024||selected.family.find('\0')!=std::string::npos||selected.dpi<1||selected.dpi>600||selected.screen_dpi<96||selected.screen_dpi>600)throw std::invalid_argument("Invalid Score page font environment");
}
DocumentData rasterize(const Page& page,const ScorePageFont& selected,Budget& budget){
    budget.poll();validate_font(selected);
#ifndef RETAS_HAS_QT_TEXT
    (void)page;throw std::runtime_error("Score page rendering requires the optional Qt font backend");
#else
    const auto w=page.layout.width,h=page.layout.height;const auto pixels=std::uint64_t(w)*h;
    const auto tile_count=std::uint64_t((w+255)/256)*((h+255)/256);
    budget.allocate(pixels*4+tile_count*(256ull*256*4+128));budget.visit(pixels);
    const auto coordinate=[](double v){if(!std::isfinite(v)||std::abs(v)>1000000)throw std::invalid_argument("Score drawing coordinate exceeds bounded Qt profile");};
    // Admit the entire command stream before starting the font backend.
    for(const auto& c:page.commands){budget.visit(c.points.size()+1);for(const auto& p:c.points){coordinate(p.x);coordinate(p.y);}for(auto v:{c.rect.left,c.rect.top,c.rect.right,c.rect.bottom})coordinate(v);
        if(c.kind==Kind::Line||c.kind==Kind::Polyline){for(std::size_t i=1;i<c.points.size();++i)budget.visit(std::uint64_t(std::max(std::abs(c.points[i].x-c.points[i-1].x),std::abs(c.points[i].y-c.points[i-1].y))+2)*std::max(1,c.width));}
        else if(c.kind==Kind::Polygon){double l=w,t=h,r=0,b=0;for(const auto& p:c.points){l=std::min(l,p.x);t=std::min(t,p.y);r=std::max(r,p.x);b=std::max(b,p.y);}budget.visit(std::uint64_t(std::max(0.,std::min(double(w),r)-std::max(0.,l)))*std::uint64_t(std::max(0.,std::min(double(h),b)-std::max(0.,t))));}
        else if(c.kind!=Kind::Text){const auto rw=std::abs(c.rect.right-c.rect.left),rh=std::abs(c.rect.bottom-c.rect.top);budget.visit(c.fill?std::uint64_t(rw*rh):std::uint64_t(2*(rw+rh)+4));}
        if(c.kind==Kind::Text){const int raw=font_height(c.font_points,selected),px=raw?std::abs(raw):12;if(px>8192)throw std::length_error("Score font pixel size outside1..8192");budget.allocate(std::uint64_t(c.text.size())*px*px*4);budget.visit(std::uint64_t(c.text.size())*px);}}
    TextFontBackend session;QImage image(w,h,QImage::Format_RGB32);if(image.isNull())throw std::bad_alloc();image.fill(Qt::white);
    QPainter painter(&image);if(!painter.isActive())throw std::runtime_error("Cannot begin Score page drawing");painter.setRenderHint(QPainter::Antialiasing,false);painter.setRenderHint(QPainter::TextAntialiasing,false);
    const auto rect=[](Rect r){return QRectF(r.left,r.top,r.right-r.left,r.bottom-r.top);};
    for(const auto& c:page.commands){budget.poll();painter.save();if(c.clip)painter.setClipRect(rect(*c.clip));const QColor color(c.color&255,(c.color>>8)&255,(c.color>>16)&255);painter.setPen(QPen(color,c.width,Qt::SolidLine,Qt::FlatCap,Qt::MiterJoin));painter.setBrush(c.fill?QBrush(color):Qt::NoBrush);
        QPolygonF points;points.reserve(int(c.points.size()));for(const auto& p:c.points)points.append({p.x,p.y});
        switch(c.kind){
        case Kind::Line:if(points.size()==2){if(!c.raw_line){auto& end=points[1];const auto start=points[0];end.rx()+=(end.x()>start.x())-(end.x()<start.x());end.ry()+=(end.y()>start.y())-(end.y()<start.y());}QPainterPath path;path.moveTo(points[0]);path.lineTo(points[1]);painter.drawPath(path);}break;
        case Kind::Frame:if(c.fill)painter.fillRect(rect(c.rect),color);else painter.drawRect(rect(c.rect).adjusted(0,0,-1,-1));break;
        case Kind::Ellipse:painter.drawEllipse(rect(c.rect).adjusted(0,0,-1,-1));break;
        case Kind::Polygon:painter.drawPolygon(points,Qt::OddEvenFill);break;
        case Kind::Polyline:if(!points.isEmpty()){QPainterPath path;path.moveTo(points[0]);for(qsizetype i=1;i<points.size();++i)path.lineTo(points[i]);painter.drawPath(path);}break;
        case Kind::Text:{QFont font(QString::fromUtf8(selected.family));const int height=font_height(c.font_points,selected);font.setPixelSize(height?std::abs(height):12);font.setBold(c.bold);font.setStyleStrategy(QFont::NoAntialias);painter.setFont(font);
            auto box=rect(c.rect);if(!c.wrap)box.setHeight(QFontMetrics(font).height());painter.drawText(box,(c.wrap?Qt::TextWordWrap:Qt::TextSingleLine)|(c.alignment==0?Qt::AlignLeft:c.alignment==2?Qt::AlignRight:Qt::AlignHCenter)|Qt::AlignTop,c.wrap?QString::fromUtf8(c.text):QFontMetrics(font).elidedText(QString::fromUtf8(c.text),Qt::ElideRight,std::max(0,int(box.width()))));break;}
        }painter.restore();
    }
    painter.end();budget.poll();auto document=make_document(w,h,32,144);
    document.layers[0].common.name=Bytes{0xb9,0xe2,0xd5,0xa4,0xc6,0xd5,0xcd,0xa8,0xcd,0xbc,0xb2,0xe3};
    document.layers[0].planes[0].common.name=Bytes{0xb9,0xe2,0xd5,0xa4,0xc6,0xbd,0xc3,0xe6};
    for(auto* c:{&document.layers[0].common,&document.layers[0].planes[0].common}){c->flags={0,1,1,0,0};for(auto& p:c->position)p={0,-1,0};}
    document.base.lengths[2].value=w/2;document.base.lengths[3].value=h/2;
    auto& raster=*document.layers[0].planes[0].raster;
    //681120 copies BGR without alpha blending; logical samples become opaque.
    // Fresh edge padding remains native white/alpha0, independently of glyphs.
    for(int ty=0;ty<h;ty+=256)for(int tx=0;tx<w;tx+=256){budget.poll();auto tile=std::make_shared<Bytes>(256*256*4,255);for(std::size_t i=3;i<tile->size();i+=4)(*tile)[i]=0;
        for(int y=ty;y<std::min(h,ty+256);++y){budget.poll();const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=tx;x<std::min(w,tx+256);++x){const auto at=std::size_t((y-ty)*256+x-tx)*4;const auto p=row[x];(*tile)[at]=std::uint8_t(qBlue(p));(*tile)[at+1]=std::uint8_t(qGreen(p));(*tile)[at+2]=std::uint8_t(qRed(p));(*tile)[at+3]=255;}}
        raster.tiles.emplace(TileCoord{tx/256,ty/256},std::move(tile));
    }
    return document;
#endif
}
}
