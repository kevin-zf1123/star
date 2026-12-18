# Floating Transform commands

The public Transform command adapter maps PaintMan's four selection-transform commands onto the document-owned `FloatingTransformSession`. It preserves the distinction between command recognition, local query state, capture outcome and accepted history. The [Chinese mirror](zh/transform-command-contract.zh.md) follows this contract; payload admission and replay remain governed by the [floating transform contract](floating-transform-contract.md).

## API and command identities

Declarations live in `retas/floating_transform.hpp` and `retas/document.hpp`:

```cpp
std::optional<FloatingTransformCommand>
floating_transform_command(std::string_view name) noexcept;
int query_floating_transform_command(const Document&) noexcept;
FloatingTransformCommandResult Document::execute_floating_transform_command(
    FloatingTransformCommand command, std::uint64_t origin = 0,
    std::stop_token stop = {});
```

| Public ID | Native name | CLI alias | Local ID / operation flag |
| --- | --- | --- | --- |
| 40084 | `EDIT_TRANSFORM_SCALING` | `transform-scale` | 9016 / 2 |
| 40085 | `EDIT_TRANSFORM_ROTATE` | `transform-rotate` | 9017 / 4 |
| 40087 | `EDIT_TRANSFORM_REVERSE_H` | `transform-reverse-horizontal` | 9018 / `0x10` |
| 40082 | `EDIT_TRANSFORM_REVERSE_V` | `transform-reverse-vertical` | 9019 / `0x20` |

The local CELW query returns 1 (enabled) when either region-selection state is nonzero or the vector-indication latch is set, and the current plane's opacity mode is not 4. It returns 2 (disabled) otherwise. Missing or opaque current owners/planes safely disable the rebuilt query. The query examines selection and current-plane state, independently of pixel availability and capture-profile support. Existing floating content alone does not bypass the selection query gate.

Execution dispatches a recognized command independently of its query result. A normal return has `handled=true`, including `NoSelection`, `NoUsablePayload` and the rebuilt `Unsupported` profile result. An unknown enum returns `handled=false` without mutation. Exceptions propagate. `begin` is present only for fresh capture; `session_active` describes the returned state. `state_changed` compares document generations across dispatch. `outcome` reports acceptance, content change and public history, while `records` counts retained local transform records, including the initial record. Callers must inspect these separate fields to determine what work completed.

## Session transitions

Fresh Scale and Rotate begin a session in the requested mode and retain the caller's `origin`. Explicit preview/release calls prepare work; Accept publishes one compound history group, and Cancel restores the capture. Fresh horizontal or vertical Reverse begins, releases one reversal and accepts immediately.

With an active session, the same Scale/Rotate mode returns immediately and preserves pending numerical preview, generations and records. A different mode or either Reverse command reconstructs axis-aligned corners from the last released live bounds plus delta. It discards the pending numerical packet without releasing it, retains the last released pivot, and resets angle and scale-crossing bits. A mode change appends no record. An active Reverse appends one reversal and preserves the prior Scale/Rotate mode and active session; it waits for an explicit Accept or Cancel.

For example, a two-pixel released payload with an unreleased double-width preview remains two pixels wide after Reverse. It gains one reversal record. Selecting the current Scale mode instead preserves that double-width preview. These command transitions differ from the direct packet-oriented `switch_floating_transform_operation` and `reverse_floating_transform` APIs, which retain their existing contracts.

Known commands reject while Begin is preparing, including synchronous allocation-callback reentry. Mode changes and active reversals prepare and validate a private candidate before publishing it. Allocation failure, stale ownership or cancellation leaves that operation unpublished. Fresh Reverse is a sequence of Begin, Reverse and Accept: once Begin succeeds, a later failure can leave an active session for retry or Cancel. It does not roll back the entire command automatically. A completed `NoUsablePayload` capture preserves its existing source-cut/indication-tail semantics and creates no session or history.

## CLI

Both native names and aliases accept CEL/DGA input and output:

```sh
paintman_process input.cel output.cel EDIT_TRANSFORM_REVERSE_H --selection-all
paintman_process input.cel output.dga transform-scale --selection 1 1 2 2 --transform-scale 2 2 1 1
paintman_process input.cel output.cel EDIT_TRANSFORM_ROTATE --selection-all --transform-rotate 90 1 1
```

Scale/Rotate requires at least one explicit ordered `--transform-scale`, `--transform-rotate` or `--transform-reverse` step. Each step dispatches its command before releasing its numerical packet, so mode changes use the rebuilt released corners. Consecutive rotation steps accumulate signed int32 degrees; a scale or reverse step starts a new rotation run. Scale factors are finite and positive. The CLI accepts once after all steps. Reverse commands execute their one reversal immediately and reject additional transform steps.

`--selection x y width height` and `--selection-all` create the selection carrier. Without either option, the command reports its normal `NoSelection` result. Optional `--layer`/`--plane` selects the current target while retaining other marked sources. With neither target option, persisted current indices and source marks remain unchanged. Unsupported capture profiles are CLI errors. An accepted operation, `NoSelection` or `NoUsablePayload` is encoded before atomic output replacement; failures preserve existing output. Separate input files remain unchanged. Saving a `NoUsablePayload` result may persist its completed capture cut.

JSON reports `operation`, `handled`, `query_state`, `begin`, `state_changed`, `changed`, `history` and `records`. `state_changed` describes the initial command dispatch; `changed` and `history` describe the final Accept when present. The generic `transform` operation remains a separate explicit-release workflow.

## Scope and evidence

Admission remains local General, normal, same-DPI 32/64-bit raster payloads. The adapter adds no foreign, vector, ruler, mixed-DPI or topology support. The Qt controller supplies the numeric dialog, independent pivot dragging and view-coordinate lowering for these four commands. Original Windows execution remains unverified. The last-released pivot policy applies to this headless numerical-preview interface; it does not model the native independent pivot-drag producer. Whole-page MIRROR/ROTATE commands use a separate [page command contract](page-command-contract.md).

Static PaintMan 6.6.0.0 x86 evidence is in the Transform backend analysis and PaintMan disassembly: `40B400` public dispatch, `45B242`/`43B280` local query, `465200` command lifecycle, `617550` released-corner reconstruction, `617FD0` helper snapshot, `61A810` reversal, `5771C0`/`573EC0` mode restoration and `61C6F0` acceptance. Native `617550` writes service corners only; independent pivot drag writes the service pivot through `453B80`.

Focused tests exercise query/Handled separation, session transitions, literal 32/64-bit reversal pixels, selection boundaries, Undo/Redo, preparing-state reentry, allocation-failure recovery and actual native/friendly CLI aliases. Existing transform core and CLI tests cover payload kernels and history. This is reconstructed macOS headless validation against static evidence, without original runtime, UI, Windows, physical pen or mouse-control validation.
