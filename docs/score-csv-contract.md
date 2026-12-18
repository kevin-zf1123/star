# Score CSV Export Contract

## Scope and ownership

Score CSV export converts one validated `ScoreData` snapshot into plain bytes. The encoder reads both exposure banks and Voice records without changing the Score, history, or source file. The production CLI writes the result as a separate `.csv` file.

```cpp
struct ScoreCsvResources {
    Bytes primary_header, derived_header, voice_header;
    Bytes open_circle, filled_circle, cross;
};

ScoreCsvResources native_score_csv_resources();
Bytes encode_score_csv(const ScoreData&);
Bytes encode_score_csv(const ScoreData&, const ScoreCsvResources&);
```

The default resources are the shipped Chinese byte strings from `PaintMan/share.sys`, not Unicode literals converted by the current machine locale:

| Field | Resource ID | Bytes |
| --- | --- | --- |
| Primary header | `427D` | `D4 AD BB AD` |
| Voice header | `427F` | `CC A8 B4 CA` |
| Derived header | `427E` | `B6 AF BB AD` |
| Open circle | `42E0` | `A1 F0` |
| Filled circle | `42E1` | `A1 F1` |
| Cross | `42E2` | `A1 C1` |

The encoder validates the complete Score model, counts the output bytes with the same formatting logic used to emit them, then reserves a single result buffer. The allocation may fail even when the count fits.

## Serialized rows

Every output line ends in CRLF. The file has no byte-order mark, archive envelope, or text encoding conversion; it contains the raw bytes shown below and resource bytes supplied to the encoder.

The first line names the columns. It starts with `Frame`, then the Primary bank, Voice, and Derived bank. For one layer, the header ends with a comma after the Derived label. For multiple layers, the encoder writes explicit empty cells to align the bank columns and does not leave an additional trailing comma. The second line writes one empty cell, all Primary layer names, one empty cell, then all Derived layer names.

Each remaining line represents one frame, numbered from 1. It emits every Primary layer cell, one Voice cell, and every Derived layer cell. The encoder writes all rows and both banks regardless of each layer's `field`, visibility, current frame, or frame-display mode. Labels are point-in-time values; the encoder does not expand exposure holds.

The marker projection follows the native field tests:

| Bank | Marker test order | Text when a marker matches | Otherwise |
| --- | --- | --- | --- |
| Primary | bit `2`, then bit `4`, then bit `8` | open circle, filled circle, cross | raw label bytes |
| Derived | bit `8` | cross | raw label bytes |

The first matching Primary bit wins, so marker `6` is an open circle, marker `4` is a filled circle, and marker `8` is a cross. A zero marker still writes the retained label. Derived markers `2` and `4` do not map to symbols.

Layer names are stored RCString wire bytes. The encoder reads each name only through its first NUL and surrounds those bytes with quotes. Cell labels are fixed eight-byte fields and Voice entries are fixed six-byte prefixes; both stop at the first NUL. Cell labels and names preserve embedded quote bytes without CSV escaping. Voice is the sole escaped field: it doubles each quote byte before adding its surrounding quotes. A consumed carriage return in a layer name is rejected because reproducing the native `ReadString` CRLF projection requires the original ACP/DBCS classifier. CR bytes in fixed cell and Voice fields remain raw, and bytes after their NUL terminator are ignored.

The default first header line for one layer is:

```text
"Frame","原画","台词","动画",\r\n
```

The symbols and labels use their source bytes, not the visual spellings in this example. A one-layer frame row with Primary marker `2`, Voice bytes `Hi"!\0x`, and Derived label `7` is represented as `"1","○","Hi""!","7"` followed by CRLF.

## CLI and publication

The command takes an SXF input and a distinct CSV output, with no operation flags:

```sh
paintman_process input.sxf output.csv score-csv
```

The output extension check is case-insensitive and must resolve to `.csv`. The command opens the source through the bounded `ScoreDocument::open` path, validates and encodes the current Score, then atomically writes the output. It rejects an output that resolves to the input file, preserving the SXF. Success writes one JSON object containing `operation`, `frames`, `layers`, and `bytes`; errors leave the source untouched and do not replace a pre-existing destination during failed encoding.

## Limits and boundaries

The Score model is admitted through `validate_score`, including its frame/layer geometry, all seven section payloads, opaque object framing, and source-size limits. The CSV encoder accepts up to 65,535 bytes per custom resource string. The output must fit an addressable byte buffer. A Voice row shorter than its six-byte native prefix, malformed bank/frame dimensions, inconsistent cell stride, invalid Score section framing, or a consumed CR in a layer name rejects before writing the output.

This command is a bounded headless export, not the native Save/Save As lifecycle. It does not update Score path binding, dirty state, or history. It does not implement the UI file dialog, MRU behavior, platform resource localization, native ACP/DBCS conversion, or the native direct writer's file metadata. Quoting deliberately follows the observed native field behavior rather than RFC 4180 escaping.

## Source and validation boundary

The native direct-writer route is summarized in the file-format handler audit, which identifies `sub_430E90 -> sub_4FB4B0 -> sub_4FAA60`. The byte and column rules follow `sub_4FAA60` in PaintMan Win32 (`407884..408500`); the six default resource values are present in PaintMan/share.sys. These are static source/resource findings. These source-derived checks do not establish an original-runtime CSV golden. The reconstruction targets PaintMan 6.6.0, the version of the available binary (6.6.0.0).

## Ordinary Score Save As

The production Score window now offers CSV in Save As, using
`ScoreDocument::save_interchange()` and `encode_score_csv_native()`. Its layer
names project stored RCString bytes into the CP936 runtime string, expanding
archive CR to CRLF while shielding valid DBCS pairs. Fixed eight-byte labels and
six-byte Voice remain raw and keep the existing marker/quote rules. The earlier
`encode_score_csv()` and CLI retain their strict consumed-name CR guard.

Native `4FB4B0` selects `4FAA60` directly and marks a successful ordinary Save
clean, while preserving the original SXF source path and history. The UI follows
that lifecycle, excludes CSV from Recent, honors the selected extensionless
format and final-target overwrite confirmation, and keeps the baseline on
failure/cancellation. The rebuild atomically replaces a complete encoded file;
it does not reproduce native truncate/partial-write failure. This is distinct
from stateless CLI export. Actual UI and file-I/O checks are recorded in the
[file workflow contract](file-workflow-contract.md).
