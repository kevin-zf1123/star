# Adjust rendering contract

## Ownership and public consumers

```cpp
Raster DocumentData::composite(int target_depth, std::stop_token) const;
Pixel DocumentData::composite_pixel(int x, int y) const;
Raster render_retas_image_base(const DocumentData&, int target_depth);
DocumentData prepare_raster_export(const DocumentData&,
    const RasterExportOptions&, std::stop_token);
class PreviewScene {
public:
    PreviewScene(const DocumentData&, const FloatingSelection*,
                 std::shared_ptr<const FloatingPreview>, PreviewOptions);
};
```

Adjust owners (`0x40000200`) supply derived RGB tables to other owners. Each render prepares immutable owner tables from the current complete layer stack, consuming an attached plane's current session tables when present and otherwise reconstructing its archive profile. A `PreviewScene` retains its tables for its snapshot. Source pixels, helper payloads, CEL bytes, history and dirty state remain owned by their existing objects; the tables have no archive representation. Canonical save previews consume the live tables; reopening reconstructs helpers from their bytes. Editing, Undo and Redo take effect when a consumer prepares its next render.

The straight `DocumentData` compositor, its single-pixel sampler, normal `PreviewScene` sources, native image output, admitted CEL print images and canonical CEL previews consume these tables. Their existing traversal, blending and precision contracts remain distinct. The CLI `paintman_process input.cel output.png render` uses `render_retas_image_base`; `--png16` selects the 64-bit target. [Native image output](native-image-output-contract.md) defines the typed root terminals.

## Table construction

An Adjust plane (`0x40000010`) stores a big-endian kind followed, for nonzero kinds, by a bounded helper section. Trailing bytes stay raw. Rendering reads fields without copying the skipped suffixes.

| Kind | Derived plane tables |
| --- | --- |
| `1` Contrast | One 256-entry BYTE table shared by R/G/B; contrast, then brightness |
| `2` Level | Four BYTE tables; output channel is `master[channel[i]]` |
| `4` Tone Curve | Four BYTE tables, using the existing spline or Bezier kernel; output channel is `master[channel[i]]` |
| `0` | BYTE identity; no child section is required |
| Unknown nonzero kind | Skip one bounded section, retain BYTE identity |
| `0x8000` Dust | Read its bounded scalar payload, retain BYTE identity |

Contrast and brightness each independently contribute nothing when zero or outside `[-127,127]`. A valid stage still executes when its sibling is outside that range. The ordinary raster filter editor retains its own parameter validation.

Level evaluates the high-anchored linear formula, including a nonzero low endpoint, while table entry0 directly uses the low output endpoint. It truncates and clamps the linear result into an integer table, then multiplies by the stored reciprocal before applying gamma and truncating/clamping again; the [Level contract](filter-level-document-contract.md#channel-tables-and-arithmetic) defines the exact order. For byte input 1, input range 0..2, output range 0..1 and gamma 2, the result is 0. The corresponding WORD input 257 maps to 2896. Tone Curve retains the native endpoint sampling: default spline master and channel composition maps BYTE white255 to253. Multi-point Spline writes each local sample segment in order with later writes replacing earlier table entries; multi-point Bezier retains the last of1024 dyadic samples at each rounded x before tail fill. The [ToneCurve contract](filter-tone-curve-document-contract.md#tables-and-numerical-sampling) defines the arithmetic and distinguishing literals.

These Adjust binders always generate 256-entry BYTE tables, including for 64-bit owners and output. Tone Curve accepts loaded Bezier records with 2..10 ordered points; the point editor retains its four-point production limit. The full-WORD adapter restriction applies to a different builder. Table presence is meaningful even when all entries are identity.

## Attached helpers and commands

```cpp
enum class AdjustFilterExecution {Direct, AcceptedSettings};
DustFilterResult Document::execute_adjust_filter(const AdjustParameters&,
    AdjustFilterExecution, std::stop_token = {},
    const std::string& label = "Adjust filter");
bool Document::accept_adjust_settings(std::size_t layer, std::size_t plane,
    const AdjustParameters&, const std::string& label = "Adjust settings");
bool Document::bind_adjust_plane(std::size_t layer, std::size_t plane,
    std::stop_token = {});
```

`Plane::runtime_adjust_cache` owns immutable R/G/B BYTE tables and an exact helper-byte witness. Plane and owner copies, structural history and render snapshots retain these tables. Replacing helper bytes directly invalidates the witness and selects archive reconstruction. The cache is process-local; adding its pointer changes the C++ `Plane` layout and requires consumers to rebuild. CEL/DGA schemas stay unchanged.

`can_apply_document_filter` admits an Adjust owner only for Contrast, Level and ToneCurve, requiring a visible owner and at least one marked, visible, operable child. The query ignores owner marking, owner operability and current-child validity. Their ordinary `Document::apply_*_filter` wrappers dispatch to the Adjust executor. Raster preview tokens retain their separate raster-only contract. This headless route adds no menu or dialog behavior.

The executor represents the native dispatcher independently of its query. `Direct` binds a fresh child at document DPI, appends it without changing current child or existing marks, and publishes typed AddPlane history plus the child dirty latch. Undo detaches the same child and its tables. Redo appends and selects that child, clearing other marks; a subsequent Undo selects the previous child when removing the current tail. A false binder result would leave a released helper in the original dispatcher; the rebuild rejects that entire operation before publication.

`AcceptedSettings` supplies a validated, completed parameter packet for one of the eight parameterized helpers. Gaussian and Dust have helper-only dialogs whose successful completion returns1219: they retain a fresh identity-table child without addition history or a dirty increment. The other six return1 and discard the temporary child. Public Apply queries still reject Gaussian, Dust, Unsharp, HSV and ColorBalance for Adjust; invoking the independent executor is an explicit headless operation, rather than evidence of menu reachability. Parameterless and unknown helpers have no interactive packet in this interface. The caller owns persisted parameter and Repeat selection; each invocation supplies its settings again. Opaque suffix bytes remain borrowed immutable input until the call returns. Headless commands reserve peak packet, witness, sibling and history storage before copying, and check the cumulative byte count and eightfold packet-visit count for overflow. New children use the rebuild's generic Adjust name; native dialog labels remain a UI concern.

For an existing child, `accept_adjust_settings` preserves the helper kind and archive suffixes. Contrast/Level/ToneCurve confirmation returns1, regenerates fresh tables and records parameter-only history. Undo and Redo regenerate tables from the replayed parameters with the current live selection. Gaussian/Dust confirmation returns1219, keeps current tables and the accepted parameters, and adds no settings history. Each accepted setting operation sets the child dirty latch, even when serialized parameters are equal; Save clears the latch. Unsharp/HSV/ColorBalance and parameterless confirmation return1 and reach invalid native offscreen accesses, so the rebuild refuses them atomically. `set_adjust_parameters` remains the separate payload editor with parameter history for all eight helpers; it preserves existing live Gaussian/Dust tables without inventing a bind.

`bind_adjust_plane` explicitly invokes the attached helper with the document's current `RegionSelection`. Selection changes and rendering consume retained tables without rebinding. For Gaussian, let `O` be the owner origin, `d` the child Common DPI and `D` the owner DPI. The carrier rectangle starts at zero with `selection_carrier_size` dimensions. Each carrier edge becomes `trunc((edge - O) * d / D)`; the stored selection bbox instead becomes `bounds + selection.origin - O`, with no DPI scaling. Any nonzero state with an empty intersection returns false and retains the exact previous tables, without reading mask bits, Gaussian radius or carrier DPI. State0 and nonempty intersections reach the invalid offscreen layout and throw before mutation, including at radius zero. Dust returns false at its Adjust family gate and preserves its current tables. Safe table helpers rebuild from fresh BYTE identity, independently of the previous cache.

The native lifecycle supplies fresh tables in `634C20`, transfers helper ownership without binding in `634F90`, and clones tables without rebinding in `634FF0`. No observed helper-replacement caller supplies an already populated Gaussian table; the normal fresh Gaussian profile is identity. A binder test may supply a distinct prior table to verify the no-write contract without implying a native producer of that state. Batch adapter `6537E0` belongs to BatchSet, a separate command family.

## Owner scope and composition

The planner visits the complete saved owner stack from last to first, before a request excludes selection, shadow, hidden or color-check objects. Enabled Adjust owners compose their enabled planes in forward saved order:

```text
plane accumulation: accumulator[i] = nextPlane[accumulator[i]]
owner accumulation: active[i] = thisAdjust[previousActive[i]]
```

An Adjust owner's first signed big-endian specific field supplies a single pending restore flag. A nonzero flag saves the entering active mapping; the next non-Adjust owner receives the new mapping and then restores that saved mapping. A hidden or request-excluded non-Adjust owner still consumes the restore. Every enabled Adjust overwrites the pending flag, so a subsequent global Adjust cancels a preceding one-shot restore. Disabled Adjust owners leave active tables and the pending flag unchanged. This state machine has one saved mapping, rather than a scope stack. Opacity, locking and selection flags do not control table binding.

Fresh native Adjust owners with no enabled child retain mode-0 holders and can enter an unsafe table-copy path. The rebuild assigns deterministic BYTE identity to empty or all-hidden Adjust owners. This is a modern safety policy. Native owners that previously bound a BYTE child and then hide all children retain an identity cache through a different, history-dependent lifecycle.

## Pixel consumers

### General and resolved owner caches

Same-DPI General RGBA planes apply each table before their individual terminal call. Line, Paint, Shape and Ruler consumers apply it after resolving the owner cache, before composing that cache with other owners. Mapping a flattened whole document would change layer order, alpha and nonlinear results.

For either target precision, the General profile maps RGB to unified `Pixel` lanes as:

```cpp
mapped.r = 257 * red[source.r >> 8];
mapped.g = 257 * green[source.g >> 8];
mapped.b = 257 * blue[source.b >> 8];
// Alpha keeps its existing typed density conversion.
```

A WORD source uses its high byte, so identity maps `0x0100` to `0x0101`. The staged materializer `5EBFA0` instead indexes by `word / 257`; it is a separate profile. Ordinary one-bit, byte-mask and RGB24 present leaves ignore RGB tables, as do scaled bitmap leaves. Native default dispatch continues to skip present samples for source/target pairs without a leaf.

`PreviewScene` maps original same-DPI RGBA planes and resolved vector caches. Its ordinary RGBA source path skips every nonidentity child/scene DPI ratio, following `63E860` and its typed handlers; it performs neither neighborhood resampling nor LUT mapping for those planes, including opaque planes. Its low-depth conversion adapters retain their own source-color behavior; their converted RGB is not reinterpreted as an original RGBA source for Adjust. Mask plane view remains an alpha visualization and does not prepare or consume RGB tables. Normal scene sources retain immutable mappings independently of later settings changes.

### CEL print intermediate

The [CPU/QImage print consumer](text-font-backend-contract.md#pure-text-cel-print-image) plans tables over the full saved stack before drawing, independently of print's owner visibility override. Adjust itself has an empty `+A8` draw slot (`61B270`, PE `ret12`), but `63C4A0` still reads the ordinary owner's prebound `+F0/+F4/+F8` tables; clearing a draw packet does not clear them. General RGBA maps per plane and same-DPI ordinary Line/Temp maps after cache resolution, once before the typed print terminal. Text and present mask/scaled/RGB24 leaves ignore tables. General opaque missing uses mapped-white RectFill. Private Line/Temp caches emulate complete-load first refresh with owned transparent-white backing in every logical block, including padding, so owner2 with tables uses present-sample arithmetic even without ink. Null caches still skip; later original partial-refresh histories remain outside this profile. Bounded NotPrint, cache AA/depth/DPI admission, safe identity/unsafe helper boundaries and the independent raw white-paper finish follow the linked contract. Table preparation shares the print target/source/cache budget and never mutates source or attached tables. Paint/Select owner32/64/document DPI is also admitted with its certified AA2 LC/Face cache, saved materials, one outer density/XY transfer and complete hidden-graph admission; all modes consume Adjust once, and fresh private caches retain transparent-white backing in every logical block for opaque present-sample arithmetic. The linked contract retains the original dynamic-cache boundary. Ruler32 at document DPI also consumes its certified normal2 cache, with per-block Common material reset, forward LC/circle inheritance, ownership-only Line companions, fresh white A0 blocks and one outer owner/Adjust transfer. Shape32 at document DPI also consumes its certified normal2 cache: forward commands draw Line then the first Region Face with separate flushes, companions own records without drawing, and one outer owner/Adjust transfer follows fresh white A0 backing. Complete hidden admission, deferred material preparation and cumulative storage/work remain shared with preceding owners. Frame Origin/Camera now draws in a separate forward CPU/QImage postpass with its own owner/child visibility gates, preference high-byte colors, opaque outlines and shift8 alpha64 helpers. Content alpha survives until Frame drawing and paper finish; final-size Qt output keeps one-pixel Frame lines, while no-Frame scaling preserves its previous opaque pixels. Frame plans, traversal and adapter buffers share the existing ledger.

### LightTable Ruler source

The explicit Qt [LightTable profile](light-table-render-contract.md#ruler-reference-caches) maps a certified Ruler32 normal2 cache once before its typed normal/copy terminal. Ruler is excluded from root counting but consumes the resulting copy flag; copied fresh white A0 therefore retains mapped latent RGB, including black A0 under an inverse table. Source-level straight conversion and later row/set opacity remain separate. General and Text retain their existing table rules; the planner and Ruler source share budgets and cancellation. The old None/model/UI defaults are unchanged.

The same [bounded Shape source](light-table-render-contract.md#shape-reference-caches) uses one resolved-cache lookup before normal/copy, including latent A0 RGB under copy. Shape participates in root counting even with no commands or a null cache; the whole source alone chooses straight finish before row opacity. Its Line/first-Face cache, Texture snapshots and table planning share cumulative resources and cancellation.

The [bounded Temp reference source](light-table-render-contract.md#temp-reference-redraw) maps its document-sized normal1 redraw once before the typed terminal. Owner XY belongs to geometry rather than a second outer transfer. Carrier absence rejects safely; complete hidden admission, cumulative costs, root copy, source straight and later row opacity retain their independent order. Ordinary Line/Vert-Line uses the same [normal1 reference redraw](light-table-render-contract.md#ordinary-line-reference-redraw), with four Pure/Vert aliases and LC material instead of its ordinary Common/Raster8 cache.

The [Paint/Select normal1 reference](light-table-render-contract.md#paint-and-select-reference-redraw) also maps only the fully drawn target temporary before typed copy/normal composition. LC and all Face materials compose directly before this single lookup; root counting, source straight finish and row opacity remain separate. Full hidden graph, deferred material preparation and source/table costs share cancellation and cumulative admission.

The [explicit reference quality](light-table-render-contract.md#explicit-direct-vector-quality) selects Normal1/AA2 direct-vector redraw before the same single cache lookup. AA2 may change same-child samples and alpha before Adjust; table planning, root copy, source finish and row/set opacity retain their order. Reference Paint materials remain deferred in either quality, and ordinary AA2 print consumers remain separate. The new PreviewOptions field requires C++ consumer rebuilds.

The [vector reference owner terminal](light-table-render-contract.md#vector-reference-owner-density-and-modes) admits effective density0..100/modes1..5 after this one cache lookup. Owner2 uses opaque present-sample arithmetic at forced100 and ignores copy locally; modes1/3/4/5 use normal transfer because the fresh child carrier is mode1. Global root-copy/straight remains independent, including for a small Ruler2 beside Text. Density0 still performs full admission/rendering, and later row opacity remains separate.

The [direct owner64 sources](light-table-render-contract.md#direct-reference-owners-with-depth64) use actual target32 Line/Face redraw and the same single resolved-cache lookup. Saved owner64 does not select a WORD cache transfer or change root copy/straight and later row opacity. Ruler/Shape use the distinct actual-depth cache transfer below; Direct-owner mixed DPI follows the linked geometry/material certificates.

The [stored WORD reference cache](light-table-render-contract.md#stored-reference-caches-with-depth64) also admits Ruler/Shape64. It preserves WORD material/flush/resolve, then maps RGB once before64DE10 narrows to32 and converts alpha. Copied fresh white/A0 becomes black/A0 under an inverse table; opaque present transfer becomes black/A255. Eight-byte backing shares preceding costs, null skips after full admission, and root copy/straight plus later row opacity remain independent.

The [translated Paint/Select source](light-table-render-contract.md#translated-paint-and-select-material-queries) resolves its corrected global gradient/affine Texture queries before this one Adjust lookup. Owner XY affects geometry and native material coordinates before mapping; scalar/root finish and later row opacity remain independent. Stored Ruler/Shape cache queries retain their local phase.

The [Ruler/Shape WORD print profile](text-font-backend-contract.md#cel-word-caches-for-ruler-and-shape) maps actual64 cache RGB once before64DE10 converts alpha and narrows to32. Blue/A32768 at owner50 under inverse gives paper `(255,255,192)`; opaque fresh white/A0 maps to black through the present leaf. It shares eight-byte preparation costs and keeps content alpha through Frame, independently of LightTable root finish.

### Export-owned staging

[`prepare_raster_export`](raster-export-contract.md) builds a fresh depth32 document after planning tables from the complete saved source stack. `5EC960` stages ordinary rasters through ChangeResolution2 before BYTE lookup, fixed RGB and owner density; its mode5 key therefore tests the mapped color. Its public caller passes AlphaCopy=false. `5ED450` resolves vector/Shape/Ruler sampling before mapping; TraceType0 selects weighted4x, other types modal4x. The bitmap-line branch ignores Adjust tables. Category filters, crop and size options, output sinks, grouped opacity and CLI publication are defined by the export contract.

### Typed RGBA terminals

Normal copy writes mapped latent RGB even when source alpha is zero. Normal composition retains the source-alpha and full-destination gates. Fixed plane RGB does not replace RGBA raster RGB; the existing WORD fixed-alpha OR with density remains effective.

The native Line request pre-materializes its whole document-sized temporary surface, including tiles without geometry. Copy with a table therefore maps transparent white throughout the logical request, including a completely empty Line owner. The rebuild visits that area and retains changed latent RGB; it keeps its sparse allocation policy for unchanged transparent white.

With a table present, mode-5 noncopy checks exact white at the original source depth before mapping. Copy bypasses that key. Mapped white is not keyed a second time, and WORD near-white that becomes white after high-byte conversion remains present. Without a table, the existing transferred-white key remains in effect.

Opaque present samples map RGB and use the existing selector-1 arithmetic, including numeric alpha 255 on WORD targets. Opaque missing blocks first map white through entry 255 and then use the RectFill arithmetic. With target maximum `M`, bit count `bits`, destination alpha `Ad` and mapped white `Cw`:

```cpp
if (Ad == 0) Cd = M;
Cd = max(0, Cd - (((M - Cw) * (M - Ad)) >> bits));
Ad = M;
```

The product uses a wide integer. The divisor is 256 or 65536; ordinary present composition divides by 255 or 65535. Thus mapped white 0 on an empty destination produces color 1. Adjust owners themselves are excluded from native fast-copy owner counts; table presence does not suppress copy.

## Limits and evidence boundaries

Archive reconstruction rejects active helpers `8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x1000, 0x2000, 0x4000` with `invalid_argument`; source bytes and parameter editors remain available. `634C20` initializes three BYTE table records at plane offsets 0xA0/0xB4/0xC8. Most of these binders load `[plane+A0]` as an offscreen pointer, but that value is the first `RCPointer` record's vptr. Its supposed depth is a function address from the vtable; subsequent scratch allocation and unchecked use have no valid image contract. Ordinary filter algorithms cannot be substituted for this archive path. Dust is different: its family gate returns false without writing the tables, and the loader ignores that return value. Inactive helpers retain bounded framing without running their binder.

Gaussian reads the owner's document and live selection before the supposed offscreen. Standard CEL loading calls the owner archive method before document attachment, so that archive path dereferences a null document. A saved live Gaussian helper therefore reopens with its bytes intact and no runtime tables, and active rendering rejects the unsafe archive profile. Its saved preview can still depict the valid live tables used during save. Attached binding follows the defined selection and cache rules above.

The planner checks layer and plane counts, addressable storage and cumulative work for overflow. It charges the full stack, wire visits, retained tables, composition and bounded curve work before the corresponding allocation or build. Native output shares these budgets with raster sources and vector caches. `length_error`, malformed framing, invalid numeric settings or cancellation publish no partial render. `has_unrendered_content()` reports an invalid active profile; a CLI failure preserves the prior output file.

The static target is PaintMan 6.6.0.0 with rcwCmn 6.5.8.0. Core formulas and scope follow `43FE40`, `61B350`, `614C00`, `614CF0`, plane initialization/loading `634C20/634CF0`, BYTE binders `65DE60/664A40/66A6F0`, General traversal `62AEF0/63E860/63C4A0`, RGBA leaves `64C630/64DE10/64F020/64FB40`, and runtime `RectFill64` and `RenderPixelColor64Alpha`. PaintMan at108874–108892 establishes archive-before-attachment;898573–898585 initializes the null owner document;1001744–1001886 establishes Gaussian's document access and live-selection early return. Command lifecycle evidence includes `6552E0/655510` (query/execution), `634DD0` (settings), `449DF0/449E80/449F20` (parameter history), `44AF60` (addition replay), `6E00E0/6E2CE0` (Gaussian/Dust completion), and `659080/65C3A0` (Gaussian destruction). The original plane-stack analysis locates the owner remap lifecycle. The x87 instruction stream, original runtime pixel goldens, different versions and platform execution remain separate evidence.

Same-document General floating capture creates fresh payload owners through `672050` and copies common fields through `60D840`; it inherits no owner RGB tables. Its flattening and final fresh helper remain unmapped, while the ordinary document remainder consumes its own maps. Generic external runtime clones can copy source-owned tables through `61FBB0`; those tables belong to the incoming runtime payload, rather than the current document's Adjust stack. The rebuild's archived clipboard payloads contain no such runtime tables.

Viewport affine sampling remains a UI consumer. Ordinary RGBA display uses the selector skip above; export-owned resampling uses the staged policy. UI/UX, mouse, Windows and physical-pen execution are outside these headless checks. The runtime cache changes the C++ Plane layout; CEL/DGA schemas are unchanged. Raster export and attached-helper commands expose separate C++ APIs.

## Behavioral checks

`tests/adjust_render_contracts.cpp` exercises independent numerical literals, scope overwrite/restore, hidden and excluded owners, forward plane composition, safe identity profiles, unsafe active helper rejection, resource refusal, cancellation, typed terminals, normal preview snapshots, mask isolation, Line resolve, actual CEL save/reopen, safe Adjust Apply queries and typed addition replay, completed-setting result1/1219, live Gaussian geometry and retained tables, cache witness invalidation and parameter-only settings replay. `tests/adjust_render_cli_contracts.cpp` runs the real headless executable and compares complete PNG8/PNG16 output for independently specified pixels, including zero-alpha latent RGB and failure publication.

```sh
cmake --build build/macos-arm64 --target paintman_adjust_render_contracts paintman_adjust_render_cli_contracts paintman_process -j 4
ctest --test-dir build/macos-arm64 -R '^paintman_adjust_render(_cli)?_contracts$' --output-on-failure --timeout 60
```

The [Paint/Select WORD print profile](text-font-backend-contract.md#cel-word-caches-for-paint-and-select) separately uses owner-sized actual32/64 normal2 caches, saved Paint212/Select208 density, WORD per-child flush and pre-Texture eight-byte reservation before the target32 paper terminal. The direct LightTable source remains target32 with its own owner preprocessing.

The [Temp WORD print cache](text-font-backend-contract.md#cel-word-normal1-cache-for-temp) separately consumes owner-sized actual32/64 normal1 LC pixels. Its private WORD producer retains compose-created A0 RGB for opaque/Adjust transfer, while direct LightTable target32 and other output publication policies remain independent. Eight-byte backing uses the shared Plain1x cost plan.

The [Line/Vert WORD print dispatch](text-font-backend-contract.md#cel-word-cache-dispatch-for-line-and-vert-line) has an independent actual64 fresh-cache certificate: real Raster8 masks take the native target64 default skip, leaving white/A0 for the ordinary or opaque/Adjust terminal. It retains full preparation and eight-byte costs; normal display remains32-only, and direct LightTable redraw uses its separate target32 LC material path.

The [Temp higher-DPI print profile](text-font-backend-contract.md#cel-temp-caches-at-higher-dpi) prepares owner32/64 caches at actual owner DPI before the exact2/4/8x scaled source-depth skip. It preserves lower content even in mode2; same-DPI output and direct LightTable redraw retain their independent terminals, and full admission/resources/cancellation still precede the skip.

The [Line/Vert higher-DPI print profile](text-font-backend-contract.md#cel-line-and-vert-line-caches-at-higher-dpi) retains actual owner DPI for both Raster8 preparation and formal cache32/64, then takes the outer exact2/4/8x color-cache skip. It leaves lower content visible even in mode2, while same-DPI terminals, display and direct LightTable retain their own profiles; complete resource and cancellation behavior remains active.

The [Ruler/Shape higher-DPI print profile](text-font-backend-contract.md#cel-ruler-and-shape-caches-at-higher-dpi) prepares the actual owner-sized32/64 cache at owner DPI, retaining local raw8 material queries and complete resource admission. The outer exact2/4/8x wrapper skips that color cache in every mode, leaving lower content and the Frame postpass independent. LightTable and same-DPI print retain their own terminals.

The [Paint/Select higher-DPI print profile](text-font-backend-contract.md#cel-paint-and-select-caches-at-higher-dpi) prepares actual32/64 owner-sized caches at owner DPI while retaining strict owner-relative child metadata, local material queries and eager/deferred Texture admission. Exact2/4/8x outer wrappers skip the color cache without opaque fill or cache table lookup. Same-DPI print, direct LightTable redraw, lower content and Frame keep their separate terminals.

The [complete vector print DPI selector](text-font-backend-contract.md#cel-vector-caches-with-the-complete-dpi-selector) admits finite positive owner DPI within each existing cache-context/graph/material/resource certificate. Exact same-DPI color transfer remains independent; every nonmatching-DPI actual32/64 cache completes preparation before a source1-wrapper skip or native default no-write path. Source1 General sampling, LightTable, display and dynamic cache histories retain their own boundaries.

The explicit [General LAYP print session](text-font-backend-contract.md#general-layp-print-session) selects the current mode4 raster and its independent BYTE/WORD alpha-gray leaf. It preserves actual-format fragment cursors, owned padding reads and strict physical bounds, while ordinary Text colors, Frame and complete Adjust planning remain separate. Existing overloads keep Color; the explicit QImage route works without fonts for General-only graphs and rejects unsupported producers instead of falling back.

The same explicit [Line/Temp LAYP print dispatch](text-font-backend-contract.md#line-and-temp-layp-print-dispatch) fully prepares the certified caches, then omits ordinary Line/Vert transfer while Temp retains colored normal1 LC output. Active child selection does not gate these families; complete hidden/null admission, actual32/64 costs and cancellation, DPI default skips, single Adjust and real QImage/font-capability branches remain intact. Paint/Select/Ruler/Shape uses the independent activity/RTTI gate below.

The [Paint/Select/Ruler/Shape LAYP print gate](text-font-backend-contract.md#paint-select-ruler-and-shape-layp-print) admits their existing actual32/64 cache certificates, fully prepares safe branches and omits final transfer. Active invalid selection or mode4 vector children reject before cache-null/visibility because their native RTTI cannot produce a Raster plane. Complete materials, hidden admission, resources and cancellation remain shared; General gray, Temp color, Text and Frame keep independent terminals.

The [bounded NotPrint span](text-font-backend-contract.md#notprint-membership-with-original-source-indices) selects output by full owner family while preserving original indices and complete Adjust binding. Excluded certified vectors still prepare caches; excluded Text avoids font production and excluded Frame creates no plan. Safe full-list membership is an explicit modern repair of the native first-entry loop; CPU and actual QImage share costs, cancellation and retained-owner Color/LAYP terminals.

The [stored LightTable cache DPI dispatch](light-table-render-contract.md#stored-reference-cache-dpi-dispatch) prepares Ruler/Shape32/64 at actual owner WH/depth/DPI, then omits every nonmatching-DPI RGBA transfer within the existing producer bounds. Complete resources/cancellation, global copy, Shape-versus-Ruler root counting, whole-source straight and later row mapping remain independent; None/model and the separate direct-vector redraw certificates remain independent.

The [Line/Vert/Temp mixed-DPI LightTable redraw](light-table-render-contract.md#line-and-temp-reference-dpi-redraw) uses target-sized32 geometry with staged owner/target scale, native NULL or affine conversion and scaled raw XY. Saved LC material/profiles, full hidden admission, shared resources/cancellation and scalar/Adjust/root/row order remain certified; generic/display/print admission stays independent; Paint/Select uses its separate material certificate below.

The [Paint/Select mixed-DPI LightTable redraw](light-table-render-contract.md#paint-and-select-reference-dpi-redraw) shares target32 geometry scaling with Line/Temp, while global material queries preserve the native reciprocal stages even at zeroXY. NonzeroXY Texture retains fixed1/16 context-inverse composition before its material inverse. Full hidden/deferred/query/resource admission, cancellation and scalar/Adjust/root/row order remain intact; None/model, generic/display/print and stored Shape consumers stay independent.
