#pragma once
#include "../preference_settings.hpp"
#include "retas/raster_export.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPointer>
#include <QScopeGuard>
#include <QSpinBox>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <QTabWidget>
#include <QVBoxLayout>
namespace paintman {
struct RasterExportSelection {
    retas::RasterExportOptions options;
    QMap<QString,QVariant> values;
    void save()const{PreferenceSettings settings;for(auto it=values.begin();it!=values.end();++it)settings.setValue("Data/ExportRasterFileDlg/"+it.key(),it.value());flush_native_preferences();}
};
inline std::optional<RasterExportSelection> choose_raster_export(QWidget* parent,const retas::DocumentData& source){
    auto frame=source.base;frame.lengths[0]=source.base.lengths[4];frame.lengths[1]=source.base.lengths[5];const int frame_width=frame.width(),frame_height=frame.height();
    RasterExportSelection result;PreferenceSettings settings;auto& values=result.values;
    const auto field=[&](const QString& name,const QVariant& fallback){values[name]=settings.value("Data/ExportRasterFileDlg/"+name,fallback);};
    field("SizeType",0);field("RatioType",0);values["SizeWidth"]=int(frame_width);values["SizeHeight"]=int(frame_height);values["Resolution"]=source.base.dpi;field("ExportWhole",0);
    const char* categories[]{"Draw","Paint","RasterNormal","Draft","Modify","Indicate","Shadow","Select","Mask","Text","CameraFrame","Shape","Ruler","Grid","Guide","VanishingPt"};
    const char* labels[]{"线稿","上色","普通光栅","草稿","修正","指示","阴影","选区","遮罩","文字","画框","形状","尺规","网格","辅助线","消失点"};
    for(int row=0;row<5;++row){const auto suffix=QString::number(row);for(int i=0;i<16;++i)field(QString(categories[i])+suffix,int(result.options.include[i]));field("ChangeMainLineColor"+suffix,0);field("MainLineColor"+suffix,qulonglong(0xffff000000000000ull));for(const auto* k:{"TraceType","TraceTypeRaster","TraceTypeVector"})field(QString(k)+suffix,1);for(const auto* k:{"TraceValue","TraceValueRaster","TraceValueVector"})field(QString(k)+suffix,100);field("JointLine"+suffix,0);field("JointGap"+suffix,.5);}
    for(const auto* key:{"ExportLayout","ExportKeyAnimation","ExportBG","RegistedScore","EnableScoreLayer","ScoreImage"})field(key,0);
    for(const auto* key:{"ExportInbetween","CoreRETASScore","NoCreateNoImageFolder","WhiteBack"})field(key,1);
    field("ExportFolderPath",QString{});field("ExportFileType",0x4343454cu);
    QPointer<QDialog> dialog(new QDialog(parent));const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("raster-export-settings-dialog");dialog->setWindowTitle("光栅导出设置");auto* layout=new QVBoxLayout(dialog);auto* tabs=new QTabWidget(dialog);layout->addWidget(tabs);
    auto* geometry=new QWidget(dialog);auto* form=new QFormLayout(geometry);tabs->addTab(geometry,"尺寸与输出");
    auto* size=new QComboBox(dialog);size->setObjectName("raster-export-size");size->addItems({"原始尺寸","指定像素","指定分辨率"});size->setCurrentIndex(std::clamp(values["SizeType"].toInt(),0,2));form->addRow("尺寸",size);
    auto* width=new QSpinBox(dialog);auto* height=new QSpinBox(dialog);width->setObjectName("raster-export-width");height->setObjectName("raster-export-height");for(auto* box:{width,height})box->setRange(64,20000);width->setValue(int(frame_width));height->setValue(int(frame_height));form->addRow("宽度",width);form->addRow("高度",height);
    auto* ratio=new QComboBox(dialog);ratio->addItems({"原始宽高比","4:3","16:9"});ratio->setCurrentIndex(std::clamp(values["RatioType"].toInt(),0,2));form->addRow("宽高比",ratio);
    const double source_ratio=double(frame_height)/frame_width;
    const auto aspect=[=]{return ratio->currentIndex()==1?.75:ratio->currentIndex()==2?.5625:source_ratio;};
    const auto update_height=[=]{QSignalBlocker guard(height);height->setValue(int(std::clamp(width->value()*aspect()+.5,64.,20000.)));};
    QObject::connect(width,&QSpinBox::valueChanged,dialog,update_height);
    QObject::connect(ratio,&QComboBox::currentIndexChanged,dialog,update_height);
    QObject::connect(height,&QSpinBox::valueChanged,dialog,[=](int n){QSignalBlocker guard(width);width->setValue(int(std::clamp(n/aspect()+.5,64.,20000.)));});update_height();
    auto* dpi=new QDoubleSpinBox(dialog);dpi->setRange(37.5,1440);dpi->setDecimals(4);dpi->setValue(source.base.dpi);form->addRow("分辨率 dpi",dpi);
    auto* whole=new QCheckBox("导出整个画布（否则按画框裁切）",dialog);whole->setObjectName("raster-export-whole");whole->setChecked(values["ExportWhole"].toInt()!=0);form->addRow(whole);
    auto* kinds=new QWidget(dialog);auto* list=new QFormLayout(kinds);tabs->addTab(kinds,"图层类型");std::array<QCheckBox*,16> include;
    for(int i=0;i<16;++i){include[i]=new QCheckBox(labels[i],dialog);include[i]->setObjectName("raster-export-"+QString(categories[i]));include[i]->setChecked(values[QString(categories[i])+"0"].toInt()!=0);list->addRow(include[i]);}
    auto* trace=new QComboBox(dialog);trace->addItems({"平滑色线","二值色线"});trace->setCurrentIndex(values["TraceType0"].toInt()!=0?1:0);form->addRow("色线处理",trace);auto* amount=new QSpinBox(dialog);amount->setRange(INT_MIN,INT_MAX);amount->setValue(values["TraceValue0"].toInt());form->addRow("色线数值",amount);
    auto* change=new QCheckBox("替换主线颜色",dialog);change->setChecked(values["ChangeMainLineColor0"].toInt()!=0);form->addRow(change);auto* color=new QLineEdit(QString::number(values["MainLineColor0"].toULongLong(),16).rightJustified(16,'0'),dialog);form->addRow("主线 RGBA16",color);
    const auto controls=[=]{width->setEnabled(size->currentIndex()==1);height->setEnabled(size->currentIndex()==1);ratio->setEnabled(size->currentIndex()==1);dpi->setEnabled(size->currentIndex()==2);};QObject::connect(size,&QComboBox::currentIndexChanged,dialog,controls);controls();
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addWidget(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog)return {};
    result.options.size=retas::RasterExportSize(size->currentIndex());result.options.width=width->value();result.options.height=height->value();result.options.dpi=dpi->value();result.options.whole=whole->isChecked();result.options.trace_type=trace->currentIndex();result.options.trace_value=amount->value();result.options.change_main_line_color=change->isChecked();bool valid{};result.options.main_line_color=color->text().toULongLong(&valid,16);if(!valid)throw std::invalid_argument("无效的主线颜色");result.options.text_fonts=retas::RasterExportTextFonts::Qt;
    values["SizeType"]=size->currentIndex();if(size->currentIndex()==1){values["SizeWidth"]=width->value();values["SizeHeight"]=height->value();values["RatioType"]=ratio->currentIndex();}if(size->currentIndex()==2)values["Resolution"]=dpi->value();values["ExportWhole"]=int(whole->isChecked());values["TraceType0"]=result.options.trace_type;values["TraceValue0"]=result.options.trace_value;values["ChangeMainLineColor0"]=int(change->isChecked());values["MainLineColor0"]=qulonglong(result.options.main_line_color);
    for(int i=0;i<16;++i){result.options.include[i]=include[i]->isChecked();values[QString(categories[i])+"0"]=int(include[i]->isChecked());}return result;
}
}
