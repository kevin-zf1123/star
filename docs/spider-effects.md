# Spider drawings and non-destructive filters

[中文](zh/spider-effects.zh.md) · [Workspace decisions](workspace-design.md) · [Output](exports.md) · [Architecture](architecture.md)

## Ownership

A `.spider` document owns one editable drawing, its paper, its image sources and a graph for each layer or affected folder. A save freezes the drawing and hands immutable tiles to background workers. An export renders a detached copy for the target format, so a layer can keep editable ink even when a recipient needs pixels.

```text
DocumentData  →  immutable inputs  ─┬─  fx::Host  →  PreviewImage  →  export
                                    │
stack + mask revisions  ────────────┴─  GPU plan  →  texture  →  glass + canvas
             ↑                               │
             └──  active draft  ←  slider  ──┘
```

`DocumentData` owns layers in bottom-to-top composition order. Each layer owns its planes. Folder IDs and insertion gaps encode nesting, including an empty folder. `LayerAppearance::effects` and `LayerGroup::effects` own stacks in **top-to-bottom execution order**. Keeping these orders distinct lets the first item in the popover run first even though the compositor starts at the bottom of the layer list. A node applies to the result of the preceding node. An adjustment stack reads the accumulated image below its owner. A folder stack runs on the composited children before the folder blends with its siblings.

In the application choose **File → Save as Spider** for a standalone drawing, or export the current drawing from a cut. A standalone document can acquire a new working path. A cut with an Xsheet, multiple drawings or reference media keeps its project path and exposes the current drawing as a copy. The Spider choice is explicit in the new-drawing dialog. Saving a painted scan uses a companion `.spider` so the original pixels remain available. The project stores the binding to the companion without renumbering its exposures.

## Work with snapshots

The example uses STAR's C++23 build with `include` and `src` on the include path. It expects an editable current layer and space for one node. `save_copy` returns owned bytes to the caller. It drops cached images because the output differs from the source.

```cpp
#include "retas/effect_stack.hpp"
#include "studio/media/spider.hpp"

retas::studio::media::SpiderFile save_copy(
    const retas::studio::media::SpiderDrawing& open,
    std::stop_token stop) {
    using namespace retas;
    auto copy = open.drawing;
    auto blur = fx::make(fx::Op::Gaussian);
    fx::change(blur, 0, 3.0f);
    copy.layers.at(copy.current_layer).appearance.effects.nodes.push_back(blur);
    auto info = open.info;
    info.thumbnail.reset();
    copy.preview.clear();
    return studio::media::encode_spider(copy, info, &open.file, stop);
}

void preview(retas::fx::Host& host, retas::fx::Grid grid,
             const retas::fx::Stack& stack, std::uint64_t source_revision,
             std::span<const retas::fx::Word> source,
             std::span<retas::fx::Word> output, std::stop_token stop) {
    host.run(grid, stack, source, output, source_revision, stop);
}
```

Use [`read_spider`](../src/studio/media/spider.hpp) for a full drawing and `read_spider_thumbnail` for a gallery. The second call reads the header, checks the directory and decodes only the optional thumbnail. An absent thumbnail has no bearing on the validity of the full drawing. `SpiderDrawing::file` retains both the bytes and a map of immutable tile identities onto those bytes. Pass that file to a subsequent encode to preserve application extensions and allow reuse. Do not pair offsets from one file with the bytes of another.

For an actual save, [`Project::publish_spider`](../src/studio/project/spider_project.cpp) captures document data, metadata, preview, drawing key, target revision and previous file before launching a job. Finish a floating selection, text edit or geometry edit first. The worker checks the target against the captured bytes before replacing a file or a ZIP member. An unexpected revision leaves the external file alone. The editing thread consumes the result through `finish_cut`. Edits made while the worker was running retain their dirty state. The same save path handles a document with materialized imported pixels. A missing external source prevents publication.

## File layout

All container integers are little-endian. The [directory reader](../src/studio/media/spider_blocks.cpp) checks the header and all record extents before starting decompression. The signature is the eight bytes `SPIDER\r\n`. The header is 64 bytes.

| Offset | Type | Value |
| ---: | --- | --- |
| 0 | 8 bytes | Signature |
| 8 | u16, u16 | Format 1 and reserved zero |
| 12 | 3 × u32 | Header size 64, record size 48, sample tile side 256 |
| 24 | 3 × u64 | Entry count, directory offset 64, complete file length |
| 48 | u32 | CRC32 of the directory |
| 52 | u64 | Reserved zero |
| 60 | u32 | CRC32 of bytes 0 through 59 |

The directory follows the header. Entries have one-based identities. A parent of zero means a root entry. Every other parent must precede its child. Data follows in directory order. Round the end of each stored block up to a multiple of 16 bytes. The last aligned end must equal the declared length.

| Entry offset | Type | Meaning |
| ---: | --- | --- |
| 0 | four bytes | Record kind |
| 4 | u32 | 0 for raw bytes, 1 for a zlib stream |
| 8 | u64 | Parent entry |
| 16 | u64 | Type-specific ordinal, address or binding |
| 24 | u64 | Absolute payload offset |
| 32 | u64 | Decoded byte count, limited to the range of u32 |
| 40 | u32 | Stored byte count |
| 44 | u32 | CRC32 of uncompressed bytes |

```text
SPIDER
  META                               TREE
  LGHT?                                ├─ STYL?
  THMB?                                ├─ CACH?
  XTRA*                                ├─ GDAG* ─ MASK* ─ TILE*
                                       └─ LAYR+
                                            ├─ PDAG ─ MASK* ─ TILE*
                                            ├─ MTRL? ─ RSTR ─ TILE*
                                            ├─ VECT?
                                            └─ PLNE*
                                                 ├─ RSTR? ─ TILE*
                                                 └─ VECT?
```

The tree shows records emitted by the [drawing codec](../src/studio/media/spider.cpp). `?` marks an optional record, `*` a list, and `+` a nonempty list. Each file contains one `META` and one `TREE`. `META` carries the name, text encoding, color profile, expression color, animation paper, frame offsets and work time. `TREE` carries the native drawing header and current selection of layer. `STYL` stores shared appearance data, groups and mask descriptors. `VECT` carries family-specific bytes on the owning layer or plane. An opaque record retains its own payload. `MTRL` stores nine finite doubles for the placement transform and a separate source raster. Moving an image can thus keep off-page source pixels.

`LGHT` carries a MessagePack light table. `THMB` contains two u32 dimensions and straight RGBA8 pixels with at most 2048 samples on either axis. `CACH` holds the drawing preview. Extension clients use distinct nonzero `XTRA` keys. Unrecognized data belongs inside that extension mechanism. An unknown record kind, illegal parent, duplicated address, inconsistent length or unused required payload causes a format error. The decoder admits at most 1,048,576 entries and 8 GiB of total decoded record bytes. These are admission limits. The host also needs compressed storage, object overhead and render memory.

### One global tile size

The raster descriptor contains width and height in physical samples, depth, color order, sample pitch relative to the drawing, resolution, grid columns, grid rows and stored count. `RSTR` and `MASK` use the same 32-byte descriptor. A tile address is `y * columns + x`. A present tile contains its native bytes including edge padding. An absent address stays sparse.

```text
T = Raster::tile_side = 256
columns = ceil(width_in_samples / T)
rows    = ceil(height_in_samples / T)
logical tiles = columns × rows
```

Both 1-bit line families, `0x12000200` and `0x14002000`, can use pitch 8. A 256 × 256 drawing area then has 2048 × 2048 samples, 8 × 8 tiles and 8192 bytes per occupied tile. The side stays 256. Partial edges round up separately on each axis. An empty plane in that example has 64 logical addresses and zero payload tiles. [The storage tests](../tests/studio/spider.cpp) exercise the 255/256 seam, sparsity and a single-tile edit.

The writer parallelizes independent records, tries fast DEFLATE above 80 bytes and keeps a compressed result only when smaller. At a matching tile ordinal, the same immutable tile and length let the writer reuse a stream from the prior backing file. Unchanged bytes still have to be copied into the new file. The operation can simultaneously hold the previous file, the new file, live tiles and compression buffers. Cancellation stops work between tasks and records.

## Graph and mask identity

[`fx::Stack`](../include/retas/effect_stack.hpp) maps to a PhotoSpider `WorkflowDocument` with schema 7. Node 1 is `star.storage.rgba8` with a positive source binding and a `backdrop` flag. Further nodes are `star.fx.<key>` and each consumes the previous value. One output named `image` exposes the last node. The file persists operation names, typed parameters, opacity, enabled state and curve or gradient stops. A runtime `GraphContext` supplies a snapshot. The STAR host lowers this linear graph to its own RGBA8 passes. The document contains neither machine pointers nor shader programs.

A `PDAG` binds to its parent layer record. A `GDAG` binds to a persistent group ID. Mask index 0 denotes coverage for the owner. Positive indices identify one-based positions in the stack. A mask has its own enabled, inverted and source-link state. Its 8-bit tiles stay outside the graph payload. Use a new immutable raster when editing coverage. A reorder must move the mask and its link with the node. A linked source can be a drawing, layer or group. Changes resolve through [the mask dependency tracker](../src/studio/project/mask_links.cpp). A brush edit takes ownership of the coverage and detaches the source.

The catalog permits up to 128 nodes. A node has at most eight scalar fields. Curves and gradients require 2–64 stops in strictly increasing order within [0,1]. The reader verifies source bindings, operation names, parameter types, dimensions and ranges. `fx::change` validates the field and rejects nonfinite values. The CPU and device use the same [pass planner](../src/canvas/effect_plan.cpp).

## Rendering and invalidation

A `Word` packs red into bits 0–7, green into 8–15, blue into 16–23 and alpha into 24–31. Filter intermediates use straight RGBA8. Convert the drawing preview with `effect_input` before the stack and `effect_output` on return. Sampling filters accumulate premultiplied color so hidden RGB cannot bleed into edges. A node mixes its result with its input by opacity, then applies the node mask. A filter mask uses page coordinates even when the layer origin has moved. A layer mask uses the layer's own coordinates. Both can follow a live reference or hold painted coverage. For integer input channel `x`, opacity-adjusted result `z` and 8-bit coverage `m`, each channel uses

```text
m = inverted ? 255 - mask : mask
y = floor((x × (255 - m) + z × m + 127) / 255)
```

The layer mask applies after its stack. An adjustment uses layer opacity and coverage to mix its result back into the accumulated image. A texture node uses an overlay blend against the underlying image. Spatial operators and coverage that require the full page request the full composition before returning a dirty rectangle. This keeps neighboring bands and cropped views consistent.

- **CPU.** One mutable `fx::Host` belongs to one worker at a time. It owns three scratch buffers, two reusable buffers and a graph context. A nonzero source revision and an unchanged grid permit a checkpoint before the final node for grids up to 24 × 1024² samples. Keep the revision stable only while the source pixels remain identical. Zero disables reuse. `bytes()` reports buffer capacity and `reused()` counts reused nodes. `clear()` drops the retained state.
- **Editor.** [The filter editor](../src/studio/app/filter_editor.cpp) captures the session, drawing revision, layer identity or group ID, and a draft stack. It prepares a source with any independent backing, overlays, masks and histogram off the UI thread. The compositor accounts for clipped work before distributing disjoint color tiles of a large plane to workers. Each plane completes before the next begins. The upload path converts the preview directly to straight RGBA bytes with the same rounding as the CPU path. A newer edit cancels obsolete CPU work. The editor checks the revision before accepting a result. Apply records one transaction and keeps an exact preview visible until the drawing cache catches up. Cancel discards the draft.
- **Device.** [The device planner](../src/studio/render/effects_gpu.cpp) sends immutable image inputs and local kernels to spiderUI. It folds adjacent unmasked channel tables, preserves intermediate rounding and reuses the prefix before the expanded node when safe. Source, prefix, mask or resolution changes invalidate that prefix. A second plan samples the retained texture directly. Masks and stack order still define the result. Only the output draw performs display conversion.
- **Fallback.** An interacting clip group, a dependent adjustment, a histogram requested after other edits, unsupported device resources, active reference imagery or a failed device pipeline can require the CPU compositor. The application keeps one outstanding preview task and rejects results for a different owner. A task may need an entire page and a separate buffer per nested group. Local preview speed does not predict CPU export time.

## Compatibility and verification

[Native CLIP decoding](../src/studio/media/clip_adjust.cpp) maps brightness and contrast, levels, curves, HSL, color balance, inversion, posterization, threshold and gradient maps. It handles solid and gradient fill data, tone parameters, edge and watercolor borders, line extraction, layer color and texture synthesis. The native records and STAR overrides have separate lifetimes. Editable CLIP saves retain the source representation and the STAR attachment. The rendered interpretation of proprietary effects can differ in shape, rounding and texture. Verify representative files in the receiving application.

Run `retas_studio_effects`, `retas_studio_spider`, `retas_studio_appearance` and `retas_studio_output` for data, composition and interchange. Build the `retas_studio_effects_bench` test target explicitly. Use `retas_studio_effects_bench check` to compare device output with the CPU, `optics` for partial versus full repaints, and `all,48` for a 3507 × 2481 single-operator sweep. Each sample waits for GPU completion. The workbench option `--filter-interaction` measures pen motion, release and Apply separately on a populated scene. Use `--filter-matrix` with the workbench to drive the opacity control of every catalog entry. The `--filter-parameters` run selects each filter’s first numeric slider, or opacity when the effect has only discrete, curve or color controls. The `input` field names the selected control. Each run reports the first rendered frame separately, then measures 32 pen moves near the default after four warm-up moves. The editor caches the first spatial effect before opacity and coverage so moving that slider can reuse the fully rendered result. First preparation includes snapshot rendering and pipeline initialization. A GPU fence measures completion before the physical display presents a frame.
