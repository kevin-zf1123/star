#include "retas/capacity.hpp"
#include "retas/airbrush_effect_tool.hpp"
#include "retas/vector_airbrush_effect.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include "retas/raster_export.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/layer_plane.hpp"
#include "retas/eps_export.hpp"
#include "retas/swf_export.hpp"
#include "retas/score.hpp"
#include "retas/score_csv.hpp"
#include "retas/score_sound.hpp"
#include "retas/shape_tool.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/tool_preferences.hpp"
#include "retas/line_tool_preferences.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/gradation_tool.hpp"
#include "../vector/vector_shape_gradation.hpp"
#include "retas/consecutive_fill.hpp"
#include "retas/line_volume.hpp"
#include "../tools/vector/stylos_filter_range.hpp"
#include "retas/line_color.hpp"
#include "retas/vector_eraser_tool.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "retas/vector_brush_stroke.hpp"
#include "retas/stylos_pen.hpp"
#include "retas/stylos_line_push.hpp"
#include "retas/vector_fill_menu.hpp"
#include "retas/vector_clear_menu.hpp"
#include "retas/clear_menu.hpp"
#include "retas/joint_line.hpp"
#include "retas/vector_line_smooth.hpp"
#include "retas/vector_line_smooth_command.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/vector_node_flags.hpp"
#include "retas/consecutive_fill_archive.hpp"
#include "retas/batch_set_archive.hpp"
#include "retas/management_file.hpp"
#include "retas/cel_folder.hpp"
#include "retas/cut_folder.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/cut_folder_model_path.hpp"
#include "retas/model_thumbnail.hpp"
#include "mn6_json.hpp"
#include "color_process.hpp"
#include "batch_workflow.hpp"
#include "score_workflow.hpp"
#include "cut_swf_export.hpp"
#include "score_audio.hpp"
#include "pressure_workflow.hpp"
#include "retas/score_workflow.hpp"
#include "retas/stamp_tool.hpp"
#include "retas/floating_transform.hpp"
#include "retas/frame_move.hpp"
#include "retas/vanishing_point_move.hpp"
#include "retas/document_geometry.hpp"
#include "retas/paper_setting.hpp"
#include "retas/gray_view.hpp"
#include "retas/move_plane.hpp"
#include "retas/tsf.hpp"
#include <algorithm>
#include "number.hpp"
#include <charconv>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>

namespace {
void usage(std::ostream& out) {
    out << "Usage: paintman_process input output operation [options]\n"
        << "Batch/sequence: batch-files recipe - [--global KIND pref.pff --settings ITEM pref.pff]; batch-current recipe output --document frame [--native]; batch-sequence recipe - --frame path ...; sequence-preview frame - --frame path ... --steps N; motion-check frame output.png --frame path ... --steps N [--tick-ms N --prefs file].\n"
        << "Color operations (indices are zero-based; color64 is AAAABBBBGGGGRRRR hex):\n"
        << "  color-prefs-native root|- root|- [--palette-in file --palette-out file --save-policy safe|native]\n"
        << "    native color preference routes accept --pref-code-page (default20127); for color-replace this option requires --rules-from-prefs\n"
        << "    [--use-alpha int --foreground64 hex --background64 hex --current-sample int --color-mode uint16]\n"
        << "    [--swatch64 index hex --pick-palette index foreground|background --assign-palette index foreground|background]\n"
        << "    [--pick-chart file page item foreground|background --chart-ref A..E path visible]\n"
        << "  color-replace-prefs-native root|- root|- --pref-subkey BatchSet\\\\BatchListN\\\\BatchItemN\n"
        << "    [--rules-in file --rules-out file --add-columns int --del-columns int | --replace-row source64 destination64 done ...]\n"
        << "  palette-convert input.scs|cpf output.scs|cpf [--save-policy safe|native|exact]\n"
        << "  color-chart-convert input.rcc|ccf output.rcc|ccf [--save-policy safe|native|exact]\n"
        << "  color-chart-current input output --color64 hex [--use-alpha int --slot foreground|background --item page item --save-policy safe|native|exact]\n"
        << "  color-chart-extract input.cel output.rcc|ccf\n"
        << "  color-chart-palette-restore root root|- --slot A..E [--pref-code-page number]\n"
        << "  color-replace-rules input.src|crf|- output.src|crf [--replace-row source64 destination64 done ...]\n"
        << "  color-replace-generate input.cel output.src|crf --reference destination.cel\n"
        << "  color-replace input.cel output.cel --rules file [--target input.cel output.cel ...]\n"
        << "    or --rules-from-prefs root --pref-subkey BatchSet\\\\BatchListN\\\\BatchItemN\n"
        << "CEL operations:\n"
        << "  selection-to-layer --selection x y width height | --selection-all\n"
        << "  Append one canonical1bit selection layer. Selection is an explicit runtime request, not read from CEL; artwork target indices are unused.\n"
        << "  airbrush-effect  --px radius | --mm radius [--layer index --plane index]\n"
        << "  airbrush-samples --px radius | --mm radius --point x y --point x y ...\n"
        << "  line-width       --width-type add|sub|mult|div|const [--px amount | --mm amount | --width-factor value --width-whole 0|1 --width-rect x y width height --layer index --plane index]\n"
        << "  Line width supports raster Add/Sub and native16x connected open/closed vector Lines in all five modes. --width-rect uses owner pixels; --width-whole 0 inserts and edits selected width nodes, while1 changes intersecting Lines directly. The default uses the complete owner frame. Shared/retained endpoints and caches rebuild after edits. Vector coordinates are bounded to +/-134217727 raw units. Marked Face siblings skip; a current Face rejects. Div multiplies its factor.\n"
        << "  joint-line, line-smooth, line-width and line-push accept --minimum-width-on 0|1 for saved previews.\n"
        << "  Stylos drawing width, line, curve and polyline gestures accept --stylos-platform win32|mac-i386.\n"
        << "  Native width menu packets accept --selection x y width height or --selection-all in document pixels, plus --width-menu-flags uint32 and --width-vector-indication 0|1 as explicit context snapshots. Flags1 uses WholeLine; flags0 with indication edits marked models, and flag32 selects the direct path.\n"
        << "  joint-line       [--stylos-platform win32|mac-i386 --gather-vector-edge 0|1 --px gap | --mm gap --joint-rect x y width height --smooth-line 0|1 --smooth-vector-width 0|1 --smooth-dist-px pixels --smooth-dist-mm millimeters --layer index --plane index --joint-menu --joint-alternate-mode 0|1 --joint-reference-origin x y --selection x y width height | --selection-all]\n"
        << "  Vector Join merges sampled overlap corridors, closes short endpoint gaps, then extends endpoints. Gather merges two same-plane endpoint Lines, moves cross-plane endpoints, or extends a singleton. Width smoothing uses the selected px/mm unit mode; --smooth-line 1 smooths consumed overlap merges and same-plane endpoint pairs.\n"
        << "  Joint menu flags or selection options capture native reference context. Rectangles use reference pixels; --joint-reference-origin supplies its document origin. An active selection uses its stored bounds, optionally overridden by --joint-rect; a cleared selection uses the complete carrier and ignores that override. Alternate mode requires a vector target.\n"
        << "  line-push --point-raw x y ... [--push-mode fixed-ends|fixed-far-end|free-ends|translate --push-power n --px radius|--mm radius --minimum-width-on 0|1 --stylos-platform win32|mac-i386 --layer index --plane index]\n"
        << "  line-smooth      [--stylos-platform win32|mac-i386 --prefs owner-pref.pff --smooth-level level --smooth-corner 0|1 --smooth-whole 0|1 --smooth-marked-only 0|1 --smooth-rect x y width height --layer index --plane index]\n"
        << "  line-smooth-command [--prefs owner-pref.pff --smooth-level value --smooth-corner value --smooth-whole value --smooth-app-flags uint32 --smooth-target-enabled 0|1 --selection x y width height | --selection-all --layer index --plane index]\n"
        << "  Local9009 captures runtime context: app flag0x1 uses WholeLine; without it an owner marker selects marked curves and app flag0x20 supplies WholeLine. An active selection without that owner marker skips. Selection rectangles use document pixels; raw nonzero SmoothCorner selects corner smoothing.\n"
        << "  Vector line smoothing fits stored curve spans and prunes width nodes. Whole mode bypasses inner span gates; the outer rectangle gate still applies. Marked mode uses the stored curve marks.\n"
        << "  node-flags       [--node-flags-set 0|1 --node-flags-app-flags uint32 --selection x y width height | --selection-all --layer index --plane index]\n"
        << "  Local vector commands9010/9011 set or clear physical start/end side flags and rebuild stored endpoint descriptors. The app flags and captured selection determine marked-curve processing.\n"
        << "  line-color       --color64 hex [--whole-vector 0|1 --color-rect x y width height --layer index --plane index]\n"
        << "  vector-fill | vector-change-gray --color64 hex [--vector-app-flags uint32 --vector-target-enabled 0|1 --selection x y width height|--selection-all --layer index --plane index]\n"
        << "  clear            [--vector-app-flags uint32 --selection x y width height|--selection-all --layer index --plane index]\n"
        << "  vector-clear     [--vector-app-flags uint32 --vector-target-enabled 0|1 --selection x y width height|--selection-all --layer index --plane index]\n"
        << "  Vector menu Fill/Gray preserve native material and alpha rules; app flags default1. Marked Clear defaults0x200. Paint Clear records admitted prelude history; Vert Clear records history for eligible FullPlane or positive actual selection scope. Caller-enabled Select208 supports Pure-Line FullPlane and nonFull marked Whole (bit0 and0x10 clear): bit0 clear requires the child scope marker; bit0 set does not. Whole uses ANY MC mark, keeps empty LCs and still requires actual state3/4 masks. Point (bit0 set, actual state2/3/4) supports ANY/ALL via low4 and wins over low0x10; selected spans detach without Region materialization. Marked Trim (bit0 clear, low0x10 set) partitions unmarked MC runs, ignores low4 and requires child scope; context adds new LC caches. Active Paint children can trigger the same Pure sibling routes; Paint children are skipped, so only-Paint Select requests do nothing. All Select Pure branches record no Clear history.\n"
        << "  LCOL accepts native16x vector Lines and Paint/Select Faces. WholeVector1 recolors complete intersecting objects and detaches Face materials. WholeVector0 cuts Line runs or intersects Face patches with same-DPI Border topology, preserving inherited materials outside the selected patch. Accepted equal colors still own history. --color-rect uses owner pixels.\n"
        << "  vector-erase-point|vector-erase-whole|vector-erase-trim --erase-rect x y width height [--layer index --plane index]\n"
        << "  stylos-erase uses the ordered, marked drawing planes and the same stroke options as vector-erase-stroke, plus --stylos-platform win32|mac-i386.\n"
        << "  vector-erase-stroke --erase-sample x y pressure ... [--erase-mode point|whole|trim --pattern 0|1 --pen-px width|--pen-mm width --pressure-on 0|1 --minimum-width-on 0|1 --selection x y width height|--selection-all --layer index --plane index]\n"
        << "  Eraser samples are ordered document-pixel coordinates at identity view, pressure0..1. Pattern0 draws Square and Pattern1 Circle; release occurs once at the final sample.\n"
        << "  stylos-pen --pen-sample x y pressure ... [--minimum-width-on 0|1 --stylos-platform win32|mac-i386 --magnet-on 0|1 --magnet-power 1..3 --pen-shift-sample x y pressure --in-on 0|1 --out-on 0|1 --in-length-px n|--in-length-mm n --out-length-px n|--out-length-mm n --direct-draw 0|1 --sharpen-corner 0|1 --color64 hex --pen-px width|--pen-mm width --pressure-on 0|1 --sampling 0|1 --sampling-level 1..20 --layer index --plane index]\n"
        << "  vector-brush-stroke --color64 hex --brush-sample x y pressure ... [--pattern int32 --interval int32 --pen-px width|--pen-mm width --pressure-on 0|1 --sampling 0|1 --sampling-level 1..20 --mask-mode 0|1 --selection x y width height|--selection-all --layer index --plane index]\n"
        << "  Brush samples are ordered document-pixel coordinates at identity view; the final sample releases once. Pattern1 draws Circle; every other int32 draws Square. Nonpositive interval gives zero spacing; positive interval is a diameter percentage (default15); size pressure is optional and defaults off.\n"
        << "  The rectangle uses owner pixels. Point erases hit spans; Whole erases complete Lines; Trim extends Vert-Line hits to peer intersections or endpoints and partitions Paint Line members. Paint edits rebuild adjacent Regions.\n"
        << "  shape-ellipse    --center-raw x y --radii-raw x y [--angle degrees] [--pen-px width | --pen-mm width] [--color64 hex --layer index --plane index]\n"
        << "  shape-rectangle  --center-raw x y --radii-raw x y [--angle degrees] [--pen-px width | --pen-mm width] [--color64 hex --layer index --plane index]\n"
        << "  shape-polygon    --polygon-points count --center-raw x y --radii-raw x y [--angle degrees] [--pen-px width | --pen-mm width] [--color64 hex --layer index --plane index]\n"
        << "  shape            --center-raw x y --radii-raw x y [--prefs owner-pref.pff --shape-type 0|1|2 --polygon-points count]\n"
        << "  Shape operations also accept --create-line 0|1 --create-fill 0|1 --fill-color64 hex. At least one pass must be enabled.\n"
        << "  Native Paint/Select targets accept Shape fill, outlines and filled rings at the current owner DPI, with exact Color64, target intersections and material merging.\n"
        << "  Vert-Line and Paint pure-Line targets accept Shape outlines; CreateFill is rejected by the native target gate.\n"
        << "  polyline         --point-raw x y --point-raw x y ... [--curve 0|1 --close-shape 0|1 --pen-px width | --pen-mm width --minimum-width-on 0|1 --color64 hex --layer index --plane index]\n"
        << "  Polyline raw nodes are owner-local 1/16-pixel integers; straight and quadratic paths support fill and outline.\n"
        << "  Polyline also accepts --create-line 0|1 --create-fill 0|1 --fill-color64 hex; fill-only closes its contour.\n"
        << "  Polyline minimum-width-on affects Paint/Select outlines; other admitted routes keep native output. Default0.\n"
        << "  Native Paint/Select targets accept Polyline fill, outline and combined paths at the current owner DPI, including quadratic paths and boundary intersections. Vert-Line and pure-Line targets accept persistent outlines.\n"
        << "  Shape and Polyline accept --prefs owner-pref.pff and --units px|mm. Explicit options override loaded preferences.\n"
        << "  Shape, Polyline and Line/Curve accept --selection x y width height or --selection-all in document pixels. Rectangle bounds are retained; the target adapter determines supported vector selection paths.\n"
        << "  line             --start-raw x y --end-raw x y [--pen-px width | --pen-mm width --color64 hex]\n"
        << "  curve            --start-raw x y --end-raw x y --control-raw x y [--pen-px width | --pen-mm width --color64 hex]\n"
        << "  Line/Curve accept fractional owner-local raw1/16 coordinates, --prefs, --units px|mm, --in-on/--out-on and matching --in-length-px|mm/--out-length-px|mm. --minimum-width-on 0|1 controls minimum line width and the saved previews.\n"
        << "  Raster targets use native integer-circle overwrite. Vector Vert-Line and Paint pure-Line targets create persistent geometry with native taper profiles; Curve control is the direct quadratic control point.\n"
        << "  pressure-setting input output [--input-kind file|pff|native --output-kind file|pff|native|none --point x y ... --rebuild --sample pressure ... --input-source tablet|mouse --dump-table --pref-code-page cp]. Input - starts with identity; output - samples without writing.\n"
        << "  gradation        --start-raw x y --end-raw x y [--gradient-type 1|2 --minor-ratio value --add 0|1 --dither 0..3 --stop64 hex position ... --prefs owner-pref.pff --selection x y width height|--selection-all --vector-app-flags uint32 --shape-mark-all --layer index --plane index]\n"
        << "  Shape GRAD accepts --shape-mark-all to mark every Shape on the current combined child before capture. Canonical CEL does not retain these transient marks.\n"
        << "  Gradation axes use integer owner-local raw1/16 coordinates. Explicit stops replace the loaded list; Type2 uses the perpendicular/axis radius ratio.\n"
        << "  Paint/Select vector gradation replaces Face materials. Vector app flags default1 for spatial selection; clearing bit0 uses marked Faces when the plane has a scope marker. Shape combined targets replace the first Face of each marked Shape only when the current child scope marker is nonzero; app flags and spatial selection are ignored.\n"
        << "  consecutive-fill --fill-row color64 document-x document-y done ... --fill-family 1..18 ... [--color-margin 0..255 --close-gap-px int32<=200 | --close-gap-mm radius --include-fill 0..2 --whole-vector 0|1 --include-color64 hex ... --shift 0|1 --prefs item.pff --vector-light-line source.cel ...]\n"
        << "  Consecutive Fill uses document-pixel point rows and the last native matching plane; explicit families replace the item family rules.\n"
        << "  Paint vector targets use native16x saved Region boundaries, signed nonzero gap prepasses and Include0/2 (or Shift), with lowest-free sparse Face allocation and gradient/texture replacement by solid color. Material-equivalent unoutlined seams dissolve through ordered boundary reconstruction. Include1 with --whole-vector 1 recolors linked pure-line0x21120001 records by exact previous Face color or enabled custom colors, preserving topology. WholeVector0 splits visible linked lines into consecutive seed-Region membership runs and rebuilds retained cut profiles; it rejects extended Line records and missing Loop lanes. --include-color64 accepts up to three custom keys in order; WholeVector defaults0. Colors retain full64-bit words; vector changes do not increment changed_pixels. Prepared LightColor references sample in order; missing LightLine references fall back normally. Positive gap repairs open contours through native split/connector and Region reconstruction. Negative effective raw gap retains the seed without a connector, then requeries and materializes pending Regions; raw0 skips the driver. Active raster rows still reject negative effective radii. Repeated --vector-light-line files copy geometry from the current Paint32/64 owner in source order, using checked owner-origin translation; each source selects its first Region and the generated target selects its last containing Region. Sources require native Paint/pure-Line children; VertexLine conversion and raster LightLine sources remain unsupported. Source LC and materials are omitted.\n"
        << "  stamp            --source-point x y --stamp-point x y ... [--source source.cel --source-layer index --source-plane index --layer index --plane index --pen-px width --prefs stamp.pff]\n"
        << "  Stamp accepts ordered --stamp-point x y (pressure1) and --stamp-sample x y pressure (0..1), --pattern 0|1, --hardness, --pressure-on, --pressure-opacity, --mask-mode, --selection x y width height|--selection-all, and --pen-px|--pen-mm with --units px|mm.\n"
        << "  Stamp converts owner-local integer points to each physical plane's DPI and advances canonical source1/2/8/16/24/32/64 samples without resampling into canonical target1/2/8/16/24/32/64. Source1 is raw black/transmit; source2 codes3/2 are black/white opaque and0/1 transmit; source8 is alpha, source16 alpha/gray and source24 opaque BGR. Source1/2/8/16/24 requires stored blocks at capture and every used sample; unbound samples reject atomically. Target1 sets bits at filtered source alpha BYTE>127; target2 writes black3/transmit0 at BYTE>=127; target8 stores the filtered BYTE. These writers ignore RGB and independent opacity weight; target2 live masks compare native black/white/transmit colors. Targets16/24 copy unweighted source RGB, ignoring source alpha, opacity and Gaussian color weights: target16 writes opaque gray floor((R8+4G8+2B8)/7), target24 opaque BGR. Fresh target24 tiles are white; canonical save may remove all-logical-black24 tiles. Nonzero MaskMode compares live target color (AlphaOnly compares alpha; mode5 treats white RGB as equal). The last point releases with native pressure0 when pressure is enabled; a single-point click keeps its starting pressure.\n"
        << "  EDIT_TRANSFORM_SCALING | EDIT_TRANSFORM_ROTATE [explicit ordered --transform-* steps]; EDIT_TRANSFORM_REVERSE_H/V [--selection rect|--selection-all] execute native floating command adapter\n"
        << "  transform        --selection x y width height | --selection-all --transform-scale sx sy anchor-x anchor-y | --transform-rotate degrees pivot-x pivot-y | --transform-reverse horizontal|vertical ... [--layer index --plane index]\n"
        << "  Transform steps execute in option order; scale factors must be positive and rotations use relative signed integer degrees. Consecutive rotations accumulate within int32. Selection is explicit.\n"
        << "  frame-move       [--frame-position world-x world-y --frame-scale percent --frame-angle degrees --frame-preset 0..4 --frame-drag translate|scale|rotate start-x start-y end-x end-y ... --frame-shift 0|1 --frame-cancel --layer index --plane index]\n"
        << "  Frame actions execute in option order with integral world/view samples and an identity view mapping. Origin supports position, translate and presets; Camera also supports scale10..1000 and angle-180..180. Accept adds one history item, including no-op; Cancel restores projected settings and leaves the native dirty flag.\n"
        << "  vanishing-point-move [--vp-press x y alt --vp-move x y --vp-release ... | --vp-click x y alt ... --vp-settings angle-step COLORREF opacity --vp-set index x y selected --vp-cancel --layer index --plane index]\n"
        << "  Vanishing-point actions use integral world/view pixels with identity mapping. Alt is any nonzero int32; empty-space add is limited to ten points, while loaded points above ten remain editable. Settings use angle1|5|10|15|30, 32-bit COLORREF hex and opacity0..100.\n"
        << "  gray-view | CEL_GRAYVIEW  toggle the native opposite companion presentation flag; no pixel conversion or history\n"
        << "  mirror-horizontal | mirror-vertical | rotate-left | rotate-right  transform every native page owner; CEL_MIRRER_HORZ/VERT and CEL_ROTATE_LEFT/RIGHT aliases accepted\n"
        << "  image-size       --image-width value unit reference-dpi --image-height value unit reference-dpi [--image-placement 1..10 --image-custom x y --geometry-confirm 0|1]\n"
        << "  image-resolution --resolution-pixels width height --resolution-dpi value --image-width value unit reference-dpi --image-height value unit reference-dpi [--resample 0|1 --geometry-confirm 0|1]\n"
        << "  Resolution consumes explicit worker pixel dimensions independently of the persisted dialog Lengths. Resample0 retains actual document DPI. Every accepted packet resets history and selection; normal raster depths1/2/8/16/24/32/64 and supported frame/text nodes are admitted.\n"
        << "  Image Size crops or expands the whole document without resampling. Length units0/1/2/3/5/6 mean pixels/cm/mm/inches/points/Q; pixel dimensions must be64..20000. Placement9 centers using signed truncation; placement10 uses the custom point. Successful geometry clears Undo/Redo.\n"
        << "  trim             --trim-rect x y width height [--trim-origin x y --trim-state int32 --geometry-confirm 0|1]\n"
        << "  fit-camera-frame (CEL_FITCAMERAFRAME) [--geometry-confirm 0|1]\n"
        << "  paper-setting (CEL_PAPERSETTING) [--paper-ratio x y --paper-anchor 1..9 --paper-scale 10..100 --paper-frame-position 1..5 --paper-backup 0|1 --geometry-confirm 0|1]\n"
        << "  Trim consumes an explicit helper rectangle and carrier origin, intersects it with the page, and clears history after a geometry change. It does not derive an artwork bounding box. Both geometry routes support raster depths1/2/8/16/24/32/64 and supported frame/text nodes.\n"
        << "  render           [--depth 32|64 --png16 --png-filter none|sub|up|average|paeth --text-font-backend system]\n"
        << "  swf-export       export the first visible native Line/Paint root to a single-frame FWS4 movie, without options\n"
        << "  eps-export       export the first visible native Line/Paint root to EPS, without options\n"
        << "  layer-convert    --convert-family general|binary-color|gradation-color|indication [--depth 32|64 --keep-source 0|1 --layer index --text-font-backend system]\n"
        << "  Layer conversion uses saved selected/visible owners; --layer selects exactly one owner. Native Text masks ignore child visibility and use opaque replacement.\n"
        << "  raster-export    [--export-size original|pixels|resolution --export-width pixels --export-height pixels --export-dpi dpi --export-whole 0|1 --export-include category 0|1 --export-trace-type int32 --export-trace-value int32 --export-main-line-color64 hex --export-change-main-line-color 0|1 --text-font-backend system]\n"
        << "  Raster export prepares an independent32-bit CEL/DGA document, baking active Adjust into each admitted raster/vector materialization. Categories: draw, paint, raster, draft, modify, indicate, shadow, select, mask, text, frame, shape, ruler, grid, guide, vanishing. Repeated category flags apply in order; source geometry and files remain unchanged.\n"
#if RETAS_HAS_BATCH_SET
        << "BatchSet directory operations:\n"
#else
        << "BatchSet directory operations (unavailable on this platform, GAP-P01):\n"
#endif
        << "  batch-set-prefs  input '-' creates one custom list; --batch-input file.cel ... | --batch-folder directory ... [--batch-output directory --batch-extension cel|dga --name text --fill-row color64 x y done ... --fill-family 1..18 ... --prefs item.pff --wait-time seconds]\n"
        << "  Omit --batch-output to replace input files in place, including discovered folder inputs. --batch-extension requires an explicit output directory.\n"
        << "  Files and folders support flat numbered output with --batch-output directory --batch-prefix text --batch-number int32 --batch-number-kind int32; kind0 increments, any nonzero kind decrements across the whole run. [--batch-divide int32 --batch-cut-folder text]; Divide uses subnumbers01..99 without changing the main number.\n"
        << "  batch-set-copy   copy the input BatchSet directory to a new output directory; no options\n"
        << "  batch-set-run    input is the BatchSet directory and output must be '-'; [--batch-list index --color-margin 0..255 --close-gap-px int32<=200 | --close-gap-mm radius --include-fill 0..2 --shift 0|1]\n"
        << "  batch-set-prefs-native/copy-native/run-native use GLOBAL preference roots with BatchSet/BatchListN/BatchItemN leaves. Native routes accept --pref-code-page (default20127) for ACP recipe strings. Native copy accepts --batch-open-folder, --batch-output, --batch-prefix, --batch-number and --batch-number-kind as defaults for absent machine fields. Saves require resolved OpenFolder and all Output fields. Native run performs environment load; --batch-documents is required when an Output Path needs Documents fallback. Both runners accept --cf6-image-extension for catalog scanning.\n"
        << "  Batch execution supports explicit CEL/DGA files saved back to input, mirrored or numbered into an existing directory, and recursive folder inputs mirrored or flat-numbered into an existing directory. Output conflicts reject before writes.\n"
        << "CutFolder metadata operations (.mn6 / .mng / cfinfo.cf6):\n"
        << "  mng-catalog      input directory, output '-'; discover per-MNG sorted subfolders and publish their CF06 metadata. [--cf6-image-extension png ... --pref-code-page number]\n"
        << "  mn6-copy | mn6-info  lossless CT06 archive copy / complete raw JSON (info output '-'); no options\n"
        << "  mn6-model-paths  input CT06, output '-'; --model-root native-Win32-path resolves model references without image access.\n"
        << "  mn6-model-repath input CT06, output file; --model-root native-Win32-path and repeat --model-bound-path index path replace explicit model path fields.\n"
        << "  model-thumbnail-info  input image, output '-'; inspect FF07/CEL-DGA key1 or generate with a core image decoder. No options.\n"
        << "  model-thumbnail  input image, output TGA; export a nonempty thumbnail as bottom-up RLE BGRA32. No options.\n"
        << "  model-thumbnail-store  input generic image, output file; retain valid FF07 or generate and append FF07 atomically. No options.\n"
        << "  mn6-create       input '-' creates root archive defaults; --mn6-kind uint16 and nine ordered --mn6-label-hex byte-strings supply resource labels.\n"
        << "  cut-root-create  input '-' or a CT06 metadata source, output existing parent directory; nine --mn6-label-hex labels. [--mn6-kind uint16 --root-name name --root-name-kind int32 --root-layers int32 --root-omit-bg int32 --root-key index flag --root-inbetween index flag --root-field38 int32 --root-field54 int32]\n"
        << "  cut-root-load | cut-root-save | cut-root-admit  input metadata file (admit: directory), output '-'; --model-root native-Win32-root and nine --mn6-label-hex labels. [--model-location native-path host-path ... --cf6-image-extension ext ...] Load/admit may write generated source thumbnails; save publishes bound MN6/MNG.\n"
        << "  cut-export-swf   input MN6/MNG, output directory --swf-channels mask1/2/4/8; same model root/labels as cut-root-load, direct vector movies only\n"
        << "  cut-root-children  same load settings; ordered [--root-child-mask uint32 | --root-child-clear-mask uint32 ...], default expand0. Retain child owners between actions, then explicitly Close.\n"
        << "  cut-root-cache  same load settings; acquire input as lease0, then ordered [--root-cache-acquire metadata | --root-cache-release lease | --root-cache-expand lease mask ...], finally Close all remaining owners.\n"
        << "  batch-set-resolve-native  input global preference root, output '-' for JSON or a native output root; --batch-documents absolute-path supplies Shell Documents fallback. [--cf6-image-extension png ... --batch-open-folder text --batch-prefix text --batch-number int32 --batch-number-kind int32]\n"
        << "  cf6-write        input '-' creates defaults; [--cf6-field70 int32 --cf6-field74 int32 --cf6-entry filename number position ...]; entries replace the complete collection; UTF8 arguments encoded by --pref-code-page (default20127)\n"
        << "  cf6-copy | cf6-info  strict lossless CF06 copy / raw records JSON (info output '-'); no options\n"
        << "  cf6-refresh      input directory and output '-'; refresh cfinfo.cf6 and explicitly close. [--cf6-image-extension png ... --pref-code-page number] supplies registry class1/flag0x10 extensions; CEL/DGA use their archive probe.\n"
        << "  mng-write        input '-' creates tag0=0; otherwise edits input bytes. Repeat --mng-string tag text or --mng-int tag int32 in order. Strings require ASCII.\n"
        << "  mng-copy         copy bounded input bytes exactly, including opaque tails; no options\n"
        << "  mng-string | mng-integer  input.mng '-' --mng-tag uint32; first match, string bytes as hex / decimal int initialized to0\n"
        << "  Native MNG edits overwrite length and payload in place; changing a matched value's length can damage following records. Files publish atomically after all edits.\n"
        << "SXF operations:\n"
        << "  score-new        use input General as a template [--frames count --layers count --add-bg 0|1]\n"
        << "  score-cut-create New CutFolder + optional SXF; same cut-root-create options, --frames Length [--create-score 0|1 --add-bg 0|1]; CreateScore defaults1\n"
        << "  score-context    open Score and associate its admitted parent CutFolder; output '-' or SXF/CSV/TSF Save As path [--refresh]\n"
        << "  score-export-pages output CUT directory --three-seconds N --all-frames N [--image-format cel|png|...] [--font-family NAME --font-dpi 96 --screen-dpi 96]\n"
        << "  score-export-swf output directory --swf-key 0|1 --swf-inbetween 0|1; export each associated CutFolder column as a timeline\n"
        << "  score-motion-check output '-' or PNG [--stylos --metadata-code-page number --prefs MotionCheck.pff --first zeroBased --last inclusive --selected boundaryA boundaryB --steps count --tick-ms ms --command number ...]\n"
        << "  score-motion-settings output PFF [--prefs old.pff --accepted accepted.pff --result modalResult]; result2 cancels,1219 saves and starts whole playback\n"
        << "  Score context/playback accepts optional --model-root nativePath, nine --mn6-label-hex labels and repeated --cf6-image-extension ext; playback leaves preferences/SXF unchanged and emits headless audio requests\n"
        << "  score-general    [--frames count --layers count --fps value --scene-number value --cut-number value --frame-display value --guide-line value --page value]\n"
        << "  score-exposure   --layer index --frame first --count count --label text [--bank primary|derived]\n"
        << "  score-clear      --layer index --frame first --count count [--bank primary|derived]\n"
        << "  score-name       --layer index --name text\n"
        << "  score-order      --order index,index,...\n"
        << "  score-layer-insert --index -1|index --name text\n"
        << "  score-layer-delete --layer index\n"
        << "  score-frame-insert --index -1|index --count count [--adjust-motion 0|1]\n"
        << "  score-frame-delete --index -1|index --count count [--adjust-motion 0|1]\n"
        << "  score-copy       copy native primary numbering into derived exposures\n"
        << "  score-direction  --text text --mode number\n"
        << "  score-lane       --lane 0..6 --visible 0|1\n"
        << "  score-tsf        export a native 5600 TSF scaffold from Derived exposures; writes .tsf, without external assets\n"
        << "  score-csv        export both complete exposure banks and Voice to native Chinese GB18030 CSV, without options\n"
        << "  score-sound-bind --sound file.wav|file.aif|file.aiff [--sound-mode copy|reference]; copy into the input Score folder by default\n"
        << "  score-sound-clear [--sound-delete-file 0|1]; default detaches the opened audio, 1 explicitly deletes the bound file\n"
        << "  score-sound-play output WAV or '-' [--sound-first frame --sound-last boundary --sound-selection-mode mode --sound-fixed-rate uint32 --sound-output-rate Hz --sound-command 41042|41043]; --sound-device 1 explicitly opens a device with output '-'\n"
        << "  score-sound-stop output '-'; sound routes accept --sound-code-page 20127|932|936|949|950|1252|65001 (0 selects Windows ACP)\n"
        << "  score-sound-info input.sxf '-' [--sound-tick600 uint32]; read metadata and an optional byte waveform sample at a 1/600-second tick\n"
        << "  Sound edits add no Undo item. Save to another folder recomputes the audio reference and leaves the audio at its current location. PCM WAV/classic AIFF support is bounded; fractional waveform uses explicit16.16 quantization, and device playback is opt-in.\n"
        << "Preference operations (input '-' creates defaults; otherwise reads the owner's pref.pff):\n"
        << "  shape-prefs      [--shape-type value --polygon-points value --pen-px value --pen-mm value --color64 hex --create-line value --create-fill value --fill-color64 hex]\n"
        << "  polyline-prefs   [--curve value --close-shape value --pen-px value --pen-mm value --color64 hex --create-line value --create-fill value --fill-color64 hex]\n"
        << "  line-prefs       [--pen-px value --pen-mm value --in-on value --in-length-px value --in-length-mm value --out-on value --out-length-px value --out-length-mm value]\n"
        << "  line-smooth-prefs [--smooth-level value --smooth-corner value --smooth-whole value --pen-type value --pen-px value --pen-mm value --pressure-on value --sync-view-scale value]\n"
        << "  shape/polyline/line/line-smooth/gradation/stamp-prefs-native use preference roots and their Tool/<owner>/pref.pff, with the matching *-prefs options; input '-' uses defaults.\n"
        << "    Native tool preferences and pff-close-native accept --pref-code-page 20127|932|936|949|950|1361|1252|65001 (default20127); --pref-subkey is UTF8 and is encoded explicitly.\n"
        << "  consecutive-fill-prefs-native requires --pref-subkey BatchListN\\BatchItemN (one-based); it edits only that item leaf. pff-close-native accepts --pref-subkey (default Tool\\LineSmoothTool), requires output '-', and closes without pending values.\n"
        << "  LineTool preferences also accept --magnet-on value --magnet-power value --angle-lock value --pattern-rect value; color is runtime state.\n"
        << "  gradation-prefs  [--gradient-type value --add value --dither value --angle-lock value --stop64 hex position ... | --empty-stops]\n"
        << "  consecutive-fill-prefs [--fill-row color64 document-x document-y done ... --fill-family 1..18 ...]\n"
        << "  stamp-prefs      [--pen-px value --pen-mm value --pressure-on value --pressure-opacity value --mask-mode value --hardness value --interval value --pattern value]\n"
        << "  Consecutive Fill preferences are a native item field fragment in PFF framing; they do not represent a complete BATP collection.\n"
        << "  Shape/Polyline preferences accept --magnet-on value --magnet-power value --angle-lock value. Shape also accepts --hv-rate-lock value --rate-width value --rate-height value --start-center value --use-rotate value.\n"
        << "  Preference writes preserve unknown records; ShapeTool, PolylineTool and the shared Line/Curve LineTool use separate files with bare key labels.\n"
        << "Collection and frame indices start at zero. Render writes PNG; edits write CEL/DGA or SXF.\n"
        << "--png16 selects 64-bit composition regardless of --depth. Score text arguments require ASCII.\n"
        << "Shape coordinates are owner-local 1/16-pixel integers; colors use AAAABBBBGGGGRRRR hexadecimal payloads and target material projection.\n"
        << "Score lanes: 0 key animation, 1 inbetween, 2 voice, 3 sound, 4 camera, 5 direction, 6 info.\n";
}
using retas::cli_detail::number;
template <class Char> std::string text(const Char* value) {
    const auto utf8 = std::filesystem::path(value).u8string();
    return {utf8.begin(), utf8.end()};
}
retas::PngFilter filter(std::string_view value) {
    if (value == "none")
        return retas::PngFilter::None;
    if (value == "sub")
        return retas::PngFilter::Sub;
    if (value == "up")
        return retas::PngFilter::Up;
    if (value == "average")
        return retas::PngFilter::Average;
    if (value == "paeth")
        return retas::PngFilter::Paeth;
    throw std::invalid_argument("Unknown PNG filter");
}
std::uint64_t packed_color(std::string_view hex) {
    if (hex.starts_with("0x") || hex.starts_with("0X"))
        hex.remove_prefix(2);
    std::uint64_t color{};
    const auto parsed = std::from_chars(hex.data(), hex.data() + hex.size(), color, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != hex.data() + hex.size())
        throw std::invalid_argument("Invalid packed Color64");
    return color;
}
std::int32_t enabled(std::string_view text) {
    const auto value = number<std::int32_t>(text);
    if (value != 0 && value != 1)
        throw std::invalid_argument("Shape pass option requires 0 or 1");
    return value;
}
retas::Bytes score_text(std::string_view value) {
    if (std::any_of(value.begin(), value.end(), [](unsigned char byte) { return byte >= 128; }))
        throw std::invalid_argument(
            "Score CLI text currently requires ASCII; native encoded byte strings remain available through the core API");
    return {value.begin(), value.end()};
}
void json_string(std::ostream& out, std::string_view value) {
    out << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\')
            out << '\\' << char(c);
        else if (c < 32)
            out << "\\u00" << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
        else
            out << char(c);
    }
    out << '"';
}
struct Options {
    std::optional<std::string> model_root;
    std::vector<std::pair<std::uint32_t, std::string>> model_bound_paths;
    std::vector<retas::CutFolderModelLocation> model_locations;
    struct RootChildAction {
        bool clear;
        std::uint32_t mask;
    };
    std::vector<RootChildAction> root_child_actions;
    struct RootCacheAction {
        enum Kind { Acquire, Release, Expand } kind;
        std::string path;
        std::uint32_t lease{}, mask{};
    };
    std::vector<RootCacheAction> root_cache_actions;
    std::optional<std::string> cut_root_name;
    std::optional<std::int32_t> cut_root_name_kind, cut_root_layers, cut_root_omit_bg, cut_root_field38,
        cut_root_field54;
    std::vector<std::pair<std::int32_t, std::int32_t>> cut_root_keys, cut_root_inbetweens;
    std::optional<std::uint16_t> mn6_kind;
    std::vector<retas::Bytes> mn6_labels;
    struct ManagementEdit {
        std::uint32_t tag;
        std::variant<std::string, std::int32_t> value;
    };
    std::vector<ManagementEdit> management_edits;
    std::optional<std::uint32_t> management_tag;
    std::vector<retas::CelFolderEntry> cel_folder_entries;
    std::vector<std::string> cel_folder_extensions;
    std::optional<std::int32_t> cel_folder_field70, cel_folder_field74;
    struct StampSample {
        retas::StampPoint point;
        double pressure{1};
    };
    struct TransformStep {
        enum class Kind { Scale, Rotate, ReverseHorizontal, ReverseVertical };
        Kind kind{Kind::Scale};
        double x{}, y{};
        retas::FloatingTransformPoint anchor;
        std::int32_t angle{};
    };
    struct FrameAction {
        enum class Kind { Position, Scale, Angle, Preset, Drag };
        Kind kind{Kind::Position};
        retas::FramePoint start, end;
        double value{};
        retas::FramePreset preset{retas::FramePreset::TopLeft};
        retas::FrameDragOperation drag{retas::FrameDragOperation::Translate};
    };
    struct VanishingAction {
        enum class Kind { Press, Move, Release, Click, Settings, Point };
        Kind kind{Kind::Press};
        retas::VanishingPointPixel point;
        bool alt{};
        std::size_t index{};
        std::int32_t angle{5}, opacity{50}, selected{};
        std::uint32_t color{0x00808080};
    };
    retas::LinePushSettings push;
    retas::AirbrushEffectSettings effect;
    int width_type{}, width_whole{1};
    std::optional<double> width_factor;
    std::optional<retas::Rect> width_rect;
    std::optional<std::uint32_t> width_menu_flags;
    bool width_vector_indication{};
    std::optional<retas::Rect> color_rect, joint_rect;
    std::optional<retas::Rect> vector_erase_rect;
    std::vector<retas::VectorEraserStrokeSample> vector_erase_samples;
    std::vector<retas::VectorBrushStrokeSample> vector_brush_samples;
    std::int32_t vector_erase_mode{};
    bool minimum_width_on{};
    bool joint_menu{};
    retas::JointLineMenuPacket joint_menu_packet;
    retas::JointLineSettings joint;
    retas::LineSmoothToolSettings smoothing;
    bool smooth_marked_only{};
    std::optional<retas::Rect> smooth_rect;
    retas::VectorLineSmoothCommandContext smooth_command;
    retas::VectorNodeFlagsSettings node_flags;
    bool metric{}, png16{}, text_font_backend{};
    retas::RasterExportOptions raster_export;
    retas::ElementConvertOptions layer_conversion;
    int depth{32};
    retas::PngFilter png_filter{retas::PngFilter::None};
    std::optional<std::size_t> layer, plane, frame, count;
    std::optional<std::array<double, 2>> paper_ratio;
    std::optional<double> paper_scale;
    std::optional<int> paper_anchor, paper_frame_position;
    bool paper_backup{};
    std::vector<retas::Point> points;
    std::vector<std::size_t> order;
    retas::ScoreBank bank{retas::ScoreBank::Primary};
    std::string label, name, direction;
    std::optional<int> mode, lane, visible;
    std::optional<int> frames, layers, add_background, create_score;
    std::optional<std::int32_t> insertion_index;
    std::optional<std::uint16_t> fps, frame_display, guide_line, page;
    std::optional<std::int32_t> scene_number, cut_number;
    retas::ShapeToolSettings shape;
    retas::ShapeGeometryPacket shape_geometry;
    std::vector<retas::PolylineRawPoint> polyline_points;
    std::int32_t polyline_curve{}, polyline_closed{};
    retas::LineToolSettings line;
    std::optional<retas::LineCurveRawPoint> line_start, line_end, line_control;
    retas::GradationToolSettings gradation;
    retas::GradationAxisPacket gradation_axis;
    retas::GradationVectorOptions gradation_vector_options;
    bool shape_mark_all{};
    bool vector_menu_enabled{true};
    retas::ConsecutiveFillItem consecutive_fill;
    retas::FillSettings consecutive_bucket;
    std::size_t consecutive_include_colors{};
    bool consecutive_shift{};
    std::vector<std::filesystem::path> vector_light_line_sources;
    std::vector<std::string> batch_inputs, batch_folders;
    std::vector<std::pair<std::int32_t, std::string>> batch_items;
    std::optional<std::string> batch_output, batch_extension, batch_prefix, batch_cut_folder;
    std::optional<std::int32_t> batch_number, batch_number_kind, batch_divide;
    std::optional<std::size_t> batch_list;
    std::optional<std::int32_t> batch_wait_time, batch_source;
    retas::StampToolSettings stamp;
    std::int32_t brush_pattern_raw{1};
    retas::StylosInputPlatform input_platform{retas::StylosInputPlatform::Win32};
    bool brush_sampling{}, pen_direct_draw{}, pen_sharpen_corner{};
    std::int32_t brush_sampling_level{4};
    std::optional<std::filesystem::path> stamp_source;
    std::optional<std::size_t> stamp_source_layer, stamp_source_plane;
    std::optional<retas::StampPoint> stamp_source_point;
    std::vector<StampSample> stamp_points;
    std::optional<retas::Rect> transform_selection;
    bool transform_selection_all{};
    std::vector<TransformStep> transform_steps;
    std::vector<FrameAction> frame_actions;
    bool frame_shift{}, frame_cancel{};
    std::vector<VanishingAction> vanishing_actions;
    bool vanishing_cancel{};
    std::optional<retas::Length> image_width, image_height;
    std::optional<std::array<int, 2>> resolution_pixels;
    std::optional<double> resolution_dpi;
    bool resample{true};
    int image_placement{9};
    std::array<int, 2> image_custom{}, trim_origin{};
    std::optional<retas::Rect> trim_rectangle;
    std::int32_t trim_state{1};
    bool geometry_confirm{true};
    std::optional<std::filesystem::path> sound_source;
    retas::ScoreSoundBindMode sound_mode{retas::ScoreSoundBindMode::CopyIntoScoreFolder};
    bool sound_delete_file{};
    std::optional<std::uint32_t> sound_tick;
    std::optional<std::uint32_t> sound_code_page, sound_fixed_rate;
    bool shape_metric{}, adjust_motion{};
    std::optional<std::filesystem::path> preferences;
    std::optional<std::string> preference_subkey, batch_open_folder;
    std::optional<std::filesystem::path> batch_documents;
    std::optional<std::uint32_t> preference_code_page;
    std::optional<bool> units_metric;
    std::set<std::string> supplied;
};
bool native_preference_operation(std::string_view operation) {
    return operation == "shape-prefs-native" || operation == "polyline-prefs-native" ||
           operation == "line-prefs-native" || operation == "line-smooth-prefs-native" ||
           operation == "gradation-prefs-native" || operation == "stamp-prefs-native" ||
           operation == "consecutive-fill-prefs-native";
}
template <class Char> Options options(int argc, Char** argv) {
    Options out;
    const auto operation = text(argv[3]);
    const bool preference_operation = native_preference_operation(operation) || operation == "shape-prefs" ||
                                      operation == "polyline-prefs" || operation == "line-prefs" ||
                                      operation == "line-smooth-prefs" || operation == "gradation-prefs" ||
                                      operation == "consecutive-fill-prefs" || operation == "stamp-prefs";
    const auto field_flag = [&](std::string_view value) {
        return preference_operation ? number<std::int32_t>(value) : enabled(value);
    };
    for (int i = 4; i < argc; ++i) {
        const auto flag = text(argv[i]);
        if (flag != "--export-include" && flag != "--point" && flag != "--point-raw" && flag != "--stop64" &&
            flag != "--include-color64" && flag != "--fill-row" && flag != "--fill-family" &&
            flag != "--vector-light-line" && flag != "--batch-item" && flag != "--batch-input" &&
            flag != "--batch-folder" && flag != "--model-bound-path" && flag != "--model-location" &&
            flag != "--root-child-mask" && flag != "--root-child-clear-mask" && flag != "--root-cache-acquire" &&
            flag != "--root-cache-release" && flag != "--root-cache-expand" && flag != "--root-key" &&
            flag != "--root-inbetween" && flag != "--mn6-label-hex" && flag != "--mng-string" && flag != "--mng-int" &&
            flag != "--cf6-entry" && flag != "--cf6-image-extension" && flag != "--stamp-point" &&
            flag != "--stamp-sample" && flag != "--erase-sample" && flag != "--pen-shift-sample" &&
            flag != "--pen-sample" && flag != "--brush-sample" && flag != "--transform-scale" &&
            flag != "--transform-rotate" && flag != "--transform-reverse" && flag != "--frame-position" &&
            flag != "--frame-scale" && flag != "--frame-angle" && flag != "--frame-preset" && flag != "--frame-drag" &&
            flag != "--vp-press" && flag != "--vp-move" && flag != "--vp-release" && flag != "--vp-click" &&
            flag != "--vp-settings" && flag != "--vp-set" && !out.supplied.insert(flag).second)
            throw std::invalid_argument("Repeated option");
        if (flag == "--stop64" && !out.supplied.contains(flag))
            out.gradation.stops.clear();
        if (flag == "--fill-row" && !out.supplied.contains(flag))
            out.consecutive_fill.rows.clear();
        if (flag == "--fill-family" && !out.supplied.contains(flag))
            out.consecutive_fill.layers.fill({});
        out.supplied.insert(flag);
        if (flag == "--batch-open-folder") {
            if (++i >= argc)
                throw std::invalid_argument("Missing BatchSet OpenFolder");
            out.batch_open_folder = text(argv[i]);
            continue;
        }
        if (flag == "--batch-documents") {
            if (++i >= argc)
                throw std::invalid_argument("Missing BatchSet Documents directory");
            const auto value = text(argv[i]);
            out.batch_documents = std::filesystem::path(std::u8string(value.begin(), value.end()));
            continue;
        }
        if (flag == "--pref-subkey") {
            if (++i >= argc)
                throw std::invalid_argument("Missing preference subkey");
            out.preference_subkey = text(argv[i]);
            continue;
        }
        if (flag == "--png16") {
            out.png16 = true;
            continue;
        }
        if (flag == "--empty-stops")
            continue;
        if (flag == "--selection-all") {
            out.transform_selection_all = true;
            continue;
        }
        if (flag == "--joint-menu") {
            out.joint_menu = true;
            continue;
        }
        if (flag == "--frame-cancel") {
            out.frame_cancel = true;
            continue;
        }
        if (flag == "--vp-cancel") {
            out.vanishing_cancel = true;
            continue;
        }
        if (flag == "--vp-release") {

            Options::VanishingAction action;
            action.kind = Options::VanishingAction::Kind::Release;
            out.vanishing_actions.push_back(action);
            continue;
        }
        const auto next = [&] {
            if (++i >= argc)
                throw std::invalid_argument("Missing option value");
            return text(argv[i]);
        };
        if (flag == "--convert-family") {
            const auto value = next();
            if (value == "general")
                out.layer_conversion.family = 0x10000100;
            else if (value == "binary-color")
                out.layer_conversion.family = 0x11000800;
            else if (value == "gradation-color")
                out.layer_conversion.family = 0x11001000;
            else if (value == "indication")
                out.layer_conversion.family = 0x18004000;
            else
                throw std::invalid_argument("Unknown layer conversion family");
            continue;
        }
        if (flag == "--keep-source") {
            const auto value = number<int>(next());
            if (value != 0 && value != 1)
                throw std::invalid_argument("Keep source must be0 or1");
            out.layer_conversion.keep_source = value != 0;
            continue;
        }
        if (flag == "--text-font-backend") {
            if (next() != "system")
                throw std::invalid_argument("Text font backend must be system");
            out.text_font_backend = true;
            continue;
        }
        if (flag == "--model-root") {
            out.model_root = next();
            continue;
        }
        if (flag == "--root-cache-acquire" || flag == "--root-cache-release" || flag == "--root-cache-expand") {
            Options::RootCacheAction action;
            if (flag == "--root-cache-acquire") {
                action.kind = Options::RootCacheAction::Acquire;
                action.path = next();
            } else {
                action.kind = flag == "--root-cache-release" ? Options::RootCacheAction::Release
                                                             : Options::RootCacheAction::Expand;
                action.lease = number<std::uint32_t>(next());
                if (action.kind == Options::RootCacheAction::Expand)
                    action.mask = number<std::uint32_t>(next());
            }
            out.root_cache_actions.push_back(std::move(action));
            continue;
        }
        if (flag == "--root-child-mask" || flag == "--root-child-clear-mask") {
            out.root_child_actions.push_back({flag == "--root-child-clear-mask", number<std::uint32_t>(next())});
            continue;
        }
        if (flag == "--model-location") {
            auto native = next();
            auto host = next();
            if (out.model_locations.size() == retas::mn6_max_records)
                throw std::length_error("Too many model locations");
            out.model_locations.push_back(
                {std::move(native), std::filesystem::path(std::u8string(host.begin(), host.end()))});
            continue;
        }
        if (flag == "--model-bound-path") {
            const auto index = number<std::uint32_t>(next());
            auto path = next();
            if (out.model_bound_paths.size() == retas::mn6_max_records)
                throw std::length_error("Too many model path actions");
            out.model_bound_paths.emplace_back(index, std::move(path));
            continue;
        }
        if (flag == "--mn6-kind") {
            out.mn6_kind = number<std::uint16_t>(next());
            continue;
        }
        if (flag == "--root-name") {
            out.cut_root_name = next();
            continue;
        }
        if (flag == "--root-name-kind") {
            out.cut_root_name_kind = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--root-layers") {
            out.cut_root_layers = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--root-omit-bg") {
            out.cut_root_omit_bg = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--root-field38") {
            out.cut_root_field38 = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--root-field54") {
            out.cut_root_field54 = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--root-key" || flag == "--root-inbetween") {
            const auto index = number<std::int32_t>(next()), value = number<std::int32_t>(next());
            if (index < 0 || index == INT32_MAX)
                throw std::invalid_argument("CutFolder flag index out of range");
            auto& rows = flag == "--root-key" ? out.cut_root_keys : out.cut_root_inbetweens;
            rows.push_back({index, value});
            continue;
        }
        if (flag == "--mn6-label-hex") {
            if (out.mn6_labels.size() == 9)
                throw std::invalid_argument("MN6 requires exactly nine labels");
            const auto text = next();
            if (text.size() > 131070 || text.size() % 2)
                throw std::invalid_argument("Invalid MN6 label hex length");
            retas::Bytes value;
            value.reserve(text.size() / 2);
            for (std::size_t i = 0; i < text.size(); i += 2) {
                unsigned byte{};
                const auto parsed = std::from_chars(text.data() + i, text.data() + i + 2, byte, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != text.data() + i + 2)
                    throw std::invalid_argument("Invalid MN6 label hex");
                value.push_back(std::uint8_t(byte));
            }
            out.mn6_labels.push_back(std::move(value));
            continue;
        }
        if (flag == "--cf6-field70") {
            out.cel_folder_field70 = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--cf6-field74") {
            out.cel_folder_field74 = number<std::int32_t>(next());
            continue;
        }
        if (flag == "--cf6-image-extension") {
            if (out.cel_folder_extensions.size() == retas::cel_folder_max_records)
                throw std::length_error("Too many CelFolder extensions");
            out.cel_folder_extensions.push_back(next());
            continue;
        }
        if (flag == "--cf6-entry") {
            if (out.cel_folder_entries.size() == retas::cel_folder_max_records)
                throw std::length_error("Too many CF06 entries");
            const auto filename = next(), label = next();
            const auto position = number<std::int32_t>(next());
            out.cel_folder_entries.push_back({filename, label, position});
            continue;
        }
        if (flag == "--mng-tag") {
            out.management_tag = number<std::uint32_t>(next());
            continue;
        }
        if (flag == "--mng-string" || flag == "--mng-int") {

            const auto tag = number<std::uint32_t>(next());
            const auto value = next();
            if (flag == "--mng-int")
                out.management_edits.push_back({tag, number<std::int32_t>(value)});
            else {
                if (value.size() > 255 ||
                    std::any_of(value.begin(), value.end(), [](unsigned char c) { return c >= 128; }))
                    throw std::invalid_argument("Management CLI text requires at most255 ASCII bytes");
                out.management_edits.push_back({tag, value});
            }
            continue;
        }
        // MSVC counts an else-if chain as nested blocks. Keep each chain bounded.
        bool recognized = true;
        if (flag == "--px") {
            out.effect.effect_size_px = number<int>(next());
            out.metric = false;
        } else if (flag == "--mm") {
            out.effect.effect_size_mm = number<double>(next());
            out.metric = true;
        } else if (flag == "--width-type") {
            const auto value = next();
            if (value == "add")
                out.width_type = 0;
            else if (value == "sub")
                out.width_type = 1;
            else if (value == "mult")
                out.width_type = 2;
            else if (value == "div")
                out.width_type = 3;
            else if (value == "const")
                out.width_type = 4;
            else
                throw std::invalid_argument("Width type must be add/sub/mult/div/const");
        } else if (flag == "--width-factor")
            out.width_factor = number<double>(next());
        else if (flag == "--width-whole") {
            out.width_whole = number<int>(next());
            if (out.width_whole < 0 || out.width_whole > 1)
                throw std::invalid_argument("Width whole must be0/1");
        } else if (flag == "--width-menu-flags")
            out.width_menu_flags = number<std::uint32_t>(next());
        else if (flag == "--width-vector-indication") {
            const auto value = number<int>(next());
            if (value < 0 || value > 1)
                throw std::invalid_argument("Width vector indication must be0/1");
            out.width_vector_indication = value != 0;
        } else if (flag == "--width-rect") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w < 0 || h < 0)
                throw std::invalid_argument("Width rectangle needs nonnegative dimensions");
            out.width_rect = retas::Rect{x, y, w, h};
        } else if (flag == "--gather-vector-edge")
            out.joint.gather_vector_edge = number<int>(next());
        else if (flag == "--smooth-line")
            out.joint.smooth_line = number<int>(next());
        else if (flag == "--smooth-level")
            out.smoothing.smooth_level = number<int>(next());
        else if (flag == "--smooth-corner")
            out.smoothing.smooth_corner = number<int>(next());
        else if (flag == "--smooth-whole")
            out.smoothing.whole_line = number<int>(next());
        else if (flag == "--smooth-marked-only")
            out.smooth_marked_only = number<int>(next()) != 0;
        else if (flag == "--smooth-app-flags")
            out.smooth_command.app_flags = number<std::uint32_t>(next());
        else if (flag == "--smooth-target-enabled") {
            const auto value = number<int>(next());
            if (value < 0 || value > 1)
                throw std::invalid_argument("Smooth target enabled must be0/1");
            out.smooth_command.target_enabled = value != 0;
        } else if (flag == "--pen-type")
            out.smoothing.pen_type = number<int>(next());
        else if (flag == "--sync-view-scale")
            out.smoothing.sync_view_scale = number<int>(next());
        else if (flag == "--node-flags-set") {
            const auto value = number<int>(next());
            if (value < 0 || value > 1)
                throw std::invalid_argument("Node flags set must be0/1");
            out.node_flags.set_bits = value != 0;
        } else if (flag == "--node-flags-app-flags")
            out.node_flags.app_flags = number<std::uint32_t>(next());
        else if (flag == "--smooth-rect") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w < 0 || h < 0)
                throw std::invalid_argument("Smooth rectangle needs nonnegative dimensions");
            out.smooth_rect = retas::Rect{x, y, w, h};
        } else if (flag == "--smooth-vector-width")
            out.joint.smooth_vector_width = number<int>(next());
        else if (flag == "--smooth-dist-px")
            out.joint.smooth_dist_px = number<int>(next());
        else if (flag == "--smooth-dist-mm")
            out.joint.smooth_dist_mm = number<double>(next());
        else if (flag == "--joint-rect") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w < 0 || h < 0)
                throw std::invalid_argument("Joint rectangle needs nonnegative dimensions");
            out.joint_rect = retas::Rect{x, y, w, h};
        } else if (flag == "--joint-alternate-mode") {
            const auto value = number<int>(next());
            if (value < 0 || value > 1)
                throw std::invalid_argument("Joint alternate mode must be0/1");
            out.joint_menu_packet.alternate_edit_mode = value != 0;
        } else if (flag == "--joint-reference-origin") {
            const auto x = number<int>(next()), y = number<int>(next());
            out.joint_menu_packet.reference_origin = std::array{x, y};
        } else if (flag == "--color-rect") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w < 0 || h < 0)
                throw std::invalid_argument("Color rectangle needs nonnegative dimensions");
            out.color_rect = retas::Rect{x, y, w, h};
        } else if (flag == "--erase-rect") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w < 0 || h < 0)
                throw std::invalid_argument("Erase rectangle needs nonnegative dimensions");
            out.vector_erase_rect = retas::Rect{x, y, w, h};
        } else if (flag == "--point") {
            const auto x = number<double>(next()), y = number<double>(next());
            out.points.push_back({x, y});
        } else if (flag == "--point-raw") {
            const auto x = number<std::int32_t>(next()), y = number<std::int32_t>(next());
            out.polyline_points.push_back({x, y});
        } else if (flag == "--stamp-point" || flag == "--stamp-sample") {
            const auto x = number<std::int32_t>(next()), y = number<std::int32_t>(next());
            const auto pressure = flag == "--stamp-sample" ? number<double>(next()) : 1;
            if (pressure < 0 || pressure > 1)
                throw std::invalid_argument("Stamp pressure must be 0..1");
            out.stamp_points.push_back({{x, y}, pressure});
        } else if (flag == "--source-point") {
            const auto x = number<std::int32_t>(next()), y = number<std::int32_t>(next());
            out.stamp_source_point = retas::StampPoint{x, y};
        } else if (flag == "--source") {
            const auto value = next();
            out.stamp_source = std::filesystem::path(std::u8string(value.begin(), value.end()));
        } else if (flag == "--source-layer")
            out.stamp_source_layer = number<std::size_t>(next());
        else if (flag == "--source-plane")
            out.stamp_source_plane = number<std::size_t>(next());
        else if (flag == "--sound") {
            const auto value = next();
            out.sound_source = std::filesystem::path(std::u8string(value.begin(), value.end()));
        } else if (flag == "--sound-mode") {
            const auto value = next();
            if (value == "copy")
                out.sound_mode = retas::ScoreSoundBindMode::CopyIntoScoreFolder;
            else if (value == "reference")
                out.sound_mode = retas::ScoreSoundBindMode::Reference;
            else
                throw std::invalid_argument("Sound mode requires copy or reference");
        } else if (flag == "--sound-delete-file")
            out.sound_delete_file = enabled(next());
        else if (flag == "--sound-tick600")
            out.sound_tick = number<std::uint32_t>(next());
        else if (flag == "--sound-code-page")
            out.sound_code_page = number<std::uint32_t>(next());
        else if (flag == "--pref-code-page")
            out.preference_code_page = number<std::uint32_t>(next());
        else if (flag == "--sound-fixed-rate")
            out.sound_fixed_rate = number<std::uint32_t>(next());
        else if (flag == "--image-width" || flag == "--image-height") {
            const retas::Length length{number<double>(next()), number<std::int32_t>(next()), number<double>(next())};
            if (flag == "--image-width")
                out.image_width = length;
            else
                out.image_height = length;
        } else if (flag == "--image-placement")
            out.image_placement = number<int>(next());
        else if (flag == "--resolution-pixels")
            out.resolution_pixels = std::array<int, 2>{number<int>(next()), number<int>(next())};
        else if (flag == "--resolution-dpi")
            out.resolution_dpi = number<double>(next());
        else if (flag == "--resample")
            out.resample = enabled(next());
        else if (flag == "--image-custom" || flag == "--trim-origin") {
            const std::array<int, 2> point{number<int>(next()), number<int>(next())};
            if (flag == "--image-custom")
                out.image_custom = point;
            else
                out.trim_origin = point;
        } else if (flag == "--trim-rect")
            out.trim_rectangle =
                retas::Rect{number<int>(next()), number<int>(next()), number<int>(next()), number<int>(next())};
        else if (flag == "--trim-state")
            out.trim_state = number<std::int32_t>(next());
        else if (flag == "--geometry-confirm")
            out.geometry_confirm = enabled(next());
        else if (flag == "--paper-ratio")
            out.paper_ratio = std::array<double, 2>{number<double>(next()), number<double>(next())};
        else if (flag == "--paper-anchor")
            out.paper_anchor = number<int>(next());
        else if (flag == "--paper-scale")
            out.paper_scale = number<double>(next());
        else if (flag == "--paper-frame-position")
            out.paper_frame_position = number<int>(next());
        else if (flag == "--paper-backup")
            out.paper_backup = enabled(next());
        else if (flag == "--pressure-on")
            out.stamp.pressure_on = number<std::int32_t>(next());
        else if (flag == "--push-power")
            out.push.power = number<int>(next());
        else if (flag == "--push-mode") {
            const auto mode = next();
            if (mode == "fixed-ends")
                out.push.mode = retas::LinePushMode::FixedEnds;
            else if (mode == "fixed-far-end")
                out.push.mode = retas::LinePushMode::FixedFarEnd;
            else if (mode == "free-ends")
                out.push.mode = retas::LinePushMode::FreeEnds;
            else if (mode == "translate")
                out.push.mode = retas::LinePushMode::Translate;
            else
                throw std::invalid_argument("Unknown Line Push mode");
        } else if (flag == "--stylos-platform") {
            const auto value = next();
            if (value == "win32")
                out.input_platform = retas::StylosInputPlatform::Win32;
            else if (value == "mac-i386")
                out.input_platform = retas::StylosInputPlatform::MacI386;
            else
                throw std::invalid_argument("Stylos platform requires win32 or mac-i386");
        } else if (flag == "--direct-draw")
            out.pen_direct_draw = enabled(next());
        else if (flag == "--sharpen-corner")
            out.pen_sharpen_corner = enabled(next());
        else if (flag == "--sampling")
            out.brush_sampling = enabled(next());
        else if (flag == "--sampling-level")
            out.brush_sampling_level = number<std::int32_t>(next());
        else if (flag == "--pressure-opacity")
            out.stamp.pressure_on_opacity = number<std::int32_t>(next());
        else if (flag == "--mask-mode")
            out.stamp.mask_mode = number<std::int32_t>(next());
        else if (flag == "--hardness")
            out.stamp.hardness = number<std::int32_t>(next());
        else if (flag == "--interval")
            out.stamp.interval = number<std::int32_t>(next());
        else if (flag == "--pattern") {
            const auto value = next();
            if (operation == "vector-brush-stroke")
                out.brush_pattern_raw = number<std::int32_t>(value);
            else
                out.stamp.pattern = number<std::uint32_t>(value);
        } else if (flag == "--erase-sample") {

            const auto x = number<double>(next()), y = number<double>(next()), pressure = number<double>(next());
            if (pressure < 0 || pressure > 1)
                throw std::invalid_argument("Eraser pressure requires0..1");
            out.vector_erase_samples.push_back({{x, y}, pressure});
        } else if (flag == "--brush-sample" || flag == "--pen-sample" || flag == "--pen-shift-sample") {

            const auto x = number<double>(next()), y = number<double>(next()), pressure = number<double>(next());
            if (pressure < 0 || pressure > 1)
                throw std::invalid_argument("Brush pressure requires0..1");
            out.vector_brush_samples.push_back({{x, y}, pressure, flag == "--pen-shift-sample"});
        } else if (flag == "--erase-mode") {
            const auto value = next();
            if (value == "point")
                out.vector_erase_mode = 0;
            else if (value == "whole")
                out.vector_erase_mode = 1;
            else if (value == "trim")
                out.vector_erase_mode = 2;
            else
                throw std::invalid_argument("Eraser mode requires point, whole or trim");
        } else
            recognized = false;
        if (recognized)
            continue;
        if (flag == "--minimum-width-on")
            out.minimum_width_on = enabled(next());
        else if (flag == "--vp-press" || flag == "--vp-move" || flag == "--vp-click" || flag == "--vp-settings" ||
                 flag == "--vp-set") {

            Options::VanishingAction action;
            if (flag == "--vp-settings") {
                action.kind = Options::VanishingAction::Kind::Settings;
                action.angle = number<std::int32_t>(next());
                if (action.angle != 1 && action.angle != 5 && action.angle != 10 && action.angle != 15 &&
                    action.angle != 30)
                    throw std::invalid_argument("Vanishing-point angle step must be 1, 5, 10, 15 or 30");
                const auto color = packed_color(next());
                if (color > std::numeric_limits<std::uint32_t>::max())
                    throw std::invalid_argument("Vanishing-point COLORREF exceeds 32 bits");
                action.color = std::uint32_t(color);
                action.opacity = number<std::int32_t>(next());
                if (action.opacity < 0 || action.opacity > 100)
                    throw std::invalid_argument("Vanishing-point opacity must be 0..100");
            } else {
                if (flag == "--vp-set") {
                    action.kind = Options::VanishingAction::Kind::Point;
                    action.index = number<std::size_t>(next());
                } else if (flag == "--vp-move")
                    action.kind = Options::VanishingAction::Kind::Move;
                else if (flag == "--vp-click")
                    action.kind = Options::VanishingAction::Kind::Click;
                action.point = {number<std::int32_t>(next()), number<std::int32_t>(next())};
                if (flag == "--vp-set")
                    action.selected = number<std::int32_t>(next());
                else if (flag != "--vp-move")
                    action.alt = number<std::int32_t>(next()) != 0;
            }
            out.vanishing_actions.push_back(action);
        } else if (flag == "--frame-shift")
            out.frame_shift = enabled(next());
        else if (flag == "--frame-position" || flag == "--frame-scale" || flag == "--frame-angle" ||
                 flag == "--frame-preset" || flag == "--frame-drag") {

            Options::FrameAction action;
            if (flag == "--frame-position") {
                action.start = {number<std::int32_t>(next()), number<std::int32_t>(next())};
            } else if (flag == "--frame-scale" || flag == "--frame-angle") {
                action.kind =
                    flag == "--frame-scale" ? Options::FrameAction::Kind::Scale : Options::FrameAction::Kind::Angle;
                action.value = number<double>(next());
                if (action.kind == Options::FrameAction::Kind::Scale && (action.value < 10 || action.value > 1000))
                    throw std::invalid_argument("Frame scale must be 10..1000 percent");
                if (action.kind == Options::FrameAction::Kind::Angle && (action.value < -180 || action.value > 180))
                    throw std::invalid_argument("Frame angle must be -180..180 degrees");
            } else if (flag == "--frame-preset") {
                action.kind = Options::FrameAction::Kind::Preset;
                const auto value = number<int>(next());
                if (value < 0 || value > 4)
                    throw std::invalid_argument("Frame preset must be 0..4");
                action.preset = retas::FramePreset(value);
            } else {
                action.kind = Options::FrameAction::Kind::Drag;
                const auto value = next();
                if (value == "translate")
                    action.drag = retas::FrameDragOperation::Translate;
                else if (value == "scale")
                    action.drag = retas::FrameDragOperation::Scale;
                else if (value == "rotate")
                    action.drag = retas::FrameDragOperation::Rotate;
                else
                    throw std::invalid_argument("Frame drag requires translate, scale or rotate");
                action.start = {number<std::int32_t>(next()), number<std::int32_t>(next())};
                action.end = {number<std::int32_t>(next()), number<std::int32_t>(next())};
            }
            out.frame_actions.push_back(action);
        } else if (flag == "--selection") {
            const auto x = number<int>(next()), y = number<int>(next()), w = number<int>(next()),
                       h = number<int>(next());
            if (w <= 0 || h <= 0 || std::int64_t(x) + w > std::numeric_limits<int>::max() ||
                std::int64_t(y) + h > std::numeric_limits<int>::max())
                throw std::invalid_argument("Selection requires positive bounded dimensions");
            out.transform_selection = retas::Rect{x, y, w, h};
        } else if (flag == "--transform-scale" || flag == "--transform-rotate" || flag == "--transform-reverse") {

            Options::TransformStep step;
            if (flag == "--transform-scale") {
                step.kind = Options::TransformStep::Kind::Scale;
                step.x = number<double>(next());
                step.y = number<double>(next());
                if (step.x <= 0 || step.y <= 0)
                    throw std::invalid_argument("Transform scale factors must be positive");
                step.anchor = {number<double>(next()), number<double>(next())};
            } else if (flag == "--transform-rotate") {
                step.kind = Options::TransformStep::Kind::Rotate;
                step.angle = number<std::int32_t>(next());
                step.anchor = {number<double>(next()), number<double>(next())};
            } else {
                const auto axis = next();
                if (axis == "horizontal")
                    step.kind = Options::TransformStep::Kind::ReverseHorizontal;
                else if (axis == "vertical")
                    step.kind = Options::TransformStep::Kind::ReverseVertical;
                else
                    throw std::invalid_argument("Transform reverse requires horizontal or vertical");
            }
            out.transform_steps.push_back(step);
        } else if (flag == "--start-raw") {
            if (operation == "gradation") {
                out.gradation_axis.start_x = number<std::int32_t>(next());
                out.gradation_axis.start_y = number<std::int32_t>(next());
            } else {
                const auto x = number<double>(next()), y = number<double>(next());
                out.line_start = retas::LineCurveRawPoint{x, y};
            }
        } else if (flag == "--end-raw") {
            if (operation == "gradation") {
                out.gradation_axis.end_x = number<std::int32_t>(next());
                out.gradation_axis.end_y = number<std::int32_t>(next());
            } else {
                const auto x = number<double>(next()), y = number<double>(next());
                out.line_end = retas::LineCurveRawPoint{x, y};
            }
        } else if (flag == "--control-raw") {
            const auto x = number<double>(next()), y = number<double>(next());
            out.line_control = retas::LineCurveRawPoint{x, y};
        } else if (flag == "--close-shape")
            out.polyline_closed = field_flag(next());
        else if (flag == "--curve")
            out.polyline_curve = field_flag(next());
        else if (flag == "--prefs") {
            const auto value = next();
            out.preferences = std::filesystem::path(std::u8string(value.begin(), value.end()));
        } else if (flag == "--units") {
            const auto value = next();
            if (value == "mm")
                out.units_metric = true;
            else if (value == "px")
                out.units_metric = false;
            else
                throw std::invalid_argument("Units must be px or mm");
        } else if (flag == "--adjust-motion")
            out.adjust_motion = enabled(next()) != 0;
        else if (flag == "--layer")
            out.layer = number<std::size_t>(next());
        else if (flag == "--plane")
            out.plane = number<std::size_t>(next());
        else if (flag == "--frame")
            out.frame = number<std::size_t>(next());
        else if (flag == "--count")
            out.count = number<std::size_t>(next());
        else if (flag == "--export-size") {
            const auto value = next();
            if (value == "original")
                out.raster_export.size = retas::RasterExportSize::Original;
            else if (value == "pixels")
                out.raster_export.size = retas::RasterExportSize::Pixels;
            else if (value == "resolution")
                out.raster_export.size = retas::RasterExportSize::Resolution;
            else
                throw std::invalid_argument("Unknown raster export size mode");
        } else if (flag == "--export-width")
            out.raster_export.width = number<int>(next());
        else if (flag == "--export-height")
            out.raster_export.height = number<int>(next());
        else if (flag == "--export-dpi")
            out.raster_export.dpi = number<double>(next());
        else if (flag == "--export-whole")
            out.raster_export.whole = enabled(next()) != 0;
        else if (flag == "--export-trace-type")
            out.raster_export.trace_type = number<std::int32_t>(next());
        else if (flag == "--export-trace-value")
            out.raster_export.trace_value = number<std::int32_t>(next());
        else if (flag == "--export-change-main-line-color")
            out.raster_export.change_main_line_color = enabled(next()) != 0;
        else if (flag == "--export-main-line-color64")
            out.raster_export.main_line_color = packed_color(next());
        else if (flag == "--export-include") {
            constexpr std::array<std::string_view, 16> names{
                "draw", "paint", "raster", "draft", "modify", "indicate", "shadow", "select",
                "mask", "text",  "frame",  "shape", "ruler",  "grid",     "guide",  "vanishing"};
            const auto value = next();
            const auto found = std::ranges::find(names, value);
            if (found == names.end())
                throw std::invalid_argument("Unknown raster export category");
            out.raster_export.include[std::size_t(found - names.begin())] = enabled(next()) != 0;
        } else if (flag == "--depth")
            out.depth = number<int>(next());
        else if (flag == "--png-filter")
            out.png_filter = filter(next());
        else if (flag == "--label")
            out.label = next();
        else if (flag == "--name")
            out.name = next();
        else if (flag == "--batch-input") {
            if (out.batch_inputs.size() >= retas::batch_set_max_nodes)
                throw std::length_error("Too many batch input files");
            out.batch_inputs.push_back(next());
        } else if (flag == "--batch-folder") {
            if (out.batch_folders.size() >= retas::batch_set_max_nodes)
                throw std::length_error("Too many batch input folders");
            out.batch_folders.push_back(next());
        } else if (flag == "--batch-source") {
            const auto value = number<std::int32_t>(next());
            if (value < 0 || value > 3)
                throw std::invalid_argument("Batch SourceKind must be0..3");
            out.batch_source = value;
        } else if (flag == "--batch-item") {
            const auto kind = number<std::int32_t>(next());
            const auto pref = next();
            if (kind != 23 && !retas::batch_operation_kind(kind))
                throw std::invalid_argument("Invalid middle Batch factory ID");
            out.batch_items.emplace_back(kind, pref);
        } else if (flag == "--batch-output")
            out.batch_output = next();
        else if (flag == "--batch-prefix")
            out.batch_prefix = next();
        else if (flag == "--batch-number")
            out.batch_number = number<std::int32_t>(next());
        else if (flag == "--batch-number-kind")
            out.batch_number_kind = number<std::int32_t>(next());
        else if (flag == "--batch-divide")
            out.batch_divide = number<std::int32_t>(next());
        else if (flag == "--batch-cut-folder")
            out.batch_cut_folder = next();
        else if (flag == "--batch-extension") {
            const auto value = next();
            auto lower = value;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
            const auto codecs = retas::default_batch_image_codecs();
            const auto* codec = codecs.find(lower);
            if (lower.empty() || lower.starts_with('.') || !codec || !codec->encode || !(codec->category & 1))
                throw std::invalid_argument("Batch output extension requires a registered writer");
            out.batch_extension = value;
        } else if (flag == "--batch-list")
            out.batch_list = number<std::size_t>(next());
        else if (flag == "--wait-time") {
            const auto seconds = number<std::int32_t>(next());
            if (seconds > 3600)
                throw std::invalid_argument("Batch wait time exceeds 3600 seconds");
            out.batch_wait_time = seconds;
        } else if (flag == "--text")
            out.direction = next();
        else if (flag == "--mode")
            out.mode = number<int>(next());
        else if (flag == "--lane")
            out.lane = number<int>(next());
        else if (flag == "--visible")
            out.visible = number<int>(next());
        else if (flag == "--frames")
            out.frames = number<int>(next());
        else if (flag == "--layers")
            out.layers = number<int>(next());
        else if (flag == "--index")
            out.insertion_index = number<std::int32_t>(next());
        else if (flag == "--add-bg")
            out.add_background = number<int>(next());
        else if (flag == "--create-score")
            out.create_score = enabled(next());
        else if (flag == "--fps")
            out.fps = number<std::uint16_t>(next());
        else if (flag == "--scene-number")
            out.scene_number = number<std::int32_t>(next());
        else if (flag == "--cut-number")
            out.cut_number = number<std::int32_t>(next());
        else if (flag == "--frame-display")
            out.frame_display = number<std::uint16_t>(next());
        else if (flag == "--guide-line")
            out.guide_line = number<std::uint16_t>(next());
        else if (flag == "--page")
            out.page = number<std::uint16_t>(next());
        else if (flag == "--center-raw") {
            out.shape_geometry.center_x = number<std::int32_t>(next());
            out.shape_geometry.center_y = number<std::int32_t>(next());
        } else if (flag == "--radii-raw") {
            out.shape_geometry.radius_x = number<std::int32_t>(next());
            out.shape_geometry.radius_y = number<std::int32_t>(next());
        } else if (flag == "--angle")
            out.shape_geometry.angle_degrees = number<float>(next());
        else if (flag == "--polygon-points")
            out.shape.polygon_points = number<std::int32_t>(next());
        else if (flag == "--shape-type")
            out.shape.shape_type = number<std::int32_t>(next());
        else if (flag == "--magnet-on")
            out.shape.magnet_on = number<std::int32_t>(next());
        else if (flag == "--magnet-power")
            out.shape.magnet_power = number<std::int32_t>(next());
        else if (flag == "--angle-lock")
            out.shape.angle_lock = number<std::int32_t>(next());
        else if (flag == "--in-on")
            out.line.in_on = number<std::int32_t>(next());
        else if (flag == "--in-length-px")
            out.line.in_length_px = number<std::int32_t>(next());
        else if (flag == "--in-length-mm")
            out.line.in_length_mm = number<double>(next());
        else if (flag == "--out-on")
            out.line.out_on = number<std::int32_t>(next());
        else if (flag == "--out-length-px")
            out.line.out_length_px = number<std::int32_t>(next());
        else if (flag == "--out-length-mm")
            out.line.out_length_mm = number<double>(next());
        else if (flag == "--pattern-rect")
            out.line.pattern_rect = number<std::int32_t>(next());
        else if (flag == "--gradient-type")
            out.gradation.type = number<std::uint32_t>(next());
        else if (flag == "--shape-mark-all")
            out.shape_mark_all = true;
        else if (flag == "--vector-app-flags")
            out.gradation_vector_options.app_flags = number<std::uint32_t>(next());
        else if (flag == "--vector-target-enabled")
            out.vector_menu_enabled = enabled(next());
        else if (flag == "--add")
            out.gradation.add = number<std::int32_t>(next());
        else if (flag == "--dither")
            out.gradation.dither_choice = number<std::int32_t>(next());
        else if (flag == "--minor-ratio")
            out.gradation_axis.minor_ratio = number<float>(next());
        else if (flag == "--stop64") {
            if (out.gradation.stops.size() >= retas::gradation_max_stops)
                throw std::length_error("Too many gradation stops");
            const auto color = packed_color(next());
            const auto position = number<float>(next());
            out.gradation.stops.push_back({color, position});
        } else if (flag == "--fill-row") {
            if (out.consecutive_fill.rows.size() >= retas::consecutive_fill_max_rows)
                throw std::length_error("Too many consecutive-fill rows");
            const auto color = packed_color(next());
            const auto x = number<std::int32_t>(next()), y = number<std::int32_t>(next()),
                       done = number<std::int32_t>(next());
            out.consecutive_fill.rows.push_back({color, x, y, done, 0});
        } else if (flag == "--fill-family") {
            const auto ordinal = number<std::size_t>(next());
            if (ordinal < 1 || ordinal > out.consecutive_fill.layers.size())
                throw std::invalid_argument("Consecutive-fill family ordinal must be 1..18");
            out.consecutive_fill.layers[ordinal - 1] = {1, 1};
        } else if (flag == "--vector-light-line") {

            out.vector_light_line_sources.emplace_back(next());
            out.consecutive_bucket.active_bucket().use_light_line = 1;
        } else if (flag == "--color-margin") {
            const auto margin = number<std::int32_t>(next());
            if (margin < 0 || margin > 255)
                throw std::invalid_argument("Color margin must be 0..255");
            out.consecutive_bucket.active_bucket().color_margin = margin;
        } else if (flag == "--close-gap-px") {
            const auto radius = number<std::int32_t>(next());
            if (radius > 200)
                throw std::invalid_argument("Close-gap pixel radius must not exceed200");
            auto& bucket = out.consecutive_bucket.active_bucket();
            bucket.close_gap_on = 1;
            bucket.close_gap_distance_px = radius;
            out.consecutive_bucket.use_mm_for_tools = 0;
        } else if (flag == "--close-gap-mm") {
            const auto radius = number<double>(next());
            auto& bucket = out.consecutive_bucket.active_bucket();
            bucket.close_gap_on = 1;
            bucket.close_gap_distance_mm = radius;
            out.consecutive_bucket.use_mm_for_tools = 1;
        } else if (flag == "--include-fill") {
            const auto mode = number<std::int32_t>(next());
            if (mode < 0 || mode > 2)
                throw std::invalid_argument("Include-fill mode must be 0..2");
            out.consecutive_bucket.active_bucket().include.mode = retas::IncludeFillMode(mode);
        } else if (flag == "--whole-vector")
            out.consecutive_bucket.active_bucket().include.whole_vector = enabled(next());
        else if (flag == "--include-color64") {
            if (out.consecutive_include_colors >= 3)
                throw std::invalid_argument("At most three custom include colors are supported");
            const auto value = packed_color(next());
            const auto slot = out.consecutive_include_colors++;
            auto& include = out.consecutive_bucket.active_bucket().include;
            include.enabled[slot + 3] = 1;
            include.custom_colors[slot] = {std::uint16_t(value), std::uint16_t(value >> 16), std::uint16_t(value >> 32),
                                           std::uint16_t(value >> 48)};
        } else if (flag == "--shift")
            out.consecutive_shift = enabled(next());
        else if (flag == "--hv-rate-lock")
            out.shape.hv_rate_lock = number<std::int32_t>(next());
        else if (flag == "--rate-width")
            out.shape.rate_width = number<double>(next());
        else if (flag == "--rate-height")
            out.shape.rate_height = number<double>(next());
        else if (flag == "--start-center")
            out.shape.start_center = number<std::int32_t>(next());
        else if (flag == "--use-rotate")
            out.shape.use_rotate = number<std::int32_t>(next());
        else if (flag == "--pen-px") {
            out.shape.pen_width_px = number<std::int32_t>(next());
            out.shape_metric = false;
        } else if (flag == "--pen-mm") {
            out.shape.pen_width_mm = number<double>(next());
            out.shape_metric = true;
        } else if (flag == "--color64")
            out.shape.pen_color = packed_color(next());
        else if (flag == "--fill-color64")
            out.shape.fill_color = packed_color(next());
        else if (flag == "--create-line")
            out.shape.create_line = field_flag(next());
        else if (flag == "--create-fill")
            out.shape.create_fill = field_flag(next());
        else if (flag == "--bank") {
            const auto value = next();
            if (value == "primary")
                out.bank = retas::ScoreBank::Primary;
            else if (value == "derived")
                out.bank = retas::ScoreBank::Derived;
            else
                throw std::invalid_argument("Unknown Score bank");
        } else if (flag == "--order") {
            const auto value = next();
            std::size_t start{};
            do {
                const auto end = value.find(',', start);
                out.order.push_back(number<std::size_t>(
                    std::string_view(value).substr(start, end == std::string::npos ? end : end - start)));
                if (end == std::string::npos)
                    break;
                start = end + 1;
            } while (start <= value.size());
        } else
            throw std::invalid_argument("Unknown option");
    }
    if (out.supplied.contains("--px") && out.supplied.contains("--mm"))
        throw std::invalid_argument("Choose either pixel or physical radius");
    if (out.supplied.contains("--close-gap-px") && out.supplied.contains("--close-gap-mm"))
        throw std::invalid_argument("Choose either pixel or physical close-gap radius");
    if (out.supplied.contains("--empty-stops") && out.supplied.contains("--stop64"))
        throw std::invalid_argument("Choose explicit gradation stops or an empty stop list");
    if (out.transform_selection_all && out.transform_selection)
        throw std::invalid_argument("Choose a selection rectangle or all selection");
    if (!preference_operation && out.supplied.contains("--pen-px") && out.supplied.contains("--pen-mm"))
        throw std::invalid_argument("Choose either pixel or physical pen width");
    if (out.units_metric) {
        if (operation != "stamp" && ((*out.units_metric && out.supplied.contains("--pen-px")) ||
                                     (!*out.units_metric && out.supplied.contains("--pen-mm"))))
            throw std::invalid_argument("Pen width option conflicts with selected units");
        out.shape_metric = *out.units_metric;
    }
    if (operation == "line" || operation == "curve") {
        const bool pixel = out.supplied.contains("--pen-px") || out.supplied.contains("--in-length-px") ||
                           out.supplied.contains("--out-length-px");
        const bool physical = out.supplied.contains("--pen-mm") || out.supplied.contains("--in-length-mm") ||
                              out.supplied.contains("--out-length-mm");
        if (pixel && physical)
            throw std::invalid_argument("Choose one active unit for Line/Curve dimensions");
        if (out.units_metric && ((*out.units_metric && pixel) || (!*out.units_metric && physical)))
            throw std::invalid_argument("Line/Curve dimension option conflicts with selected units");
        out.shape_metric = out.units_metric.value_or(physical);
    }
    return out;
}
void allowed(const Options& options, std::initializer_list<std::string_view> flags, std::string_view extra = {}) {
    for (const auto& given : options.supplied)
        if (given != extra && std::find(flags.begin(), flags.end(), given) == flags.end())
            throw std::invalid_argument("Option does not belong to this operation");
}
std::string extension(const std::filesystem::path& path) {
    auto value = path.extension().string();
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return value;
}
std::size_t required(const std::optional<std::size_t>& value) {
    if (!value)
        throw std::invalid_argument("Missing collection or frame option");
    return *value;
}
void save_line_edit(const std::filesystem::path& output, const retas::Document& document, const Options& options) {
    const retas::NativePreviewOptions preview{false, options.minimum_width_on, options.input_platform};
    retas::write_file_atomic(output,
                             retas::encode_cel(document.data, retas::SavePolicy::LegacyCanonical, false, {}, preview));
}
void select_target(retas::DocumentData& data, const Options& options) {
    const auto layer =
        options.layer.value_or(data.current_layer < 0 ? data.layers.size() : std::size_t(data.current_layer));
    if (layer >= data.layers.size())
        throw std::invalid_argument("Layer index is out of range");
    auto& owner = data.layers[layer];
    const auto plane =
        options.plane.value_or(owner.current_plane < 0 ? owner.planes.size() : std::size_t(owner.current_plane));
    if (plane >= owner.planes.size())
        throw std::invalid_argument("Plane index is out of range");
    data.current_layer = int(layer);
    owner.current_plane = int(plane);
}
void target(retas::DocumentData& data, const Options& options, bool preserve_marks = false) {
    select_target(data, options);
    const size_t layer = data.current_layer;
    auto& owner = data.layers[layer];
    const size_t plane = owner.current_plane;
    if (preserve_marks) {
        if (options.layer)
            data.layers[layer].common.flags[2] = 1;
        if (options.plane)
            owner.planes[plane].common.flags[2] = 1;
        return;
    }
    for (std::size_t l = 0; l < data.layers.size(); ++l)
        data.layers[l].common.flags[2] = l == layer;
    for (std::size_t p = 0; p < owner.planes.size(); ++p)
        owner.planes[p].common.flags[2] = p == plane;
}
void set_tool_selection(retas::Document& document, const Options& options) {
    if (options.transform_selection && options.transform_selection_all)
        throw std::invalid_argument("Choose rectangle selection or selection-all");
    if (!options.transform_selection && !options.transform_selection_all)
        return;
    const int width = document.data.base.width(), height = document.data.base.height();
    if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent ||
        std::uint64_t(width) * std::uint64_t(height) > retas::capacity::pixels)
        throw std::invalid_argument("Tool selection requires bounded positive page dimensions");
    if (options.transform_selection_all)
        document.set_region_selection(retas::full_selection(width, height, {}, {width, height}));
    else
        document.set_region_selection(retas::rectangle_selection(*options.transform_selection, {}, {width, height}));
}
retas::PrefArchive read_preferences(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input)
        throw std::runtime_error("Cannot open preference file");
    const auto size = input.tellg();
    if (size < 0 || size > std::streamoff(retas::preference_archive_max_bytes))
        throw std::length_error("Preference file exceeds supported limit");
    retas::Bytes bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("Short preference file read");
    return retas::decode_preference_archive(bytes);
}
template <class Settings> void common_tool_overrides(Settings& settings, const Options& o) {
    if (o.supplied.contains("--pen-px"))
        settings.pen_width_px = o.shape.pen_width_px;
    if (o.supplied.contains("--pen-mm"))
        settings.pen_width_mm = o.shape.pen_width_mm;
    if (o.supplied.contains("--color64"))
        settings.pen_color = o.shape.pen_color;
    if (o.supplied.contains("--fill-color64"))
        settings.fill_color = o.shape.fill_color;
    if (o.supplied.contains("--create-line"))
        settings.create_line = o.shape.create_line;
    if (o.supplied.contains("--create-fill"))
        settings.create_fill = o.shape.create_fill;
    if (o.supplied.contains("--magnet-on"))
        settings.magnet_on = o.shape.magnet_on;
    if (o.supplied.contains("--magnet-power"))
        settings.magnet_power = o.shape.magnet_power;
    if (o.supplied.contains("--angle-lock"))
        settings.angle_lock = o.shape.angle_lock;
}
retas::ShapeToolSettings shape_preferences(retas::ShapeToolSettings settings, const Options& o) {
    common_tool_overrides(settings, o);
    if (o.supplied.contains("--shape-type"))
        settings.shape_type = o.shape.shape_type;
    if (o.supplied.contains("--polygon-points"))
        settings.polygon_points = o.shape.polygon_points;
    if (o.supplied.contains("--hv-rate-lock"))
        settings.hv_rate_lock = o.shape.hv_rate_lock;
    if (o.supplied.contains("--rate-width"))
        settings.rate_width = o.shape.rate_width;
    if (o.supplied.contains("--rate-height"))
        settings.rate_height = o.shape.rate_height;
    if (o.supplied.contains("--start-center"))
        settings.start_center = o.shape.start_center;
    if (o.supplied.contains("--use-rotate"))
        settings.use_rotate = o.shape.use_rotate;
    return settings;
}
retas::ShapeToolSettings shape_preferences(const retas::PrefArchive& records, const Options& o) {
    return shape_preferences(retas::load_shape_tool_preferences(records), o);
}
retas::PolylineToolSettings polyline_preferences(retas::PolylineToolSettings settings, const Options& o) {
    common_tool_overrides(settings, o);
    if (o.supplied.contains("--curve"))
        settings.curve = o.polyline_curve;
    if (o.supplied.contains("--close-shape"))
        settings.close_shape = o.polyline_closed;
    return settings;
}
retas::PolylineToolSettings polyline_preferences(const retas::PrefArchive& records, const Options& o) {
    return polyline_preferences(retas::load_polyline_tool_preferences(records), o);
}
retas::LineToolSettings line_preferences(retas::LineToolSettings settings, const Options& o) {
    if (o.supplied.contains("--pen-px"))
        settings.pen_width_px = o.shape.pen_width_px;
    if (o.supplied.contains("--pen-mm"))
        settings.pen_width_mm = o.shape.pen_width_mm;
    if (o.supplied.contains("--magnet-on"))
        settings.magnet_on = o.shape.magnet_on;
    if (o.supplied.contains("--magnet-power"))
        settings.magnet_power = o.shape.magnet_power;
    if (o.supplied.contains("--angle-lock"))
        settings.angle_lock = o.shape.angle_lock;
    if (o.supplied.contains("--in-on"))
        settings.in_on = o.line.in_on;
    if (o.supplied.contains("--in-length-px"))
        settings.in_length_px = o.line.in_length_px;
    if (o.supplied.contains("--in-length-mm"))
        settings.in_length_mm = o.line.in_length_mm;
    if (o.supplied.contains("--out-on"))
        settings.out_on = o.line.out_on;
    if (o.supplied.contains("--out-length-px"))
        settings.out_length_px = o.line.out_length_px;
    if (o.supplied.contains("--out-length-mm"))
        settings.out_length_mm = o.line.out_length_mm;
    if (o.supplied.contains("--pattern-rect"))
        settings.pattern_rect = o.line.pattern_rect;
    return settings;
}
retas::LineToolSettings line_preferences(const retas::PrefArchive& records, const Options& o) {
    return line_preferences(retas::load_line_tool_preferences(records), o);
}
retas::LineSmoothToolSettings smooth_preferences(retas::LineSmoothToolSettings settings, const Options& o) {
    if (o.supplied.contains("--pen-type"))
        settings.pen_type = o.smoothing.pen_type;
    if (o.supplied.contains("--pen-px"))
        settings.pen_width_px = o.shape.pen_width_px;
    if (o.supplied.contains("--pen-mm"))
        settings.pen_width_mm = o.shape.pen_width_mm;
    if (o.supplied.contains("--pressure-on"))
        settings.pressure_on = o.stamp.pressure_on;
    if (o.supplied.contains("--sync-view-scale"))
        settings.sync_view_scale = o.smoothing.sync_view_scale;
    if (o.supplied.contains("--smooth-level"))
        settings.smooth_level = o.smoothing.smooth_level;
    if (o.supplied.contains("--smooth-corner"))
        settings.smooth_corner = o.smoothing.smooth_corner;
    if (o.supplied.contains("--smooth-whole"))
        settings.whole_line = o.smoothing.whole_line;
    return settings;
}
retas::LineSmoothToolSettings smooth_preferences(const retas::PrefArchive& records, const Options& o) {
    return smooth_preferences(retas::load_line_smooth_tool_preferences(records), o);
}
retas::GradationToolSettings gradation_preferences(retas::GradationToolSettings settings, const Options& o) {
    if (o.supplied.contains("--gradient-type"))
        settings.type = o.gradation.type;
    if (o.supplied.contains("--add"))
        settings.add = o.gradation.add;
    if (o.supplied.contains("--dither"))
        settings.dither_choice = o.gradation.dither_choice;
    if (o.supplied.contains("--angle-lock"))
        settings.angle_lock = o.shape.angle_lock;
    if (o.supplied.contains("--stop64"))
        settings.stops = o.gradation.stops;
    if (o.supplied.contains("--empty-stops"))
        settings.stops.clear();
    return settings;
}
retas::GradationToolSettings gradation_preferences(const retas::PrefArchive& records, const Options& o) {
    return gradation_preferences(retas::load_gradation_tool_preferences(records), o);
}
retas::ConsecutiveFillItem consecutive_fill_preferences(retas::ConsecutiveFillItem item, const Options& o) {
    if (o.supplied.contains("--fill-row"))
        item.rows = o.consecutive_fill.rows;
    if (o.supplied.contains("--fill-family"))
        item.layers = o.consecutive_fill.layers;
    return item;
}
retas::ConsecutiveFillItem consecutive_fill_preferences(const retas::PrefArchive& records, const Options& o) {
    return consecutive_fill_preferences(retas::load_consecutive_fill_preferences(records), o);
}
retas::StampToolSettings stamp_preferences(retas::StampToolSettings settings, const Options& o) {
    if (o.supplied.contains("--pen-px"))
        settings.width_px = o.shape.pen_width_px;
    if (o.supplied.contains("--pen-mm"))
        settings.width_mm = o.shape.pen_width_mm;
    if (o.supplied.contains("--pressure-on"))
        settings.pressure_on = o.stamp.pressure_on;
    if (o.supplied.contains("--pressure-opacity"))
        settings.pressure_on_opacity = o.stamp.pressure_on_opacity;
    if (o.supplied.contains("--mask-mode"))
        settings.mask_mode = o.stamp.mask_mode;
    if (o.supplied.contains("--hardness"))
        settings.hardness = o.stamp.hardness;
    if (o.supplied.contains("--interval"))
        settings.interval = o.stamp.interval;
    if (o.supplied.contains("--pattern"))
        settings.pattern = o.stamp.pattern;
    return settings;
}
retas::StampToolSettings stamp_preferences(const retas::PrefArchive& records, const Options& o) {
    return stamp_preferences(retas::load_stamp_tool_preferences(records), o);
}
void stamp(const std::filesystem::path& input, const std::filesystem::path& output, retas::DocumentData data,
           const Options& o) {
    if (!o.stamp_source_point || o.stamp_points.empty())
        throw std::invalid_argument("Stamp requires --source-point and at least one --stamp-point");
    target(data, o);
    auto destination = std::make_shared<retas::Document>(std::move(data));
    if (o.transform_selection || o.transform_selection_all) {
        const int width = destination->data.base.width(), height = destination->data.base.height();
        if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent ||
            std::uint64_t(width) * std::uint64_t(height) > retas::capacity::pixels)
            throw std::invalid_argument("Stamp selection requires a positive bounded page size");
        if (o.transform_selection_all)
            destination->set_region_selection(retas::full_selection(width, height));
        else {
            const auto rectangle = *o.transform_selection;
            if (rectangle.x < 0 || rectangle.y < 0 || std::int64_t(rectangle.x) + rectangle.width > width ||
                std::int64_t(rectangle.y) + rectangle.height > height)
                throw std::invalid_argument("Stamp CLI selection must lie within the page");
            destination->set_region_selection(retas::rectangle_selection(rectangle, {}, {width, height}));
        }
    }
    auto source = destination;
    if (o.stamp_source && !std::filesystem::equivalent(input, *o.stamp_source))
        source = std::make_shared<retas::Document>(retas::decode_cel(retas::read_file(*o.stamp_source)));
    const auto& source_data = source->data;
    const auto source_layer = o.stamp_source_layer.value_or(
        source_data.current_layer < 0 ? source_data.layers.size() : std::size_t(source_data.current_layer));
    if (source_layer >= source_data.layers.size())
        throw std::invalid_argument("Stamp source layer is out of range");
    const auto& source_owner = source_data.layers[source_layer];
    const auto source_plane = o.stamp_source_plane.value_or(
        source_owner.current_plane < 0 ? source_owner.planes.size() : std::size_t(source_owner.current_plane));
    if (source_plane >= source_owner.planes.size())
        throw std::invalid_argument("Stamp source plane is out of range");
    const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
    retas::StampTool tool;
    tool.capture(source, source_layer, source_plane, *o.stamp_source_point);
    const auto& first = o.stamp_points.front();
    const bool millimeters = o.units_metric.value_or(o.supplied.contains("--pen-mm"));
    auto session =
        tool.begin_sample(destination, stamp_preferences(records, o), first.point, first.pressure, millimeters);
    if (!session)
        throw std::runtime_error("Cannot begin stamp stroke");
    const auto check = [](const retas::StampToolResult& result) {
        if (!result.handled || result.cancelled || result.stale || !result.error.empty())
            throw std::runtime_error(result.error.empty() ? "Stamp operation failed" : result.error);
    };
    for (std::size_t i = 1; i + 1 < o.stamp_points.size(); ++i)
        check(session->update_sample(o.stamp_points[i].point, o.stamp_points[i].pressure));
    const auto result = session->finish(o.stamp_points.back().point);
    check(result);
    retas::write_file_atomic(output, retas::encode_cel(destination->data));
    std::cout << "{\"operation\":\"stamp\",\"performed\":" << (result.performed ? "true" : "false")
              << ",\"changed_pixels\":" << result.changed_pixels << ",\"dabs_emitted\":" << result.dabs_emitted
              << "}\n";
}
void transform(const std::filesystem::path& output, retas::DocumentData data, const Options& o) {
    if (!o.transform_selection && !o.transform_selection_all)
        throw std::invalid_argument("Transform requires explicit --selection or --selection-all");
    if (o.transform_steps.empty())
        throw std::invalid_argument("Transform requires at least one step");
    target(data, o);
    retas::Document document(std::move(data));
    const int width = document.data.base.width(), height = document.data.base.height();
    if (width <= 0 || height <= 0)
        throw std::invalid_argument("Transform requires a positive page size");
    if (o.transform_selection_all)
        document.set_region_selection(retas::full_selection(width, height));
    else {
        const auto rectangle = *o.transform_selection;
        if (rectangle.x < 0 || rectangle.y < 0 || std::int64_t(rectangle.x) + rectangle.width > width ||
            std::int64_t(rectangle.y) + rectangle.height > height)
            throw std::invalid_argument("Transform CLI selection must lie within the page");
        document.set_region_selection(retas::rectangle_selection(rectangle, {}, {width, height}));
    }
    if (document.begin_floating_transform() != retas::FloatingTransformBegin::Started)
        throw std::invalid_argument("Transform selection has no supported usable raster payload");
    std::int64_t rotation_run{};
    for (const auto& step : o.transform_steps) {
        if (step.kind != Options::TransformStep::Kind::Rotate)
            rotation_run = 0;
        const auto packet = document.floating_transform()->state().packet;
        switch (step.kind) {
        case Options::TransformStep::Kind::Scale:
            document.switch_floating_transform_operation(retas::FloatingTransformOperation::Scale);
            document.release_floating_transform_scale(
                retas::floating_transform_scale_packet(packet, step.x, step.y, step.anchor));
            break;
        case Options::TransformStep::Kind::Rotate:
            rotation_run += step.angle;
            if (rotation_run < std::numeric_limits<std::int32_t>::min() ||
                rotation_run > std::numeric_limits<std::int32_t>::max())
                throw std::invalid_argument("Consecutive transform rotations exceed int32 degrees");
            document.switch_floating_transform_operation(retas::FloatingTransformOperation::Rotate);
            document.release_floating_transform_rotate(
                retas::floating_transform_rotate_packet(packet, step.angle, step.anchor), std::int32_t(rotation_run));
            break;
        case Options::TransformStep::Kind::ReverseHorizontal:
            document.reverse_floating_transform(false);
            break;
        case Options::TransformStep::Kind::ReverseVertical:
            document.reverse_floating_transform(true);
            break;
        }
    }
    const auto records = document.floating_transform()->state().records;
    const auto result = document.accept_floating_transform();
    if (!result.accepted)
        throw std::runtime_error("Transform acceptance failed");
    retas::write_file_atomic(output, retas::encode_cel(document.data));
    std::cout << "{\"operation\":\"transform\",\"changed\":" << (result.changed ? "true" : "false")
              << ",\"history\":" << (result.history ? "true" : "false") << ",\"records\":" << records << "}\n";
}
void transform_public(const std::filesystem::path& output, retas::DocumentData data, const Options& o,
                      std::string_view name, retas::FloatingTransformCommand command) {
    using Command = retas::FloatingTransformCommand;
    const bool reverse = command == Command::ReverseHorizontal || command == Command::ReverseVertical;
    if (!reverse && o.transform_steps.empty())
        throw std::invalid_argument("Scale/Rotate command CLI requires explicit transform steps");
    if (o.layer || o.plane)
        target(data, o, true);
    retas::Document document(std::move(data));
    set_tool_selection(document, o);
    const auto query = retas::query_floating_transform_command(document);
    const auto dispatched = document.execute_floating_transform_command(command);
    auto result = dispatched.outcome;
    auto records = dispatched.records;
    if (dispatched.begin == retas::FloatingTransformBegin::Unsupported)
        throw std::invalid_argument("Transform command capture profile is unsupported");
    if (dispatched.session_active) {
        std::int64_t rotation_run{};
        for (const auto& step : o.transform_steps) {
            if (step.kind != Options::TransformStep::Kind::Rotate)
                rotation_run = 0;
            switch (step.kind) {
            case Options::TransformStep::Kind::Scale: {
                document.execute_floating_transform_command(Command::Scale);
                const auto packet = document.floating_transform()->state().packet;
                document.release_floating_transform_scale(
                    retas::floating_transform_scale_packet(packet, step.x, step.y, step.anchor));
                break;
            }
            case Options::TransformStep::Kind::Rotate: {
                rotation_run += step.angle;
                if (rotation_run < INT32_MIN || rotation_run > INT32_MAX)
                    throw std::invalid_argument("Consecutive transform rotations exceed int32 degrees");
                document.execute_floating_transform_command(Command::Rotate);
                const auto packet = document.floating_transform()->state().packet;
                document.release_floating_transform_rotate(
                    retas::floating_transform_rotate_packet(packet, step.angle, step.anchor),
                    std::int32_t(rotation_run));
                break;
            }
            case Options::TransformStep::Kind::ReverseHorizontal:
                document.execute_floating_transform_command(Command::ReverseHorizontal);
                break;
            case Options::TransformStep::Kind::ReverseVertical:
                document.execute_floating_transform_command(Command::ReverseVertical);
                break;
            }
        }
        records = document.floating_transform()->state().records;
        result = document.accept_floating_transform();
    }
    retas::write_file_atomic(output, retas::encode_cel(document.data));
    const auto begin = dispatched.begin == retas::FloatingTransformBegin::Started           ? "started"
                       : dispatched.begin == retas::FloatingTransformBegin::NoSelection     ? "no-selection"
                       : dispatched.begin == retas::FloatingTransformBegin::NoUsablePayload ? "no-usable-payload"
                                                                                            : "unsupported";
    std::cout << "{\"operation\":\"" << name << "\",\"handled\":" << (dispatched.handled ? "true" : "false")
              << ",\"query_state\":" << query << ",\"begin\":\"" << begin
              << "\",\"changed\":" << (result.changed ? "true" : "false")
              << ",\"state_changed\":" << (dispatched.state_changed ? "true" : "false")
              << ",\"history\":" << (result.history ? "true" : "false") << ",\"records\":" << records << "}\n";
}
void frame_move(const std::filesystem::path& output, retas::DocumentData data, const Options& o) {
    target(data, o);
    const retas::FrameTarget frame{std::size_t(data.current_layer),
                                   std::size_t(data.layers[std::size_t(data.current_layer)].current_plane)};
    if (data.layers[frame.layer].planes[frame.plane].family == 0x40001008)
        for (const auto& action : o.frame_actions)
            if (action.kind == Options::FrameAction::Kind::Scale || action.kind == Options::FrameAction::Kind::Angle ||
                (action.kind == Options::FrameAction::Kind::Drag &&
                 action.drag != retas::FrameDragOperation::Translate))
                throw std::invalid_argument("Origin Frame only supports position, translation and presets");
    retas::Document document(std::move(data));
    document.begin_frame_move(frame);
    for (const auto& action : o.frame_actions) {
        if (action.kind == Options::FrameAction::Kind::Drag) {
            const auto pivot = retas::frame_parameters(document.data, frame).point;
            document.begin_frame_drag({action.drag, action.start, action.start, pivot});
            document.update_frame_drag(action.end, action.end, o.frame_shift);
            document.release_frame_drag();
        } else if (action.kind == Options::FrameAction::Kind::Preset) {
            document.apply_frame_preset(action.preset);
        } else {
            auto packet = retas::frame_settings(document.data, frame);
            if (action.kind == Options::FrameAction::Kind::Position)
                packet.position = {retas::FrameLength{double(action.start.x), 0, document.data.base.dpi},
                                   retas::FrameLength{double(action.start.y), 0, document.data.base.dpi}};
            else if (action.kind == Options::FrameAction::Kind::Scale)
                packet.scale = action.value;
            else
                packet.angle = action.value;
            document.apply_frame_settings(packet);
        }
    }
    const auto notifications = document.frame_move()->state().notifications;
    if (o.frame_cancel)
        document.cancel_frame_move();
    else
        document.accept_frame_move();
    const bool modified = document.modified(), history = document.can_undo();
    const auto parameters = retas::frame_parameters(document.data, frame);
    retas::write_file_atomic(output, retas::encode_cel(document.data));
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10)
              << "{\"operation\":\"frame-move\",\"accepted\":" << (o.frame_cancel ? "false" : "true")
              << ",\"modified_before_save\":" << (modified ? "true" : "false")
              << ",\"history_added\":" << (history ? 1 : 0) << ",\"notifications\":" << notifications
              << ",\"x\":" << parameters.point.x << ",\"y\":" << parameters.point.y << ",\"scale\":" << parameters.scale
              << ",\"angle\":" << parameters.angle << "}\n";
}
void vanishing_point_move(const std::filesystem::path& output, retas::DocumentData data, const Options& o) {
    target(data, o);
    const retas::VanishingPointTarget point_target{
        std::size_t(data.current_layer), std::size_t(data.layers[std::size_t(data.current_layer)].current_plane)};
    retas::Document document(std::move(data));
    document.begin_vanishing_point_move(point_target);
    // The explicit event sequence also tracks neutral presses: native empty
    // space at ten points has no capture and subsequent moves remain inert.
    bool pressed{};
    const auto release = [&] {
        document.release_vanishing_point_drag();
        pressed = false;
    };
    for (const auto& action : o.vanishing_actions) {
        using Kind = Options::VanishingAction::Kind;
        if (action.kind == Kind::Press || action.kind == Kind::Click) {
            if (pressed)
                throw std::invalid_argument("Release the previous vanishing-point press before starting another");
            document.begin_vanishing_point_drag({action.point, action.point}, action.alt);
            pressed = true;
            if (action.kind == Kind::Click)
                release();
        } else if (action.kind == Kind::Move) {
            if (!pressed)
                throw std::invalid_argument("Vanishing-point move requires a preceding press");
            if (document.vanishing_point_move()->state().dragging)
                document.update_vanishing_point_drag({action.point, action.point});
        } else if (action.kind == Kind::Release) {
            if (!pressed)
                throw std::invalid_argument("Vanishing-point release requires a preceding press");
            release();
        } else {
            if (pressed)
                throw std::invalid_argument("Release the vanishing-point gesture before applying numeric settings");
            auto parameters = retas::vanishing_point_parameters(document.data, point_target);
            if (action.kind == Kind::Settings) {
                parameters.angle_step = action.angle;
                parameters.color = action.color;
                parameters.opacity = action.opacity;
            } else {
                auto& point = parameters.points.at(action.index);
                point.x = {double(action.point.x), 0, document.data.base.dpi};
                point.y = {double(action.point.y), 0, document.data.base.dpi};
                point.selected = action.selected;
            }
            document.apply_vanishing_point_parameters(parameters);
        }
    }
    if (pressed)
        release();
    const auto state = document.vanishing_point_move()->state();
    if (o.vanishing_cancel)
        document.cancel_vanishing_point_move();
    else
        document.accept_vanishing_point_move();
    const bool modified = document.modified(), history = document.can_undo();
    const auto parameters = retas::vanishing_point_parameters(document.data, point_target);
    retas::write_file_atomic(output, retas::encode_cel(document.data));
    std::cout << "{\"operation\":\"vanishing-point-move\",\"accepted\":" << (o.vanishing_cancel ? "false" : "true")
              << ",\"modified_before_save\":" << (modified ? "true" : "false")
              << ",\"history_added\":" << (history ? 1 : 0) << ",\"notifications\":" << state.notifications
              << ",\"redraws\":" << state.redraws << ",\"points\":" << parameters.points.size()
              << ",\"angle_step\":" << parameters.angle_step << ",\"color\":" << parameters.color
              << ",\"opacity\":" << parameters.opacity << "}\n";
}
void document_geometry(const std::filesystem::path& output, retas::DocumentData data, const std::string& operation,
                       const Options& o) {
    retas::Document document(std::move(data));
    retas::DocumentGeometryOutcome result;
    if (operation == "image-size") {
        if (!o.image_width || !o.image_height)
            throw std::invalid_argument("Image Size requires --image-width and --image-height");
        if (o.supplied.contains("--image-custom") && o.image_placement != 10)
            throw std::invalid_argument("Image custom point requires placement10");
        result = document.change_image_size({*o.image_width, *o.image_height, o.image_placement, o.image_custom},
                                            o.geometry_confirm);
    } else if (operation == "image-resolution") {
        if (!o.image_width || !o.image_height || !o.resolution_pixels || !o.resolution_dpi)
            throw std::invalid_argument(
                "Image Resolution requires dialog Lengths, explicit --resolution-pixels and --resolution-dpi");
        result = document.change_image_resolution({*o.image_width, *o.image_height, *o.resolution_dpi,
                                                   (*o.resolution_pixels)[0], (*o.resolution_pixels)[1], o.resample},
                                                  o.geometry_confirm);
    } else if (operation == "fit-camera-frame" || operation == "CEL_FITCAMERAFRAME") {
        result = document.fit_camera_frame(o.geometry_confirm);
    } else {
        if (!o.trim_rectangle)
            throw std::invalid_argument("Trim requires an explicit --trim-rect helper rectangle");
        result = document.trim_document({*o.trim_rectangle, o.trim_origin, o.trim_state}, o.geometry_confirm);
    }
    const bool modified = document.modified();
    retas::write_file_atomic(output, retas::encode_cel(document.data));
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"operation\":\"" << operation
              << "\",\"geometry_changed\":" << (result.geometry_changed ? "true" : "false")
              << ",\"floating_settled\":" << (result.floating_settled ? "true" : "false")
              << ",\"modified_before_save\":" << (modified ? "true" : "false")
              << ",\"metadata_changed\":" << (result.metadata_changed ? "true" : "false")
              << ",\"history_added\":0,\"can_undo\":" << (document.can_undo() ? "true" : "false")
              << ",\"can_redo\":" << (document.can_redo() ? "true" : "false") << ",\"target_x\":" << result.target.x
              << ",\"target_y\":" << result.target.y << ",\"target_width\":" << result.target.width
              << ",\"target_height\":" << result.target.height << ",\"width\":" << document.data.base.width()
              << ",\"height\":" << document.data.base.height() << ",\"dpi\":" << document.data.base.dpi << "}\n";
}
void paper_setting(const std::filesystem::path& input, const std::filesystem::path& output, retas::DocumentData data,
                   const std::string& operation, const Options& o) {
    auto request = retas::can_change_paper_setting(data) && !o.paper_ratio ? retas::paper_setting_defaults(data)
                                                                           : retas::PaperSettingRequest{};
    if (!o.paper_scale)
        request.scale_percent = data.base.scale;
    if (o.paper_ratio) {
        request.ratio_x = (*o.paper_ratio)[0];
        request.ratio_y = (*o.paper_ratio)[1];
    }
    if (o.paper_scale)
        request.scale_percent = *o.paper_scale;
    if (o.paper_anchor)
        request.canvas_anchor = *o.paper_anchor;
    if (o.paper_frame_position)
        request.frame_position = *o.paper_frame_position;
    request.backup = o.paper_backup;
    retas::Document document(std::move(data));
    document.path = input;
    const auto result = document.change_paper_setting(request, o.geometry_confirm);
    const auto bytes = retas::encode_cel(document.data);
    retas::write_file_atomic(output, bytes);
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"operation\":\"" << operation
              << "\",\"accepted\":" << (result.accepted ? "true" : "false")
              << ",\"canvas_changed\":" << (result.canvas_changed ? "true" : "false")
              << ",\"resolution_applied\":" << (result.resolution_applied ? "true" : "false")
              << ",\"frame_position_applied\":" << (result.frame_position_applied ? "true" : "false")
              << ",\"floating_settled\":" << (result.floating_settled ? "true" : "false")
              << ",\"history_added\":0,\"modified_before_save\":" << (document.modified() ? "true" : "false")
              << ",\"width\":" << document.data.base.width() << ",\"height\":" << document.data.base.height()
              << ",\"dpi\":" << document.data.base.dpi << ",\"scale_percent\":" << document.data.base.scale
              << ",\"backup_path\":";
    json_string(std::cout, result.backup_path.string());
    std::cout << "}\n";
}
void model_thumbnail(const std::filesystem::path& input, const std::filesystem::path& output,
                     const std::string& operation, const Options& o) {
    allowed(o, {});
    const bool info = operation == "model-thumbnail-info", store = operation == "model-thumbnail-store";
    if (input == "-" || !std::filesystem::is_regular_file(std::filesystem::symlink_status(input)))
        throw std::invalid_argument("Model thumbnail input requires a regular file");
    if (info) {
        if (output != "-")
            throw std::invalid_argument("Model thumbnail info requires output '-'");
    } else {
        if (output == "-")
            throw std::invalid_argument("Model thumbnail output requires a file path");
        const auto state = std::filesystem::symlink_status(output);
        if (state.type() != std::filesystem::file_type::not_found && !std::filesystem::is_regular_file(state))
            throw std::invalid_argument("Model thumbnail output requires a regular file or new path");
    }
    const auto ext = extension(input);
    const auto container = ext == ".cel"   ? retas::ModelThumbnailContainer::Cel
                           : ext == ".dga" ? retas::ModelThumbnailContainer::Dga
                                           : retas::ModelThumbnailContainer::Generic;
    if (store && container != retas::ModelThumbnailContainer::Generic)
        throw std::invalid_argument("Model thumbnail store applies to generic image files");
    const auto bytes = retas::read_file(input);
    retas::CelFolderBudget budget{0, bytes.size()};
    const retas::ModelThumbnailContext context{&budget, {}};
    auto thumbnail = retas::read_model_thumbnail(bytes, container, context);
    bool generated{};
    if (!thumbnail && container == retas::ModelThumbnailContainer::Generic) {
        thumbnail = retas::make_model_thumbnail(retas::decode_model_thumbnail_source(bytes, ext, context), context);
        generated = true;
    }
    const char* source = !thumbnail                                             ? "none"
                         : generated                                            ? "generated"
                         : container == retas::ModelThumbnailContainer::Generic ? "ff07"
                                                                                : "cel-preview";
    if (!info) {
        if (!thumbnail)
            throw std::invalid_argument("File has no model thumbnail");
        if (!store)
            retas::write_file_atomic(output, retas::encode_model_thumbnail(*thumbnail, context));
        else if (!generated)
            retas::write_file_atomic(output, bytes);
        else
            retas::write_file_atomic(output, retas::store_model_thumbnail(bytes, *thumbnail, context));
    }
    std::cout << "{\"operation\":\"" << operation << "\",\"source\":\"" << source
              << "\",\"found\":" << (thumbnail ? "true" : "false");
    if (thumbnail)
        std::cout << ",\"width\":" << thumbnail->width << ",\"height\":" << thumbnail->height
                  << ",\"depth\":" << thumbnail->depth << ",\"empty\":" << (!thumbnail->image ? "true" : "false");
    std::cout << "}\n";
}
void cut_root_children(retas::CutFolderRoot& root, const Options& o, retas::CelFolderBudget& budget) {
    retas::MngCatalogOptions options;
    options.image_extensions = o.cel_folder_extensions;
    auto actions = o.root_child_actions;
    if (actions.empty())
        actions.push_back({false, 0});
    std::ostringstream json;
    json << "{\"operation\":\"cut-root-children\",\"stages\":[";
    bool first_stage = true;
    std::size_t estimate = 1024, rows{}, folders{};
    const auto admit = [&](std::size_t bytes) {
        constexpr std::size_t cap = retas::capacity::bytes;
        if (bytes > cap - estimate)
            throw std::length_error("CutFolder child JSON exceeds representable size admission");
        estimate += bytes;
    };
    for (const auto action : actions) {
        if (action.clear)
            root.clear_children(action.mask);
        else
            root.expand_children(action.mask, options, budget);
        const auto views = root.child_folders();
        admit(256);
        if (!first_stage)
            json << ',';
        first_stage = false;
        json << "{\"action\":\"" << (action.clear ? "clear" : "expand") << "\",\"mask\":" << action.mask
             << ",\"folders\":[";
        bool first = true;
        for (const auto& child : views) {
            if (++folders == 0)
                throw std::length_error("CutFolder child JSON count overflow");
            const auto path = child.path.string();
            admit(512 + path.size() * 6);
            if (!first)
                json << ',';
            first = false;
            json << "{\"path\":";
            json_string(json, path);
            json << ",\"flags\":" << child.flags << ",\"created\":" << (child.owner.created() ? "true" : "false")
                 << ",\"pending_write\":" << (child.owner.dirty() ? "true" : "false")
                 << ",\"field_70\":" << child.owner.index().field_70 << ",\"field_74\":" << child.owner.index().field_74
                 << ",\"entries\":[";
            bool first_entry = true;
            for (const auto& entry : child.owner.index().entries) {
                if (++rows == 0)
                    throw std::length_error("CutFolder child JSON count overflow");
                admit(128 + (entry.filename.size() + entry.number.size()) * 6);
                if (!first_entry)
                    json << ',';
                first_entry = false;
                json << "{\"filename\":";
                json_string(json, entry.filename);
                json << ",\"number\":";
                json_string(json, entry.number);
                json << ",\"position\":" << entry.position << '}';
            }
            json << "]}";
        }
        json << "],\"failures\":[";
        first = true;
        for (const auto& failure : root.child_failures()) {
            const auto path = failure.path.string();
            admit(128 + (path.size() + failure.error.size()) * 6);
            if (!first)
                json << ',';
            first = false;
            json << "{\"path\":";
            json_string(json, path);
            json << ",\"error\":";
            json_string(json, failure.error);
            json << '}';
        }
        json << "]}";
    }
    root.close();
    json << "]}\n";
    std::cout << json.str();
}
void cut_root_cache(const std::filesystem::path& input, const Options& o,
                    const retas::CutFolderRootLoadSettings& settings) {
    retas::CutFolderRootManager manager;
    retas::CelFolderBudget budget;
    struct Lease {
        retas::CutFolderRoot* root;
        std::size_t owner;
    };
    std::vector<Lease> leases;
    leases.reserve(o.root_cache_actions.size() + 1);
    std::size_t next_owner{};
    std::ostringstream json;
    json << "{\"operation\":\"cut-root-cache\",\"stages\":[";
    bool first = true;
    const auto acquire = [&](const std::filesystem::path& path) {
        auto* root = manager.acquire(path, settings, budget);
        const auto found = std::ranges::find_if(leases, [&](const auto& lease) { return lease.root == root; });
        const auto owner = found == leases.end() ? next_owner++ : found->owner;
        leases.push_back({root, owner});
        return leases.size() - 1;
    };
    const auto report = [&](const char* action, std::size_t index) {
        const auto& lease = leases[index];
        const auto count = lease.root ? lease.root->child_count() : 0;
        if (!first)
            json << ',';
        first = false;
        json << "{\"action\":\"" << action << "\",\"lease\":" << index << ",\"owner\":" << lease.owner
             << ",\"references\":" << manager.references(lease.root) << ",\"roots\":" << manager.size()
             << ",\"children\":" << count << '}';
    };
    report("acquire", acquire(input));
    retas::MngCatalogOptions children;
    children.image_extensions = o.cel_folder_extensions;
    for (const auto& action : o.root_cache_actions) {
        if (action.kind == Options::RootCacheAction::Acquire) {
            const auto path = std::filesystem::path(std::u8string(action.path.begin(), action.path.end()));
            report("acquire", acquire(path));
            continue;
        }
        if (action.lease >= leases.size() || !leases[action.lease].root)
            throw std::invalid_argument("CutFolder cache action requires a live lease");
        auto& lease = leases[action.lease];
        if (action.kind == Options::RootCacheAction::Release) {
            manager.release(lease.root);
            report("release", action.lease);
        } else {
            lease.root->expand_children(action.mask, children, budget);
            report("expand", action.lease);
        }
    }
    manager.close();
    json << "]}\n";
    std::cout << json.str();
}
void cut_root_load(const std::filesystem::path& input, const std::filesystem::path& output,
                   const std::string& operation, const Options& o) {
    if (operation == "cut-root-cache")
        allowed(o, {"--model-root", "--model-location", "--mn6-label-hex", "--cf6-image-extension",
                    "--root-cache-acquire", "--root-cache-release", "--root-cache-expand"});
    else if (operation == "cut-root-children")
        allowed(o, {"--model-root", "--model-location", "--mn6-label-hex", "--cf6-image-extension", "--root-child-mask",
                    "--root-child-clear-mask"});
    else
        allowed(o, {"--model-root", "--model-location", "--mn6-label-hex", "--cf6-image-extension"});
    if (output != "-" || !o.model_root || o.mn6_labels.size() != 9)
        throw std::invalid_argument("CutFolder load/admit requires output '-', native model root and nine labels");
    retas::CutFolderRootLoadSettings settings;
    settings.model_root = *o.model_root;
    settings.model_locations = o.model_locations;
    settings.image_extensions = o.cel_folder_extensions;
    std::copy(o.mn6_labels.begin(), o.mn6_labels.end(), settings.category_names.begin());
    if (operation == "cut-root-cache") {
        cut_root_cache(input, o, settings);
        return;
    }
    if (operation == "cut-root-admit") {
        const auto result = retas::admit_cut_folder_root(input, settings);
        std::cout << "{\"operation\":\"cut-root-admit\",\"kind\":" << result.kind << ",\"selected_path\":";
        json_string(std::cout, result.selected_path.string());
        std::cout << ",\"error\":";
        json_string(std::cout, result.error);
        std::cout << "}\n";
        return;
    }
    retas::CelFolderBudget budget;
    auto root = retas::CutFolderRoot::load(input, settings, budget);
    if (operation == "cut-root-children") {
        cut_root_children(root, o, budget);
        return;
    }
    if (operation == "cut-root-save")
        root.save();
    std::cout << "{\"operation\":\"" << operation << "\",\"mn6\":";
    json_string(std::cout, root.archive_path().string());
    std::cout << ",\"mng\":";
    json_string(std::cout, root.management_path().string());
    std::cout << ",\"dirty\":" << (root.dirty() ? "true" : "false")
              << ",\"write_suppressed\":" << (root.write_suppressed() ? "true" : "false") << ",\"archive\":";
    retas::cli_detail::mn6_json(std::cout, root.archive());
    std::cout << ",\"model_bindings\":[";
    bool first = true;
    for (const auto& model : root.model_bindings()) {
        if (!first)
            std::cout << ',';
        first = false;
        std::cout << "{\"path\":";
        json_string(std::cout, model.native_path);
        std::cout << ",\"host_path\":";
        json_string(std::cout, model.host_path.string());
        std::cout << ",\"image\":" << (model.image ? "true" : "false")
                  << ",\"layered\":" << (model.layered ? "true" : "false")
                  << ",\"generated\":" << (model.generated ? "true" : "false")
                  << ",\"write_suppressed\":" << (model.write_suppressed ? "true" : "false")
                  << ",\"thumbnail\":" << (model.thumbnail ? "true" : "false");
        if (model.thumbnail)
            std::cout << ",\"width\":" << model.thumbnail->width << ",\"height\":" << model.thumbnail->height
                      << ",\"depth\":" << model.thumbnail->depth;
        std::cout << '}';
    }
    std::cout << "],\"model_failures\":[";
    first = true;
    for (const auto& failure : root.model_failures()) {
        if (!first)
            std::cout << ',';
        first = false;
        std::cout << "{\"source_index\":" << failure.source_index << ",\"error\":";
        json_string(std::cout, failure.error);
        std::cout << '}';
    }
    std::cout << "]}\n";
}
void cut_root(const std::filesystem::path& input, const std::filesystem::path& output, const Options& o,
              bool with_score = false) {
    if (with_score)
        allowed(o, {"--mn6-kind", "--mn6-label-hex", "--root-name", "--root-name-kind", "--root-layers",
                    "--root-omit-bg", "--root-key", "--root-inbetween", "--root-field38", "--root-field54", "--frames",
                    "--add-bg", "--create-score"});
    else
        allowed(o, {"--mn6-kind", "--mn6-label-hex", "--root-name", "--root-name-kind", "--root-layers",
                    "--root-omit-bg", "--root-key", "--root-inbetween", "--root-field38", "--root-field54"});
    if (output == "-" || o.mn6_labels.size() != 9)
        throw std::invalid_argument("CutFolder root creation requires a parent and nine labels");
    retas::CutFolderNewSettings settings;
    if (input != "-") {
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(input)))
            throw std::invalid_argument("CutFolder source requires a regular CT06 file");
        std::ifstream file(input, std::ios::binary | std::ios::ate);
        if (!file)
            throw std::runtime_error("Cannot open CutFolder metadata source");
        const auto n = file.tellg();
        if (n < 0 || n > std::streamoff(retas::mn6_max_bytes))
            throw std::length_error("CutFolder metadata source size overflow");
        retas::Bytes bytes(std::size_t(n), 0);
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
            throw std::runtime_error("Short CutFolder metadata source read");
        const auto raw = retas::decode_mn6_archive(bytes);
        settings.kind = raw.info.kind;
        settings.metadata = retas::project_cut_folder_new_metadata(raw.info);
    }
    settings.kind = o.mn6_kind.value_or(settings.kind);
    settings.name = o.cut_root_name.value_or("");
    settings.name_kind = o.cut_root_name_kind.value_or(0);
    settings.layout.layer_count = o.cut_root_layers.value_or(0);
    settings.layout.omit_background = o.cut_root_omit_bg.value_or(0);
    if (o.cut_root_field38)
        settings.metadata.field_38 = *o.cut_root_field38;
    if (o.cut_root_field54)
        settings.metadata.field_54 = *o.cut_root_field54;
    std::copy(o.mn6_labels.begin(), o.mn6_labels.end(), settings.category_names.begin());
    const auto domain = std::max<std::int64_t>(0, std::int64_t(settings.layout.layer_count) + 1 -
                                                      (settings.layout.omit_background != 0));
    const auto flags = [&](const auto& rows, auto& out) {
        if (rows.empty())
            return;
        if (settings.kind != 2 || domain > INT32_MAX)
            throw std::invalid_argument("CutFolder flags require an admitted kind2 layout");
        out.resize(std::size_t(domain));
        for (auto [index, value] : rows) {
            if (index >= domain)
                throw std::invalid_argument("CutFolder flag index exceeds layout domain");
            out[std::size_t(index)] = value;
        }
    };
    flags(o.cut_root_keys, settings.layout.key);
    flags(o.cut_root_inbetweens, settings.layout.inbetween);
    if (with_score) {
        retas::CutFolderScoreOptions accepted;
        accepted.create_score = o.create_score.value_or(1) != 0;
        accepted.add_background = o.add_background.value_or(0) != 0;
        if (accepted.create_score && (!o.frames || !o.cut_root_layers))
            throw std::invalid_argument("Score Cut creation requires explicit --frames and --root-layers");
        accepted.frame_count = o.frames.value_or(0);
        retas::CutFolderRootLoadSettings load;
        load.category_names = settings.category_names;
        const auto made = retas::create_score_cut_folder(output, settings, accepted, std::move(load));
        std::cout << "{\"operation\":\"score-cut-create\",\"created\":" << (made.created ? "true" : "false")
                  << ",\"score_created\":" << (made.score_created ? "true" : "false") << ",\"score\":";
        json_string(std::cout, made.score_path.string());
        std::cout << ",\"error\":";
        json_string(std::cout, made.score_error);
        std::cout << "}\n";
        return;
    }
    auto root = retas::CutFolderRoot::create(output, settings);
    std::cout << "{\"operation\":\"cut-root-create\",\"created\":" << (root ? "true" : "false");
    if (root) {
        root->close();
        std::cout << ",\"path\":";
        json_string(std::cout, root->directory().string());
        std::cout << ",\"mn6\":";
        json_string(std::cout, root->archive_path().string());
        std::cout << ",\"mng\":";
        json_string(std::cout, root->management_path().string());
    }
    std::cout << "}\n";
}
void mn6(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
         const Options& o) {
    const bool create = operation == "mn6-create", paths = operation == "mn6-model-paths",
               repath = operation == "mn6-model-repath", info = operation == "mn6-info" || paths;
    if (create)
        allowed(o, {"--mn6-kind", "--mn6-label-hex"});
    else if (paths)
        allowed(o, {"--model-root"});
    else if (repath)
        allowed(o, {"--model-root", "--model-bound-path"});
    else
        allowed(o, {});
    if ((paths || repath) && !o.model_root)
        throw std::invalid_argument("MN6 model path operations require an explicit native root");
    if (repath && o.model_bound_paths.empty())
        throw std::invalid_argument("MN6 repath requires explicit bound-path actions");
    if (info ? output != "-" : output == "-")
        throw std::invalid_argument("MN6 info requires output '-', writes require a file");
    retas::Mn6Archive archive;
    if (create) {
        if (input != "-" || !o.mn6_kind || o.mn6_labels.size() != 9)
            throw std::invalid_argument("MN6 create requires input '-', kind and nine explicit labels");
        std::array<retas::Bytes, 9> names;
        std::copy(o.mn6_labels.begin(), o.mn6_labels.end(), names.begin());
        archive = retas::make_mn6_archive(*o.mn6_kind, names);
    } else {
        if (input == "-" || !std::filesystem::is_regular_file(std::filesystem::symlink_status(input)))
            throw std::invalid_argument("MN6 input requires a regular file");
        std::ifstream file(input, std::ios::binary | std::ios::ate);
        if (!file)
            throw std::runtime_error("Cannot open MN6 archive");
        const auto size = file.tellg();
        if (size < 0 || size > std::streamoff(retas::mn6_max_bytes))
            throw std::length_error("MN6 size overflow");
        retas::Bytes bytes(std::size_t(size), 0);
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
            throw std::runtime_error("Short MN6 file read");
        archive = retas::decode_mn6_archive(bytes);
    }
    if (paths) {
        std::vector<std::string> resolved;
        resolved.reserve(archive.models.size());
        for (const auto& m : archive.models)
            resolved.push_back(retas::load_cut_folder_model_path(*o.model_root, m.image_path, m.relative_path_flag));
        std::cout << "{\"operation\":\"mn6-model-paths\",\"models\":[";
        bool first = true;
        for (std::size_t n = 0; n < resolved.size(); ++n) {
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << "{\"index\":" << n << ",\"path\":";
            json_string(std::cout, resolved[n]);
            std::cout << '}';
        }
        std::cout << "]}\n";
        return;
    }
    if (repath)
        for (const auto& [index, path] : o.model_bound_paths) {
            if (index >= archive.models.size())
                throw std::invalid_argument("MN6 model path index out of range");
            const auto replacement = retas::save_cut_folder_model_path(*o.model_root, path);
            auto& m = archive.models[index];
            m.image_path = replacement.image_path;
            m.relative_path_flag = replacement.relative_path_flag;
        }
    if (info) {
        retas::cli_detail::mn6_json(std::cout, archive);
        return;
    }
    const auto state = std::filesystem::symlink_status(output);
    if (state.type() != std::filesystem::file_type::not_found && !std::filesystem::is_regular_file(state))
        throw std::invalid_argument("MN6 output requires a regular file or new path");
    const auto bytes = retas::encode_mn6_archive(archive);
    retas::write_file_atomic(output, bytes);
    std::cout << "{\"operation\":\"" << operation << "\",\"bytes\":" << bytes.size() << "}\n";
}
void cel_folder(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
                const Options& o) {
    const retas::NativePreferenceEncoding encoding{o.preference_code_page.value_or(20127)};
    const auto decoded = [&](const std::string& value) {
        return retas::decode_native_preference_text({reinterpret_cast<const std::uint8_t*>(value.data()), value.size()},
                                                    encoding);
    };
    const auto encoded = [&](const std::string& value) {
        auto bytes = retas::encode_native_preference_text(value, encoding);
        if (bytes.size() > 65535)
            throw std::length_error("CF06 encoded CLI text exceeds65535 bytes");
        return std::string(bytes.begin(), bytes.end());
    };
    if (operation == "cf6-refresh") {
        allowed(o, {"--cf6-image-extension", "--pref-code-page"});
        if (output != "-")
            throw std::invalid_argument("cf6-refresh requires output '-'");
        retas::CelFolderBudget budget;
        auto folder = retas::CelFolder::open(input, o.cel_folder_extensions, budget, {}, encoding);
        const bool changed = folder.dirty(), created = folder.created();
        // Existing native number labels may contain opaque ACP bytes. Validate
        // the JSON projection before Close publishes a refreshed existing index.
        std::ostringstream entries;
        bool first = true;
        std::size_t json_work{};
        for (const auto& entry : folder.index().entries) {
            const auto filename = decoded(entry.filename), number = decoded(entry.number);
            const auto cost = 6 * (filename.size() + number.size()) + 128;
            constexpr std::size_t limit = retas::capacity::counter;
            if (cost > limit - json_work)
                throw std::length_error("CF06 refresh JSON exceeds representable size admission limit");
            json_work += cost;
            if (!first)
                entries << ',';
            first = false;
            entries << "{\"filename\":";
            json_string(entries, filename);
            entries << ",\"number\":";
            json_string(entries, number);
            entries << ",\"position\":" << entry.position << '}';
        }
        const auto json = entries.str();
        folder.close();
        std::cout << "{\"operation\":\"cf6-refresh\",\"created\":" << (created ? "true" : "false")
                  << ",\"pending_write_before_close\":" << (changed ? "true" : "false")
                  << ",\"write_suppressed\":" << (folder.write_suppressed() ? "true" : "false")
                  << ",\"records\":" << folder.index().entries.size() << ",\"entries\":[" << json << "]}\n";
        return;
    }
    const bool info = operation == "cf6-info";
    if (operation == "cf6-write")
        allowed(o, {"--cf6-field70", "--cf6-field74", "--cf6-entry", "--pref-code-page"});
    else
        allowed(o, {});
    if (info ? output != "-" : output == "-")
        throw std::invalid_argument("CF06 info requires output '-', writes require a file");
    if (operation == "cf6-write")
        (void)encoded("");
    retas::Bytes bytes;
    if (input != "-") {
        if (!std::filesystem::is_regular_file(input))
            throw std::invalid_argument("CF06 input requires a regular file");
        std::ifstream stream(input, std::ios::binary | std::ios::ate);
        if (!stream)
            throw std::runtime_error("Cannot open CF06 file");
        const auto size = stream.tellg();
        if (size < 0 || size > std::streamoff(retas::cel_folder_max_bytes))
            throw std::length_error("CF06 size overflow");
        bytes.resize(std::size_t(size));
        stream.seekg(0);
        if (!stream.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
            throw std::runtime_error("Short CF06 file read");
    } else if (operation != "cf6-write")
        throw std::invalid_argument("Only cf6-write creates a new CF06 file");
    if (info) {
        const auto raw = retas::decode_cel_folder_metadata(bytes);
        std::cout << "{\"operation\":\"cf6-info\",\"version\":" << raw.version << ",\"field_70\":" << raw.field_70
                  << ",\"field_74\":" << raw.field_74 << ",\"records\":" << raw.records.size() << ",\"entries\":[";
        const auto hex = [&](const retas::Bytes& value) {
            std::cout << '"';
            for (auto c : value)
                std::cout << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
            std::cout << '"';
        };
        bool first = true;
        for (const auto& row : raw.records) {
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << "{\"filename_hex\":";
            hex(row.filename);
            std::cout << ",\"number_hex\":";
            hex(row.number);
            std::cout << ",\"position\":" << row.position << '}';
        }
        std::cout << "]}\n";
        return;
    }
    if (operation == "cf6-copy")
        bytes = retas::encode_cel_folder_metadata(retas::decode_cel_folder_metadata(bytes));
    else {
        auto index = input == "-" ? retas::CelFolderIndex{} : retas::load_native_cel_folder_index(bytes, {}, encoding);
        if (o.cel_folder_field70)
            index.field_70 = *o.cel_folder_field70;
        if (o.cel_folder_field74)
            index.field_74 = *o.cel_folder_field74;
        if (o.supplied.contains("--cf6-entry")) {
            index.entries.clear();
            index.entries.reserve(o.cel_folder_entries.size());
            for (const auto& entry : o.cel_folder_entries)
                index.entries.push_back({encoded(entry.filename), encoded(entry.number), entry.position});
        }
        bytes = retas::save_native_cel_folder_index(index, {}, encoding);
    }
    retas::write_file_atomic(output, bytes);
    std::cout << "{\"operation\":\"" << operation << "\",\"bytes\":" << bytes.size() << "}\n";
}
void management(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
                const Options& o) {
    const bool query = operation == "mng-string" || operation == "mng-integer";
    if (query) {
        allowed(o, {"--mng-tag"});
        if (!o.management_tag || output != "-")
            throw std::invalid_argument("Management query requires output '-' and --mng-tag");
    } else if (operation == "mng-write")
        allowed(o, {"--mng-string", "--mng-int"});
    else
        allowed(o, {});
    if (!query && output == "-")
        throw std::invalid_argument("Management write requires an output file");
    retas::Bytes bytes;
    if (input == "-") {
        if (operation != "mng-write")
            throw std::invalid_argument("Only mng-write creates a new management file");
        bytes = retas::make_management_file();
    } else {
        if (!std::filesystem::is_regular_file(input))
            throw std::invalid_argument("Management input requires a regular file");
        std::ifstream stream(input, std::ios::binary | std::ios::ate);
        if (!stream)
            throw std::runtime_error("Cannot open management file");
        const auto size = stream.tellg();
        if (size < 0 || size > std::streamoff(retas::management_max_bytes))
            throw std::length_error("Management file size overflow");
        bytes.resize(std::size_t(size));
        stream.seekg(0);
        if (!stream.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
            throw std::runtime_error("Short management file read");
    }
    if (query) {
        if (operation == "mng-string") {
            const auto value = retas::management_string(bytes, *o.management_tag);
            std::cout << "{\"operation\":\"mng-string\",\"found\":" << (value ? "true" : "false")
                      << ",\"value_hex\":\"";
            if (value)
                for (const unsigned char c : *value)
                    std::cout << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
            std::cout << "\"}\n";
        } else {
            std::int32_t value{};
            const bool found = retas::management_integer(bytes, *o.management_tag, value);
            std::cout << "{\"operation\":\"mng-integer\",\"found\":" << (found ? "true" : "false")
                      << ",\"value\":" << value << "}\n";
        }
        return;
    }
    for (const auto& edit : o.management_edits) {
        if (const auto* value = std::get_if<std::string>(&edit.value))
            retas::set_management_string(bytes, edit.tag, *value);
        else
            retas::set_management_integer(bytes, edit.tag, std::get<std::int32_t>(edit.value));
    }
    retas::write_file_atomic(output, bytes);
    std::cout << "{\"operation\":\"" << operation << "\",\"bytes\":" << bytes.size() << "}\n";
}
void batch_set(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
               const Options& o) {
#if RETAS_HAS_BATCH_SET
    const bool native = operation == "batch-set-prefs-native" || operation == "batch-set-copy-native" ||
                        operation == "batch-set-run-native" || operation == "batch-set-resolve-native";
    const retas::NativePreferenceEncoding encoding{o.preference_code_page.value_or(20127)};
    const auto encoded = [&](const std::string& text) {
        const auto bytes = retas::encode_native_preference_text(text, encoding);
        return std::string(bytes.begin(), bytes.end());
    };
    const auto encoded_optional = [&](const std::optional<std::string>& text) -> std::optional<std::string> {
        return text ? std::optional<std::string>(encoded(*text)) : std::nullopt;
    };
    const auto path_utf8 = [](const std::filesystem::path& path) {
        const auto text = path.generic_u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    };
    const auto decoded = [&](const std::string& text) {
        return retas::decode_native_preference_text({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()},
                                                    encoding);
    };
    if (native)
        (void)encoded("");
    if (operation == "batch-set-resolve-native") {
        allowed(o,
                {"--batch-documents", "--cf6-image-extension", "--batch-open-folder", "--batch-prefix",
                 "--batch-number", "--batch-number-kind"},
                native ? "--pref-code-page" : "");
        if (!o.batch_documents)
            throw std::invalid_argument("Native BatchSet resolve requires --batch-documents");
        retas::NativeBatchSetEnvironment environment;
        environment.documents_directory = *o.batch_documents;
        environment.catalog.image_extensions = o.cel_folder_extensions;
        retas::NativeBatchSetDefaults defaults;
        defaults.open_folder = encoded_optional(o.batch_open_folder);
        defaults.layer_name = encoded_optional(o.batch_prefix);
        defaults.number = o.batch_number;
        defaults.number_kind = o.batch_number_kind;
        const auto result = retas::load_native_batch_set_environment(input, environment, defaults, {}, encoding);
        std::ostringstream report;
        report << "{\"operation\":\"batch-set-resolve-native\",\"lists\":" << result.set.lists.size()
               << ",\"outputs\":[";
        bool first = true;
        for (const auto& state : result.outputs) {
            if (!first)
                report << ',';
            first = false;
            const auto& item =
                std::get<retas::BatchOutputItem>(result.set.lists[state.list].list->items[state.item].value);
            report << "{\"list\":" << state.list << ",\"item\":" << state.item
                   << ",\"used_documents\":" << (state.used_documents ? "true" : "false")
                   << ",\"management_found\":" << (state.catalog.management_found ? "true" : "false") << ",\"path\":";
            json_string(report, decoded(*item.path));
            report << ",\"cut_folder_name\":";
            json_string(report, decoded(*item.cut_folder_name));
            report << ",\"folders\":[";
            bool first_path = true;
            for (const auto& path : state.catalog.folders) {
                if (!first_path)
                    report << ',';
                first_path = false;
                json_string(report, path_utf8(path));
            }
            report << "],\"rejected_folders\":" << state.catalog.rejected_folders.size() << '}';
        }
        report << "]}\n";
        const auto json = report.str();
        if (output != "-")
            retas::save_native_batch_set_preferences(output, result.set, {}, encoding);
        std::cout << json;
        return;
    }
    if (operation == "batch-set-prefs" || operation == "batch-set-prefs-native") {
        allowed(o,
                {"--batch-source", "--batch-item", "--batch-input", "--batch-folder", "--batch-output",
                 "--batch-extension", "--batch-prefix", "--batch-number", "--batch-number-kind", "--batch-divide",
                 "--batch-cut-folder", "--name", "--fill-row", "--fill-family", "--prefs", "--wait-time",
                 "--batch-open-folder"},
                native ? "--pref-code-page" : "");
        if (!native && o.batch_open_folder)
            throw std::invalid_argument("--batch-open-folder requires a native BatchSet command");
        if (input != std::filesystem::path("-"))
            throw std::invalid_argument("BatchSet creation requires input '-'");
        if (output == std::filesystem::path("-"))
            throw std::invalid_argument("BatchSet creation requires an output directory");
        if (o.batch_inputs.empty() && o.batch_folders.empty())
            throw std::invalid_argument("BatchSet creation requires input files or folders");
        if (!o.batch_inputs.empty() && !o.batch_folders.empty())
            throw std::invalid_argument("Choose batch input files or folders");
        const bool numbered = o.batch_prefix || o.batch_number || o.batch_number_kind;
        if (numbered) {
            if (!o.batch_output || o.batch_output->empty() || !o.batch_prefix || !o.batch_number ||
                (!o.batch_divide.value_or(0) && !o.batch_number_kind))
                throw std::invalid_argument(
                    "Numbered batch output requires output, prefix, number and non-Divide number kind");
            if (*o.batch_prefix == " " || o.batch_prefix->size() > 255 ||
                std::any_of(o.batch_prefix->begin(), o.batch_prefix->end(), [native](unsigned char c) {
                    return c < 32 || c == 127 || (!native && c > 126) || c == '/' || c == '\\' || c == ':';
                }))
                throw std::invalid_argument(
                    "Batch prefix must be printable ASCII of at most 255 bytes and cannot be the empty PFF sentinel");
        }

        if (o.batch_output && (o.batch_output->empty() || *o.batch_output == " "))
            throw std::invalid_argument("Batch output directory cannot be empty");
        if (o.batch_extension && (!o.batch_output || o.batch_output->empty()))
            throw std::invalid_argument("Batch extension requires an explicit output directory");
        const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
        if (o.batch_source &&
            ((o.batch_folders.empty() && *o.batch_source == 1) || (!o.batch_folders.empty() && *o.batch_source != 1)))
            throw std::invalid_argument("Batch SourceKind does not match file/folder inputs");
        retas::BatchInputItem source;
        source.source_kind = o.batch_source.value_or(o.batch_folders.empty() ? 0 : 1);
        source.files = o.batch_inputs;
        source.folders = o.batch_folders;
        retas::BatchOutputItem destination;
        destination.source_kind = 2;
        destination.wait_time = o.batch_wait_time.value_or(0);
        destination.divide_flag = o.batch_divide.value_or(0);
        destination.cut_folder_name = o.batch_cut_folder;
        if (o.batch_output) {
            destination.source_kind = numbered ? 0 : 1;
            destination.path = *o.batch_output;
            destination.extension = o.batch_extension;
        }
        if (numbered) {
            destination.layer_name = o.batch_prefix;
            destination.number = o.batch_number;
            destination.number_kind = o.batch_number_kind;
        }
        retas::BatchList list;
        list.name = o.supplied.contains("--name") ? o.name : "Consecutive Fill";
        list.items.push_back({1, true, 1, 0, std::move(source)});
        if (o.batch_items.empty())
            list.items.push_back({23, true, 1, 0, consecutive_fill_preferences(records, o)});
        else
            for (const auto& [kind, path] : o.batch_items) {
                const auto pref = path == "-" ? retas::PrefArchive{} : read_preferences(path);
                if (kind == 23)
                    list.items.push_back({kind, true, 1, 0, retas::load_consecutive_fill_preferences(pref)});
                else
                    list.items.push_back({kind, true, 1, 0,
                                          path == "-" ? retas::default_batch_operation(kind)
                                                      : retas::load_batch_operation_preferences(kind, pref)});
            }
        list.items.push_back({2, true, 1, 0, std::move(destination)});
        retas::BatchSetArchive archive;
        archive.set.lists.push_back({6, std::move(list)});
        if (!o.batch_items.empty() &&
            (o.preferences || o.supplied.contains("--fill-row") || o.supplied.contains("--fill-family")))
            throw std::invalid_argument(
                "Explicit --batch-item packets cannot be combined with implicit BFIL overrides");
        if (!native)
            for (std::size_t i = 0; i < o.batch_items.size(); ++i)
                if (o.batch_items[i].second != "-")
                    archive.files.push_back({"BatchList1/BatchItem" + std::to_string(i + 2) + "/pref.pff",
                                             retas::read_file(o.batch_items[i].second)});
        if (o.preferences && !native)
            archive.files.push_back({"BatchList1/BatchItem2/pref.pff", retas::encode_preference_archive(records)});
        if (native) {
            archive.set.open_folder = o.batch_open_folder.value_or("");
            auto& item = std::get<retas::BatchOutputItem>(archive.set.lists[0].list->items.back().value);
            item.layer_name = item.layer_name.value_or("");
            item.path = item.path.value_or("");
            item.number_kind = item.number_kind.value_or(0);
            item.number = item.number.value_or(0);
            item.warn = 0;
            item.extension = item.extension.value_or("cel");
            item.cut_folder_name = item.cut_folder_name.value_or("");
            archive.set.open_folder = encoded(*archive.set.open_folder);
            for (auto& slot : archive.set.lists)
                if (slot.list) {
                    auto& list = *slot.list;
                    list.name = encoded(list.name);
                    for (auto& entry : list.items) {
                        if (auto* input = std::get_if<retas::BatchInputItem>(&entry.value)) {
                            for (auto& text : input->files)
                                text = encoded(text);
                            for (auto& text : input->folders)
                                text = encoded(text);
                        }
                        if (auto* output = std::get_if<retas::BatchOutputItem>(&entry.value))
                            for (auto* field :
                                 {&output->layer_name, &output->path, &output->extension, &output->cut_folder_name})
                                *field = encoded_optional(*field);
                    }
                }
            retas::save_native_batch_set_preferences(output, archive.set, {}, encoding);
        } else
            retas::save_batch_set_directory(output, archive);
        std::cout << "{\"operation\":\"" << operation
                  << "\",\"lists\":1,\"items\":" << archive.set.lists[0].list->items.size()
                  << ",\"input_files\":" << o.batch_inputs.size() << ",\"input_folders\":" << o.batch_folders.size()
                  << "}\n";
        return;
    }
    if (operation == "batch-set-copy" || operation == "batch-set-copy-native") {
        if (native)
            allowed(
                o, {"--batch-open-folder", "--batch-output", "--batch-prefix", "--batch-number", "--batch-number-kind"},
                native ? "--pref-code-page" : "");
        else
            allowed(o, {}, native ? "--pref-code-page" : "");
        if (output == std::filesystem::path("-"))
            throw std::invalid_argument("BatchSet copy requires an output directory");
        if (native) {
            retas::NativeBatchSetDefaults defaults;
            defaults.open_folder = encoded_optional(o.batch_open_folder);
            defaults.output_path = encoded_optional(o.batch_output);
            defaults.layer_name = encoded_optional(o.batch_prefix);
            defaults.number = o.batch_number;
            defaults.number_kind = o.batch_number_kind;
            const auto set = retas::load_native_batch_set_preferences(input, defaults, {}, encoding);
            retas::save_native_batch_set_preferences(output, set, {}, encoding);
            std::cout << "{\"operation\":\"" << operation << "\",\"lists\":" << set.lists.size() << "}\n";
        } else {
            const auto archive = retas::load_batch_set_directory(input);
            retas::save_batch_set_directory(output, archive);
            std::cout << "{\"operation\":\"batch-set-copy\",\"lists\":" << archive.set.lists.size()
                      << ",\"files\":" << archive.files.size() << "}\n";
        }
        return;
    }
    if (native)
        allowed(o,
                {"--batch-list", "--color-margin", "--close-gap-px", "--close-gap-mm", "--include-fill", "--shift",
                 "--batch-documents", "--cf6-image-extension", "--batch-open-folder", "--batch-prefix",
                 "--batch-number", "--batch-number-kind"},
                native ? "--pref-code-page" : "");
    else
        allowed(o,
                {"--batch-list", "--color-margin", "--close-gap-px", "--close-gap-mm", "--include-fill", "--shift",
                 "--cf6-image-extension"},
                native ? "--pref-code-page" : "");
    if (output != std::filesystem::path("-"))
        throw std::invalid_argument("BatchSet execution requires output '-'; its Output item chooses destinations");
    retas::BatchSet set;
    std::vector<retas::NativeBatchOutputCatalog> catalogs;
    if (native) {
        retas::NativeBatchSetEnvironment environment;
        if (o.batch_documents)
            environment.documents_directory = *o.batch_documents;
        environment.catalog.image_extensions = o.cel_folder_extensions;
        retas::NativeBatchSetDefaults defaults;
        defaults.open_folder = encoded_optional(o.batch_open_folder);
        defaults.layer_name = encoded_optional(o.batch_prefix);
        defaults.number = o.batch_number;
        defaults.number_kind = o.batch_number_kind;
        auto resolved = retas::load_native_batch_set_environment(input, environment, defaults, {}, encoding);
        set = std::move(resolved.set);
        catalogs = std::move(resolved.outputs);
    } else
        set = retas::load_batch_set_directory(input).set;
    retas::BatchSetRuntime runtime;
    if (native)
        runtime.text_encoding = encoding;
    runtime.fill.bucket = o.consecutive_bucket;
    runtime.catalog_options.image_extensions = o.cel_folder_extensions;
    const auto list_index = o.batch_list.value_or(0);
    if (native && list_index < set.lists.size() && set.lists[list_index].list) {
        const auto& items = set.lists[list_index].list->items;
        std::optional<std::size_t> last;
        for (std::size_t i = 0; i < items.size(); ++i)
            if (items[i].present)
                last = i;
        if (last)
            for (auto& state : catalogs)
                if (state.list == list_index && state.item == *last) {
                    runtime.output_catalog = std::move(state.catalog);
                    break;
                }
    }
    runtime.fill.shift_provider = [shift = o.consecutive_shift](std::size_t, std::size_t) { return shift; };
    const auto result = retas::execute_batch_set_files(set, o.batch_list.value_or(0), runtime);
    std::size_t saved{}, items{}, pixels{};
    for (const auto& file : result.files) {
        saved += file.saved;
        items += file.executed_items;
        pixels += file.changed_pixels;
    }
    std::cout << "{\"operation\":\"" << operation << "\",\"completed\":" << (result.completed ? "true" : "false")
              << ",\"cancelled\":" << (result.cancelled ? "true" : "false")
              << ",\"stale\":" << (result.stale ? "true" : "false") << ",\"saved_files\":" << saved
              << ",\"executed_items\":" << items << ",\"changed_pixels\":" << pixels << "}\n";
    if (!result.handled || !result.completed || result.cancelled || result.stale || !result.error.empty())
        throw std::runtime_error(result.error.empty() ? "BatchSet execution failed" : result.error);
#else
    throw std::runtime_error("BatchSet is unavailable on this platform (GAP-P01)");
#endif
}
void preference_options(const std::string& operation, const Options& o, bool native = false) {
    const auto check = [&](std::initializer_list<std::string_view> flags) {
        allowed(o, flags, native ? "--pref-code-page" : "");
    };
    if (operation == "shape-prefs")
        check({"--shape-type", "--polygon-points", "--pen-px", "--pen-mm", "--color64", "--fill-color64",
               "--create-line", "--create-fill", "--magnet-on", "--magnet-power", "--angle-lock", "--hv-rate-lock",
               "--rate-width", "--rate-height", "--start-center", "--use-rotate"});
    else if (operation == "line-prefs")
        check({"--pen-px", "--pen-mm", "--in-on", "--in-length-px", "--in-length-mm", "--out-on", "--out-length-px",
               "--out-length-mm", "--magnet-on", "--magnet-power", "--angle-lock", "--pattern-rect"});
    else if (operation == "line-smooth-prefs")
        check({"--pen-type", "--pen-px", "--pen-mm", "--pressure-on", "--sync-view-scale", "--smooth-level",
               "--smooth-corner", "--smooth-whole"});
    else if (operation == "gradation-prefs")
        check({"--gradient-type", "--add", "--dither", "--angle-lock", "--stop64", "--empty-stops"});
    else if (operation == "consecutive-fill-prefs") {
        if (native)
            check({"--fill-row", "--fill-family", "--pref-subkey"});
        else
            check({"--fill-row", "--fill-family"});
    } else if (operation == "stamp-prefs")
        check({"--pen-px", "--pen-mm", "--pressure-on", "--pressure-opacity", "--mask-mode", "--hardness", "--interval",
               "--pattern"});
    else
        check({"--curve", "--close-shape", "--pen-px", "--pen-mm", "--color64", "--fill-color64", "--create-line",
               "--create-fill", "--magnet-on", "--magnet-power", "--angle-lock"});
}
void native_preferences(const std::filesystem::path& input, const std::filesystem::path& output,
                        const std::string& operation, const Options& o) {
    const retas::NativePreferenceEncoding encoding{o.preference_code_page.value_or(20127)};
    const auto subkey_bytes = [&](std::string_view utf8) {
        auto b = retas::encode_native_preference_text(utf8, encoding);
        return std::string(b.begin(), b.end());
    };
    if (operation == "pff-close-native") {
        allowed(o, {"--pref-subkey", "--pref-code-page"});
        if (output != std::filesystem::path("-"))
            throw std::invalid_argument("Native preference close requires output '-'");
        auto host = retas::NativePreferenceHost::open(
            input, subkey_bytes(o.preference_subkey.value_or("Tool\\LineSmoothTool")), 2, encoding);
        host->close();
    } else {
        const auto base = operation.substr(0, operation.size() - 7);
        preference_options(base, o, true);
        if (output == std::filesystem::path("-"))
            throw std::invalid_argument("Native preference save requires an output root");
        if (base == "consecutive-fill-prefs" && !o.preference_subkey)
            throw std::invalid_argument(
                "Native consecutive-fill preferences require --pref-subkey BatchListN\\BatchItemN");
        const auto subkey = subkey_bytes(base == "consecutive-fill-prefs" ? *o.preference_subkey
                                         : base == "shape-prefs"          ? "Tool\\ShapeTool"
                                         : base == "polyline-prefs"       ? "Tool\\PolylineTool"
                                         : base == "line-prefs"           ? "Tool\\LineTool"
                                         : base == "line-smooth-prefs"    ? "Tool\\LineSmoothTool"
                                         : base == "gradation-prefs"      ? "Tool\\GradationTool"
                                                                          : "Tool\\StampTool");
        const auto save = [&](auto prepare, auto publish) {
            auto settings = [&] {
                if (input != std::filesystem::path("-")) {
                    auto reader = retas::NativePreferenceHost::open(input, subkey, 1, encoding);
                    if (reader) {
                        auto value = prepare(&*reader);
                        reader->close();
                        return value;
                    }
                }
                return prepare(static_cast<retas::NativePreferenceHost*>(nullptr));
            }();
            publish(settings);
        };
        const auto publish = [&](auto append) {
            return [&, append](const auto& settings) {
                auto writer = retas::NativePreferenceHost::open(output, subkey, 2, encoding);
                append(*writer, settings);
                writer->close();
            };
        };
        if (base == "shape-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return shape_preferences(h ? retas::load_shape_tool_preferences(*h) : retas::ShapeToolSettings{},
                                             o);
                },
                publish(retas::append_shape_tool_preferences));
        else if (base == "polyline-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return polyline_preferences(
                        h ? retas::load_polyline_tool_preferences(*h) : retas::PolylineToolSettings{}, o);
                },
                publish(retas::append_polyline_tool_preferences));
        else if (base == "line-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return line_preferences(h ? retas::load_line_tool_preferences(*h) : retas::LineToolSettings{}, o);
                },
                publish(retas::append_line_tool_preferences));
        else if (base == "line-smooth-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return smooth_preferences(
                        h ? retas::load_line_smooth_tool_preferences(*h) : retas::LineSmoothToolSettings{}, o);
                },
                [&](const auto& settings) { retas::save_line_smooth_tool_preferences(output, settings, encoding); });
        else if (base == "gradation-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return gradation_preferences(
                        h ? retas::load_gradation_tool_preferences(*h) : retas::GradationToolSettings{}, o);
                },
                publish(retas::append_gradation_tool_preferences));
        else if (base == "consecutive-fill-prefs")
            save(
                [&](retas::NativePreferenceHost* h) {
                    return consecutive_fill_preferences(
                        h ? retas::load_consecutive_fill_preferences(*h) : retas::ConsecutiveFillItem{}, o);
                },
                publish(retas::append_consecutive_fill_preferences));
        else
            save(
                [&](retas::NativePreferenceHost* h) {
                    return stamp_preferences(h ? retas::load_stamp_tool_preferences(*h) : retas::StampToolSettings{},
                                             o);
                },
                publish(retas::append_stamp_tool_preferences));
    }
    std::cout << "{\"operation\":\"" << operation << "\",\"closed\":true}\n";
}
void preferences(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
                 const Options& o) {
    if (extension(output) != ".pff")
        throw std::invalid_argument("Preference output must use the .pff extension");
    preference_options(operation, o);
    const auto old = input == std::filesystem::path("-") ? retas::PrefArchive{} : read_preferences(input);
    const auto records =
        operation == "shape-prefs"         ? retas::store_shape_tool_preferences(shape_preferences(old, o), old)
        : operation == "line-prefs"        ? retas::store_line_tool_preferences(line_preferences(old, o), old)
        : operation == "line-smooth-prefs" ? retas::store_line_smooth_tool_preferences(smooth_preferences(old, o), old)
        : operation == "gradation-prefs"   ? retas::store_gradation_tool_preferences(gradation_preferences(old, o), old)
        : operation == "consecutive-fill-prefs"
            ? retas::store_consecutive_fill_preferences(consecutive_fill_preferences(old, o), old)
        : operation == "stamp-prefs" ? retas::store_stamp_tool_preferences(stamp_preferences(old, o), old)
                                     : retas::store_polyline_tool_preferences(polyline_preferences(old, o), old);
    retas::write_file_atomic(output, retas::encode_preference_archive(records));
    std::cout << "{\"operation\":\"" << operation << "\",\"records\":" << records.size() << "}\n";
}
void score_sound(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
                 const Options& o) {
    const bool info = operation == "score-sound-info";
    if (info) {
        allowed(o, {"--sound-tick600", "--sound-code-page", "--sound-fixed-rate"});
        if (output != std::filesystem::path("-"))
            throw std::invalid_argument("Sound info requires output '-'");
    } else {
        if (operation == "score-sound-bind") {
            allowed(o, {"--sound", "--sound-mode", "--sound-code-page"});
            if (!o.sound_source)
                throw std::invalid_argument("Sound binding requires --sound");
        } else
            allowed(o, {"--sound-delete-file", "--sound-code-page"});
        if (extension(output) != ".sxf")
            throw std::invalid_argument("Score output must use the .sxf extension");
        const auto parent = output.parent_path().empty() ? std::filesystem::current_path() : output.parent_path();
        if (!std::filesystem::is_directory(parent) ||
            (std::filesystem::exists(output) && !std::filesystem::is_regular_file(output)))
            throw std::invalid_argument(
                "Sound edit requires an existing output directory and a regular output file path");
    }
    auto document = retas::ScoreDocument::open(input, {o.sound_code_page.value_or(20127)});
    bool changed{};
    if (operation == "score-sound-bind")
        changed = document.bind_sound(*o.sound_source, o.sound_mode);
    else if (operation == "score-sound-clear")
        changed = o.sound_delete_file ? document.remove_sound(retas::ScoreSoundRemoveMode::DeleteBoundFile)
                                      : document.remove_sound();
    const bool modified = document.modified();
    std::optional<retas::ScoreSoundSample> sample;
    if (o.sound_tick && document.sound_binding())
        sample = retas::sample_score_sound(*document.sound_binding(), *o.sound_tick, o.sound_fixed_rate);
    if (!info)
        try {
            document.save(output);
        } catch (...) {
            // A failed Score publication discards this ephemeral CLI document.
            // Clean only its newly owned copy; original/opened audio is unowned.
            if (operation == "score-sound-bind" && changed && document.sound_binding() &&
                document.sound_binding()->owned_copy)
                document.remove_sound();
            throw;
        }
    const auto& binding = document.sound_binding();
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"operation\":";
    json_string(std::cout, operation);
    std::cout << ",\"changed\":" << (changed ? "true" : "false") << ",\"bound\":" << (binding ? "true" : "false")
              << ",\"modified_before_save\":" << (modified ? "true" : "false")
              << ",\"history_added\":0,\"audio_file\":";
    if (binding) {
        const auto path = binding->path.u8string();
        json_string(std::cout, {reinterpret_cast<const char*>(path.data()), path.size()});
    } else
        std::cout << "null";
    if (binding) {
        const auto& m = binding->metadata;
        std::cout << ",\"format\":\"" << (m.format == retas::ScoreSoundFormat::Wave ? "wav" : "aiff")
                  << "\",\"channels\":" << m.channels << ",\"bits_per_sample\":" << m.bits_per_sample
                  << ",\"sample_rate\":" << m.sample_rate << ",\"duration_seconds\":" << m.duration_seconds
                  << ",\"sample_frames\":" << m.sample_frames << ",\"data_offset\":" << m.data_offset
                  << ",\"data_bytes\":" << m.data_bytes;
    } else
        std::cout
            << ",\"format\":null,\"channels\":null,\"bits_per_sample\":null,\"sample_rate\":null,\"duration_seconds\":null,\"sample_frames\":null,\"data_offset\":null,\"data_bytes\":null";
    std::cout << ",\"tick600\":";
    if (o.sound_tick)
        std::cout << *o.sound_tick;
    else
        std::cout << "null";
    std::cout << ",\"sample\":";
    if (sample)
        std::cout << "{\"left\":" << unsigned(sample->left) << ",\"right\":" << unsigned(sample->right) << '}';
    else
        std::cout << "null";
    std::cout << "}\n";
}
void score(const std::filesystem::path& input, const std::filesystem::path& output, const std::string& operation,
           const Options& o) {
    if (extension(output) != ".sxf")
        throw std::invalid_argument("Score output must use the .sxf extension");
    auto document = retas::ScoreDocument::open(input);
    if (operation == "score-new") {
        allowed(o, {"--frames", "--layers", "--add-bg"});
        if (o.add_background && *o.add_background != 0 && *o.add_background != 1)
            throw std::invalid_argument("Background option requires 0 or 1");
        auto general = document.data().general;
        if (o.frames)
            general.frame_count = *o.frames;
        if (o.layers)
            general.layer_count = *o.layers;
        document = retas::ScoreDocument::create(std::move(general), o.add_background.value_or(0) != 0);
    } else if (operation == "score-general") {
        allowed(o, {"--frames", "--layers", "--fps", "--scene-number", "--cut-number", "--frame-display",
                    "--guide-line", "--page"});
        auto general = document.data().general;
        if (o.frames)
            general.frame_count = *o.frames;
        if (o.layers)
            general.layer_count = *o.layers;
        const auto numeric_prefix = [](retas::ScoreNumber& raw, std::int32_t number) {
            const auto value = std::uint32_t(number);
            for (unsigned i = 0; i < 4; ++i)
                raw[i] = std::uint8_t(value >> (24 - 8 * i));
        };
        if (o.fps)
            general.fps = *o.fps;
        if (o.scene_number)
            numeric_prefix(general.scene, *o.scene_number);
        if (o.cut_number)
            numeric_prefix(general.cut, *o.cut_number);
        if (o.frame_display)
            general.frame_display = *o.frame_display;
        if (o.guide_line)
            general.guide_line = *o.guide_line;
        if (o.page)
            general.page = *o.page;
        document.set_general(std::move(general));
    } else if (operation == "score-exposure" || operation == "score-clear") {
        if (operation == "score-exposure")
            allowed(o, {"--layer", "--frame", "--count", "--label", "--bank"});
        else
            allowed(o, {"--layer", "--frame", "--count", "--bank"});
        const auto layer = required(o.layer), first = required(o.frame), count = required(o.count);
        if (operation == "score-exposure") {
            if (!o.supplied.contains("--label"))
                throw std::invalid_argument("Missing exposure label");
            const auto label = score_text(o.label);
            document.set_exposure(o.bank, layer, first, count, label);
        } else
            document.clear_exposure(o.bank, layer, first, count);
    } else if (operation == "score-name") {
        allowed(o, {"--layer", "--name"});
        if (!o.supplied.contains("--name"))
            throw std::invalid_argument("Missing layer name");
        document.rename_layer(required(o.layer), score_text(o.name));
    } else if (operation == "score-order") {
        allowed(o, {"--order"});
        if (!o.supplied.contains("--order"))
            throw std::invalid_argument("Missing layer permutation");
        document.order_layers(o.order);
    } else if (operation == "score-layer-insert") {
        allowed(o, {"--index", "--name"});
        if (!o.insertion_index || !o.supplied.contains("--name"))
            throw std::invalid_argument("Missing layer insertion index or name");
        document.insert_layer(*o.insertion_index, score_text(o.name));
    } else if (operation == "score-layer-delete") {
        allowed(o, {"--layer"});
        document.delete_layer(required(o.layer));
    } else if (operation == "score-frame-insert" || operation == "score-frame-delete") {
        allowed(o, {"--index", "--count", "--adjust-motion"});
        if (!o.insertion_index)
            throw std::invalid_argument("Missing frame insertion or deletion index");
        const auto count = required(o.count);
        if (operation == "score-frame-insert")
            document.insert_frames(*o.insertion_index, count, o.adjust_motion);
        else
            document.delete_frames(*o.insertion_index, count, o.adjust_motion);
    } else if (operation == "score-copy") {
        allowed(o, {});
        document.copy_cel_numbers();
    } else if (operation == "score-direction") {
        allowed(o, {"--text", "--mode"});
        if (!o.mode || !o.supplied.contains("--text"))
            throw std::invalid_argument("Missing direction text or mode");
        document.set_direction(score_text(o.direction), *o.mode);
    } else if (operation == "score-lane") {
        allowed(o, {"--lane", "--visible"});
        if (!o.lane || *o.lane < 0 || *o.lane > 6 || !o.visible || (*o.visible != 0 && *o.visible != 1))
            throw std::invalid_argument("Invalid Score lane visibility");
        document.set_lane_visible(retas::ScoreLane(*o.lane), *o.visible != 0);
    } else
        throw std::invalid_argument("Unknown Score operation");
    document.save(output);
    std::cout << "{\"operation\":\"" << operation << "\",\"frames\":" << document.data().general.frame_count
              << ",\"layers\":" << document.data().general.layer_count << "}\n";
}
std::optional<std::int32_t> page_transform_kind(std::string_view command) {
    if (command == "mirror-horizontal" || command == "MIRROR_H" || command == "CEL_MIRRER_HORZ")
        return 28;
    if (command == "mirror-vertical" || command == "MIRROR_V" || command == "CEL_MIRRER_VERT")
        return 29;
    if (command == "rotate-left" || command == "ROTATE_LEFT" || command == "CEL_ROTATE_LEFT")
        return 30;
    if (command == "rotate-right" || command == "ROTATE_RIGHT" || command == "CEL_ROTATE_RIGHT")
        return 31;
    return {};
}
template <class Char> int process(int argc, Char** argv) {
    if (argc == 2 && text(argv[1]) == "--help") {
        usage(std::cout);
        return 0;
    }
    if (argc < 4) {
        usage(std::cerr);
        return 2;
    }
    try {
        const auto operation = text(argv[3]);
        if (retas::cli_detail::color_operation(operation)) {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::color_process(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                    operation, arguments);
        }
        if (retas::cli_detail::batch_workflow_operation(operation)) {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::batch_workflow(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                     operation, arguments);
        }
        if (operation == "cut-export-swf" || operation == "cut-export-swf-package") {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::cut_swf_export(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                     arguments, operation == "cut-export-swf-package");
        }
        if (retas::cli_detail::score_workflow_operation(operation)) {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::score_workflow(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                     operation, arguments);
        }
        if (retas::cli_detail::score_audio_operation(operation)) {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::score_audio(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                  operation, arguments);
        }
        if (operation == "pressure-setting") {
            std::vector<std::string> arguments;
            for (int i = 4; i < argc; ++i)
                arguments.push_back(text(argv[i]));
            return retas::cli_detail::pressure_workflow(std::filesystem::path(argv[1]), std::filesystem::path(argv[2]),
                                                        arguments);
        }
        const auto o = options(argc, argv);
        const auto input = std::filesystem::path(argv[1]), output = std::filesystem::path(argv[2]);
        if (operation == "mn6-copy" || operation == "mn6-info" || operation == "mn6-create" ||
            operation == "mn6-model-paths" || operation == "mn6-model-repath") {
            mn6(input, output, operation, o);
            return 0;
        }
        if (operation == "cut-root-create") {
            cut_root(input, output, o);
            return 0;
        }
        if (operation == "score-cut-create") {
            cut_root(input, output, o, true);
            return 0;
        }
        if (operation == "cut-root-load" || operation == "cut-root-save" || operation == "cut-root-admit" ||
            operation == "cut-root-children" || operation == "cut-root-cache") {
            cut_root_load(input, output, operation, o);
            return 0;
        }
        if (operation == "model-thumbnail" || operation == "model-thumbnail-info" ||
            operation == "model-thumbnail-store") {
            model_thumbnail(input, output, operation, o);
            return 0;
        }
        if (operation == "mng-catalog") {
            allowed(o, {"--cf6-image-extension", "--pref-code-page"});
            if (output != "-")
                throw std::invalid_argument("MNG catalog requires output '-'");
            retas::MngCatalogOptions opts;
            opts.image_extensions = o.cel_folder_extensions;
            opts.text_encoding = {o.preference_code_page.value_or(20127)};
            const auto result = retas::scan_mng_output_catalog(input, opts);
            std::cout << "{\"operation\":\"mng-catalog\",\"management_found\":"
                      << (result.management_found ? "true" : "false") << ",\"folders\":[";
            bool first = true;
            for (const auto& path : result.folders) {
                if (!first)
                    std::cout << ',';
                first = false;
                const auto value = path.generic_u8string();
                json_string(std::cout, std::string(reinterpret_cast<const char*>(value.data()), value.size()));
            }
            std::cout << "],\"rejected_folders\":" << result.rejected_folders.size() << "}\n";
            return 0;
        }
        if (operation == "cf6-write" || operation == "cf6-copy" || operation == "cf6-info" ||
            operation == "cf6-refresh") {
            cel_folder(input, output, operation, o);
            return 0;
        }
        if (operation == "mng-write" || operation == "mng-copy" || operation == "mng-string" ||
            operation == "mng-integer") {
            management(input, output, operation, o);
            return 0;
        }
        if (native_preference_operation(operation) || operation == "pff-close-native") {
            native_preferences(input, output, operation, o);
            return 0;
        }
        if (operation == "batch-set-prefs" || operation == "batch-set-copy" || operation == "batch-set-run" ||
            operation == "batch-set-prefs-native" || operation == "batch-set-copy-native" ||
            operation == "batch-set-run-native" || operation == "batch-set-resolve-native") {
            batch_set(input, output, operation, o);
            return 0;
        }
        if (operation == "shape-prefs" || operation == "polyline-prefs" || operation == "line-prefs" ||
            operation == "line-smooth-prefs" || operation == "gradation-prefs" ||
            operation == "consecutive-fill-prefs" || operation == "stamp-prefs") {
            preferences(input, output, operation, o);
            return 0;
        }
        if (operation == "score-tsf") {
            allowed(o, {});
            if (extension(output) != ".tsf")
                throw std::invalid_argument("TSF output must use the .tsf extension");
            const auto value = retas::make_tsf_score_scaffold(retas::decode_score(retas::read_file(input)));
            retas::write_file_atomic(output, retas::encode_tsf(value));
            std::cout << "{\"operation\":\"score-tsf\",\"frames\":" << value.main.source_count
                      << ",\"pages\":" << value.main.page_count << ",\"items\":" << value.main.item_count
                      << ",\"extras\":" << value.main.extra_count << "}\n";
            return 0;
        }
        if (operation == "eps-export") {
            allowed(o, {});
            if (extension(output) != ".eps")
                throw std::invalid_argument("EPS output must use the .eps extension");
            if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
                throw std::invalid_argument("EPS export requires a distinct output file");
            const auto data = retas::decode_cel(retas::read_file(input));
            const auto bytes = retas::encode_eps(data);
            if (!bytes.empty())
                retas::write_file_atomic(output, bytes);
            std::cout << "{\"operation\":\"eps-export\",\"generated\":" << (bytes.empty() ? "false" : "true")
                      << ",\"bytes\":" << bytes.size() << "}\n";
            return 0;
        }
        if (operation == "swf-export") {
            allowed(o, {});
            if (extension(output) != ".swf")
                throw std::invalid_argument("SWF output must use the .swf extension");
            if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
                throw std::invalid_argument("SWF export requires a distinct output file");
            const auto data = retas::decode_cel(retas::read_file(input));
            const auto bytes = retas::encode_swf(data);
            if (!bytes.empty())
                retas::write_file_atomic(output, bytes);
            std::cout << "{\"operation\":\"swf-export\",\"generated\":" << (bytes.empty() ? "false" : "true")
                      << ",\"bytes\":" << bytes.size() << "}\n";
            return 0;
        }
        if (operation == "score-csv") {
            allowed(o, {});
            if (extension(output) != ".csv")
                throw std::invalid_argument("Score CSV output must use the .csv extension");
            if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
                throw std::invalid_argument("Score CSV export requires a distinct output file");
            const auto document = retas::ScoreDocument::open(input);
            const auto csv = retas::encode_score_csv(document.data());
            retas::write_file_atomic(output, csv);
            std::cout << "{\"operation\":\"score-csv\",\"frames\":" << document.data().general.frame_count
                      << ",\"layers\":" << document.data().general.layer_count << ",\"bytes\":" << csv.size() << "}\n";
            return 0;
        }
        if (operation == "score-sound-bind" || operation == "score-sound-clear" || operation == "score-sound-info") {
            score_sound(input, output, operation, o);
            return 0;
        }
        if (operation.starts_with("score-")) {
            score(input, output, operation, o);
            return 0;
        }
        if (page_transform_kind(operation) || operation == "gray-view" || operation == "CEL_GRAYVIEW")
            allowed(o, {});
        else if (operation == "render")
            allowed(o, {"--depth", "--png16", "--png-filter", "--text-font-backend"});
        else if (operation == "layer-convert")
            allowed(o, {"--convert-family", "--keep-source", "--depth", "--layer", "--text-font-backend"});
        else if (operation == "selection-to-layer")
            allowed(o, {"--selection", "--selection-all"});
        else if (operation == "raster-export")
            allowed(o, {"--export-size", "--export-width", "--export-height", "--export-dpi", "--export-whole",
                        "--export-include", "--export-trace-type", "--export-trace-value",
                        "--export-change-main-line-color", "--export-main-line-color64", "--text-font-backend"});
        else if (operation == "airbrush-effect")
            allowed(o, {"--px", "--mm", "--layer", "--plane"});
        else if (operation == "airbrush-samples")
            allowed(o, {"--px", "--mm", "--layer", "--plane", "--point"});
        else if (operation == "joint-line")
            allowed(o, {"--minimum-width-on", "--stylos-platform", "--gather-vector-edge", "--joint-rect", "--px",
                        "--mm", "--smooth-vector-width", "--smooth-dist-px", "--smooth-dist-mm", "--smooth-line",
                        "--layer", "--plane", "--joint-menu", "--joint-alternate-mode", "--joint-reference-origin",
                        "--selection", "--selection-all"});
        else if (operation == "line-push")
            allowed(o, {"--point-raw", "--push-power", "--push-mode", "--px", "--mm", "--minimum-width-on",
                        "--stylos-platform", "--layer", "--plane"});
        else if (operation == "line-smooth")
            allowed(o, {"--minimum-width-on", "--stylos-platform", "--prefs", "--smooth-level", "--smooth-corner",
                        "--smooth-whole", "--smooth-marked-only", "--smooth-rect", "--layer", "--plane"});
        else if (operation == "line-smooth-command")
            allowed(o, {"--prefs", "--smooth-level", "--smooth-corner", "--smooth-whole", "--smooth-app-flags",
                        "--smooth-target-enabled", "--selection", "--selection-all", "--layer", "--plane"});
        else if (operation == "node-flags")
            allowed(o, {"--node-flags-set", "--node-flags-app-flags", "--selection", "--selection-all", "--layer",
                        "--plane"});
        else if (operation == "line-color")
            allowed(o, {"--color64", "--whole-vector", "--color-rect", "--layer", "--plane"});
        else if (operation == "vector-fill" || operation == "vector-change-gray")
            allowed(o, {"--color64", "--vector-app-flags", "--vector-target-enabled", "--selection", "--selection-all",
                        "--layer", "--plane"});
        else if (operation == "clear")
            allowed(o, {"--vector-app-flags", "--selection", "--selection-all", "--layer", "--plane"});
        else if (operation == "vector-clear")
            allowed(o, {"--vector-app-flags", "--vector-target-enabled", "--selection", "--selection-all", "--layer",
                        "--plane"});
        else if (operation == "stylos-pen")
            allowed(o, {"--minimum-width-on",
                        "--stylos-platform",
                        "--pen-sample",
                        "--pen-shift-sample",
                        "--magnet-on",
                        "--magnet-power",
                        "--sharpen-corner",
                        "--direct-draw",
                        "--in-on",
                        "--out-on",
                        "--in-length-px",
                        "--out-length-px",
                        "--in-length-mm",
                        "--out-length-mm",
                        "--color64",
                        "--pen-px",
                        "--pen-mm",
                        "--units",
                        "--pressure-on",
                        "--sampling",
                        "--sampling-level",
                        "--selection",
                        "--selection-all",
                        "--layer",
                        "--plane"});
        else if (operation == "vector-brush-stroke")
            allowed(o, {"--brush-sample", "--color64", "--pattern", "--interval", "--pen-px", "--pen-mm", "--units",
                        "--pressure-on", "--sampling", "--sampling-level", "--mask-mode", "--selection",
                        "--selection-all", "--layer", "--plane"});
        else if (operation == "vector-erase-point" || operation == "vector-erase-whole" ||
                 operation == "vector-erase-trim")
            allowed(o, {"--erase-rect", "--layer", "--plane"});
        else if (operation == "vector-erase-stroke" || operation == "stylos-erase")
            allowed(o, {"--stylos-platform", "--erase-sample", "--erase-mode", "--pattern", "--pen-px", "--pen-mm",
                        "--units", "--pressure-on", "--minimum-width-on", "--selection", "--selection-all", "--layer",
                        "--plane"});
        else if (operation == "line-width")
            allowed(o, {"--minimum-width-on", "--stylos-platform", "--width-type", "--px", "--mm", "--width-factor",
                        "--width-whole", "--width-rect", "--width-menu-flags", "--width-vector-indication",
                        "--selection", "--selection-all", "--layer", "--plane"});
        else if (operation == "shape-ellipse" || operation == "shape-rectangle")
            allowed(o, {"--center-raw", "--radii-raw", "--angle", "--pen-px", "--pen-mm", "--color64", "--create-line",
                        "--create-fill", "--fill-color64", "--layer", "--plane", "--prefs", "--units", "--selection",
                        "--selection-all"});
        else if (operation == "shape-polygon")
            allowed(o, {"--center-raw", "--radii-raw", "--angle", "--polygon-points", "--pen-px", "--pen-mm",
                        "--color64", "--create-line", "--create-fill", "--fill-color64", "--layer", "--plane",
                        "--prefs", "--units", "--selection", "--selection-all"});
        else if (operation == "shape")
            allowed(o, {"--center-raw", "--radii-raw", "--angle", "--shape-type", "--polygon-points", "--pen-px",
                        "--pen-mm", "--color64", "--create-line", "--create-fill", "--fill-color64", "--layer",
                        "--plane", "--prefs", "--units", "--selection", "--selection-all"});
        else if (operation == "polyline")
            allowed(o, {"--stylos-platform", "--point-raw", "--close-shape", "--curve", "--pen-px", "--pen-mm",
                        "--minimum-width-on", "--color64", "--create-line", "--create-fill", "--fill-color64",
                        "--layer", "--plane", "--prefs", "--units", "--selection", "--selection-all"});
        else if (operation == "line")
            allowed(o, {"--minimum-width-on",
                        "--stylos-platform",
                        "--start-raw",
                        "--end-raw",
                        "--pen-px",
                        "--pen-mm",
                        "--color64",
                        "--in-on",
                        "--in-length-px",
                        "--in-length-mm",
                        "--out-on",
                        "--out-length-px",
                        "--out-length-mm",
                        "--magnet-on",
                        "--magnet-power",
                        "--angle-lock",
                        "--pattern-rect",
                        "--layer",
                        "--plane",
                        "--prefs",
                        "--units",
                        "--selection",
                        "--selection-all"});
        else if (operation == "curve")
            allowed(o, {"--minimum-width-on",
                        "--stylos-platform",
                        "--start-raw",
                        "--end-raw",
                        "--control-raw",
                        "--pen-px",
                        "--pen-mm",
                        "--color64",
                        "--in-on",
                        "--in-length-px",
                        "--in-length-mm",
                        "--out-on",
                        "--out-length-px",
                        "--out-length-mm",
                        "--magnet-on",
                        "--magnet-power",
                        "--angle-lock",
                        "--pattern-rect",
                        "--layer",
                        "--plane",
                        "--prefs",
                        "--units",
                        "--selection",
                        "--selection-all"});
        else if (operation == "gradation")
            allowed(o, {"--start-raw", "--end-raw", "--minor-ratio", "--gradient-type", "--add", "--dither",
                        "--angle-lock", "--stop64", "--prefs", "--selection", "--selection-all", "--vector-app-flags",
                        "--shape-mark-all", "--layer", "--plane"});
        else if (operation == "consecutive-fill")
            allowed(o, {"--fill-row", "--fill-family", "--color-margin", "--close-gap-px", "--close-gap-mm",
                        "--include-fill", "--whole-vector", "--include-color64", "--shift", "--prefs",
                        "--vector-light-line"});
        else if (operation == "stamp")
            allowed(o, {"--source",       "--source-point", "--source-layer", "--source-plane",     "--stamp-point",
                        "--stamp-sample", "--layer",        "--plane",        "--pen-px",           "--pen-mm",
                        "--units",        "--prefs",        "--pressure-on",  "--pressure-opacity", "--mask-mode",
                        "--hardness",     "--interval",     "--pattern",      "--selection",        "--selection-all"});
        else if (const auto command = retas::floating_transform_command(operation)) {
            if (*command == retas::FloatingTransformCommand::ReverseHorizontal ||
                *command == retas::FloatingTransformCommand::ReverseVertical)
                allowed(o, {"--selection", "--selection-all", "--layer", "--plane"});
            else
                allowed(o, {"--selection", "--selection-all", "--transform-scale", "--transform-rotate",
                            "--transform-reverse", "--layer", "--plane"});
        } else if (operation == "transform")
            allowed(o, {"--selection", "--selection-all", "--transform-scale", "--transform-rotate",
                        "--transform-reverse", "--layer", "--plane"});
        else if (operation == "frame-move")
            allowed(o, {"--frame-position", "--frame-scale", "--frame-angle", "--frame-preset", "--frame-drag",
                        "--frame-shift", "--frame-cancel", "--layer", "--plane"});
        else if (operation == "vanishing-point-move")
            allowed(o, {"--vp-press", "--vp-move", "--vp-release", "--vp-click", "--vp-settings", "--vp-set",
                        "--vp-cancel", "--layer", "--plane"});
        else if (operation == "image-size")
            allowed(o,
                    {"--image-width", "--image-height", "--image-placement", "--image-custom", "--geometry-confirm"});
        else if (operation == "image-resolution")
            allowed(o, {"--image-width", "--image-height", "--resolution-pixels", "--resolution-dpi", "--resample",
                        "--geometry-confirm"});
        else if (operation == "trim")
            allowed(o, {"--trim-rect", "--trim-origin", "--trim-state", "--geometry-confirm"});
        else if (operation == "fit-camera-frame" || operation == "CEL_FITCAMERAFRAME")
            allowed(o, {"--geometry-confirm"});
        else if (operation == "paper-setting" || operation == "CEL_PAPERSETTING")
            allowed(o, {"--paper-ratio", "--paper-anchor", "--paper-scale", "--paper-frame-position", "--paper-backup",
                        "--geometry-confirm"});
        else if (operation == "move-plane" || operation == "EDIT_MOVEPLANE")
            allowed(o, {"--selection", "--selection-all", "--layer", "--plane"});
        else
            throw std::invalid_argument("Unknown operation");
        const auto output_extension = extension(output);
        if (operation == "render") {
            if (output_extension != ".png")
                throw std::invalid_argument("Render output must use the .png extension");
        } else if (output_extension != ".cel" && output_extension != ".dga")
            throw std::invalid_argument("Image edit output must use the .cel or .dga extension");
        auto data = retas::decode_cel(retas::read_file(input));
        if (operation != "render")
            data.dga = output_extension == ".dga";
        if (operation == "move-plane" || operation == "EDIT_MOVEPLANE") {
            if (o.layer || o.plane)
                target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            const bool enabled = retas::can_move_plane(document.data, document.region_selection);
            const auto result = document.move_plane();
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation << "\",\"query_enabled\":" << (enabled ? "true" : "false")
                      << ",\"handled\":true,\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"raster_items\":" << result.raster_items
                      << ",\"history_recorded\":" << (document.can_undo() ? "true" : "false") << "}\n";
            return 0;
        }
        if (operation == "gray-view" || operation == "CEL_GRAYVIEW") {
            retas::Document document(std::move(data));
            const auto query = retas::query_gray_view(document.data);
            const bool changed = document.execute_gray_view(query.token);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation << "\",\"query_state\":" << query.state
                      << ",\"token\":" << query.token << ",\"changed\":" << (changed ? "true" : "false")
                      << ",\"modified\":" << (document.modified() ? "true" : "false")
                      << ",\"history_recorded\":" << (document.can_undo() ? "true" : "false") << "}\n";
            return 0;
        }
        if (const auto kind = page_transform_kind(operation)) {
            retas::Document document(std::move(data));
            document.transform_page(*kind);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation << "\",\"width\":" << document.data.base.width()
                      << ",\"height\":" << document.data.base.height()
                      << ",\"history_recorded\":" << (document.can_undo() ? "true" : "false") << "}\n";
            return 0;
        }
        if (operation == "raster-export") {
            if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output))
                throw std::invalid_argument("Raster export requires a distinct output file");
            auto export_options = o.raster_export;
            if (o.text_font_backend)
                export_options.text_fonts = retas::RasterExportTextFonts::Platform;
            auto prepared = retas::prepare_raster_export(data, export_options);
            prepared.dga = output_extension == ".dga";
            retas::write_file_atomic(output, retas::encode_cel(prepared));
            std::cout << "{\"operation\":\"raster-export\",\"width\":" << prepared.base.width()
                      << ",\"height\":" << prepared.base.height()
                      << ",\"depth\":32,\"layers\":" << prepared.layers.size() << "}\n";
            return 0;
        }
        if (operation == "selection-to-layer") {
            if (!o.transform_selection && !o.transform_selection_all)
                throw std::invalid_argument("Selection export requires --selection or --selection-all");
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            const bool performed = document.selection_to_layer("Selection to Layer");
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"selection-to-layer\",\"performed\":" << (performed ? "true" : "false")
                      << ",\"history_recorded\":" << (document.can_undo() ? "true" : "false")
                      << ",\"layers\":" << document.data.layers.size() << ",\"index\":" << document.data.current_layer
                      << "}\n";
            return 0;
        }
        if (operation == "layer-convert") {
            if (!o.supplied.contains("--convert-family"))
                throw std::invalid_argument("Layer conversion requires --convert-family");
            if (o.depth != 32 && o.depth != 64)
                throw std::invalid_argument("Layer conversion depth must be32 or64");
            if (o.layer) {
                if (*o.layer >= data.layers.size())
                    throw std::invalid_argument("Layer index is out of range");
                data.current_layer = int(*o.layer);
                for (std::size_t i = 0; i < data.layers.size(); ++i)
                    data.layers[i].common.flags[2] = i == *o.layer;
            }
            auto settings = o.layer_conversion;
            settings.depth = o.depth;
            if (o.text_font_backend)
                settings.text_fonts = retas::ElementConvertTextFonts::Platform;
            retas::Document document(std::move(data));
            const bool changed =
                document.edit_layer_plane(retas::LayerPlaneOperation::ConvertLayer, settings, "Convert Layer");
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"layer-convert\",\"performed\":" << (changed ? "true" : "false")
                      << ",\"layers\":" << document.data.layers.size() << "}\n";
            return 0;
        }
        if (operation == "stamp") {
            stamp(input, output, std::move(data), o);
            return 0;
        }
        if (const auto command = retas::floating_transform_command(operation)) {
            transform_public(output, std::move(data), o, operation, *command);
            return 0;
        }
        if (operation == "transform") {
            transform(output, std::move(data), o);
            return 0;
        }
        if (operation == "frame-move") {
            frame_move(output, std::move(data), o);
            return 0;
        }
        if (operation == "vanishing-point-move") {
            vanishing_point_move(output, std::move(data), o);
            return 0;
        }
        if (operation == "image-size" || operation == "image-resolution" || operation == "trim" ||
            operation == "fit-camera-frame" || operation == "CEL_FITCAMERAFRAME") {
            document_geometry(output, std::move(data), operation, o);
            return 0;
        }
        if (operation == "paper-setting" || operation == "CEL_PAPERSETTING") {
            paper_setting(input, output, std::move(data), operation, o);
            return 0;
        }
        if (operation == "render") {
            if (o.depth != 32 && o.depth != 64)
                throw std::invalid_argument("Render depth must be 32 or 64");
            std::optional<retas::TextFontBackend> font_backend;
            if (o.text_font_backend) {
                font_backend.emplace();
                font_backend->prepare_image(data);
            }
            const auto image = retas::render_retas_image_base(data, o.png16 ? 64 : o.depth);
            retas::write_file_atomic(output, retas::encode_png(image, {o.png_filter, o.png16}));
            std::cout << "{\"operation\":\"render\",\"width\":" << image.width << ",\"height\":" << image.height
                      << ",\"depth\":" << image.depth << "}\n";
            return 0;
        }
        if (operation == "vector-fill" || operation == "vector-change-gray") {
            if (!o.supplied.contains("--color64"))
                throw std::invalid_argument("Vector Fill/Gray requires an explicit Color64");
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::VectorFillMenuRequest request;
            request.operation = operation == "vector-fill" ? retas::VectorFillMenuOperation::Fill
                                                           : retas::VectorFillMenuOperation::ChangeGray;
            request.color = o.shape.pen_color;
            request.app_flags = o.gradation_vector_options.app_flags;
            request.owner_enabled = o.vector_menu_enabled;
            const auto result = retas::execute_vector_fill_menu(document, request);
            if (!result.handled || !result.accepted || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Vector Fill/Gray operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation
                      << "\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false") << "}\n";
            return 0;
        }
        if (operation == "clear") {
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::ClearMenuOptions options;
            if (o.supplied.contains("--vector-app-flags"))
                options.application_flags = o.gradation_vector_options.app_flags;
            const auto result = retas::execute_clear_menu(document, options);
            if (!result.handled || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Clear operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"clear\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"raster_items\":" << result.raster_items << ",\"vector_items\":" << result.vector_items
                      << ",\"erased_faces\":" << result.erased_faces << ",\"erased_lines\":" << result.erased_lines
                      << "}\n";
            return 0;
        }
        if (operation == "vector-clear") {
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::VectorClearMenuOptions options;
            if (o.supplied.contains("--vector-app-flags"))
                options.application_flags = o.gradation_vector_options.app_flags;
            options.runtime_enabled = o.vector_menu_enabled;
            const auto result = retas::execute_vector_clear_menu(document, options);
            if (!result.handled || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Vector Clear operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"vector-clear\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_required\":" << (result.history_required ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"erased_faces\":" << result.erased_faces << ",\"erased_lines\":" << result.erased_lines
                      << "}\n";
            return 0;
        }
        if (operation == "consecutive-fill") {
            const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
            const auto item = consecutive_fill_preferences(records, o);
            retas::ConsecutiveFillRuntime runtime;
            runtime.bucket = o.consecutive_bucket;
            runtime.shift_provider = [shift = o.consecutive_shift](std::size_t, std::size_t) { return shift; };
            std::vector<retas::DocumentData> references;
            references.reserve(o.vector_light_line_sources.size());
            std::uint64_t reference_bytes{};
            for (const auto& path : o.vector_light_line_sources) {
                const auto size = std::filesystem::file_size(path);
                if (size > retas::capacity::counter - reference_bytes)
                    throw std::length_error("Vector LightLine reference files size overflow");
                reference_bytes += size;
                auto source = retas::decode_cel(retas::read_file(path));
                if (source.current_layer < 0 || source.current_layer >= int(source.layers.size()))
                    throw std::invalid_argument("Vector LightLine source needs a current layer");
                references.push_back(std::move(source));
            }
            retas::Document document(std::move(data));
            if (!references.empty())
                runtime.references_provider = [&](std::size_t layer) {
                    const auto& target = document.data.layers.at(layer);
                    retas::ConsecutiveFillReferences prepared;
                    prepared.vector_light_lines.reserve(references.size());
                    const auto coordinate = [](std::int64_t value) {
                        if (value < std::numeric_limits<std::int32_t>::min() ||
                            value > std::numeric_limits<std::int32_t>::max())
                            throw std::invalid_argument("Vector LightLine origin translation exceeds signed32");
                        return std::int32_t(value);
                    };
                    for (const auto& source : references) {
                        const auto& owner = source.layers.at(std::size_t(source.current_layer));
                        const std::array<std::int32_t, 2> translation{
                            coordinate((std::int64_t(owner.common.x) - target.common.x) * 16),
                            coordinate((std::int64_t(owner.common.y) - target.common.y) * 16)};
                        prepared.vector_light_lines.push_back({&owner, translation, true});
                    }
                    return prepared;
                };
            const auto result = retas::execute_consecutive_fill(document, item, runtime);
            if (!result.handled || !result.completed || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Consecutive fill operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"consecutive-fill\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"targets\":" << result.targets << ",\"attempted_rows\":" << result.attempted_rows
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        if (operation == "joint-line") {
            target(data, o, true);
            retas::Document document(std::move(data));
            auto settings = o.joint;
            if (o.supplied.contains("--px"))
                settings.gap_px = o.effect.effect_size_px;
            if (o.supplied.contains("--mm"))
                settings.gap_mm = o.effect.effect_size_mm;
            const bool menu = o.joint_menu || o.supplied.contains("--joint-alternate-mode") ||
                              o.supplied.contains("--joint-reference-origin") || o.transform_selection ||
                              o.transform_selection_all;
            retas::JointLineResult result;
            if (o.supplied.contains("--stylos-platform") &&
                (menu || !retas::stylos_filter_detail::is_drawing(document.data)))
                throw std::invalid_argument("--stylos-platform requires an ordinary Stylos Join gesture");
            if (menu) {
                const int width = document.data.base.width(), height = document.data.base.height();
                if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent)
                    throw std::invalid_argument("Joint menu requires bounded selection page size");
                if (o.transform_selection_all)
                    document.set_region_selection(retas::full_selection(width, height));
                else if (o.transform_selection)
                    document.set_region_selection(
                        retas::rectangle_selection(*o.transform_selection, {}, {width, height}));
                auto packet = o.joint_menu_packet;
                packet.reference_bounds = o.joint_rect;
                result = retas::execute_joint_line_menu(document, settings, o.metric, packet);
            } else if (o.supplied.contains("--stylos-platform")) {
                const auto& owner = document.data.layers.at(std::size_t(document.data.current_layer)).common;
                const auto scope = o.joint_rect.value_or(retas::Rect{0, 0, owner.width, owner.height});
                result = retas::execute_stylos_joint_line(document, settings, o.metric, scope, nullptr, {},
                                                          o.input_platform);
            } else
                result = retas::execute_joint_line(document, settings, o.metric, o.joint_rect);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Joint line operation failed" : result.error);
            save_line_edit(output, document, o);
            std::cout << "{\"operation\":\"joint-line\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"connectors\":" << result.connectors << "}\n";
            return 0;
        }
        if (operation == "line-push") {
            if (o.polyline_points.empty())
                throw std::invalid_argument("Line Push requires a raw press point");
            select_target(data, o);
            retas::Document document(std::move(data));
            auto settings = o.push;
            if (o.supplied.contains("--px"))
                settings.area_px = o.effect.effect_size_px;
            if (o.supplied.contains("--mm"))
                settings.area_mm = o.effect.effect_size_mm;
            const auto point = [&](size_t i) {
                const auto p = o.polyline_points[i];
                return retas::VectorFaceVertex{p.x, p.y};
            };
            retas::StylosLinePushSession session(document, settings, o.metric, point(0), o.input_platform);
            for (size_t i = 1; i + 1 < o.polyline_points.size(); ++i)
                session.move(point(i));
            const auto result = session.finish(point(o.polyline_points.size() - 1));
            save_line_edit(output, document, o);
            std::cout << std::boolalpha << "{\"operation\":\"line-push\",\"hit\":" << result.hit
                      << ",\"performed\":" << result.performed << ",\"history_recorded\":" << result.history_recorded
                      << "}\n";
            return 0;
        }
        if (operation == "line-smooth") {
            const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
            const auto tool = smooth_preferences(records, o);
            target(data, o, true);
            retas::Document document(std::move(data));
            retas::VectorLineSmoothResult result;
            if (o.supplied.contains("--stylos-platform")) {
                if (o.smooth_marked_only || !retas::stylos_filter_detail::is_drawing(document.data))
                    throw std::invalid_argument("--stylos-platform requires an ordinary Stylos Smooth gesture");
                const auto& c = document.data.layers.at(std::size_t(document.data.current_layer)).common;
                result = retas::execute_stylos_line_smooth(document, tool,
                                                           o.smooth_rect.value_or(retas::Rect{0, 0, c.width, c.height}),
                                                           nullptr, {}, {}, o.input_platform);
            } else
                result = retas::execute_vector_line_smooth(
                    document, retas::project_line_smooth_settings(tool, o.smooth_marked_only), o.smooth_rect);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Line smoothing operation failed" : result.error);
            save_line_edit(output, document, o);
            std::cout << "{\"operation\":\"line-smooth\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"processed_lines\":" << result.processed_lines << "}\n";
            return 0;
        }
        if (operation == "line-smooth-command") {
            const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
            const auto settings = smooth_preferences(records, o);
            target(data, o, true);
            retas::Document document(std::move(data));
            if (o.transform_selection_all) {
                const int width = document.data.base.width(), height = document.data.base.height();
                if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent)
                    throw std::invalid_argument("Smooth command requires bounded selection page size");
                document.region_selection = retas::full_selection(width, height);
            } else if (o.transform_selection)
                document.region_selection = retas::rectangle_selection(*o.transform_selection);
            const auto result = retas::execute_vector_line_smooth_command(document, settings, o.smooth_command);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Smooth command failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"line-smooth-command\",\"performed\":"
                      << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"whole_line_mode\":" << (result.whole_line_mode ? "true" : "false")
                      << ",\"marked_curve_mode\":" << (result.marked_curve_mode ? "true" : "false")
                      << ",\"context_skipped\":" << (result.context_skipped ? "true" : "false")
                      << ",\"processed_lines\":" << result.processed_lines << ",\"dirty_x\":" << result.dirty.x
                      << ",\"dirty_y\":" << result.dirty.y << ",\"dirty_width\":" << result.dirty.width
                      << ",\"dirty_height\":" << result.dirty.height << "}\n";
            return 0;
        }
        if (operation == "node-flags") {
            target(data, o, true);
            retas::Document document(std::move(data));
            if (o.transform_selection_all) {
                const int width = document.data.base.width(), height = document.data.base.height();
                if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent)
                    throw std::invalid_argument("Node flags requires bounded selection page size");
                document.region_selection = retas::full_selection(width, height);
            } else if (o.transform_selection)
                document.region_selection = retas::rectangle_selection(*o.transform_selection);
            const auto result = retas::execute_vector_node_flags(document, o.node_flags);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Node flags operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"node-flags\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"marked_curve_mode\":" << (result.marked_curve_mode ? "true" : "false")
                      << ",\"processed_lines\":" << result.processed_lines
                      << ",\"changed_nodes\":" << result.changed_nodes << "}\n";
            return 0;
        }
        if (operation == "stylos-pen") {
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::StylosPenSettings pen;
            pen.input_platform = o.input_platform;
            if (o.supplied.contains("--magnet-on")) {
                if (o.shape.magnet_on != 0 && o.shape.magnet_on != 1)
                    throw std::invalid_argument("Pen magnet-on requires 0 or 1");
                pen.magnet = o.shape.magnet_on != 0;
            }
            if (o.supplied.contains("--magnet-power")) {
                if (o.shape.magnet_power < 1 || o.shape.magnet_power > 3)
                    throw std::invalid_argument("Pen magnet-power requires 1..3");
                pen.magnet_power = o.shape.magnet_power;
            }
            pen.direct_draw = o.pen_direct_draw;
            pen.sharpen_corner = o.pen_sharpen_corner;
            if (o.supplied.contains("--in-on"))
                pen.in_on = o.line.in_on != 0;
            if (o.supplied.contains("--out-on"))
                pen.out_on = o.line.out_on != 0;
            if (o.supplied.contains("--in-length-px"))
                pen.in_px = o.line.in_length_px;
            if (o.supplied.contains("--out-length-px"))
                pen.out_px = o.line.out_length_px;
            if (o.supplied.contains("--in-length-mm"))
                pen.in_mm = o.line.in_length_mm;
            if (o.supplied.contains("--out-length-mm"))
                pen.out_mm = o.line.out_length_mm;
            if (o.supplied.contains("--pressure-on")) {
                if (o.stamp.pressure_on != 0 && o.stamp.pressure_on != 1)
                    throw std::invalid_argument("Pen pressure-on requires 0 or 1");
                pen.pressure = o.stamp.pressure_on != 0;
            }
            if (o.supplied.contains("--sampling"))
                pen.sampling = o.brush_sampling;
            if (o.supplied.contains("--sampling-level"))
                pen.sampling_level = o.brush_sampling_level;
            if (o.supplied.contains("--pen-px"))
                pen.width_px = o.shape.pen_width_px;
            if (o.supplied.contains("--pen-mm"))
                pen.width_mm = o.shape.pen_width_mm;
            retas::VectorBrushStrokeView view;
            view.physical_width = o.shape_metric;
            view.minimum_width = o.minimum_width_on;
            const bool changed =
                retas::execute_stylos_pen(document, pen, o.shape.pen_color, o.vector_brush_samples, view);
            save_line_edit(output, document, o);
            std::cout << "{\"operation\":\"stylos-pen\",\"performed\":" << (changed ? "true" : "false") << "}\n";
            return 0;
        }
        if (operation == "vector-brush-stroke") {
            if (!o.supplied.contains("--color64"))
                throw std::invalid_argument("Vector Brush stroke requires an explicit Color64");
            if (o.vector_brush_samples.empty())
                throw std::invalid_argument("Vector Brush stroke requires --brush-sample");
            if (o.supplied.contains("--pressure-on") && o.stamp.pressure_on != 0 && o.stamp.pressure_on != 1)
                throw std::invalid_argument("Brush pressure-on requires0/1");
            if (o.supplied.contains("--sampling-level") && (o.brush_sampling_level < 1 || o.brush_sampling_level > 20))
                throw std::invalid_argument("Brush sampling-level requires1..20");
            if (o.supplied.contains("--mask-mode") && o.stamp.mask_mode != 0 && o.stamp.mask_mode != 1)
                throw std::invalid_argument("Brush mask-mode requires0/1");
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::BrushToolSettings settings;
            if (o.supplied.contains("--interval"))
                settings.interval = o.stamp.interval;
            if (o.supplied.contains("--pattern"))
                settings.pattern_raw = o.brush_pattern_raw;
            if (o.supplied.contains("--pen-px"))
                settings.width_px = o.shape.pen_width_px;
            if (o.supplied.contains("--pen-mm"))
                settings.width_mm = o.shape.pen_width_mm;
            if (o.supplied.contains("--pressure-on"))
                settings.pressure_on = o.stamp.pressure_on != 0;
            if (o.supplied.contains("--sampling"))
                settings.sampling_on = o.brush_sampling;
            if (o.supplied.contains("--sampling-level"))
                settings.sampling_level = o.brush_sampling_level;
            if (o.supplied.contains("--mask-mode"))
                settings.mask_mode_raw = o.stamp.mask_mode;
            retas::VectorBrushStrokeView view;
            view.physical_width = o.shape_metric;
            const auto result =
                retas::execute_vector_brush_stroke(document, settings, o.shape.pen_color, o.vector_brush_samples, view);
            if (!result.handled || !result.accepted || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Vector Brush stroke failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"vector-brush-stroke\",\"performed\":"
                      << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false") << "}\n";
            return 0;
        }
        if (operation == "vector-erase-stroke" || operation == "stylos-erase") {
            if (operation != "stylos-erase" && o.supplied.contains("--stylos-platform"))
                throw std::invalid_argument("--stylos-platform applies to Stylos drawing tools");
            if (o.vector_erase_samples.empty())
                throw std::invalid_argument("Vector Eraser stroke requires --erase-sample");
            if (o.supplied.contains("--pattern") && o.stamp.pattern > 1)
                throw std::invalid_argument("Eraser pattern requires0/1");
            if (o.supplied.contains("--pressure-on") && o.stamp.pressure_on != 0 && o.stamp.pressure_on != 1)
                throw std::invalid_argument("Eraser pressure-on requires0/1");
            target(data, o, true);
            retas::Document document(std::move(data));
            set_tool_selection(document, o);
            retas::EraserSettings settings;
            settings.vector_eraser_type = o.vector_erase_mode;
            if (o.supplied.contains("--pattern"))
                settings.pattern_raw = std::int32_t(o.stamp.pattern);
            if (o.supplied.contains("--pen-px"))
                settings.width_px = o.shape.pen_width_px;
            if (o.supplied.contains("--pen-mm"))
                settings.width_mm = o.shape.pen_width_mm;
            if (o.supplied.contains("--pressure-on"))
                settings.pressure_on = o.stamp.pressure_on != 0;
            retas::VectorEraserStrokeView view;
            view.input_platform = o.input_platform;
            view.physical_width = o.shape_metric;
            view.minimum_width_on = o.minimum_width_on;
            const auto result =
                operation == "stylos-erase"
                    ? retas::execute_stylos_vector_eraser(document, settings, o.vector_erase_samples, view,
                                                          retas::stylos_vector_eraser_targets(document.data))
                    : retas::execute_vector_eraser_stroke(document, settings, o.vector_erase_samples, view);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Vector Eraser stroke failed" : result.error);
            if (operation == "stylos-erase")
                save_line_edit(output, document, o);
            else
                retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation
                      << "\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"erased_lines\":" << result.erased_lines << ",\"erased_faces\":" << result.erased_faces
                      << "}\n";
            return 0;
        }
        if (operation == "vector-erase-point" || operation == "vector-erase-whole" ||
            operation == "vector-erase-trim") {
            if (!o.vector_erase_rect)
                throw std::invalid_argument("Vector erase requires --erase-rect");
            target(data, o, true);
            retas::Document document(std::move(data));
            retas::EraserSettings settings;
            settings.vector_eraser_type = operation == "vector-erase-point"   ? 0
                                          : operation == "vector-erase-whole" ? 1
                                                                              : 2;
            settings.pattern_raw = 0;
            const auto result = retas::execute_vector_eraser(document, settings, {*o.vector_erase_rect, nullptr, 1});
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Vector erase failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation
                      << "\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"erased_lines\":" << result.erased_lines << ",\"erased_faces\":" << result.erased_faces
                      << "}\n";
            return 0;
        }
        if (operation == "line-color") {
            if (!o.supplied.contains("--color64"))
                throw std::invalid_argument("LCOL requires --color64");
            target(data, o);
            retas::Document document(std::move(data));
            retas::LineColorSettings settings;
            settings.whole_vector =
                o.supplied.contains("--whole-vector") ? o.consecutive_bucket.active_bucket().include.whole_vector : 1;
            const auto c = o.shape.pen_color;
            const auto result = retas::execute_line_color_tool(
                document, {std::uint16_t(c), std::uint16_t(c >> 16), std::uint16_t(c >> 32), std::uint16_t(c >> 48)},
                settings, o.color_rect);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "LCOL operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"line-color\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"changed_records\":" << result.changed_records << "}\n";
            return 0;
        }
        if (operation == "line-width") {
            const bool factor = o.width_type == 2 || o.width_type == 3;
            if ((factor && (o.supplied.contains("--px") || o.supplied.contains("--mm"))) || (!factor && o.width_factor))
                throw std::invalid_argument("Width factor is only for mult/div; px/mm is only for add/sub/const");
            retas::LineVolumeSettings settings;
            settings.type = o.width_type;
            settings.whole_line = o.width_whole;
            if (o.supplied.contains("--px"))
                settings.add_px = settings.sub_px = settings.const_px = o.effect.effect_size_px;
            if (o.supplied.contains("--mm"))
                settings.add_mm = settings.sub_mm = settings.const_mm = o.effect.effect_size_mm;
            if (o.width_factor)
                settings.mult = settings.div = *o.width_factor;
            if (o.width_rect && (o.transform_selection || o.transform_selection_all))
                throw std::invalid_argument("Choose width rectangle or native menu selection");
            target(data, o);
            retas::Document document(std::move(data));
            if (o.transform_selection_all)
                document.set_region_selection(
                    retas::full_selection(document.data.base.width(), document.data.base.height()));
            else if (o.transform_selection) {
                const auto r = *o.transform_selection;
                const auto w = document.data.base.width(), h = document.data.base.height();
                if (r.x < 0 || r.y < 0 || std::int64_t(r.x) + r.width > w || std::int64_t(r.y) + r.height > h)
                    throw std::invalid_argument("Width CLI selection must lie within the page");
                document.set_region_selection(retas::rectangle_selection(r, {}, {w, h}));
            }
            retas::LineVolumeResult result;
            if (o.supplied.contains("--stylos-platform") &&
                (!retas::stylos_filter_detail::is_drawing(document.data) || o.width_menu_flags ||
                 o.supplied.contains("--width-vector-indication") || o.transform_selection ||
                 o.transform_selection_all))
                throw std::invalid_argument("--stylos-platform requires the Stylos drawing width tool");
            if (o.width_menu_flags || o.supplied.contains("--width-vector-indication") || o.transform_selection ||
                o.transform_selection_all) {
                retas::LineVolumeMenuPacket packet;
                packet.application_flags = o.width_menu_flags.value_or(1);
                if (o.supplied.contains("--width-vector-indication"))
                    packet.vector_indication = o.width_vector_indication;
                packet.reference_bounds = o.width_rect;
                if (o.width_rect) {
                    const auto& owner = document.data.layers.at(std::size_t(document.data.current_layer));
                    packet.reference_origin = std::array{owner.common.x, owner.common.y};
                }
                result = retas::execute_line_volume_menu(document, settings, o.metric, packet);
            } else if (o.width_rect || o.supplied.contains("--width-whole") || o.supplied.contains("--stylos-platform"))
                result = retas::execute_scoped_line_volume(document, settings, o.metric, o.width_rect, nullptr, {}, {},
                                                           retas::LineEditCaller::Tool, {}, o.input_platform);
            else
                result = retas::execute_line_volume(document, settings, o.metric);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Line width operation failed" : result.error);
            save_line_edit(output, document, o);
            std::cout << "{\"operation\":\"line-width\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        target(data, o);
        retas::Document document(std::move(data));
        set_tool_selection(document, o);
        const auto records = o.preferences ? read_preferences(*o.preferences) : retas::PrefArchive{};
        const auto* plane = document.data.active_plane();
        const retas::ToolMaterialEnvironment material{plane->family, plane->common.opacity_mode, plane->common.depth};
        if (operation == "gradation") {
            if (!o.supplied.contains("--start-raw") || !o.supplied.contains("--end-raw"))
                throw std::invalid_argument("Missing integer gradation raw axis endpoints");
            const auto gradation_owner = document.data.layers.at(std::size_t(document.data.current_layer)).family;
            if (o.supplied.contains("--vector-app-flags") && gradation_owner != 0x21200000u &&
                gradation_owner != 0x20800000u && gradation_owner != 0x40002000u)
                throw std::invalid_argument("Vector app flags require a Paint/Select or Shape vector target");
            if (o.shape_mark_all)
                retas::vector_shape_gradation_detail::mark_all(document.data);
            retas::GradationToolSession session(document, gradation_preferences(records, o),
                                                o.gradation_vector_options);
            const auto updated = session.update(o.gradation_axis);
            if (!updated.handled || !updated.accepted || updated.cancelled || updated.stale || !updated.error.empty())
                throw std::runtime_error(updated.error.empty() ? "Invalid gradation axis" : updated.error);
            const auto result = session.finish();
            if (!result.handled || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Gradation operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"gradation\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"storage_changed\":" << (result.storage_changed ? "true" : "false")
                      << ",\"history_recorded\":" << (result.history_recorded ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        if (operation == "line" || operation == "curve") {
            if (!o.line_start || !o.line_end || (operation == "curve" && !o.line_control))
                throw std::invalid_argument("Missing Line/Curve raw endpoints or control");
            const auto kind =
                operation == "line" ? retas::VectorLineCurveKind::Line : retas::VectorLineCurveKind::Quadratic;
            if (o.supplied.contains("--stylos-platform") && !retas::stylos_filter_detail::is_drawing(document.data))
                throw std::invalid_argument("--stylos-platform requires a Stylos vector drawing");
            retas::LineCurveToolSession session(document, kind, line_preferences(records, o), o.shape.pen_color,
                                                o.shape_metric, o.input_platform);
            const auto check = [](const retas::LineCurveToolResult& result) {
                if (!result.handled || result.cancelled || result.stale || !result.error.empty())
                    throw std::runtime_error(result.error.empty() ? "Line/Curve operation failed" : result.error);
            };
            session.set_minimum_width(o.minimum_width_on);
            const auto begun = session.begin_raw(*o.line_start);
            check(begun);
            auto result = session.release_endpoint_raw(*o.line_end);
            check(result);
            if (operation == "curve") {
                result = session.commit_control_raw(*o.line_control);
                check(result);
            }
            save_line_edit(output, document, o);
            std::cout << "{\"operation\":\"" << operation
                      << "\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        if (operation == "polyline") {
            if (o.polyline_points.size() < 2)
                throw std::invalid_argument("Polyline requires at least two raw nodes");
            const auto settings = retas::project_polyline_tool_material(polyline_preferences(records, o), material);
            if (o.supplied.contains("--stylos-platform") && !retas::stylos_filter_detail::is_drawing(document.data))
                throw std::invalid_argument("--stylos-platform requires a Stylos vector drawing");
            retas::PolylineToolSession session(document, settings, o.shape_metric,
                                               retas::PolylinePaintMaskOptions{o.minimum_width_on, o.input_platform});
            for (const auto point : o.polyline_points) {
                const auto accepted = session.append_raw_point(point);
                if (!accepted.handled || !accepted.accepted)
                    throw std::invalid_argument(accepted.error.empty() ? "Unsupported polyline node" : accepted.error);
            }
            const auto result = session.finish();
            if (!result.handled || result.cancelled || result.stale || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "Polyline operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"polyline\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        if (operation == "shape" || operation == "shape-ellipse" || operation == "shape-rectangle" ||
            operation == "shape-polygon") {
            if (!o.supplied.contains("--center-raw") || !o.supplied.contains("--radii-raw"))
                throw std::invalid_argument("Missing shape center or radii");
            if (operation == "shape-polygon" && !o.supplied.contains("--polygon-points") && !o.preferences)
                throw std::invalid_argument("Missing polygon point count");
            auto settings = shape_preferences(records, o);
            if (operation != "shape")
                settings.shape_type = operation == "shape-rectangle" ? 0 : operation == "shape-ellipse" ? 1 : 2;
            settings = retas::project_shape_tool_material(settings, material);
            retas::ShapeToolSession session(document, settings, o.shape_metric);
            const auto updated = session.update(o.shape_geometry);
            if (!updated.handled || !updated.accepted)
                throw std::invalid_argument(updated.error.empty() ? "Unsupported shape geometry" : updated.error);
            const auto result = session.finish();
            if (!result.handled || result.cancelled || result.stale)
                throw std::runtime_error(result.error.empty() ? "Shape operation failed" : result.error);
            retas::write_file_atomic(output, retas::encode_cel(document.data));
            std::cout << "{\"operation\":\"" << operation
                      << "\",\"performed\":" << (result.performed ? "true" : "false")
                      << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
            return 0;
        }
        retas::AirbrushEffectResult result;
        if (operation == "airbrush-effect" && retas::can_apply_vector_airbrush_effect(document.data)) {
            result = retas::execute_vector_airbrush_effect(document, {o.effect, o.metric, {}});
        } else if (operation == "airbrush-effect") {
            auto candidate = document.data;
            result = retas::apply_airbrush_effect(candidate, o.effect, o.metric);
            if (result.performed)
                document.transact(
                    "Airbrush Effect", [&](auto& value) { value = std::move(candidate); },
                    retas::HistorySelection::PreserveCurrent);
        } else {
            retas::AirbrushEffectToolSession session(document, o.effect, o.metric);
            for (const auto point : o.points) {
                const auto accepted = session.append(point);
                if (!accepted.handled)
                    throw std::runtime_error(accepted.error);
                if (!accepted.accepted)
                    throw std::invalid_argument("Sample point is outside the target");
            }
            result = session.finish();
        }
        if (!result.handled)
            throw std::runtime_error(result.error);
        if (result.cancelled)
            throw std::runtime_error("Operation cancelled");
        retas::write_file_atomic(output, retas::encode_cel(document.data));
        std::cout << "{\"operation\":\"" << operation << "\",\"performed\":" << (result.performed ? "true" : "false")
                  << ",\"changed_pixels\":" << result.changed_pixels << "}\n";
        return 0;
    } catch (const std::invalid_argument& error) {
        std::cerr << error.what() << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
}  // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return process(argc, argv);
}
#else
int main(int argc, char** argv) {
    return process(argc, argv);
}
#endif
