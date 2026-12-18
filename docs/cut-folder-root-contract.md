# New CutFolder roots

```cpp
std::string cut_folder_name(std::int32_t kind, const CutFolderNewMetadata&);
std::string cut_folder_layer_name(std::int32_t index);
CutFolderNewMetadata project_cut_folder_new_metadata(
    const Mn6RootInfo&, std::stop_token stop = {});
std::optional<CutFolderRoot> CutFolderRoot::create(
    const std::filesystem::path& parent, const CutFolderNewSettings&,
    std::stop_token stop = {});
void CutFolderRoot::set_metadata(const CutFolderNewMetadata&,
    std::stop_token stop = {});
void CutFolderRoot::save(std::stop_token stop = {});
void CutFolderRoot::close(std::stop_token stop = {});
```

This owner creates a new CutFolder directory and publishes its MN6 archive and kind-2 companion MNG. It owns its paths and metadata, exposes a const archive view, and permits metadata replacement followed by Save or Close. It is movable and has no destructor I/O. Callers synchronize access and explicitly close an owner whose pending changes must be saved. Move assignment releases the receiver's previous state without saving it; the moved-from owner becomes inert for Close.

## Creation and names

`CutFolderNewSettings` supplies kind, optional name, name kind, metadata, nine resource labels and layout. `CutFolderNewMetadata` initializes its paper and text fields from the [MN6 constructor defaults](mn6-archive-contract.md). These are library defaults; they do not describe a native GUI dialog's settings owner. RootInfo `field_34` remains the constructor's 24. Creation copies `field_38`, `field_54`, paper name and the five text fields from the provided metadata.

An explicit nonempty name bypasses automatic naming. For an empty name, `text_04` is an unformatted prefix P; `text_10`, `text_1c` and `text_28` are M1, M2 and M3. Each numeric-leading field parses its decimal prefix, retains the suffix, and pads the number to minimum widths 3/3/4. Empty fields become zero. A field starting with a nondigit retains its text. All inputs use their first-NUL prefix; decimal overflow rejects.

| Name kind | Generated name | P/M1/M2/M3 = Project/3/7/12 |
| --- | --- | --- |
| 0 | `C-M2-M3` | `C-007-0012` |
| 1 | `M2-M3` | `007-0012` |
| 2 | `M1-M2-M3` | `003-007-0012` |
| 3 | `P-M1-M2-M3` | `Project-003-007-0012` |

Other name kinds return an empty generated name, which creation rejects. Formatting affects only the directory name; stored metadata retains the original C-prefix text.

Creation computes `absolute(parent)/name`. Any existing target, including an ordinary file or symlink, returns `nullopt` without loading or overwriting it. This gate precedes metadata and layout validation. The parent of a new target must be an existing directory, with a direct symlink parent rejected. Creation freezes the metadata, labels and planned paths, validates them, creates the root and child directories, and immediately calls Save. A later failure attempts recursive removal of only the root newly created by this call, then rethrows. Concurrent directory mutation is outside this ownership contract; cleanup is best effort rather than a filesystem transaction.

## Directory layout

Let N be `layer_count` and B be 1 when `omit_background` is nonzero, otherwise 0. These names identify the recovered numeric/boolean settings; B changes loop bounds rather than changing the starting label.

For kind 2, indices run from 0 while `< N+1-B`. Each label always gets `root/label`. A nonzero key or inbetween flag also creates `root/label/label`; key creates `root/label/label+`, and inbetween creates `root/label/label-`. The final fixed directory is `root/-LO`. Empty flag arrays supply zeros; nonempty arrays must cover the complete index domain.

For every other kind, creation first makes `Layout`, `Key Animation`, `Inbetween` and `BG`. Indices 1 through N−B then create the label in both animation directories. Nonpositive loop bounds create only the fixed directories. Directory creation does not expand CelFolder children or write `cfinfo.cf6`.

`cut_folder_layer_name(0)` is `-BG`. For other indices, unsigned `divmod(index-1,26)` gives q/r: append byte `q+0x40` when q and that byte are nonzero, then append `A+r`. Thus 26=Z, 27=AA, 702=ZZ, **703=[A**, 729 contains a backslash, and 4993=A. The helper preserves this two-byte algorithm. Creation rejects unsafe resulting path components rather than interpreting separators as nested paths.

## Metadata and persistence

Paper assignment copies all scalar values directly. Each Length always copies its value, preserves the current unit for source `0xfffffffe`, and replaces reference DPI only for an ordered positive source DPI. Zero, negative and NaN source reference DPI retain the target value; positive infinity is accepted by this assignment rule. The main DPI is an independent scalar and does not provide a fallback for earlier Length assignments.

`project_cut_folder_new_metadata` applies the native ASCII RCArchive string reader to the RootInfo fields consumed by New and merges Lengths into fresh constructor defaults. It drops unknown suffixes. For example, `A CR B` projects to `A CR LF`, matching the recovered reader's edge behavior. This is explicit metadata projection from a raw archive; it performs no model binding or image access.

`CutFolderNewSettings::metadata_encoding` selects the encoding of the six RootInfo byte strings: paper name and `text_04/10/1c/28/48`. Its default is ASCII (code page20127); GUI NewCut explicitly uses CP936. The owner validates these bytes and retains the selected encoding for metadata edits, Save and Close, including after a move. MNG text uses the same bytes. The same metadata encoding applies to category assignees, check records and model annotations. Resource labels, generated directory names and model paths use ASCII. `project_cut_folder_new_metadata` and the CLI retain their default ASCII projection. The added settings/member fields change C++ layouts and require consumers to rebuild; MN6 and MNG framing remains unchanged.

`set_metadata` prepares all fields before publication, then marks dirty. Failure retains the old state. Save writes even when clean. It first admits the MN6 target as a regular file or new path. If the existing primary MN6 is read-only, Save writes neither file, clears dirty, and sets `write_suppressed`. A later explicit Save can publish the current metadata after that flag's underlying filesystem condition changes.

Otherwise Save serializes version0100, the known metadata, three category groups of three labels and one empty 640×480 pencil group. Text uses native C-prefix/CR encoding; unknown suffixes are absent. The atomic MN6 replacement finishes before any companion publication. Kind2 then produces these MNG tags:

| Tag | Value |
| --- | --- |
| 0 | decimal `0` |
| 1 / 2 | Paper Length4 / Length5, converted by `GetAsPixel(mainDPI)` |
| 3 | Main DPI truncated to signed int32 |
| 4 | RootInfo `field_38` |
| 5 / 6 / 7 / 8 | `text_04` / `text_10` / `text_28` / `text_1c` |

Length0/1 are page dimensions and do not supply tags1/2. Unit0 uses `value/referenceDPI*mainDPI`; a zero reference returns zero. Units1/2/3/5/6 use the native centimeter/millimeter/inch/point/quarter-millimeter factors, followed by the shared binary64 `rtDouble2Int` arithmetic. Unknown units return zero. The default paper produces MNG dimensions1280×960 at144 DPI while retaining page720×540. MNG text retains runtime CR/LF bytes and receives no MN6 newline encoding.

Each output file is replaced atomically, a modern publication policy. Native MNG saving deletes the old file before creating and adding tags; this owner preserves the old MNG on preparation or replacement failure. There is no transaction across the two files: MNG numeric, target or publication failure retains the newly written MN6 and the owner's prior dirty state. Successful Save clears dirty. Close saves root metadata only when dirty, then closes and removes its [persistent children](cut-folder-children-contract.md). It is retryable after failure and becomes idempotent after success. It rejects later Save or metadata edits.

## Limits and CLI

Reached text uses C-prefixes of at most 65,535 bytes. Resource labels require ASCII. MNG string values must fit their 255-byte payload. An unsafe trailing CR rejects. Root and child names exclude separators, control characters, Windows punctuation and a trailing dot or space. The filesystem applies its own limits to directory names, metadata names and staging files. Layout counts and MNG numeric conversions must fit signed 32-bit values. Preflight, explicit Close and safe path checks are rebuild policies. x87 exceptional payloads and platform-specific collation are outside this contract.

```sh
paintman_process - /existing/parent cut-root-create \
  --mn6-kind 2 --root-name CUT001 --root-layers 2 \
  --root-key 0 1 --root-inbetween 1 1 --root-field38 24 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

Input `-` selects library metadata defaults. A regular CT06 input instead supplies only the RootInfo fields consumed by New through the projection above; category/model/pencil collections and `field_34` do not become new-root state. Input kind is used unless `--mn6-kind` overrides it. Nine ordered `--mn6-label-hex` arguments supply the resource labels. Output names an existing parent directory. `--root-name-kind` selects automatic naming when `--root-name` is absent or empty. `--root-omit-bg`, `--root-field38` and `--root-field54` accept signed int32. Repeated key/inbetween actions set an index in the kind2 domain; later actions at the same index win. JSON reports `created`, and for a new root its directory and both metadata paths. Existing targets report `created:false`.

## Evidence and scope

Saved PaintMan ASM `4CB810` (330425–330718) establishes new-root gating, copying and cleanup; `4C9FD0` (328049–328407) establishes directory layout; `4C6CD0` and `4C5320` establish name formatting. `rtGetCelLayerName` is in saved rtwUtl ASM16519–16599. Paper copy `41B9C0→41C5F0` and rcwCmn Length assignment73419–73445 establish the conditional fields. `4C6570`, `4C9A00` and `4C6640` establish read-only and sequential saves. `paintman_cut_folder_root_contracts` covers independent name/layout oracles, actual directories and MN6/MNG bytes, metadata projection, failure cleanup, dirty/read-only/retry/move behavior and the real CLI.

The [raw MN6 codec](mn6-archive-contract.md), [MNG catalog](mng-catalog-contract.md) and [CelFolder API](cel-folder-contract.md) retain their own ownership. This contract describes newly created roots; [existing-root loading](cut-folder-root-load-contract.md) adds MN6-priority admission, runtime projection, portable model bindings and automatic source-thumbnail publication to the same owner. The [model path API](cut-folder-model-path-contract.md) owns reference arithmetic, and the [thumbnail backend](model-thumbnail-contract.md) owns resource decoding and generation. [Persistent children](cut-folder-children-contract.md) retain CF06 owners, and the [root reference manager](cut-folder-root-manager-contract.md) shares loaded roots until final release. Catalog execution and runtime Shell/alias providers are separate capabilities. Evidence uses saved original ASM and rebuilt headless tests. Original execution, Windows, UI, mouse and physical-pen validation are outside that evidence.
