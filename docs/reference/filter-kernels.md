# Blur and sharpen raster pixels

[简体中文](../zh/reference/filter-kernels.zh.md) · [Documentation](../README.md)

Use a fixed 3 × 3 preset for a one-pixel neighborhood, GaussianBlur for a radius in pixels or millimeters, or UnsharpMask for a threshold and strength. All three [compatibility paths](filter-application.md) can read neighbors outside the selection. To retain an editable effect, use a [STAR filter stack](../spider-effects.md).

This example isolates Gaussian edge handling. A single opaque black pixel surrounded by transparent white produces straight RGBA (141, 141, 141, 112) at radius 2.

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(1, 1, 32);
    image.set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    GaussianBlurSettings blur{.size_px = 2, .use_millimeters = false};
    auto result = apply_filter(image, FilterKind::GaussianBlur, blur);
    return result.modified() && image.pixel(0, 0) == Pixel::rgba8(141, 141, 141, 112)
        ? 0 : 1;
}
```

## Select a fixed preset

Pass a kind to `Document::apply_fixed_convolution_filter`, or use `std::monostate{}` as the settings for `apply_filter`. The last column gives the center output from a byte channel with value 100 at the center and zero at the eight neighboring pixels.

| Kind | Top row | Middle row | Bottom row | Divisor | Center |
| --- | --- | --- | --- | ---: | ---: |
| `SharpSoft` | 1, −12, 1 | −12, 144, −12 | 1, −12, 1 | 100 | 144 |
| `SharpHard` | 0, −1, 0 | −1, 6, −1 | 0, −1, 0 | 2 | 255 |
| `BlurSoft` | 0, 1, 0 | 1, 4, 1 | 0, 1, 0 | 8 | 50 |
| `BlurHard` | 1, 2, 1 | 2, 4, 2 | 1, 2, 1 | 16 | 25 |

Clamp both sample coordinates to the page edges. Sum signed products from the original samples, divide toward zero and clamp to [0, 255] or [0, 65535]. The [document worker](../../src/filters/filter_convolution_document.cpp) processes all four stored RGBA channels, including hidden RGB. Mode 4 filters alpha alone and keeps center RGB. The [standalone RGBA presets](../../src/filters/filters.cpp) always process all four channels, including when `coverage_only` is set.

The document worker allocates all RGBA tiles before applying the selection to the result. An empty final rectangle or zero mask can still produce `Applied` and history. The standalone region adapter merges selected differences into a private result.

[Depths 1, 2, 8 and 16](../../src/filters/filter_convolution_low.cpp) keep their bytes and missing tiles. RGB24 keeps existing bytes and allocates a missing tile (0, 0) as white even for empty bounds. A selected [fourth-byte access](filter-color.md) past a physical tile rejects the operation. For a 257 × 257 RGB24 raster initially containing only tile (1, 1), selecting pixel (256, 256) leaves exactly tiles (0, 0) and (1, 1).

## Calculate Gaussian weights

`GaussianBlurSettings` validates both `size_mm` (finite, 0–1,000) and `size_px` (integer, 0–20,000). In `Document::apply_gaussian_filter`, pixel radius is unchanged. Millimeter radius is `(rasterDPI * size_mm) * 0x1.42850a142850ap-5`. At 150, 300 and 600 dpi, 1.27 mm gives 7.5, 15 and 30 pixels. Standalone RGBA uses `size_mm * rasterDPI / 25.4`. A nonfinite radius or one above `INT_MAX/2 - 1` rejects the request.

The [two passes](../../src/filters/filter_tools.cpp) cap the support at 127 and retain the requested radius r in the exponent. For a zero radius the center is the only tap. For positive r the calculation is

$$
s=\min(\lceil r\rceil,127),\qquad
w_i=255\exp(-\log(255)i^2/r^2),\qquad
D=255+\sum_{i=1}^{s}\lfloor 2w_i\rfloor .
$$

Use weight 255 at the center and `unsigned(weight)` at each symmetric tap. The divisor adds `unsigned(2 * weight)` once per pair. At radius 2 the stored weights are 255, 63, 1 and the divisor is 384. The stored weights sum to 383.

Process vertical samples first, including the exterior columns needed by the horizontal pass. Use transparent white outside the page and retain the full divisor. Divide each straight channel sum by D with integer truncation after each pass. Promote a quotient at least M−1 to M, where M is the channel maximum. Skip an all-zero output tuple. Mode 4 keeps center RGB and filters alpha. The mask gates the final horizontal writes.

### Locate the document work area

The [Gaussian document driver](../../src/filters/filter_gaussian_document.cpp) uses the selection bitmap's page A, the owning layer origin O, the selection origin C and the stored selection bounds B. Use the plane and layer Common DPI for the geometry. Truncate each scaled edge toward zero.

```text
page = trunc0_edges((A - O) * (planeDPI / layerDPI))
work = page                               for state 0
work = intersect(B + C - O, page)         for states 1–4
mask coordinate = pixel - (C - O)         for states 3 and 4
```

With A = [0, 0, 100, 80), O = (10, 20) and ratio 2, page is [−20, −40, 180, 120). If C = (30, 40) and B = [5, 6, 25, 26), work is [25, 26, 45, 46). Pixel (25, 26) tests mask bit (5, 6) regardless of mask DPI. An empty intersection in states 1–4 yields `WorkerFailed`. State 0 continues even when the scaled page collapses.

### Predict which tiles appear

Round work outward to multiples of 256, extend one tile to the left and top, then clip to the raster. Call that footprint F. The document worker rounds before clipping work. Even a one-pixel request at (512, 512) on a 512 × 512 target reaches tile (1, 1). The standalone [low-depth worker](../../src/filters/filter_gaussian_low.cpp) clips work first and returns `Unchanged` for an empty intersection. Standalone RGBA writes only changed outputs and can prune empty tiles.

The table gives allocations for an initially empty 769 × 769 document, work `Rect{768, 300, 1, 1}` and a zero mask. F is [512, 0, 769, 512). A tail tile appears at (W/256, F.bottom/256) using integer division if W has a partial tile, F reaches the right edge and F ends above the page bottom.

| Depth | Allocated tiles | Example keys |
| --- | --- | --- |
| 1, 2 | Partial right or bottom edge tiles in F, plus tail | (3,0), (3,1), (3,2) |
| 8 | Partial right or bottom edge tiles in F | (3,0), (3,1) |
| 16, 24, 64 | All tiles in F | (2,0), (3,0), (2,1), (3,1) |
| 32 | All tiles in F, plus tail | (2,0), (3,0), (2,1), (3,1), (3,2) |

Below RGBA, Gaussian preserves existing bytes and padding regardless of radius and mask. New white RGB24 tiles count all their logical pixels as changed. A new zero-filled or transparent tile can change storage alone.

The separate range tool `apply_filter_tool(..., FilterToolKind::Blur, ...)` uses a visible current raster and eligible marked siblings at depths 8 and above. It accepts 1–100 px or 0.1–10 mm. It clips the numeric range directly to each raster. At depths 8, 16 and 24, a nonempty range can report `performed` with unchanged storage.

## Set the Unsharp threshold

`UnsharpMaskSettings` takes an integer pixel radius `range` of 1–100, threshold `contain` of 0–255 and percentage `strength` of 1–500. The [worker](../../src/filters/filter_unsharp.cpp) clips the square neighborhood to the page and counts N pixels including the center. For RGBA32 use the sum of each RGB channel divided by N. For RGBA64 use the center channel alone divided by N. The threshold stays in the same numeric range at both depths.

```text
d = center - trunc0(mean)
value = center - trunc0(d / 2)                 when abs(d) <= contain
value = center + trunc0(strength * d / 100)    otherwise
```

Clamp to the channel range and preserve alpha, even in modes 4 and 5. With byte values [104, 99, 104], radius 1 and strength 50, the center becomes 100 at threshold 3 and 98 at threshold 2. For a constant 3 × 3 word image with RGB (1000, 2000, 3000), radius 1, threshold 0 and strength 50, the center becomes (1444, 2889, 4333) and the corner (1375, 2750, 4125).

Below RGBA the content stays unchanged. For nonempty bounds all depths allocate tile (0, 0) before mask tests. RGBA also retains tiles containing selected centers. A tile read only as a neighbor can remain missing. The document worker keeps its initial allocation even when the selection rectangle fails. The standalone adapter returns early on empty clipped bounds.

See the tests for [fixed kernels](../../tests/filter_convolution_document_contracts.cpp), [low-depth presets](../../tests/filter_convolution_low_contracts.cpp), [Gaussian geometry](../../tests/filter_gaussian_document_contracts.cpp), [low-depth Gaussian](../../tests/filter_gaussian_low_contracts.cpp), [range tools](../../tests/filter_tool_contracts.cpp) and [Unsharp arithmetic](../../tests/filter_unsharp_contracts.cpp).
