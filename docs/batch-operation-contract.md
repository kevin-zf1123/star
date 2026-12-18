# Batch operation contract

The headless Batch engine implements the 32 concrete factory IDs in PaintMan 6.6.0.0: 1 through 35 except 12, 13 and 14. Input1, Output2 and ConsecutiveFill23 retain their existing models. `BatchOperationItem` represents the other 29 kinds. [BatchSet execution](batch-set-contract.md) defines sequencing, save gates and callbacks; this document defines item behavior within the existing raster/vector consumer profiles.

## Parameters and dispatch

The 41-record common prefix contains selection, focus, ShowDialog, OwnSetting, 18 Select/Check family pairs and MakeAdjust. A family must match the native table exactly, with both rule words nonzero. Selection of an item is independent of its target owners' current or marked state. Unknown factory IDs remain opaque in raw archives and reject selected execution; native host loading rejects an existing unsupported object.

| IDs | Operations | Parameters and worker behavior |
| --- | --- | --- |
| 3–6 | Contrast, AutoContrast, ToneCurve, Level | ToneCurve retains four counts and all 128 eight-byte POINT records; only active points are executed. Level retains four channels of integer levels and binary64 gamma. |
| 7–11 | Soft/Hard Blur, Soft/Hard Sharp, Invert | No subtype parameters. Invert complements RGB only at nonzero alpha, or alpha alone for mode4. Binary Paint white/zero-alpha becomes opaque black. Low-depth unsupported leaves retain native identity behavior. |
| 15–18 | Unsharp, Gaussian, HSV, ColorBalance | Exact native integer/binary64 fields and global-to-item label mappings; runtime chooses Gaussian millimeters or pixels. |
| 19–21 | LineVolume, LineSmooth, Dust | LineVolume uses whole/direct width processing and ignores marks; visible, nonbusy children remain required. Both `21210001` and `21220001` enter the Vert worker; Paint children skip its subtype branch. Smooth operates visible Vert children with an unbound scope; positive raw damage records full VecDraw history. Dust retains its existing filter contract. |
| 22–25 | ColorReplace, ConsecutiveFill, restricted AirBrush, Split/Send | Ordered explicit color columns and native Done flags. BFIL remains the [separate contract](consecutive-fill-contract.md). |
| 26–27 | ChangeSize, ChangeResolution | Size-unit0 consumes ViewWidth/Height at current DPI; physical units convert CelWidth/Height using CelResolution. Resolution uses explicit View pixels without resampling, while retaining separate dialog values. The wire label is `ViewResolutiont`. |
| 28–31 | MirrorH, MirrorV, RotateLeft, RotateRight | Transform all admitted roots and child storage regardless of marks/visibility; see page transformations below. |
| 32,34 | ConvertLayerToPaint, ConvertLayerToRasterNormal | Batch bypasses menu selection query; DGA mode2 skips. LeaveSrc controls retention. Conversion owns typed stack history. |
| 33 | ChangeBlankSize | Equal extents only update margins; changed extents resize, shift origin and clear history. Native-object writing quantizes RCLength values; raw archive writing preserves supplied wire values. |
| 35 | LayerVisibility | Assign the raw signed value to every matching owner, including already equal values. It marks visibility dirty without creating history. |

PFF lookup uses the first matching label. A wrong first width prevents later duplicate values from taking effect. Integers are four bytes, ShowScore in MotionCheck is separately two bytes, floating values are eight bytes and colors preserve all 64 bits. Load/store does not clamp inactive or invalid raw numerical values; execution validates consumed values before publication. ColorReplace pads only newly created rows below seven; explicit AirBrush/Split lists do not gain padding. Missing unsafe AirBrush ListSize/ColorNum, geometry extents or four Blank values reject rather than reproduce uninitialized native locals.

OwnSetting0 resolves global Filter settings once when loading/preparing kinds3,5,6,15,16,17,18,21. A raw archive has no implicit global owner and requires `BatchSetRuntime.operation_globals`; native-host loading reads the corresponding Filter owner. Resolution does not rewrite the archive's ExactRaw leaf. ShowDialog uses an explicit settings provider; Cancel returns2, and accepted settings affect only the private item. This is the numeric behavior boundary, with no dialog UI.

## History and publication

Filters bypass ordinary selected-owner/plane selectors while retaining the worker's child visibility, mode4, region-selection and raster-prefix behavior. Concrete filters own their per-owner raster history even when the outer file driver passes history0. MakeAdjust appends to the final Adjust owner or creates one using the preceding owner's dimensions, depth and DPI; it selects the inserted child, records AddPlane/AddLayer and returns native1. Mutation therefore does not imply final status1219.

LineVolume and Smooth also retain their inner histories. A processed Vert main-line child uses a VecDraw ROI item; ordinary Pure-Line work on Paint or Shape uses the union of its raw damage for VecPaint. The owner publishes one compound revision. Draw ROI bounds expand by16 raw units and select fully contained LC bounds; Paint ROI uses overlapping LC bounds and shallow LC copies. Raster companion histories cover only each child’s actual positive-radius worker rectangle. Replays retain live Common fields and unrelated child lists and use live Vert plane color. Full VecDraw copies six base pools, twelve for Paint and thirteen for Shape, but clears only ordinary Vert topology. Native leaf copies normalize pointer sentinels/flags without converting the operation into a whole-owner snapshot. The cached manager and live receiver remain distinct when the active owner changes. Switching Draw/Paint history modes uses an internal bridge to preserve active/retired pools, allocator state and Border ownership without a persistent-codec roundtrip; replay updates the paired cache and leaves another owner’s cache intact.

ColorReplace, AirBrush and Split honor the outer history flag and capture typed raster or Paint content, excluding unrelated companions. A no-target column returns2 with history enabled and1219 with history disabled. Visibility creates no undo item. ChangeResolution and extent-changing Blank clear history; page transforms record inverse geometry plus selection state. A later nonhistorical visibility change therefore survives content Undo.

Each filter owner's work/storage ledger carries into the next owner. A later resource rejection retains already committed owners and their native history. Column processing shares one operation ledger; its private candidate publishes only after complete success. Worker cancellation or unsafe profiles do not publish a partial current candidate.

## Restricted columns

AirBrush executes rows sequentially. Each row normalizes mode5 white to zero alpha before class deduplication, then freezes its source. A restricted mean uses only listed color classes; unlisted centers and neighbors are excluded. The 32-bit matching key and original WORD color means are deliberately different. RGB weights use nonzero alpha; an all-transparent neighborhood retains white RGB. Low-depth virtual Get32/Set64 behavior, physical block retention and write order are preserved.

Vector AirBrush classifies Border Regions by the current plane’s solid Face color or transparent white when unpainted; selected Regions with a differently classified opposite Region can also create a missing Face. It builds clipped page-pixel bounds from the raw16 bounding box divided by16 and expanded by1, restricted mean and two frozen dilation passes, then creates one shared embedded texture per row/plane with flags0x12 and raw scale16. Face/material reverse references are updated without deleting Region topology.

Split keeps requested LC/material classes and retires rejected list members through the existing vector worker. Raster Mask accepts matching owner/child32 or64 depth. Send follows the native raw four-byte addressing even on64-bit backing: its logical loop advances four bytes, uses the source physical row stride, copies four bytes and clears the source to00FFFFFF. Full64-bit PFF comparisons and last destination-category selection remain separate from that raw copy. Batch does not Optimize cleared blocks; canonical file saving can subsequently do so.

## Page transformations

The raster kernel covers seven native depths, visits allocated blocks in tile-Y/tile-X order and permutes logical pixels without optimizing survivor padding. Two-bit sample1 lowers to0 as in the original Get/Set leaf. Root origins use signed truncation for mixed parity. Frame points, Text outer origins, vector vertices/controls, archived model/line bounds, widths, materials, Border and Ruler/Shape extension fields follow their typed geometry handlers. A rotation swaps page extents; mirrors retain them. Negative axis transforms reverse model sides and loop selectors where required. Unconsumed material suffixes and unrelated Common fields remain live during inverse replay.

Opaque/unknown roots and unsafe graph/reference combinations reject atomically. Geometry admission remains independent of rendering. This addition does not close the independent Text/font, SVD, vector editing/rendering or original-runtime parity ledgers.

## Evidence and validation

The factory is `6AC140` in saved PaintMan6.6.0.0 x86 ASM, lines1131807–1132558. Batch execution is `6BA9A0`, lines1155262–1156229. LineVolume's child subtype skip, Vert ROI and owner compound publication are `5866C0`, lines638948–639305. Full VecDraw copy/replay are `44D850`/`44DEC0`, lines125720–126754; Shape leaf copying is `5A8AF0`, lines698054–698158.

`paintman_batch_operation_contracts`, `paintman_page_geometry_contracts` and `paintman_batch_driver_contracts` exercise literal preferences, actual worker mutation, selective Undo/Redo, bounds and failure publication. Production CLI coverage uses `paintman_batch_workflow_cli_contracts` and the existing BatchSet suites. This round uses static original evidence and reconstructed macOS CPU execution; original runtime, UI/UX, physical pen, mouse control and Windows validation are unrun.
