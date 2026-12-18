#include "io/svd_import_settings.hpp"
#include "main_window.hpp"
#include "cut_folder_preferences.hpp"
#include "dialogs/score_editor.hpp"
#include "panels/sequence_panel.hpp"
#include "preference_settings.hpp"
#include "platform_paths.hpp"
#include "retas/score_workflow.hpp"
#include "retas/score_swf_export.hpp"
#include "retas/cut_folder_swf_export.hpp"
#include <exception>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
namespace paintman {
namespace {
struct SwfSelection {QString folder;bool key{},inbetween{true},layout{},background{},whole{},registered{},enabled{},core_score{true},omit_empty{true};};
std::optional<SwfSelection> choose_swf(QWidget* parent,bool score,bool kind2){
    PreferenceSettings saved;const QString prefix=score?"Data/ExportSwfFromScoreDlg/":"Data/ExportSwfFileDlg/";
    const QString folder_key=score?"ExportSwfFolderPath":"ExportFolderPath";SwfSelection result;
    QPointer<QDialog> dialog=new QDialog(parent);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName(score?"score-export-swf":"cut-export-swf");dialog->setWindowTitle(score?"导出摄影表 Flash 动画":"导出镜头 Flash 动画包");auto* form=new QFormLayout(dialog);
    auto* folder=new QLineEdit(saved.value(prefix+folder_key).toString(),dialog);folder->setObjectName("swf-output-folder");form->addRow("输出文件夹",folder);auto* browse=new QPushButton("选择文件夹…",dialog);form->addRow(browse);
    QObject::connect(browse,&QPushButton::clicked,dialog,[dialog,folder]{const QPointer<QLineEdit> target(folder);const auto selected=QFileDialog::getExistingDirectory(dialog,"输出文件夹",folder->text());if(dialog&&target&&!selected.isEmpty())target->setText(selected);});
    const auto flag=[&](const char* key,const char* title,bool fallback){auto* box=new QCheckBox(title,dialog);box->setObjectName(QString("swf-")+key);box->setChecked(saved.value(prefix+key,int(fallback)).toInt()!=0);form->addRow(box);return box;};
    auto* key=flag(score?"ExportSwfKeyAnimation":"ExportKeyAnimation","原画",false);auto* inbetween=flag(score?"ExportSwfInbetween":"ExportInbetween","动画",true);
    QCheckBox *layout{},*background{},*whole{},*registered{},*enabled{},*core{},*omit{};
    if(!score){layout=flag("ExportLayout","布局",false);background=flag("ExportBG","背景",false);whole=flag("ExportWhole","保留画布边距",false);registered=flag("RegistedScore","仅导出摄影表登记的画稿",false);enabled=flag("EnableScoreLayer","仅导出摄影表启用的层",false);core=flag("CoreRETASScore","生成 CoreRETAS 摄影表",true);omit=flag("NoCreateNoImageFolder","省略没有画稿的文件夹",true);}
    if(kind2){key->setChecked(false);key->setEnabled(false);inbetween->setChecked(true);inbetween->setEnabled(false);if(layout){layout->setEnabled(false);background->setEnabled(false);}}
    auto* message=new QLabel(dialog);message->setWordWrap(true);form->addRow(message);auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,[=]{if(folder->text().trimmed().isEmpty()){message->setText("请选择输出文件夹。");return;}if(score&&!kind2&&!key->isChecked()&&!inbetween->isChecked()){message->setText("请至少选择原画或动画。");return;}dialog->accept();});QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog)return {};
    result.folder=folder->text();result.key=key->isChecked();result.inbetween=inbetween->isChecked();saved.setValue(prefix+folder_key,result.folder);
    if(!kind2){saved.setValue(prefix+(score?"ExportSwfKeyAnimation":"ExportKeyAnimation"),int(result.key));saved.setValue(prefix+(score?"ExportSwfInbetween":"ExportInbetween"),int(result.inbetween));}
    if(!score){result.layout=layout->isChecked();result.background=background->isChecked();result.whole=whole->isChecked();result.registered=registered->isChecked();result.enabled=enabled->isChecked();result.core_score=core->isChecked();result.omit_empty=omit->isChecked();for(auto* box:{layout,background,whole,registered,enabled,core,omit})saved.setValue(prefix+box->objectName().mid(4),int(box->isChecked()));}
    return result;
}
}
void MainWindow::export_swf(){
    const QPointer<MainWindow> alive(this);const auto closes=native_owner_closes_;closes->flush();
    const auto close_on_exit=qScopeGuard([closes]{try{closes->flush();}catch(...){/* Retained for the next command or application Close. */}});
    if(const QPointer<ScoreEditor> editor=active_score()){
        const auto document=editor->document();if(!settle_score_views(document)||!alive||!editor)return;const auto generation=document->state_generation();
        auto workflow=std::make_shared<retas::ScoreWorkflow>(*document,cut_folder_load_settings());closes->add([workflow]{workflow->close();});workflow->refresh_cut_folder();
        if(!workflow->cut_folder())throw std::invalid_argument("Flash 导出需要关联的镜头文件夹："+workflow->association_error());
        const auto selected=choose_swf(this,true,workflow->cut_folder()->archive().info.kind==2);
        if(!selected||!alive||!editor||active_score()!=editor||document->state_generation()!=generation){closes->flush();return;}
        retas::export_score_swf(*document,*workflow->cut_folder(),native_path(selected->folder),{selected->key,selected->inbetween},retas::default_batch_image_codecs(svd_import_settings()));closes->flush();return;
    }
    const auto initial=sequence_?sequence_->current_directory():QString{};
    const auto path=QFileDialog::getOpenFileName(this,"选择镜头信息文件",initial,"RETAS Cut (*.mn6 *.mng)");if(!alive||path.isEmpty())return;
    auto settings=cut_folder_load_settings();
#ifdef Q_OS_WIN
    settings.model_root=native_path(path).parent_path().string();
#endif
    auto root=std::make_shared<retas::CutFolderRoot>(retas::CutFolderRoot::load(native_path(path),settings));closes->add([root]{root->close();});root->expand_children(0,{settings.image_extensions,{},native_preferences_encoding()});
    const auto selected=choose_swf(this,false,root->archive().info.kind==2);if(!selected||!alive){closes->flush();return;}
    retas::CutFolderSwfPackageOptions options;options.channels=(selected->layout?1u:0u)|(selected->background?2u:0u)|(selected->key?4u:0u)|(selected->inbetween?8u:0u);options.export_whole=selected->whole;options.registed_score=selected->registered;options.enable_score_layer=selected->enabled;options.core_retas_score=selected->core_score;options.no_create_no_image_folder=selected->omit_empty;
#ifdef Q_OS_WIN
    options.output_model_root=(native_path(selected->folder)/root->directory().filename()).string();
#else
    options.output_model_root="C:\\Output\\"+root->directory().filename().string();
#endif
    retas::export_cut_folder_swf_package(*root,native_path(selected->folder),options,retas::default_batch_image_codecs(svd_import_settings()));closes->flush();
}
}
