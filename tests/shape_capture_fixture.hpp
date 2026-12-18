#pragma once
#include "retas/shape_tool.hpp"
#include "../src/tools/shape_document_capture.hpp"
#include "../src/vector/vector_shape_paint.hpp"

namespace retas_test::shape_capture {
using namespace retas;
inline Document* reentrant_document{};
inline std::stop_source* reentrant_stop{};
inline int occurrence{},remaining{},mutation{};
inline bool fired{},allocation_failure{};
inline std::size_t forbidden{};inline bool forbidden_seen{};
inline std::size_t watched_size{},watched_allocations{};
inline std::shared_ptr<DocumentData> cycle_source;
inline bool cycle_hook{};
inline bool null_hook{};
inline int census_hook{};
inline std::shared_ptr<const Bytes> census_original;
inline std::shared_ptr<Bytes> rebound_tile;
inline void mutate(DocumentData& d,RegionSelection& selected,int kind){
    switch(kind){
    case 0:d.layers[1].common.name[0]=0xa1;d.layers[1].runtime_vector_high_water[0]=777;d.preview[0]=0xa2;break;
    case 1:d.base.flags^=0x80;d.layer_suffix[0]^=0x80;d.trailing[0]^=0x80;break;
    case 2:{auto bytes=std::make_shared<Bytes>(*d.original);(*bytes)[0]^=0x80;d.original=std::move(bytes);break;}
    case 3:{auto nested=std::make_shared<DocumentData>(*d.original_content);nested->preview[0]^=0x80;nested->layers[0].runtime_vector_high_water[3]=777;d.original_content=std::move(nested);break;}
    case 4:(*d.layers[1].planes[0].raster->tiles.at({0,0}))[0]^=0x80;break;
    case 5:const_cast<BinaryMask&>(*selected.mask).set(1,1,false);break;
    case 6:{auto& mask=const_cast<BinaryMask&>(*selected.mask);mask.set(300,300,true);mask.set(300,300,false);break;}
    case 8:d.layers[1].planes[0].raster->tiles.at({0,0})=rebound_tile;break;
    case 7:d.layers[1].planes[0].pixels_changed=true;d.layers[1].planes[0].visibility_modified=true;break;
    }
}
inline bool allocation(std::size_t n){
    if(watched_size&&n==watched_size)++watched_allocations;
    if(cycle_hook&&n==2*1024*1024){
        if(watched_allocations>12)return false;
        if(!fired){fired=true;cycle_source->original_content=cycle_source;}
        return true;
    }
    if(reentrant_document&&null_hook&&n==reentrant_document->data.layers.size()*sizeof(Layer)){
        null_hook=false;fired=true;reentrant_document->data.layers.back().planes[0].raster->tiles.begin()->second.reset();
    }
    if(reentrant_document&&census_hook&&n==sizeof(const Bytes*)){
        const auto kind=census_hook;census_hook=0;fired=true;
        if(kind==1)reentrant_document->data.original_content=cycle_source;
        else reentrant_document->data.original=census_original;
    }
    if(forbidden&&n==forbidden){forbidden_seen=true;return false;}
    if(!reentrant_document||n!=2*1024*1024||--remaining)return true;
    fired=true;mutate(reentrant_document->data,reentrant_document->region_selection,mutation);
    if(reentrant_stop)reentrant_stop->request_stop();return !allocation_failure;
}
inline void constructor_null(DocumentData input,ShapeToolSettings settings,void(*check)(bool,const char*)){
    auto sibling=make_document(8,8,64).layers[0];sibling.planes[0].raster->set_pixel(0,0,Pixel::rgba8(1,2,3));input.layers.push_back(std::move(sibling));
    Document doc(std::move(input));doc.transact("old Redo",[](DocumentData& d){d.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);doc.undo();
    const auto backing=doc.data.layers.back().planes[0].raster->tiles.begin()->second;const auto generation=doc.state_generation();
    reentrant_document=&doc;null_hook=true;fired=false;bool refused{};try{ShapeToolSession session(doc,settings,false);}catch(const std::invalid_argument&){refused=true;}
    reentrant_document=nullptr;null_hook=false;
    check(fired&&refused&&!doc.data.layers.back().planes[0].raster->tiles.begin()->second&&doc.state_generation()==generation&&!doc.can_undo()&&doc.can_redo(),"Shape capture rejects backing reset during Layer allocation and preserves actual live null state/history");
    doc.data.layers.back().planes[0].raster->tiles.begin()->second=backing;doc.redo();check(doc.data.trailing==Bytes{0xe7}&&doc.can_undo()&&!doc.can_redo(),"old Redo still executes after caller restores its reset raster backing");
}
inline void constructor_census(void(*check)(bool,const char*)){
    for(int kind:{1,2}){auto input=make_document(8,8,64);input.layers[0].common.flags[2]=input.active_plane()->common.flags[2]=1;input.active_plane()->raster->set_pixel(0,0,Pixel::rgba8(1,2,3));Document doc(std::move(input));
        cycle_source=std::make_shared<DocumentData>();cycle_source->original_content=cycle_source;census_original=std::make_shared<Bytes>(17,0x73);
        reentrant_document=&doc;census_hook=kind;fired=false;bool refused{};try{ShapeToolSession session(doc,ShapeToolSettings{},false);}catch(const std::length_error&){refused=true;}
        reentrant_document=nullptr;census_hook=0;
        check(fired&&refused&&!doc.can_undo()&&!doc.can_redo()&&(kind==1?doc.data.original_content==cycle_source:doc.data.original==census_original),"Raster census rejects reentrant cycles or excess backing references before an unbudgeted traversal/allocation");
        cycle_source->original_content.reset();cycle_source.reset();census_original.reset();
    }
}
inline void constructor_cycle(DocumentData input,ShapeToolSettings settings,void(*check)(bool,const char*)){
    input.preview=Bytes(2*1024*1024,0x71);auto nested=std::make_shared<DocumentData>();nested->preview=Bytes(2*1024*1024,0x72);input.original_content=nested;
    Document doc(std::move(input));doc.transact("old Redo",[](DocumentData& d){d.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);doc.undo();
    const auto generation=doc.state_generation();cycle_source=nested;cycle_hook=true;fired=false;watched_size=2*1024*1024;watched_allocations=0;
    bool depth_denied{};try{ShapeToolSession session(doc,settings,false);}catch(const std::length_error&){depth_denied=true;}catch(const std::bad_alloc&){}
    cycle_hook=false;watched_size=0;cycle_source.reset();
    check(fired&&depth_denied&&watched_allocations<=2&&doc.data.original_content==nested&&nested->original_content==nested,"Shape capture checks the captured chain length after allocator inserts a live self-cycle");
    check(doc.state_generation()==generation&&!doc.can_undo()&&doc.can_redo()&&doc.data.preview.front()==0x71&&nested->preview.front()==0x72,"recursive capture refusal preserves actual live metadata, epochs and old history");
    nested->original_content.reset();doc.redo();check(doc.data.trailing==Bytes{0xe7}&&!doc.can_redo()&&doc.can_undo(),"old Redo remains executable after caller removes its reentrant cycle");
}
inline void raster_backings(void(*check)(bool,const char*)){
    // Independent identity oracle: 1024 physical coordinates and three
    // original/nested occurrences all share one writable512KiB allocation.
    // Logical raster input is512MiB; exactly ONE private backing is required.
    auto source=make_document(16000,16000,64);source.layers[0].common.flags[2]=source.active_plane()->common.flags[2]=1;
    auto backing=std::make_shared<Bytes>(512*1024,0x55);
    for(int y=0;y<32;++y)for(int x=0;x<32;++x)source.active_plane()->raster->tiles[{x,y}]=backing;
    source.original=backing;auto nested=std::make_shared<DocumentData>(make_document(8,8,64));nested->original=backing;nested->active_plane()->raster->tiles[{0,0}]=backing;nested->preview={0x61};source.original_content=nested;
    check(can_apply_shape_outline(source)&&source.active_plane()->raster->tiles.size()*backing->size()==512ull*1024*1024,"shared512MiB logical Raster remains eligible before witness preparation");
    Document document(source);ShapeToolSettings settings;settings.shape_type=1;settings.pen_width_px=1;
    watched_size=backing->size();watched_allocations=0;ShapeToolSession session(document,settings,false);watched_size=0;
    check(watched_allocations==1&&session.update({192000,192000,12800,12800,0}).accepted,"complete Raster witness freezes one backing across all coordinates/original/nested aliases");
    (*backing)[0]^=0x80;const auto result=session.finish();
    check(result.stale&&!result.performed&&!result.history_recorded&&!document.can_undo()&&(*document.data.original)[0]==std::uint8_t(0x55^0x80)&&document.data.active_plane()->raster->tiles.at({0,0})==backing,"independent frozen Raster witness detects writable alias mutation without replacing live COW storage");
    ShapeToolSession metadata(document,settings,false);check(metadata.update({128,128,96,64,0}).accepted,"shared Raster witness can recapture current bytes without proportional tile duplication");
    nested->preview[0]=0xa1;nested->layers[0].runtime_vector_high_water[0]=777;
    const auto stale=metadata.finish();check(stale.stale&&!stale.performed&&document.data.original_content->preview==Bytes{0xa1}&&document.data.original_content->layers[0].runtime_vector_high_water[0]==777,"complete Raster capture isolates nested document metadata and runtime high water");
}
inline void attach_source(DocumentData& d){
    auto sibling=make_document(8,8,d.layers[0].common.depth).layers[0];sibling.common.name={0x61};
    sibling.planes[0].raster->set_pixel(0,0,Pixel::rgba8(1,2,3));sibling.planes[0].pixels_changed=false;d.layers.push_back(std::move(sibling));
    d.preview=Bytes(2*1024*1024,0x62);d.layer_suffix={0x63};d.trailing={0x64};d.original=std::make_shared<Bytes>(17,0x65);
    auto nested=std::make_shared<DocumentData>(make_document(8,8,32));nested->preview={0x66};nested->original=std::make_shared<Bytes>(19,0x67);d.original_content=std::move(nested);
}
inline void preserve_replay_properties(const DocumentData& live,DocumentData& expected){
    expected.original=live.original;expected.original_content=live.original_content;expected.current_layer=live.current_layer;
    for(std::size_t i=0;i<live.layers.size();++i){auto& a=expected.layers[i];const auto& b=live.layers[i];a.common.name=b.common.name;a.common.opacity=b.common.opacity;a.common.opacity_mode=b.common.opacity_mode;a.common.flags[1]=b.common.flags[1];a.common.flags[2]=b.common.flags[2];a.visibility_modified=b.visibility_modified;a.current_plane=b.current_plane;
        for(std::size_t j=0;j<b.planes.size();++j){auto& p=a.planes[j];const auto& q=b.planes[j];p.common.name=q.common.name;p.common.color=q.common.color;p.common.flags[1]=q.common.flags[1];p.common.flags[2]=q.common.flags[2];p.visibility_modified=q.visibility_modified;p.frame_modified=q.frame_modified;p.vanishing_modified=q.vanishing_modified;}}
}
inline void currency(DocumentData input,ShapeToolSettings settings,ShapeGeometryPacket packet,void(*check)(bool,const char*)){
    for(int kind=0;kind<8;++kind)for(int phase:{1,2})for(int action:{0,1,2}){
        auto source=input;attach_source(source);Document doc(std::move(source));
        auto mask=std::make_shared<BinaryMask>(512,512);for(int y=0;y<8;++y)for(int x=0;x<8;++x)mask->set(x,y);
        doc.set_region_selection({SelectionLayerState::Mask,{0,0,8,8},{},mask,{512,512}});
        doc.transact("actual old Redo",[](DocumentData& d){d.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);
        auto redo=modal_detail::frozen(doc.data,{});doc.undo();
        ShapeToolSession session(doc,settings,false);check(session.update(packet).accepted,"Shape capture fixture reaches actual transient geometry");
        auto expected=modal_detail::frozen(doc.data,{});auto expected_selection=doc.region_selection;expected_selection.mask=std::make_shared<BinaryMask>(*mask);mutate(expected,expected_selection,kind);
        const auto generation=doc.state_generation(),selection_generation=doc.region_selection_generation();std::stop_source stop;
        reentrant_document=&doc;reentrant_stop=action==1?&stop:nullptr;remaining=phase;mutation=kind;fired=false;allocation_failure=action==2;
        const auto result=session.finish(stop.get_token());reentrant_document=nullptr;reentrant_stop=nullptr;allocation_failure=false;
        check(fired&&result.stale&&!result.performed&&!result.history_recorded&&session.finished(),"allocation reentry refuses complete stale Shape source before history");
        check(action!=1||result.cancelled,"stale allocation cancellation remains cancellation");
        check(modal_detail::data_same(doc.data,expected)&&modal_detail::selection_same(doc.region_selection,expected_selection)&&doc.region_selection.mask==mask,"Shape failure retains complete actual live bytes/H/selection bits and zero blocks");
        check(doc.state_generation()==generation&&doc.region_selection_generation()==selection_generation&&!doc.can_undo()&&doc.can_redo(),"Shape source failure retains epochs and executable old Redo");
        // A direct writable tile alias also belongs to the existing COW
        // Revision. This test expects that actual old shared backing, while
        // the independently frozen Shape witness must still detect the edit.
        if(kind==4)redo.layers[1].planes[0].raster->tiles.at({0,0})=std::make_shared<Bytes>(*doc.data.layers[1].planes[0].raster->tiles.at({0,0}));
        preserve_replay_properties(doc.data,redo);doc.redo();check(modal_detail::data_same(doc.data,redo)&&doc.can_undo()&&!doc.can_redo(),"old Redo really replays its complete former revision");
        doc.undo();check(modal_detail::data_same(doc.data,expected)&&doc.can_redo()&&!doc.can_undo(),"old Redo opposite restores actual newer source after failed Shape");
    }
}
inline void snapshots(DocumentData input,ShapeToolSettings settings,ShapeGeometryPacket packet,void(*check)(bool,const char*)){
    auto backing=std::make_shared<Bytes>(4096,0x71);
    auto nested=std::make_shared<DocumentData>();
    nested->original=backing;
    input.original_content=nested;
    input.original=backing;
    std::uint64_t cost{};modal_detail::data_charge(input,cost);
    auto reserve=capacity::bytes-4*cost;
    vector_shape_detail::reserve_document_snapshots(input,reserve);
    check(reserve==capacity::bytes,"four complete logical document snapshots fit the remaining counter exactly");
    reserve=capacity::bytes-4*cost+1;
    auto start=reserve;bool refused{};
    try{vector_shape_detail::reserve_document_snapshots(input,reserve);}catch(const std::length_error&){refused=true;}
    check(refused&&reserve==start,"snapshot overflow leaves the caller's ledger unchanged");
    Document document(input);
    ShapeToolSession session(document,settings,false);
    check(session.update(packet).accepted,"shape with a nested source can be previewed");
    (*backing)[0]^=0x40;
    const auto output=session.finish();
    check(output.stale&&!document.can_undo()&&nested->original->front()==0x31,"writable source byte alias invalidates a held shape");
}
}
