# STAR settings and native preferences

[简体中文](../zh/reference/preferences.zh.md) · [Documentation](../README.md)

Use STAR's settings window to change your workspace. For a PaintMan preference tree, use the `retas_core` APIs or `paintman_process` with the directory **above** `PrefInfo` and `Tool`. A tool command writes one `pref.pff` file.

## Keep a setting for one session

On leaving a changed settings page, choose whether to discard the changes, use them for this session or save them. STAR keeps the last saved values of temporary sections when you save another section. If the settings file is unavailable, the prompt disables saving for sections that require it. A failed write leaves the prompt open for another attempt.

[STAR](../../src/studio/app/main.cpp) accepts `--settings file` to select a JSON file and `--history N` to set the history depth independently. [Settings storage](../../src/studio/app/settings.cpp) uses `STAR/settings.json` under `%APPDATA%` on Windows, `~/Library/Application Support` on macOS and an absolute `$XDG_CONFIG_HOME` or `~/.config` on Linux. See the [exit prompt](../../src/studio/app/settings_exit.cpp) for how each choice applies.

## Edit a tool preset from the command line

Run from the repository root with `paintman_process` built. The first command starts with defaults. The second reads the result, changes one field and merges it back into the same file. The last opens and closes the writer without adding records, leaving the file untouched.

```sh
prefs=$(mktemp -d)
build/core/paintman_process - "$prefs" line-smooth-prefs-native --smooth-level 7
build/core/paintman_process "$prefs" "$prefs" line-smooth-prefs-native --smooth-corner -3
build/core/paintman_process "$prefs" - pff-close-native
```

| Operation | File under the supplied root |
| --- | --- |
| `shape-prefs-native` | `Tool/ShapeTool/pref.pff` |
| `polyline-prefs-native` | `Tool/PolylineTool/pref.pff` |
| `line-prefs-native` | `Tool/LineTool/pref.pff` |
| `line-smooth-prefs-native` | `Tool/LineSmoothTool/pref.pff` |
| `gradation-prefs-native` | `Tool/GradationTool/pref.pff` |
| `stamp-prefs-native` | `Tool/StampTool/pref.pff` |
| `consecutive-fill-prefs-native` | `--pref-subkey 'BatchSet\BatchList1\BatchItem2'` selects `BatchSet/BatchList1/BatchItem2/pref.pff` |

The CLI closes the input before opening the output. Unknown records survive the merge at the **destination**. With separate roots, only the fields that the command understands travel from the source. The consecutive fill command edits just the chosen item. Check its kind and one-based position in the [batch recipe](batch-processing.md) first.

## Change one application field

This C++23 function writes only `UndoCount` to `PrefInfo/pref.pff`, then reads it back against the default of 10. Use the encoding of the existing tree. The example selects UTF-8.

```cpp
#include <retas/application_preferences.hpp>

std::int32_t update_history(const std::filesystem::path& root) {
    const retas::NativePreferenceEncoding encoding{65001};
    retas::save_application_preferences(root, {{"UndoCount", std::int32_t{20}}}, encoding);
    auto current = retas::load_application_preferences(
        root, retas::default_application_preferences(), encoding);
    return std::get<std::int32_t>(current.at("UndoCount"));
}
```

[Application preferences](../../src/io/preferences/application_preferences.cpp) define 58 fields. Use `int32_t` for flags and counts, `uint64_t` for packed colors, `double` for `UndoTime` and `RasterDPI`, and `std::string` for `NewFileName` and `VMFolderPath`. Save checks keys and types before opening the file. Missing fields and numeric fields with a wrong first width retain the supplied value. Loading preserves raw integers and floating-point values. Apply range checks when using them.

`next_document_name` returns `untitled0001` with the defaults and advances the in-memory counter to 2. A negative counter of -1 gives `untitled-001`. Nonzero `IncrementFileNumber` increments below 9999. Zero decrements above -9999. Save the updated counter to keep it across runs. Pass `CelCompressLevel` and `RETASv5Compatible` explicitly when [saving a drawing](file-io.md).

The caller supplies VM defaults. [Byte storage](../../include/retas/byte_storage.hpp) uses the heap until the caller enables `configure_byte_storage` with an existing directory. With the default threshold, allocations of at least 8192 bytes count toward the resident allowance and overflow uses mapped files. Changing the policy affects future allocations. Backing failures propagate as `std::bad_alloc`.

## Read paper dimensions

[Paper presets](../../include/retas/paper_preferences.hpp) use `PaperCount` and zero-based `PaperCurrent` in `PrefInfo`. Each `PrefInfo/Paper1/pref.pff`, `Paper2` and so on contains `PaperName`, `PaperUnit`, `PaperResolution` and ten lengths. The order is frame width and height, then left, top, right and bottom margins for the drawing and again for the TV frame.

| Offset in a 24-byte PFF length | Little-endian field |
| --- | --- |
| 0 | `f64` value |
| 8 | `i32` unit, -2 keeps the initial unit |
| 12 | Four padding bytes, zero on save |
| 16 | `f64` reference DPI, applied only when positive |

A document archive stores a 20-byte length. The [PFF reader](../../src/io/preferences/paper_preferences.cpp) accepts at most 256 presets, skips incomplete ones and compacts the list. An index at or beyond the new size becomes zero. Check for negative indices before indexing. An empty result restores four presets and selects index 3, the 1280 × 960 canvas without margins at 144 DPI. Saving writes each paper before updating the count and index.

[`paper_preference_base`](../../src/document/paper_preferences.cpp) computes `resolution / maximum_percent * 100`. Both source and effective DPI must fall within 37.5–1440. It rounds the frame and each margin separately, scales the frame area by the two canvas ratios, then adds the margins. Positions 1–4 run clockwise from top left and 5 centers the frame. `BaseInfo` holds the original ten lengths in slots 4–13, the full size in 0/1 and 14/15, and the center in 2/3. See the [paper and scalar examples](../../tests/application_preferences_contracts.cpp).

## Inspect a PFF record

[`NativePreferenceHost::open`](../../include/retas/native_preference_host.hpp) takes the root, encoded subkey, mode and an optional code page. Mode 1 reads, 2 writes and 3 reads. A missing directory returns `nullopt` for reading. A missing or empty file in an existing directory gives an open reader with no values. Reopen to see a newly created file. The host captures the length at open and caches the bytes on first access.

A file consists of consecutive records. Each stores a big-endian `u16` label length, label bytes, a big-endian `i16` payload length and payload bytes. Ordinary numeric payloads are big-endian. Use the [raw archive codec](../../include/retas/preference_archive.hpp) to compare exact bytes, including embedded NULs and zero-length payloads.

- Native lookup scans from the start to the first match or an empty decoded label. A numeric width mismatch returns `WidthMismatch` with an empty span. A successful span borrows the reader's cache until close or destruction. Copy it before then.
- Skipping an unmatched record allows zero, rejects negative counts and returns missing past EOF. A matched string uses the full unsigned 16-bit length. The `used_work` overload accumulates scan and copy costs across queries, even on exceptions.
- `append_string` stores an empty value as one space. The reader maps that exact value back to empty. Labels and strings use the prefix before NUL, at most 65535 input bytes. Encoded payloads can occupy up to 32767 bytes.

Writing removes the byte after every CR and rejects a trailing CR. Reading puts LF after CR. When the byte two places after CR is nonzero, the reader first shifts the following C string right by one byte without moving its terminator. This makes `CR X` read as `CR LF`, `CR X Y` as `CR LF X Y` and `CR NUL Y` as `CR LF Y`.

### Choose the source code page

PFF carries no encoding marker. `--pref-code-page` defaults to ASCII 20127 and also accepts 932, 936, 949, 950, 1361, 1252 and 65001. The CLI takes `--pref-subkey` in UTF-8. Library callers can use `encode_native_preference_text` and `decode_native_preference_text` for lossless conversion. These functions leave CR handling to the archive.

[Subkey parsing](../../src/io/preferences/native_preference_encoding.cpp) protects double-byte characters such as CP932 `83 5C` before splitting at `\` or `:`. Each relative component must round-trip through the code page. Empty components, `.`, `..`, forward slashes and control characters fail before directory creation.

| Code page | Lead bytes in hex | Trail bytes in hex |
| --- | --- | --- |
| 932 | 81–9F, E0–FC | 40–7E, 80–FC |
| 936 | 81–FE | 40–FE |
| 949 | 81–FE | 41–FE |
| 950 | 81–FE | 40–7E, A1–FE |
| 1361 | 81–D3, D8–DE, E0–F9 | 31–7E, 81–FE |

Label matching is case-sensitive. A lead byte combines with any following nonzero byte. A final lead acts as a terminator, so `41 81` and `41` compare equal in 932 and 936. With 65001 the host compares raw bytes. Use the text conversion helpers when UTF-8 validity matters.

## Recover from a failed save

Call [`close()`](../../src/io/preferences/native_preference_host.cpp) explicitly. Writers preserve append order and duplicates. Reading a writer misses even pending values. With pending records, close places them first, then re-encodes unshadowed old labels and copies their payloads exactly in file order. The old scan stops at an empty label or a nonpositive length. A pending empty label ends the search for replacements even though later pending records are written. A truncated old value that must be copied causes an error.

A failed atomic replacement leaves the old file and the pending writer intact. Fix the destination and retry `close()` on the same writer. Destruction discards pending data. Each close publishes one file independently. In particular, [LineSmooth](../../src/io/preferences/line_smooth_tool_preferences.cpp) writes five base fields and then three derived fields in separate calls. A failure in the second call leaves the first change on disk. See the [reader and retry tests](../../tests/native_preference_host_contracts.cpp) and [tool examples](../../tests/native_preference_owner_contracts.cpp).
