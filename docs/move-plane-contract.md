# Move Plane

Move Plane transfers selected raster content from the current plane of the first PaintMono/PaintGrad owner into its last eligible noncurrent plane. The headless API and CEL/DGA CLI implement public `EDIT_MOVEPLANE` (40077), local9012. The [Chinese mirror](zh/move-plane-contract.zh.md) follows this contract.

## API and selection

```cpp
#include "retas/move_plane.hpp"

bool can_move_plane(const DocumentData&, const RegionSelection&) noexcept;
MovePlaneOutcome Document::move_plane(std::stop_token stop = {});
```

The query requires nonzero selection state, a current owner of exact family `0x11000800` or `0x11001000`, and a current plane other than base raster `0x10000001`. Opaque objects disable the typed query. Visibility, locks, edit markers, selection bounds and companion presence are independent of this query.

Execution resolves the first root with either exact owner family, independently of the document's current owner and its query result. It captures every child whose family has bits under `0x03000000`. The current child is the source; the last noncurrent eligible child is the destination. Missing either capture is a safe typed error. Supported raster children are `11110001`, `11110002`, `11410001`, `12100001`, `12400001`, `11210001`, `11220001` and `11240001` in hexadecimal. All seven normal canonical depths1/2/8/16/24/32/64 are admitted.

Execution first settles ordinary floating content and clears active vector indication marks. It preserves the resulting selection, current indices and application clipboard. A cleared selection, absent matching owner or empty intersection completes with `handled=true`, `performed=false`, retaining the completed prelude. Successful transfer reports owner/source/destination indices, captured raster item count and the shared history rectangle. Invalid storage, unsupported geometry, exclusive modal ownership, cancellation and stale source state throw before publication of the candidate.

## Capture and transfer

The worker translates selection bounds by `selection.origin - owner.xy`, then intersects them with the owner's logical rectangle. Each private raster capture starts empty at its original child's depth and DPI. Ordinary Paint/Line captures use owner width/height. DrawLine subtype `0x00200000` uses owner dimensions multiplied by `trunc(childDPI / ownerDPI)`. The source's common flags/color/density/origin are retained for capture semantics; family constructors supply mode1 or5, rather than copying live alpha-edit mode4.

The current original offscreen seeds its working capture through native `CopyAll`. This copies physical tile bytes only when width, height and depth match; DPI is ignored. A mismatch is a native no-op. The same rule applies to full-plane transfer and final current-plane restoration.

| Selection state | Payload and source remainder |
| --- | --- |
| 1, full plane | CopyAll working capture into the destination capture, then destroy all working blocks. |
| 2, rectangle | Map the clipped owner rectangle by current-child DPI / owner DPI, truncating each edge; Copy(flag1) that rectangle into the destination capture, then clear it from the working capture. |
| 3 or4, bitmap | Perform the same rectangle copy, then clear zero mask coverage from the destination capture and one mask coverage from the working capture. |

States2–4 additionally run `ChangeWhiteToTrans` on the destination capture when the original current plane's mode is5. This helper affects only depth32; full-plane state bypasses it. Cross-depth Copy uses the native packed32 getter/setter, including gray weighting `(R + 4G + 2B) / 7`, eight-bit coverage to RGB24 inversion, and byte-times257 expansion into WORD channels. Same-depth copying retains raw bits and sparse cursor behavior.

Bitmap transfer uses the actual mask carrier DPI and the integer destination/carrier ratio. A destination DPI below carrier DPI bypasses mask writes and cleanup. Existing zero mask blocks use per-pixel matching; missing blocks take the zero-match clear-rectangle path. Cleanup optimizes touched destination blocks independently of whether a matching bit was written. A scaled native cursor that would address outside its locked backing rejects the candidate; row spill and logical edge padding inside that backing retain their native behavior.

## Final writeback and history

The destination capture is composited over the original destination. Its physical block extent includes allocated zero blocks and clips to the logical raster size. The worker converts extent edges to owner units and back to child units using two stored binary64 operations, then floors left/top and ceils right/bottom. It retains the original source origin and uses the rounded target size. Even equal source/destination child DPI can therefore shift or expand the request when child DPI differs from owner DPI.

The capture preserves the destination child's DPI, so this command reaches the same-child-DPI branch of `63EF00`. Depth32/64 use packed32 CommonCopy3 blending with the original destination's white-key mode. Depth1/2/8/16/24 use the native temporary-copy, old-destination composition and final-copy rules, including absent depth16's zero default and unaligned depth2 code1 normalization. Density fields do not attenuate this transfer. The current plane then receives its cleared working capture through CopyAll.

One typed raster history item contains every eligible original plane, including unchanged and empty-ROI entries. Each entry intersects the same **original selection bounds plus selection origin** with that plane's offscreen; the history rectangle is neither the clipped owner rectangle nor a per-plane DPI mapping. This preserves native behavior even when a write falls outside the recorded ROI. Undo/redo swaps raster regions while retaining later common metadata. Every captured plane receives the native raster dirty latch, and successful transfer marks the document modified even if content is unchanged. Floating settlement retains its own preceding history item.

The reconstruction prepares data, selection prelude and history privately, checks source identity and state before publication, and checks staging storage and work for overflow. Typed geometry requires positive dimensions that fit raw coordinates and a representable logical pixel count. Unknown/opaque storage, noncanonical channel order, malformed backing and unsafe native arithmetic reject. Original unchecked pointer/index failures and partially published exception paths are outside this safe contract.

## CLI

```sh
paintman_process input.cel output.dga move-plane --selection-all
paintman_process input.cel output.cel EDIT_MOVEPLANE --selection 10 20 30 40
```

`--layer` and `--plane` change current indices while retaining existing marks. They affect query and the current child of the selected owner; execution still chooses the first matching owner. Selection flags are optional: an absent live selection produces the handled/no-transfer result. CLI bitmap input is outside this adapter; states3/4 are available through the Document API.

The CLI completes encoding before atomic output replacement. JSON reports `operation`, `query_enabled`, `handled`, `performed`, `raster_items` and `history_recorded`. Explicit saving applies the existing canonical storage optimization policy.

## Static evidence and validation boundary

The Move Plane backend and exported PaintMan6.6.0.0 x86 assembly establish query `45AC30`, dispatch `46B240`, capture `673B90`, worker `673E30` and wrapper `6748D0`. Factory `63B280`, resets `63C010/63C1A0`, initialization `63ED70` and copy `60D840` establish capture geometry and modes. Final `63EF00` uses `61FB30/61F8A0` and `5EAC70`; `44C4E0` binds shared-rectangle raster history. The worker's `var_78` is overwritten with the selection owner before `455EA0`, so that final helper adds selection origin rather than interpreting the earlier application flag as a pointer.

`rcwCmn` CopyAll, depth-specific Copy/CommonCopy, ChangeWhiteToTrans and AreaMask transfer supply leaf behavior. Focused headless tests cover query/execute divergence, capture order, selection states, seven depths and cross-depth pairs, copy mismatches, DPI rounding, sparse masks, typed history, floating prelude, rejection and the actual CLI. Original execution, Windows, physical pens, mouse control and UI/UX validation are outside this evidence. UI menu wiring remains separate.
