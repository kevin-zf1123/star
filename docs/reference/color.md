# Match colors across drawings and save swatches

[简体中文](../zh/reference/color.zh.md) · [Documentation](../README.md)

In the [Color chart](../../src/studio/app/color_chart.cpp), open **Find and replace colors…**. Choose **Current drawing** or **Timeline selection**. Remove pinned or read-only references from the selection. A cel exposed several times counts as one drawing. This command edits eligible 32- and 64-bit rasters and vector paint colors. For DGA drawing lines, use [vector recoloring](vector-color.md).

1. Enter a source and a different destination as `#RRGGBB` or `#RRGGBBAA`. For opaque black to red use `#000000` and `#FF0000`. Give each enabled rule its own source.
2. Select **Find**. [STAR](../../src/studio/app/replace.cpp) reports the affected drawings, pixels and vector color records. If there are no matches, check the alpha value and the color of the plane. Display profiles can change the on-screen appearance.
3. To reuse the rules, select **Save .src…** before closing the dialog.
4. Select **Replace** to apply the edits and close the dialog. Each changed drawing receives one undo item.

## Generate a rule from two images

From the repository root, run the following [CLI](../command-line.md) examples. All output goes to a new temporary directory.

```sh
p=build/core/paintman_process
out=$(mktemp -d)
src=tests/fixtures/tile_adjacent_marks_2340x1654_144dpi.cel
"$p" "$src" "$out/diff.src" color-replace-generate --reference tests/fixtures/blank_001.cel
"$p" "$src" "$out/changed.cel" color-replace --rules "$out/diff.src"
"$p" - "$out/red.src" color-replace-rules --replace-row ffff000000000000 ffff00000000ffff 1
"$p" - "$out/prefs" color-prefs-native --use-alpha 1 --foreground64 808000000000ffff \
  --assign-palette 3 foreground --palette-out "$out/palette.scs" --save-policy native
```

The first two commands compare the marks with the blank page, then use the generated rule on the original drawing. Expect `modified=1` and `changed_pixels=38`. The generator compares flattened 8-bit pixels at equal coordinates. When one input color leads to several results, it keeps the first differing result. It can generate up to 255 rules.

The third command creates an enabled black-to-red rule. The last sets the foreground to half-transparent red and copies it to the fourth swatch. Positions are zero-based. Enable alpha **before** setting the color.

| Where the color is used | Encoding | Red with alpha 128 of 255 |
| --- | --- | --- |
| STAR dialog | `#RRGGBBAA` | `#FF000080` |
| `CurrentColorService::set32` | `AABBGGRR` | `0x800000FF` |
| `color_state_word` and CLI color arguments | `AAAABBBBGGGGRRRR` | `808000000000ffff` |

[CurrentColorService](../../include/retas/color_state.hpp) keeps black and white as the initial foreground and background. `set32` expands each byte by multiplying by 257. Disabling alpha makes both colors opaque. Re-enabling it keeps the new values. A pick copies the selected color. Assigning it to a palette updates one swatch. Assigning it to a chart keeps the name and records a chart edit, even for an equal value. Chart mode bit `4` protects the entry. Callers dispatch the returned color and alpha events after the state change.

## Choose a file format

| Content | Read and write | What to watch for |
| --- | --- | --- |
| [80 swatches](../../include/retas/palette.hpp) | `palette-convert`, SCS or CPF | Import replaces the entries and keeps the selected bank and color mode. |
| [Named chart pages](../../include/retas/color_chart.hpp) | `color-chart-convert`, RCC or CCF | `color-chart-extract` writes a chart only if it finds colors. Each chart document has its own history. |
| [Replacement rules](../../include/retas/color_replace.hpp) | `color-replace-rules`, SRC or CRF | SRC preserves 16-bit RGBA channels and the enable word. CRF stores the high byte of RGB and the low 16 bits of the enable word. |

For palette and chart conversions, use `--save-policy safe` to catch precision loss. `native` writes the target format with its usual conversions. `exact` requires the original format and unchanged serialized content.

[Native preferences](preferences.md) store the current colors under `Data/AppColor` and the swatches under `Data/ColorPalette`. Chart slots A through E use `ColorChartPalette/ColorChartPaletteA` through `ColorChartPaletteE`. The serialized visibility key is spelled `ColorChartPaletteVisivle`. To edit replacement rules in a [batch item](batch-processing.md), pass its path to `color-replace-prefs-native --pref-subkey`.

Relative chart paths resolve against the process working directory. Use `--pref-code-page` for encoded references. Each slot opens its own document. A missing file leaves a blank chart with the slot's visibility. A read failure clears an RCC reference and retains a CCF reference. [The preference writer](../../src/io/preferences/color_preferences.cpp) checks the five paths before writing the first file. An I/O error can leave earlier files saved.

## Apply to live documents

[ColorReplaceTransaction](../../src/document/color_replace_transaction.cpp) takes shared documents and copies the rules. This example replaces a pixel in a drawing referenced twice, then verifies that one Undo restores it.

```cpp
#include <retas/color_replace_transaction.hpp>

int main() {
    using namespace retas;
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    auto doc = std::make_shared<Document>(make_document(1, 1));
    doc->data.active_plane()->raster->set_pixel(0, 0, black);
    const std::array targets{doc, doc};
    const ColorReplaceRules rules{{black, red, 1}};
    ColorReplaceTransaction job(targets, rules);
    job.execute();
    if (job.results().size() != 1 || job.results()[0].changed_pixels != 1)
        return 1;
    job.publish();
    if (doc->data.active_plane()->raster->pixel(0, 0) != red || !doc->can_undo())
        return 2;
    doc->undo();
    return doc->data.active_plane()->raster->pixel(0, 0) == black ? 0 : 3;
}
```

Serialize capture and publication with edits. Finish floating, text, frame and vanishing-point sessions first. A worker may run `execute` on the private candidates. `publish` rechecks all documents, adopts the live selections and runtime state, then swaps in the changed candidates. A stale target, cancellation or error before the first swap discards the whole job. Create a new job to retry.

The [replacement worker](../../src/document/color_replace.cpp) visits eligible hidden layers too. It matches each original color once. For duplicate source colors loaded through the core API, the first enabled rule wins. For vector layers it edits the color records of Paint (`0x21200000`). On 32-bit gradation lines (`0x11110001`), it skips transparent and white samples, matches RGB and keeps the existing alpha. On 64-bit rasters it uses all four channels. White-key mode treats white and transparent as the same empty color. A rule for transparent pixels can allocate tiles across the entire page.

On disk, add `--target input.cel output.cel` for each extra drawing. The CLI prepares all outputs first, then replaces each file atomically. A later write failure leaves completed files in place. See the [workflow tests](../../tests/color_workflow_contracts.cpp) and [CLI cases](../../tests/color_workflow_cli_contracts.cpp).
