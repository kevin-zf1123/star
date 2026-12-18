#include "preferences_dialog.hpp"
#include "paper_preferences_editor.hpp"
#include "../preference_settings.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QRegularExpressionValidator>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QPointer>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cmath>

namespace paintman {
PreferencesDialog::PreferencesDialog(QWidget* parent):QDialog(parent),values_(retas::default_application_preferences({},50)){
    setObjectName("preferences-dialog");setWindowTitle("偏好设置");resize(540,560);PreferenceSettings settings;
    for(auto& [key,value]:values_){const auto name="PrefInfo/"+QString::fromStdString(key);
        std::visit([&](auto& v){using T=std::decay_t<decltype(v)>;
            if constexpr(std::is_same_v<T,std::string>)v=settings.value(name,QString::fromStdString(v)).toString().toStdString();
            else if constexpr(std::is_same_v<T,double>)v=settings.value(name,v).toDouble();
            else if constexpr(std::is_same_v<T,std::uint64_t>)v=settings.value(name,qulonglong(v)).toULongLong();
            else v=settings.value(name,v).toInt();},value);
    }
    auto* layout=new QVBoxLayout(this);auto* tabs=new QTabWidget(this);layout->addWidget(tabs);
    const auto page=[&](const char* title){auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);auto* widget=new QWidget;auto* form=new QFormLayout(widget);scroll->setWidget(widget);tabs->addTab(scroll,title);return form;};
    auto* general=page("文件与历史");auto* tools=page("绘图与操作");
    const auto boolean=[&](QFormLayout* form,const char* key,const char* label){auto* box=new QCheckBox(label);box->setObjectName("pref-"+QString(key));auto& value=std::get<std::int32_t>(values_.at(key));box->setChecked(value!=0);form->addRow(box);
        const auto edited=std::make_shared<bool>(false);const auto def=std::get<std::int32_t>(retas::default_application_preferences({},50).at(key));
        connect(box,&QCheckBox::toggled,this,[edited]{*edited=true;});
        controls_.push_back({[box,&value,edited]{if(*edited)value=int(box->isChecked());},[box,def,edited]{*edited=true;box->setChecked(def!=0);}});};
    const auto integer=[&](QFormLayout* form,const char* key,const char* label,int low,int high){auto* box=new QSpinBox;box->setObjectName("pref-"+QString(key));box->setRange(low,high);auto& value=std::get<std::int32_t>(values_.at(key));box->setValue(value);form->addRow(label,box);
        const auto def=std::get<std::int32_t>(retas::default_application_preferences({},50).at(key));const auto dirty=std::make_shared<bool>(false);connect(box,&QSpinBox::valueChanged,this,[dirty]{*dirty=true;});controls_.push_back({[box,&value,dirty]{if(*dirty)value=box->value();*dirty=false;},[box,def,dirty]{*dirty=true;box->setValue(def);}});};
    auto* prefix=new QLineEdit(QString::fromStdString(std::get<std::string>(values_.at("NewFileName"))));prefix->setObjectName("pref-NewFileName");prefix->setMaxLength(1024);general->addRow("新文件名前缀",prefix);
    const auto dirty_prefix=std::make_shared<bool>(false);connect(prefix,&QLineEdit::textChanged,this,[dirty_prefix]{*dirty_prefix=true;});controls_.push_back({[this,prefix,dirty_prefix]{if(*dirty_prefix)values_["NewFileName"]=prefix->text().toStdString();*dirty_prefix=false;},[prefix,dirty_prefix]{*dirty_prefix=true;prefix->setText("untitled");}});
    integer(general,"NewFileNumber","下一个文件编号",-9999,9999);boolean(general,"IncrementFileNumber","递增文件编号");
    boolean(general,"AutoSaveCel","关闭时自动保存已有画稿");boolean(general,"AutoSaveScore","关闭时自动保存已有摄影表");boolean(general,"AutoSaveChart","关闭时自动保存已有色指定表");
    integer(general,"CelCompressLevel","CEL 压缩级别（0 为不压缩）",-1,9);
    integer(general,"UndoCount","撤销次数",0,INT32_MAX);
    auto* time=new QDoubleSpinBox;time->setObjectName("pref-UndoTime");time->setRange(0,60);time->setDecimals(3);time->setSuffix(" s");time->setValue(std::isfinite(std::get<double>(values_.at("UndoTime")))?std::get<double>(values_.at("UndoTime")):.2);general->addRow("连续填充合并间隔",time);
    const auto dirty_time=std::make_shared<bool>(false);connect(time,&QDoubleSpinBox::valueChanged,this,[dirty_time]{*dirty_time=true;});controls_.push_back({[this,time,dirty_time]{if(*dirty_time)values_["UndoTime"]=time->value();*dirty_time=false;},[time,dirty_time]{*dirty_time=true;time->setValue(.2);}});
    boolean(tools,"UseMmForTool","工具尺寸使用毫米");boolean(tools,"PaintCheckRGB","上色检查保留纯 RGB 原色");
    boolean(tools,"CopyPaintAndLine","复制颜色时包含主线");boolean(tools,"ShrinkSelectOnPaste","按粘贴内容生成选区");
    boolean(tools,"ScrollOutOfImage","允许滚动画稿边界之外");boolean(tools,"ZoomOnMouseWheel","滚轮缩放");boolean(tools,"SpacekeyUsedHandtool","按住空格使用手型工具");
    boolean(general,"RETASv5Compatible","写入 RETAS v5 兼容预览");
    boolean(general,"LoopClick","画稿序列首尾循环");
    auto* display=page("显示与颜色");auto* memory=page("内存与缓存");
    for(const auto& [key,label]:std::initializer_list<std::pair<const char*,const char*>>{
        {"UseMouseMode","使用鼠标模式（忽略压感）"},{"UseContextMenu","右键显示菜单（关闭时临时取色）"},
        {"UseCrossCursor","十字光标"},{"HideCursorOnDraw","绘制时隐藏光标"},{"RealCursorSize","光标显示实际工具尺寸"},
        {"AntiAliasTempLine","临时线抗锯齿"}})boolean(tools,key,label);
    for(const auto& [key,label]:std::initializer_list<std::pair<const char*,const char*>>{
        {"DefaultScaleOnCreate","新窗口使用 100% 缩放"},{"InterlockWindowSize","缩放时联动画稿窗口尺寸"},
        {"ShowTapHole","显示定位孔"},{"ThickenTooThinLine","加粗过细显示线"},{"CScoreScrollEachLayer","摄影表原画与动画分别横向滚动"}})boolean(display,key,label);
    integer(display,"CelWindowMonitor","画稿显示器（从 0 起）",0,63);integer(display,"MotionCheckMonitor","动检显示器（从 0 起）",0,63);
    integer(display,"GridOpacity","网格不透明度 %",0,100);integer(tools,"ColorTracePlaneNum","色线平面数",0,6);
    auto* dpi=new QDoubleSpinBox;dpi->setObjectName("pref-RasterDPI");dpi->setRange(37.5,1440);dpi->setDecimals(4);dpi->setValue(std::get<double>(values_.at("RasterDPI")));general->addRow("无分辨率图像的 DPI",dpi);
    const auto dirty_dpi=std::make_shared<bool>(false);connect(dpi,&QDoubleSpinBox::valueChanged,this,[dirty_dpi]{*dirty_dpi=true;});controls_.push_back({[this,dpi,dirty_dpi]{if(*dirty_dpi)values_["RasterDPI"]=dpi->value();*dirty_dpi=false;},[dpi,dirty_dpi]{*dirty_dpi=true;dpi->setValue(144);}});
    boolean(memory,"VMFolderSetting","使用自定义缓存文件夹（重启生效）");
    auto* folder=new QLineEdit(QString::fromStdString(std::get<std::string>(values_.at("VMFolderPath"))));folder->setObjectName("pref-VMFolderPath");memory->addRow("缓存文件夹",folder);
    const auto dirty_folder=std::make_shared<bool>(false);connect(folder,&QLineEdit::textChanged,this,[dirty_folder]{*dirty_folder=true;});controls_.push_back({[this,folder,dirty_folder]{if(*dirty_folder)values_["VMFolderPath"]=folder->text().toStdString();*dirty_folder=false;},[folder,dirty_folder]{*dirty_folder=true;folder->clear();}});
    boolean(memory,"VMAllocateProcess","手动指定内存比例（重启生效）");integer(memory,"VMAllocatePercent","内存比例 %",20,80);
    const auto usage=retas::byte_storage_usage();memory->addRow(new QLabel(QString("当前大型缓冲：内存 %1 MiB，文件后备 %2 MiB").arg(usage.resident/(1024.*1024),0,'f',1).arg(usage.backed/(1024.*1024),0,'f',1)));
    const std::map<std::string,QString> color_names{{"TransColor","透明区域"},{"ModifyColor1","修正色 1"},{"ModifyColor2","修正色 2"},{"ModifyColor3","修正色 3"},{"MainLineColor","主线"},{"StandardFrameColor","标准画框"},{"CameraFrameColor","摄影画框"},{"DrawFrameColor","绘画框"},{"GuideColor","参考线"},{"GridMainColor","主网格"},{"GridSubColor","次网格"}};
    for(auto& [key,value]:values_)if(auto* color=std::get_if<std::uint64_t>(&value)){
        auto* row=new QWidget;auto* horizontal=new QHBoxLayout(row);horizontal->setContentsMargins(0,0,0,0);
        auto* hex=new QLineEdit(QString("%1").arg(*color,16,16,QChar('0')));hex->setObjectName("pref-"+QString::fromStdString(key));hex->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9a-fA-F]{16}"),hex));auto* choose=new QPushButton("选择…");horizontal->addWidget(hex);horizontal->addWidget(choose);
        display->addRow(color_names.contains(key)?color_names.at(key):QString("色线 %1").arg(key.back()-'0'+1),row);
        connect(choose,&QPushButton::clicked,this,[this,hex]{const auto raw=hex->text().toULongLong(nullptr,16);auto color=QColorDialog::getColor(QColor(int((raw>>8)&255),int((raw>>24)&255),int((raw>>40)&255),int((raw>>56)&255)),this,"选择颜色",QColorDialog::ShowAlphaChannel);if(color.isValid()){const auto v=(qulonglong(color.alpha()*257)<<48)|(qulonglong(color.blue()*257)<<32)|(qulonglong(color.green()*257)<<16)|qulonglong(color.red()*257);hex->setText(QString("%1").arg(v,16,16,QChar('0')));}});
        const auto dirty=std::make_shared<bool>(false);connect(hex,&QLineEdit::textChanged,this,[dirty]{*dirty=true;});const auto def=std::get<std::uint64_t>(retas::default_application_preferences().at(key));
        controls_.push_back({[hex,color,dirty]{if(*dirty){bool valid{};const auto v=hex->text().toULongLong(&valid,16);if(!valid||hex->text().size()!=16)throw std::invalid_argument("颜色必须是 16 位十六进制值");*color=v;}*dirty=false;},[hex,def,dirty]{*dirty=true;hex->setText(QString("%1").arg(def,16,16,QChar('0')));}});
    }
    if(auto root=native_preferences_root()){papers_=new PaperPreferencesEditor(retas::load_paper_preferences(*root,native_preferences_encoding()));auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(papers_);tabs->addTab(scroll,"纸张");}
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel|QDialogButtonBox::Apply|QDialogButtonBox::RestoreDefaults,this);layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    const auto save=[this](bool close){const QPointer<PreferencesDialog> alive(this);try{apply();if(close&&alive)alive->accept();}catch(const std::exception& e){if(alive)QMessageBox::warning(alive,"偏好保存失败",QString::fromUtf8(e.what()));}};
    connect(buttons,&QDialogButtonBox::accepted,this,[save]{save(true);});connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,this,[save]{save(false);});
    connect(buttons->button(QDialogButtonBox::RestoreDefaults),&QPushButton::clicked,this,[this]{for(const auto& control:controls_)control.reset();if(papers_)papers_->reset();});
}
void PreferencesDialog::apply(){
    for(const auto& control:controls_)control.read();
    auto papers=papers_?std::optional(papers_->value()):std::nullopt;
    if(papers_&&!papers_->modified())papers.reset();
    retas::ApplicationPreferences edited;
    for(const auto& [key,value]:values_)if(key!="PaperCount"&&key!="PaperCurrent"&&key!="PasteToNewPlane")edited.emplace(key,value);
    if(auto root=native_preferences_root()){
        if(!retas::NativePreferenceHost::open(*root,"PrefInfo",1,native_preferences_encoding())){
            QSettings legacy;for(const auto& [key,value]:values_)if(legacy.contains("PrefInfo/"+QString::fromStdString(key)))edited.try_emplace(key,value);
        }
        const auto text_ready=[&](const std::string& text){const auto bytes=retas::encode_native_preference_text(text,native_preferences_encoding());
            const auto end=std::find(bytes.begin(),bytes.end(),0);if(std::size_t(end-bytes.begin())>32767||(end!=bytes.begin()&&*(end-1)=='\r'))throw std::invalid_argument("Preference text exceeds the native string domain");};
        for(const auto& [key,value]:edited)if(const auto* text=std::get_if<std::string>(&value))text_ready(*text);
        if(papers)for(const auto& p:papers->papers)text_ready(p.name);
        flush_native_preferences();retas::save_application_preferences(*root,edited,native_preferences_encoding());
        if(papers)retas::save_paper_preferences(*root,*papers,native_preferences_encoding());
    }else{
        QSettings settings;for(const auto& [key,value]:edited)std::visit([&](const auto& v){using T=std::decay_t<decltype(v)>;
            const auto path="PrefInfo/"+QString::fromStdString(key);
            if constexpr(std::is_same_v<T,std::string>)settings.setValue(path,QString::fromStdString(v));
            else if constexpr(std::is_same_v<T,std::uint64_t>)settings.setValue(path,qulonglong(v));else settings.setValue(path,v);},value);
        settings.sync();if(settings.status()!=QSettings::NoError)throw std::runtime_error("无法保存偏好设置。");
    }
    if(applied)applied();
}
}
