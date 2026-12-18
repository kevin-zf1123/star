#include "retas/capacity.hpp"
#include "print_workflow.hpp"
#include "retas/frame_move.hpp"
#include "../preference_settings.hpp"
#include <algorithm>
#include <cmath>

namespace paintman {
namespace {
QRgb behind(QRgb old,QRgb source){
    if(!qAlpha(old))old=qRgba(255,255,255,0);
    const unsigned a=qAlpha(source),remaining=255-qAlpha(old),weight=((a+1)*remaining)>>8;
    const auto channel=[&](unsigned d,unsigned s){return std::max(0,int(d)-int(((255-s)*weight)>>8));};
    return qRgba(channel(qRed(old),qRed(source)),channel(qGreen(old),qGreen(source)),channel(qBlue(old),qBlue(source)),255-(((255-a)*remaining)>>8));
}
}
void draw_print_frames(QImage& image,const retas::DocumentData& data,QSize document_size){
    PreferenceSettings settings;const auto standard=settings.value("PrefInfo/StandardFrameColor",qulonglong{0xffff646464646464ull}).toULongLong(),camera=settings.value("PrefInfo/CameraFrameColor",qulonglong{0xffff919126262a2aull}).toULongLong();
    std::uint64_t work{};
    const auto map=[&](retas::FramePoint p){const auto x=std::trunc(double(p.x)*image.width()/document_size.width()),y=std::trunc(double(p.y)*image.height()/document_size.height());if(!std::isfinite(x)||!std::isfinite(y)||x<INT32_MIN||x>INT32_MAX||y<INT32_MIN||y>INT32_MAX)throw std::invalid_argument("打印相机框坐标溢出。");return QPoint(int(x),int(y));};
    const auto line=[&](retas::FramePoint first,retas::FramePoint last,QRgb color,bool back){
        auto a=map(first),b=map(last);const auto dx=std::abs(std::int64_t(b.x())-a.x()),dy=std::abs(std::int64_t(b.y())-a.y());const auto major=std::max(dx,dy),minor=std::min(dx,dy);if(std::uint64_t(major)+2>retas::capacity::counter-work)throw std::length_error("打印相机框超出处理范围。");work+=major+2;
        auto error=2*minor-major;const int sx=a.x()<b.x()?1:-1,sy=a.y()<b.y()?1:-1;
        for(std::int64_t i=0;i<=std::max<std::int64_t>(1,major);++i){
            if(image.rect().contains(a)){auto* row=reinterpret_cast<QRgb*>(image.scanLine(a.y()));row[a.x()]=back?behind(row[a.x()],color):color;}
            if(!major)continue;
            if(error>=0){if(dx>=dy)a.ry()+=sy;else a.rx()+=sx;error+=2*(minor-major);}else error+=2*minor;
            if(dx>=dy)a.rx()+=sx;else a.ry()+=sy;
        }
    };
    for(std::size_t l=0;l<data.layers.size();++l){const auto& layer=data.layers[l];if(layer.family!=0x40001000||!layer.common.flags[1])continue;if(layer.opaque)throw std::invalid_argument("无法打印未解码的相机框。");
        for(std::size_t p=0;p<layer.planes.size();++p){const auto& plane=layer.planes[p];if(!plane.common.flags[1]||!(plane.family&0xf000))continue;
            const auto geometry=retas::frame_print_geometry(data,{l,p});const auto value=plane.family==0x40001008?standard:camera;const auto rgb=qRgb((value>>8)&255,(value>>24)&255,(value>>40)&255),faint=(rgb&0xffffffu)|0x40000000u;
            for(int i=0;i<4;++i)line(geometry.outline[i],geometry.outline[(i+1)%4],rgb,false);
            for(int i=0;i<40;++i)line(geometry.safe_area[i],geometry.safe_area[(i+1)%40],faint,true);
            for(const auto& mark:geometry.marks)line(mark[0],mark[1],faint,true);
        }
    }
}
}
