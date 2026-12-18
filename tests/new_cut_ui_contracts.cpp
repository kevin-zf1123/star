#include "main_window.hpp"
#include "dialogs/new_cut_dialog.hpp"
#include "dialogs/cut_metadata_editor.hpp"
#include "panels/browser_settings.hpp"
#include "retas/cut_folder_swf_export.hpp"
#include <QPlainTextEdit>
#include "cut_folder_preferences.hpp"
#include "preference_settings.hpp"
#include "platform_paths.hpp"
#include "dialogs/score_editor.hpp"
#include "retas/paper_preferences.hpp"
#include "retas/legacy_text.hpp"
#include <QApplication>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <cmath>
#include <limits>
using namespace paintman;using namespace retas;
namespace {
int checks{};void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
template<class T>T* field(QDialog& dialog,const char* name){auto* result=dialog.findChild<T*>(name);if(!result)throw std::runtime_error(std::string("Missing field: ")+name);return result;}
void accept(QDialog& dialog){dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();}
QString drive(MainWindow& window,const std::function<void(QDialog&)>& body){
    QString callback_error,reported;QTimer errors;QObject::connect(&errors,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top)){reported=box->text();box->accept();}});errors.start(5);
    QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("new-cut-dialog");try{check(dialog,"NewCut command opens actual dialog");body(*dialog);}catch(const std::exception& e){callback_error=e.what();if(dialog)dialog->reject();}});
    auto* action=window.findChild<QAction*>("FILE_NEW_CUTFOLDER");check(action&&action->isEnabled(),"NewCut is application-wide without a document");action->trigger();errors.stop();if(!callback_error.isEmpty())throw std::runtime_error(callback_error.toStdString());return reported;
}
void destination(QDialog& dialog,const QString& parent,const QString& name){field<QLineEdit>(dialog,"new-cut-parent")->setText(parent);field<QCheckBox>(dialog,"new-cut-auto-name")->setChecked(false);field<QLineEdit>(dialog,"new-cut-name")->setText(name);}
void edit_history(QDialog& outer,const QStringList& values,bool fixed){
    QString failure;QTimer::singleShot(0,[&]{auto* dialog=outer.findChild<QDialog*>("new-cut-title-history");try{check(dialog,"nested title history opens");auto* list=field<QListWidget>(*dialog,"title-history-records");list->clear();list->addItems(values);field<QCheckBox>(*dialog,"title-history-fixed")->setChecked(fixed);accept(*dialog);}catch(const std::exception& e){failure=e.what();if(dialog)dialog->reject();}});field<QPushButton>(outer,"new-cut-edit-titles")->click();if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
}
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setOrganizationName("RETAS-NewCut-test");app.setApplicationName("NewCut");QTemporaryDir temporary;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temporary.path());
try{
    const auto preferences=native_path(temporary.path()+"/preferences");configure_native_preferences(preferences,{65001});PreferenceSettings saved;
    {MainWindow window;check(drive(window,[&](QDialog& dialog){check(field<QSpinBox>(dialog,"new-cut-frames")->value()==48&&field<QSpinBox>(dialog,"new-cut-layers")->value()==4,"native NewCut scalar defaults");check(field<QComboBox>(dialog,"new-cut-paper")->count()==26,"four papers plus separator custom and twenty fixed presets");check(field<QDoubleSpinBox>(dialog,"new-cut-width")->value()==1280&&field<QDoubleSpinBox>(dialog,"new-cut-height")->value()==960,"initial dimensions come from AnimationPaper frame rather than page720x540");check(field<QLineEdit>(dialog,"new-cut-name")->text()=="C-001-0001","default native automatic name");dialog.reject();}).isEmpty(),"cancel reports no failure");check(!std::filesystem::exists(preferences/"Data/NewPantCutDlg/pref.pff"),"NewCut Cancel creates no preference owner");}
    saved.setValue("Data/TitleRecord/RecCount",4);for(int i=0;i<4;++i)saved.setValue(QString("Data/TitleRecord/Record%1").arg(i+1),QStringList{"X","A","X","B"}[i]);saved.setValue("Data/TitleRecord/Fixed",0);flush_native_preferences();
    {MainWindow window;drive(window,[&](QDialog& dialog){edit_history(dialog,{"Manual","Other"},true);field<QComboBox>(dialog,"new-cut-title")->setEditText("Cancelled");dialog.reject();});check(saved.value("Data/TitleRecord/Record1").toString()=="X"&&saved.value("Data/TitleRecord/Fixed").toInt()==0,"inner history OK remains draft when outer NewCut cancels");}
    PaperPreferences papers;papers.current=0;auto paper=default_paper_preferences().papers.front();paper.name="制作纸张";paper.unit=1;paper.resolution=144;paper.lengths[0]={800,0,144};paper.lengths[1]={600,0,144};paper.lengths[2]={.25,1,300};papers.papers={paper};save_paper_preferences(preferences,papers,{65001});
    const auto parent=temporary.path()+"/cuts";std::filesystem::create_directory(native_path(parent));
    {MainWindow window;const auto failure=drive(window,[&](QDialog& dialog){field<QLineEdit>(dialog,"new-cut-parent")->setText(parent);field<QComboBox>(dialog,"new-cut-title")->setEditText("测试标题");field<QSpinBox>(dialog,"new-cut-dpi")->setValue(288);auto* unit=field<QComboBox>(dialog,"new-cut-unit");unit->setCurrentIndex(unit->findData(1));field<QSpinBox>(dialog,"new-cut-frames")->setValue(12);field<QSpinBox>(dialog,"new-cut-layers")->setValue(2);auto* folders=field<QTableWidget>(dialog,"new-cut-layer-folders");folders->item(1,1)->setCheckState(Qt::Checked);folders->item(1,2)->setCheckState(Qt::Checked);accept(dialog);});check(failure.isEmpty(),"named paper NewCut creates successfully");
        const auto directory=native_path(parent)/"C-001-0001";const auto wire=decode_mn6_archive(read_file(directory/"C-001-0001.mn6"));check(wire.info.kind==2&&wire.info.text_04==encode_cp936("测试标题")&&wire.info.paper_name==encode_cp936("制作纸张"),"actual MN6 contains selected paper and title inCP936");check(std::bit_cast<double>(wire.info.base.lengths[0].value_bits)==720&&std::bit_cast<double>(wire.info.base.lengths[2].value_bits)==0&&std::bit_cast<double>(wire.info.base.lengths[14].value_bits)==720,"NewCut preserves constructor page origin and image fields");check(std::bit_cast<double>(wire.info.base.lengths[4].value_bits)==800&&wire.info.base.lengths[4].unit==0&&std::bit_cast<double>(wire.info.base.lengths[4].dpi_bits)==288&&std::bit_cast<double>(wire.info.base.lengths[6].dpi_bits)==300,"named paper converts only standard referenceDPI and retains margin reference");check(std::filesystem::exists(directory/"A/A+")&&std::filesystem::exists(directory/"A/A-")&&std::filesystem::exists(directory/"-BG"),"actual native layer/subfolder layout is created");auto score=ScoreDocument::open(directory/"C-001-0001.sxf");check(score.data().general.frame_count==12&&score.data().general.layer_count==2&&score.data().primary_layers[0].name==ascii("A"),"optional Score uses accepted dimensions and raw background flag");auto root=CutFolderRoot::load(directory/"C-001-0001.mn6",cut_folder_load_settings());check(root.archive().info.text_04==encode_cp936("测试标题"),"GUI metadata encoding reopens real CutFolder");root.save();const auto first_save=read_file(directory/"C-001-0001.mn6");root.close();auto reloaded=CutFolderRoot::load(directory/"C-001-0001.mn6",cut_folder_load_settings());check(reloaded.archive().info.text_04==encode_cp936("测试标题")&&reloaded.archive().info.paper_name==encode_cp936("制作纸张"),"CP936 metadata survives MN6 save and reopen");reloaded.save();check(read_file(directory/"C-001-0001.mn6")==first_save,"second canonical CP936 save is stable");reloaded.close();auto management=CutFolderRoot::load(directory/"C-001-0001.mng",cut_folder_load_settings());check(management.archive().info.text_04==encode_cp936("测试标题"),"real MNG loads CP936 title using explicit encoding");management.close();auto ascii_settings=cut_folder_load_settings();ascii_settings.metadata_encoding={20127};bool rejected=false;try{auto invalid=CutFolderRoot::load(directory/"C-001-0001.mn6",ascii_settings);invalid.close();}catch(const std::invalid_argument&){rejected=true;}check(rejected,"default ASCII metadata profile still rejects CP936");check(saved.value("Data/TitleRecord/Record1").toString()=="测试标题"&&saved.value("Data/NewPantCutDlg/AnimationPaper/PaperName").toString()=="制作纸张","accepted title MRU and all paper fields persist natively");}
    {saved.setValue("Data/NewPantCutDlg/ValidPaper",37);MainWindow window;check(drive(window,[&](QDialog& dialog){destination(dialog,parent,"Custom");field<QCheckBox>(dialog,"new-cut-score")->setChecked(false);field<QComboBox>(dialog,"new-cut-paper")->setCurrentIndex(2);field<QSpinBox>(dialog,"new-cut-dpi")->setValue(144);auto* unit=field<QComboBox>(dialog,"new-cut-unit");unit->setCurrentIndex(unit->findData(1));field<QDoubleSpinBox>(dialog,"new-cut-width")->setValue(1.12);field<QDoubleSpinBox>(dialog,"new-cut-height")->setValue(7.654321);accept(dialog);}).isEmpty(),"custom accepts native truncated physical minimum");const auto directory=native_path(parent)/"Custom";const auto data=decode_mn6_archive(read_file(directory/"Custom.mn6"));check(data.info.field_54==37&&std::abs(std::bit_cast<double>(data.info.base.lengths[4].value_bits)-1.12)<1e-10&&std::abs(std::bit_cast<double>(data.info.base.lengths[5].value_bits)-7.654321)<1e-10,"custom retains ValidPaper and typed fractional physical values");check(std::bit_cast<double>(data.info.base.lengths[6].value_bits)==0&&std::bit_cast<double>(data.info.base.lengths[10].value_bits)==2.2&&!std::filesystem::exists(directory/"Custom.sxf"),"type2 custom clears ordinary margins only and honors CreateScore off");}
    {MainWindow window;check(drive(window,[&](QDialog& dialog){destination(dialog,parent,"Fixed");field<QComboBox>(dialog,"new-cut-paper")->setCurrentIndex(21);check(field<QComboBox>(dialog,"new-cut-unit")->currentData().toInt()==0,"fixed pixel selection forces pixel unit");field<QSpinBox>(dialog,"new-cut-dpi")->setValue(300);field<QCheckBox>(dialog,"new-cut-score")->setChecked(true);field<QCheckBox>(dialog,"new-cut-background")->setChecked(true);field<QComboBox>(dialog,"new-cut-title")->setEditText("NotInserted");edit_history(dialog,{"Manual","Duplicate","Manual"},true);accept(dialog);}).isEmpty(),"fixed preset NewCut creates successfully");const auto directory=native_path(parent)/"Fixed";const auto data=decode_mn6_archive(read_file(directory/"Fixed.mn6"));check(data.info.field_54==0&&data.info.base.lengths[4].unit==0&&std::bit_cast<double>(data.info.base.lengths[4].value_bits)==1920&&std::bit_cast<double>(data.info.base.lengths[5].value_bits)==1080,"full native preset index selects1920x1080 and ValidPaper0");check(ScoreDocument::open(directory/"Fixed.sxf").data().primary_layers[0].name==ascii("-BG")&&!std::filesystem::exists(directory/"B"),"raw background flag controls Score naming and native directory count separately");check(saved.value("Data/TitleRecord/Fixed").toInt()==1&&saved.value("Data/TitleRecord/RecCount").toInt()==10&&saved.value("Data/TitleRecord/Record1").toString()=="Manual"&&saved.value("Data/TitleRecord/Record3").toString()=="Manual","Fixed preserves manual duplicate records and blocks automatic insertion");}
    {
        auto settings=cut_folder_load_settings();
        const auto cut=native_path(parent)/"Fixed";
        auto original=CutFolderRoot::load(cut/"Fixed.mn6",settings);
        QTimer::singleShot(0,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            field<QComboBox>(*dialog,"cut-record-name")->setEditText("检查员");
            dialog->findChild<QPlainTextEdit*>()->setPlainText("需要修改");
            accept(*dialog);
        });
        check(edit_cut_metadata(nullptr,original,settings,CutEdit::Check),"accept category check through the editor");
        check(saved.value("Data/NameRecord/Record1").toString()=="检查员"&&saved.value("Data/TitleRecord/Record1").toString()=="Manual","NameRecord is independent of titles");
        auto model=Mn6Model{};model.text_54=encode_cp936("指示");model.text_60=encode_cp936("制作");model.text_6c=encode_cp936("说明");
        original.set_direction({},model,settings,123);
        original.set_category_progress(0,0,encode_cp936("绘制"),456);
        original.close();
        auto reopened=CutFolderRoot::load(cut/"Fixed.mn6",settings);
        const auto& category=reopened.archive().categories[0][0];
        check(category.second_text==encode_cp936("绘制")&&category.time==456&&category.children.size()==1&&category.children[0].second_text==encode_cp936("需要修改"),"CP936 names, notes and date survive root close/reopen");
        check(reopened.archive().models.size()==1&&reopened.archive().models[0].time==123&&reopened.archive().models[0].field_00==1&&reopened.archive().models[0].text_54==model.text_54,"direction survives model binding and reopen");
        QTimer::singleShot(0,[]{auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());field<QComboBox>(*dialog,"cut-record-name")->setEditText("丢弃");dialog->reject();});
        check(!edit_cut_metadata(nullptr,reopened,settings,CutEdit::Progress)&&!reopened.dirty()&&saved.value("Data/NameRecord/Record1").toString()=="检查员","cancel leaves progress and history intact");
        const auto packages=native_path(parent)/"cut-packages";std::filesystem::create_directories(packages);
        retas::CutFolderSwfPackageOptions package;package.output_model_root="C:\\Output\\Fixed";
        reopened.expand_children(0,{settings.image_extensions,{},native_preferences_encoding()});
        const auto exported=retas::export_cut_folder_swf_package(reopened,packages,package);
        auto exported_root=CutFolderRoot::load(exported.archive_path,settings);
        check(exported_root.archive().categories[0][0].children.front().second_text==encode_cp936("需要修改")&&exported_root.archive().models.front().text_60==encode_cp936("制作"),"actual SWF package writes CP936 category and direction metadata");exported_root.close();
        reopened.close();
        saved.setValue("Data/BrowseSettingDlg/FileType",0x4343454cu);saved.setValue("Data/BrowseSettingDlg/LayerType",0x10000100u);saved.setValue("Data/BrowseSettingDlg/BitCount",64);
        NativeOwnerCloseQueue film_queue;
        const auto frame=create_film_image(ui_path(cut),ui_path(cut/"A"),3,film_queue);
        check(film_slots(ui_path(cut/"A"))==QStringList{QString{},QString{},QString{},frame},"film presentation retains empty CF06 slots");
        check(QFileInfo(frame).fileName()=="A0004.cel"&&decode_cel(read_file(native_path(frame))).active_plane()->raster->depth==64,"film creation uses CutFolder, native filename, family and depth");
        check(load_native_cel_folder_index(read_file(cut/"A"/"cfinfo.cf6")).entries[0].position==3,"film creation publishes selected CF06 slot");
    }
    {saved.setValue("Data/TitleRecord/Fixed",0);MainWindow window;drive(window,[&](QDialog& dialog){destination(dialog,parent,"History");field<QCheckBox>(dialog,"new-cut-score")->setChecked(false);field<QComboBox>(dialog,"new-cut-title")->setEditText("Manual");accept(dialog);});check(saved.value("Data/TitleRecord/Record1").toString()=="Manual"&&saved.value("Data/TitleRecord/Record3").toString()=="Manual","MRU moves first duplicate only and retains later duplicates");}
    {const auto original=read_file(native_path(parent)/"Fixed/Fixed.mn6");const auto title=saved.value("Data/TitleRecord/Record1");MainWindow window;drive(window,[&](QDialog& dialog){destination(dialog,parent,"Fixed");field<QComboBox>(dialog,"new-cut-title")->setEditText("Rejected");accept(dialog);check(dialog.isVisible()&&!field<QLabel>(dialog,"new-cut-error")->text().isEmpty(),"existing target keeps NewCut open with validation error");dialog.reject();});check(read_file(native_path(parent)/"Fixed/Fixed.mn6")==original&&saved.value("Data/TitleRecord/Record1")==title,"rejected creation changes neither existing files nor title history");}
    {const auto blocked=temporary.path()+"/blocked-parent";std::filesystem::create_directory(native_path(blocked));MainWindow window;const auto error=drive(window,[&](QDialog& dialog){destination(dialog,blocked,"AfterAccept");field<QComboBox>(dialog,"new-cut-title")->setEditText("FailureTitle");QObject::connect(&dialog,&QDialog::finished,&window,[&](int result){if(result==QDialog::Accepted){std::filesystem::remove(native_path(blocked));write_file_atomic(native_path(blocked),ascii("block"));}});accept(dialog);});check(!error.isEmpty()&&saved.value("Data/NewPantCutDlg/FolderName").toString()=="AfterAccept"&&saved.value("Data/TitleRecord/Record1").toString()=="FailureTitle","filesystem failure after acceptance retains accepted preferences and MRU");check(read_file(native_path(blocked))==ascii("block"),"creator failure preserves external parent replacement");}
    {MainWindow window;check(drive(window,[&](QDialog& dialog){destination(dialog,parent,"TextLimit");field<QCheckBox>(dialog,"new-cut-score")->setChecked(false);const auto before=saved.value("Data/TitleRecord/Record1");field<QLineEdit>(dialog,"new-cut-Memo")->setText(QString(22000,QChar(0x4e2d)));accept(dialog);check(dialog.isVisible()&&saved.value("Data/TitleRecord/Record1")==before,"oversized encoded memo stays in draft without poisoning pending preferences");field<QLineEdit>(dialog,"new-cut-Memo")->setText("Short");accept(dialog);}).isEmpty(),"same dialog recovers after encoded memo validation");flush_native_preferences();check(std::filesystem::exists(native_path(parent)/"TextLimit/TextLimit.mn6"),"shortened memo creates and flushes successfully");}
    {MainWindow window;check(drive(window,[&](QDialog& dialog){destination(dialog,parent,"MngTextLimit");field<QCheckBox>(dialog,"new-cut-score")->setChecked(false);const auto before=saved.value("Data/TitleRecord/Record1");field<QComboBox>(dialog,"new-cut-title")->setEditText(QString(128,QChar(0x4e2d)));accept(dialog);check(dialog.isVisible()&&saved.value("Data/TitleRecord/Record1")==before&&!std::filesystem::exists(native_path(parent)/"MngTextLimit"),"256 CP936 bytes reject MNG title before preferences or filesystem publication");field<QComboBox>(dialog,"new-cut-title")->setEditText(QString(127,QChar(0x4e2d)));accept(dialog);}).isEmpty(),"same dialog accepts 254-byte MNG title after shortening");check(std::filesystem::exists(native_path(parent)/"MngTextLimit/MngTextLimit.mng"),"accepted CP936 title creates real MNG");}
    {MainWindow window;drive(window,[&](QDialog& dialog){destination(dialog,parent,"Unused");field<QComboBox>(dialog,"new-cut-title")->setEditText("ASCII");field<QCheckBox>(dialog,"new-cut-auto-name")->setChecked(true);field<QComboBox>(dialog,"new-cut-name-type")->setCurrentIndex(3);const auto stale=field<QLineEdit>(dialog,"new-cut-name")->text();field<QComboBox>(dialog,"new-cut-title")->setEditText("中文");accept(dialog);check(dialog.isVisible()&&!std::filesystem::exists(native_path(parent)/native_path(stale)),"automatic naming validates current metadata rather than stale preview");dialog.reject();});}
    for(const auto value:{1e100,-1e100,std::numeric_limits<double>::quiet_NaN()}){saved.setValue("Data/NewPantCutDlg/AnimationPaper/PaperResolution",value);MainWindow window;drive(window,[&](QDialog& dialog){const auto dpi=field<QSpinBox>(dialog,"new-cut-dpi")->value();check(dpi>=37&&dpi<=1440,"malformed native DPI is normalized before integer conversion");dialog.reject();});const auto stored=saved.value("Data/NewPantCutDlg/AnimationPaper/PaperResolution").toDouble();check(std::isnan(value)?std::isnan(stored):stored==value,"Cancel retains raw imported DPI preference");}
    flush_native_preferences();std::cout<<checks<<" NewCut UI contracts passed\n";
}catch(const std::exception& e){std::cerr<<"NewCut check "<<checks<<": "<<e.what()<<'\n';return 1;}}
