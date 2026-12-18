#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Widget;
using ui::Kind;
using Box=ui::Rect;
using enum Glyph;
constexpr Id pane=26700, groupChoice=26701, groupPin=26702, shelfEdit=26703, shelfApply=26704,
             shelfCancel=26705, shelfTabs=26720, shelfActions=26760;
constexpr auto end_of_list=std::numeric_limits<std::size_t>::max();

std::string copy_title(const InputProfile& keys,const std::string& title) {
    auto root=title+" "+tr("studioTools.suffix");
    auto attempt=root;
    for(unsigned n=2;std::ranges::any_of(keys.subtools,[&](const auto& row){
        return display_title(row.title)==attempt;
    });++n)attempt=root+" ("+std::to_string(n)+")";
    return attempt;
}
std::string shelf_drag_hint(const InputProfile& p) {
    auto value=tr("shelf.drag");
    if(auto at=value.find("{key}");at!=std::string::npos)value.replace(at,5,p.modifier_name(p.clone_mask));
    return value;
}
void finish_edit(PanelView& panel) {
    panel.shelf_edit=panel.shelf_new=panel.shelf_remove=false;
    panel.shelf_text.clear();
    panel.shelf_pending.clear();
}
} // namespace

void App::select_shelf(Tool t) {
    const auto& group=orb_group(t);
    auto available=orb_choices(group);
    if(available.empty()) {
        open_shelf();
        return;
    }
    // Dedicated toolbar buttons such as Join and Smooth share a satellite
    // group but still choose their respective tools with a single click.
    auto last=orb_member(group);
    if(t==Tool::Pen && (last.tool==Tool::Pen || last.tool==Tool::Ink) &&
       !liquid.last_member.contains(group.tag) && !(options.tool==Tool::Pen || options.tool==Tool::Ink)) {
        auto preferred=drawing_tool();
        for(const auto& item:available)
            if(item.tool==preferred && item.slot==keys.current(preferred)){last=item;break;}
    }
    if(group.tools.size()>1 && t!=Tool::Pen) {
        auto preferred=std::ranges::find_if(available,[&](auto& item){
            auto* slot=keys.slot(item.slot);
            return (slot?slot->shelf():item.tool)==t && item.slot==keys.current(item.tool);
        });
        if(preferred==available.end())preferred=std::ranges::find_if(available,[&](auto& item){
            auto* slot=keys.slot(item.slot);
            return (slot?slot->shelf():item.tool)==t;
        });
        if(preferred!=available.end())last=*preferred;
    }
    choose_tool(last.tool,last.slot);
}

void App::open_shelf(bool details) {
    auto panel=details?Panel::Properties:Panel::Subtools;
    if(panels.layout.liquid)show_popup_panel(panel);
    else show_panel(panel);
    const auto view=panels.layout.liquid?popup_view:panels.target(panel);
    if(view && panels.layout.panels.contains(view)) {
        auto& p=panels.layout.panels.at(view);
        if(details){p.details=true;p.detail_section.clear();p.property_owner.clear();}
        panels.changed=rebuild=true;
    }
}
void App::open_slot_editor(const OrbTool& item) {
    open_tool_manager();
    if(auto& edit=key_editor) {
        edit->editing_group=item.tool;
        edit->editing_subtool=item.slot;
        edit->search_text.clear();edit->applied_search.clear();
    }
}

ui::Picture App::shelf_picture(const Subtool& slot) {
    auto& style=slot.options.ink_style;
    if(!style)return {};
    auto& entry=shelf_samples[slot.id];
    if(entry.style.lock()!=style) {
        entry={};
        entry.style=style;
    }
    entry.used=++shelf_tick;
    if(!entry.picture && !entry.failed && sampling_item.style!=style &&
       !std::ranges::any_of(sample_queue,[&](const auto& item){return item.id==slot.id;}))
        sample_queue.push_back({slot.id,style});
    return entry.picture;
}
void App::poll_shelf_samples() {
    using namespace std::chrono_literals;
    if(sampling.valid()) {
        if(sampling.wait_for(0s)!=std::future_status::ready)return;
        auto request=std::exchange(sampling_item,{});
        ui::Picture result;
        try {result=sampling.get();}catch(const std::exception&) {}
        if(auto f=shelf_samples.find(request.id);f!=shelf_samples.end() && f->second.style.lock()==request.style) {
            f->second.picture=std::move(result);
            f->second.failed=!f->second.picture;
            for(Id local:{pane,Id(26808)})for(auto host:panels.all(local))if(scene().contains(host))scene().invalidate(host);
        }
    }
    // Keep one low priority sample job, and only enqueue rows that the
    // painter actually saw. Long brush lists must not pin all tip textures.
    while(shelf_samples.size()>40) {
        auto old=std::ranges::min_element(shelf_samples,{},[](auto& e){return e.second.used;});
        shelf_samples.erase(old);
    }
    while(!sample_queue.empty() && !gesture && !playing && !motion) {
        auto next=std::move(sample_queue.front());
        sample_queue.pop_front();
        auto it=shelf_samples.find(next.id);
        if(it==shelf_samples.end() || it->second.style.lock()!=next.style || it->second.picture)continue;
        try {
            sampling=std::async(std::launch::async,[style=next.style]{return material_sample(*style);});
            sampling_item=std::move(next);
        } catch(const std::exception&) {it->second.failed=true;}
        break;
    }
}

void App::shelf_drop(const OrbTool& item,const OrbGroup& target,std::size_t gap,bool copy) {
    if(gesture || helper_drag || input_error)return;
    const auto& source=tool_family(item.tool,item.slot);
    auto before=orb_choices(source,true);
    auto where=std::ranges::find(before,item.key(),&OrbTool::key);
    if(where==before.end())return;
    const auto from=std::size_t(where-before.begin());
    auto dest=target.tag==source.tag?before:orb_choices(target,true);
    const auto there=std::min(gap,dest.size());
    if(!copy && source.tag==target.tag && (there==from || there==from+1))return;
    keys.store_tools(options);
    auto* slot=item.slot.empty()?keys.ensure_slot(item.tool,options):keys.edit_slot(item.slot);
    if(!slot || !slot->original()){message(tr("toolIO.inactive"));return;}
    std::string id=slot->id;
    const auto key="preset/"+id;
    if(item.slot.empty()) {
        before[from].slot=id;
        if(source.tag==target.tag)dest[from].slot=id;
    }
    if(copy) {
        if(slot->owns_tip() && (!slot->options.ink_style || !brush_book.ready || brush_book.protected_file)) {
            message(tr("brush.invalid"));return;
        }
        id=keys.duplicate_tool(id,copy_title(keys,display_title(slot->title)));
        slot=keys.edit_slot(id);
        if(slot->owns_tip()) {
            write_brush_override(slot->as_preset());
            brush_book.save();
        }
    }
    if(source.tag!=target.tag)
        slot->toolbox=orb_group(slot->tool).tag==target.tag?std::nullopt:std::optional(target.tools.front());
    auto& order=preferences_.liquid.child_order;
    auto assign=[&](auto& records,const std::string& box){
        auto& group=order[box];group.clear();
        for(auto& member:records)group.push_back(member.key());
    };
    auto pos=there;
    if(!copy) {
        if(source.tag==target.tag) {
            dest.erase(dest.begin()+from);
            if(from<pos)--pos;
        } else {
            before.erase(before.begin()+from);
            assign(before,source.tag);
        }
    }
    OrbTool moved{item.tool,id,display_title(slot->title)};
    dest.insert(dest.begin()+pos,moved);
    assign(dest,target.tag);
    if(!copy && source.tag!=target.tag) {
        if(auto previous=liquid.last_member.find(source.tag);
           previous!=liquid.last_member.end() && previous->second.key()==key)
            liquid.last_member.erase(previous);
    }
    liquid.last_member[target.tag]=moved;
    if(supports(*slot))choose_tool(slot->tool,id);
    queue_input_settings();
    panels.changed=rebuild=true;
    if(!opts.settings.empty() && !settings_error)preferences_.save(opts.settings);
    message(tr(copy?"shelf.copied":"shelf.moved")+"  "+tr(target.title));
}

void App::rename_shelf_item(const OrbTool& item,std::string name,bool create) {
    if(name.empty() || name.find_first_not_of(" \t\r\n")==std::string::npos) {
        message(tr("shelf.name"));return;
    }
    if(gesture || helper_drag || input_error)return;
    keys.store_tools(options);
    const bool empty=create && item.slot.empty() && orb_choices(orb_group(item.tool),true).empty();
    Subtool* slot=nullptr;
    if(empty) {
        auto* desc=native_output(item.tool);
        if(!desc)for(const auto& r:recipes())if(r.tool==item.tool){desc=&r;break;}
        if(!desc || item.tool==Tool::Ink){message(tr("toolIO.inactive"));return;}
        // Moving or removing the last item does not leave a hidden preset.
        // Start a new identity from the engine's factory settings in this box.
        auto base=std::string(desc->id)+"/";
        std::size_t n=1;
        while(keys.slot(base+std::to_string(n)))++n;
        auto id=base+std::to_string(n);
        keys.subtools.push_back({id,name,item.tool,{},std::string(desc->id)});
        slot=&keys.subtools.back();
        slot->options.process=ProcessSettings::from(*desc);
        if(line_correction(item.tool))keys.init_correction(*slot,item.tool,options);
        keys.tools.push_back({tool_code(item.tool),0,0,{},id});
    } else slot=item.slot.empty()?keys.ensure_slot(item.tool,options):keys.edit_slot(item.slot);
    if(!slot || !slot->original()){message(tr("toolIO.inactive"));return;}
    if(slot->owns_tip() && (!slot->options.ink_style || !brush_book.ready || brush_book.protected_file)){
        message(tr("brush.invalid"));return;
    }
    if(create && !empty) {
        auto id=keys.duplicate_tool(slot->id,name);
        slot=keys.edit_slot(id);
        const auto* output=slot->output();
        auto input=slot->options.process.input;
        auto material=slot->material;
        auto style=slot->options.ink_style;
        auto saved=slot->options.ink_title;
        slot->quick.clear();slot->stored.clear();
        slot->options=StrokeOptions{};
        slot->options.process=ProcessSettings::from(*output);
        slot->material_size=0;
        slot->options.ink_style=style;
        slot->options.ink_title=saved;
        slot->configure(*output,input);
        if(!material.empty())if(auto* ink=keys.slot(material))slot->bind_material(*ink);
        if(line_correction(slot->target()))keys.init_correction(*slot,slot->target(),options);
    }
    slot->title=std::move(name);
    const auto id=slot->id;
    if(slot->owns_tip()){
        slot->options.ink_title=slot->title;
        write_brush_override(slot->as_preset());
        brush_book.save();
    }
    if(create && supports(*slot))choose_tool(slot->tool,id);
    queue_input_settings();
    panels.changed=rebuild=true;
    if(create)open_slot_editor({slot->tool,id,slot->title});
}

void App::remove_shelf_item(const OrbTool& item) {
    if(gesture || helper_drag || input_error)return;
    auto* slot=keys.slot(item.slot);
    if(!slot)return;
    if(slot->owns_tip() && (!brush_book.ready || brush_book.protected_file || brush_book.factory.empty() ||
            slot->id==brush_book.factory.front().id)) {message(tr("shelf.locked"));return;}
    auto id=slot->id;
    auto type=slot->tool;
    auto active=options.tool==type && keys.current(type)==id;
    const bool material=slot->owns_tip();
    if(!keys.remove_subtool(id)){message(tr("studioTools.inUse"));return;}
    if(material) {
        if(brush_book.initial(id))keys.removed_defaults.insert(id);
        std::erase_if(brush_book.edited,[&](auto& entry){return entry.id==id;});
        brush_book.dirty=!brush_book.path.empty();
        brush_book.save();
    }
    shelf_samples.erase(id);
    auto& prefs=preferences_.liquid;
    std::erase(prefs.presets,id);
    for(auto& [_,v]:prefs.child_order)std::erase(v,item.key());
    std::erase_if(liquid.last_member,[&](auto& pair){return pair.second.slot==id;});
    if(auto next=keys.current(type);!next.empty())keys.project(next,options);
    if(active) {
        if(!keys.current(type).empty() && supports(type))select_tool(type);
        else {options.tool=drawing_tool();resolve_tool();}
    }
    if(!opts.settings.empty() && !settings_error)preferences_.save(opts.settings);
    queue_input_settings();
    panels.changed=rebuild=true;
}

void App::subtool_panel(Box bounds) {
    const auto view=panels.building;
    auto& state=panels.layout.panels.at(view);
    const auto& family=shelf_family(state);
    const auto groups=orb_groups(preferences_.liquid);
    const float w=bounds.w,h=bounds.h;
    if(w<100 || h<86)return;
    auto rows=orb_choices(family,true);
    auto active=OrbTool{options.tool,std::string(keys.current(options.tool)),{}}.key();
    const bool changed=state.shown_box!=family.tag || state.shelf_seen!=active;
    if(state.shown_box!=family.tag) {
        state.shown_box=family.tag;
        state.shelf_item.clear();
        finish_edit(state);
        state.scroll=0;
    }
    if(changed) {
        state.shelf_seen=active;
        if(std::ranges::find(rows,active,&OrbTool::key)!=rows.end())state.shelf_item=active;
    }
    auto chosen=std::ranges::find(rows,state.shelf_item,&OrbTool::key);
    if(chosen==rows.end()){
        chosen=rows.begin();
        if(chosen!=rows.end())state.shelf_item=chosen->key();
    }
    const auto item=chosen==rows.end()?OrbTool{family.tools.front(),{},tool_name(family.tools.front())}:*chosen;
    if(state.shelf_pending!=item.key())finish_edit(state);
    auto tag=family.tag;
    const bool pinned=!state.toolbox.empty();
    std::vector<std::string> names;
    auto box_index=std::size_t{};
    for(auto* g:groups) {
        if(g->tag==tag)box_index=names.size();
        names.push_back(tr(g->title));
    }
    auto change_box=[this,view,groups](std::size_t i) {
        auto& v=panels.layout.panels.at(view);
        v.toolbox=groups.at(i)->tag;
        finish_edit(v);
        panels.changed=rebuild=true;
    };
    dropdown(groupChoice,PanelScroll,{6,5,w-46,31},std::move(names),box_index,change_box,true);
    icon(groupPin,PanelScroll,{w-36,5,31,31},Pin,tr(pinned?"shelf.follow":"shelf.pin"),[this,view,tag,pinned]{
        panels.layout.panels.at(view).toolbox=pinned?std::string{}:tag;
        panels.changed=rebuild=true;
    },pinned,true,16);
    auto target=[this,view](Id local,const OrbGroup& dest,std::size_t gap=end_of_list) {
        auto id=*panels.control(view,local);
        shelf_targets[id]={id,&dest,gap,{}};
    };
    target(groupChoice,family);
    float top=41;
    if(h>=198) {
        const auto n=std::min(groups.size(),std::max<std::size_t>(2,std::size_t((w-10)/31)));
        const float dx=(w-10)/n;
        const auto start=std::min(box_index>n/2?box_index-n/2:0,groups.size()-n);
        for(std::size_t i=0;i<n;++i) {
            auto* g=groups.at(i+start);
            const auto key=shelfTabs+i;
            icon(key,PanelScroll,{5+i*dx,top,dx-1,29},g->icon,tr(g->title),
                 [change_box,i,start]{change_box(i+start);},g->tag==tag,true,16);
            target(key,*g);
        }
        top+=34;
    }
    const auto y_bottom=h-39;
    const auto height=std::max(8.f,y_bottom-top-3);
    put({pane,PanelScroll,Kind::Group,{4,top,w-8,height}});
    target(pane,family);
    auto hint=shelf_drag_hint(keys);
    float y=0;
    for(std::size_t i=0;i<rows.size();++i) {
        const auto& row=rows[i];
        const auto* slot=keys.slot(row.slot);
        const bool enabled=slot?supports(*slot):supports(row.tool);
        const bool selected=state.shelf_item==row.key();
        const bool is_active=active==row.key();
        const bool sample=slot && slot->owns_tip() && slot->options.ink_style && slot->target()==Tool::Ink;
        const float pitch=state.compact?33.f:sample?65.f:43.f;
        auto local=dynamic_id++;
        auto title=row.title;
        for(const auto& key:keys.tools)
            if(!row.slot.empty() && key.subtool==row.slot && key.key) {
                title+="   "+keys.describe(key.key,key.modifiers);
                break;
            }
        Widget button{local,pane,Kind::Button,{1,y,w-19,pitch-2}};
        button.plain=true;
        button.selected=selected;
        button.accessible_name=title;
        button.tip=title+"  ·  "+(enabled?hint:tr("toolIO.inactive"));
        button.paint=[this,row,local,enabled,selected,is_active,sample,title](auto& p,Box b) {
            auto c=ui::palette(scene().theme());
            auto ink=selected?c.on_accent:enabled?c.ink:c.secondary;
            const auto* entry=keys.slot(row.slot);
            if(is_active)p.box({b.x,b.y+6,3,b.h-12},selected?ink:c.accent,1);
            float top=b.y;
            if(entry && sample && b.h>50) {
                auto sample_box=Box{b.x+7,b.y+2,b.w-31,b.h-26};
                if(auto picture=shelf_picture(*entry)) {
                    p.box(sample_box,ui::Color::rgb(0xf2f4f8),4);
                    p.image(sample_box,picture);
                } else p.text(sample_box,tr("brush.loading"),ink,11,ui::Align::Center);
                top+=b.h-24;
            }
            auto line=Box{b.x+4,top,24,b.y+b.h-top};
            glyph(p,line,symbol(entry?entry->target():row.tool),ink,15);
            p.text({b.x+31,top,b.w-54,line.h},title,ink,12,ui::Align::Left);
            glyph(p,{b.x+b.w-21,b.y,20,b.h},Drag,ink,13);
            if(shelf_hover.target==local)
                p.box({b.x+2,shelf_hover.below?b.y+b.h-2:b.y,b.w-4,2},c.accent,1);
        };
        struct Press {std::optional<ui::Point> down;bool moved{};};
        button.on_event=[this,view,row,enabled,press=std::make_shared<Press>()](
                              ui::Scene& s,Id id,const ui::Event& e) {
            using enum ui::Input;
            auto& [down,moved]=*press;
            if(e.type==Down) {
                auto rect=s.bounds(id);
                bool grip=e.position.x>=rect.x+rect.w-31;
                moved=false;
                down.reset();
                if((e.device!=ui::Device::Touch || grip) && (e.device!=ui::Device::Mouse || e.button==1)) {
                    down=e.position;
                    if(grip)s.claim_drag();
                }
                return;
            }
            if(e.type==Action) {
                if(std::exchange(moved,false))return;
                auto& state=panels.layout.panels.at(view);
                finish_edit(state);
                state.shelf_item=row.key();
                if(enabled)choose_tool(row.tool,row.slot);
                else message(tr("toolIO.inactive"));
                rebuild=true;
                return;
            }
            if(!down || (e.type!=Move && e.type!=Up && e.type!=Cancel))return;
            auto prior=shelf_hover;
            shelf_hover={};
            if(e.type!=Cancel && (moved || std::hypot(e.position.x-down->x,e.position.y-down->y)>5)) {
                moved=true;
                s.claim_drag();
                auto [surface,point]=drop_position(e);
                const auto hit=s.hit(point,surface);
                if(auto target=shelf_targets.find(hit);target!=shelf_targets.end()){
                    shelf_hover=target->second;
                    if(shelf_hover.gap!=end_of_list) {
                        auto box=s.bounds(hit);
                        if(point.y>box.y+box.h/2){++shelf_hover.gap;shelf_hover.below=true;}
                    }
                } else {
                    for(auto& [v,panel]:panels.layout.panels) {
                        if(panel.kind!=Panel::Tools)continue;
                        for(unsigned k=0;k<=unsigned(Tool::Last);++k) {
                            auto id=panels.control(v,ToolStart+k);
                            if(id && s.contains(*id) && s.surface_of(*id)==surface &&
                               (*id==hit || (!hit && s.bounds(*id).contains(point)))) {
                                shelf_hover={*id,&orb_group(Tool(k)),end_of_list,{}};
                                break;
                            }
                        }
                        if(shelf_hover.group)break;
                    }
                }
            }
            if(prior!=shelf_hover || e.type!=Move) {
                if(prior.target && s.contains(prior.target))s.invalidate(prior.target);
                if(shelf_hover.target)s.invalidate(shelf_hover.target);
            }
            if(e.type!=Move) {
                down.reset();
                auto next=std::exchange(shelf_hover,{});
                if(next.group && e.type==Up) {
                    bool copy=keys.clone_mask && (surface_modifiers(e.modifiers)&keys.clone_mask)==keys.clone_mask;
                    shelf_drop(row,*next.group,next.gap,copy);
                }
            }
        };
        put(std::move(button));
        target(local,family,i);
        if(changed && selected) {
            if(y<state.scroll)state.scroll=y;
            else if(y+pitch>state.scroll+height)state.scroll=std::max(0.f,y+pitch-height);
        }
        y+=pitch;
    }
    if(rows.empty())label(26710,pane,{6,2,w-21,48},tr("shelf.empty"),12);
    scroll_panel(pane,y+1,38);
    auto apply=[this,view,item] {
        auto& v=panels.layout.panels.at(view);
        if(v.shelf_remove)remove_shelf_item(item);
        else {
            if(v.shelf_text.find_first_not_of(" \t\r\n")==std::string::npos){message(tr("shelf.name"));return;}
            rename_shelf_item(item,v.shelf_text,v.shelf_new);
        }
        // Opening a manager may have closed the mobile popover.
        if(auto found=panels.layout.panels.find(view);found!=panels.layout.panels.end())finish_edit(found->second);
        rebuild=true;
    };
    if(state.shelf_edit) {
        if(state.shelf_remove)
            label(shelfEdit,PanelScroll,{6,y_bottom,w-82,34},tr("shelf.removePrompt"),12);
        else {
            Widget edit{shelfEdit,PanelScroll,Kind::TextField,{5,y_bottom,w-83,33},0,state.shelf_text};
            edit.accessible_name=tr("studioTools.name");
            edit.on_event=[this,view,apply](auto& s,Id id,const auto& e) {
                if(e.type==ui::Input::Change)panels.layout.panels.at(view).shelf_text=s.get(id).text;
                else if(e.type==ui::Input::Action)apply();
            };
            put(std::move(edit));
        }
        icon(shelfApply,PanelScroll,{w-74,y_bottom,33,33},Check,tr("shelf.apply"),apply,true);
        icon(shelfCancel,PanelScroll,{w-38,y_bottom,33,33},Close,tr("dialogs.cancel"),[this,view]{
            finish_edit(panels.layout.panels.at(view));
            rebuild=true;
        });
        return;
    }
    auto edit=[this,item,view](bool create,bool remove) {
        auto& v=panels.layout.panels.at(view);
        v.shelf_item=v.shelf_pending=item.key();
        v.shelf_edit=true;
        v.shelf_new=create;
        v.shelf_remove=remove;
        v.shelf_text=create?std::string{}:item.title;
        rebuild=true;
    };
    constexpr std::size_t actions=6;
    auto width=(w-10)/actions;
    auto action=[&](unsigned col,Glyph symbol,const char* text,auto fn,bool enabled=true) {
        icon(shelfActions+col,PanelScroll,{5+width*col,y_bottom,width-1,33},symbol,tr(text),std::move(fn),
             false,enabled,16);
    };
    action(0,Add,"shelf.new",[edit]{edit(true,false);},!input_error);
    action(1,Duplicate,"shelf.duplicate",[this,item,tag]{
        shelf_drop(item,orb_group(tag,item.tool),end_of_list,true);
    },!rows.empty() && !input_error);
    action(2,Folder,"shelf.import",[this,tag]{import_brushes(tag);},brush_book.ready && !input_error);
    action(3,Pencil,"shelf.rename",[edit]{edit(false,false);},!rows.empty() && !input_error);
    action(4,Settings,"shelf.details",[this,item]{
        if(tool_choice(item.tool,item.slot)) {
            choose_tool(item.tool,item.slot);
            open_shelf(true);
        } else open_slot_editor(item);
    },!rows.empty());
    action(5,Remove,"shelf.remove",[edit]{edit(false,true);},!item.slot.empty() && !input_error);
}
} // namespace retas::studio
