#pragma once
#include "preference_settings.hpp"
#include "sidebar_workspace.hpp"
#include <QApplication>
#include <QScreen>
#include <QScopeGuard>
#include <algorithm>

namespace paintman {
struct NativePalette {const char* panel;const char* owner;quint32 kind;};
inline constexpr NativePalette native_palette_owners[]{
    {"WINDOW_TOOL","ToolPalette",0x544f4f4c},{"WINDOW_TOOLOPTION","ToolOptionPalette",0x544c4f50},
    {"WINDOW_LAYER","LayerPalette",0x4c415950},{"WINDOW_PREVIEWER","Previewer",0x46504556},
    {"WINDOW_COLORPALETTE","ColorPalette",0x434c5250},{"WINDOW_SUBPALETTE","SubPalette",0x53554250},
    {"WINDOW_COLORLOCATOR","ColorLocator",0x434c4f43},{"WINDOW_LIGHTTABLE","LightTablePalette",0x4c494754},
    {"WINDOW_BATCH","BatchPalette",0x42415450},
    {"WINDOW_COLORCHART_A","ColorChartPaletteA",44010},{"WINDOW_COLORCHART_B","ColorChartPaletteB",44011},
    {"WINDOW_COLORCHART_C","ColorChartPaletteC",44012},{"WINDOW_COLORCHART_D","ColorChartPaletteD",44013},
    {"WINDOW_COLORCHART_E","ColorChartPaletteE",44014}};
struct NativePlacement {QRect rect;bool visible{},shade{};};
inline NativePlacement palette_position(const SidebarWorkspace& sidebar,const NativePalette& palette){
    const auto column=sidebar.panel_column(palette.panel);const auto* host=sidebar.column_widget(column);
    if(!host)return {};
    NativePlacement out{QRect(host->mapToGlobal(QPoint{}),host->size()),sidebar.panel_open(palette.panel)};
    for(const auto& group:sidebar.column_state(column).groups)if(group.panels.contains(palette.panel)){
        out.shade=group.collapsed;
        if(group.collapsed)out.rect.setHeight(std::max(out.rect.height(),group.height));
    }
    return out;
}
inline void place_palette(SidebarWorkspace& sidebar,const NativePalette& palette,NativePlacement placement,bool keep_size=false){
    auto state=sidebar.column_state(sidebar.panel_column(palette.panel));
    if(state.id.isEmpty())return;
    const auto size=palette_position(sidebar,palette).rect.size();
    const bool locked=sidebar.locked();
    if(locked)sidebar.set_locked(false);
    const auto restore=qScopeGuard([&]{if(locked)sidebar.set_locked(true);});
    if(!state.floating||state.panels.size()!=1)sidebar.float_panel(palette.panel,placement.rect.topLeft());
    const auto column=sidebar.panel_column(palette.panel);
    auto* host=sidebar.column_widget(column);if(!host)return;
    if(keep_size||!placement.rect.isValid())placement.rect.setSize(size);
    host->setGeometry(placement.rect);
    if(placement.visible)sidebar.reveal_panel(palette.panel);else sidebar.close_panel(palette.panel);
    for(const auto& group:sidebar.column_state(column).groups)
        if(group.panels.contains(palette.panel))sidebar.set_group_collapsed(column,group.id,placement.shade);
}
inline void write_placement(PreferenceSettings& settings,const QString& prefix,const NativePlacement& value){
    settings.setValue(prefix+"Visible",int(value.visible));settings.setValue(prefix+"Shade",int(value.shade));
    settings.setValue(prefix+"WindowRect",value.rect);
}
inline NativePlacement read_placement(PreferenceSettings& settings,const QString& prefix){
    return {settings.value(prefix+"WindowRect").toRect(),settings.value(prefix+"Visible",0).toInt()!=0,
            settings.value(prefix+"Shade",0).toInt()!=0};
}
inline void restore_native_palettes(SidebarWorkspace& sidebar){
    PreferenceSettings settings;if(settings.contains("workspace/sidebar-layout"))return;
    for(const auto& palette:native_palette_owners){
        const auto prefix=QString("WindowPlacement/")+palette.owner+"/";
        if(!settings.contains(prefix+"Visible")||!settings.contains(prefix+"Shade"))continue;
        auto value=read_placement(settings,prefix);if(!value.rect.isValid())continue;
        auto* screen=QApplication::screenAt(value.rect.center());if(!screen)screen=QApplication::primaryScreen();
        if(screen){auto& r=value.rect;const auto work=screen->availableGeometry();r.setSize(r.size().boundedTo(work.size()));
            r.moveLeft(std::clamp(r.x(),work.left(),work.right()-r.width()+1));
            r.moveTop(std::clamp(r.y(),work.top(),work.bottom()-r.height()+1));}
        place_palette(sidebar,palette,value);
    }
}
inline void save_native_palettes(const SidebarWorkspace& sidebar){
    PreferenceSettings settings;
    for(const auto& palette:native_palette_owners){
        const auto value=palette_position(sidebar,palette);if(!value.rect.isValid())continue;
        write_placement(settings,QString("WindowPlacement/")+palette.owner+"/",value);
    }
}
inline void save_palette_preset(const SidebarWorkspace& sidebar){
    PreferenceSettings settings;const QString root="WindowPlacement/PalettePlacement/";
    int count=0;
    for(const auto& palette:native_palette_owners){
        auto value=palette_position(sidebar,palette);if(!value.rect.isValid())continue;
        const auto child=root+"PalettePlacement"+QString::number(++count)+"/";
        settings.setValue(child+"Kind",palette.kind);write_placement(settings,child,value);
    }
    settings.setValue(root+"PaletteCount",count);flush_native_preferences();
}
inline void apply_palette_preset(SidebarWorkspace& sidebar){
    PreferenceSettings settings;const QString root="WindowPlacement/PalettePlacement/";
    const int count=settings.value(root+"PaletteCount",0).toInt();
    QMap<quint32,NativePlacement> saved;
    for(qint64 i=1;i<=count;++i){
        const auto child=root+"PalettePlacement"+QString::number(i)+"/";
        const auto kind=settings.value(child+"Kind").toUInt();
        if(!kind||(saved.contains(kind)&&(kind<44010||kind>44014)))continue;
        saved[kind]=read_placement(settings,child);
    }
    for(const auto& palette:native_palette_owners)if(saved.contains(palette.kind))
        place_palette(sidebar,palette,saved.value(palette.kind),palette.kind==0x544c4f50||palette.kind==0x434c5250);
}
inline void apply_default_palette_positions(SidebarWorkspace& sidebar,QRect client){
    const int left=client.x(),right=client.x()+client.width(),top=client.y(),bottom=client.y()+client.height();
    QMap<QString,QSize> sizes;
    for(const auto& p:native_palette_owners)if(const auto* widget=sidebar.column_widget(sidebar.panel_column(p.panel)))
        sizes[p.owner]=widget->sizeHint().expandedTo(widget->minimumSizeHint()).boundedTo(client.size());
    const auto preview_left=right-sizes["Previewer"].width();
    const auto color_right=left+sizes["ColorPalette"].width();
    const QMap<QString,QPoint> positions{
        {"ToolPalette",{left,top}},{"Previewer",{preview_left,top}},
        {"BatchPalette",{preview_left-sizes["BatchPalette"].width(),top}},
        {"ToolOptionPalette",{preview_left-sizes["ToolOptionPalette"].width(),top}},
        {"LayerPalette",{right-sizes["LayerPalette"].width(),bottom-sizes["LayerPalette"].height()}},
        {"LightTablePalette",{right-sizes["LightTablePalette"].width(),bottom-sizes["LayerPalette"].height()-sizes["LightTablePalette"].height()}},
        {"ColorPalette",{left,bottom-sizes["ColorPalette"].height()}},
        {"SubPalette",{color_right,bottom-sizes["SubPalette"].height()}},
        {"ColorLocator",{color_right+sizes["SubPalette"].width(),bottom-sizes["ColorLocator"].height()}}};
    for(const auto& p:native_palette_owners){
        if(!sizes.contains(p.owner))continue;
        const auto size=sizes[p.owner];
        auto pt=positions.value(p.owner);
        if(p.kind>=44010&&p.kind<=44014){
            const int step=16*int(p.kind-44010);pt={right-64+step-size.width(),bottom-step-size.height()};
        }
        place_palette(sidebar,p,{QRect(pt,size),sidebar.panel_open(p.panel),false});
    }
}
}
