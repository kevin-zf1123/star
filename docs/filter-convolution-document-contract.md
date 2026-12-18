# Fixed convolution Document drivers

## Interface and ownership

```cpp
FilterDriverResult Document::apply_fixed_convolution_filter(FilterKind,
    std::stop_token = {}, const std::string& label = "Fixed filter");
```

The method accepts `SharpSoft`, `SharpHard`, `BlurSoft` and `BlurHard`, with `std::monostate` settings. It uses the [shared immutable capture and typed history protocol](filter-gaussian-document-contract.md). Preview copies share one token; the caller serializes access, joins computation before acceptance and keeps the originating Document alive. Each run starts from its frozen baseline, and successful acceptance consumes all aliases.

Query admits the five A5 owner families `10000100/10000400/11000800/11001000/18004000`, a visible owner, a valid current child and at least one visible marked operable child. Current mode4 is allowed. Actual raster execution accepts the four families excluding `10000400`; commands handle that remaining family without executing a fixed filter. The raster convenience API rejects it. The secondary Dust families, including Shape `14002000`, do not satisfy this query.

The owner must be marked, visible and operable for execution. Current mode4 executes its visible current child alone; other modes visit visible marked children in saved order, including an individually busy child admitted through another child. Before these gates, an ordinary run with a cleared selection binds every child's full page. Other selection states derive and clip a common window with child0: a nonempty result binds every child, including children whose individual clipped window is empty, while an empty result skips all bindings. Cached computation performs no prebinding. Common/raster dimensions and depth match; owner Common, child Common, raster and carrier DPI remain independent positive finite values.

## Computation, copyback and backing

`6579F0` creates a temporary with matching actual depth, dimensions and raster DPI, then copies the entire source, including physical padding and sparse topology. It calls `651C30(source,temp,preset,mode4)` and preserves that worker's Boolean. When computation succeeds it invokes `656980(plane,temp)` and ignores the copyback Boolean.

| Source depth | Computation | Final source topology on normal completion |
| --- | --- | --- |
| 1/2/8/16 | Successful identity branch; copyback refuses before locks | Exact original tiles and bytes |
| 24 | Successful identity branch; copyback locks entry00 before selection | Original tiles plus `(0,0)`, initialized with white BGR |
| 32/64 | Full-page convolution before selection | Every logical tile, including with empty selected rectangle or zero mask |

RGBA computation uses writable locks initially positioned at `(-1,-1)`. Every valid source sample moves the source cursor before reading; every output moves the temporary cursor before writing. Those movements materialize all logical source and temporary blocks. Missing RGBA backing contains white RGB and zero alpha throughout its physical padding. Existing source padding remains unchanged; computation and copyback touch logical samples only. Unlock performs no Optimize.

The four3×3 kernels are:

| Preset | Row-major coefficients | Divisor |
| --- | --- | --- |
| SharpSoft | `1,-12,1,-12,144,-12,1,-12,1` | 100 |
| SharpHard | `0,-1,0,-1,6,-1,0,-1,0` | 2 |
| BlurSoft | `0,1,0,1,4,1,0,1,0` | 8 |
| BlurHard | `1,2,1,2,4,2,1,2,1` | 16 |

Source coordinates clamp independently to page edges. Each stored component uses signed weighted summation, division toward zero and clamping to255 or65535. Mode4 convolves alpha alone and preserves stored RGB; other modes convolve complete RGBA, including RGB under alpha0. Mode5 adds no white-key test. WORD getters consume complete WORD channels. The temporary retains immutable source values across output writes.

Only final copyback uses selection. States0/1 copy the whole actual page. States2–4 first intersect the stored bbox plus `delta=selection.origin-owner.origin` with the raw raster page. An empty intersection makes copyback false, while the wrapper remains successful and preserves all source read materialization. Otherwise each center tests `q=trunc0(pixel*owner.CommonDPI/child.CommonDPI)` against that raw rectangle. States3/4 also test the actual original carrier bit at `q-delta`. Raster/carrier DPI and child origins add no mapping. The full-page computation remains independent of these gates.

RGB24 copyback uses an identity fourth-byte copy with stride3. The rebuild retains owned neighboring bytes and padding without executing the identity write. An actually admitted last physical sample whose fourth byte lies outside the tile rejects the whole modern candidate; an excluded sample is safe. Unselected missing non00 RGB24 tiles remain absent.

## Publication, history and limits

Every normally completed canonical worker reports success, including a low-depth identity, empty final rectangle, zero mask or identical result. It records Applied typed history and updates the existing command repeat backend. Ordinary prebinding uses child0's mapped common window; cached acceptance maps each child's own window and skips empty bindings. Replay affects those windows only. An empty-window history item can leave full-page source materialization intact after Undo. Dirty latches from actual bindings remain until Save.

Modern invalid input, unsafe physical access, allocation failure, cancellation, stale acceptance and resource exhaustion preserve all live content and history, including earlier private siblings. Shared capture, source/temporary tiles and history use shared storage and work counters. RGBA full computation charges64 units per logical pixel plus physical allocations/clones and tile visits. RGB24 empty-copyback paths skip an unused sample scan; low depths consume no pixel convolution. The Raster/DocumentData adapters retain their [separate low-depth contract](filter-convolution-low-contract.md) and existing public high-depth region policy.

## Evidence and checks

The static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan provides coefficients in `651B40`, computation in `651C30` at983919–985006, wrapper `6579F0` at994053–994401 and copyback `656980` at992502–993308. Mode4's scalar setters are at984258–984271 and984729–984745. `61F920` at899206–899265 supplies inverse Common-DPI points. rcwCmn sets writable lock state at166633–166643, allocates on valid MoveCursor at149637–149650 and149279–149338, and defines full-block typed clears at144279–144345 and144489–144565. CopyAll preserves physical bytes at171231–171278.

`filter_convolution_document_contracts.cpp` checks four independent impulse kernels at both RGBA depths, alpha-only mode4, all seven depths, full-page read materialization, empty/zero-mask success, padding, inverse-DPI masks, marked siblings, ordinary/cached history windows, allocation refusal, cancellation and cumulative limits. Existing low-depth tests cover the separate Raster adapter. Original execution, arbitrary x87 state, runtime pixel goldens, other versions, UI/UX, Windows and physical input remain outside this evidence.
