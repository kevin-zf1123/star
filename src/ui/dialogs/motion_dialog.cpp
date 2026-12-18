#include "retas/capacity.hpp"
#include "motion_dialog.hpp"
#include "../preference_settings.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <cmath>
namespace paintman {
retas::MotionCheckSettings motion_preferences(){
    PreferenceSettings settings;retas::MotionCheckSettings defaults;auto archive=retas::store_motion_check_preferences(defaults);
    for(auto& record:archive){const auto key="Data/MotionCheckDlg/"+QString::fromLatin1(reinterpret_cast<const char*>(record.label.data()),int(record.label.size()));
        if(!settings.contains(key))continue;const auto value=settings.value(key);if(record.payload.size()==8)record.payload=retas::pref_f64_payload(value.toDouble());else if(record.payload.size()==2){retas::Writer w;w.u16(value.toUInt());record.payload=w.data;}else record.payload=retas::pref_i32_payload(std::int32_t(value.toUInt()));}
    return retas::load_motion_check_preferences(archive);
}
void save_motion_preferences(const retas::MotionCheckSettings& value){
    PreferenceSettings settings;for(const auto& record:retas::store_motion_check_preferences(value)){const auto key="Data/MotionCheckDlg/"+QString::fromLatin1(reinterpret_cast<const char*>(record.label.data()),int(record.label.size()));retas::Reader reader(record.payload);if(record.payload.size()==8)settings.setValue(key,reader.f64());else if(record.payload.size()==2)settings.setValue(key,reader.u16());else settings.setValue(key,reader.i32());}flush_native_preferences();
}
bool edit_motion_preferences(QWidget* parent){
    auto value=motion_preferences();QPointer<QDialog> dialog=new QDialog(parent);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("motion-settings");dialog->setWindowTitle("动检设置");auto* form=new QFormLayout(dialog);
    auto* scale=new QDoubleSpinBox;scale->setObjectName("motion-scale");scale->setRange(.1,10000);scale->setValue(value.scale);form->addRow("缩放 %",scale);
    const auto integer=[&](const char* key,const char* label,int initial,int low,int high){auto* box=new QSpinBox;box->setObjectName("motion-"+QString(key));box->setRange(low,high);box->setValue(initial);form->addRow(label,box);return box;};
    auto* fps=integer("fps","帧率（0:30 / 1:25 / 2:24 / 3:12 / 4:10 / 5:8）",value.fps_index,0,5);auto* pause_time=integer("pause-time","循环暂停秒数",value.pause_time,0,3600);auto* bank=integer("score-layer","摄影表图层（1 原画，2 动画）",value.show_score_layer,1,2);
    QObject::connect(scale,&QDoubleSpinBox::valueChanged,dialog,[&](double next){value.scale=next;});
    QObject::connect(fps,&QSpinBox::valueChanged,dialog,[&](int next){value.fps_index=next;});
    QObject::connect(pause_time,&QSpinBox::valueChanged,dialog,[&](int next){value.pause_time=next;});
    QObject::connect(bank,&QSpinBox::valueChanged,dialog,[&](int next){value.show_score_layer=std::uint16_t(next);});
    for(auto [label,slot]:std::initializer_list<std::pair<const char*,std::int32_t*>>{{"循环后暂停",&value.pause},{"显示灯箱",&value.show_light_table},{"仅选区",&value.selected_area},{"显示语音",&value.show_voice},{"播放声音",&value.play_sound},{"暗化",&value.darken},{"显示阴影层",&value.show_shadow_layer},{"显示全部范围",&value.show_all}}){auto* box=new QCheckBox(label);box->setChecked(*slot!=0);form->addRow(box);QObject::connect(box,&QCheckBox::toggled,dialog,[slot](bool checked){*slot=int(checked);});}
    auto* background=new QLineEdit(QString::number(value.background,16)),*blank=new QLineEdit(QString::number(value.blank_color,16));form->addRow("背景颜色 BBGGRR",background);form->addRow("空白颜色 BBGGRR",blank);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);form->addRow(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog)return false;bool valid{};value.background=background->text().toUInt(&valid,16);if(!valid)throw std::invalid_argument("动检背景颜色无效");value.blank_color=blank->text().toUInt(&valid,16);if(!valid)throw std::invalid_argument("动检空白颜色无效");save_motion_preferences(value);return true;
}
MotionDialog::MotionDialog(std::function<MotionDisplayFrame(std::int64_t,std::span<const int>)> tick,std::function<void()> close,std::uint32_t blank,QWidget* parent,double scale):QDialog(parent),scale_(scale),tick_(std::move(tick)),close_(std::move(close)),blank_color_(blank){
    setObjectName("motion-playback");setWindowTitle("动检");auto* layout=new QVBoxLayout(this);image_=new QLabel;image_->setObjectName("motion-image");image_->setAlignment(Qt::AlignCenter);layout->addWidget(image_,1);caption_=new QLabel;layout->addWidget(caption_);auto* controls=new QHBoxLayout;layout->addLayout(controls);
    for(auto [text,command]:std::initializer_list<std::pair<const char*,int>>{{"上一帧",3},{"播放／暂停",32},{"下一帧",4},{"退出",27}}){auto* button=new QPushButton(text);controls->addWidget(button);connect(button,&QPushButton::clicked,this,[this,command]{commands_.push_back(command);advance();});}
    timer_=new QTimer(this);timer_->setInterval(10);connect(timer_,&QTimer::timeout,this,&MotionDialog::advance);clock_.start();timer_->start();resize(900,700);
}
void MotionDialog::place_on_preferred_monitor(){const auto screens=QApplication::screens();int index=PreferenceSettings().value("PrefInfo/MotionCheckMonitor",0).toInt();if(index<0||index>=screens.size())index=0;if(screens.isEmpty())return;winId();windowHandle()->setScreen(screens[index]);setGeometry(screens[index]->geometry());setWindowState(windowState()|Qt::WindowFullScreen);}
void MotionDialog::advance(){
    const QPointer<MotionDialog> alive(this);try{auto commands=std::exchange(commands_,{});const auto tick=tick_;const auto event=tick(clock_.elapsed(),commands);if(!alive)return;if(event.exited){accept();return;}caption_->setText(event.caption);
        if(event.frame&&(event.frame!=displayed_||event.blank!=blank_)){const auto& raster=*event.frame;QImage image(raster.width,raster.height,QImage::Format_RGB32);if(image.isNull())throw std::bad_alloc();for(int y=0;y<raster.height;++y){auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<raster.width;++x){const auto p=raster.pixel(x,y);row[x]=event.blank?qRgb(blank_color_&255,(blank_color_>>8)&255,(blank_color_>>16)&255):qRgb(p.r>>8,p.g>>8,p.b>>8);}}if(scale_>100){const double width=image.width()*scale_/100,height=image.height()*scale_/100;if(!std::isfinite(width)||!std::isfinite(height)||width>retas::capacity::extent||height>retas::capacity::extent)throw std::length_error("动检显示尺寸超出范围");image=image.scaled(int(width),int(height),Qt::IgnoreAspectRatio,Qt::FastTransformation);if(image.isNull())throw std::bad_alloc();}image_->setPixmap(QPixmap::fromImage(image));displayed_=event.frame;blank_=event.blank;}
    }catch(const std::exception& e){if(alive){failed_=true;timer_->stop();QMessageBox::warning(this,"动检失败",QString::fromUtf8(e.what()));if(alive)reject();}}
}
void MotionDialog::keyPressEvent(QKeyEvent* event){int command=0;switch(event->key()){case Qt::Key_Escape:command=27;break;case Qt::Key_Space:command=32;break;case Qt::Key_Left:command=3;break;case Qt::Key_Right:command=4;break;case Qt::Key_Home:command=5;break;case Qt::Key_End:command=6;break;default:QDialog::keyPressEvent(event);return;}commands_.push_back(command);advance();event->accept();}
void MotionDialog::done(int result){
    if(closed_||closing_)return;closing_=true;const QPointer<MotionDialog> alive(this);const auto reset=qScopeGuard([alive]{if(alive)alive->closing_=false;});timer_->stop();const auto close=close_;
    if(!failed_)try{close();}catch(const std::exception& e){if(alive)QMessageBox::warning(alive,"保存动检偏好失败",QString::fromUtf8(e.what()));return;}
    if(!alive)return;closed_=true;QDialog::done(result);
}
}
