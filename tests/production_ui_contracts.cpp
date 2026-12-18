#include "main_window.hpp"
#include "sidebar_workspace.hpp"
#include "dialogs/color_chart_editor.hpp"
#include "panels/color_palette.hpp"
#include "panels/reference_panel.hpp"
#include "panels/sequence_panel.hpp"
#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include "retas/color_chart.hpp"
#include "retas/filters.hpp"
#include "retas/tga.hpp"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QStandardPaths>
#include <QCheckBox>
#include <QFileDialog>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>

#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}

template<class T> T* widget(QObject& root,const QString& name={}){
    for(auto* candidate:root.findChildren<QWidget*>())if(auto* value=dynamic_cast<T*>(candidate);value&&(name.isEmpty()||value->objectName()==name))return value;
    return nullptr;
}
std::vector<paintman::Canvas*> canvases(QObject& root){
    std::vector<paintman::Canvas*> result;
    for(auto* candidate:root.findChildren<QWidget*>())if(auto* canvas=dynamic_cast<paintman::Canvas*>(candidate))result.push_back(canvas);
    return result;
}
QAction* command(QObject& root,const char* id){auto* result=root.findChild<QAction*>(id);check(result,"required production command is registered");return result;}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point){
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&canvas,&event);
}
void write_tga(const QString& path,retas::Pixel marker){
    retas::Raster raster(16,12,32,144);raster.set_pixel(1,1,marker);
    retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster,{false,32}));
}
}

int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("ProductionUi");
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        const auto a2=temp.path()+"/a2.tga",a10=temp.path()+"/a10.tga",a20=temp.path()+"/a20.tga",chart_a_path=temp.path()+"/palette-a.rcc";
        write_tga(a2,retas::Pixel::rgba8(20,30,40));write_tga(a10,retas::Pixel::rgba8(90,80,70));
        retas::write_file_atomic(paintman::native_path(a20),retas::Bytes{0x00,0x01,0x02});
        retas::ColorChartData chart_a_data;chart_a_data.at({0,0}).color=retas::Pixel::rgba8(11,22,33);
        retas::write_file_atomic(paintman::native_path(chart_a_path),retas::encode_rcc(chart_a_data));
        QSettings original_settings;
        original_settings.setValue("Tool/ZoomTool/Mode",false);original_settings.setValue("Tool/ZoomTool/Drag",true);original_settings.setValue("Tool/ZoomTool/Snap",true);
        original_settings.setValue("PrefInfo/PaintCheckRGB",false);original_settings.setValue("Tool/BrushTool/PressureOn",false);
        original_settings.setValue("ColorChartPalette/ColorChartPaletteA/ColorChartPath",chart_a_path);
        original_settings.setValue("ColorChartPalette/ColorChartPaletteA/ColorChartPaletteVisivle",true);
        original_settings.setValue("Filter/Contrast/Contrast",25);original_settings.setValue("Filter/Contrast/Brightness",3);original_settings.sync();

        auto legacy_shortcuts=retas::default_shortcuts();
        std::erase_if(legacy_shortcuts.commands,[](const auto& row){return row.id==retas::command_id("VIEW_ZOOMIN");});
        legacy_shortcuts.commands.push_back({retas::command_id("VIEW_ZOOMIN"),0x1100,7});
        const auto legacy_bytes=retas::encode_shortcuts(legacy_shortcuts);
        const auto shortcut_directory=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(shortcut_directory);
        const auto shortcut_path=paintman::native_path(shortcut_directory+"/shortcut.rac");retas::write_file_atomic(shortcut_path,legacy_bytes);
        paintman::MainWindow window;window.show();app.processEvents();
        check(!command(window,"EDIT_UNDO")->shortcut().isEmpty()&&!command(window,"VIEW_ZOOMIN")->shortcut().isEmpty(),"native profile installs tested shortcut bindings");
        const auto undo_keys=command(window,"EDIT_UNDO")->shortcut()[0];
        check(undo_keys.keyboardModifiers()==Qt::ControlModifier,"legacy Control maps to Qt Control (Command on Cocoa), not Qt Meta");
        const auto keypad_keys=command(window,"VIEW_ZOOMIN")->shortcut()[0];
        check(keypad_keys.key()==Qt::Key_Plus&&keypad_keys.keyboardModifiers()==(Qt::ControlModifier|Qt::ShiftModifier|Qt::AltModifier|Qt::KeypadModifier),"legacy modifier combination retains the keypad flag on QAction");
        check(retas::read_file(shortcut_path)==legacy_bytes,"loading native shortcuts does not rewrite platform-specific modifiers into the profile");
        auto* sequence=widget<paintman::SequencePanel>(window,"sequence-panel");
        auto* reference=widget<paintman::ReferencePanel>(window,"reference-panel");
        auto* palette=widget<paintman::ColorPalette>(window,"color-palette");
        auto* chart_a_dock=window.findChild<QDockWidget*>("WINDOW_COLORCHART_A");auto* chart_a=chart_a_dock?dynamic_cast<paintman::ColorChartEditor*>(chart_a_dock->widget()):nullptr;
        check(sequence&&reference&&palette&&chart_a_dock&&chart_a,"production color, Chart, and sequence panels are integrated");
        check(dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"))->panel_open("WINDOW_COLORCHART_A")&&paintman::ui_path(chart_a->document()->path)==chart_a_path,"A palette restores the original ColorChartPalette path and visibility schema");
        check(!command(window,"ZOOM_MODE")->isChecked()&&command(window,"ZOOM_DRAG")->isChecked()&&command(window,"ZOOM_SNAP")->isChecked()&&!command(window,"PAINT_CHECK_RGB")->isChecked(),"original ZoomTool and PrefInfo view settings are restored");
        sequence->open_directory(temp.path());app.processEvents();
        check(sequence->current_path()==a2,"film opens the naturally first numbered frame");
        auto current_canvases=canvases(window);check(current_canvases.size()==1,"opening a film creates the first editable document");
        auto* first=current_canvases.front();const auto first_document=first->document;
        check(!first_document->modified(),"raster source opens clean and keeps its file identity");
        check(!first->zoom_options().mode&&first->zoom_options().drag&&first->zoom_options().snap&&!first->paint_check_rgb()&&!first->pressure_enabled,"original tool/view settings reach newly opened canvases");
        auto* sidebars=dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"));sidebars->set_column_mode(sidebars->panel_column("WINDOW_COLORCHART_A"),paintman::SidebarMode::Expanded);first->setFocus();app.processEvents();
        const auto chart_page=chart_a->page();command(window,"CHART_NEXTPAGE")->trigger();check(chart_a->page()==(chart_page+1)%retas::color_chart_page_count,"Chart commands fall back to the first visible A-E palette when the MDI target is a Cel");
        command(window,"CHART_PREVPAGE")->trigger();check(chart_a->page()==chart_page&&!command(window,"CHART_VIEW_LARGE")->isEnabled(),"Chart size commands do not fall back to a dock palette");
        first->setFocus();app.processEvents();

        auto* line_color=command(window,"EDIT_CHANGEGRAY");
        check(line_color->text()=="替换线条颜色"&&line_color->isEnabled(),"public 40075 exposes the line color operation");
        auto& line_layer=first_document->data.layers.front();line_layer.common.x=2;line_layer.planes.front().common.x=3;
        first->set_selection(retas::Rect{3,1,1,1});palette->set_swatch(0,retas::Pixel{0x12ff,0x34ff,0x56ff,10});palette->activate_swatch(0);
        line_color->trigger();
        check(first_document->data.active_plane()->raster->pixel(1,1)==retas::Pixel::rgba8(0x12,0x34,0x56)&&first_document->modified(),"line color command maps document selection through only the owner origin and preserves alpha");
        command(window,"EDIT_UNDO")->trigger();check(!first_document->modified()&&first_document->data.active_plane()->raster->pixel(1,1)==retas::Pixel::rgba8(20,30,40),"line color command is one reversible transaction");
        const auto selected_fill=retas::Pixel::rgba8(100,50,200);palette->set_swatch(0,selected_fill);palette->activate_swatch(0);
        for(const char* id:{"EDIT_FILL","EDIT_CLEAR","INVERT"}){
            const auto before=*first_document->data.active_plane()->raster;
            command(window,id)->trigger();
            const auto expected=std::string_view(id)=="EDIT_FILL"?selected_fill:std::string_view(id)=="EDIT_CLEAR"?retas::Pixel{}:retas::Pixel::rgba8(235,225,215);
            const auto& changed=*first_document->data.active_plane()->raster;
            check(changed.pixel(1,1)==expected&&changed.pixel(3,1)==before.pixel(3,1)
                  &&first_document->data.composite_pixel(3,1)==expected,
                  "fill, clear and invert menu commands edit the visible document selection at owner-local coordinates");
            command(window,"EDIT_UNDO")->trigger();
            check(!first_document->modified()&&first_document->data.active_plane()->raster->same_pixels(before)
                  &&first_document->data.layers[0].common.x==2&&first_document->data.active_plane()->common.x==3,
                  "offset menu editing remains reversible and preserves stored plane position");
        }
        first_document->data.layers.front().common.x=0;first_document->data.active_plane()->common.x=0;first->set_selection({});first->refresh();
        first_document->transact("film edit",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(3,3,retas::Pixel::rgba8(200,10,30));data.active_plane()->pixels_changed=true;});
        first->refresh();check(first_document->modified()&&sequence->dirty_paths().contains(a2),"film row mirrors document dirty state without writing");
        command(window,"CEL_NEXTCEL")->trigger();app.processEvents();
        check(sequence->current_path()==a10&&canvases(window).size()==2,"next-Cel command opens the next numbered frame and retains the dirty frame");
        command(window,"CEL_PREVCEL")->trigger();app.processEvents();
        check(window.active_canvas()->document==first_document&&first_document->can_undo(),"previous-Cel returns to the same live document and history");

        auto* save_current=window.findChild<QPushButton*>("sequence-save-current");check(save_current,"film exposes an explicit save-current action");
        save_current->click();app.processEvents();
        check(!first_document->modified()&&!sequence->dirty_paths().contains(a2),"explicit film save clears only the saved frame dirty marker");
        const auto saved=paintman::load_document_file(a2);check(saved.data.composite_pixel(3,3)==retas::Pixel::rgba8(200,10,30),"film save writes back through the source TGA codec");
        window.open_file(a2);app.processEvents();check(canvases(window).size()==2&&window.active_canvas()->document==first_document,"opening the same raster path activates its existing document");

        first_document->transact("failed navigation guard",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(5,5,retas::Pixel::rgba8(4,5,6));data.active_plane()->pixels_changed=true;});first->refresh();
        QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* message=dynamic_cast<QMessageBox*>(top))message->accept();});
        command(window,"CEL_LASTCEL")->trigger();app.processEvents();
        check(window.active_canvas()->document==first_document&&sequence->current_path()==a20,"failed sequence decode does not rebind the active document to the broken frame");
        save_current->click();check(first_document->modified(),"save-current on a failed frame cannot save an unrelated active document");
        first_document->undo();first->refresh();command(window,"CEL_FIRSTCEL")->trigger();app.processEvents();

        command(window,"WINDOW_NEWCELWINDOW")->trigger();app.processEvents();
        current_canvases=canvases(window);std::vector<paintman::Canvas*> shared;
        for(auto* canvas:current_canvases)if(canvas->document==first_document)shared.push_back(canvas);
        check(shared.size()==2,"new-Cel-window creates an independent view of the shared document");
        auto* grid_view=window.active_canvas();auto* grid_peer=grid_view==shared[0]?shared[1]:shared[0];
        check(!grid_view->grid_visible&&!grid_peer->grid_visible&&!first_document->grid.enabled,"new views start with hidden Grid and share its document support gate");
        command(window,"VIEW_GRID")->trigger();
        check(grid_view->grid_visible&&!grid_peer->grid_visible&&first_document->grid.enabled&&command(window,"VIEW_GRID")->isChecked(),"native VIEW_GRID reveals only the active view and enables shared support");
        command(window,"TOGGLE_GRID")->trigger();
        check(!grid_view->grid_visible&&first_document->grid.enabled&&!command(window,"VIEW_GRID")->isChecked(),"legacy rebuild Grid alias routes the same view toggle and retains the support gate");
        shared[0]->set_zoom(2.0);check(shared[1]->zoom()!=shared[0]->zoom(),"shared document views retain independent viewport scale");
        auto* light_table=widget<paintman::LightTablePanel>(window,"light-table-panel");check(light_table,"Light Table panel is integrated");
        const auto light_result=light_table->model()->load_paths({a10});check(light_result.loaded==1,"active view Light Table loads an image reference");
        auto* light_canvas=window.active_canvas();check(light_canvas->light_table_render_items&&!light_canvas->light_table_render_items().empty(),"active Canvas receives Light Table render items");
        const auto light_sample=light_canvas->light_table_color_at(QPointF(1,1));check(light_sample&&*light_sample==retas::Pixel::rgba8(90,80,70),"Canvas receives aligned Light Table color sampling");
        command(window,"LIGHTTABLEPALETTE_HIDEALL")->trigger();check(light_canvas->light_table_render_items().empty(),"Light Table public hide command updates the active view overlay");
        command(window,"LIGHTTABLEPALETTE_SHOWALL")->trigger();check(!light_canvas->light_table_render_items().empty(),"Light Table public show command restores the active view overlay");
        auto* other_light_canvas=light_canvas==shared[0]?shared[1]:shared[0];
        check(other_light_canvas->light_table_render_items&&other_light_canvas->light_table_render_items().empty(),"shared document views retain independent Light Table sets");

        const auto sibling_before=shared[1]->rendered_pixels;auto before=first_document->data;
        first_document->data.active_plane()->raster->set_pixel(4,4,retas::Pixel::rgba8(1,2,3));first_document->data.active_plane()->pixels_changed=true;
        first_document->commit(std::move(before),"shared damage");
        shared[0]->refresh_damage(QRect(4,4,1,1));shared[0]->pixels_changed(QRect(4,4,1,1));shared[0]->changed();
        check(shared[1]->rendered_pixels-sibling_before==1,"shared view propagation recomposites only the reported damage after commit");
        check(shared[1]->display_cache().pixelColor(4,4)==QColor(1,2,3),"shared view damage refresh publishes the new pixel");

        command(window,"VIEW_COLORCHECK")->trigger();
        check(window.active_canvas()->color_check()&&first_document->modified(),"paint check is a view-only toggle and preserves document dirty state");
        command(window,"REFERENCE_CURRENT")->trigger();
        check(reference->reference()&&reference->current_path().isEmpty(),"current document can be registered as an in-memory color reference");
        palette->set_swatch(1,retas::Pixel::rgba8(12,210,44));const auto palette_before=palette->current_color();QKeyEvent digit(QEvent::KeyPress,Qt::Key_2,Qt::NoModifier,"2");
        QApplication::sendEvent(window.active_canvas(),&digit);
        check(palette->current_color()!=palette_before,"digit shortcut selects a palette slot while the canvas owns focus");
        for(auto* canvas:shared)check(canvas->options.color==palette->current_color(),"palette foreground is synchronized across shared views");

        auto* tree=window.findChild<QTreeWidget*>("layer-plane-tree");check(tree&&tree->topLevelItemCount()>0&&tree->topLevelItem(0)->childCount()>0,"layer panel exposes selectable child planes");
        const int mdi_before=window.findChild<QMdiArea*>()->subWindowList().size();
        command(window,"WINDOW_DETACH")->trigger();app.processEvents();
        check(window.findChild<QMdiArea*>()->subWindowList().size()==mdi_before-1,"detach moves the active view out of the MDI area");
        auto* detached_canvas=window.active_canvas();auto* detached=detached_canvas?dynamic_cast<QMdiSubWindow*>(detached_canvas->window()):nullptr;
        check(detached&&detached->property("detached").toBool()&&detached->isWindow(),"detached document is an independently movable OS window");
        bool unexpected_close_prompt=false;QTimer close_watchdog;
        QObject::connect(&close_watchdog,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=dynamic_cast<QMessageBox*>(top)){unexpected_close_prompt=true;box->reject();}});
        close_watchdog.start(50);detached->close();close_watchdog.stop();
        check(!unexpected_close_prompt,"non-final detached close never asks to save the shared document");
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);app.processEvents();
        shared.clear();for(auto* canvas:canvases(window))if(canvas->document==first_document)shared.push_back(canvas);
        check(shared.size()==1&&first_document->modified(),"closing a non-final shared view keeps the dirty document alive without discarding it");

        first_document->undo();shared.front()->refresh();shared.front()->setFocus();app.processEvents();check(!first_document->modified(),"shared document undo restores the saved revision");
        check(first_document->can_undo()&&!command(window,"FILE_REVERT")->isEnabled(),"a clean saved document retains undo history without exposing destructive Revert");

        auto hidden=retas::make_document(16,12).layers.front();hidden.opaque=true;hidden.common.flags[1]=0;first_document->data.layers.push_back(std::move(hidden));shared.front()->changed();
        check(command(window,"FILTER_CONTRAST_APPLY")->isEnabled(),"an unrelated hidden opaque layer does not disable a safe active-layer filter");
        first_document->data.layers.pop_back();auto& active_layer=first_document->data.layers[std::size_t(first_document->data.current_layer)];auto& active_plane=active_layer.planes[std::size_t(active_layer.current_plane)];
        const auto original_mode=active_plane.common.opacity_mode;active_plane.common.opacity_mode=4;shared.front()->changed();
        check(command(window,"FILTER_CONTRAST_APPLY")->isEnabled()&&!command(window,"FILTER_AUTOCONTRAST")->isEnabled()&&!command(window,"FILTER_DUST")->isEnabled(),"filter actions apply their mode-four target restrictions individually");
        active_plane.common.opacity_mode=original_mode;const auto original_family=active_layer.family;active_layer.family=0x10000400;shared.front()->changed();
        check(command(window,"FILTER_CONTRAST_APPLY")->isEnabled()&&command(window,"FILTER_DUST")->isEnabled(),"Draft exposes Contrast setup and Dust through their individual family queries");
        const auto draft_before=retas::encode_cel(first_document->data);const auto draft_generation=first_document->state_generation();command(window,"FILTER_CONTRAST_APPLY")->trigger();
        check(retas::encode_cel(first_document->data)==draft_before&&first_document->state_generation()==draft_generation,"Draft Contrast Apply leaves pixels and history unchanged");
        active_layer.family=original_family;shared.front()->changed();

        command(window,"WINDOW_NEWCELWINDOW")->trigger();app.processEvents();auto* gesture_canvas=window.active_canvas();
        check(gesture_canvas&&gesture_canvas->document==first_document,"gesture lifecycle test opens a second shared view");
        gesture_canvas->set_zoom(1);gesture_canvas->tool="PNCL";const QPointF gesture_point=gesture_canvas->document_to_viewport().map(QPointF(8,8));const auto committed_pixel=first_document->data.composite_pixel(8,8);const auto committed_preview=gesture_canvas->display_cache().copy();
        mouse(*gesture_canvas,QEvent::MouseButtonPress,gesture_point);mouse(*gesture_canvas,QEvent::MouseMove,gesture_point+QPointF(1,0));check(gesture_canvas->display_cache()!=committed_preview&&first_document->data.composite_pixel(8,8)==committed_pixel&&!first_document->modified(),"an in-progress stroke is visible in the view while saved document pixels and history stay unchanged");
        save_current->click();app.processEvents();
        check(first_document->data.composite_pixel(8,8)==committed_pixel&&!first_document->modified()&&paintman::load_document_file(a2).data.composite_pixel(8,8)==committed_pixel,"saving through another shared view cancels every preview gesture before writing");
        mouse(*gesture_canvas,QEvent::MouseButtonPress,gesture_point);mouse(*gesture_canvas,QEvent::MouseMove,gesture_point+QPointF(1,0));check(gesture_canvas->display_cache()!=committed_preview&&first_document->data.composite_pixel(8,8)==committed_pixel,"a second private preview starts before closing its view");
        auto* gesture_host=window.findChild<QMdiArea*>()->activeSubWindow();check(gesture_host&&gesture_host->widget()==gesture_canvas,"gesture view is the active MDI child");gesture_host->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);app.processEvents();
        shared.clear();for(auto* canvas:canvases(window))if(canvas->document==first_document)shared.push_back(canvas);
        check(shared.size()==1&&first_document->data.composite_pixel(8,8)==committed_pixel&&!first_document->modified(),"closing a non-final view rolls back its uncommitted gesture without changing shared history");
        shared.front()->setFocus();app.processEvents();first_document->transact("revert gate",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(7,7,retas::Pixel::rgba8(3,4,5));data.active_plane()->pixels_changed=true;});shared.front()->refresh();shared.front()->changed();
        check(command(window,"FILE_REVERT")->isEnabled(),"Revert becomes available only after a persisted document is modified");command(window,"EDIT_UNDO")->trigger();check(!first_document->modified(),"undo restores the clean revision after the Revert gate check");

        auto* split_command=command(window,"BATCH_SPLIT");split_command->trigger();
        auto* split_dialog=window.findChild<QDialog*>("plane-split-dialog");check(split_dialog,"main/color-line separation has a dedicated batch dialog");split_dialog->hide();
        const auto filter_before=first_document->data;auto expected_initial=first_document->data;const auto initial_filter=retas::apply_filter(expected_initial,retas::FilterKind::Contrast,retas::ContrastSettings{25,3});check(initial_filter.modified(),"seeded original Contrast settings produce a fixture delta");
        command(window,"FILTER_CONTRAST_APPLY")->trigger();
        check(first_document->modified()&&first_document->can_undo()&&first_document->data.composite().same_pixels(expected_initial.composite()),"public filter loads original Filter/Contrast keys and commits one undoable change");
        check(command(window,"FILTER_REEXECUTE")->isEnabled(),"successful filter commit enables repeat-last command");
        command(window,"EDIT_UNDO")->trigger();check(first_document->modified()&&retas::encode_cel(first_document->data)==retas::encode_cel(filter_before),"filter Undo restores shared document content while retaining the native dirty latch");

        window.activateWindow();app.processEvents();
        dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"))->reveal_panel("WINDOW_COLORCHART_A");auto* chart_a_grid=chart_a->findChild<QTableWidget*>("color-chart-grid");check(chart_a_grid,"resident Chart exposes its editable grid");chart_a_grid->setFocus();app.processEvents();const auto chart_a_before=chart_a->document()->data.at({0,0}).color;
        check(window.active_chart()==chart_a&&!window.active_canvas(),"settings-only fixture has a real focused dock Chart target");
        const auto cel_before_setup=first_document->state_generation();const bool cel_dirty_before_setup=first_document->modified();
        bool settings_accepted=false;QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<QDialog*>(top);dialog&&dialog->objectName()=="filter-dialog"){
            if(auto* contrast=dialog->findChild<QSpinBox*>("filter-contrast"))contrast->setValue(40);
            if(auto* buttons=dialog->findChild<QDialogButtonBox*>()){settings_accepted=true;buttons->button(QDialogButtonBox::Ok)->click();}
        }});
        command(window,"FILTER_CONTRAST_SETUP")->trigger();app.processEvents();
        check(settings_accepted&&chart_a->document()->data.at({0,0}).color==chart_a_before&&QSettings().value("Filter/Contrast/Contrast").toInt()==40,"a dock Chart uses the settings-only route and writes the original filter schema");
        check(first_document->state_generation()==cel_before_setup&&first_document->modified()==cel_dirty_before_setup,"dock Chart Setup never commits to the inactive Cel");
        window.activateWindow();shared.front()->setFocus();app.processEvents();
        check(window.active_canvas()==shared.front(),"repeat fixture targets the restored Cel focus");const auto repeat_before=first_document->data;auto expected_repeat=first_document->data;const auto repeat_filter=retas::apply_filter(expected_repeat,retas::FilterKind::Contrast,retas::ContrastSettings{40,3});check(repeat_filter.modified(),"updated Contrast settings produce a repeat fixture delta");
        command(window,"FILTER_REEXECUTE")->trigger();check(first_document->data.composite().same_pixels(expected_repeat.composite()),"repeat-last resolves the latest stored settings for its remembered filter kind");command(window,"EDIT_UNDO")->trigger();check(first_document->modified()&&retas::encode_cel(first_document->data)==retas::encode_cel(repeat_before),"repeat-last Undo restores exact content while retaining the native dirty latch");

        command(window,"FILE_NEW_CHART")->trigger();app.processEvents();auto* mdi_chart=window.active_chart();auto* mdi_chart_host=window.findChild<QMdiArea*>()->activeSubWindow();
        check(mdi_chart&&mdi_chart_host&&mdi_chart_host->widget()==mdi_chart,"new Color Chart opens as an MDI document target");
        const retas::Pixel chart_start{0x2345,0x4567,0x6789,0x1357};mdi_chart->document()->data.at({0,0}).color=chart_start;
        retas::Raster chart_expected_raster(1,1,64);auto chart_filter_input=chart_start;chart_filter_input.a=65535;chart_expected_raster.set_pixel(0,0,chart_filter_input);
        const auto chart_filter_result=retas::apply_filter(chart_expected_raster,retas::FilterKind::Contrast,retas::ContrastSettings{40,3});check(chart_filter_result.modified(),"Chart filter fixture produces a color delta");auto chart_expected=chart_expected_raster.pixel(0,0);chart_expected.a=chart_start.a;
        chart_a->set_page(2);chart_a_grid->setFocus();app.processEvents();
        check(command(window,"FILTER_CONTRAST_APPLY")->isEnabled()&&!command(window,"FILTER_LEVEL_APPLY")->isEnabled(),"Chart filter query admits only the public direct Contrast/Tone subset");command(window,"FILTER_CONTRAST_APPLY")->trigger();
        check(mdi_chart->document()->data.at({0,0}).color==chart_expected&&mdi_chart->document()->modified()&&mdi_chart->document()->can_undo(),"direct Chart Contrast creates Chart-owned history and preserves alpha");
        check(command(window,"CHART_NEXTPAGE")->isEnabled(),"MDI Chart navigation remains enabled while a resident palette has focus");const auto palette_page=chart_a->page();command(window,"CHART_NEXTPAGE")->trigger();
        check(mdi_chart->page()==1&&chart_a->page()==palette_page,"public Chart commands prefer the current MDI Chart over a focused A-E palette");command(window,"CHART_PREVPAGE")->trigger();
        mdi_chart->execute("EDIT_UNDO");check(!mdi_chart->document()->modified()&&mdi_chart->document()->data.at({0,0}).color==chart_start,"Chart filter undo restores all transformed color records");
        const auto chart_generation=mdi_chart->document()->state_generation();const bool chart_redo=mdi_chart->document()->can_redo();
        bool chart_preview_changed=false;
        QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<QDialog*>(top);dialog&&dialog->objectName()=="filter-dialog"){
            auto* preview=dialog->findChild<QLabel*>("filter-preview");auto* enabled=dialog->findChild<QCheckBox*>("filter-preview-enabled");
            const auto before=preview->pixmap().toImage();dialog->findChild<QSpinBox*>("filter-brightness")->setValue(80);
            chart_preview_changed=enabled->isChecked()&&!before.isNull()&&before!=preview->pixmap().toImage();dialog->reject();
        }});
        command(window,"FILTER_CONTRAST_SETUP")->trigger();
        check(chart_preview_changed,"MDI Chart Setup previews actual chart colors when settings change");
        check(mdi_chart->document()->state_generation()==chart_generation&&mdi_chart->document()->can_redo()==chart_redo&&mdi_chart->document()->data.at({0,0}).color==chart_start&&!mdi_chart->document()->modified()&&QSettings().value("Filter/Contrast/Brightness").toInt()==3,"Chart Setup Cancel preserves colors, history, dirty state and settings");
        mdi_chart_host->close();app.processEvents();shared.front()->setFocus();app.processEvents();
        const auto rebound=temp.path()+"/saved-copy.tga";
        first_document->guide.records={{{21,0,first_document->guide.dpi},1,7},{{5,2,72},0,-3}};
        retas::move_guide(first_document->guide,7,3);const auto saved_guide=first_document->guide;
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QFileDialog*>(top)){dialog->selectFile(rebound);QMetaObject::invokeMethod(dialog,"accept",Qt::DirectConnection);}});
        command(window,"FILE_SAVEAS")->trigger();check(paintman::ui_path(first_document->path)==rebound,"Save As rebinds the save destination for the sequence frame");
        check(first_document->guide==saved_guide,"Save As retains runtime Guide records, cached point and interaction markers");
        first_document->transact("revert after save as",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(20,40,60));data.active_plane()->pixels_changed=true;});shared.front()->refresh();
        first_document->grid.spacing={25,2,first_document->grid.dpi};first_document->grid.subdivisions=3;
        const auto grid_origin=first_document->grid.origin;retas::move_grid(first_document->grid,11,-3);
        first_document->commit_grid_move(grid_origin,"grid before revert");const auto retained_grid=first_document->grid;
        const auto guide_origin=first_document->guide.origin;retas::move_guide(first_document->guide,11,-3);
        first_document->commit_guide_move(guide_origin,"guide before revert");const auto retained_guide=first_document->guide;
        first_document->select_region(retas::rectangle_selection({1,2,3,4},{5,-6}),"selection before revert");
        const auto before_revert_prompt=first_document->state_generation();
        QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top))if(auto* yes=box->button(QMessageBox::Yes)){
            first_document->transact("new edit during Revert prompt",[](auto& data){data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(77,88,99));});yes->click();
        }});
        command(window,"FILE_REVERT")->trigger();
        check(first_document->modified()&&first_document->state_generation()==before_revert_prompt+1
              &&first_document->data.active_plane()->raster->pixel(6,6)==retas::Pixel::rgba8(77,88,99)&&first_document->grid==retained_grid&&first_document->guide==retained_guide,
              "Revert rejects its stale confirmation when a callback publishes a newer edit");
        QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top))if(auto* yes=box->button(QMessageBox::Yes))yes->click();});
        const auto depth_before_revert=first_document->history_limit();
        command(window,"FILE_REVERT")->trigger();
        check(!first_document->modified()&&!first_document->can_undo()&&!first_document->can_redo(),"Revert confirms its button and replaces edited pixels and history with the saved document");
        check(first_document->history_limit()==depth_before_revert,"Revert retains configured history depth");
        check(first_document->grid==retained_grid,"Revert retains all runtime Grid fields while discarding both content and Grid history");
        check(first_document->guide==retained_guide,"Revert deep-copies Guide runtime state while discarding its old history");
        check(first_document->region_selection==retas::RegionSelection{},"whole-document Revert clears selection state, bounds and owner point");
        first_document->transact("sequence identity after revert",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(30,40,50));data.active_plane()->pixels_changed=true;});shared.front()->refresh();
        check(sequence->dirty_paths().contains(a2)&&!sequence->dirty_paths().contains(rebound),"Save As then Revert retains the original immutable sequence row identity");
        first_document->undo();shared.front()->refresh();
        first_document->transact("discarded frame edit",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(7,8,9));data.active_plane()->pixels_changed=true;});shared.front()->refresh();
        check(sequence->dirty_paths().contains(a2),"last live sequence view advertises its pending edit");
        int final_close_prompts=0;QTimer discard_prompt;
        QObject::connect(&discard_prompt,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* message=dynamic_cast<QMessageBox*>(top);message&&message->isVisible())if(auto* discard=message->button(QMessageBox::Discard)){++final_close_prompts;discard->click();}});
        discard_prompt.start(10);
        auto* last_host=window.findChild<QMdiArea*>()->activeSubWindow();check(last_host&&last_host->widget()==shared.front(),"remaining sequence view is active before discard close");
        last_host->close();discard_prompt.stop();check(final_close_prompts==1,"final dirty view close prompts exactly once through application and host event filters");QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);app.processEvents();
        check(!sequence->dirty_paths().contains(a2),"discarding the final sequence view clears its stale film dirty marker");
        window.activateWindow();dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"))->reveal_panel("WINDOW_COLORCHART_A");chart_a_grid->setFocus();app.processEvents();
        check(window.active_chart()==chart_a&&command(window,"EDIT_SELECTALL")->isEnabled()&&!command(window,"WINDOW_DETACH")->isEnabled()&&!command(window,"CHART_VIEW_LARGE")->isEnabled(),"a focused resident Chart routes shared edit commands but not MDI-only window/size commands");
        command(window,"EDIT_SELECTALL")->trigger();check(!chart_a_grid->selectedItems().isEmpty(),"resident Chart receives shared Select All routing");
        chart_a->document()->set_color({0,1},retas::Pixel::rgba8(77,88,99));if(chart_a->changed)chart_a->changed();
        check(command(window,"FILE_SAVE_ALL")->isEnabled(),"modified resident Charts participate in Save All and shutdown state");
        command(window,"FILE_CLOSE")->trigger();app.processEvents();check(!chart_a_dock->isVisible()&&window.active_chart()!=chart_a,"closing a resident Chart hides it and removes the hidden editor as command target");
        window.activateWindow();dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"))->reveal_panel("WINDOW_COLORCHART_A");chart_a_grid->setFocus();app.processEvents();
        bool chart_discarded=false;QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* message=dynamic_cast<QMessageBox*>(top))if(auto* discard=message->button(QMessageBox::Discard)){chart_discarded=true;discard->click();}});
        window.close();app.processEvents();check(chart_discarded&&!window.isVisible(),"shutdown prompts for an unsaved resident A-E Chart before closing");
        check(retas::read_file(shortcut_path)==legacy_bytes,"shutdown preserves native shortcut key/modifier bytes across platform mapping");
        QSettings persisted;check(persisted.value("ColorChartPalette/ColorChartPaletteA/ColorChartPath").toString()==chart_a_path&&persisted.value("ColorChartPalette/ColorChartPaletteA/ColorChartPaletteVisivle").toBool(),"shutdown preserves the original resident Chart path/visibility field names");
        std::cout<<checks<<" production UI checks passed.\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
