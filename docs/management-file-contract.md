# CutFolder management files

```cpp
struct ManagementRecord {
    std::uint32_t tag;
    Bytes payload;
};
using ManagementArchive = std::vector<ManagementRecord>;
ManagementArchive decode_management_archive(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes encode_management_archive(
    std::span<const ManagementRecord>, std::stop_token stop = {});
Bytes make_management_file();
std::optional<std::string> management_string(
    std::span<const std::uint8_t>, std::uint32_t tag, std::stop_token stop = {});
bool management_integer(std::span<const std::uint8_t>, std::uint32_t tag,
    std::int32_t& current, std::stop_token stop = {});
void set_management_string(Bytes&, std::uint32_t tag,
    std::string_view value, std::stop_token stop = {});
void set_management_integer(Bytes&, std::uint32_t tag,
    std::int32_t value, std::stop_token stop = {});
```

These functions read and write RETAS CutFolder `.mng` management bytes. The raw archive owns its record payloads. Native getters borrow their input only for the call and return owned strings or update the supplied integer. Setters edit a caller-owned byte vector after preparing the replacement. File publication belongs to the caller; the CLI uses atomic replacement.

## Record grammar and creation

A file is a sequence of `u32LE tag`, `u32LE payload length`, and that many payload bytes, without padding. The raw codec retains unknown tags, duplicates, zero-length payloads, embedded NUL and arbitrary byte values. It accepts an empty stream and requires complete framing throughout the input.

Native creation emits exactly `00 00 00 00 01 00 00 00 30`: tag 0 containing the decimal string `0`. The Windows implementation receives application and file-type identifiers as file-open arguments; they contribute no bytes to this format. Native lookup starts at offset zero and accepts records without tag 0 or a prescribed ordering.

The CutFolder writer calls creation, then writes integer tags 1 through 4 and string tags 5 through 8. Tags 1/2 contain width/height in pixels, tag 3 contains integer DPI, and tag 4 contains the CutFolder rate field. The caller projects lengths and DPI before supplying these integer values. The four text tags retain their native numeric identities: the reader assigns tags 5/6/8/7 to object offsets `+0x0C/+0x18/+0x24/+0x30`, respectively. No text-field naming or encoding conversion is inferred by this API.

## Native queries and edits

Search returns the first matching tag before reading its length or any later record. Unknown records advance by their declared length; an unmatched payload extending beyond EOF produces a miss. Reached partial headers and matched partial payloads reject. A string getter reads the complete admitted payload and returns the prefix before its first NUL. An empty payload is a found empty string. CR, LF and high bytes retain their byte values.

`management_integer` implements the ASCII decimal subset of native `sscanf("%d")`: leading ASCII whitespace, an optional sign and decimal digits, with trailing text ignored. Thus `012` is 12 and `0x10` is 0. A present empty or nonnumeric value returns true and retains `current`; a missing tag returns false and retains it. Overflow throws before assignment. Integer writes use signed decimal ASCII without a terminator.

A setter takes the input string's first-NUL prefix. For a missing tag it appends tag, length and payload at the physical end of the byte vector. For an existing tag it overwrites only the first match's length and payload at their existing offsets. It retains the total file length unless the replacement extends beyond it. Following records stay at their old byte positions. For example, replacing a three-byte `ABC` with one-byte `Q` leaves `BC` between the new value and the following record; native subsequent search can consequently miss that following tag. This byte-positioning behavior also applies when the old matched length field is missing. Full raw decoding can reject a stream produced by a size-changing native edit.

Readers, writers and native searches check file size and the number of records visited. Append also accounts for the new record. Native strings admit at most 255 wire bytes when reading and 255 C-prefix bytes when writing, corresponding to the original 256-byte local buffer. Integer queries additionally admit at most 99 C-prefix bytes, corresponding to their caller's 100-byte buffer. Negative native seek lengths, decimal overflow, truncated reached fields and cancellation produce explicit exceptions. These checks replace unsafe native buffer, uninitialized-short-read and backtracking behavior. Setters prepare and validate before changing bytes; an exception leaves the input intact. Stop checks occur between records and before mutation.

## CLI

```sh
paintman_process - cut.mng mng-write \
  --mng-int 1 125 --mng-int 2 125 --mng-int 3 72 --mng-int 4 24 \
  --mng-string 5 CodexSwf --mng-string 6 1 --mng-string 7 1 --mng-string 8 1
paintman_process cut.mng - mng-integer --mng-tag 4
paintman_process cut.mng - mng-string --mng-tag 5
paintman_process cut.mng copy.mng mng-copy
```

`mng-write` creates tag 0 when input is `-`, otherwise reads the supplied file. Repeated `--mng-string tag text` and `--mng-int tag int32` actions execute in command order, with at most 1024 actions. CLI text accepts at most 255 ASCII bytes; the core accepts native narrow bytes. The complete command edits private bytes before atomically publishing its output, including same-file writes. A later edit failure leaves the existing output intact. This whole-command publication is a modern policy; the native DLL opens and writes the file separately for each action.

Queries require output `-` and one `--mng-tag uint32`. String JSON reports `found` and `value_hex`, preserving arbitrary visible bytes. Integer JSON reports `found` and `value`, with the caller's initial value set to zero. `mng-copy` accepts no options and preserves all bounded input bytes, including malformed or opaque tails, without full-stream validation.

## Scope and evidence

This API implements management-file framing, queries, native byte edits and headless file writing. The [CelFolder API](cel-folder-contract.md) owns CF06 subfolder metadata and refresh/write timing; [MNG catalogs](mng-catalog-contract.md) own mode-2 discovery/sorting and explicit BatchSet Output environment normalization. MN6/CT06 root admission and archives, root creation and catalog file execution have separate ownership. The suffix does not identify animated PNG MNG.

Saved rtwUtl Win32 establishes search `110099A0` (16044–16139), string/integer writes (16150–16346), queries (16357–16509), and creation (16610–16660). PaintMan's `4C6640` writes the nine tags in order (321673–322025); `4CBAB0` reads their management values (330789–330965). The existing 94-byte `SWFCUT001.mng` corroborates the record grammar by static byte inspection. `paintman_management_file_contracts` uses independent LE literals, malformed/limit cases, native overwrite oracles and the actual CLI to create, query, copy and edit files. Original execution, Windows, UI, mouse and physical-pen validation are outside this evidence.
