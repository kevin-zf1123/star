# Read and edit CEL adjustment layers

[简体中文](../zh/reference/adjustments.zh.md) · [Documentation](../README.md)

A CEL Adjust layer supplies a color lookup to the layers below it. The renderer uses the table while composing the page and leaves the stored pixels intact. For effects you attach to a STAR layer or folder, see the [filter stack](../spider-effects.md). For a command that writes into a raster, see [Apply a compatibility filter](filter-application.md).

## Invert one channel

This example adds a Level adjustment above an ordinary raster. It reverses the red endpoints and checks both the composited color and the original pixel.

```cpp
#include <retas/layer_plane.hpp>

int main() {
    using namespace retas;
    auto page = make_document(2, 1, 64);
    const Pixel input{0x6400, 0x3cff, 0x14ab, 65535};
    page.active_plane()->raster->set_pixel(0, 0, input);
    LayerCreateOptions options;
    options.family = 0x40000200;
    auto layer = make_layer(page.base, options);
    LevelSettings levels;
    levels.channels[1].output_low = 255;
    levels.channels[1].output_high = 0;
    AdjustParameters p;
    p.kind = FilterKind::Level;
    p.settings = levels;
    layer.planes.at(0).specific = encode_adjust_parameters(p);
    page.layers.push_back(std::move(layer));
    const auto image = page.composite(64);
    return image.pixel(0, 0) == Pixel::rgba8(155, 60, 20) &&
           page.layers.at(0).planes.at(0).raster->pixel(0, 0) == input ? 0 : 1;
}
```

The [general raster path](../../src/canvas/adjust_render.hpp) indexes a 256-entry table with the high byte of each RGB channel. It multiplies the result by 257 to produce a 16-bit channel. Red goes from 100 to 155. Green `0x3cff` becomes `0x3c3c` even though its table is the identity. Alpha keeps its own composition rules. See [Color filters](filter-color.md) for how the three APIs handle precision.

To inspect an existing drawing, run `build/core/paintman_process input.cel output.png render --png16`. The [CLI cases](../../tests/adjust_render_cli_contracts.cpp) exercise the same example at both PNG depths, including the RGB values behind a transparent pixel.

## Follow the scope of a layer

[`prepare`](../../src/canvas/adjust_render.cpp) visits the entire layer array from the highest index to zero. A visible Adjust layer (`0x40000200`) combines its visible planes (`0x40000010`) in **stored order**. Each plane remaps the previous result. The first signed big-endian word of the layer payload controls how long the combined mapping lasts.

| Value | Where it applies |
| --- | --- |
| Zero | All lower layers, combined with any later adjustments. |
| Nonzero | Save the incoming mapping, apply the new result to the next ordinary layer, then restore the saved mapping. |

For example, with a scoped adjustment above a hidden drawing and a visible background, the hidden drawing consumes the adjustment. The background keeps the preceding colors. The same applies when a caller later excludes that drawing from output. A second visible adjustment replaces the pending restore decision. A hidden adjustment leaves it alone.

General raster layers at page DPI receive the mapping per plane. Line, paint, shape and ruler layers receive it after their own contents are rendered, before blending into the page. These positions matter when layers overlap. [Raster export](image-output.md) has its own order for resampling and color mapping. Its bitmap line path bypasses these tables.

## Decode the plane

[`AdjustParameters`](../../include/retas/adjust_plane.hpp) holds the kind, settings and any unparsed bytes after the channel, payload and wrapper. Each plane begins with a big-endian 32-bit kind. Nonzero kinds carry a length-delimited section.

| Kind | Behavior when the renderer builds tables from file data |
| --- | --- |
| 1, Contrast | Apply contrast, then brightness. Each value outside −127 to 127 contributes zero independently. |
| 2, Level | Read up to four settings in master, red, green, blue order. Look up the channel first and the master second. |
| 4, Tone Curve | Read up to four curves. Each spline uses 2–32 points and each Bézier curve uses 2–10. |
| 0, Dust (`0x8000`), or an unknown kind | Keep the identity table. Dust still reads its three scalar parameters. Unrecognized nonzero kinds skip a bounded section. |

Some recognized helpers require a surface that an Adjust plane lacks. Rebuilding tables for an active helper of kind `8`, `0x10`, `0x20`, `0x40`, `0x80`, `0x100`, `0x200`, `0x1000`, `0x2000` or `0x4000` raises an error. Preserve the payload when copying the file. To examine other layers, hide that helper on a working copy.

## Choose an editing operation

| Goal | [Document method](../../src/document/document.cpp) and result |
| --- | --- |
| Append Contrast, Level or Tone Curve | `execute_adjust_filter` with `Direct` builds the table, appends a new plane and records its addition. Undo detaches that plane. Redo selects it. |
| Update an existing helper | `accept_adjust_settings` preserves its kind and archived suffixes. For the three table helpers it rebuilds the mapping and records the parameters for undo. |
| Edit the archived parameters directly | `set_adjust_parameters` records an edit for a configurable helper. Gaussian and Dust keep their existing live tables. |
| Refresh a table for the current selection | `bind_adjust_plane` returns whether binding succeeded. A false result keeps the existing table. |

The `AcceptedSettings` path models the result of completing a settings dialog. It keeps a new Gaussian or Dust helper with an identity table and no addition history. For the other configurable helpers it discards the temporary plane. On an existing Gaussian or Dust plane, accepting settings keeps its table without adding parameter history. Dust binding returns false. Gaussian binding returns false for a disjoint selection and rejects an overlapping or unrestricted request.

`accept_adjust_settings` reports whether the serialized bytes changed. Confirming equal values can return false and still mark the drawing modified.

An immutable runtime cache pairs the tables with the exact bytes of the helper. A snapshot can share the cache. A byte mismatch makes the renderer read the saved parameters again. CEL and DGA store the parameters alone. Reopening a visible Gaussian helper without its live cache makes `has_unrendered_content()` true. Dust can reconstruct the identity table. [The adjustment tests](../../tests/adjust_render_contracts.cpp) cover table order, history, source changes during an edit and allocation failure.
