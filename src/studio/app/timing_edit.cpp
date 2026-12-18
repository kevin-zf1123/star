#include "app.hpp"
#include <algorithm>

namespace retas::studio {
using ui::Id;
using ui::Rect;
void App::seek_timeline(std::size_t row,std::size_t f) {
    if(!project.sheet() || row>=project.timeline_tracks() ||
       f>=std::size_t(project.sheet()->data().general.frame_count))return;
    if(motion)motion_stop();
    if(row<project.sheet()->data().derived_layers.size()) {
        track=row;seek(f);return;
    }
    if(gesture || helper_drag || opening.valid())return;
    playing=false;
    if(xview.open)toggle_sheet();
    auto id=project.displayed(bank,row,f);
    if(id)project.activate(*id);
    else project.hide_drawing();
    frame=f;draft_row=row;unbound=true;
    project.sheet()->set_cursor(int(f),int(track));
    edit_draft.reset();
    resolve_tool();
    composition.clear();refresh();
    rebuild=true;
}
void App::timing_apply(TimelineMove plan,bool replace) {
    if(plan.spans.empty() || !project.sheet() || motion || gesture || opening.valid())return;
    if(plan.overwrite && !replace) {
        replace_exposures=std::move(plan);
        rebuild=true;return;
    }
    if(writing_files() || cut.job.valid() || xview.adding.valid()) {
        message(tr("app.wait_for_background_saves_to_finish"));return;
    }
    try {
        if(!project.move_films(plan,replace))return;
        timeline_selection.clear();
        for(const auto& span:plan.spans)timeline_selection.insert(span.target);
        auto first=*timeline_selection.begin();
        timeline_anchor=first;
        progress={};clear_exposures();preloaded_at.reset();
        bank=plan.bank;
        seek_timeline(first.first,first.second);
        message(tr(plan.copy?"timing.copied":"timing.moved")+"  ·  "+std::to_string(plan.spans.size()));
        timeline_focus=true;
        rebuild=true;
    } catch(const std::exception& e){message(tr(e.what()));}
}
void App::timing_replace_dialog(Rect screen) {
    const auto w=std::min(425.f,screen.w-16),h=std::min(197.f,screen.h-16);
    auto cancel=[this]{replace_exposures.reset();rebuild=true;};
    ui::Widget dlg{Dlg,0,ui::Kind::Modal,{screen.x+(screen.w-w)/2,screen.y+(screen.h-h)/2,w,h},45};
    dlg.radius=15;
    dlg.on_event=[cancel](auto&,auto,const auto& e){if(e.type==ui::Input::Dismiss)cancel();};
    put(std::move(dlg));
    label(27920,Dlg,{15,9,w-30,32},tr("timing.confirm"),17);
    label(27921,Dlg,{15,44,w-30,39},tr("timing.overwrite"),13);
    const auto& drop=*replace_exposures;
    auto begin=drop.spans[0].target.second,end=begin;
    for(const auto& span:drop.spans) {
        begin=std::min(begin,span.target.second);
        end=std::max(end,span.target.second+span.count);
    }
    label(27922,Dlg,{15,86,w-30,32},tr(drop.copy?"timing.copy":"timing.move")+"  ·  "+
          std::to_string(drop.spans.size())+"   /   "+std::to_string(begin+1)+" – "+std::to_string(end)+" f",13);
    const float column=(w-42)/2;
    button(27923,Dlg,{15,h-52,column,36},tr("timing.replace"),[this]{
        auto plan=std::move(*replace_exposures);
        replace_exposures.reset();rebuild=true;
        timing_apply(std::move(plan),true);
    });
    button(27924,Dlg,{w-column-15,h-52,column,36},tr("dialogs.cancel"),cancel,true);
    scene().focus(27924);
}
void App::timing_menu(Id control,ui::Point anchor,std::size_t row,std::size_t f) {
    if(!project.sheet() || row>=project.timeline_tracks())return;
    auto native=layers(project.sheet()->data(),bank).size();
    bool draft=row>=native;
    bool board=project.sheet_locked(),locked=project.track_locked(bank,row);
    std::vector<ui::MenuItem> menu;
    if(draft) {
        auto& lane=project.draft_tracks()[row-native];
        menu.push_back({tr("timing.visible"),"draft.show",{},!board,lane.visible});
        menu.push_back({tr("timing.removeDraft"),"draft.remove",{},!locked && !motion});
    } else if(bank==ScoreBank::Derived)
        menu.push_back({tr("versions.menu"),"display",{},!motion && project.resolve(bank,row,f).has_value()});
    menu.push_back({tr("timing.blank"),"blank",{},!motion && !locked});
    menu.push_back({tr("timing.draft"),"draft",{},!motion && !board});
    menu.push_back({tr("timing.lockTrack"),"lock",{},!motion && !board,
                    draft?project.draft_tracks()[row-native].locked:project.sheet()->protection().tracks.contains({bank,row})});
    menu.push_back({tr("timing.lockSheet"),"board",{},!motion,board});
    menu.push_back({tr("timeline.enable_timing_edits"),"edit",{},!motion && !board,timing_edit});
    menu.push_back({tr("versions.title"),"bindings",{},!motion});
    menu.push_back({tr("versions.single"),"single",{},!motion,preferences_.liquid.single_stage});
    scene().context_menu(control,anchor,std::move(menu),[this,serial=project_serial,row,f,control,anchor](auto command){
        if(serial!=project_serial || !project.sheet())return;
        if(command=="display")display_menu(control,anchor,row,f);
        else timeline_action(command,row,f);
    });
}
} // namespace retas::studio
