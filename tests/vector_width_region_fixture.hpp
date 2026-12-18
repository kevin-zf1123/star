#pragma once
#include "vector_document_geometry_fixture.hpp"
#include <array>
#include <vector>
#include <algorithm>

// Fixed RN53/RN24 reference literals derived independently from native585DE0.
// Existing endpoint parameter words and suffixes deliberately remain raw.
namespace retas_test::width_region {
using namespace retas;
struct Node {int id; unsigned t,w; int suffix;};
struct Case {const char* name;int length,type,amount;unsigned base,width;int H;std::array<int,4> roi;std::array<int,4> stroke;std::vector<Node> before,after;};
const std::vector<Case> cases{
{"n_255",255,0,1,0x41800000u,0x41800000u,199,{1,8,14,1},{-16,112,272,145},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}}},
{"n_256",256,0,1,0x41800000u,0x41800000u,199,{1,8,15,1},{-16,112,273,145},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}}},
{"n_511",511,0,1,0x41800000u,0x41800000u,199,{1,8,30,1},{-16,112,528,145},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}}},
{"n_512",512,0,1,0x41800000u,0x41800000u,63,{1,8,31,1},{-24,104,537,153},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{1,0x3f000000u,0x3fc00000u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"n_768",768,0,1,0x41800000u,0x41800000u,63,{1,8,47,1},{-24,104,793,153},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{1,0x3eaaaaabu,0x3fc00000u,-1},{2,0x3f2aaaabu,0x3fc00000u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"n_1024",1024,0,1,0x41800000u,0x41800000u,63,{1,8,63,1},{-24,104,1049,153},{{0,0x7fc12345u,0x3f800000u,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3f800000u,225},{1,0x3e800000u,0x3fc00000u,-1},{2,0x3f000000u,0x3fc00000u,-1},{3,0x3f400000u,0x3fc00000u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"five_add",768,0,1,0x41800000u,0x41800000u,63,{16,8,16,1},{-16,112,785,145},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x3f666666u,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"five_sub",768,1,1,0x41800000u,0x41800000u,63,{16,8,16,1},{-16,112,785,145},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x00000000u,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"five_mult",768,2,1,0x41800000u,0x41800000u,63,{16,8,16,1},{-16,112,785,145},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x3f000000u,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"five_div",768,3,1,0x41800000u,0x41800000u,63,{16,8,16,1},{-16,112,785,145},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x3e4ccccdu,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"five_const",768,4,3,0x41800000u,0x41800000u,63,{16,8,16,1},{-24,104,793,153},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x3fc00000u,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
{"old_gap_walk",1024,0,1,0x41800000u,0x41800000u,127,{16,8,32,1},{-64,64,1089,193},{{0,0x7fc12345u,0x3f800000u,225},{2,0x3ec00000u,0x40000000u,226},{63,0x3f400000u,0x40400000u,227},{127,0xffc54321u,0x40800000u,228}},{{0,0x7fc12345u,0x3f800000u,225},{1,0x3e800000u,0x400aaaaau,-1},{2,0x3ec00000u,0x40200000u,226},{3,0x3f200000u,0x404aaaabu,-1},{63,0x3f400000u,0x40400000u,227},{127,0xffc54321u,0x40800000u,228}}},
{"duplicate_original_right",1536,0,1,0x41800000u,0x41800000u,127,{56,8,17,1},{-64,64,1601,193},{{0,0x7fc12345u,0x3f800000u,225},{2,0x3f155555u,0x40000000u,226},{63,0x3f400000u,0x40400000u,227},{127,0xffc54321u,0x40800000u,228}},{{0,0x7fc12345u,0x3f800000u,225},{1,0x3e2aaaabu,0x3fa49249u,-1},{3,0x3eaaaaabu,0x3fc92492u,-1},{4,0x3f000000u,0x3fedb6dbu,-1},{2,0x3f155555u,0x40000000u,226},{5,0x3f400000u,0x40600000u,-1},{63,0x3f400000u,0x40600000u,227},{6,0x3f6aaaabu,0x406aaaabu,-1},{127,0xffc54321u,0x40800000u,228}}},
{"partial_q24",512,0,1,0x40400000u,0x40400000u,63,{16,8,1,1},{-14,114,527,143},{{0,0x7fc12345u,0x40000000u,225},{63,0xffc54321u,0x40000000u,226}},{{0,0x7fc12345u,0x40000000u,225},{1,0x3f000000u,0x40955556u,-1},{63,0xffc54321u,0x40000000u,226}}},
{"untouched_over5_no_normal",512,0,0,0x40000000u,0x40000000u,199,{16,8,1,1},{-24,104,537,153},{{0,0x7fc12345u,0x41400000u,225},{2,0x3f000000u,0x3f800000u,226},{63,0xffc54321u,0x41400000u,227}},{{0,0x7fc12345u,0x41400000u,225},{2,0x3f000000u,0x40000000u,226},{63,0xffc54321u,0x41400000u,227}}},
{"curve_refine",512,0,1,0x41800000u,0x41800000u,63,{10,0,11,32},{-16,-16,529,545},{{0,0x7fc12345u,0x3dcccccdu,225},{63,0xffc54321u,0x3f800000u,226}},{{0,0x7fc12345u,0x3dcccccdu,225},{1,0x3eaaaaabu,0x3f666666u,-1},{2,0x3f2aaaabu,0x3f333333u,-1},{63,0xffc54321u,0x3f800000u,226}}},
};
Bytes fixture(int depth,const Case& c,bool after){
 VectorWirePools pools;const bool curved=std::string(c.name)=="curve_refine";const int y=curved?0:128;
 for(int i:{0,1}){Writer v;v.i32(i?c.length:0);v.i32(y);vector_refs(v,{0});v.u8(0xa1+i);pools[0].push_back({i,v.data});}
 auto nodes=after?c.after:c.before;auto sorted=nodes;std::ranges::sort(sorted,{},&Node::id);
 for(auto n:sorted){Writer s;s.u32(n.w);s.u32(n.t);if(n.suffix>=0)s.u8(n.suffix);pools[1].push_back({n.id,s.data});}
 Writer sub;for(int i:{0,1,curved?256:0,curved?528:128,0})sub.i32(i);sub.i32(nodes.size());for(auto n:nodes)sub.i32(n.id);sub.u8(0xb1);pools[2].push_back({0,sub.data});
 std::array<int,4> stroke=after?c.stroke:std::array<int,4>{-32,96,c.length+33,161};
 Writer model;vector_refs(model,{0});model.u32(curved?0:1);model.i32(0);for(int i=0;i<2;++i){model.i32(0);model.i32(-1);}for(int i:{0,y,c.length+1,curved?529:129})model.i32(i);for(auto i:stroke)model.i32(i);model.i32(-1);model.i32(-1);model.u8(0xb2);pools[3].push_back({0,model.data});
 Writer line;line.i32(1);line.i32(0);line.i32(1);line.u32(after?c.width:c.base);line.u64(0xffffffff00000000ull);for(auto i:stroke)line.i32(i);line.u8(0xb3);pools[5].push_back({0,line.data});
 Writer h;for(int i:{1,after?c.H:199,0,0,-1,0})h.i32(i);h.u8(0xb4);Writer body;body.raw(vector_pools(pools));body.u8(0xb5);Writer owner;owner.section(h.data);owner.section(body.data);owner.u8(0xb6);Writer plane;vector_refs(plane,{0});plane.u8(0xc3);
 return vector_file(128,48,depth,0x22100000,0x21120001,owner.data,plane.data);
}
}
