#include "dialogs/color_replace_dialog.hpp"
#include "dialogs/color_replace_source_dialog.hpp"
#include "platform_paths.hpp"
#include "retas/document.hpp"
#include <QAbstractButton>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QUrl>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("ColorReplaceSource");
    QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    using namespace paintman;using namespace retas;
    try{
        check(color_replace_extension_for_filter("PaintMan 颜色替换 (*.src *.crf *.ColorReplace)")==".src"&&
              color_replace_extension_for_filter("当前格式 (*.src)")==".src"&&
              color_replace_extension_for_filter("Ver.5 格式 (*.crf)")==".crf"&&
              color_replace_extension_for_filter("重建版兼容格式 (*.ColorReplace)")==".ColorReplace","save-filter selection maps to the exact requested rule family");
        auto before=make_document(3,1),after=make_document(3,1);
        before.active_plane()->raster->set_pixel(0,0,Pixel::rgba8(255,0,0));
        before.active_plane()->raster->set_pixel(1,0,Pixel::rgba8(255,0,0));
        after.active_plane()->raster->set_pixel(0,0,Pixel::rgba8(0,255,0));
        after.active_plane()->raster->set_pixel(1,0,Pixel::rgba8(0,0,255));
        after.active_plane()->raster->set_pixel(2,0,Pixel::rgba8(255,255,0));
        const auto source=temp.path()+"/替换前.cel",destination=temp.path()+"/替换后.cel";
        write_file_atomic(native_path(source),encode_cel(before));write_file_atomic(native_path(destination),encode_cel(after));

        ColorReplaceSourceDialog creator;ColorReplaceRules published;int publications=0;
        creator.generated=[&](ColorReplaceRules rules){published=std::move(rules);++publications;};
        const auto src_file=temp.path()+"/生成规则.src";creator.set_paths(source,destination,src_file);
        QString error;check(creator.generate_file(&error)&&error.isEmpty(),"two-Cel dialog generates a native .src file");
        const auto loaded=decode_color_replace(read_file(native_path(src_file)));
        check(publications==1&&published.size()==2&&loaded[0]==published[0]&&loaded[1]==published[1],"generated rules are published and persisted without field loss");
        check(published[0].source==Pixel::rgba8(255,255,255,0)&&published[0].destination==Pixel::rgba8(255,255,0),"transparent source uses the original white sentinel mapping");
        check(published[1].source==Pixel::rgba8(255,0,0)&&published[1].destination==Pixel::rgba8(0,255,0),"first target color wins for duplicate source pixels");
        const auto callback_failure=temp.path()+"/回调失败.src";creator.set_paths(source,destination,callback_failure);
        creator.generated=[](ColorReplaceRules){throw std::runtime_error("editor publication failed");};
        check(!creator.generate_file(&error)&&error.contains("已保存")&&QFileInfo::exists(callback_failure),"callback failure reports that the atomically committed rule file still exists");
        check(!decode_color_replace(read_file(native_path(callback_failure))).empty(),"callback failure leaves a decodable committed rule file");
        creator.generated=[&](ColorReplaceRules rules){published=std::move(rules);++publications;};

        creator.set_paths(source,source,temp.path()+"/same.src");
        check(!creator.generate_file(&error)&&publications==1,"same-file inputs are rejected before publication");
        const auto preserved_source=read_file(native_path(source));creator.set_paths(source,destination,source);
        check(!creator.generate_file(&error)&&read_file(native_path(source))==preserved_source,"rule output cannot overwrite either input画稿");
        creator.set_paths({},destination,temp.path()+"/missing.src");
        check(!creator.generate_file(&error)&&!QFileInfo::exists(temp.path()+"/missing.src"),"cancelled or missing input leaves no rule file");
        const auto crf_file=temp.path()+"/兼容规则.crf";creator.set_paths(source,destination,crf_file);
        check(creator.generate_file(&error),"two-Cel dialog writes Ver.5 .crf");
        check(read_file(native_path(crf_file)).at(0)=='P'&&decode_color_replace(read_file(native_path(crf_file)))[0].done==1,"Ver.5 output uses compact PaintManColorReplaceFile bytes");
        const auto extensionless=temp.path()+"/默认规则";creator.set_paths(source,destination,extensionless);
        check(creator.output_path()==extensionless+".src"&&creator.generate_file(&error),"extensionless output defaults to the lossless current .src family");
        check(read_file(native_path(extensionless+".src")).at(0)=='W',"default extensionless output writes native WBRC bytes");

        creator.set_paths(destination,source,temp.path()+"/拖放.src");creator.show();app.processEvents();
        QMimeData pair_mime;pair_mime.setUrls({QUrl::fromLocalFile(source),QUrl::fromLocalFile(destination)});
        QDragEnterEvent pair_enter(QPoint(2,2),Qt::CopyAction,&pair_mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&creator,&pair_enter);
        QDropEvent pair_drop(QPointF(2,2),Qt::CopyAction,&pair_mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&creator,&pair_drop);
        check(creator.source_path()==source&&creator.destination_path()==destination,"two-file drop preserves source-to-destination order");
        auto* destination_edit=creator.findChild<QLineEdit*>("color-replace-destination-path");
        const auto replacement_destination=temp.path()+"/另一目标.cel";QMimeData one_mime;one_mime.setUrls({QUrl::fromLocalFile(replacement_destination)});
        const auto clear_buttons=destination_edit->findChildren<QAbstractButton*>();check(!clear_buttons.empty(),"destination path exposes its clear-button child");
        const auto destination_point=clear_buttons.front()->mapTo(&creator,clear_buttons.front()->rect().center());
        QDragEnterEvent one_enter(destination_point,Qt::CopyAction,&one_mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&creator,&one_enter);
        QDropEvent one_drop(QPointF(destination_point),Qt::CopyAction,&one_mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&creator,&one_drop);
        check(creator.source_path()==source&&creator.destination_path()==replacement_destination,"single-file drop assigns the explicit destination field");
        creator.hide();

        ColorReplaceDialog editor;editor.set_rules({{Pixel::rgba8(1,2,3),Pixel::rgba8(4,5,6),0}});
        auto* table=editor.findChild<QTableWidget*>("color-replace-rules");check(table&&table->columnCount()==4,"batch editor exposes source, swap, and destination columns");
        ColorReplaceRules imported_rows(256);imported_rows.back()={Pixel::rgba8(1,2,3),Pixel::rgba8(4,5,6),1};editor.set_rules(imported_rows);
        check(editor.rules().size()==256&&table->rowCount()==256&&editor.rules().back()==imported_rows.back(),"batch editor displays the full native u16 import range beyond the manual-add limit");
        auto* add_rule=editor.findChild<QPushButton*>("add-replace-rule");add_rule->click();
        check(editor.rules().size()==256,"manual add remains disabled by the original 255-row gate after a larger import");
        Bytes legacy_v1{1,2};for(int i=0;i<7;++i){const Bytes record{1,1,2,3,4,5,6,0};legacy_v1.insert(legacy_v1.end(),record.begin(),record.end());}
        editor.set_rules(decode_color_replace(legacy_v1));
        check(editor.rules().size()==2&&table->rowCount()==2,"batch editor preserves a short no-header v1 list without padding it to seven rows");
        editor.set_rules({{Pixel::rgba8(1,2,3),Pixel::rgba8(4,5,6),0}});
        Pixel foreground=Pixel::rgba8(10,20,30);editor.current_color=[&]{return foreground;};
        editor.findChild<QPushButton*>("capture-replace-source")->click();
        check(editor.rules()[0].source==foreground&&editor.rules()[0].done==1,"source capture uses foreground and enables a unique differing rule");
        foreground=Pixel::rgba8(40,50,60);editor.findChild<QPushButton*>("capture-replace-destination")->click();
        check(editor.rules()[0].destination==foreground&&editor.rules()[0].done==1,"destination capture uses foreground and enables the rule");
        const auto source_color=editor.rules()[0].source,destination_color=editor.rules()[0].destination;
        editor.findChild<QToolButton*>("swap-replace-rule-0")->click();
        check(editor.rules()[0].source==destination_color&&editor.rules()[0].destination==source_color&&editor.rules()[0].done==1,"row arrow swaps colors without changing Done");
        editor.findChild<QPushButton*>("swap-all-replace-colors")->click();
        check(editor.rules()[0].source==source_color&&editor.rules()[0].destination==destination_color,"swap-all reverses every rule");
        foreground=destination_color;editor.findChild<QPushButton*>("capture-replace-source")->click();
        check(editor.rules()[0].done==0,"equal source and destination disables the row automatically");
        editor.set_rules({{Pixel::rgba8(1,1,1),Pixel::rgba8(2,2,2),1},{Pixel::rgba8(3,3,3),Pixel::rgba8(4,4,4),1}});
        table->selectRow(1);foreground=editor.rules()[0].source;editor.findChild<QPushButton*>("capture-replace-source")->click();
        check(editor.rules()[1].source==foreground&&editor.rules()[1].done==1,"source capture preserves Done when an earlier enabled source is duplicated");
        auto duplicate_rules=editor.rules();duplicate_rules[1].done=0;editor.set_rules(std::move(duplicate_rules));table->selectRow(1);
        editor.findChild<QPushButton*>("capture-replace-source")->click();
        check(editor.rules()[1].done==0,"source capture does not auto-enable a disabled duplicate of an earlier enabled source");
        foreground=Pixel::rgba8(9,9,9);editor.findChild<QPushButton*>("capture-replace-destination")->click();
        check(editor.rules()[1].destination==foreground&&editor.rules()[1].done==1,"destination capture re-enables a differing row without duplicate suppression");

        const auto equal=Pixel::rgba8(20,30,40);editor.set_rules({{equal,equal,0}});
        table->item(0,0)->setCheckState(Qt::Checked);
        check(editor.rules()[0].done==0&&table->item(0,0)->checkState()==Qt::Unchecked,"checkbox refuses a source equal to its destination");
        editor.set_rules({{Pixel::rgba8(1,2,3,0),Pixel::rgba8(4,5,6,0),0}});
        table->item(0,0)->setCheckState(Qt::Checked);
        check(editor.rules()[0].done==0&&table->item(0,0)->checkState()==Qt::Unchecked,"checkbox refuses a replacement whose source and destination are both transparent");
        editor.set_rules({{Pixel::rgba8(1,2,3),Pixel::rgba8(4,5,6),0}});
        table->item(0,0)->setCheckState(Qt::Checked);
        check(editor.rules()[0].done==1,"checkbox enables a valid replacement rule");

        foreground=Pixel{0x4567,0x89ab,0xcdef,0x3210};table->cellClicked(0,1);
        check(editor.rules()[0].source==foreground,"single-click immediately captures all 16 bits of the foreground color");
        const Pixel native_layout{0x1234,0x5678,0x9abc,0xdef0};editor.set_rules({{native_layout,Pixel::rgba8(1,2,3),1}});
        QSettings stored;stored.beginGroup("ColorReplace");
        check(stored.value("ColorLayoutVersion").toInt()==2&&stored.value("ColorSrc-0").toULongLong()==0xdef09abc56781234ull,"settings persist the versioned original AAAABBBBGGGGRRRR RTCOLORREF64 layout");
        stored.setValue("ListSize",1);stored.setValue("ColorLayoutVersion",2);stored.setValue("ColorSrc-0",qulonglong(0xdef09abc56781234ull));stored.setValue("Done-0",1);stored.endGroup();stored.sync();
        ColorReplaceDialog imported_settings;
        check(imported_settings.rules()[0].source==native_layout,"settings load the original RTCOLORREF64 channel order without red-blue swapping");
        QSettings old_rebuild;old_rebuild.beginGroup("ColorReplace");old_rebuild.remove("ColorLayoutVersion");old_rebuild.setValue("ListSize",1);
        old_rebuild.setValue("ColorSrc-0",qulonglong(0xdef0123456789abcull));old_rebuild.setValue("Done-0",1);old_rebuild.endGroup();old_rebuild.sync();
        ColorReplaceDialog migrated_settings;
        check(migrated_settings.rules()[0].source==native_layout,"unversioned rebuild settings migrate from the former AARRGGBB layout");
        QSettings migrated;migrated.beginGroup("ColorReplace");
        check(migrated.value("ColorLayoutVersion").toInt()==2&&migrated.value("ColorSrc-0").toULongLong()==0xdef09abc56781234ull,"settings migration rewrites the canonical version and RTCOLORREF64 bytes");
        bool sequence_requested=false;editor.apply_sequence=[&]{sequence_requested=true;};editor.findChild<QPushButton*>("replace-sequence")->click();
        check(sequence_requested,"batch editor exposes a distinct current-sequence replacement action");
        std::cout<<checks<<" color replacement source/UI checks passed.\n";
    }catch(const std::exception& exception){std::cerr<<exception.what()<<'\n';return 1;}
}
