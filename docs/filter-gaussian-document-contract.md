# Gaussian document driver contract

## Interfaces and ownership

```cpp
bool can_apply_document_filter(const DocumentData&, FilterKind);
bool document_filter_executes_on_layer(FilterKind, std::uint32_t family);
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
FilterDriverResult Document::apply_gaussian_filter(const GaussianBlurSettings&,
    std::stop_token = {}, const std::string& label = "Gaussian blur");
```

The shared Document protocol accepts all 13 backend kinds: Dust, GaussianBlur, [Contrast](filter-contrast-document-contract.md), [Level](filter-level-document-contract.md), [ToneCurve](filter-tone-curve-document-contract.md), [AutoContrast](filter-auto-contrast-document-contract.md), [HSV, ColorBalance, Unsharp](filter-color-document-contract.md) and the [four fixed convolutions](filter-convolution-document-contract.md). `FilterDriverResult` and `FilterDriverStatus` alias the existing Dust result and status types. A preview owns a deep baseline and immutable selection witness tied to its originating Document. Copies share one token; callers serialize access, join the worker before reading readiness or accepting, and keep the Document alive. Each run starts from baseline and invalidates previous output. Same-thread reentry is rejected; successful acceptance consumes all aliases.

Gaussian command admission requires a visible owner in `10000100`, `10000400`, `11000800`, `11001000` or `18004000`, a valid current child, and at least one marked visible operable child. Execution checks owner mark/operability; child busy flags participate in neither query nor execution gates. Raster execution accepts the four families excluding `10000400`. That family's interactive command opens a settings-only dialog; repeat performs no Gaussian operation. Settling a pre-existing floating selection remains a separate command prelude.

The owner executes only when marked, visible and operable. An active mode-4 child executes alone when visible, independently of its mark or operability. Otherwise the driver visits every marked visible child in stored order, including busy or nonoperable children after query admission. Canonical depths 1/2/8/16/24/32/64 are supported. Common dimensions/depth must match raster storage; Gaussian admits independently positive finite plane Common and raster DPI.

## Worker geometry and sampling

Let `A` be the actual selection carrier plane-0 rectangle, `O` the primary owner origin, `C` the selection origin, `B` the stored bbox, `dp` the child Common DPI and `do` the owner DPI. Child Common origins add no offset.

```text
pageLimit = trunc0_edges((A - O) * dp / do)
state0: work = pageLimit
state1..4: work = intersect(B + C - O, pageLimit)
PX radius = size_px
MM radius = (raster_dpi * size_mm) * 0x1.42850a142850ap-5
```

Each page edge truncates toward zero. The selected bbox stays unscaled. State0 ignores the retained selection origin; states1/2 use the rectangle without consuming mask bits. States3/4 gate final RGBA writes with carrier sample `(x - (C.x-O.x), y - (C.y-O.y))`. Carrier DPI adds no resampling. Convolution still reads unselected neighbors. Mode4 preserves center RGB and blurs alpha; the existing host BYTE/WORD kernel supplies the two passes and capped support.

For `A=[0,0,100,80)`, `O=(10,20)`, `dp/do=600/300`, state0 work is `[-20,-40,180,120)`. With `C=(30,40)` and `B=[5,6,25,26)`, selected work is `[25,26,45,46)`; target `(25,26)` samples carrier `(5,6)` at any carrier DPI. Pixel radius7 remains7 for child DPI150/300/600; MM1.27 at raster DPI150/300/600 gives7.5/15/30.

A nonzero selection with empty page intersection returns normal worker false. State0 continues even with collapsed work. The normal outer worker returns true after the lower operation, independently of pixel or backing changes. Invalid input, cancellation and resource failures follow the rebuild's atomic rejection policy.

## Copyback, history and publication

The final footprint is built from the original work rectangle before target clipping:

```text
T = work edges rounded outward to multiples of256
D = [T.left-256, T.top-256, T.right, T.bottom] intersect target page
```

[Low-depth copyback](filter-gaussian-low-contract.md) preserves existing bytes and follows its depth-specific materialization. RGBA32/64 preserve existing raw padding and ensure every tile intersecting `D` has backing, including transparent white tiles outside the selected pixels. There is no execution-time Optimize. At32 bits, a partial-width right-page piece also visits tile `(W/256,D.bottom/256)` when `D.right==W` and `D.bottom<H`;64-bit final Copy has no such tail. New clear words are `0x00ffffff` and `0x0000ffffffffffff`.

For a missing769×769 target, zero mask and work `{768,300,1,1}`,32-bit keys are `{(2,0),(3,0),(2,1),(3,1),(3,2)}`;64-bit keys omit `(3,2)`. Both have zero changed pixels and changed storage. Work `{512,512,1,1}` entirely outside a512×512 target still copies its intersecting margin tile `(1,1)`. A collapsed state0 work point `(256,256)` copies margin tile `(0,0)`.

Ordinary execution prebinds every child. Cleared selection binds full child pages; selected execution maps the stored rectangle with child0 Common DPI, clips it to child0, then uses that common window for every child. An empty child0 window suppresses every binding while workers still run. Bindings latch native raster dirtiness independently of worker changes. First worker false stops later execution. Normal statuses1/2 publish completed writes and binding dirtiness, retain Redo and add no item;1219 enqueues one typed ROI item even when empty and clears Redo. Undo/Redo replay only bound regions and retain native dirty latches; Save clears those latches. Copyback outside a bound history ROI remains outside that item's replay scope.

Cached preparation omits prebinding. Acceptance uses each raster child's own Common-DPI selection window and skips empty bindings, then always records1219 for a ready normal result, including driver1/2. Preview-disabled preparation keeps the ordinary common-window/status policy. Cancellation, rejection, stale capture or allocation failure preserve the live document and history. A ready token remains retryable after failed acceptance. MainWindow routes interactive acceptance and repeat through these Document APIs; settings-only admission stays independent. Sampled visual previews have their own Raster adapter.

## Limits and evidence

Both size fields are validated: finite MM0..1000 and PX0..20000. Effective radius must be finite and at most `INT_MAX/2-1`; support is capped127. Geometry must fit signed32, and consumed raster tiles require canonical byte counts and in-range keys. The operation accumulates storage and work across capture, siblings and history preparation. RGBA reserves dense temporary/output tile capacity and convolution tap visits before allocation; final clear tiles add complete backing and65,536 work units each. These limits and atomic exceptional failure are modern policies.

Static targets are PaintMan6.6.0.0 x86 and rcwCmn6.5.8.0. PaintMan establishes query `6552E0`, marked driver `651960`, transaction `6540D0`, worker `65C0A0`, initializer `658650`, passes `65A590`/`659120` and final Copy `6583B0`. Horizontal processing holds the final scratch write lock and moves its cursor before the mask gate; baseline Copy and transparent-white samples explain complete `D` backing. rcwCmn Copy32 at lines219249–219267 establishes the terminal `NextCursorY`; Copy64 at197787–197805 suppresses final-column advance for present source.

`tests/filter_gaussian_document_contracts.cpp` exercises native admission/traversal, literal geometry/mask/copy footprints, independent DPI channels, normal-failure publication, cached acceptance, typed replay, stale capture, settings reentry, allocation refusal and cumulative limits. Original runtime pixels, x87 equivalence, sampled/live visual parity, other versions, Windows execution and physical input remain outside this evidence.
