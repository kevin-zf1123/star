#include "main_window.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QDialog>
#include <QCheckBox>
#include <QComboBox>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF p){p=c.document_to_viewport().map(p);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
void key(paintman::Canvas& c,int code){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
void rect(paintman::Canvas& c,QPointF a,QPointF b){mouse(c,QEvent::MouseButtonPress,a);mouse(c,QEvent::MouseMove,b);mouse(c,QEvent::MouseButtonRelease,b);}
void setup(paintman::Canvas& c){c.resize(240,240);c.set_view_transform(1,{});c.tool="SLRC";c.error=[](QString){};}
void run(paintman::MainWindow& w,const char* id){auto* a=w.findChild<QAction*>(id);check(a&&a->isEnabled(),"selection command is registered and enabled");a->trigger();}
void vector_options(const QString& path){
    QSettings().setValue("VecselectType",0x321u);paintman::MainWindow w;w.open_file(path);drain();auto* canvas=w.active_canvas();auto owner=canvas->document;
    check(owner->application_vector_selection_flags==0x321u&&owner->region_selection.vector_flags==0x321u,"application raw startup321 remains distinct from canonical dialog encoding");
    QTimer::singleShot(0,[]{auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(d)d->reject();});run(w,"EDIT_SELECT_VECTOR_TYPE");check(QSettings().value("VecselectType").toUInt()==0x321u,"cancel preserves raw startup bits");
    QTimer::singleShot(0,[]{auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());d->findChild<QComboBox*>("vector-selection-relation")->setCurrentIndex(1);d->findChild<QCheckBox*>("vector-selection-rulers")->setChecked(true);d->accept();});run(w,"EDIT_SELECT_VECTOR_TYPE");
    check(QSettings().value("VecselectType").toUInt()==0x722u&&owner->region_selection.vector_flags==0x722u&&!owner->modified()&&!owner->can_undo(),"object options canonicalize all five native fields without artwork or history changes");
    run(w,"EDIT_SELECTALL");check(owner->region_selection.vector_flags==0x722u,"new selection inherits current application vector type");
    QTimer::singleShot(0,[]{auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());d->findChild<QComboBox*>("vector-selection-relation")->setCurrentIndex(0);d->accept();});run(w,"EDIT_SELECT_VECTOR_TYPE");check(QSettings().value("VecselectType").toUInt()==0x301u,"Point dialog apply omits preserved ruler and line-submode bits");
    owner->undo();check(owner->region_selection.vector_flags==0x301u,"selection undo retains current global vector preference");QSettings().remove("VecselectType");
}
void shared_rectangles(){
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));paintman::Canvas c(owner),peer(owner);setup(c);setup(peer);
    const retas::Rect original{2,2,4,4};c.set_selection(original);check(peer.selection()==original,"direct runtime selection is document-shared");
    const auto pixels=retas::encode_cel(owner->data);mouse(c,QEvent::MouseButtonPress,{10,10});mouse(c,QEvent::MouseMove,{20,18});
    check(c.selection()==original&&peer.selection()==original&&!owner->can_undo(),"rectangle preview never replaces committed selection before release");
    mouse(c,QEvent::MouseButtonRelease,{20,18});const retas::Rect selected{10,10,10,8};
    check(c.selection()==selected&&peer.selection()==selected&&owner->region_selection.state==retas::SelectionLayerState::Rectangle,"completed rectangle publishes to every view with state2");
    check(owner->can_undo()&&!owner->modified()&&retas::encode_cel(owner->data)==pixels,"rectangle creates selection history without modifying saved content");
    owner->undo();check(c.selection()==original&&peer.selection()==original&&!owner->can_undo()&&owner->can_redo(),"selection undo restores all views in one step");owner->redo();
    check(c.selection()==selected&&peer.selection()==selected&&!owner->modified(),"selection redo remains file-clean");
    const auto generation=owner->state_generation();mouse(c,QEvent::MouseButtonPress,{0,0});mouse(c,QEvent::MouseMove,{6,6});key(c,Qt::Key_Escape);
    check(c.selection()==selected&&owner->state_generation()==generation&&c.document_handoff_ready(),"Esc discards only rectangle preview and preserves prior shared selection/history");
    mouse(c,QEvent::MouseButtonPress,{0,0});peer.set_selection(selected);mouse(c,QEvent::MouseButtonRelease,{5,5});
    check(c.selection()==selected&&owner->state_generation()==generation&&c.document_handoff_ready(),"even a same-bounds newer selection revision invalidates a held rectangle");
    auto replacement=std::make_shared<retas::Document>(retas::make_document(32,24));replacement->set_region_selection(retas::rectangle_selection({8,8,2,2}));c.document=replacement;
    check(c.selection()==retas::Rect{8,8,2,2}&&peer.selection()==selected,"view rebind follows the new owner's selection without clearing either document");
}
void peer_settlement(){
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));paintman::Canvas brush(owner),selector(owner);setup(brush);setup(selector);brush.tool="BRSH";brush.pressure_enabled=false;brush.options.radius=1;brush.options.color=retas::Pixel::rgba8(200,20,30);
    brush.brush_tool_settings.width_px=2;brush.brush_tool_settings.pressure_on=false;
    const auto empty_preview=brush.display_cache().copy();
    mouse(brush,QEvent::MouseButtonPress,{4,4});mouse(brush,QEvent::MouseMove,{5,4});
    check(!brush.document_handoff_ready()&&!owner->data.active_plane()->raster->pixel(4,4).a&&brush.display_cache()!=empty_preview,
        "peer fixture starts with private stroke preview while source pixels remain unchanged");
    rect(selector,{10,10},{20,18});check(brush.document_handoff_ready()&&!owner->data.active_plane()->raster->pixel(4,4).a&&owner->can_undo()&&!owner->modified(),"selection begin settles peer painting before recording a selection-only history item");
    owner->undo();check(!owner->can_undo()&&!owner->region_selection.active(),"settled brush preview was not merged into selection history");
}
void page_bounds(){
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));
    owner->data.active_plane()->raster.reset();
    paintman::Canvas c(owner);setup(c);int errors{};c.error=[&](QString){++errors;};
    const auto original=retas::rectangle_selection({2,3,4,5},{7,-2},{32,24});owner->set_region_selection(original);
    rect(c,{-5,-4},{10,9});
    check(errors==0&&c.selection()==retas::Rect{0,0,10,9}&&owner->region_selection.bounds==retas::Rect{-7,2,10,9}
        &&owner->region_selection.origin==original.origin,"simple rectangle selects without an editable raster and clips in document coordinates while retaining owner point");
    owner->undo();check(owner->region_selection==original&&!owner->modified(),"clipped selection undo restores the complete translated selection");
    rect(c,{40,30},{50,40});
    check(owner->region_selection==original&&owner->can_undo()&&!owner->can_redo()&&!owner->modified(),"fully outside rectangle retains old selection but admits a new history item");
    owner->undo();check(owner->region_selection==original&&!owner->can_undo()&&owner->can_redo(),"empty-clip selection history replays independently");
}
void callbacks(){
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));auto* c=new paintman::Canvas(owner);setup(*c);QPointer<paintman::Canvas> alive(c);c->changed=[c]{delete c;};rect(*c,{2,2},{8,8});
    check(!alive&&owner->can_undo()&&!owner->modified()&&owner->region_selection.bounds==retas::Rect{2,2,6,6},"synchronous view destruction leaves committed selection and history intact");
    paintman::Canvas next(owner);setup(next);int errors{};next.error=[&](QString){++errors;};next.changed=[&]{next.changed={};mouse(next,QEvent::MouseButtonPress,{20,2});throw std::runtime_error("selection notification");};
    rect(next,{10,10},{18,18});check(errors==1&&!next.document_handoff_ready()&&owner->region_selection.bounds==retas::Rect{10,10,8,8},"throwing selection notification preserves its newly started rectangle session");
    mouse(next,QEvent::MouseButtonRelease,{25,7});owner->undo();check(owner->region_selection.bounds==retas::Rect{10,10,8,8},"new rectangle keeps an independent selection history boundary");
}
retas::RegionSelection translated_mask(const std::function<bool(int,int)>& selected){
    retas::BinaryMask mask(32,24);for(int y=0;y<24;++y)for(int x=0;x<32;++x)if(selected(x+7,y-3))mask.set(x,y);
    auto result=retas::combine_selection_mask({},retas::SelectionCombine::Replace,32,24,{0,0,32,24},mask);result.origin={7,-3};return result;
}
void raster_gesture_masks(){
    const auto ink=retas::Pixel::rgba8(210,30,70),background=retas::Pixel::rgba8(40,120,190);
    for(int depth:{32,64})for(const auto* tool:{"BRSH","PNCL","ABRS","ERAS","LINE","SHAP"}){
        auto data=retas::make_document(32,24,depth);data.layers[0].common.flags[2]=1;data.active_plane()->common.flags[2]=1;data.layers[0].common.x=3;data.layers[0].common.y=2;
        data.active_plane()->common.x=100;data.active_plane()->common.y=-200;
        const bool eraser=std::string_view(tool)=="ERAS";
        if(eraser)retas::fill_rectangle(*data.active_plane()->raster,{0,0,32,24},background);
        auto owner=std::make_shared<retas::Document>(data);
        const auto selected=translated_mask([](int x,int y){return x>=9&&x<=19&&y>=7&&y<=17&&!(x>=12&&x<=15&&y>=10&&y<=13);});
        owner->set_region_selection(selected);paintman::Canvas c(owner);setup(c);c.tool=tool;c.pressure_enabled=false;c.options.radius=5;c.options.color=ink;
        int errors{};c.error=[&](QString){++errors;};const auto before=*owner->data.active_plane()->raster;
        rect(c,{8,8},{20,16});const auto painted=*owner->data.active_plane()->raster;int changed{};
        for(int y=0;y<24;++y)for(int x=0;x<32;++x){
            const bool different=painted.pixel(x,y)!=before.pixel(x,y);changed+=different;
            check(!different||selected.contains_document(x+3,y+2),"every raster/line/shape gesture preserves holes and unselected pixels after owner translation");
        }
        check(errors==0&&changed>0&&owner->can_undo()&&owner->modified()&&owner->region_selection==selected,
            "each real raster/line/shape gesture publishes pixels and history while retaining selection");
        owner->undo();check(owner->data.active_plane()->raster->same_pixels(before)&&!owner->modified()&&!owner->can_undo()&&owner->can_redo()&&owner->region_selection==selected,
            "masked gesture undo restores all pixels and clean state in one step");
        owner->redo();check(owner->data.active_plane()->raster->same_pixels(painted)&&owner->modified()&&owner->region_selection==selected,"masked gesture redo restores actual output");
        owner->undo();const auto generation=owner->state_generation();
        mouse(c,QEvent::MouseButtonPress,{8,8});mouse(c,QEvent::MouseMove,{20,16});key(c,Qt::Key_Escape);
        check(c.document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(before)&&owner->state_generation()==generation
            &&!owner->modified()&&owner->can_redo()&&owner->region_selection==selected,"Esc cancels held masked gesture without consuming redo or changing selection");
        for(bool replace_bits:{false,true}){
            owner->set_region_selection(selected);const auto revision=owner->state_generation();const int previous_errors=errors;
            mouse(c,QEvent::MouseButtonPress,{8,8});mouse(c,QEvent::MouseMove,{14,12});
            auto replacement=selected;
            if(replace_bits)replacement=translated_mask([](int x,int y){return x==18&&y==16;});
            check(replacement.bounds==selected.bounds,"stroke replacement fixture retains the exact stored bounds");
            owner->set_region_selection(replacement);mouse(c,QEvent::MouseMove,{20,16});mouse(c,QEvent::MouseButtonRelease,{20,16});
            check(errors==previous_errors+1&&c.document_handoff_ready()&&owner->state_generation()==revision&&owner->can_redo()&&!owner->can_undo()
                &&owner->data.active_plane()->raster->same_pixels(before)&&owner->region_selection==replacement,
                "new selection revision cancels live stroke including same-bounds bit replacement and equal-value republish while preserving newer selection and redo");
        }
        const int previous_errors=errors;
        const auto empty=translated_mask([](int,int){return false;});owner->set_region_selection(empty);
        const auto empty_generation=owner->state_generation();const auto changed_flag=owner->data.active_plane()->pixels_changed;
        int notifications{};c.changed=[&]{++notifications;};c.pixels_changed=[&](const QRect&){++notifications;};
        rect(c,{8,8},{20,16});
        check(errors==previous_errors&&c.document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(before)&&owner->region_selection==empty,
            "active empty mask denies every real raster/line/shape gesture instead of permitting its bbox");
        check(owner->state_generation()==empty_generation&&!owner->modified()&&!owner->can_undo()&&owner->can_redo()
            &&owner->data.active_plane()->pixels_changed==changed_flag&&notifications==0,
            "empty raster output does not publish dirty history damage or changed notifications");
        owner->set_region_selection(translated_mask([](int x,int y){return x==30&&y==20;}));
        rect(c,{8,8},{8,8});
        check(owner->state_generation()==empty_generation&&!owner->modified()&&!owner->can_undo()&&owner->can_redo()
            &&owner->data.active_plane()->pixels_changed==changed_flag&&notifications==0&&owner->data.active_plane()->raster->same_pixels(before),
            "stroke wholly outside a nonempty mask leaves history redo dirty and notifications untouched");
    }
}
void empty_stroke_backing(){
    for(int depth:{32,64})for(const auto* tool:{"ERAS","BRSH"}){
        auto owner=std::make_shared<retas::Document>(retas::make_document(32,24,depth));
        if(std::string_view(tool)=="BRSH")retas::fill_rectangle(*owner->data.active_plane()->raster,{0,0,32,24},retas::Pixel::rgba8(12,34,56));
        paintman::Canvas c(owner);setup(c);c.tool=tool;c.options.radius=3;c.options.color=retas::Pixel::rgba8(12,34,56);
        const auto bytes=retas::encode_cel(owner->data);const auto tiles=owner->data.active_plane()->raster->tiles.size();
        const auto generation=owner->state_generation();int notices{};c.changed=[&]{++notices;};c.pixels_changed=[&](const QRect&){++notices;};
        rect(c,{12,10},{15,10});
        check(retas::encode_cel(owner->data)==bytes&&owner->data.active_plane()->raster->tiles.size()==tiles
            &&owner->state_generation()==generation&&!owner->can_undo()&&!owner->modified()&&notices==0,
            "admitted empty eraser and same-color dabs preserve native tile backing and publish no history or damage");
    }
}
void pixel_menu_masks(const QTemporaryDir& temp){
    const auto background=retas::Pixel::rgba8(40,120,190);
    for(int depth:{32,64})for(const auto* command:{"EDIT_FILL","EDIT_CLEAR"}){
        auto data=retas::make_document(32,24,depth);data.layers[0].common.x=3;data.layers[0].common.y=2;
        data.active_plane()->common.x=100;data.active_plane()->common.y=-200;
        retas::fill_rectangle(*data.active_plane()->raster,{0,0,32,24},background);
        const auto path=temp.filePath(QString("mask-%1-%2.cel").arg(depth).arg(command));
        retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"mask menu fixture opens CEL");const auto owner=c->document;
        const auto selected=translated_mask([](int x,int y){return x>=9&&x<=19&&y>=7&&y<=17&&!(x>=12&&x<=15&&y>=10&&y<=13);});
        owner->set_region_selection(selected);c->refresh();const auto before=*owner->data.active_plane()->raster;run(w,command);
        const auto after=*owner->data.active_plane()->raster;int changed{};
        for(int y=0;y<24;++y)for(int x=0;x<32;++x){const bool admitted=selected.contains_document(x+3,y+2);const bool different=after.pixel(x,y)!=before.pixel(x,y);changed+=different;
            check(different==admitted,"Fill/Clear menu changes exactly translated mask bits, preserving internal holes and child-origin metadata");
            if(admitted&&std::string_view(command)=="EDIT_CLEAR")check(after.pixel(x,y)==retas::Pixel{},"Clear menu writes transparent white at selected pixels");
        }
        check(changed>0&&owner->modified()&&owner->can_undo()&&owner->data.active_plane()->pixels_changed&&owner->region_selection==selected,"masked menu publishes dirty pixels and selection-preserving history");
        run(w,"EDIT_UNDO");check(owner->data.active_plane()->raster->same_pixels(before)&&!owner->modified()&&!owner->can_undo()&&owner->can_redo()&&owner->region_selection==selected,"menu undo restores clean pixels while retaining mask");
        run(w,"EDIT_REDO");check(owner->data.active_plane()->raster->same_pixels(after)&&owner->region_selection==selected,"menu redo restores masked result");
        run(w,"FILE_SAVE");check(!owner->modified(),"masked menu result saves through actual File Save");
        const auto reopened=retas::decode_cel(retas::read_file(paintman::native_path(path)));
        check(reopened.active_plane()->raster->same_pixels(after)&&reopened.active_plane()->raster->depth==depth,"saved CEL reparse retains masked pixels and original bit depth");
        paintman::MainWindow reopened_window;reopened_window.open_file(path);drain();auto* fresh=reopened_window.active_canvas();
        check(fresh&&fresh->document!=owner&&fresh->document->data.active_plane()->raster->same_pixels(after)
            &&!fresh->document->region_selection.active()&&!fresh->document->can_undo()&&!fresh->document->modified(),"new CEL open restores pixels into a clean document without serializing live selection or history");
        const auto empty=translated_mask([](int,int){return false;});owner->set_region_selection(empty);c->refresh();run(w,command);
        check(owner->data.active_plane()->raster->same_pixels(after)&&owner->region_selection==empty,"Fill/Clear menu honors an active empty mask");
    }
}
void fill_consumers(){
    const auto red=retas::Pixel::rgba8(255,0,0),green=retas::Pixel::rgba8(0,255,0),blue=retas::Pixel::rgba8(0,0,255);
    for(int depth:{32,64}){
        auto owner=std::make_shared<retas::Document>(retas::make_document(32,24,depth));auto& layer=owner->data.layers[0];layer.common.x=3;layer.common.y=2;
        layer.planes[0].common.x=100;layer.planes[0].common.y=-200; // retained metadata must not shift coverage
        const auto initial=translated_mask([](int x,int y){return (x==12&&y==10)||(x==13&&(y==10||y==11));});owner->set_region_selection(initial);
        paintman::Canvas c(owner);setup(c);c.tool="BKT ";c.options.color=red;c.fill_settings.active_bucket().include.mode=retas::IncludeFillMode::None;
        int errors{};c.error=[&](QString){++errors;};rect(c,{12,10},{12,10});
        auto* raster=&*owner->data.active_plane()->raster;
        check(errors==0&&raster->pixel(9,8)==red&&raster->pixel(10,8)==red&&raster->pixel(10,9)==red&&raster->pixel(9,9).a==0,
            "Bucket UI projects an asymmetric shared mask through selection and target origins, ignoring child metadata origins");
        check(owner->can_undo()&&owner->region_selection==initial,"masked Bucket publishes one pixel history item without replacing the shared selection");
        owner->undo();check(!owner->can_undo()&&owner->region_selection==initial&&owner->data.active_plane()->raster->pixel(9,8).a==0,"masked Bucket undo preserves live selection");
        owner->data.active_plane()->raster->resolution=72;const auto generation=owner->state_generation();rect(c,{12,10},{12,10});
        check(errors==1&&owner->state_generation()==generation&&owner->can_redo(),"Bucket UI rejects unsupported selection DPI mapping without consuming redo");

        auto closed=std::make_shared<retas::Document>(retas::make_document(32,24,depth));closed->data.layers[0].common.x=3;closed->data.layers[0].common.y=2;
        auto& image=*closed->data.active_plane()->raster;
        for(int x=10;x<=14;++x){image.set_pixel(x-3,7-2,green);image.set_pixel(x-3,11-2,green);}
        for(int y=7;y<=11;++y){image.set_pixel(10-3,y-2,green);image.set_pixel(14-3,y-2,green);}
        closed->set_region_selection(translated_mask([](int x,int y){return x!=12||y!=9;}));
        paintman::Canvas close(closed);setup(close);close.tool="CLFL";close.fill_settings.close_fill.pen_type=1;close.options.color=red;
        int close_errors{};close.error=[&](QString){++close_errors;};
        rect(close,{10,7},{15,12});
        check(close_errors==0&&!closed->can_undo()&&closed->data.active_plane()->raster->pixel(11-3,9-2).a==0,
            "CLFL UI cleans the translated request mask before solving rather than filling its bbox");
        closed->set_region_selection(translated_mask([](int,int){return true;}));rect(close,{10,7},{15,12});
        check(close_errors==0&&closed->can_undo()&&closed->data.active_plane()->raster->pixel(11-3,9-2)==red,"removing the selection hole allows the same CLFL UI request to fill its enclosed component");

        auto spread=std::make_shared<retas::Document>(retas::make_document(32,24,depth));spread->data.layers[0].common.x=3;spread->data.layers[0].common.y=2;
        auto& target=*spread->data.active_plane()->raster;target.set_pixel(8-3,10-2,blue);target.set_pixel(12-3,9-2,green);target.set_pixel(12-3,11-2,green);
        const auto single=translated_mask([](int x,int y){return x==12&&y==10;});spread->set_region_selection(single);
        paintman::Canvas spfl(spread);setup(spfl);spfl.tool="SPFL";spfl.fill_settings.spread_fill.pen_width_px=3;spfl.fill_settings.undo_time_seconds=10;
        rect(spfl,{8,10},{12,10});spfl.settle_for_edit();
        check(spread->can_undo()&&spread->data.active_plane()->raster->pixel(9,8)==blue&&spread->region_selection==single,
            "SPFL UI samples outside the mask and uses outside-mask neighbors while writing only translated coverage");
        spread->undo();check(spread->data.active_plane()->raster->pixel(9,8).a==0&&spread->region_selection==single,"SPFL delayed history retains the original shared mask");
        mouse(spfl,QEvent::MouseButtonPress,{8,10});mouse(spfl,QEvent::MouseMove,{12,10});
        check(!spfl.document_handoff_ready()&&spread->data.active_plane()->raster->pixel(9,8)==blue,"stale-mask fixture has a held uncommitted SPFL write");
        const auto replacement=translated_mask([](int x,int y){return x==13&&y==10;});spread->set_region_selection(replacement);mouse(spfl,QEvent::MouseMove,{13,10});
        check(spfl.document_handoff_ready()&&spread->region_selection==replacement&&!spread->can_undo()&&spread->can_redo()
            &&spread->data.active_plane()->raster->pixel(9,8).a==0,"same-bounds mask replacement cancels stale held SPFL without replacing the newer selection or redo");
    }
    auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));owner->data.layers[0].common.x=32;
    auto& image=*owner->data.active_plane()->raster;image.set_pixel(8,10,blue);image.set_pixel(12,9,green);image.set_pixel(12,11,green);
    owner->set_region_selection(retas::full_selection(32,24));paintman::Canvas c(owner);setup(c);c.tool="SPFL";c.fill_settings.spread_fill.pen_width_px=3;
    rect(c,{40,10},{44,10});c.settle_for_edit();
    check(owner->can_undo()&&owner->data.active_plane()->raster->pixel(12,10)==blue,"SPFL full-plane state bypasses selection cleanup even on an offset target beyond page bounds");
    owner->undo();c.tool="BKT ";c.options.color=red;rect(c,{44,10},{44,10});
    check(!owner->can_undo()&&owner->data.active_plane()->raster->pixel(12,10).a==0,"Bucket full-plane state still clips its worker to the stored page selection");
    auto& target=*owner->data.active_plane()->raster;
    for(int x=10;x<=14;++x){target.set_pixel(x,7,green);target.set_pixel(x,11,green);}
    for(int y=7;y<=11;++y){target.set_pixel(10,y,green);target.set_pixel(14,y,green);}
    c.tool="CLFL";c.fill_settings.close_fill.pen_type=1;rect(c,{42,7},{47,12});
    check(owner->can_undo()&&owner->data.active_plane()->raster->pixel(12,10)==red,"CLFL full-plane state bypasses cleanup on an offset target beyond the page");
    c.tool="LCOL";c.line_color_settings.pen_type=1;c.options.color=blue;rect(c,{42,7},{47,12});
    check(owner->data.active_plane()->raster->pixel(12,10)==blue,"shared CFilterTool geometry also bypasses full-plane selection cleanup for LCOL");
    auto shifted=std::make_shared<retas::Document>(retas::make_document(32,24));
    auto& shifted_image=*shifted->data.active_plane()->raster;shifted_image.set_pixel(3,10,blue);
    for(int x:{5,9}){shifted_image.set_pixel(x,9,green);shifted_image.set_pixel(x,11,green);}
    shifted->set_region_selection(retas::rectangle_selection({-7,0,15,24},{7,0}));
    paintman::Canvas translated(shifted);setup(translated);translated.tool="SPFL";translated.fill_settings.spread_fill.pen_width_px=3;
    rect(translated,{3,10},{5,10});translated.settle_for_edit();
    check(!shifted->can_undo()&&shifted->data.active_plane()->raster->pixel(5,10).a==0,"SPFL ignores negative-local state2 bounds that have no physical backing bits");
    rect(translated,{3,10},{9,10});translated.settle_for_edit();
    check(shifted->can_undo()&&shifted->data.active_plane()->raster->pixel(9,10)==blue,"SPFL still fills the physical portion of the same translated rectangle");
}
void filter_consumers(){
    const auto red=retas::Pixel::rgba8(255,0,0),blue=retas::Pixel::rgba8(0,0,255);
    const auto owner=[](int depth){auto d=std::make_shared<retas::Document>(retas::make_document(32,24,depth));d->data.layers[0].common.x=3;d->data.layers[0].common.y=2;d->data.active_plane()->common.flags[2]=1;return d;};
    const auto polygon=[](paintman::Canvas& c){for(const auto p:{QPointF{8,6},{20,6},{20,18},{8,18}}){mouse(c,QEvent::MouseButtonPress,p);mouse(c,QEvent::MouseButtonRelease,p);}key(c,Qt::Key_Return);};
    for(int depth:{32,64}){
        for(const auto* tag:{"LCOL","BLUR"}){
            auto d=owner(depth);auto& image=*d->data.active_plane()->raster;image.set_pixel(10,8,red);if(std::string_view(tag)=="LCOL")image.set_pixel(9,8,red);
            d->set_region_selection(translated_mask([](int x,int y){return x==12&&y==10;}));
            paintman::Canvas c(d);setup(c);c.tool=tag;c.options.color=blue;c.line_color_settings.pen_type=1;c.blur_tool_settings.range.pen_type=1;c.blur_tool_settings.size_px=2;
            int errors{};c.error=[&](QString){++errors;};rect(c,{8,6},{20,18});
            const auto& output=*d->data.active_plane()->raster;
            check(errors==0&&d->can_undo()&&output.pixel(9,8).a&&output.pixel(10,8)==red&&output.pixel(8,8).a==0,
                "LCOL/BLUR rectangle writes only translated mask bits while Blur reads unselected source neighbors");
            if(std::string_view(tag)=="LCOL")check(output.pixel(9,8)==blue,"masked LCOL keeps the requested color and source coverage");
        }
        auto dust=owner(depth);dust->data.active_plane()->raster->set_pixel(9,8,red);dust->data.active_plane()->raster->set_pixel(10,8,red);
        dust->set_region_selection(translated_mask([](int x,int y){return x==12&&y==10;}));paintman::Canvas duster(dust);setup(duster);duster.tool="DUST";
        duster.dust_tool_settings.range.pen_type=2;duster.dust_tool_settings.size_px=2;duster.dust_tool_settings.dust_type=0;polygon(duster);
        check(dust->can_undo()&&dust->data.active_plane()->raster->pixel(9,8).a==0&&dust->data.active_plane()->raster->pixel(10,8)==red,
            "Dust completes the full component inside the original polygon work box before applying selection coverage");
        auto volume=owner(depth);volume->data.active_plane()->raster->set_pixel(9,8,red);
        volume->set_region_selection(translated_mask([](int x,int y){return x==13&&y==10;}));paintman::Canvas width(volume);setup(width);width.tool="LVOL";
        width.line_volume_settings.range.pen_type=2;width.line_volume_settings.add_px=2;polygon(width);
        check(volume->can_undo()&&volume->data.active_plane()->raster->pixel(10,8)==red&&volume->data.active_plane()->raster->pixel(8,8).a==0,
            "LVOL polygon reads its original work box and gates only final writes with the global mask");
        for(int pen:{1,2}){
            auto empty=owner(depth);empty->data.active_plane()->raster->set_pixel(9,8,red);empty->set_region_selection(translated_mask([](int,int){return false;}));
            paintman::Canvas c(empty);setup(c);c.tool="LVOL";c.line_volume_settings.range.pen_type=pen;c.line_volume_settings.add_px=2;
            if(pen==1)rect(c,{8,6},{20,18});else polygon(c);
            check(empty->can_undo()==(pen==2)&&empty->data.active_plane()->raster->pixel(10,8).a==0,
                "empty merged rectangle suppresses the worker while empty polygon coverage retains LVOL performed history");
        }
        auto joint=owner(depth);for(int x:{8,9,14,15})joint->data.active_plane()->raster->set_pixel(x,8,red);
        joint->set_region_selection(translated_mask([](int x,int y){return y==10&&(x==12||x==17);}));
        paintman::Canvas connector(joint);setup(connector);connector.tool="JINT";connector.joint_line_settings.range.pen_type=1;connector.joint_line_settings.gap_px=10;connector.joint_line_settings.line_width_px=1;
        rect(connector,{8,6},{22,18});
        check(joint->can_undo()&&joint->data.active_plane()->raster->pixel(11,8)==red&&!joint->region_selection.contains_document(14,10),
            "JINT uses selected endpoints but may connect across unselected interior pixels");
    }
}
void filter_selection_revision(){
    for(const auto* tag:{"LCOL","BLUR","DUST","LVOL","JINT","CLFL"})for(bool replace_mask:{false,true}){
        auto owner=std::make_shared<retas::Document>(retas::make_document(32,24));owner->data.layers[0].common.flags[2]=1;owner->data.active_plane()->common.flags[2]=1;
        const auto red=retas::Pixel::rgba8(255,0,0);owner->data.active_plane()->raster->set_pixel(12,10,red);
        owner->transact("redo sentinel",[&](auto& data){data.active_plane()->raster->set_pixel(1,1,red);});owner->undo();
        const auto original=translated_mask([](int,int){return true;});owner->set_region_selection(original);
        paintman::Canvas c(owner);setup(c);c.tool=tag;c.line_color_settings.pen_type=1;c.blur_tool_settings.range.pen_type=1;c.dust_tool_settings.range.pen_type=1;
        c.line_volume_settings.range.pen_type=1;c.joint_line_settings.range.pen_type=1;c.fill_settings.close_fill.pen_type=1;
        int errors{};c.error=[&](QString){++errors;};const auto generation=owner->state_generation();mouse(c,QEvent::MouseButtonPress,{8,6});
        check(!c.document_handoff_ready(),"shared filter revision fixture begins an uncommitted rectangle");
        const auto replacement=replace_mask?translated_mask([](int x,int y){return x!=12||y!=10;}):original;
        owner->set_region_selection(replacement);mouse(c,QEvent::MouseButtonRelease,{20,18});
        check(errors==1&&c.document_handoff_ready()&&owner->state_generation()==generation&&!owner->can_undo()&&owner->can_redo()
            &&owner->region_selection==replacement&&owner->data.active_plane()->raster->pixel(12,10)==red,
            "all shared filter tools reject newer selection revisions, including equal values, without consuming redo or overwriting selection");
    }
}
void menus(const QString& path){
    paintman::MainWindow w;w.show();w.open_file(path);drain();const QPointer<paintman::Canvas> first(w.active_canvas());check(first,"selection menu fixture opens");const auto owner=first->document;
    run(w,"WINDOW_NEWCELWINDOW");drain();const QPointer<paintman::Canvas> peer(w.active_canvas());check(peer&&peer!=first&&peer->document==owner,"duplicate view shares document service");
    const auto pixels=retas::encode_cel(owner->data);run(w,"EDIT_SELECTALL");
    check(owner->region_selection.state==retas::SelectionLayerState::FullPlane&&first->selection()==peer->selection()&&peer->selection()==retas::Rect{0,0,32,24},"Select All publishes full state1 to every view");
    check(owner->can_undo()&&!owner->modified()&&retas::encode_cel(owner->data)==pixels,"Select All records history without rewriting pixels or file metadata");
    run(w,"EDIT_SELECTALL");run(w,"EDIT_UNDO");check(owner->region_selection.state==retas::SelectionLayerState::FullPlane&&owner->can_undo(),"repeated Select All is still an admitted selection history operation");
    run(w,"EDIT_UNDO");check(!first->selection()&&!peer->selection()&&!owner->can_undo()&&owner->can_redo(),"both full selections undo independently to cleared");
    const auto generation=owner->state_generation();auto* deselect=w.findChild<QAction*>("EDIT_DESELECT");
    check(deselect&&!deselect->isEnabled(),"Deselect is disabled when the shared selection service is cleared");
    deselect->trigger();check(owner->state_generation()==generation&&owner->can_redo(),"disabled Deselect preserves redo and selection history");
    run(w,"EDIT_REDO");run(w,"EDIT_DESELECT");check(!peer->selection()&&!first->selection()&&!owner->modified(),"Deselect clears the shared service without dirtying content");run(w,"EDIT_UNDO");
    check(first->selection()==retas::Rect{0,0,32,24}&&first->selection()==peer->selection(),"Deselect undo restores shared full selection");
    owner->transact("pixel",[](auto& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(255,0,0));},retas::HistorySelection::PreserveCurrent);
    peer->set_selection(retas::Rect{3,4,5,6});peer->refresh();run(w,"EDIT_UNDO");
    check(first->selection()==retas::Rect{3,4,5,6}&&first->selection()==peer->selection()&&!owner->data.active_plane()->raster->pixel(1,1).a,"pixel menu undo preserves the selection present at replay time");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManSelectionContracts");app.setApplicationName("Ui");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{shared_rectangles();peer_settlement();page_bounds();callbacks();raster_gesture_masks();empty_stroke_backing();pixel_menu_masks(temp);fill_consumers();filter_consumers();filter_selection_revision();const auto path=temp.filePath("selection.tga");retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(retas::Raster(32,24),{false,32}));menus(path);vector_options(path);
        std::cout<<checks<<" selection UI checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
