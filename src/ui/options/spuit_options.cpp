#include "spuit_options.hpp"
#include <QButtonGroup>
#include <QLabel>
#include <QRadioButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <limits>
namespace paintman {
SpuitOptions::SpuitOptions(QWidget* parent):QWidget(parent){
    setObjectName("spuit-options");
    bool ok{};const auto value=PreferenceSettings().value("Tool/SpuitTool/GetFrom",1).toLongLong(&ok);
    if(ok&&value>=std::numeric_limits<std::int32_t>::min()&&value<=std::numeric_limits<std::int32_t>::max())settings_.get_from=std::int32_t(value);
    auto* layout=new QVBoxLayout(this);layout->addWidget(new QLabel("取样来源"));sources_=new QButtonGroup(this);
    // Original Chinese resource 395 maps these controls to 1,0,2,3.
    for(const auto& source:std::initializer_list<std::pair<int,const char*>>{{1,"选择中平面色"},{0,"顶层平面色"},{2,"显示上的色"},{3,"透光台的色"}}){
        auto* button=new QRadioButton(QString::fromUtf8(source.second));button->setObjectName(QString("spuit-source-%1").arg(source.first));
        sources_->addButton(button,source.first);layout->addWidget(button);
    }
    auto* note=new QLabel("按住并移动连续取色。Shift 临时从灯箱取色，松开 Shift 后恢复所选来源。");note->setWordWrap(true);layout->addWidget(note);layout->addStretch();
    connect(sources_,&QButtonGroup::idClicked,this,[this](int id){settings_.get_from=id;publish();});
    refresh_controls();
}
void SpuitOptions::refresh_controls(){
    const QSignalBlocker group(sources_);sources_->setExclusive(false);
    for(auto* button:sources_->buttons()){const QSignalBlocker blocker(button);button->setChecked(sources_->id(button)==settings_.get_from);}
    sources_->setExclusive(true);
}
void SpuitOptions::persist()const{PreferenceSettings().setValue("Tool/SpuitTool/GetFrom",settings_.get_from);}
void SpuitOptions::publish(){persist();const auto notify=changed;if(notify)notify();}
void SpuitOptions::set_settings(retas::SpuitSettings settings){settings_=settings;refresh_controls();persist();}
int SpuitOptions::option_state(std::uint32_t id)const{return id==2504?1:2;}
retas::CommandOutcome SpuitOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    // Keep invalid persisted integers visible to the execution gate. The
    // recovered cycler wraps exactly 3; avoid signed overflow on corrupt data.
    if(settings_.get_from==std::numeric_limits<std::int32_t>::max())return {true,false,{}};
    settings_.get_from=settings_.get_from==3?0:settings_.get_from+1;
    refresh_controls();publish();return {true,true,{}};
}
}
