#include "retas/studio/motion.hpp"
#include "retas/studio/session.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto ib=ScoreBank::Derived, key=ScoreBank::Primary;
constexpr auto chief=FilmStage::Chief, direction=FilmStage::Direction;
Project cut() {
    CutSpec spec;
    spec.width=120;spec.height=96;spec.frames=20;spec.tracks=2;spec.hold=2;spec.drawings=7;
    auto p=Project::create_cut(spec);
    set_exposure(*p.sheet(),ib,0,14,{Mark::Drawing,"4"},p.encoding());
    set_exposure(*p.sheet(),ib,0,15,{Mark::Blank,{}},p.encoding());
    p.add_drawing(key,0,2,"8",true);
    p.add_drawing(key,0,4,"12",true);
    p.seek(ib,0,7);
    return p;
}
std::shared_ptr<const Bytes> frozen() {
    auto doc=make_document(120,96,32);
    auto plane=doc.active_plane();
    plane->raster->set_pixel(50,37,Pixel::rgba8(6,198,170,255));
    plane->pixels_changed=true;
    return std::make_shared<const Bytes>(encode_cel(doc));
}
void preview() {
    auto p=cut();
    const auto before=p.sheet()->data().derived_layers;
    const auto film=*p.resolve(ib,0,7),original=*p.resolve(key,0,7);
    const auto eye=p.bind_image(film,chief,"A4_ZZ.png",frozen());
    const auto shown=p.film_version(eye)->image;
    auto revision=p.display_revision();
    require(p.display_as(0,7,chief,shown,eye) && p.display_revision()!=revision,"choose a revision on a hold");
    auto* segment=p.display_at(ib,0,6);
    require(segment && segment->first==6 && segment->last==7 && segment->owner==film && segment->image==shown,
            "wrong contiguous exposure");
    require(p.displayed(ib,0,7)==shown && p.displayed(ib,0,14)==film && !p.display_at(ib,1,7) &&
            p.displayed(key,0,7)==original && p.resolve(ib,0,7)==film,"substitution leaked out of its exposure");
    p.seek_display(ib,0,6);
    require(p.active_id()==shown && !p.editable(),"read-only version active");
    const MotionTrack tracks[]{{ib,0}};
    auto preview=MotionPlan::capture(p,tracks,0,16,false,MotionSource::Display);
    auto authored=MotionPlan::capture(p,tracks,0,16,false);
    auto first=[](const MotionPlan& plan,unsigned f) {
        return plan.result.unique.at(plan.result.frames.at(f)).drawings.at(0);
    };
    require(first(preview,6)==shown && first(preview,7)==shown && first(preview,14)==film &&
            first(authored,7)==film && p.sheet()->data().derived_layers==before,"preview versus final artwork");
    require(p.display_as(0,6,FilmStage::Key,original),"replace by original");
    p.seek_display(ib,0,7);
    require(p.active_id()==original && p.editable(),"original is editable");
    set_exposure(*p.sheet(),ib,0,7,{Mark::Blank,{}},p.encoding());
    require(!p.displayed(ib,0,7) && p.displayed(ib,0,6)==original,"split hold retained stale target");
    require(p.clear_displays() && p.displayed(ib,0,6)==film,"clear all");
    set_exposure(*p.sheet(),ib,0,7,{Mark::Drawing,"4"},p.encoding());
    require(p.display_as(0,7,chief,shown,eye) && p.display_at(ib,0,6)->last==7,"adjacent identical labels split");
    require(p.unbind_film(eye) && !p.display_at(ib,0,6),"removed version still active");
    require(!p.display_as(0,6,chief,shown,eye),"stale menu accepted removed binding");
}
void persistence(const fs::path& dir,const std::string& name) {
    auto p=cut();
    auto base=p.active_id();
    auto native=*p.resolve(key,0,7);
    auto a=p.bind_image(base,chief,"A4_ZZ.png",frozen());
    auto b=p.bind_image(base,chief,"A4_ZZ.png",frozen());
    auto c=p.bind_film(base,native,direction);
    require(p.main_version(base,chief)->id==a && p.main_version(base,direction)->id==c &&
            p.bind_film(base,native,direction)==c && p.film_versions().size()==3,"per-role main");
    require(p.references().empty(),"binding silently registered a light table");
    auto va=*p.film_version(a),vb=*p.film_version(b);
    va.person="artist-1";va.name="Asa";va.complete=true;
    vb.person="artist-2";vb.name="Shu";vb.primary=true;
    require(p.edit_version(va) && p.edit_version(vb) && !p.film_version(a)->primary,"promote second revision");
    refused([&]{p.bind_film(base,base,chief);},"self binding");
    auto out=dir/name;
    p.finish_cut(p.publish_cut(out,ib,true).get());
    auto q=Project::open(out);
    base=*q.resolve(ib,0,6);
    auto check=[&](const Project& reopened){
        auto x=reopened.film_version(a), y=reopened.film_version(b), z=reopened.film_version(c);
        require(x && y && z && x->image!=y->image && x->owner==reopened.resolve(ib,0,7) &&
                y->owner==x->owner && x->complete && x->name=="Asa" && !x->primary &&
                y->person=="artist-2" && !y->complete && y->primary && z->primary &&
                z->image==reopened.resolve(key,0,7),"binding or assignment lost on reopen");
    };
    check(q);
    require(!q.light_modified() && q.references().empty(),"reopening dirtied metadata");
    auto local=dir/"session.msgpack";
    auto save=SessionArchive::save(q,{},local,false).get();
    require(save.published && save.error.empty(),"session publication");
    auto restored=SessionArchive::read(local);
    check(restored.project);
    require(restored.project.drawings().size()==q.drawings().size(),"duplicated pinned sources after restore");
    auto after=*q.film_version(b);after.stage=direction;
    require(q.edit_version(after) && q.main_version(base,chief)->id==a &&
            q.main_version(base,direction)->id==c && !q.film_version(b)->primary,"stage reassignment");
    require(q.unbind_film(c) && q.main_version(base,direction)->id==b,"removed main was not replaced");
    if(q.packed())q.finish_cut(q.publish_cut(out,ib,true).get());
    else q.save_mappings();
    auto latest=Project::open(out);
    require(!latest.film_version(c) && latest.film_version(b)->primary && latest.film_version(a)->complete,
            "in-place metadata update");
    FilmSelection only{{ib,"A"}};
    auto file=dir/(name+"-subset.star");
    (void)latest.export_tracks(file,ib,only).get();
    auto reduced=Project::open(file);
    require(reduced.film_version(a) && reduced.film_version(b) && !reduced.resolve(key,0,7),
            "selected owner lost embedded revisions or included unselected film");
}
}
int main() try {
    Temporary tmp;
    preview();
    for(auto name:{"folder","cut.star","cut.zip"})persistence(tmp.path,name);
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';return 1;
}
