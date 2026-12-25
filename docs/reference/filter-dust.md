# Remove specks and fill small holes with Dust

[简体中文](../zh/reference/filter-dust.zh.md) · [Documentation](../README.md)

Use `DustMode::Opaque` to remove isolated ink, `Transparent` to fill enclosed holes, or `ExactColor` to replace small regions of one color. The [ordinary filter](../../include/retas/filters.hpp) and the [range tool](../../include/retas/filter_tools.hpp) share a scanline algorithm. They use different settings, targets and rules for Undo.

To remove a one-pixel speck, give the worker space on all four sides. The following C++23 example erases the center of a 5 × 5 raster. Restricting the work rectangle to that single pixel would leave it in place.

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(5, 5, 32, 100);
    image.set_pixel(2, 2, Pixel::rgba8(0, 0, 0));
    DustSettings dust{.mode = DustMode::Opaque, .size_px = 1, .use_millimeters = false};
    auto result = apply_filter(image, FilterKind::Dust, dust);
    return result.modified() && result.changed_pixels == 1 &&
           image.pixel(2, 2) == Pixel{} ? 0 : 1;
}
```

## Choose a target and size

| Entry | Target and units | Result |
| --- | --- | --- |
| `apply_filter` or `apply_filter_region` | Raster or current layer in `DocumentData`. Both fields must be valid, 0–20,000 px and finite 0–1,000 mm | `FilterResult`. A completed nonempty scan is `Applied` even with identical bytes and tiles. Empty clipped bounds give `Unchanged` |
| `Document::apply_dust_filter` | Marked planes under the [document selection rules](filter-application.md). Same `DustSettings` | Ordinary document history. Empty mapped work yields `WorkerFailed` |
| `apply_filter_tool` with `FilterToolKind::Dust` | Layer-local range and optional masks. `FilterToolSettings::dust_type` is 0, 1 or 2 in the order above. Validate the selected unit, 1–20 px or finite 0.1–2 mm | `FillResult`, with history left to the caller |
| `Document::apply_dust_tool` | Same tool parameters on settled artwork | Records one region edit when a fill reports `performed` |

Both size conversions use the plane's DPI. Pixel size uses `trunc0((double(size_px) / layerDPI) * planeDPI)`. A standalone raster supplies its DPI for both. At layer DPI 400 and plane DPI 150, 5 px becomes 1 px. Metric size uses [RT rounding](../../include/retas/numeric.hpp) on `(size_mm * planeDPI) * 0x1.42850a142850ap-5`. The ordinary filter saturates to 0–20,000. The tool rejects nonfinite conversions or values above `INT32_MAX/2`. A zero result still runs discovery.

The [tool](../../src/filters/filter_tools.cpp) needs a decoded, visible, operable layer and a current plane outside opacity mode 4. At least one marked visible raster plane must have `common.flags[0] != 1`. Once admitted, the tool visits every eligible marked visible raster plane in stored order, including busy planes. An unmarked current plane stays out. Each plane's Common and raster DPI must match.

For a plane in family `0x12100001`, the first sibling in `0x11110002` supplies a companion mask if visible. A hidden first match ends the search. Its opaque pixels block seeds and neighbor votes at the same coordinates using white as transparent. The companion cursor resets on each row. A neighbor probe can affect the next seed test, which is followed by another check at the actual seed.

## Determine what counts as transparent

| Depth | Ordinary | White-key mode 5 |
| --- | --- | --- |
| 1, 8 | Raw zero | Raw zero |
| 2 | Code 0 | Any code except 3 |
| 16 | Alpha byte zero | Alpha byte zero |
| 24 | Every stored sample is opaque | Exact white BGR |
| 32, 64 | Alpha zero | Alpha zero or exact white RGB |

Above depth 1, Opaque and Transparent start with a one-bit cache of opaque samples on present source tiles in the work area. At depth 1 and in ExactColor the worker reads the raster directly. ExactColor compares raw values at depths 1 and 8. At RGBA depths all zero-alpha colors compare equal regardless of hidden RGB. Mode 5 also groups white with zero alpha on RGBA32. RGBA64 keeps opaque white separate. At depths 2, 16 and 24 the equality test always returns false, so a flood can probe the whole page.

## Trace one component

The [Dust worker](../../src/filters/filter_dust.cpp) processes tiles by row, then pixels by row within each tile. A completely missing source has no seed. A narrow selection can still require page-sized bitmaps, a stack of spans and a table of color counts.

1. Start a scanline flood at each eligible unvisited seed. Process spans last-in, first-out. The first probe of a tile freezes its comparison bits for this flood. Lookahead and source reads can allocate missing tiles before the worker checks component size. Out-of-range bitmap reads return zero.
2. Export only bits within the rectangle reported by the span endpoints. It can differ from the tight bounds of the discovered pixels on a one-row image. Mark those bits visited before any size check. Visited bits suppress future seeds but allow a later flood to cross them.
3. Require both reported dimensions to be at most the converted size and every edge strictly inside the work rectangle. Apply masks to qualifying components before voting. Excluded points can now serve as neighbors.
4. Fill the remaining component and restore the source cursor at the seed. Even rejected attempts can allocate source storage. Opaque payloads can allocate missing destination tiles. Transparent payloads skip missing tiles.

### Map a mask onto the component

For the document filter, translate the selection by `selection.origin - layer.origin`, scale each edge by `planeDPI / layerDPI`, truncate toward zero and clip to the plane. State 0 uses the actual carrier page and retains the origin offset. States 1–4 use stored bounds. States 3 and 4 clean the component with the original bitmap. The request uses `layerDPI / planeDPI`, the replicated cell uses `planeDPI / carrierDPI`, and the mask offset is `layer.origin - selection.origin`.

The range tool accepts layer coordinates directly. It scales the range edges by `planeDPI / layerDPI`. A raw mask must have the layer's dimensions. The tool applies it first and then applies any projected `RasterSelection` with its offset. Both use `planeDPI / layerDPI` for the cells. Keep the borrowed masks immutable for the duration of the call.

For either path, skip cleanup when the cell ratio is below 1. Otherwise let k be its integer part, O the mask offset, and B the reported bounds. Compute the following using half-open rectangles and division toward zero.

```text
delta = -k * O
request = trunc0_edges(B * (layerDPI / planeDPI)) + O
extend request by 1 on the right and bottom
Q = intersect(request, trunc0_edges((targetPage - delta) / k))
```

For each zero bit (u, v) in Q inside the mask page, clear the k × k cell starting at `delta + k*(u,v)`, clipped to the component and target. For k = 2 and zero offset, bit (1, 2) clears columns 2–3 and rows 4–5. Missing mask tiles read as zero inside the page. Points outside the page keep their membership. The worker checks whole component tiles touched by `delta + k*Q` and drops empty ones, even when the bitmap covers only part of the request.

### Resolve competing neighbors

Opaque uses the depth's clear value. At depth 1, Transparent writes 1 and ExactColor flips the seed bit. For other replacements visit each remaining component point by row and test left, right, up and down. Each external edge contributes a vote. A neighbor can vote more than once. No votes means no fill. If every key is ineligible, use the clear value.

The highest count wins. Ties favor the lowest unsigned key with R in the low lane, followed by G, B and A. Byte keys require nonzero alpha. Word keys require the high byte of green to be nonzero, so a transparent color can win. In a byte image, two opaque red and two opaque blue votes choose red. In a word image both pure colors have zero green and fail the test. ExactColor on RGBA32 in mode 5 clears white neighbor alpha before voting.

For low-depth output compute `gray=(R+4*G+2*B)/7` with integer division. Depth 2 writes 0 below alpha 128, otherwise 2 for gray ≥ 127 or 3 for darker pixels. Depth 8 writes `((255-gray)*(alpha+1)) >> 8`. Depth 16 stores alpha then gray. Depth 24 stores BGR. RGBA64 keeps all four word channels.

## Decide whether a tool edit has history

`changed_pixels` counts final raw differences, including RGB24 samples that acquired opaque white storage. `changed` follows this count. `storage_changed` reports new tiles. A fill can set `performed` even when it writes the same value. A probe can create tiles with `performed` false.

The [Document tool method](../../src/document/document.cpp) binds the clipped work rectangle of every consumed plane, including empty intersections. If any plane reports `performed`, the history item contains all bound planes. Otherwise a successful edit can still publish tiles, set dirty flags and advance `state_generation` while preserving Undo and Redo. The returned dirty rectangle covers the union of mapped damage, with one added to each right and bottom edge before merging and one more on every side afterward. Without a fill, dirty retains the requested range.

See [component and voting examples](../../tests/filter_dust_contracts.cpp), [tool masks](../../tests/filter_dust_tool_contracts.cpp), [document targets](../../tests/filter_dust_document_contracts.cpp), [preview acceptance](../../tests/filter_dust_preview_contracts.cpp) and [region replay](../../tests/filter_dust_history_contracts.cpp).
