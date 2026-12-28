# STAR interface design

[中文](zh/interface.zh.md) · [Workspace model](workspace-design.md) · [Studio guide](studio.md) · [Product tokens](../src/studio/app/studio_design.hpp)

STAR is a pen-first animation editor. A drawing artist needs predictable pen contact and immediate visual feedback. A cleanup or paint artist compares small contours against changing backgrounds. A timing or camera artist tracks an exposure across many dense rows. A lead reviews completed work across views. Keep the artwork, frame identity and edit target stable when panels move, fold or change mode.

## Ownership and build

The C++23 frontend owns workspace state, command bindings, view IDs, assigned colors and the drawing model. The C++20 spiderUI library owns the visual roles, density metrics, input routing, menu geometry, text caches, motion channels and GPU painting. A plugin provides the name, range and callback for a control. STAR chooses its position and uses the same widget path as built-in actions.

Use the spiderUI 0.9.1 window interface with matching C++ headers and binaries. The [backend configuration](../cmake/Backends.cmake) accepts an installed SDK or a local source directory. For parallel development pass a separate checkout. Keep SDL3, libpng, JPEG, WebP, nlohmann_json and host shader tools available as described in the [build guide](../README.md#use-a-prebuilt-sdk).

```sh
cmake -S . -B build/design -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DRETAS_BUILD_STUDIO=ON -DCMAKE_PREFIX_PATH="$STUDIO_SDK_PREFIX" \
  -DSTAR_SPIDERUI_SOURCE_DIR="$HOME/document/code/spiderUI-design"
cmake --build build/design --target RetasStudio retas_studio_workbench
build/design/STAR --fresh-profile --demo
```

The [dependency builder](../tools/ci/dependencies.py) accepts `STAR_SPIDERUI_SOURCE_DIR` in its environment. Direct CMake builds accept the cache variable shown above and can use a compatible installed package. The builder prepares the pinned submodule in the build tree, applying the [design and motion patch](../tools/ci/spiderui-design.patch) followed by the [window and popup patch](../tools/ci/spiderui-window.patch). An explicit 0.9.0 design checkout only needs the second patch. Source distributions carry both patches. The builder leaves the checkout untouched.

## Map the workspace to the tokens

| User action | Implementation and constraint |
| --- | --- |
| Open a drawing, a cut or a recent project | [Home](../src/studio/app/home.cpp) keeps actions and recent projects in separate scroll regions. A safe width below 600 and height of at least 480 gives a two-column action shelf above the list. Short windows keep the left column scrollable. The version badge can remain pinned. |
| Open a desktop plugin | Home and the workspace share the configured Plugin Manager shortcut. [Menu availability](../src/studio/app/menu.cpp) keeps the same headings and disables document actions, including nested groups. The [manager](../src/studio/app/plugin_table.cpp) displays saved state separately from pending changes. |
| Resize or detach a palette | [Docking](../src/studio/app/docking.cpp) folds the display copy of the dock. Respect explicit expansion and floating roots. A second panel can share drawing content with the first and keep its own dimensions, tab and scroll state. |
| Customize a command bar | [Command strips](../src/studio/app/command_bar.cpp) use the same axis-relative geometry for horizontal and vertical strips, the palette preview and the selection launcher. Keep the editor button outside the scroll region. Transfer drag capture to the viewport if the source can scroll out of sight. |
| Locate a command in Chinese, Japanese or English | [The palette](../src/studio/app/command_palette.cpp) uses the shared adaptive grid and two-line captions. A tile keeps the full translated title in its tip and accessibility name. Search and file fields own input while focused. |
| Follow a drawing in the gallery | [The browser](../src/studio/app/picture_browser.cpp) calculates columns after subtracting the album shelf and scroll rail. The same cell width drives drawing, pointer coordinates, requested thumbnail resolution and the row revealed by a matching number. |
| Change a switch or slide through tools | [Switches](../src/studio/app/switches.cpp) preview during a drag. The host accepts one selection on release. [Bubble rows](../src/studio/app/bubbles.cpp) and [satellites](../src/studio/app/liquid.cpp) pick from unscaled slots and apply lift only to the display. |
| Review a drawing or an exposure | [Completion marks](../src/studio/app/work_panel.cpp) pair a check with the success color. Assignment, cel, swatch and light-table colors carry production meaning. The interface theme leaves them intact. |

The shared `spiderui::design` roles live in `include/spiderui/design.hpp` of the selected spiderUI checkout. [STAR's product tokens](../src/studio/app/studio_design.hpp) set the space needed for specific panels. The application uses regular density on desktop and touch density on mobile. A compact tool shelf remains an explicit choice. Small glyphs, timeline cells and curved pen controls retain task-specific geometry. The 44-point touch row applies to popup lists and controls using that metric. It does not set a minimum for every point on the timeline.

| Available area in logical points | What changes |
| --- | --- |
| Width below 1100, 928, 730 | Fold the color wheel, subview and layer groups into icon strips in that order. |
| Height below 535, 430 | Fold filmstrip and timing groups respectively. |
| Status width below 940, 650, 465 | Release space used by the extended view controls, cache text and memory display. The cache has an icon from 318 points. |
| Desktop below 480 × 360 or mobile below 300 × 300 on either axis | Request a larger workspace. Retain the saved tree. |

On Windows and other desktops with a client-drawn title bar, [the menu](../src/studio/app/menu.cpp) reserves the left side of the header for individual glass capsules. Window dragging starts beyond that strip. The host centers the title in the remaining space and shortens it if necessary. macOS uses the system menu. Mobile devices and desktops without a client frame use a row inside the safe area.

In compact mode the main window hides its title, drag area and window buttons. The drawing extends under that area. [CanvasFrame](../src/studio/app/canvas.cpp) preserves the paper transform while the four contact boundaries follow the outer window edges. Commands, dropdowns and tooltips use each surface's safe area. A moving panel dismisses a popup anchored in that panel. An unrelated droplet can continue moving behind a shortcut dropdown without closing it.

## Interaction and motion

- A desktop user reorders an existing command with Command on Apple platforms or Control elsewhere. A touch hold arms an existing item at 400 ms. A 300 ms hold claims a palette drag before a scroll can take it. A short swipe scrolls an overflowing strip. Repeated commands, dividers and groups of colors retain separate slots.
- Each drag owns its lift channel. Cancellation or loss of capture retires that state. The ghost and shadow move together. The drop target remains the insertion slot under the pointer. Releasing outside the bar can remove an existing command.
- A picker follows input directly while the tip stays inside. On exit, retain the last in-bounds point and decay the lift. On reentry preserve its speed and approach the latest pointer using a bounded response. When the channel settles the picker resumes direct tracking. The return budget is 0.5 seconds. A 460 ms hold or a 275 ms double tap belongs to the orb recognizer. These intervals are independent of the standard menu long press.
- Reduced motion resolves the visible state immediately. A four-finger workspace gesture can drive a reveal. Keyboard and button switches keep the direct transition. Explicit paper folds, wall contacts, canvas transforms and ink geometry have their own spatial constraints. A visual controller never resamples a stroke, delays a command or rewrites a saved anchor.

### Contact between compact orbs

The [orb controller](../src/studio/app/liquid.cpp) derives each frame from the saved anchor, the floating panel displacement and a temporary offset for contact. Dragging or throwing a handle sweeps its centre between samples. The [contact solver](../src/studio/app/orb_contacts.cpp) projects the current cap, its directional compression and the spread against the wall onto a candidate separation axis. A chain jammed at the edge can slide tangentially. Spring recovery runs in bounded time steps with contact resolution between steps.

The current contour supplies painting and hit testing. Satellite positions are checked again after clamping to the screen. A short action on a displaced orb uses the displayed position for input and retains the saved anchor. Reduced motion resolves the displacement immediately.

## Material and contrast

[Display settings](../src/studio/app/backdrop.cpp) keep the two glass tints and opacities independent. The theme supplies defaults. STAR starts with 2.5 points of frost, 0.128 dispersion, zero caustic gain and a 16-point bevel. Nested controls add their own blur and tint opacity. A colored control retains 80 percent of the remaining opacity range above the ordinary control setting. With glass disabled, use opaque control fills.

The title and status capsules keep a single black or white caption for the active theme. [Custom sheet paper](../src/studio/app/workspace_appearance.cpp) uses the library's luminance and contrast helpers for ink, accent and secondary text. Keep the document ICC transform and film preview separate from interface colors. Use a non-dimming popover for color-critical comparison.

## Focused checks

Build the workbench and its render worker. Pass a writable directory to each scenario. The runner exercises the real scene and uses GPU readback for requested views.

```sh
cd build/design
mkdir -p ui-bars ui-orbs ui-desk
./retas_studio_workbench "$PWD/retas_render_worker" --bars "$PWD/ui-bars"
./retas_studio_workbench "$PWD/retas_render_worker" --orbs "$PWD/ui-orbs"
./retas_studio_workbench "$PWD/retas_render_worker" --desk "$PWD/ui-desk"
```

[Tablet tests](../tests/ipad/RSUITests.swift) address visible popup rows by their localized titles and page through overflowing toolbars. Exercise orientation, text editing and touch separately from desktop tests. Physical Pencil and tablet pressure require device input.
