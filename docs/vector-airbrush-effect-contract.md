# Vector Airbrush Effect

`apply_vector_airbrush_effect` executes the vector branch of `EDIT_AIRBRUSH` on a private Paint/Select owner. `execute_vector_airbrush_effect` publishes the result through Document's partial Paint history. The existing `airbrush-effect` command dispatches an eligible vector target to this entry point. These entry points are separate from the point-list ABEF tool and the Batch AirBrush column.

```cpp
VectorAirbrushEffectResult apply_vector_airbrush_effect(
    DocumentData&, const VectorAirbrushEffectRequest&,
    const RegionSelection& selection = {}, std::stop_token = {});
VectorAirbrushEffectResult execute_vector_airbrush_effect(
    Document&, const VectorAirbrushEffectRequest&, std::stop_token = {});
```

The request carries independent millimeter/pixel settings and optional application selection flags. An absent flag override uses Document's application value, falling back to the actual selection's flags. The data-only entry point uses the selection flags directly. A pixel radius of zero remains a material operation. Metric conversion uses the owner DPI and the native rounded integer conversion. The bounded radius is 0–4096.

## Target and Region collection

The native query reads owner visibility, `runtime_operable`, and current child visibility. Paint212 and fresh Select208 use either Paint child alias. Busy, marked, opacity and density do not filter this menu query. The CEL loader applies its native family table: a reopened Select208 is not operable, so the menu and CLI reject it. Internal fresh Select content can use the producer and its partial history.

The collector walks Border Regions in stored order, skipping empty outer loops. It finds the current child's Face for each Region and follows this table:

| Application bit0 | Selection / child scope | Accepted Regions |
|---|---|---|
| 0 | Child scope0 | Every nonempty outer |
| 0 | Child scope nonzero | Current Face exists, flags contain both 1 and `0x10000` |
| 1 | State0 | Every nonempty outer |
| 1 | State1 | Missing Face or Face with flag1 |
| 1 | State2 | Same Face gate and ANY rectangle hit |
| 1 | State3/4 | Same Face gate and ANY actual bitmap hit |

The collector sorts distinct unsigned Color64 values. Existing Faces supply their live color field, including the latent color under a Gradation or Texture; a missing Face supplies transparent white. At most one distinct class returns handled with no material or history. Regions need not share an edge.

State2 maps `(selection bounds + selection origin − owner XY) × 16`. State3/4 uses document DPI divided by actual carrier DPI for the Scope box and offset, while Region stencil geometry uses Border DPI divided by carrier DPI. State4 consumes its real bitmap backing.

## Scratch, windows and mean

Let `Do` be owner DPI, `Dc` current child DPI, and `B` the union of accepted saved Region bounds. Initial `Q` expands each edge of `trunc(B × Do/Dc)` by one pixel. It remains unclipped. The scratch image and mask use owner dimensions, depth32/64 and owner DPI. Both draw only `Q ∩ page`, using fixed raw16 geometry. The image reads actual solid, Gradation or Texture materials with normal1 overwrite; missing Faces draw only the mask. Saved Region, Loop and Model gates remain active.

With application bit0 and state2–4, native selection cleanup visits the physical carrier inside the requested Q. Lower destination DPI leaves scratch unchanged; otherwise the integer scale is `trunc(Do/Ds)`. Unvisited carrier-exterior bits survive. Q then becomes the tight extent of the entire remaining mask; empty Q returns without publication.

`W = inflate(Q, radius+1)`. For 2–250 classes, a positive intersection with the page replaces W; a failed intersection leaves W unchanged. For more than 250 classes, W stays unchanged. Means write accepted mask centers in `W ∩ page` from a frozen source:

- The 2–250 path matches typed surface colors to the sorted classes. Byte collisions select the first original Color64, whose complete WORD values participate in the mean. Its class map exists only inside W.
- The >250 path reads actual source pixels; depth32 expands bytes by 257. Source neighborhoods are page-clipped and mask-gated.

For accepted count `T` and nonzero-alpha count `P`, the arithmetic mean is `A = floor(sum(A)/T)` and each RGB channel is `floor(sum(channel)/P)`, or 65535 when P is zero. RGB is not alpha-weighted. Output32 takes the high byte of each WORD. This menu leaves both alpha-only and white-key preprocessing disabled.

For example, two adjacent two-pixel red/blue rectangles at radius1 produce `red, (170,0,85), (85,0,170), blue` in depth32. Colors with nonzero low WORD alpha can quantize to A0: 250 classes can retain their original profile RGB, while 251 classes read A0 pixels and produce white RGB. Embedded texture bytes preserve that distinction.

## Dilation and material publication

Two frozen-source dilation passes scan tileY, tileX, localY, localX. An opaque source writes itself, then transparent neighbors left, right, up, down. Centers are restricted to W; neighboring writes can cross W inside the page. Later visits win. The second target is the original image without clearing, so all-transparent latent RGB survives both passes.

One shared Texture covers final W. Pixels outside the owner page are white A0. Flags are `0x12`, scale bits are Float32 16, rotation/shear are zero, and metadata is empty. Its origin is `trunc(W.left/top × Dc/Do)`. The portable producer materializes dense texture blocks; this is a storage policy, not a claim that original cursor allocation has identical sparse topology.

Each accepted existing Face detaches its old material, adopts the shared Texture and keeps its latent Color64. A missing Face is created with color zero. Border geometry and Region membership remain unchanged. This operation performs no Region cutting or materializer pass.

The result reports Q as owner-local `dirty`, W as `texture_window`, and W mapped by `Dc/Do` as `history_window`. Document passes that raw window once to the Paint binder, which adds its own 16-unit halo. Both Paint212 and an operable fresh Select208 use partial typed history. The initial publication preserves selection without an additional global indication refresh. Typed Undo/Redo retains its existing refresh behavior and preserves content outside its captured window.

## Runtime Face color

`Layer::runtime_vector_face_colors` is an immutable sparse map for non-solid, nonzero colors. Decoding an in-memory Layer hydrates these values; `store_vector_paint_archive` and `store_vector_shape_archive` publish bytes and the map together. Material changes keep the receiver color, including zero-alpha RGB. Ordinary snapshots retain the map and currency checks compare it.

Native typed Face copies, new owner COPY/import, layer-merge donor clones and typed history clear non-solid color. Same-owner survivors retain it. CEL stores Color64 only for exact solid1; saving keeps the live map, while reopening clears non-solid colors. The map is not serialized and does not invalidate exact-raw saving. C++ callers must rebuild for the Layer layout and history API changes; CEL/PFF formats are unchanged.

## Bounds and evidence

Before allocating the graph and snapshots, the operation checks section lengths, records, references, children and dimensions. It accumulates work and storage across all stages. It includes source snapshots, mask copies, projection, actual material samplers, full physical tile costs, mean support halos, dilation and embedded compression. Paint history applies its own typed graph limits. Unsupported graphs or resource excess reject atomically; cancellation publishes neither material nor history.

Document requires settled artwork and verifies content, selection generation, mask mutation generation and application flags before publication. Native partially written failure states are replaced by private candidate publication. UI routing, original application execution, Windows and device validation are outside this contract.

Static evidence is the saved PaintMan 6.6.0 x86 assembly: `66D990` query; `670850→5E53B0` execution; `5E4FC0` collection; `5C77E0/5C76E0` Scope; `5E22D0/5E0340` scratch; `5E1720/5E8700` selection cleanup; `5E2DA0/5E26D0` class/surface branches; `5851F0` dilation; `5E4050/5E58B0/5AAF70` Texture; and `450C30/44EBF0` partial history. `598F70/598FD0`, `5990A0`, `598CC0` and `598A70` distinguish material replacement, overwrite, copy and load colors. The focused vector Airbrush, latent color, Paint history, Batch and actual producer CLI tests use constructed static oracles and local headless execution.
