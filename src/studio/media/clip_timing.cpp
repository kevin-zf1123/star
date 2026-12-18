#include "clip_timing.hpp"
#include "retas/score.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <zlib.h>

namespace retas::studio::media {
namespace {
using Span=std::span<const std::uint8_t>;
void require(bool ok) {if(!ok)throw std::runtime_error("reference.clip_timing");}
Bytes inflate_mixer(Span source) {
    Reader r(source,Endian::Little);
    auto len=r.u32();
    require(r.remaining()==len && len>0);
    z_stream stream{};
    stream.next_in=const_cast<Bytef*>(r.take(len).data());stream.avail_in=len;
    require(inflateInit(&stream)==Z_OK);
    struct End {z_stream* s;~End(){inflateEnd(s);}} end{&stream};
    std::array<std::uint8_t,32768> block;
    Bytes data;
    for(;;) {
        stream.next_out=block.data();stream.avail_out=block.size();
        int status=inflate(&stream,Z_NO_FLUSH);
        require(status==Z_OK || status==Z_STREAM_END);
        auto written=block.size()-stream.avail_out;
        // Object offsets and string indices in this stream are uint32.
        require(written<=UINT32_MAX-data.size());
        data.insert(data.end(),block.begin(),block.begin()+written);
        if (status==Z_STREAM_END)break;
        require(written || stream.avail_in);
    }
    require(!stream.avail_in);
    return data;
}
struct Clip {
    std::optional<double> start,end,rate,offset,scale,hz;
    std::optional<std::string_view> initial;
    std::vector<double> frames;
    std::vector<std::string_view> names;
    bool timestamps{},tags{};
};
using Text=std::string_view;
Text str(Span bytes) {return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};}
std::vector<Clip> parse(Span bytes) {
    Reader input(bytes,Endian::Little);
    auto magic=str(input.take(12));
    const bool old=magic=="cmt 0100binc";
    require(old || magic=="cmt 0110binc");
    const auto sum=input.u32();
    require(sum==crc32(0,bytes.data()+16,uInt(bytes.size()-16)));
    auto count=input.u32();
    require(count<=input.remaining());
    std::vector<Text> dictionary;
    while (count--) {
        std::uint64_t n=0;
        for(int shift=0;;shift+=7) {
            require(shift<35);
            auto byte=input.u8();
            n|=std::uint64_t(byte&127)<<shift;
            if(!(byte&128))break;
        }
        require(n<=input.remaining());
        dictionary.push_back(str(input.take(std::size_t(n))));
    }
    auto ref=[&](Reader& r) {auto k=r.u32();require(k<dictionary.size());return dictionary[k];};
    struct Frame {Text name;std::uint32_t children;std::size_t clip;bool cels;};
    std::vector<Frame> stack{{{},1,SIZE_MAX,false}};
    std::vector<Clip> clips;
    while(!stack.empty()) {
        if(!stack.back().children){stack.pop_back();continue;}
        --stack.back().children;
        const auto parent=stack.back();
        auto current=parent.clip;
        const auto start=input.offset();
        std::size_t properties=0,nested=0;
        if(!old){input.u32();properties=input.u32();nested=input.u32();}
        auto name=ref(input),type=ref(input);
        if(old) {
            auto kind=type;
            const bool array=kind.ends_with("[]");
            if(array)kind.remove_suffix(2);
            const auto stride=(kind=="null"&&!array)?0:kind=="Byte"||kind=="SByte"?1:
                kind=="UInt16"||kind=="Int16"?2:kind=="Single"||kind=="String"||kind=="UInt32"||kind=="Int32"?4:
                kind=="Double"||kind=="Float2"?8:kind=="Float3"?12:kind=="Quat"||kind=="Double2"?16:
                kind=="Double3"?24:kind=="Matrix44"?64:-1;
            require(stride>=0);
            Reader length(bytes.subspan(input.offset()),Endian::Little);
            std::size_t n=array?length.u32():1;
            require(!stride || n<=length.remaining()/stride);
            properties=input.offset()-start+(array?4u:0u)+n*stride;
        }
        require(properties>=input.offset()-start && properties<=bytes.size()-start);
        Reader value(input.take(properties-(input.offset()-start)),Endian::Little);
        auto attributes=input.u32();
        require(attributes<=input.remaining()/8);
        bool cel=false,param=false;
        std::optional<Text> initial;
        for(std::uint32_t i=0;i<attributes;++i) {
            auto k=ref(input),v=ref(input);
            if(k=="Type")cel=v=="ImageCelName";
            if(k=="Name")param=v=="ImageCelName";
            if(k=="Tag")initial=v;
        }
        if(!old) {
            require(nested>=input.offset()-start && nested<=bytes.size()-start);
            input.take(nested-(input.offset()-start));
        }
        if(name=="ActionNodeClip") {
            current=clips.size();clips.emplace_back();
        }
        if(current!=SIZE_MAX) {
            auto& c=clips.at(current);
            auto read=[&](std::optional<double>& to){
                require(type=="Double" && !to);
                const auto v=value.f64();require(std::isfinite(v));to=v;
            };
            if(parent.name=="TimeClip") {
                if(name=="Start")read(c.start);
                if(name=="End")read(c.end);
                if(name=="Rate")read(c.rate);
            } else if(parent.name=="MotionClip") {
                if(name=="Start")read(c.offset);
                if(name=="Rate")read(c.scale);
            } else if(parent.name=="TimeInfo" && name=="Rate")read(c.hz);
            else if(parent.name=="AnimInfo" && name=="Param" && param)c.initial=initial;
            else if(parent.name=="FCurve" && parent.cels) {
                if(name=="Frame") {
                    require(type=="Double[]" && !c.timestamps);c.timestamps=true;
                    auto total=value.u32();require(total<=value.remaining()/8);
                    while(total--) {
                        const auto v=value.f64();require(std::isfinite(v) && (c.frames.empty() || v>=c.frames.back()));
                        c.frames.push_back(v);
                    }
                } else if (name=="Tag") {
                    require(type=="String[]" && !c.tags);c.tags=true;
                    auto total=value.u32();require(total<=value.remaining()/4);
                    while(total--)c.names.push_back(ref(value));
                }
            }
        }
        auto children=input.u32();
        require(children<=input.remaining()/(old?16:28));
        if(children)stack.push_back({name,children,current,name=="FCurve" && cel});
    }
    require(!input.remaining());
    for (auto& c:clips)
        require(c.start && c.end && c.rate && c.offset && c.scale && *c.rate>0 && *c.scale>0 &&
                (!c.hz || *c.hz>0) && *c.end>=*c.start && c.timestamps==c.tags && c.frames.size()==c.names.size());
    return clips;
}
} // namespace

std::vector<std::string> cel_sequence(Span mixer,double fps,int first,int count) {
    require(std::isfinite(fps) && fps>0 && count>0 && count<=score_max_frames);
    auto stream=inflate_mixer(mixer);
    auto clips=parse(stream);
    std::ranges::sort(clips,{},[](const auto& c){return *c.start / *c.rate;});
    for(std::size_t n=1;n<clips.size();++n)
        require(*clips[n-1].end / *clips[n-1].rate<=*clips[n].start / *clips[n].rate);
    std::vector<std::string> result(count);
    std::size_t next=0;
    for(int i=0;i<count;++i) {
        const double f=double(first)+i;
        while(next<clips.size() && f * *clips[next].rate/fps>=*clips[next].end)++next;
        if (next==clips.size())break;
        auto& c=clips[next];
        double tick=f * *c.rate/fps;
        if(tick<*c.start)continue;
        auto point=(*c.offset / *c.scale + (tick-*c.start) / *c.rate)*c.hz.value_or(*c.scale);
        auto key=std::upper_bound(c.frames.begin(),c.frames.end(),point);
        if(key!=c.frames.begin())result[i]=c.names[std::size_t(key-c.frames.begin()-1)];
        else if(c.frames.empty() && c.initial)result[i]=*c.initial;
    }
    return result;
}
} // namespace retas::studio
