#include "preference_file_dialog.hpp"
#include "color_replace_dialog.hpp"
#include "../platform_paths.hpp"
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>
#include <span>
#include <stdexcept>

namespace paintman {
namespace {
constexpr int canonical_color_layout_version=2;
qulonglong packed(retas::Pixel p){return (qulonglong(p.a)<<48)|(qulonglong(p.b)<<32)|(qulonglong(p.g)<<16)|p.r;}
retas::Pixel unpacked(qulonglong value){return {std::uint16_t(value),std::uint16_t(value>>16),std::uint16_t(value>>32),std::uint16_t(value>>48)};}
retas::Pixel unpacked_rebuild_v1(qulonglong value){return {std::uint16_t(value>>32),std::uint16_t(value>>16),std::uint16_t(value),std::uint16_t(value>>48)};}
QColor color(retas::Pixel p){return QColor::fromRgba64(p.r,p.g,p.b,p.a);}
QString color_name(retas::Pixel p){return QColor(p.r>>8,p.g>>8,p.b>>8).name().toUpper();}
constexpr auto legacy_rule_filter="Ver.5 格式 (*.crf)";
constexpr auto rebuild_rule_filter="重建版兼容格式 (*.ColorReplace)";
QString rule_filter(){return QString("PaintMan 颜色替换 (*.src *.crf *.ColorReplace);;当前格式 (*.src);;")+legacy_rule_filter+";;"+rebuild_rule_filter+";;所有文件 (*)";}
retas::Bytes encode_for_path(const QString& path,std::span<const retas::ColorReplaceRule> rules){
    const auto suffix=QFileInfo(path).suffix().toLower();
    if(suffix=="src")return retas::encode_color_replace_src(rules);
    if(suffix=="crf"||suffix=="colorreplace")return retas::encode_color_replace_crf(rules);
    throw std::invalid_argument("颜色替换规则只支持 .src、.crf 和 .ColorReplace");
}
}
QString color_replace_extension_for_filter(const QString& selected_filter){
    if(selected_filter==legacy_rule_filter)return ".crf";
    if(selected_filter==rebuild_rule_filter)return ".ColorReplace";
    return ".src";
}
ColorReplaceDialog::ColorReplaceDialog(QWidget* parent):QDialog(parent),rules_(retas::default_color_replace_rules()){
    setWindowTitle("颜色批量替换");resize(660,480);setObjectName("color-replace-dialog");
    QSettings settings;settings.beginGroup("ColorReplace");
    const bool migrate_rebuild_v1=settings.value("ColorLayoutVersion",1).toInt()<canonical_color_layout_version;
    const auto decode=migrate_rebuild_v1?unpacked_rebuild_v1:unpacked;
    const int count=settings.value("ListSize",7).toInt();
    if(count>=0&&count<=std::numeric_limits<std::uint16_t>::max()){
        rules_.resize(std::max(7,count));
        for(int i=0;i<count;++i){
            auto& rule=rules_[i];rule.source=decode(settings.value(QString("ColorSrc-%1").arg(i),packed(rule.source)).toULongLong());
            rule.destination=decode(settings.value(QString("ColorDst-%1").arg(i),packed(rule.destination)).toULongLong());
            rule.done=settings.value(QString("Done-%1").arg(i),0).toInt();
        }
    }
    auto* layout=new QVBoxLayout(this);
    auto* note=new QLabel("单击色块登记当前描画色。同一颜色符合多条规则时，优先使用靠上的已启用规则。",this);
    note->setWordWrap(true);layout->addWidget(note);
    table_=new QTableWidget(this);table_->setObjectName("color-replace-rules");table_->setColumnCount(4);
    table_->setHorizontalHeaderLabels({"启用","原颜色","交换","替换为"});
    table_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);table_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table_);
    connect(table_,&QTableWidget::cellClicked,this,[this](int row,int column){if(column==1||column==3)capture_current(row,column);});
    connect(table_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
        if(item->column()!=0)return;
        auto& rule=rules_.at(item->row());
        if(item->checkState()!=Qt::Checked){rule.done=0;persist();return;}
        QString reason;
        if(rule.source==rule.destination)reason="原颜色和替换色相同，无法启用此规则。";
        else if(!rule.source.a&&!rule.destination.a)reason="原颜色和替换色均为透明色，无法启用此规则。";
        if(reason.isEmpty())rule.done=1;
        else{
            rule.done=0;
            const QSignalBlocker blocker(table_);item->setCheckState(Qt::Unchecked);
            set_status(reason);
        }
        persist();
    });
    auto* rows=new QHBoxLayout;layout->addLayout(rows);
    auto button=[this](QHBoxLayout* row,const QString& name,auto callback){auto* b=new QPushButton(name,this);row->addWidget(b);connect(b,&QPushButton::clicked,this,callback);return b;};
    button(rows,"添加",[this]{if(rules_.size()<255){rules_.emplace_back();refresh(int(rules_.size())-1);}})->setObjectName("add-replace-rule");
    button(rows,"删除",[this]{int row=table_->currentRow();if(row>=0){rules_.erase(rules_.begin()+row);refresh(std::min(row,int(rules_.size())-1));}});
    button(rows,"上移",[this]{int row=table_->currentRow();if(row>0){std::swap(rules_[row],rules_[row-1]);refresh(row-1);}});
    button(rows,"下移",[this]{int row=table_->currentRow();if(row>=0&&row+1<int(rules_.size())){std::swap(rules_[row],rules_[row+1]);refresh(row+1);}});
    auto* source=button(rows,"描画色 → 原色",[this]{capture_current(table_->currentRow(),1);});source->setObjectName("capture-replace-source");
    auto* destination=button(rows,"描画色 → 新色",[this]{capture_current(table_->currentRow(),3);});destination->setObjectName("capture-replace-destination");
    auto* all=button(rows,"全部交换",[this]{swap_all();});all->setObjectName("swap-all-replace-colors");
    button(rows,"清空",[this]{rules_=retas::default_color_replace_rules();refresh(0);persist();})->setObjectName("clear-replace-rules");
    auto* files=new QHBoxLayout;layout->addLayout(files);
    button(files,"导入规则…",[this]{
        auto file=preference_open_file("General",this,"导入颜色替换规则",{},rule_filter());
        if(file.isEmpty())return;
        try{set_rules(retas::decode_color_replace(retas::read_file(native_path(file))));set_status("已导入规则："+QFileInfo(file).fileName());}
        catch(const std::exception& e){QMessageBox::warning(this,"导入失败",QString::fromUtf8(e.what()));}
    });
    button(files,"导出规则…",[this]{
        QString selected;auto file=preference_save_file("General",this,"导出颜色替换规则","rules.src",rule_filter(),&selected);
        if(file.isEmpty())return;if(QFileInfo(file).suffix().isEmpty())file+=color_replace_extension_for_filter(selected);
        try{retas::write_file_atomic(native_path(file),encode_for_path(file,rules_));
            const auto compact=QFileInfo(file).suffix().compare("src",Qt::CaseInsensitive)!=0;
            set_status(compact?"已导出 Ver.5 兼容规则：保存 RGB 高 8 位，不保存透明度。":"已导出 .src：保留 16 位 RGBA 和完整启用值。");}
        catch(const std::exception& e){QMessageBox::warning(this,"导出失败",QString::fromUtf8(e.what()));}
    });
    files->addStretch();
    auto* actions=new QHBoxLayout;layout->addLayout(actions);
    auto* current=button(actions,"替换当前画稿",[this]{persist();if(apply)apply(false);});current->setObjectName("replace-current");
    button(actions,"替换所有已打开画稿",[this]{persist();if(apply)apply(true);})->setObjectName("replace-all-open");
    button(actions,"替换当前胶片序列",[this]{persist();if(apply_sequence)apply_sequence();})->setObjectName("replace-sequence");
    button(actions,"关闭",[this]{hide();});
    status_=new QLabel(".src 保留 16 位 RGBA；Ver.5 .crf 保存 RGB 高 8 位。靠上的已启用规则优先。",this);status_->setWordWrap(true);layout->addWidget(status_);
    refresh(0);if(migrate_rebuild_v1)persist();
}
ColorReplaceDialog::~ColorReplaceDialog(){persist();}
void ColorReplaceDialog::persist(){
    QSettings settings;settings.beginGroup("ColorReplace");settings.setValue("ColorLayoutVersion",canonical_color_layout_version);settings.setValue("ListSize",int(rules_.size()));
    if(!settings.contains("AddColumns"))settings.setValue("AddColumns",1);
    if(!settings.contains("DelColumns"))settings.setValue("DelColumns",1);
    for(int i=0;i<int(rules_.size());++i){
        settings.setValue(QString("ColorSrc-%1").arg(i),packed(rules_[i].source));
        settings.setValue(QString("ColorDst-%1").arg(i),packed(rules_[i].destination));
        settings.setValue(QString("Done-%1").arg(i),rules_[i].done);
    }
}
void ColorReplaceDialog::set_rules(retas::ColorReplaceRules rules){
    if(rules.size()>std::numeric_limits<std::uint16_t>::max())throw std::length_error("颜色替换规则不能超过 65535 条");
    rules_=std::move(rules);refresh(0);persist();
}
void ColorReplaceDialog::refresh(int selected){
    QSignalBlocker blocker(table_);table_->setRowCount(int(rules_.size()));
    for(int row=0;row<int(rules_.size());++row){
        auto* enabled=new QTableWidgetItem;enabled->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable);
        enabled->setCheckState(rules_[row].done?Qt::Checked:Qt::Unchecked);table_->setItem(row,0,enabled);
        for(int column:{1,3}){
            const auto p=column==1?rules_[row].source:rules_[row].destination;const auto c=color(p);
            auto* item=new QTableWidgetItem(QString("%1  α %2%").arg(color_name(p)).arg(p.a*100./65535,0,'f',0));
            item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);item->setBackground(c);
            item->setForeground(c.lightnessF()>0.5?Qt::black:Qt::white);
            item->setToolTip(QString("R %1 · G %2 · B %3 · A %4").arg(p.r).arg(p.g).arg(p.b).arg(p.a));table_->setItem(row,column,item);
        }
        auto* swap=new QToolButton(table_);swap->setText("⇄");swap->setToolTip("交换此行；按住 Ctrl 点击可交换全部规则");
        swap->setObjectName(QString("swap-replace-rule-%1").arg(row));
        connect(swap,&QToolButton::clicked,this,[this,row]{
            if(QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier))swap_all();else swap_rule(row);
        });table_->setCellWidget(row,2,swap);
    }
    if(selected>=0&&selected<int(rules_.size()))table_->selectRow(selected);
}
void ColorReplaceDialog::assign_color(int row,int column,retas::Pixel value){
    if(row<0||row>=int(rules_.size()))return;
    auto& rule=rules_[row];
    if(column==1){
        rule.source=value;
        if(rule.source!=rule.destination){
            const auto duplicate=std::any_of(rules_.begin(),rules_.begin()+row,[&](const auto& other){return other.done==1&&other.source==rule.source;});
            if(!duplicate)rule.done=1;
        }else rule.done=0;
    }else{
        rule.destination=value;rule.done=rule.source==rule.destination?0:1;
    }
    refresh(row);persist();
}
void ColorReplaceDialog::capture_current(int row,int column){
    if(row<0||row>=int(rules_.size())||!current_color)return;
    assign_color(row,column,current_color());
}
void ColorReplaceDialog::swap_rule(int row){
    if(row<0||row>=int(rules_.size()))return;std::swap(rules_[row].source,rules_[row].destination);refresh(row);persist();
}
void ColorReplaceDialog::swap_all(){
    for(auto& rule:rules_)std::swap(rule.source,rule.destination);refresh(table_->currentRow());persist();
}
}
