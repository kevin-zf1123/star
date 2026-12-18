#include "dialogs/preference_file_dialog.hpp"
#include "main_window.hpp"
#include "dialogs/new_cut_dialog.hpp"
#include "panels/sequence_panel.hpp"
#include "cut_folder_preferences.hpp"
#include "retas/score_workflow.hpp"
#include "retas/legacy_text.hpp"
#include <QLineEdit>
#include "dialogs/score_editor.hpp"
#include "dialogs/color_chart_editor.hpp"
#include "platform_paths.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include "preference_settings.hpp"
#include <QSpinBox>
#include <QPointer>
#include <QScopeGuard>

namespace paintman {
namespace {
QString key(const QString& path){if(path.isEmpty())return {};QFileInfo file(path);auto value=file.canonicalFilePath();if(value.isEmpty())value=file.absoluteFilePath();value=QDir::cleanPath(value);
#ifdef Q_OS_WIN
    value=value.toCaseFolded();
#endif
    return value;
}
}
ScoreEditor* MainWindow::active_score() const {
    if(active_view_)return dynamic_cast<ScoreEditor*>(active_view_.data());
    auto* host=workspace_->activeSubWindow();return host?dynamic_cast<ScoreEditor*>(host->widget()):nullptr;
}
void MainWindow::refresh_score_views(const std::shared_ptr<retas::ScoreDocument>& document,ScoreEditor* source){
    const QPointer<MainWindow> alive(this);const auto hosts=views_;for(const auto& host:hosts)if(host)if(auto* view=dynamic_cast<ScoreEditor*>(host->widget());view&&view!=source&&view->document()==document){view->refresh();if(!alive)return;}update_context();
}
bool MainWindow::settle_score_views(const std::shared_ptr<retas::ScoreDocument>& document){
    const QPointer<MainWindow> alive(this);std::vector<QPointer<ScoreEditor>> editors;for(const auto& host:views_)if(host)if(auto* score=dynamic_cast<ScoreEditor*>(host->widget());score&&score->document()==document)editors.emplace_back(score);
    for(const auto& editor:editors)if(!editor||editor->document()!=document||!editor->finish_edit()||!alive)return false;return true;
}
void MainWindow::add_score(std::shared_ptr<retas::ScoreDocument> document,const QString& title){
    document->set_history_limit(PreferenceSettings().history_limit());
    auto* editor=new ScoreEditor(document);editor->changed=[this,document,editor]{refresh_score_views(document,editor);};editor->error=[this](const QString& message){error(message);};add_view(editor,title);update_context();
}
void MainWindow::open_score(const QString& path){
    const auto identity=key(path);
    for(const auto& host:views_)if(host)if(auto* editor=dynamic_cast<ScoreEditor*>(host->widget());editor&&key(ui_path(editor->document()->path()))==identity){select_document_view(host);return;}
    auto document=std::make_shared<retas::ScoreDocument>(retas::ScoreDocument::open(native_path(path)));add_score(std::move(document),QFileInfo(path).fileName());
}
void MainWindow::new_cut_folder(){
    const QPointer<MainWindow> alive(this);const auto selected=choose_new_cut(this);if(!alive||!selected)return;
    selected->save_preferences();
    auto root=retas::CutFolderRoot::create(selected->parent,selected->settings);if(!root)throw std::runtime_error("目标镜头文件夹已存在，未覆盖任何内容。");const auto directory=root->directory();root->close();
    if(!alive)return;const QPointer<SequencePanel> browser(sequence_);if(!browser||!browser->open_directory(ui_path(directory))||!alive)return;
    if(!selected->score.create_score)return;
    const auto closes=native_owner_closes_;closes->flush();const auto close_on_exit=qScopeGuard([closes]{try{closes->flush();}catch(...){}});
    try{
        retas::ScoreGeneral general;general.frame_count=selected->score.frame_count;general.layer_count=selected->settings.layout.layer_count;general.fps=24;general.frame_display=8;general.guide_line=6;general.page=144;general.settings.resize(6);general.visibility.resize(7);general.scene=retas::score_cut_number(selected->settings.metadata.text_1c);general.cut=retas::score_cut_number(selected->settings.metadata.text_28);
        auto workflow=std::make_shared<retas::ScoreWorkflow>(retas::ScoreDocument::create(general,selected->score.add_background),cut_folder_load_settings());closes->add([workflow]{workflow->close();});const auto path=directory/(directory.filename().string()+".sxf");workflow->save(path);closes->flush();if(alive)open_score(ui_path(path));
    }catch(const std::exception& e){if(alive)error("镜头已创建，但摄影表创建失败："+QString::fromUtf8(e.what()));}
}
void MainWindow::new_score(){
    QDialog dialog(this);dialog.setObjectName("score-new");dialog.setWindowTitle("新建摄影表");QFormLayout layout(&dialog);
    PreferenceSettings saved;const QString prefix="Data/NewScoreDlg/";
    QSpinBox frames,layers,fps,scene,cut,display,guide,page;frames.setObjectName("score-new-frames");layers.setObjectName("score-new-layers");fps.setObjectName("score-new-fps");
    frames.setRange(4,retas::score_max_frames);frames.setValue(saved.value(prefix+"Length",48).toInt());layers.setRange(1,retas::score_max_layers);layers.setValue(saved.value(prefix+"LayerCount",6).toInt());fps.setRange(1,65535);fps.setValue(saved.value(prefix+"FPS",24).toInt());
    const auto number=[&](const QString& name){retas::ScoreNumber value{};value[3]=1;const auto bytes=saved.value(prefix+name).toByteArray();if(bytes.size()==8)std::copy(bytes.begin(),bytes.end(),value.begin());return value;};
    auto scene_value=number("Scene"),cut_value=number("CutNumber");
    const auto read_number=[](const retas::ScoreNumber& n){return int((std::uint32_t(n[0])<<24)|(std::uint32_t(n[1])<<16)|(std::uint32_t(n[2])<<8)|n[3]);};
    scene.setRange(INT_MIN,INT_MAX);scene.setValue(read_number(scene_value));cut.setRange(INT_MIN,INT_MAX);cut.setValue(read_number(cut_value));display.setRange(0,65535);display.setValue(saved.value(prefix+"FrameDisp",8).toInt());guide.setRange(0,65535);guide.setValue(saved.value(prefix+"GuideLine",6).toInt());page.setRange(0,65535);page.setValue(saved.value(prefix+"Page",144).toInt());
    QCheckBox background("包含背景层");background.setChecked(saved.value(prefix+"AddBGLayer",0).toInt()!=0);layout.addRow("帧数",&frames);layout.addRow("图层数",&layers);layout.addRow("帧率",&fps);layout.addRow("场景",&scene);layout.addRow("镜头",&cut);layout.addRow("帧显示",&display);layout.addRow("辅助线间隔",&guide);layout.addRow("每页帧数",&page);layout.addRow(&background);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return;
    const auto set_number=[](retas::ScoreNumber& n,int value){for(int i=0;i<4;++i)n[i]=std::uint8_t(std::uint32_t(value)>>(24-8*i));};set_number(scene_value,scene.value());set_number(cut_value,cut.value());
    // Accepted dialog preferences are published before allocation, as in4FBF80.
    saved.setValue(prefix+"Length",frames.value());saved.setValue(prefix+"LayerCount",layers.value());saved.setValue(prefix+"FPS",fps.value());saved.setValue(prefix+"AddBGLayer",int(background.isChecked()));saved.setValue(prefix+"CurrentFrame",0);saved.setValue(prefix+"CurrentLayer",0);saved.setValue(prefix+"FrameDisp",display.value());saved.setValue(prefix+"GuideLine",guide.value());saved.setValue(prefix+"Page",page.value());saved.setValue(prefix+"Scene",QByteArray(reinterpret_cast<const char*>(scene_value.data()),8));saved.setValue(prefix+"CutNumber",QByteArray(reinterpret_cast<const char*>(cut_value.data()),8));
    retas::ScoreGeneral general;general.frame_count=frames.value();general.layer_count=layers.value();general.fps=std::uint16_t(fps.value());general.scene=scene_value;general.cut=cut_value;general.frame_display=display.value();general.guide_line=guide.value();general.page=page.value();general.settings.resize(6);general.visibility.resize(7);
    add_score(std::make_shared<retas::ScoreDocument>(retas::ScoreDocument::create(general,background.isChecked())),QString("未命名摄影表 %1").arg(++unnamed_));
}
void MainWindow::insert_score_layer(){
    const QPointer<MainWindow> alive(this);const QPointer<ScoreEditor> editor(active_score());if(!editor)return;const auto document=editor->document();
    if(!settle_score_views(document)||!alive||!editor)return;const auto generation=document->state_generation();const auto layer=document->data().general.current_layer;
    const auto closes=native_owner_closes_;closes->flush();const auto close_on_exit=qScopeGuard([closes]{try{closes->flush();}catch(...){}});
    auto workflow=std::make_shared<retas::ScoreWorkflow>(*document,cut_folder_load_settings());closes->add([workflow]{workflow->close();});workflow->refresh_cut_folder();
    const auto* root=workflow->cut_folder();const bool associated=root!=nullptr;const auto directory=associated?root->directory():std::filesystem::path{};const auto kind=associated?root->archive().info.kind:0;closes->flush();
    PreferenceSettings saved;const QString prefix="Data/ScoreInsertLayerDlg/";
    QPointer<QDialog> dialog=new QDialog(this);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("score-insert-layer");dialog->setWindowTitle("插入摄影表层");auto* form=new QFormLayout(dialog);auto* name=new QLineEdit(dialog);name->setObjectName("score-layer-name");form->addRow("名称",name);
    auto* forward=new QCheckBox("插入到当前层之前",dialog);forward->setObjectName("score-layer-forward");forward->setChecked(saved.value(prefix+"InsertForward",1).toInt()!=0);form->addRow(forward);
    auto* create=new QCheckBox("在关联镜头中创建画稿文件夹",dialog);create->setObjectName("score-insert-cel-layer");create->setChecked(associated&&saved.value(prefix+"InsertCelLayer",0).toInt()!=0);create->setEnabled(associated);form->addRow(create);
    auto* message=new QLabel(dialog);form->addRow(message);auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,[&]{try{const auto value=name->text();const auto bytes=retas::encode_cp936(value.toStdString());if(value.isEmpty())throw std::invalid_argument("请输入层名称。");for(const auto& row:document->data().primary_layers)if(QString::fromStdString(retas::decode_cp936(row.name)).compare(value,Qt::CaseInsensitive)==0)throw std::invalid_argument("摄影表已有同名层。");if(bytes.size()>65535||value.contains(QChar(0)))throw std::invalid_argument("层名称过长或包含空字符。");if(create->isChecked()&&(value=="."||value==".."||value.contains('/')||value.contains('\\')||value.contains(':')))throw std::invalid_argument("画稿文件夹名称不能包含路径分隔符。");dialog->accept();}catch(const std::exception& e){message->setText(QString::fromUtf8(e.what()));}});connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog||!alive)return;
    saved.setValue(prefix+"InsertForward",int(forward->isChecked()));saved.setValue(prefix+"InsertCelLayer",int(associated&&create->isChecked()));
    if(!editor||active_score()!=editor||document->state_generation()!=generation||editor->has_pending_edit())return;
    const auto bytes=retas::encode_cp936(name->text().toStdString());if(!document->insert_layer(layer+(forward->isChecked()?0:1),bytes))return;
    const auto refresh_after=qScopeGuard([alive,document]{if(alive)try{alive->refresh_score_views(document);}catch(...){}});
    // Native insertion publishes the paired row before its optional directory
    // side effects; filesystem failure must not roll back that history item.
    if(associated&&create->isChecked()){
        const auto child=native_path(name->text());if(child.empty()||child.has_parent_path()||child=="."||child=="..")throw std::invalid_argument("无效的画稿文件夹名称。");
        std::vector<std::filesystem::path> parents;if(kind==1)parents={directory/"Key Animation",directory/"Inbetween"};else parents={directory};
        for(const auto& parent:parents){if(!std::filesystem::is_directory(std::filesystem::symlink_status(parent)))throw std::runtime_error("关联画稿父文件夹不可用。");const auto target=parent/child;if(!std::filesystem::create_directory(target))continue;try{auto folder=retas::CelFolder::open(target);folder.close();}catch(...){std::error_code ignored;std::filesystem::remove(target/"cfinfo.cf6",ignored);std::filesystem::remove(target,ignored);throw;}}
    }
}
void MainWindow::edit_score_frames(bool insert){
    const QPointer<MainWindow> alive(this);const QPointer<ScoreEditor> editor(active_score());if(!editor)return;const auto document=editor->document();
    if(!settle_score_views(document)||!alive||!editor)return;const auto generation=document->state_generation();const auto frame=document->data().general.current_frame;
    PreferenceSettings saved;const QString prefix=insert?"Data/ScoreInsertFrameDlg/":"Data/ScoreDeleteFrameDlg/";
    QPointer<QDialog> dialog=new QDialog(this);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName(insert?"score-insert-frames":"score-delete-frames");dialog->setWindowTitle(insert?"插入帧":"删除帧");auto* form=new QFormLayout(dialog);
    auto* count=new QSpinBox(dialog);count->setObjectName("score-frame-count");count->setRange(1,retas::score_max_frames);count->setValue(saved.value(prefix+(insert?"InsertCount":"DeleteCount"),1).toInt());form->addRow("帧数",count);
    auto* forward=new QCheckBox("插入到当前帧之前",dialog);forward->setObjectName("score-insert-forward");forward->setChecked(saved.value(prefix+"InsertForward",1).toInt()!=0);if(insert)form->addRow(forward);else forward->hide();
    auto* motion=new QCheckBox("移动摄影指示",dialog);motion->setObjectName("score-move-objects");motion->setChecked(saved.value(prefix+"MoveOjects",0).toInt()!=0);form->addRow(motion);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog||!alive)return;
    saved.setValue(prefix+(insert?"InsertCount":"DeleteCount"),count->value());saved.setValue(prefix+"MoveOjects",int(motion->isChecked()));if(insert)saved.setValue(prefix+"InsertForward",int(forward->isChecked()));
    if(!editor||active_score()!=editor||editor->document()!=document||document->state_generation()!=generation||editor->has_pending_edit())return;
    if(insert)document->insert_frames(frame+(forward->isChecked()?0:1),count->value(),motion->isChecked());else document->delete_frames(frame,count->value(),motion->isChecked());
    if(alive)refresh_score_views(document);
}
bool MainWindow::score_path_in_use(const QString& path,const retas::ScoreDocument* except) const {
    const auto identity=key(path);if(identity.isEmpty())return false;
    for(const auto& host:views_)if(host)if(auto* score=dynamic_cast<ScoreEditor*>(host->widget());score&&score->document().get()!=except&&key(ui_path(score->document()->path()))==identity)return true;
    return false;
}
bool MainWindow::save_score(ScoreEditor* editor,bool save_as){
    if(!editor)return false;
    const QPointer<MainWindow> alive(this);const QPointer<ScoreEditor> view(editor);const auto document=editor->document();
    if(!settle_score_views(document)||!alive||!view||view->document()!=document)return false;
    auto path=ui_path(document->path());const auto generation=document->state_generation();
    if(save_as||path.isEmpty()){
        QFileDialog dialog(this,"保存摄影表",path);
        dialog.setObjectName("score-save-as");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setNameFilters({"RETAS Score (*.sxf)","CoreRETAS Score (*.tsf)","Score CSV (*.csv)"});
        restore_preference_file_dialog(dialog,"SaveScore",path);
        const auto set_suffix=[&dialog](const QString& filter){
            dialog.setDefaultSuffix(filter.contains("*.csv")?"csv":filter.contains("*.tsf")?"tsf":"sxf");
        };
        set_suffix(dialog.selectedNameFilter());
        connect(&dialog,&QFileDialog::filterSelected,&dialog,set_suffix);
        const auto accepted=dialog.exec()==QDialog::Accepted;
        if(!alive||!view||view->document()!=document||document->state_generation()!=generation||!accepted)return false;
        path=dialog.selectedFiles().value(0);if(path.isEmpty())return false;remember_preference_file_dialog(dialog,"SaveScore");
    }
    if(QFileInfo(path).suffix().isEmpty())throw std::invalid_argument("摄影表保存路径缺少扩展名。");
    const auto extension=QFileInfo(path).suffix().toLower();if(extension!="sxf"&&extension!="tsf"&&extension!="csv"){error("摄影表保存需要 .sxf、.tsf 或 .csv 扩展名。");return false;}
    if(score_path_in_use(path,document.get())){error("另一个摄影表已占用此保存路径。");return false;}
    for(const auto& state:file_states_)if(key(state.source_path)==key(path)){error("另一个画稿已占用此保存路径。");return false;}
    for(const auto& host:views_)if(host)if(auto* chart=dynamic_cast<ColorChartEditor*>(host->widget());chart&&key(ui_path(chart->document()->path))==key(path)){error("另一个色指定表已占用此保存路径。");return false;}
    for(auto* chart:chart_palettes_)if(chart&&key(ui_path(chart->document()->path))==key(path)){error("常驻色指定表已占用此保存路径。");return false;}
    try{if(extension=="sxf")document->save(native_path(path));else document->save_interchange(native_path(path));}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));return false;}
    if(!alive)return true;
    try{
        for(const auto& host:views_)if(host)if(auto* sibling=dynamic_cast<ScoreEditor*>(host->widget());sibling&&sibling->document()==document)if(extension=="sxf")host->setProperty("base-title",QFileInfo(path).fileName());
        touch_recent_file(path);update_context();
    }catch(...){/* Disk and Score baseline have committed. */}
    return true;
}
bool MainWindow::confirm_close_score(ScoreEditor* editor){
    if(!editor)return true;
    const QPointer<MainWindow> alive(this);const QPointer<ScoreEditor> view(editor);const auto document=editor->document();
    if(!settle_score_views(document)||!alive||!view||view->document()!=document)return false;if(!document->modified())return true;
    const auto path=document->path();const auto generation=document->state_generation();
    const auto valid=[&]{return alive&&view&&view->document()==document&&document->path()==path&&document->state_generation()==generation;};PreferenceSettings settings;
    const bool eligible=!path.empty()&&QFileInfo::exists(ui_path(path));
    if(close_save_policy(settings).decide(retas::FileDocumentKind::Score,true,true,eligible)==retas::CloseSaveDecision::Save)return save_score(editor)&&alive&&view&&!document->modified();
    const auto response=QMessageBox::question(this,"保存更改","关闭前保存当前摄影表的更改？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
    if(!valid()||response==QMessageBox::Cancel)return false;
    return response!=QMessageBox::Save||(save_score(editor)&&alive&&view&&!document->modified());
}
}
