# Stamp Tool Contract

## Scope and ownership

`StampTool` is a headless clone-stamp core for integer coordinates in the selected layer-owner grid. A capture binds one source document and plane; each stroke freezes the current source and destination data into a private candidate. Source and target planes may use different DPI values: the tool maps each event into its plane grid, then reads source pixels one-for-one without resampling. `finish` publishes the raster and one history item together, while cancellation, stale state, allocation failure, and admission errors discard the candidate.

The current profile accepts normal raster planes at every canonical storage depth, as both source and target: depths 1, 2, 8, and 16 with color order 0, depth 24 with order 4, and depths 32 and 64 with order 3. The target's opacity mode must be Normal (`1`), AlphaOnly (`4`), or the bounded white-key mode (`5`). Each plane must agree with its own dimensions and owner/document metadata; the plane DPI may differ from the document DPI and from the captured source plane DPI. A target must be visible and editable, with no floating selection. An active selection clips writes through its bitmap; compact FullPlane and Rectangle selections without bitmap backing are normalized by the adapter. Calls and document edits are serialized by the caller.

```cpp
struct StampPoint { std::int32_t x{}, y{}; };
struct StampToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{};
    Rect dirty{}, document_damage{};
    std::uint64_t changed_pixels{}, dabs_emitted{};
    std::string error;
};

class StampTool {
public:
    void capture(std::shared_ptr<Document>, std::size_t layer,
                 std::size_t plane, StampPoint source_anchor);
    void clear() noexcept;
    bool has_source() const noexcept;
    std::unique_ptr<StampToolSession> begin(
        std::shared_ptr<Document>, const StampToolSettings&, StampPoint first,
        std::stop_token = {});
    std::unique_ptr<StampToolSession> begin_sample(
        std::shared_ptr<Document>, const StampToolSettings&, StampPoint first,
        double pressure, bool millimeters = false, std::stop_token = {});
};

class StampToolSession {
public:
    StampToolResult update(StampPoint, std::stop_token = {});
    StampToolResult update_sample(StampPoint, double pressure,
                                  std::stop_token = {});
    StampToolResult finish(StampPoint, std::stop_token = {});
    void cancel() noexcept;
    Raster raster() const;
};

class Document {
public:
    void commit_raster_selection(
        DocumentData&& before, const RegionSelection& before_selection,
        RegionSelection after_selection, const std::string& label);
};
```

`commit_raster_selection` is an additive Document API used when a stroke can materialize selection-mask blocks. It records the raster edit and exact before/after selection state in one undo entry. `Document` and its history record layout remain unchanged; callers that only use the existing Stamp and Document APIs need no signature migration.

The original `begin` and `update` APIs remain convenience calls that submit pressure `1`; active pressure flags therefore use full pressure for those calls. `begin_sample` and `update_sample` carry event pressure as binary64; active pressure is checked as finite in `[0,1]` and stored as F32. A raw nonzero `PressureOn` or `PressureOnOpacity` enables sampling. The native setter normalizes each signed raw flag to zero or one for execution, while the PFF codec retains its original signed bits. Size and opacity gates are independent. Inactive pressure is not validated.

The caller begins at the first destination point, sends intermediate points through `update_sample`, and releases through `finish`. A one-point CLI gesture uses its begin pressure. For a multi-point gesture, the final CLI sample contributes its position but its pressure is ignored. The release walk interpolates from the last intermediate sample toward endpoint pressure zero when either normalized pressure flag is active, or one otherwise. A zero-length release's only candidate retains the preceding sample. Native per-step F32 additions are not clamped, so a release can produce a slightly negative signed radius; the implementation preserves that radius until a derived geometry domain becomes unsafe.

## Source and target depths

The source and target depths are independent. The tool reads each source sample through the raw native getter for its storage depth and writes it through the native destination writer for the target depth. No display color or Common LUT is applied, and `Raster::pixel`'s generic low-depth coverage view is not used for these mappings.

Raw source samples, expanded to 16-bit lanes:

| Source depth | Physical sample | Raw color |
|---|---|---|
| 1 | MSB-first bit | Set: black, alpha `FFFF`; clear: all zero |
| 2 | MSB-first 2-bit code, four per byte | Code 3: opaque black; code 2: opaque white; codes 0 and 1: all zero |
| 8 | One byte | RGB 0, alpha `byte * 257` |
| 16 | `[A8, G8]` | RGB `G8 * 257` each, alpha `A8 * 257`, including latent gray under zero alpha |
| 24 | `[B8, G8, R8]` | RGB expanded, alpha `FFFF`; exactly three bytes per sample |
| 32, 64 | BGRA bytes / WORDs | As stored, including RGB under zero alpha |

Destination writers:

| Target depth | Writer input | Result |
|---|---|---|
| 1 | Source alpha high byte, optionally Gaussian-filtered | Bit set when the byte is strictly greater than 127, cleared otherwise |
| 2 | Same byte | Code 3 (black) when the byte is at least 127, code 0 otherwise; code 2 is never written |
| 8 | Same byte | Stored directly |
| 16 | Unweighted source RGB high bytes | `[A=255, G=floor((R8 + 4*G8 + 2*B8) / 7)]` |
| 24 | Unweighted source RGB high bytes | `[B8, G8, R8]`, opaque |
| 32, 64 | Source RGBA with pressure-opacity weight | WeightCopy (modes 1 and 5) or AlphaWeightCopy (mode 4), as described below |

The 1/2/8-bit writers use the source alpha byte and ignore source RGB and the independent pressure-opacity weight; size pressure still changes geometry and spacing. The target-1 threshold (`> 127`) and the target-2 threshold (`>= 127`) differ in the native writers and are kept distinct. The 16/24-bit writers take the high byte of each source WORD (not `/257`) and ignore source alpha, opacity, Gaussian weights, and the WeightCopy/AlphaWeightCopy choice; mode 4 also copies RGB through this writer. Red, green, and blue 255 map to target-16 gray 36, 145, and 72. Consequently a source-16 sample with zero alpha writes its latent gray as opaque gray, and a 1-bit or 8-bit source writes opaque black even where its alpha is zero.

For example, source alpha bytes `[0, 127, 128, 255, 128, 127, 255, 0]`, or the WORDs `[0000, 7FFF, 8000, FFFF, 80FF, 7F00, FF00, 00FF]`, both produce the target-1 byte `3A`.

**Source backing.** A 1/2/8/16/24-bit source must bind an already-present physical tile at the capture anchor and at every sample the stroke actually uses. An unbound or absent used sample rejects the entire session atomically: no destination bytes, tile topology, selection, or history are published, and the failed preview is the stroke preimage. A sample skipped by the selection or the live mask, and an unbound cursor advance after the last used sample, are allowed; zero opacity still samples and does not excuse a missing tile. Source tiles are never allocated. A rejected recapture keeps the previous source, alignment, and pending session epoch. This present-only rule is a bounded modern safety policy: the native missing-source allocator state and erase payload are not recovered. A 32/64-bit source keeps its transparent-white fallback for unbound or absent samples.

**Target tiles.** The private copy-on-write adapter materializes whole tiles: 8,192 bytes at depth 1, 16,384 at 2, 65,536 at 8, and 131,072 at 16, all zero; 196,608 bytes at depth 24, filled with `FF` (opaque white). It keeps complete original backing and adjacent packed samples, and the walk precharges actual tile sizes and the cursor prefetch footprint. A new 24-bit tile can therefore change logical colors inside the dirty rectangle even when every source sample is masked.

**Target color projection.** Begin references, live masks, and `changed_pixels` read targets through a private native-color projection: depth 1 and 8 as black with coverage alpha; depth 2 with codes 0 and 1 as equal raw-zero transmit, code 2 as opaque white, and code 3 as opaque black; depth 16 as alpha/gray; depth 24 as opaque BGR. Missing or outside 1/2/8/16/24-bit samples read as raw zero. Targets 32 and 64 keep the snapshot getter convention below.

## Stroke state and rasterization

For repeated strokes on one destination document and plane, the first stroke point establishes alignment against the captured source anchor. Recapturing or clearing the source invalidates active sessions. Replacing the captured source plane invalidates the binding. A later destination document resets alignment; replacing its selected plane requires a new capture.

The integer walker visits inclusive grid positions with native spacing carry. An unchanged update is ignored, while `finish` walks its terminal pair. Positive interval produces `interval * 0.01` spacing; a nonpositive interval disables spacing suppression. Spacing uses the F32 doubled base radius, optional size pressure, binary64 interval, and the legacy integer-converted distance.

Pattern `0` draws hard-edged square dabs and forces effective hardness to `100`. Pattern `1` draws integer-circle spans and uses the active hardness in `[0,100]`. For Pattern `1`, hardness below `100` expands the F32 radius by `F32(radius * factor)`, where `factor` is evaluated in order as binary64 `(((100 - H) * F32(0.01)) * F32(0.75)) + 1.0`; the exact F32 operand for `0.01` is `0x3c23d70a`. The dab also uses a separate 193-entry Gaussian table built from `trunc(4096 * exp(-i*i/8192))` using the macOS binary64/libm exponential path. This is a source-model reconstruction, not an x87 runtime match claim. Pattern `0` does not read or validate hardness.

Pixel width uses `width_px >> 1` as the base radius; thus odd pixel widths round down before dab sizing. Millimeter width uses the target plane DPI and native binary64 factor `0x3f942850a142850a`, then stores the radius as F32. The active width must be finite and nonnegative. The stored base radius and its doubled spacing diameter must fit binary32. The signed diameter after pressure and hardness adjustment must fit an int32 together with the Gaussian map's extra entry. A soft map needs a positive size. CLI `--pen-mm` selects millimeters by default; for Stamp, an explicit `--units px` or `--units mm` overrides that implied choice. `--units mm` without `--pen-mm` uses the loaded millimeter preference.

The clone source origin is derived before clipping. Square fill uses the clipped destination origin when adjusting the source origin; integer-circle fill keeps its original integer origin and span. Pressure changes the geometry radius and the independent terminal opacity weight; it does not scale source RGBA. On 32-bit targets, opacity pressure becomes an 8-bit weight. On 64-bit targets, the byte is expanded by `257`. AlphaOnly mode uses the alpha-weight terminal and preserves destination RGB; its alpha update uses the native unsigned word arithmetic. For example, a fully weighted clear source (such as a clear 1-bit sample) over nonzero destination alpha leaves alpha lane 1 (`Pixel.a` 257 on 32-bit targets, 1 on 64-bit targets), while zero destination alpha stays 0; ordinary WeightCopy writes raw zero RGBA for the same source. Normal and white-key modes use the ordinary WeightCopy terminal; white-key mode changes the match predicate only. Allocated source samples with zero alpha retain their RGB channels.

Any nonzero `MaskMode` enables a live target-pixel predicate. At each `begin`, the tool reads the current destination pixel at the first point and freezes its high-byte RGBA reference for that stroke. Low-depth and 16/24-bit targets use the native-color projection described above; for depth 2, codes 0 and 1 compare equal and white code 2 differs from black code 3. The rest of this paragraph describes 32/64-bit targets. If that read-lock/Get64 operation is outside the raster or has no allocated tile, the reference is raw zero (black with alpha zero); an allocated alpha-zero pixel retains its stored RGB. A live mask query on an absent target tile instead binds the destination offscreen and observes its transparent-white clear value. Stamp source sampling has a third distinct path: an unbound or absent 32/64-bit source sample returns transparent white without changing the target mask reference. Normal mode accepts a target pixel with the same RGBA bytes, and also treats any two alpha-zero pixels as equal regardless of RGB. AlphaOnly mode compares the alpha byte alone. White-key mode (`opacity_mode=5`) also accepts two pixels whose high-byte RGB is `FFFFFF`, regardless of alpha. The predicate reads the evolving destination candidate for each dab pixel, so writes from earlier dabs in the same stroke can affect later mask queries. Mask mode does not shorten the geometric walk or dirty rectangle; a nonempty masked stroke still records history, even when every candidate pixel is rejected.

Owner-local input points are mapped to the destination plane by first computing `planeDPI / ownerDPI`, then multiplying each coordinate and applying the native FTOL-toward-zero conversion. Source capture points use the corresponding source owner and source plane DPI. The captured integer source offset is then advanced one source pixel for each destination pixel; mixed-DPI sampling does not scale or interpolate the clone neighborhood. Damage maps all four plane-space edges independently with the ratio `ownerDPI / planeDPI`, applies FTOL to each edge, then adds the layer owner's document-space origin.

Selection queries use the selection layer's bitmap coordinates. The adapter subtracts the destination owner origin from the selection origin, then maps the destination plane coordinate by `documentDPI / planeDPI`. Selection X uses FTOL toward zero; selection Y uses the runtime `rtDouble2Int` rounding path, so the two axes intentionally differ at fractional coordinates. Existing bitmap bits are authoritative even outside stored selection bounds. An active state with no bitmap is admitted only for FullPlane and Rectangle: the adapter builds bits for `bounds intersect physical carrier`. Missing bitmap backing for Mask or VectorIndicated rejects this profile. A backing bitmap with no allocated blocks is valid and masks every pixel. Rejecting null Mask or VectorIndicated backing is this adapter's bounded admission policy; native code assumes its selection owner and child exist before reading the offscreen. Ordinary selection images are created at document DPI with zero offscreen origin; imported or later-transformed offscreen origins and resolutions are outside this adapter.

Stamp uses its own source-row cursor. At a row start it binds only if the coordinate is within logical width and height and the corresponding 256-pixel tile exists. Once bound, horizontal reads continue through that tile's physical right edge, including same-tile bytes beyond logical width. Crossing a 256-pixel tile boundary repeats the logical-bounds check. A cursor that starts beyond logical width cannot bind by advancing; a negative x cursor can advance to zero and bind. Each row checks logical y, so physical rows beyond logical height are not sampled. Native cursor strides are one bit, two bits (a byte every four samples), and 1, 2, 3, 4, and 8 bytes for depths 8 through 64. An unbound or absent 32/64-bit source tile yields transparent white; for lower source depths the backing rule above applies. This padding behavior is specific to Stamp and does not change other raster getters.

The native live target mask points to the same offscreen as the destination, so both operations share one cursor. Square fill moves it to the clipped left edge of each row before the mask row move. Circle fill first moves the carried X coordinate to the top row, then moves Y while retaining X before each span; each visited pixel advances X even when a mask rejects the write, and terminal `NextY` can materialize a tile. Selection bitmap queries use a separate cursor and can materialize present-zero mask blocks. These physical cursor effects are charged to the stroke budget before copy-on-write allocation. The reported `dirty` rectangle is the clipped geometric footprint in plane coordinates; `document_damage` converts its edges to document coordinates and adds the owning layer origin. Plane metadata origins do not remap Stamp coordinates.

## Publication, snapshots, and limits

`capture` stores a lifetime-safe document reference and stable source-plane identity. `begin_sample` freezes source pixels at stroke start, so copying within the destination samples the private pre-stroke raster. `raster()` returns a detached deep copy because raster tiles expose mutable storage. A nonempty geometric dirty rectangle creates one history item at `finish`, even if the resulting pixels match the preimage or the live masks reject every pixel. If selection reads created or changed physical mask-block presence, the same history entry stores the exact selection state, bits, and block topology alongside the raster. A fully off-canvas stroke can emit dabs without publishing. `changed_pixels` counts final logical color differences from the stroke preimage inside the geometric dirty rectangle, not repeated writes. It is a modern result counter, not a recovered native counter: target 1 and 8 compare coverage, and targets 2, 16, and 24 compare native colors. A target-2 code 1 to code 0 change alters raw storage and history but counts 0; white code 2 to black code 3 counts 1 although alpha is unchanged. Materializing an absent tile as stored zero counts 0. Copy-on-write or prefetch changes outside the dirty rectangle are not counted.

Before publication, the session checks captured generations, source and target plane identity, document data (including each layer's live vector allocator state, `Layer::runtime_vector_high_water`), raster bytes, and selection state/content. It prepares history and publication resources before the last stop-token poll. The final raster/history publication section is not interruptible. A pre-publication cancellation, stale capture, allocation failure, or resource-limit error publishes no pixels or history. This atomicity is the modern adapter policy; native rollback after every lower-level write is not established.

The session never runs storage Optimize, and Undo/Redo restore the exact raw bytes and tile topology. Canonical Save applies native Optimize afterward: present-zero tiles of 1/2/8-bit targets can be pruned, an opaque black 16-bit tile is kept, and a 24-bit tile whose logical BGR is all zero is deleted although it was opaque black, after which a missing 24-bit sample reads as transparent zero. See the [Native Storage Optimize Contract](native-storage-contract.md).

The caller serializes access. Before sampling, Stamp validates the source and target plane layouts, projected coordinates, offsets and tile lengths. It freezes each distinct backing once per document. Snapshot chains must be acyclic and retain their length during capture. A changed source, cancellation or failure leaves the unpublished gesture private. The caller checks `cancelled`, `stale` and `error` separately. Clipped dab visits, tile storage and snapshots follow [resource accounting](resource-accounting-contract.md).

## Preferences and CLI

`StampToolSettings` maps the eight bare `Tool\\StampTool` fields: `PenWidthMm`, `PenWidthPx`, `PressureOn`, `PressureOnOpacity`, `MaskMode`, `Hardness`, `Interval`, and `Pattern`. Loading changes only fields with valid payload widths. Storing merges the owner fields into the archive and preserves unshadowed records by default. Preference retention is separate from drawing admission: the core supports any signed `MaskMode` value as off (`0`) or on (nonzero), Pattern `0` or `1`, active Pattern-1 hardness `0..100`, and the geometry and target profile described above.

The constructor defaults are `PenWidthMm=3.0`, `PenWidthPx=30`, both pressure flags `0`, `MaskMode=0`, `Hardness=100`, `Interval=25`, and `Pattern=0`. Pixel and millimeter width values remain independent in the preference record; the active unit selects which width the stroke reads.

The production CLI accepts an input CEL/DGA, output path, and `stamp` operation. `--source` selects an optional separate source file; otherwise the input document is the source. `--layer` and `--plane` select the target first. With the default same-file source, omitted source layer and plane then fall back to those same selected target indices. Explicit `--source-layer` and `--source-plane` can choose another source; when a separate `--source` is supplied, omitted source indices use that file's current layer and plane. `--source-point` is required, as is at least one ordered sample. `--selection x y width height` creates a page-contained rectangular selection; `--selection-all` selects the full page. The CLI rectangle is intentionally narrower than the core's runtime bitmap-selection API.

```sh
paintman_process input.cel output.cel stamp \
  --source-point 12 18 \
  --stamp-sample 40 50 0.8 --stamp-sample 55 60 0.6 \
  --pattern 1 --hardness 60 --pressure-on 2 --pen-mm 0.7 --units mm \
  --layer 0 --plane 0 --prefs preferences.pff
```

`--stamp-point x y` is shorthand for pressure `1`; `--stamp-sample x y pressure` preserves the ordered pressure events. Loaded PFF values apply before explicit flags. The command writes one output file only after the stroke succeeds and then emits JSON with `performed`, `changed_pixels`, and `dabs_emitted`. `stamp-prefs` has a separate route: its first positional argument is the archive input, so `-` creates defaults, for example `paintman_process - stamp.pff stamp-prefs --pen-px 8`. The drawing operation accepts preference data with `--prefs path.pff`.

## Boundaries and evidence

Stamp does not currently expose a tool panel, Canvas pointer route, tablet driver integration, UI sampling/copy gestures, Shift locking, or an anti-aliased dab mode. It does not implement vector or non-normal layer families, noncanonical color orders, custom runtime clear values, or the native missing-source allocation path. Opacity modes 1, 4, and 5 are admitted; mode 5 uses the bounded white-key predicate described above. Selection states 1–4 are supported only when backed by ordinary raster bits or by the compact FullPlane/Rectangle adapter; other owner families and unknown offscreen origins/resolutions remain outside the profile. A headless core and CLI do not add a selectable UI entry.

The native backend evidence is summarized in Stamp backend analysis. Shared dab, circle, Gaussian and terminal paths are covered in raster stroke analysis; native pressure option handling is covered in pressure setting analysis. Selection materialization and mask-record setup follow `sub_5472E0` (ASM `538143..538466`); the per-stroke destination reference follows `sub_56FBB0` (`602561..602722`). Mask comparison uses `IsMaskCompare` and `IsMaskFreeX` in rcwCmn Win32 (`140287..140389`, `142330..142493`). Those routines confirm that the live mask and destination use the same offscreen cursor, including mode-5 white-key matching. Owner/plane coordinate conversion follows `sub_61F6F0`, `sub_61F830`, and `sub_61F9A0` in PaintMan Win32. Rectangle and circle fill cursor order follows `RectFill` and `CircleFill` in the runtime assembly (`163247..163512`, `164513..164995`). Source cursor traces include `sub_537420`, `sub_537240`, `sub_56FEB0`, `sub_5703D0`, and RVA `0xD40949..0xD40994`. These are static source findings. The original executable was not run for a pixel golden; target behavior is PaintMan 6.6.0, the version of the available static/runtime binary (6.6.0.0). macOS tests validate this implementation, not original-runtime or UI parity.
