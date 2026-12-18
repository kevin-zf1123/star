#include "canvas/canvas.hpp"
#include "retas/raster_stroke_session.hpp"
#include <QApplication>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QThread>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF local,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    const auto point=canvas.document_to_viewport().map(local);
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
    QApplication::sendEvent(&canvas,&event);
}
void tablet(paintman::Canvas& canvas,QPointingDevice& device,QEvent::Type type,QPointF local,double pressure){
    const auto point=canvas.document_to_viewport().map(local);
    QTabletEvent event(type,&device,point,point,pressure,0,0,0,0,0,Qt::NoModifier,
        type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
    QApplication::sendEvent(&canvas,&event);
}
void setup(paintman::Canvas& canvas){canvas.resize(160,100);canvas.set_view_transform(1,{});canvas.tool="BRSH";canvas.brush_tool_settings.width_px=3;canvas.options.color=retas::Pixel::rgba8(255,0,0);}
void buttons(paintman::Canvas& canvas,QEvent::Type type,QPointF local,Qt::MouseButton button,Qt::MouseButtons held){
    const auto point=canvas.document_to_viewport().map(local);
    QMouseEvent event(type,point,point,point,button,held,Qt::NoModifier);
    QApplication::sendEvent(&canvas,&event);
}
}
int main(int argc,char** argv){QApplication application(argc,argv);try{
    using namespace retas;
    auto owner=std::make_shared<Document>(make_document(64,40));paintman::Canvas canvas(owner);setup(canvas);
    int errors=0,commits=0,notifications=0;canvas.error=[&](QString){++errors;};canvas.changed=[&]{++commits;};canvas.pixels_changed=[&](QRect){++notifications;};
    const auto original=*owner->data.active_plane()->raster;const auto original_cache=canvas.display_cache().copy();
    for(const char* tag:{"PNCL","BRSH","ABRS","ERAS"})for(int depth:{32,64})for(int secondary:{0,1,2}){
        auto data=make_document(64,40,depth);data.active_plane()->common.flags[2]=1;
        if(std::string_view(tag)=="ERAS")fill_rectangle(*data.active_plane()->raster,{0,0,64,40},Pixel::rgba8(255,0,0));
        auto doc=std::make_shared<Document>(std::move(data));paintman::Canvas view(doc);setup(view);view.tool=tag;
        view.airbrush_tool_settings.width_px=3;view.eraser_tool_settings.width_px=3;
        // The cancellation witness needs a scrollable native viewport; fitting
        // artwork correctly clamps middle-Hand movement to zero.
        if(secondary==2)view.set_zoom(4);
        int failures=0;view.error=[&](QString){++failures;};
        const auto initial=*doc->data.active_plane()->raster;
        mouse(view,QEvent::MouseButtonPress,{10,10});mouse(view,QEvent::MouseMove,{20,10});
        if(secondary==0){
            buttons(view,QEvent::MouseButtonPress,{35,10},Qt::RightButton,Qt::LeftButton|Qt::RightButton);
            buttons(view,QEvent::MouseButtonRelease,{35,10},Qt::RightButton,Qt::LeftButton);
            check(!view.document_handoff_ready()&&!doc->can_undo()&&doc->data.active_plane()->raster->same_pixels(initial),"secondary release cannot finish or publish the primary raster stroke");
            mouse(view,QEvent::MouseButtonRelease,{20,10});
            check(doc->can_undo()&&view.document_handoff_ready()&&failures==0,"primary release commits after ignored secondary release");
            check(doc->data.active_plane()->raster->pixel(30,10)==initial.pixel(30,10),"secondary release position never enters the stroke tail");
        }else{
            buttons(view,QEvent::MouseButtonPress,{20,10},Qt::MiddleButton,Qt::LeftButton|Qt::MiddleButton);
            if(secondary==2)buttons(view,QEvent::MouseMove,{25,10},Qt::NoButton,Qt::LeftButton|Qt::MiddleButton);
            buttons(view,QEvent::MouseButtonRelease,{20,10},Qt::LeftButton,Qt::MiddleButton);
            check(doc->can_undo()==(secondary==1),"primary release is processed while middle-button pan is held");
            buttons(view,QEvent::MouseButtonRelease,{20,10},Qt::MiddleButton,Qt::NoButton);
            check(view.document_handoff_ready()&&failures==(secondary==2),"pan release leaves no orphaned raster session");
            if(secondary==2)check(doc->data.active_plane()->raster->same_pixels(initial)&&!doc->modified(),"changed viewport cancels the stroke without pixels or history");
        }
    }
    mouse(canvas,QEvent::MouseButtonPress,{10,10});mouse(canvas,QEvent::MouseMove,{20,10});
    check(owner->data.active_plane()->raster->same_pixels(original)&&!owner->modified()&&!owner->can_undo(),"live stroke remains scratch-only without dirty or history");
    check(canvas.display_cache()!=original_cache&&!canvas.document_handoff_ready(),"live scratch is visible and owns gesture");
    check(notifications==0&&commits==0,"preview does not publish document notifications");
    canvas.cancel_gesture();
    check(canvas.display_cache()==original_cache&&canvas.document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(original),"cancel restores preview while preserving live document");
    mouse(canvas,QEvent::MouseButtonPress,{10,10});mouse(canvas,QEvent::MouseMove,{20,10});mouse(canvas,QEvent::MouseButtonRelease,{20,10});
    check(errors==0&&owner->modified()&&owner->can_undo()&&commits==1&&notifications==1,"release atomically commits one stroke and one notification");
    const auto painted=*owner->data.active_plane()->raster;
    owner->undo();canvas.refresh();check(owner->data.active_plane()->raster->same_pixels(original)&&owner->can_redo(),"undo restores source and exposes redo");
    mouse(canvas,QEvent::MouseButtonPress,{30,10});mouse(canvas,QEvent::MouseMove,{40,10});canvas.cancel_gesture();
    check(owner->can_redo()&&!owner->can_undo()&&!owner->modified(),"cancel does not consume redo or dirty state");
    owner->redo();canvas.refresh();check(owner->data.active_plane()->raster->same_pixels(painted),"redo restores committed pixels");
    const auto generation=owner->state_generation();const auto prior_commits=commits;
    mouse(canvas,QEvent::MouseButtonPress,{10,10});mouse(canvas,QEvent::MouseMove,{20,10});mouse(canvas,QEvent::MouseButtonRelease,{20,10});
    check(owner->state_generation()==generation&&commits==prior_commits,"same-valued stroke does not append history");
    const auto saved=encode_cel(owner->data);const auto restored=decode_cel(saved);
    check(restored.active_plane()->raster->same_pixels(painted),"committed stroke survives CEL save/reopen");

    auto mask=std::make_shared<BinaryMask>(64,40);mask->set(10,20);mask->set(12,20);
    RegionSelection region;region.state=SelectionLayerState::Mask;region.bounds={10,20,3,1};region.mask=mask;region.carrier_size={64,40};
    owner->set_region_selection(region);
    canvas.brush_tool_settings.width_px=7;
    mouse(canvas,QEvent::MouseButtonPress,{11,20});mouse(canvas,QEvent::MouseButtonRelease,{11,20});
    check(owner->data.active_plane()->raster->pixel(10,20).a&&owner->data.active_plane()->raster->pixel(12,20).a&&!owner->data.active_plane()->raster->pixel(11,20).a,"production route consumes mask holes");
    const auto masked=*owner->data.active_plane()->raster;
    mouse(canvas,QEvent::MouseButtonPress,{11,20});mouse(canvas,QEvent::MouseMove,{13,20});
    owner->set_region_selection(rectangle_selection({30,20,1,1}));
    mouse(canvas,QEvent::MouseButtonRelease,{13,20});
    check(owner->data.active_plane()->raster->same_pixels(masked)&&owner->region_selection.bounds==Rect{30,20,1,1}&&canvas.document_handoff_ready(),"selection replacement cancels scratch without restoring stale selection");
    owner->set_region_selection(cleared_selection());
    mouse(canvas,QEvent::MouseButtonPress,{30,20});mouse(canvas,QEvent::MouseMove,{40,20});
    owner->transact("external",[](DocumentData& data){data.active_plane()->raster->set_pixel(60,30,Pixel::rgba8(0,255,0));data.active_plane()->pixels_changed=true;});
    mouse(canvas,QEvent::MouseButtonRelease,{40,20});
    check(owner->data.active_plane()->raster->pixel(60,30)==Pixel::rgba8(0,255,0)&&!owner->data.active_plane()->raster->pixel(35,20).a,"generation change preserves external edit and discards old scratch");

    const auto before_unsupported=*owner->data.active_plane()->raster;
    canvas.brush_tool_settings.sampling_on=true;
    mouse(canvas,QEvent::MouseButtonPress,{30,30});mouse(canvas,QEvent::MouseButtonRelease,{30,30});
    check(!owner->data.active_plane()->raster->same_pixels(before_unsupported)&&canvas.document_handoff_ready(),"sampled profile materializes a curve-backed raster stroke");
    canvas.brush_tool_settings.sampling_on=false;
    auto repeat_owner=std::make_shared<Document>(make_document(64,40));paintman::Canvas repeat_canvas(repeat_owner);setup(repeat_canvas);
    repeat_canvas.tool="ABRS";repeat_canvas.airbrush_tool_settings.width_px=6;repeat_canvas.airbrush_tool_settings.stationary_repeat=true;
    repeat_canvas.options.color=Pixel::rgba8(255,0,0,128);
    mouse(repeat_canvas,QEvent::MouseButtonPress,{15,15});mouse(repeat_canvas,QEvent::MouseMove,{16,15});
    const auto before_repeat=repeat_canvas.display_cache().copy();
    mouse(repeat_canvas,QEvent::MouseMove,{16,15});
    check(repeat_canvas.display_cache()==before_repeat,"same-point move suppresses repeat during first100ms");
    QThread::msleep(110);mouse(repeat_canvas,QEvent::MouseMove,{16,15});
    check(repeat_canvas.display_cache()!=before_repeat&&!repeat_owner->modified(),"elapsed same-point event advances Airbrush scratch without premature commit");
    mouse(repeat_canvas,QEvent::MouseButtonRelease,{16,15});
    check(repeat_owner->modified()&&repeat_canvas.document_handoff_ready(),"stationary Airbrush profile commits through production session");

    auto frozen_owner=std::make_shared<Document>(make_document(64,40));paintman::Canvas frozen_canvas(frozen_owner);setup(frozen_canvas);
    RasterStrokeTargetContext ordinary;ordinary.plane_family=0x10000001u;
    RasterStrokeSession frozen_expected(*frozen_owner->data.active_plane()->raster,configure_raster_stroke(frozen_canvas.brush_tool_settings,ordinary),frozen_canvas.options.color);
    frozen_expected.begin({10,10});frozen_expected.append({20,10});frozen_expected.finish({20,10});
    mouse(frozen_canvas,QEvent::MouseButtonPress,{10,10});
    frozen_canvas.brush_tool_settings.width_px=30;frozen_canvas.options.color=Pixel::rgba8(0,0,255);
    mouse(frozen_canvas,QEvent::MouseMove,{20,10});mouse(frozen_canvas,QEvent::MouseButtonRelease,{20,10});
    check(frozen_owner->data.active_plane()->raster->same_pixels(frozen_expected.raster()),"active stroke freezes typed width and foreground color");
    auto admitted=*frozen_owner->data.active_plane()->raster;
    auto* gate_plane=frozen_owner->data.active_plane();gate_plane->family=0x12100001u;
    mouse(frozen_canvas,QEvent::MouseButtonPress,{40,20});mouse(frozen_canvas,QEvent::MouseButtonRelease,{40,20});
    check(!gate_plane->raster->same_pixels(admitted)&&frozen_canvas.document_handoff_ready(),"decoded color child family accepts native raster stroke");
    gate_plane=frozen_owner->data.active_plane();admitted=*gate_plane->raster;
    gate_plane->family=0x10000001u;gate_plane->raster->resolution=72;
    mouse(frozen_canvas,QEvent::MouseButtonPress,{40,20});mouse(frozen_canvas,QEvent::MouseButtonRelease,{40,20});
    check(gate_plane->raster->tiles==admitted.tiles&&frozen_canvas.document_handoff_ready(),"mixed-DPI target fails before painting");
    gate_plane->raster->resolution=144;gate_plane->common.resolution=72;
    for(const auto* tag:{"BRSH","ABRS","PNCL"}){
        frozen_canvas.tool=tag;
        mouse(frozen_canvas,QEvent::MouseButtonPress,{40,20});mouse(frozen_canvas,QEvent::MouseButtonRelease,{40,20});
        check(gate_plane->raster->tiles==admitted.tiles&&frozen_canvas.document_handoff_ready(),"plane metadata DPI mismatch rejects every shared raster stroke tool before writing");
    }
    frozen_canvas.tool="BRSH";gate_plane->common.resolution=144;gate_plane->common.flags[1]=0;
    mouse(frozen_canvas,QEvent::MouseButtonPress,{40,20});mouse(frozen_canvas,QEvent::MouseButtonRelease,{40,20});
    check(gate_plane->raster->same_pixels(admitted)&&frozen_canvas.document_handoff_ready(),"native visibility guard is enforced on current plane");

    // Compare the production tablet adapter with the core's explicit LUT inputs.
    auto tablet_owner=std::make_shared<Document>(make_document(64,40,64));paintman::Canvas stylus_canvas(tablet_owner);setup(stylus_canvas);
    stylus_canvas.brush_tool_settings.width_px=8;stylus_canvas.brush_tool_settings.pressure_on=true;stylus_canvas.brush_tool_settings.pressure_on_opacity=true;
    QPointingDevice pen("contract pen",42,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
    RasterStrokeTargetContext target;target.plane_family=0x10000001u;
    auto runtime=configure_raster_stroke(stylus_canvas.brush_tool_settings,target);
    RasterStrokeSession expected(*tablet_owner->data.active_plane()->raster,runtime,stylus_canvas.options.color);
    expected.begin({10,10},127.0/255);expected.append({25,10},191.0/255);expected.finish({30,10},191.0/255);
    tablet(stylus_canvas,pen,QEvent::TabletPress,{10,10},0.5);tablet(stylus_canvas,pen,QEvent::TabletMove,{25,10},0.75);tablet(stylus_canvas,pen,QEvent::TabletRelease,{30,10},0);
    check(tablet_owner->data.active_plane()->raster->same_pixels(expected.raster()),"tablet width and opacity pressure gates consume the 255-step LUT and core release tail");
    check(tablet_owner->can_undo()&&stylus_canvas.document_handoff_ready(),"tablet release closes transaction");
    for(const auto* tag:{"BRSH","ABRS"}){
        auto live=std::make_shared<Document>(make_document(64,40,64));paintman::Canvas view(live);setup(view);view.tool=tag;
        view.brush_tool_settings.width_px=8;view.brush_tool_settings.pressure_on=true;
        view.airbrush_tool_settings.width_px=8;view.airbrush_tool_settings.pressure_on=true;view.airbrush_tool_settings.pressure_on_opacity=true;
        const RasterStrokeSettings& selected=std::string_view(tag)=="BRSH"?static_cast<const RasterStrokeSettings&>(view.brush_tool_settings):view.airbrush_tool_settings;
        RasterStrokeSession reference(*live->data.active_plane()->raster,configure_raster_stroke(selected,target),view.options.color);
        view.pressure_setting->table.fill(73);reference.begin_raw_pressure({10,10},.5,*view.pressure_setting,PressureInputSource::Tablet);
        tablet(view,pen,QEvent::TabletPress,{10,10},.5);
        view.pressure_setting->table.fill(201);reference.append_raw_pressure({25,10},.75,*view.pressure_setting,PressureInputSource::Tablet);reference.finish_raw_pressure({30,10},.75,*view.pressure_setting,PressureInputSource::Tablet);
        tablet(view,pen,QEvent::TabletMove,{25,10},.75);tablet(view,pen,QEvent::TabletRelease,{30,10},0);
        check(live->data.active_plane()->raster->same_pixels(reference.raster()),"production Brush/Airbrush reads current global LUT per tablet event");
        const auto saved_pixels=*live->data.active_plane()->raster;live->undo();live->redo();check(live->data.active_plane()->raster->same_pixels(saved_pixels),"custom pressure pixels survive Undo/Redo");
        check(decode_cel(encode_cel(live->data)).active_plane()->raster->same_pixels(saved_pixels),"custom pressure pixels survive native save/reopen");
        auto mouse_owner=std::make_shared<Document>(make_document(64,40,64));paintman::Canvas mouse_view(mouse_owner);setup(mouse_view);mouse_view.tool=tag;mouse_view.brush_tool_settings=view.brush_tool_settings;mouse_view.airbrush_tool_settings=view.airbrush_tool_settings;mouse_view.pressure_setting->table.fill(0);
        RasterStrokeSession mouse_reference(*mouse_owner->data.active_plane()->raster,configure_raster_stroke(selected,target),mouse_view.options.color);mouse_reference.begin({10,10},1);mouse_reference.append({25,10},1);mouse_reference.finish({30,10},1);
        mouse(mouse_view,QEvent::MouseButtonPress,{10,10});mouse(mouse_view,QEvent::MouseMove,{25,10});mouse(mouse_view,QEvent::MouseButtonRelease,{30,10});
        check(mouse_owner->data.active_plane()->raster->same_pixels(mouse_reference.raster()),"mouse bypasses zero LUT and retains literal full pressure");
    }
    for(int depth:{32,64}){
        auto pencil_owner=std::make_shared<Document>(make_document(64,40,depth));paintman::Canvas pencil_canvas(pencil_owner);setup(pencil_canvas);pencil_canvas.tool="PNCL";
        // Deliberately unusable brush settings must never reach Pencil.
        pencil_canvas.brush_tool_settings.sampling_on=true;pencil_canvas.brush_tool_settings.mask_mode_raw=3;
        pencil_canvas.brush_tool_settings.width_px=200;pencil_canvas.fill_settings.use_mm_for_tools=1;pencil_canvas.options.radius=100;
        mouse(pencil_canvas,QEvent::MouseButtonPress,{8,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{8,9});
        const auto ordinary=*pencil_owner->data.active_plane()->raster;
        int count=0;for(int y=0;y<40;++y)for(int x=0;x<64;++x)count+=ordinary.pixel(x,y).a!=0;
        check(count==1&&ordinary.pixel(8,9)==Pixel::rgba8(255,0,0),"PNCL ignores Brush profile/unit/radius and draws one pixel");
        mouse(pencil_canvas,QEvent::MouseButtonPress,{8,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{8,9});
        check(pencil_owner->data.active_plane()->raster->pixel(8,9)==Pixel{},"same-color PNCL release copies the erase token rather than its preview marker");
        pencil_owner->undo();pencil_canvas.refresh();
        const auto prior=pencil_owner->state_generation();
        mouse(pencil_canvas,QEvent::MouseButtonPress,{8,9},Qt::ShiftModifier);mouse(pencil_canvas,QEvent::MouseButtonRelease,{8,9},Qt::ShiftModifier);
        check(pencil_owner->state_generation()==prior&&pencil_owner->can_redo(),"Shift bypass keeps same-colored Pencil click unchanged and preserves redo");
        auto& pencil_plane=*pencil_owner->data.active_plane();pencil_plane.common.flags[4]=1;
        pencil_plane.common.color=0xffffFFFF00000000ull; // packed64 opaque blue
        mouse(pencil_canvas,QEvent::MouseButtonPress,{12,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{12,9});
        check(pencil_owner->data.active_plane()->raster->pixel(12,9)==Pixel::rgba8(255,0,0),"PNCL fixed plane color seeds preview without replacing its captured final color");
        const auto encoded=encode_cel(pencil_owner->data);const auto loaded=decode_cel(encoded);
        check(loaded.active_plane()->raster->same_pixels(*pencil_owner->data.active_plane()->raster),"PNCL seed and fixed-color output survive CEL save/reopen");
        // Truncation chooses x8 as initial pixel, though the lower walker rounds
        // x8.75 to the emitted x9. That selection must not be conflated.
        pencil_owner->data.active_plane()->common.flags[4]=0;
        mouse(pencil_canvas,QEvent::MouseButtonPress,{8.75,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{8.75,9});
        check(pencil_owner->data.active_plane()->raster->pixel(9,9)==Pixel{},"PNCL initial lookup truncates independently from sampled-point rounding");
        const auto before_outside=*pencil_owner->data.active_plane()->raster;
        mouse(pencil_canvas,QEvent::MouseButtonPress,{-1,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{-1,9});
        check(pencil_owner->data.active_plane()->raster->same_pixels(before_outside)&&pencil_canvas.document_handoff_ready(),"fully outside PNCL click clips to no output");
        mouse(pencil_canvas,QEvent::MouseButtonPress,{-2,9});mouse(pencil_canvas,QEvent::MouseMove,{2,9});mouse(pencil_canvas,QEvent::MouseButtonRelease,{4,9});
        check(pencil_owner->data.active_plane()->raster->pixel(0,9)==Pixel::rgba8(255,0,0)&&pencil_owner->data.active_plane()->raster->pixel(4,9)==Pixel::rgba8(255,0,0),"PNCL can begin outside the raster and enter its writable area");
        auto pencil_mask=std::make_shared<BinaryMask>(64,40);pencil_mask->set(20,20);pencil_mask->set(22,20);
        RegionSelection pencil_region;pencil_region.state=SelectionLayerState::Mask;pencil_region.bounds={20,20,3,1};pencil_region.mask=pencil_mask;pencil_owner->set_region_selection(pencil_region);
        mouse(pencil_canvas,QEvent::MouseButtonPress,{19,20});mouse(pencil_canvas,QEvent::MouseMove,{23,20});mouse(pencil_canvas,QEvent::MouseButtonRelease,{23,20});
        check(pencil_owner->data.active_plane()->raster->pixel(20,20).a&&pencil_owner->data.active_plane()->raster->pixel(22,20).a&&!pencil_owner->data.active_plane()->raster->pixel(21,20).a,"PNCL production path respects nonrectangular selection holes");
    }
    for(int depth:{1,2,8,16,24,32,64})for(const char* tag:{"PNCL","BRSH","ABRS","ERAS"}){
        auto data=make_document(16,16);auto& p=*data.active_plane();p.common.depth=depth;p.common.flags[2]=1;p.raster=Raster(16,16,depth);
        if(std::string(tag)=="ERAS"){RasterStrokeDab dab;dab.radius_pixels=2;dab.pattern=RasterStrokePattern::Square;
            raster_stroke_pixels(*p.raster,{8,8},dab,Pixel::rgba8(80,100,120));}
        auto doc=std::make_shared<Document>(std::move(data));paintman::Canvas target_canvas(doc);setup(target_canvas);target_canvas.tool=tag;
        target_canvas.brush_tool_settings.width_px=1;target_canvas.airbrush_tool_settings.width_px=2;target_canvas.eraser_tool_settings.width_px=1;
        int failures=0;target_canvas.error=[&](QString message){++failures;std::cerr<<message.toStdString()<<'\n';};
        const auto initial=*doc->data.active_plane()->raster;
        mouse(target_canvas,QEvent::MouseButtonPress,{8,8});mouse(target_canvas,QEvent::MouseButtonRelease,{8,8});
        check(failures==0&&target_canvas.document_handoff_ready(),"production raster route admits every canonical depth");
        const bool native_noop=std::string(tag)=="ERAS"&&(depth==16||depth==24);
        if(doc->can_undo()==native_noop)std::cerr<<"tool="<<tag<<" depth="<<depth<<" alpha="<<raster_stroke_surface_pixel(*doc->data.active_plane()->raster,8,8).a<<"\n";
        check(doc->can_undo()!=native_noop,"native direct16/24 Eraser no-op is distinct from actual low-depth pixel edits");
        const auto result=*doc->data.active_plane()->raster;
        const auto reopened=decode_cel(encode_cel(doc->data));check(reopened.active_plane()->raster->same_pixels(result),"production low-depth stroke survives CEL save/reopen");
        if(!native_noop){doc->undo();check(doc->data.active_plane()->raster->same_pixels(initial),"one Undo restores native low-depth bytes");doc->redo();check(doc->data.active_plane()->raster->same_pixels(result),"one Redo restores low-depth stroke");}
    }
    for(const char* tag:{"BRSH","ABRS"})for(bool white:{false,true}){
        auto data=make_document(16,16);data.active_plane()->common.depth=1;data.active_plane()->raster=Raster(16,16,1);
        auto doc=std::make_shared<Document>(std::move(data));paintman::Canvas binary(doc);setup(binary);binary.tool=tag;
        binary.options.color={std::uint16_t(white?65535:65534),65535,65535,65535};
        binary.brush_tool_settings.width_px=4;binary.airbrush_tool_settings.width_px=4;
        mouse(binary,QEvent::MouseButtonPress,{8,8});mouse(binary,QEvent::MouseButtonRelease,{8,8});
        check(doc->can_undo()!=white,"one-bit Brush/Airbrush exact-white selected color remains transparent while near-white draws ink");
    }
    for(const char* tag:{"BRSH","ABRS","PNCL"})for(int depth:{32,64}){
        auto doc=std::make_shared<Document>(make_document(16,16,depth));doc->data.active_plane()->common.opacity_mode=4;
        paintman::Canvas alpha(doc);setup(alpha);alpha.tool=tag;alpha.options.color=Pixel::rgba8(0,255,0,0);
        alpha.brush_tool_settings.width_px=1;alpha.brush_tool_settings.pattern_raw=0;
        alpha.airbrush_tool_settings.width_px=1;alpha.airbrush_tool_settings.pattern_raw=0;
        mouse(alpha,QEvent::MouseButtonPress,{8,8});mouse(alpha,QEvent::MouseButtonRelease,{8,8});
        const auto p=doc->data.active_plane()->raster->pixel(8,8);
        const auto expected=std::string(tag)=="BRSH"?65535:depth==64?38443:150*257;
        check(p.a==expected&&p.r==65535&&p.g==65535&&p.b==65535,"AlphaOnly tools use their distinct native luminance seed and final-color routes");
    }
    {
        auto doc=std::make_shared<Document>(make_document(24,16));paintman::Canvas target_canvas(doc);setup(target_canvas);
        auto mask=std::make_shared<BinaryMask>(24,16);mask->set(8,8);RegionSelection region;region.state=SelectionLayerState::Mask;region.bounds={8,8,1,1};region.mask=mask;doc->set_region_selection(region);
        mouse(target_canvas,QEvent::MouseButtonPress,{8,8});mask->set(8,8,false);mask->set(8,8,true);
        mouse(target_canvas,QEvent::MouseButtonRelease,{8,8});
        check(!doc->can_undo()&&!doc->data.active_plane()->raster->pixel(8,8).a,"in-place selection ABA cancels captured raster gesture");
    }
    {
        auto doc=std::make_shared<Document>(make_document(16,16));paintman::Canvas extreme(doc);setup(extreme);extreme.tool="PNCL";
        doc->data.layers[0].common.resolution=1e-300;int failures=0;extreme.error=[&](QString){++failures;};
        mouse(extreme,QEvent::MouseButtonPress,{8,8});mouse(extreme,QEvent::MouseButtonRelease,{8,8});
        check(failures==1&&!doc->can_undo()&&!doc->modified(),"overflowing Pencil DPI lookup fails before conversion or publication");
    }
    std::cout<<checks<<" raster stroke UI checks passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
