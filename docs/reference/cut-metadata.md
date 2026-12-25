# Read and edit cut metadata

[简体中文](../zh/reference/cut-metadata.zh.md) · [Documentation](../README.md)

Use `mn6-info` to inspect a cut's paper, categories and model references. Use `cf6-info` for the list of drawings in one folder. These commands read the stored bytes without opening referenced images or refreshing directories. For creating a project, loading models or reconciling files on disk, see [cut folders](cut-folders.md).

```sh
paintman_process CUT/CUT.mn6 - mn6-info
paintman_process CUT/CUT.mn6 copy.mn6 mn6-copy
paintman_process CUT/Inbetween/A/cfinfo.cf6 - cf6-info
paintman_process - sample.cf6 cf6-write --cf6-entry A012.cel 7 3
paintman_process sample.cf6 copy.cf6 cf6-copy
```

Both copy commands decode and re-encode complete archives. The raw codecs own their results, preserve byte strings, nested suffixes and trailing bytes, and reject truncated sections and impossible counts before allocating collections. The JSON uses hexadecimal for byte fields and 16 hex digits for binary64 bits. `mn6-create` takes input `-`, a file destination, `--mn6-kind` and the nine `--mn6-label-hex` values from the cut example.

## CT06 inside MN6

[Mn6Archive](../../include/retas/mn6_archive.hpp) starts on disk with `CT06` and a big-endian `u16` version from `0x0000` to `0x01ff`. The [codec](../../src/io/project/mn6_archive.cpp) reads four big-endian sections in order. Each section begins with a `u32` payload size excluding the prefix. Each string begins with a `u16` byte count. A section can retain extra bytes after its known fields.

| Section | Payload in file order |
| --- | --- |
| RootInfo | Scalar section, AnimationPaper section |
| Categories | Three collections, each an `i32` count followed by that many Category sections |
| Models | `i32` count, `i32 selected_model`, Model sections |
| PencilGroups | `i32` count, then unframed group headers and their Stroke sections |

The scalar section holds `u16 kind`, four strings `text_04/10/1c/28`, `i32 field_34`, `i32 field_38`, string `text_48` and `i32 field_54`. The suffixes in these names identify object fields. AnimationPaper contains a section for the paper name and a BaseInfo section. The latter has this layout.

```text
Length[0], Length[1], i32 frame_mode
Length[2..13], u64 scale_bits
Length[14], Length[15], u64 dpi_bits, u64 dialog_dpi_bits, i32 flags
Length = u64 value_bits, u32 unit, u64 dpi_bits
```

The integer bits preserve binary64 signed zero, infinities and NaN payloads. `make_mn6_archive` gives every length a reference DPI of 144. The default page is 720 × 540 pixels. The frame measures 22.57 × 16.93 cm and converts to 1280 × 960 pixels at the default 144 DPI.

| Length indices | New CT06 values | From MNG |
| --- | --- | --- |
| 0–3 | 720, 540, 0, 0 (unit 0) | Same |
| 4–5 | 22.57, 16.93 (unit 1) | Tags 1 and 2 (unit 0), reference DPI from positive tag 3 |
| 6–9 | 2, 1.5, 2, 1.5 (unit 1) | Four zeros (unit 1) |
| 10–13 | 2.2, 1.65, 2.2, 1.65 (unit 1) | Same |
| 14–15 | 720, 540 (unit 0) | Same |

New CT06 uses version `0x0100`, frame mode 1, flags 1, scale 100 and dialog DPI 144. Strings 10, 1c and 28 contain `1`. Other root strings are empty. Fields 34, 38 and 54 are 24, 0 and 1. The model list is empty with selection 0. One empty 640 × 480 pencil group is present. Loading MNG sets kind 2, flags 0, main DPI from tag 3, field 38 from tag 4 and field 54 to 0.

### Categories, instructions and pencil marks

- A Category has `i32 kind`, name and assignee strings, `i32 field_1c`, `u32 time` and `i32 child_count`. Each child section holds a string, `i32 field_0c`, a second string and `u32 time`. New groups contain kinds 0–2, 3–5 and 6–8, with supplied labels, no children and time `0xffffffff`. `set_category_progress` sets the assignee, date-present flag and time. `append_category_check` requires a nonempty first string and `field_0c` in 0–2.
- A Model has `i32 field_00`, `u32 time`, strings 54/60/6c, three `u32` values 78/7c/80, `i32 field_84`, an image path and `i32 relative_path_flag`. `set_direction` inserts a new instruction first. Edits preserve its ID and time.
- The three `i32` fields in a pencil group are width, height and stroke count. Each Stroke has `i32 point_count`, `i32 width`, `u32 color`, `u16 coordinate_width` and x/y pairs. Width 2 uses unsigned 16-bit coordinates. All other discriminators use signed 32-bit coordinates and survive raw encoding.

[CutFolderRoot](../../src/io/project/cut_folder_root_load.cpp) projects known fields to a runtime object. It resets the version to `0x0100`, drops extensions, replaces category names for kinds 0–8, supplies an empty group if needed and uses a 640 × 480 pencil canvas. A length always takes its new value. Unit `0xfffffffe` leaves the destination unit in place. Only a positive reference DPI replaces the previous one. Main DPI is independent. On save, if all signed coordinates in a stroke are at most 65535, the writer takes their low 16 bits. A live `-1` can therefore reopen as 65535. Otherwise it writes width 4.

## CF06 indexes and text conversion

[CF06](../../include/retas/cel_folder.hpp) uses the same version range, byte order, section lengths and strings as CT06. The magic is `CF06`. The sole outer section holds `i32 field_70`, `i32 count`, `i32 field_74` and a section for each row. Each row contains filename, number string and `i32 position`. The default empty file is 22 bytes with values 10, 0 and 1. `cf6-write` accepts `--cf6-field70` and `--cf6-field74`. Supplying any `--cf6-entry filename number position` replaces all rows in argument order.

Native index and root loading use code page 20127 by default. Choose `--pref-code-page` for CF06 edits or refresh. CLI entry arguments are UTF-8 and are encoded once. Each encoded string fits 65535 bytes. Host filenames must round-trip and form safe single components. Model paths and category resource labels use ASCII. Root fields, assignees, checks and model notes use `metadata_encoding`.

The archive string reader stops at the first reachable NUL. On CR it can shift the following bytes before writing LF over the next byte. `CR X` becomes `CR LF` and `CR X Y` becomes `CR LF X Y`. A shift can expose bytes beyond an original NUL. The writer stops at NUL, drops one byte immediately after each CR and rejects a terminal CR. Native CF06 saving writes version `0x0100` and the known fields.

## MNG management records

Each [management record](../../src/io/project/management_file.cpp) is a little-endian `u32 tag`, little-endian `u32 length` and exactly that many bytes, without padding. Creation writes `00 00 00 00 01 00 00 00 30`. The raw codec accepts an empty stream and retains unknown tags, duplicates, embedded NULs and empty payloads. The typed cut reader needs all of tags 1–8 and numeric values for 1–4.

| Tag | Root writer value |
| --- | --- |
| 0 | ASCII `0` |
| 1, 2 | Frame lengths 4 and 5 converted to pixels at main DPI |
| 3, 4 | Main DPI truncated to `int32`, then `field_38` |
| 5, 6, 7, 8 | `text_04`, `text_10`, `text_28`, `text_1c` with runtime line endings |

[Pixel conversion](../../src/io/project/cut_folder_root.cpp) for unit 0 computes `value / reference_dpi * main_dpi`. Zero reference returns zero. Units 1, 2, 3, 5 and 6 denote centimetres, millimetres, inches, points and quarter millimetres. The writer converts to pixels with binary64 intermediates and `legacy_rt_double_to_int`. Unknown units yield zero. Out-of-range or nonfinite results fail.

```sh
paintman_process - sample.mng mng-write --mng-int 1 1280 --mng-int 2 960 \
  --mng-int 3 144 --mng-int 4 24 --mng-string 5 Project \
  --mng-string 6 3 --mng-string 7 12 --mng-string 8 7
paintman_process sample.mng - mng-integer --mng-tag 4
paintman_process sample.mng - mng-string --mng-tag 5
```

Native queries stop at the first matching tag. A skipped payload extending beyond EOF ends a search. A reached partial header, truncated matched payload or negative signed skip fails. String reads accept 255 wire bytes and return the prefix before NUL. Integer queries allow a 99-byte prefix, skip ASCII whitespace, accept an optional sign and read decimal digits up to the first other byte. `012` yields 12 and `0x10` yields 0. A missing tag returns false. A nonnumeric value returns true without changing the supplied integer. Overflow throws before assignment.

**Changing a payload length can corrupt later records.** Native setters overwrite the first length and payload at their existing offsets. Replacing `ABC` with `Q` leaves `BC` before the next record. A missing tag is appended. For a length-changing edit that must preserve the rest, decode the complete `ManagementArchive`, edit the record and encode the collection. `mng-write` applies ordered edits to private bytes and atomically replaces the file. `mng-copy` copies bytes even with an invalid tail.

## Resolve model paths

[Path conversion](../../src/io/project/cut_folder_model_path.cpp) works on Win32 spellings. Reached paths allow 259 printable ASCII bytes and at most 255 per component, using backslashes. With a zero flag the decoded path stays literal. With any other flag, colons become backslashes except for the first colon in a drive pair such as `C::`. A drive or UNC path bypasses joining. Leading parent components climb the root. Interior `.` and `..` stay literal. For `C:\CUT\sub` the following results apply.

| Stored path | Flag | Resolved path |
| --- | --- | --- |
| `C::foo` | 0 | `C::foo` |
| `C::foo` | 1 | `C:\foo` |
| `C:foo` | 1 | `C:\CUT\sub\C\foo` |
| `..:leaf` | -7 | `C:\CUT\leaf` |
| `a:..:b` | 1 | `C:\CUT\sub\a\..\b` |

Saving tests for the root anywhere in the target, ignoring ASCII case. On a miss it writes the full target and flag 0. On a hit it computes a relative spelling, replaces backslashes with colons and writes flag 1 even if it fell back to an absolute path. The first byte comparison is case sensitive. With root `C:\Root`, `C:\Rooted\a.bmp` becomes `..:Rooted:a.bmp` and `c:\root\a.bmp` becomes `c::root:a.bmp`. An empty binding writes an empty path and flag 0. The root itself gives an empty path and flag 1. Check filesystem containment separately.

`mn6-model-paths --model-root 'C:\CUT'` resolves without reading images. For example, on an archive with a model at index 0, `mn6-model-repath` accepts `--model-bound-path 0 'C:\CUT\ref.tga'` and edits only that path and flag. Repeated indices use the last value. During root loading, portable hosts map `model_root` to the metadata parent. The first case-insensitive full match in `model_locations` overrides that mapping. An empty host target disables it. Missing files clear the binding, while directories and unregistered formats retain a path.

## Read or generate a preview

```sh
paintman_process image.tga - model-thumbnail-info
paintman_process image.tga thumb.tga model-thumbnail
paintman_process image.tga with-preview.tga model-thumbnail-store
```

The [thumbnail reader](../../src/io/project/model_thumbnail.cpp) checks generic files larger than `0xA08` bytes for a final directory beginning with `RETAS`. After its eight-byte header come 256 little-endian entries of `u16 key, u32 length, u32 offset`. The first `0xff07` must point to a big-endian `ff 07` followed by the payload. Missing or invalid ranges and key prefixes return no preview. Presence of key `0xff06` alone supplies the generic layered flag.

The payload starts with an 18-byte TGA-style header. Width and height are 1–32767. The whole little-endian word at offset 16 must equal 8, 24 or 32, including a zero descriptor. RLE runs bottom up and restarts each row. Raw packets consume every declared sample and discard any excess. Repeat packets consume one sample. BGR and BGRA retain their channels. At depth 8 the image is black with coverage `255-gray` for repeated samples and 255 for raw samples. Truncation raises an error.

CEL/DGA use the first preview section after the magic and version. Its records contain a big-endian `u16` key and an offscreen section. The first key 1 supplies the stored depth, DPI and sparse tiles. A missing key gives no preview. For ordinary files without a usable preview the decoder can generate one from BMP/DIB, TGA, TIFF, SGI, PIC, PICT/PCT, LIF, PSD composite, RLA colour or SKF.

Fit uses a 128 × 96 box. The constrained dimension fills the box. For the other dimension, divide then multiply in round-to-nearest binary64, truncate and subtract equal integer margins on both sides. Thus 3 × 2 gives 128 × 86 and 1000 × 1 gives 128 × 0. A zero extent yields a present result with no raster and cannot be exported. For each axis, source size `S`, destination size `D > 0` and output index `i` define a half-open sample interval.

```text
begin = floor(i * S / D)
end = max(begin + 1, floor((i + 1) * S / D))
```

The sampler averages straight BGRA independently using 64-bit sums and integer division. Hidden RGB contributes. Depth 8 supplies black plus coverage, 24 forces alpha 255, 64 uses each channel's high byte, and 1/2/16 yield zeros. Output is 32-bit at 144 DPI. The encoder writes bottom-up type 10 TGA with row-local RLE and a 26-byte footer. The [resource writer](../../include/retas/retas_resources.hpp) checks all ranges and overlaps before replacing or appending FF07. Store accepts generic images and keeps the whole original when a valid preview exists.

Check `model_failures` before saving a loaded root. The [root writer](cut-folders.md) persists only the surviving model list.

Root loading normally writes a generated preview to the source. Read-only or zero-size results suppress that write. Ordinary generation failure keeps the model as a nonimage. An invalid path, preview read error or publication failure can omit the model. Check `model_failures()` for the original zero-based index. Surviving bindings stay aligned with the model list and `selected_model` keeps its stored value. Cancellation and allocation failures abort loading. Completed source writes remain.

The tests cover [CT06 framing](../../tests/mn6_archive_contracts.cpp), [CF06 records](../../tests/cel_folder_contracts.cpp), [management edits](../../tests/management_file_contracts.cpp), [model paths](../../tests/cut_folder_model_path_contracts.cpp) and [thumbnail pixels](../../tests/model_thumbnail_contracts.cpp).
