#include "panels/native_layer_palette.hpp"
#include "panels/thumbnail_cache.hpp"
#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif
#include "dialogs/score_editor.hpp"
#include "retas/score_workflow.hpp"
#include "swf_export_fixture.hpp"
#include "retas/vector_magnet.hpp"
#include <QTableView>
#include <QThreadPool>
#include <QListWidget>
#include <QAccessible>
#include <QDialogButtonBox>
#include <QPushButton>
#include "dialogs/preference_file_dialog.hpp"
#include "options/geometry_tool_options.hpp"
#include "options/joint_line_options.hpp"
#include "options/line_volume_options.hpp"
#include "panels/color_locator.hpp"
#include "dialogs/raster_export_dialog.hpp"
#include "main_window.hpp"
#include "dialogs/preferences_dialog.hpp"
#include "dialogs/pressure_dialog.hpp"
#include "dialogs/paper_preferences_editor.hpp"
#include "preference_settings.hpp"
#include "io/svd_import_settings.hpp"
#include "svd_fixture.hpp"
#include "platform_paths.hpp"
#include "options/raster_stroke_options.hpp"
#include "options/extended_tool_options.hpp"
#include "panels/color_palette.hpp"
#include "panels/light_table.hpp"
#include "panels/sequence_panel.hpp"
#include "options/extended_tool_options.hpp"
#include "canvas/tool_pointer_geometry.hpp"
#include "dialogs/motion_dialog.hpp"
#include <QKeyEvent>
#include <QEventLoop>
#include <QLabel>
#include "io/print_workflow.hpp"
#include "retas/color_preferences.hpp"
#include "retas/layer_plane.hpp"
#include <QApplication>
#include <QAction>
#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QDir>
#include <QTimer>
#include <QMouseEvent>
#include <QMessageBox>
#include <QMdiSubWindow>
#include <iostream>

namespace {
int checks{};void check(bool v,const char* why){++checks;if(!v)throw std::runtime_error(why);}
void mouse(QWidget& w,QEvent::Type type,QPointF at){QMouseEvent e(type,at,at,at,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&w,&e);}
}
int main(int argc,char** argv){QApplication app(argc,argv);QTemporaryDir temp;app.setOrganizationName("RETAS-W16-contract");app.setApplicationName("preferences");QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{using namespace paintman;using namespace retas;const auto root=native_path(temp.path()+"/native");
    QSettings legacy;legacy.setValue("Tool/BrushTool/PenWidthPx",13);legacy.setValue("Tool/BrushTool/Pattern",1);legacy.sync();
    {
        configure_native_preferences(root/"primitive-options",{65001});
        GeometryToolOptions panel;panel.set_stylos_mode(true);panel.set_active_tool("CURV");
        auto* square=panel.findChild<QCheckBox*>("geometry-PatternRect-line");
        auto* taper=panel.findChild<QCheckBox*>("geometry-InOn-line");
        check(square&&taper&&square->isHidden()&&taper->isEnabled(),"Stylos shows round-tip taper controls");
        panel.execute_option(2505);flush_native_preferences();
        PreferenceSettings stored;const QString pattern="Tool/LineTool/PatternRect";
        check(!stored.contains(pattern),"editing a Stylos taper preserves the original eleven-field LineTool format");
        panel.set_stylos_mode(false);auto paint=panel.line_settings();paint.pattern_rect=1;panel.set_line_settings(paint);
        check(!square->isHidden()&&square->isChecked()&&!taper->isEnabled(),"PaintMan square tips disable round-tip tapers");
        panel.set_stylos_mode(true);panel.execute_option(2506);flush_native_preferences();
        check(panel.line_settings().pattern_rect==0&&taper->isEnabled()&&stored.value(pattern).toInt()==1,
              "Stylos uses the round tip while a PaintMan square preference is retained");
        panel.set_stylos_mode(false);check(panel.line_settings().pattern_rect==1,"returning to PaintMan restores its square tip");
    }
    configure_native_preferences(root,{65001});PreferenceSettings settings;
    {
        auto native=NativePreferenceHost::open(root,"Tool\\LinePushTool",2,{65001});
        native->append({ascii("LinePushType"),pref_i32_payload(2)});
        native->append({ascii("PushAreaSizeMm"),pref_f64_payload(3.5)});
        native->append({ascii("PushAreaSizePx"),pref_i32_payload(18)});
        native->append({ascii("PushPower"),pref_i32_payload(6)});
        native->close();
        ExtendedToolOptions options;options.set_active_tool("LPUS");
        check(options.push.mode==LinePushMode::FreeEnds&&options.push.area_px==18&&
              options.push.area_mm==3.5&&options.push.power==6,"Line Push loads the four unsuffixed fields from its native owner");
        auto* power=options.findChild<QSpinBox*>("extended-PushPower-4");
        auto* mode=options.findChild<QComboBox*>("extended-LinePushType-4");
        check(power&&mode,"Line Push preference controls");
        power->setValue(12);mode->setCurrentIndex(3);
        check(!power->isEnabled(),"strength is disabled for whole-line translation");
        native=NativePreferenceHost::open(root,"Tool\\LinePushTool",1,{65001});
        check(read_pref_i32(native->lookup(ascii("LinePushType"),4).payload)==3&&
              read_pref_i32(native->lookup(ascii("PushPower"),4).payload)==12&&
              read_pref_f64(native->lookup(ascii("PushAreaSizeMm"),8).payload)==3.5,
              "editing a mode preserves native range precision and updates the corresponding PFF fields");
        native->close();
    }
    for(auto platform:{StylosInputPlatform::Win32,StylosInputPlatform::MacI386}){
        const QString path="Tool/LinePushTool/PushAreaSizeMm";
        PreferenceSettings().setValue(path,.637);
        ExtendedToolOptions options(nullptr,platform);
        options.set_smooth_metric(false);options.set_active_tool("LPUS");
        check(options.push.area_mm==.637,"pixel mode keeps the stored metric grab radius");
        options.set_active_tool("PEN ");options.set_smooth_metric(true);
        check(options.push.area_mm==.637,"switching units on another tool preserves the Line Push radius");
        options.set_active_tool("LPUS");
        const double bound=platform==StylosInputPlatform::Win32?.6:.637;
        check(options.push.area_mm==bound&&PreferenceSettings().value(path).toDouble()==bound,
            "the active metric field applies the host-specific Line Push radius to drawing and preferences");
        auto* radius=options.findChild<QDoubleSpinBox*>("extended-PushAreaSizeMm-4");
        radius->setValue(.783);options.set_smooth_metric(true);
        check(options.push.area_mm==.783,"a committed extra digit survives until the next field bind");
        options.set_smooth_metric(false);options.set_smooth_metric(true);
        check(options.push.area_mm==(platform==StylosInputPlatform::Win32?.8:.783),
            "returning to metric mode rebinds the active Line Push radius");
    }
    {auto palette=default_palette();palette.entries[7]={123,456,789,12345};auto leaf=NativePreferenceHost::open(root,"Data\\ColorPalette",2,{65001});append_palette_preferences(*leaf,palette);leaf->close();
        {ColorPalette widget;check(widget.active_palette().entries[7]==palette.entries[7],"real palette imports native WORD color");widget.set_swatch(7,{456,789,123,54321});}
        flush_native_preferences();leaf=NativePreferenceHost::open(root,"Data\\ColorPalette",1,{65001});check(load_palette_preferences(*leaf).entries[7]==Pixel{456,789,123,54321},"palette edits persist native WORD color");leaf->close();}
    check(settings.value("Tool/BrushTool/PenWidthPx",1).toInt()==13,"first native session imports existing settings");
    settings.setValue("Tool/BrushTool/PenWidthPx",17);flush_native_preferences();legacy.clear();legacy.sync();
    check(settings.value("Tool/BrushTool/PenWidthPx").toInt()==17&&settings.value("Tool/BrushTool/Pattern").toUInt()==1,"native owner preserves imported sibling fields");
    {RasterStrokeOptions options;check(options.brush_settings().width_px==17,"real tool widget reads native owner");auto* width=options.findChild<QSpinBox*>("raster-stroke-width-px");check(width,"width widget exists");width->setValue(23);}
    flush_native_preferences();auto host=NativePreferenceHost::open(root,"Tool\\BrushTool",1,{65001});check(read_pref_i32(host->lookup(ascii("PenWidthPx"),4).payload)==23,"tool UI writes typed native leaf");host->close();
    for(const auto raw:{0x80000000u,0xffffffffu}){
        host=NativePreferenceHost::open(root,"Tool\\BrushTool",2,{65001});host->append({ascii("Pattern"),pref_i32_payload(std::bit_cast<std::int32_t>(raw))});host->close();
        {RasterStrokeOptions options;check(std::uint32_t(options.brush_settings().pattern_raw)==raw,"native raw Pattern survives widget load");}
        flush_native_preferences();host=NativePreferenceHost::open(root,"Tool\\BrushTool",1,{65001});check(std::uint32_t(read_pref_i32(host->lookup(ascii("Pattern"),4).payload))==raw,"native raw Pattern survives save");host->close();
    }
    {PreferencesDialog dialog;dialog.findChild<QSpinBox*>("pref-UndoCount")->setValue(2);dialog.findChild<QLineEdit*>("pref-NewFileName")->setText("绘图");dialog.reject();}
    check(settings.value("PrefInfo/UndoCount",10).toInt()==10,"cancel does not save draft");
    legacy.setValue("PrefInfo/GuideColor",qulonglong(0x0123456789abcdefull));
    {PreferencesDialog dialog;dialog.findChild<QSpinBox*>("pref-UndoCount")->setValue(2);dialog.findChild<QLineEdit*>("pref-NewFileName")->setText("绘图");dialog.findChild<QCheckBox*>("pref-UseMmForTool")->setChecked(true);dialog.apply();}
    const auto loaded=load_application_preferences(root,default_application_preferences(),{65001});check(std::get<std::int32_t>(loaded.at("UndoCount"))==2&&std::get<std::string>(loaded.at("NewFileName"))=="绘图","dialog Apply saves native integer and Unicode string");
    check(settings.value("PrefInfo/GuideColor").toULongLong()==0x0123456789abcdefull,"applying a visible field imports hidden legacy owner fields");
    {auto papers=default_paper_preferences();papers.current=0;papers.papers[0].lengths[0]={64.500499,0,144};PaperPreferencesEditor editor(papers);
        check(editor.value().papers[0].lengths[0].value==64.500499,"unchanged paper controls retain precision across Apply");editor.findChild<QComboBox*>("paper-presets")->setCurrentIndex(1);check(editor.value().papers[0].lengths[0].value==64.500499,"switching presets does not quantize stored length");}
    {PreferencesDialog dialog;auto* count=dialog.findChild<QSpinBox*>("pref-UndoCount");auto* name=dialog.findChild<QLineEdit*>("pref-NewFileName");auto* time=dialog.findChild<QDoubleSpinBox*>("pref-UndoTime");
        count->setValue(5);name->setText("other");time->setValue(.7);dialog.apply();count->setValue(2);name->setText("绘图");time->setValue(.2);dialog.apply();
        check(settings.value("PrefInfo/UndoCount").toInt()==2&&settings.value("PrefInfo/NewFileName").toString()=="绘图"&&settings.value("PrefInfo/UndoTime").toDouble()==.2,"repeated Apply can restore opening scalar values");}
    {auto papers=default_paper_preferences();papers.current=0;PaperPreferencesEditor editor(papers);auto* width=editor.findChild<QDoubleSpinBox*>("paper-length-0");width->setValue(23);check(editor.value().papers[0].lengths[0].value==23,"paper edit applies");width->setValue(22.57);check(editor.value().papers[0].lengths[0].value==22.57,"second paper Apply restores opening value");}
    {legacy.setValue("PrefInfo/StandardFrameColor",qulonglong(0xffffffff00000000ull));settings.setValue("PrefInfo/StandardFrameColor",qulonglong(0xffff00000000ffffull));
        auto data=make_document(20,20);data.base.lengths[4].value=data.base.lengths[5].value=10;LayerCreateOptions frame;frame.family=0x40001000u;data.layers.push_back(make_layer(data.base,frame));
        const auto printed=cel_print_image(data,CelPrintSettings{},QSize(20,20));bool red{};for(int y=0;y<printed.height();++y)for(int x=0;x<printed.width();++x){const auto pixel=printed.pixelColor(x,y);red|=pixel.red()>200&&pixel.green()<50&&pixel.blue()<50;}check(red,"primary print route consumes native frame color instead of legacy QSettings");
        settings.setValue("Data/ScorePringSettingDlg/ScorePrint3Sec",1);check(load_score_print_settings(legacy).three_seconds==1,"Score print adapter consumes native preference");}
    auto curve=std::make_shared<PressureSetting>();PressureDialog pressure(curve);pressure.editor()->resize(320,320);auto imported=*curve;imported.table.fill(73);pressure.editor()->set_setting(imported);
    const auto curve_file=temp.path()+"/curve.bin";pressure.export_file(curve_file);pressure.editor()->set_setting(PressureSetting{});pressure.import_file(curve_file);check(curve->table[128]==73,"import/export keeps independent LUT");
    mouse(*pressure.editor(),QEvent::MouseButtonPress,{150,120});mouse(*pressure.editor(),QEvent::MouseButtonRelease,{150,120});check(curve->count==3&&curve->table[128]!=73,"adding point rebuilds table");
    const auto point=curve->points[1];const QPointF pixel(24+point.x*272.0/255,296-point.y*272.0/255);
    mouse(*pressure.editor(),QEvent::MouseButtonPress,pixel);mouse(*pressure.editor(),QEvent::MouseMove,{-30,-30});mouse(*pressure.editor(),QEvent::MouseButtonRelease,{-30,-30});check(curve->count==2,"drag outside removes interior point");
    {MainWindow window;auto* prefs=window.findChild<QAction*>("EDIT_PREFERENCE");auto* pen=window.findChild<QAction*>("EDIT_PRESSURESETTING");check(prefs&&pen&&prefs->isEnabled()&&pen->isEnabled(),"global commands are available without a document");
        bool opened{};QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<PreferencesDialog*>(widget)){opened=true;dialog->reject();}});prefs->trigger();check(opened,"Edit Preferences opens real dialog");
        opened=false;QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<PressureDialog*>(widget);dialog&&dialog!=&pressure){opened=true;dialog->editor()->set_setting(imported);dialog->accept();}});pen->trigger();check(opened,"Edit Pressure opens real global editor");
        QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(widget->objectName()=="new-document-dialog"){
            auto* dialog=static_cast<QDialog*>(widget);dialog->findChild<QComboBox*>("new-document-paper")->setCurrentIndex(1);dialog->accept();}});
        QString creation_error;QTimer error_guard;QObject::connect(&error_guard,&QTimer::timeout,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget)){creation_error=box->text();box->accept();}});error_guard.start(10);window.findChild<QAction*>("FILE_NEW_CEL")->trigger();error_guard.stop();if(!creation_error.isEmpty())throw std::runtime_error(creation_error.toStdString());auto* canvas=window.active_canvas();check(canvas&&canvas->document->history_limit()==2,"new document consumes current undo preference");
        const auto& base=canvas->document->data.base;check(base.width()==1506&&base.height()==1130&&base.frame_mode==1&&base.lengths[2].value==753,"new document consumes standard paper geometry");
        check(canvas->document->data.layers.size()==2&&canvas->document->data.layers[1].family==0x40001000u&&canvas->document->data.layers[1].planes[0].family==0x40001008u,"paper creates real Frame and Origin after drawing layer");
        check(!canvas->document->can_undo()&&!canvas->document->modified(),"initial paper construction adds no edit history");
        const auto original_plane_count=canvas->document->data.layers[0].planes.size();
        QTimer::singleShot(0,[]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QDialog*>(widget);dialog&&dialog->objectName()=="new-plane-dialog"){dialog->findChild<QLineEdit*>("element-name")->setText("cancelled name");dialog->reject();}});window.findChild<QAction*>("CEL_PLANE_NEW")->trigger();check(canvas->document->data.layers[0].planes.size()==original_plane_count&&settings.value("Data/NewPlaneDlg/PlaneName").toString()!="cancelled name"&&settings.value("Data/NewPlaneDlg/PlaneColor").toUInt()==0,"NewPlane Cancel saves backing defaults without accepting name or color edits");

        QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<PreferencesDialog*>(widget)){
            dialog->findChild<QCheckBox*>("pref-UseMmForTool")->setChecked(false);dialog->findChild<QSpinBox*>("pref-UndoCount")->setValue(3);dialog->apply();dialog->accept();}});
        prefs->trigger();check(canvas->document->history_limit()==3&&canvas->fill_settings.use_mm_for_tools==0&&!canvas->select_wand_metric,"global Apply updates existing document history and live tool units");
        const auto blocked=root/"Tool/SpuitTool/pref.pff";std::filesystem::create_directories(blocked);settings.setValue("Tool/SpuitTool/GetFrom",2);
        bool reported{};QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget)){reported=true;box->accept();}});
        check(!window.close()&&reported,"native Close failure is reported and keeps window open");
        auto* document_window=window.findChild<QMdiSubWindow*>();check(document_window&&!document_window->property("close-approved").toBool(),"failed preference save does not publish close approval");
        canvas->document->transact("edit after failed close",[](DocumentData& data){data.active_plane()->raster->set_pixel(1,1,Pixel::rgba8(255,0,0));});
        reported=false;QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget)){reported=true;if(auto* cancel=box->button(QMessageBox::Cancel))cancel->click();}});
        window.findChild<QAction*>("FILE_CLOSE")->trigger();
        check(reported&&window.active_canvas()==canvas&&canvas->document->modified(),"later document close still asks to save edits after failed preference flush");
        std::filesystem::remove(blocked);flush_native_preferences();
    }
    flush_native_preferences();check(std::filesystem::exists(root/"Data/PressureSetting/pref.pff"),"global pressure editor saves native owner");
    for(const auto* id:{"EDIT_PREFERENCE","EDIT_PRESSURESETTING"}){
        QPointer<MainWindow> window=new MainWindow;auto* action=window->findChild<QAction*>(id);
        QTimer::singleShot(0,[&]{delete window.data();});action->trigger();check(!window,"global modal command tolerates owner destruction");flush_native_preferences();
    }
    {settings.setValue("Data/NewScoreDlg/Scene",QByteArray::fromHex("0102030405060708"));settings.setValue("Filter/ToneCurve/Ctrl432",QPoint(-7,254));
        settings.setValue("export/tga/depth",32);settings.setValue("export/tga/compressed",0);flush_native_preferences();
        auto leaf=NativePreferenceHost::open(root,"tga",1,{65001});check(std::ranges::equal(leaf->lookup(ascii("FPIData"),8).payload,Bytes({0,0,0,0,32,0,0,0})),"plugin FPIData uses raw little-endian layout and preserves sibling edits");
        check(settings.value("Filter/ToneCurve/Ctrl432").toPoint()==QPoint(-7,254)&&settings.value("Data/NewScoreDlg/Scene").toByteArray()==QByteArray::fromHex("0102030405060708"),"POINT and ScoreNumber bridge round trip without Qt serialization");}
    {legacy.setValue("export/tga/depth",32);auto leaf=NativePreferenceHost::open(root,"tga",2,{65001});leaf->append({ascii("FPIData"),Bytes(4,0)});leaf->close();check(settings.value("export/tga/depth",24).toInt()==24,"malformed present native plugin owner does not resurrect legacy values");settings.setValue("export/tga/compressed",1);check(settings.value("export/tga/depth",24).toInt()==24,"native plugin repair keeps constructor sibling defaults");
        settings.setValue("Data/LightTablePalette/3DSync",1);settings.setValue("Data/LightTablePalette/3DStep",7);flush_native_preferences();leaf=NativePreferenceHost::open(root,"Data\\LightTablePalette",1,{65001});check(read_pref_i32(leaf->lookup(ascii("3DStep"),4).payload)==7,"light table policy preserves all ten native fields");}
    {const auto source=temp.path()+"/light.cel";write_file_atomic(native_path(source),encode_cel(make_document(16,16)));
        LightTableModel model;check(model.load_paths({source}).loaded==1,"native light table fixture materializes");model.save_settings(legacy);flush_native_preferences();
        const auto bytes=paper_preference_length({2.54,1,300});auto leaf=NativePreferenceHost::open(root,"Data\\LightTable\\TableSet1\\Table1",2,{65001});leaf->append({ascii("OffsetX"),bytes});leaf->close();
        LightTableModel loaded;check(loaded.restore_settings(legacy).loaded==1,"real light table restores native hierarchy");
        const auto& transform=loaded.sets().front().entries.front()->transform;check(std::abs(transform.offset_at(300).x()-300)<1e-9,"light table RCLength uses target DPI instead of stored display pixels");
        loaded.store_transfer(legacy);LightTableModel transferred;check(transferred.load_transfer(legacy).loaded==1,"native transfer owner restores one actual light table set");check(std::abs(transferred.sets().back().entries.front()->transform.offset_at(300).x()-300)<1e-9,"transfer keeps physical transform meaning");loaded.save_settings(legacy);flush_native_preferences();leaf=NativePreferenceHost::open(root,"Data\\LightTable\\TableSet1\\Table1",1,{65001});check(std::ranges::equal(leaf->lookup(ascii("OffsetX"),24).payload,bytes),"untouched light table physical length retains exact native object");
        auto edit_model=std::make_shared<LightTableModel>();edit_model->restore_settings(legacy);const auto id=edit_model->sets().front().entries.front()->id;edit_model->select_only(id);
        Canvas canvas(std::make_shared<Document>(make_document(64,64,32,300)));canvas.tool="LTMV";canvas.light_table_model=edit_model;QKeyEvent right(QEvent::KeyPress,Qt::Key_Right,Qt::NoModifier);QApplication::sendEvent(&canvas,&right);
        const double expected=300+0.1*300/2.54;check(std::abs(edit_model->entry(id)->transform.offset_at(300).x()-expected)<1e-9,"physical light table offset remains continuous after nudge at300 DPI");edit_model->save_settings(legacy);flush_native_preferences();LightTableModel reopened;reopened.restore_settings(legacy);check(std::abs(reopened.sets().front().entries.front()->transform.offset_at(300).x()-expected)<1e-9,"edited light table offset saves its actual coordinate DPI");}
    {const auto path=temp.path()+"/light-position.cel";auto source=make_document(16,16);write_file_atomic(native_path(path),encode_cel(source));auto model=std::make_shared<LightTableModel>();model->load_paths({path});const auto id=model->sets().front().entries.front()->id;model->select_only(id);auto transform=model->entry(id)->transform;transform.angle_degrees=725;transform.scale_percent=200;transform.offset={0,1};transform.offset_dpi=144;transform.native_offset_display=transform.offset;{const auto raw=paper_preference_length({1,0,144});transform.native_offset[1]=QByteArray(reinterpret_cast<const char*>(raw.data()),int(raw.size()));}model->set_entry_transform(id,transform);const auto baseline=model->entry(id)->transform;LightTablePanel panel;panel.set_model(model);panel.target_dpi=[]{return 300.;};panel.target_base=[]{auto base=make_document(720,540,32,300).base;base.lengths[2]={7,0,300};base.lengths[3]={9,0,300};return std::optional<BaseInfo>(base);};
        QTimer::singleShot(0,[&]{auto* dialog=panel.findChild<QDialog*>("light-table-alignment-dialog");dialog->findChild<QDoubleSpinBox*>("light-table-offset-x-cm")->setValue(1.25);check(std::abs(model->entry(id)->transform.offset_at(300).x()-1.25*300/2.54)<1e-9,"light table centimeter edit previews live");check(model->entry(id)->transform.native_offset[1]==baseline.native_offset[1]&&model->entry(id)->transform.angle_degrees==365,"single-axis position edit preserves untouched Length and noncanonical angle");dialog->move(123,231);dialog->reject();});panel.execute_command("LIGHTTABLEPALETTE_ALIGNMENT_INPUT");check(model->entry(id)->transform==baseline&&settings.contains("LightTableImageSettingDlg/DialogLeft"),"light table Cancel restores full transform but retains dialog position");
        QTimer::singleShot(0,[&]{auto* dialog=panel.findChild<QDialog*>("light-table-alignment-dialog");dialog->findChild<QPushButton*>("light-table-align-0")->click();check(std::abs(model->entry(id)->transform.offset_at(300).x()+344)<1e-8&&std::abs(model->entry(id)->transform.offset_at(300).y()+254)<1e-8,"alignment uses scaled unrotated source frame and target frame extent");dialog->accept();});panel.execute_command("LIGHTTABLEPALETTE_ALIGNMENT_INPUT");model->save_settings(legacy);flush_native_preferences();const auto raw=model->entry(id)->transform.native_offset[0];Reader reader(std::span(reinterpret_cast<const std::uint8_t*>(raw.constData()),std::size_t(raw.size())),Endian::Little);reader.f64();check(reader.i32()==1&&model->entry(id)->transform.angle_degrees==365,"accepted light table offset retains native centimeter Length and rotation");reader.u32();check(reader.f64()==0,"fresh light table offset preserves original zero reference DPI");
        for(bool base_provider:{false,true}){QPointer<LightTablePanel> transient=new LightTablePanel;transient->set_model(model);if(base_provider)transient->target_base=[&]()->std::optional<BaseInfo>{auto* target=transient.data();transient.clear();delete target;return {};};else transient->target_dpi=[&]{auto* target=transient.data();transient.clear();delete target;return 144.;};transient->execute_command("LIGHTTABLEPALETTE_ALIGNMENT_INPUT");check(!transient,"light table provider may destroy panel without opening a stale modal");}}
    {auto source=swf_fixture::line_source();auto& layer=source.layers[0];auto archive=decode_vector_line_archive(layer);archive.vertices[0].value.x=0;archive.vertices[0].value.y=0;archive.vertices[1].value.x=200;archive.vertices[1].value.y=0;archive.models[0].value.flags=1;archive.models[0].value.scalars[0]=0;archive.models[0].value.scalars[1]=0;archive.models[0].value.scalars[2]=201;archive.models[0].value.scalars[3]=1;archive.lines[0].value.archived_bounds={0,0,201,1};layer.specific=encode_vector_line_archive(archive);const auto before=layer.specific;
        const auto endpoint=vector_magnet(layer,{20,10},2);check(endpoint&&endpoint->x==0&&endpoint->y==0,"vector magnet prioritizes endpoint over a nearer curve point");const auto curve=vector_magnet(layer,{100,10},2);check(curve&&curve->x==100&&curve->y==0,"magnet queries integer curve point when endpoints are outside radius");check(!vector_magnet(layer,{100,49},2)&&!vector_magnet(layer,{0,0},0)&&layer.specific==before,"magnet radius/power no-hit preserves owner storage");layer.planes[0].common.flags[1]=0;check(!vector_magnet(layer,{20,10},2),"hidden vector sibling does not attract tool point");}
    {auto document=std::make_shared<Document>(make_document(32,24));document->data.layers[0].common.flags[2]=document->data.active_plane()->common.flags[2]=1;Canvas canvas(document);canvas.resize(320,240);canvas.tool="LINE";canvas.options.color=Pixel::rgba8(255,0,0);canvas.line_tool_settings.pattern_rect=1;canvas.line_tool_settings.pen_width_px=4;const auto view=canvas.document_to_viewport();mouse(canvas,QEvent::MouseButtonPress,view.map(QPointF(3,4)));mouse(canvas,QEvent::MouseMove,view.map(QPointF(9,4)));check(!document->can_undo(),"square line preview leaves document history untouched");mouse(canvas,QEvent::MouseButtonRelease,view.map(QPointF(9,4)));check(document->can_undo()&&document->data.active_plane()->raster->pixel(12,7)==Pixel::rgba8(255,0,0)&&document->data.active_plane()->raster->pixel(2,4)==Pixel{},"LINE native pattern preference reaches right-down square mask pixels");}
    {auto data=make_document(64,64);auto& owner=data.layers[0];owner.family=0x22100000;VectorLineArchive empty;empty.high_water.fill(-1);owner.specific=encode_vector_line_archive(empty);Plane plane;plane.family=0x21210001;plane.common=owner.common;plane.common.width=plane.common.height=plane.common.depth=0;plane.common.resolution*=16;Writer topology,links,wire;topology.i32(0);topology.i32(0);links.i32(0);wire.section(topology.data);wire.section(links.data);plane.specific=wire.data;owner.planes={plane};data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;LineToolSettings initial;initial.pen_width_px=1;const auto ink=line_curve_material(initial,0xffff000000000000ull,144,false,{data.active_plane()->family,1,32});const auto seeded=apply_line_curve(data,{VectorLineCurveKind::Line,{0,0},{},{200,0}},ink);check(seeded.performed,"vector magnet UI fixture has persistent line geometry");auto document=std::make_shared<Document>(data);Canvas canvas(document);canvas.resize(320,240);canvas.tool="LINE";canvas.line_tool_settings.magnet_on=1;canvas.line_tool_settings.magnet_power=2;canvas.line_tool_settings.pen_width_px=1;const auto view=canvas.document_to_viewport();QString failure;canvas.error=[&](const QString& e){failure=e;};mouse(canvas,QEvent::MouseButtonPress,view.map(QPointF(1.25,.625)));mouse(canvas,QEvent::MouseMove,view.map(QPointF(20,10)));mouse(canvas,QEvent::MouseButtonRelease,view.map(QPointF(20,10)));check(failure.isEmpty()&&document->can_undo(),"vector Magnet enabled LINE completes through real gesture and publisher");const auto graph=decode_vector_line_archive(document->data.layers[0]);const auto& line=graph.lines.back().value;const auto model=std::ranges::find(graph.models,line.members.front().model,&VectorPoolRecord<VectorModelCurve>::index);const auto sub=std::ranges::find(graph.subcurves,model->value.subcurves.front(),&VectorPoolRecord<VectorSubcurve>::index);const auto vertex=std::ranges::find(graph.vertices,sub->value.vertex_a,&VectorPoolRecord<VectorVertex>::index);check(vertex->value.x==0&&vertex->value.y==0,"magnetic start is committed at original sibling endpoint");}
    {auto source=make_document(640,480);settings.setValue("Data/ExportRasterFileDlg/RatioType",2);settings.setValue("Data/ExportRasterFileDlg/SizeType",1);settings.setValue("Data/ExportRasterFileDlg/TraceValue4",73);
        QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QDialog*>(top);dialog&&dialog->objectName()=="raster-export-settings-dialog"){dialog->findChild<QSpinBox*>("raster-export-width")->setValue(800);dialog->accept();}});
        const auto selected=choose_raster_export(nullptr,source);check(selected&&selected->options.width==800&&selected->options.height==450,"native export16:9 ratio rounds actual output dimensions");selected->save();check(settings.value("Data/ExportRasterFileDlg/TraceValue4").toInt()==73,"single-document export retains inactive channel profile");const auto output=prepare_raster_export(source,selected->options);check(output.base.width()==800&&output.base.height()==450,"accepted native export profile drives real temporary document geometry");}
    {auto document=std::make_shared<Document>(make_document(64,64));document->data.layers[0].common.flags[2]=document->data.active_plane()->common.flags[2]=1;Canvas canvas(document);canvas.resize(320,240);canvas.tool="LINE";ColorLocator locator;locator.resize(240,260);locator.show();locator.set_canvas(&canvas);QApplication::processEvents();auto* surface=locator.findChild<QWidget*>("locator-surface");const QPointF center(surface->width()/2.,surface->height()/2.);mouse(*surface,QEvent::MouseButtonPress,center);mouse(*surface,QEvent::MouseButtonRelease,center+QPointF(20,0));check(document->can_undo(),"ColorLocator forwards local magnified input into actual Canvas tool history");locator.findChild<QComboBox*>("locator-scale")->setCurrentIndex(5);locator.findChild<QComboBox*>("locator-unit")->setCurrentIndex(2);locator.findChild<QCheckBox*>("locator-show-coordinates")->setChecked(false);check(settings.value("Data/ColorLocator/Scale").toInt()==5&&settings.value("Data/ColorLocator/Unit").toInt()==2&&settings.value("Data/ColorLocator/ShowCoordinates").toInt()==0,"ColorLocator controls consume and save native preferences");}
    {MainWindow window;QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QDialog*>(widget);dialog&&dialog->objectName()=="new-document-dialog"){dialog->findChild<QComboBox*>("new-document-paper")->setCurrentIndex(0);dialog->findChild<QComboBox*>("new-document-unit")->setCurrentIndex(3);dialog->findChild<QDoubleSpinBox*>("new-document-physical-width")->setValue(1000);check(!dialog->findChild<QLabel*>("new-document-geometry-error")->text().isEmpty(),"invalid physical size is rejected inside Qt slot");dialog->findChild<QDoubleSpinBox*>("new-document-dpi")->setValue(37.5);dialog->findChild<QSpinBox*>("new-document-width")->setValue(20000);dialog->findChild<QDoubleSpinBox*>("new-document-dpi")->setValue(1440);check(dialog->findChild<QDoubleSpinBox*>("new-document-dpi")->value()==37.5,"invalid DPI enlargement restores previous valid DPI");dialog->reject();}});window.findChild<QAction*>("FILE_NEW_CEL")->trigger();check(!window.active_canvas(),"invalid and cancelled geometry creates no document");}
    {auto document=std::make_shared<Document>(make_document(64,64));document->data.layers[0].common.flags[2]=document->data.active_plane()->common.flags[2]=1;Canvas canvas(document);canvas.resize(320,240);canvas.tool="GRAD";const auto a=canvas.document_to_viewport().map(QPointF(10,10)),b=canvas.document_to_viewport().map(QPointF(30,30));mouse(canvas,QEvent::MouseButtonPress,a);for(const auto button:{Qt::RightButton,Qt::MiddleButton}){QMouseEvent down(QEvent::MouseButtonPress,a,a,a,button,Qt::LeftButton|button,Qt::NoModifier);QApplication::sendEvent(&canvas,&down);QMouseEvent up(QEvent::MouseButtonRelease,a,a,a,button,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&canvas,&up);check(!document->can_undo(),"secondary button release cannot publish active gradient");}mouse(canvas,QEvent::MouseButtonRelease,b);check(document->can_undo()&&canvas.document_handoff_ready(),"primary release finishes after secondary clicks without stuck pan");}
    {
        const auto folder=temp.path()+"/browser-delete";QDir().mkpath(folder);
        const auto file=folder+"/held.cel";write_file_atomic(native_path(file),encode_cel(make_document(16,16)));
        settings.setValue("Data/Browser/FolderPath",folder);settings.setValue("Data/BrowseSettingDlg/MoveTrash",0);
        SequencePanel panel;bool opened=false;panel.path_is_open=[&](const QString&){return opened;};
        const auto drive=[&](bool ask,bool retain){
            settings.setValue("Data/BrowseSettingDlg/ShowAlertOnDelete",int(ask));
            QTimer::singleShot(0,[&]{auto* dialog=panel.findChild<QFileDialog*>("browser-delete-selection");dialog->selectFile(file);static_cast<QDialog*>(dialog)->accept();
                if(ask)QTimer::singleShot(0,[&,retain]{auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    check(box,"delete confirmation is visible");opened=retain;box->button(QMessageBox::Yes)->click();});});
            panel.findChild<QAction*>("browser-delete-files")->trigger();
        };
        drive(true,true);
        check(QFileInfo::exists(file),"delete rechecks documents opened during confirmation");
        opened=false;drive(false,false);
        check(!QFileInfo::exists(file)&&panel.paths().isEmpty(),"permanent delete removes the chosen closed frame and refreshes its directory");
    }
    {const auto directory=temp.path()+"/browser-cache";QDir().mkpath(directory);Raster raster(32,16);raster.set_pixel(1,1,Pixel::rgba8(255,0,0));const auto path=directory+"/image.png";const auto original=encode_image("png",raster);write_file_atomic(native_path(path),original);std::filesystem::permissions(native_path(path),std::filesystem::perms::owner_read|std::filesystem::perms::owner_write|std::filesystem::perms::group_read|std::filesystem::perms::others_read);settings.setValue("Data/BrowseSettingDlg/WriteThumbnail",0);{SequencePanel panel;panel.open_directory(directory);for(int wait=0;wait<3;++wait){check(QThreadPool::globalInstance()->waitForDone(5000),"thumbnail jobs complete");QApplication::processEvents();}check(read_file(native_path(path))==original&&!panel.findChild<QListWidget*>("sequence-file-list")->item(0)->icon().isNull(),"WriteThumbnail off retains visible thumbnail without modifying source");}settings.setValue("Data/BrowseSettingDlg/WriteThumbnail",1);{SequencePanel panel;panel.open_directory(directory);for(int wait=0;wait<3;++wait){check(QThreadPool::globalInstance()->waitForDone(5000),"thumbnail jobs complete");QApplication::processEvents();}const auto cached=read_model_thumbnail(read_file(native_path(path)),ModelThumbnailContainer::Generic);check(cached&&cached->image,"browser writes a real reusable FF07 thumbnail when enabled");check((std::filesystem::status(native_path(path)).permissions()&std::filesystem::perms::mask)==std::filesystem::perms(0644),"thumbnail publication preserves source0644 permissions");}write_file_atomic(native_path(path),original);{SequencePanel panel;panel.open_directory(directory);panel.update_dirty(path,true);for(int wait=0;wait<3;++wait){check(QThreadPool::globalInstance()->waitForDone(5000),"thumbnail jobs complete");QApplication::processEvents();}check(read_file(native_path(path))==original,"browser never replaces an image with unsaved live edits to add a thumbnail");}}
    {const auto path=temp.path()+"/cache-concurrency.png";const auto original=encode_image("png",Raster(16,16));const auto replacement=store_model_thumbnail(original,make_model_thumbnail(Raster(16,16)));write_file_atomic(native_path(path),original);const auto newer=encode_image("png",Raster(17,16));check(!publish_thumbnail_cache(path,original,replacement,{},[&]{write_file_atomic(native_path(path),newer);})&&read_file(native_path(path))==newer,"staging cannot overwrite a changed image source");
#ifdef Q_OS_MACOS
        write_file_atomic(native_path(path),original);const auto native=native_path(path);check(setxattr(native.c_str(),"com.retas.cache-test","before",6,0,0)==0,"test source extended attribute created");check(!publish_thumbnail_cache(path,original,replacement,{},[&]{if(setxattr(native.c_str(),"com.retas.cache-test","after",5,0,0))throw std::runtime_error("attribute update failed");}),"metadata-only change during staging cancels cache replacement");char value[8]{};check(getxattr(native.c_str(),"com.retas.cache-test",value,sizeof(value),0,0)==5&&std::string(value,5)=="after"&&read_file(native)==original,"source new attributes and original bytes survive cache skip");
#endif
    }
    {const auto directory=temp.path()+"/browser";QDir().mkpath(directory);for(const auto* name:{"a.cel","b.cel"})write_file_atomic(native_path(directory+"/"+name),encode_cel(make_document(16,16)));settings.setValue("Data/Browser/FolderPath",directory);settings.setValue("Data/Browser/ListSort",1);SequencePanel browser;check(browser.current_index()==-1&&browser.paths().size()==2,"native browser startup restores folder without an unactivated selection");int activations{};browser.file_activated=[&](const QString&){++activations;};browser.go_to(0);const auto current=browser.current_path();browser.findChild<QCheckBox*>("browser-descending")->setChecked(true);check(browser.current_path()==current&&browser.current_index()==1&&activations==1,"browser reordering preserves selected file and does not spuriously activate another");QPointer<SequencePanel> transient=new SequencePanel;transient->file_activated=[&](const QString&){delete transient.data();};transient->open_directory(directory);check(!transient,"browser activation callback can destroy the panel safely");}
    {auto document=std::make_shared<Document>(make_document(64,64));document->data.layers[0].common.flags[2]=document->data.active_plane()->common.flags[2]=1;Canvas canvas(document);canvas.resize(320,240);canvas.tool="CURV";ColorLocator locator;locator.resize(240,260);locator.show();locator.set_canvas(&canvas);QApplication::processEvents();auto* surface=locator.findChild<QWidget*>("locator-surface");const QPointF center(surface->width()/2.,surface->height()/2.);mouse(*surface,QEvent::MouseButtonPress,center);QEvent lost(QEvent::UngrabMouse);QApplication::sendEvent(surface,&lost);check(canvas.document_handoff_ready()&&!document->can_undo(),"locator lost grab cancels its captured tool");mouse(*surface,QEvent::MouseButtonPress,center);mouse(*surface,QEvent::MouseButtonRelease,center+QPointF(20,0));QEvent released(QEvent::UngrabMouse);QApplication::sendEvent(surface,&released);check(!canvas.document_handoff_ready(),"normal locator ungrab retains curve control stage");mouse(*surface,QEvent::MouseButtonPress,center+QPointF(10,-10));mouse(*surface,QEvent::MouseButtonRelease,center+QPointF(10,-10));check(document->can_undo()&&canvas.document_handoff_ready(),"locator curve completes its second phase");}
    {settings.setValue("Data/ImageFileDlg/OpenFilePreview",1);QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QFileDialog*>(top)){dialog->findChild<QCheckBox*>("image-file-preview-enabled")->setChecked(false);dialog->reject();}});check(preference_open_file("OpenImage",nullptr,"preview",{},"CEL (*.cel)").isEmpty()&&settings.value("Data/ImageFileDlg/OpenFilePreview").toInt()==0,"file preview toggle survives cancellation");settings.setValue("Data/AppColor/UseAlpha",0);QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QFileDialog*>(top)){auto* white=dialog->findChild<QCheckBox*>("image-file-white-background");check(white&&!white->isEnabled()&&white->isChecked(),"UseAlpha off forces checked white background for plugin output");dialog->selectFile(temp.path()+"/white.png");static_cast<QDialog*>(dialog)->accept();}});check(!preference_save_file("SaveImage",nullptr,"white",{},"PNG (*.png)").isEmpty()&&settings.value("Data/ImageFileDlg/SaveFileWhiteBack").toInt()==1,"accepted disabled white-background choice is persisted");}
    {const auto path=temp.path()+"/geometry.cel";auto source=make_document(720,540);source.base.lengths[14]={5,3,144};source.base.lengths[15]={3.75,3,144};write_file_atomic(native_path(path),encode_cel(source));settings.setValue("Data/ChangeCelResoDlg/ChangeSizeUnit",3);settings.setValue("Data/ChangeCelResoDlg/Resample",1);MainWindow window;window.open_file(path);auto document=window.active_canvas()->document;QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QDialog*>(top);dialog&&dialog->objectName()=="image-resolution-dialog"){auto* resample=dialog->findChild<QCheckBox*>("image-resolution-resample");auto* dpi=dialog->findChild<QDoubleSpinBox*>("image-resolution-dpi");resample->setChecked(false);dpi->setValue(288);check(dialog->findChild<QDoubleSpinBox*>("image-resolution-physical-width")->value()==2.5&&dialog->findChild<QSpinBox*>("image-resolution-pixel-width")->value()==720,"resolution off follows native fixed-pixel linkage");resample->setChecked(true);check(dialog->findChild<QDoubleSpinBox*>("image-resolution-physical-width")->value()==5&&dialog->findChild<QSpinBox*>("image-resolution-pixel-width")->value()==720,"reenabling resample does not recompute explicit pixels");dialog->accept();}});window.findChild<QAction*>("CEL_IMAGERESOLUTION")->trigger();check(document->data.base.width()==720&&document->data.base.dpi==288&&document->data.base.dialog_dpi==288&&!document->can_undo(),"native resolution packet reaches actual core geometry publication");QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QDialog*>(top);dialog&&dialog->objectName()=="image-size-dialog"){auto* unit=dialog->findChild<QComboBox*>("image-size-unit");unit->setCurrentIndex(unit->findData(0));dialog->findChild<QDoubleSpinBox*>("image-size-width")->setValue(800);dialog->accept();}});window.findChild<QAction*>("CEL_IMAGESIZE")->trigger();check(document->data.base.width()==800&&settings.value("Data/ChangeCelSizeDlg/ChangeSizeUnit").toInt()==0,"Image Size preference and actual canvas width publish together");}
    {settings.setValue("Data/LayerPalette/LayerViewHeight",85);settings.setValue("workspace/layer-palette-split",true);NativeLayerPalette palette;palette.resize(400,600);palette.show();for(int i=0;i<3;++i)QApplication::processEvents();palette.save();check(settings.value("Data/LayerPalette/LayerViewHeight").toInt()==85,"native layer pane restores absolute85 pixel height");palette.resize(400,800);for(int i=0;i<3;++i)QApplication::processEvents();palette.save();check(settings.value("Data/LayerPalette/LayerViewHeight").toInt()==85,"native layer pane keeps absolute height after resize");palette.findChild<QSplitter*>("layer-palette-splitter")->setSizes({0,700});palette.save();NativeLayerPalette reopened;reopened.resize(400,600);reopened.show();for(int i=0;i<3;++i)QApplication::processEvents();reopened.save();check(settings.value("Data/LayerPalette/LayerViewHeight").toInt()==0,"collapsed native layer pane round trips zero height");settings.setValue("Data/LayerPalette/LayerViewHeight",85);settings.setValue("workspace/layer-palette-split",false);}
    {
        const auto path=temp.path()+"/transform-owner.cel";
        auto data=make_document(64,64);data.active_plane()->raster->set_pixel(4,4,Pixel::rgba8(250,10,20));
        write_file_atomic(native_path(path),encode_cel(data));MainWindow window;window.open_file(path);
        auto* canvas=window.active_canvas();const auto owner=canvas->document;
        owner->set_region_selection(rectangle_selection({3,3,5,5}));canvas->refresh();if(canvas->changed)canvas->changed();
        auto* action=window.findChild<QAction*>("EDIT_TRANSFORM_SCALING");
        check(action&&action->isEnabled(),"transform command is active for raster selection");
        QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("transform-dialog");
            check(dialog&&owner->has_floating_transform(),"actual transform modal owns document");
            auto* x=dialog->findChild<QDoubleSpinBox*>("transform-x");x->setValue(x->value()+5);
            QMetaObject::invokeMethod(x,"editingFinished");
            check(owner->floating_transform()->state().records==1&&owner->floating_transform()->preview_raster().pixel(9,4).r>60000,"pure translation moves preview without appending a scale record");
            dialog->accept();
        });
        action->trigger();
        check(!owner->has_floating_transform()&&owner->data.composite().pixel(9,4).r>60000&&owner->can_undo(),"accepted transform moves selected artwork");
        owner->undo();check(owner->data.composite().pixel(4,4).r>60000,"undo restores original artwork after translation");
        check(settings.contains("TransformDlg/DialogLeft")&&settings.contains("TransformDlg/DialogTop"),"closing Transform persists window position");
    }
    {
        const auto path=temp.path()+"/shadow.cel";auto data=make_document(32,32);
        data.active_plane()->raster->set_pixel(4,5,Pixel::rgba8(0,0,0));write_file_atomic(native_path(path),encode_cel(data));
        settings.setValue("Data/CreateShadowLayerDlg/RasterNormal",1);settings.setValue("Data/CreateShadowLayerDlg/Dense",40);
        MainWindow window;window.open_file(path);const auto owner=window.active_canvas()->document;
        QString shadow_error;
        QTimer errors;QObject::connect(&errors,&QTimer::timeout,[&]{for(auto* widget:QApplication::topLevelWidgets())
            if(auto* box=qobject_cast<QMessageBox*>(widget)){shadow_error=box->text();box->accept();}});
        errors.start(25);window.findChild<QAction*>("SHADOW_CREATE")->trigger();
        if(!shadow_error.isEmpty())throw std::runtime_error(shadow_error.toStdString());
        check(owner->data.layers.size()==2&&owner->data.layers[0].family==0x10040000u&&owner->data.layers[0].planes[1].raster->pixel(4,5)==Pixel::rgba8(154,154,154),"quick shadow creation consumes RasterNormal and native density");
        auto& paint=*owner->data.layers.front().planes[0].raster;paint.set_pixel(1,2,Pixel::rgba8(20,50,90));
        window.findChild<QAction*>("SHADOW_CREATE")->trigger();
        check(owner->data.layers.size()==2&&owner->data.layers[0].planes[0].raster->pixel(1,2)==Pixel::rgba8(20,50,90),"refreshing shadow retains existing paint");
    }
    {
        MainWindow window;window.show();
        window.findChild<QAction*>("WINDOW_ORDERSAVE")->trigger();
        check(settings.value("WindowPlacement/PalettePlacement/PaletteCount").toInt()==14,"window preset captures all registered native palettes");
        window.findChild<QAction*>("WINDOW_ORDER")->trigger();
        auto* batch=window.findChild<QAction*>("WINDOW_BATCH");batch->trigger();QApplication::processEvents();
        auto* recipes=window.findChild<QListWidget*>("batch-recipes");auto* steps=window.findChild<QListWidget*>("batch-steps");
        check(recipes&&steps&&recipes->count()==5&&steps->count()==3,"BatchPalette opens default native recipes with input, operation and output");
    }
    {
        auto host=NativePreferenceHost::open(*native_preferences_root(),"Filter\\FilterHue",2,native_preferences_encoding());
        host->append({ascii("FilterHueValue"),pref_f64_payload(37.5)});host->close();
        check(settings.value("Filter/FilterHue/Hue").toDouble()==37.5,"global HSV preference reads the native FilterHueValue label");
        settings.setValue("Filter/FilterHue/Saturation",.25);flush_native_preferences();
        host=NativePreferenceHost::open(*native_preferences_root(),"Filter\\FilterHue",1,native_preferences_encoding());
        check(read_pref_f64(host->lookup(ascii("FilterSaturationValue"),8).payload)==.25,"Qt filter edit publishes the label also read by BatchSet global inheritance");
    }
    {
        ScoreGeneral spec;spec.frame_count=12;spec.layer_count=2;spec.fps=24;spec.settings.resize(6);spec.visibility.resize(7);
        auto doc=std::make_shared<ScoreDocument>(ScoreDocument::create(spec));
        QPointer<ScoreEditor> editor=new ScoreEditor(doc);editor->resize(640,480);editor->show();QApplication::processEvents();
        editor->findChild<QComboBox*>("score-mark-tool")->setCurrentIndex(1);
        auto* view=editor->findChild<QTableView*>("score-exposures");
        auto* surface=view->viewport();mouse(*surface,QEvent::MouseButtonPress,{5,6});mouse(*surface,QEvent::MouseMove,{20,6});
        editor->changed=[&]{delete editor.data();throw std::runtime_error("Pencil observer");};
        mouse(*surface,QEvent::MouseButtonRelease,{35,6});
        check(!editor&&doc->typed_objects().pencils.size()==1,"pen release publishes once when its observer destroys the view and throws");
    }
    {
        Writer info;for(double v:{2.,3.,1.,1.,100.})info.f64(v);info.i32(0);
        for(double v:{1.,2.,1.,2.})info.f64(v);
        Writer archive;archive.u32(0x5743454c);archive.u16(0x100);archive.u16(2);archive.u16(32);archive.section({});archive.u16(1);archive.section(info.data);
        const auto path=temp.path()+"/probe.svd";write_file_atomic(native_path(path),archive.data);
        SvdImportSettings request;request.dpi=254;
        check(svd_import_size(archive.data,request)==QSize(399,699),"WCEL probe includes physical margins");
        Writer rounding;rounding.f64(138.81);for(double v:{3.,1.,1.,100.})rounding.f64(v);rounding.i32(0);for(int i=0;i<4;++i)rounding.f64(0);
        Writer boundary;boundary.u32(0x5743454c);boundary.u16(0x100);boundary.u16(1);boundary.u16(1);boundary.section(rounding.data);
        request.clip=1;check(svd_import_size(boundary.data,request).width()==13880,"WCEL width uses the native stored inverse-centimeter constant before truncation");
        QTimer::singleShot(0,[]{auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            dialog->findChild<QSpinBox*>("svd-dpi")->setValue(254);for(auto* flag:dialog->findChildren<QCheckBox*>())flag->setChecked(true);dialog->accept();});
        edit_svd_import_settings(nullptr,path);const auto persisted=svd_import_settings();
        check(persisted.clip&&persisted.frame&&persisted.direction&&persisted.antialias&&svd_import_size(archive.data,persisted)==QSize(199,300),"24-byte SVD settings reopen and drive clipped WCEL dimensions");
        QTimer::singleShot(0,[]{auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());dialog->findChild<QSpinBox*>("svd-dpi")->setValue(72);dialog->reject();});
        edit_svd_import_settings(nullptr,path);check(svd_import_settings().dpi==254,"Cancel discards SVD import settings draft");
        const auto full=temp.path()+"/direction.svd";
        write_file_atomic(native_path(full),wcel_fixture::file({},{{960,1200,3840,2880,Pixel::rgba8(0,0,255)}}));
        QTimer::singleShot(0,[]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            dialog->findChild<QSpinBox*>("svd-dpi")->setValue(64);
            for(auto* flag:dialog->findChildren<QCheckBox*>())
                flag->setChecked(flag->text()=="显示指示"||flag->text()=="抗锯齿");
            dialog->accept();
        });
        edit_svd_import_settings(nullptr,full);
        MainWindow window;window.open_file(full);
        auto* opened=window.active_canvas();check(opened,"STYLOS document opens");
        const auto& image=*opened->document->data.active_plane()->raster;
        check(image.width==76&&image.resolution==64&&image.pixel(12,13)==Pixel::rgba8(0,0,255,14),
              "Open Image consumes persisted WCEL settings and publishes direction edge pixels");
    }
    {auto source=make_document(64,64);source.layers[0].planes.push_back(source.layers[0].planes[0]);const auto path=temp.path()+"/split.cel";write_file_atomic(native_path(path),encode_cel(source));MainWindow window;window.show();window.open_file(path);for(int i=0;i<3;++i)QApplication::processEvents();auto* master=static_cast<LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));master->topLevelItem(0)->setExpanded(false);window.active_canvas()->refresh();check(!master->topLevelItem(0)->isExpanded(),"merged palette refresh preserves manual collapse");window.findChild<QCheckBox*>("layer-palette-split")->setChecked(true);for(int i=0;i<3;++i)QApplication::processEvents();auto* planes=static_cast<LayerTree*>(window.findChild<QTreeWidget*>("active-plane-tree"));auto* tree=QAccessible::queryAccessibleInterface(planes);check(tree&&tree->childCount()==2,"split palette accessibility exposes planes rather than hidden model parent");auto* row=tree->child(0);check(row&&!row->state().invisible&&!row->rect().isEmpty(),"visible split plane has accessible geometry under collapsed hidden parent");row->child(2)->actionInterface()->doAction(QAccessibleActionInterface::pressAction());check(window.active_canvas()->document->data.layers[0].current_plane==1,"split plane accessibility selects actual document edit target");row=tree->child(0);row->child(0)->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(!window.active_canvas()->document->data.layers[0].planes[1].common.flags[1],"split plane accessibility eye changes actual plane visibility");}
    {auto source=make_document(720,360,32,1440);source.base.lengths[14]={1,1,1440};source.base.lengths[15]={.5,1,1440};source.base.dialog_dpi=1440;const auto path=temp.path()+"/resolution-centimeters.cel";write_file_atomic(native_path(path),encode_cel(source));settings.setValue("Data/ChangeCelResoDlg/ChangeSizeUnit",1);settings.setValue("Data/ChangeCelResoDlg/Resample",1);MainWindow window;window.open_file(path);QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("image-resolution-dialog");auto* width=dialog->findChild<QDoubleSpinBox*>("image-resolution-physical-width");auto* height=dialog->findChild<QDoubleSpinBox*>("image-resolution-physical-height");check(width->value()==1&&height->value()==.5,"same-unit physical dimensions do not acquire conversion truncation");width->setValue(.29);check(width->value()==.29&&dialog->findChild<QSpinBox*>("image-resolution-pixel-width")->value()==164,"edited centimeter value is consumed without a second display truncation");dialog->reject();});window.findChild<QAction*>("CEL_IMAGERESOLUTION")->trigger();}
    {auto* palette=new NativeLayerPalette;auto* layer=new QTreeWidgetItem(palette->layers());layer->setData(1,LayerTree::CurrentLayerRole,true);new QTreeWidgetItem(layer);QPointer<NativeLayerPalette> alive(palette);QObject::connect(palette->planes()->model(),&QAbstractItemModel::modelReset,&app,[&]{if(auto* target=alive.data()){alive.clear();delete target;}});palette->refresh();check(!alive,"plane model reset may delete palette safely");}
    {NativeLayerPalette palette;auto* a=new QTreeWidgetItem(palette.layers());a->setData(0,Qt::UserRole,0);a->setData(1,LayerTree::CurrentLayerRole,true);new QTreeWidgetItem(a);new QTreeWidgetItem(a);auto* b=new QTreeWidgetItem(palette.layers());b->setData(0,Qt::UserRole,1);new QTreeWidgetItem(b);bool switched{};QObject::connect(palette.planes()->model(),&QAbstractItemModel::modelReset,&palette,[&]{if(switched)return;switched=true;a->setData(1,LayerTree::CurrentLayerRole,false);b->setData(1,LayerTree::CurrentLayerRole,true);palette.refresh();});palette.refresh();QApplication::processEvents();check(switched&&palette.planes()->topLevelItemCount()==1&&palette.planes()->topLevelItem(0)->childCount()==1&&palette.planes()->topLevelItem(0)->data(0,Qt::UserRole).toInt()==1,"reentrant current layer change produces one synchronized plane root");}
    {NativeLayerPalette palette;auto* layer=new QTreeWidgetItem(palette.layers());layer->setData(1,LayerTree::CurrentLayerRole,true);new QTreeWidgetItem(layer);int resets{};QObject::connect(palette.planes()->model(),&QAbstractItemModel::modelReset,&palette,[&]{++resets;palette.refresh();});palette.refresh();for(int i=0;i<3;++i)QApplication::processEvents();check(resets==1&&palette.planes()->topLevelItemCount()==1,"repeated refresh request during publication converges without a timer loop");}
    {CutFolderNewSettings cut;cut.name="CLOSE_RETRY";cut.kind=2;cut.layout.layer_count=1;auto fresh=CutFolderRoot::create(native_path(temp.path()),cut);const auto metadata=fresh->archive_path(),cf6=fresh->directory()/"A/cfinfo.cf6";fresh->close();CelFolderIndex index;index.entries.push_back({"missing.cel","1",0});write_file_atomic(cf6,save_native_cel_folder_index(index));CutFolderRootLoadSettings load;load.model_root="C:\\ScoreCut";auto owner=std::make_shared<CutFolderRoot>(CutFolderRoot::load(metadata,load));owner->expand_children();NativeOwnerCloseQueue queue;int completed{};queue.add([&]{++completed;});queue.add([owner]{owner->close();});const auto backup=cf6.parent_path()/"original.cf6";std::filesystem::rename(cf6,backup);std::filesystem::create_directory(cf6);bool rejected{};try{queue.flush();}catch(const std::exception&){rejected=true;}check(rejected&&!queue.empty()&&completed==1,"failed native owner Close retains unfinished owner without repeating completed work");std::filesystem::remove(cf6);std::filesystem::rename(backup,cf6);queue.flush();check(queue.empty()&&completed==1&&load_native_cel_folder_index(read_file(cf6)).entries.empty(),"native owner Close retries dirty CF06 after output repair");}
    {ScoreGeneral general;general.frame_count=12;general.layer_count=2;general.fps=24;general.settings.resize(6);general.visibility.resize(7);auto score=ScoreDocument::create(general);score.set_exposure(ScoreBank::Primary,0,3,1,ascii("7"));const auto path=temp.path()+"/frame-preferences.sxf";score.save(native_path(path));MainWindow window;window.open_file(path);ScoreEditor* editor{};for(auto* widget:window.findChildren<QWidget*>())if(auto* candidate=dynamic_cast<ScoreEditor*>(widget))editor=candidate;check(editor,"Score editor exists");auto document=editor->document();auto* table=editor->findChild<QTableView*>("score-exposures");table->setCurrentIndex(table->model()->index(3,0));check(document->data().general.current_frame==3&&!document->can_undo(),"Score view cursor changes without content history");
        {
            auto* table=editor->findChild<QTableView*>("score-exposures");
            auto* selection=table->selectionModel();
            selection->select(QItemSelection(table->model()->index(0,0),table->model()->index(3,1)),QItemSelectionModel::ClearAndSelect);
            auto* command=editor->findChild<QPushButton*>("score-auto-input");
            QTimer::singleShot(0,[&]{auto* dialog=editor->findChild<QDialog*>("score-auto-input-dialog");
                dialog->findChild<QSpinBox*>("ScoreInputStart")->setValue(4);
                dialog->findChild<QSpinBox*>("ScoreInputEnd")->setValue(5);
                dialog->findChild<QSpinBox*>("ScoreInputRepeat")->setValue(0);dialog->accept();});
            command->click();
            check(document->data().primary_layers[1].cells[2].label[0]=='4'&&settings.value("Data/ScoreAutoInputDlg/ScoreInputRepeat",1).toInt()==0,"Score automatic input consumes the selected rectangle and publishes the accepted native settings");
            QTimer::singleShot(0,[&]{auto* dialog=editor->findChild<QDialog*>("score-auto-input-dialog");
                dialog->findChild<QSpinBox*>("ScoreInputStart")->setValue(99);dialog->reject();});
            command->click();
            check(settings.value("Data/ScoreAutoInputDlg/ScoreInputStart").toUInt()==4,"Cancel preserves the loaded Score input backing");
            document->undo();
        }
        settings.setValue("Data/ScoreInsertLayerDlg/InsertCelLayer",1);QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-insert-layer");check(!dialog->findChild<QCheckBox*>("score-insert-cel-layer")->isEnabled(),"unassociated Score disables folder creation");dialog->findChild<QLineEdit*>("score-layer-name")->setText("New");dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();});window.findChild<QAction*>("SCORE_LAYER_INSERT")->trigger();check(document->data().general.layer_count==3&&document->data().primary_layers[0].name==ascii("New")&&settings.value("Data/ScoreInsertLayerDlg/InsertCelLayer").toInt()==0,"insert layer creates paired rows and saves forced inactive preference");document->undo();
        QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-insert-frames");dialog->findChild<QSpinBox*>("score-frame-count")->setValue(2);dialog->findChild<QCheckBox*>("score-insert-forward")->setChecked(true);dialog->findChild<QCheckBox*>("score-move-objects")->setChecked(true);dialog->accept();});window.findChild<QAction*>("SCORE_FRAME_INSERT")->trigger();check(document->data().general.frame_count==14&&document->data().primary_layers[0].cells[5].label[0]=='7'&&settings.value("Data/ScoreInsertFrameDlg/MoveOjects").toInt()==1,"accepted native frame preferences drive current-cursor insertion");document->undo();check(document->data().general.frame_count==12&&document->data().primary_layers[0].cells[3].label[0]=='7',"Score insertion retains core undo semantics");
        QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-delete-frames");dialog->findChild<QSpinBox*>("score-frame-count")->setValue(3);dialog->reject();});window.findChild<QAction*>("SCORE_FRAME_DELETE")->trigger();check(document->data().general.frame_count==12&&!settings.contains("Data/ScoreDeleteFrameDlg/DeleteCount"),"cancelled Score frame dialog changes neither owner nor content");
        QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-delete-frames");dialog->findChild<QSpinBox*>("score-frame-count")->setValue(2);dialog->accept();});window.findChild<QAction*>("SCORE_FRAME_DELETE")->trigger();check(document->data().general.frame_count==10&&settings.value("Data/ScoreDeleteFrameDlg/DeleteCount").toInt()==2,"accepted delete count reaches real Score frame operation");}
    {CutFolderNewSettings cut;cut.name="SWF_UI";cut.kind=2;cut.layout.layer_count=1;for(auto& name:cut.category_names)name=ascii("Category");auto root=CutFolderRoot::create(native_path(temp.path()),cut);const auto directory=root->directory();auto image=swf_fixture::line_source();image.base.lengths[2]={16,0,144};image.base.lengths[3]={12,0,144};image.base.lengths[4]={32,0,144};image.base.lengths[5]={24,0,144};write_file_atomic(directory/"A/1.cel",encode_cel(image));CelFolderIndex index;index.entries.push_back({"1.cel","1",0});write_file_atomic(directory/"A/cfinfo.cf6",save_native_cel_folder_index(index));root->close();ScoreGeneral general;general.frame_count=4;general.layer_count=1;general.fps=24;general.settings.resize(6);general.visibility.resize(7);auto score=ScoreDocument::create(general);score.set_exposure(ScoreBank::Derived,0,0,1,ascii("1"));score.save(directory/"SWF_UI.sxf");MainWindow window;window.open_file(ui_path(directory/"SWF_UI.sxf"));const auto out=temp.path()+"/SWF_UI_OUT";settings.setValue("Data/ExportSwfFromScoreDlg/ExportSwfKeyAnimation",1);settings.setValue("Data/ExportSwfFromScoreDlg/ExportSwfInbetween",0);QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-export-swf");check(dialog&&!dialog->findChild<QCheckBox*>("swf-ExportSwfKeyAnimation")->isEnabled()&&dialog->findChild<QCheckBox*>("swf-ExportSwfInbetween")->isChecked(),"kind2 SWF dialog enforces Derived execution");dialog->findChild<QLineEdit*>("swf-output-folder")->setText(out);dialog->accept();});window.findChild<QAction*>("FILE_EXPORT_SWF")->trigger();const auto bytes=read_file(native_path(out)/"SWF_UI/A/A.swf");check(bytes.size()>8&&bytes[0]=='F'&&bytes[1]=='W'&&bytes[2]=='S',"Score preference dialog produces real vector movie");check(settings.value("Data/ExportSwfFromScoreDlg/ExportSwfKeyAnimation").toInt()==1&&settings.value("Data/ExportSwfFromScoreDlg/ExportSwfInbetween").toInt()==0,"kind2 SWF execution preserves inactive stored bank choices");
        write_file_atomic(directory/"B",ascii("occupied"));QString failure;QTimer errors;QObject::connect(&errors,&QTimer::timeout,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget)){failure=box->text();box->accept();}});errors.start(10);QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("score-insert-layer");dialog->findChild<QLineEdit*>("score-layer-name")->setText("B");dialog->findChild<QCheckBox*>("score-insert-cel-layer")->setChecked(true);dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();});window.findChild<QAction*>("SCORE_LAYER_INSERT")->trigger();errors.stop();auto* table=window.findChild<QTableView*>("score-exposures");check(!failure.isEmpty()&&table->model()->columnCount()==2&&window.findChild<QAction*>("EDIT_UNDO")->isEnabled(),"failed associated directory creation retains inserted row and refreshes actual Score view");}
    {auto source=make_document(720,540);const auto path=temp.path()+"/resolution-invalid.cel";write_file_atomic(native_path(path),encode_cel(source));settings.setValue("Data/ChangeCelResoDlg/ChangeSizeUnit",INT_MIN);settings.setValue("Data/ChangeCelResoDlg/Resample",1);MainWindow window;window.open_file(path);const auto document=window.active_canvas()->document;const auto generation=document->state_generation();QTimer::singleShot(0,[&]{auto* dialog=window.findChild<QDialog*>("image-resolution-dialog");check(dialog&&dialog->findChild<QComboBox*>("image-resolution-unit")->currentIndex()==0,"invalid raw resolution unit normalizes to centimeters safely");check(dialog->findChild<QSpinBox*>("image-resolution-pixel-height")->maximum()==15000,"resolution pixel bounds preserve original aspect");dialog->findChild<QDoubleSpinBox*>("image-resolution-dpi")->setValue(288);dialog->findChild<QSpinBox*>("image-resolution-pixel-width")->setValue(100);dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();check(dialog->isVisible()&&document->state_generation()==generation,"invalid resolution OK keeps draft open and document unpublished");dialog->reject();});window.findChild<QAction*>("CEL_IMAGERESOLUTION")->trigger();check(document->state_generation()==generation&&settings.value("Data/ChangeCelResoDlg/ChangeSizeUnit").toInt()==1,"resolution Cancel retains content and saves normalized unit");}
    for(auto platform:{StylosInputPlatform::Win32,StylosInputPlatform::MacI386}){
        check(constrain_tool_angle({0,0},{32,32},-1,platform)==QPointF(31,32)&&
              constrain_tool_angle({0,0},{-32,32},-1,platform)==QPointF(-32,31),
              "45 and 135 degree range edges truncate the two projected components independently");
        const auto at_boundary=constrain_tool_angle({0,0},{3363,1393},-1,platform);
        if(platform==StylosInputPlatform::MacI386)
            check(at_boundary==QPointF(2573,2573),"the Mac float heading rounds up to the diagonal sector");
        else check(at_boundary.y()==0&&std::abs(at_boundary.x()-3640.0848891200326)<1.e-9,
                   "the Win32 heading keeps the same pointer in the horizontal sector");
    }
    check(constrain_tool_angle({.25,.5},{10.25,-.5},-1)==QPointF(10.25,.5),"native360-degree diagonal branch keeps one FTOL for Polyline/Gradation");
    check(constrain_tool_angle({.25,.5},{10.25,-.5},1.5)==QPointF(9.25,.5),"LINE angle uses double FTOL at fractional zoom");
    for(const auto* tag:{"LINE","CURV","SHAP","PLLN","GRAD"}){
        auto data=make_document(64,64);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;auto document=std::make_shared<Document>(std::move(data));Canvas canvas(document);canvas.resize(320,240);canvas.set_zoom(2);canvas.tool=tag;QString failure;canvas.error=[&](QString text){failure=text;};
        const auto point=[&](double x,double y){return canvas.document_to_viewport().map(QPointF(x,y));};
        mouse(canvas,QEvent::MouseButtonPress,point(10,10));mouse(canvas,QEvent::MouseMove,point(40,30));mouse(canvas,QEvent::MouseButtonRelease,point(40,30));
        if(QString(tag)=="CURV"){mouse(canvas,QEvent::MouseMove,point(25,8));mouse(canvas,QEvent::MouseButtonPress,point(25,8));mouse(canvas,QEvent::MouseButtonRelease,point(25,8));}
        if(QString(tag)=="PLLN"){mouse(canvas,QEvent::MouseButtonPress,point(40,30));mouse(canvas,QEvent::MouseButtonRelease,point(40,30));QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(&canvas,&enter);}
        if(!failure.isEmpty())throw std::runtime_error(std::string(tag)+": "+failure.toStdString());
        check(document->can_undo()&&document->modified(),"native parameter tool publishes real artwork history");const auto saved=encode_cel(document->data);document->undo();check(document->can_redo(),"tool Undo works");document->redo();check(encode_cel(document->data)==saved,"tool Redo restores saved geometry");check(canvas.document_handoff_ready(),"completed native tool releases UI gesture ownership");
    }
    {auto source=std::make_shared<Document>(make_document(64,64));for(int y=0;y<64;++y)for(int x=0;x<64;++x)source->data.active_plane()->raster->set_pixel(x,y,Pixel::rgba8(255,0,0));
        auto target=std::make_shared<Document>(make_document(64,64));source->data.layers[0].common.flags[2]=source->data.active_plane()->common.flags[2]=target->data.layers[0].common.flags[2]=target->data.active_plane()->common.flags[2]=1;Canvas src(source),dst(target);src.tool=dst.tool="STMP";dst.stamp_tool=src.stamp_tool;dst.stamp_source=src.stamp_source;src.resize(320,240);dst.resize(320,240);
        const auto at=src.document_to_viewport().map(QPointF(20,20));QMouseEvent sample(QEvent::MouseButtonPress,at,at,at,Qt::LeftButton,Qt::LeftButton,Qt::AltModifier);QApplication::sendEvent(&src,&sample);check(src.stamp_tool->has_source()&&!source->can_undo(),"Stamp Alt-click captures source without history");
        const auto destination=dst.document_to_viewport().map(QPointF(30,30));mouse(dst,QEvent::MouseButtonPress,destination);mouse(dst,QEvent::MouseButtonRelease,destination);check(target->can_undo()&&target->data.active_plane()->raster->pixel(30,30)==Pixel::rgba8(255,0,0),"Stamp UI clones across documents");}
    {ExtendedToolOptions options;options.findChild<QSpinBox*>("extended-PenWidthPx-0")->setValue(9);flush_native_preferences();ExtendedToolOptions reloaded;check(reloaded.polyline.pen_width_px==9,"Polyline option page writes consumed native settings");}
    for(const auto* tag:{"LINE","CURV","SHAP","GRAD"}){
        auto data=make_document(64,64);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;data.active_plane()->raster->set_pixel(12,12,Pixel::rgba8(255,0,0));auto document=std::make_shared<Document>(std::move(data));Canvas canvas(document);canvas.resize(320,240);canvas.tool=tag;bool sampled{};canvas.color_picked=[&](Pixel){sampled=true;};const auto at=canvas.document_to_viewport().map(QPointF(12,12));QMouseEvent press(QEvent::MouseButtonPress,at,at,at,Qt::LeftButton,Qt::LeftButton,Qt::AltModifier);QApplication::sendEvent(&canvas,&press);mouse(canvas,QEvent::MouseButtonRelease,at);check(sampled&&!document->can_undo()&&canvas.document_handoff_ready(),"geometry tool Alt remains temporary Spuit without drawing");
    }
    {auto data=make_document(64,64);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;auto document=std::make_shared<Document>(std::move(data));Canvas canvas(document);canvas.resize(320,240);canvas.tool="SHAP";canvas.shape_tool_settings.use_rotate=1;canvas.shape_tool_settings.angle_lock=1;const auto at=[&](int x,int y){return canvas.document_to_viewport().map(QPointF(x,y));};mouse(canvas,QEvent::MouseButtonPress,at(10,10));mouse(canvas,QEvent::MouseButtonRelease,at(30,20));check(!document->can_undo()&&!canvas.document_handoff_ready(),"Shape first release enters rotation without publication");mouse(canvas,QEvent::MouseMove,at(20,35));mouse(canvas,QEvent::MouseButtonPress,at(20,35));check(document->can_undo()&&canvas.document_handoff_ready(),"Shape second press commits rotated geometry");}
    {auto data=make_document(64,64);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;auto document=std::make_shared<Document>(std::move(data));Canvas canvas(document);canvas.resize(320,240);canvas.tool="GRAD";canvas.gradation_tool_settings.type=2;canvas.gradation_tool_settings.angle_lock=1;const auto at=[&](int x,int y){return canvas.document_to_viewport().map(QPointF(x,y));};mouse(canvas,QEvent::MouseButtonPress,at(25,25));mouse(canvas,QEvent::MouseButtonRelease,at(35,45));check(!document->can_undo()&&!canvas.document_handoff_ready(),"radial gradient first release retains ellipse rotation phase");mouse(canvas,QEvent::MouseButtonPress,at(15,35));check(document->can_undo()&&canvas.document_handoff_ready(),"radial gradient second press publishes ellipse");}
    for(bool pixels_callback:{false,true}){
        auto data=make_document(64,64);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;auto document=std::make_shared<Document>(std::move(data));Canvas canvas(document);canvas.resize(320,240);canvas.tool="LINE";const auto at=[&](int x,int y){return canvas.document_to_viewport().map(QPointF(x,y));};bool reentered{};const auto callback=[&]{if(reentered)return;reentered=true;mouse(canvas,QEvent::MouseButtonPress,at(10,30));throw std::runtime_error("observer failure");};if(pixels_callback)canvas.pixels_changed=[&](QRect){callback();};else canvas.changed=callback;mouse(canvas,QEvent::MouseButtonPress,at(10,10));mouse(canvas,QEvent::MouseButtonRelease,at(30,10));check(reentered&&!canvas.document_handoff_ready()&&document->can_undo(),"throwing publication observer cannot cancel its newly started gesture");canvas.changed={};canvas.pixels_changed={};mouse(canvas,QEvent::MouseButtonRelease,at(30,30));check(canvas.document_handoff_ready(),"reentrant gesture completes independently");
    }
    {auto raster=std::make_shared<Raster>(16,12);for(double scale:{100.,200.}){MotionDialog dialog([raster](auto,auto){return MotionDisplayFrame{raster,false,false,true,"frame"};},[]{},0,nullptr,scale);QEventLoop loop;QTimer::singleShot(30,&loop,&QEventLoop::quit);loop.exec();check(dialog.findChild<QLabel*>("motion-image")->pixmap().width()==int(16*scale/100)&&raster->width==16,"motion display scaling preserves the cached raster");dialog.accept();}}
    {auto* parent=new QWidget;QPointer<MotionDialog> dialog=new MotionDialog([](auto,auto){return MotionDisplayFrame{};},[parent]{delete parent;},0,parent);dialog->accept();check(!dialog,"motion Close tolerates synchronous parent destruction");}
    {auto sequence=std::make_shared<CelSequence>(std::vector<std::filesystem::path>{root/"a.cel",root/"b.cel"},0,BatchDecodedImage{make_document(16,16),{}},CelSequenceProviders{});auto player=std::make_shared<MotionCheckSession>(*sequence,MotionFrameRequest{});int closes{};MotionDialog dialog([player](auto time,auto commands){const auto event=player->tick(time,commands);return MotionDisplayFrame{event.frame,event.blank,event.exited,event.playing,{}};},[&]{save_motion_preferences(player->settings());(void)player->close();++closes;},0);
        const auto blocked=root/"Data/MotionCheckDlg/pref.pff";std::filesystem::create_directories(blocked);QTimer::singleShot(0,&dialog,[]{for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget))box->accept();});dialog.accept();check(closes==0,"failed Motion preference Close retains retryable player");std::filesystem::remove(blocked);dialog.accept();check(closes==1&&std::filesystem::is_regular_file(blocked),"Motion Close retries successfully after file failure clears");}
    for(auto platform:{StylosInputPlatform::Win32,StylosInputPlatform::MacI386}){
        const bool win=platform==StylosInputPlatform::Win32;
        JointLineOptions joint;JointLineSettings j;
        j.range.pen_width_mm=j.gap_mm=j.line_width_mm=j.smooth_dist_mm=.637;
        joint.set_settings(j);joint.set_use_mm(false);joint.set_stylos_active(true,platform);
        check(joint.settings().gap_mm==.637,"a pixel-mode Joint Line panel preserves hidden metric settings");
        joint.set_use_mm(true);const auto bound=joint.settings();
        check(bound.range.pen_width_mm==(win?.6:.637)&&bound.gap_mm==(win?.6:.637)&&
              bound.line_width_mm==(win?.6:.637)&&bound.smooth_dist_mm==(win?.6:.637),
              "Joint Line binds all four metric fields including the disabled width-smoothing distance");

        auto* gather=joint.findChild<QCheckBox*>("joint-line-gather");
        auto* uniform=joint.findChild<QCheckBox*>("joint-line-smooth-width");
        auto* smooth_line=joint.findChild<QCheckBox*>("joint-line-smooth-line");
        auto* distance=joint.findChild<QDoubleSpinBox*>("joint-line-smooth-distance-mm");
        auto* gap=joint.findChild<QDoubleSpinBox*>("joint-line-gap-mm");
        auto* connector=joint.findChild<QDoubleSpinBox*>("joint-line-width-mm");
        check(gather&&uniform&&smooth_line&&distance&&gap&&connector&&gap->isEnabled()&&
              connector->isEnabled()&&!distance->isEnabled(),"ordinary Join exposes gap and connector width");
        uniform->click();distance->setValue(.9);gather->click();smooth_line->click();
        check(distance->isEnabled()&&!gap->isEnabled()&&!connector->isEnabled(),
              "Gather disables both connector fields while width smoothing enables its own range");
        JointLineOptions reopened;
        const auto toggled=reopened.settings();
        check(toggled.gather_vector_edge&&toggled.smooth_vector_width&&toggled.smooth_line&&toggled.smooth_dist_mm==.9,
              "the three vector Join switches and their smoothing distance survive reopening the palette");
        joint.set_stylos_active(false);
        check(gather->isHidden()&&distance->isHidden()&&gap->isEnabled(),
              "the raster palette keeps its own connector controls when leaving a Stylos drawing");

        LineVolumeOptions volume;LineVolumeSettings v;v.type=2;
        v.range.pen_width_mm=v.add_mm=v.sub_mm=v.const_mm=v.div=.637;v.mult=1.637;
        volume.set_settings(v);volume.set_use_mm(false);volume.set_stylos_active(true,platform);
        const auto pixels=volume.settings();
        check(pixels.range.pen_width_mm==.637&&pixels.add_mm==.637&&pixels.sub_mm==.637&&pixels.const_mm==.637&&
              pixels.mult==(win?1.64:1.637)&&pixels.div==(win?.64:.637),
              "Line Width binds both ratios in pixel mode and retains metric widths");
        volume.set_use_mm(true);const auto metric=volume.settings();
        check(metric.range.pen_width_mm==(win?.6:.637)&&metric.add_mm==(win?.64:.637)&&
              metric.sub_mm==(win?.64:.637)&&metric.const_mm==(win?.6:.637),
              "Line Width binds all four metric values including disabled adjustment modes");

        LineSmoothToolSettings smooth;smooth.pen_width_mm=.637;smooth.pen_type=1;
        save_line_smooth_tool_preferences(root,smooth,native_preferences_encoding());
        ExtendedToolOptions options(nullptr,platform);options.set_smooth_metric(false);options.set_active_tool("LSMT");
        check(options.smooth.pen_width_mm==.637,"Smooth preserves hidden metric brush width in pixel mode");
        options.set_smooth_metric(true);
        check(options.smooth.pen_width_mm==(win?.6:.637),"Smooth binds the metric field even with rectangle range selected");
    }
    flush_native_preferences();
    const auto latin=root/"latin";configure_native_preferences(latin,{1252});
    {PreferencesDialog dialog;dialog.findChild<QSpinBox*>("pref-UndoCount")->setValue(4);dialog.apply();check(std::get<std::int32_t>(load_application_preferences(latin,default_application_preferences(),{1252}).at("UndoCount"))==4,"fresh CP1252 tree accepts scalar Apply with untouched paper defaults");
        const auto before=read_file(latin/"PrefInfo/pref.pff");dialog.findChild<QLineEdit*>("pref-NewFileName")->setText("日本語");bool failed{};try{dialog.apply();}catch(const std::exception&){failed=true;}check(failed&&read_file(latin/"PrefInfo/pref.pff")==before,"unencodable draft rejects before scalar publication");}
    configure_native_preferences(std::nullopt);std::cout<<checks<<" preference UI checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
