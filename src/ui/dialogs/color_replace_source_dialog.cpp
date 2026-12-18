#include "preference_file_dialog.hpp"
#include "color_replace_source_dialog.hpp"
#include "../io/image_io.hpp"
#include "../platform_paths.hpp"
#include "retas/document.hpp"
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <system_error>

namespace paintman {
namespace {
constexpr auto legacy_rule_filter="Ver.5 格式 (*.crf)";
QString rules_filter(){return QString("PaintMan 颜色替换 (*.src *.crf);;当前格式 (*.src);;")+legacy_rule_filter+";;所有文件 (*)";}
QString default_output(const QString& source){
    const QFileInfo info(source);if(source.isEmpty())return "ColorReplace.src";
    return info.dir().filePath(info.completeBaseName()+"_ColorReplace.src");
}
QString normalized_output(QString path){if(!path.isEmpty()&&QFileInfo(path).suffix().isEmpty())path+=".src";return path;}
bool same_existing_file(const QString& left,const QString& right){
    if(left.isEmpty()||right.isEmpty())return false;
    std::error_code error;const auto same=std::filesystem::equivalent(native_path(left),native_path(right),error);
    return !error&&same;
}
retas::Raster flattened_image(const QString& path){
    const auto suffix=QFileInfo(path).suffix().toLower();
    if(suffix=="cel"||suffix=="dga"){
        const auto document=retas::decode_cel(retas::read_file(native_path(path)));
        if(document.has_unrendered_content())throw std::invalid_argument("画稿包含尚不能可靠渲染的图层，无法生成颜色对应规则");
        return document.composite();
    }
    return read_image_file(path);
}
retas::Bytes encoded_rules(const QString& path,std::span<const retas::ColorReplaceRule> rules){
    const auto suffix=QFileInfo(path).suffix().toLower();
    if(suffix=="src")return retas::encode_color_replace_src(rules);
    if(suffix=="crf")return retas::encode_color_replace_crf(rules);
    throw std::invalid_argument("输出文件必须使用 .src 或 .crf 扩展名");
}
QLineEdit* containing_path_edit(QWidget* widget){
    for(auto* current=widget;current;current=current->parentWidget())
        if(auto* edit=qobject_cast<QLineEdit*>(current))return edit;
    return nullptr;
}
}
ColorReplaceSourceDialog::ColorReplaceSourceDialog(QWidget* parent):QDialog(parent){
    setWindowTitle("从两张画稿创建颜色替换规则");setObjectName("color-replace-source-dialog");resize(720,260);setAcceptDrops(true);
    auto* layout=new QVBoxLayout(this);
    auto* note=new QLabel("逐坐标比较两张同尺寸画稿。每种原颜色采用首次出现的目标颜色，最多生成 255 条已启用规则。",this);
    note->setWordWrap(true);layout->addWidget(note);
    auto* form=new QFormLayout;layout->addLayout(form);
    auto add_path=[this,form](const QString& label,const QString& object_name,auto choose){
        auto* row=new QHBoxLayout;auto* edit=new QLineEdit(this);edit->setObjectName(object_name);edit->setClearButtonEnabled(true);
        auto* browse=new QPushButton("浏览…",this);connect(browse,&QPushButton::clicked,this,choose);row->addWidget(edit,1);row->addWidget(browse);form->addRow(label,row);return edit;
    };
    source_=add_path("替换前画稿", "color-replace-source-path",[this]{choose_input(source_,"选择替换前画稿");});
    destination_=add_path("替换后画稿", "color-replace-destination-path",[this]{choose_input(destination_,"选择替换后画稿");});
    output_=add_path("规则文件", "color-replace-output-path",[this]{choose_output();});
    status_=new QLabel("可从文件浏览器拖入替换前、替换后画稿。当前格式使用 .src；.crf 用于 RETAS!PRO Ver.5。",this);
    status_->setObjectName("color-replace-source-status");status_->setWordWrap(true);layout->addWidget(status_);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Close,this);
    auto* generate_button=buttons->addButton("生成规则",QDialogButtonBox::ActionRole);generate_button->setObjectName("generate-color-replace");
    connect(generate_button,&QPushButton::clicked,this,[this]{QString error;if(!generate_file(&error))QMessageBox::warning(this,"颜色替换规则",error);});
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::hide);layout->addWidget(buttons);
}
void ColorReplaceSourceDialog::set_paths(const QString& source,const QString& destination,const QString& output){
    source_->setText(source);destination_->setText(destination);output_->setText(output.isEmpty()?default_output(source):output);
}
QString ColorReplaceSourceDialog::source_path() const{return source_->text();}
QString ColorReplaceSourceDialog::destination_path() const{return destination_->text();}
QString ColorReplaceSourceDialog::output_path() const{return normalized_output(output_->text());}
void ColorReplaceSourceDialog::set_status(const QString& text){status_->setText(text);}
void ColorReplaceSourceDialog::choose_input(QLineEdit* edit,const QString& title){
    const auto path=preference_open_file("General",this,title,edit->text(),image_open_filter());
    if(path.isEmpty())return;edit->setText(path);if(output_->text().isEmpty()&&edit==source_)output_->setText(default_output(path));
}
void ColorReplaceSourceDialog::choose_output(){
    QString selected;auto path=preference_save_file("General",this,"保存颜色替换规则",output_path(),rules_filter(),&selected);
    if(path.isEmpty())return;if(QFileInfo(path).suffix().isEmpty())path+=selected==legacy_rule_filter?".crf":".src";output_->setText(path);
}
bool ColorReplaceSourceDialog::generate_file(QString* error){
    retas::ColorReplaceRules rules;
    try{
        const auto source=source_path(),destination=destination_path(),output=output_path();
        if(source.isEmpty()||destination.isEmpty()||output.isEmpty())throw std::invalid_argument("请指定替换前画稿、替换后画稿和规则文件");
        if(same_existing_file(source,destination))throw std::invalid_argument("替换前和替换后不能是同一个文件");
        if(same_existing_file(output,source)||same_existing_file(output,destination))throw std::invalid_argument("规则文件不能覆盖输入画稿");
        rules=retas::generate_color_replace_rules(flattened_image(source),flattened_image(destination));
        retas::write_file_atomic(native_path(output),encoded_rules(output,rules));output_->setText(output);
        set_status(QString("已生成 %1 条规则：%2").arg(rules.size()).arg(QFileInfo(output).fileName()));
    }catch(const std::exception& exception){if(error)*error=QString::fromUtf8(exception.what());return false;}
    try{if(generated)generated(rules);}
    catch(const std::exception& exception){
        const auto message=QString("规则文件已保存，但未能载入编辑器：%1").arg(QString::fromUtf8(exception.what()));
        set_status(message);if(error)*error=message;return false;
    }catch(...){
        const QString message="规则文件已保存，但未能载入编辑器。";set_status(message);if(error)*error=message;return false;
    }
    if(error)error->clear();return true;
}
void ColorReplaceSourceDialog::dragEnterEvent(QDragEnterEvent* event){
    if(event->mimeData()->hasUrls())event->acceptProposedAction();
}
void ColorReplaceSourceDialog::dropEvent(QDropEvent* event){
    QStringList files;for(const auto& url:event->mimeData()->urls())if(url.isLocalFile())files.push_back(url.toLocalFile());
    if(files.isEmpty())return;
    if(files.size()>=2){
        source_->setText(files[0]);destination_->setText(files[1]);
    }else if(auto* target=containing_path_edit(childAt(event->position().toPoint()));target==source_||target==destination_){
        target->setText(files.front());
    }else if(source_->text().isEmpty())source_->setText(files.front());
    else if(destination_->text().isEmpty())destination_->setText(files.front());
    else source_->setText(files.front());
    if(output_->text().isEmpty())output_->setText(default_output(source_->text()));
    event->acceptProposedAction();
}
}
