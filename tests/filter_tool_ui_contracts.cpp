#include "main_window.hpp"
#include "options/filter_tool_options.hpp"
#include "options/line_color_options.hpp"
#include "options/fill_options.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <cmath>
#include <functional>
#include <utility>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T> T* find(QObject& owner,const char* name){auto* result=owner.findChild<T*>(name);check(result,"required UI object exists");return result;}
QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag)return a;throw std::runtime_error("tool action missing");}
void command(paintman::MainWindow& w,const char* name){auto* action=find<QAction>(w,name);check(action->isEnabled(),"typed command is enabled");action->trigger();}
void key(paintman::Canvas& c,int code,const char* text){c.setFocus();drain();QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&c,&e);}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF document){const auto p=c.document_to_viewport().map(document);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
class OnUngrab final : public QObject {
public:
    std::function<void()> once;
    bool eventFilter(QObject*,QEvent* event) override {
        if(event->type()==QEvent::UngrabMouse&&once){auto callback=std::move(once);once={};callback();}
        return false;
    }
};
void low_and_mixed(){
    using namespace retas;
    for(int depth:{8,16,24}){
        auto data=make_document(48,48,depth,100);auto owner=std::make_shared<Document>(data);paintman::Canvas c(owner);c.resize(200,160);c.set_view_transform(1,{});c.tool="BLUR";c.fill_settings.use_mm_for_tools=0;
        auto settings=default_filter_tool_settings(FilterToolKind::Blur);settings.range.pen_type=1;settings.size_px=3;c.set_filter_tool_settings(FilterToolKind::Blur,settings);int errors{};c.error=[&](QString){++errors;};
        mouse(c,QEvent::MouseButtonPress,{4,4});mouse(c,QEvent::MouseButtonRelease,{40,40});check(!errors&&owner->can_undo()&&owner->modified(),"native low-depth Blur visits the sink and records performed history even without pixel changes");
        check(encode_cel(owner->data)==encode_cel(data),"low-depth Blur's no-op worker preserves exact persisted pixels");owner->undo();check(!owner->modified()&&!owner->can_undo(),"performed no-op Blur history is independently undoable");
    }
    for(int depth:{1,2}){
        auto owner=std::make_shared<Document>(make_document(48,48,depth,100));paintman::Canvas c(owner);c.resize(200,160);c.set_view_transform(1,{});c.tool="BLUR";c.blur_tool_settings.range.pen_type=1;int errors{};c.error=[&](QString){++errors;};
        mouse(c,QEvent::MouseButtonPress,{4,4});mouse(c,QEvent::MouseButtonRelease,{40,40});check(errors==1&&!owner->can_undo(),"native Blur query rejects1/2-bit active targets before capture");
    }
    auto data=make_document(48,48,32,100);data.active_plane()->common.flags[2]=1;data.active_plane()->raster->set_pixel(20,20,Pixel::rgba8(20,40,200));auto sibling=*data.active_plane();sibling.common.flags[2]=1;sibling.common.width=96;sibling.common.height=96;sibling.common.resolution=200;sibling.raster=Raster(96,96,32,200);sibling.raster->set_pixel(40,40,Pixel::rgba8(20,40,200));data.layers[0].planes.push_back(sibling);
    auto owner=std::make_shared<Document>(data);paintman::Canvas c(owner);c.resize(200,160);c.set_view_transform(1,{});c.tool="DUST";c.fill_settings.use_mm_for_tools=0;
    auto settings=default_filter_tool_settings(FilterToolKind::Dust);settings.range.pen_type=1;settings.size_px=4;settings.dust_type=0;c.set_filter_tool_settings(FilterToolKind::Dust,settings);
    mouse(c,QEvent::MouseButtonPress,{4,4});mouse(c,QEvent::MouseButtonRelease,{44,44});check(owner->can_undo()&&!owner->data.layers[0].planes[0].raster->pixel(20,20).a&&!owner->data.layers[0].planes[1].raster->pixel(40,40).a,"actual Dust gesture visits explicitly marked mixed-DPI targets together");const auto after=encode_cel(owner->data);check(encode_cel(decode_cel(after))==after,"mixed-DPI filter output survives native Save/reopen");owner->undo();check(encode_cel(owner->data)==encode_cel(data)&&!owner->can_undo(),"one Undo restores both filter targets");owner->redo();check(encode_cel(owner->data)==after,"Redo restores both filter targets");
}
void live_canvas_parameters(){
    for(int depth:{32,64}){
        auto data=retas::make_document(90,90,depth);data.active_plane()->common.flags[2]=1;
        for(int y=39;y<=41;++y)for(int x=39;x<=41;++x)data.active_plane()->raster->set_pixel(x,y,retas::Pixel::rgba8(255,0,0));
        data.active_plane()->raster->set_pixel(75,75,retas::Pixel::rgba8(0,0,255));
        auto owner=std::make_shared<retas::Document>(data);paintman::Canvas c(owner);c.resize(180,180);c.set_view_transform(1,{});c.tool="DUST";
        auto settings=retas::default_filter_tool_settings(retas::FilterToolKind::Dust);settings.range.pen_type=1;settings.size_px=1;settings.dust_type=1;c.set_filter_tool_settings(retas::FilterToolKind::Dust,settings);c.fill_settings.use_mm_for_tools=0;
        mouse(c,QEvent::MouseButtonPress,{20,20});settings.size_px=5;settings.dust_type=0;settings.range.pen_width_px=1;c.set_filter_tool_settings(retas::FilterToolKind::Dust,settings);mouse(c,QEvent::MouseButtonRelease,{60,60});
        check(owner->can_undo()&&owner->data.active_plane()->raster->pixel(40,40).a==0&&owner->data.active_plane()->raster->pixel(75,75).a==65535,"Dust extent uses live operation type and size at release while retaining geometry");
        const auto blur_run=[&](int initial_size,int final_size,int final_width){
            auto doc=std::make_shared<retas::Document>(data);paintman::Canvas canvas(doc);canvas.resize(180,180);canvas.set_view_transform(1,{});canvas.tool="BLUR";canvas.fill_settings.use_mm_for_tools=0;
            auto value=retas::default_filter_tool_settings(retas::FilterToolKind::Blur);value.range.pen_width_px=40;value.size_px=initial_size;canvas.set_filter_tool_settings(retas::FilterToolKind::Blur,value);
            mouse(canvas,QEvent::MouseButtonPress,{40,40});value.size_px=final_size;value.range.pen_width_px=final_width;canvas.set_filter_tool_settings(retas::FilterToolKind::Blur,value);mouse(canvas,QEvent::MouseButtonRelease,{40,40});
            check(doc->can_undo(),"live blur fixture commits");return *doc->data.active_plane()->raster;
        };
        const auto expected=blur_run(10,10,40),old_operation=blur_run(3,3,40),live=blur_run(3,10,1);
        check(!expected.same_pixels(old_operation)&&live.same_pixels(expected),"Blur reads live operation size but keeps the freehand width captured on press");
    }
}
void successful_canvas_gestures(){
    for(int depth:{32,64})for(auto kind:{retas::FilterToolKind::Dust,retas::FilterToolKind::Blur})for(int mode:{0,1}){
        auto data=retas::make_document(90,90,depth);data.active_plane()->common.flags[2]=1;
        data.active_plane()->raster->set_pixel(40,40,retas::Pixel::rgba8(255,0,0));
        data.active_plane()->raster->set_pixel(75,75,retas::Pixel::rgba8(0,0,255));
        auto owner=std::make_shared<retas::Document>(std::move(data));const auto original=*owner->data.active_plane()->raster;
        paintman::Canvas c(owner);c.resize(180,180);c.set_view_transform(1,{});c.tool=kind==retas::FilterToolKind::Dust?"DUST":"BLUR";
        auto settings=retas::default_filter_tool_settings(kind);settings.range.pen_type=mode;settings.range.pen_width_px=40;c.set_filter_tool_settings(kind,settings);c.fill_settings.use_mm_for_tools=0;
        const QPointF start=mode==0?QPointF(40,40):QPointF(20,20),end=mode==0?QPointF(40,40):QPointF(60,60);
        int changes{},errors{};c.changed=[&]{++changes;};c.error=[&](QString){++errors;};
        mouse(c,QEvent::MouseButtonPress,start);mouse(c,QEvent::MouseMove,end);
        check(!owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(original),"successful filter gesture remains transient until release");
        mouse(c,QEvent::MouseButtonRelease,end);const auto result=*owner->data.active_plane()->raster;
        check(errors==0&&owner->can_undo()&&owner->state_generation()==1&&owner->modified()&&c.document_handoff_ready(),"32/64 bit freehand and extent filter gestures commit exactly one transaction");
        check(!result.same_pixels(original)&&changes>0,"filter gesture publishes changed pixels and canvas notification");
        if(kind==retas::FilterToolKind::Dust)check(result.pixel(40,40).a==0,"Dust opaque mode removes isolated component with padding inside work rectangle");
        const int low=mode==0?19:20,high=mode==0?62:60;
        bool outside_unchanged=true;for(int y=0;y<90;++y)for(int x=0;x<90;++x)if(x<low||x>=high||y<low||y>=high)outside_unchanged&=result.pixel(x,y)==original.pixel(x,y);
        check(outside_unchanged,"filter operation leaves all pixels outside geometry bounding rectangle unchanged");
        owner->undo();c.refresh();check(!owner->can_undo()&&owner->can_redo()&&owner->modified()==(kind==retas::FilterToolKind::Dust)&&owner->data.active_plane()->raster->same_pixels(original),"one undo restores entire filter operation");
        if(kind==retas::FilterToolKind::Dust){
            const auto generation=owner->state_generation();mouse(c,QEvent::MouseButtonPress,{10,75});mouse(c,QEvent::MouseButtonRelease,{10,75});
            check(owner->state_generation()==generation+1&&!owner->can_undo()&&owner->can_redo()&&owner->data.active_plane()->raster->same_pixels(original),"Dust no-op over empty region preserves pending redo");
        }
        owner->redo();c.refresh();check(!owner->can_redo()&&owner->data.active_plane()->raster->same_pixels(result),"redo restores exact filter result");
        if(kind==retas::FilterToolKind::Dust){
            const auto generation=owner->state_generation();mouse(c,QEvent::MouseButtonPress,start);mouse(c,QEvent::MouseButtonRelease,end);
            check(owner->state_generation()==generation+1&&owner->data.active_plane()->raster->same_pixels(result),"repeating Dust on cleared component is a no-op without extra history");
            owner->undo();check(!owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(original),"repeated Dust still has only one undo boundary");
        }
    }
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("FilterToolUi");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        low_and_mixed();
        successful_canvas_gestures();
        live_canvas_parameters();
        const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);
        const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
        auto bindings=retas::default_shortcuts();
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
        QSettings saved;saved.setValue("Filter/BlurGauss/BlurGaussValuePX",17);saved.setValue("Filter/Dust/DustSizePx",19);saved.setValue("Filter/Dust/DustType",2);saved.sync();
        retas::Raster raster(120,100,32,144);raster.set_pixel(50,40,retas::Pixel::rgba8(30,70,120));
        const auto path=temp.path()+"/filter-tool.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster,{false,32}));
        {
            paintman::MainWindow w;w.show();w.activateWindow();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"MainWindow opens isolated raster");c->set_view_transform(1,{});auto owner=c->document;owner->data.active_plane()->common.flags[2]=1;
            auto* blur=dynamic_cast<paintman::FilterToolOptions*>(find<QWidget>(w,"blur-tool-options"));
            auto* dust=dynamic_cast<paintman::FilterToolOptions*>(find<QWidget>(w,"dust-tool-options"));check(blur&&dust,"both typed filter providers exist");
            auto* line=dynamic_cast<paintman::LineColorOptions*>(find<QWidget>(w,"line-color-options"));check(line,"line color provider exists");
            paintman::FillOptions* fill{};for(auto* child:w.findChildren<QWidget*>())if(auto* candidate=dynamic_cast<paintman::FillOptions*>(child))fill=candidate;check(fill,"fill provider exists");
            const auto bucket=fill->settings().bucket_banks;const auto old_line=line->settings();const auto radius=c->options.radius;const auto pressure=c->pressure_enabled;
            tool(w,"BRSH")->trigger();
            // All enabled factory N bindings participate, including Polyline and Stamp.
            for(const auto* tag:{"SHAP","PLLN","DUST","BLUR","STMP","SHAP"}){key(*c,Qt::Key_N,"n");check(c->tool==tag&&tool(w,tag)->isChecked(),"N cycles enabled tools in factory registration order");}
            for(const auto* tag:{"BLUR","DUST"}){
                tool(w,tag)->trigger();auto* options=c->tool=="BLUR"?blur:dust;const auto other=c->tool=="BLUR"?dust->settings():blur->settings();
                check(find<QTabWidget>(w,"tool-options-tabs")->currentWidget()==options,"selected filter tool displays its own options page");
                const auto before=options->settings();
                command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");check(options->settings().range.pen_width_px==before.range.pen_width_px+1,"2521 changes active range width");
                command(w,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE");check(options->settings().range.pen_width_px==before.range.pen_width_px,"2522 restores active range width");
                command(w,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");command(w,"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE");command(w,"SHORTCUT_TOOLOPTION_CHANGE_FORM");
                const auto after=options->settings();check(after.range.pen_type==1&&after.range.pressure_on==1&&after.range.sync_view_scale==1,"2502, 2509 and 2513 reach active typed range");
                check(after.size_px==before.size_px&&after.size_mm==before.size_mm&&after.dust_type==before.dust_type,"range commands preserve operation parameters");
                check((c->tool=="BLUR"?dust->settings():blur->settings())==other,"range commands preserve the other filter tool provider");
                check((c->tool=="BLUR"?c->blur_tool_settings:c->dust_tool_settings)==after,"active canvas receives provider changes");
                check(!find<QAction>(w,"SHORTCUT_TOOLOPTION_TOGGLE_CLOSEGAPON")->isEnabled(),"unsupported fill option has no filter-tool fallback");
            }
            tool(w,"BLUR")->trigger();auto* blur_units=find<QComboBox>(*blur,"blur-tool-units");auto* dust_units=find<QComboBox>(*dust,"dust-tool-units");
            blur_units->setCurrentIndex(1);const auto mm=blur->settings().range.pen_width_mm;
            command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
            check(std::abs(blur->settings().range.pen_width_mm-mm-0.1)<1e-9&&blur->settings().range.pen_width_px==30,"metric command changes only metric range channel");
            check(dust_units->currentIndex()==1&&find<QComboBox>(*line,"line-color-units")->currentIndex()==1&&find<QComboBox>(*fill,"fill-tool-units")->currentIndex()==1&&c->fill_settings.use_mm_for_tools==1,"filter tool unit change fans out to all providers and canvas");
            find<QComboBox>(*line,"line-color-units")->setCurrentIndex(0);check(blur_units->currentIndex()==0&&dust_units->currentIndex()==0&&c->fill_settings.use_mm_for_tools==0,"line color unit change reaches both filter tool pages");
            find<QComboBox>(*fill,"fill-tool-units")->setCurrentIndex(1);check(blur_units->currentIndex()==1&&dust_units->currentIndex()==1,"fill unit change reaches both filter tool pages");dust_units->setCurrentIndex(0);
            check(line->settings().pen_type==old_line.pen_type&&line->settings().pen_width_px==old_line.pen_width_px&&line->settings().pen_width_mm==old_line.pen_width_mm&&line->settings().pressure_on==old_line.pressure_on&&line->settings().sync_view_scale==old_line.sync_view_scale&&fill->settings().bucket_banks==bucket&&c->options.radius==radius&&c->pressure_enabled==pressure,"typed filter commands preserve line color, fill and brush parameters");
            saved.sync();check(saved.value("Filter/BlurGauss/BlurGaussValuePX").toInt()==17&&saved.value("Filter/Dust/DustSizePx").toInt()==19&&saved.value("Filter/Dust/DustType").toInt()==2,"active tool options preserve persisted menu-filter parameters");
            for(const auto* tag:{"BLUR","DUST"}){
                tool(w,tag)->trigger();auto* options=c->tool=="BLUR"?blur:dust;const auto prefix=c->tool=="BLUR"?"blur-tool-form":"dust-tool-form";auto* form=find<QComboBox>(*options,prefix);
                for(int mode=0;mode<4;++mode){form->setCurrentIndex(mode);mouse(*c,QEvent::MouseButtonPress,{50,40});check(!c->document_handoff_ready()&&!owner->can_undo()&&!owner->modified(),"filter range starts transient session with no history");key(*c,Qt::Key_Escape,"");mouse(*c,QEvent::MouseButtonRelease,{50,40});check(c->document_handoff_ready()&&!owner->can_undo()&&!owner->modified(),"Esc cancels each filter range without history");}
                form->setCurrentIndex(1);mouse(*c,QEvent::MouseButtonPress,{40,30});mouse(*c,QEvent::MouseMove,{60,50});tool(w,"BRSH")->trigger();mouse(*c,QEvent::MouseButtonRelease,{60,50});check(c->document_handoff_ready()&&!owner->can_undo(),"tool switch cancels filter extent preview");
            }
            tool(w,"BLUR")->trigger();command(w,"WINDOW_NEWCELWINDOW");drain();auto* sibling=w.active_canvas();check(sibling!=c&&sibling->document==owner&&sibling->blur_tool_settings==blur->settings()&&sibling->dust_tool_settings==dust->settings(),"shared view inherits both filter providers");
            find<QComboBox>(*blur,"blur-tool-form")->setCurrentIndex(0);find<QSpinBox>(*blur,"blur-tool-width-px")->setValue(41);
            find<QComboBox>(*dust,"dust-tool-form")->setCurrentIndex(0);find<QSpinBox>(*dust,"dust-tool-width-px")->setValue(43);
            check(c->blur_tool_settings.range.pen_width_px==41&&sibling->blur_tool_settings.range.pen_width_px==41&&c->dust_tool_settings.range.pen_width_px==43&&sibling->dust_tool_settings.range.pen_width_px==43,"provider changes reach every shared view");check(!owner->modified(),"tool options and cancelled gestures keep document clean");
            tool(w,"DUST")->trigger();find<QComboBox>(*dust,"dust-tool-form")->setCurrentIndex(1);sibling->set_view_transform(1,{});
            const auto sibling_before=sibling->display_cache(),first_before=c->display_cache();
            mouse(*sibling,QEvent::MouseButtonPress,{30,20});mouse(*sibling,QEvent::MouseButtonRelease,{70,60});drain();
            check(owner->can_undo()&&owner->data.active_plane()->raster->pixel(50,40).a==0,"shared view executes Dust through production MainWindow route");
            check(c->display_cache()!=first_before&&sibling->display_cache()!=sibling_before&&c->display_cache()==sibling->display_cache(),"committed filter damage refreshes both shared view caches");
            command(w,"EDIT_UNDO");drain();check(!owner->can_undo()&&owner->modified()&&c->display_cache()==first_before&&sibling->display_cache()==sibling_before,"MainWindow undo restores shared views while retaining native raster dirtiness");
            command(w,"EDIT_REDO");drain();check(owner->data.active_plane()->raster->pixel(50,40).a==0&&c->display_cache()==sibling->display_cache(),"MainWindow redo republishes filter result to shared views");command(w,"EDIT_UNDO");
            // Compare the live global-units route to a completed metric reference;
            // the reference shares geometry but does not assume Gaussian pixels.
            tool(w,"BLUR")->trigger();auto live_settings=retas::default_filter_tool_settings(retas::FilterToolKind::Blur);live_settings.range.pen_type=1;live_settings.size_px=2;live_settings.size_mm=1.5;blur->set_settings(live_settings);blur->changed();
            auto reference_doc=std::make_shared<retas::Document>(owner->data);paintman::Canvas reference(reference_doc);reference.resize(180,180);reference.set_view_transform(1,{});reference.tool="BLUR";reference.set_filter_tool_settings(retas::FilterToolKind::Blur,live_settings);reference.fill_settings.use_mm_for_tools=1;
            mouse(reference,QEvent::MouseButtonPress,{30,20});mouse(reference,QEvent::MouseButtonRelease,{70,60});check(reference_doc->can_undo(),"metric reference fixture changes pixels");
            blur_units->setCurrentIndex(0);mouse(*sibling,QEvent::MouseButtonPress,{30,20});dust_units->setCurrentIndex(1);mouse(*sibling,QEvent::MouseButtonRelease,{70,60});
            check(owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(*reference_doc->data.active_plane()->raster),"global units changed through other provider are read live at filter release");command(w,"EDIT_UNDO");dust_units->setCurrentIndex(0);
            for(const auto* tag:{"BLUR","DUST","LCOL"}){
                tool(w,tag)->trigger();auto* active=c->tool=="BLUR"?blur:dust;
                if(c->tool=="LCOL"){auto value=line->settings();value.pen_type=2;line->set_settings(value);line->changed();}
                else{auto value=active->settings();value.range.pen_type=2;active->set_settings(value);active->changed();}
                mouse(*sibling,QEvent::MouseButtonPress,{40,30});mouse(*sibling,QEvent::MouseButtonRelease,{40,30});check(QWidget::mouseGrabber()==sibling,"polygon owns explicit capture before reentrant provider switch");
                OnUngrab hook;bool entered=false;hook.once=[&]{entered=true;if(c->tool=="LCOL"){auto latest=line->settings();latest.pen_type=3;latest.whole_vector=17;line->set_settings(latest);line->changed();}else{auto latest=active->settings();latest.range.pen_type=3;latest.size_px=7;active->set_settings(latest);active->changed();}};sibling->installEventFilter(&hook);
                if(c->tool=="LCOL")find<QComboBox>(*line,"line-color-form")->setCurrentIndex(1);else find<QComboBox>(*active,c->tool=="BLUR"?"blur-tool-form":"dust-tool-form")->setCurrentIndex(1);
                sibling->removeEventFilter(&hook);check(sibling->document_handoff_ready()&&QWidget::mouseGrabber()!=sibling,"mode switch cancels gesture and releases capture");
                if(!entered){
                    // Qt offscreen does not emit UngrabMouse from releaseMouse.
                    // Preserve a positive cancellation assertion without
                    // claiming this native reentry path was exercised.
                    std::cout<<"Native reentry probe unavailable: releaseMouse emitted no UngrabMouse\n";
                    if(c->tool=="LCOL")check(line->settings().pen_type==1&&c->line_color_settings==line->settings()&&sibling->line_color_settings==line->settings(),"LCOL cancelled mode reaches both views");
                    else check(active->settings().range.pen_type==1&&(c->tool=="BLUR"?c->blur_tool_settings:c->dust_tool_settings)==active->settings()&&(c->tool=="BLUR"?sibling->blur_tool_settings:sibling->dust_tool_settings)==active->settings(),"cancelled filter mode reaches both views");
                }else if(c->tool=="LCOL")check(line->settings().pen_type==3&&line->settings().whole_vector==17&&c->line_color_settings==line->settings()&&sibling->line_color_settings==line->settings(),"LCOL outer setter and fanout preserve nested latest mode and derived settings");
                else check(active->settings().range.pen_type==3&&active->settings().size_px==7&&(c->tool=="BLUR"?c->blur_tool_settings:c->dust_tool_settings)==active->settings()&&(c->tool=="BLUR"?sibling->blur_tool_settings:sibling->dust_tool_settings)==active->settings(),"filter outer setter and fanout preserve nested latest provider on both views");
                check(owner->modified(),"provider reentry preserves the native raster dirty latch");
            }
            for(const auto* tag:{"BLUR","DUST","LCOL"}){
                tool(w,tag)->trigger();
                if(c->tool=="LCOL"){
                    auto value=line->settings();value.pen_width_mm=std::numeric_limits<double>::quiet_NaN();value.pen_type=1;line->set_settings(value);
                    find<QComboBox>(*line,"line-color-form")->setCurrentIndex(0);find<QSpinBox>(*line,"line-color-width-px")->setValue(67);
                    check(c->line_color_settings.pen_type==0&&sibling->line_color_settings.pen_type==0&&c->line_color_settings.pen_width_px==67&&sibling->line_color_settings.pen_width_px==67&&std::isnan(c->line_color_settings.pen_width_mm)&&std::isnan(sibling->line_color_settings.pen_width_mm),"LCOL inactive NaN millimeter channel does not truncate settings fanout");
                }else{
                    auto* provider=c->tool=="BLUR"?blur:dust;auto value=provider->settings();value.range.pen_width_mm=std::numeric_limits<double>::quiet_NaN();value.range.pen_type=1;provider->set_settings(value);
                    find<QComboBox>(*provider,c->tool=="BLUR"?"blur-tool-form":"dust-tool-form")->setCurrentIndex(0);find<QSpinBox>(*provider,c->tool=="BLUR"?"blur-tool-width-px":"dust-tool-width-px")->setValue(69);
                    const auto first=c->tool=="BLUR"?c->blur_tool_settings:c->dust_tool_settings,second=c->tool=="BLUR"?sibling->blur_tool_settings:sibling->dust_tool_settings;
                    check(first.range.pen_type==0&&second.range.pen_type==0&&first.range.pen_width_px==69&&second.range.pen_width_px==69&&std::isnan(first.range.pen_width_mm)&&std::isnan(second.range.pen_width_mm),"filter inactive NaN millimeter channel does not truncate settings fanout");
                }
                check(c->fill_settings.use_mm_for_tools==0&&sibling->fill_settings.use_mm_for_tools==0,"NaN fanout fixture retains active pixel units");
            }
        }
        for(auto& binding:bindings.tools)if(binding.tag==0x424c5552)binding.key='K';
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
        {
            paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();tool(w,"BRSH")->trigger();key(*c,Qt::Key_K,"k");check(c->tool=="BLUR","custom BLUR shortcut reaches production route");
            tool(w,"SHAP")->trigger();for(const auto* tag:{"PLLN","DUST","STMP","SHAP"}){key(*c,Qt::Key_N,"n");check(c->tool==tag,"N cycles all remaining tools after BLUR remap");}
        }
        for(auto& binding:bindings.tools)if(binding.tag==0x424c5552||binding.tag==0x44555354)binding.key=0;
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
        {
            paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();tool(w,"BRSH")->trigger();key(*c,Qt::Key_K,"k");check(c->tool=="BRSH","disabled shortcut removes prior BLUR key");key(*c,Qt::Key_N,"n");check(c->tool=="SHAP","N begins with enabled SHAP binding");for(const auto* tag:{"PLLN","STMP","SHAP"}){key(*c,Qt::Key_N,"n");check(c->tool==tag,"disabled filter bindings stay outside complete remaining cycle");}
            for(const auto* tag:{"DUST","BLUR"}){tool(w,tag)->trigger();check(c->tool==tag,"disabled shortcut leaves tool action usable");}
        }
        std::cout<<checks<<" filter-tool production UI checks passed\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
