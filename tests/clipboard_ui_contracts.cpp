#include "io/selection_clipboard.hpp"
#include "main_window.hpp"
#include "platform_paths.hpp"
#include "retas/fill.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
const auto red=retas::Pixel::rgba8(230,20,30),blue=retas::Pixel::rgba8(20,30,230);
retas::DocumentData fixture(int depth=32){
    auto data=retas::make_document(12,8,depth);data.layers[0].common.flags[2]=1;data.active_plane()->common.flags[2]=1;return data;
}
void aggregate_export_budget(){
    auto data=fixture(8);data.layers[0].planes.resize(5,data.layers[0].planes[0]);
    for(auto& p:data.layers[0].planes){p.common.width=p.common.height=4096;p.raster=retas::Raster(4096,4096,8);}
    retas::Document d(data);d.set_region_selection(retas::full_selection(12,8));const auto before=retas::encode_cel(d.data);const auto generation=d.state_generation();bool rejected=false;
    try{paintman::prepare_selection_clipboard(d);}catch(const std::length_error&){rejected=true;}
    check(rejected&&!d.can_undo()&&!d.has_floating_selection()&&d.state_generation()==generation&&retas::encode_cel(d.data)==before,"multi-plane clipboard RGBA conversion shares an aggregate budget and rejects before source publication");
    auto thin=fixture(8);auto p=thin.layers[0].planes[0];p.common.width=4096;p.common.height=1;p.common.resolution=143.99999;p.raster=retas::Raster(4096,1,8,143.99999);auto block=std::make_shared<retas::Bytes>(65536,255);
    for(int x=0;x<16;++x)p.raster->tiles[{x,0}]=block;thin.layers[0].planes.assign(60,p);
    p.common.width=p.common.height=10000;p.common.resolution=144000;p.raster=retas::Raster(10000,10000,8,144000);p.raster->tiles[{0,0}]=block;thin.layers[0].planes.push_back(p);
    retas::Document edge(thin);edge.set_region_selection(retas::full_selection(12,8));const auto snapshot=retas::encode_cel(edge.data);rejected=false;
    try{paintman::prepare_selection_clipboard(edge);}catch(const std::length_error&){rejected=true;}
    check(rejected&&!edge.can_undo()&&!edge.has_floating_selection()&&retas::encode_cel(edge.data)==snapshot,"DPI-retag identity copies count full edge backing visits alongside later area resampling");
    std::ranges::reverse(thin.layers[0].planes);rejected=false;try{retas::PreviewScene preview(thin);}catch(const std::exception&){rejected=true;}
    check(rejected,"normal preview shares physical identity copy work and generic shrink work across its planes");
}
void masked_selected_export(){
    auto data=fixture();data.active_plane()->raster->set_pixel(2,2,red);data.active_plane()->raster->set_pixel(3,2,blue);
    auto unselected=data.layers[0];unselected.common.flags[2]=0;unselected.planes[0].raster->set_pixel(2,2,blue);data.layers.push_back(unselected);
    auto mask=std::make_shared<retas::BinaryMask>(12,8);mask->set(2,2);
    retas::Document document(data);document.set_region_selection({retas::SelectionLayerState::Mask,{2,2,2,1},{},mask,{12,8}});
    const auto original=retas::encode_cel(document.data);const auto generation=document.state_generation();
    const auto exported=paintman::prepare_selection_clipboard(document);
    check(exported&&exported->image.size()==QSize(2,1)&&exported->image.pixel(0,0)==qRgba(230,20,30,255)
        &&qAlpha(exported->image.pixel(1,0))==0,"copy exports selected layer pixels with transparent mask holes");
    check(exported->payload->layers->size()==1&&exported->cut_remainder
        &&!exported->cut_remainder->layers[0].planes[0].raster->pixel(2,2).a
        &&exported->cut_remainder->layers[0].planes[0].raster->pixel(3,2)==blue
        &&exported->cut_remainder->layers[1].planes[0].raster->pixel(2,2)==blue,
        "prepared cut clears only captured source pixels and preserves unselected layers and holes");
    check(retas::encode_cel(document.data)==original&&document.state_generation()==generation&&!document.modified()
        &&!document.can_undo()&&!document.has_floating_selection(),"export preparation changes no document pixels, history or floating state");
}
void plane_scope_and_offpage(){
    auto data=fixture();data.layers[0].common.x=-20;data.layers[0].common.y=30;
    data.active_plane()->raster->set_pixel(2,2,red);
    auto other=data.layers[0].planes[0];other.common.flags[2]=0;other.raster->set_pixel(2,2,blue);data.layers[0].planes.push_back(other);
    retas::Document document(data);const auto exported=paintman::prepare_selection_clipboard(document);
    check(exported&&exported->image_bounds==retas::Rect{-20,30,12,8}&&exported->image.pixel(2,2)==qRgba(230,20,30,255),
        "no-selection copy derives off-page source geometry and honors selected plane markers");
    check(exported->payload->layers->front().planes.size()==1,"single selected layer exports only marked planes");
    document.data.layers[0].planes[0].common.flags[2]=0;
    check(!paintman::prepare_selection_clipboard(document),"no eligible planes leave the clipboard candidate absent");
}
void live_payload_export(){
    auto data=fixture();data.active_plane()->raster->set_pixel(2,2,red);
    retas::Document document(data);document.set_region_selection(retas::rectangle_selection({1,1,3,3},{},{12,8}));
    document.begin_floating_selection_move("move");document.move_floating_selection(20,-4);
    const auto live=document.floating_selection();const auto generation=document.state_generation();
    auto exported=paintman::prepare_selection_clipboard(document);
    check(exported&&exported->image_bounds==retas::Rect{21,-3,3,3}&&exported->image.pixel(1,1)==qRgba(230,20,30,255),
        "live copy exports moved payload even beyond the page instead of the cut remainder");
    check(!exported->cut_remainder&&exported->payload==live&&document.floating_selection()==live
        &&document.state_generation()==generation,"live export preserves session and creates no destructive cut candidate");
    document.undo();document.redo();exported=paintman::prepare_selection_clipboard(document);
    check(exported&&exported->image_bounds==retas::Rect{21,-3,3,3}&&exported->image.pixel(1,1)==qRgba(230,20,30,255),
        "copy after floating history replay uses retained bounds when capture frame is absent");
}
void precision_and_failure(){
    auto data=fixture(64);const retas::Pixel precise{12345,23456,34567,45678};data.active_plane()->raster->set_pixel(2,2,precise);
    retas::Document document(data);auto exported=paintman::prepare_selection_clipboard(document);
    check(exported&&exported->payload->layers->front().planes[0].raster->pixel(2,2)==precise,
        "internal clipboard payload retains source 64-bit precision independently of QImage");
    paintman::SelectionClipboardMimeData mime(*exported);
    check(mime.hasImage()&&qvariant_cast<QImage>(mime.imageData())==exported->image,
        "clipboard MIME data exposes the interoperable image alongside typed payload");
    document.data.active_plane()->raster->set_pixel(2,2,red);
    check(exported->payload->layers->front().planes[0].raster->pixel(2,2)==precise,"later source edits cannot mutate retained clipboard plane bytes");
    exported.reset();
    check(mime.payload&&mime.payload->layers->front().planes[0].raster->pixel(2,2)==precise,
        "clipboard-owned MIME data keeps lossless planes alive after the export candidate is released");
    document.data.active_plane()->raster->resolution=72;const auto original=retas::encode_cel(document.data);
    const auto generation=document.state_generation();bool rejected=false;
    try{paintman::prepare_selection_clipboard(document);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&retas::encode_cel(document.data)==original&&document.state_generation()==generation
        &&!document.can_undo()&&!document.modified(),"unsupported source export fails before any source or history publication");
}
void copy_admission(){
    static_assert(noexcept(paintman::can_copy_selection(std::declval<const retas::Document&>())));
    retas::Document document(fixture());
    check(paintman::can_copy_selection(document),"editable selected raster admits copy without requiring nontransparent pixels");
    document.data.active_plane()->common.flags[2]=0;
    check(!paintman::can_copy_selection(document),"one selected layer without a marked plane disables copy");
    auto hidden=document.data.layers[0];hidden.common.flags[1]=0;document.data.layers.push_back(hidden);
    check(paintman::can_copy_selection(document),"hidden selected layers still disable the single-layer marked-plane filter");
    document.data.layers[0].planes[0].common.flags[1]=0;
    check(!paintman::can_copy_selection(document),"no visible eligible plane disables copy even with selected layers");
    document=retas::Document(fixture());document.data.active_plane()->raster->resolution=72;
    check(!paintman::can_copy_selection(document),"unsupported mixed-DPI raster disables the implemented clipboard path");
    document=retas::Document(fixture());document.data.active_plane()->opaque=true;
    check(!paintman::can_copy_selection(document),"opaque payload disables the implemented clipboard path");
    document=retas::Document(fixture());document.data.active_plane()->raster->depth=8;
    check(!paintman::can_copy_selection(document),"unimplemented low-depth raster disables copy");
    document=retas::Document(fixture());document.set_region_selection(retas::rectangle_selection({30,30,2,2}));
    check(!paintman::can_copy_selection(document),"selection outside all eligible layers disables copy");
    document=retas::Document(fixture());document.set_region_selection(retas::rectangle_selection({1,1,2,2}));
    document.begin_floating_selection_move("capture");document.data.layers[0].common.flags[2]=0;document.data.active_plane()->common.flags[1]=0;
    check(paintman::can_copy_selection(document),"valid live payload admits copy independently of later layer selection and visibility");
}
struct WindowFixture {
    paintman::MainWindow window;
    paintman::Canvas* canvas{};
    std::shared_ptr<retas::Document> owner;
    explicit WindowFixture(const QString& path){
        window.show();window.open_file(path);for(int i=0;i<3;++i)QApplication::processEvents();
        canvas=window.active_canvas();check(canvas,"clipboard menu fixture opens a canvas");owner=canvas->document;
        auto data=fixture();data.layers[0].common.x=3;data.layers[0].common.y=-1;
        data.active_plane()->raster->set_pixel(2,2,red);data.active_plane()->raster->set_pixel(3,2,blue);
        auto plane=data.layers[0].planes[0];plane.common.flags[2]=0;plane.raster->set_pixel(2,2,blue);data.layers[0].planes.push_back(plane);
        auto layer=data.layers[0];layer.common.flags[2]=0;layer.planes[0].raster->set_pixel(2,2,blue);data.layers.push_back(layer);
        owner->data=std::move(data);
        auto mask=std::make_shared<retas::BinaryMask>(12,8);mask->set(4,3);
        owner->set_region_selection({retas::SelectionLayerState::Mask,{4,3,2,1},{1,-2},mask,{12,8}});
        canvas->refresh();
    }
    void trigger(const char* id){
        auto* action=window.findChild<QAction*>(id);
        check(action&&action->isEnabled(),(std::string("clipboard production QAction is enabled: ")+id).c_str());action->trigger();
    }
};
void menu_copy(const QString& path){
    WindowFixture f(path);const auto original=retas::encode_cel(f.owner->data);const auto generation=f.owner->state_generation();
    f.trigger("EDIT_COPY");
    const auto* mime=dynamic_cast<const paintman::SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());
    const auto image=QApplication::clipboard()->image();
    check(mime&&mime->payload->layers->size()==1&&mime->payload->layers->front().planes.size()==1
        &&image.size()==QSize(2,1)&&image.pixel(0,0)==qRgba(230,20,30,255)&&qAlpha(image.pixel(1,0))==0,
        "production COPY exports only marked planes and true translated mask coverage");
    check(retas::encode_cel(f.owner->data)==original&&f.owner->state_generation()>generation&&!f.owner->can_undo()
        &&!f.owner->modified(),"production COPY changes neither source pixels nor history or dirty state");
    f.owner->begin_floating_selection_move("masked move");f.owner->move_floating_selection(2,1);f.canvas->refresh();
    const auto live=f.owner->floating_selection();const auto live_generation=f.owner->state_generation();
    f.trigger("EDIT_COPY");
    mime=dynamic_cast<const paintman::SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());
    check(mime&&mime->payload!=live&&mime->payload->capture_frame==live->capture_frame&&mime->payload->delta==std::array<int,2>{}&&f.owner->floating_selection()==live&&f.owner->state_generation()==live_generation
        &&QApplication::clipboard()->image().pixel(0,0)==qRgba(230,20,30,255),
        "production COPY retains a live floating session and exports its payload without settlement");
}
void menu_cut(const QString& path,const QString& saved_path){
    WindowFixture f(path);const auto original=retas::encode_cel(f.owner->data);const auto selected=f.owner->region_selection;
    f.trigger("EDIT_CUT");
    check(!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&f.owner->data.layers[0].planes[0].raster->pixel(3,2)==blue
        &&f.owner->data.layers[0].planes[1].raster->pixel(2,2)==blue&&f.owner->data.layers[1].planes[0].raster->pixel(2,2)==blue,
        "production CUT clears only mask-selected pixels at the owning layer origin");
    check(f.owner->modified()&&f.owner->can_undo()&&!f.owner->region_selection.active(),
        "production CUT clears the selection in the same undoable dirty edit");
    f.trigger("EDIT_UNDO");
    check(retas::encode_cel(f.owner->data)==original&&f.owner->region_selection.state==selected.state&&f.owner->region_selection.bounds==selected.bounds&&f.owner->region_selection.origin==selected.origin&&f.owner->region_selection.mask&&selected.mask&&f.owner->region_selection.mask->test(4,3)==selected.mask->test(4,3)&&!f.owner->can_undo(),
        "one production Undo restores cut source bytes and original mask selection");
    f.trigger("EDIT_REDO");
    check(!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&f.owner->data.layers[0].planes[0].raster->pixel(3,2)==blue
        &&!f.owner->region_selection.active(),"production Redo repeats the masked source cut and selection clear together");
    f.owner->save(paintman::native_path(saved_path));
    const auto loaded=retas::decode_cel(retas::read_file(paintman::native_path(saved_path)));
    check(!f.owner->modified()&&loaded.layers[0].common.x==3&&loaded.layers[0].common.y==-1
        &&!loaded.layers[0].planes[0].raster->pixel(2,2).a&&loaded.layers[0].planes[0].raster->pixel(3,2)==blue
        &&loaded.layers[0].planes[1].raster->pixel(2,2)==blue,
        "CUT save and reopen preserve mask holes, unselected planes and nonzero layer origin");
}
void menu_cut_reentry(const QString& path){
    WindowFixture f(path);const auto generation=f.owner->state_generation();bool called=false;
    const auto connection=QObject::connect(QApplication::clipboard(),&QClipboard::dataChanged,&f.window,[&]{
        if(called)return;called=true;
        f.owner->transact("clipboard observer edit",[](auto& data){data.layers[0].planes[0].raster->set_pixel(9,6,blue);});
        // Mirror a production Canvas edit: Document owns history, while the
        // view notification updates the window's QAction enabled state.
        f.canvas->refresh();if(f.canvas->changed)f.canvas->changed();
    });
    f.trigger("EDIT_CUT");QObject::disconnect(connection);
    check(called&&f.owner->state_generation()>generation+1&&!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a
        &&f.owner->data.layers[0].planes[0].raster->pixel(9,6)==blue,
        "clipboard notification observes completed CUT and retains its subsequent edit");
    f.trigger("EDIT_UNDO");
    check(!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&!f.owner->data.layers[0].planes[0].raster->pixel(9,6).a
        &&f.owner->can_undo(),"Undo removes observer edit while preserving the preceding CUT");
}
void menu_live_cut(const QString& path,const QString& saved_path){
    WindowFixture f(path);f.owner->begin_floating_selection_move("capture");f.owner->move_floating_selection(2,1);
    f.canvas->refresh();if(f.canvas->changed)f.canvas->changed();
    const auto live=f.owner->floating_selection();const auto selected=f.owner->region_selection;
    const auto remainder=retas::encode_cel(f.owner->data);
    f.trigger("EDIT_CUT");
    const auto* mime=dynamic_cast<const paintman::SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());
    check(mime&&mime->payload!=live&&mime->payload->capture_frame==live->capture_frame&&!f.owner->has_floating_selection()&&retas::encode_cel(f.owner->data)==remainder,
        "production live CUT exports the pending payload and clears it without source or destination writeback");
    f.trigger("EDIT_UNDO");
    check(f.owner->has_floating_selection()&&f.owner->floating_selection()->layers!=live->layers&&f.owner->floating_selection()->layers->front().planes[0].raster->pixel(2,2)==live->layers->front().planes[0].raster->pixel(2,2)
        &&f.owner->floating_selection()->delta==live->delta&&f.owner->region_selection.state==selected.state&&f.owner->region_selection.bounds==selected.bounds&&f.owner->region_selection.origin==selected.origin&&f.owner->region_selection.mask&&selected.mask&&f.owner->region_selection.mask->test(4,3)==selected.mask->test(4,3)
        &&retas::encode_cel(f.owner->data)==remainder,"production live CUT Undo restores only the floating session");
    f.trigger("EDIT_REDO");
    check(!f.owner->has_floating_selection()&&retas::encode_cel(f.owner->data)==remainder,
        "production live CUT Redo again leaves the source remainder byte-identical");
    f.owner->save(paintman::native_path(saved_path));
    const auto loaded=retas::decode_cel(retas::read_file(paintman::native_path(saved_path)));
    check(!f.owner->modified()&&!loaded.layers[0].planes[0].raster->pixel(2,2).a
        &&!loaded.layers[0].planes[0].raster->pixel(4,3).a&&loaded.layers[0].planes[0].raster->pixel(3,2)==blue,
        "live CUT save and reopen exclude discarded pixels at both positions while retaining the mask hole");
}
void menu_cut_target_reentry(const QString& path){
    WindowFixture f(path);const auto generation=f.owner->state_generation();bool called=false;
    const auto connection=QObject::connect(QApplication::clipboard(),&QClipboard::dataChanged,&f.window,[&]{
        if(called)return;called=true;f.owner->data.layers[0].current_plane=1;
        f.owner->data.layers[0].planes[0].common.flags[2]=0;f.owner->data.layers[0].planes[1].common.flags[2]=1;
    });
    f.trigger("EDIT_CUT");QObject::disconnect(connection);
    check(called&&f.owner->state_generation()>generation&&f.owner->can_undo()&&f.owner->data.layers[0].current_plane==1
        &&!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&f.owner->data.layers[0].planes[1].raster->pixel(2,2)==blue,
        "clipboard notification changes target after the atomic CUT");
}
void menu_cut_clipboard_reentry(const QString& path){
    WindowFixture f(path);const auto original=retas::encode_cel(f.owner->data);
    const auto generation=f.owner->state_generation();const auto selected=f.owner->region_selection;
    QImage replacement(3,2,QImage::Format_ARGB32);replacement.fill(qRgba(20,30,230,255));bool called=false;
    const auto connection=QObject::connect(QApplication::clipboard(),&QClipboard::dataChanged,&f.window,[&]{
        if(called)return;called=true;QApplication::clipboard()->setImage(replacement);
    });
    f.trigger("EDIT_CUT");QObject::disconnect(connection);
    check(called&&!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&f.owner->state_generation()>generation
        &&!f.owner->region_selection.active()&&f.owner->can_undo()&&f.owner->modified(),
        "OS clipboard replacement leaves completed CUT and resident holder intact");
    check(QApplication::clipboard()->image()==replacement,
        "system adapter preserves observer replacement image");
}
void menu_selection_only_cut(const QString& path){
    WindowFixture f(path);
    for(auto& plane:f.owner->data.layers[0].planes)plane.common.flags[2]=0;
    const auto original=retas::encode_cel(f.owner->data);const auto selected=f.owner->region_selection;
    QImage external(2,3,QImage::Format_ARGB32);external.fill(qRgba(20,30,230,255));QApplication::clipboard()->setImage(external);
    if(f.canvas->changed)f.canvas->changed();
    for(const auto* id:{"EDIT_COPY","EDIT_CUT"}){
        const auto* action=f.window.findChild<QAction*>(id);
        check(action&&action->isEnabled(),"native query admits visible owner independently of child selection");
    }
    check(!paintman::can_copy_selection(*f.owner)&&!paintman::prepare_selection_clipboard(*f.owner),
        "clipboard query and preparation agree on absent source targets");
    // Execute-time fallback remains a Document contract, not a normally
    // reachable enabled menu command after the admission query rejects.
    f.owner->cut_selection({});
    check(!f.owner->region_selection.active()&&f.owner->can_undo()&&!f.owner->modified()
        &&retas::encode_cel(f.owner->data)==original,"CUT without eligible planes clears only selection and preserves all source material");
    check(QApplication::clipboard()->image()==external,"selection-only CUT preserves the preexisting external clipboard image");
    f.owner->undo();
    check(f.owner->region_selection.state==selected.state&&f.owner->region_selection.bounds==selected.bounds&&f.owner->region_selection.origin==selected.origin&&f.owner->region_selection.mask&&selected.mask&&f.owner->region_selection.mask->test(4,3)==selected.mask->test(4,3)&&!f.owner->can_undo()&&!f.owner->modified()
        &&retas::encode_cel(f.owner->data)==original,"one Undo restores selection-only CUT without introducing a content edit");
    f.owner->redo();
    check(!f.owner->region_selection.active()&&!f.owner->modified()&&retas::encode_cel(f.owner->data)==original
        &&QApplication::clipboard()->image()==external,"selection-only Redo clears selection while preserving source and external clipboard");
}
void menu_cut_peer_gesture(const QString& path){
    WindowFixture f(path);f.trigger("WINDOW_NEWCELWINDOW");for(int i=0;i<3;++i)QApplication::processEvents();
    auto* active=f.window.active_canvas();check(active&&active!=f.canvas&&active->document==f.owner,"peer reentry fixture shares one document across two views");
    f.canvas->tool="BRSH";f.canvas->pressure_enabled=false;f.canvas->options.radius=1;f.canvas->options.color=blue;f.canvas->set_view_transform(1,{});
    const auto generation=f.owner->state_generation();bool called=false;
    const auto connection=QObject::connect(QApplication::clipboard(),&QClipboard::dataChanged,&f.window,[&]{
        if(called)return;called=true;
        const auto point=f.canvas->document_to_viewport().map(QPointF(5,1));
        QMouseEvent press(QEvent::MouseButtonPress,point,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(f.canvas,&press);
    });
    f.trigger("EDIT_CUT");QObject::disconnect(connection);
    check(called&&!f.canvas->document_handoff_ready()&&f.owner->state_generation()>generation&&f.owner->can_undo(),
        "clipboard notification starts peer gesture after completed CUT");
    f.canvas->cancel_gesture();
    check(!f.owner->data.layers[0].planes[0].raster->pixel(2,2).a&&f.owner->can_undo(),
        "cancelling peer gesture preserves earlier CUT and its history");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    app.setOrganizationName("PaintManContractTests");app.setApplicationName("ClipboardUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{aggregate_export_budget();masked_selected_export();plane_scope_and_offpage();live_payload_export();precision_and_failure();copy_admission();
    const auto seed=temp.filePath("clipboard.cel");retas::write_file_atomic(paintman::native_path(seed),retas::encode_cel(fixture()));
    menu_copy(seed);menu_cut(seed,temp.filePath("cut.cel"));menu_cut_reentry(seed);
    menu_live_cut(seed,temp.filePath("live-cut.cel"));menu_cut_target_reentry(seed);menu_cut_peer_gesture(seed);
    menu_cut_clipboard_reentry(seed);
    menu_selection_only_cut(seed);
    std::cout<<checks<<" clipboard UI contracts passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
