#include "main_window.hpp"
#include "io/selection_clipboard.hpp"
#include "platform_paths.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QMessageBox>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void command(paintman::MainWindow& window,const char* id){
    auto* action=window.findChild<QAction*>(id);check(action&&action->isEnabled(),(std::string("paste production QAction is enabled: ")+id).c_str());action->trigger();
}
struct Errors {
    QStringList messages;
    QTimer timer;
    Errors(){
        QObject::connect(&timer,&QTimer::timeout,[this]{
            for(auto* widget:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(widget);box&&box->isVisible()){
                messages.push_back(box->text());box->done(QMessageBox::Ok);
            }
        });timer.start(1);
    }
    void watch(paintman::Canvas& canvas){canvas.error=[this](QString text){messages.push_back(std::move(text));};}
};
retas::DocumentData source_data(int depth){
    auto data=retas::make_document(16,12,depth);data.layers[0].common.x=3;data.layers[0].common.y=2;
    data.layers[0].common.name=retas::ascii("Original high precision layer");data.layers[0].common.flags[2]=1;
    data.active_plane()->common.flags[2]=1;data.active_plane()->common.name=retas::ascii("Original plane");
    data.active_plane()->raster->set_pixel(3,3,depth==64?retas::Pixel{0x1234,0x4567,0x89ab,0xabcd}:retas::Pixel::rgba8(18,69,137,171));return data;
}
void vector_foreign_ui(const QTemporaryDir& temp){
    const auto source_path=temp.filePath("vector-source.cel"),target_path=temp.filePath("vector-target.cel");
    retas::write_file_atomic(paintman::native_path(source_path),retas_test::vector_line_fixture());
    retas::write_file_atomic(paintman::native_path(target_path),retas::encode_cel(retas::make_document(32,24,32,72)));
    Errors errors;paintman::MainWindow window;window.show();window.open_file(source_path);drain();auto* source=window.active_canvas();errors.watch(*source);
    source->document->data.layers[0].common.runtime_operable=true;source->document->data.layers[0].planes[0].common.runtime_operable=true;source->document->set_region_selection(retas::full_selection(32,24));source->refresh();const auto before=retas::encode_cel(source->document->data);QSettings().setValue("LayerPalette/CurrentPlaneOnly",1);if(source->changed)source->changed();command(window,"EDIT_COPY");QSettings().setValue("LayerPalette/CurrentPlaneOnly",0);
    const auto* holder=dynamic_cast<const paintman::SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());
    check(holder&&holder->payload&&!holder->payload->layers->front().planes[0].raster&&retas::encode_cel(source->document->data)==before,"production vector COPY exports actual immutable LC pools and leaves the source intact");
    window.open_file(target_path);drain();auto* target=window.active_canvas();errors.watch(*target);command(window,"EDIT_PASTE");
    check(errors.messages.empty()&&target->document->has_floating_selection()&&qAlpha(target->display_cache().pixel(12,8)),"production foreign vector Paste reaches typed import and Canvas floating helper");
    target->document->move_floating_selection(2,1);target->document->finalize_floating_selection();
    const auto reopened=retas::decode_cel(retas::encode_cel(target->document->data));check(reopened.layers.size()==2&&reopened.layers.back().common.resolution==72&&!retas::decode_vector_line_archive(reopened.layers.back()).lines.empty(),"foreign vector production paste saves actual retagged geometry");
    target->document->undo();check(target->document->has_floating_selection()&&target->document->data.layers.size()==1,"production vector AddLayer undo restores its floater");
}
void target_families_ui(const QTemporaryDir& temp){
    for(auto family:{0x21110001u,0x21120001u,0x21210001u,0x21220001u,0x22100001u,0x22100002u,0x40000001u,0x40000002u}){
        auto source=(family==0x22100001u||family==0x22100002u)?retas::decode_cel(retas_test::vector_paint_fixture()):retas::decode_cel(retas_test::vector_line_fixture(32,0x22100000,(family==0x40000001u||family==0x40000002u)?0x21210001u:family));
        if(family==0x22100001u||family==0x22100002u){auto a=retas::decode_vector_paint_archive(source.layers[0]);a.gradnodes.clear();a.face_high_water[3]=-1;source.layers[0].specific=retas::encode_vector_paint_archive(a);}
        auto target=family==0x40000001u?retas::decode_cel(retas_test::vector_ruler_render_fixture()):family==0x40000002u?retas_test::vector_shape_selection_fixture():source;target.active_plane()->family=family;
        const auto path=temp.filePath(QString("target-%1.cel").arg(family));retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(target));
        Errors errors;paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();errors.watch(*canvas);
        canvas->document->data.layers[0].common.runtime_operable=true;if(canvas->changed)canvas->changed();
        paintman::SelectionClipboardExport exported;auto payload=std::make_shared<retas::FloatingSelection>();payload->kind=retas::FloatingKind::General;payload->layers=std::make_shared<const std::vector<retas::Layer>>(source.layers);payload->capture_frame=payload->tight_bounds={0,0,source.base.width(),source.base.height()};exported.payload=payload;exported.image=QImage(source.base.width(),source.base.height(),QImage::Format_ARGB32);exported.image.fill(Qt::transparent);
        paintman::native_selection_clipboard()={};QApplication::clipboard()->setMimeData(new paintman::SelectionClipboardMimeData(exported,{}));drain();const auto before=retas::encode_cel(canvas->document->data);command(window,"EDIT_SELECTPASTE");
        check(errors.messages.empty()&&canvas->document->has_floating_selection()&&canvas->document->floating_selection()->target==retas::FloatingTarget{0,0},"production SELECTPASTE binds every native vector and extension target family");
        canvas->document->finalize_floating_selection();canvas->refresh();check(errors.messages.empty()&&!canvas->document->has_floating_selection(),"typed target finalization reaches actual Canvas renderer");
        if(family==0x40000001u||family==0x40000002u)check(retas::encode_cel(canvas->document->data)==before,"production extension explicit paste retains native fixed-zero execution slot");
        else check(retas::encode_cel(canvas->document->data)!=before,"production Pure/Vert/Paint target writes real persistent geometry");
    }
}
void typed_paste(const QTemporaryDir& temp,int depth,bool outside){
    const auto suffix=QString("%1-%2").arg(depth).arg(outside);
    const auto source_path=temp.filePath("source-"+suffix+".cel"),target_path=temp.filePath("target-"+suffix+".cel");
    const auto saved_path=temp.filePath("saved-"+suffix+".cel");
    retas::write_file_atomic(paintman::native_path(source_path),retas::encode_cel(source_data(depth)));
    retas::write_file_atomic(paintman::native_path(target_path),retas::encode_cel(retas::make_document(outside?4:32,outside?3:24)));
    Errors errors;paintman::MainWindow window;window.show();window.open_file(source_path);drain();
    auto* source_view=window.active_canvas();check(source_view,"typed Paste fixture opens source document");errors.watch(*source_view);
    const auto source=source_view->document;source->set_region_selection(retas::rectangle_selection({5,4,4,3},{},{16,12}));source_view->refresh();
    const auto original=retas::encode_cel(source->data);const auto source_generation=source->state_generation();
    const auto precise=source->data.active_plane()->raster->pixel(3,3);
    command(window,"EDIT_COPY");
    const QPointer<QMimeData> holder=const_cast<QMimeData*>(QApplication::clipboard()->mimeData());
    const auto* typed=dynamic_cast<const paintman::SelectionClipboardMimeData*>(holder.data());
    check(typed&&typed->source_document.lock()==source&&typed->payload&&typed->payload->layers->front().planes[0].raster->pixel(3,3)==precise,
        "production COPY retains original owner and exact RGBA payload independently of the system image");
    const auto payload=typed->payload;
    command(window,"EDIT_PASTE");
    check(errors.messages.empty()&&source->state_generation()>source_generation&&source->can_undo()&&source->has_floating_selection()&&retas::encode_cel(source->data)==original,
        "same-document typed Paste imports resident payload with independent history");source->undo();
    // The rest of this case exercises the explicit external MIME adapter.
    paintman::native_selection_clipboard()={};
    errors.messages.clear();
    window.open_file(target_path);drain();auto* target_view=window.active_canvas();check(target_view&&target_view!=source_view,"typed Paste opens a separate target Canvas");errors.watch(*target_view);
    const auto target=target_view->document;const auto before=retas::encode_cel(target->data);
    const auto old_selection=retas::rectangle_selection({0,0,1,1},{},{outside?4:32,outside?3:24});target->set_region_selection(old_selection);target_view->refresh();
    command(window,"EDIT_PASTE");
    check(errors.messages.empty()&&target->has_floating_selection()&&target->data.layers.size()==1&&retas::encode_cel(target->data)==before,
        "cross-document typed Paste creates only live floating content without inserting or modifying target layers");
    const auto live=target->floating_selection();const retas::Rect expected_frame=outside?retas::Rect{0,0,4,3}:retas::Rect{5,4,4,3};
    check(!live->same_document_source&&!live->sources&&live->delta==std::array<int,2>{}&&live->capture_frame==expected_frame
        &&target->region_selection.state==retas::SelectionLayerState::Rectangle&&target->region_selection.bounds==expected_frame,
        "plain Paste retains an in-page source frame or rebases an outside frame to zero with foreign membership");
    const QPoint original_position=outside?QPoint(1,1):QPoint(6,5);
    check(qAlpha(target_view->display_cache().pixel(original_position))>0&&live->layers->front().planes[0].raster->pixel(3,3)==precise,
        "Canvas renders the foreign payload while its internal 32/64-bit color remains exact");
    command(window,"EDIT_UNDO");
    check(!target->has_floating_selection()&&!target->can_undo()&&target->region_selection==old_selection
        &&retas::encode_cel(target->data)==before,"one production Undo removes pasted floating content and restores prior selection");
    command(window,"EDIT_REDO");
    check(target->has_floating_selection()&&target->floating_selection()->layers==live->layers
        &&target->floating_selection()->capture_frame==expected_frame&&target->data.layers.size()==1,
        "one production Redo restores the floating payload and source frame without premature topology");
    target->move_floating_selection(2,1,[&](const auto& data,auto floating){target_view->validate_floating_preview(data,std::move(floating));});target_view->refresh();
    const auto moved=target->floating_selection();
    check(moved->delta==std::array<int,2>{2,1}&&qAlpha(target_view->display_cache().pixel(original_position+QPoint(2,1)))>0,
        "foreign live movement routes through real Canvas preview before finalization");
    target->save(paintman::native_path(saved_path));
    const auto loaded=retas::decode_cel(retas::read_file(paintman::native_path(saved_path)));
    const auto& layer=loaded.layers.back();
    check(!target->has_floating_selection()&&!target->modified()&&loaded.layers.size()==2
        &&layer.common.x==(outside?0:5)&&layer.common.y==(outside?-1:3)
        &&layer.planes[0].raster->depth==depth&&layer.planes[0].raster->pixel(3,3)==precise,
        "save settles typed Paste as a final appended layer retaining live position, original depth and exact RGBA");
    check(layer.common.name==payload->layers->front().common.name&&layer.planes[0].common.name==payload->layers->front().planes[0].common.name
        &&loaded.layers.front().planes[0].raster->tiles.empty(),"final typed layer keeps source names and leaves the original target layer intact");
    check(holder&&QApplication::clipboard()->mimeData()==holder&&dynamic_cast<const paintman::SelectionClipboardMimeData*>(holder.data())->payload==payload
        &&payload->layers->front().planes[0].raster->pixel(3,3)==precise&&retas::encode_cel(source->data)==original
        &&source->state_generation()>source_generation&&!source->can_undo(),"Paste, movement and save leave source artwork and the reusable clipboard holder unchanged");
    check(errors.messages.empty(),"supported typed Paste lifecycle emits no unexpected UI errors");
}
void external_image_bridge(const QTemporaryDir& temp){
    const auto path=temp.filePath("external-target.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(12,8)));
    Errors errors;paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"external image target opens");errors.watch(*canvas);
    QImage image(3,2,QImage::Format_ARGB32);image.fill(qRgba(10,30,240,128));QApplication::clipboard()->setImage(image);
    command(window,"EDIT_PASTE");
    check(errors.messages.empty()&&!canvas->document->has_floating_selection()&&canvas->document->data.layers.size()==2
        &&canvas->document->data.layers.back().planes[0].raster->pixel(1,1)==retas::Pixel::rgba8(10,30,240,128),
        "external QImage retains the explicit 32-bit image bridge alongside typed Paste");
    command(window,"EDIT_UNDO");check(canvas->document->data.layers.size()==1&&!canvas->document->can_undo(),"external image bridge still adds one undoable layer");
}
void targeted_ui(const QTemporaryDir& temp){
    auto source=source_data(32);auto target=retas::make_document(32,24);target.layers[0].family=0x11000800;target.active_plane()->family=0x12100001;
    const auto source_path=temp.filePath("targeted-source.cel"),target_path=temp.filePath("targeted-destination.cel");retas::write_file_atomic(paintman::native_path(source_path),retas::encode_cel(source));retas::write_file_atomic(paintman::native_path(target_path),retas::encode_cel(target));
    Errors errors;paintman::MainWindow window;window.show();window.open_file(source_path);drain();auto* source_view=window.active_canvas();errors.watch(*source_view);source_view->document->set_region_selection(retas::rectangle_selection({5,4,4,3}));source_view->refresh();command(window,"EDIT_COPY");
    window.open_file(target_path);drain();auto* canvas=window.active_canvas();errors.watch(*canvas);const auto owner=canvas->document;const auto before=retas::encode_cel(owner->data);command(window,"EDIT_SELECTPASTE");
    check(errors.messages.empty()&&owner->has_floating_selection()&&owner->floating_selection()->kind==retas::FloatingKind::TargetedPaintMono&&owner->floating_selection()->target==retas::FloatingTarget{0,0},"production SelectPaste binds current121 PaintMono and flattens General source");
    check(qAlpha(canvas->display_cache().pixel(6,5))>0,"TargetedPaintMono helper appears in the real Canvas preview");
    owner->move_floating_selection(2,1,[&](const auto& d,auto f){canvas->validate_floating_preview(d,std::move(f));});owner->finalize_floating_selection();canvas->refresh();
    check(owner->data.layers.size()==1&&owner->data.active_plane()->raster->pixel(8,6).a,"SelectPaste movement writes only the bound current plane");
    owner->undo();check(owner->has_floating_selection()&&retas::encode_cel(owner->data)==before,"SelectPaste finalization undo restores original target and live binding");
    check(errors.messages.empty(),"SelectPaste emits no UI error on its admitted target");
    for(bool plane_hidden:{false,true}){auto hidden=target;if(plane_hidden)hidden.active_plane()->common.flags[1]=0;else hidden.layers[0].common.flags[1]=0;
        const auto path=temp.filePath(plane_hidden?"targeted-hidden-plane.cel":"targeted-hidden-owner.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(hidden));window.open_file(path);drain();
        const auto* action=window.findChild<QAction*>("EDIT_SELECTPASTE");check(action&&!action->isEnabled(),"SelectPaste production query disables hidden owner or plane before typed execution");}
}
void foreign_copy_chain(const QTemporaryDir& temp,int depth){
    const auto suffix=QString::number(depth);const auto source_path=temp.filePath("chain-source-"+suffix+".cel");
    const auto second_path=temp.filePath("chain-second-"+suffix+".cel"),third_path=temp.filePath("chain-third-"+suffix+".cel");
    retas::write_file_atomic(paintman::native_path(source_path),retas::encode_cel(source_data(depth)));
    for(const auto& path:{second_path,third_path})retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(32,24)));
    Errors errors;paintman::MainWindow window;window.show();window.open_file(source_path);drain();auto* source_view=window.active_canvas();
    check(source_view,"foreign COPY chain opens original source");errors.watch(*source_view);const auto source=source_view->document;
    source->set_region_selection(retas::rectangle_selection({5,4,4,3},{},{16,12}));source_view->refresh();
    const auto source_bytes=retas::encode_cel(source->data);const auto precise=source->data.active_plane()->raster->pixel(3,3);
    command(window,"EDIT_COPY");window.open_file(second_path);drain();auto* second_view=window.active_canvas();
    check(second_view&&second_view!=source_view,"foreign COPY chain opens second document");errors.watch(*second_view);const auto second=second_view->document;
    command(window,"EDIT_PASTE");check(second->has_floating_selection(),"foreign COPY chain imports its first floating payload");
    second->move_floating_selection(2,1);second_view->refresh();
    const auto moved=second->floating_selection();const auto generation=second->state_generation();const auto selected=second->region_selection;
    const auto second_bytes=retas::encode_cel(second->data);
    check(paintman::can_copy_selection(*second),"supported foreign floating payload admits allocation-free COPY query");
    command(window,"EDIT_COPY");
    const QPointer<QMimeData> holder=const_cast<QMimeData*>(QApplication::clipboard()->mimeData());
    const auto* typed=dynamic_cast<const paintman::SelectionClipboardMimeData*>(holder.data());
    check(typed&&typed->payload!=moved&&typed->payload->capture_frame==moved->capture_frame&&typed->payload->delta==std::array<int,2>{}
        &&typed->payload->layers->front().planes[0].raster->pixel(3,3)==precise,
        "foreign live COPY clones exact WORD payload and raw frames while omitting live delta");
    check(second->floating_selection()==moved&&second->state_generation()==generation&&second->region_selection==selected
        &&retas::encode_cel(second->data)==second_bytes&&retas::encode_cel(source->data)==source_bytes,
        "foreign COPY creates no source mutation, settlement, selection change or history generation");
    window.open_file(third_path);drain();auto* third_view=window.active_canvas();
    check(third_view&&third_view!=second_view,"foreign COPY chain opens third document");errors.watch(*third_view);const auto third=third_view->document;
    command(window,"EDIT_PASTE");check(third->has_floating_selection(),"third document consumes the recopied foreign holder");
    const auto imported=third->floating_selection();
    // Native holder export does not bake live delta. Every fresh plain
    // import resets delta to zero, while the copied live session stays moved.
    check(imported->delta==std::array<int,2>{}&&imported->capture_frame==moved->capture_frame
        &&imported->layers->front().planes[0].raster->depth==depth&&imported->layers->front().planes[0].raster->pixel(3,3)==precise
        &&qAlpha(third_view->display_cache().pixel(6,5))>0,
        "third plain Paste retains high-depth content and source frame while starting its own zero-delta session");
    check(holder&&QApplication::clipboard()->mimeData()==holder&&second->floating_selection()==moved
        &&moved->delta==std::array<int,2>{2,1}&&second->state_generation()==generation
        &&retas::encode_cel(source->data)==source_bytes&&retas::encode_cel(second->data)==second_bytes&&errors.messages.empty(),
        "repeated foreign Paste preserves the holder and both earlier source documents");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    app.setOrganizationName("PaintManContractTests");app.setApplicationName("ClipboardPasteUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{for(int depth:{32,64})for(bool outside:{false,true})typed_paste(temp,depth,outside);external_image_bridge(temp);
        for(int depth:{32,64})foreign_copy_chain(temp,depth);targeted_ui(temp);vector_foreign_ui(temp);target_families_ui(temp);
        std::cout<<checks<<" clipboard paste UI checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
