# Ordinary Dust Core Contract

Ordinary `FILTER_DUST` uses an ordered scanline worker on canonical 1/2/8/16/24/32/64-bit offscreens. Discovery, physical block reads, reported bounds, selection cleanup and neighbor voting all affect its output. The [active DUST range tool](filter-dust-tool-contract.md) uses the same worker with a separate adapter.

## Interfaces and ownership

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect target_bounds, const FilterExecutionOptions& = {},
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>& document_bounds,
    std::stop_token = {}, const std::optional<RasterSelection>& = {});

bool can_apply_dust_filter(const DocumentData&);
enum class DustFilterStatus : int {
    Rejected = -1, Cancelled = 0, Skipped = 1, WorkerFailed = 2, Applied = 0x4c3
};
struct DustFilterResult {
    DustFilterStatus status{DustFilterStatus::Skipped};
    std::size_t changed_pixels{};
    bool storage_changed{};
    std::string error;
    bool applied() const;
    bool cancelled() const;
    bool rejected() const;
};
// Member of Document; executes without a cached preview.
DustFilterResult apply_dust_filter(const DustSettings&, std::stop_token = {},
    const std::string& label = "Dust");
// Other Document members; DustFilterPreview is defined in retas/filters.hpp.
DustFilterPreview capture_dust_filter_preview(std::stop_token = {}) const;
DustFilterResult commit_dust_filter_preview(DustFilterPreview&,
    std::stop_token = {}, const std::string& label = "Dust");
// Public members of DustFilterPreview; private storage is omitted.
DustFilterResult run(const DustSettings&, bool cached_preview = true,
    std::stop_token = {});
bool ready() const noexcept;
```

Pass `FilterKind::Dust` and `DustSettings`. Raster bounds and coverage use target-local coordinates. Document bounds subtract the owner origin; child Common origins add no translation. Whole-image calls use the complete offscreen. The caller supplies any selection-state-specific carrier rectangle separately, as described in the [selection contract](filter-selection-contract.md).

Every call prepares a private COW candidate. Cancellation, invalid input, allocation failure or cumulative resource exhaustion preserves the complete input. `DocumentData` calls publish their consumed planes together and set the payload dirty flag of each successfully consumed plane, including successful scans that retain all bytes and backing. Existing source bytes, physical padding and untouched backing pointers remain shared.

The `DocumentData` adapter retains its own target policy: current mode4 selects only the current plane; otherwise it consumes visible decoded raster siblings. Primary-family mode4 Dust rejects. The special plane family `12100001` uses the first sibling of family `11110002`; a hidden first match suppresses the companion, including later matches. Its initial opaque cache uses the same pixel coordinates and white-key transparency. Selected execution requires equal document, owner, plane Common and offscreen DPI. Unselected execution permits a different owner DPI; each target requires matching plane Common/offscreen DPI.

## Ordinary Document driver and history

`Document::apply_dust_filter` owns the settled operation, its selection carrier and typed ROI history. It reads `Document::region_selection` directly. The query and execution gates are separate. Competing modal ownership or floating content rejects before binding.

The query requires a visible current owner and at least one marked, visible, operable child. It does not require owner marks or owner operability and does not gate on busy fields. Families `10000100/10000400/11000800/11001000/18004000` require the active child's mode to differ from4; `10008000/12000200/14002000` also admit mode4. The query does not validate backing. Execution requires canonical decoded raster storage wherever binding or a worker will consume it, with matching plane Common/offscreen metadata and DPI.

Before running any worker, the operation prepares bindings for all children, including hidden, unmarked and nonoperable children. State0 binds each child's full page. States1..4 map the stored selection bounds plus `selectionOrigin-ownerOrigin` by `child0DPI/ownerDPI`, truncating each edge, then intersect with child0's actual page. An empty intersection skips all binding. Otherwise every child receives that same rectangle and clips it to its own page; even an empty per-child intersection owns a binding and a dirty latch.

Execution requires the owner to be marked, visible and operable. An active mode4 child executes alone when visible, including an unmarked current child. Other modes execute marked visible children in stored order. This execution ignores child busy and operable fields; the query may have been admitted by another child.

Each worker independently maps its input bounds plus `selectionOrigin-ownerOrigin` by its own `planeDPI/ownerDPI`. State0 uses the actual carrier rectangle; states1..4 use stored selection bounds. Child Common origins add no translation. This per-worker window can differ from the common history window. Mask cleanup runs only for states3/4, with `request_scale=ownerDPI/planeDPI`, `cell_scale=planeDPI/carrierDPI`, and `offset=ownerOrigin-selectionOrigin`. An explicit carrier DPI is independent of document DPI; an unmaterialized carrier derives its initial size and DPI from the document.

| Driver status | Publication and history |
|---|---|
| `Skipped` /1 | Retain prebinding dirtiness; retain both history directions |
| `WorkerFailed` /2 | Stop at the first empty mapped worker ROI; retain completed workers' writes/backing and every prebinding dirty latch; retain both history directions |
| `Applied` /1219 | Record one typed item, including an empty item when no bindings were made; clear Redo |
| `Cancelled` /0 or `Rejected` /-1 | Discard the complete private candidate, including earlier worker writes and binding latches |

A normally completed nonempty worker counts as successful even without source pieces, storage changes, changed pixels or component damage. `changed_pixels` counts actual sample differences across completed workers; `storage_changed` reports worker materialization. Normal `WorkerFailed` is distinct from invalid input, allocation refusal, resource exhaustion and cancellation. Those exceptional paths use the rebuild's atomic policy.

Typed Undo/Redo copies only each saved binding ROI, lazily captures the opposite and resolves the original owner/plane identities. It preserves outside pixels/backing and later selection, visibility and marks. The [raw-copy rules](filter-dust-tool-contract.md#raw-roi-copies) apply at all seven depths. Bind and replay latch live `raster_modified`; Save clears it. Ordinary native history leaves the generic content revision token unchanged, so an empty item can coexist with a successful unbound write while the document remains clean. Undo of that empty item retains the write. Every accepted publication advances `state_generation`, including no-history and empty-history results, so repeated content tokens at the history limit still invalidate stale work.

The noninteractive MainWindow Dust repeat route uses this Document operation. Only `Applied` updates repeat state and refreshes document views; normal1/2 results retain the native absence of a document notification, even when backing or pixels were published. Interactive acceptance uses the prepared operation below.

The operation accumulates storage and work across source freezing, all worker targets, binding snapshots and history preparation. It precharges both physical selection witness scans and checks cancellation by row. Source bytes, metadata, identities, selection generation, modal ownership and history state must still match before publication. All allocation and history-capacity preparation precedes that final check. Late reentry retains the newer edit and rejects the old candidate.

## Prepared preview and acceptance

`capture_dust_filter_preview` freezes the admitted owner, child layout, complete source bytes and actual selection carrier. The Document must outlive the capture. Its opaque token retains the original baseline independently of subsequent runs. A `run` that acquires the token freezes its parameter packet, invalidates the previous result and starts from baseline. Cancellation or rejection during that work leaves the token unready and the live Document unchanged. Occupancy/reentry refusal preserves the active prepared result.

With `cached_preview=true`, the runner executes the marked driver without prebinding. Normal `Skipped` and `WorkerFailed` still produce a ready token; a failed later worker retains earlier private writes. Acceptance skips the driver, returns `Applied` and clears Redo even when the prepared status was1/2 or no bytes changed. It considers every child with raster bit `10000000`, independently of marks, visibility, operability and mode. Nonraster children retain their records and dirty state.

Cached history maps the stored selection rectangle independently at each child's DPI. State0 binds the child's full page; states1..4 use the same edge mapping as its worker, then clip to that child's actual page. An empty selected intersection skips the entire binding and its dirty latch. Each saved primary copies the captured baseline at the same raw coordinates, without another DPI resampling or origin translation. All-skipped bindings still produce an empty history item and can leave the document clean. Typed replay and native dirty latches follow the ordinary operation above.

With `cached_preview=false`, preparation runs the ordinary prebinding driver and acceptance retains its result policy: normal1/2 publish binding dirtiness and completed writes without a new item; `Applied` records history. This mode models Apply after preview has been disabled and never consumes a prior cached candidate.

The token belongs to one Document and is consumed once across all aliases. Calls are serialized: join the worker before reading `ready()` or accepting. An occupancy guard rejects same-thread `run`/accept reentry before replacing prepared storage. Acceptance prepares all capacities and baseline ROI snapshots, checks deep source bytes, identities, generations, selection and competing ownership, then publishes only the prepared raster slots. Untouched captured tiles regain their matching live COW pointers. Allocation refusal or stop preserves the live Document and leaves a ready token retryable. The shared resource cap includes capture, one run and acceptance, with all three physical selection witness passes charged before cloning the mask.

FilterDialog's full-resolution acceptance worker uses this token. Its existing preview checkbox chooses cached or uncached preparation. Setup saves settings for normal status1 or1219, updates repeat only for1219, and refreshes document views for all normal outcomes. Sampled visual previews retain their separate Raster path. The rebuild keeps preview pixels private until acceptance; discarding the token on Cancel retains current Document bytes, padding, backing, dirty state, history and settings.

The static original instead writes preview pixels into live offscreens, restoring every raster child from its baseline before the next run. Its `+40` array holds pre-preview baselines, not filtered output; cached acceptance builds history from those baselines while retaining the live preview. The rebuild models that final publication with private candidates. The original reads live selection at Apply; the rebuild's stale guard requires the captured selection and generation to remain unchanged. Original suppressed-run preview profiles and arbitrary externally supplied baseline overrides remain outside this token contract.

The static preview path is baseline initialization `6577A0`, reset `657920`, run `653250`, and cached acceptance `657700 -> 6540D0 -> 449570 -> 44C4E0`. Cancel restores the original parameters and raster baselines through `6E24A0 -> 6531F0`. These paths establish the baseline direction and per-child history windows; the private token is the rebuild's ownership mechanism.

## Parameters and typed predicates

Pixel size truncates `binary64(binary64(double(size_px) / owner_dpi) * plane_dpi)`. Raster calls use their own DPI for both values. Metric size follows `rtDouble2Int(binary64(binary64(size_mm * plane_dpi) * reciprocal25_4))`, where `reciprocal25_4 = 0x1.42850a142850ap-5`. Derived sizes retain the rebuild's 0..20,000 saturation, including positive overflow. A converted zero still executes discovery and block reads.

| Depth | Ordinary transparent sample | White-key mode5 transparent sample |
|---|---|---|
| 1 / 8 | raw zero | raw zero |
| 2 | raw zero | every code except3 |
| 16 | alpha byte zero | alpha byte zero |
| 24 | no backed sample | exact white BGR |
| 32 / 64 | alpha zero | alpha zero or exact white RGB |

Opaque removes nontransparent components. Transparent fills transparent components. At depth greater than1, both modes freeze an initial 1-bit opaque cache over present source pieces within the work rectangle. Flood reads can add zero blocks to that cache; later outer pieces observe its updated physical presence. At depth1 the flood reads the actual original surface.

ExactColor also reads the actual surface. Its equality worker has leaves only for depths1,8,32,64. The RGBA leaves merge two alpha-zero samples despite different latent RGB; Exact32 mode5 also merges all white RGB with alpha-zero samples. Exact64 keeps white separate. At2/16/24 bits the equality predicate is uniformly false, so an eligible seed can flood the whole page rather than producing an immediate content no-op.

## Discovery and physical storage

The worker scans work pieces in tile-row order and samples within each piece in row-major order. Each eligible seed creates a fresh scanline component. A LIFO stack stores spans and directions; probes occur before some span-bound checks, including rightward lookahead after a failed left scan. Each first probe freezes its complete logical block's equality predicate.

Source reads use write locks in the depth1 and ExactColor paths. They materialize missing original blocks before size, strict containment or actual-mask checks. New storage is raw zero at1/2/8/16 bits, white BGR at24 bits and transparent white at32/64 bits. Original bytes and tail padding retain their identity. A completely missing source has no eligible initial piece and remains missing.

The reported rectangle preserves native span-endpoint updates. It can differ from the tight extent of all discovered bits, notably for a one-row image. The worker exports only bits inside that reported rectangle into a physical component mask, then ORs that mask into global visited. Visited suppresses later seeds; it does not restrict a later flood. Each eligible attempt finally restores the write-locked original cursor at its seed, including attempts rejected by size or containment.

Both reported dimensions must be at most the converted size. Every reported edge must lie strictly inside the work rectangle. Qualified state3/4 coverage then clears component points inside the physical carrier; points outside that carrier retain membership. Cleanup optimizes zero component blocks in its mapped job, before clipping to carrier extent; each touched block checks its complete logical exported mask. Neighbor voting and final fill consume this physical mask after cleanup. Excluded component points can become replacement-color neighbors.

Neighbor selection visits retained component samples in row-major order and tests L, R, U, D. Each external adjacency contributes a vote. Color reads also materialize original blocks under the outer write lock, including blocks without retained component points. The final fill visits present component blocks; a nonzero-alpha payload can allocate target blocks, while a transparent payload skips missing target blocks. Final fill retains zero target backing and performs no target Optimize.

For the special companion, outer row setup resets its cursor. Voting moves that cursor to each tested external neighbor, including a neighbor rejected by the companion predicate. The native post-attempt restore moves the visited surface instead of the companion, so the next seed gate can read the retained neighbor cursor. The worker preserves this behavior and the separate actual-seed recheck inside discovery.

## Neighbor keys and replacement

Native keys use `R | G<<8 | B<<16 | A<<24` or WORD lanes at shifts0/16/32/48; stored raster bytes remain BGR(A). Votes use unsigned ascending key order, and ties retain the first key. BYTE selection admits a key with nonzero alpha. WORD selection instead tests key byte3, the high green byte; a transparent WORD key can therefore win. Cached Opaque/Transparent retains white neighbor alpha even in mode5. Exact32 mode5 clears white neighbor alpha before voting.

Opaque uses the target's typed default. A nonempty vote set with no admitted key uses the same default: zero at1/2/8/16 bits, white BGR at24 and transparent white at32/64. An empty vote set skips filling. Depth1 Transparent writes1 and ExactColor flips the seed bit. Set32 converts low-depth colors using `gray=(R+4*G+2*B)/7`; depth2 uses alpha128 and gray127 thresholds, depth8 writes `((255-gray)*(alpha+1))>>8`, depth16 writes `[alpha,gray]`, and depth24 writes exactly three BGR bytes. WORD replacement preserves all four WORD lanes.

`Applied` reports normal worker completion for a nonempty clipped ROI, independently of pixel changes, backing changes and positive component damage. An all-missing source, zero-size scan or zero coverage mask can therefore return `Applied` with zero changed samples and unchanged backing. An empty clipped ROI returns `Unchanged`; cancellation and rejection retain their distinct statuses. `changed_pixels` counts final raw sample differences and logical RGB24 samples that acquired backed opaque-white storage. Canonical [CEL/DGA saving](native-storage-contract.md) separately optimizes empty coverage blocks. Undo/Redo retain the complete pre-save bytes and topology.

## Limits and evidence

Canonical metadata requires positive dimensions in the raw coordinate range, a representable area, positive finite DPI, canonical color order and exact, in-range tile backing. Settings require mode0..2, finite millimeters0..1,000 and pixels0..20,000. Consumed targets share work and storage counters. Accounting includes source retention, five guarded bitmaps, tile-presence maps, scanline stack growth, vote nodes, actual scans, block initialization/cloning and final comparison. These limits and atomic publication are modern policies.

The bitmap reader uses a zero sentinel for logical out-of-range lookahead. Original `5F68D0` allocates an extra DWORD per row, but a `width+1` probe at widths congruent to31 modulo32 can exceed that row. The rebuild keeps ordered valid probes and safely returns zero for the extra logical read.

The selected static originals are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan supplies `6618A0 -> 6614D0 -> 660F00`, cache builder `660330`, seed/component gate `65FF20`, equality `5F4970`, lazy loader `5F7300`, scanline `5F7A70`, reported-mask export `5F57D0`, selectors `660580/660640/660700/660930` and final fill `660B70 -> 5E7120`. rcwCmn supplies typed predicates, RTCOLORREF getters/setters and clear values. The wrapper `6614D0` returns false at an empty mapped page intersection; `660F00` returns true on normal completion, and `6618A0` forwards that Boolean independently of component damage. The ordinary query is `6552E0`, the driver is `651960`, and the transaction is `6540D0 -> 449720 -> 44C4E0`; item destruction releases snapshots without replay. `430A70` broadcasts the document notification independently of dirty counters. The kernel preserves the observed operation order; this is static reconstruction rather than original execution.

`tests/filter_dust_preview_contracts.cpp` checks cached status1/2 acceptance, preview-disabled ordinary publication, independent mixed-DPI history windows, baseline reset, seven-depth no-write history, hidden raster/nonraster scope, backing identity and physical tails, allocation/stop refusal, alias reentry, parameter freezing, stale source and single-use ownership. `tests/filter_dust_document_contracts.cpp` checks the query/driver gates, seven-depth no-write history, common versus worker ROI, normal-failure partial publication, empty clean history, independent carrier DPI, Save and generic-history interleaving, identity reorder, allocation/stop refusal, late reentry, the100-item history limit and cumulative budgets. `tests/filter_dust_contracts.cpp` checks typed raw literals, key ordering, full WORD latent payloads, zero-size floods, all-missing sources, successful no-write scans and their current Document consumer history, diagonal lookahead, one-row reported masks, neighbor-only allocation, component Optimize, companion cursor retention, selection, COW, limits, cancellation/allocation failure, Document rollback, actual history and CEL reopen.

```sh
cmake --build build/macos-arm64 --target paintman_filter_dust_preview_contracts paintman_filter_dust_document_contracts paintman_filter_dust_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_dust_preview|filter_dust_document|filter_dust|filter|filter_selection|filter_tool|document_history|native_cel_interop)_contracts$'
```

Sampled visual previews and live preview display, the `DocumentData` helper's selected mixed-DPI projection, inconsistent Common/offscreen DPI transfers, custom clear values and the other ordinary filter kinds' native outer drivers remain separate capabilities. The active DUST tool shares these scanline/storage semantics and uses its own [ROI history and storage/prelude publication](filter-dust-tool-contract.md#results-and-history-boundary). Original runtime pixels, arbitrary x87 state, other versions, Windows, mouse and physical pen validation remain unverified.
