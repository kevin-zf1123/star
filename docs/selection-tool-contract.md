# Selection tools and floating image contract

This contract covers the recovered active tool and clipboard target families, within the explicit consumer and safety limits below. It supersedes the older same-DPI32/64-only selection summaries. Original Windows static behavior and portable implementation boundaries are distinguished below; passing rebuild tests is not original-runtime acceptance.

## 1. Production tools and parameters

SLRC, SLLA, SLWD and SLTR share Document selection history, MoveImage capture, floating preview, drag and grouped arrow-key movement. SLOB uses the existing Guide session. Tools create selections independently of whether the artwork is editable; source-dependent validators and MoveImage apply their own admission.

SLRC has an independent `Tool/SelectRectTool` provider. All thirteen raw fields round-trip:

| Fields | Defaults |
| --- | --- |
| CreateType, MoveImage, ShrinkType, ExpandOn | 0 |
| ExpandDistMm, ExpandDistPx | .2, 2 |
| ShapeType, HVRateLock, StartCenter, UseRotate, AngleLock | 0 |
| RateWidth, RateHeight | 1, 1 |

ShapeType0 is rectangle,1 ellipse. CreateType0/1/2/3 selects Replace/Add/Subtract/Intersect in the provider; the original SLRC public2503 shortcut cycles all four, as does SLLA's concrete shortcut. Public2502,2514,2515,2516,2517 route to shape, angle, ratio, center and MoveImage respectively. The aspect editors require HVRateLock; the angle editor requires UseRotate; MoveImage editing requires Replace. Public command queries remain independent of these control gates. Expansion fields are retained without inventing an execution meaning.

The initial Shift/Alt combination freezes Add/Subtract/Intersect when a selection exists. Ratio constrains `abs(dy)=abs(dx)*RateHeight/RateWidth`, preserving the cursor side; HVRateLock or a later, unlatched Shift enables it. StartCenter uses the down point as center. Guide/Grid snapping feeds document coordinates before the native integer vertex adapter; live angle/ratio constraints bypass later endpoint snapping. Rectangle begin retains whether snapping was configured. SLLA checks per-view snapping on unconstrained samples.

Extent release discards native tiny drags after toward-zero integer deltas: either absolute axis below1, or both below3. UseRotate retains a private second phase. Rotation begins only after the wrapped angular difference exceeds5 degrees; AngleLock snaps by `floor((delta+22.5)/45)*45`. A click commits once; Escape cancels and preserves prior selection/Redo. Negative final angles are normalized before shape rasterization. Ellipse and rotated rectangle create actual BinaryMask coverage through the existing raw16 geometry renderer, not their enclosing rectangle. The ordinary unrotated Replace/no-validator rectangle retains state2 and its original clipped-selection history semantics.

## 2. Orientation, selection and source queries

View rotation and horizontal/vertical mirrors affect all four tools' arrow movement. Arrows use document steps1, Shift10, independent of zoom. The native unit diagonal sector multiplies by1.5 before `floor(value+.5)`; ten-pixel movement truncates. Native quarter turns avoid portable trigonometric residue. The view menu exposes mirrors and an integer selection-view angle adapter. Rotated views use a frozen inverse Qt mapping where the existing NativeViewport cannot represent the transform. Guide geometry follows that mapping; ruler tick strips are still axis based.

Wand and ShrinkType support canonical1/2/8/16/24/32/64 rasters. The original equality workers implement only1/8/32/64:2/16/24 return false, so flood selection can legitimately traverse their false class. Eight-bit tolerance retains the native WORD-sized margin against byte samples. This behavior is deliberate.

For mixed child DPI, Wand scales the seed by child/owner DPI and truncates toward zero. Work bounds and the resulting mask retain source coordinates plus integer owner translation; they are not resampled. Validators retain the same carrier/halo model. Nonfinite or out-of-range derived coordinates reject before integer conversion. Actual Fast reads still require valid storage; no missing-block color is invented.

Vector queries read a private current-owner raster helper through existing bounded renderers. Persistent LC/MC/Face/Region/material pools are never rewritten by Wand or validation. This transient source is not the vector MoveImage payload.

The separate raster Color/NotColor/ColorAdd/ColorSpace commands use whole-page, depth-specific scans with explicit missing-block rules, without Wand connectivity or ShrinkType validation. Their selection Copy1 path retains the terminal NextY allocation of a partial-width piece. See the [Raster Color Selection Contract](raster-color-selection-contract.md) and its [Chinese translation](zh/raster-color-selection-contract.zh.md).

## 3. Local raster MoveImage

Canonical seven-depth raster owners at document DPI accept finite positive child DPI, including mixed children. Capture edges truncate `(selection edge + carrier origin - owner origin)*childDPI/ownerDPI`. Mask transfer uses an integer replication factor at higher child DPI; lower child DPI performs the native no-transfer branch (rectangle payload copy, no masked source cut). Placement/writeback is raw integer owner offset, not geometric resampling.

Native clear words, allocated-zero blocks and Optimize behavior are retained. Two-bit full256 blocks use `byte&0xaa` to test emptiness, so code1-only blocks can disappear; partial edge blocks retain their raw nonzero test. Twenty-four-bit Optimize treats all-black storage as empty. Only32-bit white-key capture changes white RGB to transparent. FullPlane copying preserves full backing.

Normal low-depth writeback follows `TMP.Copy(payload,1) -> TMP.CommonCopy(old target,0,1) -> DEST.Copy(TMP,1)`, including the native one-/two-/eight-/gray16 arithmetic. Explicit cross-depth first-copy uses Get32/Set32 typed conversion; source8 to destination24 instead writes opaque `255-source8` gray. Different-depth mode1 traverses the complete logical mapped ROI, including missing source blocks and latent RGB at alpha0. Tests use literal asymmetric RGB and raw-word oracles.

Other writeback uses CommonCopy3: AlphaCopy is selected by destination mode4; white-key skipping by source mode5, and only when AlphaCopy is off. Low1/2/8 source normalization has a zero tint packet, including zero normalized alpha. Source2 Get8 visits only code3. Write-locked destination allocation precedes setter skips; an unaligned terminal cursor can allocate the next in-range block. Fully clipped visits allocate nothing.

Extent expansion unions raw child boxes, then converts union edges using owner DPI divided by the LAST child DPI. This affects owner bounds; it does not scale placement. Existing child expansion semantics remain intact.

## 4. Vector MoveImage and marked objects

Capture transfers actual persistent geometry, ownership lists and material pools. A transient bitmap helper is used for pixel queries and preview, not as the vector payload.

| Owner/children | Transfer and settlement |
| --- | --- |
| ordinary221/244 with Vert21210001/21220001 | FullPlane directed LC clone/delete; Point paired split, marked Whole or paired Trim; translated raw16 geometry, cleared MC marks and destination LC color |
| Paint212, including mixed Pure21110001/21120001 and Paint22100001/22100002 | One shared Border pipeline; LC partition against the original bitmap Scope, copy before Face/Pure deletion, missing-side completion and one final Region materializer; mapped all-copy settlement |
| Ruler40004000 /40000001 | Marked regular Ruler deep-clones its directed LC with destination common color; point flag4 clones scalar fields without an LC; cut releases owned geometry |
| Shape40002000 /40000002 | Marked Shape clones its LC with stored LC color, or forward outer MCs without an LC; welds the closing vertices and copies only the first Face and its fresh material, without copying holes; cut releases owned geometry/Region/material |

`prepare_live_floating_capture` consumes existing marks and then refreshes the remainder once, including a failed capture. The standalone two-argument convenience performs activation from an inactive global latch before this transfer. Tool MoveImage requires nonzero selection state; low-level marked vector transfer also supports state zero. Capture uses60DB40's count of ALL selected owners, including hidden/busy peers, with no owner-busy filter. Refresh instead counts visible selected unlocked owners before runtime-operability filtering. These counts have separate child-selection gates.

Ordinary Vert object capture requires a plane summary, then consumes marked LC members independently of current category bits. FullPlane copies all LCs after that gate. Paint212 has its own owner-summary and category gates. Ruler/Shape consume marked records behind plane summaries even when extension400 is currently disabled. Global `VecselectType` defaults to raw0x321; primary precedence is Point1, Intersection2, Contained4, and LC mode precedence is Trim10, Whole20, Boundary40. These producer bits and transfer admission remain distinct. The [Vector Indication Contract](vector-indication-contract.md#live-floating-capture) defines tail state, empty-capture history, source publication and frame boundaries.

The production Vector Selection Type dialog persists the raw global value independently of CEL/history. Cancel preserves it. Apply writes canonical primary/LC bits, omits extension/submode bits for Point, and updates existing and subsequently added documents. Its Ruler/Shape checkbox makes the native extension400 bit explicitly editable in the rebuild. The dialog requires an active canvas; line submode is editable only for an object relation with Line enabled, and Ruler/Shape is editable only for an object relation. Undo of artwork preserves this application preference.

`vector_indicated_selection` owns a validated actual Select208 cache and its separate origin. State4 uses the real indication cache for vector geometry, while its bitmap remains the raster carrier and mark-query scope. Moving the selection translates the cache origin separately from bitmap padding. Native floating Undo converts saved State4 to Mask3 and drops the cache while retaining the bitmap.

Ordinary Pure and top-level Select208 Paint/Pure capture remain the original RTTI skips. They are valid clipboard sources where the target execution permits them. Temp20000100 is an unreachable factory/clone residual profile in the recovered public path: it is not normalized to Paint212 or to the constructible Temp20000200. The native supplement documents this negative result.

Vector move owners and their children retain actual finite positive DPI,32/64 consumer depth, supported common metadata and the existing line/Region/material admission. Local writeback uses each child/owner pair's matrix; shared Paint requires agreement across mapped child pairs, as defined in the [coordinate contract](vector-coordinate-topology-contract.md#source-copy-matrices). Shared Shape Region geometry that cannot be privately deleted rejects atomically. SDK material transforms start from original leaves; a present extension matrix performs native single-wrap angle normalization, while an absent matrix preserves the raw angle. Degenerate gradient tails are retained. Host libm and binary64 operation-order witnesses are not original x87 runtime equivalence.

Floating writeback to an ordinary Line/Vert owner containing Pure children records the complete owner pool and child storage as one content snapshot. Native VecDraw list replay covers Vert children only; the bounded snapshot keeps Pure paste Undo/Redo reversible. Common properties stay live, and publication/replay rebuild the same-owner baseline. Other typed vector history routes keep their existing receiver-owned fields and allocator rules.

## 5. Clipboard target families and lifecycle

Ordinary typed import admits canonical seven-depth General and PaintMono raster payloads, including supported non-normal source modes, and Pure/Vert, Paint212/Select208, Ruler and Shape vector payloads. Import deep-clones raw pools with no geometry resampling. Every owner is retagged to destination document DPI; child DPI uses `oldChildDPI/FIRST sourceOwnerDPI*destinationDPI`. Paint212 Border becomes destinationDPI*16; Select208 retains the native Border exception. Origins and dimensions remain raw, and out-of-page capture frames rebase by their negative top-left.

Plain paste recalculates kind2 from the receiver: exactly one11000800 source owner, at most two children, no10000001 child, and an existing receiver11000800 owner. Other payloads become kind1 regardless of their imported kind. A bound12100001 child on11000800 is kind3. Kind3 preview uses General flattening; kind2 uses PaintMono dual helpers.

`PasteSelection::Content` selects primary-helper nonzero byte alpha for kinds1/3, or the union of nontransparent, nonwhite pixels from both kind2 helpers. It retains carrier dimensions, resets origin/indication, preserves visited empty blocks and scans the tight bounds without cropping the payload. Empty content records selection history and creates no new floater; prior floating settlement shares that history step. Ordinary helper allocation precedes pixel skips, while kind2 copies raw child coordinates independently of child DPI. Native and portable adapter boundaries are detailed in the [Paste Content Selection Contract](paste-content-selection-contract.md) and its [Chinese translation](zh/paste-content-selection-contract.zh.md).

`EDIT_SELECTPASTE` binds the actual layer/plane identity and tests every imported child:

| Actual target family | Query and execution |
| --- | --- |
|11210001/11220001/11240001|Query cluster A only; native one-bit line placement uses truncated target-child/owner DPI factor |
|21110001/21120001|Query cluster B only; deep LC copy retains stored LC color and clears marks |
|21210001/21220001|Query cluster C only; deep LC copy applies destination common color and clears marks |
|22100001|Query exact22100001 only; actual Paint all-copy integration |
|22100002|Query all families; execution consumes exact22100001 sources and ignores unsupported source families |
|Ruler/Shape/241 and other admitted fixed-zero slots|Native accepted no-op settlement clears the floater and adds no artwork edit |
|canonical raster targets|Native typed raster conversion and vector-to-raster temporary conversion at actual destination depth/DPI |

The compatibility switch does not bypass owner, consumer or resource admission. Bound settlement appends no layer and clips to target dimensions. General raster placement uses owner DPI. Native112-to-raster uses fixed8x8 population, threshold `floor(255*n/64)>=127`, and valid flag4 tint or black; source tint alpha does not alter population. Low target temporary Set8(1) and32/64 color packing retain the recovered native behavior.

Vector-to-raster allocates a fresh destination-sized temporary per actual source child. Low1/2 uses1x overwrite, including transparent later LC erasure; depth>=8 uses modal4 full-packet resolve with first row-major tie winner, including transparent zero. Paint draws all Faces before one flush; Shape flushes each object's LC and first Face separately. Byte output retains native companion arithmetic, including128 behind64 giving159. LC binary opacity tests the WORD alpha before byte conversion; solid8 Face uses green high byte, gradient/texture8 use255, and point Ruler1/2 uses black regardless of common alpha.

Geometry uses the full native affine matrix, including translation and target/source DPI ratio; inverse bbox truncation and roundtrip halo follow the SDK order. Material queries use global sample coordinates and the native reciprocal-AA-reciprocal operation order. Gradients retain their original raw axis; textures compose the native inverse matrix as C*B and truncate only at the final cursor. Normal display rendering remains on its existing consumer path.

Fresh depth>=8 temporaries allocate every logical block. Clear words are0 for8/16, opaque white for24, zero-alpha white RGB for32/64. Only primitive-resolved logical cells replace the latter clear words; tile padding is retained. Raw halo-only primitive invocation still resolves a block even if no final pixel is written. Native16/24 modal callbacks use the actual row pitch with DWORD x*4 accesses: in-backing overlap is emulated, but a resolved block whose accesses would exceed backing rejects atomically. An unresolved full tile remains valid.

Insertion/order remaps target identity; removal rejects. History preserves source/foreign provenance, bindings, carrier, payload and delta. Private capture, preview and settlement complete before atomic publication. Invalid input, stale ownership, resource failure and reentrant notifications preserve newer Document state. External typed clipboard changes refresh action availability. Expanded selection admission does not widen TRNS, which keeps its existing independent profile.

C++ consumers must rebuild for the new selection cache/settings fields, clipboard target APIs and render-context fields. CEL/DGA/PFF wire formats are unchanged. CONVERTPASTE and other workflow commands outside the five selection tools are not delivered by closing this gap.

## 6. Resource and evidence boundary

Raster staging counts bytes and pixel work. Vector operations also check graph sections, combined record counts and repeated references. Extension admission counts both source and destination, all extension/material pools, child ownership, Border/Loop/Region lists and repeated material reverse references. Consumer output admission is mandatory before publication, even without an optional preview callback. Temporary physical blocks, modal resolve, scratch/companion storage and work are charged.

Portable conversion checks output size. Floating composition counts converted pixels, scratch and actual helper blocks. Fractional resampling charges `(sourceWidth+outputWidth)*(sourceHeight+outputHeight)+2*outputArea`; equal rounded dimensions select identity and charge backed full tiles including padding. Vector helper generation, raster conversion and flattening share cumulative budgets. Clipboard RGBA export accounts separately for storage and work.

Canonical live IDA and existing Windows ASM support the initial static closure and target-family completion supplement. Active SLOB is Guide-only with generic kind0; unreferenced non-guide/kind12 residue is not an active missing tool route. This is bounded static evidence, not exclusion of every possible computed call.

Original executable pixel/input golden, x87/libm ties, physical tablet/native Cocoa events, Windows/FreeBSD builds and external clipboard interoperability were not validated in this task. Platform/runtime gaps remain separately tracked; unsafe native memory accesses and unsupported consumer certificates are explicit rejection boundaries, not silently approximated results.

## 7. Validation

Tests cover actual typed pools/materials, marked refresh, mixed Paint/Pure shared-context transfer, State4 cache/bitmap separation, full target-family queries/execution/no-ops, low-depth raw words and backing, DPI/material matrix witnesses, history, stale/reentrant publication, actual UI actions and CEL save/reopen. Tests assert program behavior rather than migration status.

The final run followed corrections to capture's separate ALL-selected-owner gate and obsolete tests that rejected now-supported clipboard profiles or already-certified exact curve separation. The floating busy/hidden-owner regression remains intact; the lens-hole replacement asserts actual32/64 pixels and CEL reopen. No full CTest, sanitizer, package matrix, original executable runtime/input golden, physical tablet/Cocoa interaction or Windows/FreeBSD validation was performed.

Reproduce after building the exact named targets:

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_contracts paintman_selection_tools_contracts paintman_selection_wand_contracts paintman_selection_trace_contracts paintman_selection_target_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_preview_contracts paintman_clipboard_contracts paintman_document_history_contracts paintman_select_rect_ui_contracts paintman_select_lasso_ui_contracts paintman_select_wand_ui_contracts paintman_select_trace_ui_contracts paintman_selection_ui_contracts paintman_clipboard_ui_contracts paintman_clipboard_paste_ui_contracts paintman_preview_ui_contracts paintman_snap_ui_contracts paintman_canvas_contracts paintman_guide_edit_ui_contracts paintman_guide_ui_contracts paintman_layer_move_gesture_contracts paintman_vector_boundary_source_copy_contracts paintman_vector_eraser_point_trim_contracts paintman_vector_tool_selection_contracts paintman_vector_combined_clear_contracts paintman_vector_ordinary_vert_trim_contracts paintman_vector_region_probe_contracts paintman_vector_ruler_render_contracts paintman_vector_shape_render_contracts paintman_vector_face_render_contracts paintman_vector_texture_contracts paintman_vector_gradation_contracts paintman_vector_line_output_contracts paintman_vector_stored_render_costs_contracts paintman_vector_tool_selection_binding_contracts -j8
QT_QPA_PLATFORM=offscreen QT_PLUGIN_PATH=/opt/homebrew/opt/qt/share/qt/plugins ctest --test-dir build/macos-arm64 -R '^paintman_(selection|selection_tools|selection_wand|selection_trace|selection_target|floating|floating_transform|preview|clipboard|document_history|select_rect_ui|select_lasso_ui|select_wand_ui|select_trace_ui|selection_ui|clipboard_ui|clipboard_paste_ui|preview_ui|snap_ui|canvas|guide_edit_ui|guide_ui|layer_move_gesture|vector_boundary_source_copy|vector_eraser_point_trim|vector_tool_selection|vector_combined_clear|vector_ordinary_vert_trim|vector_region_probe|vector_ruler_render|vector_shape_render|vector_face_render|vector_texture|vector_gradation|vector_line_output|vector_stored_render_costs|vector_tool_selection_binding)_contracts$' --output-on-failure
```
