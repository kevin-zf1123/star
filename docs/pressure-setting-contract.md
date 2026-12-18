# Global pressure setting

`PressureSetting` provides the shared application pressure curve used before Brush and Airbrush sample processing. It contains four stored control-point slots, an active count and an independent 256-byte lookup table. Native preference loading derives the table from the active points; external pressure-file import retains the table supplied by the file.

```cpp
struct PressureControlPoint { std::int32_t x, y; };
struct PressureSetting {
    std::int32_t count;
    std::array<PressureControlPoint, 4> points;
    std::array<std::uint8_t, 256> table;
};
PressureSetting rebuild_pressure_setting(PressureSetting);
double remap_pressure(const PressureSetting&, double, PressureInputSource);
```

The constructor sets count 2, points `(0,0)`, `(255,255)`, `(0,0)`, `(0,0)` and an identity table. `rebuild_pressure_setting` returns a replacement value. It accepts 2–4 active points whose coordinates are in 0–255, preserves their order and all inactive slots, and rejects unsafe inputs before changing the caller's state. Reversed endpoints and nonmonotonic interior X values retain the native branch order; the API does not sort or clamp the supplied points.

## Native preferences and external files

The preference owner is `Data\PressureSetting` below an explicit caller-supplied root. `load_native_pressure_setting` and `save_native_pressure_setting` use `NativePreferenceHost`, including its explicit encoding and ordered Close merge. The default code page is 20127. This API does not infer the original application's root directory.

| Field | Native PFF key | Payload |
|---|---|---|
| Active count | `CtrlCount` | BE i32 |
| Active slot i, starting at 1 | `CtrlPoint%d1`, `CtrlPoint%d2`, etc. | Two BE i32 values, X then Y |

The literal `%d` in each point key is intentional: the original formats `"%s%d"` with base string `"CtrlPoint%d"`. The object has four slots, not eight.

A failed native Open retains the entire current setting, including its table. Once Open succeeds, a missing or wrong-width first count record retains the current count. The loader then reads the active points in order; any missing or wrong-width point resets all four slots, count and table to constructor defaults. A later duplicate does not repair a wrong-width first record. Successful point reads retain inactive slots and rebuild the table. Counts above four reject before indexing; a count outside 2–4 that reaches rebuilding rejects. In particular, a one-point record with a missing point follows the reset branch, while one with a present point reaches the invalid-count check.

Preference saving writes count and positive active slots only. The raw PFF writer allows count ≤0 (count record only) and count 1 (one raw POINT); these are transport values, not admitted active curves. Count >4 rejects before output creation. Coordinates retain their raw i32 values on save. Old inactive point keys and unknown records remain unshadowed. Native saving performs one Close and stores no LUT. The standalone PFF codec uses bare labels; native label framing and merging follow the [native preference host contract](native-preference-host-contract.md).

The external pressure file has no magic or version:

| Offset | Content |
|---|---|
| 0–31 | All four POINTs, X/Y as LE i32 |
| 32–287 | 256 table bytes |
| 288–291 | Count as LE i32 |

`decode_pressure_setting` requires the 292-byte prefix and ignores trailing bytes. It retains all four coordinates, raw count and table, including values outside the rebuild domain. `encode_pressure_setting` writes exactly that prefix and does not regenerate the table. An imported custom table therefore remains effective until an explicit rebuild or a preference reload. The file codec returns a new value; malformed input cannot partially overwrite a live setting.

## Table generation and sampling

Generation starts with the identity table, then fills indices below the first X with the first Y. For two points, the builder computes a binary64 slope, rounds and narrows the intercept to signed 16 bits, and then rounds and narrows each `slope*x + intercept` value for X in `[first.x,last.x)`. Values above 255 saturate; other values contribute their low byte. Finally, indices from the last X through 255 receive the last Y.

Rounding uses `legacy_rt_double_to_int` followed by signed interpretation of the low 16 bits. This is the native thousandth quantization rule with exact half ties toward zero and its negative near-integer branch. For example, points `(100,0)` and `(200,255)` produce binary64 slope 2.55 and intercept input -254.999…; the native rule yields intercept -253, so table indices 100, 101 and 150 contain 2, 5 and 129. Replacing this with ordinary linear interpolation changes behavior.

For three or four points, the builder evaluates de Casteljau at `k/1024`, for k=0…1023. Each coordinate uses `(1-t)*left + t*right` with separate binary64 operations and stores. The final coordinate is rounded and narrowed as above. The X branch first prevents backward movement from the previous sample, then checks first and last X. Each sample writes its Y byte at that X; later samples overwrite earlier ones at the same X. Unwritten indices retain their initialized values, and the final tail fill supplies the last endpoint.

Tablet sampling accepts finite pressure in [0,1]:

```text
index = -trunc(binary64(-255.0 * pressure))
result = binary64(table[index] * double(bits=0x3f70101010101010))
```

It consumes the stored table directly, regardless of the point metadata. With an identity table, input 0.5 produces index 127 and output approximately 0.4980392156862745. Mouse input returns literal 1 without reading the table or inspecting raw pressure. Unsupported input-source values and unsafe tablet samples reject rather than reproducing out-of-bounds native memory access.

`PressureInputSource` selects the route, not the physical origin of the coordinates. In both checked Win32 hosts, the GetCursorPos fallback inside the Wintab collector produces raw pressure 1 and still passes through the global LUT. An adapter reproducing that route uses `remap_pressure(setting, 1.0, PressureInputSource::Tablet)`. `PressureInputSource::Mouse` models the separate outer mouse bypass. The legacy Wintab collector runs outside this adapter.

## Raster stroke consumer

`RasterStrokeSession` retains its existing methods for already-remapped pressure. The additive methods `begin_raw_pressure`, `append_raw_pressure`, `repeat_raw_pressure` and `finish_raw_pressure` take a raw sample, a `const PressureSetting&`, an explicit `PressureInputSource` and an optional stop token. Repeat also takes elapsed milliseconds. Each call reads the supplied current table before invoking the existing stroke method; no curve is implicitly frozen for the gesture.

Mapping failure returns an unhandled result with an error and preserves the previously accepted stroke state. The existing stroke implementation owns geometry, width/opacity pressure gates, stationary repeat, cancellation and pixel transfer. Release still selects literal zero when either pressure gate is enabled and one otherwise. Tests connect these methods to real Brush/Airbrush rasters, Document content history and CEL save/reopen. Other tools' native pressure binding is not inferred from this shared API.

## Global editor and Canvas routing

`EDIT_PRESSURESETTING` is available without an open document. Its dialog edits the application's shared setting: click empty curve space to add a point up to four, drag points to change them, and drag an interior point outside the expanded boundary to delete it. The first endpoint is constrained by the last endpoint and vice versa; interior points retain their order while dragging. Insert/delete sorts the active sequence by X, and every edit rebuilds the LUT. Reset restores the constructor state. Closing the editor retains live edits and saves the native preference leaf.

Import reads the 292-byte prefix and keeps its supplied LUT. The GUI validates count and active coordinates before replacing live state, while the raw external codec retains its wider transport domain. Export writes the stored points and table atomically. The Qt preview draws the effective 256-entry LUT and control handles; this is a modern presentation choice rather than the original 40-segment control-curve preview.

All canvases created by `MainWindow` share the same setting. Brush and Airbrush map each tablet Down/Move/repeat/Up using the current table before the existing raster session processes the sample. Mouse uses literal 1 independently of the table. Pencil and Eraser retain their separate pressure paths. An imported custom table remains live until a curve edit or native preference reload. The application's root/encoding and the QSettings compatibility adapter are described in the [application preference contract](application-preferences-contract.md).

## Headless command

```sh
# Create a curve and inspect quantized samples without device input.
paintman_process - curve.bin pressure-setting \
  --point 0 0 --point 32 255 --point 255 80 \
  --sample 0.5 --dump-table

# Store active points at the native preference leaf.
paintman_process curve.bin preferences pressure-setting \
  --output-kind native --pref-code-page 1252

# Load preferences, rebuild their table and sample without writing.
paintman_process preferences - pressure-setting \
  --input-kind native --pref-code-page 1252 --sample 0.5
```

`--input-kind` accepts `file` (default), `pff` or `native`; `--output-kind` accepts those kinds plus `none`. Input `-` starts from defaults. Output `-` requires `none`, which is also its default; an ordinary output path defaults to `file`. PFF output retains unshadowed records from a PFF input. Native output merges into the existing destination leaf; it is not a copy of an input preference tree.

Repeated `--point x y` replaces the active point sequence and triggers rebuilding; untouched inactive slots remain stored. `--rebuild` regenerates an imported table explicitly. Up to 1024 `--sample` values are mapped after all edits. `--input-source tablet|mouse` selects the mapping branch; CLI numeric samples must be finite. `--dump-table` includes all 256 bytes in JSON. `--pref-code-page` is accepted only with a native input or output route. Parsing, rebuilding and sampling complete before any output publication. File outputs use the atomic file helper; external file input reads only the fixed prefix, and PFF input follows the preference archive’s field widths and addressable byte range.

## Evidence and boundaries

The [verification index](verification.md) separates pressure calibration, device input and gesture replay.

The original is PaintMan 6.6.0.0 x86. Static anchors are constructor `60B7F0`, preference load/save `60B8A0`/`60B9C0`, path assembly `417410`, curve builder `60AEB0`, interpolation `60AC60`, external import/export `60B2A0`/`60B3A0`, sample remapper `60B0F0` and mouse fallback `534E10`. RCRegKey POINT handling is `1053DFC0`/`1053D780` and `1053CEE0`, with RCArchiveMem flags `0xA`. External flags 6/5 omit byte swapping. `rtDouble2Short` shares entry `1100EED0` with `rtDouble2Int`. Default startup sets PC53 through `759CA2`/`759E8C` and `_controlfp(0x10000,0x30000)`; the numerical implementation models that profile with binary64 barriers.

The active count/coordinate/sample bounds, atomic errors and explicit caller-supplied root/input source are reconstruction safety policies. Raw malformed transport does not establish safe use by the original application. The editor follows static launch/interaction anchors `422F30`, `6C8C10`, `6C8CD0`, `60C890`, `60C780` and `60C810`. Physical tablet/mouse behavior, Windows execution and arbitrary changes to the original FPU state remain unverified. Evidence consists of saved assembly/PE analysis, independent rational LUT expectations and local core/CLI/Qt offscreen checks; it is not original-runtime validation.
