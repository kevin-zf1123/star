#include "retas/raster_export.hpp"
#include <QPushButton>
#include "main_window.hpp"
#include "preference_settings.hpp"
#include "retas/document_geometry.hpp"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>
#include <cmath>
namespace paintman {
void MainWindow::edit_image_size(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());if(!canvas)return;const auto owner=canvas->document;cancel_document_gestures(owner.get());if(!alive||!canvas||canvas->document!=owner)return;
    const auto generation=owner->state_generation(),selection=owner->region_selection_generation(),floating=owner->floating_selection_generation();const auto base=owner->data.base;
    PreferenceSettings saved;const auto prefix=QString("Data/ChangeCelSizeDlg/");const int stored_unit=saved.value(prefix+"ChangeSizeUnit",0).toInt();
    QPointer<QDialog> dialog=new QDialog(this);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("image-size-dialog");dialog->setWindowTitle("画布尺寸");auto* form=new QFormLayout(dialog);
    auto* unit=new QComboBox(dialog);unit->setObjectName("image-size-unit");unit->addItem("厘米",1);unit->addItem("毫米",2);unit->addItem("英寸",3);unit->addItem("像素",0);const int selected=unit->findData(stored_unit);unit->setCurrentIndex(selected>=0?selected:3);form->addRow("单位",unit);
    const auto factor=[&](int u){return u==1?2.54/base.dpi:u==2?25.4/base.dpi:u==3?1/base.dpi:1.;};int previous_unit=unit->currentData().toInt();std::array<QDoubleSpinBox*,2> dimension{};
    for(int i=0;i<2;++i){auto* box=dimension[i]=new QDoubleSpinBox(dialog);box->setObjectName(i?"image-size-height":"image-size-width");box->setDecimals(10);box->setRange(.0000000001,100000000);box->setValue((i?base.height():base.width())*factor(previous_unit));form->addRow(i?"高度":"宽度",box);}
    connect(unit,&QComboBox::currentIndexChanged,dialog,[&]{const auto next=unit->currentData().toInt();for(auto* box:dimension){const QSignalBlocker guard(box);box->setValue(box->value()/factor(previous_unit)*factor(next));}previous_unit=next;});
    auto* placement=new QComboBox(dialog);placement->setObjectName("image-size-placement");placement->addItems({"左上","上中","右上","右中","右下","下中","左下","左中","中央","自定义"});placement->setCurrentIndex(8);form->addRow("原画稿位置",placement);std::array<QSpinBox*,2> offset{};for(int i=0;i<2;++i){offset[i]=new QSpinBox(dialog);offset[i]->setRange(-20000,20000);offset[i]->setEnabled(false);form->addRow(i?"自定义Y":"自定义X",offset[i]);}connect(placement,&QComboBox::currentIndexChanged,dialog,[=](int index){for(auto* box:offset)box->setEnabled(index==9);});
    auto* validation=new QLabel(dialog);validation->setObjectName("image-size-error");validation->setWordWrap(true);form->addRow(validation);form->addRow(new QLabel("应用尺寸变化会清空撤销与重做历史。",dialog));auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,dialog,[&]{try{retas::ImageSizeRequest request{{dimension[0]->value(),unit->currentData().toInt(),base.dpi},{dimension[1]->value(),unit->currentData().toInt(),base.dpi},placement->currentIndex()+1,{offset[0]->value(),offset[1]->value()}};(void)retas::image_size_target(base,request);dialog->accept();}catch(const std::exception& e){validation->setText(QString::fromUtf8(e.what()));}});connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    const auto accepted=dialog->exec();if(!dialog||!alive)return;saved.setValue(prefix+"ChangeSizeUnit",accepted==QDialog::Accepted?unit->currentData().toInt():stored_unit);
    if(accepted!=QDialog::Accepted||!canvas||canvas->document!=owner||active_canvas()!=canvas||owner->state_generation()!=generation||owner->region_selection_generation()!=selection||owner->floating_selection_generation()!=floating||!document_views_ready(owner.get()))return;
    retas::ImageSizeRequest request{{dimension[0]->value(),unit->currentData().toInt(),base.dpi},{dimension[1]->value(),unit->currentData().toInt(),base.dpi},placement->currentIndex()+1,{offset[0]->value(),offset[1]->value()}};owner->change_image_size(request);if(alive)refresh_document_views(owner.get());
}
}

namespace paintman {
void MainWindow::edit_image_resolution(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());if(!canvas)return;const auto owner=canvas->document;cancel_document_gestures(owner.get());if(!alive||!canvas||canvas->document!=owner)return;
    const auto generation=owner->state_generation(),selection=owner->region_selection_generation(),floating=owner->floating_selection_generation();const auto base=owner->data.base;const int original_width=base.width(),original_height=base.height();const double aspect=double(original_width)/original_height;
    PreferenceSettings saved;const QString prefix="Data/ChangeCelResoDlg/";int stored_unit=saved.value(prefix+"ChangeSizeUnit",1).toInt();if(stored_unit<1||stored_unit>3)stored_unit=1;const int stored_resample=saved.value(prefix+"Resample",1).toInt();
    QPointer<QDialog> dialog=new QDialog(this);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("image-resolution-dialog");dialog->setWindowTitle("图像分辨率");auto* form=new QFormLayout(dialog);
    auto* unit=new QComboBox(dialog);unit->setObjectName("image-resolution-unit");unit->addItems({"厘米","毫米","英寸"});unit->setCurrentIndex(std::clamp(stored_unit-1,0,2));form->addRow("单位",unit);
    auto* dpi=new QDoubleSpinBox(dialog);dpi->setObjectName("image-resolution-dpi");dpi->setDecimals(8);dpi->setRange(37.5,1440);dpi->setValue(base.dialog_dpi);form->addRow("分辨率 dpi",dpi);
    auto* resample=new QCheckBox("重采样",dialog);resample->setObjectName("image-resolution-resample");resample->setChecked(stored_resample!=0);form->addRow(resample);
    const auto inches=[&](retas::Length length){switch(length.unit){case 0:return length.value/(length.reference>0?length.reference:base.dpi);case 1:return length.value/2.54;case 2:return length.value/25.4;case 3:return length.value;case 5:return length.value/72;case 6:return length.value/101.6;default:throw std::invalid_argument("不支持的物理尺寸单位");}};
    const auto multiplier=[&]{return unit->currentIndex()==0?2.54:unit->currentIndex()==1?25.4:1.;};
    std::array<retas::Length,2> physical{base.lengths[14],base.lengths[15]};std::array<QDoubleSpinBox*,2> length{};std::array<QSpinBox*,2> pixel{};
    for(int i=0;i<2;++i){length[i]=new QDoubleSpinBox(dialog);length[i]->setObjectName(i?"image-resolution-physical-height":"image-resolution-physical-width");length[i]->setDecimals(10);length[i]->setRange(.0000000001,100000000);length[i]->setValue(inches(physical[i])*multiplier());form->addRow(i?"物理高度":"物理宽度",length[i]);pixel[i]=new QSpinBox(dialog);pixel[i]->setObjectName(i?"image-resolution-pixel-height":"image-resolution-pixel-width");pixel[i]->setRange(64,20000);pixel[i]->setValue(i?original_height:original_width);pixel[i]->setEnabled(resample->isChecked());form->addRow(i?"像素高度":"像素宽度",pixel[i]);}
    const std::array<int,2> minimum{original_height>original_width?64:int(aspect*64),original_height>original_width?int(64/aspect):64};const std::array<int,2> maximum{original_height>original_width?int(aspect*20000):20000,original_height>original_width?20000:int(20000/aspect)};
    for(int i=0;i<2;++i){if(minimum[i]>maximum[i]||minimum[i]<1)throw std::invalid_argument("画稿长宽比超出分辨率对话框范围");pixel[i]->setRange(minimum[i],maximum[i]);}
    auto* message=new QLabel(dialog);message->setWordWrap(true);form->addRow(message);
    const auto quantized=[&](int i,double resolution){auto info=base;info.dpi=resolution;info.lengths[0]=physical[i];return info.width();};
    int previous_unit=unit->currentIndex()+1;
    const auto decimals=[&]{return unit->currentIndex()==0?2:unit->currentIndex()==1?1:3;};
    const auto read_lengths=[&]{for(int i=0;i<2;++i)physical[i]={length[i]->value(),unit->currentIndex()+1,dpi->value()};};
    const auto as_unit=[&](retas::Length value){const int target=unit->currentIndex()+1;if(value.unit==target)return value.value;if(value.unit==0)return value.value/(value.reference>0?value.reference:base.dpi)*multiplier();if(target==1){if(value.unit==2)return value.value*.1;if(value.unit==3)return value.value*2.54;}if(target==2){if(value.unit==1)return value.value*10;if(value.unit==3)return value.value*25.4;}if(target==3){if(value.unit==1)return value.value*.3937007874015748;if(value.unit==2)return value.value*.03937007874015748;}return inches(value)*multiplier();};
    const auto refresh_length=[&](int i){const auto scale=std::pow(10.,decimals());QSignalBlocker guard(length[i]);const double value=std::trunc(as_unit(physical[i])*scale)/scale;length[i]->setDecimals(decimals());length[i]->setValue(value);};
    const auto refresh_lengths=[&]{for(int i=0;i<2;++i)refresh_length(i);};
    const auto set_ranges=[&]{const auto scale=std::pow(10.,decimals());for(int i=0;i<2;++i){const QSignalBlocker guard(length[i]);const double low=(resample->isChecked()?minimum[i]/dpi->value():(i?original_height:original_width)/1440.)*multiplier(),high=(resample->isChecked()?maximum[i]/dpi->value():(i?original_height:original_width)/37.5)*multiplier();length[i]->setDecimals(decimals());length[i]->setRange(std::trunc(low*scale)/scale,std::trunc(high*scale)/scale);}};
    const auto fixed_pixels=[&]{physical={retas::Length{original_width/dpi->value()*multiplier(),unit->currentIndex()+1,dpi->value()},retas::Length{original_height/dpi->value()*multiplier(),unit->currentIndex()+1,dpi->value()}};refresh_lengths();};
    refresh_lengths();set_ranges();double accepted_dpi=dpi->value();
    const auto link=[&](int changed){const auto before=physical;try{
        read_lengths();if(changed==2){set_ranges();read_lengths();}if(changed<2){const int dependent=int(std::clamp(std::trunc(changed?quantized(1,dpi->value())*aspect:quantized(0,dpi->value())/aspect),64.,20000.));physical[1-changed]={double(dependent),0,dpi->value()};refresh_length(1-changed);read_lengths();}
        if(resample->isChecked()){const int w=quantized(0,dpi->value()),h=quantized(1,dpi->value());if(w<64||w>20000||h<64||h>20000)throw std::invalid_argument("像素尺寸须在64至20000之间。");QSignalBlocker a(pixel[0]),b(pixel[1]);pixel[0]->setValue(w);pixel[1]->setValue(h);}
        else if(changed==2)fixed_pixels();else{const double desired=(original_width/base.dpi*multiplier()/length[0]->value())*base.dpi;const double admitted=std::clamp(desired,37.5,1440.);{QSignalBlocker guard(dpi);dpi->setValue(admitted);}if(admitted!=desired)fixed_pixels();}
        accepted_dpi=dpi->value();message->clear();
    }catch(const std::exception& e){physical=before;{QSignalBlocker guard(dpi);dpi->setValue(accepted_dpi);}refresh_lengths();message->setText(QString::fromUtf8(e.what()));}};
    for(int i=0;i<2;++i)connect(length[i],&QDoubleSpinBox::valueChanged,dialog,[&,i]{link(i);});connect(dpi,&QDoubleSpinBox::valueChanged,dialog,[&]{link(2);});
    connect(unit,&QComboBox::currentIndexChanged,dialog,[&]{for(int i=0;i<2;++i)physical[i]={length[i]->value(),resample->isChecked()?previous_unit:unit->currentIndex()+1,dpi->value()};previous_unit=unit->currentIndex()+1;set_ranges();refresh_lengths();});
    for(int i=0;i<2;++i)connect(pixel[i],&QSpinBox::valueChanged,dialog,[&,i](int value){if(!resample->isChecked())return;const int other=int(std::clamp(std::trunc(i?value*aspect:value/aspect),64.,20000.));{QSignalBlocker guard(pixel[1-i]);pixel[1-i]->setValue(other);}for(int j=0;j<2;++j)physical[j]={double(pixel[j]->value()),0,dpi->value()};refresh_lengths();});
    connect(resample,&QCheckBox::toggled,dialog,[&](bool enabled){for(auto* box:pixel)box->setEnabled(enabled);if(enabled){physical={retas::Length{double(original_width),0,base.dpi},retas::Length{double(original_height),0,base.dpi}};set_ranges();refresh_lengths();}else{QSignalBlocker a(pixel[0]),b(pixel[1]);pixel[0]->setValue(original_width);pixel[1]->setValue(original_height);set_ranges();}});
    form->addRow(new QLabel("应用会清空撤销与重做历史。",dialog));auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,dialog,[&]{try{read_lengths();for(int i=0;i<2;++i){int value{};try{value=quantized(i,base.dialog_dpi);}catch(const std::invalid_argument&){value=inches(physical[i])*base.dialog_dpi<64?0:20001;}if(value<64||value>20000){physical[i]={double(value<64?64:20000),0,base.dialog_dpi};refresh_length(i);message->setText("物理尺寸在初始分辨率下须为64至20000像素；已修正越界值。");return;}}dialog->accept();}catch(const std::exception& e){message->setText(QString::fromUtf8(e.what()));}});connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    const auto accepted=dialog->exec();if(!dialog||!alive)return;saved.setValue(prefix+"ChangeSizeUnit",accepted==QDialog::Accepted?unit->currentIndex()+1:stored_unit);saved.setValue(prefix+"Resample",accepted==QDialog::Accepted?int(resample->isChecked()):stored_resample);
    if(accepted!=QDialog::Accepted||!canvas||canvas->document!=owner||active_canvas()!=canvas||owner->state_generation()!=generation||owner->region_selection_generation()!=selection||owner->floating_selection_generation()!=floating||!document_views_ready(owner.get()))return;
    read_lengths();
    for(int i=0;i<2;++i){const int value=quantized(i,base.dialog_dpi);if(value<64||value>20000)throw std::invalid_argument("物理尺寸在初始分辨率下须为64至20000像素。");}
    retas::ImageResolutionRequest request{physical[0],physical[1],dpi->value(),pixel[0]->value(),pixel[1]->value(),resample->isChecked()};owner->change_image_resolution(request);if(alive)refresh_document_views(owner.get());
}
}


namespace paintman {
void MainWindow::shadow_layer(bool edit){
    const QPointer<MainWindow> alive(this);
    const QPointer<Canvas> canvas(active_canvas());if(!canvas)return;
    const auto owner=canvas->document;
    PreferenceSettings saved;const QString prefix="Data/CreateShadowLayerDlg/";
    int density=saved.value(prefix+"Dense",40).toInt(),joint=saved.value(prefix+"JointLine",0).toInt();
    int normal=saved.value(prefix+"RasterNormal",0).toInt(),px=saved.value(prefix+"JointGapPx",5).toInt();
    double mm=saved.value(prefix+"JointGapMm",.5).toDouble();
    const bool metric=saved.value("PrefInfo/UseMmForTool",0).toInt()!=0;
    bool execute=!edit;
    if(edit){
        QPointer<QDialog> dialog=new QDialog(this);
        const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});
        dialog->setObjectName("shadow-settings");dialog->setWindowTitle("阴影指定设置");
        auto* form=new QFormLayout(dialog);auto* dense=new QSpinBox(dialog);dense->setRange(0,100);
        dense->setValue(density);form->addRow("浓度 (%)",dense);
        auto* include=new QCheckBox("包含普通光栅层",dialog);include->setChecked(normal);form->addRow(include);
        auto* repair=new QCheckBox("连接断线",dialog);repair->setChecked(joint);form->addRow(repair);
        auto* gap=new QDoubleSpinBox(dialog);gap->setDecimals(metric?1:0);gap->setRange(metric?.1:0,metric?5:50);
        gap->setValue(metric?mm:px);form->addRow(metric?"断线间隔 (mm)":"断线间隔 (px)",gap);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
        auto* apply=buttons->addButton("创建阴影层",QDialogButtonBox::ActionRole);
        connect(apply,&QPushButton::clicked,dialog,[&]{execute=true;dialog->accept();});
        connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
        if(dialog->exec()!=QDialog::Accepted||!alive||!dialog)return;
        density=dense->value();joint=repair->isChecked();normal=include->isChecked();
        if(metric)mm=gap->value();else px=int(gap->value());
        saved.setValue(prefix+"Dense",density);saved.setValue(prefix+"JointLine",joint);
        saved.setValue(prefix+"RasterNormal",normal);saved.setValue(prefix+"JointGapMm",mm);saved.setValue(prefix+"JointGapPx",px);
        flush_native_preferences();
    }
    if(execute&&canvas&&active_canvas()==canvas&&canvas->document==owner){
        change_active("创建阴影指定层",[=](retas::DocumentData& data){
            const auto shadow=std::ranges::find(data.layers,0x10040000u,&retas::Layer::family);
            const double dpi=shadow==data.layers.end()?data.base.dpi:shadow->common.resolution;
            retas::create_shadow_layer(data,{density,joint!=0,normal!=0,metric?dpi*mm*.03937007874015748:double(px)});
        },retas::HistorySelection::RestoreSnapshot);
    }
}
}
