# GAP-T05 tool development and acceptance contract

This contract defines the bounded tool implementation. CEL/DGA/PFF
formats are unchanged. Public C++ layouts and signatures changed; consumers
must rebuild, including callers of `Document`, `Layer`, `Plane`, `FillResult`,
`RasterStrokeSession`, `NativeViewport` and the Spuit sampling API.

The bounded target families below include active Dust ROI history and publication of backing-only or dirty-only results. Native Windows
mouse observations cover the stated view transitions. Physical pen acceptance
requires a separate run with the tablet and driver. This
contract does not close GAP-P04, GAP-V01's other vector gesture adapters, or
whole-project pixel/platform/release conformance.

## Native evidence and implementation map

| Area | Native reference | Implementation and direct tests |
|---|---|---|
| Bucket / Close / Spread | Bucket and Close Fill family, Close Fill solver, Spread Fill | `fill.cpp`, ordinary/range adapters in `consecutive_fill.cpp`; `fill`, `consecutive_fill`, `vector_fill_boundary`, `fill_options_ui`, `canvas` contracts |
| Blur / Dust | Filter lifecycle, `579E40`, `57A670`, `658650`, `6614D0` | `filter_tools.cpp`, `filter_dust.cpp`, `raster_history.hpp`, `document.cpp`, `selection_raster.hpp`; `filter_tool`, `filter_dust_tool`, `filter_dust_history`, `filter_tool_ui` contracts |
| Joint / Volume / Color | Raster JointLine, JointLine tool, Volume tool, `5830F0` / `582FE0` | `joint_line.cpp`, `line_volume.cpp`, `line_color.cpp`; corresponding core and UI contracts |
| Spuit | Spuit backend | `spuit.cpp`, Canvas sampling; `spuit` / `spuit_ui` contracts |
| Layer move | LYMV session/history, `630270`, bootstrap `43AD80`, bind `541250` / `546520`, factory `62C460` | `layer_move.cpp`, `vector_document_geometry.cpp`, Document runtime history, Canvas producer/session; `layer_move` / `layer_move_gesture` contracts |
| Zoom / Hand | Zoom viewport, Hand viewport, view constructor `45E120` | `viewport.cpp`, Canvas and selection orientation; `viewport`, `canvas`, `layer_move_gesture`, `guide_ui`, `swap_ui` contracts |

Vector fill owners and raster JINT retain their existing owner-DPI-equals-document
admission. Their mixed-DPI additions concern child targets/offscreen density;
arbitrary owner/document grids are not implied by that term. Unknown/opaque
families and geometry outside the bounded public headers remain rejected.

## Fill workers and provider routing

Raster BKT, CLFL and SPFL admit canonical depths 1, 2, 8, 16, 24, 32 and 64.
The shared native offscreen conversion preserves each depth's getter/writer:
1-bit coverage, 2-bit transparent/white/black codes, 8-bit coverage, 16-bit
alpha/gray, 24-bit BGR and 32/64-bit colors. Gray uses high RGB bytes and
`(2R + 4G + B) / 7`; 2-bit conversion uses alpha128 and gray127 thresholds.
The 8-bit Bucket sink uses inverse red independently of input alpha. Native
2/16/24-bit Bucket and Close Fill no-op write branches remain no-ops; separated
writes can still materialize storage. Execution, storage mutation and changed
pixel count remain distinct, so valid performed or storage-only operations
can own history without inventing pixel writes.

Vector BKT/CLFL/SPFL use Paint212 or Select208 Paint planes with their native
raw16 geometry, rather than a raster approximation. They preserve raw Face
flags, material identities, backlinks and unrelated archive bytes. Owner
storage depth is not used to reject an otherwise valid vector packet. The
modern bounded profile rejects malformed ownership, unsupported materials and
resource exhaustion before publication.

Ordinary BKT truncates `ownerSeed*16` to the native integer POINT, retaining
subpixel distinctions within an owner pixel. It consumes the actual
`RegionSelection`: state4 uses its stored Select208 cache and separately gates
the seed through its bitmap; FullPlane prepares the physical carrier rectangle.
A nonempty converted candidate list never falls back to the whole Border on a
miss. An empty candidate list retains native full-Border querying. Selection
materialization, gap repair, direct Face writes, IncludeFill Line handling and
pending Region materialization execute in native order. Separated vector Bucket
bypasses normal gap and Include branches. Same-color native execution can still
report `performed`, independently of physical mutation.

Vector CLFL requires complete Region containment in the prepared mask. Rectangle
scope remains a distinct native path. OnlyTransparent checks existing Region
Face count before writing; it does not reinterpret a transparent Face as an
absent Face. IncludeFill/WholeVector Line work and final pending materialization
are retained. SPFL captures the first raw Face hit on press, including white or
alpha-zero colors. It fills only empty Regions, requires full mask containment,
and uses the native size discriminator: 32/80/128 raw units for effects1/2/3,
otherwise16; a positive width or height below the threshold is sufficient.
Copied gradation/texture Faces share the original material and append reciprocal
backlinks. The Canvas gesture freezes its sample and supports cancel, delayed
publication, Undo/Redo and CEL reopening.

Bucket's public broker now owns its native option commands. It no longer changes
Gap pixels through an unrelated generic shortcut. Unsupported 2521–2524 commands
stay disabled; no synthetic size command is added to the provider. CLFL/SPFL
retain their separate typed option routing and current-unit width behavior.

## Filters and raster line correction

All workers validate finite positive owner/plane/offscreen DPI and canonical
metadata, prepare every target first, then publish a compound result. Existing
Plane identities survive publication. Physical mask bits and carrier offsets
are read separately from a mask's logical bounds.

Blur targets the current and marked visible raster siblings. Its native query
rejects a 1/2-bit active target. Depths8/16/24 keep a performed no-op sink;
32/64 use the recovered Gaussian lanes, white halo and two integer passes.
Pixel radius and numeric owner ROI are not DPI-scaled; metric radius uses each
target's DPI. Dirty remains the owner work rectangle. Final output masking
preserves source sampling outside the selected area.

Dust executes marked visible canonical raster children in stored order, including busy children when a nonbusy target admits the operation. Current mode4 gates admission; an unmarked current child is not implicitly included. The [active Dust contract](filter-dust-tool-contract.md) defines edgewise ROI/unit conversion, shared seven-depth scanline/storage behavior, forward physical mask cells and Optimize job domains, companion lookup/cursor retention, and positive component damage. Document publication binds every consumed target's page-clipped work ROI and records one typed item only for positive damage. Undo/Redo copies those ROIs and retains outside backing and later selection state. Storage-only and dirty-only results retain both history directions while latching live plane dirtiness; Save clears that latch. Canvas uses this operation and gates its modified notification on positive damage. The [ordinary menu contract](filter-dust-contract.md) retains its separate target adapter and configuration.

LVOL Add/Sub scales target ROI and morphology radius by target/owner DPI;
final mask probes map back to owner coordinates. Depth2/16/24 keeps native
performed no-op output. Visible marked nonbusy siblings publish together, and
empty or zero-radius siblings retain the native damage anchor when another
worker performs. Extreme mapped rectangles and dirty unions reject atomically.
Mult/Div/Const and vector tool UI routing remain under their existing separate
contracts and GAP-V01, outside this raster GAP-T05 addition.

LCOL maps owner ROI to target pixels and probes physical mask coordinates there.
Depths below32 have no writeback. Existing backing intersecting the ROI owns
performed history even when transparent, masked or already the same color.
32/64 retain original alpha and the 64-bit white-key asymmetry. The tool query
checks owner busy and active visibility; it does not add an active-plane busy
gate. The vector query follows the same rule; see the
[Vector Line Color Contract](vector-line-color-contract.md#3-admission).

JINT at target DPI <= owner DPI preserves the native unscaled low-path ROI,
endpoint predicates, sampled color and target-coordinate damage. Higher-DPI
JINT first derives source extent and native2-bit contours, traces owner raw16
geometry with native32/200 sampling, normalizes temporary Line/Border ownership,
closes ordinary gaps, and performs the raster-specific Region integration.
Selected scope and gesture scope jointly gate endpoints. Metric gap keeps its
binary64 value until raw16 lowering. Small positive loops use the native strict
2*gap rejection, and Region iteration follows live successors after repair.
Remaining MC0x40 connectors draw black coverage at the direct DPI ratio, including
overwriting occupied low-alpha pixels. Width, target bbox, inverse damage and
performed are distinct. Every marked target stages privately; failure/cancel
publishes none. The real Canvas path has compound32/8-bit high-DPI, cancellation,
selection veto, Undo/Redo and native CEL save/reopen witnesses.

## Spuit

Raster sources cover all seven canonical depths using their native getters.
Paint sources query raw Face ownership, including white and alpha-zero hits;
solid, gradation and valid texture leaves follow their own native route. Null
material pointers reject instead of inventing a fallback color.

Line and Shape hit tests read saved LC/MC/SC gates, integer nearest points,
Float32 parameters, ordered width nodes and native endpoint rules. Shape uses
its exclusive Border and extension-owner lists. `VecAntiAlias` selects native
forward or reverse Line ownership; the Canvas reads that exact preference.
A valid raw white/alpha-zero hit still shadows later owners. Color sampling has
no artwork history. Alt borrowing supports PNCL, BRSH, ABRS, LINE, CURV, SHAP,
JINT, LCOL, BKT, CLFL, GRAD and SPFL; key release/lost ownership settles the
borrowed session without changing the persistent tool.

Canvas mask-plane display requests a packed-zero RGBA background. White RGB with zero alpha is a different background request and must not replace the transparent mask result.

## Layer movement and temporary ownership

LYMV moves supported cached Line, Vert-Line, Paint, Select, Temp, Ruler and Shape
owners by expanding their view cache and translating primitive, material and
extension coordinates. Ordinary child Common metadata and Border metadata are
not globally translated. The no-cache branch moves only the root origin.
Full Temp20000200 ordinary raster children allocate at their own DPI; child
correction never overrides the root cache correction.

`Document` holds attached Temp20000200 and TempRaster10020000 separately from
artwork layers and CEL persistence, with a dedicated generation. MainWindow
new/open, replacement-document preparation and direct Canvas construction
bootstrap them once: vector depth8 for PNCL, otherwise1; Raster8 and hidden
8x DetailLine1 are fixed. Ordinary raster binding retains Doc28c geometry and
expands Doc290 independently. Sampled Brush exports its real RV graph and actual
8-bit coverage, not composited artwork. Release/cancel/destruction flush owned
content while retaining carrier dimensions, origin and depth. A stale producer
cannot clear a newer publication.

The sparse8x DetailLine descriptor and its movement are supported; PNCL/ERAS
DetailLine pixel production is not established by an empty descriptor. The
public tool handoff settles the active Brush before LYMV, so its UI move uses
persistent empty carriers. A direct Document move uses a real nonempty
`RasterStrokeSession` snapshot to validate nonempty carrier movement/history.
This does not claim simultaneous Brush/LYMV ownership.

When the selected current root moves, its attached pair participates even when
the mapped primary displacement is zero. All primary and attached changes are
prepared before publication. One LYMV history entry exchanges artwork and the
exact attached pair on Undo/Redo. Cancel, lost ownership and Canvas destruction
restore the captured pair only while its generation is still owned. Noncurrent
moves leave attachments alone. Grid and Guide retain their overlay-only clean
history behavior.

## Quantized views and native mouse observations

`NativeViewport` stores 4096-unit rotation/flip matrices, native wrapped signed
arithmetic, transformed corner bounds including the extra maximum pixel, and
transpose inverse mapping. Ordinary and ScrollOutOfImage centering retain their
separate rules. Integral Canvas views use this native projection; a fractional
pan uses the explicit frozen continuous extension. Pointer LYMV preserves raw
integer phase, including reduced45-degree views. HAND captures initial scroll
and raw start, then uses the current scale/drawable clamp range. Point Zoom
recenters and clamps; rectangle Zoom uses its integer center. Temporary Ctrl
HAND and preference-controlled Space HAND preserve the persistent tool and
settle before callbacks; primary/middle releases and reentry remain independent.
Replacement documents center using the replacement's own quantized bounds.

The [native mouse observations](acceptance/gap-t05/native-viewport-mouse.md)
use PaintMan 6.6.0 CHS on the Windows desktop with a blank 2340 × 1654 document at 144 dpi. The drawable
origin was screen(28,181); down/up events were held150ms. ScrollBar `SB_CTL`
measurements distinguish actual viewport output from screenshot appearance:

| Input | Native scroll after input |
|---|---|
| ZOOM left at screen(750,650),100→200% | (274,111) |
| ZOOM right click at200% | (274,111), unchanged |
| Alt+left Zoom,200→100% | (0,0) |
| Ctrl+left temporary HAND, delta(200,100) at200% | (74,11) |
| Explicit HAND left drag, delta(50,30) from that state | (24,0) |

These values have direct core regression witnesses. Inputs were injected through
user32, not physical mouse/pen driver samples. Remote screenshots were used to
identify normal controls; this is the separate remote-Windows workflow, not the
Wine safe-capture protocol. Rotated views, native pixel/glyph/cursor/XOR timing,
physical tablet pressure and cross-window driver capture have no original
golden in this task. Qt tablet events prove routing only. Windows/FreeBSD
rebuild execution, package/release and complete CTest were not run.

## Validation and reproduction

Reproduce the bounded build and tests from the repository root:

```python
import os, subprocess
names = """fill consecutive_fill vector_fill_boundary filter_tool filter spuit
layer_move viewport line_color line_volume joint_line raster_stroke_session
raster_stroke_pixels vector_boundary_gap vector_boundary_integrate
vector_mask_contour vector_mask_region vector_document_geometry
vector_extension_archive vector_tool_selection vector_tool_selection_binding
document_history native_cel_interop native_storage selection selection_target
operations_mask canvas fill_options_ui spuit_ui layer_move_ui layer_move_gesture
guide_ui joint_line_ui line_volume_ui line_color_ui filter_tool_ui select_rect_ui
selection_ui clipboard_ui swap_ui raster_stroke_ui raster_stroke_provider_ui
raster_stroke_options""".split()
subprocess.run(["cmake", "--build", "build/macos-validation", "--target", "PaintMan"]
               + [f"paintman_{n}_contracts" for n in names] + ["-j", "6"], check=True)
env = dict(os.environ, QT_PLUGIN_PATH="/opt/homebrew/opt/qt/share/qt/plugins")
subprocess.run(["ctest", "--test-dir", "build/macos-validation",
                "--output-on-failure", "-R",
                "^paintman_(" + "|".join(names) + ")_contracts$"], env=env, check=True)
```

See the [Chinese reader translation](zh/gap-t05-tool-contract.zh.md),
[gap audit](paintman-gap-audit.md), [tool coverage](paintman-tool-coverage.md)
and [feature plan](paintman-feature-plan.md). The English contract is authoritative.

A Canvas gesture that publishes no operation restores its preview without emitting a document-change notification.
