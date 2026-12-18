# Native Storage Optimize Contract

## 1. Scope & Ownership

Canonical CEL/DGA saving runs the native host-save Optimize step on every normal raster offscreen before it serializes that offscreen. Optimize deletes whole 256-by-256 tiles whose logical samples are empty for their depth. It never rewrites the bytes of a surviving tile, so hidden channels and physical padding outside the logical image survive in every tile that keeps at least one non-empty logical sample.

`Raster` owns its sparse tile map. `Document::save()` owns the canonical publication sequence: it freezes the live backing, optimizes a private candidate, writes and renames the file, and only then installs the optimized topology as the live document. `encode_offscreen()` is the pure form of the same step for a single raster and leaves its argument unchanged. ExactRaw byte export is a separate branch and does not optimize. Valid typed vector archives use the separate [canonical loading and saving contract](vector-canonical-save-contract.md); its writer-only masks and pool order are not installed into live vector state.

Stylos 1-bit main, trace and detail line planes can use eight times the page dimensions on each axis. A 3900 × 2000 drawing can therefore carry a 31,200 × 16,000 offscreen. The native reader validates physical tile extents, block count and compressed lengths, and allocates 8192 bytes per present tile. Missing tiles read as clear. Normal saves optimize only the logical samples of allocated tiles.

## 2. Data Layout & Memory

```cpp
struct Raster {
    // Native canonical-save Optimize. Tests logical samples only, preserves
    // survivor padding, and deletes whole tiles without rewriting backing.
    // Returns whether tile topology changed.
    bool optimize_storage();
    // Tool-local cleanup policy; intentionally different from Optimize.
    void prune_empty();
};
// Pure canonical host-save encoding, including native logical Optimize.
Bytes encode_offscreen(const Raster& image);

enum class SavePolicy { LegacyCanonical, ExactRaw };
void Document::save(const std::filesystem::path& destination,
                    SavePolicy policy = SavePolicy::LegacyCanonical);
```

`optimize_storage()` admits depths 1, 2, 8, 16, 24, 32, and 64. It first validates every tile key, backing pointer, and backing size, then erases tiles; a malformed later tile therefore throws before any tile is removed. A 24-bit raster whose color order is not 4, or a 32/64-bit raster whose color order is not 3, returns `false` without reinterpreting its bytes. Low-depth packing does not depend on the retained order byte.

A tile is kept when any logical sample inside the raster's width and height passes the keep test for its depth:

| Depth | Sample keeps the tile when |
|---|---|
| 1 | the logical bit is set |
| 2, full 256x256 tile | any backing byte has a bit in `0xAA` set (codes 2 and 3) |
| 2, partial edge tile | any logical 2-bit code is nonzero, including undefined code 1 |
| 8 | the logical byte is nonzero |
| 16 | byte 0 (alpha) is nonzero |
| 24 | any of the B, G, or R bytes is nonzero |
| 32 | byte 3 (alpha) is nonzero |
| 64 | either byte of the little-endian alpha WORD at offset 6 is nonzero |

Two consequences follow directly from these tests. A 24-bit tile filled with black `00 00 00` samples is deleted, while a white tile survives. Depth-2 code 1 counts as empty only on the full-tile branch.

## 3. Execution & State Machine

```text
Document::save(path, LegacyCanonical)
  -> finalize floating content (existing prelude)
  -> freeze live backing; optimize a private DocumentData candidate
  -> prepare output bytes, preview, live candidate, saved baseline, paths
  -> write temporary file; flush; close
  -> final guard: live generation and backing still match the frozen source
  -> rename / MoveFileEx over the destination
  -> install optimized live topology (no allocation)

allocation failure / stale source / filesystem error
  -> remove the temporary file; keep output and live topology unpublished
```

The private normalizer visits non-opaque raster planes of non-opaque layers and marks a plane `pixels_changed` when its topology changed, so the serializer rewrites that plane. Offscreen rewriting is gated by the plane's persistent raster family: a vector plane that happens to carry a `Raster` object keeps its vector-specific bytes instead of being reparsed or rewritten as an offscreen. The CEL writer compares each raster's metadata, topology, and backing against its archived section. An edited raster is rewritten even when the caller did not set `pixels_changed`; an unchanged surviving payload keeps its exact original section, and a rewritten offscreen keeps any following family extension and plane suffix. The CEL preview and the body are both produced from the normalized candidate, so a 24-bit black tile that Optimize removes is also absent from the preview.

The saved baseline owns its tile backing independently of the live tile aliases. Mutating a live alias after a save therefore invalidates later ExactRaw eligibility instead of silently changing the baseline.

ExactRaw saving is a byte export. It skips canonical decoded-source admission and installs no optimized candidate; before replacement it checks the document generation, original identity, original bytes, and eligibility. `write_file_atomic()` uses the same checked writer as canonical save, without the extra final guard.

## 4. Algorithms & Math

Optimize scans only logical rows and columns: for a tile at `(tx, ty)`, it visits `min(256, width - 256*tx)` columns and `min(256, height - 256*ty)` rows. It does not materialize missing tiles, does not clear padding, and does not touch the backing of survivors. Deleting a tile is the only mutation.

## 5. Limitations & Non-Goals

- Optimize applies to normal offscreen profiles. Specialty offscreens, high-depth external color-order normalization, and the DLL's raw Write export as an independent public API are outside this contract.
- Embedded texture images inside vector materials are serialized without host Optimize; their bytes are retained as stored.
- Canonical preparation accounts for decoded storage and validates serialized field sizes before writing. ExactRaw reuses original bytes after the eligibility checks above.
- Callers must serialize mutation of live tiles and backing aliases with saving. The source guards detect a stale source; they do not make concurrent data races supported.

Operation results and canonical output are different observations. GRAD and BFIL can report hidden RGB changes beneath zero alpha before saving, and Save then deletes a tile whose logical alpha is entirely zero. Ordinary thick transparent Shape and Polyline strokes leave live storage unchanged and remain clean no-ops; a later Save still normalizes that storage. Tool contracts describe the operation result; this contract describes what the file contains.

Static evidence: the host save routine `sub_63E790` calls Optimize unconditionally before Write; the per-depth DLL Optimize entries are `10562500`, `10562D50`, `105635D0`, `10563D80`, `10564520`, `10564FC0`, and `10568A20`; DLL Write `10561CD0` preserves surviving physical bytes. This evidence comes from PaintMan 6.6.0.0 / rcwCmn 6.5.8.0, the reconstruction target version; it is static, not an original runtime capture. The implementation surface is `src/canvas/raster/raster.cpp`, `src/canvas/raster/native_storage.hpp`, `src/io/cel/native_cel.cpp`, and `Document::save()` in `src/document/document.cpp`; behavior tests are in `tests/native_storage_contracts.cpp`.
