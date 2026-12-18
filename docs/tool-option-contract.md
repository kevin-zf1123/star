# Tool parameters and selection-menu commands

## Scope and ownership

`MainWindow` owns the production actions for the 25 registered public tool-option commands. Each action queries and executes the current tool's provider. Providers own typed settings and the mapped native PFF [application preference adapter](application-preferences-contract.md); `Document` owns artwork and history. The public registry preserves the original command names, including their spelling, and the gap at public ID 2510.

`GeometryToolOptions` owns `LineToolSettings` and `ShapeToolSettings`. LINE and CURV share `Tool/LineTool`; SHAP uses `Tool/ShapeTool`. The production tool panel exposes LINE and SHAP. CURV retains its separate headless interaction entry. The dormant original `PEN ` provider supplies no production tool entry and does not configure PNCL.

## Command and parameter contract

Supported queries below return state 1 independently of the current stored Boolean. Other queries return state 2. A dialog control may be disabled while its public command remains supported.

| Provider | Supported public IDs |
| --- | --- |
| LINE/CURV | 2505 InOn, 2506 OutOn, 2508 MagnetOn, 2514 AngleLock, 2521/2522 width |
| SHAP | 2502 ShapeType, 2508 MagnetOn, 2514 AngleLock, 2515 HVRateLock, 2516 StartCenter, 2521/2522 width |
| SLRC | 2502 ShapeType, 2503 CreateType, 2514 AngleLock, 2515 HVRateLock, 2516 StartCenter, 2517 MoveImage |
| BRSH | 2502 Pattern, 2507 SamplingOn, 2509 PressureOn, 2521/2522 width |
| ABRS | 2507 SamplingOn, 2509 PressureOn, 2521/2522 width |
| BKT | 2501 CurrentSet, 2511 CloseGapOn, 2512 StopIfLeaked, 2518 UseLightLine, 2519 UseLightColor, 2520 FillSeparated |

Other existing providers retain their individual `option_state` and `execute_option` contracts. An absent provider disables the action and leaves every provider unchanged. Unsupported commands never fall through to another tool's fill settings or legacy brush radius. Imported `shortcut.rac` public IDs resolve to these same QActions.

LINE defaults are width .5 mm / 5 px, disabled InOn/OutOn with lengths 5 mm / 50 px, disabled MagnetOn with power 2, and disabled AngleLock/PatternRect. SHAP uses the defaults in `ShapeToolSettings`, including rectangle, five polygon vertices, enabled outline, disabled fill, black Color64 colors, and a 1:1 aspect ratio. Both providers retain inactive units and raw imported settings while refreshing controls; clamped display values are written only after an actual edit or command. Shape color buttons copy the current primary Color64 into the corresponding material, preserving all 64 bits. While SHAP is active, a primary-color change updates the outline color when only CreateLine is enabled, or the fill color when only CreateFill is enabled. Both enabled or both disabled preserves both material colors. Selecting SHAP alone preserves stored colors; these operations leave the primary color unchanged.

| Numeric control | Admitted UI values |
| --- | --- |
| Line/Shape width | .1..10 mm, step .1; 1..100 px, step 1 |
| Line In/Out length | 0..200 mm, one decimal; 1..2000 px |
| MagnetPower | 1..3 |
| Shape PolygonPoints | 3..32 |
| Shape RateWidth/RateHeight | .1..20, one decimal |

Width commands change only the selected global unit and return handled/no-change at a clamp. Shape's form command cycles 0/1/2; a retained type 3 returns to 0 on that command. Type 3 has no visible choice. Its width controls remain editable while the other mode/material controls are disabled. For visible shapes, PolygonPoints requires polygon mode, line material controls require CreateLine, and fill color requires CreateFill. Magnet power, aspect values and angle editing respectively require MagnetOn, HVRateLock and UseRotate.

Line PatternRect disables taper and magnet controls while retaining their values. Its public commands retain the provider query matrix. SLRC similarly gates MoveImage editing on Replace, aspect values on HVRateLock, and angle editing on UseRotate. Its public CreateType command cycles Replace/Add/Subtract/Intersect, including Intersect. The three persisted expansion fields retain their existing latent storage semantics.

Parameter changes affect preferences without adding artwork history or dirty state. Current-color publication tolerates synchronous callbacks that destroy the window, including alpha changes, palette clicks and reference sampling. Selecting a tool chooses its parameter page once; synchronous page callbacks can select a newer tool or destroy the window without a stale outer selection overwriting that result.

## Selection-menu execution

`EDIT_SELECT_VECTOR_TYPE` requires an active canvas. Its dialog enables line submode only for an object relation with Line enabled, and enables Ruler/Shape only for object relations. Apply canonicalizes the existing bit encoding, updates the application preference and all open documents; Cancel preserves the raw value. Artwork Undo retains the current application preference.

`EDIT_CLOSEFILL` is an immediate operation on the current selection, using the global CloseFill slot 8 even when another drawing tool is active. It settles pending gestures and floating content before resolving the target and current parameters. It reads OnlyTransparent, IncludeFill, WholeVector and the include colors. The menu uses this stable parameter owner independently of live-tool PenType, width, pressure and view-scale settings.

The query admits a nonzero selection state, a visible current owner and a visible current plane. The live owner represents the native enabled-owner runtime gate; saved selection markers and busy flags are separate. Opaque/unreadable targets reject safely. Families with bit 0x40000000 reject; vector families with bit 0x20000000 admit only exact Paint plane 0x22100001. Raster admission follows the existing canonical seven-depth worker.

The menu intersects stored selection bounds with the owner page, translating selection origin to owner origin once. Request storage matches the current raster dimensions, or vector owner dimensions. It preserves the physical bitmap, including bits outside logical bounds, and clips to the carrier. State 1/2 without explicit backing synthesize their bounded rectangle; state 3/4 require actual bitmap backing. State 4 retains its independent vector indication cache. Only state 2 sets the vector worker's rectangle flag; the other states use bitmap containment.

The worker runs on a private Document candidate. `changed`, `storage_changed` and `performed` independently admit one PreserveCurrent history entry. A nonempty raster Close Fill solution reports performed and the solved mask's damage even when quantized writes leave every pixel unchanged or the native packed leaf writes no pixels. Empty solutions preserve Redo and saved state. Exceptions/cancellation publish no candidate; successful publication refreshes shared views. Before creating the request mask, the menu checks for positive dimensions and a representable pixel count. The worker also validates the target.

## Boundaries

The LINE/SHAP parameter UI and persistence are separate from their Canvas rendering adapters. The current Canvas retains the legacy LINE/SHAP drawing path; typed geometry settings, taper, magnet, shape material and pointer constraints are not routed into those gestures. The headless geometry sessions retain their own documented admission. Parameter availability does not establish their use in legacy drawing. This contract adds neither CURV/PLLN tool activation nor dormant PEN activation.

The menu has no additional parameter dialog or live-tool Shift override. The application adapter stages mapped fields for native Close; unconfigured embedding callers and modern layout retain QSettings. CEL/DGA/PFF formats and public C++ structure layouts are unchanged. Original executable pixel parity, x87 state, physical tablet interaction, and Windows/FreeBSD UI execution remain separate evidence requirements.

## Static sources and behavioral checks

The identified PaintMan 6.6.0 Windows database and its exported PaintMan Win32 establish these instruction paths:

| Contract | Original function / exported ASM lines |
| --- | --- |
| Public lowering | `406800`, `40B400`; local ID = public ID + 0x3A33; broker contract |
| Line options / query | `5522A0`, `552390`; 554770..554914 |
| Shape options / query | `55DA30`, `55DB50`; 572473..572632 |
| Width active-unit clamp | `534CE0`; 506210..506272 |
| Shape control gates / numeric ranges | `723040`, `7236E0`; 1317755..1317866, 1318329..1318515 |
| Shape current-color notification / copy buttons | `722A30`, `722CF0`, `722DF0`; 1317044..1317102, 1317369..1317399, 1317481..1317513 |
| Rect execute / query | `5651D0`, `5652B0`; 584915..585044; `56520C..565214` compares next CreateType to 3 |
| Close Fill query / menu | `66D920`, `670450`; 1031131..1031167, 1035749..1035986 |
| Close Fill performed history | `5FB740 -> 5F57D0 -> 604250`; 837833..837900, 828272..828289 |

The production checks exercise imported keyboard accelerators, supported/unsupported commands, independent parameter owners and units, restart, primary-color notification and material copy, raw Color64 retention, disabled control gates, hidden shape mode, synchronous page reentry and window destruction during color publication, rectangle/intersection settings, raster/vector menu results, selection origins/backing, performed history, packed backing, Undo/Redo and CEL encoding/reopen. These are rebuild behavior checks with static original evidence.

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_palette_ui_contracts paintman_tool_option_ui_contracts paintman_select_rect_ui_contracts paintman_selection_ui_contracts paintman_fill_options_ui_contracts paintman_close_fill_geometry_contracts paintman_fill_contracts paintman_native_storage_contracts paintman_consecutive_fill_contracts -j4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(palette_ui|tool_option_ui|select_rect_ui|selection_ui|fill_options_ui|close_fill_geometry|fill|native_storage|consecutive_fill)_contracts$'
```
