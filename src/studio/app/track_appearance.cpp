#include "app.hpp"
#include "retas/native_preference_host.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
using ui::Id;
using ui::Input;
using ui::Kind;
using ui::Rect;
using ui::Widget;
using ui::Color;
using ui::Align;

Rect place(Rect bounds, Rect origin, float content_height) {
    bounds=bounds.inset(7);
    const float width=std::min(510.f,bounds.w);
    const float height=std::min(content_height,bounds.h);
    const float x=origin.x+origin.w-width;
    const float above=origin.y-bounds.y-6;
    const float below=bounds.y+bounds.h-origin.y-origin.h-6;
    const float y=below>=height || below>above ? origin.y+origin.h+6 : origin.y-height-6;
    return {std::clamp(x,bounds.x,std::max(bounds.x,bounds.x+bounds.w-width)),
            std::clamp(y,bounds.y,std::max(bounds.y,bounds.y+bounds.h-height)),width,height};
}

std::string track_label(const ScoreLayer& layer, const Project& project, std::size_t row) {
    try {
        auto label=decode_native_preference_text(layer.name,project.encoding());
        if (!label.empty()) return label;
    } catch (const std::exception&) {}
    return std::to_string(row+1);
}

std::string shade_name(unsigned color) {
    std::string result="#000000";
    for (int i=0;i<6;++i) result[6-i]="0123456789ABCDEF"[(color>>(4*i))&15];
    return result;
}
} // namespace

const TrackMix& App::track_appearances() const {
    return track_mix ? *track_mix : home.preview(project.source_path());
}

void App::invalidate_tracks(bool save) {
    if (scene().contains(Canvas)) scene().invalidate(Canvas);
    if (save) {
        rebuild=true;
        if (track_mix) home.save_preview(project.source_path(),*track_mix);
    }
}

void App::update_track(const TrackKey& key, const TrackAppearance& value, bool save) {
    if (!track_popover || track_popover->serial!=project_serial || key.bank!=bank) return;
    if (!track_mix) track_mix=home.preview(project.source_path());
    if (value==TrackAppearance{}) track_mix->erase(key);
    else (*track_mix)[key]=value;
    invalidate_tracks(save);
}

void App::track_preview_button(Id parent, Rect b) {
    const auto view=panels.building;
    const auto local=view ? TrackDisplay : TrackDisplayInSettings;
    const bool custom=std::ranges::any_of(track_appearances(),[this](const auto& row) {
        return row.first.bank==bank;
    });
    icon(local,parent,b,Glyph::Layers,tr("mix.title"),[this,view,local] {
        const auto button=view ? panels.control(view,local).value_or(0) : Id(local);
        if (!project.sheet() || !scene().contains(button)) return;
        track_popover=TrackPopover{view,!view,bank,project_serial,scene().bounds(button)};
        rebuild=true;
    },custom || (track_popover && track_popover->view==view),!motion,17);
}

void App::track_preview_panel() {
    auto& panel=*track_popover;
    auto& scene_ref=scene();
    const auto close=[this] {
        track_popover.reset();
        rebuild=true;
    };
    if (!project.sheet() || home.visible || motion || project_serial!=panel.serial || bank!=panel.bank ||
        (panel.from_settings && !timing_options)) {
        close();
        return;
    }

    Id surface{};
    if (!panel.from_settings) {
        const auto anchor=panels.control(panel.view,TrackDisplay);
        if (!anchor || !scene_ref.contains(*anchor)) { close(); return; }
        surface=scene_ref.surface_of(*anchor);
        panel.origin=scene_ref.bounds(*anchor);
    }
    Rect available=surface ? scene_ref.viewport(surface) : liquid.walls;
    if (surface && (available.w<352 || available.h<208)) {
        // A narrow detached rail cannot host the inspector. Translate
        // the anchor to the main surface instead of clipping the controls.
        if (auto it=panels.detached.find(surface); it!=panels.detached.end()) {
            panel.origin.x+=it->second.x;
            panel.origin.y+=it->second.y;
        }
        available=liquid.walls;
        surface=0;
    }
    if (available.w<340 || available.h<180) { close(); return; }
    const auto& rows=layers(project.sheet()->data(),bank);
    if (panel.swatches && *panel.swatches>=rows.size()) panel.swatches.reset();
    const bool narrow=available.w<460;
    const float row_h=narrow ? 76 : 44;
    constexpr float header=90, footer=38, colors=43;
    const auto content=rows.size()*row_h+(panel.swatches ? colors : 0);
    auto box=place(available,panel.origin,header+footer+std::min(content,8*row_h));
    const auto width=box.w;
    Widget pop{TrackFlyout,0,Kind::Modal,box,80};
    pop.surface=surface;
    pop.plain=true;
    pop.radius=16;
    pop.translucent=preferences_.placement!=GlassPlacement::Off;
    if (pop.translucent)
        pop.paint=[this](auto& p,Rect area) {
            // Keep the small readouts legible where the edge of white paper
            // crosses the dark workspace, without tinting the drawing.
            auto base=ui::palette(scene().theme()).panel;
            base.a=.58f;
            p.box(area.inset(1),base,15);
        };
    pop.on_event=[close,box](auto&,Id,const ui::Event& e) {
        if (e.type==Input::Dismiss || (e.type==Input::Down && !box.contains(e.position))) close();
    };
    put(std::move(pop));
    const auto& mix=track_appearances();
    const bool custom=std::ranges::any_of(mix,[this](const auto& row){return row.first.bank==bank;});
    label(TrackFlyoutTitle,TrackFlyout,{16,8,width-107,30},tr("mix.title"),16);
    icon(TrackFlyoutReset,TrackFlyout,{width-80,6,34,34},Glyph::Reset,tr("mix.reset"),[this] {
        if (!track_mix) track_mix=home.preview(project.source_path());
        std::erase_if(*track_mix,[this](const auto& item) {return item.first.bank==bank;});
        track_popover->swatches.reset();
        invalidate_tracks(true);
    },false,custom,17);
    icon(TrackFlyoutClose,TrackFlyout,{width-42,6,34,34},Glyph::Close,tr("dialogs.done"),close);
    const auto all=preferences_.all_tracks;
    button(TrackFlyoutAll,TrackFlyout,{12,45,103,32},tr(all ? "track.all" : "track.solo"),
           [this]{change_tracks(!preferences_.all_tracks,preferences_.background_opacity,true);},
           all,true,tr("track.edit"));

    // Repaint the artwork during the drag. Commit a single preference
    // update on release, or put back the captured value on cancellation.
    auto level=[&](Id slider, Id parent, Rect b, unsigned initial, std::string title,
                   auto setter, bool enabled=true) {
        Widget bar{slider,parent,Kind::Slider,{b.x,b.y,b.w-47,b.h}};
        bar.maximum=100;
        bar.value=initial;
        bar.enabled=enabled;
        bar.accessible_name=bar.tip=std::move(title);
        bar.on_event=[setter,initial](auto& s,Id id,const ui::Event& e) mutable {
            if(e.type!=Input::Change && e.type!=Input::Up && e.type!=Input::Cancel) return;
            auto percent=e.type==Input::Cancel ? initial : unsigned(std::clamp(std::lround(s.get(id).value),0l,100l));
            s.set_value(id,percent);
            s.set_text(id+1,std::to_string(percent)+"%");
            setter(percent,e.type==Input::Up || (e.type==Input::Change && !s.captured()));
        };
        put(std::move(bar));
        label(slider+1,parent,{b.x+b.w-46,b.y,46,b.h},std::to_string(initial)+"%",12,Align::Center);
    };
    level(TrackFlyoutMaster,TrackFlyout,{125,44,width-135,34},preferences_.background_opacity,
          tr("track.alpha"),[this](unsigned v,bool done) {
              preferences_.background_opacity=v;
              sync_text(20603,std::to_string(v)+"%");
              sync_value(20602,v);
              if (done) change_tracks(true,v,true);
              else if (scene().contains(Canvas)) scene().invalidate(Canvas);
          },all);

    const auto height=box.h-header-footer;
    const bool scroll=content>height;
    const auto list_w=width-16;
    const float w=list_w-(scroll?16:0);
    put({TrackFlyoutScroll,TrackFlyout,Kind::Group,{8,header,list_w,height}});
    label(TrackFlyoutHint,TrackFlyout,{10,box.h-footer+2,width-20,footer-5},
          tr(!all?"mix.solo_hint":narrow?"mix.short_hint":"mix.hint"),11,Align::Center);

    auto swatch=[this](Id id,Rect r,unsigned color,bool picked,std::string title,auto action) {
        Widget chip{id,TrackFlyoutScroll,Kind::Button,r};
        chip.plain=true;
        chip.accessible_name=chip.tip=std::move(title);
        chip.paint=[this,color,picked](auto& p,Rect b) {
            const auto theme=ui::palette(scene().theme());
            auto c=b.inset(6);
            p.box(c,Color::rgb(color),c.h/2,picked?theme.accent:theme.secondary,picked?2:1);
        };
        chip.on_event=[action](auto&,Id,const auto& e) mutable {if(e.type==Input::Action)action();};
        put(std::move(chip));
    };
    float y{};
    constexpr std::array modes{"mix.full","mix.mono","mix.half"};
    for (std::size_t i=0;i<rows.size();++i) {
        const auto key=track_key(bank,rows,i);
        const auto id=TrackFlyoutRow+i*TrackFlyoutStride;
        const auto title=track_label(rows[i],project,i);
        const auto found=mix.find(key);
        auto style=found==mix.end()?TrackAppearance{}:found->second;
        const bool authored=rows[i].field!=0;
        const bool show=style.visible.value_or(authored);
        const auto color=style.tint.value_or(ink_colors[ink_index]&0xffffffu);
        const float name_width=narrow?100.f:78.f;
        const auto action_y=narrow?y+37:y+3;
        const float mode_start=narrow?36.f:w-194;
        Widget label{id,TrackFlyoutScroll,Kind::Canvas,{36,y+3,name_width,33}};
        label.tip=title+(track==i?" · "+tr("mix.current"):"");
        label.paint=[this,title,active=track==i,show](auto& p,Rect b) {
            const auto c=ui::palette(scene().theme());
            if (active) {
                p.box(b,c.hover,8);
                glyph(p,{b.x+1,b.y,22,b.h},Glyph::Pen,c.accent,14);
                b.x+=22; b.w-=22;
            }
            p.text(b.inset(3),title,show||active?c.ink:c.secondary,13,Align::Left);
        };
        put(std::move(label));
        icon(id+1,TrackFlyoutScroll,{0,y+2,35,35},show?Glyph::Eye:Glyph::EyeOff,
             title+" · "+tr(show?"mix.hide":"mix.show"),
             [this,key,style,show,authored]() mutable {
                 if (show!=authored) style.visible.reset();
                 else style.visible=!show;
                 update_track(key,style,true);
             },false,true,17);
        const auto start=39+name_width;
        level(id+2,TrackFlyoutScroll,{start,y+2,(narrow?w:mode_start-3)-start,35},style.opacity,
              title+" · "+tr("mix.opacity"),[this,key,style](unsigned v,bool done) mutable {
                  style.opacity=v;
                  update_track(key,style,done);
              });
        const float step=(w-mode_start-37)/3;
        for (std::size_t n=0;n<modes.size();++n) {
            auto mode=PreviewReferenceMode(n);
            button(id+4+n,TrackFlyoutScroll,{mode_start+step*n,action_y,step-2,33},tr(modes[n]),
                   [this,key,style,mode]() mutable {
                       style.mode=mode;
                       if (mode!=PreviewReferenceMode::Color && !style.tint) style.tint=ink_colors[ink_index]&0xffffffu;
                       update_track(key,style,true);
                   },style.mode==mode,true,title+" · "+tr(modes[n]));
        }
        swatch(id+7,{w-35,action_y,34,34},color,panel.swatches==i,
               title+" · "+tr("mix.tint")+" "+shade_name(color),[this,i]{
            auto& panel=*track_popover;
            if (panel.swatches==i) panel.swatches.reset();
            else { panel.swatches=i; panel.reveal=true; }
            rebuild=true;
        });
        y+=row_h;
        if (panel.swatches!=i) continue;

        auto apply=[this,key,style](unsigned tint) mutable {
            style.tint=tint&0xffffffu;
            if (style.mode==PreviewReferenceMode::Color) style.mode=PreviewReferenceMode::Monotone;
            update_track(key,style,true);
        };
        constexpr std::array chips{0x000000u,0xff0000u,0x00a857u,0x0000ffu,0xff00ffu,0xffb500u,0x00b8d9u};
        auto step_color=std::min(39.f,(w-86)/chips.size());
        for (std::size_t n=0;n<chips.size();++n) {
            auto ink=chips[n];
            swatch(TrackFlyoutSwatches+n,{4+step_color*n,y,step_color,34},ink,style.tint==ink,
                   title+" · "+shade_name(ink),[apply,ink]() mutable {apply(ink);});
        }
        const auto x=6+step_color*chips.size();
        button(TrackFlyoutSwatches+chips.size(),TrackFlyoutScroll,{x,y,w-x-2,33},tr("mix.ink"),
               [this,apply]() mutable {apply(ink_colors[ink_index]);},false,true,tr("mix.ink_hint"));
        y+=colors;
        if (panel.reveal) {
            panel.scroll=std::clamp(panel.scroll,y-height,std::max(y-height,y-row_h-colors));
            panel.reveal=false;
        }
    }
    scene_ref.set_vertical_scroll(TrackFlyoutScroll,content,panel.scroll,row_h);
}
} // namespace retas::studio
