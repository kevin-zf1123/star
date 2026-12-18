# Loading existing CutFolder roots

```cpp
struct CutFolderModelLocation {
    std::string native_path;
    std::filesystem::path host_path;
};
struct CutFolderRootLoadSettings {
    std::array<Bytes, 9> category_names;
    std::string model_root;
    std::vector<CutFolderModelLocation> model_locations;
    std::vector<std::string> image_extensions;
    NativePreferenceEncoding metadata_encoding{};
};
struct CutFolderModelBinding {
    std::string native_path;
    std::filesystem::path host_path;
    bool image{}, layered{}, generated{}, write_suppressed{};
    std::optional<ModelThumbnail> thumbnail;
};
struct CutFolderModelFailure { std::size_t source_index; std::string error; };
struct CutFolderAdmission {
    std::uint16_t kind;
    std::filesystem::path selected_path;
    std::string error;
};

CutFolderRoot CutFolderRoot::load(const std::filesystem::path& metadata,
    const CutFolderRootLoadSettings&, std::stop_token stop = {});
CutFolderRoot CutFolderRoot::load(const std::filesystem::path& metadata,
    const CutFolderRootLoadSettings&, CelFolderBudget&,
    std::stop_token stop = {});
CutFolderAdmission admit_cut_folder_root(const std::filesystem::path& directory,
    const CutFolderRootLoadSettings&, std::stop_token stop = {});
CutFolderAdmission admit_cut_folder_root(const std::filesystem::path& directory,
    const CutFolderRootLoadSettings&, CelFolderBudget&,
    std::stop_token stop = {});
```

Loading constructs a fresh `CutFolderRoot` that owns its paths, projected MN6 metadata, model bindings and failure diagnostics. `archive()`, `model_bindings()` and `model_failures()` expose const references with the owner's lifetime. Settings are borrowed during the call and frozen before model access. Operations run on the caller's thread; the caller synchronizes access to settings, owners, files and shared budgets. Move, Save, Close and destruction follow the [root ownership contract](cut-folder-root-contract.md).

Load and admission can generate a missing model thumbnail and atomically write it into the source image. Earlier source writes remain published if a later model or root operation fails or is cancelled. Loading starts clean and leaves MN6/MNG metadata publication to an explicit Save or a dirty Close.

## Metadata selection and admission

Only a case-insensitive `.mng` suffix selects management loading. Every other suffix selects a strict [CT06 archive](mn6-archive-contract.md). The supplied metadata file must be a regular file. Its absolute parent becomes `directory()`.

Directory admission scans visible direct regular files in host discovery order, retaining the last MN6 and last MNG separately. An MN6 takes priority and undergoes a complete temporary root load, including model source effects. Its raw uint16 kind is returned, including values outside the GUI's kind1/2 gate. An ordinary load failure returns kind0, the selected MN6 path and an error; the MNG is not tried. Resource exhaustion and cancellation propagate as exceptions. With only an MNG, admission returns kind2 and its path without parsing it. An empty candidate set returns kind0 and an empty path.

Hidden means the Windows hidden attribute on Windows; on macOS it also includes `UF_HIDDEN`, and portable hosts exclude dot names. Discovery order is the host iterator's order rather than a cross-platform ordering guarantee.

For an MN6 whose kind differs from1, the loader binds the first visible regular MNG in the metadata parent. This companion lookup checks the extension and visibility, without matching the stem or parsing its contents. Kind1 has an empty management path. An MNG load binds that file as management and the same-stem `.mn6` as archive, without reading or creating the latter.

## Runtime metadata projection

MN6 loading preserves known scalar fields, including RootInfo `field_34`, and projects strings through the native RCArchive reader. Projection uses first-NUL prefixes and the recovered CR behavior. For example, `A CR B` becomes `A CR LF`. Unknown nested suffixes and the file tail are dropped; runtime archive version is0100.

`metadata_encoding` defaults to code page 20127. It validates RootInfo text, category assignees, check names and notes, and model titles, assignees and instructions. The GUI selects CP936 for these fields. Model paths and category resource labels use the ASCII profile. MNG tags 5–8 carry the encoded root strings. Save, Close and SWF package cloning retain the encoding of the loaded owner.

Every Length copies its value. Unit `0xfffffffe` retains the fresh constructor's unit; reference DPI replaces the constructor's144 only when ordered greater than zero. Main DPI is read independently afterward. Category and child strings are all projected; category kinds0 through8 then replace their name with the corresponding supplied resource label. Other kinds retain the projected wire name. Resource labels use their ASCII C-prefix directly, without RCArchive newline expansion.

Each well-framed model receives projected strings and a resolved/bound image path. A model rejected during thumbnail reading or source publication is omitted, with its original zero-based index recorded in `model_failures()`. The retained metadata and binding arrays have identical order and length. `selected_model` keeps its wire value, even after omissions. Strict archive framing errors reject the complete load before binding; this is a modern transport boundary rather than recovery from arbitrary malformed native sections.

An empty admitted pencil collection becomes one empty group. All positive group counts are retained. Stored canvas dimensions are ignored in favor of640×480, stroke suffixes are dropped, and point coordinates remain live signed integers. Save prepares a private wire copy: if every x/y is `<=65535` under signed comparison, it selects width2 and writes each coordinate's low16 bits, including negative coordinates. Otherwise it selects signed width4. The live points retain their values.

### MNG paper and fields

Management loading uses the strict [MNG information projection](management-file-contract.md), requiring numeric tags1–4 and strings5–8. Native missing-tag helpers can leave reused buffers or uninitialized numeric locals; this API rejects that domain.

Let W/H/D be tags1/2/3. The fresh profile2 paper has the following `(value, unit, reference DPI)` triples:

| Length indices | Values | Unit | Reference DPI |
| --- | --- | --- | --- |
| 0 / 1 | 720 / 540 | 0 | 144 |
| 2 / 3 | 0 / 0 | 0 | 144 |
| 4 / 5 | W / H | 0 | D when positive, otherwise144 |
| 6–9 | 0 / 0 / 0 / 0 | 1 | 144 |
| 10–13 | 2.2 / 1.65 / 2.2 / 1.65 | 1 | 144 |
| 14 / 15 | 720 / 540 | 0 | 144 |

Scale is100, frame mode1, flags0, main DPI D, and dialog DPI144. Root kind is2, `field_34` is24, `field_38` is tag4, and `field_54` is0. Text04/10/1c/28 receive tags5/6/8/7 as direct C-prefixes in the selected metadata encoding. Paper name and text48 are empty. The root receives nine resource-labelled categories and one empty pencil group; its model arrays are empty.

## Model paths and image bindings

`model_root` supplies the native Win32 ASCII spelling used by the [model path arithmetic](cut-folder-model-path-contract.md). On portable hosts, the loader maps that root to the metadata parent and appends the resolved backslash components. On Windows the default host path is the resolved native spelling. These are filesystem adapters; actual Shell object and alias resolution remain outside this API.

`model_locations` overrides one complete resolved native path at a time. Keys compare without ASCII case sensitivity; the first matching entry wins and supplies the retained native spelling. An empty host path explicitly makes that binding unavailable, taking priority over later entries and default root mapping. A missing target also clears the usable path. An ordinary directory or unregistered file retains a usable path. Direct symlinks and special files reject the individual model. The mapping is a path conversion, not a containment check; retained `.`/`..` components receive ordinary host filesystem interpretation.

`image_extensions` explicitly supplies class1/flag0x10 registry extensions, without dots. Classification compares the native extension rather than probing every decoder. CEL/DGA use their specialized header/layer-family probe; TSF stays outside the image gate. For a registered generic file larger than0xA08, an EOF directory with the first five bytes `RETAS` and any slot id0xFF06 sets `layered`; that presence probe ignores resource offsets, lengths and key prefixes. A CEL/DGA family0x10040000 sets `layered` and can return before later layer bodies are parsed.

Bindings use the [thumbnail backend](model-thumbnail-contract.md) in this order:

1. Classification or source-file read failure retains a nonimage binding and usable path.
2. An image binding first reads generic FF07 or the first CEL/DGA preview key1. A thumbnail read error omits that model. A missing CEL/DGA key1 retains an image binding without a thumbnail.
3. A generic image with an absent or unsupported thumbnail tries the registered core source decoder and native fit/sampling. An ordinary generation failure retains the model and path while clearing `image` and `layered`.
4. Successful generation sets `generated` and retains the thumbnail. A read-only source or zero-sized result sets `write_suppressed`. Otherwise the loader atomically publishes FF07 into the source through the strict shared resource writer. Publication failure omits the model.

Length/resource errors and allocation failure abort the complete root operation rather than becoming per-model diagnostics. Cancellation also aborts. Source thumbnail writes and MN6 dirty state are independent.

Save serializes each retained model's usable native binding through the path arithmetic. Empty bindings write an empty path and flag0; usable bindings can become relative or absolute according to that contract. All category/child/model text uses native writer encoding. The primary MN6 and companion MNG use the root owner's sequential atomic publication and read-only behavior.

## Limits and CLI

MN6 and MNG data, model files, projected settings, staging and thumbnail work share cumulative storage and work counters. The `CelFolderBudget&` overload uses the caller's counters for both admission and the nested temporary load. Counts survive failure. Cancellation is polled during processing and before returning the owner. [Resource accounting](resource-accounting-contract.md)

Resource labels store up to 65,535 ASCII bytes. Prefix discovery inspects at most 65,536 bytes, allowing an early NUL to exclude an arbitrarily long suffix. Location and extension arrays and directory visits use signed counts. Extensions must contain printable ASCII without a dot, slash, backslash or colon. Host paths use the filesystem's limits. [Native model paths](cut-folder-model-path-contract.md) keep their own encoding and length rules.

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-load \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --model-location 'E:\first.tga' /work/reference/first.tga \
  --model-location 'E:\second.tga' /work/reference/second.tga \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-load`, `cut-root-save` and `cut-root-admit` require output `-`, an explicit `--model-root` and nine ordered `--mn6-label-hex` values. Load/save input is a metadata file; admit input is a directory. All three accept repeated `--model-location native-path host-path` and `--cf6-image-extension ext`. Empty shell arguments supply unavailable host mappings. Save loads first, then explicitly saves its bound metadata. Output `-` selects JSON and does not suppress source or metadata effects.

Load/save JSON includes the projected archive, bound metadata paths, dirty/suppression state, model binding flags/thumbnail dimensions and original-index failure diagnostics. Admission reports kind, selected path and ordinary load error. The caller must distinguish successful kind0 from an error using the error field and selected path.

## Evidence and ownership boundaries

Saved PaintMan6.6.0.0 x86 ASM `4CC610` (331795–331992) establishes admission; `4CBAB0` (330724–331730) establishes existing-root loading and MNG profile2. Category projection is `4C7D50`/`4C55A0`; conditional Length reading is saved rcwCmn ASM73750–73779. `4C7220`, `4C70E0`, `4A7E50`, `4A8840` and `4A9770` establish model fields, classification and failure layers. `607960`/`607E60` establish the FF06 presence probe, `43B6F0` the CEL layer probe, and `4C6A40` the companion search. `4FFA60` (417170–417349) establishes native coordinate-width selection. `paintman_cut_folder_root_load_contracts` exercises independent field/profile expectations, source writeback, malformed model omission, real CLI mappings, resource limits and cancellation.

The [raw archive codec](mn6-archive-contract.md), [new-root creation](cut-folder-root-contract.md), [CelFolder children](cel-folder-contract.md) and [MNG catalog](mng-catalog-contract.md) retain their own contracts. Loading here constructs a fresh owner. The [root reference manager](cut-folder-root-manager-contract.md) shares it across acquires, while [persistent children](cut-folder-children-contract.md) retain expanded CF06 owners. Catalog file execution, runtime Shell/alias providers and external image plugins are separate capabilities. Evidence consists of static original ASM and rebuilt headless behavior; original execution, Windows, UI, mouse and physical-pen behavior are outside that evidence.
