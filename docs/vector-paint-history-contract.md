# Paint layer history

The internal `vector_paint_history_detail::Edit` captures and replays typed Paint212, Select208 or Shape content for one bound layer. It stages an owning result and an immutable opposite item; callers publish both after checking their document transaction.

```cpp
static std::shared_ptr<const Edit> bind(
    const Layer&, std::optional<VectorBounds> raw_damage, Budget&);
Layer synchronize_source(const Layer&, Budget&) const;
Prepared replay(const Layer&, Budget&) const;
```

`Prepared` contains `layer` and `opposite`. `Budget` accumulates storage and work across calls and carries a cancellation token. These interfaces are private core implementation details. Document Tool floating capture consumes these items through the persistent source manager; its composition is described in [Paint floating capture](floating-paint-capture-contract.md).

## Capture and replay

A missing damage rectangle selects the full active pools. A present rectangle is expanded by 16 raw units on each side with checked arithmetic. The zero rectangle therefore selects the partial window `{-16,-16,16,16}`. A nonpositive expanded rectangle retains the partial item and complete LC order but supplies a null effective ROI to the owner walkers.

Partial capture walks Border MCs, then Regions, then children in their current order. MC and LC gates use the four native strict comparisons against their stored boxes, including zero cached boxes. Region gates use stored outer/hole boxes and original-span classification. Deep MC copies retain SC, Vertex, Scale and Cross identities; Region copies retain embedded outer, standalone holes and Face references. Paint children consume marked Faces, Gradations and Textures in owner order. Existing temporary `0x10000000` markers also participate.

For an independent Vert child, the reconstruction captures its complete owned topology and LC list, including isolated Vertices and window outsiders. Partial clear/replay uses that same whole-child envelope while Border/Pure/Paint retain the native ROI. This is an explicit safety correction: native `44E280 -> 646470` copies LC references without activating Vert-owned MC backing, and `630FC0 -> 646370` only clears the LC list. Cross-owner vertices/models, external adjacency or LC members, Region side links and shared CrossPoints refuse this independent-child envelope.

The partial snapshot is a typed packet. Its references may address records outside the packet, so capture does not run the complete-archive encoder on it. Each Line child also saves its complete LC order, including window outsiders.

On first replay, the item captures the current opposite state within the same stored scope. It then clears the effective receiver window and copies every active record in the chosen packet, in the native twelve-pool order and ascending ID within each pool. Replay uses this full body-copy path for both full and partial items. Owner chains append restored records after survivors. Partial replay then restores complete LC order. A changed LC membership or an invalid merged graph rejects before publication.

`synchronize_source` returns the live source marker changes made by the binder's baseline synchronization. Full items preserve those markers. Partial items mark selected Region references and consume marks through actual Paint child chains. Unrelated unowned raw material leaves remain opaque in partial capture.

## Source baseline manager

```cpp
static std::shared_ptr<const Manager> ensure(
    std::shared_ptr<const Manager> previous,
    const Layer&, Budget&, bool force = false,
    bool draw_mode = false, bool select_paint = false);
Bound bind(const Layer& post_transfer,
    std::optional<VectorBounds> raw_damage, Budget&) const;
Mirrored replay(const Edit&, const Layer& receiver, Budget&) const;
```

`Manager` owns one current source binding, independently of the history items. `ensure` reuses the same owner's baseline unless forced. Switching owners or forcing creates a fresh Paint baseline through full typed copy, including low16 flag normalization before partial membership is evaluated. Select208 requires explicit `select_paint` admission or an already enabled baseline for that same runtime owner and family. Binding an unrelated unsupported source drops the Paint baseline. Ordinary Select whole-owner publication, capture/floating writeback and whole-owner replay invalidate its optional Paint baseline; the next explicit Paint operation rebuilds it from current content.

`bind` first captures the primary from the existing baseline. It then clears the baseline's effective window and copies the post-transfer live source using the binder's full or partial path. Existing partial Gradation and Texture slots retain their baseline styles while receiving updated Face backlists. `Bound` contains the history `edit`, the live `source` with consumed temporary markers, and the candidate `manager`. The caller performs the live indication refresh after this step.

Manager replay returns the candidate live layer, opposite item and manager. It mirrors the chosen packet into the baseline only when the receiver is the bound owner and both owners have equal child counts and exact families at each index. This includes a full item with null ROI. Partial replay restores complete LC order on both receivers, including window outsiders. Replaying another owner preserves the current binding. The baseline receives typed clear/copy and owner-chain changes before the caller refreshes the live document.

The baseline stores its active typed archive, child carrier, retired slot values and allocator state separately. An unowned active Loop can retain a pointer into retired MC backing, so this runtime representation is not a complete CEL archive. Region spatial queries resolve those retained pointers while pool capture continues to enumerate only active records. `paint_baseline()` exposes the active typed content for internal inspection; `baseline_owner()` exposes the common fields and child lists, with an empty owner `specific`. The manager bounds active plus retained slots to 4096 and charges retained storage to the same ledger. Returned managers and history items are immutable; failure leaves the caller's existing candidates unchanged.

## Fields and ownership

Active Vertex copies retain receiver coordinates and replace adjacency; newly activated Vertices receive source coordinates. Endpoint adjacency preserves repeated and nullable pointer nodes. Copied nullable references canonicalize all negative sentinels to `-1`. Scale bits, Cross words, member selectors and stored bounds copy without geometry normalization. MC, Face, Gradation and Texture flags use the native low16 history mask. A null source MC side leaves the receiver slot's corresponding field intact.

Clear retains retired slot backing through the copy phase. It follows Region, MC, endpoint, SC/Scale and child release order; a full clear preserves unmarked orphan materials. H evolves through receiver releases and fixed-ID activations. Snapshot wire H does not replace the receiver allocator state.

Texture copying creates a fresh image for a nonnull source, retaining present-zero blocks, sparse holes and full edge-block padding. It strips image archive suffixes and does not run raster Optimize. A null source image leaves an existing destination image intact. RCString metadata stays with the receiver. Known leaf and record suffixes also stay with the receiver; fresh slots start with empty suffixes. Suffix retention is a rebuild policy, separate from the recovered native fields.

Common layer/plane properties stay live. Replay resolves reordered children by unique runtime identity and family; changed owner identity, missing or ambiguous children, competing intrusive ownership and malformed consumed material chains reject atomically.

Live non-solid Face colors are held by `Layer::runtime_vector_face_colors`. Material replacement keeps the receiver color, while typed Face copies clear it unless the source is exact solid1. Replays publish the runtime map together with owner bytes; outside-window survivors keep their live colors. Save preserves the live map and reopening clears it. See [Vector Airbrush Effect](vector-airbrush-effect-contract.md#runtime-face-color) for clone and persistence boundaries.

## Limits and verification

The history manager checks the owner and child wire sizes against native section fields. It validates signed record counts and references for the captured and merged graphs, and checks the remaining data for each list. Storage and work counters follow [resource accounting](resource-accounting-contract.md). Native-order textures support canonical depths 1, 2, 8, 16, 24, 32 and 64 with valid image and tile layouts.

One deliberate safety correction preserves a surviving singleton Vertex exactly once in the logical Border list. Native `644800` only checks next/previous links and would append that singleton again, creating a self-link and an inconsistent count. Coordinates and adjacency still follow native copy rules. Other duplicate intrusive appends reject rather than inventing a repaired order.

This layer-local implementation delegates Document publication and selection/Float history composition to its caller. Live-layer inactive pool-page backing across items and LC's runtime field at `+0x2c` remain unmodeled. Manager baseline backing is retained across calls; a returned live `Layer` still carries its active archive and H. Those boundaries prevent a claim of complete application Undo/Redo parity.

The contract is derived from saved PaintMan 6.6.0.0 x86 assembly at `44ABA0`, `44DE20`, `450C30`, `450F00`, `44E280`, `44F3F0`, `630FC0`, `6331C0`, `633E60`, `644800`, `644B80`, `644D30`, `646470`, `6478B0`, `647B80` and `4528C0`, with Texture CopyAll from `rcwCmn` `10555F60`. In `44F3F0`, the extra `push ebx` before the clear/copy sequence shifts the saved stack fields: the mirror gate tests the paired-owner flag, including when ROI is null. `paintman_vector_paint_history_contracts` checks typed capture/replay, raw fields, allocator/order literals, shared endpoints, materials, source markers, identity, rejection, manager reuse/switch/force, baseline mirroring, retained baseline slots and CEL reopening. Its expected results are static reconstruction oracles; they do not establish original execution, Windows, mouse or physical pen behavior.
