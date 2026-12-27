# STAR documentation

[简体中文](zh/README.zh.md)

[Build and run](../README.md) · [Studio guide](studio.md) · [Command line](command-line.md) · [Extension SDK](../sdk/README.md) · [Verification](verification.md) · [Interface design](interface.md)

## Start here

- **Draw a cel.** Open the [sample](studio.md#try-the-application), choose a [tool](studio.md#edit-a-tool-or-make-a-copy) and try the [Stylos pen](stylos-vector-pen.md). For imported brushes, see [brush geometry and materials](brush-geometry.md).
- **Time a cut.** [Create a project](studio.md#create-open-and-save), [choose the timeline](studio.md#choose-which-timeline-to-change), [group tracks](studio.md#group-tracks-and-animate-a-camera) and [check playback](studio.md#xsheet-and-playback).
- **Save or deliver.** Keep editable effects in a [Spider drawing](spider-effects.md). Choose a [delivery format](exports.md) for a still, a layered file, an animation or a sheet.
- **Change the editor.** Read [workspace decisions](workspace-design.md) for what follows the active drawing. See [architecture](architecture.md) for document ownership, rendering and background writes.

The references below connect STAR actions to the C++ APIs, file formats and command-line tools that implement them. A compatibility command can have different selection and undo rules from a STAR tool. Follow the entry point you use. The English pages define the behavior. Each page links to its Chinese translation.

## Work in the editor

| Topic | Find out how to |
| --- | --- |
| [Commands and panel input](reference/workbench.md) | Follow a menu action, check focus, reproduce an edge-panel interaction. |
| [Settings and presets](reference/preferences.md) | Save settings for one session or edit a native PFF tree. |
| [Layers, groups and planes](reference/layers.md) | Create, check, move, duplicate, convert or merge artwork. |
| [Light table](reference/light-table.md) | Position sheets, transform references together and check stacking. |
| [Charts and color replacement](reference/color.md) | Match a color across drawings or reuse an SRC rule. |
| [Text and labels](reference/text.md) | Edit strings, prepare fonts and diagnose DPI or placement differences. |

## Create and deliver a cut

| Topic | Find out how to |
| --- | --- |
| [Cut folders and packages](reference/cut-folders.md) | Create a cut and locate its Xsheet, drawing banks and root references. |
| [Drawing registration](reference/cut-metadata.md) | Read MN6, CF6 and MNG records and embedded thumbnails. |
| [Exposure sheets](reference/exposure-sheets.md) | Change an SXF exposure, trace holds and compare CSV and TSF. |
| [CEL and DGA files](reference/file-io.md) | Inspect layers, compare exact and canonical saves and restore pixels. |
| [Single image](reference/image-output.md) | Choose a raster or vector path for PNG, EPS or SWF. |
| [Playback, sound and pages](reference/playback-and-output.md) | Play a sheet or sequence, bind audio and deliver page images or movies. |
| [Print](reference/printing.md) | Set margins, choose layers and draw frame marks. |
| [Batch recipes](reference/batch-processing.md) | Build a recipe and check the file list, numbering and overwrite behavior. |

## Draw, select and resize

| Topic | Find out how to |
| --- | --- |
| [Lines, curves and shapes](reference/drawing-tools.md) | Place control points, close a path and set the output. |
| [Raster strokes](reference/raster-strokes.md) | Calibrate a pen, set brush spacing or clone a patch. |
| [Fill and gradients](reference/fill-and-gradients.md) | Choose a reference, close a gap and control the color stops. |
| [Selection masks](reference/selections.md) | Combine selections, expand an edge or select by color. |
| [Clipboard and transforms](reference/floating-selection.md) | Capture content, move it and settle or cancel the edit. |
| [Line and color planes](reference/plane-commands.md) | Transfer selected pixels or toggle a companion plane. |
| [Canvas size](reference/canvas-geometry.md) | Choose between reframing, trimming, rotating and changing resolution. |
| [Resampling](reference/resampling.md) | Map samples at mixed DPI, including 8× drawing planes. |
| [Frames and paper](reference/frames-and-guides.md) | Move a CEL frame, fit the page or place a vanishing point. |

## Edit and render vectors

| Topic | Find out how to |
| --- | --- |
| [Stroke editing](reference/vector-strokes.md) | Adjust width, join, smooth or erase part of a stroke. |
| [Select and recolor](reference/vector-color.md) | Choose whole strokes or just the portion inside a mask. |
| [Fill, ChangeGray and Clear](reference/vector-paint-commands.md) | Update the color or structure of a CEL paint region. |
| [Path records](reference/vector-paths.md) | Follow vertices and curves through an edit and a save. |
| [Regions and materials](reference/vector-paint.md) | Inspect holes, faces, gradients, textures and undo. |
| [Vector rendering](reference/vector-rendering.md) | Compare preview with output and trace a missing stroke or cap. |

## Filter and composite

| Topic | Find out how to |
| --- | --- |
| [CEL adjustment layers](reference/adjustments.md) | Find the affected layers and rebuild a lookup table. |
| [Apply a filter](reference/filter-application.md) | Choose a raster, document or batch operation and handle undo. |
| [Color filters](reference/filter-color.md) | Check contrast, levels, tone curves and 16-bit precision. |
| [Blur and sharpen](reference/filter-kernels.md) | Choose the kernel and check edge sampling. |
| [Dust](reference/filter-dust.md) | Remove specks or fill small holes while respecting a selection. |

## Check limits and failures

| Topic | Find out how to |
| --- | --- |
| [Storage and work limits](reference/capacity.md) | Distinguish a coordinate overflow, an allocation failure and a full preview cache. |
