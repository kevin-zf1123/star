#include "clip_vectors.hpp"
#include "clip_timing.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/studio/render.hpp"

namespace retas::studio::media::clip_detail {
namespace {
struct Source {
    Chunks chunks;
    Db db;
    ReaderState state;
    explicit Source(const fs::path& path):chunks(path),db(database(chunks)),state(chunks,db.get()){state.load();}
};
std::string uuid(const Bytes& bytes) {
    constexpr char hex[]="0123456789abcdef";
    std::string value;
    for(auto c:bytes){value+=hex[c>>4];value+=hex[c&15];}
    return value;
}
struct Lane {
    Id owner{};
    std::vector<std::string> frames;
};
struct Sheet {
    std::vector<Lane> columns;
    int start{},count{},now{},fps{};
    std::string name;
};
Sheet timing(ReaderState& source) {
    Sheet result;
    if (std::ranges::none_of(source.nodes,[](const auto& node){return node.second.animation;}))return result;
    Query time(source.db,"SELECT * FROM TimeLine ORDER BY MainId");
    if(!time.step())return result;
    const auto fps=time.real("FrameRate");
    const auto start=time.real("StartFrame"),end=time.real("EndFrame");
    const auto current=time.real("CurrentFrame",start);
    supports(fps>0 && fps<=UINT16_MAX && std::round(fps)==fps);
    supports(start>=INT_MIN && end<=INT_MAX && end>start && end-start<=score_max_frames &&
             std::round(start)==start && std::round(end)==end);
    result.fps=int(fps);result.start=int(start);result.count=int(end-start);
    result.now=int(std::clamp(current-start,0.,double(result.count-1)));
    result.name=time.text("TimeLineName");
    std::map<std::string,Id> owners;
    for(const auto& [id,layer]:source.nodes)if(layer.animation) {
        auto value=ascii_lower(layer.uuid);
        std::erase(value,'-');
        if(!value.empty())supports(owners.emplace(value,id).second);
    }
    std::set<Id> visited;
    for(Id i=time.integer("FirstTrack");i;) {
        check(visited.insert(i).second);
        Query q(source.db,"SELECT * FROM Track WHERE MainId=?");
        q.bind(1,i);check(q.step());
        i=q.integer("TrackNextIndex");
        if(q.integer("TrackKind")!=2000)continue;
        auto it=owners.find(uuid(q.data("LayerUuidWithTrack")));
        if(it==owners.end())continue;
        auto mixer=source.chunks.items.find(q.text("TrackActionMixer2"));
        supports(mixer!=source.chunks.items.end());
        auto keys=cel_sequence(source.chunks.read(mixer->second),result.fps,result.start,result.count);
        result.columns.push_back({it->second,std::move(keys)});
        supports(result.columns.size()<=score_max_layers);
    }
    return result;
}

std::vector<Id> children(const ReaderState& source,Id id) {
    std::vector<Id> out;
    for(auto child=source.nodes.at(id).first;child;child=source.nodes.at(child).next)
        out.push_back(child);
    return out;
}
std::optional<Id> current_cel(const ReaderState& source,const Sheet& sheet,Id owner){
    auto it=std::ranges::find(sheet.columns,owner,&Lane::owner);
    if(it!=sheet.columns.end()) {
        auto& tag=it->frames.at(sheet.now);
        for(auto child:children(source,owner))if(source.nodes.at(child).name==tag)return child;
        return {};
    }
    for(auto child:children(source,owner))if(source.active_path.contains(child))return child;
    return {};
}

struct Renderer {
    ReaderState& file;
    VectorBank bank;
    NativePreferenceEncoding code;
    explicit Renderer(ReaderState& file,NativePreferenceEncoding enc):file(file),bank(file),code(enc){}
    Bytes encoded(std::string_view title) {
        try {return encode_native_preference_text(title,code);}
        catch(const std::runtime_error&) { return {}; }
        catch(const std::invalid_argument&) {return {};}
    }
    std::vector<std::pair<Id,bool>> contents(Id id,bool select_visible) const {
        std::vector<std::pair<Id,bool>> todo{{id,true}},out;
        std::set<Id> seen;
        while(!todo.empty()){
            auto [node,enabled]=todo.back();todo.pop_back();
            check(seen.insert(node).second);
            const auto& l=file.nodes.at(node);
            auto visible=enabled && ((node==id && select_visible) || l.visible);
            if(l.first) {
                supports(!l.animation);
                auto at=todo.size();
                for(auto n:children(file,node))todo.push_back({n,visible});
                std::reverse(todo.begin()+at,todo.end());
            } else if(l.type==1 || l.vector || l.embedded || l.type==1584)out.push_back({node,visible});
        }
        return out;
    }
    retas::Layer pixels(Id id,const BaseInfo& page,bool visible) {
        auto& l=file.nodes.at(id);
        LayerCreateOptions opt;
        opt.name=encoded(l.name);
        auto layer=make_layer(page,opt);
        layer.common.flags[1]=visible;layer.common.flags[2]=0;
        auto& dst=layer.planes[0];
        dst.common.name=opt.name;
        dst.pixels_changed=true;
        auto& target=*dst.raster;
        if(l.type==1584) {
            auto c=Pixel::rgba8(l.color[0],l.color[1],l.color[2],(l.opacity*255+128)/256);
            for(int y=0;y<target.height;++y)
                for(int x=0;x<target.width;++x)target.set_pixel(x,y,c);
            return layer;
        }
        if(!l.raster && !l.embedded)return layer;
        file.output=std::make_shared<spiderui::Image>(file.w,file.h);
        if(l.embedded)file.stored(l,l.opacity);
        else {
            try {file.tiles(file.raster(l.raster),l.x,l.y,l.opacity);}
            catch(const Unsupported&) {
                Query q(file.db,"SELECT o.BlockData FROM Mipmap m JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                    "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE m.MainId=?");
                q.bind(1,l.raster);
                supports(q.step() && !file.chunks.items.contains(q.text("BlockData")));
            }
        }
        for (int y=0;y<target.height;++y) {
            const auto* src=file.output->rgba.data()+std::size_t(y)*file.w*4;
            for(int x=0;x<target.width;++x,src+=4)
                if(src[3])target.set_pixel(x,y,Pixel::rgba8(src[0],src[1],src[2],src[3]));
        }
        file.output.reset();
        return layer;
    }
    DocumentData film(Id owner,bool preview=false) {
        supports(file.dpi>0);
        auto data=make_document(int(file.w),int(file.h),32,file.dpi);
        data.layers.clear();data.current_layer=0;
        for(auto [id,visible]:contents(owner,preview)) {
            auto& node=file.nodes.at(id);
            supports(node.mode==0 && !node.clipped && !node.mask);
            if(!node.vector) {
                data.layers.push_back(pixels(id,data.base,visible));
                if(visible)data.current_layer=int(data.layers.size()-1);
                continue;
            }
            data.dga=true;
            const bool main=node.color==std::array<std::uint8_t,3>{};
            const auto color=0xffff000000000000ull|(std::uint64_t(node.color[0])*257)|
                         ((std::uint64_t(node.color[1])*257)<<16)|((std::uint64_t(node.color[2])*257)<<32);
            if(data.layers.empty() || data.layers.back().family!=0x22100000 ||
               (!data.layers.back().planes.empty() && data.layers.back().planes.back().family==0x21210001)) {
                auto lines=make_stylos_vector_drawing_layer(data.base,default_application_preferences());
                lines.planes.clear();
                lines.common.name=encoded(node.name);
                lines.common.flags[2]=0;
                data.layers.push_back(std::move(lines));
            }
            data.current_layer=int(data.layers.size()-1);
            auto& target=data.layers.back();
            if(main)target.common.name=encoded(node.name);
            auto child=make_plane(target,main?0x21210001:0x21220001,encoded(node.name),color);
            child.common.flags[1]=visible;child.common.flags[2]=1;child.common.flags[4]=1;
            child.common.opacity=int((node.opacity*100+128)/256);
            for(auto& q:target.planes)q.common.flags[2]=0;
            target.current_plane=int(target.planes.size());
            target.planes.push_back(std::move(child));
            bank.draw(data,id);
        }
        if(data.layers.empty()) {
            data.dga=true;
            data.layers.push_back(make_stylos_vector_drawing_layer(data.base,default_application_preferences()));
        }
        for(std::size_t i=0;i<data.layers.size();++i)
            data.layers[i].common.flags[2]=int(i)==data.current_layer;
        return data;
    }
};

spiderui::Picture rgba(const DocumentData& data) {
    auto w=data.base.width(),h=data.base.height();
    PreviewOptions opts;opts.drawing_vector_antialias=true;
    auto p=PreviewScene(data,nullptr,nullptr,opts).render_layers({0,0,w,h});
    auto image=std::make_shared<spiderui::Image>(w,h);
    image->color_space=1;
    display_rgba(p.pixels(),image->rgba,{});
    return image;
}
} // namespace
spiderui::Picture animation_preview(ReaderState& source) {
    auto sheet=timing(source);
    if(sheet.columns.empty())return {};
    Renderer render(source,{65001});
    auto out=std::make_shared<spiderui::Image>(source.w,source.h);
    out->color_space=1;
    bool exists=false;
    for(auto& track:sheet.columns) {
        if(!source.nodes.at(track.owner).visible)continue;
        auto cel=current_cel(source,sheet,track.owner);
        if(!cel)continue;
        auto image=rgba(render.film(*cel));
        for(std::size_t i=0;i<out->rgba.size();i+=4)
            if(auto alpha=image->rgba[i+3])over(out->rgba.data()+i,image->rgba.data()+i,alpha);
        exists=true;
    }
    return exists?out:spiderui::Picture{};
}
} // namespace retas::studio::media::clip_detail

namespace retas::studio::media {
std::optional<ImportedAnimation> read_clip_animation(const fs::path& input,NativePreferenceEncoding code) {
    using namespace clip_detail;
    try {
        Source file(input);
        auto& state=file.state;
        auto sheet=timing(state);
        if(sheet.columns.empty())return {};
        ImportedAnimation out;
        out.name=sheet.name.empty()?utf8(input.stem()):sheet.name;
        out.source=fs::absolute(input);out.fps=sheet.fps;out.current=sheet.now;
        if(!state.profile.empty()) {
            try {
                if(inspect_icc(state.profile)==ProfileSpace::RGB)
                    out.color.working.assign(state.profile.begin(),state.profile.end());
            } catch(const std::invalid_argument&) {}
        }
        Renderer render(state,code);
        for(auto& track:sheet.columns) {
            auto& folder=state.nodes.at(track.owner);
            ImportedTrack lane;
            lane.name=folder.name;
            lane.visible=folder.visible;
            if(state.active_path.contains(track.owner))out.track=int(out.tracks.size());
            lane.sequence=std::move(track.frames);
            for(auto id:children(state,track.owner)) {
                const auto& layer=state.nodes.at(id);
                if(layer.name.empty() || layer.type==8720 || layer.type==10016 || layer.type==800)continue;
                lane.films.push_back({layer.name,render.film(id)});
            }
            out.tracks.push_back(std::move(lane));
        }
        return out;
    } catch(const Unsupported&) {
        return {};
    }
}
LayerCatalog clip_catalog(const fs::path& input) {
    using namespace clip_detail;
    try {
        Source src(input);
        auto& file=src.state;
        LayerCatalog out;
        try {
            auto sheet=timing(file);
            out.title=sheet.name;out.fps=sheet.fps;out.frames=sheet.count;out.tracks=unsigned(sheet.columns.size());
            for(const auto& track:sheet.columns) {
                const auto& owner=file.nodes.at(track.owner);
                ImageTrack lane{track.owner,owner.name,owner.visible};
                std::map<std::string,Id> named;
                for(auto id:children(file,track.owner)) {
                    const auto& node=file.nodes.at(id);
                    if(node.name.empty() || node.type==8720 || node.type==10016 || node.type==800)continue;
                    auto [slot,unique]=named.emplace(node.name,id);
                    if(!unique)slot->second=0; // an ambiguous name is not a license to choose the first layer
                }
                for(unsigned i=0;i<track.frames.size();++i) {
                    const auto& name=track.frames[i];
                    if(i && track.frames[i-1]==name)continue;
                    auto match=named.find(name);
                    lane.holds.push_back({i,match==named.end()?0:match->second,name});
                }
                out.timeline.push_back(std::move(lane));
            }
        } catch(const Unsupported&) {}
        std::vector<std::pair<Id,unsigned>> todo{{file.root,0}};
        std::set<Id> seen;
        while(!todo.empty()) {
            auto [id,level]=todo.back();todo.pop_back();
            check(seen.insert(id).second);
            auto& node=file.nodes.at(id);
            if(id!=file.root && !node.name.empty() && node.type!=8720 && node.type!=10016 && node.type!=800)
                out.items.push_back({id,node.name,level-1,node.visible,node.folder||bool(node.first),node.animation});
            for(auto child:children(file,id))todo.emplace_back(child,level+1);
        }
        return out;
    } catch (const Unsupported&) {return {};}
}
spiderui::Picture clip_layer(const fs::path& path,std::int64_t id) {
    using namespace clip_detail;
    try {
        Source source(path);
        auto& state=source.state;
        supports(state.nodes.contains(id));
        if(state.nodes.at(id).animation) {
            auto sheet=timing(state);
            if(auto visible=current_cel(state,sheet,id))id=*visible;
            else return std::make_shared<spiderui::Image>(state.w,state.h);
        }
        Renderer render(state,{65001});
        return rgba(render.film(id,true));
    } catch(const Unsupported&) {throw std::runtime_error("reference.unsupported");}
}
} // namespace retas::studio::media
