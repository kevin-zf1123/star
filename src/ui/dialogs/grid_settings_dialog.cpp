#include "grid_settings_dialog.hpp"
#include <QButtonGroup>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include "retas/numeric.hpp"
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <limits>

namespace paintman {
GridTextInput::GridTextInput(const QString& text,QWidget* parent):QLineEdit(text,parent){
    connect(this,&QLineEdit::textChanged,this,[this]{
        pending_=true;
        if(!event_depth_)QTimer::singleShot(0,this,[this]{flush();});
    });
}
void GridTextInput::flush(){
    if(!pending_)return;
    pending_=false;const auto notify=changed;if(notify)notify();
}
bool GridTextInput::event(QEvent* event){
    const QPointer<GridTextInput> alive(this);++event_depth_;
    const bool result=QLineEdit::event(event);
    if(!alive)return true;
    --event_depth_;
    if(event->type()==QEvent::FocusOut){const auto notify=blurred;if(notify)notify();if(!alive)return true;}
    if(!event_depth_)flush();
    return !alive||result;
}
void GridTextInput::setText(const QString& value){
    if(text()==value)return;
    {const QSignalBlocker blocker(this);QLineEdit::setText(value);}
    pending_=true;flush();
}
GridNumberEdit::GridNumberEdit(bool integral,double initial,QWidget* parent):QWidget(parent),integral_(integral){
    fallback_=std::clamp(initial,minimum(),maximum());
    auto* layout=new QHBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(2);
    input_=new GridTextInput(QString::number(fallback_,'f',decimals())+suffix(),this);input_->setObjectName("grid-number-input");input_->installEventFilter(this);
    layout->addWidget(input_,1);setFocusProxy(input_);setFocusPolicy(Qt::StrongFocus);
    raw_=static_cast<int>(retas::numeric_detail::binary64(value()*scale()));
    auto* button=new QToolButton(this);button->setObjectName("grid-number-popup-button");button->setArrowType(Qt::DownArrow);
    button->setAccessibleName("打开数值滑杆");layout->addWidget(button);
    connect(button,&QToolButton::clicked,this,[this]{open_popup();});
    input_->changed=[this]{publish();};
    input_->blurred=[this]{
        const auto* next=QApplication::focusWidget();
        if(!next||!next->property("grid-settings-ok").toBool())validate();
    };
}
GridNumberEdit::Number GridNumberEdit::number() const {
    auto text=input_->text();if(text.isEmpty())return {fallback_,false};
    if(!integral_){const auto space=text.indexOf(' ');if(space>=0)text.truncate(space);}
    const auto bytes=text.toLatin1();const char* first=bytes.constData();const char* last=first+bytes.size();
    while(first!=last&&std::isspace(static_cast<unsigned char>(*first)))++first;
    if(first!=last&&*first=='+')++first;
    double parsed{};
    if(integral_){
        const bool negative=first!=last&&*first=='-';if(negative)++first;
        // _atol accepts a digit prefix. Saturate outside the supported int32
        // domain before the UI clamp instead of reproducing CRT overflow.
        while(first!=last&&*first>='0'&&*first<='9'){
            parsed=std::min(parsed*10+(*first-'0'),double(std::numeric_limits<int>::max()));++first;
        }
        if(negative)parsed=-parsed;
    }else{
        const auto result=std::from_chars(first,last,parsed);
        if(result.ec==std::errc::invalid_argument)parsed=0;
        else if(result.ec==std::errc::result_out_of_range){
            // from_chars reports underflow and overflow alike. The native
            // atof path yields zero for underflow, which must clamp low.
            parsed=std::strtod(first,nullptr);
            return {std::clamp(parsed,minimum(),maximum()),false};
        }
        if(std::isnan(parsed))return {fallback_,false};
    }
    return {std::clamp(parsed,minimum(),maximum()),parsed>=minimum()&&parsed<=maximum()};
}
double GridNumberEdit::value() const {return number().value;}
void GridNumberEdit::publish(){const auto notify=edited;if(notify)notify();}
void GridNumberEdit::setValue(double value){
    const auto text=QString::number(std::clamp(value,minimum(),maximum()),'f',decimals())+suffix();
    if(input_->text()==text)return;
    input_->setText(text);
}
void GridNumberEdit::validate(){
    if(!input_->isVisible()||!input_->isEnabled())return;
    const auto parsed=number();if(parsed.valid)return;
    const QPointer<GridNumberEdit> alive(this);setValue(parsed.value);
    if(alive)input_->selectAll();
}
void GridNumberEdit::stepBy(int steps,bool large){
    if(!steps)return;
    const int next=large?(steps>0?(raw_/10+1)*10:((raw_-1)/10)*10):raw_+(steps>0?1:-1);
    apply_raw(next);
}
void GridNumberEdit::apply_raw(int raw){
    raw=std::clamp(raw,static_cast<int>(minimum()*scale()),static_cast<int>(maximum()*scale()));
    if(raw==raw_)return; // Native boundary no-op preserves even invalid raw text.
    raw_=raw;
    const QPointer<GridNumberEdit> alive(this);
    if(track_)track_->update();
    if(alive)setValue(retas::numeric_detail::binary64(double(raw_)/scale()));
}
void GridNumberEdit::open_popup(){
    if(popup_&&popup_->isVisible())return;
    const auto parsed=number();
    if(parsed.valid)raw_=std::clamp(static_cast<int>(retas::numeric_detail::binary64(parsed.value*scale())),
        static_cast<int>(minimum()*scale()),static_cast<int>(maximum()*scale()));
    const QPointer<GridNumberEdit> alive(this);
    if(popup_)delete popup_.data();
    if(!alive)return;
    const QPointer<QFrame> popup(new QFrame(this,Qt::Popup));popup_=popup;dragging_=false;
    popup->setObjectName("grid-number-popup");popup->setFrameStyle(QFrame::StyledPanel|QFrame::Raised);
    popup->setAttribute(Qt::WA_DeleteOnClose);popup->setFocusPolicy(Qt::StrongFocus);popup->installEventFilter(this);
    connect(qApp,&QApplication::focusChanged,popup,[popup](QWidget*,QWidget* next){
        if(popup&&popup->isVisible()&&next&&next!=popup&&!popup->isAncestorOf(next))popup->close();
    });
    auto* layout=new QHBoxLayout(popup);layout->setContentsMargins(3,3,3,3);layout->setSpacing(3);
    auto* track=new QWidget(popup);track_=track;track->setObjectName("grid-number-track");track->setFixedSize(24,84);track->installEventFilter(this);layout->addWidget(track);
    auto* buttons=new QVBoxLayout;buttons->setSpacing(0);
    struct Step {const char* name;const char* text;int direction;bool large;};
    for(const auto& step:{Step{"grid-number-big-up","⇈",1,true},Step{"grid-number-up","↑",1,false},
            Step{"grid-number-down","↓",-1,false},Step{"grid-number-big-down","⇊",-1,true}}){
        auto* button=new QToolButton(popup);button->setObjectName(step.name);button->setText(QString::fromUtf8(step.text));button->setAutoRepeat(true);
        button->setAccessibleName(step.direction>0?(step.large?"大幅增加":"增加"):(step.large?"大幅减少":"减少"));button->installEventFilter(this);buttons->addWidget(button);
        connect(button,&QToolButton::clicked,this,[this,step]{stepBy(step.direction,step.large);});
    }
    layout->addLayout(buttons);popup->adjustSize();if(!alive||!popup)return;
    popup->move(mapToGlobal(QPoint(width()-popup->width(),height())));if(!alive||!popup)return;
    popup->show();if(alive&&popup)popup->setFocus();
}
void GridNumberEdit::track_point(double y){
    if(!std::isfinite(y))return;
    const int position=static_cast<int>(std::clamp(std::trunc(y),-100000.0,100000.0));
    const int low=static_cast<int>(minimum()*scale()),high=static_cast<int>(maximum()*scale());
    apply_raw(low+(high-low)*(74-position)/64);
}
bool GridNumberEdit::eventFilter(QObject* object,QEvent* event){
    const auto* widget=qobject_cast<QWidget*>(object);
    const bool popup_input=popup_&&(object==popup_||(widget&&popup_->isAncestorOf(widget)));
    if((object==track_&&event->type()==QEvent::UngrabMouse)
        ||(object==popup_&&(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate)))dragging_=false;
    if(popup_input&&event->type()==QEvent::KeyPress){
        auto* key=static_cast<QKeyEvent*>(event);const int code=key->key();
        if(code==Qt::Key_Up||code==Qt::Key_Down||code==Qt::Key_PageUp||code==Qt::Key_PageDown){
            stepBy(code==Qt::Key_Up||code==Qt::Key_PageUp?1:-1,code==Qt::Key_PageUp||code==Qt::Key_PageDown);return true;
        }
        if(code==Qt::Key_Escape||code==Qt::Key_Return||code==Qt::Key_Enter)return true;
    }
    if(object==input_&&event->type()==QEvent::KeyPress){
        auto* key=static_cast<QKeyEvent*>(event);const int code=key->key();
        if(code==Qt::Key_Return||code==Qt::Key_Enter||code==Qt::Key_Escape){
            const QPointer<GridNumberEdit> alive(this);if(code!=Qt::Key_Escape)validate();if(alive)window()->setFocus();return true;
        }
        if(!(key->modifiers()&(Qt::ControlModifier|Qt::MetaModifier|Qt::AltModifier))&&code>=Qt::Key_Space&&code<Qt::Key_Escape&&!key->text().isEmpty()){
            for(const auto character:key->text())if((character<QChar('0')||character>QChar('9'))&&(integral_||character!=QChar('.')))return true;
        }
    }
    if(popup_input&&event->type()==QEvent::Wheel){
        auto* wheel=static_cast<QWheelEvent*>(event);if(wheel->angleDelta().y()){
            stepBy(wheel->angleDelta().y()>0?1:-1,wheel->modifiers().testFlag(Qt::ShiftModifier));return true;
        }
    }
    if(object==track_){
        if(event->type()==QEvent::Paint){
            QPainter painter(track_);painter.fillRect(track_->rect(),palette().window());painter.fillRect(QRect(2,10,20,64),palette().base());
            painter.setPen(palette().mid().color());painter.drawRect(QRect(2,10,19,63));
            const int low=static_cast<int>(minimum()*scale()),high=static_cast<int>(maximum()*scale());
            const int y=74-(raw_-low)*64/(high-low);painter.fillRect(QRect(2,y-1,20,3),palette().highlight());return true;
        }
        if(event->type()==QEvent::MouseButtonPress){
            auto* mouse=static_cast<QMouseEvent*>(event);const auto p=mouse->position();
            if(mouse->button()==Qt::LeftButton&&p.x()>=2&&p.x()<22&&p.y()>=10&&p.y()<74){
                dragging_=true;const QPointer<GridNumberEdit> alive(this);track_->grabMouse();if(alive)track_point(p.y());return true;
            }
        }
        if(event->type()==QEvent::MouseMove&&dragging_){track_point(static_cast<QMouseEvent*>(event)->position().y());return true;}
        if(event->type()==QEvent::MouseButtonRelease&&dragging_){
            dragging_=false;if(track_&&QWidget::mouseGrabber()==track_)track_->releaseMouse();return true;
        }
    }
    return QWidget::eventFilter(object,event);
}
GridSettingsDialog::GridSettingsDialog(const retas::GridState& grid,const retas::BaseInfo& page,QWidget* parent)
    :QDialog(parent),page_(page),initial_(retas::grid_settings(grid)){
    setObjectName("grid-settings-dialog");setWindowTitle("网格设置");
    auto* layout=new QVBoxLayout(this);auto* form=new QFormLayout;
    spacing_=new GridNumberEdit(false,retas::grid_spacing_cm(grid),this);spacing_->setObjectName("grid-spacing");
    subdivisions_=new GridNumberEdit(true,grid.subdivisions,this);subdivisions_->setObjectName("grid-subdivisions");
    form->addRow("网格线(&D)：",spacing_);form->addRow("分割数(&S)：",subdivisions_);layout->addLayout(form);
    move_origin_=new QCheckBox("移动原点(&O)",this);move_origin_->setObjectName("grid-move-origin");layout->addWidget(move_origin_);
    auto* anchor_layout=new QGridLayout;anchors_=new QButtonGroup(this);
    struct Button {retas::GridAnchor anchor;const char* label;int row,column;};
    for(const auto& button:{Button{retas::GridAnchor::TopLeft,"左上(&L)",0,0},
            Button{retas::GridAnchor::TopRight,"右上(&T)",0,2},Button{retas::GridAnchor::BottomLeft,"左下(&B)",2,0},
            Button{retas::GridAnchor::BottomRight,"右下(&R)",2,2},Button{retas::GridAnchor::Center,"中心(&C)",1,1}}){
        auto* radio=new QRadioButton(QString::fromUtf8(button.label),this);const int id=static_cast<int>(button.anchor);
        radio->setObjectName(QString("grid-anchor-%1").arg(id));anchors_->addButton(radio,id);anchor_layout->addWidget(radio,button.row,button.column);
    }
    layout->addLayout(anchor_layout);
    if(const auto anchor=retas::matching_grid_anchor(grid,page)){move_origin_->setChecked(true);anchors_->button(static_cast<int>(*anchor))->setChecked(true);}
    // Native initialization leaves all radios enabled even for a custom
    // origin. Only the checkbox handler subsequently changes their enabled state.
    status_=new QLabel(this);status_->setObjectName("grid-settings-status");status_->setWordWrap(true);layout->addWidget(status_);
    buttons_=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,this);layout->addWidget(buttons_);
    buttons_->button(QDialogButtonBox::Ok)->setText("确定");buttons_->button(QDialogButtonBox::Cancel)->setText("取消");
    buttons_->button(QDialogButtonBox::Ok)->setProperty("grid-settings-ok",true);
    connect(buttons_,&QDialogButtonBox::accepted,this,&GridSettingsDialog::accept);
    connect(buttons_,&QDialogButtonBox::rejected,this,&QDialog::reject);
    spacing_->edited=[this]{publish();};subdivisions_->edited=[this]{publish();};
    connect(anchors_,&QButtonGroup::idClicked,this,[this]{publish();});
    connect(move_origin_,&QCheckBox::toggled,this,[this](bool checked){for(auto* button:anchors_->buttons())button->setEnabled(checked);publish();});
}
void GridSettingsDialog::publish(){
    auto settings=initial_;
    const bool move=move_origin_->isChecked();
    const int selected=anchors_->checkedId();
    settings.position=retas::grid_anchor_position(page_,selected<0?retas::GridAnchor::Center:static_cast<retas::GridAnchor>(selected));
    settings.spacing={spacing_->value(),1,page_.dpi};settings.subdivisions=static_cast<int>(subdivisions_->value());
    const QPointer<GridSettingsDialog> alive(this);const auto notify=preview;preview_valid_=false;
    const auto error=notify?notify(settings,move):QString{};
    if(!alive)return;
    preview_valid_=error.isEmpty();status_->setText(error);buttons_->button(QDialogButtonBox::Ok)->setEnabled(preview_valid_);
}
void GridSettingsDialog::accept(){if(preview_valid_)QDialog::accept();}
}
