# Check image size, memory and work limits

[简体中文](../zh/reference/capacity.zh.md) · [Documentation](../README.md)

A blank page 20,000 pixels across can have no allocated tiles. A small crop can still require a large temporary buffer if a tool needs the whole source. Check logical dimensions, storage and the work of the operation separately.

## Choose the right limit

[`retas::capacity`](../../include/retas/capacity.hpp) names the ranges the core can represent. Each command also checks its own input format and supported values. For example, the [Image Size command](canvas-geometry.md) accepts a narrower range than the document coordinate type.

| Constant | Limit | What to count |
| --- | --- | --- |
| `extent` | `INT32_MAX / 16` | One dimension in pixels when coordinates use signed sixteenths |
| `pixels` | `bytes / sizeof(std::uint64_t)` | Logical pixels in a surface checked at eight bytes per sample |
| `bytes` | `PTRDIFF_MAX` | Byte offsets and sizes for contiguous storage |
| `counter` | `UINT64_MAX` | Accumulated work, such as repeated visits to the same pixels |
| `count` | `INT32_MAX` | Signed record counts |
| `section` | `UINT32_MAX` | Length of a 32-bit archive section |

Check the remaining space before multiplying. This example covers the payload of 32-bit raster tiles. A real resize also accounts for the raster objects and each tile's bookkeeping.

```cpp
#include <retas/capacity.hpp>
#include <cstdint>

constexpr bool fits(std::uint64_t used, std::uint64_t count, std::uint64_t bytes_each) {
    constexpr auto limit = retas::capacity::bytes;
    return used <= limit && (count == 0 || bytes_each <= (limit - used) / count);
}

constexpr auto tile = 256u * 256u * 4u;
static_assert(fits(retas::capacity::bytes - tile, 1, tile));
static_assert(!fits(retas::capacity::bytes - tile, 2, tile));
```

A caller can impose a smaller budget. Passing the arithmetic checks still leaves the actual allocation to the allocator. For archive input, check the remaining bytes and field widths as well. A short record cannot supply a valid count just because that count fits in an integer. See [CEL and DGA files](file-io.md) and [exposure sheets](exposure-sheets.md).

## Estimate a resize

A 256 × 1 row fits one 256 × 256 tile. A 257 × 1 row needs two. At 32 bits per pixel those two complete buffers occupy 512 KiB. [Resampling](resampling.md) checks the padded destination even if the selected rectangle misses the source and the result stays sparse. On an 8× line plane the same page area spans eight times as many samples per axis. Use the plane's bit depth to calculate bytes.

Work depends on the sampling rule. Resizing a 4 × 1 source to 1 × 4 by area visits all four inputs for each output and writes each result once. The total is 20 visits. If several planes share a counter, charge those visits against the remainder after earlier planes.

## Diagnose a rejection

- Check the [raster cases](../../tests/resolution_raster_contracts.cpp) for clipped output, padded storage and repeated source visits. The 1-bit mapping also checks signed products. Reducing a 65,536-wide row to 32,768 can overflow that calculation with very little data allocated.
- Check the [document cases](../../tests/document_resolution_contracts.cpp) when a dimension or a DPI conversion fails. Preparation happens on a candidate. Failure leaves the drawing and both undo directions intact. A caller can retry with corrected dimensions.
- Check [Studio memory use](../architecture.md#costs-and-failure-handling) when the drawing opens but memory grows. The preview target controls cached images. Documents, undo records, save snapshots and GPU resources can remain live after an image is evicted.
