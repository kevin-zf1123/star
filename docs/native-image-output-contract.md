# Native Image Output Contract

## 1. Scope & Ownership

Native image output renders a whole document the way PaintMan's document output request does: standard image export (request `0x322`), the plain CEL preview (request `0x61`), and the quality preview (request `0x361`). The private renderer `render_native_line_document()` builds one document-sized surface, sends each owner's pixels to a typed root terminal, and finishes with one normalization or background resolve.

The path covers documents whose remaining owners are ordinary Line owners (Line `0x22100000`, Vert-Line `0x24400000`, Temp `0x20000200`), General raster owners (`0x10000100` with ordinary planes `0x10000001`), Paint/Select owners (`0x21200000`/`0x20800000`), supported Adjust owners (`0x40000200`), and prepared ordinary Text/Indication owners. Adjust prepares per-owner BYTE tables under the [Adjust rendering contract](adjust-render-contract.md). Any other family or unsupported metadata returns no result, and the caller uses the complete legacy `DocumentData` composite for the whole document, unless partial-density or image-only static Text requires the native whole-document terminal and therefore refuses the fallback; the two paths never mix inside one document. Malformed admitted sources and resource refusals throw instead of falling back.

The [optional core font backend](text-font-backend-contract.md) prepares Text/Indication with owner density0..100 as independent glyph and leader masks: ordinary display geometry is plane-local, while `prepare_image` also admits finite positive mixed child DPI with absolute origins bound to raw owner XY. Owner DPI may be any finite positive value and does not scale Text geometry. The native path applies both masks directly, glyph then leader, without child modifiers, owner mode, Adjust lookup or the root copy flag. Its saved-child counts and final normalization still apply. Image traversal continues below Text owner mode2/4, while ordinary Preview stops. At density100 the legacy fallback can still consume the opaque merged adapter. [Raster Export](raster-export-contract.md#text-mask-materialization) uses its independent mask preparation and overwrite contract.

Three other rendering paths stay separate: the legacy `DocumentData` composite, the Preview normal display cache, and the public transient vector geometry APIs. They retain their own terminals and consume the shared owner table plan where applicable. See the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md) for owner display caches.

```text
prepare Adjust tables from the full saved owner stack
  -> filter excluded families
  -> admit every owner (hidden owners and planes included), charge budgets
  -> background: reverse scan of visible background-family owners
  -> fast-copy decision: one visible owner, one saved plane, no background
  -> owners in reverse order:
       Line/Paint owner -> temporary surface at target depth -> root terminal
       General owner -> each saved plane in reverse -> per-depth leaf -> root terminal
       Text owner    -> each saved child in reverse -> glyph then leader mode1
  -> finish: background resolve | PC53 normalization | nothing (fast copy)
```

## 2. Data Layout & Memory

```cpp
enum class LineDocumentOutput { StandardImage, PlainPreview, QualityPreview };

// Private. Nullopt: outside the certified family/metadata domain.
std::optional<Raster> render_native_line_document(
    const DocumentData&, int target_depth /* 32 or 64 */,
    LineDocumentOutput, std::stop_token = {},
    StoredLineCacheCosts* operation_ledger = nullptr);

// Public entry points that try the native path first.
Raster render_retas_image_base(const DocumentData& document);
Raster render_retas_image_base(const DocumentData& document, int target_depth);
```

| Purpose | Native request | Excluded families | Line/Paint sampling | Background when none is found |
|---|---|---|---|---|
| `StandardImage` | `0x322` | Selection `0x10008000`, shadow `0x10040000` | Fractional 4x | None (root copy/normalization rule) |
| `PlainPreview` | `0x61` | Selection `0x10008000` | Plain 1x | White |
| `QualityPreview` | `0x361` | Selection `0x10008000` | Fractional 4x | White |

The native requests produce 32-bit output. An explicit 64-bit target is a supported target-format extension of the same kernels; the native requests do not select 64 bits by themselves. The quality-preview policy is runnable, but no preference or record consumer selects it.

The root surface is a `Raster` of the document size at the target depth. Its tiles start as transparent white. Pixel values below use the target maximum $M$: 255 for target 32 and 65535 for target 64.

### Admitted owners

| Owner | Requirements |
|---|---|
| Line, Vert-Line, Temp | `Common.depth` 32 or 64; opacity 0..100 with mode 1; finite positive actual owner DPI. For fixed-color owners see the DGA exception below. |
| Paint/Select | Owner depth 32 or 64, density 0..100, modes 1..5, positive finite DPI, bounded positive owner dimensions, raw XY within $\pm65536$, and a representable child count. Empty owners are admitted. The complete LC/Face graph, materials and hidden children must pass direct-render validation. |
| General `0x10000100` | `Common.depth` any of 1, 2, 8, 16, 24, 32, 64; opacity 0..100 with mode 1 or 2; parent fixed flag allowed and ignored; document DPI and a representable plane count |
| Text/Indication `0x40000800`/`0x48040800` | Nonopaque ordinary Text children with prepared independent masks, no raster carrier, child=document DPI for ordinary caches or finite positive child DPI for image-only caches, owner density0..100 and finite positive owner DPI; checked signed32 addition/projection and valid raw owner origin. Owner mode/depth/fixed and carrier dimensions do not select the terminal; a zero-child owner still counts. |
| General planes | Family `0x10000001`; opacity mode 1..5; positive finite `Common.resolution`; live raster matches the plane's width, height, depth, and DPI, uses the canonical color order (0 for depths 1/2/8/16, 4 for 24, 3 for 32/64), and has valid tile keys and backing |
| Line/General owners | Nonempty plane list; owner XY within $\pm65536$ |

For DGA, a typed origin frame (`0x40001000` with only nonopaque, non-raster `0x40001008` children) carries layout metadata. It stays in the source stack for Adjust scope and supplies no image pixels. A correction owner (`0x24400000`) may retain its fixed-color bit while hidden, or when visible at depth 32 with ordinary Vert children. The background scan uses the owner color. Child ink keeps its own color and participates at the layer’s density. A visible shadow may appear in the embedded preview even when the standard image excludes it.

Line/Vert/Temp direct contexts use `b64(b64(ownerDPI/targetDPI)*16)` and the staged owner-translation matrix/inverse described in the [coordinate contract](vector-coordinate-topology-contract.md#display-and-image-consumers).

Owner XY places the source before document clipping. Plane XY, owner width and height, and plane opacity do not clip or scale these paths. A General owner's actual plane raster, not its saved Common dimensions or depth, selects the leaf. Parent fixed metadata (`flags[4]`, `Common.color`) never enters the General material packet; child fixed metadata does.

## 3. Execution & State Machine

### 3.1 Traversal

Owners are visited in reverse saved order; hidden owners are admitted but not drawn. A General owner sends each visible saved plane, in reverse order, directly to the root terminal; planes are not precomposed into an owner raster. A Line owner first renders its visible planes into a temporary surface at the target depth, then sends that surface through the root terminal once with the owner's density.

### 3.2 Background and fast copy

The root scans visible owners in reverse for the first owner whose family has bit `0x04000000` set, such as Vert-Line `0x24400000`. That owner's `Common.color` RGB becomes the background; its alpha is ignored, and the family bit selects the owner even when its fixed flag is clear. The previews fall back to white when no owner qualifies.

The fast-copy rule applies when no background exists, exactly one drawable owner is visible, and that owner has exactly one saved plane, counting hidden planes. Adjust owners are excluded from this count; identity table presence still preserves copy. Then copy-aware terminals copy source pixels, and final normalization is skipped. Text always uses its mode1 composition leaf, so its single-owner/child output retains raw complement RGB even though the root skips normalization. Owners and planes count toward this rule even when they draw nothing: a zero-density owner, a plane whose depth takes a default skip, or a hidden saved plane can each suppress fast copy and change the normalized result.

### 3.3 Finish

With a background $B$, a pixel with zero alpha becomes $B$ at full alpha; otherwise each channel becomes $\max(0, C - ((M+1-A)(M-B) \gg \text{bits}))$ with full alpha, where bits is 8 or 16. Without a background and without fast copy, pixels with alpha strictly between 0 and $M$ are normalized once:

$$
C' = \operatorname{trunc}\!\left(M - \mathrm{f64}\!\left((M - C)\,M \cdot \mathrm{f64}(1/A)\right)\right),
$$

using a binary64 reciprocal, multiply, and subtract (the PC53 sequence). Alpha is unchanged.

### 3.4 Integration

`render_retas_image_base()` tries the native path on the complete saved stack before the legacy staged unrendered-content predicate. The native request filters selection and shadow for drawing after preparing the full Adjust plan. The fallback retains inert slots for those excluded owners so that they still consume a one-owner restore. The production CLI `render` command delegates to it: an excluded opaque selection or shadow no longer blocks PNG export, while other unsupported opaque content or an invalid source still refuses before the output file is replaced. The separate [`raster-export` consumer](raster-export-contract.md) builds a fresh document first, applying its category, geometry and staged materialization policies before saving CEL/DGA.

Canonical CEL save generates the native plain preview before the generic unrendered-content predicate and writes the existing thumbnail bundle. If the native attempt rejects the source with `FormatError` or `invalid_argument`, the save keeps the existing saved preview and source bytes and does not retry that source through the legacy composite. Allocation and length errors propagate, and thumbnail encoding errors are outside this policy. Storage Optimize validates canonical storage before the attempt, so a tile Optimize deletes is missing from the preview source; see the [Native Storage Optimize Contract](native-storage-contract.md). ExactRaw saving is unchanged.

## 4. Algorithms & Math

### 4.1 Density

Owner density is `rtMulDiv(M, percent, 100)`. For integer percents the exact reference is $\lfloor (M p + 49)/100 \rfloor$, so half ties go toward zero: 50% gives $D_8 = 127$ and $D_{16} = 32767$. Density is computed once per plane, outside pixel loops. Same-DPI planes of a mode 2 General owner use 100%.

On a 64-bit target, a General plane with its fixed flag set uses $D_{16} \mathbin{|} A_{\text{fixed}}$, where $A_{\text{fixed}}$ is the plane `Common.color` alpha WORD. This is a bitwise OR, neither a maximum nor a product: owner 25% ($D_{16}$ `0x4000`) with fixed alpha `0x8000` gives `0xC000`; owner 50% (`0x7FFF`) gives `0xFFFF`; owner 51% (`0x828F`) gives `0x828F`, lower than at 50%. A 32-bit target uses $D_8$ only. A zero-density owner is still admitted and rendered because its fixed alpha can supply nonzero density.

### 4.2 Root terminal

The normal terminal composes a source $(C_s, A_s)$ behind the cache $(C_d, A_d)$ in target precision:

```cpp
// Preconditions: values already converted to target precision M.
if (As == 0 || Ad == M) return d;          // nothing to add / already opaque
if (Ad == 0 && As == M) return s;          // direct copy
const auto w = (M - Ad) * As / M;          // floor
C = max(0, Cd - (M - Cs) * w / M);         // floor, per channel
A = M - (M - As) * (M - Ad) / M;           // floor, i.e. ceil-style alpha
```

Under fast copy, the terminal returns the transferred source unchanged, including latent RGB beneath zero alpha.

### 4.3 RGBA sources (depths 32 and 64)

The typed transfer keeps raw source alpha until it multiplies the target density. RGB converts by lane: 64 to 32 takes each WORD's high byte; 32 to 64 expands each byte by 257.

| Source to target | Alpha after density |
|---|---|
| 32 to 32 | $A_{s8}(D_8+1) \gg 8$ |
| 64 to 32 | $A_{s16}(257D_8+1) \gg 24$ |
| 32 to 64 | $A_{s8}(D_{16}+1) \gg 8$ (alpha expands by 256 at 100%) |
| 64 to 64 | $A_{s16}(D_{16}+1) \gg 16$ |
| 32 to 64, white key | $(257A_{s8})(D_{16}+1) \gg 16$ |

Child opacity modes 1 through 4 use this normal transfer. Mode 5 is the no-LUT white key: after conversion, a pixel whose RGB is all `FF` at target 32, or all `FFFF` at target 64, gets alpha 0. A raw 64-bit near-white such as `FF00`/`FF80`/`FFFE` is therefore keyed at target 32 but kept at target 64. Normal accumulation skips zero-alpha results; fast copy keeps their RGB.

With BYTE tables, RGBA RGB uses `257 * table[sourceWord >> 8]` before the terminal; alpha retains the conversion above. Mode-5 copy bypasses white-key when a table is present. Noncopy keys exact original source white before mapping and performs no second converted-white key. Identity tables retain these semantics. Opaque missing blocks use mapped entry 255 and the shift-divisor RectFill rule in the [Adjust contract](adjust-render-contract.md).

### 4.4 Opaque General owners (mode 2)

A mode 2 General owner forces density 100% for its same-DPI planes and enumerates every logical 256-by-256 block of each clipped plane, present or absent:

- **Present RGBA sample.** Source alpha and white key are ignored. If $A_d = M$ the pixel is unchanged; otherwise each channel becomes $\max(0, C_d - \lfloor (M-C_s)(M-A_d)/M \rfloor)$ and alpha becomes numeric 255. At target 64 this writes WORD `0x00FF`, not `0xFFFF`. A zero destination alpha still uses the existing cache RGB.
- **Missing block.** Without a table, a pixel with zero alpha becomes opaque white; otherwise its RGB is kept and its alpha becomes full ($M$). With a table, mapped white uses the RectFill rule in the Adjust contract.
- **Low-depth sources** keep their mask leaf at density 255 (section 4.5); a present zero sample is skipped and is not treated as an opaque source.
- **Default-dispatch sources** (section 4.6) still receive the missing-block white fill.

Scaled planes in a mode 2 owner keep the owner's actual density and skip missing blocks (section 4.8). Owner and plane traversal continues after a mode 2 owner; the main-preview stack truncation does not apply. Physical padding and pixels outside the source's logical extent are never filled white.

### 4.5 Mask sources (depths 1 and 8, target 32)

One-bit and byte sources are coverage masks read MSB-first from the original packed backing:

$$
\text{coverage} = \begin{cases} D_8 & \text{depth 1, bit set} \\ \lfloor m (D_8+1)/256 \rfloor & \text{depth 8, mask byte } m \end{cases}
$$

A clear bit or zero coverage skips the pixel. The material is the plane `Common.color` RGB high bytes when the plane's fixed flag is set and black otherwise; the saved material alpha is ignored. The leaf composes the material behind the cache with the native byte complement-on-white arithmetic. The only direct copy is a 1-bit sample at full coverage over zero destination alpha, which writes the material RGB at full alpha. Child modes 1 through 5, child opacity, and the root copy flag do not change these leaves; a white material in mode 5 stays a mask.

For example, one set bit at owner 50% with fixed material `(17, 34, 51)` gives fast-copy RGBA `(137, 145, 154, 127)`; adding a hidden saved plane disables fast copy and normalization gives `(18, 34, 52, 127)`. Density 0 leaves transparent white without latent material RGB.

### 4.6 Default depth dispatch

Native dispatch has no leaf for some source/target pairs. A present sample of such a pair produces no pixel write; its owner and planes still count for fast copy, and mode 2 missing blocks still fill white.

| Source depth | Target 32 (same DPI) | Target 64 (same DPI) |
|---|---|---|
| 1, 8 | Mask leaf (4.5) | Skip |
| 2, 16 | Skip | Skip |
| 24 | RGB24 leaf (4.7) | Skip |
| 32, 64 | RGBA (4.3) | RGBA (4.3) |

A visible default-dispatch owner can change visible output. For example, a second default owner next to a participating RGBA owner at `(17, 34, 51, 128)` suppresses fast copy and the byte output becomes `(17, 35, 51, 128)`.

### 4.7 RGB24 sources (target 32)

The native leaf takes RGB from the current packed BGR sample and coverage from the next physical byte, scaled as $\lfloor b_{next}(D_8+1)/256 \rfloor$, then applies the normal complement-on-white terminal. Child fixed material, modes (including 5), opacity, and the copy flag do not affect this leaf; mode 2 forces density 100% without making samples opaque.

A destination with zero alpha, full alpha, or zero density has invariant output. The rebuild safely short-circuits these cases without reading the lookahead byte; this does not claim that the native code tests those guards before its physical read. Otherwise the lookahead index `3*(256*(y%256) + x%256) + 3` must lie inside the current 196,608-byte tile; it may read owned physical padding or the next row's first blue byte, including beyond the logical source edge. A lookahead outside the tile throws `invalid_argument` before the root publishes. The native code can read one byte past the tile at that position; the rebuild refuses outputs that depend on that unknown byte instead of inventing a value, reading a neighboring tile, or reproducing native faults.

For example, a front red plane at alpha 128 creates raw `(255, 127, 127, 128)`. A source `(17, 34, 51)` with lookahead 128 at owner 50% then gives raw `(227, 101, 103, 160)` and final `(210, 9, 12, 160)`; the white preview gives `(227, 101, 103, 255)`.

### 4.8 High-DPI planes

The classifier `60D550` and plane dispatcher `63E860` admit only selectors0/−1/−2/−3 to the same-DPI/2x/4x/8x handlers. Other ratios, including upsampling and3x/16x/32x, skip the entire plane without filling opaque missing blocks or invoking a general resampler. The saved child still contributes to fast-copy counts, even when hidden. RGBA sources have no leaf in the three downsampling handlers, so all nonidentity RGBA ratios skip. Ordinary `PreviewScene` RGBA sources follow this same dispatch.

A General plane whose `Common.resolution` equals the document DPI times $S \in \{2, 4, 8\}$ (exact binary64 equality) is a scaled plane. Its projected size is $\lceil w/2 \rceil \times \lfloor h/2 \rfloor$ at $S = 2$ and $\lfloor w/S \rfloor \times \lfloor h/S \rfloor$ at 4 and 8. Scaled planes keep the owner's actual density in both owner modes and skip missing blocks.

| Source depth | Target 32 | Target 64 |
|---|---|---|
| 1 | Scaled bitmap leaf | 2x, 4x: skip; 8x: WORD leaf |
| 2, 8, 16, 24, 32, 64 | Skip | Skip |

**Scaled bitmap leaf (target 32).** For each target pixel the leaf counts $N$ set bits in the aligned $S \times S$ physical cell:

$$
q = \left\lfloor \frac{255N}{S^2} \right\rfloor,\qquad A = \left\lfloor \frac{q(K+1)}{256} \right\rfloor .
$$

Both floors are preserved. At $S = 2$ and 4, $K = D_8 \mathbin{|} A_{\text{fixed,8}}$ (the high byte of the saved fixed alpha) when the plane's fixed flag is set; at $S = 8$, $K = D_8$. The material is the fixed RGB or black, composed with complement-on-white floor RGB and ceil alpha. Only an 8x cell with $N = 64$, $K = 255$, and zero destination alpha copies the material over dirty zero-alpha RGB. Child opacity, modes, and the copy flag do not change this leaf. At $S = 2$ an odd width consumes one preserved physical padding bit per paired source row; an unpaired last row and incomplete 4x/8x edge cells do not contribute. For material `(17, 34, 51)`, $N = 1$, owner 100%, fast-copy outputs are `(197, 201, 205, 63)` at 2x, `(241, 242, 243, 15)` at 4x, and `(253, 253, 253, 3)` at 8x.

**8x WORD leaf (target 64).** The native leaf receives a constant black, full-alpha material; owner density, fixed RGB and alpha, child opacity, modes, and the copy flag do not affect it. With $M = 65535$, $N$ set bits in the 8-by-8 cell, and destination $(C_d, A_d)$:

- $N = 0$ or $A_d = M$: unchanged.
- $1 \le N \le 63$: $S_a = \lfloor 255N/64 \rfloor$ in numeric WORD units (no 257 expansion), $q = \lfloor (M-A_d)S_a/M \rfloor$, $C = \max(0, C_d - q)$, $A = M - \lfloor (M-A_d)(M-S_a)/M \rfloor$.
- $N = 64$, $A_d = 0$: RGB 0, $A = M$.
- $N = 64$, $0 < A_d < M$: native signed 32-bit wrap. With $r = M - A_d$, $q = r$ if $r \le 32768$ and $q = r - 65537$ otherwise; $C = \text{uint16}(\max(0, C_d - q))$ and $A = M$. The final narrowing can wrap above 65535; it does not saturate.

Source 256-pixel chunks are processed in Y-then-X order. Each chunk intersected with each logical 256-pixel target work rectangle restarts the target cursor, and the native leaf advances target rows by twice the physical row stride, so a chunk starting at row $y_0$ writes rows $y_0, y_0+2, \dots$; later chunks can overwrite earlier physical rows. The leaf reads and writes the physical WORD cache directly, including owned padding beyond the logical height, which the final normalization does not touch. Before processing an allocated nonempty chunk, the leaf requires `startRow + 2*(rows - 1) < 256`; otherwise it throws `invalid_argument` before the root publishes. This conservative check applies even when the chunk's cells are all zero.

### 4.9 Line owners

A Line owner renders its saved profiles (see the [Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md)) on a temporary surface of the document size at the target depth, with owner XY applied before clipping. Owner width and height do not clip it.

- **Plain 1x** traverses LC in reverse with integer coverage.
- **Fractional 4x** traverses LC forward with fractional spans and a weighted mean 4x resolve. The body curve-step factor is the binary64 reciprocal of 31.75, and quarter sampling applies to 4x bodies, not to kind-2 descriptor subdivisions. 64-bit sources weight by the alpha high byte but average complete alpha words; weight 0 publishes nothing. A 32-bit mean with zero alpha leaves transparent white, because the native composing sink refuses alpha-zero writes, including inside nonempty physical tiles. Full 64-bit per-plane companion composition keeps its low-byte truncation; the root terminal does not reuse that quirk.

The temporary surface already has the target depth. An active Adjust table maps its resolved RGB through the General high-byte profile, then density is applied once at the root terminal, independent of the owner's archived `Common.depth`. Native temporary allocation covers the whole page request, including white/zero-alpha pixels outside geometry tiles; copy with a table preserves their mapped latent RGB across the logical page. Saved descriptors, widths, retention flags, original LC/MC gates, reverse plane order, and one flush per plane are shared with the display paths.

The independent [CEL print consumer](text-font-backend-contract.md#pure-text-cel-print-image) prepares ordinary vector caches at actual owner32/64 dimensions and finite positive owner DPI. Each family retains its normal-cache producer, complete hidden/material admission and outer typed density/Adjust terminal. Nonmatching color-cache DPI completes preparation and performs no final color transfer; Line/Vert owner64 retains the source8-to-WORD default skip. Print has its own fresh white-A0 backing, Frame postpass, paper finish and resource ledger; image root copy/finish and sampling do not define print behavior. Dynamic partial-refresh cache history remains a separate boundary.

### Paint and Select temporary surfaces

`440500` forces `62F4A0` to create a document-sized temporary surface at the target depth. The owner DPI and raw XY enter the direct coordinate matrix. The renderer visits visible children in reverse saved order, draws their LC or Face materials, and flushes once per child. Saved Paint child modes and densities do not modify those materials; a producer's child-mode-4 color projection has already been stored in the Face.

Request `0x61` uses normal1. Requests `0x322` and `0x361` use fractional 4x spans for both Lines and Faces, followed by a weighted resolve. The Face first and last partial samples use `649BD0`, including integral first endpoints; public Shape modal4 remains a separate policy. For example, the raw trapezoid `(128,128),(152,128),(152,144),(136,144)` produces alpha 207/53247 at pixel `(8,8)` on targets32/64: twelve full samples and two half samples, divided by sixteen.

Every requested physical block starts as white with zero alpha, even when no child draws geometry. Owner mode2 ignores saved density and sends the complete temporary through the present opaque terminal. Its WORD alpha is numeric255. Modes1/3/4/5 use saved owner density with the normal terminal; the fresh cache carrier has mode1, so owner mode5 retains white materials. All modes continue through the remaining document stack. Root copy depends on visible owners and saved child counts independently of the opaque selector.

Normal1 WORD composition can narrow RGB and alpha to their low bytes after a nonempty overlap (`648000`). The direct renderer retains resulting nonwhite RGB at alpha0 until the outer terminal consumes it. Weighted4 has its own high-byte alpha weighting and leaves fresh white/A0 when the weight is zero. Adjust applies once to the resolved temporary, before owner density or the opaque terminal.

The request shares graph, deferred material, physical tile, scratch and work budgets across owners. It reserves a second preparation allowance and visits every target pixel for the outer terminal. Cancelled or invalid requests discard the local result. Canonical CEL previews use this plain path; `DocumentData::composite()` retains its existing normal2 profile for Paint owners with density100/mode1-or4. A Paint/Select owner with partial density or mode2/3/5 requires the complete native image path for composition and point queries. Its unrendered-content query validates this whole path; unsupported mixed families cannot fall back and omit the owner.

### 4.10 Ordinary Text

Each prepared child draws glyph then leader with `behind_white` at the target depth, independently rounding owner alpha with `rtMulDiv(M,density,100)`. Both passes share the destination, without merged-cache multiplication or LUTs. At50%, a single RGB17/34/51 glyph yields raw `(137,145,154,127)` or WORD `(34953,37137,39322,32767)`; a hidden second saved child disables root copy and yields `(18,34,52,127)` or `(4370,8738,13108,32767)`. Empty text suppresses its enabled leader but still counts as a saved child. Mixed-child-DPI image masks first compute binary64 `q=targetDPI/childDPI`, then use `trunc((owner+anchor)*q)` with target-DPI font dimensions and absolute origins; owner moves require regeneration. Ordinary view consumes the same prepared bitmaps through a separate zero-placement, non-resampling adapter with bitmap/destination double clipping; the full print route remains independently tracked. The full geometry, resource and cache contract is [Core Text font backend](text-font-backend-contract.md#partial-owner-density).

## 5. Limitations & Non-Goals

- Line owners with the fixed flag set, owner mode 2 for Line owners, nonidentity image scaling, and other root families use the legacy composite for the whole document.
- The rebuild does not reproduce native temporary-tile allocation topology, out-of-memory sequencing, cancellation points, or undefined reads and writes; where native output would depend on bytes outside owned memory, the rebuild refuses.
- The rebuild requires a plane's live raster DPI, dimensions, depth, and color order to equal its Common metadata. This is a modern consistency policy; the native classifier reads Common and restores the offscreen header independently.
- Optional minimum-width and style contexts, plane-view masks, broader opacity modes, fixed-color and placement metadata for Line owners, and original-runtime pixel goldens are not covered.

Resources are cumulative across the whole request. An optional operation ledger supplies preceding storage/work; a successful render writes back the accumulated totals, while rejection leaves that supplied ledger unchanged. The root surface is precharged at `cells * depth/8` bytes and `2 * cells` work. Each Line owner charges its wire bytes times plane count before decoding, then its cache storage and work, including a second preparation allowance. Each Paint/Select owner charges its complete projected graph, material queries, target-depth backing, normal1/4x scratch, repeated preparation and full-page terminal work. Each General owner charges metadata, retained wire bytes, every present tile backing with container overhead, and logical sample work; same-DPI mode 2 planes also charge their absent logical area and block visits, and 2x one-bit planes charge their odd-width padding reads. Hidden owners and planes are charged in full. Storage or work counter overflow throws `length_error` under the [resource accounting contract](resource-accounting-contract.md). Each Text child additionally charges its retained payload, binary mask backings and both logical mask areas, including hidden children; the root has already reserved destination backing. Source tiles stay sparse; no dense source copy is made.

Static evidence comes from PaintMan 6.6.0.0 and rcwCmn 6.5.8.0: the request driver `440500` → `62F4A0` → `62FC10`; General traversal `62AEF0` → `63E860` → `63C4A0`; typed terminals `64C630`, `64FB40`, `64DE10`, and `64F020`; mask, RGB24, and scaled leaves `64C020`, `64C310`, `64B310`, `64B740`, `64BBA0`, and `6505C0`; and the classifier `60D550`. Hex-Rays output misrepresents several of these (an omitted alpha division in `64DE10`, an invented `is_mul_ok` guard in `64C020` and `64B4C2`, and an owner-pointer/origin alias in the scaled wrappers); the contract follows the assembly. The rebuild targets PaintMan 6.6.0.

Adjust tables share these cumulative limits with the root and owner sources.

The implementation is `src/canvas/adjust_render.cpp`, `src/vector/render/vector_line_output.hpp`, `src/vector/render/vector_line_output.cpp`, `src/vector/render/vector_stored_line.hpp`, `src/io/cel/retas_resources.cpp`, `src/io/cel/native_cel.cpp`, and the `render` route in `src/cli/process.cpp`. Behavior tests are `tests/vector_line_output_contracts.cpp`, `tests/vector_stored_line_output_contracts.cpp`, `tests/vector_paint_image_contracts.cpp`, and `tests/vector_document_geometry_process_cli_contracts.cpp`.
