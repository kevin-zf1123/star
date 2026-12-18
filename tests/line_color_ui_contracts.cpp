#include "main_window.hpp"
#include "options/line_color_options.hpp"
#include "options/fill_options.hpp"
#include "panels/color_palette.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QPointingDevice>
#include <QPointer>
#include <limits>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T> T* find(QObject& owner,const char* name){auto* result=owner.findChild<T*>(name);check(result,"required UI object exists");return result;}
QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag)return a;throw std::runtime_error("tool action missing");}
QAction* command(paintman::MainWindow& w,const char* name){return find<QAction>(w,name);}
void key(paintman::Canvas& c,int code,const char* text){c.setFocus();drain();QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&c,&e);}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF document){const auto p=c.document_to_viewport().map(document);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
void stroke(paintman::Canvas& c,QPointF from={30,40},QPointF to={70,40}){mouse(c,QEvent::MouseButtonPress,from);mouse(c,QEvent::MouseMove,to);mouse(c,QEvent::MouseButtonRelease,to);}
void direct_canvas_checks(){
    const retas::Pixel original{1111,2222,3333,23456},replacement{4567,5678,6789,7890};
    const auto fixture=[&]{auto d=retas::make_document(120,100,64);auto& r=*d.active_plane()->raster;for(int y=0;y<r.height;++y)for(int x=0;x<r.width;++x)r.set_pixel(x,y,original);return std::make_shared<retas::Document>(std::move(d));};
    const auto setup=[&](paintman::Canvas& c){c.resize(240,200);c.set_view_transform(1,{});c.tool="LCOL";c.options.color=replacement;c.line_color_settings.pen_width_px=20;};
    const auto count=[&](const retas::Document& d){int n=0;const auto& r=*d.data.active_plane()->raster;for(int y=0;y<r.height;++y)for(int x=0;x<r.width;++x)if(r.pixel(x,y).r==replacement.r)++n;return n;};
    QPointingDevice pen("line-color contract pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
    const auto tap=[&](paintman::Canvas& c,double pressure){const auto p=c.document_to_viewport().map(QPointF(60,50));for(auto type:{QEvent::TabletPress,QEvent::TabletRelease}){QTabletEvent e(type,&pen,p,p,pressure,0,0,0,0,0,Qt::NoModifier,Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QApplication::sendEvent(&c,&e);}};
    auto pressure_doc=fixture();paintman::Canvas pressure(pressure_doc);setup(pressure);pressure.line_color_settings.pressure_on=1;
    tap(pressure,0.25);const auto small=count(*pressure_doc);pressure_doc->undo();tap(pressure,1.0);const auto large=count(*pressure_doc);
    check(small>0&&large>small,"tablet pressure changes actual line-color footprint");pressure_doc->undo();pressure.line_color_settings.pressure_on=0;tap(pressure,0.25);check(count(*pressure_doc)==large,"disabled pressure keeps full line-color footprint");
    pressure_doc->undo();pressure.set_view_transform(2,{});pressure.line_color_settings.sync_view_scale=1;tap(pressure,1.0);check(count(*pressure_doc)>small&&count(*pressure_doc)<large,"sync-to-view at 2x reduces actual document footprint");
    pressure_doc->undo();pressure.line_color_settings.sync_view_scale=0;tap(pressure,1.0);check(count(*pressure_doc)==large,"without sync zoom does not change document footprint");
    auto extent_doc=fixture();paintman::Canvas extent(extent_doc);setup(extent);extent.line_color_settings.pen_type=1;
    // Rectangle selection ignores the brush width channels entirely.
    extent.line_color_settings.pen_width_px=0;extent.line_color_settings.pen_width_mm=std::numeric_limits<double>::quiet_NaN();
    mouse(extent,QEvent::MouseButtonPress,{30.8,30.2});mouse(extent,QEvent::MouseMove,{110,90});
    check(!extent_doc->can_undo()&&count(*extent_doc)==0,"extent movement only previews without changing document pixels");
    mouse(extent,QEvent::MouseButtonRelease,{70.1,70.9});
    check(count(*extent_doc)==1600&&extent_doc->data.active_plane()->raster->pixel(30,69).r==replacement.r&&extent_doc->data.active_plane()->raster->pixel(70,30)==original,
          "LCOL extent is a filled truncated half-open rectangle, with no obsolete preview trail");
    extent_doc->undo();stroke(extent,{70.1,70.9},{30.8,30.2});check(count(*extent_doc)==1600,"reverse extent drag produces the same rectangle");
    extent_doc->undo();stroke(extent,{30.8,30.2},{30.8,30.2});check(count(*extent_doc)==1,"RCRect Pt2Rect expands coincident coordinates to one pixel");
    extent_doc->undo();stroke(extent,{-10,-5},{10,5});check(count(*extent_doc)==50,"extent clips off-canvas coordinates before mask writes");
    auto offset_doc=fixture();offset_doc->data.layers[0].common.x=12;offset_doc->data.layers[0].common.y=5;offset_doc->data.active_plane()->common.x=8;offset_doc->data.active_plane()->common.y=7;
    paintman::Canvas offset(offset_doc);setup(offset);QRect damage;offset.pixels_changed=[&](QRect r){damage=r;};stroke(offset,{60,52},{60,52});
    check(offset_doc->data.active_plane()->raster->pixel(48,47)==retas::Pixel{replacement.r,replacement.g,replacement.b,original.a},"64-bit owner-offset target preserves source alpha and exact foreground RGB precision");
    check(offset_doc->data.active_plane()->raster->pixel(60,52)==original&&damage.contains(QPoint(60,52))&&!damage.contains(QPoint(48,47)),"owner origin routes raster pixels and document damage independently of stored plane offsets");
    auto invalid_doc=fixture();paintman::Canvas invalid(invalid_doc);setup(invalid);int rejected{};invalid.error=[&](QString){++rejected;};invalid.line_color_settings.pen_width_px=0;stroke(invalid);
    check(rejected==1&&!invalid_doc->can_undo()&&invalid.document_handoff_ready(),"invalid active pixel width rejects before creating history");
    invalid.fill_settings.use_mm_for_tools=1;invalid.line_color_settings.pen_width_mm=std::numeric_limits<double>::quiet_NaN();stroke(invalid);
    check(rejected==2&&!invalid_doc->can_undo()&&invalid.document_handoff_ready(),"nonfinite active millimeter width rejects before creating history");
    auto reentrant_doc=fixture();paintman::Canvas reentrant(reentrant_doc);setup(reentrant);int notified{},reported{};reentrant.changed=[&]{++notified;};reentrant.error=[&](QString){++reported;};
    reentrant.pixels_changed=[&](QRect){reentrant.pixels_changed={};mouse(reentrant,QEvent::MouseButtonPress,{90,70});throw std::runtime_error("line-color notification failure");};
    stroke(reentrant,{30,30},{30,30});
    check(reentrant_doc->can_undo()&&!reentrant.document_handoff_ready()&&notified==0&&reported==1,"throwing callback may start a new session without old completion cancelling it");
    mouse(reentrant,QEvent::MouseButtonRelease,{90,70});check(reentrant.document_handoff_ready()&&notified==1&&reentrant_doc->state_generation()==2,"reentrant line-color gesture commits independently");
    reentrant_doc->undo();check(reentrant_doc->data.active_plane()->raster->pixel(90,70)==original&&reentrant_doc->data.active_plane()->raster->pixel(30,30).r==replacement.r,"reentrant gestures keep separate undo boundaries");
    auto dying_doc=fixture();auto* dying=new paintman::Canvas(dying_doc);setup(*dying);QPointer<paintman::Canvas> alive(dying);dying->pixels_changed=[dying](QRect){delete dying;throw std::runtime_error("deleted line-color callback");};stroke(*dying,{30,30},{30,30});
    check(!alive&&dying_doc->can_undo()&&dying_doc->data.active_plane()->raster->pixel(30,30).r==replacement.r,"callback deletion preserves committed pixels without stale completion access");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("LineColorUi");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        direct_canvas_checks();
        const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);
        const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(retas::default_shortcuts()));
        const auto source=retas::Pixel::rgba8(20,80,140,119),red=retas::Pixel::rgba8(230,25,40,33),green=retas::Pixel::rgba8(30,210,70,51);
        retas::Raster raster(160,100,32,144);for(int x=20;x<100;++x)raster.set_pixel(x,40,source);
        const auto path=temp.path()+"/line.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster,{false,32}));
        {
            paintman::MainWindow w;w.show();w.activateWindow();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"MainWindow opens isolated raster fixture");c->set_view_transform(1,{});auto owner=c->document;
            auto* line=dynamic_cast<paintman::LineColorOptions*>(find<QWidget>(w,"line-color-options"));check(line,"typed line-color provider exists");
            paintman::FillOptions* fill{};for(auto* child:w.findChildren<QWidget*>())if(auto* candidate=dynamic_cast<paintman::FillOptions*>(child))fill=candidate;check(fill,"fill provider exists");
            auto* palette=dynamic_cast<paintman::ColorPalette*>(find<QWidget>(w,"color-palette"));check(palette,"palette provider exists");
            const auto bucket=fill->settings().bucket_banks;const auto radius=c->options.radius;const auto brush_pressure=c->pressure_enabled;
            tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");check(c->tool=="JINT","default J first selects the earlier registered JointLine tool");key(*c,Qt::Key_J,"j");check(c->tool=="LVOL","default J cycles from JointLine to LineVolume");key(*c,Qt::Key_J,"j");check(c->tool=="LCOL"&&tool(w,"LCOL")->isChecked(),"default J cycles to LCOL through MainWindow input routing");
            check(find<QTabWidget>(w,"tool-options-tabs")->currentWidget()==line,"LCOL selects its own options page");
            command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->trigger();check(c->line_color_settings.pen_width_px==31,"width command reaches line-color provider");
            command(w,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON")->trigger();command(w,"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE")->trigger();
            check(c->line_color_settings.pressure_on==1&&c->line_color_settings.sync_view_scale==1,"pressure and sync commands reach line-color provider");
            auto* units=find<QComboBox>(*line,"line-color-units");units->setCurrentIndex(1);const auto mm=line->settings().pen_width_mm;
            command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->trigger();check(std::abs(line->settings().pen_width_mm-mm-0.1)<1e-9&&line->settings().pen_width_px==31&&c->fill_settings.use_mm_for_tools==1,"line-color metric width uses global units and preserves pixel width");
            find<QComboBox>(*fill,"fill-tool-units")->setCurrentIndex(0);check(units->currentIndex()==0&&c->fill_settings.use_mm_for_tools==0,"fill unit changes synchronize the line-color page");
            check(fill->settings().bucket_banks==bucket&&c->options.radius==radius&&c->pressure_enabled==brush_pressure,"line-color commands do not modify Bucket or Brush state");
            find<QSpinBox>(*line,"line-color-width-px")->setValue(8);find<QCheckBox>(*line,"line-color-pressure")->setChecked(false);find<QCheckBox>(*line,"line-color-sync")->setChecked(false);
            palette->set_swatch(0,red);palette->activate_swatch(0);const auto generation=owner->state_generation();
            mouse(*c,QEvent::MouseButtonPress,{30,40});mouse(*c,QEvent::MouseMove,{70,40});
            check(owner->state_generation()==generation&&!owner->can_undo()&&!owner->modified()&&owner->data.active_plane()->raster->pixel(50,40)==source,"line-color down and move leave pixels and history untouched");
            palette->set_swatch(1,green);palette->activate_swatch(1);mouse(*c,QEvent::MouseButtonRelease,{70,40});
            const auto recolored=retas::Pixel{green.r,green.g,green.b,source.a};
            check(owner->data.active_plane()->raster->pixel(50,40)==recolored&&owner->data.active_plane()->raster->pixel(95,40)==source&&owner->data.active_plane()->raster->pixel(50,45).a==0,"release uses latest palette RGB, preserves alpha and limits scope");
            check(owner->can_undo()&&owner->modified()&&owner->state_generation()==generation+1,"line-color release publishes one transaction");
            command(w,"EDIT_UNDO")->trigger();check(!owner->can_undo()&&!owner->modified()&&owner->data.active_plane()->raster->pixel(50,40)==source,"one undo restores the complete line-color gesture");
            command(w,"EDIT_REDO")->trigger();check(owner->data.active_plane()->raster->pixel(50,40)==recolored,"redo restores the same recolor");command(w,"EDIT_UNDO")->trigger();
            mouse(*c,QEvent::MouseButtonPress,{30,40});mouse(*c,QEvent::MouseMove,{70,40});key(*c,Qt::Key_Escape,"");mouse(*c,QEvent::MouseButtonRelease,{70,40});
            check(!owner->can_undo()&&owner->data.active_plane()->raster->pixel(50,40)==source&&c->document_handoff_ready(),"Esc cancels preview without adding history");
            mouse(*c,QEvent::MouseButtonPress,{30,40});tool(w,"BRSH")->trigger();mouse(*c,QEvent::MouseButtonRelease,{70,40});check(!owner->can_undo()&&c->document_handoff_ready(),"tool action cancels unfinished line-color gesture");tool(w,"LCOL")->trigger();
            stroke(*c,{30,80},{70,80});check(owner->can_undo()&&owner->modified(),"transparent pixels inside allocated backing still record native execution");owner->undo();c->refresh();
            palette->set_swatch(2,source);palette->activate_swatch(2);stroke(*c);check(owner->can_undo(),"same RGB inside allocated backing still records native execution");owner->undo();c->refresh();palette->activate_swatch(1);
            int errors{};c->error=[&](QString){++errors;};
            auto* mode=find<QComboBox>(*line,"line-color-form");for(int i=2;i<=3;++i){mode->setCurrentIndex(i);mouse(*c,QEvent::MouseButtonPress,{30,40});key(*c,Qt::Key_Escape,"");check(!owner->can_undo()&&c->document_handoff_ready(),"polygon and lasso modes are selectable and cancel their initial point");}
            mode->setCurrentIndex(2);mouse(*c,QEvent::MouseButtonPress,{30,40});mouse(*c,QEvent::MouseButtonRelease,{30,40});mode->setCurrentIndex(1);
            check(c->document_handoff_ready()&&!owner->can_undo(),"changing form through the provider cancels the pending point list");
            mode->setCurrentIndex(1);stroke(*c,{30,35},{70,45});
            check(owner->data.active_plane()->raster->pixel(50,40)==recolored&&owner->data.active_plane()->raster->pixel(70,40)==source,"MainWindow extent mode reaches filled rectangle selection");
            command(w,"EDIT_UNDO")->trigger();mode->setCurrentIndex(0);
            mouse(*c,QEvent::MouseButtonPress,{30,40});owner->transact("external",[](retas::DocumentData& d){d.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(2,3,4));});const auto changed_generation=owner->state_generation();mouse(*c,QEvent::MouseButtonRelease,{70,40});
            check(owner->state_generation()==changed_generation&&owner->data.active_plane()->raster->pixel(50,40)==source&&c->document_handoff_ready(),"generation change cancels stale line-color release and preserves external edit");owner->undo();c->refresh();
            mouse(*c,QEvent::MouseButtonPress,{30,40});c->set_selection(retas::Rect{20,30,40,20});mouse(*c,QEvent::MouseButtonRelease,{70,40});check(!owner->can_undo()&&c->document_handoff_ready(),"selection change cancels pending line-color gesture");c->set_selection({});
            mouse(*c,QEvent::MouseButtonPress,{30,40});c->set_view_transform(2,{3,4});mouse(*c,QEvent::MouseButtonRelease,{70,40});check(!owner->can_undo()&&c->document_handoff_ready(),"view transform change cancels pending line-color gesture");c->set_view_transform(1,{});
            c->set_selection(retas::Rect{40,30,10,20});stroke(*c);check(owner->data.active_plane()->raster->pixel(45,40)==recolored&&owner->data.active_plane()->raster->pixel(60,40)==source,"stable selection clips line-color gesture in document coordinates");owner->undo();c->set_selection({});c->refresh();
            command(w,"WINDOW_NEWCELWINDOW")->trigger();drain();auto* sibling=w.active_canvas();check(sibling!=c&&sibling->document==owner&&sibling->line_color_settings.pen_width_px==8,"shared view inherits line-color provider");
            find<QSpinBox>(*line,"line-color-width-px")->setValue(11);check(c->line_color_settings.pen_width_px==11&&sibling->line_color_settings.pen_width_px==11,"line-color settings fan out to both live views");
            auto raw=line->settings();raw.pen_type=3;raw.pen_width_px=-13;raw.pressure_on=-7;raw.sync_view_scale=5;raw.whole_vector=-9;line->set_settings(raw);find<QDoubleSpinBox>(*line,"line-color-width-mm")->setValue(4.5);
            tool(w,"BRSH")->trigger();tool(w,"LCOL")->trigger();
            check(!owner->modified(),"options and view changes do not dirty the document");
        }
        {
            paintman::LineColorOptions restarted;const auto raw=restarted.settings();check(raw.pen_type==3&&raw.pen_width_px==-13&&raw.pressure_on==-7&&raw.sync_view_scale==5&&raw.whole_vector==-9&&raw.pen_width_mm==4.5,"restart preserves raw original provider fields after unrelated width editing");
        }
        auto bindings=retas::default_shortcuts();for(auto& b:bindings.tools)if(b.tag==0x4c434f4c)b.key='K';
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
        {
            paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");check(c->tool=="JINT","custom LCOL shortcut removes only its own default J binding");key(*c,Qt::Key_K,"k");check(c->tool=="LCOL","custom LCOL key reaches real MainWindow route");
        }
        for(auto& b:bindings.tools)if(b.tag==0x4c434f4c)b.key=0;
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
        {
            paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");key(*c,Qt::Key_K,"k");check(c->tool=="JINT","disabled LCOL shortcut preserves the other J tool and does not retain its prior key");tool(w,"LCOL")->trigger();check(c->tool=="LCOL","disabled key leaves LCOL action available");
        }
        std::cout<<checks<<" line-color production UI checks passed\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
