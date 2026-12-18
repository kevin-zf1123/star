# ToneCurve document driver contract

## Interfaces and ownership

```cpp
FilterDriverResult Document::apply_tone_curve_filter(const ToneCurveSettings&,
    std::stop_token = {}, const std::string& label = "Tone curve");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

Ordinary ToneCurve uses the [shared Document preparation and typed history protocol](filter-gaussian-document-contract.md). A preview owns a deep baseline and immutable selection, binds to its originating Document and shares a single-use token across aliases. Callers serialize access, join the worker before accepting and keep the Document alive. Each run starts from baseline; successful acceptance consumes all aliases.

The public profile accepts interpolation0 for quadratic B-spline or1 for Bezier, with four records in master/red/green/blue order. Spline accepts 2..32 points per record; BYTE Bezier accepts 2..10, including external loaded records with 5..10 points. The original point editor produces at most four Bezier points. Point coordinates lie in 0..255 and x strictly increases. Ordinary Document execution uses BYTE tables at every target depth; the standalone full-WORD Bezier builder accepts 2..4 points because its native caller has a smaller temporary buffer. Both the Document entry and preview run copy all four records into fixed stack storage before their first allocating settings copy. Allocation callbacks can change the caller's vectors without changing the captured request.

Command query accepts visible owners in `10000100`, `10000400`, `11000800`, `11001000` or `18004000`, with a valid current child and a marked visible operable child. Raster execution accepts the four excluding `10000400`; Apply/repeat on that family perform no ToneCurve operation, while Setup retains accepted parameters from an ownerless settings-only dialog. Chart and Adjust keep independent consumers.

Owner execution requires its mark, visibility and operability. A visible active mode4 child executes alone regardless of its own mark or operability. Other modes visit marked visible children in saved order. Canonical24/32/64-bit storage executes;1/2/8/16-bit children return normal worker false. Common dimensions/depth match raster storage, while owner, child Common, raster and carrier DPI may differ.

## Tables and numerical sampling

Four fresh256-entry BYTE tables are built at every target depth. Each final channel table is `master[channel[input]]`. The [ordinary physical table worker](filter-contrast-document-contract.md#byte-tables-and-physical-storage) supplies entry00 allocation, sparse-block handling, alpha gates and RGB24 fourth-byte writes. At64 bits it maps RGB high BYTEs, writes `mapped << 8` and gates RGB with the complete alpha WORD. Mode4 applies the composed red table to alpha's high BYTE, clearing its low byte and retaining RGB. Mode5 uses the normal alpha gate.

### Spline

The builder samples the control span over256 entries. Two-point records compute the slope first, then `slope*(x-firstX)+firstY`, add0.5 and truncate. The running x starts at firstX and advances by `span/256`, so the final control endpoint is excluded. A default single table maps255 to254; master/channel composition maps255 to253. Points `(0,0),(3,104)` map BYTE index144 to58 under the preserved binary64 operation order.

For three or more points, each control segment has32 subdivisions and uses extrapolated endpoint controls. The quadratic sample uses `(c*p2+b*p1)+a*p0`, where `a=(1-t)^2/2`, `b=t-t*t+0.5`, and `c=t*t/2`. Each adjacent sample pair starts its own local grid:

```text
step = control_span / 256
x = min(previous.x,current.x) + offset
index = trunc0((x-firstSampleX) * binary64(1/step) + 0.5)
offset = 0, step, ... while offset <= abs(current.x-previous.x)
```

Each visit linearly interpolates y with slope computed before multiplication, adds0.5 and truncates into the table. Later visits overwrite earlier values at the same index. A zero-distance pair writes once using previous.y. For `(0,0),(128,128),(255,255)`, a single table has index129→129 and255→254. For `(0,0),(64,255),(255,255)`, index10 maps to34.

Rounded local grids can leave entries unwritten. For `(0,0),(1,1),(14,14),(49,49)`, the binary64 model skips BYTE index128: adjacent normalized values127.49999999999999 and128.5 round to127 and129. The original allocates its integer scratch without initialization; that entry has no statically determined native value. The rebuild initializes unwritten entries to zero in both BYTE and WORD domains. This deterministic memory policy also applies to ordinary Document and Adjust consumers. Assigned entries retain the recovered writes and overwrite order.

### Bezier

Two points use the RT-rounded line and constant prefix/tail fills. Three through ten points use1024 samples at `t=i/1024`, `i=0..1023`. De Casteljau evaluates `(1-t)*p+t*q` at each level, then uses the existing `rtDouble2Short` conversion. The rounded x is constrained by the preceding sample and endpoint x coordinates. Repeated x writes retain the last sample; the final endpoint starts the constant tail fill. Sampling flows directly into that fill.

For `(0,0),(64,255),(128,0)`, the final table entry32 is97: sample260 overwrites earlier samples at that x. For `(0,0),(85,255),(170,0),(255,255)`, entry64 is112. A two-point Bezier identity retains255, so ordinary64-bit output writes `0xff00` at white rather than retaining the low byte.

For the five-point record `(12,18),(48,220),(106,35),(190,238),(244,61)`, BYTE entries12/96/128 are20/130/135; entries0..11 are18 and244..255 are61. For the ten-point record `(7,230),(24,15),(43,210),(67,40),(93,190),(121,20),(151,225),(180,55),(216,205),(249,12)`, entries7/96/248 are224/117/15; entries0..6 are230 and249..255 are12. A default Bezier master is identity, so these values also describe final channel tables. The tail overwrites the last sampled endpoint in both records.

Raster/DocumentData adapters retain their full WORD table domain at64 bits: Spline control coordinates scale by256 and Bezier coordinates by257. Their three/four-point WORD Bezier uses 65,536 samples at `t=i/65536`, `i=0..65535`. The evaluator sign-extends the low16 bits of rounded x and y; the caller constrains x by the previous and endpoint coordinates, then stores the low16 bits of y. Five or more points reject before publication in this full-WORD profile. Adjust rendering uses BYTE tables, admits loaded records through ten points even for64-bit output, and retains its separate `mapped*257` writer.

## Selection, history and limits

ToneCurve shares the [Contrast selection predicate and normal-result policy](filter-contrast-document-contract.md#selection-and-history). States0/1 scan the actual target page. States2–4 first intersect the unscaled stored bbox plus the selection-to-owner translation with that page. Each pixel then tests the inverse Common-DPI coordinate `q=trunc0(pixel*ownerDPI/childDPI)` against that rectangle; states3/4 also read the original carrier bit at `q-translation`. Raster and carrier DPI add no scale to this predicate. An empty early rectangle returns normal false.

Normal false restores the failing child's complete source, including physical padding and missing blocks. Earlier completed writes and ordinary prebinding dirtiness remain. Normal1/2 retain Redo and add no history;1219 records typed ROI history even for identity or an empty item. Ordinary history uses child0's mapped common window. Cached preparation omits prebinding; acceptance uses each raster child's own window and records1219 for every ready normal result. Preview-disabled preparation retains ordinary status/history policy. Replay affects bound ROIs and retains native dirty latches; Save clears those latches.

Settings copies, capture, curve work, sibling scans, COW, new backing and typed history use shared storage and work counters. Invalid parameters/storage, coordinate overflow, allocation refusal, cancellation and stale acceptance preserve the complete live document and history. An admitted RGB24 physical-tail fourth-byte access rejects the complete candidate before dereference. These are modern safety/resource policies. Native registry/preset readers retain Bezier counts beyond the editor limit. The generic BYTE evaluator has a ten-point row stride; counts11 and above overlap rows and overflow its stack matrix. The separate WORD caller copies scaled controls into only four stack POINTs; its fifth point already overwrites the saved frame. The rebuild rejects BYTE counts above10 and full-WORD counts above4 while retaining the complete input and history.

## Evidence

Static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan shows fresh BYTE holders and master/channel composition at1026066–1026114 (`66A6F0 -> 66A1A0(...,0)`), shared backup/worker/restore at1026134–1026155, Spline sampling `605EA0` at855841–856193, and Bezier `668B10` at1023561–1023721 with `6688C0` evaluation. The two interpolation branches independently select BYTE storage for ordinary execution. Public add-point paths at1028020–1028059 and1028298–1028307 cap Spline at32 and Bezier at4; interpolation changes reset all four records to two endpoints at1023805–1023842. Registry and preset readers preserve raw counts at1025820–1025863 and1024661–1024696. The BYTE evaluator matrix is at1023124–1023324; the four-POINT WORD copy is at1023357–1023394.

`tests/filter_tone_curve_document_contracts.cpp` exercises independent Spline/Bezier literals, BYTE-on-WORD writes, shared adapter arithmetic, the deterministic unwritten-slot policy,32-point Spline records, loaded5/10-point Bezier literals and full-WORD refusal, physical RGB24 effects, sparse backing, normal failure, mixed DPI, cached/ordinary history, frozen dynamic settings, allocation refusal, stale tokens, cancellation and cumulative limits. Adjust tests independently consume corrected tables. MainWindow routes ordinary direct/setup/repeat acceptance through the Document APIs; sampled visual previews retain the Raster adapter. Original execution, x87 environment equivalence, other versions, visual parity, Windows and physical input remain outside this evidence.
