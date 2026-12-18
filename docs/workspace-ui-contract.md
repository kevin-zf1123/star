# Workspace UI Contract

## Scope and ownership

`MainWindow` owns the workspace chrome around the document area: the command toolbar, the tool palette, the tool-option panel, the status bar and the start page. `SidebarWorkspace` owns the panel columns, their groups and the tab strip that titles each group. `apply_theme` owns the application palette and style sheet, and `themed_icon` owns every icon.

The chrome adds routes to existing commands. Each toolbar button, start-page button and palette button triggers the same `QAction` that the menu bar and the original shortcut profile trigger, so command identifiers, enablement rules, shortcut bindings and document behaviour stay those of the menu commands.

```text
+--------------------------------------------------------------------------+
| toolbar: file | undo | cel navigation | zoom | display checks | panels   |
+-----------+--------------------------------------------+-----------------+
| tool      |                                            | color palette   |
| palette   |   document tabs / start page               | color charts    |
+-----------+                                            +-----------------+
| tool      |                                            | layer / plane   |
| options   |                                            |                 |
+-----------+--------------------------------------------+-----------------+
| status bar: messages                    document size, dpi, zoom | tool  |
+--------------------------------------------------------------------------+
```

## Interfaces

```cpp
// theme.hpp
void apply_theme(QApplication &app);

// icons.hpp
QIcon themed_icon(const QString &name);
QIcon tool_icon(const QString &mnemonic);   // "BKT ", "SLRC", ...
QIcon panel_icon(const QString &panel);     // "WINDOW_LAYER", ...

// workspace_chrome.hpp
struct ToolPresentation { const char *tag; const char *name; const char *hint; int group; };
std::span<const ToolPresentation> tool_presentations();
const ToolPresentation *tool_presentation(const QString &tag);
class FlowLayout;   // wrapping layout of the tool palette
class StartPage;    // shown while no document view exists

// sidebar_workspace.hpp
void SidebarWorkspace::register_panel(QString id, QDockWidget *panel, bool open, QString default_column,
                                      Qt::DockWidgetArea side, int default_height = 240);
```

`main()` calls `apply_theme` once, after constructing `QApplication` and before creating `MainWindow`. The theme selects the Fusion widget style and a gray palette without hue, so the surround of a cel carries no color cast. A `MainWindow` created without the theme keeps the platform style; the contract tests run in that configuration.

`themed_icon` returns an icon whose engine paints a path program on a 24 by 24 grid at the requested size and device pixel ratio. The engine reads `QPalette::ButtonText` for the normal state, `QPalette::HighlightedText` for a checked button and the disabled `ButtonText` otherwise. An unregistered name returns a null icon.

## Tool palette

The palette lists the 34 tool entries as icon buttons, 32 by 32 pixels each. `tool_presentations()` fixes their order and assigns each tool to one of six groups: selection, view and move, drawing, fill, line correction, and geometry with text. A one-pixel separator starts each group on a new row.

Each button is a `QToolButton` whose default action is checkable and carries the four-character mnemonic in `QAction::data()`. Triggering the action calls `MainWindow::select_tool`. The tooltip shows the tool name, the key bound to that tool in the active `ShortcutProfile`, and a one-line description; `MainWindow::apply_shortcuts` rebuilds the tooltips after a profile import.

`FlowLayout` places buttons left to right and wraps at the column edge. The palette height is `heightForWidth(column width)`: a 220-pixel column shows six buttons per row, and a column narrowed to 84 pixels shows two per row, which is the proportion of the original floating tool palette.

Tools that share a key in the original profile (`Y`, `I`, `J`, `L`, `N`) stay separate buttons. Pressing the shared key on the canvas cycles through them in `factory_tools` order.

## Tool options

The tool-option panel is one `QTabWidget` named `tool-options-tabs` with a hidden tab bar. `select_tool` chooses the page of the active tool and sets the panel title to `工具选项 · <tool name>`. The polyline, gradation and stamp pages live in a nested `ExtendedToolOptions` widget whose tab bar is hidden as well; `ExtendedToolOptions::set_active_tool` selects among them.

Page order inside `tool-options-tabs` is part of the contract, because `select_tool` addresses the fixed pages by index.

## Point-list, batch and modal tools

| Tool | Production interaction | Options and persistence | History and cancellation |
| --- | --- | --- | --- |
| `ABEF` | Each left press captures one point and its source Color64. Move and release add no samples. Enter finalizes at least two samples through `AirbrushEffectToolSession`. `V` selects the tool. | The appended page edits `Tool/AirBrushEffectTool/EffectSizeMm` (0.1–20.0) and `EffectSizePx` (1–200) through native PFF. Finalization reads the current provider and `PrefInfo/UseMmForTool`; loading a value does not rewrite it. | A changed raster publishes one history entry. Escape removes one point/color pair, cancelling the sole remaining point. Tool changes discard pending samples. Stale targets reject before publication. |
| `TRNS` | The appended page opens the existing Scale or Rotate command editor. Selecting the tool alone preserves the document. The editor admits handle drags, pivot movement and numeric changes. | Transform geometry is modal state. `TransformDlg` stores the editor position; there is no private Transform tool PFF record. | A press without a move releases no transform record. Release consumes the last processed move. Accept materializes the session's compound history; Escape or Cancel restores its capture. |
| `BFIL` | Selecting the tool reveals the Batch panel and the shared Bucket options. A left press records document X/Y, current Color64 and Done into the current row only when the visible Batch panel's current step is Consecutive Fill. Move/release do not record or advance rows. | Bucket banks and option commands share the BKT provider. The Batch row table selects `current_row`; step settings edit rows, four common execution flags and the 18 target-family rules. BatchSet PFF saves persisted fields; current row remains runtime state. | Recording changes preferences only. Escape does not undo a recorded row. Cancelling step settings discards their draft. Batch “Apply to cel” executes the existing core and records one history item for an eligible target, including an unchanged result. |
| `FRMV` | Selecting a valid Origin/Camera plane and triggering the tool opens a Canvas-accessible editor. Frame interior drags translate. Camera corner handles scale; exterior drags rotate, with Shift truncating the angle delta to multiples of 45 degrees. Numeric position, Camera scale/angle and five alignment presets call the Document core. | Origin position belongs to BaseInfo; Camera parameters belong to its CEL plane. There are no private FRMV PFF settings or default key. | Begin marks the frame dirty. Release ends only the drag. Accept adds one Frame history entry, including a no-op. Cancel applies the core's projected backup, adds no history and retains dirty state. |
| `VPMV` | Selecting a VanishingPoint plane and triggering the tool opens its editor. Empty-space press adds below ten points, an existing-point drag moves it, and Alt-hit deletes it. The core receives projected integer centers for its half-open 8-by-8 hit test. | Angle step, COLORREF, opacity and point records belong to CEL. `TanishingPointDlg` stores editor position; there is no private VPMV PFF record or default key. | Begin materializes parameters and marks the owner dirty. Release leaves the editor active. Accept records one complete-parameter history entry; Cancel restores effective parameters without adding history and retains dirty state. |

The four appended option pages use `setCurrentWidget`; BFIL uses the existing Bucket page. Frame and Vanishing Point palette actions and editor buttons are disabled for incompatible current planes. Modal controllers retain their document, block competing application input, and release ownership through the core on close or failure. FRMV and VPMV are temporary tool scopes: leaving their editor restores the previous tool, checked palette action and options page.

ABEF admits the core's normal, marked, visible, same-DPI 32/64-bit raster profile. FRMV and VPMV admit only their typed ordinary owners and planes. ABEF, BFIL and the geometry editors require a representable native viewport with integral scroll; fractional or out-of-range view projections reject. TRNS retains the floating-transform core's local General, normal, same-DPI 32/64-bit payload admission. BFIL execution retains its core family/target rules and does not use the current selection as a fill mask.

## Toolbar

The toolbar `main-toolbar` is fixed below the menu bar. `VIEW_TOOLBAR` shows or hides it and stores the choice in `Data/CelView/CelView`.

| Section | Entries |
| --- | --- |
| File | `FILE_NEW_CEL`, `FILE_OPEN_CEL`, `OPEN_SEQUENCE`, `FILE_SAVE`, `FILE_SAVE_ALL` |
| History | `EDIT_UNDO`, `EDIT_REDO` |
| Cel navigation | `CEL_FIRSTCEL`, `CEL_PREVCEL`, position button, `CEL_NEXTCEL`, `CEL_LASTCEL` |
| Zoom | `VIEW_ZOOMOUT`, zoom button, `VIEW_ZOOMIN`, `VIEW_WHOLE`, `VIEW_DEFAULT` |
| Display checks | `VIEW_TRANSPARENT`, `VIEW_COLORCHECK`, `VIEW_GRID`, `VIEW_GUIDE`, `VIEW_MEASURE` |
| Panels | `WINDOW_SUBPALETTE`, `WINDOW_LIGHTTABLE`, `WINDOW_BROWSER`, and `WORKSPACE_HIDE_PANELS` at the right edge |

The position button `toolbar-cel` shows `current / count` for the open cel folder and reveals the browser panel when clicked. The zoom button `toolbar-zoom` shows the zoom of the active canvas and opens a menu with `VIEW_WHOLE`, `VIEW_DEFAULT` and the presets 12.5, 25, 50, 100, 200, 400, 800 and 1600 percent; a preset calls `Canvas::set_zoom`.

`MainWindow::update_context` refreshes both buttons, the status bar and the start page through `refresh_chrome` each time it runs.

## Status bar and start page

The status bar keeps transient messages on the left. Two permanent labels sit on the right: `status-document` with the pixel size, resolution and zoom of the active canvas, and `status-tool` with the name of the active tool.

`StartPage` covers the document area while `MainWindow` holds no document view, including detached ones. It offers `OPEN_SEQUENCE`, `FILE_OPEN_CEL`, `FILE_NEW_CEL` and `FILE_OPEN_CHART` as buttons and lists up to eight entries of `RecentFiles`; a recent entry calls `MainWindow::open_file`. The page hides when the first view is added and returns when the last one closes.

## Panel chrome

Each sidebar group spends one 24-pixel row on chrome: a fold button, the tab strip `sidebar-panel-tabs`, and the menu button `sidebar-group-menu`. The tab strip is the title of the panel and the drag source for regrouping. The menu button opens the command menu of the group's active panel.

`register_panel` still installs the `sidebar-panel-header` widget as the dock title bar. The header reports a zero size hint and a zero height, so `QDockWidget` reserves no title row for it; it remains a programmatic drag source.

A column in icon mode shows one `sidebar-icon-<panel>` button per panel with the icon from `panel_icon`.

`setup_sidebar` registers the tool palette with a default group height of 272 pixels, which accommodates the grouped tools at the default column width. Other panels start at 240 pixels. Stored workspace layouts override both values.

## Menu bar

The menu bar lists File, Edit, Select, Layer, Image, Film, Score, Color Chart, Light Table, Filter, View, Tool Options, Window and Help. Layer, Image and Film together hold the commands of the original Cel menu, so the order follows the original menu bar. Separators group related commands inside each menu, and the recent-files submenu precedes `FILE_CLOSE`.

## Limitations and non-goals

- The theme is a single dark scheme. A light scheme and user-selectable accent colors are outside this contract.
- The toolbar content is fixed. Customizable toolbars are outside this contract.
- These entries cover bounded production routes, rather than full original-tool parity. ABEF vector/low-depth targets, double-click finalization and autoscroll sample relocation are outside the admitted UI profile. BFIL light references reject at execution, and its row insertion/deletion controls are outside this UI profile. FRMV exact polygon-edge hits outside corner handles are unbound. The geometry editors provide handles but no native cursor artwork, autoscroll, tablet route or Vanishing Point ray renderer. Original Windows runtime and physical-device results remain unverified.
- A stored workspace layout overrides the default group heights. `WINDOW_DEFAULTORDER` applies the floating default palette positions; it is separate from the docked defaults described here.
- Icons are drawn by this project and do not reproduce the original bitmap artwork.
