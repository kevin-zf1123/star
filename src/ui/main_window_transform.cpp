#include "main_window.hpp"
#include "canvas/canvas.hpp"
#include "window_preferences.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <cmath>
#include <numbers>

namespace paintman {
namespace {
using Packet=retas::FloatingTransformPacket;
using Point=retas::FloatingTransformPoint;
using Command=retas::FloatingTransformCommand;
QPointF qt(Point p){return {p.x,p.y};}
Point point(QPointF p){return {p.x(),p.y()};}
Point mid(Point a,Point b){return {(a.x+b.x)/2,(a.y+b.y)/2};}
std::array<Point,8> handles(const Packet& p){
    auto q=p.quad;
    return {q[0],q[1],q[2],q[3],mid(q[0],q[1]),mid(q[1],q[2]),mid(q[2],q[3]),mid(q[3],q[0])};
}
class TransformInput final : public QObject {
public:
    QPointer<Canvas> canvas;
    QPointer<QDialog> dialog;
    std::function<void(QMouseEvent*)> pointer;
    std::function<void()> abort_drag;
    bool eventFilter(QObject* target,QEvent* e)override{
        auto* widget=qobject_cast<QWidget*>(target);
        if(!canvas||!dialog||!widget||widget==dialog||dialog->isAncestorOf(widget)||widget->windowType()==Qt::Popup)return false;
        switch(e->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseMove:case QEvent::MouseButtonRelease:
            if(widget==canvas)pointer(static_cast<QMouseEvent*>(e));
            return true;
        case QEvent::KeyPress:{
            const auto key=static_cast<QKeyEvent*>(e)->key();
            if(key==Qt::Key_Escape)dialog->reject();
            if(key==Qt::Key_Return||key==Qt::Key_Enter)dialog->accept();
            return true;
        }
        case QEvent::MouseButtonDblClick:case QEvent::Wheel:case QEvent::ContextMenu:
        case QEvent::TabletPress:case QEvent::TabletMove:case QEvent::TabletRelease:
        case QEvent::Shortcut:case QEvent::ShortcutOverride:case QEvent::KeyRelease:return true;
        case QEvent::UngrabMouse:if(widget==canvas&&abort_drag)abort_drag();break;
        case QEvent::Close:e->ignore();return true;
        default:break;
        }
        return false;
    }
};
}
void MainWindow::transform_selection(retas::FloatingTransformCommand requested){
    const QPointer<MainWindow> alive(this);
    const QPointer<Canvas> canvas(active_canvas());
    if(!canvas)return;
    const auto owner=canvas->document;
    if(transform_dialog_)return;
    cancel_document_gestures(owner.get());
    if(!alive||!canvas||active_canvas()!=canvas||canvas->document!=owner)return;
    const auto origin=reinterpret_cast<std::uintptr_t>(canvas.data());
    bool accepted=false;
    const auto cleanup=qScopeGuard([&]{
        // Capture rollback also applies if allocating the controls or preview fails.
        try{if(!accepted&&owner->has_floating_transform())owner->cancel_floating_transform();}
        catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}
        if(alive){transform_dialog_.clear();
            try{refresh_document_views(owner.get());}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}}
    });
    const auto result=owner->execute_floating_transform_command(requested,origin);
    if(!result.session_active)return;
    QPointer<QDialog> dialog=new QDialog(this,Qt::Tool);
    const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    transform_dialog_=dialog;dialog->setWindowTitle("浮动选区变换");dialog->setObjectName("transform-dialog");
    auto* form=new QFormLayout(dialog);
    auto* operation=new QComboBox(dialog);operation->addItems({"缩放","旋转"});
    operation->setCurrentIndex(requested==Command::Rotate);form->addRow("操作",operation);
    auto* anchors=new QComboBox(dialog);anchors->addItems({"左上","右上","右下","左下","中心点"});anchors->setCurrentIndex(4);
    form->addRow("基准点",anchors);
    auto* lock=new QCheckBox("锁定宽高比",dialog);form->addRow(lock);
    auto numeric=[&](QString name,QString label,double low,double high,double initial,int decimals){
        auto* value=new QDoubleSpinBox(dialog);value->setObjectName(name);value->setRange(low,high);
        value->setDecimals(decimals);value->setValue(initial);value->setKeyboardTracking(false);form->addRow(label,value);return value;
    };
    auto current=[&]{const auto session=owner->floating_transform();
        return alive&&dialog&&canvas&&canvas->document==owner&&session&&session->state().origin==origin;};
    auto state=[&]{const auto session=owner->floating_transform();
        if(!session)throw std::logic_error("变换会话已结束。");
        return session->state();};
    auto anchor=[&](const Packet& p){return anchors->currentIndex()==4?p.pivot:p.quad[anchors->currentIndex()];};
    std::array<QDoubleSpinBox*,2> pos{numeric("transform-x","X",-1e6,1e6,0,0),numeric("transform-y","Y",-1e6,1e6,0,0)};
    std::array<QDoubleSpinBox*,2> scale{numeric("transform-width","宽度 (%)",-10000,10000,100,2),numeric("transform-height","高度 (%)",-10000,10000,100,2)};
    auto* angle=numeric("transform-angle","角度",-360,360,0,0);
    auto* reverse_row=new QHBoxLayout;form->addRow(reverse_row);
    auto* horizontal=new QPushButton("水平翻转",dialog);auto* vertical=new QPushButton("垂直翻转",dialog);
    reverse_row->addWidget(horizontal);reverse_row->addWidget(vertical);
    auto* message=new QLabel(dialog);message->setWordWrap(true);form->addRow(message);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    const auto start=state().packet;
    auto extent=[](Point a,Point b){return std::hypot(a.x-b.x,a.y-b.y);};
    const auto sx=[&](const Packet& p){return extent(p.quad[0],p.quad[1])/extent(start.quad[0],start.quad[1])*100;};
    const auto sy=[&](const Packet& p){return extent(p.quad[0],p.quad[3])/extent(start.quad[0],start.quad[3])*100;};
    int run_angle=0,shown_angle=0;
    auto sync=[&]{
        if(!current()){if(dialog)dialog->reject();return;}
        const auto p=state().packet;const auto a=anchor(p);
        const QSignalBlocker x(pos[0]),y(pos[1]),w(scale[0]),h(scale[1]),r(angle);
        pos[0]->setValue(a.x);pos[1]->setValue(a.y);scale[0]->setValue(sx(p));scale[1]->setValue(sy(p));angle->setValue(shown_angle);
        for(auto* v:scale)v->setEnabled(operation->currentIndex()==0);angle->setEnabled(operation->currentIndex()==1);
    };
    const auto attempt=[&](auto action){try{if(!current()){if(dialog)dialog->reject();return;}action();if(!current()){if(dialog)dialog->reject();return;}sync();refresh_document_views(owner.get());if(!current()){if(dialog)dialog->reject();return;}message->clear();}
        catch(const std::exception& e){if(dialog)message->setText(QString::fromUtf8(e.what()));}};
    connect(anchors,&QComboBox::currentIndexChanged,dialog,[&]{sync();});
    connect(operation,&QComboBox::currentIndexChanged,dialog,[&](int index){attempt([&]{
        owner->execute_floating_transform_command(index?Command::Rotate:Command::Scale,origin);
        shown_angle=run_angle;
    });});
    for(int i=0;i<2;++i){
        connect(pos[i],&QDoubleSpinBox::editingFinished,dialog,[&,i]{attempt([&]{const auto a=anchor(state().packet);
            const int delta=qRound(pos[i]->value()-(i?a.y:a.x));if(delta)owner->position_floating_transform(i?0:delta,i?delta:0);});});
        connect(scale[i],&QDoubleSpinBox::editingFinished,dialog,[&,i]{attempt([&]{
            const auto p=state().packet;const double current=i?sy(p):sx(p);
            if(std::abs(scale[i]->value()-current)<.005)return;
            const double factor=scale[i]->value()/current;
            auto q=retas::floating_transform_scale_packet(p,i==0||lock->isChecked()?factor:1,i==1||lock->isChecked()?factor:1,anchor(p));
            owner->release_floating_transform_scale(q);run_angle=0;shown_angle=0;
        });});
    }
    auto rotate=[&](const Packet& p,int relative){auto q=retas::floating_transform_rotate_packet(p,relative,p.pivot);
        const int total=(run_angle+relative)%360;
        owner->release_floating_transform_rotate(q,total);run_angle=total;shown_angle=(shown_angle+relative)%360;};
    connect(angle,&QDoubleSpinBox::editingFinished,dialog,[&]{attempt([&]{int d=int(angle->value())-shown_angle;if(d)rotate(state().packet,d);});});
    for(auto* button:{horizontal,vertical})connect(button,&QPushButton::clicked,dialog,[&,button]{attempt([&]{
        owner->execute_floating_transform_command(button==vertical?Command::ReverseVertical:Command::ReverseHorizontal,origin);run_angle=0;
    });});
    int hit=-1,uniform_axis=-1;bool moved=false;Packet initial;QPointF down,last_point;Qt::KeyboardModifiers last_modifiers{};Point fixed;
    TransformInput input;input.canvas=canvas;input.dialog=dialog;
    input.abort_drag=[&]{if(hit<0)return;hit=-1;attempt([&]{owner->preview_floating_transform(initial);});};
    input.pointer=[&](QMouseEvent* e){
        if(e->type()!=QEvent::MouseMove&&e->button()!=Qt::LeftButton)return;
        if(!current()){if(dialog)dialog->reject();return;}
        const auto viewport=canvas->document_to_viewport();
        auto doc=viewport.inverted().map(e->position());
        if(e->type()==QEvent::MouseButtonPress){
            initial=state().packet;down=doc;hit=-1;moved=false;uniform_axis=-1;
            const auto near=[&](Point p){const auto d=viewport.map(qt(p))-e->position();return std::abs(d.x())<=6&&std::abs(d.y())<=6;};
            const auto h=handles(initial);
            for(int i=0;i<8;++i)if(near(h[i])){hit=i;fixed=h[i<4?(i+2)%4:4+(i-4+2)%4];break;}
            if(hit<0&&near(initial.pivot))hit=8;
            if(hit<0){QPolygonF polygon;for(auto p:initial.quad)polygon<<qt(p);if(polygon.containsPoint(doc,Qt::OddEvenFill))hit=9;}
            return;
        }
        if(hit<0)return;
        const bool release=e->type()==QEvent::MouseButtonRelease;const int handle=hit;
        if(release){hit=-1;if(!moved)return;doc=last_point;}else{moved=true;last_point=doc;last_modifiers=e->modifiers();}
        const auto modifiers=last_modifiers;
        attempt([&]{
            const auto d=doc-down;
            if(handle==9||handle==8){
                const int dx=qRound(d.x()),dy=qRound(d.y());
                if(release){
                    if(handle==9)owner->position_floating_transform(dx,dy);
                    else owner->position_floating_transform(0,0,point(qt(initial.pivot)+d));
                }else{
                    auto p=initial;if(handle==9)p=retas::floating_transform_translate_packet(initial,dx,dy);else p.pivot=point(qt(initial.pivot)+d);
                    owner->preview_floating_transform(p);
                }
            }else if(operation->currentIndex()==1){
                const auto pivot=qt(initial.pivot);const auto a=doc-pivot,b=down-pivot;
                int degrees=int((std::atan2(a.y(),a.x())-std::atan2(b.y(),b.x()))*180/std::numbers::pi);
                if(modifiers&Qt::ShiftModifier)degrees=degrees/45*45;
                if(release)rotate(initial,degrees);
                else {auto preview=retas::floating_transform_rotate_packet(initial,degrees,initial.pivot);preview.angle=(run_angle+degrees)%360;owner->preview_floating_transform(preview);}
            }else{
                const auto a=doc-qt(fixed),b=down-qt(fixed);
                double x=(handle==4||handle==6||b.x()==0)?1:a.x()/b.x(),y=(handle==5||handle==7||b.y()==0)?1:a.y()/b.y();
                if(lock->isChecked()!=modifiers.testFlag(Qt::ShiftModifier)){
                    if(uniform_axis<0)uniform_axis=(handle==4||handle==6)?1:(handle==5||handle==7)?0:d.y()<d.x()?1:0;
                    const double factor=uniform_axis?y:x;x=y=factor;
                }else uniform_axis=-1;
                auto p=retas::floating_transform_scale_packet(initial,x,y,fixed);
                if(release){owner->release_floating_transform_scale(p);run_angle=0;shown_angle=0;}
                else owner->preview_floating_transform(p);
            }
        });
    };
    auto closed=[&]{
        if(dialog)dialog->reject();
    };
    connect(canvas,&QObject::destroyed,dialog,closed);
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    bind_dialog_position(*dialog,"TransformDlg");
    sync();refresh_document_views(owner.get());
    if(!current())return;
    QEventLoop loop;connect(dialog,&QDialog::finished,&loop,&QEventLoop::quit);connect(dialog,&QObject::destroyed,&loop,&QEventLoop::quit);
    qApp->installEventFilter(&input);const auto clear=qScopeGuard([&]{qApp->removeEventFilter(&input);});
    dialog->show();if(dialog&&dialog->isVisible())loop.exec();
    if(current()&&dialog->result()==QDialog::Accepted){
        owner->accept_floating_transform();accepted=true;
    }
}
}
