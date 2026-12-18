#include "select_lasso_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <algorithm>
#include <limits>

namespace paintman {
SelectLassoOptions::SelectLassoOptions(QWidget* parent):QWidget(parent){
    setObjectName("select-lasso-options");
    PreferenceSettings saved;saved.beginGroup("Tool/SelectLassoTool");
    const auto integer=[&](const char* key,int fallback){bool ok{};const auto value=saved.value(key,fallback).toLongLong(&ok);
        return ok?std::int32_t(std::clamp<qlonglong>(value,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    settings_.create_type=integer("CreateType",0);settings_.move_image=integer("MoveImage",0);settings_.validation_mode=integer("ShrinkType",0);
    settings_.expand_on=integer("ExpandOn",0);settings_.expand_mm=saved.value("ExpandDistMm",0.2).toDouble();settings_.expand_px=integer("ExpandDistPx",2);settings_.lasso=integer("Lasso",1);
    auto* layout=new QFormLayout(this);
    form_=new QComboBox;form_->setObjectName("select-lasso-form");form_->addItems({"套索","折线"});layout->addRow("选择方式",form_);
    combine_=new QComboBox;combine_->setObjectName("select-lasso-combine");combine_->addItems({"新建选择","添加到当前选择","从当前选择删除","在当前选择中选择"});layout->addRow("组合方式",combine_);
    validation_=new QComboBox;validation_->setObjectName("select-lasso-validation");validation_->addItems({"正常选择","收缩选择","内部选择","形状选择"});layout->addRow("选择类型",validation_);
    move_image_=new QCheckBox("移动图像");move_image_->setObjectName("select-lasso-move-image");layout->addRow(move_image_);
    note_=new QLabel;note_->setObjectName("select-lasso-note");note_->setWordWrap(true);layout->addRow(note_);
    connect(form_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.lasso=value==0;refresh_controls();publish();}});
    connect(combine_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.create_type=value;refresh_controls();publish();}});
    connect(validation_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.validation_mode=value;publish();}});
    connect(move_image_,&QCheckBox::toggled,this,[this](bool value){settings_.move_image=value;publish();});
    refresh_controls();
}
void SelectLassoOptions::refresh_controls(){
    const QSignalBlocker a(form_),b(combine_),c(validation_),d(move_image_);
    form_->setCurrentIndex(settings_.lasso?0:1);combine_->setCurrentIndex(settings_.create_type>=0&&settings_.create_type<=3?settings_.create_type:-1);
    validation_->setCurrentIndex(settings_.validation_mode>=0&&settings_.validation_mode<=3?settings_.validation_mode:-1);
    move_image_->setChecked(settings_.move_image!=0);move_image_->setEnabled(settings_.create_type==0);
    note_->setText(settings_.lasso
        ?"拖动围住要选择的范围，松笔闭合。已有选区时，Shift 添加，Alt 删除，Shift+Alt 取交集。"
        :"逐点点击；Enter、双击或点击首点附近完成。Esc／右键撤回末点，剩一个点时取消。已有选区时，Shift 添加，Alt 删除，Shift+Alt 取交集。");
}
void SelectLassoOptions::persist() const {
    PreferenceSettings saved;saved.beginGroup("Tool/SelectLassoTool");saved.setValue("CreateType",settings_.create_type);saved.setValue("MoveImage",settings_.move_image);
    saved.setValue("ShrinkType",settings_.validation_mode);saved.setValue("ExpandOn",settings_.expand_on);saved.setValue("ExpandDistMm",settings_.expand_mm);
    saved.setValue("ExpandDistPx",settings_.expand_px);saved.setValue("Lasso",settings_.lasso);
}
void SelectLassoOptions::publish(){persist();if(changed)changed();}
void SelectLassoOptions::set_settings(retas::SelectLassoSettings value){settings_=value;refresh_controls();persist();}
int SelectLassoOptions::option_state(std::uint32_t id) const {return id==2502||id==2503||id==2517?1:2;}
retas::CommandOutcome SelectLassoOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    if(id==2502)settings_.lasso=!settings_.lasso;
    else if(id==2517)settings_.move_image=!settings_.move_image;
    else {const auto next=std::int64_t(settings_.create_type)+1;settings_.create_type=next>3?0:std::int32_t(next);}
    refresh_controls();publish();return {true,true,{}};
}
}
