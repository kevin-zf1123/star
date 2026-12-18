#include "preference_file_dialog.hpp"
#include "pressure_dialog.hpp"
#include "retas/document.hpp"
#include "../platform_paths.hpp"
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QPointer>
#include <QVBoxLayout>
#include <algorithm>
#include <fstream>

namespace paintman {
PressureCurveEditor::PressureCurveEditor(std::shared_ptr<retas::PressureSetting> s,QWidget* parent):QWidget(parent),setting_(std::move(s)){
    if(!setting_)throw std::invalid_argument("Missing pressure setting");
    (void)retas::rebuild_pressure_setting(*setting_);setObjectName("pressure-curve");setMinimumSize(320,320);setMouseTracking(true);
}
QRectF PressureCurveEditor::area() const{return QRectF(rect()).adjusted(24,24,-24,-24);}
QPointF PressureCurveEditor::project(retas::PressureControlPoint p) const{const auto r=area();return {r.left()+p.x*r.width()/255,r.bottom()-p.y*r.height()/255};}
retas::PressureControlPoint PressureCurveEditor::unproject(QPointF p) const{const auto r=area();return {std::clamp(int((p.x()-r.left())*255/r.width()),0,255),std::clamp(int((r.bottom()-p.y())*255/r.height()),0,255)};}
int PressureCurveEditor::hit(QPointF p) const{for(int i=0;i<setting_->count;++i){const auto c=project(setting_->points[i]);if(QRectF(c-QPointF(10,10),QSizeF(20,20)).contains(p))return i;}return -1;}
void PressureCurveEditor::set_setting(const retas::PressureSetting& value){(void)retas::rebuild_pressure_setting(value);*setting_=value;selected_=-1;deleting_=false;update();if(changed)changed();}
void PressureCurveEditor::publish(retas::PressureSetting value){*setting_=retas::rebuild_pressure_setting(std::move(value));update();if(changed)changed();}
void PressureCurveEditor::paintEvent(QPaintEvent*){
    QPainter p(this);p.setRenderHint(QPainter::Antialiasing);const auto r=area();p.fillRect(r,Qt::white);p.setPen(QColor(210,210,210));
    for(int i=0;i<=4;++i){p.drawLine(QPointF(r.left()+i*r.width()/4,r.top()),QPointF(r.left()+i*r.width()/4,r.bottom()));p.drawLine(QPointF(r.left(),r.top()+i*r.height()/4),QPointF(r.right(),r.top()+i*r.height()/4));}
    const auto& s=*setting_;p.setPen(QColor(225,130,170));
    if(s.count==3){p.drawLine(project(s.points[0]),project(s.points[1]));p.drawLine(project(s.points[1]),project(s.points[2]));}
    if(s.count==4){p.drawLine(project(s.points[0]),project(s.points[1]));p.drawLine(project(s.points[2]),project(s.points[3]));}
    // Display the actual table as well as editable points: imported tables are
    // independent of their metadata until the next explicit curve edit.
    QPainterPath path;path.moveTo(project({0,s.table[0]}));for(int i=1;i<256;++i)path.lineTo(project({i,s.table[i]}));
    p.setPen(QPen(QColor(30,95,190),2));p.drawPath(path);
    for(int i=0;i<s.count;++i){p.setBrush(i==selected_?(deleting_?Qt::red:Qt::yellow):Qt::white);p.setPen(Qt::black);p.drawEllipse(project(s.points[i]),4,4);}
}
void PressureCurveEditor::mousePressEvent(QMouseEvent* e){
    if(e->button()!=Qt::LeftButton||!area().contains(e->position()))return;
    const QPointer<PressureCurveEditor> alive(this);selected_=hit(e->position());deleting_=false;
    if(selected_<0&&setting_->count<4){auto next=*setting_;const auto point=unproject(e->position());next.points[next.count++]=point;
        std::stable_sort(next.points.begin(),next.points.begin()+next.count,[](auto a,auto b){return a.x<b.x;});publish(next);if(!alive)return;selected_=hit(e->position());}
    update();e->accept();
}
void PressureCurveEditor::mouseMoveEvent(QMouseEvent* e){
    if(selected_<0||!(e->buttons()&Qt::LeftButton)){setCursor(hit(e->position())>=0?Qt::SizeAllCursor:Qt::ArrowCursor);return;}
    deleting_=selected_>0&&selected_<setting_->count-1&&!area().adjusted(-40,-40,40,40).contains(e->position());
    if(deleting_){setCursor(Qt::ForbiddenCursor);update();return;}
    auto next=*setting_;auto point=unproject(e->position());
    if(selected_==0)point.x=std::min(point.x,next.points[next.count-1].x);
    else if(selected_==next.count-1)point.x=std::max(point.x,next.points[0].x);
    next.points[selected_]=point;setCursor(Qt::SizeAllCursor);publish(next);e->accept();
}
void PressureCurveEditor::mouseReleaseEvent(QMouseEvent* e){
    if(e->button()!=Qt::LeftButton)return;const QPointer<PressureCurveEditor> alive(this);
    if(selected_>0&&selected_<setting_->count-1&&deleting_){auto next=*setting_;for(int i=selected_;i<next.count-1;++i)next.points[i]=next.points[i+1];--next.count;
        std::stable_sort(next.points.begin(),next.points.begin()+next.count,[](auto a,auto b){return a.x<b.x;});publish(next);if(!alive)return;}
    selected_=-1;deleting_=false;setCursor(Qt::ArrowCursor);update();e->accept();
}
PressureDialog::PressureDialog(std::shared_ptr<retas::PressureSetting> s,QWidget* parent):QDialog(parent){
    setObjectName("pressure-setting-dialog");setWindowTitle("笔压设置");auto* layout=new QVBoxLayout(this);
    layout->addWidget(new QLabel("单击添加控制点；拖动调整；将内部点拖出边框删除。",this));curve_=new PressureCurveEditor(std::move(s),this);layout->addWidget(curve_);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Close,this);layout->addWidget(buttons);
    auto* load=buttons->addButton("导入…",QDialogButtonBox::ActionRole);load->setObjectName("pressure-import");
    auto* save=buttons->addButton("导出…",QDialogButtonBox::ActionRole);save->setObjectName("pressure-export");
    auto* reset=buttons->addButton("重置",QDialogButtonBox::ResetRole);reset->setObjectName("pressure-reset");
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::accept);
    connect(reset,&QPushButton::clicked,this,[this]{curve_->set_setting(retas::PressureSetting{});});
    connect(load,&QPushButton::clicked,this,[this]{const auto path=preference_open_file("General",this,"导入笔压曲线");if(path.isEmpty())return;try{import_file(path);}catch(const std::exception& e){QMessageBox::warning(this,"导入失败",QString::fromUtf8(e.what()));}});
    connect(save,&QPushButton::clicked,this,[this]{const auto path=preference_save_file("General",this,"导出笔压曲线");if(path.isEmpty())return;try{export_file(path);}catch(const std::exception& e){QMessageBox::warning(this,"导出失败",QString::fromUtf8(e.what()));}});
}
void PressureDialog::import_file(const QString& path){std::ifstream f(native_path(path),std::ios::binary);retas::Bytes bytes(292);if(!f.read(reinterpret_cast<char*>(bytes.data()),292))throw std::runtime_error("笔压文件不足 292 字节。");curve_->set_setting(retas::decode_pressure_setting(bytes));}
void PressureDialog::export_file(const QString& path) const{retas::write_file_atomic(native_path(path),retas::encode_pressure_setting(curve_->setting()));}
}
