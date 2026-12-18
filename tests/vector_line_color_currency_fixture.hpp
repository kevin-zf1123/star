#include "vector_load_expectations.hpp"
#pragma once
#include "../src/document/modal_document_guard.hpp"
#include "../src/tools/shape_document_capture.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>

namespace lcol_currency_test {
using namespace retas;
using namespace retas_test;
inline int checks{};
inline void check(bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(why);}
inline std::array<std::uint64_t,5> epochs(const Document& d){return {d.state_generation(),d.region_selection_generation(),d.floating_selection_generation(),d.grid_generation(),d.guide_generation()};}
enum class Change {None,Selection,Current,HighWater,Flat,Original,Nested,Tile,SelectionBit,SelectionBlock,InputBit,InputBlock,SelectionBounds,InputReplacement,Runtime,BodyLineColor,BodyFaceColor,BodyVertexOrder};
struct Fixture {
    DocumentData data;
    std::shared_ptr<Bytes> original=std::make_shared<Bytes>(17,0x63),tile;
    std::shared_ptr<DocumentData> nested;
    std::shared_ptr<BinaryMask> selected=std::make_shared<BinaryMask>(512,512);
    BinaryMask input{512,512},replacement{512,512};
    RegionSelection selection,new_selection;
    std::filesystem::path new_path{"/tmp/lcol-newer-runtime.cel"};
    std::size_t color_offset{};
    std::size_t vertex_offset{},vertex_record_bytes{};
    explicit Fixture(int depth):data(decode_cel(vector_line_fixture(depth))),nested(std::make_shared<DocumentData>(make_document(4,4,depth,144))){
        data.layers[0].common.width=data.layers[0].common.height=512;
        auto sibling=make_document(32,24,depth,144).layers[0];sibling.common.name={0x61};
        sibling.planes[0].raster->set_pixel(0,0,Pixel{0x1111,0x2222,0x3333,0x4444});tile=sibling.planes[0].raster->tiles.begin()->second;
        data.layers.push_back(std::move(sibling));data.preview=Bytes(257,0x62);data.trailing={0x67};nested->trailing={0x64};
        data.original=original;data.original_content=nested;selected->set(20,18);input.set(16,8);replacement=input;
        selection={SelectionLayerState::Mask,{20,18,1,1},{2,-3},selected,{512,512}};
        new_selection=rectangle_selection({3,4,2,3},{-2,1},{512,512});
    }
    void mutate(Document& d,Change change){switch(change){
        case Change::None:break;
        case Change::Selection:d.set_region_selection(new_selection);break;
        case Change::Current:d.data.current_layer=1;break;
        case Change::HighWater:d.data.layers[0].runtime_vector_high_water[0]=777;d.data.layers[1].runtime_vector_high_water[0]=888;break;
        case Change::Flat:d.data.layers[1].common.name[0]=0xa1;d.data.preview[0]=0xa2;d.data.trailing[0]=0xa3;break;
        case Change::Original:(*original)[0]=0xa4;break;
        case Change::Nested:nested->trailing[0]=0xa5;break;
        case Change::Tile:(*tile)[0]=0xa6;break;
        case Change::SelectionBit:selected->set(21,18);selected->set(21,18,false);break;
        case Change::SelectionBlock:selected->materialize_block(1,1);selected->release_block(1,1);break;
        case Change::InputBit:input.set(21,18);input.set(21,18,false);break;
        case Change::InputBlock:input.materialize_block(1,1);input.release_block(1,1);break;
        case Change::SelectionBounds:d.region_selection.bounds.width++;break;
        case Change::InputReplacement:input=replacement;break;
        case Change::Runtime:d.grid.enabled=true;d.guide.enabled=false;d.path.swap(new_path);break;
        case Change::BodyLineColor:case Change::BodyFaceColor:{const std::uint64_t color=0xffff0123456789abull;auto& body=d.data.layers[0].specific;for(unsigned i=0;i<8;++i)body[color_offset+i]=std::uint8_t(color>>(8*(7-i)));break;}
        case Change::BodyVertexOrder:{auto& body=d.data.layers[0].specific;for(std::size_t i=0;i<vertex_record_bytes;++i)std::swap(body[vertex_offset+i],body[vertex_offset+vertex_record_bytes+i]);break;}
    }}
    DocumentData changed(DocumentData before,Change change)const{switch(change){
        case Change::Current:before.current_layer=1;break;
        case Change::HighWater:before.layers[0].runtime_vector_high_water[0]=777;before.layers[1].runtime_vector_high_water[0]=888;break;
        case Change::Flat:before.layers[1].common.name[0]=0xa1;before.preview[0]=0xa2;before.trailing[0]=0xa3;break;
        case Change::Original:{auto b=std::make_shared<Bytes>(*before.original);(*b)[0]=0xa4;before.original=b;break;}
        case Change::Nested:{auto b=std::make_shared<DocumentData>(*before.original_content);b->trailing[0]=0xa5;before.original_content=b;break;}
        case Change::Tile:{auto& b=before.layers[1].planes[0].raster->tiles.begin()->second;b=std::make_shared<Bytes>(*b);(*b)[0]=0xa6;break;}
        default:break;
    }return before;}
};
struct Hook {
    bool armed{},fired{},fail{};std::size_t count{},at{},bytes{},occurrence{},matched{};
    std::array<std::size_t,32768> sizes{};Document* document{};Fixture* fixture{};Change change{Change::None};std::stop_source* stop{};
};
inline thread_local Hook hook;
inline void allocation(std::size_t n){
    if(!hook.armed)return;const auto i=hook.count++;if(i<hook.sizes.size())hook.sizes[i]=n;
    const bool fire=hook.at?hook.count==hook.at:(hook.bytes&&n==hook.bytes&&++hook.matched==hook.occurrence);
    if(!fire)return;hook.fired=true;hook.armed=false;
    if(hook.fixture)hook.fixture->mutate(*hook.document,hook.change);if(hook.stop)hook.stop->request_stop();
    const auto fail=hook.fail;hook.armed=true;if(fail)throw std::bad_alloc();
}
inline LineColorSettings whole(){LineColorSettings p;p.whole_vector=1;return p;}
inline DocumentData recolored(DocumentData data){auto a=decode_vector_line_archive(data.layers[0]);a.lines[0].value.color=0xffffabcd23451234ull;data.layers[0].specific=encode_vector_line_archive(a);return data;}
inline bool no_output(const LineColorToolResult& r){return !r.performed&&!r.storage_changed&&!r.history_recorded&&!r.changed_pixels&&!r.changed_records&&r.dirty==Rect{};}
inline bool masks_same(const BinaryMask& a,const BinaryMask& b){
    if(a.width()!=b.width()||a.height()!=b.height())return false;
    for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x)if(a.test(x,y)!=b.test(x,y))return false;
    for(int y=0;y<(a.height()+255)/256;++y)for(int x=0;x<(a.width()+255)/256;++x)if(a.block_present(x,y)!=b.block_present(x,y))return false;return true;
}

inline std::size_t publication_case(int depth,bool copied,std::size_t at,Change change,int ending,std::size_t bytes=0,std::size_t occurrence=0){
    Fixture f(depth);Document seed(f.data);seed.path="/tmp/lcol-source-runtime.cel";seed.set_region_selection(f.selection);
    seed.transact("real previous Redo",[](DocumentData& d){d.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);
    const auto old_redo=modal_detail::frozen(seed.data,{});seed.undo();std::optional<Document> copy;if(copied)copy.emplace(seed);auto& d=copied?*copy:seed;
    const auto before=modal_detail::frozen(d.data,{}),wanted=recolored(before),newer=f.changed(before,change);
    const auto selection=d.region_selection;const auto epoch=epochs(d);const auto grid=d.grid;const auto guide=d.guide;const auto path=d.path;const auto modified=d.modified();
    const auto selected_bits=*f.selected,input_bits=f.input;
    std::stop_source stop;hook={};hook.at=at;hook.bytes=bytes;hook.occurrence=occurrence;hook.document=&d;hook.fixture=&f;hook.change=change;hook.fail=ending==2;hook.stop=ending==1?&stop:nullptr;hook.armed=true;
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0x1000},whole(),Rect{15,7,2,2},&f.input,stop.get_token());hook.armed=false;
    const auto allocations=hook.count;const auto fired=hook.fired;hook={};
    if(!at&&!bytes){
        check(r.handled&&r.performed&&r.storage_changed&&r.history_recorded&&!r.cancelled&&r.changed_records==1&&r.dirty==Rect{5,5,22,6},"bounded LCOL success preserves native acceptance, damage and one history item");
        check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)==encode_cel(wanted),"whole target matches independent Color64 literal including complete unrelated/nonwire artwork");
        auto next=epoch;++next[0];check(epochs(d)==next&&d.region_selection==selection&&d.can_undo()&&!d.can_redo(),"accepted publication advances only content epoch and preserves selection");
        check(d.data.layers[1].planes[0].raster->tiles.begin()->second==f.tile&&d.data.original==f.original&&d.data.original_content==f.nested,"unedited live backing and original/save ownership identities survive publication");
        d.undo();check(modal_detail::data_same(d.data,before)&&encode_cel(d.data)==encode_cel(before),"actual successful Undo restores full native document and H");
        d.redo();check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)==encode_cel(wanted),"actual successful Redo restores full native document and H");
    }else{
        check(fired,"actual production allocation callback fires");
        check(no_output(r)&&(ending==1?r.cancelled:(!r.handled&&!r.error.empty()&&!r.cancelled)),"stale/cancel/allocation failure clears every output field");
        if(ending==0)check(r.error.find("LCOL source or selection changed")!=std::string::npos,"stale public candidate reports explicit currency error without an ABI field");
        check(modal_detail::data_same(d.data,newer)&&encode_cel(d.data)==encode_cel(newer),"rejection retains complete actual newer CEL, H, original, nested and tile data");
        auto next=epoch;if(change==Change::Selection)++next[1];check(epochs(d)==next,"rejection retains all five real generations without rolling them back");
        auto wanted_selection=selection;if(change==Change::Selection)wanted_selection=f.new_selection;if(change==Change::SelectionBounds)wanted_selection.bounds.width++;
        check(d.region_selection==wanted_selection&&d.region_selection.mask==wanted_selection.mask,"rejection retains actual selection state, bounds and backing identity");
        check(f.selected->test(20,18)&&!f.selected->test(21,18)&&!f.selected->block_present(1,1)&&f.input.test(16,8)&&!f.input.test(21,18)&&!f.input.block_present(1,1),"bit and physical block ABA retain complete original masks");
        check(masks_same(*f.selected,selected_bits)&&masks_same(f.input,input_bits),"all physical carrier bits and block-presence flags survive rejection");
        check(!d.can_undo()&&d.can_redo()&&d.modified()==modified,"rejection retains old executable Redo and dirty state");
        auto redo_wanted=f.changed(old_redo,(change==Change::Original||change==Change::Nested||change==Change::Tile)?change:Change::None);
        if(change==Change::Current)redo_wanted.current_layer=1;if(change==Change::Flat)redo_wanted.layers[1].common.name[0]=0xa1;
        d.redo();check(modal_detail::data_same(d.data,redo_wanted)&&encode_cel(d.data)==encode_cel(redo_wanted)&&d.can_undo()&&!d.can_redo(),"real previous Redo replays its retained full payload with PreserveCurrent semantics");
        check(d.region_selection==wanted_selection,"real previous Redo preserves newest global selection");
    }
    check(d.grid==grid&&d.guide==guide&&d.path==path,"LCOL does not replace unrelated Document runtime");
    return allocations;
}
inline void currency_cases(){
    for(int depth:{32,64})for(bool copied:{false,true}){
        const auto allocations=publication_case(depth,copied,0,Change::None,0);
        for(std::size_t offset=0;offset<3;++offset)for(int ending:{1,2})publication_case(depth,copied,allocations-offset,Change::None,ending);
        for(auto change:{Change::Selection,Change::Current,Change::HighWater,Change::Flat,Change::Original,Change::Nested,Change::Tile,Change::SelectionBit,Change::SelectionBlock,Change::InputBit,Change::InputBlock,Change::SelectionBounds})
            for(int ending:{0,1,2})publication_case(depth,copied,allocations,change,ending);
        // Candidate and rollback preview copies happen after the complete
        // artwork witness. Mutations do not resize any container being copied.
        for(std::size_t occurrence:{2u,3u})for(auto change:{Change::Selection,Change::HighWater,Change::Flat,Change::Original,Change::Nested,Change::Tile})
            publication_case(depth,copied,0,change,0,257,occurrence);
        // Mask word allocation follows the complete artwork witness and tests
        // reverse artwork mutation as well as mask changes during capture.
        for(auto change:{Change::HighWater,Change::Flat,Change::Original,Change::Nested,Change::Tile,Change::SelectionBit,Change::SelectionBlock,Change::InputBit,Change::InputBlock})
            publication_case(depth,copied,0,change,0,32768,1);
        // Same-value replacement is supported while copying artwork, never
        // replacement of a vector during that vector's own copy.
        publication_case(depth,copied,0,Change::InputReplacement,0,257,1);
    }
}
inline void runtime_and_output_cases(){for(int depth:{32,64}){
    Fixture f(depth);Document d(f.data);d.set_region_selection(f.selection);const auto wanted=recolored(modal_detail::frozen(d.data,{}));
    const auto old=d.path;hook={};hook.fixture=&f;hook.document=&d;hook.change=Change::Runtime;hook.bytes=257;hook.occurrence=2;hook.armed=true;
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0},whole(),Rect{15,7,2,2},&f.input);hook.armed=false;const auto fired=hook.fired;hook={};
    check(fired&&r.history_recorded&&d.grid.enabled&&!d.guide.enabled&&d.path=="/tmp/lcol-newer-runtime.cel"&&f.new_path==old,"new unrelated raw Grid, Guide and path runtime survives accepted artwork publication");
    const auto image=d.data.composite(depth);const auto expected=wanted.composite(depth);for(int y=0;y<24;++y)for(int x=0;x<32;++x)check(image.pixel(x,y)==expected.pixel(x,y),"actual RGBA agrees with independently recolored full document");
    const auto color=depth==64?Pixel{0x1234,0x2345,0xabcd,0xffff}:Pixel::rgba8(0x12,0x23,0xab);
    check(image.pixel(16,8)==color&&image.pixel(0,0)==(depth==64?Pixel{0x1111,0x2222,0x3333,0x4444}:Pixel::rgba8(0x11,0x22,0x33,0x44)),"actual RGBA reads new Line color and unchanged unrelated raster pixel");
    const auto path=std::filesystem::temp_directory_path()/("retas-lcol-currency-"+std::to_string(depth)+".cel");d.save(path);const auto reopened=decode_cel(read_file(path));
    check(encode_cel(reopened)==encode_cel(wanted)&&reopened.composite(depth).pixel(16,8)==color,"actual save and reopened native CEL retain graph/color and unrelated storage");std::filesystem::remove(path);
}}
inline void distinct_backing_cases(){for(int depth:{32,64})for(bool sparse:{false,true}){
    Fixture f(depth);auto& layer=f.data.layers[1];const int rows=depth==32?16:8;
    layer.common.width=32768;layer.common.height=rows*256;auto& raster=*layer.planes[0].raster;raster.width=32768;raster.height=rows*256;raster.tiles.clear();
    if(!sparse)for(int y=0;y<rows;++y)for(int x=0;x<128;++x)raster.tiles.emplace(TileCoord{x,y},f.tile);
    f.data.original=f.tile;f.nested->original=f.tile;Document d(f.data);const auto tiles=raster.tiles.size();
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0},whole(),Rect{15,7,1,2});
    check(r.handled&&r.history_recorded&&r.changed_records==1,"logical512MiB unrelated raster with absent tiles or shared physical backing remains admitted");
    const auto& stored=*d.data.layers[1].planes[0].raster;check(stored.width==32768&&stored.height==rows*256&&stored.tiles.size()==tiles,"large unrelated logical geometry and physical tile ownership survive");
    for(const auto& [key,tile]:stored.tiles){(void)key;check(tile==f.tile,"every unchanged aliased background tile retains its original owning pointer");}
    check(d.data.original==f.tile&&d.data.original_content==f.nested,"original/nested aliases retain original ownership across distinct-backing capture");
    d.undo();check(decode_vector_line_archive(d.data.layers[0]).lines[0].value.color==0xffffffff00000000ull,"large unrelated alias source supports actual Undo");d.redo();check(decode_vector_line_archive(d.data.layers[0]).lines[0].value.color==0xffffabcd23451234ull,"large unrelated alias source supports actual Redo");
}}
inline Layer exterior_paint(int depth){
    auto d=decode_cel(vector_paint_fixture(depth));auto& l=d.layers[0];auto a=decode_vector_paint_archive(l);
    a.base={};a.base.high_water.fill(-1);a.loops.clear();a.regions={{0,{{{},0,{},{}},{},{}},{}}};
    a.faces.clear();a.gradnodes.clear();a.gradations.clear();a.textures.clear();a.border.vertices.clear();a.border.models.clear();a.border.regions={0};a.face_high_water={-1,0,-1,-1,-1,-1};
    Writer list;vector_refs(list,{});vector_refs(list,{});vector_refs(list,{});list.u8(0xbe);l.planes[0].specific=list.data;l.specific=encode_vector_paint_archive(a);return l;
}
inline void storage_history_cases(){for(int depth:{32,64})for(bool color:{false,true}){
    Fixture f(depth);if(color){auto a=decode_vector_line_archive(f.data.layers[0]);a.lines[0].value.archived_bounds={128,128,128,128};f.data.layers[0].specific=encode_vector_line_archive(a);}else f.data.layers[0]=exterior_paint(depth);
    Document d(f.data);d.set_region_selection(f.selection);d.transact("actual older Undo",[](DocumentData& v){v.trailing.push_back(0xe6);},HistorySelection::PreserveCurrent);
    d.transact("actual old Redo",[](DocumentData& v){v.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);const auto old_redo=modal_detail::frozen(d.data,{});d.undo();
    const auto before=modal_detail::frozen(d.data,{});const auto epoch=epochs(d);const auto selection=d.region_selection;
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0},color?whole():LineColorSettings{},color?std::nullopt:std::optional<Rect>{Rect{10,10,10,10}});
    check(r.handled&&!r.cancelled&&r.storage_changed&&!r.history_recorded&&r.dirty==Rect{}&&r.performed==color,"empty saved damage preserves native storage-only color/no-Face history distinction");
    auto next=epoch;++next[0];check(epochs(d)==next&&d.region_selection==selection&&d.can_undo()&&d.can_redo(),"storage-only publication advances content currency while retaining both actual history directions and selection");
    auto wanted=before;
    if(color){wanted=recolored(before);check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)==encode_cel(wanted),"zero-damage LC recolor matches complete independent Color64 literal");}
    else{wanted.layers[0]=d.data.layers[0];check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)!=encode_cel(before),"no-currentFace conversion changes only the privately prepared target graph");}
    check(d.data.layers[1].planes[0].raster->tiles.begin()->second==f.tile&&d.data.original==f.original&&d.data.original_content==f.nested,"storage-only publication retains unrelated backing and original/save ownership");
    const auto bytes=encode_cel(d.data);check(encode_cel(decode_cel(bytes))==retas_test::load_expectation::file(bytes)&&!d.data.has_unrendered_content(),"real storage-only graph reopens through native consumer");
    if(color)check(d.data.composite(depth).pixel(16,8)==(depth==64?Pixel{0x1234,0x2345,0xabcd,0xffff}:Pixel::rgba8(0x12,0x23,0xab)),"zero-damage LC remains visible through actual RGBA consumer");
    else check(d.data.composite(depth).pixel(12,13).a==0,"no-Face storage-only graph stays transparent through actual RGBA consumer");
    d.redo();check(modal_detail::data_same(d.data,old_redo)&&encode_cel(d.data)==encode_cel(old_redo)&&d.can_undo()&&!d.can_redo(),"actual previous Redo remains executable after a storage-only edit");
    d.undo();check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)==bytes,"Undo of retained old Redo restores actual newly published storage");d.undo();check(modal_detail::data_same(d.data,f.data),"actual older Undo remains executable after a storage-only edit");
}}
inline void joint_budget_cases(){for(unsigned mib:{11u,14u}){
    Fixture f(32);f.data.preview.resize(mib*1024*1024,0x62);
    auto a=decode_vector_line_archive(f.data.layers[0]);a.layer_suffix.resize(2u*1024*1024,0x69);
    f.data.layers[0].specific=encode_vector_line_archive(a);
    Document d(f.data);const auto before=modal_detail::frozen(d.data,{});
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0},whole(),Rect{15,7,1,2});
    check(r.handled&&r.history_recorded&&modal_detail::data_same(d.data,recolored(before)),
          "large captures preserve the complete recolored document");
}}
inline void first_body_cases(){for(int depth:{32,64})for(int owner:{0,1,2})for(bool swap:{false,true})for(int ending:{0,1,2}){
    Fixture f(depth);if(owner==1)f.data.layers[0]=vector_paint_line_fixture(depth,0x21200000,0x21120001).layers[0];if(owner==2)f.data.layers[0]=decode_cel(vector_paint_fixture(depth)).layers[0];
    if(owner){auto a=decode_vector_paint_archive(f.data.layers[0]);a.outer_suffix.resize(2u*1024*1024,0x69);f.data.layers[0].specific=encode_vector_paint_archive(a);}else{auto a=decode_vector_line_archive(f.data.layers[0]);a.layer_suffix.resize(2u*1024*1024,0x69);f.data.layers[0].specific=encode_vector_line_archive(a);}
    auto& body=f.data.layers[0].specific;Reader outer(body);auto core=owner?outer.section():outer;(void)core.section();if(owner)(void)core.section();auto base=core.section();
    auto vertices=base;auto pool=vertices.section();const auto framed=pool.take(pool.remaining());f.vertex_offset=std::size_t(framed.data()-body.data());Reader records(framed);(void)records.i32();const auto first=records.section();f.vertex_record_bytes=8+first.remaining();(void)records.i32();const auto second=records.section();check(f.vertex_record_bytes==8+second.remaining(),"native first two Vertex records have equal framed lengths for allocation-free physical order swap");
    if(owner==2){auto faces=core.section();(void)faces.section();(void)faces.section();auto pool=faces.section();(void)pool.i32();auto face=pool.section();(void)face.i32();(void)face.u32();f.color_offset=std::size_t(face.take(8).data()-body.data());}
    else{for(int i=0;i<5;++i)(void)base.section();auto pool=base.section();(void)pool.i32();auto line=pool.section();const int n=line.i32();(void)line.take(std::size_t(n)*8);(void)line.u32();f.color_offset=std::size_t(line.take(8).data()-body.data());}
    Document seed(f.data);seed.set_region_selection(f.selection);seed.transact("real first-copy Redo",[](DocumentData& v){v.trailing.push_back(0xe7);},HistorySelection::PreserveCurrent);const auto old_redo=modal_detail::frozen(seed.data,{});seed.undo();Document d(seed);
    auto wanted=modal_detail::frozen(d.data,{});if(owner){auto a=decode_vector_paint_archive(wanted.layers[0]);if(swap)std::swap(a.base.vertices[0],a.base.vertices[1]);else if(owner==2)a.faces[0].value.color=0xffff0123456789abull;else a.base.lines[0].value.color=0xffff0123456789abull;wanted.layers[0].specific=encode_vector_paint_archive(a);}else{auto a=decode_vector_line_archive(wanted.layers[0]);if(swap)std::swap(a.vertices[0],a.vertices[1]);else a.lines[0].value.color=0xffff0123456789abull;wanted.layers[0].specific=encode_vector_line_archive(a);}
    const auto epoch=epochs(d);const auto selection=d.region_selection;std::stop_source stop;hook={};hook.fixture=&f;hook.document=&d;hook.change=swap?Change::BodyVertexOrder:owner==2?Change::BodyFaceColor:Change::BodyLineColor;hook.bytes=body.size();hook.occurrence=1;hook.fail=ending==2;hook.stop=ending==1?&stop:nullptr;hook.armed=true;
    const auto r=execute_line_color_tool(d,{0x1234,0x2345,0xabcd,0},whole(),{},nullptr,stop.get_token());hook.armed=false;const auto fired=hook.fired;hook={};
    check(fired,"native color or Vertex record order edit occurs at the first actual owning BODY allocation without container relocation");check(no_output(r)&&(ending==1?r.cancelled:(!r.handled&&!r.error.empty())),"first owning copy cannot absorb an early native color or physical record order update");
    check(modal_detail::data_same(d.data,wanted)&&encode_cel(d.data)==encode_cel(wanted)&&epochs(d)==epoch&&d.region_selection==selection,"early copy rejection preserves exact newer native color, all data/H/nonwire and five epochs");
    check(!d.can_undo()&&d.can_redo(),"early copy rejection retains real old Redo");d.redo();check(modal_detail::data_same(d.data,old_redo)&&encode_cel(d.data)==encode_cel(old_redo),"actual previous Redo executes after early native BODY rejection");
}}
inline int run(){currency_cases();runtime_and_output_cases();distinct_backing_cases();storage_history_cases();joint_budget_cases();first_body_cases();return checks;}
}
void* operator new(std::size_t n){lcol_currency_test::allocation(n);if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}
