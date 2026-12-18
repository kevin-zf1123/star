#pragma once
#include "../canvas/canvas.hpp"
#include "../preference_settings.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <algorithm>
#include <cmath>
namespace paintman {
// Local magnified painting surface, sharing the active Canvas's tool/session.
class ColorLocator final : public QWidget {
    QWidget* surface_{};QLabel* coordinates_{};QComboBox *scale_{},*unit_{};QCheckBox *automatic_{},*show_{};
    std::uint64_t binding_serial_{};
    QPointer<Canvas> gesture_;Qt::MouseButtons down_{};
    QPointer<Canvas> target_;QPointF center_,cursor_;bool forwarding_{};
    double scale()const{static constexpr double values[]{2,4,6,8,12,16};return values[std::clamp(scale_->currentIndex(),0,5)];}
    QRectF source_rect()const{return {center_.x()-surface_->width()/(2*scale()),center_.y()-surface_->height()/(2*scale()),surface_->width()/scale(),surface_->height()/scale()};}
    void follow(QPointF point){cursor_=point;if(automatic_->isChecked()&&!source_rect().adjusted(1,1,-1,-1).contains(point))center_=point;surface_->update();update_label();}
    void update_label(){
        if(!target_||!target_->document){coordinates_->clear();return;}
        const auto dpi=target_->document->data.base.dpi;const int unit=unit_->currentIndex();const double factor=unit==1?2.54/dpi:unit==2?25.4/dpi:unit==3?1/dpi:1;
        QString label=QString("X %1   Y %2").arg(cursor_.x()*factor,0,'f',unit?3:0).arg(cursor_.y()*factor,0,'f',unit?3:0);
        const auto& image=target_->view_cache();const QPoint p(int(std::floor(cursor_.x())),int(std::floor(cursor_.y())));if(image.rect().contains(p)){const auto color=image.pixelColor(p);label+=QString("\nR %1  G %2  B %3  A %4").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());}coordinates_->setText(label);
    }
protected:
    bool eventFilter(QObject* watched,QEvent* event)override{
        if(watched==surface_&&event->type()==QEvent::Paint){QPainter painter(surface_);painter.fillRect(surface_->rect(),Qt::white);if(target_){painter.setRenderHint(QPainter::SmoothPixmapTransform,false);painter.drawImage(QRectF(surface_->rect()),target_->view_cache(),source_rect());const auto p=(cursor_-source_rect().topLeft())*scale();painter.setPen(QPen(Qt::red,1));painter.drawLine(p-QPointF(5,0),p+QPointF(5,0));painter.drawLine(p-QPointF(0,5),p+QPointF(0,5));}return true;}
        if(watched==surface_&&((event->type()==QEvent::UngrabMouse&&down_!=Qt::NoButton)||event->type()==QEvent::Hide)){const QPointer<ColorLocator> self(this);auto canvas=gesture_;gesture_.clear();down_={};if(canvas){try{canvas->cancel_gesture();}catch(...){}}return true;}
        const bool mouse=event->type()==QEvent::MouseMove||event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonRelease;
        if(!mouse)return QWidget::eventFilter(watched,event);
        auto* input=static_cast<QMouseEvent*>(event);
        if(watched==surface_&&target_){
            down_=input->buttons();if(event->type()==QEvent::MouseButtonRelease&&!gesture_)return true;
            if(event->type()==QEvent::MouseButtonPress&&!gesture_)gesture_=target_;
            const QPointer<ColorLocator> self(this);const QPointer<Canvas> canvas(gesture_?gesture_:target_);const auto point=source_rect().topLeft()+input->position()/scale();cursor_=point;const auto local=canvas->document_to_viewport().map(point);QMouseEvent forwarded(event->type(),local,canvas->mapToGlobal(local.toPoint()),input->button(),input->buttons(),input->modifiers());
            forwarding_=true;QApplication::sendEvent(canvas,&forwarded);if(self){forwarding_=false;if(canvas){if(canvas->document_handoff_ready())gesture_.clear();surface_->update();update_label();}}return true;
        }
        if(watched==target_&&!forwarding_)follow(target_->document_to_viewport().inverted().map(input->position()));return QWidget::eventFilter(watched,event);
    }
public:
    explicit ColorLocator(QWidget* parent=nullptr):QWidget(parent){
        setObjectName("color-locator");PreferenceSettings settings;auto* layout=new QVBoxLayout(this);auto* controls=new QHBoxLayout;scale_=new QComboBox(this);scale_->setObjectName("locator-scale");scale_->addItems({"200%","400%","600%","800%","1200%","1600%"});scale_->setCurrentIndex(std::clamp(settings.value("Data/ColorLocator/Scale",0).toInt(),0,5));controls->addWidget(scale_);unit_=new QComboBox(this);unit_->setObjectName("locator-unit");unit_->addItems({"px","cm","mm","in"});unit_->setCurrentIndex(std::clamp(settings.value("Data/ColorLocator/Unit",0).toInt(),0,3));controls->addWidget(unit_);layout->addLayout(controls);
        automatic_=new QCheckBox("跟随鼠标",this);automatic_->setObjectName("locator-auto-scroll");automatic_->setChecked(settings.value("Data/ColorLocator/AutoScroll",1).toInt()!=0);show_=new QCheckBox("显示坐标",this);show_->setObjectName("locator-show-coordinates");show_->setChecked(settings.value("Data/ColorLocator/ShowCoordinates",1).toInt()!=0);layout->addWidget(automatic_);layout->addWidget(show_);
        surface_=new QWidget(this);surface_->setObjectName("locator-surface");surface_->setMinimumSize(160,140);surface_->setMouseTracking(true);surface_->installEventFilter(this);layout->addWidget(surface_,1);coordinates_=new QLabel(this);coordinates_->setObjectName("locator-coordinates");coordinates_->setVisible(show_->isChecked());layout->addWidget(coordinates_);
        connect(scale_,&QComboBox::currentIndexChanged,this,[this](int v){PreferenceSettings().setValue("Data/ColorLocator/Scale",v);surface_->update();});connect(unit_,&QComboBox::currentIndexChanged,this,[this](int v){PreferenceSettings().setValue("Data/ColorLocator/Unit",v);update_label();});connect(automatic_,&QCheckBox::toggled,this,[](bool v){PreferenceSettings().setValue("Data/ColorLocator/AutoScroll",int(v));});connect(show_,&QCheckBox::toggled,this,[this](bool v){PreferenceSettings().setValue("Data/ColorLocator/ShowCoordinates",int(v));coordinates_->setVisible(v);});
        auto* refresh=new QTimer(this);connect(refresh,&QTimer::timeout,this,[this]{if(isVisible()){surface_->update();update_label();}});refresh->start(50);
    }
    ~ColorLocator()override{if(target_)target_->removeEventFilter(this);auto canvas=gesture_;gesture_.clear();if(canvas&&!canvas->document_handoff_ready())try{canvas->cancel_gesture();}catch(...){}}
    void set_canvas(Canvas* canvas){if(target_==canvas)return;const auto serial=++binding_serial_;const QPointer<Canvas> requested(canvas);const QPointer<ColorLocator> self(this);auto previous=gesture_;gesture_.clear();down_={};if(previous)try{previous->cancel_gesture();}catch(...){}if(!self||binding_serial_!=serial||(canvas&&!requested))return;if(target_)target_->removeEventFilter(this);target_=requested;if(target_){target_->installEventFilter(this);center_=cursor_=QPointF(target_->document->data.base.width()/2.,target_->document->data.base.height()/2.);}surface_->update();update_label();}
};
}
