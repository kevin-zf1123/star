#include "main_window.hpp"
#include "options/fill_options.hpp"
#include "options/raster_stroke_options.hpp"
#include "options/select_rect_options.hpp"
#include "options/geometry_tool_options.hpp"
#include "panels/color_palette.hpp"
#include "panels/reference_panel.hpp"
#include "platform_paths.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QPushButton>
#include <cmath>
#include <QDir>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
QAction* action(paintman::MainWindow& w,const char* id){auto* a=w.findChild<QAction*>(id);check(a,"production command exists");return a;}
void run(paintman::MainWindow& w,const char* id){auto* a=action(w,id);check(a->isEnabled(),"production command is enabled");a->trigger();drain();}
void tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag){a->trigger();drain();return;}throw std::runtime_error("tool missing");}
template<class T>T* provider(paintman::MainWindow& w,const char* name){auto* p=dynamic_cast<T*>(w.findChild<QWidget*>(name));check(p,"provider exists");return p;}
void sampling_and_gates(const QString& path){
    // A real imported-profile accelerator must resolve to the same QAction.
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);
    retas::ShortcutProfile profile;profile.commands.push_back({2507,'K',3});
    retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(profile));
    paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();auto d=c->document;
    auto* fill=provider<paintman::FillOptions>(w,"fill-options");
    auto* stroke=provider<paintman::RasterStrokeOptions>(w,"raster-stroke-options");
    const auto before=retas::encode_cel(d->data);const auto fill_before=fill->settings();
    tool(w,"BRSH");const bool initial=stroke->brush_settings().sampling_on;
    auto* sampling=action(w,"SHORTCUT_TOOLOPTION_TOGGLE_SAMPLINGON");
    check(sampling->isEnabled()&&sampling->shortcut()==QKeySequence("Ctrl+Shift+K"),"imported native profile binds the new public sampling action");
    c->setFocus();drain();QKeyEvent down(QEvent::KeyPress,Qt::Key_K,Qt::ControlModifier|Qt::ShiftModifier);QApplication::sendEvent(c,&down);
    QKeyEvent up(QEvent::KeyRelease,Qt::Key_K,Qt::ControlModifier|Qt::ShiftModifier);QApplication::sendEvent(c,&up);drain();
    check(stroke->brush_settings().sampling_on!=initial&&c->brush_tool_settings.sampling_on!=initial,"keyboard accelerator updates Brush provider and Canvas settings");
    tool(w,"ABRS");const bool air=stroke->airbrush_settings().sampling_on;run(w,"SHORTCUT_TOOLOPTION_TOGGLE_SAMPLINGON");
    check(stroke->airbrush_settings().sampling_on!=air&&stroke->brush_settings().sampling_on!=initial,"Airbrush sampling routes to its own session field");
    for(const auto* tag:{"PNCL","SLRC","ZOOM","HAND","TEXT","LTMV","SLOB"}){
        tool(w,tag);check(!sampling->isEnabled(),"unsupported provider disables Sampling");
        for(const auto* id:{"SHORTCUT_TOOLOPTION_TOGGLE_INON","SHORTCUT_TOOLOPTION_TOGGLE_OUTON","SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON"})check(!action(w,id)->isEnabled(),"unrelated tools do not inherit dormant Pen options");
    }
    check(retas::encode_cel(d->data)==before&&!d->can_undo()&&!d->modified()&&fill->settings()==fill_before,"tool options preserve artwork, history and other providers");
    tool(w,"SLRC");auto* rect=provider<paintman::SelectRectOptions>(w,"select-rect-options");
    auto settings=rect->settings();settings.create_type=0;settings.use_rotate=0;settings.angle_lock=0;settings.hv_rate_lock=0;rect->set_settings(settings);rect->changed();
    check(!rect->findChild<QCheckBox*>("select-rect-angle")->isEnabled(),"rotation checkbox gates its angle control");
    run(w,"SHORTCUT_TOOLOPTION_TOGGLE_ANGLELOCK");check(rect->settings().angle_lock&&c->select_rect_settings.angle_lock,"native public angle command stays enabled while rotation is off");
    check(!rect->findChild<QDoubleSpinBox*>("select-rect-rate-width")->isEnabled(),"inactive aspect values are retained behind disabled controls");
    run(w,"SHORTCUT_TOOLOPTION_TOGGLE_HVRATELOCK");check(rect->findChild<QDoubleSpinBox*>("select-rect-rate-width")->isEnabled(),"aspect command enables the numeric constraints");
    run(w,"SHORTCUT_TOOLOPTION_TOGGLE_STARTCENTER");check(rect->settings().start_center&&c->select_rect_settings.start_center,"center command publishes to the drawing view");
    for(int expected:{1,2,3,0}){run(w,"SHORTCUT_TOOLOPTION_CHANGE_SELECT");check(rect->settings().create_type==expected,"Rect command cycles all four selection modes");}
    QFile::remove(config+"/shortcut.rac");
}
void geometry_options(const QString& path){
    paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();const auto before=retas::encode_cel(c->document->data);
    auto* p=provider<paintman::GeometryToolOptions>(w,"geometry-tool-options");auto* tabs=w.findChild<QTabWidget*>("tool-options-tabs");
    for(const auto& entry:retas::commands)if(entry.id>=2501&&entry.id<=2526)check(action(w,std::string(entry.name).c_str()),"every registered public option resolves to a production action");
    tool(w,"LINE");check(tabs->currentWidget()==p,"LINE selects its own parameter panel");
    for(const auto* id:{"SHORTCUT_TOOLOPTION_TOGGLE_INON","SHORTCUT_TOOLOPTION_TOGGLE_OUTON","SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON","SHORTCUT_TOOLOPTION_TOGGLE_ANGLELOCK"})run(w,id);
    auto line=p->line_settings();check(line.in_on&&line.out_on&&line.magnet_on&&line.angle_lock,"LINE commands mutate the native independent fields");
    run(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");check(p->line_settings().pen_width_px==line.pen_width_px+1&&p->line_settings().pen_width_mm==line.pen_width_mm,"LINE pixel command preserves the inactive metric width");
    p->findChild<QComboBox*>("geometry-units")->setCurrentIndex(1);const auto px=p->line_settings().pen_width_px;run(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");line=p->line_settings();check(std::abs(line.pen_width_mm-.6)<1e-9&&line.pen_width_px==px,"shared unit switch changes only the metric width");
    line.pattern_rect=1;p->set_line_settings(line);check(!p->findChild<QCheckBox*>("geometry-InOn-line")->isEnabled(),"square-pattern dialog gates taper fields");
    run(w,"SHORTCUT_TOOLOPTION_TOGGLE_INON");check(!p->line_settings().in_on&&p->line_settings().in_length_mm==line.in_length_mm,"public option query is independent of the dialog gate");
    const auto saved_line=p->line_settings();tool(w,"SHAP");check(tabs->currentWidget()==p&&!action(w,"SHORTCUT_TOOLOPTION_TOGGLE_INON")->isEnabled(),"SHAP selects its own namespace and rejects taper shortcuts");
    for(const auto* id:{"SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON","SHORTCUT_TOOLOPTION_TOGGLE_ANGLELOCK","SHORTCUT_TOOLOPTION_TOGGLE_HVRATELOCK","SHORTCUT_TOOLOPTION_TOGGLE_STARTCENTER"})run(w,id);
    auto shape=p->shape_settings();check(shape.magnet_on&&shape.angle_lock&&shape.hv_rate_lock&&shape.start_center&&p->line_settings()==saved_line,"Shape commands leave LineTool untouched");
    auto* polygon=p->findChild<QSpinBox*>("geometry-PolygonPoints-shape");check(!polygon->isEnabled()&&polygon->minimum()==3&&polygon->maximum()==32,"polygon numeric limits and shape admission match native UI");
    for(int expected:{1,2,0}){run(w,"SHORTCUT_TOOLOPTION_CHANGE_FORM");check(p->shape_settings().shape_type==expected&&polygon->isEnabled()==(expected==2),"Shape form command cycles the three visible shapes");}
    auto* ratio=p->findChild<QDoubleSpinBox*>("geometry-RateWidth-shape");check(ratio->minimum()==.1&&ratio->maximum()==20&&ratio->decimals()==1,"aspect numeric controls retain native range and precision");
    shape=p->shape_settings();shape.create_line=0;shape.create_fill=0;p->set_shape_settings(shape);
    check(!p->findChild<QPushButton*>("geometry-PenColor-shape")->isEnabled()&&!p->findChild<QDoubleSpinBox*>("geometry-PenWidthMm-shape")->isEnabled()&&!p->findChild<QPushButton*>("geometry-FillColor-shape")->isEnabled(),"outline and fill switches gate their material controls");
    shape.shape_type=3;shape.pen_color=0xabc1123434565678ull;p->set_shape_settings(shape);
    check(p->findChild<QComboBox*>("geometry-ShapeType-shape")->currentIndex()==-1&&!p->findChild<QCheckBox*>("geometry-CreateLine-shape")->isEnabled()&&p->findChild<QDoubleSpinBox*>("geometry-PenWidthMm-shape")->isEnabled(),"hidden type3 is retained with native disabled controls and editable width");
    run(w,"SHORTCUT_TOOLOPTION_TOGGLE_HVRATELOCK");check(!p->shape_settings().hv_rate_lock,"hidden mode preserves independent public command support");
    paintman::GeometryToolOptions restored;check(restored.line_settings()==saved_line&&restored.shape_settings()==p->shape_settings(),"both typed providers and full Color64 values survive restart");
    restored.set_active_tool("CURV");check(restored.line_settings()==saved_line&&restored.option_state(2505)==1,"CURV shares the LineTool provider without a new tool entry");
    auto limit=restored.line_settings();limit.pen_width_mm=10;restored.set_line_settings(limit);restored.set_use_mm(true);const auto no_change=restored.execute_option(2521);check(no_change.handled&&!no_change.applied&&restored.line_settings()==limit,"width clamp is handled without changing the provider");
    for(const auto* tag:{"TEXT","LTMV"}){tool(w,tag);check(tabs->currentWidget()->findChild<QWidget*>(std::string_view(tag)=="TEXT"?"text-operation":"light-move-show-guideline"),"existing tool retains its own parameter page");}
    check(retas::encode_cel(c->document->data)==before&&!c->document->can_undo()&&!c->document->modified(),"parameter commands change preferences without artwork or history");
    bool redirected{};const auto connection=QObject::connect(tabs,&QTabWidget::currentChanged,&w,[&](int){if(!redirected&&tabs->currentWidget()==p){redirected=true;tool(w,"BLUR");}});
    tool(w,"LINE");check(redirected&&c->tool=="BLUR"&&tabs->currentWidget()==w.findChild<QWidget*>("blur-tool-options"),"synchronous page callback keeps the newer tool and its parameter page");QObject::disconnect(connection);
    QPointer<paintman::MainWindow> victim=new paintman::MainWindow;victim->open_file(path);drain();auto* victim_tabs=victim->findChild<QTabWidget*>("tool-options-tabs");auto* victim_page=victim->findChild<QWidget*>("geometry-tool-options");
    QObject::connect(victim_tabs,&QTabWidget::currentChanged,victim,[&](int){if(victim_tabs->currentWidget()==victim_page)delete victim.data();});
    tool(*victim,"LINE");check(!victim,"synchronous parameter page callback may destroy the window safely");
}
void shape_current_color(const QString& path){
    paintman::MainWindow w;w.open_file(path);drain();auto* c=w.active_canvas();
    auto* p=provider<paintman::GeometryToolOptions>(w,"geometry-tool-options");
    auto* palette=provider<paintman::ColorPalette>(w,"color-palette");palette->set_alternate_active(false);
    if(!action(w,"EDIT_USEALPHA")->isChecked())run(w,"EDIT_USEALPHA");
    const auto before=retas::encode_cel(c->document->data);tool(w,"SHAP");
    auto shape=p->shape_settings();shape.shape_type=0;shape.create_line=1;shape.create_fill=0;
    shape.pen_color=0xffff111122223333ull;shape.fill_color=0xffff444455556666ull;p->set_shape_settings(shape);
    const auto packed=[](retas::Pixel color){return std::uint64_t(color.r)|(std::uint64_t(color.g)<<16)|(std::uint64_t(color.b)<<32)|(std::uint64_t(color.a)<<48);};
    const retas::Pixel primary{0x1234,0x4567,0x89ab,0xcdef};
    palette->set_swatch(0,primary);palette->activate_swatch(0);drain();
    check(palette->current_color()==primary&&p->shape_settings().pen_color==packed(primary)&&p->shape_settings().fill_color==shape.fill_color,"palette current color updates only the active Shape outline with full Color64 precision");
    shape=p->shape_settings();shape.create_line=0;shape.create_fill=1;p->set_shape_settings(shape);
    const retas::Pixel picked{0xabcd,0x9876,0x5432,0x1357};c->color_picked(picked);drain();
    check(p->shape_settings().pen_color==shape.pen_color&&p->shape_settings().fill_color==packed(picked),"production Canvas color notification updates only the active Shape fill");
    shape=p->shape_settings();shape.create_line=1;p->set_shape_settings(shape);
    const retas::Pixel both{0x2468,0xace0,0x1357,0x9bdf};palette->set_swatch(0,both);palette->activate_swatch(0);drain();
    check(p->shape_settings()==shape,"both enabled Shape materials retain their independent colors on a primary change");
    p->findChild<QPushButton*>("geometry-PenColor-shape")->click();drain();
    check(p->shape_settings().pen_color==packed(both)&&p->shape_settings().fill_color==shape.fill_color&&palette->current_color()==both,"outline button copies primary without changing fill or current color");
    p->findChild<QPushButton*>("geometry-FillColor-shape")->click();drain();
    check(p->shape_settings().fill_color==packed(both)&&palette->current_color()==both,"fill button copies primary without writing back to the color service");
    shape=p->shape_settings();shape.create_line=0;shape.create_fill=0;p->set_shape_settings(shape);
    palette->set_swatch(0,primary);palette->activate_swatch(0);drain();check(p->shape_settings()==shape,"disabled materials retain both colors on a primary change");
    shape.create_line=1;p->set_shape_settings(shape);tool(w,"LINE");c->color_picked(picked);drain();
    check(p->shape_settings()==shape,"inactive Shape provider retains its colors");tool(w,"SHAP");
    check(p->shape_settings()==shape,"selecting Shape alone preserves stored material colors");
    p->findChild<QPushButton*>("geometry-PenColor-shape")->click();drain();
    check(p->shape_settings().pen_color==packed(picked),"Shape button uses the latest current color received while inactive");
    paintman::GeometryToolOptions restored;check(restored.shape_settings()==p->shape_settings(),"copied material Color64 survives provider restart");
    check(retas::encode_cel(c->document->data)==before&&!c->document->can_undo()&&!c->document->modified(),"color parameter routing leaves artwork and history unchanged");
    QPointer<paintman::MainWindow> victim=new paintman::MainWindow;victim->open_file(path);drain();
    if(!action(*victim,"EDIT_USEALPHA")->isChecked())run(*victim,"EDIT_USEALPHA");
    tool(*victim,"SHAP");auto* victim_provider=provider<paintman::GeometryToolOptions>(*victim,"geometry-tool-options");
    auto victim_shape=victim_provider->shape_settings();victim_shape.create_line=1;victim_shape.create_fill=0;victim_provider->set_shape_settings(victim_shape);
    victim->active_canvas()->color_picked(primary);drain();
    victim_provider->changed=[&]{delete victim.data();};run(*victim,"EDIT_USEALPHA");
    check(!victim,"alpha publication safely returns when the Shape color callback destroys the window");
    for(bool reference:{false,true}){
        victim=new paintman::MainWindow;victim->open_file(path);drain();
        if(!action(*victim,"EDIT_USEALPHA")->isChecked())run(*victim,"EDIT_USEALPHA");
        tool(*victim,"SHAP");victim_provider=provider<paintman::GeometryToolOptions>(*victim,"geometry-tool-options");
        victim_shape=victim_provider->shape_settings();victim_shape.create_line=1;victim_shape.create_fill=0;victim_provider->set_shape_settings(victim_shape);
        auto* victim_canvas=victim->active_canvas();victim_canvas->color_picked(picked);drain();
        if(reference){
            auto* panel=provider<paintman::ReferencePanel>(*victim,"reference-panel");
            retas::Raster sample(1,1,64);sample.set_pixel(0,0,primary);panel->set_reference(sample);panel->set_add_color(true);
            victim_provider->changed=[&]{delete victim.data();};check(panel->pick_pixel(0,0),"reference publishes its sampled color");
        }else{
            auto* palette=provider<paintman::ColorPalette>(*victim,"color-palette");palette->set_alternate_active(false);palette->set_swatch(0,primary);
            auto* grid=palette->findChild<QWidget*>("palette-swatch-grid");check(grid,"palette grid exists");
            QMouseEvent down(QEvent::MouseButtonPress,QPointF(5,5),QPointF(5,5),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(grid,&down);
            victim_provider->changed=[&]{delete victim.data();};
            QMouseEvent up(QEvent::MouseButtonRelease,QPointF(5,5),QPointF(5,5),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(grid,&up);
        }
        check(!victim,"current-color publication safely returns when its Shape callback destroys the window and input widget");
    }
}
void same_value_close(const QString& path){
    paintman::MainWindow w;w.open_file(path);drain();auto* c=w.active_canvas();auto d=c->document;auto& r=*d->data.active_plane()->raster;
    const auto green=retas::Pixel::rgba8(0,180,30);for(int n=0;n<=10;++n){r.set_pixel(10+n,10,green);r.set_pixel(10+n,20,green);r.set_pixel(10,10+n,green);r.set_pixel(20,10+n,green);}
    d->set_region_selection(retas::rectangle_selection({5,5,25,25}));auto* fill=provider<paintman::FillOptions>(w,"fill-options");auto settings=fill->settings();settings.close_fill.include.mode=retas::IncludeFillMode::None;settings.close_fill.only_transparent=0;fill->set_settings(settings);fill->changed();tool(w,"BRSH");
    const auto source=retas::encode_cel(d->data);run(w,"EDIT_CLOSEFILL");const auto once=retas::encode_cel(d->data);
    d->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(1,2,3));});d->undo();check(d->can_redo(),"same-value scenario has a redo branch");
    const auto before=d->state_generation();run(w,"EDIT_CLOSEFILL");check(retas::encode_cel(d->data)==once&&d->state_generation()==before+1&&!d->can_redo(),"accepted same-color close fill records performed history and truncates redo without byte changes");
    d->undo();check(retas::encode_cel(d->data)==once&&d->can_undo(),"same-value undo retains the first performed fill");d->undo();check(retas::encode_cel(d->data)==source,"second undo restores the pre-fill source");
}
void close_fill(const QString& path){
    for(int depth:{32,64})for(auto state:{retas::SelectionLayerState::FullPlane,retas::SelectionLayerState::Rectangle,retas::SelectionLayerState::Mask,retas::SelectionLayerState::VectorIndicated}){
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();auto d=c->document;
        d->data=retas::make_document(64,48,depth);auto& layer=d->data.layers[0];layer.common.x=5;layer.common.y=3;
        auto& raster=*d->data.active_plane()->raster;const auto boundary=retas::Pixel::rgba8(0,180,30);
        for(int x:{10,40})for(int n=0;n<=10;++n){raster.set_pixel(x+n,10,boundary);raster.set_pixel(x+n,20,boundary);raster.set_pixel(x,10+n,boundary);raster.set_pixel(x+10,10+n,boundary);}
        const auto selection_origin=std::array<int,2>{2,1};auto selected=retas::rectangle_selection({3,2,64,48},selection_origin,{70,50});selected.state=state;
        if(state==retas::SelectionLayerState::Mask||state==retas::SelectionLayerState::VectorIndicated){auto mask=std::make_shared<retas::BinaryMask>(70,50);for(int y=2;y<45;++y)for(int x=3;x<35;++x)mask->set(x,y);selected.mask=mask;}
        d->set_region_selection(selected);d->transact("redo seed",[](auto& data){data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(1,2,3));});d->undo();
        const auto source=retas::encode_cel(d->data);const auto generation=d->state_generation();
        auto* fill=provider<paintman::FillOptions>(w,"fill-options");auto settings=fill->settings();settings.close_fill.include.mode=retas::IncludeFillMode::None;settings.close_fill.only_transparent=1;
        // Menu ignores invalid live-gesture-only fields, using slot8 even while Brush is active.
        settings.close_fill.pen_type=-10;settings.close_fill.pen_width_px=-7;fill->set_settings(settings);fill->changed();
        tool(w,"BRSH");c->refresh();run(w,"WINDOW_NEWCELWINDOW");auto* peer=w.active_canvas();
        run(w,"EDIT_CLOSEFILL");check(!QApplication::activeModalWidget(),"menu close fill executes without a parameter dialog");
        const auto& output=*d->data.active_plane()->raster;
        check(output.pixel(15,15)==retas::Pixel{0,0,0,65535}&&output.pixel(10,15)==boundary,"menu fills enclosed pixels and preserves the boundary");
        check((state==retas::SelectionLayerState::Mask||state==retas::SelectionLayerState::VectorIndicated)?output.pixel(45,15).a==0:output.pixel(45,15).a==65535,"mask bits, rather than their bounding box, scope the menu operation");
        check(d->state_generation()==generation+1&&d->can_undo()&&!d->can_redo()&&d->region_selection==selected&&peer->document==d,"one commit preserves selection and updates the shared owner");
        const auto result=retas::encode_cel(d->data);check(retas::encode_cel(retas::decode_cel(result))==result,"filled CEL survives save-format reopen");
        d->undo();check(retas::encode_cel(d->data)==source&&d->can_redo(),"one undo restores exact source pixels");d->redo();check(retas::encode_cel(d->data)==result,"redo restores the menu output");
        d->undo();d->set_region_selection(retas::rectangle_selection({3,2,6,6},selection_origin,{70,50}));c->refresh();tool(w,"BRSH");
        const auto no_change=d->state_generation();run(w,"EDIT_CLOSEFILL");check(d->state_generation()==no_change&&d->can_redo(),"no enclosed component preserves the existing redo branch");
        d->set_region_selection({});c->refresh();tool(w,"BRSH");check(!action(w,"EDIT_CLOSEFILL")->isEnabled(),"cleared selection disables the native menu");
    }
}
void packed_menu(const QString& path){
    for(int depth:{2,16,24}){
        paintman::MainWindow w;w.open_file(path);drain();auto* c=w.active_canvas();auto d=c->document;d->data=retas::make_document(12,12,depth);
        d->set_region_selection(retas::rectangle_selection({2,2,3,3}));auto* fill=provider<paintman::FillOptions>(w,"fill-options");auto settings=fill->settings();settings.close_fill.only_transparent=0;settings.close_fill.include.mode=retas::IncludeFillMode::None;fill->set_settings(settings);fill->changed();tool(w,"BRSH");
        run(w,"EDIT_CLOSEFILL");check(d->can_undo()&&d->data.active_plane()->raster->tiles.size()==1,"native packed no-write menu materializes backing and records history");
        const auto backing=d->data.active_plane()->raster->tiles.begin()->second;const auto generation=d->state_generation();run(w,"EDIT_CLOSEFILL");
        check(d->state_generation()==generation+1&&d->data.active_plane()->raster->tiles.begin()->second==backing,"repeated packed menu records performed history without replacing present backing");
        d->undo();check(d->can_undo(),"packed performed operation has its own undo entry");
        // The native update predicate ignores saved selection and busy markers.
        d->data.layers[0].common.flags[2]=0;d->data.layers[0].common.flags[0]=1;d->data.active_plane()->common.flags[0]=1;tool(w,"BRSH");check(action(w,"EDIT_CLOSEFILL")->isEnabled(),"menu query keeps runtime-enabled separate from saved selected and busy flags");
        d->data.active_plane()->common.flags[1]=0;tool(w,"BRSH");check(!action(w,"EDIT_CLOSEFILL")->isEnabled(),"hidden current plane disables the menu");
    }
}
void vector_menu(const QString& path){
    auto data=retas::decode_cel(retas_test::vector_paint_fixture());auto graph=retas::decode_vector_paint_archive(data.layers[0]);
    data.base.lengths[1].value=32;data.layers[0].common.height=32;
    graph.loops[0].value.region=1;retas::VectorArchiveRegion exterior;exterior.outer.region=1;exterior.holes={0};graph.regions.push_back({1,exterior,{}});graph.border.regions.push_back(1);graph.face_high_water[1]=1;
    data.layers[0].specific=retas::encode_vector_paint_archive(graph);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();auto d=c->document;
    d->set_region_selection(retas::rectangle_selection({7,7,18,18}));c->refresh();tool(w,"BRSH");
    auto* fill=provider<paintman::FillOptions>(w,"fill-options");auto settings=fill->settings();settings.close_fill.include.mode=retas::IncludeFillMode::None;settings.close_fill.only_transparent=0;fill->set_settings(settings);fill->changed();
    const auto source=retas::encode_cel(d->data);run(w,"EDIT_CLOSEFILL");const auto result=retas::encode_cel(d->data);
    check(result!=source&&d->can_undo(),"vector rectangle menu uses the state2 containment worker and publishes persistent Face data");d->undo();check(retas::encode_cel(d->data)==source,"vector menu undo restores geometry and materials");d->redo();check(retas::encode_cel(d->data)==result,"vector menu redo restores exact output");
    d->data.active_plane()->family=0x22100002;c->refresh();tool(w,"BRSH");check(!action(w,"EDIT_CLOSEFILL")->isEnabled(),"native menu rejects the second vector Paint alias");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setOrganizationName("PaintManToolOptionContracts");app.setApplicationName("Ui");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    QString failure;QTimer watchdog;watchdog.setInterval(20);QObject::connect(&watchdog,&QTimer::timeout,[&]{if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){failure=box->text();box->reject();}});watchdog.start();
    try{const auto path=temp.path()+"/input.cel";retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(64,48)));
        sampling_and_gates(path);geometry_options(path);close_fill(path);same_value_close(path);packed_menu(path);vector_menu(temp.path()+"/vector.cel");shape_current_color(path);check(failure.isEmpty(),qPrintable(failure));std::cout<<checks<<" tool option UI checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"after "<<checks<<": "<<e.what()<<"; alert: "<<failure.toStdString()<<'\n';return 1;}}
