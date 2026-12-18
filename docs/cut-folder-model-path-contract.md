# CutFolder model paths

```cpp
struct CutFolderModelPath {
    Bytes image_path;
    std::int32_t relative_path_flag;
};
std::string load_cut_folder_model_path(
    std::string_view root, std::span<const std::uint8_t> wire_path,
    std::int32_t relative_path_flag, std::stop_token stop = {});
CutFolderModelPath save_cut_folder_model_path(
    std::string_view root, std::string_view bound_path,
    std::stop_token stop = {});
```

These functions transport a model's archive path and flag through the recovered native ASCII path arithmetic. Strings describe Win32 spellings independently of the host operating system. The caller supplies the root and the usable binding path; an empty binding serializes an empty path and flag0. The functions own their results, share no mutable state and perform no filesystem or image access.

## Loading references

Loading first applies the native ASCII RCArchive string reader, including its C-prefix and CR handling. An empty result returns immediately. Flag0 copies that runtime path. Every other signed flag converts the colon spelling and runs `RemakePath` against the supplied root.

Colon conversion replaces each colon with a backslash, except a colon at index1 is retained when the next byte is also a colon. Thus `C::foo` becomes `C:\foo`, while `C:foo` becomes `C\foo` and is subsequently appended to the root. An input with byte1 equal to `:` after conversion, or beginning with two backslashes, bypasses root joining.

For a joined reference, `RemakePath` copies the root's original stored spelling into its working path. A delimiter-only reference therefore retains the root's trailing backslashes. Each leading `..\` removes one parent through the recovered `GetFolderPath` rule. Nonempty components append with one delimiter after removing the base's trailing backslashes; empty components have no effect. Internal `.` and `..` components remain literal. There is no general path canonicalization.

For root `C:\CUT\sub`, the following are independent static examples:

| Wire path | Flag | Runtime path |
| --- | --- | --- |
| `C::foo` | 0 | `C::foo` |
| `C::foo` | 1 | `C:\foo` |
| `C:foo` | 1 | `C:\CUT\sub\C\foo` |
| `..:leaf` | -7 | `C:\CUT\leaf` |
| `a:..:b` | 1 | `C:\CUT\sub\a\..\b` |
| `:a::b:` | 1 | `C:\CUT\sub\a\b` |

## Saving references

Saving takes each input's first-NUL prefix and obtains its stored full-path spelling. This operation removes trailing backslashes from ordinary non-root paths; it does not call the host's absolute-path or canonicalization functions.

The native gate searches the complete target spelling for the root as a case-insensitive substring at any byte position. A miss writes the target and flag0. A hit calls `MakeRelativePath`, converts all backslashes in its result to colons, and writes flag1. The caller ignores the native helper's success result, so an absolute fallback also receives flag1.

`MakeRelativePath` removes trailing backslashes from both inputs. Its first byte comparison is case-sensitive. A mismatch returns the complete target. Ordinary drive paths then compare from index3 without case sensitivity. An exact match produces an empty reference; a child beginning at a delimiter produces its tail. Other matches count the remaining base delimiters and prepend `..\` components before the target tail. A base ending inside a target component still contributes one parent. For ordinary UNC paths, a matching server is established before the remaining comparison.

| Root | Bound path | Wire path | Flag |
| --- | --- | --- | --- |
| `C:\Root` | empty | empty | 0 |
| `C:\Root` | `C:\Root` | empty | 1 |
| `C:\Root` | `C:\Root\a.bmp` | `a.bmp` | 1 |
| `C:\Root` | `C:\Rooted\a.bmp` | `..:Rooted:a.bmp` | 1 |
| `C:\Root` | `c:\root\a.bmp` | `c::root:a.bmp` | 1 |
| `C:\Root` | `D:\Other\a.bmp` | `D:\Other\a.bmp` | 0 |
| `C:\Root` | `D:\Else\C:\Rooted` | `D::Else:C::Rooted` | 1 |

These are string transformations. The substring gate does not establish containment, authorize access or assert that a path exists. Shell binding and the host filesystem remain separate owners.

## CLI and publication

```sh
paintman_process cut.mn6 - mn6-model-paths --model-root 'C:\CUT'
paintman_process cut.mn6 output.mn6 mn6-model-repath \
  --model-root 'C:\CUT' \
  --model-bound-path 0 'C:\CUT\models\reference.bmp' \
  --model-bound-path 1 ''
```

`mn6-model-paths` loads a regular CT06 file and prepares all resolved model paths before emitting JSON. `mn6-model-repath` applies explicit index/path actions to a private archive candidate. Repeated actions at one index take their last value. Empty bindings write an empty path and flag0. A failed action retains the existing output file; successful publication uses the shared atomic file writer.

Repath replaces only the requested models' path and flag. All other raw fields, floating bits, strings and suffixes retain the [MN6 transport contract](mn6-archive-contract.md). This operation does not perform the full native archive projection or regenerate model state from image bindings.

## Bounds and evidence

Input byte strings admit65535 bytes before projection. Reached runtime paths admit259 printable ASCII bytes and use backslash delimiters; path components admit255 bytes. Forward slashes and control bytes reject. Projection uses a checked cumulative work counter. Cancellation rejects before publishing any result or file.

Relative calculation admits ordinary non-root drive paths and ordinary UNC server/share paths. The native helper removes a drive root's trailing delimiter before its index3 comparison, exposing an uninitialized-buffer domain; this implementation rejects that domain. Saving rejects UNC spellings with trailing backslashes because the imported legacy root classification remains outside this profile. Load preserves the working root and can pass absolute references through verbatim, including trailing delimiters. Device/Shell/DBCS behavior and host path resolution are separate from this bounded arithmetic.

Saved PaintMan6.6.0.0 x86 ASM `4C7220` (322945–323164) supplies the model load/save path branches. Saved rcwCmn ASM establishes colon conversion58961–59074, trailing delimiter removal59080–59158, folder extraction60495–60547, stored full paths60691–60737, relative paths61604–62034, append62493–62595 and remake64862–65086. The helper argument order is output/root/image; its absolute fallback is the image path. `paintman_cut_folder_model_path_contracts` checks independent literal paths, case and delimiter edges, size/cancellation boundaries and actual CT06 CLI publication.

The [model thumbnail backend](model-thumbnail-contract.md) owns FF07/CEL preview reads, generation and explicit publication. The [existing-root loader](cut-folder-root-load-contract.md) connects this arithmetic to MN6-priority admission, category projection, portable image bindings and automatic source-thumbnail publication. [Persistent children](cut-folder-children-contract.md) retain CF06 owners; the [root reference manager](cut-folder-root-manager-contract.md) shares loaded roots. Catalog execution and runtime Shell/alias providers remain separate capabilities. This evidence consists of static original ASM and rebuilt headless behavior; original execution, Windows, UI, mouse and physical-pen validation are unrun.
