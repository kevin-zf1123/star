#include "main_window.hpp"
#include "options/spuit_options.hpp"
#include "options/fill_options.hpp"
#include "panels/color_palette.hpp"
#include <QPainter>
#include <QColorDialog>
#include <QTimer>
#include <QPushButton>
#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
struct StyleObserver : QObject {int changes{};bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::StyleChange)++changes;return false;}};
void check(bool v,const char* message){++checks;if(!v)throw std::runtime_error(message);}
template<class T>T* find(QObject& parent,const char* name){auto* p=parent.findChild<T*>(name);check(p,"required UI object exists");return p;}
QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag)return a;throw std::runtime_error("required tool missing");}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF doc,Qt::KeyboardModifiers mods=Qt::NoModifier){const auto p=c.document_to_viewport().map(doc);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&c,&e);}
void click(paintman::Canvas& c,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(c,QEvent::MouseButtonPress,p,mods);mouse(c,QEvent::MouseButtonRelease,p,mods);}
void key(paintman::Canvas& c,int code,QString text={}){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,text);QApplication::sendEvent(&c,&e);}
void vector_aa_routing(){
    using namespace retas;auto data=decode_cel(retas_test::vector_line_fixture(32,0x22100000,0x21120001));auto graph=decode_vector_line_archive(data.layers[0]);
    auto line=graph.lines[0];line.index=1;line.value.color=0x0000ffffffffffffull;line.value.members[0].model=1;graph.lines.push_back(line);
    auto model=graph.models[0];model.index=1;model.value.line=1;model.value.subcurves={1};graph.models.push_back(model);auto sub=graph.subcurves[0];sub.index=1;sub.value.model=1;graph.subcurves.push_back(sub);graph.vertices[0].value.subcurves.push_back(1);graph.vertices[1].value.subcurves.push_back(1);graph.high_water[2]=graph.high_water[3]=graph.high_water[5]=1;
    data.layers[0].specific=encode_vector_line_archive(graph);Writer ids;ids.i32(2);ids.i32(0);ids.i32(1);data.layers[0].planes[0].specific=ids.data;
    auto owner=std::make_shared<Document>(data);paintman::Canvas c(owner);c.resize(256,160);c.set_view_transform(1,{});c.tool="SPUI";c.spuit_settings.get_from=1;c.use_alpha=true;Pixel sampled;c.color_picked=[&](Pixel value){sampled=value;};
    QSettings().setValue("VecAntiAlias",1);click(c,{12,8});check(sampled==Pixel{0,0,65535,65535},"Canvas Spuit routes enabled VecAntiAlias to native forward Line ownership");
    QSettings().setValue("VecAntiAlias",0);click(c,{12,8});check(sampled==Pixel{65535,65535,65535,0},"Canvas Spuit routes disabled VecAntiAlias to reversed raw white-alpha-zero ownership");
    QSettings().remove("VecAntiAlias");check(!owner->modified()&&!owner->can_undo(),"vector source sampling updates current color without changing artwork history");
}
void profiles(){
    QSettings().clear();paintman::SpuitOptions initial;
    check(initial.settings().get_from==1&&find<QRadioButton>(initial,"spuit-source-1")->isChecked(),"Spuit defaults to selected plane rather than display composite");
    for(int mode:{0,1,2,3}){
        auto* radio=initial.findChild<QRadioButton*>(QString("spuit-source-%1").arg(mode));check(radio,"all four sampling source buttons exist");radio->click();
        paintman::SpuitOptions restored;check(restored.settings().get_from==mode&&QSettings().value("Tool/SpuitTool/GetFrom").toInt()==mode,"each source round trips independently through its native-named profile key");
    }
    check(initial.execute_option(2504).applied&&initial.settings().get_from==0,"public edit-target command cycles 3 to 0");
    for(int mode:{1,2,3}){initial.execute_option(2504);check(initial.settings().get_from==mode,"edit-target command cycles sources in native order");}
    check(initial.option_state(2504)==1&&initial.option_state(2502)==2&&!initial.execute_option(2502).handled,"unrelated brush and form commands do not reach Spuit provider");
    initial.set_settings({99});paintman::SpuitOptions raw;check(raw.settings().get_from==99,"unknown persisted source remains raw rather than silently selecting another mode");
    check(raw.findChild<QButtonGroup*>()->checkedId()==-1,"unknown persisted mode has no misleading selected source button");
    raw.set_settings({std::numeric_limits<std::int32_t>::max()});check(!raw.execute_option(2504).applied&&raw.settings().get_from==std::numeric_limits<std::int32_t>::max(),"source cycling rejects signed overflow without changing raw value");
    QSettings().clear();
}
void routing_and_live_sampling(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);QApplication::processEvents();auto* c=window.active_canvas();check(c,"sample document opens");c->set_view_transform(1,{});
    auto owner=c->document;owner->data=retas::make_document(96,96,64);
    auto bottom=retas::Pixel{1234,5678,9012,65535},top=retas::Pixel{54321,43210,32109,32768};
    auto& first=owner->data.layers.front();first.planes[0].raster->set_pixel(20,20,bottom);first.planes[0].raster->set_pixel(21,20,retas::Pixel::rgba8(2,150,240));
    auto extra=first;extra.planes[0].raster=retas::Raster(96,96,64,144);extra.planes[0].raster->set_pixel(20,20,top);extra.common.opacity=40;owner->data.layers.push_back(std::move(extra));owner->data.current_layer=0;c->refresh();
    const auto generation=owner->state_generation();tool(window,"SPUI")->trigger();
    auto* alpha=find<QAction>(window,"EDIT_USEALPHA");check(!alpha->isChecked(),"current-color alpha use defaults off");alpha->trigger();check(alpha->isChecked()&&c->use_alpha,"public UseAlpha enables exact alpha sampling");
    auto* options=dynamic_cast<paintman::SpuitOptions*>(find<QWidget>(window,"spuit-options"));check(options,"Spuit has a typed options page");
    check(find<QTabWidget>(window,"tool-options-tabs")->currentWidget()==options,"S tool selects its dedicated sampling controls");
    const auto source=[&](int mode){options->findChild<QRadioButton*>(QString("spuit-source-%1").arg(mode))->click();};
    source(1);click(*c,{20,20});check(c->options.color==bottom,"selected-plane source keeps exact RGBA16 and ignores the visible upper layer");
    StyleObserver style;auto* swatch=find<QPushButton>(window,"foreground-color");swatch->installEventFilter(&style);
    mouse(*c,QEvent::MouseButtonPress,{20,20});const auto before_styles=style.changes;
    for(int i=0;i<20;++i)mouse(*c,QEvent::MouseMove,{20,20});mouse(*c,QEvent::MouseButtonRelease,{20,20});
    check(style.changes==before_styles,"unchanged consecutive samples do not republish foreground styles");swatch->removeEventFilter(&style);
    source(0);click(*c,{20,20});check(c->options.color==top,"topmost source samples raw plane color without layer opacity compositing");
    source(2);click(*c,{20,20});check(c->options.color!=bottom&&c->options.color!=top,"display source resolves the composited color rather than either raw plane color");
    source(1);mouse(*c,QEvent::MouseButtonPress,{20,20});mouse(*c,QEvent::MouseMove,{21,20});auto held=c->options.color;mouse(*c,QEvent::MouseButtonRelease,{20,20});
    check(held==retas::Pixel::rgba8(2,150,240)&&c->options.color==held&&c->document_handoff_ready(),"held movement samples continuously while release does not resample its endpoint");
    check(!owner->modified()&&!owner->can_undo()&&owner->state_generation()==generation,"sampling sources and drag never mutate document pixels, dirty or history");
    tool(window,"BRSH")->trigger();c->setFocus();QApplication::processEvents();key(*c,Qt::Key_S,"s");check(c->tool=="SPUI","default S reaches the typed Spuit tool through MainWindow keyboard routing");
    const auto radius=c->options.radius;check(!find<QAction>(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->isEnabled(),"Spuit does not expose irrelevant brush size command");
    auto* cycle=find<QAction>(window,"SHORTCUT_TOOLOPTION_CHANGE_EDITTARGET");check(cycle->isEnabled(),"source cycle command is enabled for Spuit");cycle->trigger();check(options->settings().get_from==2&&c->spuit_settings.get_from==2&&c->options.radius==radius,"public source command updates only Spuit provider");
    find<QAction>(window,"WINDOW_NEWCELWINDOW")->trigger();QApplication::processEvents();auto* sibling=window.active_canvas();check(sibling!=c&&sibling->spuit_settings==c->spuit_settings,"new shared view inherits current source provider");source(0);check(sibling->spuit_settings.get_from==0&&c->spuit_settings.get_from==0,"source edits propagate to every shared view");
}
void alpha_lifecycle(){
    QSettings().remove("AppColor");
    const retas::Pixel a{1234,2345,3456,4567},b{54321,43210,32109,21098};
    {
        paintman::MainWindow w;auto* palette=dynamic_cast<paintman::ColorPalette*>(find<QWidget>(w,"color-palette"));check(palette,"alpha service has a palette mirror");
        auto* alpha=find<QAction>(w,"EDIT_USEALPHA");check(alpha->isEnabled()&&!alpha->isChecked(),"UseAlpha is available without a document and defaults off");
        palette->set_alternate_active(false);palette->set_swatch(0,a);palette->activate_swatch(0);auto opaque=a;opaque.a=65535;
        check(palette->current_color()==opaque,"ordinary foreground writes force alpha opaque while disabled");
        palette->activate_swatch(0);check(palette->current_color()==opaque,"unchanged normalized color still corrects rejected alpha in the palette mirror");
        alpha->trigger();palette->activate_swatch(0);check(palette->current_color()==a,"enabled UseAlpha retains incoming RGBA16 foreground");
        palette->set_alternate_active(true);palette->set_swatch(1,b);palette->activate_swatch(1);check(palette->alternate_color()==b,"alternate writer also retains incoming alpha");
        const auto packed=[](retas::Pixel p){return (qulonglong(p.a)<<48)|(qulonglong(p.b)<<32)|(qulonglong(p.g)<<16)|p.r;};
        check(QSettings().value("AppColor/ForegroundColor").toULongLong()==packed(a)&&QSettings().value("AppColor/BackgroundColor").toULongLong()==packed(b),"current colors persist native AAAABBBBGGGGRRRR word ordering");
        {
            paintman::MainWindow reopened;auto* colors=dynamic_cast<paintman::ColorPalette*>(reopened.findChild<QWidget*>("color-palette"));
            check(find<QAction>(reopened,"EDIT_USEALPHA")->isChecked()&&colors->current_color()==a&&colors->alternate_color()==b,"restart restores UseAlpha and both exact color slots");
        }
        palette->set_alternate_active(false);
        QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QColorDialog*>(widget))dialog->accept();});
        find<QPushButton>(w,"foreground-color")->click();check(palette->current_color()==a,"accepting unchanged foreground picker preserves exact RGBA16 including alpha");
        alpha->trigger();auto opaque_b=b;opaque_b.a=65535;check(palette->current_color()==opaque&&palette->alternate_color()==opaque_b,"disabling UseAlpha immediately clamps both current slots");
        alpha->trigger();check(palette->current_color()==opaque&&palette->alternate_color()==opaque_b,"re-enabling alpha does not restore discarded values");
    }
    QSettings().remove("AppColor");
}
void sampling_lifecycle(){
    const auto red=retas::Pixel::rgba8(230,20,40),blue=retas::Pixel::rgba8(20,40,220),green=retas::Pixel::rgba8(20,200,40);
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,32));owner->data.active_plane()->raster->set_pixel(10,10,red);owner->data.active_plane()->raster->set_pixel(11,10,blue);
    paintman::Canvas c(owner);c.resize(100,100);c.set_view_transform(1,{});c.tool="SPUI";c.use_alpha=true;retas::Pixel current;int samples{};
    c.color_picked=[&](retas::Pixel p){current=p;++samples;};c.light_table_color_at=[&](QPointF){return std::optional(green);};
    mouse(c,QEvent::MouseButtonPress,{10,10});mouse(c,QEvent::MouseMove,{11,10},Qt::ShiftModifier);check(current==green&&c.spuit_settings.get_from==1,"Shift during drag uses Light Table without changing source provider");
    mouse(c,QEvent::MouseMove,{11,10});check(current==blue,"releasing Shift restores configured source on next move");mouse(c,QEvent::MouseButtonRelease,{10,10},Qt::ShiftModifier);check(current==blue&&samples==3&&c.document_handoff_ready(),"release does not sample even when position and Shift differ");
    mouse(c,QEvent::MouseButtonPress,{10,10});key(c,Qt::Key_Escape);mouse(c,QEvent::MouseMove,{11,10});check(current==red&&samples==4&&c.document_handoff_ready(),"Escape ends continuous sampling without reverting already published current color");
    c.tool="BKT ";mouse(c,QEvent::MouseButtonPress,{10,10},Qt::AltModifier);mouse(c,QEvent::MouseMove,{11,10},Qt::AltModifier|Qt::ShiftModifier);check(current==green&&c.tool=="BKT ","Bucket Alt borrows configured Spuit and Shift Light Table without replacing its persistent tool");mouse(c,QEvent::MouseButtonRelease,{10,10});
    check(c.document_handoff_ready()&&!owner->modified()&&!owner->can_undo(),"borrowed picking does not run a Bucket fill or mutate history");
    for(const char* tag:{"PNCL","BRSH","ABRS","LINE","CURV","SHAP","JINT","LCOL","CLFL","GRAD","SPFL"}){
        c.tool=tag;const auto count=samples;
        mouse(c,QEvent::MouseButtonPress,{10,10},Qt::AltModifier);
        mouse(c,QEvent::MouseMove,{11,10},Qt::AltModifier);
        check(current==blue&&samples==count+2&&c.tool==tag,"native provider borrows Spuit without changing its persistent tag");
        QKeyEvent release_alt(QEvent::KeyRelease,Qt::Key_Alt,Qt::NoModifier);
        QApplication::sendEvent(&c,&release_alt);
        mouse(c,QEvent::MouseMove,{10,10});mouse(c,QEvent::MouseButtonRelease,{10,10});
        check(samples==count+2&&c.document_handoff_ready()&&!owner->can_undo()&&!owner->modified(),"Alt release ends borrowed sampler without starting a drawing transaction");
    }
    c.tool="SPUI";int unavailable{};c.error=[&](QString){++unavailable;};owner->data.active_plane()->common.flags[1]=0;const auto hidden_samples=samples;
    click(c,{10,10},Qt::ShiftModifier);check(samples==hidden_samples&&unavailable==1&&c.document_handoff_ready(),"selected-source visibility gate applies before a temporary Shift override");
    c.spuit_settings.get_from=3;click(c,{10,10});check(current==green&&samples==hidden_samples+1,"explicit Light Table source remains available with a hidden current plane");
    owner->data.active_plane()->common.flags[1]=1;c.spuit_settings.get_from=1;
    c.tool="SPUI";c.color_picked=[&](retas::Pixel p){current=p;++samples;c.cancel_gesture();};const auto before=samples;mouse(c,QEvent::MouseButtonPress,{10,10});mouse(c,QEvent::MouseMove,{11,10});check(samples==before+1&&current==red&&c.document_handoff_ready(),"sampling callback may cancel its own gesture without a stale continuation");
    QPointer<paintman::Canvas> removed=new paintman::Canvas(owner);removed->resize(100,100);removed->set_view_transform(1,{});removed->tool="SPUI";removed->color_picked=[&](retas::Pixel){delete removed.data();};mouse(*removed,QEvent::MouseButtonPress,{10,10});check(!removed&&!owner->modified(),"current-color callback may destroy its Canvas safely");
    QPointer<paintman::Canvas> from_light=new paintman::Canvas(owner);from_light->resize(100,100);from_light->set_view_transform(1,{});from_light->tool="SPUI";from_light->spuit_settings.get_from=3;
    bool published=false;from_light->color_picked=[&](retas::Pixel){published=true;};from_light->light_table_color_at=[&](QPointF){delete from_light.data();return std::optional(green);};mouse(*from_light,QEvent::MouseButtonPress,{10,10});check(!from_light&&!published,"Light Table callback deletion rejects stale color before publication");
}
void display_and_light_sources(const QString& directory){
    auto owner=std::make_shared<retas::Document>(retas::make_document(16,16));paintman::Canvas c(owner);c.resize(80,80);c.set_view_transform(1,{});c.tool="SPUI";c.use_alpha=true;
    retas::Pixel color;int samples{};c.color_picked=[&](retas::Pixel p){color=p;++samples;};
    const auto first=retas::Pixel::rgba8(230,30,70),second=retas::Pixel::rgba8(20,60,220);
    const auto file=[&](QString name,retas::Pixel p){retas::Raster r(16,16);for(int y=0;y<16;++y)for(int x=0;x<16;++x)r.set_pixel(x,y,p);const auto path=directory+"/"+name;retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(r,{false,32}));return path;};
    paintman::LightTableModel model;const auto loaded=model.load_paths({file("first.tga",first),file("second.tga",second)});check(loaded.loaded==2,"two overlapping Light Table references load");
    for(const auto& entry:model.current_set()->entries)model.set_entry_opacity(entry->id,100);
    const paintman::LightTableGeometry geometry{{16,16},144,{}};
    c.light_table_render_items=[&]{return model.render_items(geometry);};c.light_table_color_at=[&](QPointF p){return model.color_at(p,geometry);};
    c.spuit_settings.get_from=3;click(c,{4,4});check(color==first,"native Table1 is topmost raw Light Table sample");
    c.spuit_settings.get_from=2;click(c,{4,4});check(color==first,"display source includes visible Light Table through transparent Cel");
    QImage rendered(c.size(),QImage::Format_ARGB32);rendered.fill(Qt::transparent);c.render(&rendered);const auto view=c.document_to_viewport().map(QPointF(4,4)).toPoint();
    check(rendered.pixelColor(view)==QColor(230,30,70),"Canvas drawing and sampling agree that first table row is on top");
    model.set_entry_opacity(model.current_set()->entries[0]->id,50);click(c,{4,4});check(color!=first&&color!=second,"display sample includes reference opacity and compositing");
    c.spuit_settings.get_from=3;click(c,{4,4});check(color==first,"direct Light Table source ignores display opacity and retains raw color");
    model.set_entry_visible(model.current_set()->entries[0]->id,false);click(c,{4,4});check(color==second,"hidden first reference permits second reference sampling");
    model.set_entry_visible(model.current_set()->entries[1]->id,false);click(c,{4,4});check(color==retas::Pixel::rgba8(255,255,255),"empty Light Table returns opaque white even with UseAlpha enabled");
    model.set_entry_visible(model.current_set()->entries[0]->id,true);model.set_entry_opacity(model.current_set()->entries[0]->id,100);
    const auto first_id=model.current_set()->entries[0]->id;
    paintman::LightTableTransform transform;transform.offset={3,5};model.set_entry_transform(first_id,transform);
    check(model.color_at({3,5},geometry)==first&&!model.color_at({2.8,5},geometry),"translated Light Table uses truncated document coordinates and half-open corner bounds");
    transform={};transform.scale_percent=200;model.set_entry_transform(first_id,transform);
    check(!model.color_at({20,8},geometry),"native scaled Light Table sampler subtracts corner zero without inverse scale and rejects outside cache width");
    transform={};transform.mirror_horizontal=true;model.set_entry_transform(first_id,transform);
    check(!model.color_at({4,4},geometry),"native reversed corner bounds are not silently normalized into a mirrored hit rectangle");
    model.set_entry_transform(first_id,{});
    c.set_color_check(true);c.spuit_settings.get_from=2;click(c,{4,4});check(color==retas::Pixel::rgba8(255,255,255,0),"ColorCheck sampling retains pre-check alpha while omitting temporarily hidden Light Table");
    c.set_color_check(false);c.set_grid_visible(true);c.set_selection(retas::Rect{0,0,8,8});click(c,{0,0});check(color==first,"display sampling excludes viewport grid and selection border at their intersection");
    model.set_entry_visible(model.current_set()->entries[0]->id,false);c.set_selection({});c.set_grid_visible(false);
    owner->data.active_plane()->common.opacity_mode=4;c.refresh();click(c,{4,4});check(color==retas::Pixel{0,0,0,0},"empty mask-plane display resolves the native packed-zero background");
    owner->data.active_plane()->common.opacity_mode=1;auto background=owner->data.layers[0];background.family|=0x04000000u;background.common.color=(qulonglong(65535)<<48)|(qulonglong(0x3300)<<32)|(qulonglong(0x2200)<<16)|0x1100;background.planes.clear();owner->data.layers.push_back(background);c.refresh();click(c,{4,4});
    check(color==retas::Pixel::rgba8(0x11,0x22,0x33),"display fallback decodes the visible background layer using native channel order");
    const auto prior=samples;click(c,{100,100});check(samples==prior,"display point outside render bounds leaves current color unchanged");
}

}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("SpuitUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());try{profiles();vector_aa_routing();const auto path=temp.path()+"/spuit.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(retas::Raster(96,96),{false,32}));routing_and_live_sampling(path);alpha_lifecycle();sampling_lifecycle();display_and_light_sources(temp.path());std::cout<<checks<<" Spuit UI checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
