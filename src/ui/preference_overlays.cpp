#include "canvas/canvas.hpp"
#include "preference_settings.hpp"
#include "retas/frame_move.hpp"
#include "retas/numeric.hpp"
#include <QPainter>
#include <numbers>
#include <cmath>
namespace paintman {
void Canvas::paint_preference_frames(QPainter& painter){
    PreferenceSettings settings;const auto color=[&](const char* key,std::uint64_t fallback,int alpha=255){const auto value=settings.value("PrefInfo/"+QString(key),qulonglong(fallback)).toULongLong();return QColor((value>>8)&255,(value>>24)&255,(value>>40)&255,alpha);};
    const auto polygon=[&](const auto& points,QColor color){QPolygonF polygon;for(const auto point:points)polygon<<QPointF(point.x,point.y);QPen pen(color);pen.setCosmetic(true);painter.setPen(pen);painter.drawPolygon(polygon);};
    painter.save();painter.setBrush(Qt::NoBrush);painter.setClipping(false);painter.setClipRect(drawable_rect());painter.setWorldTransform(document_to_viewport());
    QPen outline(color("DrawFrameColor",0xffffffff0000ffffull));outline.setCosmetic(true);painter.setPen(outline);painter.drawRect(QRectF(0,0,document->data.base.width(),document->data.base.height()));
    for(std::size_t l=0;l<document->data.layers.size();++l){const auto& layer=document->data.layers[l];if(layer.family!=0x40001000||!layer.common.flags[1])continue;
        for(std::size_t p=0;p<layer.planes.size();++p){const auto& plane=layer.planes[p];if(!plane.common.flags[1]||(plane.family!=0x40001008&&plane.family!=0x40002008))continue;
            try{const auto target=retas::FrameTarget{l,p};const auto geometry=retas::frame_print_geometry(document->data,target);const bool origin=plane.family==0x40001008;const auto ink=origin?color("StandardFrameColor",0xffff646464646464ull):color("CameraFrameColor",0xffff919126262a2aull);polygon(geometry.outline,ink);auto faint=ink;faint.setAlpha(64);polygon(geometry.safe_area,faint);QPen pen(faint);pen.setCosmetic(true);painter.setPen(pen);for(const auto& mark:geometry.marks)painter.drawLine(QPoint(mark[0].x,mark[0].y),QPoint(mark[1].x,mark[1].y));
                if(!origin||!settings.value("PrefInfo/ShowTapHole",0).toInt())continue;
                const auto frame=retas::frame_geometry(document->data,target);const auto parameters=retas::frame_parameters(document->data,target);const auto& rect=frame.unscaled;
                const auto cm=[&](double value){const auto pixel=retas::legacy_rt_double_to_int((document->data.base.dpi*value)*0.3937007874015748);if(!pixel)throw std::invalid_argument("定位孔尺寸溢出");return *pixel;};
                const double mid=rect.x+rect.width/2,top=rect.y-cm(.7),angle=parameters.angle*std::numbers::pi/180,scale=parameters.scale*.01;
                const auto point=[&](double x,double y){const double dx=x-parameters.point.x,dy=y-parameters.point.y;const auto xx=retas::legacy_rt_double_to_int(parameters.point.x+(dx*std::cos(angle)-dy*std::sin(angle))*scale),yy=retas::legacy_rt_double_to_int(parameters.point.y+(dx*std::sin(angle)+dy*std::cos(angle))*scale);if(!xx||!yy)throw std::invalid_argument("定位孔坐标溢出");return retas::FramePoint{*xx,*yy};};
                std::vector<retas::FramePoint> points;for(int degree=0;degree<360;degree+=10){const double rad=degree*std::numbers::pi/180;points.push_back(point(mid+cm(.3)*std::cos(rad),top+cm(.3)*std::sin(rad)));}polygon(points,ink);
                for(const int side:{-1,1}){points.clear();const double outside=mid+side*cm(10.8),inside=outside-side*cm(1.5),left=std::min(outside,inside),right=std::max(outside,inside);for(int degree=90;degree<=270;degree+=10){const double rad=degree*std::numbers::pi/180;points.push_back(point(left+cm(.15)*std::cos(rad),top+cm(.15)*std::sin(rad)));}for(int degree=270;degree<=450;degree+=10){const double rad=degree*std::numbers::pi/180;points.push_back(point(right+cm(.15)*std::cos(rad),top+cm(.15)*std::sin(rad)));}polygon(points,ink);}
            }catch(const std::invalid_argument&){/* Invalid auxiliary geometry does not replace artwork. */}
        }
    }
    painter.restore();
}
}
