#include "main_window.hpp"
#include "options/fill_options.hpp"
#include "panels/color_palette.hpp"
#include "panels/light_table.hpp"
#include "sidebar_workspace.hpp"
#include "platform_paths.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/tga.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QColorDialog>
#include <QContextMenuEvent>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QScopeGuard>
#include <QKeyEvent>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QMessageBox>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool result,const char* text){++checks;if(!result)throw std::runtime_error(text);}
template<class T> T* find(QObject& parent,const char* name){
    auto* result=parent.findChild<T*>(name);check(result,"required control exists");return result;
}
paintman::FillOptions* options(paintman::MainWindow& window){
    for(auto* child:window.findChildren<QWidget*>())if(auto* value=dynamic_cast<paintman::FillOptions*>(child))return value;
    throw std::runtime_error("fill options missing");
}
QAction* command(paintman::MainWindow& window,const char* name){return find<QAction>(window,name);}
QAction* tool(paintman::MainWindow& window,const char* tag){
    for(auto* action:window.findChildren<QAction*>())if(action->data().toString()==tag)return action;
    throw std::runtime_error("tool action missing");
}
void key(paintman::Canvas& canvas,int code,const char* text,Qt::KeyboardModifiers mods=Qt::NoModifier){
    canvas.setFocus();QApplication::processEvents();
    QKeyEvent event(QEvent::KeyPress,code,mods,QString::fromLatin1(text));
    QApplication::sendEvent(&canvas,&event);
}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF document,Qt::KeyboardModifiers mods=Qt::NoModifier){
    const auto point=canvas.document_to_viewport().map(document);
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);
    QApplication::sendEvent(&canvas,&event);
}
void wait_events(int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
void begin_live_spread(paintman::MainWindow& window,paintman::Canvas& view){
    tool(window,"SPFL")->trigger();
    auto& raster=*view.document->data.active_plane()->raster;
    const auto color=retas::Pixel::rgba8(40,80,120);
    raster.set_pixel(200,140,color);raster.set_pixel(210,139,color);raster.set_pixel(210,141,color);
    view.refresh();view.fill_settings.use_mm_for_tools=0;
    view.fill_settings.spread_fill.pen_width_px=1;view.fill_settings.spread_fill.effect_choice=2;
    mouse(view,QEvent::MouseButtonPress,{200,140});mouse(view,QEvent::MouseMove,{210,140});
}
void tool_switch_reentry(const QString& path){
    {
        paintman::MainWindow window;window.show();window.open_file(path);QApplication::processEvents();
        auto* view=window.active_canvas();check(view,"tool switch reentry fixture opens");view->set_view_transform(1,{});
        auto owner=view->document;begin_live_spread(window,*view);
        bool reentered=false;view->pixels_changed=[&](QRect){if(!reentered){reentered=true;tool(window,"DUST")->trigger();}};
        tool(window,"CLFL")->trigger();
        check(reentered&&view->tool=="DUST"&&tool(window,"DUST")->isChecked(),"newer tool selection made during cancellation wins over the suspended outer Close selection");
        check(view->document_handoff_ready()&&!owner->modified()&&!owner->can_undo(),"tool selection reentry leaves cancelled Spread Fill pixels and history clean");
        auto* tabs=find<QTabWidget>(window,"tool-options-tabs");bool switched=false;
        const auto connection=QObject::connect(tabs,&QTabWidget::currentChanged,&window,[&](int index){if(index==1&&!switched){switched=true;tool(window,"LCOL")->trigger();}});
        tool(window,"CLFL")->trigger();QObject::disconnect(connection);
        check(switched&&view->tool=="LCOL"&&tool(window,"LCOL")->isChecked()&&tabs->currentIndex()==2,"selection triggered by options-tab change preserves the newer provider, tool and checked action");
    }
    QPointer<paintman::MainWindow> window=new paintman::MainWindow;window->show();window->open_file(path);QApplication::processEvents();
    auto* view=window->active_canvas();check(view,"tool switch destruction fixture opens");view->set_view_transform(1,{});auto owner=view->document;
    begin_live_spread(*window,*view);
    view->pixels_changed=[&](QRect){if(window)delete window.data();};
    tool(*window,"CLFL")->trigger();
    check(!window&&!owner->modified()&&!owner->can_undo(),"tool switch safely returns after a cancellation notification deletes the whole window");
}
void include_color_preferences(){
    const retas::Pixel selected{1234,2345,3456,4567};
    const auto packed=(qulonglong(selected.a)<<48)|(qulonglong(selected.r)<<32)|(qulonglong(selected.g)<<16)|selected.b;
    const auto sentinel=[](int provider,int slot){return retas::Pixel{std::uint16_t(1234+provider*100+slot),std::uint16_t(2345+provider*200+slot),std::uint16_t(3456+provider*300+slot),std::uint16_t(provider==1?65535:4567+provider*400+slot)};};
    const auto pack=[](retas::Pixel p){return (qulonglong(p.a)<<48)|(qulonglong(p.r)<<32)|(qulonglong(p.g)<<16)|p.b;};
    retas::FillSettings expected;
    {
        paintman::FillOptions fresh;fresh.show();QApplication::processEvents();
        const std::array<retas::Pixel,6> defaults{retas::Pixel::rgba8(0,0,255),retas::Pixel::rgba8(0,255,0),retas::Pixel::rgba8(255,0,0),retas::Pixel::rgba8(255,0,255),retas::Pixel::rgba8(255,255,255),retas::Pixel::rgba8(255,255,255)};
        const auto initial=fresh.settings();
        for(int slot=0;slot<6;++slot)check(initial.bucket_banks[0].include.color(slot)==defaults[slot]&&initial.bucket_banks[1].include.color(slot)==defaults[slot]&&initial.close_fill.include.color(slot)==defaults[slot],"all three new providers default to B/G/R/M/W/W");
        for(int provider=0;provider<3;++provider){
            if(provider<2)find<QComboBox>(fresh,"fill-current-set")->setCurrentIndex(provider);
            else {fresh.set_active_tool("CLFL");find<QComboBox>(fresh,"include-fill-mode")->setCurrentIndex(1);}
            for(int slot=0;slot<6;++slot){
                const auto chosen=sentinel(provider,slot);fresh.set_foreground(chosen);
                auto* swatch=fresh.findChild<QPushButton*>(QString("include-fill-swatch-%1").arg(slot));
                check(swatch&&swatch->isEnabled(),"all six swallow-line swatches can be edited");
                QContextMenuEvent click(QContextMenuEvent::Mouse,{5,5},swatch->mapToGlobal(QPoint(5,5)));
                QApplication::sendEvent(swatch,&click);
                const auto state=fresh.settings();const auto& include=provider==2?state.close_fill.include:state.active_bucket().include;
                check(include.color(slot)==chosen,"each provider registers all six exact RGBA16 foreground colors");
                check(swatch->accessibleDescription()==QString("RGBA16 %1, %2, %3, %4").arg(chosen.r).arg(chosen.g).arg(chosen.b).arg(chosen.a),"swatch exposes exact displayed channel values");
            }
        }
        auto* swatch=fresh.findChild<QPushButton*>("include-fill-swatch-0");
        bool dialog_seen=false;
        QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* d=qobject_cast<QColorDialog*>(w)){dialog_seen=true;d->reject();}});
        swatch->click();check(dialog_seen&&fresh.settings().close_fill.include.color(0)==sentinel(2,0),"canceling the first color dialog preserves its value");
        QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* d=qobject_cast<QColorDialog*>(w))d->accept();});
        swatch->click();check(fresh.settings().close_fill.include.color(0)==sentinel(2,0),"accepting an unchanged picker preserves registered 16-bit precision");
        const auto accepted=QColor::fromRgb(17,71,211,109);
        QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* d=qobject_cast<QColorDialog*>(w)){d->setCurrentColor(accepted);d->accept();}});
        swatch->click();check(fresh.settings().close_fill.include.color(0)==retas::Pixel::rgba8(17,71,211,109),"first color dialog commits the selected RGBA color");
        fresh.set_active_tool("BKT ");find<QComboBox>(fresh,"fill-current-set")->setCurrentIndex(0);
        const auto before_switch=fresh.settings();
        QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* d=qobject_cast<QColorDialog*>(w)){find<QComboBox>(fresh,"fill-current-set")->setCurrentIndex(1);d->setCurrentColor(Qt::yellow);d->accept();}});
        swatch->click();check(fresh.settings().bucket_banks==before_switch.bucket_banks,"switching banks during the picker does not write into either bank");
        QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* d=qobject_cast<QColorDialog*>(w)){fresh.set_active_tool("CLFL");d->setCurrentColor(Qt::yellow);d->accept();}});
        const auto before_tool=fresh.settings();swatch->click();
        check(fresh.settings()==before_tool,"switching tools during the picker discards the obsolete edit");
        expected=fresh.settings();
    }
    {
        paintman::FillOptions reopened;
        check(reopened.settings()==expected,"six colors persist independently across both Bucket banks and Close restart");
        QSettings saved;
        check(saved.value("BucketTool/CustomColor3-0").toULongLong()==pack(sentinel(0,3))&&saved.value("CloseFillTool/CustomColor5-0").toULongLong()==pack(sentinel(2,5)),
              "last three slots retain their legacy packed keys");
        check(!saved.contains("BucketTool/CustomColor0-0")&&saved.contains("PaintManRebuild/IncludeFillColors/Bucket0/0"),
              "first three slots use an extension namespace without inventing original provider keys");
    }
    QSettings().clear();
    {
        QSettings legacy;legacy.setValue("BucketTool/IncludeFill",1);legacy.setValue("BucketTool/IncludeColor3",-7);
        legacy.setValue("BucketTool/CustomColor3",packed);legacy.sync();
        paintman::FillOptions migrated;
        for(const auto& bank:migrated.settings().bucket_banks)
            check(bank.include.primary_colors==retas::fixed_include_colors()&&bank.include.custom_colors[0]==selected&&bank.include.enabled[3]==-7,
                  "legacy nonindexed profiles retain B/G/R, exact custom color and raw switches in both banks");
    }
    QSettings().clear();
}
void bucket_commands(){
    paintman::FillOptions options;options.set_light_references_available(true,true);
    auto settings=options.settings();settings.bucket_banks[0].close_gap_distance_mm=3.7;
    settings.bucket_banks[0].close_gap_distance_px=41;settings.bucket_banks[1].close_gap_distance_px=73;
    options.set_settings(settings);
    for(unsigned id:{2521u,2522u,2523u,2524u}){
        check(options.option_state(id)==paintman::FillOptions::OptionState::Disabled,"Bucket advertises no native size or gap increment command");
        check(!options.execute_option(id).legacy_result&&options.settings()==settings,"unsupported Bucket increments preserve both banks and units");
    }
    for(unsigned id:{2511u,2512u,2518u,2519u,2520u}){
        const auto before=options.settings();check(options.execute_option(id).legacy_result==1,"native Bucket switch executes");
        check(options.settings().bucket_banks[1]==before.bucket_banks[1],"Bucket switch only changes the active bank");
        options.execute_option(id);check(options.settings()==before,"Bucket switch toggles back without changing numeric fields");
    }
    options.execute_option(2501);check(options.settings().current_set==1&&options.settings().bucket_banks==settings.bucket_banks,"native Bucket set command cycles banks without changing either provider");
    options.execute_option(2501);check(options.settings()==settings,"Bucket bank cycle returns to initial profile");
    QSettings().clear();
}
void packed_tool_publication(){
    using namespace retas;
    for(int depth:{1,2,8,16,24}){
        auto data=make_document(32,16);auto& p=*data.active_plane();p.common.depth=depth;
        p.raster=Raster(32,16,depth);p.raster->color_order=depth==24?4:0;
        if(depth==1||depth==8)for(int q=3;q<=8;++q)for(const auto point:{std::pair{3,q},std::pair{8,q},std::pair{q,3},std::pair{q,8}})
            selection_detail::store_raw_pixel(*p.raster,point.first,point.second,depth==1?1:200);
        auto owner=std::make_shared<Document>(std::move(data));paintman::Canvas c(owner);
        c.resize(120,80);c.set_view_transform(1,{});c.tool="CLFL";c.fill_settings.close_fill.pen_type=1;
        c.fill_settings.close_fill.only_transparent=0;c.options.color=Pixel::rgba8(17,40,60);
        const auto before=encode_cel(owner->data);
        mouse(c,QEvent::MouseButtonPress,{3,3});mouse(c,QEvent::MouseButtonRelease,{9,9});
        check(owner->can_undo()&&owner->modified()&&owner->data.active_plane()->raster->tiles.size()==1,"packed Close Fill public gesture publishes pixels or present-zero storage with one history");
        const auto after=encode_cel(owner->data);owner->undo();check(encode_cel(owner->data)==before,"packed Close Fill Undo restores exact source backing");
        owner->redo();check(encode_cel(owner->data)==after&&encode_cel(decode_cel(after))==after,"packed Close Fill Redo and CEL reopen preserve actual byte output");
    }
    for(int depth:{1,2,8,16,24,32,64}){
        auto data=make_document(32,16);auto& p=*data.active_plane();p.common.depth=depth;
        p.raster=Raster(32,16,depth);p.raster->color_order=depth==24?4:depth<24?0:3;
        if(depth==24)p.common.opacity_mode=5;
        const auto black=depth==1?1ull:depth==2?3ull:depth==8?255ull:depth==16?255ull:depth==24?0ull:depth==32?0xff000000ull:0xffff000000000000ull;
        for(const auto point:{std::pair{4,8},std::pair{16,7},std::pair{16,9}})selection_detail::store_raw_pixel(*p.raster,point.first,point.second,black);
        auto owner=std::make_shared<Document>(std::move(data));paintman::Canvas c(owner);c.resize(120,80);c.set_view_transform(1,{});c.tool="SPFL";
        c.fill_settings.use_mm_for_tools=0;c.fill_settings.spread_fill.pen_width_px=1;c.fill_settings.spread_fill.effect_choice=2;c.fill_settings.undo_time_seconds=60;
        const auto before=encode_cel(owner->data);
        mouse(c,QEvent::MouseButtonPress,{4,8});mouse(c,QEvent::MouseMove,{16,8});mouse(c,QEvent::MouseButtonRelease,{16,8});
        check(selection_detail::raw_pixel(*owner->data.active_plane()->raster,16,8)==black,"seven-depth SPFL public gesture reaches its native writer");
        check(c.settle_for_edit()&&owner->can_undo(),"seven-depth SPFL deferred aggregate commits on settlement");
        const auto after=encode_cel(owner->data);owner->undo();check(encode_cel(owner->data)==before,"seven-depth SPFL Undo restores press source");owner->redo();check(encode_cel(owner->data)==after,"seven-depth SPFL Redo restores staged native output");
    }
}
void vector_spread_publication(){
    using namespace retas;
    auto data=decode_cel(retas_test::vector_paint_fixture());auto graph=decode_vector_paint_archive(data.layers[0]);
    for(auto& v:graph.base.vertices){v.value.x/=4;v.value.y/=4;}
    for(auto& m:graph.base.models)for(int i=0;i<4;++i)m.value.scalars[i]=i<2?32:97;
    graph.regions[0].value.outer.archived_bounds={32,32,97,97};graph.regions[0].value.faces.clear();
    graph.loops[0].value.archived_bounds={32,32,97,97};graph.loops[0].value.region=1;
    VectorArchiveRegion exterior;exterior.outer.region=1;exterior.holes={0};exterior.faces={0};graph.regions.push_back({1,exterior,{}});
    graph.border.regions.push_back(1);graph.face_high_water[1]=1;graph.faces[0].value.region=1;
    data.layers[0].specific=encode_vector_paint_archive(graph);auto owner=std::make_shared<Document>(data);
    paintman::Canvas c(owner);c.resize(120,80);c.set_view_transform(1,{});c.tool="SPFL";
    c.fill_settings.use_mm_for_tools=0;c.fill_settings.spread_fill.pen_width_px=16;c.fill_settings.spread_fill.effect_choice=2;c.fill_settings.undo_time_seconds=60;
    QString failure;c.error=[&](const QString& value){failure=value;};const auto before=encode_cel(owner->data);
    mouse(c,QEvent::MouseButtonPress,{1,1});mouse(c,QEvent::MouseMove,{5,5});mouse(c,QEvent::MouseButtonRelease,{5,5});
    if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
    check(!owner->can_undo()&&encode_cel(owner->data)!=before,"vector Spread stages copied press material before its deferred history");
    check(c.settle_for_edit()&&owner->can_undo(),"vector Spread settlement commits a single aggregate");
    const auto after=encode_cel(owner->data);owner->undo();check(encode_cel(owner->data)==before,"vector Spread Undo restores complete source pools");owner->redo();
    check(encode_cel(owner->data)==after,"vector Spread Redo restores canonical output");
    const auto reopened=decode_cel(after);const auto saved_graph=decode_vector_paint_archive(reopened.layers[0]);const auto live_graph=decode_vector_paint_archive(owner->data.layers[0]);
    check(saved_graph.faces.size()==live_graph.faces.size(),"vector Spread reopen retains active material count");
    for(std::size_t i=0;i<saved_graph.faces.size();++i)check(saved_graph.faces[i].value.color==live_graph.faces[i].value.color&&saved_graph.faces[i].value.region==live_graph.faces[i].value.region,"vector Spread reopen retains material and Region ownership");
    check(encode_cel(reopened)==after,"vector Spread canonical save stabilizes after reopen");
    owner->undo();c.refresh();mouse(c,QEvent::MouseButtonPress,{1,1});mouse(c,QEvent::MouseMove,{5,5});key(c,Qt::Key_Escape,"");
    check(encode_cel(owner->data)==before&&c.document_handoff_ready(),"cancelled vector Spread restores private staged graph and leaves no pending timer");
}
void vector_bucket_publication(const QString& path){
    using namespace retas;
    auto fixture=decode_cel(retas_test::vector_paint_fixture());auto graph=decode_vector_paint_archive(fixture.layers[0]);
    fixture.base.lengths[1].value=32;fixture.layers[0].common.height=32;
    graph.loops[0].value.region=1;VectorArchiveRegion exterior;exterior.outer.region=1;exterior.holes={0};
    graph.regions.push_back({1,exterior,{}});graph.border.regions.push_back(1);graph.face_high_water[1]=1;
    fixture.layers[0].specific=encode_vector_paint_archive(graph);write_file_atomic(paintman::native_path(path),encode_cel(fixture));
    QString failure;QTimer modal_watch;modal_watch.setInterval(50);
    QObject::connect(&modal_watch,&QTimer::timeout,[&]{if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){failure=box->text();box->reject();}});modal_watch.start();
    paintman::MainWindow window;window.show();window.open_file(path);QApplication::processEvents();
    if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
    auto* c=window.active_canvas();check(c,"vector Bucket fixture opens through MainWindow");
    c->error=[&](const QString& message){failure=message;};
    tool(window,"BKT ")->trigger();c->set_view_transform(1,{});c->fill_settings.active_bucket().include.mode=IncludeFillMode::None;c->fill_settings.active_bucket().close_gap_on=0;
    const auto source=encode_cel(c->document->data);const auto color=Pixel::rgba8(20,180,60);c->options.color=color;
    mouse(*c,QEvent::MouseButtonPress,{12,12});mouse(*c,QEvent::MouseButtonRelease,{12,12});
    if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
    const auto packed=std::uint64_t(color.r)|(std::uint64_t(color.g)<<16)|(std::uint64_t(color.b)<<32)|(std::uint64_t(color.a)<<48);
    check(c->document->can_undo()&&c->document->modified()&&decode_vector_paint_archive(c->document->data.layers[0]).faces[0].value.color==packed,"vector Bucket public gesture writes Face color and native history");
    const auto after=encode_cel(c->document->data);c->document->undo();check(encode_cel(c->document->data)==source,"vector Bucket Undo restores exact geometry and material");c->document->redo();check(encode_cel(c->document->data)==after,"vector Bucket Redo restores exact publication");
    auto reopened=decode_cel(after);check(reopened.layers[0].specific==c->document->data.layers[0].specific&&reopened.layers[0].planes[0].specific==c->document->data.layers[0].planes[0].specific,"vector Bucket CEL reopen retains native Face and owner chains");
    c->refresh();mouse(*c,QEvent::MouseButtonPress,{12,12});mouse(*c,QEvent::MouseButtonRelease,{12,12});
    c->document->undo();check(c->document->can_undo()&&encode_cel(c->document->data)==after,"same-color vector Bucket adds performed history independently of stored changes");
    c->refresh();tool(window,"CLFL")->trigger();c->fill_settings.close_fill.pen_type=1;c->fill_settings.close_fill.include.mode=IncludeFillMode::None;c->fill_settings.close_fill.only_transparent=0;
    c->options.color=Pixel::rgba8(200,30,40);const auto close_before=encode_cel(c->document->data);
    mouse(*c,QEvent::MouseButtonPress,{7,7});check(encode_cel(c->document->data)==close_before,"vector Close Fill retains an uncommitted range preview");
    mouse(*c,QEvent::MouseButtonRelease,{25,25});if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
    const auto close_after=encode_cel(c->document->data);
    check(close_after!=close_before&&c->document->can_undo()&&c->document_handoff_ready(),"vector Close Fill rectangle commits actual structured output and settles its gesture");
    c->document->undo();check(encode_cel(c->document->data)==close_before,"vector Close Fill Undo restores complete Bucket output");c->document->redo();check(encode_cel(c->document->data)==close_after,"vector Close Fill Redo restores exact range output");
    check(decode_cel(close_after).layers[0].specific==c->document->data.layers[0].specific,"vector Close Fill output survives CEL reopen");
    mouse(*c,QEvent::MouseButtonPress,{7,7});key(*c,Qt::Key_Escape,"");
    check(c->document_handoff_ready()&&encode_cel(c->document->data)==close_after,"cancelled vector Close Fill range publishes no geometry");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("FillOptionsUi");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);
        const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(retas::default_shortcuts()));
        include_color_preferences();
        bucket_commands();
        packed_tool_publication();
        vector_spread_publication();
        vector_bucket_publication(temp.path()+"/vector-bucket.cel");
        const auto green=retas::Pixel::rgba8(20,180,60),red=retas::Pixel::rgba8(220,30,40);
        retas::Raster raster(256,160,32,144);
        for(int c=40;c<=80;++c){raster.set_pixel(c,40,green);raster.set_pixel(c,80,green);raster.set_pixel(40,c,green);raster.set_pixel(80,c,green);}
        raster.set_pixel(40,120,green);raster.set_pixel(60,119,green);raster.set_pixel(60,121,green);
        const auto path=temp.path()+"/fill-a.tga",path_b=temp.path()+"/fill-b.tga";
        retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster,{false,32}));
        retas::write_file_atomic(paintman::native_path(path_b),retas::encode_tga(raster,{false,32}));
        tool_switch_reentry(path);
        {
        paintman::MainWindow window;window.show();window.open_file(path);app.processEvents();
        auto* canvas=window.active_canvas();check(canvas,"real MainWindow opens the test document");
        canvas->set_view_transform(1,{});auto owner=canvas->document;
        check(command(window,"WORKSPACE_HIDE_PANELS")->shortcut()==QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_F12),"default hide-panels binding survives initial setup and profile reload");
        auto* fill=options(window);
        auto* unit=find<QComboBox>(*fill,"fill-tool-units");
        auto* mode=find<QComboBox>(*fill,"include-fill-mode");
        auto* type=find<QComboBox>(*fill,"close-fill-pen-type");
        auto* close_px=find<QSpinBox>(*fill,"close-fill-width-px");
        auto* close_mm=find<QDoubleSpinBox>(*fill,"close-fill-width-mm");
        auto* spread_px=find<QSpinBox>(*fill,"spread-fill-width-px");
        auto* spread_mm=find<QDoubleSpinBox>(*fill,"spread-fill-width-mm");
        const auto bucket_before=fill->settings().bucket_banks;
        const auto bank_before=fill->settings().current_set;
        const auto brush_before=canvas->options;const auto pressure_before=canvas->pressure_enabled;
        tool(window,"CLFL")->trigger();
        check(canvas->tool=="CLFL"&&fill->active_tool()=="CLFL","Close button routes through MainWindow selection");
        check(find<QTabWidget>(window,"tool-options-tabs")->currentWidget()==fill,"Close selects the fill options page");
        check(!find<QWidget>(*fill,"close-fill-controls")->isHidden()&&find<QWidget>(*fill,"spread-fill-controls")->isHidden()
            &&find<QWidget>(*fill,"bucket-fill-controls")->isHidden()&&find<QComboBox>(*fill,"fill-current-set")->isHidden(),"Close presents its own unbanked controls");
        check(mode->count()==2&&mode->findData(2)<0,"Close does not expose Bucket exclusion mode");
        tool(window,"SPFL")->trigger();check(canvas->tool=="SPFL"&&tool(window,"SPFL")->isChecked(),"Spread button routes to its tag");
        key(*canvas,Qt::Key_O,"o");check(canvas->tool=="CLFL"&&tool(window,"CLFL")->isChecked(),"default O selects Close through the real input filter");
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_FORM")->trigger();check(fill->settings().close_fill.pen_type==1,"Close form command changes only its provider");
        command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON")->trigger();
        command(window,"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE")->trigger();
        check(fill->settings().close_fill.pressure_on==1&&fill->settings().close_fill.sync_view_scale==1,"Close pressure/sync have own fields");
        unit->setCurrentIndex(1);const auto px_before=close_px->value();const auto mm_before=close_mm->value();
        command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->trigger();
        check(std::abs(fill->settings().close_fill.pen_width_mm-mm_before-0.1)<1e-9&&fill->settings().close_fill.pen_width_px==px_before,"Close size edits only selected mm channel");
        unit->setCurrentIndex(0);command(window,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE")->trigger();
        check(fill->settings().close_fill.pen_width_px==px_before-1&&!close_mm->isEnabled()&&close_px->isEnabled(),"Close px command and unit enablement agree");
        check(!command(window,"SHORTCUT_TOOLOPTION_CHANGE_SET")->isEnabled()&&!command(window,"SHORTCUT_TOOLOPTION_TOGLLE_FILLSEPARATED")->isEnabled(),"Bucket commands are unavailable in Close");
        find<QCheckBox>(*fill,"close-fill-only-transparent")->setChecked(true);
        check(canvas->fill_settings.close_fill.only_transparent==1,"Close editor reaches Canvas typed state");
        mode->setCurrentIndex(mode->findData(1));
        find<QCheckBox>(*fill,"include-fill-color-0")->setChecked(true);
        check(canvas->fill_settings.close_fill.include.enabled[0]==1,"shared include controls address Close, not Bucket");
        check(fill->settings().bucket_banks==bucket_before&&fill->settings().current_set==bank_before&&canvas->options.radius==brush_before.radius&&canvas->pressure_enabled==pressure_before,"Close commands never mutate Bucket or Brush sentinels");
        auto* palette=dynamic_cast<paintman::ColorPalette*>(window.findChild<QWidget*>("color-palette"));check(palette,"palette exists");
        palette->set_swatch(0,red);palette->activate_swatch(0);
        mouse(*canvas,QEvent::MouseButtonPress,{40,40},Qt::ShiftModifier);
        mouse(*canvas,QEvent::MouseButtonRelease,{81,81},Qt::ShiftModifier);
        check(owner->data.active_plane()->raster->pixel(60,60)==red&&owner->data.active_plane()->raster->pixel(40,60)==green&&owner->can_undo(),"O and editor input reach Close kernel and preserve colored boundary");
        check(fill->settings().close_fill.include.mode==retas::IncludeFillMode::SpecifiedColors,"Shift execution does not overwrite Close provider");
        command(window,"EDIT_UNDO")->trigger();check(!owner->can_undo()&&owner->data.active_plane()->raster->pixel(60,60).a==0,"Close UI operation is one reversible transaction");
        bool unsupported=false;canvas->error=[&](QString){unsupported=true;};
        type->setCurrentIndex(type->findData(2));mouse(*canvas,QEvent::MouseButtonPress,{40,40});mouse(*canvas,QEvent::MouseButtonRelease,{80,80});
        check(!unsupported&&!owner->can_undo()&&!canvas->document_handoff_ready()&&find<QLabel>(*fill,"include-fill-policy-note")->text().contains("Enter"),"Close mode 2 starts a pending point-list gesture with completion guidance");
        key(*canvas,Qt::Key_Escape,"");
        for(const auto point:{QPointF(35,35),QPointF(85,35),QPointF(85,85),QPointF(35,85)}){
            mouse(*canvas,QEvent::MouseButtonPress,point);mouse(*canvas,QEvent::MouseButtonRelease,point);
        }
        key(*canvas,Qt::Key_Return,"",Qt::ShiftModifier);
        check(owner->data.active_plane()->raster->pixel(60,60)==red&&owner->data.active_plane()->raster->pixel(40,60)==green&&owner->can_undo()&&canvas->document_handoff_ready(),"Close polygon selected in the real options page completes through Enter and Shift");
        command(window,"EDIT_UNDO")->trigger();
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_FORM")->trigger();check(fill->settings().close_fill.pen_type==3,"native form cycle retains mode 3");
        mouse(*canvas,QEvent::MouseButtonPress,{35,35});mouse(*canvas,QEvent::MouseMove,{85,35});mouse(*canvas,QEvent::MouseMove,{85,85});mouse(*canvas,QEvent::MouseMove,{35,85});mouse(*canvas,QEvent::MouseButtonRelease,{35,35},Qt::ShiftModifier);
        check(owner->data.active_plane()->raster->pixel(60,60)==red&&owner->can_undo()&&canvas->document_handoff_ready(),"Close lasso selected through form command fills on release");
        command(window,"EDIT_UNDO")->trigger();
        mouse(*canvas,QEvent::MouseButtonPress,{35,35});
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_FORM")->trigger();check(fill->settings().close_fill.pen_type==0,"native form cycle returns to mode 0 and cancels the pending ring");
        check(canvas->document_handoff_ready()&&!owner->can_undo()&&owner->can_redo(),"real provider form switch cancels lasso without losing redo");

        mouse(*canvas,QEvent::MouseButtonPress,{40,40});mouse(*canvas,QEvent::MouseMove,{80,80});
        tool(window,"SPFL")->trigger();
        check(!owner->can_undo()&&!owner->data.active_plane()->raster->pixel(60,60).a,"real tool action cancels the unfinished Close preview");
        key(*canvas,Qt::Key_U,"u");check(canvas->tool=="SPFL"&&fill->active_tool()=="SPFL","default U selects Spread through the real input filter");
        check(!find<QWidget>(*fill,"spread-fill-controls")->isHidden()&&find<QWidget>(*fill,"close-fill-controls")->isHidden()&&mode->isHidden(),"Spread exposes only its provider controls");
        const auto before_noop=fill->settings();
        for(auto id:{2502u,2509u,2513u}){
            check(fill->option_state(id)==paintman::FillOptions::OptionState::Enabled,"native Spread query reports supported state");
            const auto result=fill->execute_option(id);check(result.legacy_result==0&&!result.changed,"Spread query support does not invent execute mutation");
        }
        command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON")->trigger();
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_FORM")->trigger();
        command(window,"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE")->trigger();
        check(fill->settings()==before_noop&&canvas->pressure_enabled==pressure_before,"MainWindow contains Spread no-op commands without Brush fallback");
        for(unsigned id=2501;id<=2526;++id)if(id!=2502&&id!=2509&&id!=2513&&id!=2521&&id!=2522){
            check(fill->option_state(id)==paintman::FillOptions::OptionState::Disabled&&fill->execute_option(id).legacy_result==0,"unrelated public options and the 2510 hole remain unsupported");
        }
        unit->setCurrentIndex(1);spread_mm->setValue(20.0);const auto at_limit=fill->execute_option(2521);
        check(at_limit.legacy_result==1&&!at_limit.changed,"size at limit is handled without a model change");
        command(window,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE")->trigger();
        check(std::abs(fill->settings().spread_fill.pen_width_mm-19.9)<1e-9&&fill->settings().spread_fill.pen_width_px==30,"Spread command changes its current channel only");
        unit->setCurrentIndex(0);spread_px->setValue(1);
        auto* effect=find<QComboBox>(*fill,"spread-fill-effect");effect->setCurrentIndex(effect->findData(1));
        mouse(*canvas,QEvent::MouseButtonPress,{40,120});mouse(*canvas,QEvent::MouseMove,{80,120});mouse(*canvas,QEvent::MouseButtonRelease,{80,120});
        check(!owner->data.active_plane()->raster->pixel(60,120).a&&!owner->can_undo(),"Spread weak editor setting reaches topology rejection");
        effect->setCurrentIndex(effect->findData(2));
        mouse(*canvas,QEvent::MouseButtonPress,{40,120});mouse(*canvas,QEvent::MouseMove,{80,120});
        tool(window,"CLFL")->trigger();wait_events(260);
        check(!owner->can_undo()&&!owner->data.active_plane()->raster->pixel(60,120).a,"tool switch cancels active Spread suffix and leaves no delayed write");
        key(*canvas,Qt::Key_U,"u");const auto before_spread_generation=owner->state_generation();
        mouse(*canvas,QEvent::MouseButtonPress,{40,120});mouse(*canvas,QEvent::MouseMove,{80,120});mouse(*canvas,QEvent::MouseButtonRelease,{80,120});
        check(owner->data.active_plane()->raster->pixel(60,120)==green,"U and Spread controls reach sampled-color kernel rather than foreground brush");
        tool(window,"CLFL")->trigger();wait_events(260);
        check(owner->can_undo()&&owner->state_generation()==before_spread_generation+1,"switch flushes a released Spread aggregate once without a late duplicate");
        command(window,"EDIT_UNDO")->trigger();
        check(fill->settings().bucket_banks==bucket_before&&fill->settings().current_set==bank_before&&canvas->options.radius==brush_before.radius,"Spread commands do not cross-write another provider");
        key(*canvas,Qt::Key_U,"u");
        command(window,"WINDOW_NEWCELWINDOW")->trigger();app.processEvents();auto* sibling=window.active_canvas();
        check(sibling!=canvas&&sibling->fill_settings==canvas->fill_settings,"new shared view inherits provider state");
        spread_px->setValue(9);check(sibling->fill_settings.spread_fill.pen_width_px==9&&canvas->fill_settings.spread_fill.pen_width_px==9,"provider edits fan out to all live views");

        // Ordinary panel activation must retain detached B, even while MDI A
        // remains selected. This is the bounded panel-owner regression.
        window.open_file(path_b);app.processEvents();auto* detached=window.active_canvas();auto detached_owner=detached->document;
        command(window,"WINDOW_DETACH")->trigger();app.processEvents();
        auto* area=window.findChild<QMdiArea*>();check(area&&area->activeSubWindow(),"MDI A remains after detaching B");
        auto* host=dynamic_cast<QMdiSubWindow*>(detached->parentWidget());check(host&&host->property("detached").toBool(),"B is detached");
        QEvent activated(QEvent::WindowActivate);QApplication::sendEvent(host,&activated);
        check(window.active_canvas()==detached,"detached B is the document owner");
        auto* lights=dynamic_cast<paintman::LightTablePanel*>(window.findChild<QWidget*>("light-table-panel"));check(lights,"light table exists");
        const auto model=lights->model();const auto title=window.windowTitle();const auto generation=detached_owner->state_generation();
        auto* sidebar=dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"));check(sidebar,"sidebar exists");
        const auto col=sidebar->panel_column("WINDOW_COLORPALETTE");
        check(sidebar->move_panel_to_group("WINDOW_SUBPALETTE",col,sidebar->column_state(col).groups.front().id),"SubPalette merges into ordinary panel group");
        sidebar->reveal_panel("WINDOW_SUBPALETTE");
        check(window.active_canvas()==detached&&window.windowTitle()==title&&lights->model()==model&&detached_owner->state_generation()==generation,"ordinary panel merge preserves detached document/title/LightTable/history");
        auto* resident=dynamic_cast<paintman::Canvas*>(area->activeSubWindow()->widget());check(resident,"resident Canvas A exists");
        window.activateWindow();resident->setFocus(Qt::MouseFocusReason);app.processEvents();
        mouse(*resident,QEvent::MouseButtonPress,{200,140});mouse(*resident,QEvent::MouseButtonRelease,{200,140});
        check(window.active_canvas()==resident,"actual resident Canvas input can still activate A");

        // Raw profile values survive presentation changes and unrelated edits.
        auto raw=fill->settings();raw.close_fill.pen_type=3;raw.close_fill.include.mode=static_cast<retas::IncludeFillMode>(2);
        raw.spread_fill.effect_choice=99;raw.spread_fill.drag_closed_area=-7;raw.spread_fill.pen_width_px=-13;
        fill->set_settings(raw);tool(window,"CLFL")->trigger();tool(window,"SPFL")->trigger();
        find<QDoubleSpinBox>(*fill,"spread-fill-width-mm")->setValue(4.5);
        QSettings stored;
        check(stored.value("CloseFillTool/PenType").toInt()==3&&stored.value("CloseFillTool/IncludeFill-0").toInt()==2
            &&stored.value("SpreadFillTool/EffectChoice").toInt()==99&&stored.value("SpreadFillTool/DragClosedArea").toInt()==-7
            &&stored.value("SpreadFillTool/PenWidthPx").toInt()==-13,"raw profile values survive provider switching and unrelated width editing");
        check(!owner->modified()&&!detached_owner->modified(),"options and panel changes leave documents clean");
        raw=fill->settings();raw.spread_fill.pen_width_px=std::numeric_limits<std::int32_t>::max();raw.use_mm_for_tools=0;
        fill->set_settings(raw);check(fill->execute_option(2521).changed&&fill->settings().spread_fill.pen_width_px==200,"max int width clamps without overflow");
        raw.spread_fill.pen_width_px=std::numeric_limits<std::int32_t>::min();fill->set_settings(raw);
        check(fill->execute_option(2522).changed&&fill->settings().spread_fill.pen_width_px==1,"min int width clamps without overflow");
        raw.use_mm_for_tools=1;raw.spread_fill.pen_width_mm=std::numeric_limits<double>::quiet_NaN();fill->set_settings(raw);
        const auto invalid_width=fill->execute_option(2521);
        check(invalid_width.legacy_result==0&&!invalid_width.changed&&std::isnan(fill->settings().spread_fill.pen_width_mm),"nonfinite width is rejected without rewriting raw profile state");
        }
        // Each new MainWindow loads its own real shortcut profile. No direct
        // Canvas tag assignment can make these key-route assertions pass.
        auto custom=retas::default_shortcuts();
        for(auto& binding:custom.tools){if(binding.tag==0x434c464c)binding.key='X';if(binding.tag==0x5350464c)binding.key='K';}
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(custom));
        {
            paintman::MainWindow remapped;remapped.show();remapped.open_file(path);app.processEvents();auto* view=remapped.active_canvas();
            tool(remapped,"BRSH")->trigger();key(*view,Qt::Key_O,"o");key(*view,Qt::Key_U,"u");
            check(view->tool=="BRSH","remapped profile disables the old O/U bindings");
            key(*view,Qt::Key_X,"x");check(view->tool=="CLFL","custom Close key reaches MainWindow provider selection");
            key(*view,Qt::Key_K,"k");check(view->tool=="SPFL","custom Spread key reaches MainWindow provider selection");
        }
        for(auto& binding:custom.tools)if(binding.tag==0x5350464c)binding.key=0;
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(custom));
        {
            paintman::MainWindow disabled;disabled.show();disabled.open_file(path);app.processEvents();auto* view=disabled.active_canvas();
            tool(disabled,"BRSH")->trigger();key(*view,Qt::Key_K,"k");key(*view,Qt::Key_U,"u");
            check(view->tool=="BRSH","explicit zero-key Spread profile does not retain a previous or default binding");
            tool(disabled,"SPFL")->trigger();check(view->tool=="SPFL","disabling a shortcut does not remove the tool button");
        }

        std::cout<<checks<<" fill tool production UI checks passed\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
