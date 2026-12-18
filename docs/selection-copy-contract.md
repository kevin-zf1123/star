# Selection COPY contract

```cpp
bool Document::can_copy_selection() const noexcept;
std::shared_ptr<const SelectionCopyPacket>
    Document::copy_selection(std::stop_token stop = {});
PlainPasteImport prepare_plain_paste(const DocumentData&,
    const SelectionCopyPacket&, bool shrink_selection = false);
```

The headless COPY command exports an independently owned holder without cutting artwork, settling a floating selection, appending history or changing content dirty state. It implements both selected-layer and current LAYP-context profiles described in the [workflow contract](selection-clipboard-workflow-contract.md). A null return means query rejection. A non-null packet with null `layers` means the query admitted execution but no worker produced content. It is not an empty white image.

The current execute certificate covers canonical General `10000100`, Select `10008000` and RasterIndicator `18004000` owners with ordinary `10000001` raster children, plus PaintMono `11000800` and Gray `11001000` with the child families in the [Paint COPY contract](selection-copy-paint-contract.md). All seven depths1/2/8/16/24/32/64 use their existing raw payload kernels. No-live owners must have document DPI; finite positive child DPI may differ. Child Common/offscreen WH/depth/DPI must agree, and child WH must equal owner WH because the native child factory uses the cloned owner's dimensions. Live clone uses the actual child dimensions instead. Canonical physical tiles, color order and existing raster limits are required.

Owner/child opaque records, Common/collection/family suffixes and owner private sections reject. A raster child's ordinary archived offscreen section is admitted, including a stale pre-edit archive; extra following private records reject. These bytes are not copied into the fresh holder. The admitted PaintMono color/main-line synthesis and explicit CopyPaintAndLine option are specified in the [Paint COPY contract](selection-copy-paint-contract.md). The typed vector/Text families, COPY options, CUT and resident local/foreign writeback are specified in the [workflow contract](selection-clipboard-workflow-contract.md). Selected malformed participants still reject the prepared command.

## Query and selected-layer execution

The query follows `66E480(window,1,0)`. A live floating payload immediately admits it. Otherwise it requires a visible selected owner among the valid nonzero families in the native table, excluding Frame and Adjust. Ordinary enabled families are `11000800`, `11001000`, `21200000`, `18004000`, `40020000`, `10008000` and `10000100`. The Text families `40000800/48040800` have a separate visible-child0 shortcut. Their complete parameter-copy and explicit font-framing route is specified in the workflow contract.

A visible ordinary child requires an active selection when VecselectType bit0 is set or the child has raster bit `10000000`; otherwise the query reads the owner's indication summary. The query does not check busy, runtime operability or the child's selected marker. In particular, state0 raster plus global indication active still rejects. Internal Line/Vert/Temp/Ruler/Shape workers do not make those owners independently query-enabled.

Execution counts every selected owner before visibility/operability filtering. It then processes visible, selected, runtime-operable owners, skipping Frame/Adjust and the native out-of-request owner cases. Exactly one selected owner restricts capture to selected visible children. A hidden selected second owner changes this count, so the first owner contributes all visible children. Native zero-child shells reach an unsafe array[0] operation; the rebuild rejects this state before publication.

The ordinary selected-layer worker performs no indication preactivation and no source clear, reverse mask, source Optimize or content history. Its forward payload retains the existing native raster semantics:

- FullPlane copies complete physical blocks, including present-zero tiles, edge padding and alpha0 latent RGB. It ignores partial bounds/masks and bypasses mode5 white conversion.
- Rectangle/Mask/VectorIndicated use the request in selection-carrier coordinates mapped through owner XY and child DPI. Forward masks and destination Optimize retain their existing physical-block behavior.
- Partial actual32 mode5 keys pure white to alpha0. Actual64 preserves WORD alpha, including white.

Both packet rectangles retain the full document-space selection request; raster alpha/source extents do not tighten them. Payload roots/children retain source order, with current0 and only the first clone selected. No-live Common copying preserves flags, runtime operability, color, density, raw XY and name/geometry. Typed positions become `{0,-1,0}`, persisted `field_14` becomes−1 and owner mode becomes factory1; child mode is explicitly copied.

After payload preparation, exactly one native `615390` refresh operates on the original uncut artwork, including an admitted empty result. It can change primitive marks, owner/plane summaries and the global indication state. It preserves selection, ordinary dirty state, the live selection identity and existing Undo/Redo. Original archive identities are retained. If the tail changes persisted indication fields, ExactRaw eligibility can still change; the loaded-raster control covers unchanged indication content. The rebuild's no-history publication advances its document preparation generation; this is a runtime currency policy, not native history.

## Live holder and consumer

Live COPY follows `61D410→61CB50(argC=0)`: clone every child without visibility/selection filtering, then normalize the first current/selected elements. Full Common cloning retains typed positions and owner/child modes; `field_14` still uses constructor−1. Original source identities are retained separately from clone identities; explicit target, FloatingKind and live delta do not enter the packet. Raw owner XY, tight bounds and capture frame remain unchanged even after movement.

Live COPY runs no indication tail and leaves the original live pointer, document/selection/floating clocks, history and dirty state unchanged. The export's physical raster blocks are independent of both document and live payload storage. Even direct edits through the public `shared_ptr<Bytes>` cannot alter the producer, or vice versa.

`source_is_current_document` describes provenance relative to the producing Document only. It is not a portable document identity. The packet overload of `prepare_plain_paste` explicitly invokes the existing foreign import, discards local source membership and starts with zero delta/no target. `Document::paste_clipboard` separately binds producer-relative provenance and performs native local target resolution. Existing foreign consumer admission, first-owner DPI retag, frame rebasing, content-selection option and preview/storage bounds still apply. An admitted empty COPY holder cannot be pasted as ordinary artwork.

## Preparation and validation

COPY uses the shared selection-command frozen-source guard, without publication for a live export. Source/floating bytes and identities, selection/mask mutation generation, application flags/global state, attached objects, grid/guide/path and history state are checked after packet/tail preparation. Stop, allocation failure, malformed input and reentrant replacement leave the producer and its existing Redo branch intact. Returned packet construction finishes before that final guard; returning its shared pointer requires no further allocation. Serialized access to Document and borrowed storage remains required.

The guard, packet storage, raw transfer, physical deep copies and indication tail share cumulative storage and work counters, including the frozen source and temporary payload. Map capacity is reserved before cloning, and map/block walks poll stop. Physical copying charges bytes as work; a large sparse FullPlane still pays for present block backing. Partial transfer polls at physical-block boundaries. This certificate does not reproduce native allocation/OOM timing.

Static authority:

- PaintMan Win32: `66E480` query;85053–85079/2903615–2903623 exact family table.
- PaintMan Win32: `674710` COPY dispatch/holder geometry;1038931–1038983 owner count and worker gates;1041036–1041081 unconditional no-live indication tail.
- PaintMan Win32: `672050` factory/subset clone, child filter/mode and empty-shell hazard;946118–946148/947447–947460 child factory dimensions.
- PaintMan Win32: full/subset Common copying;868939–868951 serialized `field_14` at native+14;869252–869298 separate runtime+90 counter.
- PaintMan Win32: FullPlane and partial raster COPY/CUT split;1040278–1040401/1039287–1039557 distinct vector COPY ownership.
- PaintMan Win32: holder fields, live clone, normalization, owner/child full clone.
- rcwCmn Win32: actual32 white key and physical CopyAll;74107–74117 default typed Length.

The [Chinese mirror](zh/selection-copy-contract.zh.md) records the same certificate. The original ordinary-raster certificate validation passes277 direct COPY checks and15/15 related CTest targets (212.09s). The final three query controls were added after that CTest invocation began; the final COPY target is separately rerun1/1. The focused build also rebuilds the actual `paintman_process` C++ consumer.

```sh
cmake --build build/macos-arm64 --target paintman_selection_copy_contracts paintman_clipboard_contracts paintman_paste_content_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_native_storage_contracts paintman_native_cel_interop_contracts paintman_selection_contracts paintman_selection_carrier_contracts paintman_selection_indication_history_contracts paintman_vector_indication_contracts paintman_selection_color_command_contracts paintman_layer_selection_bridge_contracts paintman_selection_layer_bridge_contracts paintman_document_history_contracts paintman_process -j6
ctest --test-dir build/macos-arm64 -R '^paintman_(selection_copy|clipboard|paste_content|floating|floating_transform|native_storage|native_cel_interop|selection|selection_carrier|selection_indication_history|vector_indication|selection_color_command|layer_selection_bridge|selection_layer_bridge|document_history)_contracts$' --output-on-failure
ctest --test-dir build/macos-arm64 -R '^paintman_selection_copy_contracts$' --output-on-failure
```

Direct cases cover all seven depths and selection states, mode5 FullPlane/partial differences, physical edge/A0/present-zero ownership, metadata defaults and normalization, hidden-owner count, query/worker differences, empty-result indication refresh, mixed child DPI2×/0.5×, foreign import/finalization, local/foreign live provenance, loaded-raster ExactRaw, allocation failure, seeded map/work admission and late stop/selection/preference/source/live-byte delivery. Changed Markdown links and ledger markers are checked separately. No original runtime, Windows, UI widget, real pen, mouse control, OS clipboard or printer execution is performed.
