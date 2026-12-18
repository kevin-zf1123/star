# Layer and plane workflow contract

## Ownership and API

```cpp
std::vector<std::uint32_t> new_layer_families(const Document&);
Layer make_layer(const BaseInfo&, const LayerCreateOptions&);
Plane make_plane(const Layer&, std::uint32_t family, Bytes name,
                 std::uint64_t color, const AdjustParameters&);
bool Document::edit_layer_plane(LayerPlaneOperation,
                                const ElementConvertOptions&,
                                const std::string& label);
bool Document::set_adjust_parameters(std::size_t layer, std::size_t plane,
                                     const AdjustParameters&,
                                     const std::string& label);
```

`Document` owns publication, floating-content settlement, history and dirty state. The free conversion and merge workers prepare a complete candidate and publish it only on success. Callers that need Undo use `Document::edit_layer_plane`; the free workers deliberately do not create history.

New objects use `insert_layer` and `insert_plane`, whose history retains the inserted object's identity and later detached state. Conversion and merge publish a grouped structural/payload exchange. Undo restores the source objects and their identities; Redo reuses the replacement identities. Surviving objects retain their current names, opacity and visibility. Existing floating content is settled in the same group before conversion or merge. An empty operation without floating settlement creates no history.

These APIs require serialized access to the public document graph. UI dialogs retain the document and verify activation, selection and generation before publishing. Frame and Vanishing Point settings additionally borrow the document through their existing exclusive modal sessions. C++ consumers must rebuild after changes to `Document`'s private history layout; the CEL format is unchanged.

The [selection-to-layer command](selection-layer-bridge-contract.md) separately exports canonical bitmap carrier bits and physical block presence, preserving carrier DPI/raw origin and ignoring the controller bounds for materialized masks. It appends one selection layer with AddLayer history, preserves live selection/floating content and newer selections during replay, and performs its final stop/currency check after all structural preparation. Ordinary New Layer keeps its existing insertion policy; the inverse [layer-to-selection core](layer-selection-bridge-contract.md) has its own live-carrier Copy1 and selection-history contract. UI wiring remains separate.

## Creation and conversion

### New Layer and New Cel

New Cel exposes the initial layer family and 32/64-bit color precision, remembering them under `Data/CelNewLayerType` and `Data/CelNewLayerBitCount`; its initial default is Binary Paint. New Layer independently remembers its family, name and precision under `Data/NewLayerDlg`. New Layer inserts immediately after the current layer. Its candidate set suppresses an existing Frame family and suppresses the three Paint families when a Paint owner exists. The successful open/save path supplies native document mode: unnamed=0, CEL=1, DGA=2, other image=3. DGA suppresses all Paint families; unnamed/other-image documents also suppress them when a Draw owner exists. CEL permits Paint beside Draw. The archive's DGA flag is independent of this runtime mode.

| Layer family | Initial plane order | Specific behavior |
| --- | --- | --- |
| `0x10000100` Normal | `0x10000001` | One ordinary raster |
| `0x11000800` Binary Paint | `0x12100001`, `0x11110002` | Color first; both planes use mode 5 |
| `0x11001000` Gradation Paint | `0x12100001`, `0x11110001` | Color first; both planes use mode 5 |
| `0x21200000` Vector Paint | `0x22100001`, `0x21110001` | Independent Border and empty typed pools |
| `0x18004000` Raster Indicate | `0x10000001` | One ordinary raster |
| `0x10008000` Raster Select | `0x10000001` | Depth 1, layer opacity 50, fixed plane color `0xffff00007fff0000` |
| `0x40001000` Frame | `0x40001008` | Origin Frame, scale 100, angle 0 |
| `0x40020000` Vanishing Point | `0x40000080` | Empty point list, angle step 5, opacity 50 |
| `0x40000200` Adjust | `0x40000010` | Contrast, Level or Tone Curve helper; layer restore field 0 |

The first plane is current and selected. Special planes use zero common width, height and depth, with the owner's DPI. Adjust creation configures the helper before insertion. Camera Plane creation also completes its settings dialog before publishing; cancelling either dialog leaves the graph and history unchanged.

### Stylos vector drawing (DGA)

New Cel can create a Stylos drawing with a 32-bit vector Line owner (`0x22100000`). In the Win32 original, `0x60F1A0` selects the owner, `0x612580` constructs it and `0x619C60` populates its planes through `0x6290A0`. In the rebuild, `make_stylos_vector_drawing_layer` creates the six empty vector record pools with high-water marks of −1. It reads `ColorTracePlaneNum` and the six `ColorTraceColorN` values, appends the trace planes (`0x21220001`) in descending index order, then appends and selects the main line plane (`0x21210001`) with `MainLineColor`. By default the order is blue, green, red, black. The child dimensions and depth are zero and their resolution is 16 times the drawing DPI. The first Save dialog selects DGA.

### New Plane

The public candidate set differs from the initial topology:

| Owner | New Plane choices |
| --- | --- |
| Binary/Gradation Paint, Raster Indicate | Ordinary raster |
| Raster Draw/Modify | Binary or gray line |
| Vector Draw/Modify | Vector binary line, vector gray line, raster DetailLine |
| Vector Paint | Vector mainline, vector gray mainline, vector paint, ordinary raster |
| Frame | Camera Frame |
| Adjust | Adjust helper |

Normal raster, Raster Select and the other special owners have no public New Plane action. `new_plane_families` returns an empty candidate list for these owners. The legacy catalog residue `0x20000100` remains opaque in the current native reader.

A plane with family bit `0x10000` is appended; bit `0x20000` or exact family `0x22100001` inserts at the head; other planes insert after the current plane. Raster line families `0x11210001`, `0x11220001` and `0x11240001` use eight times the owner geometry and DPI with 1-bit storage and mode 1 for all three families. The gray-line role name does not select an 8-bit constructor. Explicit depth in loaded archives and cloned planes remains intact.

### Copy Plane

`Document::copy_current_plane` appends a fresh empty Vert (`0x21210001`/`0x21220001`), Ruler (`0x40000001`) or Shape (`0x40000002`) child when its owner is runtime-operable. The source's common metadata and name are copied, with the native copy suffix appended; the new mode is 1, ordinal is -1 and runtime identity is fresh. Both Pure aliases, both Paint aliases and Border are excluded by the public query. Source visibility, busy and selected flags do not themselves prohibit Copy.

The vector Copy slot is `634B60 -> 60D4B0`, which copies common metadata only. The cloned child has constructor-empty ownership and command lists; the owner's shared graph, pool H and original child payload remain unchanged. AddPlane history removes and restores that same child identity. This route is available through the existing Plane Copy action; loaded owners retain the native runtime-operable classification.

### Convert

Conversion collects selected, visible, uninhibited source objects in collection order. Layer targets are Normal, Binary Paint, Gradation Paint and Raster Indicate. The Normal target accepts 32/64-bit precision; the other targets use 32 bits. A default-role Color plane enters the target Color slot only when the source and destination Paint families match; the other source content enters the target Line slot. The replacement is inserted after the resolved source layer. A single source supplies its origin; multiple sources start from constructor origin zero. Paint-to-Paint conversion forces source removal.

Plane conversion exposes family, name and keep-source controls. It has no independent precision control. Ordinary raster replacements inherit owner depth; dedicated line families retain their 1-bit constructor storage. The replacement is appended. Single-source same-family targets are excluded, and Paint role candidates are filtered by the selected source categories.

Vector-to-vector plane conversion removes the source. Vector-to-raster conversion honors keep-source. Raster Paint conversion protects a single default role plane by forcing keep-source; multi-source role targets remove sources, while a generic target retains any selected default roles. Both UI controls and core execution use these rules.

Raster conversion dispatches by both source and destination subtype. A line source entering an ordinary target uses packed 8×8 coverage, threshold 127 and its fixed color. Cursor positioning uses the actual child/owner DPI multiplier, including non-eightfold children produced by Merge. Each source block contributes only complete eight-column/eight-row groups; the scanner uses its real row pitch and preserves raw-pointer row aliasing inside destination tile backing. A write beyond actual backing rejects atomically. Ordinary conversion takes AlphaCopy from the destination and white-key from the source. Vector conversion calls the single-child affine materializer at the destination DPI, independently of normal display admission, owner opacity and raster siblings. The direct binary sink retains forward line order, transparent-line clearing, native cursor behavior, quarter curve-sampling step and the forced minimum width. Ordinary Text/Indication conversion can explicitly select the independent target-DPI mask consumer below; it does not consume the ordinary display cache.

### Ordinary Text layer conversion

`ElementConvertOptions::text_fonts` defaults to `ElementConvertTextFonts::None`, retaining the existing compatibility-cache path and its refusal of native-layout display caches. Selecting `Qt` enables exact Text `40000004` children of ordinary Text `40000800` or Indication `48040800` owners. The public Plane Convert candidate gates remain unchanged: these special owners do not acquire a Plane Convert action. Text under other owner families remains outside this new profile.

The headless route is:

```sh
paintman_process input.cel output.cel layer-convert --convert-family general --depth 64 --text-font-backend qt
paintman_process input.cel output.dga layer-convert --convert-family indication --keep-source 1 --layer 0 --text-font-backend qt
```

`--convert-family` is required and accepts `general`, `binary-color`, `gradation-color` or `indication`. General accepts depth32/64; the other targets use32. Without `--layer`, conversion retains saved owner selection and the native visible/inhibited gates. A supplied zero-based `--layer` selects exactly that owner without requiring a current child. Complete CEL/DGA encoding precedes atomic file replacement. Invalid parameters, unavailable fonts and late malformed Text preserve the input and existing output.

Font construction is lazy until a consumed Text child. It follows the [font backend's main-thread/application lifetime contract](text-font-backend-contract.md#runtime-and-resource-ownership), with a shared font instance and cumulative mask budget for the request. Independent glyph and leader masks use **target offscreen DPI**, including point-size measurement, and project the full `sourceOwnerOrigin + childAnchor` by `targetDPI / childDPI` before truncation. Source owner geometry must remain valid for constructing the destination page; the Raster Export bypass of unused owner geometry does not apply here. Display caches, source payloads and native string suffixes remain unchanged.

Native `63C210 → 642010(destination,100,0)` writes directly into the destination, with no fresh page temporary or ChangeResolution2. Glyph ink writes first; leader ink then replaces it, including an opaque existing pixel. RGB is COLORREF's low bytes, expanded by257 in64-bit storage; alpha is fully opaque. Owner and child density, opacity modes, fixed-color settings and Adjust tables do not change this terminal. Whole-layer conversion consumes children in saved order, including hidden, inhibited and unselected children. Empty Text may still paint an enabled leader. White mask samples leave prior pixels unchanged, so a later blank Text preserves earlier ink. Block `(0,0)` and clipped visited mask blocks remain allocated even when white, with no extra end-cursor block.

When this explicit path consumes Text, ordinary target geometry stays at its constructor width/height/DPI, resolved from the current selected source (or the last selected source). It does not expand to glyph or allocated raster bounds. Target planes execute in collection order; each receives its source owners and children in saved order. A single source initially supplies raw origin, but each Text child sets target raw origin to `(0,0)` immediately after writing, without relocating backing. A later raster child therefore uses the updated origin. Target position Lengths retain native default `{0,-1,0}`; source Lengths are not copied. Keep-source and Undo retain the original typed values and identities.

Text preparation and rendering count storage, work and padded mask pixels together. Materialization and history staging have separate counters. Font failure discards the conversion candidate and retains old Undo/Redo. The independent pre-dialog Alpha reset described below still occurs before Document staging: a live mode4 reset remains effective even when later font preparation fails. Qt metrics, fallback glyphs and line pixels are modern adapter results, not original GDI goldens.

## Merge Same

Layer Merge Same scans the entire document by exact family, including nonadjacent, hidden and unselected sources. The earliest layer survives. Families with bit `0x40000000` are excluded. Normal and Raster Select donors lower into the survivor's first plane; other supported raster and vector owners append donor plane shells. Raster bounds expand from allocated source tile extents, including zero-valued backing, negative origins and eightfold child geometry. An absent sparse surface contributes no extent. Vector expansion consumes the last published shadow-cache block extent; `PreviewScene::publish_vector_cache_extents` publishes it without history or archive changes. Hidden or unrendered owners retain their prior cache state.

Plane Merge Same scans only the current layer. It groups by exact plane family and additionally compares the complete Color64 value when family bit `0x00200000` is set. The earliest plane survives. Selection and visibility do not filter donor discovery.

Equal-plane-DPI raster transfer takes AlphaCopy from the source mode 4 and white-key behavior from the destination mode 5. AlphaCopy bypasses white-key. Packed32 source sampling, separate 32/64-bit rounding, low-depth composition and gray16 conversion use the existing native copy arithmetic. CommonCopy3 allocates destination backing before pixel gates; only its low-depth source branch advances the cursor beyond the final pixel and can allocate an additional block. Low-depth destinations execute the three-copy path over the requested rectangle, including sparse holes. Merge uses the source block extent and skips an empty extent; conversion processes the full target request even for an empty source. A 16-bit temporary distinguishes CopyAll zero backing from forced-copy transparent white; 24-bit temporaries start white, and the 8-to-24-bit copy uses inverted gray. Zero-alpha source RGB remains observable in 16/24-bit output.

Different-DPI raster transfer stages through native ChangeResolution2: source and destination rectangles are clipped independently. Fourfold, Double, Half and Quarter shortcuts use the original approximate size predicates before general resampling, including small equal-size requests. The generic path uses owner-DPI sampling windows, source white-key and destination AlphaCopy; the specialized line path uses its integer child-DPI multiplier and binary temporary. Both sample the original source before destination quantization. Shortcut getters use packed32 or packed64 according to the destination; mode 0 uses integer buckets (binary majority only for 1-to-1-bit), while mode 1 uses area weights and the source CalcPixelValue slot. The native general 64-bit destination leaves a non-64-bit source unchanged. A 64-bit source entering the non-64-bit general path has an empty CalcPixelValue slot: the packed output retains the clipped source-height initializer. These native no-write and empty-slot behaviors are distinct from successful color resampling.

Vector plane merge transfers owner lists within one graph. A source Paint face replaces the first sink-owned face linked to the same Region and clears its marked bit. Layer merge allocates fresh pool IDs and remaps vertices, subcurves, models, lines, loops, regions, faces, gradients, textures, Border references and child owner lists together. Raster companions are transferred separately from the vector graph. Cloned vector planes retain their source DPI. The source graph is rebased with plane/owner DPI ratios and the old target origin, then the complete graph receives the native raw16 expansion shift. Known references are remapped; skipped record and plane suffixes remain raw. The target envelope survives while donor-only envelope tails have no destination slot.

Conversion and merge first exit the active Alpha edit mode, resetting every mode-4 plane to mode 1 without history or dirty state. Convert performs this before its modal dialog, so Cancel retains the reset. New and Setting do not perform this reset. Graph preparation then occurs on candidates. Allocation, malformed input, invalid geometry or unsupported content leaves the graph, floating state and history intact after that independent Alpha reset. This atomic failure policy intentionally differs from the native Layer Merge Same catch-and-finalize path, which can commit a partial group and unbalanced dirty tokens.

## Settings

Layer Setting and Plane Setting both open the selected child plane's specialized editor. Raster, vector, ruler and shape planes do not acquire a generic settings dialog; their existing Property command remains separate.

| Plane | Editor and history |
| --- | --- |
| Text `0x40000004` | Existing text dialog, derived glyph cache and typed text history |
| Origin/Camera Frame | Typed position, scale and angle through Frame session history |
| Vanishing Point | Point list, angular step, color and opacity through Vanishing session history |
| Adjust `0x40000010` | Settings dialogs for eight recovered parameterized helpers and plane-local history; six parameterless helpers return successfully |

Frame and Vanishing settings bind before the modal dialog; Cancel restores the effective parameters and retains the native owner dirty latch. Unedited Vanishing coordinates retain their units, references and selected markers. The temporary session is released on acceptance, cancellation or exception.

Adjust stores `u32_be kind` followed by a length-delimited helper payload. Kind 1 is two signed integers. Kind 2 contains up to four sections of four signed integers and a binary64 gamma. Kind 4 contains interpolation, up to four curves and at most 32 signed coordinate pairs per curve. Edited writers emit four channels/curves and preserve known wrapper, channel and payload tails. Loaded Gaussian Blur (`0x200`), Unsharp Mask (`0x1000`), Hue (`0x2000`), Color Balance (`0x4000`) and Dust (`0x8000`) helpers also expose their native parameter dialogs. Their payloads are respectively `f64 mm, i32 px`; three `i32`; three `f64`; three `f64, i32 keep`; and `i32 type, f64 mm, i32 px`. The six parameterless kinds (`8, 0x10, 0x20, 0x40, 0x80, 0x100`) retain their exact discriminator and tails; Setting succeeds without a dialog. Unknown, absent or malformed helpers remain raw and reject semantic editing. The rebuild omits empty history entries even though the native Settings wrapper can enqueue them after a successful parameterless helper call. A settings no-op preserves the original bytes and history; an edit owns only helper bytes, so Undo preserves the current name and other common properties.

## Limits and evidence

Decoded canonical raster storage and typed native vector archives support mixed owner and plane DPI. Malformed topology, opaque unsupported formats, invalid tile layouts and numeric overflow reject before graph publication. Raster operations check addressable storage and visit counters. Vector codecs check field widths and list lengths. C++ consumers must rebuild for the `Layer` cache-extent and `VectorRenderContext` sampling fields; neither enters CEL.

The target 6.6.0 reader skips unknown section tails. Retaining those bytes does not assign future-format semantics to them. For heterogeneous vector child DPI, the rebuild chooses the first non-raster child as the graph's matrix representative; native selection depends on runtime pointer order. The standard equal-child-DPI case has one identical matrix for every candidate. Atomic candidate publication intentionally replaces the native partial-failure dirty-token asymmetry.

Adjust rendering derives immutable per-owner BYTE RGB tables for Contrast, Level and Tone Curve, with safe identity and refusal profiles defined in the [Adjust rendering contract](adjust-render-contract.md). Editing and native save/reopen preserve helper parameters independently of those transient tables. Frame/Vanishing parameter dialogs do not add Canvas drag tools. Windows execution, 6.6.8, physical devices, native UI layout and original pixel goldens are not established by these APIs.

The primary target is Windows PaintMan 6.6.0.

Key instruction anchors are `0x4373A0` for New Plane candidates, `0x437AB0` for conversion candidates, `0x438010` for plane keep-source rules, `0x47DA50` for Layer Convert, `0x47E6C0` for Layer Merge Same, `0x481660` for Plane Merge Same, `0x482380` for Plane Convert, and `0x62AE5C–0x62AE6F` for owner-provided replacement depth. The full `0x4373A0` body generates New Plane choices; it must not be interpreted as the Paint layer initializer. Binary/Gradation default role pairs are constructed by the owner initializers, while `0x437AB0` adds them to conversion choices.

The path classifier is `0x43A7C0`, its New-family consumer is `0x436250`, and the nonhistorical Alpha reset is `0x4789C0`. `0x478040` writes mode 4 for a nonzero flag and mode 1 for zero; the inverse conditional in the historical plane-stack prose is contradicted by `neg/sbb/and 3/inc` in the original instructions. Public line allocation at `0x629860` and `0x62C130` passes depth 1 and owner DPI×8. Raster materialization dispatch is `0x63C210`, with `0x5EADF0`, `0x5EC960` and `0x5ECD60`; direct bit drawing is `0x5EB050`. Vector rebasing is `0x63B950`; copy-before-expand is `0x6345B0 → 0x620BD0 → 0x630270`. SDK ChangeResolution2 is `0x105474D0`; GetExtentBlock is `0x10553DD0`. Adjust Settings dispatches from `0x634DD0` through helper slot `+0x20`: the additional dialog entries are `0x658050`, `0x66CBB0`, `0x663360`, `0x65C540` and `0x65FCC0`; parameterless helpers use `0x651B20`. SDK general-resolution source slots and low-depth setters are recorded in the rcwCmn Win32 exports (`ChangeResolution`, `CalcPixelValue`, `Set8BitColor`, `Set32BitColor`); the 64-bit vtable at export `??_7RCVOffscreen64Bit@@6B@` assigns the empty base stub to `+0x174`.

Text static authority is PaintMan ASM947571–947589 (`63C210 → 642010`,density100/mode0 and immediate origin reset),953184–953223 (`63FB50` child traversal), and205212–205253/205447–205620 (`47DA50` target geometry and target-plane traversal). `640770` direct32/64 stores are at954809–954817/954933–954945. Native default Lengths follow `60D370` at868478–868485 and rcwCmn `RCLength()` at74109–74117.

## Behavioral checks

`tests/text_layer_conversion_contracts.cpp` adds literal32/64 mask bytes, leader replacement, white-block topology, all four targets, hidden child admission, mixed-DPI anchors, native Lengths, origin reset between raster siblings, clipped page geometry, source/cache preservation, one-step Undo/Redo, late failure with old Redo, the independent Alpha reset and actual CEL/DGA/PNG CLI checks. On macOS arm64 all seven focused suites pass: Text Layer Conversion229, Text font22142, Text Raster Export67, unavailable backend2, Layer/Plane225, Batch Operation251 and Document History6018 checks. Staged whitespace and local Markdown link checks also pass. The public `ElementConvertOptions` C++ layout changed and requires consumer rebuild; CEL/DGA schema is unchanged. This run does not execute the original, UI suites, Windows, physical pen or mouse control, and does not run a separate full no-Qt configuration.

```sh
cmake --build build/macos-arm64 --target paintman_text_layer_conversion_contracts paintman_text_raster_export_contracts paintman_text_font_backend_contracts paintman_text_font_unavailable_contracts paintman_layer_plane_contracts paintman_process paintman_document_history_contracts paintman_batch_operation_contracts -j8
ctest --test-dir build/macos-arm64 -R '^paintman_(text_layer_conversion|text_raster_export|text_font_(backend|unavailable)|layer_plane|document_history|batch_operation)_contracts$' --output-on-failure -j2
```

The commands below record the separate existing workflow/UI checks. They are not part of this Text conversion run.

`tests/layer_plane_contracts.cpp` checks factories and native byte layouts, selected conversion, role protection, reference rebasing, same-Region face replacement, negative extents, eightfold child geometry, mixed-depth/DPI transfer, native resampling shortcuts, binary clear/threshold semantics, cache extents, malformed-input atomicity, identity replay and CEL round trips. `tests/layer_plane_ui_contracts.cpp` drives production actions and modal editors, including cancellation, stale dialogs, Text/Frame/Vanishing settings and New Cel.

```sh
cmake --build build/macos-arm64 --target paintman_layer_plane_contracts paintman_layer_plane_ui_contracts -j 8
ctest --test-dir build/macos-arm64 -R '^paintman_layer_plane(_ui)?_contracts$' --output-on-failure
```
