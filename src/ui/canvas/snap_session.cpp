#include "canvas.hpp"
#include <cmath>

namespace paintman {
namespace {
bool raster_tool(const std::string& tag){return tag=="PNCL"||tag=="BRSH"||tag=="ABRS"||tag=="ERAS";}
bool endpoint_tool(const std::string& tag){return tag=="LINE"||tag=="SHAP"||tag=="SLRC";}
}
std::optional<QPointF> Canvas::snap_client_point(QPointF raw) const {
    if(!document)return {};
    const retas::SnapSettings effective{snap_settings_.guides&&guide_visible,snap_settings_.grid&&grid_visible};
    if(!effective.guides&&!effective.grid)return {};
    const auto original=document_point(raw);
    if(const auto native=native_viewport_projection()){
        // 454230 subtracts the drawable origin as doubles BEFORE __ftol2.
        // Reversing these steps changes captured negative fractional input.
        const auto local=raw-QPointF(drawable_rect().topLeft());
        const auto probe=native->layer_move_point(retas::truncate_view_point(local.x(),local.y()));
        if(const auto hit=retas::snap_to_overlays(document->guide,document->grid,probe,document->data.base.dpi,zoom_,effective)){
            const auto client=native->snap_client_point(hit->point);
            return document_point(QPointF(client.x,client.y)+QPointF(drawable_rect().topLeft()));
        }
        return {}; // A miss preserves the original continuous input point.
    }
    // Fractional Canvas projections are an existing rebuild extension. Keep
    // their continuous inverse; only a hit replaces it with a canonical point.
    const auto probe=retas::truncate_view_point(original.x(),original.y());
    if(const auto hit=retas::snap_to_overlays(document->guide,document->grid,probe,document->data.base.dpi,zoom_,effective))
        return QPointF(hit->point.x,hit->point.y);
    return {};
}
QPointF Canvas::begin_snap(QPointF raw){
    gesture_snap_={};
    //Raster constraints operate on raw1/16 packets after optional averaging.
    //The captured session owns begin latching and release-tail projection.
    if(raster_tool(tool))return document_point(raw);
    if(!endpoint_tool(tool))return document_point(raw);
    gesture_snap_={snap_settings_.guides||snap_settings_.grid,tool};
    if(gesture_snap_.configured)if(const auto hit=snap_client_point(raw))return *hit;
    return document_point(raw);
}
QPointF Canvas::gesture_snap_point(QPointF raw,Qt::KeyboardModifiers modifiers) const {
    const auto original=document_point(raw);
    if(raster_tool(tool))return original;
    if(!gesture_snap_.configured||gesture_snap_.tool!=tool)return original;
    if(endpoint_tool(tool)&&!(modifiers&Qt::ShiftModifier)){
        // Native angle/ratio constraints bypass Guide/Grid snap. Their full
        // quantizers/settings remain separate from this overlay adapter.
        if(const auto hit=snap_client_point(raw))return *hit;
    }
    return original;
}
}
