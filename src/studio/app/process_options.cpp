#include "app.hpp"
#include "eraser_options.hpp"
#include "../render/warp_gpu.hpp"
#include <algorithm>
#include <cmath>
namespace retas::studio {
namespace {
// A recipe chooses an algorithm and initial values. Several legacy IDs only
// differ in the initial reference scope or gesture and share one operation.
Output operation(Output out) {
    if(out==Output::FillAll)return Output::Fill;
    if(out==Output::SelectAll)return Output::Select;
    // Named erasers retain their shortcuts and defaults. Pressure, tip,
    // vector cutting method and reach are options of the same operation.
    if(out==Output::ToIntersection || out==Output::EraseAll ||
       out==Output::HardErase || out==Output::SoftErase)return Output::Erase;
    return out;
}
const char* family_name(const ToolRecipe& entry) {
    if(entry.output==Output::EraseClosed)return "shelf.erase";
    using enum Tool;
    switch(entry.tool) {
    case Pen:case Ink:case Brush:case Pencil:case Dot:return "shelf.draw";
    case Eraser:return "shelf.erase";
    case FillRegion:case Dust:case Bucket:return "shelf.fill";
    case SelectRegion:case Lasso:case Wand:case Trace:case Rectangle:case SelectLine:return "shelf.select";
    case Liquify:return "studioTools.liquify";
    case Mix:return "studioTools.mix";
    case Gradient:return "studioTools.gradient";
    case Ruler:return "shelf.ruler";
    case Redraw:case Width:case Smooth:case Push:case Inspect:case Join:return "shelf.correction";
    case Shape:case Line:case Curve:case Polyline:case Figure:case Comic:case Effects:return "studioTools.figures";
    case Move:case LightMove:case Transform:case Object:return "shelf.move";
    case Rotate:case Zoom:case Hand:return "shelf.view";
    case Dropper:case LayerPick:return "shelf.pick";
    case Text:return "key_manager.text";
    case Clone:return "studioTools.clone";
    }
    return "shelf.other";
}
std::string operation_name(const ToolRecipe& entry) {
    switch(operation(entry.output)) {
    case Output::Erase:return tr("studioTools.output.erase");
    case Output::Select:return tr("studioTools.method.select");
    case Output::Outline:return tr("studioTools.method.outline");
    case Output::Fill:return tr("studioTools.method.fill");
    case Output::Pixel:return tr("studioTools.method.pixel");
    case Output::Enclose:return tr("studioTools.method.enclose");
    case Output::Underpaint:return tr("studioTools.method.underpaint");
    case Output::Balloon:return tr("studioTools.method.balloon");
    case Output::Clean:return tr("studioTools.method.clean");
    case Output::Frame:return tr("studioTools.method.frame");
    default:return display_title(entry.title);
    }
}
} // namespace
ProcessSettings App::process_for(Tool tool) const {
    const auto* current=keys.slot(contact_subtool);
    if (!current || current->target()!=tool) current=keys.slot(keys.current(tool));
    if (!current || !current->output()) return {};
    auto process=current->options.process;
    if (options.physical_width && project.active_id() && process.diameter>0) {
        const double px=process.millimeters*owner_dpi()/25.4;
        if (std::isfinite(px)) process.diameter=int(std::clamp(std::round(px),1.,double(INT_MAX)));
    }
    return process;
}

Tool App::routing_controls(Tool family,float w,float& y,ui::Id draft_parent) {
    using ui::Id;
    const bool draft=draft_parent!=0;
    const auto host=draft?draft_parent:PropertyBody;
    const auto base=draft?25810u:25510u;
    auto& profile=draft?key_editor->profile:keys;
    auto& live=draft?key_editor->tool_options:options;
    const auto key=draft?key_editor->editing_subtool:std::string(profile.current(family));
    const auto* slot=profile.slot(key);
    const auto* original=slot?slot->original():native_output(family);
    if(!original || (!slot && family==Tool::Ink))return family;
    const auto* current=slot?slot->output():original;
    auto form=slot?slot->options.process.input:original->input;
    if(!slot && current->output==Output::NativeTool)form=profile.native_input(family,form,live);
    std::vector<const ToolRecipe*> outputs;
    if(original->output==Output::NativeTool && !line_correction(original->tool))outputs.push_back(original);
    // Each line correction owns different settings, although all four
    // dispatch to the original vector engine.
    for(Tool t:{Tool::Width,Tool::Join,Tool::Smooth,Tool::Push})outputs.push_back(native_output(t));
    for(auto list:{direct_outputs(),recipes(),view_outputs()})for(const auto& item:list) {
        auto existing=std::ranges::find(outputs,operation(item.output),[](auto* i){return operation(i->output);});
        if(existing==outputs.end())outputs.push_back(&item);
        else if(&item==current || (&item==original && (*existing)!=current))*existing=&item;
    }
    auto choice=[&](Id id,const char* title,std::vector<std::string> items,std::size_t n,auto fn) {
        const auto side=std::min(w*.34f,83.f);
        label(id+20,host,{13,y,side-3,30},tr(title),12);
        ui::Widget control{id,host,ui::Kind::Dropdown,{12+side,y,w-side,30}};
        control.accessible_name=tr(title);
        control.flip_choices=true;
        control.items=std::move(items);
        control.value=double(n);
        control.on_event=[fn=std::move(fn)](auto& scene,Id widget,const auto& e) {
            if(e.type==ui::Input::Change)fn(std::size_t(scene.get(widget).value));
        };
        put(std::move(control));
        y+=35;
    };
    auto set=[this,key,family,draft](const ToolRecipe* output,Form form,bool restore=false) {
        if(gesture || helper_drag || (draft && !key_editor))return;
        auto& profile=draft?key_editor->profile:keys;
        auto& live=draft?key_editor->tool_options:options;
        if(draft ? key_editor->editing_subtool!=key : profile.current(family)!=key)return;
        auto* slot=key.empty()?profile.ensure_slot(family,live):profile.edit_slot(key);
        if(!slot || slot->tool!=family)return;
        if(!draft)profile.store_tools(live);
        if(output->output==Output::NativeTool) {
            output=native_alternate(output->tool,form);
            if(!output)return;
        }
        const bool first=slot->output()!=output && !slot->stored.contains(output->id);
        if(first && line_correction(output->tool))profile.init_correction(*slot,output->tool,live);
        if(restore)slot->restore_output();
        else slot->configure(*output,form);
        if(first && output->tool==Tool::SelectRegion && (family==Tool::Rectangle ||
                family==Tool::Lasso || family==Tool::Wand || family==Tool::Trace)) {
            auto& p=slot->options.process;
            p.combine=profile.wand.create_type;
            p.tolerance=profile.wand.color_margin;
            p.gap=profile.wand.close_gap_on?profile.wand.close_gap_px:0;
            p.diameter=profile.trace.width_px;
            p.millimeters=profile.trace.width_mm;
            p.pressure=profile.trace.pressure_on;
        }
        if(first && output->tool==Tool::Figure && (family==Tool::Line || family==Tool::Curve ||
              family==Tool::Shape || family==Tool::Polyline)) {
            slot->options.process.diameter=profile.line.pen_width_px;
            slot->options.process.millimeters=profile.line.pen_width_mm;
        }
        if(output->tool==Tool::Ink && !slot->owns_tip() && slot->material.empty()) {
            if(auto* source=profile.slot(profile.current(Tool::Ink));source && source->options.ink_style)
                slot->bind_material(*source);
        }
        if(draft) {
            key_editor->editing_subtool=slot->id;
            key_editor->edited_slots.insert(slot->id);
            key_editor->dirty=true;
        } else {
            cancel_helpers();
            profile.project(slot->id,live);
        }
        rebuild=true;
    };
    struct Family {
        std::string_view name;
        std::vector<const ToolRecipe*> modes;
    };
    std::vector<Family> families;
    std::size_t which=0;
    for(auto* method:outputs) {
        const auto name=std::string_view(family_name(*method));
        auto group=std::ranges::find(families,name,&Family::name);
        if(group==families.end()){
            families.push_back({name,{}});
            group=std::prev(families.end());
        }
        if(method==current)which=std::size_t(group-families.begin());
        group->modes.push_back(method);
    }
    auto route=[this,key,set,form,draft](const ToolRecipe* out) {
        if(!out || (draft && !key_editor))return;
        auto* item=(draft?key_editor->profile:keys).slot(key);
        auto next=out->output==Output::Bezier?Form::Cubic:form;
        if(item)if(auto i=item->stored.find(out->id);i!=item->stored.end())next=i->second.input;
        if(!accepts_input(*out,next)) {
            next=out->input;
            if(draft)key_editor->hint=tr("studioTools.match");else message(tr("studioTools.match"));
        }
        set(out,next);
    };
    std::vector<std::string> names;
    std::vector<const ToolRecipe*> defaults;
    const auto category=families.at(which).name;
    for(auto& family:families) {
        names.push_back(tr(family.name));
        const auto* first=family.modes.front();
        if(family.name==category)first=current;
        else if(slot) {
            // Prefer this slot's own last configuration to a catalogue
            // default, including imported closed-region fills.
            if(auto* initial=slot->registered();initial && family_name(*initial)==family.name)
                first=initial;
            else for(auto* method:family.modes)
                if(slot->stored.contains(method->id)){first=method;break;}
        }
        defaults.push_back(first);
    }
    choice(base,"studioTools.output",std::move(names),which,[route,defaults=std::move(defaults)](auto n){
        if(n<defaults.size())route(defaults[n]);
    });
    auto modes=std::move(families.at(which).modes);
    if(modes.size()>1) {
        names.clear();
        auto selected=std::size_t{};
        for(auto* output:modes){
            if(output==current)selected=names.size();
            names.push_back(operation_name(*output));
        }
        auto label=category=="shelf.fill"?"shelf.fillMode":category=="shelf.draw"?"shelf.tip":
                   category=="shelf.select"?"shelf.selectionMode":"shelf.variant";
        choice(draft?26671:26670,label,std::move(names),selected,[route,modes=std::move(modes)](auto n){
            if(n<modes.size())route(modes[n]);
        });
    }
    auto inputs=compatible_inputs(*current);
    names.clear();
    std::size_t chosen=0;
    for(auto item:inputs) {
        if(item==form)chosen=names.size();
        if(item==Form::Drag && (current->tool==Tool::Inspect || current->tool==Tool::SelectLine))
            names.push_back(tr("pointEntry.release"));
        else if(item==Form::Line && (current->output==Output::GuideOval || current->output==Output::Concentric))
            names.push_back(tr("pointEntry.compass"));
        else if(item==Form::Box && current->output==Output::PlaceText)
            names.push_back(tr("pointEntry.textBox"));
        else names.push_back(tr(input_name(item)));
    }
    choice(base+1,"studioTools.source",std::move(names),chosen,[set,current,inputs](std::size_t n) {
        if(n<inputs.size())set(current,inputs[n]);
    });
    if(placed_gesture(current->tool,form)) {
        const auto enabled=!slot || slot->options.process.point_input;
        button(draft?25981:25980,host,{12,y,w,30},tr("pointEntry.point"),[this,draft,key,family,enabled]{
            if(helper_drag || gesture || (draft && !key_editor))return;
            auto& profile=draft?key_editor->profile:keys;
            if(draft ? key_editor->editing_subtool!=key : profile.current(family)!=key)return;
            auto* selected=key.empty()?profile.ensure_slot(family,draft?key_editor->tool_options:options):
                                       profile.edit_slot(key);
            if(!selected)return;
            selected->options.process.point_input=!enabled;
            if(draft) {
                key_editor->editing_subtool=selected->id;
                key_editor->edited_slots.insert(selected->id);
                key_editor->dirty=true;
            } else {
                cancel_helpers();
                queue_input_settings();
            }
            rebuild=true;
        },enabled,true,tr("pointEntry.mode"));
        y+=35;
    }
    const auto initial=slot?slot->registered():original;
    const auto initial_form=slot?slot->initial_form():original->input;
    const auto changed=initial!=current || form!=initial_form ||
        (slot && placed_gesture(current->tool,form) && slot->registered_points!=slot->options.process.point_input);
    if(draft || changed) {
        button(base+2,host,{12,y,w,30},tr("studioTools.restore"),[initial,initial_form,set] {
            set(initial,initial_form,true);
        },false,changed);
        y+=35;
    }
    return current->tool;
}

void App::process_options(Tool group,float w,float& y) {
    using ui::Id;
    const auto key=std::string(keys.current(group));
    auto* slot=keys.slot(key);
    if (!slot) return;
    const auto tool=slot->target();
    const auto cfg=slot->options.process;
    const auto route=cfg.output;
    const auto form=cfg.input;
    const bool region=tool==Tool::SelectRegion || tool==Tool::FillRegion;
    const bool figure=tool==Tool::Figure || tool==Tool::Effects || tool==Tool::Comic;
    const bool brush=form==Form::Brush;
    const bool painting=tool==Tool::Dot || tool==Tool::FillRegion || tool==Tool::Gradient;
    Id counter=25400;
    auto row=[&](const char* name,std::string value) {
        const auto side=std::min(w*.46f,102.f);
        label(counter++,PropertyBody,{13,y,side,24},tr(name),12);
        label(counter++,PropertyBody,{13+side,y,w-side-2,24},std::move(value),12,ui::Align::Right);
        y+=25;
    };
    auto toggle=[&](const char* title,bool ProcessSettings::*field) {
        property_key(title);
        button(counter++,PropertyBody,{12,y,w,31},tr(title),[this,key,field] {
            if (auto s=keys.edit_slot(key)) {
                auto& value=s->options.process.*field;
                value=!value;
                rebuild=true;
            }
        },cfg.*field);
        y+=36;
    };
    auto number=[&](const char* title,unsigned ProcessSettings::*field,unsigned lo,unsigned hi,bool percent=false) {
        property_key(title);
        const auto id=counter++;
        auto text=[label=tr(title),percent](unsigned n){return label+"    "+std::to_string(n)+(percent?"%":"");};
        label(id,PropertyBody,{13,y,w-4,22},text(cfg.*field),13);
        slider(counter++,PropertyBody,{12,y+21,w,24},lo,hi,cfg.*field,[this,id,key,field,text](double n) {
            if (auto s=keys.edit_slot(key)) {
                s->options.process.*field=unsigned(std::lround(n));
                if (scene().contains(id)) scene().set_text(id,text(s->options.process.*field));
                rebuild=true;
            }
        });
        y+=49;
    };
    if(cfg.area!=AreaRule::Direct)property_group("shelf.closed");
    if(cfg.area!=AreaRule::Direct)
        row("studioTools.range",tr(cfg.area==AreaRule::Enclosed?"studioTools.fillRegion.closed":"studioTools.fillRegion.dust"));
    y+=6;
    if(tool==Tool::Gradient || contours(route)){
        property_group("studioTools.gradient");
        gradient_options(key,w,y);
    }
    property_group("shelf.render");
    if(tool==Tool::Ink) {
        std::vector<std::string> names,materials;
        auto index=std::size_t{};
        auto selected=slot->material.empty()?keys.current(Tool::Ink):std::string_view(slot->material);
        if(auto* source=keys.slot(selected);!source || !source->options.ink_style) {
            names.push_back(tr("brush.no_preset"));materials.emplace_back();
        }
        for(auto& item:keys.subtools)if(item.owns_tip() && item.options.ink_style) {
            if(item.id==selected)index=names.size();
            names.push_back(display_title(item.title));materials.push_back(item.id);
        }
        label(25563,PropertyBody,{13,y,w-4,22},tr("studioTools.boundBrush"),13);y+=24;
        dropdown(25564,PropertyBody,{12,y,w,32},std::move(names),index,[this,key,materials](auto n) {
            if(auto* slot=keys.edit_slot(key))
                if(auto* material=keys.slot(materials.at(n)))slot->bind_material(*material);
            rebuild=true;
        },true);
        y+=38;
        if(!slot->material.empty() && slot->options.ink_style) {
            auto scale=paper.empty()?1.:double(paper.w)/project.active().document->data.base.width();
            auto width=brush_width(group,scale);
            auto text=[label=tr("studioTools.radius")](double px) {
                return label+"   "+std::to_string(int(std::lround(px)))+" px";
            };
            label(25491,PropertyBody,{13,y,w,22},text(width),13);
            slider(25492,PropertyBody,{12,y+21,w,25},.1,std::max(2048.,width),width,
                [this,group,scale,text](double px){
                    set_brush_width(group,px,scale);
                    sync_text(25491,text(brush_width(group,scale)));rebuild=true;
                });
            y+=50;
            if(slot->material_size>0) {
                button(25565,PropertyBody,{12,y,w,31},tr("studioTools.resetSize"),[this,key]{
                    if(auto *s=keys.edit_slot(key))if(auto* source=keys.slot(s->material);source && source->options.ink_style){
                        s->material_size=0;s->bind_material(*source);cursor_dirty=rebuild=true;
                    }
                });
                y+=36;
            }
        }
    }
    if (tool!=Tool::Pencil && tool!=Tool::Ink && ((brush && tool!=Tool::Ruler) || (region && (form==Form::Line || curve_input(form))) ||
        follows_trace(tool) || figure || route==Output::Magnetic || route==Output::Clean ||
        route==Output::Particles)) {
        const bool metric=options.physical_width;
        auto title=tr("studioTools.radius")+"    ";
        auto value=[metric,title](const ProcessSettings& p) {
            return title+(metric?std::to_string(int(std::round(p.millimeters*10))/10)+"."+
                                   std::to_string(int(std::round(p.millimeters*10))%10)+" mm":
                                  std::to_string(p.diameter)+" px");
        };
        label(25491,PropertyBody,{13,y,w,22},value(cfg),13);
        slider(25492,PropertyBody,{12,y+21,w,25},metric?.1:1.,metric?260.:2048.,
               metric?cfg.millimeters:cfg.diameter,[this,key,value,metric](double n) {
            if (auto s=keys.edit_slot(key)) {
                auto& cfg=s->options.process;
                if(metric)cfg.millimeters=std::round(n*10)/10;
                else cfg.diameter=int(std::lround(n));
                preview_brush_size();
                if(scene().contains(25491))scene().set_text(25491,value(cfg));
                rebuild=true;
            }
        });
        y+=50;
    }
    if(tool==Tool::Pen || tool==Tool::Brush || tool==Tool::Eraser)
        toggle("studioTools.pressure",&ProcessSettings::pressure);
    if(tool==Tool::Eraser)eraser_controls(*this,*slot,w,y);
    if (tool==Tool::Mix || tool==Tool::Liquify) {
        number("studioTools.power",&ProcessSettings::strength,0,100,true);
        number("studioTools.hardness",&ProcessSettings::hardness,0,100,true);
        toggle("studioTools.pressure",&ProcessSettings::pressure);
    }
    if (tool==Tool::Liquify) {
        dropdown(25481,PropertyBody,{12,y,w,32},{tr("studioTools.current"),tr("studioTools.currentLayer"),
            tr("area.checked"),tr("studioTools.allEditable")},!checked_art().empty() && cfg.scope!=3?2:cfg.scope,
            [this,key](auto n){
                if(n<2)reset_art_checks();
                if(auto s=keys.edit_slot(key))s->options.process.scope=unsigned(n);
                rebuild=true;
            });
        y+=37;
        dropdown(25479,PropertyBody,{12,y,w,32},{tr("area.inside"),tr("area.full")},cfg.whole_canvas,
            [this,key](auto n){if(auto s=keys.edit_slot(key))s->options.process.whole_canvas=bool(n);});
        y+=37;
        dropdown(25482,PropertyBody,{12,y,w,32},{tr("studioTools.grid1"),tr("studioTools.grid2"),tr("studioTools.grid4")},
            cfg.detail==1?0:cfg.detail==2?1:2,
            [this,key](auto n){if(auto s=keys.edit_slot(key))s->options.process.detail=1u<<n;});
        y+=37;
        toggle("studioTools.dragged",&ProcessSettings::dragged_only);
        toggle("studioTools.aa",&ProcessSettings::anti_alias);
        if(WarpSampler::available() && cfg.anti_alias && !cfg.dragged_only) {
            dropdown(25548,PropertyBody,{12,y,w,32},{tr("studioTools.adaptive"),
                tr("studioTools.gpu"),tr("studioTools.cpu")},!cfg.gpu?2:cfg.automatic?0:1,[this,key](auto n) {
                if(auto* s=keys.edit_slot(key)){
                    s->options.process.gpu=n!=2;s->options.process.automatic=n==0;
                    if(n!=2)strokes.warm_liquify();
                }
            });
            y+=37;
        }
        toggle("studioTools.threads",&ProcessSettings::parallel);
    }
    if (tool==Tool::Clone) {
        bool selected=clone_origins.contains(project.active_id());
        button(25487,PropertyBody,{12,y,w,32},tr(selected?"studioTools.stampReady":"studioTools.stampSource"),
               [this]{clone_origins.erase(project.active_id());clone_anchors.erase(project.active_id());message(tr("studioTools.pickSource"));rebuild=true;},selected);
        y+=37;
        number("studioTools.hardness",&ProcessSettings::hardness,0,100,true);
        toggle("studioTools.aa",&ProcessSettings::anti_alias);
    }
    if (tool==Tool::SelectRegion) {
        dropdown(25483,PropertyBody,{12,y,w,31},{tr("selection.replace"),tr("selection.add"),
                 tr("selection.subtract"),tr("selection.intersect")},cfg.combine,[this,key](auto n) {
            if (auto s=keys.edit_slot(key)) s->options.process.combine=unsigned(n);
        });
        y+=36;
    }
    if (region && (form==Form::Flood || cfg.area!=AreaRule::Direct || route==Output::Magnetic || contours(route))) {
        property_group("shelf.refs");
        toggle("studioTools.layer",&ProcessSettings::all_layers);
        if(cfg.all_layers) {
            dropdown(25540,PropertyBody,{12,y,w,32},{tr("studioTools.allSources"),tr("studioTools.references"),
                    tr("studioTools.checked"),tr("studioTools.group")},unsigned(cfg.source),[this,key](auto n) {
                if(auto s=keys.edit_slot(key))s->options.process.source=FillSource(n);
                rebuild=true;
            });y+=36;
            toggle("studioTools.omitSelf",&ProcessSettings::omit_self);
            toggle("studioTools.omitLocked",&ProcessSettings::omit_locked);
            toggle("studioTools.omitDraft",&ProcessSettings::omit_draft);
            toggle("studioTools.omitPaper",&ProcessSettings::omit_paper);
            toggle("studioTools.omitText",&ProcessSettings::omit_text);
            toggle("brush.centerLimit",&ProcessSettings::centerline);
        }
        property_group(cfg.area==AreaRule::Enclosed?"shelf.closed":"shelf.render");
        if(cfg.area==AreaRule::Enclosed) {
            label(25541,PropertyBody,{13,y,w-4,22},tr("studioTools.target"),13);y+=24;
            std::vector<std::string> names;
            for(int i=0;i<10;++i)names.push_back(tr("studioTools.target."+std::to_string(i)));
            dropdown(25542,PropertyBody,{12,y,w,32},names,unsigned(cfg.closed),[this,key](auto n){
                if(auto s=keys.edit_slot(key))s->options.process.closed=ClosedTarget(n);
                rebuild=true;
            });y+=36;
            toggle("studioTools.border",&ProcessSettings::image_border);
            toggle("studioTools.aa",&ProcessSettings::anti_alias);
        }
        if(form==Form::Flood)toggle("studioTools.contiguous",&ProcessSettings::contiguous);
        if(cfg.area==AreaRule::Enclosed || form==Form::Flood) {
            auto scale=[label=tr("studioTools.grow")](int v){return label+"   "+std::to_string(v)+" px";};
            label(25543,PropertyBody,{13,y,w-4,22},scale(cfg.grow),13);
            slider(25544,PropertyBody,{12,y+21,w,25},-64,64,cfg.grow,[this,scale,key](double v){
                if(auto s=keys.edit_slot(key)){
                    auto& grow=s->options.process.grow;
                    grow=int(std::lround(v));sync_text(25543,scale(grow));rebuild=true;
                }
            });y+=50;
            dropdown(25545,PropertyBody,{12,y,w,32},{tr("studioTools.square"),tr("studioTools.round"),
                    tr("studioTools.darkest")},cfg.corners,[this,key](auto n){
                if(auto s=keys.edit_slot(key))s->options.process.corners=unsigned(n);
            });y+=36;
        }
        if (route!=Output::Magnetic) {
            auto tolerance=[label=tr("studioTools.tolerance")](unsigned n) {
                return label+"   "+std::to_string(std::lround(n*100./255))+"%";
            };
            label(25546,PropertyBody,{13,y,w-4,22},tolerance(cfg.tolerance),13);
            slider(25547,PropertyBody,{12,y+21,w,24},0,100,cfg.tolerance*100./255,[this,key,tolerance](double n) {
                if(auto s=keys.edit_slot(key)) {
                    auto& v=s->options.process.tolerance;
                    v=unsigned(std::lround(n*255/100));
                    sync_text(25546,tolerance(v));rebuild=true;
                }
            });y+=49;
            toggle("studioTools.connectivity",&ProcessSettings::diagonal);
            if ((form==Form::Flood && cfg.contiguous) || (cfg.area==AreaRule::Enclosed && cfg.closed!=ClosedTarget::Soft &&
                    cfg.closed!=ClosedTarget::Colors))number("studioTools.hole",&ProcessSettings::gap,0,64);
            if(cfg.gap && cfg.area==AreaRule::Enclosed && cfg.closed!=ClosedTarget::Soft &&
                    cfg.closed!=ClosedTarget::Colors)toggle("studioTools.narrow",&ProcessSettings::narrow);
        }
    }
    if (route==Output::Symmetry || tool==Tool::Effects || form==Form::Polygon)
        number(form==Form::Polygon?"studioTools.sides":"studioTools.copies",&ProcessSettings::copies,
               form==Form::Polygon?3:2,tool==Tool::Effects?256:32);
    if(tool==Tool::LayerPick && form!=Form::Point) {
        label(25497,PropertyBody,{12,y,w,42},tr("pointEntry.pickArea"),12);
        y+=46;
    }
    if (tool==Tool::Ruler) {
        const auto id=project.active_id();
        auto it=guides.find(id);
        button(25484,PropertyBody,{12,y,w,32},tr("studioTools.rulerSnap"),[this,id] {
            if(auto guide=guides.find(id);guide!=guides.end())guide->second.enabled=!guide->second.enabled;
            rebuild=true;
        },it!=guides.end() && it->second.enabled,it!=guides.end());
        y+=37;
        button(25485,PropertyBody,{12,y,w,32},tr("studioTools.clearRuler"),[this,id]{
            guides.erase(id);guide_start.reset();rebuild=true;
            if(scene().contains(Canvas))scene().invalidate(Canvas);
        },false,it!=guides.end());
        y+=37;
    }
    property_group("shelf.ink");
    if (tool==Tool::Pen || tool==Tool::Ink || tool==Tool::Brush)
        number("brush.opacity",&ProcessSettings::opacity,0,100,true);
    if (painting || tool==Tool::Clone || tool==Tool::Mix) {
        number("brush.opacity",&ProcessSettings::opacity,0,100,true);
        if(tool==Tool::FillRegion && route!=Output::EraseClosed && route!=Output::Clean)
            toggle("studioTools.erase",&ProcessSettings::erase);
        if (painting && tool!=Tool::Dot) {
            std::vector<std::string> names;
            for(int id:{0,2,8,14,16,15,1,7,11,5,21,22,3,9,4,18,17,19,20})
                names.push_back(tr("brush.blend."+std::to_string(id)));
            dropdown(25486,PropertyBody,{12,y,w,31},names,cfg.blend,[this,key](auto n){
                if(auto s=keys.edit_slot(key))s->options.process.blend=unsigned(n);
            },true);
            y+=36;
        }
    }
    property_group("shelf.ink");
    if(painting || figure || tool==Tool::Ink || tool==Tool::Pen || tool==Tool::Brush || tool==Tool::Pencil)swatches(w,y);
}
} // namespace retas::studio
