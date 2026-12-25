# Color filters and lookup tables

[简体中文](../zh/reference/filter-color.zh.md) · [Documentation](../README.md)

Use the [compatibility filter API](filter-application.md) for RGB24, RGBA32 and RGBA64. Choose the caller before comparing 16-bit results. In this example, the default levels preserve all bits in a standalone raster. The document method leaves only the high byte of each color channel.

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    auto data = make_document(1, 1, 64);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    const Pixel input{0x1234, 0x5678, 0x9abc, 1};
    data.active_plane()->raster->set_pixel(0, 0, input);
    auto image = *data.active_plane()->raster;
    auto local = apply_filter(image, FilterKind::Level, LevelSettings{});
    Document doc(data);
    auto edit = doc.apply_level_filter({});
    return local.status == FilterStatus::Unchanged && image.pixel(0, 0) == input &&
           edit.applied() && doc.data.active_plane()->raster->pixel(0, 0) ==
           Pixel{0x1200, 0x5600, 0x9a00, 1} ? 0 : 1;
}
```

## Choose the table precision

For Contrast, Level and ToneCurve, the following writers handle an RGBA64 channel whose high byte is `x` and full value is `v`. RGB24 and RGBA32 always use 256 entries. AutoContrast has its own full-precision tables.

| Caller | Table size | RGBA64 result |
| --- | ---: | --- |
| [Raster or DocumentData](../../src/filters/filters.cpp) | 65,536 | `table[v]` |
| [Ordinary Document raster edit](../../src/filters/filter_table_document.cpp) | 256 | `table[x] << 8` |
| [Adjust rendering](../../src/canvas/adjust_render.hpp) | 256 | `table[x] * 257` |

For the raster edits, a nonzero stored alpha enables RGB mapping, including alpha 1 on a 16-bit channel. Mode 5 uses the same test. Mode 4 (`coverage_only`) maps alpha through the red table and keeps RGB. When the document worker succeeds, it retains tile (0, 0) even for a zero mask. For other missing tiles it skips ordinary RGB writes. Whole-page mode 4 allocates them if `red[0] > 0`. Selected mode 4 allocates them before checking mask bits.

The six color filters reject standalone depths 1, 2, 8 and 16. At these depths the ordinary document driver reports `WorkerFailed`. AutoContrast runs its statistics first. On an empty selection rectangle the document table workers restore that plane's source. HSV and ColorBalance can keep a newly allocated tile (0, 0). See [document history](filter-application.md) for earlier planes.

## Build Contrast and Level tables

Let M be 255 for byte channels or 65,535 for word channels. `trunc0` truncates toward zero. The [RT conversion](../../include/retas/numeric.hpp) rounds the absolute fractional part to thousandths. At 0.500 it keeps the integer part. Above 0.500 it moves one unit away from zero, except that 1.000 adds one to the integer part even for a negative input.

**Contrast** takes integer `contrast` and `brightness` in [−127, 127]. Apply contrast first and brightness second. Use the absolute amount for a, multiplied by 256 for a word table. Each line saturates to its output endpoints and uses `RT(x * slope + RT(outLow - inLow * slope))` inside. The last entry of the word table stays 65,535.

| Setting | Input interval | Output interval |
| --- | --- | --- |
| Positive contrast | [a, M−a] | [0, M] |
| Negative contrast | [0, M] | [a, M−a] |
| Positive brightness | [0, M−a] | [a, M] |
| Negative brightness | [a, M] | [0, M−a] |

**Level** and **ToneCurve** take four records in master, red, green, blue order. The lookup is `master[channel[input]]`. For example, set the master output to 10–110, red to 255–0 and green to 64–64. With the other Level defaults, RGB (40, 80, 120) becomes (94, 35, 57).

Each Level record accepts endpoints in [0, 255], `high - low >= 2` and finite gamma in [0.1, 9.99]. Output endpoints may be reversed. Multiply endpoints by 257 for a word table. Compute the linear value first. Both endpoints go through the same gamma pass as the interior. Round each floating operation to binary64.

```text
slope = (outputLow - outputHigh) / (low - high)
if input == 0 or input < low: linear = outputLow
else if input >= high:        linear = outputHigh
else:                         linear = slope * (input - high) + outputHigh
n = clamp(trunc0(linear), 0, M)
result = n if gamma == 1 or n == 0 else clamp(trunc0(pow(n * reciprocal, 1 / gamma) * M), 0, M)
```

For an 8-bit table with outputLow 64 and gamma 2, input 0 maps to 127. The reciprocal is `0x1.0101010101010p-8` for bytes and `0x1.0001000100010p-16` for words. With gamma 1, input range 0–14 and output range 0–58, input 7 maps to 28. Anchoring the line at high and truncating before gamma both affect rounding.

## Sample a tone curve

Supply strictly increasing x coordinates and keep both coordinates in [0, 255]. The [curve builders](../../src/filters/filters.cpp) use the following limits for each record.

| `interpolation` | Points per byte table | Points per word table | Word coordinate scale |
| --- | --- | --- | ---: |
| 0, quadratic B-spline | 2–32 | 2–32 | 256 |
| 1, Bézier | 2–10 | 2–4 | 257 |

For a two-point spline, start at the first x, advance by the control span divided by the table size, compute the slope before multiplying and truncate y after adding 0.5. This excludes the last endpoint. The default byte table maps 255 to 254. Applying both channel and master maps 255 to 253.

For longer splines, extrapolate the end controls and use 32 subdivisions per segment. The sample weights on successive controls are `(1-t)²/2`, `t-t²+0.5` and `t²/2`. Each adjacent sample pair starts a fresh grid at the lower x with the same step as above. Round the distance from the first sample times the reciprocal step to choose the index. Interpolate y on that pair. The last write wins and unwritten entries keep zero. The byte curve (0,0), (1,1), (14,14), (49,49) skips index 128.

Two-point Bézier records use an RT-rounded line. Longer curves use De Casteljau at `t=i/N` for i from 0 through N−1. N is 1,024 for bytes or 65,536 for words. Interpret rounded coordinates as signed 16-bit values, keep x between the preceding x and final endpoint, and store the low bits of y after limiting the upper end. The last sample at a repeated x wins. Extend the first y before the first x and the last y from the last x onward. For (0,0), (64,255), (128,0), byte entry 32 is 97.

## Diagnose AutoContrast

Pass `std::monostate{}`. [AutoContrast](../../src/filters/filter_auto_contrast.cpp) counts RGB even under zero alpha. Selection applies only to final writes. The histogram walk visits (x, y) with x running over the height and y over the width. For a 3 × 2 raster, only the upper-left 2 × 2 samples are in bounds. The other two reads contribute white on RGB24 and black on RGBA. Missing in-bounds tiles contribute white RGB.

The worker allocates every logical tile before the histogram walk. The second pass visits normal rows and changes only the table entries observed in each channel. Other entries remain identity. A mode 4 alpha value absent from the red samples can therefore survive unchanged. RGBA64 uses full 16-bit samples on both passes and at output.

1. Compute `base=trunc0(area * 0.0001)`. Try up to three thresholds `trunc0(base * factor)`, starting at 0.9 and subtracting 0.2 in binary64 after each failed attempt. For base 2 the thresholds are 1, 1, 0. Stop when any channel retains a cluster.
2. Scan 250 byte bins or 63,750 word bins. A count above threshold can start a cluster, with high initially 249 at either depth. The first low count sets high and opens a gap. Thirty further low counts close the cluster. The next high count clears the gap.
3. Use the ranges below. Endpoints start at M and carry across attempts. Early fallback clears the cluster flag and sets the wide flag only for a span above 100. Other paths keep both flags and expand 0–1 to 0–M.

| Clusters | Range |
| ---: | --- |
| 0 | Scan bins 0–249 for nonzero counts with initial low 249 and high 0 |
| 1 | Use its endpoints. For span ≤ 100 fall back early to the first and last nonzero bins of the original scan |
| 2 | Keep the only span reaching 10 under unsigned 32-bit comparison, or combine first low with second high. For span ≤ 100 fall back early to the first cluster |
| 3 or more | Use the last high. Take the first low if the distance from first high to second low exceeds 30, otherwise keep the previous low |

If no channel is wide, use 0–M. If any channel retains a cluster, zero the endpoints of the unclustered channels. Pick the largest signed span, preferring blue, then green, then red on ties. Use the same low and scale for all three channels.

```text
scale = 0 for span 0, otherwise signed16(RT((double(M) / span) * 100))
q = trunc0((value - low) * scale / 100)
result = clamp(q, 0, M)
```

For byte blue only, narrow q to signed 16 bits before clamping. For a 142 × 142 opaque gray image with one 10, one 11 and all other samples 255, low is 10 and span is 1. White becomes (255, 255, 0). A square of opaque byte white alone maps to black through low 249 and span −249.

## Adjust HSV or color balance

Both workers transform stored RGB even at zero alpha and preserve alpha in every opacity mode. They keep full word precision. With nonempty bounds they allocate tile (0, 0) before checking the mask and skip other missing tiles.

**[HSV](../../src/filters/filter_hsv.cpp)** takes finite hue in [−180, 180] degrees and saturation and brightness in [−100, 100] percent. With V the maximum channel and d the range, saturation is `(d/V)*M` or zero for V zero. Gray starts at hue zero. Otherwise determine the sector by testing the maximum in green, blue, red order. Add hue once, subtract 360 above 360 or add 360 below zero, then clamp to [0, 359]. Cyan plus 180 degrees lands at 359 and yields byte RGB (255, 0, 4).

For each saturation or value adjustment a, positive amounts use `x + ((M-x)*a)*0.01`. Negative amounts use `x*(a*0.01+1)`. Convert the adjusted values back through the six hue sectors in binary64 and truncate only the final RGB. Even zero settings turn byte (108, 248, 192) into (107, 248, 192).

**[ColorBalance](../../src/filters/filter_color_balance.cpp)** takes three finite amounts. For magnitude above 100, take the signed mantissa m from `frexp` and use `(m*100)/abs(m)`. Settings retain `keep_luminosity`. The worker ignores it during conversion. For each channel v and amount a, compute `trunc0(pow((1.0/M)*v, pow(0.5, a*0.01))*M)`. Multiplying by the rounded reciprocal matters. Neutral amounts take (33, 37, 41) to (32, 36, 40) at both precisions.

## Inspect RGB24 bytes

A tile has 768 bytes per row in B, G, R order. The [RGB24 table worker](../../src/filters/filter_lut24.cpp) addresses a fourth byte at offset `3*(256*y+x)+3` within the tile. It may be the next blue sample, the first blue of another row or padding. Ordinary writes require that byte to be nonzero. Mode 4 maps the byte itself through the red table, even when the neighboring pixel lies outside the selection.

For two pixels followed by padding, start with `10 20 30 0 50 60 255` in decimal and constant red, green, blue tables of 11, 22, 33. Ordinary processing produces `10 20 30 33 22 11 255`. Mode 4 selecting only pixel 0 produces `10 20 30 11 50 60 255`. Selecting only pixel 1 changes only the padding.

Standalone ordinary RGB24 table edits skip missing tiles. Whole-image coverage mapping fills missing tiles white if `red[0] > 0` and skips their per-pixel mapping. Selected coverage mapping allocates all tiles first. AutoContrast already allocated them during statistics. HSV, ColorBalance and fixed convolution preserve the fourth byte. For all these paths, an admitted fourth-byte access at tile-local (255, 255) rejects the entire request. Excluding that sample with a mask avoids the access.

Check [Contrast](../../tests/filter_contrast_document_contracts.cpp), [Level](../../tests/filter_level_document_contracts.cpp), [ToneCurve](../../tests/filter_tone_curve_document_contracts.cpp), [AutoContrast](../../tests/filter_auto_contrast_contracts.cpp), [HSV](../../tests/filter_hsv_contracts.cpp), [ColorBalance](../../tests/filter_color_balance_contracts.cpp) and [RGB24](../../tests/filter_rgb24_contracts.cpp) against the literal values in their tests.
