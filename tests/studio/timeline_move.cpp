#include "retas/studio/motion.hpp"
#include "retas/studio/session.hpp"
#include "retas/cel_folder.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../../src/studio/project/mask_links.hpp"
#include "support.hpp"
#include <algorithm>
#include <iostream>
using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto ib=ScoreBank::Derived;
Project test_cut() {
    CutSpec spec;
    spec.tracks=2;spec.frames=36;spec.drawings=5;spec.hold=2;
    spec.width=120;spec.height=80;
    auto p=Project::create_cut(spec);
    p.add_drawing(ib,1,0,"1",true);
    p.add_drawing(ib,1,2,"2",true);
    p.add_drawing(ib,1,4,"4",true);
    p.mark_blank(ib,1,6);
    p.mark_blank(ib,0,10);
    p.seek(ib,0,4);
    const VectorBrushStrokeSample path[]{{{10,10},.6},{{23,44},1.},{{100,23},.5}};
    require(p.stroke(p.key(p.active_id()),{},0xffff000000000000ull,path),"draw source");
    return p;
}
void mark(Project& p,std::size_t r,std::size_t f,std::string name) {
    set_exposure(*p.sheet(),ib,r,f,{Mark::Drawing,name},p.encoding());
}
void transfer(const fs::path& dest) {
    auto cut=test_cut();
    mark(cut,0,16,"3");
    cut.mark_blank(ib,0,18);
    cut.finish_cut(cut.publish_cut(dest,ib,true).get());
    auto send=[&](Project& p) {
        p.finish_cut(p.publish_cut(p.source_path(),ib,true).get());
    };
    auto p=Project::open(dest);
    auto three=*p.resolve(ib,0,4);
    auto four=*p.resolve(ib,0,6);
    auto path3=p.drawing(three).document->path;
    auto path4=p.drawing(four).document->path;
    auto history=p.sheet()->data().derived_layers;
    auto plan=p.plan_move(ib,{{0,4},{0,5},{0,6}},{0,5},{1,11},false);
    require(!plan.overwrite && plan.spans.size()==2 && plan.spans[1].count==2,"group adjacent holds");
    require(p.move_films(plan) && p.pending_relocations(),"schedule move");
    auto copy=*p.resolve(ib,1,10);
    require(copy!=three && p.drawing(copy).document!=p.drawing(three).document &&
            p.resolve(ib,0,16)==three && !p.resolve(ib,0,4) && !p.resolve(ib,0,7) &&
            p.drawing(copy).number=="3" && p.drawing(copy).name=="B3.dga" &&
            p.resolve(ib,1,12)==four && p.drawing(four).number=="5" && !p.resolve(ib,1,14),
            "fill holes 3 and 5, duplicate only still-used artwork");
    require(p.replay_timing(false) && p.sheet()->data().derived_layers==history && p.resolve(ib,0,6)==four &&
            p.drawings().size()==8 && p.drawing(four).name=="A4.dga","move undo");
    require(p.replay_timing(true) && p.resolve(ib,1,10)==copy,"move redo lost identity");
    send(p);
    require(!p.pending_relocations() && !p.modified() && fs::is_regular_file(path3) && !fs::exists(path4) &&
            p.drawing(four).document->path.filename()=="B5.dga","publication did not move file");
    {
        auto disk=Project::open(dest);
        require(!disk.resolve(ib,0,7) && !disk.resolve(ib,1,14) && disk.resolve(ib,0,17) &&
                disk.resolve(ib,1,10) && disk.resolve(ib,1,12) && disk.drawings().size()==9,"saved timing");
        auto d=disk.drawing(*disk.resolve(ib,1,10));
        require(!vector_line_plane_references(*d.document->data.active_plane()).empty(),"copy lost graph");
    }
    require(p.replay_timing(false) && p.pending_relocations(),"undo across save");
    send(p);
    auto undone=Project::open(dest);
    require(undone.drawings().size()==8 && undone.resolve(ib,0,6) && !undone.resolve(ib,1,10) &&
            undone.sheet()->data().derived_layers==history && fs::is_regular_file(path4),
            "reopened undo retained copied film or lost original");
    require(p.replay_timing(true),"redo after save");
    auto checkpoint=SessionArchive::save(p,{},dest.parent_path()/"recent.msgpack",true).get();
    if(!checkpoint.error.empty())throw std::runtime_error(checkpoint.error);
    require(SessionArchive::finish(p,checkpoint) && !p.pending_relocations(),"step-save redo");
    auto again=Project::open(dest);
    require(again.drawings().size()==9 && again.resolve(ib,1,10) && !again.resolve(ib,0,7),
            "redo after publish lost file");
    auto recent=SessionArchive::read(dest.parent_path()/"recent.msgpack");
    require(!recent.external_change && recent.project.resolve(ib,1,12).has_value(),"reopened relocation reported a conflict");
}

void drafts(const fs::path& dest) {
    auto p=test_cut();
    auto id=*p.resolve(ib,0,4);
    p.finish_cut(p.publish_cut(dest,ib,true).get());
    auto r=p.add_draft("Sketch");require(r==2 && !p.sheet()->modified() && p.light_modified(),"draft polluted sheet");
    auto plan=p.plan_move(ib,{},{0,4},{r,10},false);
    p.lock_track(ib,r,true);
    refused([&]{p.move_films(plan);},"stale plan changed a locked draft");
    p.lock_track(ib,r,false);
    require(p.move_films(p.plan_move(ib,{},{0,4},{r,10},false)) && p.draft_only(id) &&
            p.timeline_tracks()==3 && p.sheet()->data().derived_layers.size()==2 &&
            !p.resolve(ib,0,4) && p.displayed(ib,r,10)==id && !p.displayed(ib,r,12),"draft move");
    MotionTrack tracks[]{{ib,0},{ib,r}};
    auto display=MotionPlan::capture(p,tracks,10,12,false,MotionSource::Display);
    auto final=MotionPlan::capture(p,tracks,10,12,false);
    require(display.result.sources.size()==1 && display.result.sources.front().id==id &&
            final.result.sources.empty(),"draft must appear only in playback");
    p.lock_track(ib,1,true);
    p.lock_sheet(true);
    refused([&]{p.mark_blank(ib,0,2);},"locked sheet was modified");
    refused([&]{p.sheet()->set_direction(ascii("cue"),1);},"locked sheet direction edited");
    p.finish_cut(p.publish_cut(dest,ib,true).get());
    auto disk=Project::open(dest);
    require(disk.sheet_locked() && disk.timeline_tracks()==3 && disk.displayed(ib,r,11) &&
            disk.drawing(*disk.displayed(ib,r,10)).number=="3","draft or lock lost");
    disk.lock_sheet(false);
    refused([&]{mark(disk,1,0,"7");},"locked track edited on Xsheet");
    refused([&]{disk.plan_move(ib,{},{r,10},{1,12},false);},"locked drop");
    disk.lock_track(ib,1,false);
    auto back=disk.plan_move(ib,{},{r,10},{1,12},false);
    require(disk.move_films(back) && !disk.displayed(ib,r,10) && disk.resolve(ib,1,12),"draft promotion");
    disk.finish_cut(disk.publish_cut(dest,ib,true).get());
    auto round=Project::open(dest);
    require(!round.displayed(ib,r,11) && round.resolve(ib,1,13) && !round.resolve(ib,1,14) &&
            round.drawing(*round.resolve(ib,1,12)).track=="B","draft promotion after reopen");
}
void copy_and_replace() {
    auto p=test_cut();
    auto id=*p.resolve(ib,0,4),one=*p.resolve(ib,1,0);
    mark(p,1,2,"1");
    const auto prior=p.sheet()->data().derived_layers;
    auto action=p.plan_move(ib,{},{0,4},{1,1},true);
    require(action.overwrite && !p.move_films(action) && prior==p.sheet()->data().derived_layers,"unconfirmed overwrite");
    require(p.move_films(action,true) && p.resolve(ib,0,4)==id && p.resolve(ib,1,0)==one && p.resolve(ib,1,3)==one &&
            p.resolve(ib,1,1)==p.resolve(ib,1,2) && p.resolve(ib,1,1)!=id,"copy or restore destination tail");
    refused([&]{p.plan_move(ib,{},{0,4},{0,35},true);},"drop exceeded end");
}
void live_mask_move(const fs::path& dest) {
    auto p=test_cut();
    const auto consumer=*p.resolve(ib,0,0), source=*p.resolve(ib,0,4);
    auto& doc=*p.drawing(consumer).document;
    auto at=std::size_t(doc.data.current_layer);
    auto choices=mask_choices(p,consumer,at);
    auto found=std::ranges::find(choices,source,&MaskChoice::drawing);
    require(found!=choices.end(),"missing source drawing");
    MaskEdit edit{p.key(consumer),doc.data.layers[at].common.runtime_identity,*found};
    publish_masks(p,prepare_masks(p,edit).get());
    require(doc.data.layers[at].appearance.mask_source.has_value(),"missing live mask");
    p.finish_cut(p.publish_cut(dest,ib,true).get());
    // Make sure returning to the mask via drawing history also resolves
    // the new name and does not create an extra artwork undo step.
    doc.transact("Toggle draft",[&](auto& d){d.layers[at].appearance.draft=true;});
    require(p.move_films(p.plan_move(ib,{},{0,4},{1,8},false)),"move matte");
    auto follows=[&](const Project& project,std::size_t row,std::size_t frame) {
        auto drawing=*project.resolve(ib,0,0);
        const auto& style=project.drawing(drawing).document->data.layers.at(at).appearance;
        const auto& src=project.drawing(*project.resolve(ib,row,frame));
        require(style.mask_source && style.mask_source->track==src.track && style.mask_source->drawing==src.name &&
                !prepare_masks(project,{}).get().missing,"mask lost the source on track change");
    };
    follows(p,1,8);
    doc.undo();
    require(!doc.data.layers[at].appearance.draft,"move consumed drawing undo");
    follows(p,1,8);
    p.finish_cut(p.publish_cut(p.source_path(),ib,true).get());
    follows(Project::open(dest),1,8);
    require(p.replay_timing(false),"undo matte move");
    follows(p,0,4);
    require(p.replay_timing(true),"redo matte move");
    follows(p,1,8);
}
void hold_overrides() {
    auto p=test_cut();
    const auto owner=*p.resolve(ib,0,0), alt=*p.resolve(ib,1,0);
    auto key=p.bind_film(owner,alt,FilmStage::Chief);
    require(p.display_as(0,1,FilmStage::Chief,alt,key),"preview setup");
    require(p.move_films(p.plan_move(ib,{},{0,4},{1,8},false)),"move adjacent film");
    require(p.displayed(ib,0,1)==alt,"an unrelated move cleared the chosen film");
    require(p.move_films(p.plan_move(ib,{},{0,0},{1,18},false)) &&
            p.displayed(ib,1,19)==alt && p.resolve(ib,1,19)==owner,"display failed to follow a whole film");
    require(p.replay_timing(false) && p.displayed(ib,0,1)==alt,"display did not move back on undo");
    require(p.unbind_film(key),"remove binding");
    require(p.replay_timing(false) && p.displayed(ib,0,1)==owner,"timing undo resurrected an unlinked version");
}
void refill_number(const fs::path& dest) {
    auto p=test_cut();
    p.finish_cut(p.publish_cut(dest,ib,true).get());
    auto first=*p.resolve(ib,0,4),second=*p.resolve(ib,1,0);
    require(p.move_films(p.plan_move(ib,{},{0,4},{1,8},false)) && p.drawing(first).number=="3",
            "move A3 to B3");
    require(p.move_films(p.plan_move(ib,{},{1,0},{0,10},false)) && p.drawing(second).number=="3",
            "reuse the vacant A3");
    if(!p.packed()) {
        // Even though the slot will be reused, the outgoing A3 bytes still
        // have to match. Do not replace someone else's intervening edit.
        auto file=p.drawing(first).document->path;
        auto previous=read_file(file), sheet=read_file(p.sheet_path());
        auto changed=previous;
        changed.back()^=1;
        write_file_atomic(file,changed);
        refused([&]{(void)p.publish_cut(p.source_path(),ib,true).get();},"overwrote a changed source at reused slot");
        require(read_file(file)==changed && read_file(p.sheet_path())==sheet &&
                !fs::exists(file.parent_path().parent_path()/"B"/"B3.dga"),"conflict published part of move");
        write_file_atomic(file,previous);
    }
    auto save=[&]{p.finish_cut(p.publish_cut(p.source_path(),ib,true).get());};
    save();
    auto read=Project::open(dest);
    auto lines=[&](std::size_t row,std::size_t f) {
        return vector_line_plane_references(*read.drawing(*read.resolve(ib,row,f)).document->data.active_plane());
    };
    require(!read.resolve(ib,0,4) && !read.resolve(ib,1,0) && lines(1,8).size()==1 && lines(0,10).empty(),
            "refilling a vacated name saved the wrong film");
    require(p.replay_timing(false) && p.replay_timing(false),"undo two moves");
    save();
    read=Project::open(dest);
    require(lines(0,4).size()==1 && lines(1,0).empty() && !read.resolve(ib,1,8),"undo reassigned artwork by filename");
    require(p.replay_timing(true) && p.replay_timing(true),"redo two moves");
    save();
    read=Project::open(dest);
    require(lines(1,8).size()==1 && lines(0,10).empty(),"redo changed the artwork");
}

void conflict(const fs::path& dir) {
    auto p=test_cut();
    p.finish_cut(p.publish_cut(dir,ib,true).get());
    auto id=*p.resolve(ib,0,4);
    auto source=p.drawing(id).document->path;
    auto prior=read_file(p.sheet_path());
    require(p.move_films(p.plan_move(ib,{},{0,4},{1,8},false)),"move for conflict");
    auto target=dir/"Inbetween"/"B"/"B3.dga";
    write_file_atomic(target,ascii("unrelated"));
    refused([&]{(void)p.publish_cut(dir,ib,true).get();},"replaced another drawing");
    require(fs::exists(source) && read_file(target)==ascii("unrelated") && read_file(p.sheet_path())==prior,
            "partial rename on conflict");
    fs::remove(target);
    write_file_atomic(source,ascii("external edit"));
    refused([&]{(void)p.publish_cut(dir,ib,true).get();},"stale source accepted");
    require(read_file(source)==ascii("external edit") && !fs::exists(target) && read_file(p.sheet_path())==prior,
            "failure modified source");
}
}
int main()try {
    Temporary tmp;
    copy_and_replace();
    for(const auto& file:{"folder","cut.star","cut.zip"}) {
        std::cout<<file<<std::endl;
        transfer(tmp.path/file);
    }
    std::cout<<"draft"<<std::endl;
    drafts(tmp.path/"draft.star");
    std::cout<<"preserve display versions"<<std::endl;
    hold_overrides();
    for(const auto& ext:{"",".zip",".star"}) {
        std::cout<<"reused slots and linked masks "<<ext<<std::endl;
        refill_number(tmp.path/("reuse"+std::string(ext)));
        live_mask_move(tmp.path/("mask"+std::string(ext)));
    }
    std::cout<<"conflict"<<std::endl;
    conflict(tmp.path/"conflict");
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
