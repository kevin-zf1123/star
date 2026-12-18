# Whole-page transforms and GrayView commands

These headless commands expose two independent native workflows: changes to complete page geometry and changes to one companion plane's presentation flag. Their [Chinese mirror](zh/page-command-contract.zh.md) follows this contract. Dialogs, viewport controls and existing UI menu wiring are separate consumers.

## Whole-page transforms

`Document::transform_page(kind, stop, label)` implements kinds28/29/30/31 as horizontal mirror, vertical mirror, left quarter turn and right quarter turn. The core geometry, sparse samples, vector/material handling and inverse history are described in [Document geometry](document-geometry-contract.md#batch-page-transformations). The CLI accepts each spelling below on CEL/DGA input and output:

| Kind | CLI | Native spelling | Compatibility spelling |
| --- | --- | --- | --- |
| 28 | `mirror-horizontal` | `CEL_MIRRER_HORZ` | `MIRROR_H` |
| 29 | `mirror-vertical` | `CEL_MIRRER_VERT` | `MIRROR_V` |
| 30 | `rotate-left` | `CEL_ROTATE_LEFT` | `ROTATE_LEFT` |
| 31 | `rotate-right` | `CEL_ROTATE_RIGHT` | `ROTATE_RIGHT` |

```sh
paintman_process input.cel output.dga CEL_ROTATE_LEFT
```

The command has no target-specific options. It transforms every admitted root, including hidden roots, through the existing native family workers; no current layer or plane is required. Rotation exchanges page dimensions. Source depth, channel bits, owner geometry, Frame/Text rules and vector materials retain their worker contracts. This is distinct from TRNS, which captures and transforms floating selection content.

The worker settles existing floating content, records selection plus inverse page geometry, and publishes the complete candidate atomically. An unsupported later root, cancellation or preparation error leaves the live document unpublished. The CLI completes transformation and encoding before atomic file replacement. JSON reports the accepted operation spelling, final width/height and `history_recorded`. The existing UI's raster-only menu loop is not the consumer used by these CLI aliases.

## GrayView query and cached execution

```cpp
#include "retas/gray_view.hpp"

GrayViewQuery query_gray_view(const DocumentData&) noexcept;
bool Document::execute_gray_view(std::uint32_t token);
```

`GrayViewQuery` returns native state1 (enabled),5 (enabled and checked) or2 (disabled), the next execution token, and optional layer/plane indices. It finds the first exact `0x11001000` owner, then that owner's first Line `0x11110001` and Color `0x12100001` companions. It uses the owner's current-plane index, independently of the document's current layer, owner visibility/lock/selection and child selection markers.

Let L/C denote those companions. Selection is evaluated in this order:

| Condition | Target |
| --- | --- |
| current equals L | C |
| otherwise current equals C | L |
| otherwise L exists | L |
| otherwise | C |

Pointer equality includes null: a missing L and null current take the first branch. A missing target disables the command. An empty first matching owner does not fall through to another owner. The typed rebuild also disables opaque owners or opaque target planes.

| Target | Current flags[1] | Query state | Token | Execute value |
| --- | --- | --- | --- | --- |
| Line | 0 | 1 | `0x101` | `0x100` |
| Line | any nonzero | 5 | `0x201` | 0 |
| Color | 0 | 1 | `0x102` | `0x100` |
| Color | any nonzero | 5 | `0x202` | 0 |

Execution accepts these four tokens and disabled token0. It resolves the first matching owner/companion again and uses the cached token without recomputing the query. A changed current-plane index therefore does not redirect an already accepted token. Missing/opaque targets safely produce no change. Other tokens reject. A successful target write advances document generation even when its value is already equal; the returned bool reports whether the value changed.

GrayView replaces the complete `Common.flags[1]` integer. Native `CPlane+0x28` uses this serialized field:0 is hidden, while1 and`0x100` enter the same ordinary rendering branch. There is no luma conversion or pixel rewrite. The operation preserves current indices, selection, ordinary floating payload, dirty counters, visibility dirty latches and both history directions. Existing exclusive Text/Frame/Vanishing/FloatingTransform sessions reject execution through the normal Document ownership gate; an ordinary pending floating selection is not settled.

The flag is serializable even though this command does not mark the document modified. It can invalidate ExactRaw eligibility. An explicit CEL/DGA save persists the new value; a close policy based only on dirty state may leave it unsaved. Native raster-content history retains later presentation changes when replayed.

## GrayView CLI

```sh
paintman_process input.cel output.cel gray-view
paintman_process input.cel output.cel CEL_GRAYVIEW
```

The CLI performs one query, executes its token and explicitly writes CEL/DGA. It does not require a target option or use dirty state to suppress saving. JSON reports `operation`, `query_state`, `token` as a decimal integer, `changed`, `modified` and `history_recorded`. A disabled query saves an unchanged candidate and reports `changed=false`.

## Evidence and validation boundaries

PaintMan6.6.0.0 x86 static routing establishes whole-page public IDs40208–40211, local1007–1010, wrappers `4427F0/442960`, all-root workers `43D1D0/43D4A0`, and `[Select,DocModify]` history. These differ from the TRNS commands at local9016–9019. The existing geometry backend evidence supplies numerical and family rules.

GrayView public40094/local6021 uses `47BDE0` query and `47C050` execute (PaintMan Win32202160–202510). Native Common read/write at868809–868828 and868895–868914 binds the flags[1] field. The ordinary raster renderer at950927–950936 and Grad owner at917234–917240 consume its truth value without interpreting`0x100` as a grayscale transform.

Focused tests cover the query table, null and duplicate companions, cached tokens, native flag persistence, actual composition, dirty/redo behavior, modal/opaque rejection and the real CLI. Page CLI tests cover all seven depths, four native directions, hidden roots, missing current targets, all aliases, DGA output and late unsupported-root rejection. Existing page core tests cover inverse history, sparse allocation, Frame/Text and vector/material geometry. Validation is reconstructed macOS headless code against static evidence; original execution, UI/UX, Windows, physical pens and mouse control remain unrun. The [TRNS public command adapter](transform-command-contract.md) has its own query, session and CLI contract. [Fit Camera Frame](fit-camera-frame-contract.md) defines its separate page-fitting workflow. [Paper Setting](paper-setting-contract.md) defines the composed canvas/resolution/placement and backup workflow. [Move Plane](move-plane-contract.md) defines its separate selection transfer and raster history workflow.
