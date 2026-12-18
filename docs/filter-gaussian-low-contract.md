# Gaussian low-depth filter contract

## Interfaces and ownership

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect, const FilterExecutionOptions& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
FilterResult apply_gaussian_filter(DocumentData&, const GaussianBlurSettings&,
    const std::optional<Rect>& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
```

Ordinary `FilterKind::GaussianBlur` accepts canonical depths 1/2/8/16/24 through these core entries. Color order is 0 below RGB24 and 4 for RGB24. The worker preserves existing physical content and implements the native final-copy allocation profile. The [RGBA Gaussian kernel](filter-selection-contract.md) remains a separate path. Active BLUR tools retain their own admission, performed result and low-depth no-op behavior.

The rebuild API accepts finite `size_mm` in 0..1000 and `size_px` in 0..20000, validating both fields. Radius is `(resolution*size_mm)*0x1.42850a142850ap-5` or `size_px` according to `use_millimeters`. The effective radius must be finite and at most `INT_MAX/2-1`, before the native support conversion and cap. These are modern bounded API policies; the original dialog configures 0.1..20 mm and 1..100 pixels, while its registry loader performs no clamp. Radius zero still follows the final-copy profile.

The worker retains immutable source backing, stages new tiles and publishes once. Invalid input, cancellation, allocation failure and resource rejection preserve all input bytes and pointers. The `DocumentData` adapter processes only the current visible plane of an admitted visible raster owner. It marks `pixels_changed` when backing changes, including `Applied/0`. Other siblings remain unconsumed. `Document::transact` supplies history using `modified()`.

## Final-copy footprint

Raster work bounds use target-local coordinates. Document bounds translate by the owner layer origin; child Common origins add no translation. Selected `DocumentData` adapter execution requires matching document, owner, plane Common and raster DPI. The core caller supplies the menu work rectangle; native carrier/page construction is described in the [selection contract](filter-selection-contract.md).

The public entry clips work bounds to the target. Empty clipped bounds return `Unchanged` before allocation. For a nonempty half-open rectangle `[L,T,R,B)`, the native final copy has this footprint:

```text
floor256(v) = floor(v/256)*256
ceil256(v)  = ceil(v/256)*256
C = [floor256(L)-256, floor256(T)-256,
     ceil256(R),     ceil256(B)] intersect [0,W) x [0,H)
```

The margin is one tile on the left and top. Radius, alpha, opacity mode 4/5 and actual selection mask bits do not change low-depth copyback. Mask holes, zero masks and mask extents therefore do not limit its backing allocation. Existing samples, raw 2-bit code 1 and physical padding remain byte-identical; existing backing pointers are retained. RGB24 has no fourth-byte sample access and admits the final physical sample.

| Depth | Missing tiles materialized by the final copy |
| --- | --- |
| 1/2/8 | Partial page-edge tiles intersecting `C`: the right column when `W%256 != 0`, or the bottom row when `H%256 != 0` |
| 16/24 | Every tile intersecting `C` |
| 1/2 extra tail | Tile `(W/256,C.bottom/256)` when `W%256 != 0`, `C.right == W` and `C.bottom < H` |

The extra bit-packed tail comes from a normal `NextY` after the last copied row. A right-edge piece narrower than one byte still takes that path. Existing tail backing is retained without a clear or pixel write. Copy8 moves its cursor separately for each row and produces no such tail.

New complete physical backing is all zero at depths 1/2/8/16 and all 255 at depth 24. For a missing 769 by 769 source and work bounds `{768,300,1,1}`, `C=[512,0,769,512]`:

```text
1/2:   {(3,0),(3,1),(3,2)}
8:     {(3,0),(3,1)}
16/24: {(2,0),(3,0),(2,1),(3,1)}
```

These sets also hold with a zero mask or mode 4/5. Whole-image execution on a missing 512 by 512 raster allocates no blocks at 1/2/8 bits and all four blocks at 16/24 bits. The native operation can return success with no stored change; the core reports `Unchanged` in that case.

## Publication, limits and evidence

Any new backing returns `Applied`. `changed_pixels` is zero for zero-filled low depths. RGB24 counts the logical area of each newly allocated opaque-white tile, including pixels outside the work bounds. This count is a rebuild convention; the native entry returns a Boolean. Execution retains backing. Undo/Redo restore complete topology; canonical CEL/DGA saving independently applies [native Optimize](native-storage-contract.md), which removes zero-filled coverage backing and retains white RGB24.

Admission requires positive finite DPI, positive dimensions in the raw coordinate range, a representable area, in-range tile keys and exact backing sizes. Validation precedes empty-bounds handling. The operation checks cumulative storage and work for overflow. Work covers validation, footprint tile visits and 65,536 units per new tile; storage covers retained backing, map overhead and new complete tiles. The worker directly computes observable final backing instead of allocating the native discarded convolution scratch. These limits and atomic failure behavior are rebuild policies.

Static targets are PaintMan 6.6.0.0 x86 and rcwCmn 6.5.8.0. PaintMan routes command 40109 and repeat 13A2 through constructor `658F80`, execute `65C0A0`, initializer `658650`, passes `65A590`/`659120` and copyback `6583B0`. Constructor padding is 256 and its alternate-pass flag is zero. Initialization copies original data into `this+2C`; low-depth convolution writes a different scratch image, leaving that final-copy source unchanged. `6583B0` copies from its `(256,256)` with mode 1 into the one-sided footprint above.

Native state 0 uses the carrier plane-0 rectangle mapped by `455CD0` and `61F770`; states 1/2/3/4 intersect it with the stored bbox plus selection-origin minus owner-origin. States 3/4 select the mask branch, which does not gate low-depth final Copy. Empty nonzero-state intersection returns false before initialization. The normal execute tail ignores the lower Boolean and returns true. The core retains explicit work bounds, same-DPI selection admission, transactional publication and empty-target-intersection no-op policy.

rcwCmn establishes complete-missing skip and partial-edge clear in Copy1/2/8, mode-1 missing allocation in CommonCopy16/24, and the final `NextY` in Copy1 at `10571DD4` and Copy2 at `105728EB`. Typed `ClearBlock` supplies the complete new tile values. The source is read-only during scratch preparation; scratch cursor movement does not allocate original top-left backing.

`tests/filter_gaussian_low_contracts.cpp` covers independent footprint literals, zero and large radii, modes and masks, partial bit widths, existing raw bytes and padding, RGB24 final samples, malformed input, limits, cancellation, allocation failure, active-plane Document publication, BLUR isolation, history and canonical CEL save/reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_gaussian_low_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_filter_unsharp_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_gaussian_low|filter|filter_selection|filter_tool|filter_unsharp|document_history|native_cel_interop)_contracts$'
```

This contract covers core execution and static recovery. The [ordinary Gaussian Document driver](filter-gaussian-document-contract.md) supports all seven depths, native marked traversal, selected mixed DPI, exceptional state0 copy bounds and typed ordinary/cached history. The `DocumentData` adapter retains its explicit-bounds/current-plane policy. Sampled previews, noncanonical clear values and original runtime pixels are separate capabilities. Other original versions, Windows and physical input remain unverified.
