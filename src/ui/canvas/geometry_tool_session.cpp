#include "../main_window.hpp"
#include "../window_preferences.hpp"
#include "retas/numeric.hpp"
#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QSpinBox>
#include <cmath>

namespace paintman {
namespace {
retas::FramePoint rounded(QPointF p){
    const auto x=retas::legacy_rt_double_to_int(p.x()),y=retas::legacy_rt_double_to_int(p.y());
    if(!x||!y)throw std::invalid_argument("画框或消失点坐标超出范围");return {*x,*y};
}
QPointF qt(retas::FramePoint p){return {double(p.x),double(p.y)};}
class GeometryInput final : public QObject {
public:
    QPointer<Canvas> canvas;QPointer<QDialog> dialog;
    std::function<void(QMouseEvent*)> pointer;
    bool eventFilter(QObject* target,QEvent* event)override{
        auto* widget=qobject_cast<QWidget*>(target);
        if(!canvas||!dialog||!widget||widget==dialog||dialog->isAncestorOf(widget)||widget->windowType()==Qt::Popup)return false;
        switch(event->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseMove:case QEvent::MouseButtonRelease:
            if(widget==canvas)pointer(static_cast<QMouseEvent*>(event));return true;
        case QEvent::KeyPress:{const auto key=static_cast<QKeyEvent*>(event)->key();if(key==Qt::Key_Escape)dialog->reject();else if(key==Qt::Key_Return||key==Qt::Key_Enter)dialog->accept();return true;}
        case QEvent::ShortcutOverride:event->accept();return true;
        case QEvent::Close:event->ignore();return true;
        case QEvent::MouseButtonDblClick:case QEvent::Wheel:case QEvent::ContextMenu:
        case QEvent::TabletPress:case QEvent::TabletMove:case QEvent::TabletRelease:
        case QEvent::Shortcut:case QEvent::KeyRelease:return true;
        case QEvent::UngrabMouse:if(widget==canvas)dialog->reject();break;
        default:break;
        }
        return false;
    }
};
}
void MainWindow::edit_geometry_tool(bool vanishing){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
    if(!canvas||canvas->modal_tool_overlay)return;
    const auto owner=canvas->document;
    cancel_document_gestures(owner.get());
    if(!alive||!canvas||canvas->document!=owner||active_canvas()!=canvas)return;
    const auto& data=owner->data;const auto* plane=data.active_plane();
    if(!plane||data.current_layer<0)return;
    const auto li=std::size_t(data.current_layer),pi=std::size_t(data.layers[li].current_plane);
    const bool camera=plane->family==0x40002008;
    if(vanishing){if(data.layers[li].family!=0x40020000||plane->family!=0x40000080)throw std::invalid_argument("请选择消失点图层的消失点平面。");}
    else if(data.layers[li].family!=0x40001000||(!camera&&plane->family!=0x40001008))throw std::invalid_argument("请选择画框图层的原点或摄影画框平面。");
    if(!canvas->native_tool_view_supported())throw std::invalid_argument("画框和消失点编辑需要整数滚动的原生画布视图。");
    bool accepted=false;
    const auto cleanup=qScopeGuard([&]{
        if(canvas)canvas->modal_tool_overlay={};
        try{if(!accepted){if(vanishing&&owner->has_vanishing_point_move())owner->cancel_vanishing_point_move();if(!vanishing&&owner->has_frame_move())owner->cancel_frame_move();}}
        catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}
        if(alive)try{refresh_document_views(owner.get());}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}
    });
    if(vanishing)owner->begin_vanishing_point_move({li,pi});else owner->begin_frame_move({li,pi});
    QPointer<QDialog> dialog=new QDialog(this,Qt::Tool);const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName(vanishing?"vanishing-move-dialog":"frame-move-dialog");dialog->setWindowTitle(vanishing?"消失点移动":"画框移动");
    if(vanishing)bind_dialog_position(*dialog,"TanishingPointDlg");
    auto* form=new QFormLayout(dialog);auto* message=new QLabel(dialog);message->setWordWrap(true);
    std::function<void()> sync=[]{},validate_projection=[]{};
    const auto current=[&]{return alive&&canvas&&dialog&&canvas->document==owner&&(vanishing?owner->has_vanishing_point_move():owner->has_frame_move());};
    const auto attempt=[&](auto action){try{if(!current()){if(dialog)dialog->reject();return;}action();if(!current())return;validate_projection();sync();canvas->update();message->clear();}
        catch(const std::exception& e){if(dialog)message->setText(QString::fromUtf8(e.what()));}};
    if(vanishing){
        auto* step=new QComboBox(dialog);step->setObjectName("vanishing-move-angle-step");for(int n:{1,5,10,15,30})step->addItem(QString::number(n),n);form->addRow("角度间隔",step);
        auto* opacity=new QSpinBox(dialog);opacity->setObjectName("vanishing-move-opacity");opacity->setRange(0,100);form->addRow("不透明度",opacity);
        auto* color=new QPushButton("选择颜色…",dialog);color->setObjectName("vanishing-move-color");form->addRow("参考线颜色",color);
        sync=[&,step,opacity]{const auto p=owner->vanishing_point_move()->state().parameters;const QSignalBlocker a(step),b(opacity);step->setCurrentIndex(step->findData(p.angle_step));opacity->setValue(p.opacity);};
        connect(step,&QComboBox::currentIndexChanged,dialog,[&,step]{attempt([&]{auto p=owner->vanishing_point_move()->state().parameters;p.angle_step=step->currentData().toInt();owner->apply_vanishing_point_parameters(p);});});
        connect(opacity,&QSpinBox::valueChanged,dialog,[&,opacity]{attempt([&]{auto p=owner->vanishing_point_move()->state().parameters;p.opacity=opacity->value();owner->apply_vanishing_point_parameters(p);});});
        connect(color,&QPushButton::clicked,dialog,[&]{attempt([&]{auto p=owner->vanishing_point_move()->state().parameters;const auto chosen=QColorDialog::getColor(QColor(p.color&255,(p.color>>8)&255,(p.color>>16)&255),dialog);if(!chosen.isValid())return;p.color=(p.color&0xff000000u)|unsigned(chosen.red())|(unsigned(chosen.green())<<8)|(unsigned(chosen.blue())<<16);owner->apply_vanishing_point_parameters(p);});});
    }else{
        std::array<QDoubleSpinBox*,2> position{};std::array<QComboBox*,2> units{};
        for(int i=0;i<2;++i){auto* row=new QHBoxLayout;position[i]=new QDoubleSpinBox(dialog);position[i]->setObjectName(QString("frame-move-position-%1").arg(i));position[i]->setRange(-1000000,1000000);position[i]->setDecimals(4);position[i]->setKeyboardTracking(false);units[i]=new QComboBox(dialog);for(const auto name:{"像素","厘米","毫米","英寸"})units[i]->addItem(name);row->addWidget(position[i]);row->addWidget(units[i]);form->addRow(i?"Y":"X",row);}
        auto* scale=new QDoubleSpinBox(dialog);scale->setObjectName("frame-move-scale");scale->setRange(10,1000);scale->setDecimals(4);scale->setKeyboardTracking(false);scale->setEnabled(camera);form->addRow("缩放 %",scale);
        auto* angle=new QDoubleSpinBox(dialog);angle->setObjectName("frame-move-angle");angle->setRange(-180,180);angle->setDecimals(4);angle->setKeyboardTracking(false);angle->setEnabled(camera);form->addRow("角度",angle);
        sync=[&,position,units,scale,angle]{const auto p=owner->frame_move()->state().settings;for(int i=0;i<2;++i){const QSignalBlocker a(position[i]),b(units[i]);position[i]->setValue(p.position[i].value);units[i]->setCurrentIndex(p.position[i].unit);}const QSignalBlocker a(scale),b(angle);scale->setValue(p.scale);angle->setValue(p.angle);};
        const auto apply=[&,position,units,scale,angle]{attempt([&]{auto p=owner->frame_move()->state().settings;for(int i=0;i<2;++i){p.position[i].value=position[i]->value();p.position[i].unit=units[i]->currentIndex();}if(camera){p.scale=scale->value();p.angle=angle->value();}owner->apply_frame_settings(p);});};
        for(int i=0;i<2;++i){connect(position[i],&QDoubleSpinBox::editingFinished,dialog,apply);connect(units[i],&QComboBox::currentIndexChanged,dialog,apply);}connect(scale,&QDoubleSpinBox::editingFinished,dialog,apply);connect(angle,&QDoubleSpinBox::editingFinished,dialog,apply);
        auto* presets=new QComboBox(dialog);presets->addItems({"左上","左下","居中","右上","右下"});form->addRow("对齐位置",presets);auto* apply_preset=new QPushButton("应用对齐",dialog);apply_preset->setObjectName("frame-move-preset");form->addRow(apply_preset);connect(apply_preset,&QPushButton::clicked,dialog,[&,presets]{attempt([&]{owner->apply_frame_preset(static_cast<retas::FramePreset>(presets->currentIndex()));});});
    }
    auto* help=new QLabel(vanishing?"空白处添加消失点，拖动已有点，Alt 点击删除。确认保存本次编辑，取消还原。":"拖动画框内部移动；摄影画框可拖动角点缩放、在外部拖动旋转，Shift 以 45° 为步长。确认保存本次编辑。");help->setWordWrap(true);form->addRow(help);form->addRow(message);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    const auto viewport=canvas->document_to_viewport();const auto size=canvas->size();bool dragging=false;
    const auto view_point=[&](retas::FramePoint p){return rounded(viewport.map(qt(p)));};
    const auto centers=[&]{auto result=retas::vanishing_point_pixels(owner->vanishing_point_move()->state().parameters,owner->data.base.dpi);for(auto& p:result)p=view_point(p);return result;};
    validate_projection=[&]{if(vanishing)(void)centers();else for(const auto p:owner->frame_move()->state().geometry.corners)(void)view_point(p);};
    validate_projection();
    canvas->modal_tool_overlay=[&,canvas](QPainter& painter){if(!current())return;try{painter.resetTransform();painter.setClipRect(canvas->drawable_rect());painter.setPen(QPen(Qt::black,1));painter.setBrush(Qt::white);
        if(vanishing){const auto p=owner->vanishing_point_move()->state().parameters;auto points=centers();for(std::size_t i=0;i<points.size();++i){painter.setBrush(p.points[i].selected?Qt::black:Qt::white);painter.drawRect(QRectF(qt(points[i])-QPointF(4,4),QSizeF(8,8)));}}
        else{QPolygonF polygon;for(const auto p:owner->frame_move()->state().geometry.corners)polygon<<qt(view_point(p));painter.setBrush(Qt::NoBrush);painter.drawPolygon(polygon);if(camera){painter.setBrush(Qt::white);for(const auto p:polygon)painter.drawRect(QRectF(p-QPointF(4,4),QSizeF(8,8)));}}
        }catch(const std::exception&){QMetaObject::invokeMethod(dialog,&QDialog::reject,Qt::QueuedConnection);}
    };
    GeometryInput input;input.canvas=canvas;input.dialog=dialog;
    input.pointer=[&](QMouseEvent* e){
        if(e->type()!=QEvent::MouseMove&&e->button()!=Qt::LeftButton)return;
        attempt([&]{if(canvas->document_to_viewport()!=viewport||canvas->size()!=size){dialog->reject();return;}
            const auto raw=retas::truncate_view_point(e->position().x(),e->position().y());const retas::FramePoint view{raw.x,raw.y};const auto world=rounded(canvas->tool_document_point(qt(view)));
            if(e->type()==QEvent::MouseButtonPress){
                if(dragging)return;
                if(vanishing){owner->begin_vanishing_point_drag_projected({view,world},centers(),e->modifiers().testFlag(Qt::AltModifier));dragging=true;}
                else {std::array<retas::FramePoint,4> corners;const auto geometry=owner->frame_move()->state().geometry;for(int i=0;i<4;++i)corners[i]=view_point(geometry.corners[i]);const auto hit=retas::hit_frame_move(corners,view,camera);if(!hit)return;const auto pivot=view_point(retas::frame_parameters(owner->data,{li,pi}).point);owner->begin_frame_drag({*hit,view,world,pivot});dragging=true;}
            }else if(dragging&&e->type()==QEvent::MouseMove){if(vanishing)owner->update_vanishing_point_drag({view,world});else owner->update_frame_drag(view,world,e->modifiers().testFlag(Qt::ShiftModifier));}
            else if(dragging&&e->type()==QEvent::MouseButtonRelease){if(vanishing)owner->release_vanishing_point_drag();else owner->release_frame_drag();dragging=false;}
        });
    };
    connect(canvas,&QObject::destroyed,dialog,&QDialog::reject);
    sync();canvas->update();QEventLoop loop;connect(dialog,&QDialog::finished,&loop,&QEventLoop::quit);connect(dialog,&QObject::destroyed,&loop,&QEventLoop::quit);
    qApp->installEventFilter(&input);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&input);if(canvas)canvas->modal_tool_overlay={};});
    dialog->show();if(dialog&&dialog->isVisible())loop.exec();
    if(current()&&dialog->result()==QDialog::Accepted){if(dragging){if(vanishing)owner->release_vanishing_point_drag();else owner->release_frame_drag();}if(vanishing)owner->accept_vanishing_point_move("移动消失点");else owner->accept_frame_move("移动画框");accepted=true;}
}
}
