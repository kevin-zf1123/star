# CelFolder metadata and directory refresh

```cpp
#include "retas/cel_folder.hpp"

// Types and functions below are in namespace retas.
struct CelFolderRecord {
    Bytes filename, number;
    std::int32_t position;
    Bytes suffix;
};
struct CelFolderMetadata {
    std::uint16_t version{0x100};
    std::int32_t field_70{10}, field_74{1};
    std::vector<CelFolderRecord> records;
    Bytes body_suffix, file_suffix;
};
CelFolderMetadata decode_cel_folder_metadata(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes encode_cel_folder_metadata(const CelFolderMetadata&,
    std::stop_token stop = {});
CelFolderIndex load_native_cel_folder_index(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes save_native_cel_folder_index(const CelFolderIndex&,
    std::stop_token stop = {});
```

The raw codec owns all decoded bytes, including unknown suffixes. The native projection owns raw ACP `CelFolderEntry` strings and signed positions in a `CelFolderIndex`, with the same two signed folder fields. `CelFolder` owns one directory path and its refreshed index; callers read the index through `index()` and finish pending writes with `close()`. Calls are synchronous and require external coordination with other directory writers.

## CF06 framing and text

The file starts with big-endian `u32 0x43463036` (`CF06`) and `u16 version`. Versions `0x0000..0x01ff` are admitted. A section is a big-endian `u32` byte length followed by its body. The outer section holds `i32 field_70`, `i32 record count`, `i32 field_74`, then one section per record. Each record holds a `u16` length and raw filename bytes, another `u16` length and raw number-label bytes, and an `i32 position`. All integers use big-endian encoding. The empty default is 22 bytes.

Raw decode/encode preserves version, byte strings, embedded NUL, high bytes, record suffixes, the outer-section suffix and the file suffix. Complete section boundaries and nonnegative counts are required. Native load projects only the known fields; native save emits version `0x0100` and the known fields, dropping all suffixes. `field_74` retains its numeric identity because its product meaning is unresolved.

Native strings use the shared RCArchive behavior; existing overloads default to ASCII20127. Load walks the first reachable NUL and applies the original CR overwrite/move sequence: wire `CR X` becomes runtime `CR LF`, while `CR X Y` becomes `CR LF X Y`. A move can expose bytes after an original NUL. Save takes the first-NUL prefix and drops the byte immediately after each CR, regardless of whether that byte is LF. The default profile rejects visible non-ASCII; every profile rejects a trailing runtime CR. Raw transport remains available for arbitrary narrow bytes.

## Explicit code pages

Native index load/save accept `NativePreferenceEncoding` after the stop token. `CelFolder::open(directory, extensions, budget, stop, encoding)` retains that policy through refresh, move and Close. `cel_folder_number(filename, encoding)` consumes the same raw ACP string. Default overloads and CLI calls without an explicit code page use ASCII20127. BatchSet environment loading supplies its code page explicitly through MNG options.

Archive projection preserves high bytes and the native CR/NUL behavior. At existence checks, each filename strictly decodes to a Unicode host component; newly discovered filenames strictly encode back to ACP. A name that cannot round-trip or contains controls/separators rejects rather than being removed as missing. The raw codec is independent of code pages.

The numeric helper skips positions recognized by the native double-byte probe while locating the last dot and performing MakeUpper; only single-byte ASCII a..z becomes uppercase. Its reverse digit search remains byte-wise, including possible trail digits. Suffix scanning skips double-byte pairs without consuming an output slot. Every other byte consumes one slot, with only A..Z/0..9/+- stored; the exposed result is the C-prefix of at most two slots. CP932 `A12ソb.cel` therefore yields `12B`, while `A12!b.cel` yields `12`. Evidence is PM ASM320307–320493,323481–323556 and SDK127989–128044.

## Directory ownership and writes

```cpp
auto folder = retas::CelFolder::open(directory, image_extensions);
const auto& entries = folder.index().entries;
// Consume entries while folder remains alive.
folder.close();
```

`open()` requires an existing directory and uses its `cfinfo.cf6` metadata. A present file must load successfully. Refresh first removes old rows whose named paths no longer exist. Existing paths retain their original rows, duplicates, labels, positions and order, including hidden paths, directories and unsupported file types. Comparison of new basenames with retained names is case-sensitive.

Refresh enumerates direct children in host discovery order. New candidates are visible regular files. `.lnk` and `.tsf` are excluded before consulting the extension collection. CEL/DGA candidates undergo the native archive probe: matching `CCEL`/`CDGA` magic, version at most `0x01ff`, two skipped sections and a layer-list prefix. A `0x10040000` family hit admits immediately; a normally completed scan also admits. A malformed header or reached section rejects that candidate. This probe reads only the required prefix and skipped section lengths. Other images are admitted by their case-insensitive membership in the caller-supplied registry class-1/flag-`0x10` extension collection, supplied without leading dots.

The first appended row receives position zero. Later rows receive the last surviving row's position plus one, using int32 bit wrap. For these later rows only, `field_70 <= new_position` updates `field_70` to `new_position + 1` with the same wrap. The helper derives labels from the rightmost digit run in the uppercase filename stem, normalizes leading zeros, clamps positive values to 6000 and retains up to two immediately following `A..Z`, `0..9`, `+` or `-` positions. Zero or no numeric run produces an empty label. For example, `A001a.cel` becomes `1A` and `x6001ab.PNG` becomes `6000AB`.

Missing metadata is published during `open()`, even for an empty directory. A refresh of existing metadata changes only the owned index until explicit `close()`. A clean Close preserves the complete original file. A dirty Close performs native serialization and atomic replacement. Read-only metadata suppresses writing, clears dirty and sets `write_suppressed()`. Write or cancellation failures retain pending state for a later Close retry. Successful Close is idempotent. Moves transfer pending state and close the source; destroying or overwriting an owner performs no implicit I/O. Callers finish any destination owner before move assignment when its pending write must be kept.

## CLI

```sh
paintman_process - cfinfo.cf6 cf6-write \
  --cf6-field70 10 --cf6-field74 1 --cf6-entry A001.cel 1 0
paintman_process cfinfo.cf6 - cf6-info
paintman_process cfinfo.cf6 copy.cf6 cf6-copy
paintman_process /path/to/cel-folder - cf6-refresh --cf6-image-extension png --pref-code-page 932
```

`cf6-write` creates defaults for input `-`, otherwise loads the native projection. Signed field options override those values. Supplying any `--cf6-entry filename number position` replaces the entire collection in argument order; omitting that option retains the loaded collection. The command accepts `--pref-code-page` from the native host's explicit set, default20127. `--cf6-entry` arguments are UTF8; the final selected policy encodes them once after option parsing, regardless of option order. Each encoded argument must fit the unsigned 16-bit length field of 65,535 bytes. Retained entries loaded from a file remain native bytes and are not encoded a second time. The complete command prepares private bytes before atomically publishing, including same-file writes. `cf6-copy` strictly decodes and losslessly re-encodes raw bytes. `cf6-info` requires output `-` and reports raw text as hexadecimal. Copy and info accept no options, including code-page options; they preserve the raw byte grammar independently.

`cf6-refresh` requires a directory input and output `-`, accepts repeated extension options and `--pref-code-page`, and explicitly closes the refreshed owner with the selected policy. JSON includes `created`, `pending_write_before_close`, `write_suppressed`, `records` and the runtime entries. Filename and number fields in JSON decode strictly into UTF8. All entries are decoded and their JSON is materialized before Close. A malformed retained number therefore rejects before publishing a dirty existing index; a pruned row is not decoded for display. Report preparation checks the accumulated JSON cost before Close. A newly created file has already been published by Open, so its pending flag is false; refresh is not a transaction around all Open side effects.

## Bounds and evidence

Wire strings and native C-prefixes fit 16-bit byte counts. Record counts must fit signed fields and the remaining bytes of each section. Projection and refresh check aggregate work and storage for overflow. Stored names and every visible regular child require a safe single component, including files with unregistered extensions. The filesystem determines usable path lengths. Numeric parsing beyond positive int32 rejects. Stop checks occur while walking records, moving strings and before publication.

The Open overload taking `CelFolderBudget&` accumulates used work and allocation estimates across related child loads. [MNG catalogs](mng-catalog-contract.md) use it across roots and Output owners. Existing metadata and existing publication targets must be regular files; FIFO and other special metadata reject before stream Open or replacement. Metadata symlinks reject, newly enumerated symlinks skip, and POSIX dot files map to hidden files; macOS also checks `UF_HIDDEN`. POSIX read-only maps to absence of all write permission bits, while Windows code uses file attributes. Strict sections, resource caps, safe names, atomic replacement and explicit Close are modern policies. Native destruction performs a dirty write. Windows filesystem/locale behavior, plugin exception paths, concurrent directory mutation, MN6 root admission, CT06 archives and complete CutFolder/BatchSet catalog discovery remain outside this API.

Saved PaintMan Win32 establishes serializer `4C8A20` (325708–325917), Open `4CCE40` (332677–332806), refresh `4C85E0` (325224–325615), writer `4CB020` (329688–329751), destructor `4CCD00` (332519–332586), numeric helpers `4C7810/4C5910/4C5BA0`, and classification `4A7E50/4A8170/43B6F0`. rcwCmn Win32 establishes archive byte order and string handling (20176–20579). `paintman_cel_folder_contracts` covers independent BE literals, malformed framing, native strings, classification, refresh order, write timing, move/failure retry, readonly behavior and actual CLI I/O. These are static reverse-engineering and rebuilt headless checks; they do not establish original execution, Windows, UI, mouse or physical-pen parity.

`paintman_batch_locale_contracts` additionally checks ACP CF06 creation, existing-row refresh, DBCS numeric labels and Close after move, then consumes the paths through real BatchSet file execution. Its standalone CLI cases cover native create/edit/refresh, UTF8 JSON, encoded-byte limits, report admission, dirty-write protection, raw copy/info and default ASCII rejection.
