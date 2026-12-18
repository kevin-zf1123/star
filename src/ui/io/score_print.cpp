#include "retas/capacity.hpp"
#include "print_workflow.hpp"
#include "retas/legacy_text.hpp"
#include "retas/numeric.hpp"
#include <QPolygonF>
#include <bit>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPainter>
#include <QPrintDialog>
#include "../preference_settings.hpp"
#include <algorithm>
#include <cmath>

namespace paintman {
namespace {
constexpr auto prefix="Data/ScorePringSettingDlg/";
int page_frames(const retas::ScoreData& data,const ScorePrintSettings& settings){const int layers=settings.three_seconds?16:8;return (settings.three_seconds?72:144)*((data.general.layer_count+layers-1)/layers);}
QString text(std::span<const std::uint8_t> bytes){const auto end=std::find(bytes.begin(),bytes.end(),0);return QString::fromStdString(retas::decode_cp936(std::span(bytes.begin(),end)));}
// Layout units and coordinate mapping: CScorePrint 500540..5012F0.
struct ScorePage {
    int rounded,half,capacity,first,end,width,height,first_right;
    bool three,all;
    ScorePage(const retas::ScoreData& d,int page,const ScorePrintSettings& s):three(s.three_seconds!=0),all(s.all_frames!=0){
        const int group=three?16:8;rounded=((d.general.layer_count+group-1)/group)*group;
        half=72*(rounded/group);capacity=half*(three?1:2);first=page*capacity;
        end=all?first+capacity:std::min(d.general.frame_count,first+capacity);
        first_right=26*(rounded+1)+1+(three?64:32)+1+26*rounded+1+1+(three?384:192);
        width=three?first_right+6:2*first_right+11;height=301+22*half;
    }
    QRectF header(int lane,int column) const {
        const int base=column?first_right+10:0,pr=26*(rounded+1),voice=pr+1,derived=voice+(three?64:32)+1,camera=derived+26*rounded+2;
        switch(lane){case 1:return {double(base),250,double(pr),48};case 2:return {double(base+derived),250,double(26*rounded+1),48};case 4:return {double(base+voice),250,double(three?64:32),48};case 16:return {double(base+camera),250,double(three?384:192),48};default:throw std::invalid_argument("未知摄影表打印栏。");}
    }
    QPointF map(int lane,int column,int layer,int frame,double x,double y) const {
        const auto h=header(lane,column);return {h.left()+x+((lane==1||lane==2)?26.*layer:0),h.bottom()-1+22.*(double(frame)-first-column*half)+y};
    }
};
QColor bgr(std::uint32_t c){return QColor(c&255,(c>>8)&255,(c>>16)&255);}
int rounded(double n){const auto value=retas::legacy_rt_double_to_int(n);if(!value)throw std::invalid_argument("摄影表批注坐标溢出。");return *value;}
int muldiv(int n,int a,int b){const auto value=retas::legacy_rt_mul_div(n,a,b);if(!value)throw std::invalid_argument("摄影表批注坐标溢出。");return *value;}
void motion(QPainter& p,const retas::ScoreMotionObject& object,QPointF a,QPointF b){
    p.save();p.setPen(Qt::black);p.setBrush(Qt::black);
    const double left=std::min(a.x(),b.x()),right=std::max(a.x(),b.x()),top=std::min(a.y(),b.y()),bottom=std::max(a.y(),b.y());
    switch(object.kind()){
    case retas::ScoreMotionKind::Text:{const auto& v=std::get<retas::ScoreTextAttributes>(object.attributes);const QRectF box(left,top,right-left,bottom-top);
        if(!v.field40){p.setBrush(bgr(v.field38));p.drawRect(box);}p.setPen(bgr(v.field3c));QFont font("MS UI Gothic");if(v.field44>0)font.setPointSizeF(v.field44);p.setFont(font);p.drawText(box.adjusted(3,3,-3,-3),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,text(v.text));break;}
    case retas::ScoreMotionKind::Arrow:{const auto& v=std::get<retas::ScoreArrowAttributes>(object.attributes);const auto color=bgr(v.field34);p.setPen(QPen(color,std::max(1,v.field30)));p.setBrush(color);
        auto start=a,end=b;const auto head=[&](QPointF tip,QPointF other){const auto delta=tip-other;const auto length=std::hypot(delta.x(),delta.y());if(!length)return tip;const auto u=delta/length;const QPointF n(-u.y(),u.x());const auto base=tip-u*(double(v.field30)+11);const auto one=base+n*(double(v.field30)+5),two=base-n*(double(v.field30)+5);p.drawPolygon(QPolygonF{tip,one,two});return (one+two)/2;};
        if(v.field2c&2)start=head(a,b);if(v.field2c&4)end=head(b,a);p.drawLine(start,end);break;}
    case retas::ScoreMotionKind::FadeIn:p.drawPolygon(QPolygonF{{a.x()+std::trunc((b.x()-a.x())/2),a.y()},b,{a.x(),b.y()}});break;
    case retas::ScoreMotionKind::FadeOut:p.drawPolygon(QPolygonF{a,{b.x(),a.y()},{a.x()+std::trunc((b.x()-a.x())/2),b.y()}});break;
    case retas::ScoreMotionKind::Overlap:p.drawPolygon(QPolygonF{a,{b.x(),a.y()},{a.x(),b.y()},b});break;
    }p.restore();
}
bool hold_line(const std::vector<retas::ScoreCell>& cells,int frame){
    int prev=-1,next=-1;for(int f=frame-1;f>=std::max(0,frame-3);--f)if(cells[f].marker&15){prev=f;break;}
    for(int f=frame+1;f<std::min(int(cells.size()),frame+4);++f)if(cells[f].marker&15){next=f;break;}
    return prev<0||next<0||next-prev>3;
}
void annotations(QPainter& p,const retas::ScoreData& d,const retas::ScoreObjects& objects,const ScorePage& page,int lane,int column,int start,int end){
    const int visibility=lane==1?0:lane==2?1:lane==4?2:4;
    if(d.general.visibility.size()<=std::size_t(visibility)||!d.general.visibility[visibility])return;
    const auto h=page.header(lane,column);p.save();p.setClipRect(QRectF(h.left(),h.bottom()+1,h.width()-(lane==1?26:0),22.*(end-start)+1),Qt::IntersectClip);
    for(const auto& object:objects.motion){const auto& c=object.common;if(c.field6!=lane||(c.frame0<start&&c.frame1<start)||(c.frame0>=end&&c.frame1>=end))continue;
        const auto a=page.map(lane,column,c.field8,c.frame0,muldiv(c.x0,26,32),double(muldiv(c.y0,22,14))+2),b=page.map(lane,column,c.field_c,c.frame1,muldiv(c.x1,26,32),double(muldiv(c.y1,22,14))+2);motion(p,object,a,b);
    }
    for(const auto& stroke:objects.pencils){if(stroke.mode!=lane||stroke.points.size()<2)continue;QPolygonF points;points.reserve(int(stroke.points.size()));
        for(const auto& q:stroke.points){const int row=q.y/22,layer=(lane==1||lane==2)?q.x/26:0;
            const double x=(lane==1||lane==2)?rounded((double(q.x)*26)*(1./32)-double(layer)*26-1):q.x;
            const int y=rounded((double(q.y)*22)*(1./14)-double(row)*22+3);points.append(page.map(lane,column,layer,row,x,y));}
        p.setPen(QPen(bgr(stroke.color),std::max(1,stroke.stroke_width),Qt::SolidLine,Qt::SquareCap,Qt::MiterJoin));p.drawPolyline(points);
    }p.restore();
}

}
ScorePrintSettings load_score_print_settings(QSettings& saved){return {preference_value(saved,QString(prefix)+"ScorePrint3Sec",0).toInt(),preference_value(saved,QString(prefix)+"ScorePrintAllFrame",0).toInt()};}
void store_score_print_settings(QSettings& saved,const ScorePrintSettings& settings){set_preference_value(saved,QString(prefix)+"ScorePrint3Sec",settings.three_seconds);set_preference_value(saved,QString(prefix)+"ScorePrintAllFrame",settings.all_frames);}
int score_print_page_count(const retas::ScoreData& data,const ScorePrintSettings& settings){retas::validate_score(data);return (data.general.frame_count-1)/page_frames(data,settings)+1;}
QImage score_print_image(const retas::ScoreData& data,int page,const ScorePrintSettings& settings,QSize output){
    const auto pages=score_print_page_count(data,settings);if(page<0||page>=pages)throw std::invalid_argument("摄影表打印页码无效。");
    const ScorePage layout(data,page,settings);if(output.isEmpty())output={layout.width,layout.height};
    if(std::uint64_t(output.width())*output.height()>retas::capacity::pixels)throw std::length_error("摄影表打印图像过大。");
    const auto objects=retas::decode_score_objects(data.objects);
    QImage image(output,QImage::Format_RGB32);if(image.isNull())throw std::bad_alloc();image.fill(Qt::white);QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);
    painter.scale(double(output.width())/layout.width,double(output.height())/layout.height);QFont small("MS UI Gothic");small.setPointSize(9);painter.setFont(small);painter.setPen(Qt::black);
    // Original metadata panel: four boxes above the direction paragraph.
    const int w=layout.width-1,part=w/8,split=w/2-w/2/3;
    const std::array<int,5> edges{1,split,split+part,split+2*part-1,split+3*part-2};
    const QString labels[]{"标题","场景/镜头","秒数","页面"};
    const auto number=[](const retas::ScoreNumber& n){const auto value=(std::uint32_t(n[0])<<24)|(std::uint32_t(n[1])<<16)|(std::uint32_t(n[2])<<8)|n[3];return QString::number(std::bit_cast<std::int32_t>(value))+text(std::span(n).subspan(4));};
    const QString values[]{QString(),number(data.general.scene)+" / "+number(data.general.cut),QString("%1 + %2").arg(data.general.frame_count/data.general.fps).arg(data.general.frame_count%data.general.fps),QString("%1 / %2").arg(page+1).arg(pages)};
    painter.drawRect(QRectF(1,1,w-1,239));
    for(int i=0;i<4;++i){const QRectF box(edges[i],1,edges[i+1]-edges[i],48);painter.drawRect(box);painter.drawText(box.adjusted(0,2,0,0),Qt::AlignHCenter|Qt::AlignTop,labels[i]);painter.drawText(box.adjusted(0,18,0,0),Qt::AlignCenter,values[i]);}
    painter.drawText(QRectF(3,51,w-5,187),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,text(data.direction));
    for(int column=0;column<(layout.three?1:2);++column){
        const int start=layout.first+column*layout.half,end=std::min(start+layout.half,layout.end);if(start>=end)continue;
        for(const int lane:{1,4,2,16}){
            const auto h=layout.header(lane,column);painter.setFont(small);painter.setPen(Qt::black);painter.setBrush(Qt::NoBrush);painter.drawRect(h);
            painter.drawText(h.adjusted(0,4,0,0),Qt::AlignHCenter|Qt::AlignTop,lane==1?"原画":lane==2?"动画":lane==4?"台词":"摄影机");
            const QRectF body(h.left(),h.bottom()+1,h.width(),22.*(end-start)+1);painter.drawRect(body);
            if(lane==1||lane==2){const auto& layers=lane==1?data.primary_layers:data.derived_layers;
                for(int layer=0;layer<data.general.layer_count;++layer){const QRectF title(h.left()+26*layer,268,26,30);painter.drawRect(title);painter.drawText(title,Qt::AlignCenter,text(layers[layer].name));}
                // Each rounded slot has a grid column; the last primary slot
                // is reserved for even-numbered absolute frame labels.
                for(int layer=0;layer<=layout.rounded;++layer)painter.drawLine(QPointF(h.left()+26*layer,300),QPointF(h.left()+26*layer,body.bottom()));
                for(int frame=start;frame<end;++frame){const double y=300+22.*(frame-start);painter.drawLine(QPointF(h.left(),y+22),QPointF(h.right(),y+22));if(lane==1&&(frame+1)%2==0)painter.drawText(QRectF(h.left()+26*layout.rounded,y+5,26,17),Qt::AlignHCenter|Qt::AlignTop,QString::number(frame+1));}
                for(int layer=0;layer<data.general.layer_count;++layer){const auto& cells=layers[layer].cells;bool carry=false;for(int f=0;f<=start&&f<int(cells.size());++f){if(cells[f].marker&1)carry=!text(cells[f].label).isEmpty();else if(cells[f].marker&8)carry=false;}
                    for(int frame=start;frame<end&&frame<int(cells.size());++frame){const auto& c=cells[frame];const QRectF box(h.left()+26*layer,300+22.*(frame-start),26,22);painter.setPen(Qt::black);
                        if(c.marker&1){QFont label=small;label.setPointSize(18);painter.setFont(label);painter.drawText(box.adjusted(0,5,0,0),Qt::AlignHCenter|Qt::AlignTop,text(c.label));painter.setFont(small);carry=true;}
                        else if(lane==1&&(c.marker&6)){painter.setBrush(c.marker&2?Qt::NoBrush:Qt::SolidPattern);painter.drawEllipse(box.adjusted(6,4,-6,-3));painter.setBrush(Qt::NoBrush);carry=true;}
                        else if(c.marker&8){painter.setPen(QColor(40,40,40));painter.drawLine(box.topLeft(),box.bottomRight());painter.drawLine(box.topRight(),box.bottomLeft());carry=false;}
                        else if(carry&&hold_line(cells,frame)){painter.setPen(QColor(100,100,100));painter.drawLine(QPointF(box.center().x(),box.top()),QPointF(box.center().x(),box.bottom()));}
                    }
                }
            }else for(int frame=start;frame<end;++frame){const double y=300+22.*(frame-start);const bool final=layout.all&&frame+1==data.general.frame_count,second=(frame+1)%data.general.fps==0;
                const int guide=data.general.guide_line;const bool guided=guide&&(frame+1)%guide==0;
                if(lane==16||second||final){painter.setPen(QPen(Qt::black,final?4:second||(lane==16&&guided)?2:1));painter.drawLine(QPointF(h.left(),y+22),QPointF(h.right()-2,y+22));}
                if(lane==4&&frame<data.general.frame_count){painter.setPen(Qt::black);painter.drawText(QRectF(h.left(),y+5,h.width(),17),Qt::AlignHCenter|Qt::AlignTop,text(std::span(data.voice[frame]).first(std::min<std::size_t>(6,data.voice[frame].size()))));}
            }
            annotations(painter,data,objects,layout,lane,column,start,end);
        }
    }
    painter.end();return image;
}
void PrintWorkflow::edit_score_settings(QWidget* parent){
    QSettings saved;auto value=load_score_print_settings(saved);QDialog dialog(parent);dialog.setObjectName("score-print-setting");dialog.setWindowTitle("摄影表打印设置");QFormLayout layout(&dialog);QCheckBox three("三秒布局"),all("打印完整页内帧格");three.setObjectName("score-print-three-seconds");all.setObjectName("score-print-all-frames");three.setChecked(value.three_seconds!=0);all.setChecked(value.all_frames!=0);layout.addRow(&three);layout.addRow(&all);QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);if(dialog.exec()==QDialog::Accepted)value={int(three.isChecked()),int(all.isChecked())};store_score_print_settings(saved,value);
}
bool PrintWorkflow::render_score(QPrinter& printer,const retas::ScoreData& data,const ScorePrintSettings& settings,const QString& title,int first,int last){
    const auto pages=score_print_page_count(data,settings);if(!last)last=pages;if(first<1||last<first||last>pages)throw std::invalid_argument("摄影表打印页范围无效。");
    // Validate data and the first page before starting the output device.
    auto image=score_print_image(data,first-1,settings);const auto printable=printer.pageLayout().paintRectPixels(printer.resolution());const QRect page=printer.fullPage()?printable:QRect(QPoint(),printable.size());printer.setDocName(title);QPainter painter;if(!painter.begin(&printer))throw std::runtime_error("无法开始摄影表打印。");painter.setClipRect(page);
    const auto copies=printer.supportsMultipleCopies()?1:printer.copyCount();if(copies<1)throw std::length_error("打印份数过大。");bool started=false;
    for(int copy=0;copy<copies;++copy)for(int current=first;current<=last;++current){if(started&&!printer.newPage())throw std::runtime_error("无法开始摄影表下一页。");started=true;if(current!=first||copy)image=score_print_image(data,current-1,settings);auto size=image.size();size.scale(page.size(),Qt::KeepAspectRatio);painter.drawImage(QRect(page.topLeft(),size),image);}
    if(!painter.end()||printer.printerState()==QPrinter::Error||printer.printerState()==QPrinter::Aborted)throw std::runtime_error("摄影表打印未完成。");return true;
}
bool PrintWorkflow::print_score(QWidget* parent,const retas::ScoreData& data,const QString& title){
    QSettings saved;const auto value=load_score_print_settings(saved);const auto pages=score_print_page_count(data,value);QPrinter pending(QPrinter::HighResolution);copy_to(pending);QPrintDialog dialog(&pending,parent);dialog.setObjectName("score-print");dialog.setMinMax(1,pages);dialog.setFromTo(1,pages);dialog.setOption(QAbstractPrintDialog::PrintToFile,false);dialog.setOption(QAbstractPrintDialog::PrintSelection,false);dialog.setOption(QAbstractPrintDialog::PrintPageRange,true);const auto accepted=dialog.exec()==QDialog::Accepted;store_score_print_settings(saved,value);if(!accepted)return false;adopt(pending);const bool range=pending.printRange()==QPrinter::PageRange;return render_score(pending,data,value,title,range?pending.fromPage():1,range?pending.toPage():pages);
}
}
