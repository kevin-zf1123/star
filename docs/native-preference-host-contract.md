# Native preference host

```cpp
static std::optional<NativePreferenceHost> NativePreferenceHost::open(
    const std::filesystem::path& root, std::string_view subkey, unsigned mode);
static std::optional<NativePreferenceHost> NativePreferenceHost::open(
    const std::filesystem::path& root, std::string_view encoded_subkey, unsigned mode,
    NativePreferenceEncoding encoding);
PrefLookupResult lookup(std::span<const std::uint8_t> label, std::size_t width);
PrefLookupResult lookup(std::span<const std::uint8_t> label, std::size_t width,
    std::uint64_t& used_work);
std::optional<Bytes> string_value(std::span<const std::uint8_t> label);
std::optional<Bytes> string_value(std::span<const std::uint8_t> label,
    std::uint64_t& used_work);
void append(const PrefRecord&);
void append_string(std::span<const std::uint8_t> label,
    std::span<const std::uint8_t> value);
void close();
```

`NativePreferenceHost` implements bounded explicit code-page profiles of `RCRegKey` over a directory tree. An owner such as `Tool\LineSmoothTool` resolves to `root/Tool/LineSmoothTool/pref.pff`. Backslash and colon outside native DBCS pairs separate ordinary relative components. The three-argument overload retains ASCII20127. The explicit overload fixes the supplied code page for Open, lazy reading and Close; it does not infer the machine locale or add an encoding marker to `pref.pff`. Read mode is selected by `mode & 1`; it takes priority over `mode & 2`, so mode 3 reads. A mode with neither bit rejects.

## Reading

Opening a missing owner directory for reading returns `nullopt`. An existing directory with a missing or empty file opens successfully and its getters miss. Open retains the input stream and its then-current length. The first getter loads a nonempty file into owned bytes; later getters reuse those bytes. A missing file or zero length at Open remains missing or empty until a new host is opened.

Each getter scans from byte zero. It consumes the full declared u16 label, applies the archive string conversion below, and compares the resulting C string. An empty decoded label stops before its payload count. The first matching label controls the result. Numeric lookup reads a signed payload count and requires the requested width; a mismatch returns `WidthMismatch` without reading the payload or looking for later duplicates. A matching string getter instead uses its unsigned u16 count, including lengths above 32767. `Found` numeric payloads borrow the loaded bytes until Close or destruction.

Skipping an unmatched record uses a nonnegative signed i16 count. A positive skip reaching beyond the file ends the search as missing. Zero payloads can be skipped. Negative unmatched skips reject as a modern safety policy.

## Archive strings

Reading uses the complete declared wire string in a zero-filled mutable buffer. At each reachable CR, native `ReadString` checks the byte two positions ahead. If that byte is nonzero, it shifts the following C string one byte right, excluding its terminator. It then stores LF immediately after CR. Traversal stops at the current NUL, after these modifications. This can overwrite a last character or expose bytes after an original NUL:

| Wire bytes | Read result |
| --- | --- |
| `CR X` | `CR LF` |
| `CR X Y` | `CR LF X Y` |
| `A CR LF B` | `A CR LF LF B` |
| `CR NUL Y` | `CR LF Y` |
| `CR A B NUL Y` | `CR LF A B Y` |
| `A NUL CR Y` | `A` |

Writing consumes the raw input C prefix. Each CR removes the following byte, whether or not it is LF. A trailing CR rejects because the original would scan beyond its terminator. `append_string` encodes an empty value as a single space; `string_value` maps that exact sentinel back to empty. Numeric payload bytes stay opaque. The default ASCII profile rejects a high byte reached during its mutable-buffer walk; an untouched NUL suffix or a byte overwritten before that point has no locale interpretation. Its writer validates the entire input C prefix before CR contraction. Explicit non-ASCII profiles retain arbitrary high bytes, including incomplete characters: the archive API operates on native bytes rather than Unicode strings.

## Explicit encoding and native comparisons

`NativePreferenceEncoding{code_page}` supports20127 (ASCII),932,936,949,950,1361,1252 and65001. The five DBCS profiles use the recovered CRT tables:

| Code page | Lead bytes | Trail bytes |
| --- | --- | --- |
| 932 | 81–9F, E0–FC | 40–7E, 80–FC |
| 936 | 81–FE | 40–FE, including7F |
| 949 | 81–FE | 41–FE |
| 950 | 81–FE | 40–7E, A1–FE |
| 1361 | 81–D3, D8–DE, E0–F9 | 31–7E, 81–FE |

Archive CR processing checks only byte0D. It is neither a lead nor trail in these tables, so CR expansion/contraction remains byte-oriented even immediately after a lead byte. Numeric payloads remain opaque.

Label equality reproduces `__mbscmp`: a lead followed by a nonzero byte forms one16-bit character, without validating the trail. A terminal lead becomes character0. Consequently, under932/936, labels `41 81`, `41 82` and `41` compare equal; under1252 they differ. A nonempty stored label containing only a terminal lead can match an empty query, while an actual empty stored label still stops the scan before comparison. Case remains significant. Pending-versus-old matching during Close uses the same rule. The65001 profile uses raw byte comparison, corresponding to a successful old CRT initialization with no CPINFO lead bytes; this does not validate archive UTF8 or establish availability on every original Windows installation.

Open applies the recovered `rtIsDoubleByteCheckEx` probe before delimiter detection, protecting CP932 `83 5C` inside a component. Before creating any directories, each component must decode and reencode without substitutions or byte changes. The host constructs filesystem paths from the decoded Unicode text and rejects separators/control characters, empty components, `.` and `..`. Root is already a host `filesystem::path`; it is not decoded as ACP. Malformed, ambiguous or unrepresentable path text rejects even though raw archive labels/values can retain such bytes.

`encode_native_preference_text(utf8, encoding)` and `decode_native_preference_text(bytes, encoding)` use the host codec. The conversion must round trip without substitution or loss. It skips archive CR conversion and accepts only the listed code pages. The Windows conversion API takes an input length representable as `int`. The iconv output buffer grows as needed. Writers check the encoded length against each destination field separately.

## Appending and closing

Write Open creates owner directories. Append preserves call order and duplicates. Getters on a write-only host miss, including values already pending in that host.

Close on a reader releases its stream and loaded memory. Close on a writer with no pending bytes leaves the target untouched, including missing files and malformed old bytes. With pending data, Close starts the output with all pending bytes, then scans the destination's current old file. An empty old label or a signed payload count at or below zero stops that scan. For each positive old record, a pending label match shadows it; the pending search itself stops at its first empty label. Thus pending records after an empty label are written but do not shadow old records.

Unshadowed old labels are decoded and reencoded; their payload bytes are copied exactly. Unshadowed old duplicates remain in order. A shadowed positive payload can be skipped beyond EOF; an unshadowed truncated payload rejects. The complete merged candidate is prepared before atomic replacement. Failure preserves the old target, pending bytes and open writer for explicit retry. Successful Close releases pending storage and is idempotent. Destruction releases resources without implicit writes.

## Production paths and limits

The native overloads of `load_shape_tool_preferences`, `load_polyline_tool_preferences`, `load_line_tool_preferences`, `load_line_smooth_tool_preferences`, `load_gradation_tool_preferences`, `load_stamp_tool_preferences` and `load_consecutive_fill_preferences` read typed binary fields through native lookup. Each whole load shares one work budget across field queries. The three-argument `lookup` accepts an accumulated counter, rejects a counter above the limit, and writes back consumed work on both success and exceptions. The two-argument overload starts a fresh budget.

The matching `append_*` functions append complete field fragments in their schema order; the caller owns Close. All values in these owners are binary numeric payloads. Missing or first-match wrong-width fields retain current settings. Gradation retains its current stop count when `NodeNum` is absent or wrong-width, initializes new stops to opaque black at position zero, and rejects invalid counts. BFIL starts absent or wrong-width `ListSize` at zero, then pads to seven white rows; `BatchItemShowDialog` loads as one only for an exact value of one. Raw integer, color and IEEE payload bits otherwise remain intact.

| Native CLI command | Relative owner path |
| --- | --- |
| `shape-prefs-native` | `Tool/ShapeTool/pref.pff` |
| `polyline-prefs-native` | `Tool/PolylineTool/pref.pff` |
| `line-prefs-native` | `Tool/LineTool/pref.pff` |
| `line-smooth-prefs-native` | `Tool/LineSmoothTool/pref.pff` |
| `gradation-prefs-native` | `Tool/GradationTool/pref.pff` |
| `stamp-prefs-native` | `Tool/StampTool/pref.pff` |
| `consecutive-fill-prefs-native` | Explicit `--pref-subkey` followed by `/pref.pff` |

```sh
paintman_process input-root output-root shape-prefs-native --create-line -2
paintman_process input-root output-root line-smooth-prefs-native --smooth-level 7
paintman_process - output-root gradation-prefs-native --empty-stops
paintman_process input-batch-set output-batch-set consecutive-fill-prefs-native --pref-subkey 'BatchList1\BatchItem2' --fill-row ffffffffffffffff -3 5 -9
paintman_process output-root - pff-close-native
```

Each listed native save command, and `pff-close-native`, accepts `--pref-code-page` with the above numeric values; default20127 preserves existing callers. `--pref-subkey` is UTF8 at the CLI boundary and is encoded before Open. LineSmooth passes the same encoding through both Close stages. Each native save command also accepts the corresponding file-based `*-prefs` options. Preference flags retain signed integers, and pixel and physical width fields can be set together. Explicit options override loaded settings. The command closes its input reader before opening the output writer. Close merges with the output root's old file; unknown records from a different input root are not copied. The file-based commands retain ExactRaw matching and their own merge behavior.

BFIL edits one explicitly selected item leaf. With a BatchSet directory as the root, the native leaf subkey is `BatchListN\BatchItemN`, using one-based indices. With a global preference root, it is `BatchSet\BatchListN\BatchItemN`. The command accepts safe relative subkeys; it does not infer or validate the parent's `BatchItemKindN`, create parent metadata, or change list/item counts. `pff-close-native` accepts an optional `--pref-subkey`, defaulting to `Tool\LineSmoothTool`, and performs write Open and Close without appending values.

LineSmooth owner save uses `save_line_smooth_tool_preferences(root, settings)`: it opens, appends and closes the five base fields, then separately opens, appends and closes the three derived fields. The resulting order is `SmoothLevel, SmoothCorner, WholeLine, PenType, PenWidthMm, PenWidthPx, PressureOn, SyncViewScale`, followed by unshadowed old records. Old labels undergo both Close conversions. Each stage publishes separately; an explicit Close failure stops later stages, and a successful base stage remains on disk if the derived stage fails. This error propagation is a modern policy; the original destructor swallowed Close exceptions. The single-host `append_line_smooth_tool_preferences` remains a field-fragment primitive in base-then-derived order.

The host checks file and archive sizes, reachable record counts, and cumulative scan and copy work. A typed load shares that accounting across the full field sequence. Label and string write inputs admit at most 65535 C-prefix bytes; encoded payloads admit at most 32767 bytes. Matching string reads admit the full u16 count, and queries admit up to 131070 bytes after archive CR expansion. Root NUL, empty/traversing/absolute subkey components, forward slash, control characters and invalid or non-round-tripping subkey encodings reject before directory creation. ASCII20127 continues to reject non-ASCII subkeys.

The three-argument Open and two-argument LineSmooth save symbols retain their ASCII behavior. The expanded C++ host type requires consumers to rebuild; persistent grammars are unchanged. Mapped GUI owners use the [application preference adapter](application-preferences-contract.md); modern window layout remains in QSettings. Automatic preference-tree discovery, additional owner integration, code pages outside the explicit set and original unsafe failure effects have separate boundaries. [Color coordinators](color-workflow-contract.md) propagate explicit encoding through Palette/AppColor/Chart A–E, bridge Chart ACP references to host paths, and expose it in their PFF CLI routes and ColorReplace leaf consumer. [BatchSet coordinators](native-batch-set-preferences-contract.md) retain raw ACP models with explicit encoding overloads and strict filesystem conversion. Their runtime and native CLI propagate the policy through MNG/CF06 consumers. Standalone `cf6-write`, `cf6-refresh` and `mng-catalog` accept explicit code pages; raw CF06 copy/info, CutFolderRoot and Score SWF retain their own profiles; catalog comparisons use the platform policies in the [MNG catalog contract](mng-catalog-contract.md).

The [native BatchSet preference interface](native-batch-set-preferences-contract.md) uses the same host for root/list/item leaves under a global root. It compacts absent directories, preserves Input string carry and append-adjusted focus, and publishes item/list/root Close stages. Numeric, string and BFIL reads share one tree budget. Machine defaults, directory/catalog normalization and other item kinds have separate boundaries.

## Evidence and checks

The contract derives from saved x86 rcwCmn Win32: `RCRegKey::Open`, `SearchLabel`, `LoadPref`, `Close`, and `RCArchive::ReadString` / `WriteString`. Open and SearchLabel are at `1053CA80` / `1053CFD0`. ReadString's mutable-buffer branch is at lines 20334–20373; allocation zeroing is supported by rtwUtl Win32 lines 277–294 and 383–401. Owner saves follow PaintMan `55D8B0` (Shape), `55A780` (Polyline), `552160` (Line), `58C410` (Gradation), `56F3F0` (Stamp), and `69D240` / `6ABD60` / caller `6AE420` (BFIL). LineSmooth `583AA0` calls the independent base saver `57AD20` before opening its own key; saved ASM lines 619892–619933 and 634226–634259 establish the two Close stages.

The locale rules additionally derive from rtwUtl Win32 and its CRT tables at61383–61405, matching rcwCmn Win32. The original DLL disassembly at `1057CF49–1057CFDC` supplies the folded `__mbscmp` body. Open delimiter handling is at rcwCmn Win32; ReadString/WriteString byte walks are at20282–20370 and20482–20516.

`paintman_native_preference_host_contracts` checks non-ASCII path round trips, DBCS delimiter protection, terminal-lead label aliases, raw CR/NUL bytes, unknown-label preservation through both LineSmooth Close stages, explicit CLI encoding, and independent wire literals, duplicate/width and stopping rules, CR/NUL branches, file/cache lifecycle, untouched empty-pending Close, failed-close retry, allocation bounds and actual CLI save/reopen. `paintman_native_preference_owner_contracts` exercises independent owner byte literals, NUL/width rules, dynamic counts, aggregate budgets, two-stage LineSmooth output and partial failure, actual CLI overlays/save/reopen and BFIL leaf isolation. Existing owner suites protect the ExactRaw path. These are static reconstruction and local filesystem/CLI checks; they do not establish original execution, locale parity, Windows, mouse or physical-pen behavior.
