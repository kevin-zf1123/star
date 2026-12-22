#include "sut_write.hpp"
#include "tool_values.hpp"
#include "../../tools/brush/taper.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace retas::brush::sut::detail {
namespace {
using namespace studio;
[[noreturn]] void unsupported() {
    throw std::invalid_argument("brush.sut_processor");
}
Object gradient(const RampSettings& ramp) {
    ramp.validate();
    if (ramp.stops.size() < 2 || ramp.stops.size() > 1024)
        unsupported();
    Writer w;
    w.u32(24);
    w.u32(28);
    w.u32(static_cast<unsigned>(ramp.stops.size()));
    w.u32(16);
    w.u32(static_cast<unsigned>(ramp.mix));
    w.u32(ramp.luminance);
    for (const auto& node : ramp.stops) {
        for (const auto v : node.rgb)
            w.u32(v * 65537u);
        w.u32(node.opacity * 65537u);
        w.u32(static_cast<unsigned>(node.ink) | (node.rate.empty() ? 0u : 16u));
        w.u32(static_cast<unsigned>(std::lround(node.at * 32768.)));
        w.u32(static_cast<unsigned>(node.rate.size()));
    }
    for (const auto& node : ramp.stops)
        for (auto p : node.rate) {
            w.f64(p.x);
            w.f64(p.y);
        }
    return Object::binary({w.data.begin(), w.data.end()});
}
void length(Object& values, const std::string& field, double px, double dpi) {
    auto unit = values.value(field + "Unit", 0);
    const double scale = pixels_in(1, unit, dpi);
    const auto current = values.value(field, 0.);
    if (!values.contains(field) || std::round(current * scale) != px)
        values[field] = px / scale;
    values[field + "Unit"] = unit;
}
void correct(const RegisteredTool& tool, Object& values, double dpi) {
    auto pressure = [&](const auto& setup) {
        length(values, "BrushSize", setup.pen_width_px, dpi);
        values["BrushSizeSyncViewScale"] = int(setup.sync_view_scale);
        Dynamics d;
        if (setup.pressure_on) {
            d.flags = 16;
            d.pressure.points = {{0, 0}, {1, 1}};
        }
        values["BrushSizeEffector"] = effect_data(d);
    };
    if (auto* joint = std::get_if<JointLineSettings>(&tool.correction)) {
        pressure(joint->range);
        values.update(Object{{"VectorUseConnect", 1},
                             {"VectorConnectLevel", joint->gap_px},
                             {"VectorConnectDifferent", int(joint->allow_different)},
                             {"VectorUseSmooth", int(joint->smooth_line)},
                             {"VectorSmoothLevel", joint->simplify_level},
                             {"VectorSmoothCorner", int(joint->simplify_corner)},
                             {"VectorWholeForSmooth", int(joint->simplify_whole)}});
    } else if (auto* smooth = std::get_if<LineSmoothToolSettings>(&tool.correction)) {
        pressure(*smooth);
        values.update(Object{{"VectorUseConnect", 0},
                             {"VectorUseSmooth", 1},
                             {"VectorSmoothLevel", smooth->smooth_level},
                             {"VectorSmoothCorner", int(smooth->smooth_corner)},
                             {"VectorWholeForSmooth", int(smooth->whole_line)}});
    } else if (auto* push = std::get_if<LinePushSettings>(&tool.correction)) {
        length(values, "VectorPinchArea", 2. * push->area_px, dpi);
        values.update(Object{{"VectorPinchOperation", int(push->mode)},
                             {"VectorPinchLevel", push->pinch_level},
                             {"VectorPressureForPinchLevel", int(push->pressure)},
                             {"VectorAddVeretexByPinch", int(push->add_vertex)},
                             {"VectorConnectByPinch", int(push->connect)}});
    } else if (auto* width = std::get_if<LineVolumeSettings>(&tool.correction)) {
        pressure(width->range);
        length(values, "LineWidthAddValue", width->add_px, dpi);
        length(values, "LineWidthSubtractValue", width->sub_px, dpi);
        length(values, "LineWidthConstantValue", width->const_px, dpi);
        length(values, "LineWidthSmoothLengthValue", width->transition_px, dpi);
        values.update(
            Object{{"LineWidthOperation", width->type},
                   {"VectorWhole", int(width->whole_line)},
                   {"LineWidthMultiplyValue", width->mult},
                   {"LineWidthDivideValue", width->div},
                   {"LineWidthRemainCoreLine", int(width->keep_core)},
                   {"VectorAddVertexByLineWidth", int(width->sampling != LineVolumeSettings::Sampling::Existing)}});
    }
}
}  // namespace
void gesture(Operation& op, studio::Form input, Object& values) {
    using enum studio::Form;
    switch (input) {
    case Brush:
        op.input = 10;
        break;
    case Flood:
        op.input = 50;
        break;
    case Box:
    case Ellipse:
    case Polygon:
        op.input = 30;
        values["FixedShapeKind"] = input == Ellipse ? 1 : input == Polygon ? 2 : 0;
        if (input == Polygon && !values.contains("FixedShapeVertexNumber"))
            values["FixedShapeVertexNumber"] = 6;
        break;
    case Lasso:
        op.input = 31;
        break;
    case Line:
    case Curve:
        op.input = 32;
        values["LineCurveKind"] = int(input == Curve);
        break;
    case Polyline:
    case Cubic:
        op.input = 33;
        values["PolylineCurveKind"] = input == Cubic ? 3 : 0;
        break;
    default:
        unsupported();
    }
}
Operation operation(const RegisteredTool& tool, Object& v, double dpi) {
    using enum Tool;
    if (!tool.recipe)
        unsupported();
    const auto t = tool.recipe->tool;
    const auto& s = tool.settings;
    const auto type = tool.recipe->output;
    auto form = s.input;
    Operation op;
    auto simple = [&](int method, int icon, std::initializer_list<unsigned> pins) {
        op = {method, method, 0, icon, pins};
    };
    auto put = [&](const char* key, auto value) { v[key] = value; };
    auto flag = [&](const char* key, bool value) { v[key] = int(value); };
    auto ink = [&] {
        constexpr std::array ids{0, 2, 8, 14, 16, 15, 1, 7, 11, 5, 21, 22, 3, 9, 4, 18, 17, 19, 20};
        if (s.outline)
            return;
        put("Opacity", s.opacity);
        put("CompositeMode", s.erase || type == Output::EraseClosed ? 27 : ids.at(s.blend));
    };
    auto stroke = [&] {
        if (s.outline)
            return;
        length(v, "BrushSize", s.diameter, dpi);
        if (!v.contains("BrushFlow"))
            v["BrushFlow"] = 100;
        if (!v.contains("BrushHardness"))
            v["BrushHardness"] = 100;
        if (!v.contains("BrushInterval"))
            v["BrushInterval"] = 10.;
        if (!v.contains("BrushAutoIntervalType"))
            v["BrushAutoIntervalType"] = 3;
        if (!v.contains("BrushThickness"))
            v["BrushThickness"] = 100;
        put("AntiAlias", s.antialias_level);
    };
    auto stability = [&] {
        put("FlickerReduction", s.stabilization);
        flag("FlickerReductionBySpeed", s.stabilize_speed);
        flag("FlickerReductionBySpeedType", s.stabilize_adaptive);
    };
    switch (t) {
    case Zoom:
        simple(1, 1, {2000, 2010});
        flag("ZoomExpand", type != Output::ZoomOut);
        flag("ZoomDragType", form != Form::Box);
        break;
    case Hand:
        if (timeline_drag(type)) {
            simple(110, 910, {10101, 10102});
            flag("TimeLineNext", !s.view.reverse);
            flag("TimeLineDragType", type == Output::FrameScrub);
        } else
            simple(2, 2, {});
        break;
    case Rotate:
        simple(3, 3, {2101});
        flag("RotateLockAngle", s.view.snap);
        put("RotateLockAngleStep", s.view.degrees);
        flag("RotateDoubleClick", s.view.reset_on_double);
        break;
    case Move:
        simple(40, 301, {4001, 4010, 4011, 4020});
        flag("LayerMoveClicked", s.view.pick_under_pointer);
        put("LayerMoveTarget", type == Output::GridMove ? 2 : type == Output::ToneMove ? 1 : 0);
        flag("LayerMoveGrid", type == Output::GridMove);
        flag("LayerMoveTone", type == Output::ToneMove);
        break;
    case Dropper:
        simple(41, 300, {4100, 4130, 4111, 4140});
        put("SpuitReferType", type == Output::PickActive ? 0 : type == Output::PickFiltered ? 1 : 2);
        flag("SpuitUseAroundPixel", s.diameter > 1);
        if (s.diameter > 1 || !v.contains("SpuitAroundPixel"))
            length(v, "SpuitAroundPixel", s.diameter, dpi);
        flag("SpuitNotReferPaper", s.omit_paper);
        flag("SpuitNotReferText", s.omit_text);
        flag("SpuitNotReferDraft", s.omit_draft);
        flag("SpuitNotReferLocked", s.omit_locked);
        flag("SpuitNotReferBalloon", s.omit_balloons);
        flag("SpuitShowColorCursorByPen", s.view.preview);
        break;
    case Object:
        simple(45, 350, {4521, 4501, 4530});
        break;
    case LayerPick:
        op = {34, 42, 0, 302, {4200}};
        flag("SelectLayerNotSelectText", s.omit_text);
        flag("SelectLayerNotSelectLocked", s.omit_locked);
        flag("SelectLayerNotSelectDraft", s.omit_draft);
        flag("SelectLayerNotSelectMonochromeFill", s.omit_paper);
        break;
    case LightMove:
        simple(100, 900, {10001, 10002, 10000});
        break;
    case Text:
        simple(70, 500, {7052, 7051, 7053, 7000, 7001, 7002, 7004, 7032, 7056, 7003, 7025, 7043, 7044});
        if (!s.view.font.empty())
            put("TextFontName", s.view.font);
        put("TextFontSize", double(s.view.text_size));
        flag("TextLayoutCircularEnabled", type == Output::CircularText);
        put("TextLayoutCircularRadius", double(s.view.arc.radius));
        flag("TextLayoutCircularDirection", s.view.arc.inward);
        flag("TextLayoutCircularJustify", s.view.arc.justify);
        break;
    case Rectangle:
    case SelectRegion:
    case Wand:
    case Trace:
    case Bucket:
    case FillRegion:
    case Dust: {
        bool select = t == SelectRegion || t == Rectangle || t == Wand || t == Trace;
        auto area = t == Dust ? AreaRule::Particles : s.area;
        if (t == Wand || t == Bucket)
            form = Form::Flood;
        else if (t == Rectangle)
            form = Form::Box;
        if (select) {
            simple(20,
                   form == Form::Flood      ? 401
                   : form == Form::Lasso    ? 202
                   : form == Form::Brush    ? 204
                   : form == Form::Polyline ? 201
                                            : 200,
                   {3000, 20});
            put("SelectCreateType", s.combine);
            flag("SelectMoveImage", s.select_move);
        } else if (contours(type)) {
            simple(54, 405, {5600, 5601, 5602, 5101, 5120, 5001});
            put("ContourFillUseBlack", int(s.ramp.black));
            put("ContourFillUseTrans", int(s.ramp.clear));
            if (!s.ramp.density.empty())
                put("ContourFillBlendGraph", point_data(s.ramp.density));
        } else if (area == AreaRule::Particles)
            simple(53, 404, {5500, 5510, 5001});
        else if (area == AreaRule::Enclosed)
            simple(51, 402, {5300, 5101, 5120, 5111, 5112, 5001, 5012, 5020, 10});
        else if (form == Form::Flood)
            simple(50, 400, {5200, 5101, 5120, 5111, 5112, 5001, 10, 5130});
        else
            simple(31, 216, {10, 30, 20, 40});
        gesture(op, form, v);
        op.range = area == AreaRule::Enclosed ? 51 : area == AreaRule::Particles ? 53 : 0;
        if (!select)
            ink();
        if (form == Form::Brush)
            stroke();
        if (form == Form::Lasso) {
            stability();
            flag("SelectUseSnap", s.snap_lines);
            length(v, "SelectSnapSize", s.snap_radius, dpi);
            flag("SelectSnapToVectorCenter", s.snap_centers);
            put("SelectSnapOffCondition", s.snap_off);
            put("SelectOperationMethod", s.lasso_mode);
        }
        if (form == Form::Polygon)
            put("FixedShapeVertexNumber", s.copies);
        flag("ShapeEnableSnap", s.shape_snap);
        put("AntiAlias", s.antialias_level);
        if (area == AreaRule::Particles)
            length(v, "DustSize", s.diameter, dpi);
        if (area != AreaRule::Direct || form == Form::Flood || s.snap_lines) {
            if (select)
                op.pins = area == AreaRule::Enclosed
                              ? std::vector<unsigned>{3000, 5300, 5101, 5120, 5111, 5112, 5001, 5012, 5020, 5130}
                              : std::vector<unsigned>{3000, 5200, 5101, 5120, 5111, 5112, 5001, 5130};
            flag("FillReferMultiLayer", s.all_layers);
            put("FillReferLayerType", int(s.source));
            flag("FillNotReferCurrent", s.omit_self);
            flag("FillNotReferLocked", s.omit_locked);
            flag("FillNotReferBalloon", s.omit_balloons);
            flag("FillNotReferDraft", s.omit_draft);
            flag("FillNotReferPaper", s.omit_paper);
            flag("FillNotReferText", s.omit_text);
            flag("FillReferVectorCenter", s.centerline);
            flag("FillIncludeVectorCenter", s.include_centerline);
            flag("FillUseCloseGap", s.closes());
            length(v, "FillCloseGap", s.closes() ? s.gap : s.dormant_gap.value_or(5), dpi);
            flag("FillSoakIntoNarrowArea", s.narrow);
            flag("FillUseExpand", s.expands());
            length(v, "FillExpandLength", s.expands() ? s.grow : s.dormant_grow.value_or(0), dpi);
            put("FillExpandType", s.corners);
            put("FillColorMargin", s.margin_percent());
            flag("FillAntiAlias", s.anti_alias);
            if (area == AreaRule::Enclosed) {
                put("CloseFillReferColorType", int(s.closed));
                flag("FillReferFrame", s.image_border);
            }
            if (form == Form::Flood) {
                flag("FillContinuousPixel", s.contiguous);
                flag("EnableSnapSymmetry", s.snap_symmetry);
            }
        }
        break;
    }
    case Gradient: {
        simple(52, 403, {5400, 5402, 5401, 5410, 5420, 3231, 5430, 10, 30});
        ink();
        const auto& r = s.ramp;
        auto stops = r;
        if (stops.reverse) {
            std::reverse(stops.stops.begin(), stops.stops.end());
            for (std::size_t i = 0; i < stops.stops.size(); ++i) {
                auto& node = stops.stops[i];
                node.at = 1 - node.at;
                node.rate = i + 1 < stops.stops.size() ? stops.stops[i + 1].rate : std::vector<Point>{};
                std::reverse(node.rate.begin(), node.rate.end());
                for (auto& p : node.rate)
                    p = {1 - p.x, 1 - p.y};
            }
        }
        put("GradationData", gradient(stops));
        put("GradationShapeKind", r.shape == RampShape::Mirror ? 0 : int(r.shape));
        put("GradationRepeatType", r.shape == RampShape::Mirror ? 2 : int(r.edge));
        flag("ShapeStartCenter", r.center);
        flag("GradationDither", r.dither);
        flag("GradationMakeLayer", r.new_layer);
        flag("LineLockAngle", r.angle_step != 0);
        put("LineLockAngleStep", r.angle_step ? r.angle_step : 45.);
        break;
    }
    case Clone:
        simple(13, 114, {1500, 1510, 1000, 30, 20, 1030, 1020});
        flag("StampAdjustPosition", type == Output::Clone);
        flag("StampSetReferPointMode", s.use_copy_source);
        ink();
        stroke();
        stability();
        put("BrushHardness", s.hardness);
        break;
    case Dot:
        simple(14, 103, {1020});
        put("BrushFlow", s.opacity);
        break;
    case Liquify: {
        simple(120, 1000, {1000, 1002, 11000, 11010, 11020, 11040, 11030});
        length(v, "BrushSize", s.diameter, dpi);
        put("LiquifyOperation", int(type) - int(Output::Push));
        put("LiquifyStrength", s.strength);
        put("LiquifyDensity", std::max(1u, s.hardness));
        flag("LiquifyReferDraggedArea", s.dragged_only);
        flag("LiquifyAntiAlias", s.anti_alias);
        Dynamics d;
        if (s.pressure) {
            d.flags = 16;
            d.pressure.points = {{0, 0}, {1, 1}};
        }
        put("LiquifyStrengthEffector", effect_data(d, 240));
        stability();
        break;
    }
    case Inspect:
        simple(80, 700, {8101, 8102, 8103, 8104, 8105, 8106, 8107, 8100});
        put("VectorPointOperation", int(type) - int(Output::PointMove));
        break;
    case Smooth:
    case Join:
    case Push:
    case Width:
        if (t == Push)
            simple(82, 702, {8300, 8310, 8320, 8330, 8340});
        else {
            if (t == Width)
                simple(83, 703, {8410, 8411, 8420, 8412, 8413, 8414, 8000, 1000, 1002});
            else
                simple(81, 701, {8201, 8202, 8003, 8231, 8221, 1000, 1002});
            gesture(op, form, v);
        }
        correct(tool, v, dpi);
        break;
    case Redraw:
        if (type == Output::RedrawWidth)
            simple(84, 705, {1000});
        else
            simple(85, 704, {8300, 8340, 8201, 40});
        if (type == Output::RedrawWidth) {
            length(v, "BrushSize", s.diameter, dpi);
            Dynamics d;
            if (s.pressure) {
                d.flags = 16;
                d.pressure.points = {{0, 0}, {1, 1}};
            }
            put("BrushSizeEffector", effect_data(d));
        }
        stability();
        break;
    case Ruler:
        if (type == Output::Symmetry) {
            simple(93, 800, {9300, 9310, 9131, 9000});
            put("SymmetryRulerLineNumber", s.copies);
            if (!v.contains("SymmetryRulerLineSymmetry"))
                flag("SymmetryRulerLineSymmetry", true);
        } else if (type == Output::Perspective)
            simple(92, 800, {9200, 9210, 9220, 9000});
        else if (auto shape = std::ranges::find(special_rulers, type); shape != special_rulers.end()) {
            simple(91, 800, {9100, 9140, 9110, 9111, 9112, 9131, 9000});
            put("SpecialRulerKind", int(shape - special_rulers.begin()));
        } else {
            simple(90, 800, {9000, 3400});
            gesture(op, form, v);
            if (form == Form::Brush)
                stroke();
        }
        break;
    case Comic:
        if (type == Output::Divide)
            simple(63, 601, {6320, 6310, 6300, 6301, 6302});
        else if (type == Output::Tail || type == Output::Thought) {
            simple(62, 611, {6220, 6210});
            flag("BalloonTailType", type == Output::Thought);
        } else {
            if (type == Output::Frame)
                simple(60, 600, {6010, 6020, 6000, 6003, 1000, 20, 1900});
            else
                simple(61, 610, {3250, 3251, 6110, 6100, 6101, 1000, 20, 1900});
            gesture(op, form, v);
            stroke();
            ink();
        }
        break;
    case Effects:
        if (type == Output::Speed) {
            op = {33, 65, 0, 621, {6600, 6400, 6630, 6420, 6422, 6640, 6431, 6451, 6453, 6454}};
            put("ParallelStreamMaxLineNumber", s.copies);
        } else
            op = {form == Form::Ellipse ? 30 : 33,
                  64,
                  0,
                  620,
                  {6500, 6400, 6420, 6422, 6530, 6531, 6431, 6451, 6453, 6454, 6441}};
        put("PolylineCurveKind", form == Form::Cubic ? 3 : form == Form::Curve ? 2 : 0);
        length(v, "StreamBrushSize", s.diameter, dpi);
        break;
    case Line:
    case Curve:
    case Shape:
    case Polyline:
    case Figure:
        gesture(op, form, v);
        op.output = op.input;
        op.icon = op.input == 30 ? 213 : op.input == 32 ? 210 : 212;
        op.pins = {3200, 3310, 3311, 3312, 3212, 1000, 10, 30, 20, 1900};
        if (form == Form::Box || form == Form::Polygon)
            op.pins.insert(op.pins.begin(), 3322);
        flag("ShapeSavedVer4", s.parameters.version4);
        if (form == Form::Polygon)
            put("FixedShapeVertexNumber", s.copies);
        stroke();
        ink();
        flag("ShapeEnableSnap", s.shape_snap);
        break;
    default:
        unsupported();
    }
    v.update(parameters::write(s.parameters, tool.recipe, form));
    if (form == Form::Cubic && op.input == 33)
        put("PolylineCurveKind", 3);
    if (t == Text && s.parameters.font_size == 12. && s.view.text_size != 12)
        put("TextFontSize", double(s.view.text_size));
    return op;
}
}  // namespace retas::brush::sut::detail
