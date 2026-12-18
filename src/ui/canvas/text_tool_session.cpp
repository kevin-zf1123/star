#include "retas/capacity.hpp"
#include "canvas.hpp"
#include "../io/text_render.hpp"
#include "retas/legacy_text.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSpinBox>
#include <QTextEdit>
#include <algorithm>
#include <cmath>

namespace paintman {
struct Canvas::TextViewSession {
    std::shared_ptr<retas::Document> owner;
    std::uint64_t generation{},layer{},plane{};
    QTransform viewport;QSize size;
    retas::Plane before;
    retas::Bytes expected;
    QPointF start,previous;
    QPoint layer_origin;
    int operation{};
    std::optional<retas::Layer> provisional;
    int mode{};bool creating{},moved{};
    int previous_layer{},previous_plane{};
    std::vector<std::pair<std::uint64_t,int>> selection;
    QPointer<QDialog> dialog;
};
namespace {
std::pair<std::size_t,std::size_t> locate(const retas::DocumentData& data,std::uint64_t layer,std::uint64_t plane){
    for(std::size_t l=0;l<data.layers.size();++l)if(data.layers[l].common.runtime_identity==layer)
        for(std::size_t p=0;p<data.layers[l].planes.size();++p)if(data.layers[l].planes[p].common.runtime_identity==plane)return {l,p};
    throw std::logic_error("文字对象已改变。");
}
QString string(const retas::Bytes& b){return QString::fromStdString(retas::decode_cp936(b));}
QString display_text(const retas::Bytes& b){return string(b).replace("\r\n","\n").replace('\r','\n');}
retas::Bytes bytes(QString s){return retas::encode_cp936(s.toStdString());}
QColor color(std::uint32_t c){return QColor(c&255,(c>>8)&255,(c>>16)&255);}
std::uint32_t word(QColor c){return c.red()|(c.green()<<8)|(c.blue()<<16);}
QPointF constrained(QPointF start,QPointF end,Qt::KeyboardModifiers modifiers){
    if(modifiers&Qt::ShiftModifier){const auto delta=end-start;const auto length=std::hypot(delta.x(),delta.y());const auto angle=std::round(std::atan2(delta.y(),delta.x())/(std::acos(-1)/4))*(std::acos(-1)/4);return start+QPointF(std::round(length*std::cos(angle)),std::round(length*std::sin(angle)));}return end;
}
int coordinate(double n){if(!std::isfinite(n)||n<INT32_MIN||n>INT32_MAX)throw std::invalid_argument("文字坐标超出支持范围。");return int(n);}
}
std::shared_ptr<retas::Document> Canvas::text_gesture_document() const {return text_session_?text_session_->owner:nullptr;}
void Canvas::cancel_text(){
    auto s=std::exchange(text_session_,{});if(!s)return;
    auto& data=s->owner->data;
    if(!s->provisional)try{
        const auto [l,p]=locate(data,s->layer,s->plane);auto& target=data.layers[l].planes[p];
        if(s->creating){
            data.layers.erase(data.layers.begin()+std::ptrdiff_t(l));
            if(s->owner->state_generation()==s->generation){
                for(auto& layer:data.layers)for(const auto& [id,marker]:s->selection){if(layer.common.runtime_identity==id)layer.common.flags[2]=marker;for(auto& plane:layer.planes)if(plane.common.runtime_identity==id)plane.common.flags[2]=marker;}
                data.current_layer=data.layers.empty()?-1:std::clamp(s->previous_layer,-1,int(data.layers.size())-1);
                if(data.current_layer>=0)data.layers[data.current_layer].current_plane=s->previous_plane;
            }else if(data.current_layer>=int(l))data.current_layer=std::max(-1,std::min(int(data.layers.size())-1,data.current_layer-1));
        }else if(target.specific==s->expected){target.specific.swap(s->before.specific);target.runtime_text_cache=std::move(s->before.runtime_text_cache);}
    }catch(const std::logic_error&){}
    s->owner->end_text_preview(s->plane);
    if(s->dialog)QMetaObject::invokeMethod(s->dialog.data(),&QDialog::reject,Qt::QueuedConnection);
}
void Canvas::begin_text(QPointF raw,Qt::KeyboardModifiers modifiers){
    if(!document||!document_handoff_ready())return;
    const QPointer<Canvas> alive(this);const auto owner=document;
    if(!settle_other_views()||!alive||document!=owner)return;
    if(!settle_floating_content()||!alive||document!=owner)return;
    auto s=std::make_shared<TextViewSession>();s->owner=document;s->generation=document->state_generation();s->viewport=document_to_viewport();s->size=size();s->operation=text_operation;s->start=s->previous=document_point(raw);
    auto& data=document->data;
    // Frontmost visible text object gets body, endpoint and leader hit testing.
    for(std::size_t i=data.layers.size();i-->0;){const auto& l=data.layers[i];if(l.opaque||!l.common.flags[1]||l.common.flags[0]==1)continue;
        for(std::size_t j=l.planes.size();j-->0;){const auto& p=l.planes[j];if(p.opaque||p.family!=0x40000004||!p.common.flags[1]||p.common.flags[0]==1)continue;
            const auto layout=text_layout(p);const auto point=(s->start-QPointF(l.common.x,l.common.y))*(p.common.resolution/data.base.dpi);const auto params=retas::decode_text_parameters(p.specific);
            const auto radius=10/std::max(0.01,zoom_);int mode{};
            if(params.line_enabled&&QLineF(point,layout.line_anchor).length()<=radius)mode=7;
            else if(layout.bounds.adjusted(-2,-2,2,2).contains(point))mode=6;
            else if(params.line_enabled){const auto a=layout.text_anchor,b=layout.line_anchor,d=b-a;const auto length=d.x()*d.x()+d.y()*d.y();const double t=length?std::clamp(QPointF::dotProduct(point-a,d)/length,0.0,1.0):0;if(QLineF(point,a+t*d).length()<=radius)mode=8;}
            if(!mode)continue;
            s->mode=mode;s->layer=l.common.runtime_identity;s->plane=p.common.runtime_identity;s->before=p;s->expected=p.specific;document->begin_text_preview(s->plane);text_session_=s;update();return;
        }
    }
    if(text_operation==0){const auto* target=data.active_plane();if(!target||target->opaque||!target->raster||!retas::raster_stroke_surface_supported(*target->raster)||(target->family&0x10000000u)==0||!target->common.flags[1]||target->common.flags[0]==1||!data.layers[data.current_layer].common.flags[1]||data.layers[data.current_layer].common.flags[0]==1)return;}
    s->creating=true;s->mode=4;s->layer_origin={coordinate(s->start.x()),coordinate(s->start.y())};s->previous_layer=data.current_layer;
    s->previous_plane=data.current_layer>=0?data.layers[data.current_layer].current_plane:-1;
    const auto cache_pixels=text_cache_pixel_count(data)+((std::uint64_t(data.base.width())+255)/256)*((std::uint64_t(data.base.height())+255)/256)*65536;
    if(cache_pixels>retas::capacity::pixels)throw std::length_error("文字缓存总像素数超出可表示范围。");
    retas::Layer layer;layer.family=text_operation==2?0x48040800:0x40000800;
    layer.common.width=data.base.width();layer.common.height=data.base.height();layer.common.depth=32;layer.common.resolution=data.base.dpi;
    layer.common.x=s->layer_origin.x();layer.common.y=s->layer_origin.y();layer.common.position={retas::Length{double(layer.common.x),0,layer.common.resolution},retas::Length{double(layer.common.y),0,layer.common.resolution}};
    layer.common.name=bytes(text_operation==2?QStringLiteral("指示文本"):QStringLiteral("文本"));layer.common.flags[2]=1;
    retas::Plane plane;plane.family=0x40000004;plane.common=layer.common;plane.common.x=plane.common.y=0;plane.common.runtime_identity=retas::next_element_identity();
    PreferenceSettings settings;retas::TextParameters p;p.font_name=bytes(settings.value("TextDlg/Data/FontName","MS UI Gothic").toString());p.font_size=settings.value("TextDlg/Data/FontSize",10).toInt();
    p.text_color=settings.value("TextDlg/Data/TextColor",0).toUInt();p.line_color=settings.value("TextDlg/Data/LineColor",0).toUInt();
    p.text_anchor={0,0};p.line_anchor={0,0};p.line_enabled=text_attach_line;
    plane.specific=retas::encode_text_parameters(p);cache_text_raster(plane);layer.planes.push_back(std::move(plane));
    s->layer=layer.common.runtime_identity;s->plane=layer.planes[0].common.runtime_identity;s->expected=layer.planes[0].specific;
    // All allocations precede provisional insertion and selection mutation.
    for(const auto& l:data.layers){s->selection.emplace_back(l.common.runtime_identity,l.common.flags[2]);for(const auto& p:l.planes)s->selection.emplace_back(p.common.runtime_identity,p.common.flags[2]);}
    document->begin_text_preview(s->plane);text_session_=s;
    if(text_attach_line){s->provisional=std::move(layer);text_session_=s;update();return;}
    data.layers.reserve(data.layers.size()+1);data.layers.push_back(std::move(layer));
    for(auto& l:data.layers){l.common.flags[2]=l.common.runtime_identity==s->layer;for(auto& p:l.planes)p.common.flags[2]=p.common.runtime_identity==s->plane;}
    data.current_layer=int(data.layers.size())-1;text_session_=s;
    if(!text_attach_line)edit_text_dialog(true);else update();
    (void)modifiers;
}
void Canvas::move_text(QPointF raw,Qt::KeyboardModifiers modifiers){
    auto s=text_session_;if(!s||text_modal_)return;
    if(document!=s->owner||s->owner->state_generation()!=s->generation||size()!=s->size||document_to_viewport()!=s->viewport){const QPointer<Canvas> alive(this);cancel_gesture();if(alive)update();return;}
    if(s->provisional){s->previous=constrained(s->start,document_point(raw),modifiers);coordinate(s->previous.x());coordinate(s->previous.y());s->moved=s->previous!=s->start;update();return;}
    const auto [l,p]=locate(document->data,s->layer,s->plane);auto& plane=document->data.layers[l].planes[p];
    if(plane.specific!=s->expected){const QPointer<Canvas> alive(this);cancel_gesture();if(alive)update();return;}
    auto point=constrained(s->start,document_point(raw),modifiers);if(point==s->previous)return;s->previous=point;s->moved=true;
    auto params=retas::decode_text_parameters(s->creating?plane.specific:s->before.specific);
    const QPointF delta=(point-s->start)*(plane.common.resolution/document->data.base.dpi);
    if(s->creating)params.line_anchor={coordinate(point.x()-s->layer_origin.x()),coordinate(point.y()-s->layer_origin.y())};
    else {if(s->mode==6||s->mode==8){params.text_anchor[0]=coordinate(double(params.text_anchor[0])+delta.x());params.text_anchor[1]=coordinate(double(params.text_anchor[1])+delta.y());}
        if(s->mode==7||s->mode==8){params.line_anchor[0]=coordinate(double(params.line_anchor[0])+delta.x());params.line_anchor[1]=coordinate(double(params.line_anchor[1])+delta.y());}}
    auto candidate=plane;candidate.specific=retas::encode_text_parameters(params);cache_text_raster(candidate,{document->data.base.width(),document->data.base.height()},document->data.base.dpi);
    auto expected=candidate.specific;plane=std::move(candidate);s->expected=std::move(expected);refresh_content_views(s->owner);
}
void Canvas::finish_text(QPointF raw,Qt::KeyboardModifiers modifiers){
    auto s=text_session_;if(!s||text_modal_)return;const QPointer<Canvas> alive(this);move_text(raw,modifiers);if(!alive||text_session_!=s)return;
    if(s->creating){
        if(s->previous==s->start){const QPointer<Canvas> alive(this);cancel_gesture();if(alive)update();return;}
        if(s->provisional){
            auto layer=std::move(*s->provisional);auto& plane=layer.planes[0];auto params=retas::decode_text_parameters(plane.specific);
            s->layer_origin={coordinate(s->previous.x()),coordinate(s->previous.y())};layer.common.x=s->layer_origin.x();layer.common.y=s->layer_origin.y();layer.common.position={retas::Length{double(layer.common.x),0,layer.common.resolution},retas::Length{double(layer.common.y),0,layer.common.resolution}};
            params.line_anchor={coordinate(s->start.x()-s->layer_origin.x()),coordinate(s->start.y()-s->layer_origin.y())};
            plane.specific=retas::encode_text_parameters(params);cache_text_raster(plane);auto expected=plane.specific;
            auto& data=s->owner->data;data.layers.reserve(data.layers.size()+1);data.layers.push_back(std::move(layer));s->provisional.reset();s->expected=std::move(expected);
            for(auto& l:data.layers){l.common.flags[2]=l.common.runtime_identity==s->layer;for(auto& p:l.planes)p.common.flags[2]=p.common.runtime_identity==s->plane;}data.current_layer=int(data.layers.size())-1;
        }
        edit_text_dialog(true);return;
    }
    if(!s->moved){edit_text_dialog(false);return;}
    const auto [l,p]=locate(s->owner->data,s->layer,s->plane);auto candidate=s->owner->data.layers[l].planes[p];
    cancel_text();s->owner->set_text_plane(l,p,std::move(candidate.specific),std::move(candidate.common.name),candidate.runtime_text_cache->raster,"移动文本");refresh_content_views(s->owner);
}
void Canvas::edit_current_text_settings(){
    if(!document||!document_handoff_ready())return;
    auto* p=document->data.active_plane();if(!p||p->opaque||p->family!=0x40000004)return;
    const auto& l=document->data.layers.at(document->data.current_layer);
    auto s=std::make_shared<TextViewSession>();s->owner=document;s->generation=document->state_generation();s->layer=l.common.runtime_identity;s->plane=p->common.runtime_identity;s->before=*p;s->expected=p->specific;
    document->begin_text_preview(s->plane);text_session_=std::move(s);edit_text_dialog(false);
}
void Canvas::edit_text_dialog(bool creating){
    auto s=text_session_;if(!s)return;
    const auto [l,p]=locate(s->owner->data,s->layer,s->plane);auto original=s->owner->data.layers[l].planes[p];
    auto params=retas::decode_text_parameters(original.specific);auto staged=original;
    QPointer<Canvas> alive(this);QPointer<QDialog> dialog=new QDialog(this);s->dialog=dialog;dialog->setObjectName("text-editor-dialog");dialog->setWindowTitle("编辑文本");dialog->resize(440,380);
    auto* form=new QFormLayout(dialog);auto* editor=new QTextEdit;editor->setObjectName("text-editor-content");editor->setPlainText(display_text(params.text));form->addRow("文本",editor);
    auto* family=new QFontComboBox;family->setObjectName("text-editor-font");family->setCurrentFont(QFont(string(params.font_name)));form->addRow("字体",family);
    auto* size=new QSpinBox;size->setObjectName("text-editor-size");size->setRange(1,4096);size->setValue(params.font_size);form->addRow("字号 (pt)",size);
    auto* line=new QCheckBox("附加指示线");line->setObjectName("text-editor-line");line->setChecked(params.line_enabled!=0);form->addRow(line);
    auto* text_color=new QPushButton("选择文字颜色");text_color->setObjectName("text-editor-color");form->addRow(text_color);
    auto* line_color=new QPushButton("选择指示线颜色");line_color->setObjectName("text-editor-line-color");form->addRow(line_color);
    auto* status=new QLabel;status->setWordWrap(true);form->addRow(status);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    bool font_changed=false;
    const auto preview=[&]{
        if(!alive||!dialog||text_session_!=s)return;
        try{
            const auto [li,pi]=locate(s->owner->data,s->layer,s->plane);auto& target=s->owner->data.layers[li].planes[pi];
            if(document!=s->owner||s->owner->state_generation()!=s->generation||target.specific!=s->expected)throw std::logic_error("文字编辑目标已改变。");
            // Preserve untouched raw DBCS bytes, flags and suffixes.
            if(editor->toPlainText()!=display_text(params.text))params.text=bytes(editor->toPlainText().replace("\r\n","\n").replace('\n','\r'));
            if(font_changed)params.font_name=bytes(family->currentFont().family());
            params.font_size=size->value();if(line->isChecked()!=(params.line_enabled!=0))params.line_enabled=line->isChecked()?1:0;
            staged=target;staged.specific=retas::encode_text_parameters(params);cache_text_raster(staged,{s->owner->data.base.width(),s->owner->data.base.height()},s->owner->data.base.dpi);
            auto expected=staged.specific;target=staged;s->expected=std::move(expected);
            buttons->button(QDialogButtonBox::Ok)->setEnabled(true);status->clear();refresh_content_views(s->owner);
        }catch(const std::exception& e){if(dialog){status->setText(QString::fromUtf8(e.what()));buttons->button(QDialogButtonBox::Ok)->setEnabled(false);}}
    };
    connect(editor,&QTextEdit::textChanged,dialog,preview);connect(family,&QFontComboBox::currentFontChanged,dialog,[&]{font_changed=true;preview();});connect(size,&QSpinBox::valueChanged,dialog,preview);connect(line,&QCheckBox::toggled,dialog,preview);
    connect(text_color,&QPushButton::clicked,dialog,[&]{const auto c=QColorDialog::getColor(color(params.text_color),dialog);if(c.isValid()){params.text_color=word(c);preview();}});
    connect(line_color,&QPushButton::clicked,dialog,[&]{const auto c=QColorDialog::getColor(color(params.line_color),dialog);if(c.isValid()){params.line_color=word(c);preview();}});
    text_modal_=true;const int result=dialog->exec();if(alive)text_modal_=false;
    const bool current=alive&&document==s->owner&&text_session_==s&&s->owner->state_generation()==s->generation;
    if(dialog)delete dialog;
    if(!alive)return;
    bool accepted=result==QDialog::Accepted&&current;
    try{const auto [li,pi]=locate(s->owner->data,s->layer,s->plane);accepted&=s->owner->data.layers[li].planes[pi].specific==s->expected;}catch(...){accepted=false;}
    // Release live provisional state before the single final history owner.
    cancel_text();
    if(accepted){
        // Display names are generic legacy bytes, capped without splitting DBCS.
        auto name=params.text;if(name.size()>255){std::size_t end=0;while(end<name.size()){const std::size_t count=name[end]>=0x81&&name[end]<=0xfe?2:1;if(end+count>255)break;end+=count;}name.resize(end);}
        staged.common.name=std::move(name);
        if(creating){
            bool baked=false;
            if(s->operation==0){
                auto* target=s->owner->data.active_plane();const int layer=s->owner->data.current_layer;
                if(target&&target->raster&&retas::raster_stroke_surface_supported(*target->raster)&&!target->opaque&&(target->family&0xf0000000u)==0x10000000u&&target->common.flags[1]&&target->common.flags[0]!=1&&s->owner->data.layers[layer].common.flags[1]&&s->owner->data.layers[layer].common.flags[0]!=1){
                    auto before=s->owner->data;auto& raster=*s->owner->data.active_plane()->raster;
                    auto rendered=staged;rendered.common.width=raster.width;rendered.common.height=raster.height;rendered.common.resolution=raster.resolution;
                    auto mapped=params;const auto& owner=s->owner->data.layers[layer];const double scale=raster.resolution/s->owner->data.base.dpi;
                    for(int axis=0;axis<2;++axis){const int origin=axis?owner.common.y:owner.common.x;mapped.text_anchor[axis]=coordinate((params.text_anchor[axis]+double(axis?s->layer_origin.y():s->layer_origin.x())-double(origin))*scale);mapped.line_anchor[axis]=coordinate((params.line_anchor[axis]+double(axis?s->layer_origin.y():s->layer_origin.x())-double(origin))*scale);}
                    rendered.specific=retas::encode_text_parameters(mapped);const auto glyphs=render_text_plane(rendered);
                    try{retas::bake_text_raster(raster,glyphs,target->common.opacity_mode==4);
                        s->owner->data.active_plane()->pixels_changed=true;s->owner->commit(std::move(before),"描画文本",retas::HistorySelection::PreserveCurrent);baked=true;
                    }catch(...){s->owner->data=std::move(before);throw;}
                }
            }
            if(!baked){retas::Layer layer;layer.family=s->operation==2?0x48040800:0x40000800;layer.common=original.common;layer.common.x=s->layer_origin.x();layer.common.y=s->layer_origin.y();layer.common.position={retas::Length{double(layer.common.x),0,layer.common.resolution},retas::Length{double(layer.common.y),0,layer.common.resolution}};layer.common.runtime_identity=s->layer;layer.common.name=staged.common.name;layer.planes.push_back(std::move(staged));s->owner->insert_layer(s->owner->data.layers.size(),std::move(layer),"建立文本图层");}
        }else {const auto [li,pi]=locate(s->owner->data,s->layer,s->plane);s->owner->set_text_plane(li,pi,std::move(staged.specific),std::move(staged.common.name),staged.runtime_text_cache->raster,"编辑文本");}
        PreferenceSettings settings;settings.setValue("TextDlg/Data/FontName",string(params.font_name));settings.setValue("TextDlg/Data/FontSize",params.font_size);settings.setValue("TextDlg/Data/TextColor",params.text_color);settings.setValue("TextDlg/Data/LineColor",params.line_color);
    }
    refresh_content_views(s->owner);
}
void Canvas::paint_text_handles(QPainter& painter){
    if(tool!="TEXT"||!document)return;painter.save();painter.setWorldTransform(document_to_viewport());QPen pen(QColor(40,120,235));pen.setCosmetic(true);painter.setPen(pen);painter.setBrush(Qt::NoBrush);
    if(text_session_&&text_session_->provisional)painter.drawLine(text_session_->start,text_session_->previous);
    for(const auto& l:document->data.layers)if(l.common.flags[1])for(const auto& p:l.planes)if(p.family==0x40000004&&p.common.flags[1]){
        const auto layout=text_layout(p);painter.save();painter.translate(l.common.x,l.common.y);painter.scale(document->data.base.dpi/p.common.resolution,document->data.base.dpi/p.common.resolution);painter.drawRect(layout.bounds);
        const auto r=4/std::max(zoom_,0.01);painter.drawRect(QRectF(layout.text_anchor-QPointF(r,r),QSizeF(r*2,r*2)));
        if(retas::decode_text_parameters(p.specific).line_enabled)painter.drawEllipse(layout.line_anchor,r,r);painter.restore();
    }painter.restore();
}
}
