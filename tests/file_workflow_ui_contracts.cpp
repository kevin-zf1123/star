#include "retas/score_csv.hpp"
#include "retas/legacy_text.hpp"
#include "retas/tsf.hpp"
#include "main_window.hpp"
#include "dialogs/color_chart_editor.hpp"
#include "panels/color_palette.hpp"
#include "dialogs/score_editor.hpp"
#include "retas/frame_move.hpp"
#include "io/file_workflow.hpp"
#include "io/print_workflow.hpp"
#include "platform_paths.hpp"
#include "retas/color_chart.hpp"
#include "retas/score.hpp"
#include "retas/fill.hpp"
#include "retas/plane_operations.hpp"
#include "retas/retas_resources.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QListWidget>
#include <QMessageBox>
#include <QLineEdit>
#include <QPrintDialog>
#include <QPageSetupDialog>
#include <QPageSize>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QTableView>
#include <iostream>

#ifdef Q_OS_MACOS
void schedule_native_print_cancel();
#endif
namespace {
int checks{};
void check(bool value,const char* text){++checks;if(!value){std::cerr<<"FAILED: "<<text<<std::endl;throw std::runtime_error(text);}}
template<class F> void rejects(F f,const char* text){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,text);}
void drain(){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();}
QAction* command(paintman::MainWindow& w,const char* name){auto* a=w.findChild<QAction*>(name);check(a,"production action exists");return a;}
// Timers feed actual nested modal loops; the command remains synchronous.
void answer(QMessageBox::StandardButton answer){QTimer::singleShot(0,[answer]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=dynamic_cast<QMessageBox*>(top))if(auto* button=box->button(answer))button->click();});}
void change(retas::Document& d,retas::Pixel color){d.transact("paint",[&](retas::DocumentData& data){data.active_plane()->raster->set_pixel(2,2,color);data.active_plane()->pixels_changed=true;});}
void core_checks(const QString& folder){
    using namespace retas;using namespace paintman;
    const auto red=Pixel::rgba8(240,20,10),blue=Pixel::rgba8(10,30,220);
    for(const int depth:{1,2,8,16,24,32,64}){
        auto data=make_document(8,8,depth);auto& layer=data.layers[0];layer.common.flags[2]=1;
        const std::uint64_t first=depth==64?0xabcd123456789abcull:depth==32?0x80987654:depth==24?0x987654:depth==16?0x9876:depth==8?0x98:1;
        const std::uint64_t restored=depth==64?0xabab121256569a9aull:first;
        const std::uint64_t second=depth==64?0x1122334455667788ull:depth==32?0x77665544:depth==24?0x665544:depth==16?0x7654:depth==8?0x76:depth==2?3:0;
        selection_detail::store_raw_pixel(*data.active_plane()->raster,2,2,first);selection_detail::store_raw_pixel(*data.active_plane()->raster,3,2,first);
        Document d(std::move(data));DocumentFileState state;const auto path=folder+QString("/depth-%1.cel").arg(depth);save_document_file(d,state,path);
        const auto disk=load_document_file(path);
        d.transact("change",[&](DocumentData& q){selection_detail::store_raw_pixel(*q.active_plane()->raster,2,2,second);selection_detail::store_raw_pixel(*q.active_plane()->raster,3,2,second);});
        auto mask=std::make_shared<BinaryMask>(8,8);mask->set(2,2);RegionSelection selection;selection.state=SelectionLayerState::Mask;selection.bounds={1,1,4,3};selection.carrier_size={8,8};selection.mask=mask;d.set_region_selection(selection);
        check(can_revert_raster_selection(d),"dirty selected raster is admitted at every native depth");
        check(revert_raster_selection(d,disk.data,state.saved_rasters),"masked saved samples restored");
        const auto selected_raw=selection_detail::raw_pixel(*d.data.active_plane()->raster,2,2),hole_raw=selection_detail::raw_pixel(*d.data.active_plane()->raster,3,2);const auto expected_hole=depth==8?second+1:depth==16?std::uint64_t(second&255):depth==24?0xffffffull:second;
        if(selected_raw!=restored||hole_raw!=expected_hole)std::cerr<<"depth "<<depth<<" selected "<<std::hex<<selected_raw<<" expected "<<restored<<" hole "<<hole_raw<<" expected "<<expected_hole<<std::dec<<'\n';
        check(selected_raw==restored&&hole_raw==expected_hole,"native typed copy preserves its depth-specific selected and hole semantics");
        check(d.modified()&&d.region_selection==selection,"layer restore remains modified and preserves live selection");
        d.undo_or_redo();check(selection_detail::raw_pixel(*d.data.active_plane()->raster,2,2)==second&&!d.undo_next(),"combined undo reverses restore");
        d.undo_or_redo();check(selection_detail::raw_pixel(*d.data.active_plane()->raster,2,2)==restored&&d.undo_next(),"combined redo repeats restore");
        const auto generation=d.state_generation();check(revert_raster_selection(d,disk.data,state.saved_rasters)&&generation<d.state_generation(),"native admitted equal-sample copy still records one history item");
        save_document_file(d,state,path);check(selection_detail::raw_pixel(*load_document_file(path).data.active_plane()->raster,2,2)==restored,"restored raw sample survives actual save/reopen");
    }
    {
        auto data=make_document(8,8);data.layers[0].common.flags[2]=1;data.layers[0].planes[0].raster->set_pixel(2,2,red);
        auto second=make_document(8,8).layers[0];second.common.flags[2]=1;second.planes[0].raster->set_pixel(2,2,blue);data.layers.push_back(second);
        Document d(data);DocumentFileState file;const auto path=folder+"/ordered.cel";save_document_file(d,file,path);auto disk=load_document_file(path);
        d.order_layers({1,0},"order");d.transact("both",[&](DocumentData& q){for(auto& l:q.layers)l.planes[0].raster->set_pixel(2,2,Pixel::rgba8(1,2,3));});
        d.set_region_selection(rectangle_selection({2,2,1,1}));
        check(revert_raster_selection(d,disk.data,file.saved_rasters)&&d.data.layers[0].planes[0].raster->pixel(2,2)==blue&&d.data.layers[1].planes[0].raster->pixel(2,2)==red,"multiple reordered roots resolve saved stable identities");
        d.undo();const auto before=d.data.layers[0].planes[0].raster->pixel(2,2);const auto gen=d.state_generation();
        disk.data.layers[0].family=0x10010000;
        rejects([&]{revert_raster_selection(d,disk.data,file.saved_rasters);},"late family mismatch rejects");
        check(d.state_generation()==gen&&d.data.layers[0].planes[0].raster->pixel(2,2)==before&&d.can_redo(),"late mismatch preserves every earlier plane and old redo atomically");
        disk=load_document_file(path);auto duplicate=d.data.layers[0];d.insert_layer(0,duplicate,"copy");
        const auto copied=d.data.layers[0].planes[0].raster->pixel(2,2);revert_raster_selection(d,disk.data,file.saved_rasters);
        check(d.data.layers[0].planes[0].raster->pixel(2,2)==copied,"new duplicate cannot impersonate its saved source");
    }
    {
        Document d(make_document(8,8));change(d,red);change(d,blue);d.undo();
        check(!d.undo_next()&&d.can_undo()&&d.can_redo(),"direct undo sets redo direction even with older undo entries");
        d.undo_or_redo();check(d.data.active_plane()->raster->pixel(2,2)==blue,"combined history uses direction rather than undo-stack nonemptiness");
        d.undo();change(d,red);check(d.undo_next()&&!d.can_redo(),"new publication resets combined history to undo");
    }
    {
        ScoreGeneral accepted;accepted.frame_count=4;accepted.layer_count=1;accepted.fps=24;accepted.settings={0,0,0,0,0,0};accepted.visibility=std::vector<std::int32_t>(7,1);
        auto score=ScoreDocument::create(accepted);const auto path=native_path(folder+"/close-score.sxf");score.save(path);
        score.set_exposure(ScoreBank::Primary,0,0,1,ascii("12"));
        const CloseSavePolicy policy{0,-1,0};
        check(policy.decide(FileDocumentKind::Score,score.modified(),true,std::filesystem::exists(score.path()))==CloseSaveDecision::Save,"Score ordinary-close decision admits existing path");
        check(prepare_score_close(score,policy,true,[]{throw std::runtime_error("unexpected Score prompt");return CloseSaveResponse::Cancel;}),"Score automatic close adapter executes without prompt");check(!score.modified()&&score.can_undo()&&ScoreDocument::open(path).data().primary_layers[0].cells[0].label[0]=='1',"Score policy's ordinary writer saves actual SXF and keeps history; no Score UI claim");
    }
    {
        auto data=make_document(8,8);data.layers[0].common.flags[2]=1;data.active_plane()->common.x=3;data.active_plane()->common.y=4;data.active_plane()->raster->set_pixel(2,2,red);
        Document d(data);DocumentFileState state;const auto path=folder+"/origin.cel";save_document_file(d,state,path);const auto disk=load_document_file(path);
        change(d,blue);d.set_region_selection(rectangle_selection({2,2,1,1}));
        check(revert_raster_selection(d,disk.data,state.saved_rasters)&&d.data.active_plane()->raster->pixel(2,2)==red,"child x/y metadata is not an additional pixel origin");
        d.transact("move",[&](DocumentData& q){q.layers[0].common.x=1;q.active_plane()->raster->set_pixel(1,2,blue);});d.set_region_selection(rectangle_selection({2,2,1,1}));
        check(revert_raster_selection(d,disk.data,state.saved_rasters)&&d.data.active_plane()->raster->pixel(1,2)==red,"moved owner samples saved document coordinate");
        d.set_region_selection(rectangle_selection({50,50,1,1}));const auto gen=d.state_generation();check(!revert_raster_selection(d,disk.data,state.saved_rasters)&&d.state_generation()==gen,"no overlap publishes no history");
    }
    {
        auto data=make_document(8,8);data.layers[0].common.flags[2]=1;data.active_plane()->raster->set_pixel(2,2,red);check(prepare_binary_color_layer(data).modified(),"flat source converts through real production multi-plane preparation");
        check(data.layers[0].planes[0].common.runtime_identity!=data.layers[0].planes[1].common.runtime_identity,"new converted sibling has independent identity");
        Document d(data);DocumentFileState state;const auto path=folder+"/binary-color.cel";save_document_file(d,state,path);const auto disk=load_document_file(path);change(d,blue);d.set_region_selection(rectangle_selection({2,2,1,1}));
        check(revert_raster_selection(d,disk.data,state.saved_rasters)&&d.data.active_plane()->raster->pixel(2,2)==red,"saved converted multi-plane raster can be restored");
    }
    {
        Raster image(8,8),line(8,8);image.set_pixel(2,2,red);line.set_pixel(3,3,Pixel::rgba8(0,0,0));
        const std::vector<RetasResourceUpdate> updates{{retas_resource_mainline_mask,encode_retas_nonwhite_mask(line)}};
        const auto path=folder+"/ff01.tga";write_file_atomic(native_path(path),rewrite_retas_resource_archive(encode_tga(image,{true,32}),updates));
        auto loaded=load_document_file(path);loaded.data.layers[0].common.flags[2]=1;Document d(std::move(loaded.data));
        check(d.data.layers[0].planes[0].common.runtime_identity!=d.data.layers[0].planes[1].common.runtime_identity,"ff01 resource import gives new raster siblings unique identities");
        save_document_file(d,loaded.file,folder+"/ff01.cel");const auto disk=load_document_file(folder+"/ff01.cel");const auto saved=d.data.layers[0].planes[0].raster->pixel(2,2);change(d,blue);d.set_region_selection(rectangle_selection({2,2,1,1}));
        check(revert_raster_selection(d,disk.data,loaded.file.saved_rasters)&&d.data.layers[0].planes[0].raster->pixel(2,2)==saved,"resource-derived multi-plane save then restore succeeds");
        FloatingSelection payload;payload.kind=FloatingKind::General;payload.layers=std::make_shared<const std::vector<Layer>>(2,d.data.layers[0]);payload.capture_frame={0,0,8,8};payload.tight_bounds={0,0,8,8};
        check(d.paste_foreign_floating(payload,"paste"),"actual foreign raster payload accepted");d.finalize_floating_selection();
        check(d.data.layers.size()==3&&d.data.layers[0].common.runtime_identity!=d.data.layers[1].common.runtime_identity&&d.data.layers[1].common.runtime_identity!=d.data.layers[2].common.runtime_identity,"foreign appended copies cannot alias saved or sibling identities");
        const auto identity=d.data.layers[1].common.runtime_identity;d.undo();d.redo();check(d.data.layers[1].common.runtime_identity==identity,"foreign structural history preserves new node identity");
    }
    for(const auto kind:{FileDocumentKind::Cel,FileDocumentKind::Score,FileDocumentKind::Chart}){
        const CloseSavePolicy disabled,enabled{-7,2,3};
        check(disabled.decide(kind,true,true,true)==CloseSaveDecision::Prompt,"default close policy prompts");
        check(enabled.decide(kind,true,true,true)==CloseSaveDecision::Save,"all signed nonzero family preferences select ordinary save");
        check(enabled.decide(kind,true,false,true)==CloseSaveDecision::Accept&&enabled.decide(kind,false,true,true)==CloseSaveDecision::Accept,"nonfinal and clean closes do not save");
        check(enabled.decide(kind,true,true,false)==CloseSaveDecision::Prompt,"unnamed or missing source requires ordinary prompt");
    }
}
void remaining_core_checks(){
    using namespace retas;using selection_detail::raw_pixel;using selection_detail::store_raw_pixel;
    const auto red=Pixel::rgba8(255,0,0),blue=Pixel::rgba8(0,0,255),green=Pixel::rgba8(0,255,0);
    const auto mask=[](int width,int height,Rect bounds){RegionSelection s;s.state=SelectionLayerState::Mask;s.bounds=bounds;s.carrier_size={width,height};auto bits=std::make_shared<BinaryMask>(width,height);for(int y=bounds.y;y<bounds.y+bounds.height;++y)for(int x=bounds.x;x<bounds.x+bounds.width;++x)bits->set(x,y);s.mask=bits;return s;};
    {
        auto data=make_document(8,1,32,100);data.layers[0].common.flags[2]=1;data.active_plane()->common.resolution=150;data.active_plane()->raster->resolution=150;
        for(int x=0;x<8;++x)data.active_plane()->raster->set_pixel(x,0,blue);const auto disk=data;Document d(data);const auto ids=saved_raster_bindings(data,false);
        d.transact("red",[&](auto& q){for(int x=0;x<8;++x)q.active_plane()->raster->set_pixel(x,0,red);});d.set_region_selection(mask(8,1,{2,0,2,1}));
        check(revert_raster_selection(d,disk,ids),"fractional mixed DPI restores through the production Document adapter");const auto& r=*d.data.active_plane()->raster;
        check(r.pixel(2,0)==Pixel{}&&r.pixel(3,0)==blue&&r.pixel(4,0)==blue&&r.pixel(5,0)==blue&&r.pixel(6,0)==red,"1.5 DPI mask truncates to1 independently of plane copy ROI");d.undo();check(d.data.active_plane()->raster->pixel(2,0)==red,"mixed DPI undo restores separately cleared pixels");d.redo();check(d.data.active_plane()->raster->pixel(2,0)==Pixel{},"mixed DPI redo retains clear and copy domains");
    }
    {
        auto data=make_document(8,2,32,100);data.layers[0].common.flags[2]=1;data.active_plane()->common.resolution=200;data.active_plane()->raster->resolution=200;data.active_plane()->raster->set_pixel(4,0,blue);data.active_plane()->raster->set_pixel(5,0,green);const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);
        d.transact("target DPI",[&](auto& q){q.active_plane()->common.resolution=100;q.active_plane()->raster->resolution=100;q.active_plane()->raster->set_pixel(2,0,red);q.active_plane()->raster->set_pixel(3,0,red);});d.set_region_selection(mask(8,2,{2,0,2,1}));revert_raster_selection(d,disk,ids);
        check(d.data.active_plane()->raster->pixel(2,0)==blue&&d.data.active_plane()->raster->pixel(3,0)==green,"different source/target DPIs use source4,5 rather than resampled4,6");
    }
    {
        auto data=make_document(4,2,32,100);data.layers[0].common.flags[2]=1;data.active_plane()->common.resolution=50;data.active_plane()->raster->resolution=50;const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);
        d.transact("target DPI",[&](auto& q){q.active_plane()->common.resolution=100;q.active_plane()->raster->resolution=100;q.active_plane()->raster->set_pixel(0,0,red);});d.set_region_selection(mask(4,2,{0,0,1,2}));
        check(revert_raster_selection(d,disk,ids)&&d.data.active_plane()->raster->pixel(0,0)==Pixel{},"degenerate low-DPI source ROI still permits live AreaMask clear");
    }
    {
        auto data=make_document(3,1,32,100);data.layers[0].common.flags[2]=1;data.active_plane()->common.resolution=200;data.active_plane()->raster=Raster(5,2,32,200);data.active_plane()->raster->set_pixel(4,0,Pixel::rgba8(0,0,255,128));const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);d.transact("red tail",[&](auto& q){q.active_plane()->raster->set_pixel(4,0,red);});d.set_region_selection(mask(3,1,{2,0,1,1}));revert_raster_selection(d,disk,ids);
        check(d.data.active_plane()->raster->pixel(4,0)==Pixel::rgba8(127,0,128),"partial final scaled mask cell is not cleared before native Blend");
    }
    for(bool backed:{false,true}){
        auto data=make_document(1024,1024,32,100);data.layers[0].common.flags[2]=1;data.active_plane()->common.resolution=50;data.active_plane()->raster=Raster(512,512,32,50);if(backed)store_raw_pixel(*data.active_plane()->raster,0,0,0xffffff);const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);
        d.transact("Gray target",[&](auto& q){q.active_plane()->common.depth=16;q.active_plane()->common.resolution=100;q.active_plane()->raster=Raster(1024,1024,16,100);store_raw_pixel(*q.active_plane()->raster,1,1,0x50ff);});auto s=mask(1024,1024,{0,0,512,512});auto bits=std::make_shared<BinaryMask>(*s.mask);bits->set(1,1,false);s.mask=bits;d.set_region_selection(s);revert_raster_selection(d,disk,ids);
        check(raw_pixel(*d.data.active_plane()->raster,1,1)==(backed?0x50ff:0xff),"aligned missing32 Copy and backed transparent source remain physically distinct");
    }
    {
        auto data=make_document(8,1,24,100);data.layers[0].common.flags[2]=1;const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);d.transact("32 target",[&](auto& q){q.active_plane()->common.depth=32;q.active_plane()->raster=Raster(8,1,32,100);q.active_plane()->raster->set_pixel(2,0,red);});d.set_region_selection(mask(8,1,{2,0,2,1}));revert_raster_selection(d,disk,ids);
        check(d.data.active_plane()->raster->pixel(2,0)==Pixel::rgba8(255,255,255),"partial missing24 Copy materializes opaque white before final Blend");
    }
    {
        auto data=make_document(256,256,2,100);data.layers[0].common.flags[2]=1;data.active_plane()->raster->tiles[{0,0}]=std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(),0x55);const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);d.transact("dirty",[&](auto& q){store_raw_pixel(*q.active_plane()->raster,0,0,0);});d.set_region_selection(mask(256,256,{0,0,256,256}));revert_raster_selection(d,disk,ids);
        check(raw_pixel(*d.data.active_plane()->raster,0,0)==0,"native full2-bit code1-only tile is pruned by source cleanup");
    }
    {
        auto data=make_document(256,256,32,100);data.layers[0].common.flags[2]=1;for(int y=0;y<256;++y)for(int x=0;x<256;++x)data.active_plane()->raster->set_pixel(x,y,blue);const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);
        d.transact("backed transparent",[&](auto& q){q.active_plane()->raster->tiles[{0,0}]=std::make_shared<Bytes>(q.active_plane()->raster->tile_bytes(),0);});auto selected=mask(256,256,{0,0,256,256});auto bits=std::make_shared<BinaryMask>(*selected.mask);bits->set(1,1,false);selected.mask=bits;d.set_region_selection(selected);revert_raster_selection(d,disk,ids);
        check(raw_pixel(*d.data.active_plane()->raster,1,1)==0xffffff&&d.data.active_plane()->raster->pixel(2,1)==blue,"live AreaMask optimizes transparent backing before terminal blend, including mask holes");
    }
    for(const int source_depth:{16,24,32,64})for(const int target_depth:{1,2,8,16,24,32,64}){
        auto data=make_document(3,1,source_depth,100);data.layers[0].common.flags[2]=1;store_raw_pixel(*data.active_plane()->raster,0,0,source_depth==16?0x00ff:source_depth==24?0:source_depth==32?0xff000000:0xffff000000000000ull);store_raw_pixel(*data.active_plane()->raster,2,0,raw_pixel(*data.active_plane()->raster,0,0));const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);
        d.transact("different depth",[&](auto& q){q.active_plane()->raster=Raster(3,1,target_depth,100);q.active_plane()->common.depth=target_depth;store_raw_pixel(*q.active_plane()->raster,1,0,target_depth==16?0x50ff:selection_detail::clear_word(target_depth));});auto s=mask(3,1,{0,0,3,1});auto bits=std::make_shared<BinaryMask>(*s.mask);bits->set(1,0,false);s.mask=bits;d.set_region_selection(s);
        check(revert_raster_selection(d,disk,ids),"native cross-depth restore is admitted");
        if(source_depth==32&&target_depth==16)check(raw_pixel(*d.data.active_plane()->raster,1,0)==0x50ff,"transparent white source conversion preserves Gray16 hole luminance");
        if(source_depth==24&&target_depth==32)check(d.data.active_plane()->raster->pixel(1,0)==Pixel::rgba8(255,255,255),"24-bit masked source retains opaque white native clear semantics");
    }
    {
        auto data=make_document(3,1,32,100);data.layers[0].common.flags[2]=1;const auto disk=data;const auto ids=saved_raster_bindings(data,false);Document d(data);d.transact("gray target",[&](auto& q){q.active_plane()->raster=Raster(3,1,16,100);q.active_plane()->common.depth=16;store_raw_pixel(*q.active_plane()->raster,1,0,0x50ff);});auto s=mask(3,1,{0,0,3,1});auto bits=std::make_shared<BinaryMask>(*s.mask);bits->set(1,0,false);s.mask=bits;d.set_region_selection(s);revert_raster_selection(d,disk,ids);
        check(raw_pixel(*d.data.active_plane()->raster,0,0)==0&&raw_pixel(*d.data.active_plane()->raster,1,0)==0xff,"optimized-away empty source follows Gray16 missing-copy defaults");
    }
    {
        auto data=make_document(600,500,32,100);data.base.lengths[2]={300,0,100};data.base.lengths[3]={250,0,100};data.base.lengths[4]={400,0,100};data.base.lengths[5]={300,0,100};for(int i=0;i<4;++i)data.base.lengths[10+i]={double((i+1)*10),0,100};
        Layer layer;layer.family=0x40001000;Plane plane;plane.family=0x40001008;plane.specific=encode_frame_parameters({{},100,0});layer.planes={plane};data.layers.push_back(layer);const auto g=frame_print_geometry(data,{1,0});
        check(g.safe_area[0]==FramePoint{120,120}&&g.safe_area[9]==FramePoint{110,130}&&g.safe_area[10]==FramePoint{110,350}&&g.safe_area[19]==FramePoint{120,360}&&g.safe_area[20]==FramePoint{460,360}&&g.safe_area[29]==FramePoint{470,350}&&g.safe_area[30]==FramePoint{470,130}&&g.safe_area[39]==FramePoint{460,120},"native 40-point safe-area geometry matches independent literals");
        QImage cache(600,500,QImage::Format_ARGB32);cache.fill(qRgba(255,255,255,0));paintman::draw_print_frames(cache,data,cache.size());check(cache.pixel(100,100)==qRgb(100,100,100),"Frame outer rectangle is real solid ink");check(cache.pixel(105,250)==qRgba(217,217,217,65)&&cache.pixel(300,250)==qRgba(188,188,188,114),"Frame registration marks match independent native behind-mixer literals");
        cache.fill(qRgb(220,10,30));paintman::draw_print_frames(cache,data,cache.size());check(cache.pixel(300,250)==qRgb(220,10,30),"translucent Frame marks stay behind opaque artwork");
        const auto output=paintman::cel_print_image(data,{});check(output.pixelColor(100,100)==QColor(100,100,100),"included Frame renders through production print image rather than guard");
        check(paintman::cel_print_image(data,{1,1,{0x40001000}}).pixelColor(100,100)==QColor(Qt::white),"Frame family exclusion still removes actual frame ink");
    }
}
void score_gui_checks(const QString& folder){
    using namespace retas;using namespace paintman;QSettings settings;settings.setValue("PrefInfo/AutoSaveScore",0);MainWindow window;window.show();
    const auto edit=[&](const QString& text){auto* score=window.active_score();check(score,"active Score production view exists");auto* table=score->findChild<QTableView*>("score-exposures");check(table&&table->model()->setData(table->model()->index(0,0),text,Qt::EditRole),"production exposure table commits into ScoreDocument");};
    const auto save_as=[&](const QString& path,const QString& filter=QString()){
        QTimer dialogs;
        QObject::connect(&dialogs,&QTimer::timeout,[&]{
            auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if(!dialog||dialog->objectName()!="score-save-as")return;
            if(!filter.isEmpty()){
                dialog->selectNameFilter(filter);
                QMetaObject::invokeMethod(dialog,"filterSelected",Q_ARG(QString,filter));
            }else if(path.endsWith("score-saveas.tsf")){
                check(dialog->selectedNameFilter()=="Score CSV (*.csv)"&&dialog->defaultSuffix()=="csv",
                      "restored Score Save As filter supplies the extension for names without a suffix");
            }
            // Enter the path through the visible edit. QFileDialog::selectFile
            // may preserve its existing focused filename while loading the directory.
            auto* name=dialog->findChild<QLineEdit*>("fileNameEdit");
            check(name,"Score Save As filename edit is present");
            name->setFocus();name->selectAll();name->insert(path);
            dialogs.stop();
            static_cast<QDialog*>(dialog)->accept();
        });
        dialogs.start(5);command(window,"FILE_SAVEAS")->trigger();
    };
    QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="score-new"){check(d->findChild<QSpinBox*>("score-new-frames")->value()==48,"first New Score uses native48-frame default");d->reject();}});command(window,"FILE_NEW_SCORE")->trigger();check(!window.active_score(),"cancelled New Score creates no view");
    QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="score-new"){d->findChild<QSpinBox*>("score-new-frames")->setValue(600);d->findChild<QSpinBox*>("score-new-layers")->setValue(6);d->accept();}});command(window,"FILE_NEW_SCORE")->trigger();auto* view=window.active_score();check(view&&view->document()->data().general.frame_count==600,"accepted New Score builds visible native SXF model");const auto document=view->document();check(document->data().general.scene[3]==1&&document->data().general.cut[3]==1&&document->data().general.frame_display==8&&document->data().general.guide_line==6&&document->data().general.page==144,"New Score publishes native scene/cut/display/guide/page defaults");check(settings.value("Data/NewScoreDlg/Length").toInt()==600,"accepted New Score persists actual selected length");
    edit("12");check(document->modified()&&command(window,"FILE_SAVE")->isEnabled()&&command(window,"FILE_PRINT")->isEnabled(),"Score edits drive dirty/save/print production query");
    command(window,"EDIT_UNDOANDREDO")->trigger();check(!document->modified()&&document->can_redo(),"Score combined Undo replays actual cell history");command(window,"EDIT_UNDOANDREDO")->trigger();check(document->modified()&&document->data().primary_layers[0].cells[0].label[0]=='1',"Score combined Redo restores exposure");
    const auto path=folder+"/production-score.sxf";save_as(path);check(!document->modified()&&document->can_undo()&&ScoreDocument::open(native_path(path)).data().primary_layers[0].cells[0].label[0]=='1',"Score Save As writes actual SXF, binds path and retains history");check(command(window,"FILE_RECENT_0")->data().toString()==path,"Score successful Save promotes recent path");
    {
        auto* table=window.active_score()->findChild<QTableView*>("score-exposures");const auto index=table->model()->index(0,0);table->setCurrentIndex(index);table->edit(index);drain();auto* input=table->findChild<QLineEdit*>("score-cell-input");check(input&&input->isVisible(),"real Score delegate editor opens");input->setText("18");input->setFocus();command(window,"FILE_SAVE")->trigger();
        check(!document->modified()&&ScoreDocument::open(native_path(path)).data().primary_layers[0].cells[0].label[1]=='8',"Save settles a real pending Score QLineEdit delegate before writing");
        answer(QMessageBox::Ok);check(!table->model()->setData(index,"123456789",Qt::EditRole),"invalid encoded exposure is rejected by actual model");check(window.active_score()->finish_edit(),"invalid direct edit does not permanently poison close/save");
    }
    {
        command(window,"WINDOW_NEW_SCORE_VIEW")->trigger();drain();auto* table=window.active_score()->findChild<QTableView*>("score-exposures");const auto index=table->model()->index(0,0);table->setCurrentIndex(index);table->edit(index);drain();auto* input=table->findChild<QLineEdit*>("score-cell-input");check(input&&input->isVisible(),"second shared Score view has a real pending delegate");input->setText("19");
        check(!document->modified()&&command(window,"FILE_SAVE_ALL")->isEnabled(),"Save All includes a pending edit in a clean shared owner");command(window,"FILE_SAVE_ALL")->trigger();check(!document->modified()&&ScoreDocument::open(native_path(path)).data().primary_layers[0].cells[0].label[1]=='9',"Save All settles every shared Score view before testing dirty");command(window,"FILE_CLOSE")->trigger();drain();
        const auto source=document->path();const auto undo=document->can_undo();edit("20");const auto csv=folder+"/score-saveas.csv";save_as(folder+"/score-saveas","Score CSV (*.csv)");check(!document->modified()&&document->path()==source&&document->can_undo()==undo,"native CSV SaveAs clears dirty and retains SXF source/history");QFile csv_file(csv);check(csv_file.open(QIODevice::ReadOnly)&&csv_file.readAll().startsWith("\"Frame\","),"Score SaveAs CSV runs actual native CSV encoder");check(command(window,"FILE_RECENT_0")->data().toString()==path,"CSV SaveAs is excluded from MRU");
        edit("21");const auto tsf=folder+"/score-saveas.tsf";save_as(tsf);QFile tsf_file(tsf);check(tsf_file.open(QIODevice::ReadOnly),"Score SaveAs TSF creates actual file");const auto bytes=tsf_file.readAll();const auto saved=decode_tsf(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(bytes.size())));check(!document->modified()&&document->path()==source&&saved.main.source_count==600&&saved.pages.size()==7,"native standalone TSF SaveAs writes complete 5600 families and retains source binding");
        auto source_data=document->data();source_data.direction=encode_cp936("中文\r备注");source_data.primary_layers[0].name=ascii("A\rB");const auto native_csv=encode_score_csv_native(source_data);const auto expanded_name=ascii("\"A\r\nB\"");check(std::search(native_csv.begin(),native_csv.end(),expanded_name.begin(),expanded_name.end())!=native_csv.end(),"native CSV SaveAs expands RCString CR without changing fixed cells or Voice");source_data.derived_layers[0].name=encode_cp936("动画");source_data.derived_layers[0].cells[0].marker=1;const auto label=encode_cp936("12中a");std::copy(label.begin(),label.end(),source_data.derived_layers[0].cells[0].label.begin());const auto native_tsf=make_tsf_score(source_data);check(native_tsf.main.comment==encode_cp936("中文\r\n备注")&&native_tsf.pages[1].name==encode_cp936("动画")&&native_tsf.pages[1].cells[0].exposure==((12u<<16)|'A'),"standalone TSF supports CP936 text, native CR expansion and DBCS-skipping exposure suffix");
        const auto gen=document->state_generation();document->set_exposure(ScoreBank::Primary,0,0,1,ascii("22"));const auto dirty_gen=document->state_generation();rejects([&]{document->save_interchange(native_path(folder),[]{return false;});},"invalid interchange target leaves Score dirty");check(document->modified()&&document->state_generation()==dirty_gen&&dirty_gen>gen,"failed interchange save preserves source baseline and generation");
    }
    window.open_file(path);check(window.active_score()->document()==document,"duplicate public SXF open activates existing Score owner");
    const auto before=settings.value("Data/ScorePringSettingDlg/ScorePrint3Sec",0).toInt();QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="score-print-setting"){d->findChild<QCheckBox*>("score-print-three-seconds")->setChecked(true);d->findChild<QCheckBox*>("score-print-all-frames")->setChecked(true);d->accept();}});command(window,"FILE_PRINT_SETTING")->trigger();check(load_score_print_settings(settings)==ScorePrintSettings{1,1},"Score print settings persist separate native typo-key values");
    QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="score-print-setting"){d->findChild<QCheckBox*>("score-print-three-seconds")->setChecked(false);d->reject();}});command(window,"FILE_PRINT_SETTING")->trigger();check(load_score_print_settings(settings).three_seconds==1,"Score print settings cancel retains loaded controls");(void)before;
    check(score_print_page_count(document->data(),{})==5&&score_print_page_count(document->data(),{1,0})==9,"Score print page count uses native frame/layer ordering and 72/144 spans");
    {auto general=document->data().general;general.layer_count=20;auto wide=ScoreDocument::create(general);check(score_print_page_count(wide.data(),{})==2&&score_print_page_count(wide.data(),{1,0})==5,"Score print pagination also accounts for multiple layer groups");}
    {
        auto general=document->data().general;general.frame_count=4;general.layer_count=6;auto sample=ScoreDocument::create(general);const auto short_image=score_print_image(sample.data(),0,{}),full_image=score_print_image(sample.data(),0,{0,1}),three_image=score_print_image(sample.data(),0,{1,1});
        check(short_image.size()==QSize(1351,1885)&&three_image.size()==QSize(1316,1885),"Score native source bounds retain two-half and three-second width formulas");
        check(short_image.pixelColor(10,520)==QColor(Qt::white)&&full_image.pixelColor(10,520)==QColor(Qt::black),"AllFrame prints nominal blank rows beyond stored final frame");
        auto suffix_data=sample.data();suffix_data.general.scene[4]='A';const auto suffix_a=score_print_image(suffix_data,0,{});suffix_data.general.scene[4]='B';check(suffix_a!=score_print_image(suffix_data,0,{}),"Score metadata preserves RCNumber suffix in printed Scene");
        ScoreObjects objects;ScoreMotionObject text_box;text_box.common.kind_flags=2;text_box.common.field6=16;text_box.common.frame0=1;text_box.common.frame1=3;text_box.common.x0=32;text_box.common.x1=96;text_box.common.y1=7;text_box.attributes=ScoreTextAttributes{0x000000ff,0,0,14,{},{}};objects.motion.push_back(text_box);
        ScorePencilObject pencil;pencil.stroke_width=3;pencil.color=0x000000ff;pencil.mode=4;pencil.points={{8,22},{24,22}};objects.pencils.push_back(pencil);
        auto annotated=sample.data();annotated.objects=encode_score_objects(objects,ScoreObjectsWriteMode::PreserveWire);sample=ScoreDocument(annotated);const auto printed=score_print_image(sample.data(),0,{0,1});
        check(printed.pixelColor(520,340)==QColor(Qt::red),"Score Text annotation maps lane/frame anchors and BGR fill without an extra endpoint line");
        check(printed.pixelColor(250,334)==QColor(Qt::red),"Score Pencil uses native fractional coordinate map and BGR stroke color");
        for(const auto kind:{ScoreMotionKind::Arrow,ScoreMotionKind::FadeIn,ScoreMotionKind::FadeOut,ScoreMotionKind::Overlap}){auto shaped=ScoreDocument::create(general).data();ScoreObjects only;auto shape=text_box;shape.common.kind_flags=std::uint16_t(kind);if(kind==ScoreMotionKind::Arrow)shape.attributes=ScoreArrowAttributes{6,2,0x000000ff,{}};else shape.attributes=std::monostate{};only.motion.push_back(shape);shaped.objects=encode_score_objects(only,ScoreObjectsWriteMode::PreserveWire);check(score_print_image(shaped,0,{0,1})!=full_image,"each native Arrow/FadeIn/FadeOut/Overlap renders actual ink");}
        sample.set_lane_visible(ScoreLane::Camera,false);check(score_print_image(sample.data(),0,{0,1}).pixelColor(520,340)!=QColor(Qt::red),"Score print respects native annotation lane visibility");
    }
    const auto cancel_generation=document->state_generation();
#ifdef Q_OS_MACOS
    schedule_native_print_cancel();
#else
    QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* dialog=dynamic_cast<QPrintDialog*>(top))dialog->reject();});
#endif
    command(window,"FILE_PRINT")->trigger();check(document->state_generation()==cancel_generation,"production Score print dialog cancel preserves model and history");
    const auto generation=document->state_generation();QPrinter pdf(QPrinter::HighResolution);pdf.setOutputFormat(QPrinter::PdfFormat);const auto output=folder+"/score-range.pdf";pdf.setOutputFileName(output);pdf.setCopyCount(2);check(PrintWorkflow::render_score(pdf,document->data(),{},"Score",2,3),"real Score PDF renderer honors selected page range and copies");QFile file(output);check(file.open(QIODevice::ReadOnly)&&file.read(5)=="%PDF-"&&document->state_generation()==generation,"Score print emits PDF without changing path/dirty/history");
    rejects([&]{PrintWorkflow::render_score(pdf,document->data(),{},"Score",0,2);},"invalid Score range rejects before spool begin");
    edit("23");settings.setValue("PrefInfo/AutoSaveScore",1);command(window,"WINDOW_NEW_SCORE_VIEW")->trigger();drain();check(window.active_score()->document()==document,"Score shared view uses actual common owner");command(window,"FILE_CLOSE")->trigger();drain();check(document->modified()&&ScoreDocument::open(native_path(path)).data().primary_layers[0].cells[0].label[0]=='1',"nonfinal Score close does not auto-save");
    window.open_file(path);command(window,"FILE_CLOSE")->trigger();drain();check(!document->modified()&&document->can_undo()&&ScoreDocument::open(native_path(path)).data().primary_layers[0].cells[0].label[0]=='2',"last Score view auto-saves real SXF and retains Undo");
    window.open_file(path);edit("34");const auto active=window.active_score()->document();QFile::remove(path);answer(QMessageBox::Cancel);command(window,"FILE_CLOSE")->trigger();check(window.active_score()&&active->modified(),"missing Score autosave target falls back to Cancel without loss");QDir().mkdir(path);answer(QMessageBox::Ok);command(window,"FILE_CLOSE")->trigger();check(window.active_score()&&active->modified()&&QFileInfo(path).isDir(),"Score ordinary writer failure keeps dirty view and target directory");QDir().rmdir(path);active->save(native_path(path));
    edit("45");settings.setValue("PrefInfo/AutoSaveScore",0);answer(QMessageBox::Cancel);check(!window.close()&&window.active_score()&&active->modified(),"quit Cancel leaves dirty Score view open");settings.setValue("PrefInfo/AutoSaveScore",1);check(window.close()&&!active->modified(),"quit auto-save includes Score owner and succeeds after ordinary save");
    MainWindow reopened;reopened.open_file(path);check(reopened.active_score()&&reopened.active_score()->document()->data().primary_layers[0].cells[0].label[0]=='4',"public SXF route reopens final auto-saved exposure");reopened.close();
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("FileWorkflowW02");QStandardPaths::setTestModeEnabled(true);
    if(argc==3&&QString::fromLocal8Bit(argv[1])=="--print-fixture"){
        auto data=retas::make_document(100,80,32,100);
        for(int y=0;y<80;++y)for(int x=0;x<100;++x)data.active_plane()->raster->set_pixel(x,y,retas::Pixel::rgba8(220,20,10));
        QPrinter pdf(QPrinter::HighResolution);pdf.setResolution(100);pdf.setOutputFormat(QPrinter::PdfFormat);pdf.setOutputFileName(QString::fromLocal8Bit(argv[2]));
        pdf.setPageSize(QPageSize(QSizeF(50.8,40.64),QPageSize::Millimeter,"fixture"));pdf.setPageMargins(QMarginsF(2.54,2.54,2.54,2.54),QPageLayout::Millimeter);pdf.setCopyCount(2);
        paintman::PrintWorkflow::render(pdf,data,{2,1,{}},"print placement fixture");return 0;
    }
    if(argc==3&&QString::fromLocal8Bit(argv[1])=="--score-print-fixture"){
        retas::ScoreGeneral general;general.frame_count=600;general.layer_count=6;general.fps=24;general.settings.resize(6);general.visibility.resize(7);auto score=retas::ScoreDocument::create(general);score.set_exposure(retas::ScoreBank::Primary,0,144,1,retas::ascii("25"));score.set_exposure(retas::ScoreBank::Derived,0,288,1,retas::ascii("43"));
        auto data=score.data();data.direction=retas::encode_cp936("摄影表打印验收\r普通双栏、页范围2–3、两份；台词与摄影机批注。");data.voice[144]=retas::encode_cp936("台词");data.voice[144].resize(6);retas::ScoreObjects objects;retas::ScoreMotionObject note;note.common.kind_flags=2;note.common.field6=16;note.common.frame0=146;note.common.frame1=150;note.common.x0=12;note.common.x1=200;note.attributes=retas::ScoreTextAttributes{0x00e8f5ff,0x00000080,0,9,retas::encode_cp936("摄影机批注"),{}};objects.motion.push_back(note);data.objects=retas::encode_score_objects(objects,retas::ScoreObjectsWriteMode::PreserveWire);
        QPrinter pdf(QPrinter::HighResolution);pdf.setResolution(100);pdf.setOutputFormat(QPrinter::PdfFormat);pdf.setOutputFileName(QString::fromLocal8Bit(argv[2]));pdf.setCopyCount(2);paintman::PrintWorkflow::render_score(pdf,data,{},"Score print fixture",2,3);return 0;
    }
    QTemporaryDir folder;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,folder.path());

    try{
        using namespace retas;using namespace paintman;core_checks(folder.path());remaining_core_checks();score_gui_checks(folder.path());
        {
            QSettings preferences;preferences.setValue("PrefInfo/RETASv5Compatible",1);
            auto data=make_document(3,1,32,200);
            auto& layer=data.layers[0];layer.family=0x10040000;layer.common.opacity=50;
            auto paint=layer.planes.front();paint.family=0x12400001;paint.common.opacity_mode=5;
            auto ink=paint;ink.family=0x11410001;ink.raster=Raster(3,1,32,200);
            paint.raster->set_pixel(1,0,Pixel::rgba8(255,128,0));layer.planes={std::move(paint),std::move(ink)};
            Document doc(data);DocumentFileState state;
            const auto dest=folder.filePath("to-stylos.dga");save_document_file(doc,state,dest);
            auto reopened=load_document_file(dest);Reader preview(reopened.data.preview);
            check(reopened.data.dga&&preview.u16()==8&&decode_offscreen(preview).pixel(1,0)==Pixel::rgba8(255,192,129),
                "Save As CEL to DGA selects the destination drawing preview renderer");
            preferences.remove("PrefInfo/RETASv5Compatible");
        }
        {QSettings settings;settings.remove("AppPath");MainWindow empty;check(!command(empty,"FILE_RECENT_0")->isEnabled(),"empty recent placeholder stays disabled after context update");empty.close();}
        {
            QSettings settings;RecentFiles files;
            for(int i=0;i<12;++i){const auto path=folder.filePath(QString("recent-%1.cel").arg(i));write_file_atomic(native_path(path),encode_cel(make_document(4,4)));files.touch(path);}
            check(files.paths().size()==10&&files.paths().first().endsWith("recent-11.cel"),"MRU evicts oldest at ten entries");
            const auto path=files.paths()[5];files.touch(path);check(files.paths().size()==10&&files.paths().first()==path,"repeat path promotes without duplicate");
            files.touch(folder.filePath("skip.csv"));files.touch(folder.filePath("skip.tsf"));check(files.paths().first()==path,"native CSV/TSF exclusion preserved");
            files.store(settings);QFile::remove(path);RecentFiles restored;restored.load(settings);check(restored.paths().size()==9&&!restored.paths().contains(path),"startup filters missing entries without reopening documents");
        }
        {
            QSettings settings;const auto path=folder.filePath("recent-11.cel");settings.setValue("AppPath/RecentPathCount",12);
            for(int i=0;i<12;++i)settings.setValue(QString("AppPath/RecentPath%1").arg(i*2),path);
            RecentFiles raw;raw.load(settings);check(raw.paths().size()==12,"native startup preserves duplicate and over-ten MRU entries within rebuild budget");raw.remove_at(1);check(raw.paths().size()==11,"missing recent removal deletes only selected index");
            raw.touch(folder.filePath("new.cel"));check(raw.paths().size()==12,"native insertion only evicts when existing count equals ten");settings.setValue("AppPath/RecentPathCount",4096);for(int i=0;i<4096;++i)settings.setValue(QString("AppPath/RecentPath%1").arg(i*2),path);
            raw.load(settings);raw.touch(folder.filePath("over-budget.cel"));check(raw.paths().size()==4096,"MRU resource limit cannot throw after an ordinary file writer has committed");settings.remove("AppPath");
        }
        QSettings settings;
        {
            auto colors=default_palette();colors.entries[0]=Pixel::rgba8(255,0,0);const auto scs=folder.filePath("recent.scs");write_file_atomic(native_path(scs),encode_palette(colors,PaletteFormat::Scs));
            colors.entries[0]=Pixel::rgba8(0,0,255);const auto cpf=folder.filePath("recent.cpf");write_file_atomic(native_path(cpf),encode_palette(colors,PaletteFormat::Cpf));
            settings.setValue("AppPath/RecentPathCount",2);settings.setValue("AppPath/RecentPath0",scs);settings.setValue("AppPath/RecentPath2",cpf);
            MainWindow palettes;ColorPalette* palette=nullptr;for(auto* widget:palettes.findChildren<QWidget*>())if(auto* found=dynamic_cast<ColorPalette*>(widget))palette=found;check(palette,"production palette service exists");
            command(palettes,"FILE_RECENT_0")->trigger();check(palette->active_palette().entries[0]==Pixel::rgba8(255,0,0),"Recent SCS route imports actual colors into the palette service");
            command(palettes,"FILE_RECENT_1")->trigger();check(palette->active_palette().entries[0]==Pixel::rgba8(0,0,255)&&command(palettes,"FILE_RECENT_0")->data().toString()==scs,"Recent CPF route imports actual colors without MRU promotion");
            palettes.close();settings.remove("AppPath");
        }
        settings.setValue("PrefInfo/AutoSaveCel",0);settings.setValue("PrefInfo/AutoSaveChart",0);
        const auto path=folder.filePath("production.cel");auto data=make_document(8,8);data.layers[0].common.flags[2]=1;data.active_plane()->raster->set_pixel(2,2,Pixel::rgba8(240,20,10));write_file_atomic(native_path(path),encode_cel(data));
        MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"production file opens");const auto owner=canvas->document;
        check(command(window,"FILE_PAGE_SETTING")->isEnabled()&&command(window,"FILE_PRINT_SETTING")->isEnabled(),"page and cel print-settings production routes enabled");
        check(command(window,"FILE_RECENT_0")->data().toString()!=path,"ordinary public Open does not promote native MRU");
        change(*owner,Pixel::rgba8(20,30,240));canvas->refresh();canvas->changed();owner->set_region_selection(rectangle_selection({2,2,1,1}));canvas->changed();
        answer(QMessageBox::No);const auto before=owner->state_generation();command(window,"FILE_LAYERREVERT")->trigger();check(owner->state_generation()==before,"cancelled public layer restore preserves history");
        answer(QMessageBox::Yes);command(window,"FILE_LAYERREVERT")->trigger();check(owner->data.active_plane()->raster->pixel(2,2)==Pixel::rgba8(240,20,10),"public layer restore writes saved selected pixel");
        command(window,"EDIT_UNDOANDREDO")->trigger();check(owner->data.active_plane()->raster->pixel(2,2)==Pixel::rgba8(20,30,240),"public combined history undoes actual restore");
        command(window,"EDIT_UNDOANDREDO")->trigger();check(owner->data.active_plane()->raster->pixel(2,2)==Pixel::rgba8(240,20,10),"public combined history redoes actual restore");
        {
            QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="file-print-setting"){d->findChild<QComboBox*>("print-size-type")->setCurrentIndex(1);d->findChild<QComboBox*>("print-position-type")->setCurrentIndex(4);d->findChild<QCheckBox*>("print-frame")->setChecked(false);d->accept();}});
            const auto gen=owner->state_generation();command(window,"FILE_PRINT_SETTING")->trigger();const auto accepted=load_cel_print_settings(settings);
            check(accepted.size_type==2&&accepted.position_type==5&&accepted.excluded_families==std::vector<std::uint32_t>{0x40001000u}&&owner->state_generation()==gen,"public settings accept persists parameters without document history");
            QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QDialog*>(top);d&&d->objectName()=="file-print-setting"){d->findChild<QComboBox*>("print-size-type")->setCurrentIndex(0);d->reject();}});
            command(window,"FILE_PRINT_SETTING")->trigger();check(load_cel_print_settings(settings)==accepted,"cancel writes loaded settings without admitting changed controls");
#ifdef Q_OS_MACOS
            schedule_native_print_cancel();
#else
            QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QPageSetupDialog*>(top))d->reject();});
#endif
            command(window,"FILE_PAGE_SETTING")->trigger();check(owner->state_generation()==gen,"page setup cancellation has no document publication");
#ifdef Q_OS_MACOS
            schedule_native_print_cancel();
#else
            QTimer::singleShot(0,[]{for(auto* top:QApplication::topLevelWidgets())if(auto* d=dynamic_cast<QPrintDialog*>(top))d->reject();});
#endif
            command(window,"FILE_PRINT")->trigger();check(owner->state_generation()==gen,"public print cancellation never saves or changes history");
            QPrinter pdf(QPrinter::HighResolution);pdf.setOutputFormat(QPrinter::PdfFormat);const auto out=folder.filePath("print.pdf");pdf.setOutputFileName(out);
            check(PrintWorkflow::render(pdf,owner->data,accepted,"test"),"production print renderer finishes PDF device lifecycle");
            QFile file(out);check(file.open(QIODevice::ReadOnly)&&file.read(5)=="%PDF-","print output is a real PDF");
            const auto image=cel_print_image(owner->data,accepted);check(image.pixelColor(0,0)==QColor(Qt::white),"transparent print pixels have white paper background");
            auto excluded=accepted;excluded.excluded_families={0x10000100};check(cel_print_image(owner->data,excluded).pixelColor(2,2)==QColor(Qt::white),"excluded layer families affect actual print pixels");
            const auto target=cel_print_target({10,20,100,80},{200,100},100,100,{2,5,{}});check(target==QRect(-40,10,200,100),"actual-size centered output clips using recovered placement");
            rejects([&]{auto invalid=owner->data;invalid.unrestored_external_content=true;cel_print_image(invalid,accepted);},"printing refuses incomplete resource content");
        }
        command(window,"FILE_SAVE")->trigger();check(!owner->modified(),"public save leaves existing history usable");check(command(window,"FILE_RECENT_0")->data().toString()==path,"successful public Save promotes actual MRU action");change(*owner,Pixel::rgba8(4,5,6));canvas->changed();
        {
            const auto output=folder.filePath("export.bmp");QTimer dialogs;
            QObject::connect(&dialogs,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets()){
                if(auto* picker=dynamic_cast<QFileDialog*>(top);picker&&picker->isVisible()){
                    for(const auto& filter:picker->nameFilters())if(filter.contains("*.bmp")){picker->selectNameFilter(filter);break;}
                    picker->selectFile(output);static_cast<QDialog*>(picker)->accept();
                }else if(auto* dialog=dynamic_cast<QDialog*>(top);dialog&&dialog->isVisible()&&(dialog->windowTitle()=="BMP 导出设置"||dialog->objectName()=="raster-export-settings-dialog"))dialog->accept();
            }});dialogs.start(5);const auto gen=owner->state_generation();command(window,"FILE_EXPORT_RASTER")->trigger();dialogs.stop();
            check(QFileInfo::exists(output)&&command(window,"FILE_RECENT_0")->data().toString()==output&&owner->path==native_path(path)&&owner->state_generation()==gen,"successful production export promotes destination without rebinding or history");
            command(window,"FILE_RECENT_1")->trigger();check(window.active_canvas()->document==owner&&command(window,"FILE_RECENT_0")->data().toString()==output,"Recent existing-open activation does not promote or reorder");
        }
        settings.setValue("PrefInfo/AutoSaveCel",-1);
        command(window,"WINDOW_NEWCELWINDOW")->trigger();drain();auto* second=window.active_canvas();auto* host=window.findChild<QMdiArea*>()->activeSubWindow();host->close();drain();
        check(owner->modified()&&load_document_file(path).data.active_plane()->raster->pixel(2,2)!=Pixel::rgba8(4,5,6),"nonfinal shared close performs no automatic save");
        window.open_file(path);drain();
        const auto original_bytes=read_file(native_path(path));QFile::remove(path);answer(QMessageBox::Cancel);command(window,"FILE_CLOSE")->trigger();drain();check(window.active_canvas()&&owner->modified()&&!QFileInfo::exists(path),"missing autosave source uses ordinary prompt and Cancel keeps window");
        QDir().mkdir(path);answer(QMessageBox::Ok);command(window,"FILE_CLOSE")->trigger();drain();check(window.active_canvas()&&owner->modified()&&QFileInfo(path).isDir(),"autosave replacement failure retains dirty window and target directory");QDir().rmdir(path);write_file_atomic(native_path(path),original_bytes);
        window.open_file(path);drain();command(window,"FILE_CLOSE")->trigger();drain();check(!owner->modified()&&owner->can_undo()&&load_document_file(path).data.active_plane()->raster->pixel(2,2)==Pixel::rgba8(4,5,6),"last dirty view auto-saves ordinary file and preserves history");
        {
            const auto previous=command(window,"FILE_RECENT_0")->data();write_file_atomic(native_path(folder.filePath("damaged.rcc")),ascii("bad chart"));
            answer(QMessageBox::Ok);window.open_file(folder.filePath("damaged.rcc"));answer(QMessageBox::Ok);window.open_file(folder.filePath("missing.ccf"));
            check(!window.active_chart()&&command(window,"FILE_RECENT_0")->data()==previous,"malformed/missing public Chart open stays contained and preserves MRU");
        }
        // Chart uses the same close policy and its real native writer.
        const auto chart_path=folder.filePath("chart.rcc");write_file_atomic(native_path(chart_path),encode_rcc(ColorChartData{}));window.open_file(chart_path);drain();auto* editor=window.active_chart();check(editor,"public extension route opens native Chart");
        auto chart=editor->document();auto item=chart->data.at({0,0});item.color=Pixel::rgba8(9,8,7);chart->set_item({0,0},item,"color");settings.setValue("PrefInfo/AutoSaveChart",2);command(window,"FILE_CLOSE")->trigger();drain();
        check(!chart->modified()&&chart->can_undo()&&load_color_chart(native_path(chart_path)).data.at({0,0}).color==item.color,"Chart close policy executes ordinary RCC writer and retains history");
        window.close();std::cout<<checks<<" file workflow checks passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
