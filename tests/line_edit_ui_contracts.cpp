#include "main_window.hpp"
#include "options/joint_line_options.hpp"
#include "options/line_volume_options.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QMouseEvent>
#include <QMenu>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
QAction* action(paintman::MainWindow& w,const char* id){auto* a=w.findChild<QAction*>(id);check(a,"public menu action exists");return a;}
retas::Raster& raster(retas::Document& d){return *d.data.active_plane()->raster;}
const auto red=retas::Pixel::rgba8(201,30,45,127);
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF p){p=c.document_to_viewport().map(p);QMouseEvent e(type,p,p,p,Qt::LeftButton,
    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
struct Fixture {
    QPointer<paintman::MainWindow> w;
    QPointer<paintman::Canvas> c;
    QPointer<paintman::JointLineOptions> joint;
    QPointer<paintman::LineVolumeOptions> volume;
    std::shared_ptr<retas::Document> owner;
    retas::DocumentData before;
    std::uint64_t generation{};
    Fixture(const QString& path,int depth=32,double dpi=100){
        w=new paintman::MainWindow;w->show();w->open_file(path);drain();c=w->active_canvas();check(c,"menu fixture opens a canvas");owner=c->document;
        owner->data=retas::make_document(96,96,depth,dpi);auto& layer=owner->data.layers[0];layer.common.x=5;layer.common.y=3;
        layer.planes[0].common.flags[2]=1;
        layer.planes[0].common.x=70;layer.planes[0].common.y=60;
        for(int x:{38,39,40,45,46,47})raster(*owner).set_pixel(x,40,red);
        owner->transact("redo sentinel",[](auto& d){d.active_plane()->raster->set_pixel(1,1,red);});owner->undo();before=owner->data;generation=owner->state_generation();
        joint=dynamic_cast<paintman::JointLineOptions*>(w->findChild<QWidget*>("joint-line-options"));
        volume=dynamic_cast<paintman::LineVolumeOptions*>(w->findChild<QWidget*>("line-volume-options"));check(joint&&volume,"both persistent parameter providers exist");
        retas::JointLineSettings j;j.line_width_px=1;joint->set_settings(j);joint->changed();
        retas::LineVolumeSettings v;v.add_px=2;volume->set_settings(v);volume->changed();
        auto* units=joint->findChild<QComboBox*>("joint-line-units");units->setCurrentIndex(1);units->setCurrentIndex(0);
        c->refresh();c->set_view_transform(1,{});c->tool="BRSH";c->pressure_enabled=false;c->options.radius=1;c->options.color=red;
    }
    ~Fixture(){if(w)delete w.data();drain();}
    void run(const char* id){auto* a=action(*w,id);check(a->isEnabled(),"menu is enabled independently of active drawing tool");a->trigger();}
    void refresh(){if(c)c->refresh();}
};
void execution(const QString& path){
    for(int depth:{32,64})for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH"}){
        Fixture f(path,depth);const auto selected_tool=f.c->tool;
        f.run("WINDOW_NEWCELWINDOW");drain();const QPointer<paintman::Canvas> peer(f.w->active_canvas());check(peer&&peer!=f.c&&peer->document==f.owner,"menu operates on a shared document view");
        f.run(id);check(!QApplication::activeModalWidget(),"native line menus run directly without invented parameter dialogs");
        const bool joint=std::string_view(id)=="EDIT_JOINTLINE";
        check(raster(*f.owner).pixel(joint?42:39,joint?40:39)==red&&f.owner->state_generation()==f.generation+1&&f.owner->can_undo(),"menu reaches its kernel and creates exactly one transaction");
        check(f.c->tool==selected_tool&&f.c->display_cache()==peer->display_cache(),"menu preserves drawing tool and refreshes every shared cache");
        const auto after=raster(*f.owner);f.run("EDIT_UNDO");check(!f.owner->modified()&&!f.owner->can_undo()&&raster(*f.owner).same_pixels(*f.before.active_plane()->raster),"one menu undo restores original pixels and dirty state");
        f.run("EDIT_REDO");check(raster(*f.owner).same_pixels(after),"menu redo restores exact raster result");
    }
    Fixture f(path);auto j=f.joint->settings();j.gather_vector_edge=7;f.joint->set_settings(j);f.joint->changed();
    f.c->set_selection(retas::Rect{45,42,5,2});f.run("EDIT_JOINTLINE");
    check(raster(*f.owner).pixel(44,40)==red&&f.joint->settings().gather_vector_edge==7&&f.c->joint_line_settings.gather_vector_edge==7,
        "rectangle menu allows outer-ring q and ignores vector Gather without rewriting stored fields");
    f.run("EDIT_UNDO");f.c->set_selection(retas::Rect{46,38,5,10});f.run("EDIT_LINEWIDTH");
    check(!raster(*f.owner).pixel(41,40).a&&raster(*f.owner).pixel(40,40)==red,"line width rectangle narrows source ROI as well as final writes, in owner coordinates");
    f.run("EDIT_UNDO");f.c->set_selection(retas::Rect{44,38,4,10});f.run("EDIT_LINEWIDTH");
    check(raster(*f.owner).pixel(41,40)==red&&!raster(*f.owner).pixel(43,40).a,"line width selection includes source ink but clips final growth at its boundary");
}
retas::RegionSelection mask_selection(std::initializer_list<std::array<int,2>> document_points){
    auto mask=std::make_shared<retas::BinaryMask>(96,96);
    for(auto point:document_points)mask->set(point[0]-7,point[1]+3);
    return {retas::SelectionLayerState::Mask,{0,0,96,96},{7,-3},std::move(mask)};
}
void masked_menu_consumers(const QString& path){
    for(int depth:{32,64}){
        Fixture joint(path,depth);const auto endpoints=mask_selection({{45,43},{50,43}});joint.owner->set_region_selection(endpoints);joint.refresh();joint.run("EDIT_JOINTLINE");
        check(joint.owner->can_undo()&&raster(*joint.owner).pixel(42,40)==red&&!endpoints.contains_document(47,43),
            "JointLine menu checks translated mask at endpoints and draws across unselected interior");
        joint.run("EDIT_UNDO");check(raster(*joint.owner).same_pixels(*joint.before.active_plane()->raster)&&joint.owner->region_selection==endpoints,
            "masked JointLine menu undo preserves live selection and restores all connector pixels");
        Fixture width(path,depth);width.owner->set_region_selection(mask_selection({{46,43}}));width.refresh();width.run("EDIT_LINEWIDTH");
        check(width.owner->can_undo()&&raster(*width.owner).pixel(41,40)==red&&!raster(*width.owner).pixel(39,39).a,
            "LineWidth menu lets unselected source ink grow into selected output without modifying other neighbors");
        for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH"}){
            Fixture f(path,depth);auto& layer=f.owner->data.layers[0];layer.planes.push_back(layer.planes[0]);layer.planes[0].raster=retas::Raster(16,16,depth,100);
            const bool join=std::string_view(id)=="EDIT_JOINTLINE";f.owner->set_region_selection(join?endpoints:mask_selection({{46,43}}));f.refresh();f.run(id);
            check(f.owner->can_undo()&&f.owner->data.layers[0].planes[1].raster->pixel(join?42:41,40)==red&&raster(*f.owner).tiles.empty(),
                "menu mask retains owner-space coverage for a sibling larger than the current plane");
        }
        for(bool masked:{false,true}){
            Fixture f(path,depth);auto selection=mask_selection({{45,43}});if(!masked)selection.state=retas::SelectionLayerState::Rectangle;
            f.owner->set_region_selection(selection);f.refresh();f.run("EDIT_CHANGEGRAY");
            const auto changed=raster(*f.owner).pixel(40,40);const auto other=raster(*f.owner).pixel(39,40);
            check(f.owner->can_undo()&&changed!=red&&changed.a==red.a&&(masked?other==red:other!=red),
                "ChangeGray state2 ignores backing while state3 gates recoloring and preserves alpha");
            f.run("EDIT_UNDO");check(raster(*f.owner).same_pixels(*f.before.active_plane()->raster)&&f.owner->region_selection==selection,
                "masked recoloring undo restores pixels without replacing selection state");
        }
    }
    for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH","EDIT_CHANGEGRAY"}){
        Fixture f(path);f.owner->set_region_selection(retas::cleared_selection({50,0}));f.refresh();f.run(id);
        if(std::string_view(id)=="EDIT_JOINTLINE")check(!f.owner->can_undo()&&!raster(*f.owner).pixel(42,40).a,
            "cleared JointLine maps page bounds through the retained selection origin before finding endpoints");
        else if(std::string_view(id)=="EDIT_LINEWIDTH")check(f.owner->can_undo()&&!raster(*f.owner).pixel(39,39).a&&raster(*f.owner).pixel(46,39)==red,
            "cleared LineWidth retains selection carrier origin when mapping page work bounds");
        else check(f.owner->can_undo()&&raster(*f.owner).pixel(40,40)==red&&raster(*f.owner).pixel(45,40)!=red,
            "cleared ChangeGray retains selection carrier origin instead of using Gaussian page mapping");
    }
    for(auto state:{retas::SelectionLayerState::Cleared,retas::SelectionLayerState::FullPlane,retas::SelectionLayerState::Rectangle,retas::SelectionLayerState::Mask}){
        Fixture f(path);auto selection=mask_selection({{45,43}});selection.state=state;f.owner->set_region_selection(selection);
        f.owner->data.active_plane()->raster->resolution=200;f.refresh();
        check(!action(*f.w,"EDIT_CHANGEGRAY")->isEnabled(),"ChangeGray rejects unsupported DPI mapping for every selection state");
    }
}
void scopes_and_noops(const QString& path){
    for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH"}){
        Fixture f(path);f.owner->data.layers[0].common.x=80;f.refresh();f.run(id);
        check(raster(*f.owner).same_pixels(*f.before.active_plane()->raster),"no-selection command is scoped to document reference bounds, not the off-canvas owner extent");
        if(f.owner->can_undo())f.run("EDIT_UNDO");const auto generation=f.owner->state_generation();
        for(const auto rect:{retas::Rect{0,0,0,4},retas::Rect{0,0,-5,4},retas::Rect{std::numeric_limits<int>::max(),0,10,5},retas::Rect{79,43,1,1}}){
            f.c->set_selection(rect);f.run(id);check(f.owner->state_generation()==generation&&!f.owner->can_undo()&&f.owner->can_redo(),"empty/outside selection never expands into an operation and preserves redo");
        }
    }
    Fixture f(path);auto v=f.volume->settings();v.add_px=1;f.volume->set_settings(v);f.volume->changed();f.run("EDIT_LINEWIDTH");
    check(f.owner->state_generation()==f.generation&&!f.owner->can_undo()&&f.owner->can_redo(),"default zero-radius line width keeps existing redo intact");
    v.add_px=2;f.volume->set_settings(v);f.volume->changed();f.c->set_selection(retas::Rect{8,6,10,10});const auto before=raster(*f.owner);f.run("EDIT_LINEWIDTH");
    check(f.owner->can_undo()&&raster(*f.owner).same_pixels(before),"nonempty line width operation owns history even on unchanged blank pixels");
    Fixture metric(path,64,25.4);auto j=metric.joint->settings();j.gap_mm=5;j.line_width_mm=.1;metric.joint->set_settings(j);metric.joint->changed();
    metric.joint->findChild<QComboBox*>("joint-line-units")->setCurrentIndex(1);const auto metric_before=raster(*metric.owner);metric.run("EDIT_JOINTLINE");
    check(metric.owner->can_undo()&&raster(*metric.owner).same_pixels(metric_before),"menu uses global units and preserves zero-width connector history");
}
void gates(const QString& path){
    paintman::MainWindow empty;check(!action(empty,"EDIT_JOINTLINE")->isEnabled()&&!action(empty,"EDIT_LINEWIDTH")->isEnabled(),"line menus require a document");
    auto* group=empty.findChild<QMenu*>("line-correction-menu");check(group&&group->actions().contains(action(empty,"EDIT_JOINTLINE"))
        &&group->actions().contains(action(empty,"EDIT_LINEWIDTH")),"both native public actions appear under the line correction submenu");
    for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH"})for(bool hidden:{false,true}){
        Fixture f(path);auto& layer=f.owner->data.layers[0];layer.planes.push_back(layer.planes[0]);
        layer.planes[0].common.flags[0]=1;layer.planes[0].common.flags[1]=!hidden;layer.common.flags[0]=1;f.refresh();f.run(id);
        check(f.owner->data.layers[0].planes[0].raster->same_pixels(*f.before.active_plane()->raster),"busy or hidden current plane remains untouched");
        const auto& updated=f.owner->data.layers[0];const bool joint=std::string_view(id)=="EDIT_JOINTLINE";
        check(updated.planes[1].raster->pixel(joint?42:39,joint?40:39)==red&&f.owner->can_undo(),"menu still edits eligible siblings when current plane is busy or hidden");
        f.run("EDIT_UNDO");auto& restored=f.owner->data.layers[0];restored.planes[1].common.flags[0]=1;f.refresh();const auto generation=f.owner->state_generation();f.run(id);
        check(f.owner->state_generation()==generation&&!f.owner->can_undo()&&f.owner->can_redo(),"all busy siblings produce no operation or history");
    }
    Fixture f(path);auto v=f.volume->settings();for(int type:{2,3,4}){v.type=type;f.volume->set_settings(v);f.volume->changed();check(!action(*f.w,"EDIT_LINEWIDTH")->isEnabled()&&action(*f.w,"EDIT_JOINTLINE")->isEnabled(),"vector-only width arithmetic disables only its own raster command");}
    v.type=0;f.volume->set_settings(v);f.volume->changed();
    for(bool mask:{true,false}){if(mask)f.owner->data.active_plane()->common.opacity_mode=4;else{f.owner->data.active_plane()->common.opacity_mode=1;f.owner->data.active_plane()->raster->resolution=200;}f.refresh();
        check(!action(*f.w,"EDIT_JOINTLINE")->isEnabled()&&!action(*f.w,"EDIT_LINEWIDTH")->isEnabled(),"unsupported mask or different-DPI targets never offer a raster substitute");}
}
enum class Reentry {DeleteWindow,Rebind,Commit,NewGesture,Selection,Plane,Parameters};
void cancellation(const QString& path,const char* id,Reentry how){
    Fixture f(path);auto& image=raster(*f.owner);for(auto p:{QPoint(2,4),QPoint(6,3),QPoint(6,5)})image.set_pixel(p.x(),p.y(),retas::Pixel::rgba8(0,180,0));const auto before=image;
    f.c->tool="SPFL";f.c->fill_settings.use_mm_for_tools=0;f.c->fill_settings.spread_fill.pen_width_px=1;f.c->fill_settings.spread_fill.effect_choice=2;f.c->fill_settings.undo_time_seconds=60;f.c->refresh();
    mouse(*f.c,QEvent::MouseButtonPress,{7,7});mouse(*f.c,QEvent::MouseMove,{15,7});check(!f.c->document_handoff_ready()&&!image.same_pixels(before),"menu fixture starts with real uncommitted live Spread Fill");
    auto replacement=std::make_shared<retas::Document>(retas::make_document(96,96));bool called{};f.c->changed={};
    f.c->pixels_changed=[&](QRect){called=true;f.c->pixels_changed={};switch(how){
        case Reentry::DeleteWindow:delete f.w.data();throw std::runtime_error("deleted during settlement");
        case Reentry::Rebind:f.c->document=replacement;break;
        case Reentry::Commit:f.owner->transact("callback",[](auto& d){d.active_plane()->raster->set_pixel(2,2,red);});break;
        case Reentry::NewGesture:f.c->tool="BRSH";mouse(*f.c,QEvent::MouseButtonPress,{70,70});break;
        case Reentry::Selection:f.c->set_selection(retas::Rect{8,6,1,1});break;
        case Reentry::Plane:f.owner->data.layers[0].planes.push_back(f.owner->data.layers[0].planes[0]);f.owner->data.layers[0].current_plane=1;break;
        case Reentry::Parameters:{auto j=f.joint->settings();j.gap_px=1;f.joint->set_settings(j);auto v=f.volume->settings();v.add_px=4;f.volume->set_settings(v);break;}
    }};
    f.run(id);check(called,"menu settles the existing gesture before capturing operation parameters");
    if(how==Reentry::Parameters){const bool joint=std::string_view(id)=="EDIT_JOINTLINE";
        check(joint?(!f.owner->can_undo()&&!raster(*f.owner).pixel(42,40).a):(f.owner->can_undo()&&raster(*f.owner).pixel(39,38)==red),"menu reads current provider after settlement, independently of Canvas cached settings");return;}
    check(f.owner->state_generation()==f.generation+(how==Reentry::Commit)&&!f.owner->data.layers[0].planes[0].raster->pixel(42,40).a
        &&!f.owner->data.layers[0].planes[0].raster->pixel(39,39).a,"reentrant settlement cannot run the obsolete outer menu or merge brush preview pixels");
    if(how==Reentry::NewGesture){check(f.c&&!f.c->document_handoff_ready(),"new callback gesture survives outer menu abort");f.c->cancel_gesture();}
    if(how==Reentry::DeleteWindow)check(!f.w&&!f.c,"throwing destruction returns safely through menu action dispatch");
    if(how==Reentry::Rebind)check(!replacement->can_undo(),"replacement owner is never edited");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("LineEditUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{const auto path=temp.filePath("line.tga");retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(retas::Raster(96,96),{false,32}));
        execution(path);masked_menu_consumers(path);scopes_and_noops(path);gates(path);
        for(const auto* id:{"EDIT_JOINTLINE","EDIT_LINEWIDTH"})for(auto how:{Reentry::DeleteWindow,Reentry::Rebind,Reentry::Commit,Reentry::NewGesture,Reentry::Selection,Reentry::Plane,Reentry::Parameters})cancellation(path,id,how);
        std::cout<<checks<<" line edit UI checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
