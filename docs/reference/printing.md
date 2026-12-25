# Print a drawing or exposure sheet

[简体中文](../zh/reference/printing.zh.md) · [Documentation](../README.md)

Open **Print** in STAR. Choose **Drawing** for the active cel or **Open Xsheet on canvas** for the current sheet bank. Select **Export PDF…** to save the pages or **Print…** to hand them to the platform. **Page setup** and **Print setup** open the same settings. Their **OK** button saves the settings without sending a job.

## Set the page size and range

Choose A4, A3, JIS B4 or US Letter, then orientation and a whole-number margin in millimetres. The dialog accepts 0–104 mm. A new settings object uses portrait A4, 10 mm margins, fit to page, camera frames enabled, 48 frames and 8 tracks per page.

- **Drawing** prints the visible layers on white, including [text](text.md). The camera frame option adds visible Origin and Camera outlines, safe areas and marks. Light table references, video and selection outlines stay off the page. **Actual size** centres the drawing at 72 points per inch using its DPI. A 100 × 75 pixel drawing at 100 DPI occupies 72 × 54 points. Choose **Fit to page** if the drawing would extend off the paper.
- **Xsheet** prints tracks from the selected bank in score order. Each frame range occupies as many pages as it needs for the tracks. With 51 frames, 4 tracks, 32 frames per page and 3 tracks per page, pages 1 and 2 cover frames 1–32 and pages 3 and 4 cover frames 33–51. Dialogue, camera cues and audio get extra columns when present. Reduce the row or track count if the grid leaves too little space for a cell.

The [dialog](../../src/studio/app/print_panel.cpp) copies the drawing or score, settings and relevant labels before launching the page job. It accepts one job at a time. The worker writes a requested PDF or returns a [`print::Book`](../../src/studio/app/print.hpp) for the UI to present. Preparation errors return through the job's future. The [Apple](../../src/studio/app/print_apple.mm) and [Windows](../../src/studio/app/print_windows.cpp) adapters use system print controls. The [Unix adapter](../../src/studio/app/print_unix.cpp) opens a PDF in the desktop viewer for printer selection.

[`print::drawing`](../../src/studio/app/print.cpp) renders up to 256 rows at a time with vector antialiasing, resolves the scene background and flattens the remaining alpha onto white. The worker still holds a complete RGB page. The sheet renderer uses 144 pixels per inch of printable area. Each PDF 1.4 page contains one compressed 8-bit RGB image, so the PDF does not contain selectable text. [Page tests](../../tests/studio/print.cpp) exercise physical sizing, pagination, cue placement and PDF object offsets.

## Render the CEL compatibility image

Use [`render_cel_text_print_image`](../../include/retas/cel_text_print.hpp) for the native CEL print rules. It produces a single opaque 32-bit raster at document size, independently of STAR paper settings and printer selection. This helper omits Frame owners from a document that may contain text.

```cpp
#include <retas/cel_text_print.hpp>
#include <array>

std::optional<retas::Raster> without_frames(const retas::DocumentData& data) {
    constexpr std::array excluded{std::uint32_t{0x40001000}};
    return retas::render_cel_text_print_image(
        data, retas::CelPrintTextFonts::Platform,
        retas::CelPrintPlaneMode::Color, excluded, {});
}
```

The [renderer](../../src/canvas/cel_text_print.cpp) borrows the source and exclusion list until return. An empty or unsupported layer graph yields `std::nullopt`. Malformed data within a supported graph, unsafe reads, exceeded limits and cancellation raise exceptions. The page must have 1–20,000 pixels on each axis and 1–9,600 DPI. The caller retains the original document, caches and history.

The exclusion list (`NotPrint`) matches complete 32-bit layer family codes, up to [`capacity::count`](../../include/retas/capacity.hpp) entries. Duplicates have no additional effect. The renderer preserves the original indices and binds Adjust tables across the full stack. Excluded vectors still incur cache preparation. Excluded visible text planes still undergo decoding but need no font. Excluded frames contribute no drawing commands.

Content layers run in reverse order, including hidden owners. Plane visibility still applies. The renderer draws visible frames in forward order afterwards, with opaque outlines and alpha-64 helpers behind the content. The paper pass turns zero-alpha pixels white, keeps the accumulated RGB of other pixels and makes all pixels opaque. See the [exclusion](../../tests/cel_notprint_contracts.cpp), [Adjust](../../tests/cel_adjust_print_contracts.cpp) and [frame](../../tests/cel_frame_print_contracts.cpp) cases.

## Select the CEL pixel rules

The default mode is `Color`. General rasters use the layer's raw XY offset. At matching DPI, owner mode 2 forces full density and supplies white for missing blocks. A zero bit in an allocated mask block still skips that sample. The [depth tests](../../tests/cel_general_print_depth_contracts.cpp) distinguish these cases.

| General source | Matching DPI | Other DPI |
| --- | --- | --- |
| 1 bit | Binary mask, optional fixed colour | At exactly 2, 4 or 8 times page DPI, count set bits in each square sample cell. Other ratios skip. |
| 8 bits | Coverage `(mask * (D + 1)) >> 8` for byte density `D` | Skip |
| 24 bits | BGR plus the following physical byte for coverage. Reading past the tile raises an error. | Skip |
| 32 or 64 bits | RGBA with Adjust tables. Owner mode 2 takes precedence over the mode 5 white key. | Skip |
| 2 or 16 bits | Skip present samples | Skip |

The renderer prepares vector caches at the owner's size, DPI and 32- or 64-bit depth. It applies placement, density and Adjust once on transfer. Every unequal DPI skips that colour transfer after preparation. A missing cache contributes nothing. Allocated fresh cache blocks include transparent white padding.

| Family | Colour preparation | Explicit `LayerPalette` mode |
| --- | --- | --- |
| Text and Indication | Generate private glyph and leader masks for visible nonempty text using `CelPrintTextFonts::Platform`. Use unscaled owner-plus-anchor placement. | Keep coloured text |
| Line and Vert-Line | Common colour with 8-bit masks at 2× sampling. The 8-bit transfer into a 64-bit cache skips, leaving transparent white. | Prepare and omit transfer |
| Temp | Line material at 1× sampling | Keep colour |
| Paint and Select | Line and face materials at 2× sampling | Prepare and omit transfer |
| Ruler and Shape | Stored commands at 2× sampling | Prepare and omit transfer |

In `LayerPalette` mode, an active Paint, Select, Ruler or Shape layer with an invalid current plane or a mode 4 vector plane raises an error before cache access. General draws only the active layer's visible current mode 4 plane at matching DPI. It converts alpha to opaque grey using `(A8 * (D + 1)) >> 8` or `(A16 * (257 * D + 1)) >> 24` with a wide product. The source cursor restarts at each source and destination tile intersection. It advances eight bytes for 64-bit pixels and four for 1-, 8-, 24- and 32-bit sources. Even at zero density every read must fit the physical tile. Depths 2 and 16 skip.

The [General palette](../../tests/cel_general_layp_print_contracts.cpp), [vector palette](../../tests/cel_vector_layp_print_contracts.cpp), [Line and Temp](../../tests/cel_line_layp_print_contracts.cpp), [mixed DPI](../../tests/cel_vector_print_dpi_default_contracts.cpp) and [text](../../tests/cel_text_print_contracts.cpp) tests cover the separate paths.
