# Consecutive Fill Core Contract

This document defines the bounded headless implementation of PaintMan's `CBatchConsecutiveFill` item. It covers the item fields, raw preference records, target selection, ordered row execution, and the atomic document adapter. The [BatchSet Directory Contract](batch-set-contract.md) describes its nested role in a directory-backed, explicit-file batch workflow. Neither document describes the Batch window or complete native BATP behavior.

## Scope and ownership

`ConsecutiveFillItem` owns the typed 18-family rule table and the ordered runtime rows. `ConsecutiveFillArchive` reads and writes the item's RCRegKey field fragment through the shared PFF codec. `apply_consecutive_fill` operates on a candidate `DocumentData`; `execute_consecutive_fill` publishes that candidate through one `Document` history entry.

```text
CEL/DGA + optional item PFF
          |
          v
decode document and BFIL fields
          |
          v
visit eligible layers in document order
          |
          +--> resolve target plane and runtime Bucket/Light inputs
          |             |
          |             v
          |       run active rows in order
          |             |
          |             v
          |       candidate raster and damage
          |
          v
validate source generations and budgets
          |
          +--> cancel/error/stale: discard candidate
          |
          +--> success: one PreserveCurrent history entry
          v
atomically write CEL/DGA output
```

## Public types and permissions

```cpp
struct ConsecutiveFillRow {
    std::uint64_t color;
    std::int32_t x, y, done, tail;
};

struct ConsecutiveFillLayerRule { std::int32_t select, check; };
struct ConsecutiveFillItem {
    std::array<ConsecutiveFillLayerRule, 18> layers;
    std::int32_t selected, focused, show_dialog, own_setting, make_adjust;
    std::int32_t add_columns, del_columns, show_pos, current_row;
    std::vector<ConsecutiveFillRow> rows;
};

void record_consecutive_fill_point(ConsecutiveFillItem&, std::int32_t document_x,
    std::int32_t document_y, std::uint64_t current_color);
ConsecutiveFillResult apply_consecutive_fill(DocumentData&,
    const ConsecutiveFillItem&, const ConsecutiveFillRuntime&,
    std::stop_token = {});
ConsecutiveFillResult execute_consecutive_fill(Document&,
    const ConsecutiveFillItem&, const ConsecutiveFillRuntime&,
    std::stop_token = {});
```

The runtime row is 24 bytes: Color64, document X/Y, Done, and a four-byte tail. The tail is retained in memory but has no persisted field. `x` and `y` are document pixels; the executor subtracts the owning layer origin once before calling Bucket. The recorder updates the existing `current_row`, sets `done` to 1, and preserves the row tail. It rejects an out-of-range row instead of growing the list.

Rows execute in their stored order. Any nonzero `done` activates a row; inactive row coordinates are not read. A later seed therefore sees the pixels left by earlier rows. The active Bucket bank is captured once for each eligible layer. The Shift provider is queried for each active row; a true result temporarily changes that row's Include mode to `None`.

## Persistent item fields

The native item is `CBatchConsecutiveFill`, ItemType 23. Its codec handles the item's `RCRegKey` fields only. The 24-byte runtime rows are not serialized as opaque structs, and this codec does not add an invented BFIL magic, item prefix, or outer BATP envelope.

The item uses `45 + 4*N` key/value records. The 41 common fields are `BatchItemSelect`, `BatchItemFocus`, `BatchItemShowDialog`, `BatchItemOwnSetting`, then `BatchItemMatLayerSelect1`/`BatchItemMatLayerCheck1` through ordinal 18, followed by `BatchItemMakeAdjust`. The next fields are `AddColumns`, `DelColumns`, and `ListSize`; each row stores `Color-N`, `TargeX-N`, `TargeY-N`, and `Done-N`; `ShowPos` follows the rows. Row indices start at zero. `current_row` is runtime state; `ShowPos` is persisted display state and is not the current row.

The loader checks archive size and signed record counts. Four records per row and 45 fixed records give a representable row count of `(INT32_MAX - 45) / 4`. Native construction starts with seven inactive white rows, and loading pads a shorter list to seven. The interactive append limit of 255 is a separate UI behavior and is not the loader's count limit. The codec finds the first exact raw-byte label. ExactRaw save preserves the full original archive, including unknown records, duplicates, malformed-width values, raw labels, and payloads, when persisted typed fields are unchanged. Runtime `current_row` and `tail` changes alone do not request a rewrite.

The 18 family codes, in table order, are:

```text
0x10000100 0x12000200 0x14002000 0x10000400 0x11000800 0x11001000
0x18004000 0x10008000 0x22100000 0x21200000 0x24400000 0x40002000
0x40000200 0x40000800 0x48040800 0x10040000 0x40001000 0x40020000
```

An owner runs only when it is visible, has one of these exact families, and the matching rule has both `select` and `check` nonzero. The default general-layer rule has `select=1, check=0`, so it does not run by default.

## Target plane and Bucket inputs

For a family with bit `0x01000000`, the target-plane mask is `0x02000000`; otherwise it is `0x10000001`. The executor scans the plane list and uses the last plane whose family matches the mask. This lookup does not consult the owner's current plane or the target plane's visibility, marker, lock, or position metadata.

For a raster owner, the selected target must be a normal editable 32- or 64-bit raster with valid same-DPI owner, plane, and raster metadata. Opaque owners, scalar or white-keyed targets, mixed DPI, and unsupported plane families are rejected. Paint vector owners use the separate worker described in [Vector Paint targets](#vector-paint-targets); other vector owners complete only when they have no active row or no matching plane. The exact first sibling for a supported line companion may be read as a barrier; an invisible first match ends that search. A depth-1 companion is read-only. BFIL does not pass `RegionSelection` to Bucket.

The runtime uses the existing Bucket solver with these source-derived adjustments: `stop_if_leaked`, `fill_separated`, and `use_light_color` are cleared before solving. The native companion check happens before IncludeFill handling. BFIL selects the exact first matching line sibling; an invisible first match ends the search. If that companion's `IsTransparentFast(0)` seed check reports nontransparent, the target row completes without writing. Otherwise the materializer uses `IsTransparentFast(1)` as a hard scan predicate: alpha-zero samples and pure-white RGB samples are skipped, while other samples block. This check does not read the companion's `opacity_mode`. A read-only depth-1 companion maps a clear bit to raw zero; it is not replaced by a synthetic white sample.

The LightLine option has a separate path. BFIL installs its prepared reference only when the target seed's alpha WORD is zero. It captures the reference seed as packed 32-bit color and compares each candidate reference sample with that value; alpha-zero RGB remains part of the comparison for normal rasters. A clear depth-1 sample maps to raw zero. Thus LightLine is not equivalent to treating every binary alpha edge as a barrier. When the light-color option is active, prepared colors are sampled in order; alpha-zero samples are skipped and the first nontransparent sample replaces the row color. If none qualifies, the recorded row color remains. Vector Paint targets use the separate reference rules in [LightColor and LightLine](#lightcolor-and-lightline). Light references are borrowed for the whole apply/execute call. Providers must be read-only and must not reenter the `Document`; the adapter detects source mutation and rejects stale publication.

The owner-local work rectangle comes from General lengths 6 through 9: left/top inset minus owner X/Y, and page width/height minus right/bottom inset and owner origin. BFIL uses that inner rectangle only when it contains the seed; otherwise it searches the full physical raster. If the selected inner frame extends outside the physical raster, this adapter rejects it rather than clipping it. Seeds in BFIL rows are document-pixel coordinates; they are not Gradation's owner-local raw 1/16-pixel coordinates.

Native writeback enumerates the solver's reported rectangle and writes every set mask pixel, including same-valued pixels. It also materializes physical tiles in the reported rectangle before mask testing, including tile holes with no active mask bits. This path does not use the ordinary Bucket difference-only tile policy or an alpha optimizer. Result damage, logical changed-pixel count, and physical storage changes are reported separately. These counts describe the live operation. Canonical Save later applies native Optimize, so a tile whose logical alpha is entirely zero is absent from the saved file even when BFIL materialized it or changed its hidden RGB; see the [Native Storage Optimize Contract](native-storage-contract.md).

## Vector Paint targets

An eligible nonopaque vector owner reaches the same Bucket-bank validation and last-ANYBIT target lookup as a raster owner. When it has no matching plane or no active row, the target completes without reading the seed, color, Shift, references, or geometry, and without running a worker: the result reports the visited target, zero attempted rows, no pixel or storage change, no damage, and the usual single history entry. Inactive row coordinates are not consumed, so they may lie outside the coordinate-subtraction domain. Active rows on vector owners other than Paint reject.

```text
active row (document seed -> raw owner seed)
    |
    +--> LightColor: first prepared sample with nonzero alpha WORD replaces the row color
    |
    +--> initial Region query (original spans, saved gates)
    |
    +--> LightLine prepass        (only when the seed Region has no Face)
    |       each enabled source: first source Region hit -> copy geometry
    |       requery: LAST admitted target Region hit
    |
    +--> signed gap prepass       (raw gap != 0)
    |       snapshot -> positive: split/connector -> intersections -> Region integration
    |                   negative: retain original seed Region
    |       FIRST returned Region hit
    |
    +--> direct Face write        (outer memberCount gate) + Include 1 pass
    |
    +--> common-boundary materialization of every pending Region
    |
    v
refresh all maps/lists before the next row
```

### Admission

Active rows on a Paint owner run the vector worker when all of the following hold:

| Area | Requirement |
|---|---|
| Owner | Family `0x21200000`; `Common.depth` 32 or 64; bounded positive dimensions; owner DPI equal to the finite positive document DPI |
| Target plane | Alias `0x22100001` or `0x22100002` with the native tuple: width, height, and depth 0 and resolution `binary64(ownerDPI * 16)`. Visibility, lock, marker, XY, and mode are not gates |
| Models | Any raw flags. Queries and Face writes consume only bit 0 (linear); width, endpoint, retention, and marked bits stay raw |
| Regions | Border Regions are queried in physical order directly from the archive SCs and saved Loop/Model axis gates. Codec reciprocity and paint-plane owner exclusivity are checked; the renderer's planar certification is not required for a query |
| Materials | Gradation, Texture, and GradNode records may exist. Only a material attached to a written or dissolved Face is touched; every other leaf stays raw |
| Row settings | Effective close gap is a checked signed 32-bit raw radius; Include mode 0 or 2 (Shift forces 0), or mode 1; LightColor and vector LightLine as described below. `stop_if_leaked`, `fill_separated`, and ColorMargin do not affect this terminal, and no `RegionSelection` is supplied |

The loader checks owner, plane and LightLine section lengths, plane counts, graph records and references. Parsing, indexing, query checks, partition storage, decoding and ordered reference sampling share cumulative storage and work counters. These are modern admission bounds, not native refusal rules.

### Seed query

Each active row converts its seed to raw owner coordinates, $16(x_{doc} - x_{owner})$ and $16(y_{doc} - y_{owner})$, with checked arithmetic. The worker queries the Border Regions in physical order (native `5A1CF0`, `59D4E0`, `59E950`) and takes the first Region whose original-span predicate contains the seed: half-open comparisons, a `+0.125` ray, binary64 quadratic roots filtered to $[0, 1]$ before Float32 conversion, independently consumed saved Loop and Model axis gates, and the outer boundary minus its holes.

An empty or inverted saved outer box selects exterior membership: the outer test is skipped, and saved holes still exclude points. No hit leaves the graph unchanged and the row succeeds.

### LightColor and LightLine

`ConsecutiveFillReferences` carries the prepared references:

```cpp
struct ConsecutiveFillVectorReference {
    const Layer* owner{};                    // borrowed, immutable for the call
    std::array<std::int32_t, 2> source_to_target_translation{}; // raw 16x units
    bool enabled{true};
};
struct ConsecutiveFillReferences {
    std::optional<FillReference> light_line;          // raster reference
    std::vector<FillReference> light_colors;
    std::vector<ConsecutiveFillVectorReference> vector_light_lines;
};
```

**LightColor.** The prepared colors are sampled in order; the first sample whose alpha WORD is nonzero replaces the row color with all four Color64 WORDs, even on a 32-bit owner. When no sample qualifies, the recorded row color remains.

**LightLine.** The prepass runs only when the seed Region's Face chain is empty; an existing Face suppresses it. A missing reference falls back to the ordinary row. A raster `light_line` reference on a vector target rejects, because copying raster geometry into an unpainted vector Region is not supported. Each enabled vector source must be an exact native Paint `0x21200000` 32/64 owner. Its typed Paint, Pure-Line and Vert-Line children and decoded raster companions are admitted. The copier consumes only the selected Border Region: unmapped Vert topology and raster pixels remain borrowed and unchanged. Standalone raster or Vert owners reject; the native `5EFD60` lookup requests exact Paint212 and has no implicit conversion route. The prepared translation is applied once as an integer raw offset, without DPI resampling or material transforms.

For each enabled source in order, the worker selects the first source Region containing the translated seed, queries target candidates from that Region's saved bounds before allocating, copies the source geometry into the target Border with an empty Plane map (source Lines and materials are omitted; Model, SC, Vertex, width, CP, and missing-side topology are retained), completes missing sides in source-pointer Model order, and integrates intersections and Regions. Only the first exterior pair merges. After all sources, the worker requeries the target: it admits saved outer boxes that strictly overlap the converter bounds, skips the outer gate for exterior membership, and takes the LAST matching Region. That Region need not belong to the last source; for example, an inner source followed by an outer source moves the inner reverse Loop into the outer Region's holes, so the inner Region keeps the seed.

### Signed close gap

Close gap lowers to a checked signed 32-bit raw-plane radius: pixels use `trunc(b64(b64(px / ownerDPI) * planeDPI))`, millimeters use the legacy RT rounding of `b64(b64(mm * planeDPI) * (1.0 / 25.4))`. The reciprocal is the native binary64 constant, and the negative RT rounding is retained rather than replaced with ordinary nearest rounding. For example, at 144/2304 DPI, pixel -1 gives raw -16, pixel -134217728 gives `INT_MIN`, and millimeters -0.01653645833333333 gives raw -1. Resolution overflow rejects atomically. The branch uses the converted raw value, which need not have the metric input's sign.

Raw zero skips the gap prepass. Every nonzero raw radius enters the ordinary driver. A negative radius cannot satisfy the signed distance gate in `5B1290`: the nonnegative square root exceeds it before an obstacle record is appended. Consequently it creates no connector and retains the original seed Region in the live result. The caller still takes the FIRST returned Region containing the seed, writes its Face, and materializes pending Regions. An unpainted rod can therefore dissolve even though gap repair itself changed no storage. A negative radius is not clamped, made positive, or treated as a skipped row.

The static entry evidence is the active BKT bank's signed DWORD loads (`588DD0`, `589290`), the executed BatchConsecutiveFill slot `69DB30` passing that bank to `5F1490`, the `5F0790` nonzero request test, and `5B22C0`/`5B1290` seed and signed-distance behavior. These are PaintMan 6.6.0 x86 findings. The public ordinary `fill_document` and `fill_vector_document` Bucket routes share this signed gap driver; their existing history ownership remains with their callers. Raster workers retain their separate nonnegative, bounded radius profile.

The gap driver (native `5B22C0` with extra, branch, and gather 0) snapshots the original outer and hole member origins, keeping duplicates. For each origin it builds the heading fan (`5B10B0`), searches targets through saved Model center and hull gates and true nearest points (`59F6D0`), and applies the ordered gates of `5B1290`: truncation, direct-coordinate-edge rejection, snap thresholds, and two target fan gates. Obstacle records are appended before the mask and angle rejection, and obstacle crossings use the forced-Bezier mode-0 query, which consumes a saved control even on a linear Model. A distance below 16 takes the special branch, including an unsnapped interior target.

- **Ordinary connector** (`5B0330`): the target is split and freed and the saved dirty is recorded before the coordinate-equal false return. Two fresh connector vertices are created without a Line. `processed` is distinct from `storage_changed`; a false join keeps earlier cuts.
- **Special replacement** (`5B0640`): the target is cut, then the source SC is replaced, copying full Model flags and raw physical width nodes, normalizing with the SC-only `5B92F0`, releasing the old CP/SC/Model and secondary Loop, aligning the Line and selector, and refreshing saved caches.

After the repairs, the shared converter queries affected Regions before allocating scratch; only a nonempty affected array runs boundary intersections and Region commit, then exactly one exterior merge. Each converter pass reads fresh Line-plane ownership, so residual Lines from earlier repairs are visible. The first returned Region containing the seed receives the row color. Retired Region slots that remain pending are empty no-ops during materialization; a live reused ID still materializes.

### Face write

The selected Face is the first Face in the hit Region's Face pointer order that belongs to the target plane; negative IDs are skipped as a modern safety policy, and duplicate safe nodes are allowed. Pool or plane-list order does not replace this pointer order, and a hit Region without a target-plane Face does not fall through to a later Region.

The Region's embedded outer `memberCount` gates the direct write independently of query membership: an exterior Region with zero outer members suppresses the direct color write and the caller damage, while common-boundary materialization may still change structure.

- **Existing Face.** The worker first detaches any attached gradation or texture (see [Material replacement](#material-replacement)), then writes flags `(old & 0xFFFFFFF1) | 1` and the full raw Color64 of the row, including latent RGB at zero alpha. The upper flag bits are preserved.
- **New Face.** The worker allocates the lowest free ID of the Face pool with the native runtime allocator (see [Live allocator state](#live-allocator-state)), appends a zero-initialized record with flags 1 and the row color, appends its ID to the Region's Face list and to the target plane's first list, and adds no Region, Loop, or Model. Later rows reuse the created Face; a Region whose Faces all belong to other planes receives a separate target Face and keeps its peers.

Damage truncates each of the Region's four saved raw edges by 16 independently and translates the result by the owner XY. A same-color write still reports damage, and an empty converted rectangle does not prevent the material write. Damage produced by prepasses and by materialization belongs to the commit context and is not added to the caller damage.

### Material replacement

Before an existing gradation (low nibble 2) or texture (low nibble 4) Face receives its solid color, the worker detaches its material with the native rules (`598E80`/`598ED0`). It removes only the first matching occurrence of the Face ID from the material's reverse pointer list and clears the Face's forward pointer. A missing backlink still clears the forward pointer. Duplicate and negative (null) reverse nodes stay in the list and count as remaining consumers. A material survives, rewritten with its shortened list, while that list is nonempty.

When the list becomes empty, the worker deletes the material. For a gradation it first proves that every stop it names is live, nonnegative, and unique, and that no other gradation in the owner names one of those stops; competing or malformed ownership rejects the whole candidate. It then removes the gradation's ID from the target plane's gradation list, releases each stop record, and releases the gradation record. An emptied texture removes its ID from the target plane's texture list and releases its record. A material without a target-plane owner link rejects. The GradNode, Gradation, and Texture pools use the same lowest-free allocator rules for release, are rewritten in ascending ID order, and publish their live $H$ to the archive header and `runtime_vector_high_water[9..11]`.

Detachment never decodes, samples, or decompresses an embedded texture image. Inactive and untouched leaves, scalar words, strings, image bytes, suffixes, and uninterpreted Model metadata keep their raw bytes.

### Include 1

Include 1 has two phases. With WholeVector 0 (the default) the worker first runs the membership partition described below; any nonzero signed WholeVector skips it and keeps topology. Both settings then run the linked Line recolor.

**Linked Line recolor.** After the Face write, the worker walks the seed Region's embedded outer Loop members, then its saved standalone Loop IDs in order. For each Model it follows the Model's Line reference into the shared Line pool. Only Lines owned by a plane of family `0x21120001` are eligible; pure `0x21110001` and Vert-Line `0x21210001`/`0x21220001` Lines are skipped even when their color matches. A Line matches when its current Color64 equals, as a full 64-bit value, either the seed Face's previous color or one of the enabled keys. The previous color is captured before detachment: it is the Face's Color64 when its flags have bit 0 set, and the native zero for a newly created Face or a gradation or texture Face:

| Slot | Key |
|---|---|
| 1 to 3 | Native fixed values `ffff00000000ffff`, `ffff0000ffff0000`, `ffffffff00000000` |
| 4 to 6 | The three custom Include colors as exact WORDs |

Any nonzero enabled flag activates its slot. ColorMargin, alpha-zero RGB equivalence, and 32-bit narrowing do not apply. Each match writes the row color and unions the Line's saved bounds into the damage, including same-color writes. Several Models can reach one Line; the walk reads its evolving color without deduplication, and later rows see earlier rows' Face and Line colors. Line members, IDs, selectors, width bits, Model fields, bounds, flags, suffixes, plane reference bytes, and plane Common colors are unchanged.

On the first Include 1 hit the worker builds a map from raw Line ID to the owning plane family. It charges every sibling reference prefix before allocating lists and validates exclusive Line and Model ownership across the four Line aliases and the two Paint aliases, including hidden planes. Unknown or opaque siblings and a touched Line without an owning plane reject atomically.

**Membership partition (WholeVector 0).** Before the recolor walk, the worker visits visible pure-Line planes (`0x21120001` with `Common.flags[1]` set) in saved order and selects Lines whose saved bounds strictly overlap the seed Region's saved bounds; touching edges do not overlap, and inverted rectangles are not normalized. Every member Model is classified by whether either of its two Loop lanes belongs to the seed Region (an embedded Loop maps to its containing Region; a standalone Loop without a Region counts as false). The worker splits each selected Line into consecutive runs of equal class, preserving saved member order and selectors (native `5D7160`):

1. Each run receives a new Line at the lowest free ID, copying the raw width bits and Color64 with an empty suffix, and its Models point at it. A Line whose members share one class, including an empty member list, becomes a single run.
2. At each transition, the outgoing endpoint uses the incoming member's selector while its cache uses the outgoing selector. The retained endpoint descriptors are rebuilt with mode 1/3 descriptors (`5B7760`): stored adjacency in angle order with duplicate-angle replacement, endpoint Scale reads, live companion CP aliasing, native quadratic root order, and Float32 spills. New CPs are zero-initialized and sorted at publication; reused inactive fields and raw suffixes survive.
3. Model stroke caches are unioned incrementally (`59E460`, `trunc(width * maximum) + 1`), not rebuilt in full. Scale records are preserved.
4. The source Line is released after every run is assembled, and the new Lines replace it in the plane's ordered list.

After a partition, the worker refreshes its private query so later rows read the current saved gates and reciprocal Line ownership. Extended Line records and a missing Loop lane reject. Hidden or non-overlapping Lines skip partition but can still be recolored.

The reported damage is the native caller rectangle: the seed Face plus the bounds of Lines matched after partition, each raw edge truncated by 16 after the raw union.

### Common-boundary materialization

After the direct write and the Include pass, the worker runs the native materializer (`5C1E10` over `5C14D0`) on every pending Region, preserving pointer-set order and related-Region suppression. An unoutlined, unmarked common boundary dissolves only when the two complete ordered Face chains are equal (`5BE4F0`): equal plane identity and full flags, the full Color64 for solid Faces, and material identity for gradation and texture Faces; inactive payloads are ignored, and ColorMargin is not used. The marker is an exact `0x02000000` assignment, and the breadth-first anchor is the original seed's whole material chain after the direct write.

- **Walk.** Near-angle refinement and angle-predecessor jumps (`5BEB40`) sample by radial distance, keep Float32 spills, and reuse a rounded key on collision. SCs on one native pool page compare by slot order. A consumed pointer-order comparison across pool pages rejects atomically.
- **Lifecycle.** Fresh Region and Face creation precedes old release; an existing destination keeps its Face chain. Unchanged secondary Loops move by identity; rebuilt holes and old Regions release in native physical order. Same-owner gradation and texture attachments gain new backlinks before their old consumers disappear.
- **Normalizer.** A final degree-2 merge joins same-Line Models at angles of at least 150 degrees (`5BC8B0`). Keep and drop follow adjacency head and tail, not ID order. Reversal mirrors raw width payloads in Float32, so width and CP parameter bits can change. The old tail CP is freed before the dropped Model slot, and the dropped remaining-start CP follows. SC and Vertex identities survive; only the kept Model cache refreshes, before mixed-width flag changes; saved Line and Loop boxes remain.

New sparse slots allocate before old releases, with reconstructed live cursor and $H$. Materializer damage belongs to the commit context.

### Results and history

Only the owner's `specific` archive, the target plane's `specific` lists, and the layer's live allocator state change; the worker installs no raster. `storage_changed` includes Face, Line, material, prepass, and materializer changes, while `changed_pixels` counts raster writes only. The document adapter records one `PreserveCurrent` snapshot for the whole candidate, so Undo and Redo restore exact archive bytes. Cancellation, errors, and stale providers discard every private change, including prepass work in an earlier row. Cancellation requested after work reaches the indivisible `Document::commit` boundary completes that commit.

### Live allocator state

`Layer::runtime_vector_high_water` holds the native runtime $H$ of each vector pool: indices 0 to 5 for the base pools and 6 to 11 for the Face-extension pools. BFIL reads and publishes every pool it allocates from or releases into. After a release, live $H$ can stay above the maximum live ID. The value survives snapshots, Undo, Redo, later commands, and ordinary saves, and it is never serialized; a freshly decoded file reconstructs $H$ from the maximum live ID at its first structural edit. The [Vector Line Width Contract](line-width-contract.md#44-width-pool-allocation-and-live-h) gives the allocator code. The array changes the C++ layout of `Layer`; consumers must rebuild.

### Limits

- Standalone Vert-Line or raster LightLine owners, raster-to-Border geometry synthesis, and source transforms other than an integer translation reject.
- Consumed pointer-order comparisons across native pool pages reject instead of inventing heap address order.
- A nullable source Face outside override mode is not supported, because the native copy dereferences it.
- Arithmetic uses explicit binary64 and Float32 storage on macOS; original x87 runtime bit parity is not implied.

## Atomic publication and resource limits

`apply_consecutive_fill` creates a source snapshot and candidate, then publishes into the supplied `DocumentData` only after all targets and rows complete and the source remains unchanged. `execute_consecutive_fill` rejects floating content, captures document, selection, floating, grid, and guide generations, compares the live allocator state together with the archive bytes, and commits one `PreserveCurrent` history item when an eligible owner was visited. Native per-target success retains that history even when the item has no active rows, no matching target plane, or no logical pixel changes. A same-valued scan can still alter tile presence or tile bytes. No eligible owner means no operation and no history.

Cancellation, a malformed target, provider reentry, or a resource failure discards the candidate. The implementation accounts for the source, retained and copy-on-write tiles, references, scratch storage and total work. Close-gap work is budgeted conservatively as quadratic in physical pixels. Stop requests are polled during document traversal, reference validation, solver execution, and row writes.

## Headless commands

`paintman_process` exposes the core without adding a Canvas or tool-panel route:

```sh
build/macos-arm64/paintman_process input.cel output.cel consecutive-fill \
  --fill-row ffff00000000ffff 20 30 1 \
  --fill-row ff00ff000000ffff 80 30 1 \
  --fill-family 1 \
  --color-margin 0 --include-fill 0

build/macos-arm64/paintman_process - output.pff consecutive-fill-prefs \
  --fill-row ffff00000000ffff 20 30 1 \
  --fill-family 1

build/macos-arm64/paintman_process input.cel output.dga consecutive-fill \
  --prefs output.pff --shift 1
```

Each `--fill-row` supplies one Color64 value followed by document X, document Y, and Done. `--fill-family N` enables both `select` and `check` for ordinal `N` in 1..18. The first explicit row option replaces the loaded row list; the first explicit family option resets the family table before enabling the requested ordinal. Explicit options override loaded preferences independent of argument order. The CLI parses and range-checks supplied margin, pixel-gap, metric-gap, Include mode, row, and family arguments before it decodes or writes the output, even when no owner or Done row will be eligible. `--whole-vector 0|1` sets the runtime WholeVector value (default 0), and up to three repeated `--include-color64 hex` values set and enable the custom Include keys in order; malformed values, a fourth key, or repeated scalar flags reject, and these runtime-only flags are refused by other operations, including `consecutive-fill-prefs`. Pixel gap accepts signed int32 values up to 200, and metric gap accepts finite signed doubles. Integer overflow and nonfinite metric text reject immediately. Resolved worker limits are checked only when an active row consumes the setting: vector raw radii must fit int32, while raster radii retain their existing nonnegative bounds. Inactive rows and ineligible targets do not resolve either unit. The same parameter parser and Bucket packet serve `batch-set-run` and `batch-set-run-native`. The CLI does not call the general `target()` selector, so it leaves current layer/plane indices and marker flags unchanged. It writes CEL or DGA through atomic file publication. `consecutive-fill-prefs` writes the PFF preference fragment and accepts `-` to start from defaults; it is not a full BATP collection writer. Repeated `--vector-light-line source.cel` options enable the vector LightLine path: the CLI decodes each source CEL, keeps its current owner alive through execution, computes the checked signed 32-bit raw translation from the relative owner origins, bounds the aggregate source files, and leaves the source files unchanged. The JSON summary reports `history_recorded`. The CLI currently supplies Bucket and Shift values directly; native window, pointer conversion, light-reference table lifecycle, and UI entry remain outside this API.

BatchSet also embeds ItemType 23 directly under `BatchListN/BatchItemN/pref.pff`. Its directory reader keeps missing ordinal slots and raw unsupported leaves; the file runner supports an explicit ordered Source0 file list with selected BFIL middle items and Output2 saving to each input path. See [BatchSet Directory Contract](batch-set-contract.md) for tree layout, raw-field preservation, file failure boundaries, and the `batch-set-prefs`, `batch-set-copy`, and `batch-set-run` commands.

## Validation boundary

The direct BFIL core, preference, existing Bucket, and production CLI suites use constructed fixtures and the actual macOS executable. Their results establish the bounded reconstruction contract, not original PaintMan runtime or complete BatchSet parity. Vector cases cover depths 32 and 64: shared and last material owners; missing, duplicate, and null backlinks; stop cascades; sparse Face allocation and live versus reopened $H$; exterior saved boxes, `memberCount`, and holes; LightColor WORD precision and fallback; LightLine source order, translation, suppression, and rejection; positive gaps at several radii; negative pixel and metric gaps, the `INT_MIN` effective radius, no-connector live Region results, and materializer-only changes; mixed membership runs with retained CP profiles; common-boundary dissolution with material sharing, hole movement, and the degree-2 normalizer; sequential rows; complete CEL Undo/Redo and reopen; and atomic failure and cancellation. Expected archives are constructed from primitive records, not generated by the producer under test. The current repository-level feature summary records registered-target runs.

```sh
ctest --test-dir build/macos-arm64 --parallel 6 --output-on-failure \
  -R '^(paintman_consecutive_fill|paintman_consecutive_fill_archive|paintman_fill|paintman_document_history|paintman_selection|paintman_vector_fill_boundary|paintman_vector_boundary_(integrate|source_copy|gap)|paintman_vector_line_detach|paintman_vector_edit_profile|paintman_process_cli)_contracts$'
```

Vector Paint evidence includes the BFIL target loop `69DB30`, the seed and DPI conversions `455C80` and `61F6F0`, the first-hit query `5EF650` with `5A1CF0`, `59D4E0`, `59E950`, and `605DA0`, the Face writer `5F0790`, creation `545890`, `545C30`, and `598E30`, material detachment `598E80`/`598ED0`, `599840`, `599A90`/`599AE0`, `5998E0`/`599970`, and `599800`/`599720`, bit-0 Face containment `59E950` -> `5A55C0` and emission `59F640` -> `5A6980`, the Include 1 walk at ASM 818868–819198, the partition `5D8B10` and `5D7160`, and the Line allocator `545400`, `545770`, and `545800` in PaintMan Win32. The second persisted Common flag read by the partition gate is `Common.flags[1]`, not a runtime pointer. The document adapter uses a modern full-snapshot history transaction; it does not claim native per-plane selective replay or full BATP collection behavior. Boundary query, materialization, LightLine, and gap evidence includes `5A1CF0`/`59D4E0`/`59E950`, `5BE4F0`, `5BEB40`, `5BDB20`, `5BC8B0`, `5C14D0`/`5C1E10`, `5C2410`, `5D15F0`, `5D54F0`, the gap family `5B22C0`, `5B10B0`, `5B1290`, `5B1890`, `5B0330`, `5B0640`, and `5B92F0`, mixed-run endpoint repair `5B7760` and `59E460`, the source copy `5D16B0`/`5D17A0`/`5D27D0`, and the Region slot lifetime `5AAA30`, `59CE10`, `5AA9F0`, and `5A2260`. The [Vector Topology Kernels Contract](vector-topology-contract.md) describes the shared Integrator, intersection, source-copy, gap, and detach kernels. These are functional and source-derived checks, not original PaintMan runtime pixel goldens. No UI interaction or original-runtime validation is claimed.
