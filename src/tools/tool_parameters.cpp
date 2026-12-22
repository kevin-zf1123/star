#include "tool_parameters.hpp"
#include "brush/taper.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace retas::studio {
double ToolMeasure::pixels(double dpi) const {
    return brush::pixels_in(value, unit, dpi);
}
std::uint64_t ToolColor::rgba() const {
    return 0xffff000000000000ull | std::uint64_t(channels[0] >> 16) | (std::uint64_t(channels[1] >> 16) << 16) |
           (std::uint64_t(channels[2] >> 16) << 32);
}
namespace parameters {
std::span<const Field> fields() {
    static const Field data[]{
        {"ShapeStartCenter", &Options::center, Scope::Fixed, "detail.group.shape", 0, 1, 1, 3210},
        {"FixedShapeUseAspect", &Options::aspect, Scope::Fixed, "detail.group.shape", 0, 1, 1, 3310},
        {"FixedShapeAspectType", &Options::aspect_mode, Scope::Fixed, "detail.group.shape", 0, 1, 1, 0,
         "detail.choice.aspect", &Options::aspect},
        {"FixedShapeWidthRate", &Options::width_rate, Scope::Fixed, "detail.group.shape", 0.01, 100, 0.01, 3311,
         nullptr, &Options::aspect},
        {"FixedShapeHeightRate", &Options::height_rate, Scope::Fixed, "detail.group.shape", 0.01, 100, 0.01, 3312,
         nullptr, &Options::aspect},
        {"FixedShapeWidth", &Options::width, Scope::Fixed, "detail.group.shape", 0.01, 65535, 0.1, 3311, nullptr,
         &Options::aspect},
        {"FixedShapeHeight", &Options::height, Scope::Fixed, "detail.group.shape", 0.01, 65535, 0.1, 3312, nullptr,
         &Options::aspect},
        {"RotateShape", &Options::rotate_after, Scope::Fixed, "detail.group.shape", 0, 1, 1, 3212},
        {"FixedShapeUseRoundCorner", &Options::round_corners, Scope::Corners, "detail.group.shape", 0, 1, 1, 3322},
        {"FixedShapeRoundValueType", &Options::round_by, Scope::Corners, "detail.group.shape", 0, 1, 1, 0,
         "detail.choice.roundBy", &Options::round_corners},
        {"FixedShapeRoundSize", &Options::radius, Scope::Corners, "detail.group.shape", 0, 65535, 0.1, 0, nullptr,
         &Options::round_corners},
        {"FixedShapeRoundRate", &Options::roundness, Scope::Corners, "detail.group.shape", 0, 100, 0.1, 0, nullptr,
         &Options::round_corners},
        {"ShapeLockAngle", &Options::lock_angle, Scope::Snap, "detail.group.snapping", 0, 1, 1, 3202},
        {"ShapeLockAngleStep", &Options::angle_step, Scope::Snap, "detail.group.snapping", 1, 180, 1, 0, nullptr,
         &Options::lock_angle},
        {"ShapeSnapInnerFrame", &Options::snap_to_frame, Scope::Snap, "detail.group.snapping", 0, 1, 1, 0},
        {"LineLockAngle", &Options::lock_line, Scope::Line, "detail.group.snapping", 0, 1, 1, 3231},
        {"LineLockAngleStep", &Options::line_step, Scope::Line, "detail.group.snapping", 1, 180, 1, 0, nullptr,
         &Options::lock_line},
        {"PolylineCurveKind", &Options::curve_kind, Scope::Polyline, "detail.group.polyline", 0, 3, 1, 3500,
         "detail.choice.pathKind"},
        {"PolylineClose", &Options::close_path, Scope::Polyline, "detail.group.polyline", 0, 1, 1, 3510},
        {"PolylineDesignationType", &Options::point_method, Scope::Polyline, "detail.group.polyline", 0, 1, 1, 0,
         "detail.choice.pointInput"},
        {"PolylineShowPrediction", &Options::prediction, Scope::Polyline, "detail.group.polyline", 0, 1, 1, 0},
        {"PolylineAddAndDeletePoint", &Options::edit_points, Scope::Polyline, "detail.group.polyline", 0, 1, 1, 0},
        {"ShapeStrokeAndFillType", &Options::draw_mode, Scope::Paint, "detail.group.shapeColor", 0, 2, 1, 3200,
         "detail.choice.strokeFill"},
        {"ShapeLineColorType", &Options::line_source, Scope::Color, "detail.group.shapeColor", 0, 2, 1, 3250,
         "detail.choice.inkChoice"},
        {"ShapeLineColor", &Options::line_color, Scope::Color, "detail.group.shapeColor", 0, 1, 1, 0},
        {"ShapeFillColorType", &Options::fill_source, Scope::Color, "detail.group.shapeColor", 0, 2, 1, 3251,
         "detail.choice.inkChoice"},
        {"ShapeFillColor", &Options::fill_color, Scope::Color, "detail.group.shapeColor", 0, 1, 1, 0},
        {"DustMode", &Options::dust_mode, Scope::Dust, "detail.group.dust", 0, 3, 1, 5510, "detail.choice.dust"},
        {"DustModeForSelect", &Options::select_dust, Scope::DustSelect, "detail.group.dust", 0, 2, 1, 5511,
         "detail.choice.dustSelect"},
        {"DustSize", &Options::particle_limit, Scope::Particles, "detail.group.dust", 0.1, 4096, 0.1, 5500},
        {"FillReferDrawFrame", &Options::refer_frame, Scope::Fill, "shelf.refs", 0, 1, 1, 0},
        {"IncludeFill", &Options::include_outline, Scope::Fill, "shelf.refs", 0, 1, 1, 0},
        {"IncludeFillUseTouchVectorLine", &Options::touch_vector, Scope::Fill, "shelf.refs", 0, 1, 1, 0, nullptr,
         &Options::include_outline},
        {"IncludeFillTouchVectorLine", &Options::vector_extent, Scope::Fill, "shelf.refs", 0, 1, 1, 0,
         "detail.choice.vectorExtent", &Options::touch_vector},
        {"FillUseNotStartColor", &Options::exclude_seed, Scope::Flood, "shelf.refs", 0, 1, 1, 0},
        {"FillNotStartColor", &Options::seed_color, Scope::Flood, "shelf.refs", 0, 1, 1, 0, nullptr,
         &Options::exclude_seed},
        {"LayerMoveInSelectArea", &Options::move_inside, Scope::BrushMove, "detail.group.move", 0, 1, 1, 4011},
        {"LayerMoveSelectLayer", &Options::select_moved, Scope::BrushMove, "detail.group.move", 0, 1, 1, 4020},
        {"LayerMoveRemainOriginal", &Options::keep_original, Scope::BrushMove, "detail.group.move", 0, 1, 1, 4030},
        {"LightTableDragOperation", &Options::light_drag, Scope::Light, "detail.group.light", 0, 1, 1, 10001,
         "detail.choice.dragMode"},
        {"LightTableClickOperation", &Options::light_click, Scope::Light, "detail.group.light", 0, 1, 1, 10002,
         "detail.choice.clickMode"},
        {"LightTableTouchOperation", &Options::light_touch, Scope::Light, "detail.group.light", 0, 7, 1, 10000,
         "detail.choice.lightMove"},
        {"ComicFrameInsertType", &Options::frame_insert, Scope::Frame, "detail.group.frame", 0, 1, 1, 6010,
         "detail.choice.frameLayer"},
        {"ComicFrameMakeBaseLayer", &Options::make_base, Scope::Frame, "detail.group.frame", 0, 1, 1, 6020},
        {"ComicFrameBaseChannel", &Options::base_channel, Scope::Frame, "detail.group.frame", 0, 2, 1, 0,
         "detail.choice.pixels", &Options::make_base},
        {"ComicFrameMakeFillLayer", &Options::frame_fill, Scope::Frame, "detail.group.frame", 0, 1, 1, 6000},
        {"ComicFrameDrawLine", &Options::frame_border, Scope::Frame, "detail.group.frame", 0, 1, 1, 6003},
        {"CutFrameCurveKind", &Options::cut_curve, Scope::Cut, "detail.group.divider", 0, 2, 1, 6320,
         "detail.choice.curve"},
        {"CutFrameCutFolderType", &Options::division, Scope::Cut, "detail.group.divider", 0, 2, 1, 6310,
         "detail.choice.divide"},
        {"CutFrameUsePreferenceGap", &Options::default_gap, Scope::Cut, "detail.group.divider", 0, 1, 1, 6300},
        {"CutFrameHorizontalGap", &Options::across_gap, Scope::Cut, "detail.group.divider", 0, 10000, 0.1, 6301,
         nullptr, &Options::default_gap, true},
        {"CutFrameVerticalGap", &Options::down_gap, Scope::Cut, "detail.group.divider", 0, 10000, 0.1, 6302, nullptr,
         &Options::default_gap, true},
        {"BalloonInsertType", &Options::balloon_insert, Scope::Balloon, "detail.group.balloon", 0, 1, 1, 6110,
         "detail.choice.balloonLayer"},
        {"BalloonUniteText", &Options::attach_text, Scope::Balloon, "detail.group.balloon", 0, 1, 1, 6100},
        {"BalloonFillOpacity", &Options::balloon_opacity, Scope::Balloon, "detail.group.balloon", 0, 100, 1, 6101},
        {"BalloonTone", &Options::tone, Scope::Tone, "detail.group.balloon", 0, 1, 1, 6102},
        {"BalloonTailWidth", &Options::tail_width, Scope::Tail, "detail.group.tail", 0.1, 4096, 0.1, 6210},
        {"BalloonTailCurveKind", &Options::tail_curve, Scope::Tail, "detail.group.tail", 0, 2, 1, 6220,
         "detail.choice.bend"},
        {"StreamMakeCurve", &Options::curved_lines, Scope::Stream, "detail.group.stream", 0, 1, 1, 6410},
        {"PolylineCurveKindWithoutCubic", &Options::stream_curve, Scope::Stream, "detail.group.stream", 0, 2, 1, 0,
         "detail.choice.curve", &Options::curved_lines},
        {"StreamLineLength", &Options::length, Scope::Stream, "detail.group.stream", 0.1, 65535, 1, 6420},
        {"StreamExtendToFrame", &Options::extend_lines, Scope::Stream, "detail.group.stream", 0, 1, 1, 6422},
        {"StreamUseLineLengthDisturb", &Options::length_jitter, Scope::Stream, "detail.group.variation", 0, 1, 1, 0},
        {"StreamLineLengthDisturb", &Options::length_variation, Scope::Stream, "detail.group.variation", 0, 100, 1, 0,
         nullptr, &Options::length_jitter},
        {"StreamUseBrushSizeDisturb", &Options::width_jitter, Scope::Stream, "detail.group.variation", 0, 1, 1, 0},
        {"StreamBrushSizeDisturb", &Options::width_variation, Scope::Stream, "detail.group.variation", 0, 100, 1, 0,
         nullptr, &Options::width_jitter},
        {"StreamUseIntervalDisturb", &Options::spacing_jitter, Scope::Stream, "detail.group.variation", 0, 1, 1, 0},
        {"StreamIntervalDisturb", &Options::spacing_variation, Scope::Stream, "detail.group.variation", 0, 100, 1, 0,
         nullptr, &Options::spacing_jitter},
        {"StreamUseStartGapDisturb", &Options::start_jitter, Scope::Stream, "detail.group.variation", 0, 1, 1, 6431},
        {"StreamStartGapDisturb", &Options::start_variation, Scope::Stream, "detail.group.variation", 0, 65535, 1, 0,
         nullptr, &Options::start_jitter},
        {"StreamUseGroup", &Options::bundle, Scope::Stream, "detail.group.bundles", 0, 1, 1, 6451},
        {"StreamGroupSize", &Options::bundle_size, Scope::Stream, "detail.group.bundles", 2, 512, 1, 6453, nullptr,
         &Options::bundle},
        {"StreamUseGroupDisturb", &Options::bundle_jitter, Scope::Stream, "detail.group.bundles", 0, 1, 1, 0, nullptr,
         &Options::bundle},
        {"StreamGroupDisturb", &Options::bundle_variation, Scope::Stream, "detail.group.bundles", 0, 100, 1, 0, nullptr,
         &Options::bundle_jitter},
        {"StreamGroupGap", &Options::bundle_interval, Scope::Stream, "detail.group.bundles", 0, 4096, 1, 6454, nullptr,
         &Options::bundle},
        {"ParallelStreamMakeLayer", &Options::speed_layer, Scope::Speed, "detail.group.speed", 0, 2, 1, 6600,
         "detail.choice.destLayer"},
        {"ParallelStreamUseRuler", &Options::speed_ruler, Scope::Speed, "detail.group.speed", 0, 1, 1, 0},
        {"ParallelStreamLineAngle", &Options::speed_angle, Scope::Speed, "detail.group.speed", -360, 360, 0.1, 6630},
        {"ParallelStreamInterval", &Options::speed_gap, Scope::Speed, "detail.group.speed", 0.01, 65535, 0.1, 6640},
        {"ParallelStreamBasePointType", &Options::speed_origin, Scope::Speed, "detail.group.speed", 0, 2, 1, 6650,
         "detail.choice.originLine"},
        {"ConcentrateStreamMakeLayer", &Options::focus_layer, Scope::Focus, "detail.group.focus", 0, 2, 1, 6500,
         "detail.choice.destLayer"},
        {"ConcentrateStreamUseRuler", &Options::radial_ruler, Scope::Focus, "detail.group.focus", 0, 1, 1, 0},
        {"ConcentrateStreamIntervalType", &Options::focus_gap_mode, Scope::Focus, "detail.group.focus", 0, 1, 1, 6530,
         "detail.choice.spacing"},
        {"ConcentrateStreamIntervalAngle", &Options::focus_angle, Scope::Focus, "detail.group.focus", 0.01, 360, 0.1,
         6531},
        {"ConcentrateStreamIntervalDistance", &Options::focus_gap, Scope::Focus, "detail.group.focus", 0.01, 65535, 0.1,
         6531},
        {"ConcentrateStreamBasePointType", &Options::focus_origin, Scope::Focus, "detail.group.focus", 0, 2, 1, 6441,
         "detail.choice.origin"},
        {"StreamUseJag", &Options::jagged, Scope::Focus, "detail.group.focus", 0, 1, 1, 0},
        {"StreamJagNumber", &Options::jag_count, Scope::Focus, "detail.group.focus", 1, 1024, 1, 0, nullptr,
         &Options::jagged},
        {"StreamJagLength", &Options::jag_length, Scope::Focus, "detail.group.focus", 0, 65535, 1, 0, nullptr,
         &Options::jagged},
        {"ConcentrateStreamUseFill", &Options::fill_center, Scope::Focus, "detail.group.focus", 0, 1, 1, 0},
        {"ConcentrateStreamFillOpacity", &Options::focus_opacity, Scope::Focus, "detail.group.focus", 0, 100, 1, 0,
         nullptr, &Options::fill_center},
        {"RulerCurrentLayer", &Options::ruler_on_layer, Scope::Ruler, "detail.group.ruler", 0, 1, 1, 9000},
        {"RulerUseGraduation", &Options::ticks, Scope::NormalRuler, "detail.group.ruler", 0, 1, 1, 9011},
        {"RulerGraduationType", &Options::tick_unit, Scope::NormalRuler, "detail.group.ruler", 0, 8, 1, 9012,
         "detail.choice.graduation", &Options::ticks},
        {"RulerGraduationNumber", &Options::divisions, Scope::NormalRuler, "detail.group.ruler", 1, 1000, 1, 0, nullptr,
         &Options::ticks},
        {"SpecialRulerCurveKind", &Options::special_curve, Scope::SpecialRuler, "detail.group.special", 0, 2, 1, 9140,
         "detail.choice.curve"},
        {"SpecialRulerRotate", &Options::turn_ruler, Scope::SpecialRuler, "detail.group.special", 0, 1, 1, 0},
        {"SpecialRulerFixAspect", &Options::ruler_aspect, Scope::SpecialRuler, "detail.group.special", 0, 1, 1, 9110},
        {"SpecialRulerWidthRate", &Options::ruler_width, Scope::SpecialRuler, "detail.group.special", 0.01, 1000, 0.01,
         9111, nullptr, &Options::ruler_aspect},
        {"SpecialRulerHeightRate", &Options::ruler_height, Scope::SpecialRuler, "detail.group.special", 0.01, 1000,
         0.01, 9112, nullptr, &Options::ruler_aspect},
        {"SpecialRulerLockAngle", &Options::snap_angle, Scope::AngleRuler, "detail.group.special", 0, 1, 1, 9131},
        {"SpecialRulerLockAngleStep", &Options::ruler_step, Scope::AngleRuler, "detail.group.special", 1, 180, 1, 0,
         nullptr, &Options::snap_angle},
        {"PerspectiveRulerOperation", &Options::perspective, Scope::Perspective, "detail.group.perspective", 0, 5, 1,
         9200, "detail.choice.perspective"},
        {"PerspectiveRulerChangeType", &Options::change_perspective, Scope::Perspective, "detail.group.perspective", 0,
         1, 1, 9210},
        {"PerspectiveRulerAddFisheye", &Options::fisheye, Scope::Perspective, "detail.group.perspective", 0, 1, 1,
         9220},
        {"VectorAllLayer", &Options::vector_all, Scope::Vector, "detail.group.vector", 0, 1, 1, 8000},
        {"VectorUseSmooth", &Options::simplify, Scope::Simplify, "detail.group.vector", 0, 1, 1, 8201},
        {"VectorPinchOperation", &Options::redraw_ends, Scope::Redraw, "detail.group.vector", 0, 2, 1, 8300,
         "detail.choice.fixedEnds"},
        {"VectorConnectByPinch", &Options::redraw_connect, Scope::Redraw, "detail.group.vector", 0, 1, 1, 8340},
        {"VectorSmoothLevel", &Options::redraw_level, Scope::Redraw, "detail.group.vector", 1, 100, 1, 8202, nullptr,
         &Options::simplify},
        {"BrushEnableSnap", &Options::redraw_snap, Scope::Redraw, "detail.group.snapping", 0, 1, 1, 1250},
        {"VectorUseDust", &Options::delete_short, Scope::Correction, "detail.group.vector", 0, 1, 1, 0},
        {"VectorDustSize", &Options::short_length, Scope::Correction, "detail.group.vector", 0, 4096, 0.1, 0, nullptr,
         &Options::delete_short},
        {"VectorChangeCurveKind", &Options::convert_curves, Scope::Correction, "detail.group.vector", 0, 1, 1, 0},
        {"VectorCurveKindToChange", &Options::convert_kind, Scope::Correction, "detail.group.vector", 0, 3, 1, 0,
         "detail.choice.curveConvert", &Options::convert_curves},
        {"ObjectAllLayer", &Options::object_all, Scope::Internal, "detail.group.object", 0, 1, 1, 0},
        {"ObjectSelectable", &Options::object_targets, Scope::Object, "detail.group.object", 0, 2147483647, 1, 4521},
        {"ObjectOperationAtBlank", &Options::blank_actions, Scope::Internal, "detail.group.object", 0, 2147483647, 1,
         4501},
        {"ObjectOperationAtBlank2", &Options::blank_gestures, Scope::Object, "detail.group.object", 0, 2147483647, 1,
         4501},
        {"ObjectAlwaysShowFrame", &Options::always_handles, Scope::Object, "detail.group.object", 0, 1, 1, 0},
        {"ObjectSelectFolder", &Options::object_folder, Scope::Object, "detail.group.object", 0, 1, 1, 0},
        {"ObjectSelectType", &Options::object_combine, Scope::Object, "detail.group.object", 0, 3, 1, 4530,
         "detail.choice.objectSelection"},
        {"ObjectComicFrameSnap", &Options::snap_borders, Scope::Object, "detail.group.object", 0, 1, 1, 0},
        {"ObjectComicFrameLink", &Options::link_borders, Scope::Object, "detail.group.object", 0, 2, 1, 0,
         "detail.choice.frameLink"},
        {"ObjectVectorChangeWidth", &Options::scale_width, Scope::Object, "detail.group.object", 0, 1, 1, 0},
        {"ObjectVectorOperation", &Options::object_vector, Scope::Object, "detail.group.object", 0, 4, 1, 0,
         "detail.choice.objectMode"},
        {"ObjectResizableTransformOperation", &Options::resize_mode, Scope::Object, "detail.group.object", 0, 4, 1, 0,
         "detail.choice.transformMode"},
        {"ObjectUseSnap", &Options::object_snap, Scope::ObjectSnap, "detail.group.object", 0, 1, 1, 0},
        {"Object3DSnap", &Options::model_snap, Scope::Object, "detail.group.scene3d", 0, 1, 1, 4600},
        {"Object3DSnapFlag", &Options::model_snap_flags, Scope::Object, "detail.group.scene3d", 0, 2147483647, 1, 4601,
         nullptr, &Options::model_snap},
        {"Object3DSnapRotationGridInterval", &Options::model_rotation, Scope::Object, "detail.group.scene3d", 1, 360, 1,
         0, nullptr, &Options::model_snap},
        {"Object3DPivotPoint", &Options::model_pivot, Scope::Object, "detail.group.scene3d", 0, 2, 1, 0,
         "detail.choice.pivot"},
        {"Object3DMoveOrientation", &Options::model_axes, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0,
         "detail.choice.axis"},
        {"Object3DRotateOrientation", &Options::model_rot_axes, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0,
         "detail.choice.axis"},
        {"Object3DManipulatorVisibleMove", &Options::handle_move, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0},
        {"Object3DManipulatorVisibleRotate", &Options::handle_rotate, Scope::Object, "detail.group.scene3d", 0, 1, 1,
         0},
        {"Object3DManipulatorVisibleScale", &Options::handle_scale, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0},
        {"Object3DPosingModelAngleLimit", &Options::model_limit, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0},
        {"Object3DUsePersAutoPos", &Options::model_perspective, Scope::Object, "detail.group.scene3d", 0, 1, 1, 0},
        {"Object3DAutoAdjustTargetDistance", &Options::model_distance, Scope::Object, "detail.group.scene3d", 0, 1, 1,
         0},
        {"Object3DGestureDoubleSwipe", &Options::model_pan, Scope::Object, "detail.group.gestures3d", 0, 1, 1, 0},
        {"Object3DGestureMagnify", &Options::model_zoom, Scope::Object, "detail.group.gestures3d", 0, 1, 1, 0},
        {"Object3DGestureRotate", &Options::model_turn, Scope::Object, "detail.group.gestures3d", 0, 1, 1, 0},
        {"Object3DGestureControlCamera", &Options::model_camera, Scope::Object, "detail.group.gestures3d", 0, 1, 1, 0},
        {"Object3DOperationMouseLButton", &Options::model_left, Scope::Object, "detail.group.gestures3d", 0, 8, 1, 0,
         "detail.choice.mouse3d"},
        {"Object3DOperationMouseRButton", &Options::model_right, Scope::Object, "detail.group.gestures3d", 0, 8, 1, 0,
         "detail.choice.mouse3d"},
        {"Object3DOperationMouseMButton", &Options::model_middle, Scope::Object, "detail.group.gestures3d", 0, 8, 1, 0,
         "detail.choice.mouse3d"},
        {"Object3DOperationMouseWheel", &Options::model_wheel, Scope::Object, "detail.group.gestures3d", 0, 8, 1, 0,
         "detail.choice.mouse3d"},
        {"TextFontUniqueName", &Options::font_name, Scope::Text, "detail.group.font", 0, 1, 1, 0},
        {"TextFontStyle", &Options::font_style, Scope::Text, "detail.group.font", 0, 3, 1, 7002,
         "detail.choice.textStyle"},
        {"TextHorizontalRatio", &Options::text_width, Scope::Text, "detail.group.font", 1, 1000, 0.1, 0},
        {"TextVerticalRatio", &Options::text_height, Scope::Text, "detail.group.font", 1, 1000, 0.1, 0},
        {"TextVertical", &Options::vertical, Scope::Text, "detail.group.font", 0, 1, 1, 7004,
         "detail.choice.textDirection"},
        {"TextAntiAlias", &Options::text_aa, Scope::Text, "detail.group.font", 0, 2, 1, 0, "detail.choice.aa"},
        {"TextAlternateHalfMetrics", &Options::punctuation, Scope::Text, "detail.group.font", 0, 1, 1, 0},
        {"TextFontName", &Options::font_family, Scope::Text, "detail.group.font", 0, 1, 1, 7000},
        {"TextFontSize", &Options::font_size, Scope::Text, "detail.group.font", 0.1, 2048, 0.1, 7001},
        {"TextWrapping", &Options::wrap, Scope::Text, "detail.group.paragraph", 0, 1, 1, 0},
        {"TextAlignment", &Options::alignment, Scope::Text, "detail.group.paragraph", 0, 2, 1, 7003,
         "detail.choice.alignment"},
        {"TextAlignmentJustify", &Options::justify, Scope::Text, "detail.group.paragraph", 0, 3, 1, 0,
         "detail.choice.justify", &Options::wrap},
        {"TextTextAlignment", &Options::frame_alignment, Scope::Text, "detail.group.paragraph", 0, 2, 1, 0,
         "detail.choice.alignment", &Options::wrap},
        {"TextLineSpaceType", &Options::line_space_type, Scope::Text, "detail.group.paragraph", 0, 1, 1, 0,
         "detail.choice.spacingUnits"},
        {"TextLineSpace", &Options::line_space, Scope::Text, "detail.group.paragraph", -1000, 2000, 0.1, 0},
        {"TextLineSpacePercent", &Options::line_spacing, Scope::Text, "detail.group.paragraph", 1, 1000, 0.1, 0},
        {"TextTateChuYoko", &Options::inline_digits, Scope::Text, "detail.group.paragraph", 0, 10, 1, 0},
        {"TextWordSpace", &Options::letter_space, Scope::Text, "detail.group.paragraph", -1000, 2000, 0.1, 0},
        {"TextTsume", &Options::condense, Scope::Text, "detail.group.paragraph", 0, 100, 0.1, 0},
        {"TextKerningMethod", &Options::kerning, Scope::Text, "detail.group.paragraph", 0, 1, 1, 0,
         "detail.choice.kerning"},
        {"TextStandardLigature", &Options::ligatures, Scope::Text, "detail.group.paragraph", 0, 1, 1, 0},
        {"TextContextualAlternate", &Options::alternate, Scope::Text, "detail.group.paragraph", 0, 1, 1, 0},
        {"TextColorType", &Options::text_source, Scope::Text, "detail.group.paintText", 0, 2, 1, 0,
         "detail.choice.inkChoice"},
        {"TextColor", &Options::text_color, Scope::Text, "detail.group.paintText", 0, 1, 1, 0},
        {"TextOutlineEnable", &Options::outline_text, Scope::Text, "detail.group.paintText", 0, 1, 1, 0},
        {"TextOutline", &Options::outline_style, Scope::Text, "detail.group.paintText", 0, 2, 1, 0,
         "detail.choice.outline", &Options::outline_text},
        {"TextEdgeEnabled", &Options::text_edge, Scope::Text, "detail.group.paintText", 0, 1, 1, 0},
        {"TextEdgeWidth", &Options::edge_width, Scope::Text, "detail.group.paintText", 0.01, 512, 0.1, 0, nullptr,
         &Options::text_edge},
        {"TextEdgeColor", &Options::edge_color, Scope::Text, "detail.group.paintText", 0, 1, 1, 0, nullptr,
         &Options::text_edge},
        {"TextBackgroundEnabled", &Options::text_bg, Scope::Text, "detail.group.paintText", 0, 1, 1, 0},
        {"TextBackgroundColor", &Options::background, Scope::Text, "detail.group.paintText", 0, 1, 1, 0, nullptr,
         &Options::text_bg},
        {"TextBackgroundAlpha", &Options::bg_alpha, Scope::Text, "detail.group.paintText", 0, 100, 1, 0, nullptr,
         &Options::text_bg},
        {"TextRubyFontName", &Options::ruby_font, Scope::Text, "detail.group.ruby", 0, 1, 1, 0},
        {"TextRubySize", &Options::ruby_size, Scope::Text, "detail.group.ruby", 1, 1000, 1, 0},
        {"TextRubyAlignment", &Options::ruby_alignment, Scope::Text, "detail.group.ruby", 0, 2, 1, 0,
         "detail.choice.alignment"},
        {"TextRubyPosition", &Options::ruby_position, Scope::Text, "detail.group.ruby", -1000, 1000, 0.1, 0},
        {"TextRubyDistance", &Options::ruby_distance, Scope::Text, "detail.group.ruby", -1000, 1000, 0.1, 0},
        {"TextRubyWordSpaceJustify", &Options::ruby_mode, Scope::Text, "detail.group.ruby", 0, 4, 1, 0,
         "detail.choice.rubySpacing"},
        {"TextRubyWordSpace", &Options::ruby_space, Scope::Text, "detail.group.ruby", -1000, 1000, 0.1, 0},
        {"TextRotation", &Options::rotation, Scope::Text, "detail.group.transformText", -360, 360, 0.1, 7043},
        {"TextHorizontalSkewAngle", &Options::skew_x, Scope::Text, "detail.group.transformText", -89, 89, 0.1, 0},
        {"TextVerticalSkewAngle", &Options::skew_y, Scope::Text, "detail.group.transformText", -89, 89, 0.1, 0},
        {"TextHorizontalReverse", &Options::flip_x, Scope::Text, "detail.group.transformText", 0, 1, 1, 0},
        {"TextVerticalReverse", &Options::flip_y, Scope::Text, "detail.group.transformText", 0, 1, 1, 0},
        {"TextEnableHandle", &Options::text_handles, Scope::TextObject, "detail.group.transformText", 0, 1, 1, 0},
        {"TextTransformType", &Options::text_transform, Scope::TextObject, "detail.group.transformText", 0, 4, 1, 7044,
         "detail.choice.transformMode"},
        {"TextFixAspect", &Options::text_aspect, Scope::TextObject, "detail.group.transformText", 0, 1, 1, 0},
        {"TextFastPreview", &Options::fast_preview, Scope::Text, "detail.group.textInput", 0, 1, 1, 0},
        {"TextInsertType", &Options::text_insert, Scope::Text, "detail.group.textInput", 0, 2, 1, 0,
         "detail.choice.textInsert"},
        {"TextDragOperationType", &Options::text_drag, Scope::Text, "detail.group.textInput", 0, 2, 1, 7052,
         "detail.choice.textDrag"},
        {"TextToolPropertyKind", &Options::text_apply, Scope::Text, "detail.group.textInput", 0, 1, 1, 7051,
         "detail.choice.textApply"},
        {"TextSelectType", &Options::text_select, Scope::Text, "detail.group.textInput", 0, 2, 1, 7053,
         "detail.choice.textSelect"},
        {"SymmetryRulerLineSymmetry", &Options::line_symmetry, Scope::Symmetry, "detail.group.ruler", 0, 1, 1, 9310},
        {"VectorPointSavedAsRadio", &Options::point_radios, Scope::Internal, "detail.group.vector", 0, 1, 1, 0},
        {"TextVersion", &Options::text_version, Scope::Text, "detail.group.textInput", 0, 6, 1, 0},
        {"TextLatestVersion", &Options::text_latest, Scope::Internal, "detail.group.textInput", 1, 6, 1, 0},
        {"GradationReverseSaved", &Options::stored_reverse, Scope::Internal, "detail.group.gradient", 0, 1, 1, 0},
        {"ShapeSavedVer4", &Options::version4, Scope::Internal, "detail.group.snapping", 0, 1, 1, 0},
    };
    return data;
}
bool Field::applies(const ToolRecipe& r, Form input) const {
    const auto tool = r.tool;
    const auto o = r.output;
    const bool fixed = input == Form::Box || input == Form::Ellipse || input == Form::Polygon;
    const bool line = input == Form::Line || input == Form::Polyline || curve_input(input);
    const bool ordinary =
        o == Output::GuidePath || o == Output::GuideCurve || o == Output::GuideLine || o == Output::GuideOval;
    const bool stroke = tool == Tool::Figure || o == Output::Balloon;
    switch (scope) {
    case Scope::Fixed:
        return fixed && o != Output::Concentric && o != Output::NativeTool && tool != Tool::Zoom && tool != Tool::Text;
    case Scope::Corners:
        return (input == Form::Box || input == Form::Polygon) && o != Output::NativeTool && tool != Tool::Zoom &&
               tool != Tool::Text;
    case Scope::Snap:
        return (tool != Tool::Ruler || ordinary) && (fixed || line) && o != Output::NativeTool &&
               tool != Tool::Gradient && tool != Tool::Zoom && tool != Tool::Text;
    case Scope::Line:
        return (tool != Tool::Ruler || ordinary) && line && o != Output::NativeTool && tool != Tool::Gradient &&
               tool != Tool::Text;
    case Scope::Polyline:
        return !curved_ruler(o) && o != Output::NativeTool && (input == Form::Polyline || input == Form::Cubic) &&
               tool != Tool::Effects && o != Output::Divide && o != Output::Tail && o != Output::Thought;
    case Scope::Paint:
        return stroke && (fixed || input == Form::Polyline || input == Form::Cubic || o == Output::Balloon);
    case Scope::Color:
        return stroke || o == Output::Focus;
    case Scope::Dust:
        return r.area == AreaRule::Particles && tool == Tool::FillRegion;
    case Scope::DustSelect:
        return r.area == AreaRule::Particles && tool == Tool::SelectRegion;
    case Scope::Particles:
        return r.area == AreaRule::Particles;
    case Scope::Fill:
        return (tool == Tool::FillRegion || tool == Tool::SelectRegion) &&
               (input == Form::Flood || r.area == AreaRule::Enclosed);
    case Scope::Flood:
        return input == Form::Flood;
    case Scope::BrushMove:
        return tool == Tool::Move;
    case Scope::Light:
        return tool == Tool::LightMove;
    case Scope::Frame:
        return o == Output::Frame;
    case Scope::Cut:
        return o == Output::Divide;
    case Scope::Balloon:
        return o == Output::Balloon;
    case Scope::Tone:
        return o == Output::Balloon || tool == Tool::Effects;
    case Scope::Tail:
        return o == Output::Tail || o == Output::Thought;
    case Scope::Stream:
        return tool == Tool::Effects;
    case Scope::Speed:
        return o == Output::Speed;
    case Scope::Focus:
        return o == Output::Focus;
    case Scope::Ruler:
        return tool == Tool::Ruler;
    case Scope::NormalRuler:
        return tool == Tool::Ruler && ordinary;
    case Scope::SpecialRuler:
        return tool == Tool::Ruler && !ordinary && o != Output::Symmetry && o != Output::Perspective;
    case Scope::AngleRuler:
        return tool == Tool::Ruler && !ordinary && o != Output::Perspective;
    case Scope::Perspective:
        return o == Output::Perspective;
    case Scope::Symmetry:
        return o == Output::Symmetry;
    case Scope::Vector:
        return tool == Tool::Inspect || tool == Tool::Push || o == Output::Redraw;
    case Scope::Correction:
        return tool == Tool::Join || tool == Tool::Smooth;
    case Scope::Simplify:
        return tool == Tool::Smooth || o == Output::Redraw;
    case Scope::Redraw:
        return o == Output::Redraw;
    case Scope::Object:
        return tool == Tool::Object;
    case Scope::ObjectSnap:
        return tool == Tool::Object || tool == Tool::Text || tool == Tool::Inspect;
    case Scope::Text:
        return tool == Tool::Text;
    case Scope::TextObject:
        return tool == Tool::Text || tool == Tool::Object;
    case Scope::Internal:
        return false;
    }
    return false;
}
bool Field::enabled(const Options& v) const {
    if (gate && (v.*gate) == negate)
        return false;
    if (gate == &Options::bundle_jitter && !v.bundle)
        return false;
    if (gate == &Options::touch_vector && !v.include_outline)
        return false;
    return true;
}
bool Field::visible(const Options& v) const {
    if (member == Member{&Options::width_rate} || member == Member{&Options::height_rate})
        return !v.aspect_mode;
    if (member == Member{&Options::width} || member == Member{&Options::height})
        return v.aspect_mode;
    if (member == Member{&Options::radius})
        return v.round_by;
    if (member == Member{&Options::roundness})
        return !v.round_by;
    if (member == Member{&Options::line_color})
        return v.line_source == 2;
    if (member == Member{&Options::fill_color})
        return v.fill_source == 2;
    if (member == Member{&Options::text_color})
        return v.text_source == 2;
    if (member == Member{&Options::line_space})
        return !v.line_space_type;
    if (member == Member{&Options::line_spacing})
        return v.line_space_type;
    if (member == Member{&Options::focus_angle})
        return !v.focus_gap_mode;
    if (member == Member{&Options::focus_gap})
        return v.focus_gap_mode;
    if (member == Member{&Options::divisions})
        return v.tick_unit == 7;
    return true;
}
}  // namespace parameters
}  // namespace retas::studio
