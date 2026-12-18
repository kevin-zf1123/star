# Resolution Raster Contract

## 1. Scope & Ownership

`resolution_raster` resamples one raster for ImageResolution. It reads the source, returns an independently owned raster with the same depth, and never modifies source tile bytes. Depth 1 uses native mode 0 (block-local integer majority); every other depth uses native mode 1 (exact identity, Half/Quarter shortcuts, or continuous area tables).

`Document::change_image_resolution()` calls the same kernel for every raster plane of every admitted root, sharing one resource budget across the whole operation. The Document worker, its per-plane source rectangles, and the vector and Frame/Text handlers are described in the [Document Geometry Contract](document-geometry-contract.md). The caller of the standalone function owns the returned raster and decides whether to attach or persist it.

## 2. Data Layout & Memory

```cpp
Raster resolution_raster(const Raster& source,
                         Rect source_rectangle,
                         int width,
                         int height,
                         double dpi,
                         std::stop_token stop = {});
```

Admitted sources use a native normal offscreen profile: depths 1, 2, 8, and 16 with color order 0, depth 24 with order 4, and depths 32 and 64 with order 3. DPI must be finite and positive, and every tile key and backing must be a valid 256-by-256 block. Each present tile owns a full physical backing, including bytes outside the logical width and height. The output receives the requested dimensions and DPI.

Physical sample layouts, as the kernel reads them:

| Depth | Physical sample | Channels read |
|---|---|---|
| 1 | One MSB-first bit | Bit value |
| 2 | One MSB-first 2-bit code | Code 0 transparent, 2 white, 3 black; code 1 is undefined |
| 8 | One byte | Gray byte |
| 16 | `[alpha8, gray8]` | Gray and alpha; this is not a 16-bit coverage WORD |
| 24 | `B, G, R` bytes | Opaque RGB |
| 32 | `B, G, R, A` bytes | RGBA |
| 64 | Little-endian `B, G, R, A` WORDs | RGBA words |

The standalone function requires a source rectangle with positive extents and representable right and bottom edges. It clips that rectangle to the source's logical bounds; the clipped extent maps across the entire output, so clipping never adds padding. An empty intersection returns a valid empty sparse raster of the requested size. Inside the Document worker, a source extent that truncates to zero is accepted and produces that empty positive-size plane.

## 3. Execution & State Machine

```text
validate source, rectangle, output dimensions, DPI
  -> clip source rectangle
  -> charge source storage; reserve the complete output surface
  -> branch:
       clipped extent == output       -> identity copy
       depth 1                        -> mode 0 majority
       extent == 2x or 4x output      -> Half / Quarter shortcut
       otherwise                      -> general area tables
  -> allocate output tiles and write samples
  -> return the owned raster

invalid input / resource limit / cancellation / allocation failure
  -> throw; no partially built Raster escapes
```

The caller must prevent concurrent mutation through any mutable alias of `source.tiles` for the duration of the call. Cancellation is polled before work, during validation, table construction, and sampling. The returned raster does not alias the input's tile buffers.

## 4. Algorithms & Math

### 4.1 Identity

When the clipped extent equals the output dimensions, the kernel copies raw logical samples. A full-raster identity deep-copies each complete physical tile and keeps the sparse topology and all padding. A partial identity copies present samples and materializes missing partial blocks with the depth's default bytes. A complete, aligned 256-by-256 missing block stays absent at depths 1, 2, 8, and 32; the other depths materialize it. An unaligned 2-bit copy normalizes undefined code 1 to 0; an aligned copy keeps it.

### 4.2 Depth 1: mode 0 majority

Depth 1 resamples per 256-by-256 output block. For each output block, the kernel maps block edges into the source with signed 32-bit integer arithmetic, `relative * numerator / denominator` with truncating division; a product outside int32 rejects instead of wrapping. For each present source tile that intersects the mapped block, it maps the tile's portion back to destination pixels and walks each destination pixel's source cell. The cell includes at least one source row and column, so an enlarging map still samples a collapsed source cell.

A destination bit is set only when strictly more than half of its sampled source bits are set; a tie produces 0. Missing source tiles contribute nothing, and destination tiles are allocated only where present source tiles project.

### 4.3 Half and Quarter shortcuts

For an exact 2:1 or 4:1 reduction on both axes, the kernel visits each present source tile, truncates its intersection onto the destination grid, and sums the 2-by-2 or 4-by-4 raw channels for each destination sample. A right shift by 2 or 4 floors the average. A sample at a tile edge can read neighboring logical pixels, including absent sparse pixels.

The shortcut reads a missing tile as zero channels at every depth, including depth 24. For depth 2 it accumulates converted white RGB (code 2 reads as 255) and alpha (codes 2 and 3 read as 255), then writes code 0 when alpha is at most 127, code 3 when gray is below 127, and code 2 otherwise.

### 4.4 General area tables

All other dimensions use continuous rectangular pixel-area weights. Let the clipped source rectangle have width $S_w$ and height $S_h$, and the destination $D_w$ by $D_h$. The kernel steps each axis boundary by adding $S_w/D_w$ or $S_h/D_h$ in binary64, starting at zero; it does not compute boundaries as `index * step`. Each destination sample weights every overlapping source pixel by its horizontal and vertical overlap:

$$
v_{x,y,c}=\operatorname{clamp}_{[0,M]}\left(\operatorname{rtDouble2Int}\left(\frac{\sum_{i,j} w^x_{x,i}\,w^y_{y,j}\,p_{i,j,c}}{(S_w/D_w)(S_h/D_h)}\right)\right),
$$

where $M$ is 65535 at depth 64 and 255 otherwise. The kernel accumulates each source row in X order, then adds weighted rows in Y order, rounding every intermediate operation to binary64. `rtDouble2Int` quantizes to thousandths and rounds exact half ties toward zero; a negative or out-of-domain result rejects.

Depth-specific conversion around the accumulator:

- Depth 2 accumulates a black indicator (1 for code 3, else 0) multiplied by 255, plus alpha; the output is code 3 when the gray result is at least 127 and code 0 otherwise. The general and shortcut depth-2 mappings intentionally differ.
- Depth 8 writes the gray result.
- Depth 16 writes alpha to byte 0 and the weighted gray `(B + 4G + 2R) / 7` to byte 1.
- Depth 24 reads a missing tile as white `FF FF FF`.
- Depths 32 and 64 write all four channels without compositing alpha.

The general branch allocates the upper-left output tile first, then writes every output sample. Output tiles initialize to the depth's default bytes, so an all-sparse input can yield different tile presence by branch.

## 5. Limitations & Non-Goals

- Source and output dimensions must be positive and fit raw coordinates. Their pixel counts must fit the storage type.
- Specialty offscreens, palette conversion, other color orders, and compositing are outside this kernel.
- The kernel does not implement dialog validation, physical-dimension conversion, history, dirty state, or saving; the Document worker owns those steps.
- The function is a direct CPU operation, not an oracle or a fallback for an absent implementation.

The standalone function owns its own storage and visit counters. The Document worker instead shares one ledger and counter across all planes of an operation. Source storage, the complete output reservation including map-node overhead, and sampling tables are charged before output allocation, so a sparse result whose writes would touch few tiles can still be rejected. Exceeding a cap throws `std::length_error`; malformed or unsupported input throws an argument exception; int32 overflow in mode 0 throws `std::overflow_error`; cancellation throws; allocation errors propagate. Callers should keep the source raster until they accept the result.

Static anchors from PaintMan 6.6.0.0 and rcwCmn 6.5.8.0 include the host worker `sub_43DD50`, raster call `sub_63F940`, source-clipping virtual `0x10570B00`, area-table builder `0x10547870`, mode kernels `105581D0`, `1054CAF0`, and `1054E100`, and the Half/Quarter kernels `0x10559770`, `0x1055A0E0`, `0x1056A8F0`, and `0x1056B120`. Native mode, format, and unit background is in the page image geometry backend. The implementation is `include/retas/resolution_raster.hpp`, `src/canvas/raster/resolution_raster.cpp`, and `src/canvas/raster/resolution_raster_internal.hpp`; behavior tests are `tests/resolution_raster_contracts.cpp` and `tests/document_resolution_contracts.cpp`. The rebuild targets PaintMan 6.6.0; no original-runtime result is claimed.
