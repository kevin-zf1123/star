#pragma once
#include <algorithm>
#include "vector_ordinary_vert_clear_fixture.hpp"
// Independent full positional native Trim literals. Only Writer/codec and
// Document metadata construction; no production edit/materializer/cache calls.
namespace vert_trim_oracle {
using namespace retas;
using namespace ordinary_vert_clear_oracle;
inline DocumentData fixture(int depth,unsigned root,unsigned alias,int forward,bool after,bool peer_visible=true,bool marked=true,bool same_plane=false){
    Pools p;
    const bool kept=after&&peer_visible;
    if(!after){
        for(int id:{0,1}){Writer v;v.i32(id?512:0);v.i32(128);refs(v,{0});v.u8(0xa1+id);record(p,0,id,v);}
        for(int id:{0,1}){Writer n;n.u32(id?0x40000000:0x3f800000);n.u32(id?0x3f800000:0);n.u8(0xe1+id);record(p,1,id,n);}
        Writer s;for(int v:{0,1,256,128,0})s.i32(v);refs(s,{0,1});s.u8(0xb1);record(p,2,0,s);
        Writer m;refs(m,{0});m.u32(1|(marked?0x10000:0));m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{0,128,513,129,-2,126,515,131,-1,-1})m.i32(v);m.u8(0xb2);record(p,3,0,m);
        Writer l;refs(l,{0});l.i32(forward);l.u32(0x3f800000);l.u64(0);for(int v:{-2,126,515,131})l.i32(v);l.u8(0xb3);record(p,5,0,l);
    }
    // Unmarked peers remain complete and byte-identical, even when hidden.
    for(int id:{2,3,4,5}){Writer v;v.i32(id<4?128:384);v.i32((id&1)?192:64);refs(v,{id<4?1:2});v.u8(0xd0+id);record(p,0,id,v);}
    for(int id:{1,2}){
        const int x=id==1?128:384;Writer sc;for(int v:{id*2,id*2+1,x,128,id})sc.i32(v);refs(sc,{});sc.u8(0xd8+id);record(p,2,id,sc);
        Writer m;refs(m,{id});m.u32(3);m.i32(id);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{x,64,x+1,193,x-1,63,x+2,194,-1,-1})m.i32(v);m.u8(0xe0+id);record(p,3,id,m);
        Writer l;refs(l,{id});l.i32(1);l.u32(0x3f800000);l.u64(0);for(int v:{x-1,63,x+2,194})l.i32(v);l.u8(0xe8+id);record(p,5,id,l);
    }
    if(kept){
        const std::array<int,4> xs=forward?std::array<int,4>{0,128,384,512}:std::array<int,4>{512,384,128,0};
        for(int id:{8,9,10,11}){Writer v;v.i32(xs[id-8]);v.i32(128);refs(v,{id<10?4:6});record(p,0,id,v);}
        for(auto r:std::array<std::array<unsigned,3>,4>{{{4,0,forward?0x3f800000u:0x40000000u},{5,0x3f800000,forward?0x3fa00000u:0x3fe00000u},{8,0,forward?0x3fe00000u:0x3fa00000u},{9,0x3f800000,forward?0x40000000u:0x3f800000u}}}){Writer n;n.u32(r[2]);n.u32(r[1]);record(p,1,int(r[0]),n);}
        for(int id:{4,6}){Writer s;for(int v:{id==4?8:10,id==4?9:11,id==4?(forward?64:448):(forward?448:64),128,id})s.i32(v);if(id==4)refs(s,{4,5});else refs(s,{8,9});record(p,2,id,s);}
        for(int id:{4,6}){Writer m;refs(m,{id});m.u32((id==4?0x21:0x11)|(marked?0x10000:0));m.i32(id==4?3:4);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}const bool left=(id==4)==bool(forward);for(int v:left?std::array<int,8>{0,128,129,129,-1,126,130,130}:std::array<int,8>{384,128,513,129,382,126,515,131})m.i32(v);m.i32(id==4?-1:5);m.i32(id==4?4:-1);record(p,3,id,m);}
        for(int id:{4,5}){Writer c;const bool first=id==4;const unsigned x=first?(forward?128:384):(forward?384:128);const unsigned scalar=first?0x3f800000:0;const bool down=first==bool(forward);for(unsigned v:std::array<unsigned,14>{1,1,scalar,scalar,x,down?126u:129u,0,0,x,128,0,0,x,down?129u:126u})c.u32(v);record(p,4,id,c);}
        for(int id:{3,4}){Writer l;refs(l,{id==3?4:6});l.i32(1);l.u32(0x3f800000);l.u64(0);const bool left=(id==3)==bool(forward);for(int v:left?std::array<int,4>{-1,126,130,130}:std::array<int,4>{382,126,515,131})l.i32(v);record(p,5,id,l);}
    }
    for(auto& pool:p)std::ranges::sort(pool,{},[](const auto& r){return r.first;});
    const std::array<int,6> h=kept?std::array<int,6>{11,9,6,6,5,4}:std::array<int,6>{5,1,2,2,-1,2};
    auto d=document(depth,root,alias,archive(p,h),same_plane?(!after?plane({0,1,2,3,4,5},{0,1,2},{0,1,2}):kept?plane({2,3,4,5,8,9,10,11},{1,2,4,6},{1,2,3,4}):plane({2,3,4,5},{1,2},{1,2}))
        :(!after?plane({0,1},{0},{0}):kept?plane({8,9,10,11},{4,6},{3,4}):plane({},{},{})));
    if(!same_plane){auto peer=d.layers[0].planes[0];peer.common.runtime_identity=next_element_identity();peer.common.flags[1]=peer_visible;peer.common.flags[2]=0;peer.common.flags[3]=0;peer.common.name={0x81,0x41};peer.specific=plane({2,3,4,5},{1,2},{1,2});peer.suffix={0xfa};d.layers[0].planes.push_back(peer);}
    if(after)for(unsigned i=0;i<6;++i)if(kept||i!=4)d.layers[0].runtime_vector_high_water[i]=h[i];
    return d;
}
}
namespace vert_trim_oracle {
inline DocumentData marked_scope_miss(int depth,unsigned root,unsigned alias,int forward,bool after){
    if(!after)return fixture(depth,root,alias,forward,false,true,true,false);
    // Start from handwire peers only. This constructor's after-hidden case
    //removed source records independently; the peer occurrence bytes persist.
    auto d=fixture(depth,root,alias,forward,true,false,true,false);
    auto a=decode_vector_line_archive(d.layers[0]);
    // These fresh fields are hand-authoring, not a graph edit/copy/cache run.
    a.vertices.push_back({6,{forward?0:512,128,{3}},{}});
    a.vertices.push_back({7,{forward?512:0,128,{3}},{}});
    a.scales={{2,{forward?0x3f800000u:0x40000000u,0},{}},{3,{forward?0x40000000u:0x3f800000u,0x3f800000},{}}};
    a.subcurves.push_back({3,{6,7,256,128,3,{2,3}},{}});
    VectorModelCurve mc;mc.subcurves={3};mc.flags=0x10001;mc.line=3;mc.targets={-1,-1};mc.crosspoints={-1,-1};mc.scalars={0,128,513,129,-2,126,515,131};a.models.push_back({3,mc,{}});
    VectorLine lc;lc.members={{3,1}};lc.half_width_bits=0x3f800000;lc.color=0;lc.archived_bounds={-2,126,515,131};a.lines.push_back({3,lc,{}});
    a.high_water={7,3,3,3,-1,3};d.layers[0].specific=encode_vector_line_archive(a);
    d.layers[0].planes[0].specific=plane({6,7},{3},{3});d.layers[0].planes[1].common.flags[1]=1;
    for(unsigned i=0;i<6;++i)if(i!=4)d.layers[0].runtime_vector_high_water[i]=a.high_water[i];
    return d;
}
}
namespace vert_trim_oracle {
inline DocumentData marked_inactive_scope(int depth,unsigned root,unsigned alias,int forward,bool after){
    if(!after)return fixture(depth,root,alias,forward,false,true,true,false);
    // Inactive 5C6DC0 returns true: both code2 peers are ignored, source retires.
    // This independent literal keeps peers visible, while source stays absent.
    auto d=fixture(depth,root,alias,forward,true,false,true,false);
    d.layers[0].planes[1].common.flags[1]=1;
    return d;
}
}
namespace vert_trim_oracle {
inline DocumentData ordinary_boundary_tie(int depth,unsigned root,unsigned alias,bool after){
    if(!after)return fixture(depth,root,alias,1,false,true,true,false);
    // Independent one-split cursor math: .25 ordinary owns the peer key;
    // only .75 exits. Original MC0 frees before copied rightMC reuses slot0.
    auto d=marked_inactive_scope(depth,root,alias,1,true);auto a=decode_vector_line_archive(d.layers[0]);
    a.vertices.push_back({7,{384,128,{0}},{}});a.vertices.push_back({8,{512,128,{0}},{}});
    a.scales={{0,{0x3fe00000,0},{}},{1,{0x40000000,0x3f800000},{}}};
    a.subcurves.insert(a.subcurves.begin(),{0,{7,8,448,128,0,{0,1}},{}});
    VectorModelCurve mc;mc.subcurves={0};mc.flags=0x10011;mc.line=3;mc.targets={-1,-1};mc.crosspoints={2,-1};mc.scalars={384,128,513,129,382,126,515,131};a.models.insert(a.models.begin(),{0,mc,{}});
    VectorCrosspoint cp;cp.words={1,1,0,0,384,129,0,0,384,128,0,0,384,126};a.crosspoints={{2,cp,{}}};
    VectorLine lc;lc.members={{0,1}};lc.half_width_bits=0x3f800000;lc.color=0;lc.archived_bounds={382,126,515,131};a.lines.push_back({3,lc,{}});
    a.high_water={8,5,4,4,2,3};d.layers[0].specific=encode_vector_line_archive(a);d.layers[0].planes[0].specific=plane({7,8},{0},{3});
    for(unsigned i=0;i<6;++i)d.layers[0].runtime_vector_high_water[i]=a.high_water[i];return d;
}
}
namespace vert_trim_oracle {
inline DocumentData multi_member_miss(int depth,unsigned root,unsigned alias,bool reverse_last,bool after){
    Pools p;
    for(int id:after?std::vector<int>{3,4,5}:std::vector<int>{0,1,2}){
        Writer v;const int pos=after?id-3:id;v.i32(pos*256);v.i32(128);
        if(pos==0)refs(v,{after?2:0});else if(pos==1)refs(v,{after?2:0,after?3:1});else refs(v,{after?3:1});
        if(!after)v.u8(0xb0+id);record(p,0,id,v);
    }
    for(int id:after?std::vector<int>{2,3}:std::vector<int>{0,1}){
        const bool last=(id&1);const int base=after?3:0;const bool rev=last&&reverse_last&&!after;
        Writer sc;for(int n:{base+int(last)+(rev?1:0),base+int(last)+(rev?0:1),last?384:128,128,id})sc.i32(n);refs(sc,{});if(!after)sc.u8(0xc0+id);record(p,2,id,sc);
        Writer mc;refs(mc,{id});mc.u32(last?0x10003:3);mc.i32(after?1:0);for(int i=0;i<2;++i){mc.i32(0);mc.i32(-1);}
        for(int n:{last?256:0,128,last?513:257,129,last?255:-1,127,last?514:258,130,-1,-1})mc.i32(n);
        if(!after)mc.u8(0xd0+id);record(p,3,id,mc);
    }
    Writer lc;lc.i32(2);lc.i32(after?2:0);lc.i32(1);lc.i32(after?3:1);lc.i32(after||!reverse_last?1:0);lc.u32(0x3f800000);lc.u64(0);
    for(int n:after?std::array<int,4>{-1,127,514,130}:std::array<int,4>{-2,126,515,131})lc.i32(n);if(!after)lc.u8(0xe0);record(p,5,after?1:0,lc);
    const std::array<int,6> h=after?std::array<int,6>{5,-1,3,3,-1,1}:std::array<int,6>{2,-1,1,1,-1,0};
    auto d=document(depth,root,alias,archive(p,h),after?plane({3,4,5},{2,3},{1}):plane({0,1,2},{0,1},{0}));
    if(after)for(unsigned i:{0u,2u,3u,5u})d.layers[0].runtime_vector_high_water[i]=h[i];return d;
}
}
