#include "app.hpp"
#include <algorithm>

namespace retas::studio {
namespace {
using ui::Id;
using Box=ui::Rect;
using ui::Kind;
using ui::Widget;
constexpr Id pane=27805;

std::vector<std::string> role_names() {
    std::vector<std::string> names;
    for(unsigned i=0;i<=unsigned(FilmStage::Animation);++i)names.push_back(stage_title(FilmStage(i)));
    return names;
}
std::string assignee(const Project& p,const FilmVersion& item) {
    if(!item.person.empty() && p.production())
        for(const auto& who:p.production()->people())if(who.id==item.person)return who.name;
    return item.name.empty()?tr("versions.unassigned"):item.name;
}
std::string film_name(const Drawing& drawing) {
    auto type=drawing.bank?stage_title(*drawing.bank==ScoreBank::Derived?FilmStage::Animation:FilmStage::Key):"";
    return type.empty()?drawing.name:type+"  "+drawing.track+"  ·  "+drawing.name;
}
} // namespace
DrawingId App::version_owner() const {
    if(!project.active_id() || project.blank())return 0;
    if(!unbound)if(auto* item=project.display_at(bank,track,frame);item && item->image==project.active_id())
        return item->owner;
    if(project.active().pinned) {
        for(const auto& binding:project.film_versions())
            if(binding.image==project.active_id())return binding.owner;
        return 0;
    }
    return project.active_id();
}
void App::show_versions(DrawingId owner) {
    if(panels.layout.liquid)show_popup_panel(Panel::Versions);
    else show_panel(Panel::Versions);
    auto view=panels.layout.liquid?popup_view:panels.target(Panel::Versions);
    if(view && panels.layout.panels.contains(view)) {
        auto& edit=revisions.views[view];
        edit.focus=owner && owner!=version_owner()?owner:0;
        panels.layout.panels.at(view).scroll=0;
        rebuild=true;
    }
}
void App::select_version(Id view,const std::string& id) {
    auto* item=project.film_version(id);
    if(!item)return;
    auto& state=revisions.views[view];
    state.selected=id;
    state.editing=state.confirm=state.sources=false;
    state.text.clear();
    rebuild=true;
}
void App::peek_version(Id view,DrawingId owner,DrawingId image,FilmStage stage,const std::string& version) {
    if(gesture || motion || opening.valid() || free_transform || helper_drag || dragging)return;
    auto& state=revisions.views[view];
    if(project.sheet() && !unbound && bank==ScoreBank::Derived && project.resolve(bank,track,frame)==owner) {
        switch_display(track,frame,{stage,image,version});
        return;
    }
    if(auto here=project.locate(owner,ScoreBank::Derived);here && here->bank==ScoreBank::Derived) {
        switch_display(here->track,here->frame,{stage,image,version});
        return;
    }
    state.focus=image==owner?0:owner;
    auto& pages=liquid.pages;
    pages.serial=project_serial;
    pages.original_track=project.drawing(owner).track;
    pages.sheet_anchor.reset();
    pager_activate({image,{},false,false,image==owner?0:owner,
                    image==owner?std::nullopt:std::optional(FilmOption{stage,image,version})});
}
void App::versions_panel(Box area) {
    const auto view=panels.building;
    if(area.w<154 || area.h<109)return;
    auto& state=revisions.views[view];
    auto current=version_owner();
    auto owner=state.focus?state.focus:current;
    if(owner && std::ranges::find(project.drawings(),owner,&Drawing::id)==project.drawings().end())
        state.focus=owner=0;
    auto& ui_state=panels.layout.panels.at(view);
    if(state.owner!=owner) {
        state.owner=owner;state.selected.clear();
        state.editing=state.confirm=false;
        state.candidate=0;
        ui_state.scroll=0;
    }
    if(!revisions.initialized && !revisions.indexing.valid())load_version_links();
    const auto width=area.w-10;
    auto label_name=owner?film_name(project.drawing(owner)):tr("versions.needFilm");
    if(state.focus)label_name="●  "+label_name;
    label(27802,PanelScroll,{7,0,width-61,29},label_name,12);
    icon(27803,PanelScroll,{area.w-61,0,27,28},Glyph::Pin,tr("versions.focus"),
         [this,view,owner]{auto& v=revisions.views[view];v.focus=v.focus?0:owner;rebuild=true;},
         state.focus!=0,bool(owner),15);
    icon(27804,PanelScroll,{area.w-32,0,28,28},Glyph::Reset,tr("versions.restore"),
         [this,owner,view]{peek_version(view,owner,owner,FilmStage::Animation,{});},false,
         owner && !motion && owner!=project.active_id(),15);
    std::vector<const FilmVersion*> rows;
    for(const auto& item:project.film_versions())if(item.owner==owner)rows.push_back(&item);
    auto switch_page=[this,view](bool sources){
        auto& v=revisions.views[view];
        if(v.sources==sources)return;
        v.sources=sources;v.wanted.reset();
        if(auto control=panels.control(view,pane);control && scene().contains(*control))
            scene().set_vertical_scroll(*control,0,0,32);
        panels.layout.panels.at(view).scroll=0;
        rebuild=true;
    };
    button(27806,PanelScroll,{5,30,width*.5f-2,28},tr("versions.bound")+"  "+std::to_string(rows.size()),
        [switch_page]{switch_page(false);},!state.sources);
    button(27807,PanelScroll,{7+width*.5f,30,width*.5f-2,28},tr("versions.sources"),
        [switch_page]{switch_page(true);},state.sources);
    auto w=std::max(136.f,area.w-22);
    put({pane,PanelScroll,Kind::Group,{5,63,area.w-10,area.h-65}});
    if(state.sources) {version_sources(view,{0,0,w,area.h-65});return;}
    state.wanted.reset();
    auto& jobs=revisions;
    const auto safe=owner && !motion && !jobs.inserting.valid();
    float y=1;
    dropdown(27808,pane,{0,y,w*.48f-2,30},role_names(),unsigned(state.role),[this,view](auto index){
        revisions.views[view].role=FilmStage(index);
    },true);
    button(27809,pane,{w*.48f+2,y,w*.52f-2,30},tr(jobs.inserting.valid()?"versions.importing":"versions.file"),
        [this,view]{pick_versions(view,false,true);},false,safe,tr("versions.fileTip"));
    y+=35;
    std::vector<DrawingId> ids{0};
    std::vector<std::string> titles{tr("versions.candidate")};
    for(const auto& d:project.drawings()) {
        if(d.id==owner || d.pinned)continue;
        ids.push_back(d.id);titles.push_back(film_name(d));
    }
    auto at=std::ranges::find(ids,state.candidate);
    if(at==ids.end()){state.candidate=0;at=ids.begin();}
    dropdown(27810,pane,{0,y,w-65,29},std::move(titles),std::size_t(at-ids.begin()),[this,ids,view](auto i){
        revisions.views[view].candidate=ids.at(i);rebuild=true;
    });
    button(27811,pane,{w-61,y,61,29},tr("versions.bind"),[this,view,owner] {
        auto& v=revisions.views[view];
        auto id=project.bind_film(owner,v.candidate,v.role);
        select_version(view,id);
        v.candidate=0;
    },false,safe && state.candidate);
    y+=37;
    if(!jobs.error.empty()) {
        label(27812,pane,{0,y,w,32},tr(jobs.error),12);
        y+=35;
    }
    if(rows.empty()) {
        label(27813,pane,{2,y,w-4,64},tr("versions.help"),12);
        y+=69;
    } else {
        std::stable_sort(rows.begin(),rows.end(),[](auto* a,auto* b){return a->stage<b->stage;});
        auto chosen=std::ranges::find_if(rows,[&](auto* v){return v->id==state.selected;});
        if(chosen==rows.end()) {
            chosen=std::ranges::find_if(rows,[&](auto* v){return v->image==project.active_id();});
            if(chosen==rows.end())chosen=std::ranges::find_if(rows,[](auto* v){return v->primary;});
            if(chosen==rows.end())chosen=rows.begin();
            state.selected=(*chosen)->id;
        }
        auto item=**chosen;
        auto pick=[this,view,item](auto update) {
            auto* now=project.film_version(item.id);
            if(!now || now->owner!=item.owner)return;
            auto value=*now;
            update(value);
            project.edit_version(std::move(value));
            select_version(view,item.id);
        };
        label(27814,pane,{2,y,w-68,29},project.drawing(item.image).name,12);
        icon(27815,pane,{w-65,y,31,29},Glyph::Eye,tr("versions.show"),
            [this,view,item]{peek_version(view,item.owner,item.image,item.stage,item.id);},
            item.image==project.active_id(),!motion,17);
        icon(27816,pane,{w-32,y,31,29},Glyph::Remove,tr("versions.unlink"),[this,view]{
            auto& v=revisions.views[view];v.confirm=!v.confirm;rebuild=true;
        },state.confirm,safe,16);
        y+=33;
        if(state.confirm) {
            button(27817,pane,{0,y,w-74,30},tr("versions.remove"),[this,item,view]{
                auto& v=revisions.views[view];
                const bool visible=project.active_id()==item.image;
                if(visible)peek_version(view,item.owner,item.owner,FilmStage::Animation,{});
                if(project.unbind_film(item.id)){
                    clear_exposures();preloaded_at.reset();composition.clear();
                    v.selected.clear();v.confirm=v.editing=false;rebuild=true;
                }
            },false,safe);
            button(27818,pane,{w-70,y,70,30},tr("dialogs.cancel"),[this,view]{
                revisions.views[view].confirm=false;rebuild=true;
            });
            y+=35;
        }
        dropdown(27819,pane,{0,y,w*.5f-2,29},role_names(),unsigned(item.stage),[pick](auto i){
            pick([&](auto& value){value.stage=FilmStage(i);});
        },true);
        button(27820,pane,{w*.5f+2,y,w*.5f-2,29},tr(item.primary?"versions.main":"versions.promote"),
            [pick]{pick([](auto& value){value.primary=true;});},item.primary,safe && !item.primary,tr("versions.mainTip"));
        y+=34;
        if(state.editing) {
            Widget name{27821,pane,Kind::TextField,{0,y,w-70,30},0,state.text};
            name.accessible_name=name.tip=tr("versions.person");
            name.on_event=[this,view](auto& s,Id id,const auto& e){
                if(e.type==ui::Input::Change)revisions.views[view].text=s.get(id).text;
            };
            put(std::move(name));
            icon(27822,pane,{w-66,y,31,30},Glyph::Check,tr("dialogs.done"),[this,pick,view] {
                pick([&](auto& value){value.name=revisions.views.at(view).text;value.person.clear();});
            },false,safe,16);
            icon(27823,pane,{w-33,y,31,30},Glyph::Close,tr("dialogs.cancel"),[this,view] {
                revisions.views[view].editing=false;rebuild=true;
            },false,true,15);
        } else {
            std::vector<std::string> people{tr("versions.unassigned")};
            std::vector<Person> persons(1);
            std::size_t selected=0;
            if(project.production())for(const auto& who:project.production()->people()) {
                if(who.id==item.person)selected=persons.size();
                people.push_back(who.name);
                persons.push_back(who);
            }
            if(!selected && !item.name.empty()) {
                selected=persons.size();
                people.push_back(item.name);persons.push_back({item.person,item.name});
            }
            dropdown(27824,pane,{0,y,w-69,30},std::move(people),selected,[pick,persons](auto index) {
                const auto& person=persons.at(index);
                pick([&](auto& value){value.person=person.id;value.name=person.name;});
            });
            icon(27825,pane,{w-66,y,31,30},Glyph::Pencil,tr("versions.person"),[this,view,item] {
                auto& v=revisions.views[view];v.editing=true;v.text=item.name;rebuild=true;
            },false,safe,16);
            icon(27826,pane,{w-33,y,31,30},Glyph::Check,tr("versions.done"),[pick] {
                pick([](auto& value){value.complete=!value.complete;});
            },item.complete,safe,16);
        }
        y+=37;
        for(std::size_t i=0;i<rows.size();++i) {
            const auto& value=*rows[i];
            auto title=project.drawing(value.image).name;
            auto detail=stage_title(value.stage)+"  ·  "+assignee(project,value);
            Widget row{dynamic_id++,pane,Kind::Button,{0,y,w,48}};
            row.selected=value.id==state.selected;
            row.accessible_name=row.tip=title+" · "+detail;
            auto thumb=preview_hint(value.image);
            row.paint=[this,value,title,detail,thumb,selected=row.selected](auto& p,Box b){
                auto c=ui::palette(scene().theme());
                auto ink=selected?c.on_accent:c.ink;
                p.box(b,selected?c.accent:c.elevated,6);
                p.box({b.x+2,b.y+6,4,b.h-12},ui::Color::rgb(stage_color(value.stage)),2);
                if(thumb)p.image(fit({b.x+11,b.y+5,42,b.h-10},thumb->width,thumb->height),thumb);
                const auto left=thumb?60.f:12.f;
                p.text({b.x+left,b.y+2,b.w-left-26,22},title,ink,12,ui::Align::Left);
                p.text({b.x+left,b.y+24,b.w-left-26,20},detail,selected?ink:c.secondary,11,ui::Align::Left);
                if(value.primary)glyph(p,{b.x+b.w-25,b.y+1,23,22},Glyph::Pin,ink,15);
                if(value.complete)glyph(p,{b.x+b.w-25,b.y+23,23,22},Glyph::Check,ink,16);
            };
            row.on_event=[this,view,id=value.id](auto&,Id,const auto& event) {
                if(event.type!=ui::Input::Action)return;
                select_version(view,id);
                if(const auto* current=project.film_version(id))
                    peek_version(view,current->owner,current->image,current->stage,current->id);
            };
            put(std::move(row));y+=51;
        }
    }
    scroll_panel(pane,y+1,38);
}
} // namespace retas::studio
