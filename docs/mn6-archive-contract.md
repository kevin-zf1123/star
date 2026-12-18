# MN6 CutFolder archives

```cpp
Mn6Archive decode_mn6_archive(std::span<const std::uint8_t>,
    std::stop_token stop = {});
Bytes encode_mn6_archive(const Mn6Archive&, std::stop_token stop = {});
Mn6Archive make_mn6_archive(std::uint16_t kind,
    const std::array<Bytes, 9>& category_names);
```

These functions transport the complete CT06 archive stored in a CutFolder `.mn6` file. `Mn6Archive` owns its strings, collections and unknown suffixes; decoding borrows the input only during the call. Encoding borrows a stable archive and returns an independent byte vector. The caller owns file publication and synchronization of its input objects. The public types are declared in `include/retas/mn6_archive.hpp`.

## Wire layout

All numeric fields use big endian. A section is a `u32` byte length followed by its payload; its length excludes the four-byte prefix. A string is a `u16` byte length followed by uninterpreted bytes. The file begins with `u32 0x43543036` (`CT06`) and `u16 version`. Versions `0x0000` through `0x01ff` are admitted and retained. Four sections follow in the order below, then an arbitrary file tail.

| Section | Payload |
| --- | --- |
| RootInfo | Scalar section, AnimationPaper section, root suffix |
| Categories | Three consecutive `i32 count` / Category-section collections, outer suffix |
| Models | `i32 count`, `i32 selected_model`, Model sections, outer suffix |
| PencilGroups | `i32 count`, consecutive unframed group headers and Stroke sections, outer suffix |

RootInfo's scalar section contains `u16 kind`; four strings at offsets `+04/+10/+1c/+28`; `i32 +34`, `i32 +38`; string `+48`; and `i32 +54`. Names such as `text_04` retain the recovered object's field identity. The scalar suffix follows these fields. AnimationPaper contains a section holding its name and name suffix, followed by the BaseInfo section and a paper suffix.

BaseInfo contains 16 Length records and scalar values in this exact order:

```text
Length[0], Length[1], i32 frame_mode,
Length[2..13], u64 scale_bits,
Length[14], Length[15], u64 dpi_bits, u64 dialog_dpi_bits,
i32 flags, suffix
```

A Length contains `u64 value_bits`, `u32 unit`, and `u64 dpi_bits`. The bits represent binary64 values. Keeping these fields as integers preserves signed zero, subnormals, infinities and every NaN payload without evaluating them or validating page geometry. Raw units, including `0xfffffffe`, retain their wire values.

A Category section holds `i32 kind`, name string, second string, `i32 field_1c`, `u32 time`, and `i32 child_count`. Each child has its own section containing first string, `i32 field_0c`, second string and `u32 time`. Child and Category sections each retain their own suffix. All three groups remain present even when their counts are zero.

A Model section holds `i32 field_00`, `u32 time`, three strings at `+54/+60/+6c`, three `u32` fields at `+78/+7c/+80`, `i32 field_84`, image-path string, `i32 relative_path_flag`, and suffix. Selected-model and relative-path fields retain arbitrary signed values. Time is one raw `u32`. Image paths and resource labels retain embedded NUL, CR/LF and arbitrary narrow bytes.

Each PencilGroup header is `i32 canvas_width`, `i32 canvas_height`, `i32 stroke_count`. The group itself has no section prefix or private suffix. Each Stroke section holds `i32 point_count`, `i32 width`, `u32 color`, `u16 coordinate_width`, point pairs, and suffix. Exactly `coordinate_width == 2` selects unsigned `u16 x/y`; every other value selects signed `i32 x/y`. A raw encoder requires both coordinates to be within 0–65535 for width 2. Widths other than 2 preserve their original discriminator rather than rewriting it to 4.

## Defaults and raw preservation

`make_mn6_archive` constructs a version-0100 archive with the caller's kind. Root strings `+10/+1c/+28` contain `1`; strings `+04/+48` and paper name are empty. Scalars `+34/+38/+54` are 24/0/1. Selected model is zero, the model collection is empty, and there is exactly one empty 640×480 pencil group. Category kinds are grouped as `[0,1,2]`, `[3,4,5]`, `[6,7,8]`; their names are copied from the explicit nine-element resource input. Other category scalars are zero, their times are `0xffffffff`, and their child arrays are empty.

BaseInfo has frame mode and flags 1, scale 100, and DPI/dialog DPI 144. Length triples `(value,unit,dpi)` in array order are:

```text
(720,0,144), (540,0,144), (0,0,144), (0,0,144),
(22.57,1,144), (16.93,1,144),
(2,1,144), (1.5,1,144), (2,1,144), (1.5,1,144),
(2.2,1,144), (1.65,1,144), (2.2,1,144), (1.65,1,144),
(720,0,144), (540,0,144)
```

Every Length retains reference DPI 144: paper-profile temporaries supply DPI 0, and conditional `RCLength::operator=` preserves the base member's DPI for a nonpositive source. The factory copies label bytes directly. Label encoding and locale selection belong to the caller. The supplied PaintMan resource pack stores labels under IDs `0x4ab0..0x4ab8` in `PaintMan/share.sys`; the file has no PE language identifier. The API also accepts an empty label and arbitrary raw byte labels up to the string limit.

Raw decoding and encoding retain all known fields, collection order, unknown nested suffixes and the file tail. An unchanged admitted archive re-encodes byte for byte. An empty pencil collection stays empty. This differs from native object loading, which normalizes lengths, processes strings, replaces known category labels, inserts a pencil group for a nonpositive group count, and binds model paths. Native writing fixes version 0100 and group dimensions 640×480, chooses coordinate width from signed comparisons and can truncate negative coordinates to 16 bits. Those object-level transformations belong to the CutFolder owner; the raw codec preserves the archive's representations.

## Limits and errors

Every section prefix and tail contributes to the wire size. Strings use a 16-bit length. Category, child, model, pencil group and stroke counts share a checked record total. All strokes share a point total. The reader rejects negative counts and checks the remaining bytes against the minimum record sizes before allocating.

Truncated scalars/strings, escaping section lengths, negative or impossible counts, wrong magic and unsupported versions throw `FormatError`. Oversized strings, collections or wire images throw `std::length_error`; out-of-range raw 16-bit coordinates throw `std::invalid_argument`. The encoder validates and counts the complete output before reserving one output vector, then writes sections directly into it. Any failure discards that private result. Cancellation is checked before work, between records/points and before returning; a stop request throws `std::runtime_error`. Individual strings and byte suffix copies are bounded by their admitted size.

## CLI

```sh
paintman_process source.mn6 copy.mn6 mn6-copy
paintman_process source.mn6 - mn6-info
paintman_process - cut.mn6 mn6-create --mn6-kind 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`mn6-copy` strictly decodes and re-encodes the complete archive before atomically publishing its output, including same-file copies. `mn6-info` emits every modeled field as JSON. Byte strings and suffixes have `_hex` keys; binary64 bits are exactly sixteen lowercase hex digits. Integer values remain JSON integers. Info requires output `-`; writes require a file path. Copy and info accept no options.

`mn6-create` requires input `-`, one `--mn6-kind uint16`, and exactly nine ordered `--mn6-label-hex` values. Each hex value must contain an even number of hex digits; an empty shell argument supplies an empty label. The command writes an archive file with constructor defaults. Directory creation, CF06 children and companion MNG files are owned separately. Inputs and existing outputs must be regular files; symlinks, FIFOs and other special files reject before stream access or replacement. Parse, option or encoding failure preserves the existing output.

## Evidence and ownership boundary

Saved PaintMan Win32 establishes root serialization `4C51D0` (319429–319530), AnimationPaper `41AA50` (43447–43483), BaseInfo `4340E0` (84399–84598), Category `4C7D50` (324169–324326), child `4C54B0` (319802–319851), Model `4C7220` (322945–323164), and Stroke `4FFA60` (417170–417349). Full load/write are `4CBAB0`/`4C9A00`; root and paper constructors, `4CA490` and `4C9610` establish default metadata and collection counts. Base construction `433E40` (84181–84364), paper profile `419FB0` (42498–42793) and rcwCmn Win32 conditional Length assignment (73419–73445) establish the retained reference DPI. `paintman_mn6_archive_contracts` uses independent BE framing and literals to cover complete archives, field offsets, raw floating bits, suffixes, malformed/count/size boundaries, defaults, and actual CLI file paths.

The [MNG catalog interface](mng-catalog-contract.md) owns mode-2 subfolder discovery, and the [CelFolder API](cel-folder-contract.md) owns child CF06 refresh/Close. The [new-root owner](cut-folder-root-contract.md) connects native New metadata projection, directory creation and explicit MN6/MNG saving. The [model path API](cut-folder-model-path-contract.md) resolves native ASCII references and serializes explicit bound paths through core and CLI. The [existing-root loader](cut-folder-root-load-contract.md) projects this raw archive, admits MN6/MNG roots and binds images through the [thumbnail backend](model-thumbnail-contract.md), including automatic source-thumbnail publication. [Persistent children](cut-folder-children-contract.md) retain CF06 owners; the [root reference manager](cut-folder-root-manager-contract.md) shares loaded roots. Catalog execution and runtime Shell/alias providers remain separate responsibilities. Raw archive calls perform no image or filesystem access. Validation here uses static original ASM and rebuilt headless tests; original execution, Windows, UI, mouse and physical-pen behavior are outside that evidence.
