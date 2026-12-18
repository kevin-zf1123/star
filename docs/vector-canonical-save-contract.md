# Vector canonical loading and saving

CEL/DGA document loading reconstructs native runtime values once. Canonical saving serializes those live values through the native field masks and pool traversal order. The standalone typed archive codecs remain lossless transports; they preserve raw values when called on an independently supplied `Layer`.

```cpp
DocumentData decode_cel(std::span<const std::uint8_t> bytes);
Bytes encode_cel(const DocumentData&, SavePolicy = SavePolicy::LegacyCanonical,
                 bool unchanged = false);
void Document::save(const std::filesystem::path&,
                    SavePolicy = SavePolicy::LegacyCanonical);
```

The supported typed owner envelopes are Line221, Vert-Line244, Temp20000200, Paint212, Select208, Ruler40004000 and Shape40002000. Rendering and editing have their own admission domains. A valid archive outside a rendering certificate can still receive canonical field serialization while retaining its old preview.

## Document loading

`decode_cel` retains the complete input in `DocumentData::original`. Before creating `original_content`, it applies these load-only rules to each valid typed vector owner:

| Runtime field | Load result |
|---|---|
| Each pool's high-water marker H | Maximum active packed ID, or -1 for an empty pool |
| First width node of each SC | Parameter bits `0x00000000` |
| Last width node of each SC | Parameter bits `0x3f800000` |
| Common.position unit -2 | Constructor default -1 |
| Common.position reference not greater than zero | Constructor default +0 |

H reconstruction covers six base pools, the six Paint pools and the Ruler/Shape extension pool. It enumerates all active records, including unowned records. The serialized header reserves native pages; it is not the loaded allocator's H.

The width writes occur in first-then-last order, so a single-node chain finishes at parameter 1. Interior and unowned width nodes retain their bits; scale values and unrelated floating-point fields are untouched. Common.position uses the native Length setter: value bits are retained, positive infinity is a valid reference, and cached x/y are not recalculated. The rule applies to owner, ordinary child and separate Border Common records, not to BaseInfo Length fields.

An ordinary Stylos drawing or correction owner loads its model curves before its lines. The saved MC parent must be negative or refer to an existing LC. When exactly one LC claims the model, loading its member list sets the live parent to that LC, including when the earlier field named another live line. Normal save writes that index. An unchanged document saved with `ExactRaw` retains the original four bytes. Competing LC owners and inconsistent SC parents still fail the typed ownership check. Win32 performs the assignment in `595500` and Mac i386 in `11A570`. [Archive tests](../tests/vector_geometry_contracts.cpp)

A complete owner conversion succeeds before replacing its runtime `specific`. High flags, unclaimed negative pointer sentinels, record order and suffixes remain live at this stage. An unsupported typed envelope retains its original payload. The resulting `original_content` describes the loaded runtime state, while `original` still contains the exact input bytes.

## Canonical serialization

The writer decodes and normalizes a private archive. It does not install writer-only changes into the live document.

| Field | Serialized value |
|---|---|
| MC, Face, Gradation, Texture, Shape flags | `flags & 0x0000ffff` |
| Ruler flags | `flags & 0x00f0ffff` |
| Negative nullable pointer index | -1 |
| Null tagged MC target | Kind 0 and index -1 |
| Nonnull embedded-Region target | Kind 1 and unchanged index |
| Pool records | Ascending packed ID |

Nullable normalization covers Vertex adjacency, SC endpoints/parent, MC Line/targets/CrossPoints, Loop Region, Region Face nodes, Face Region/material, material Face nodes and extension Line/Region pointers. Intrusive member order, repeated nullable nodes, LC selectors and all non-pointer scalar fields retain their meaning and order. Each record's suffix follows its identity during pool sorting. Border is serialized separately from the ordinary one-based child ordinal sequence.

The writer uses current H, with an explicit `runtime_vector_high_water` lane overriding its archived counterpart. Ruler uses base lanes 0–5 and extension lane 6; Paint/Select/Shape use the twelve base/Face lanes. Shape's extension H is maintained in its effective archive. Release uses the native allocator cursor rule: releasing H lowers it only in the cursor-lowering branch. Saving does not compact a sparse live allocator or repeat any load-only width/Length operation.

For example, a live pool can have active IDs `{0}` and H=64 after releasing slot 64 while a lower hole remains. Save writes 64. Reopening reconstructs H=0; the next save writes 0. Byte stability is expected after that loaded state is canonicalized, not between an arbitrary live allocator and its first reload.

For a Shape with one solid Face, an unowned GradNode at ID 0 with H=0, and no Gradation, three consecutive two-stop GRAD assignments to that Face leave GradNode IDs `{0,1,2}` with live H=4. Canonical Save writes H=4; reopening reconstructs H=2 while preserving the gradient records and rendered pixels. ExactRaw on that reopened document retains the original H=4 file.

Texture image framing, compression, tile presence, physical padding and raw RCString bytes remain unchanged. Host raster Optimize does not apply to an embedded Texture image. NaN payloads, signed zero, cached bounds, CrossPoint words, Color64 and angle bits are retained except for the documented load-only width and Length fields above. Geometry is not recomputed by this writer.

## Save publication and ExactRaw

`encode_cel` leaves its input unchanged. `Document::save` still installs the private normal-raster Optimize result after successful file replacement, as described in the [native storage contract](native-storage-contract.md). Live vector high flags and non-solid Face latent colors survive Save. The saved baseline keeps live fields and points `original` at the newly serialized file.

`ExactRaw` returns those retained bytes directly. It bypasses typed normalization and preview generation. Eligibility compares effective serialized H values: adding a hint equal to the current header does not change content, while changing a consumed H value does. H lanes unused by the owner's writer are ignored. A successful canonical Save followed by ExactRaw therefore reproduces the saved file even though its vector flags differ from the still-live flags.

## Unsupported payloads and resources

Typed normalization validates section widths, signed pool counts, references and record framing. Unsupported or malformed typed owners retain their original payload. An invalid inactive material leaf keeps its bytes while surrounding valid fields can be written canonically. Allocation and conversion failures propagate before partial normalization can be published. See [resource accounting](resource-accounting-contract.md).

Keeping an unsupported payload transportable does not guarantee that whole-document canonical preview generation is admissible. Its existing rendering and resource checks remain independent. ExactRaw does not require those checks. Source mutation during `Document::save` and filesystem failures retain the existing guarded publication behavior.

Opaque suffix preservation, immutable raw file retention and whole-child safety corrections in [Paint history](vector-paint-history-contract.md) are reconstruction policies. They are not claims that native Save preserves every original byte.

## Stylos drawing saves

Win32 `620290` and Mac i386 `337A0` read the six serialized pool limits as page reservations. The record-body functions are `620950` and `2CA00`. Win32 activates each stored ID before reading its payload. Its six activation functions in wire order are `5A1400` (vertex), `5A1480` (width node), `59A600` (subcurve), `595D70` (model), `59A710` (crosspoint) and `59D1B0` (line). On Mac, `2CA00` sets the occupied-slot bits inline. The next save writes the live pool limits. A live limit can exceed the greatest occupied slot after an Undo.

On the 126 drawings in production cut `nd3_s04_c018_CU_X.001`, 74 Win32 open/save files matched the supplied files in full. Of the other 52, 40 changed only pool limits, seven changed only marked-plane flags, and five changed both. The 45 drawings with pool changes lowered 125 of the 786 limit words in 131 vector owners. The largest change was the vertex limit of `E0005.dga`, from 12952 to 7826. The raw bodies and order of all 2,724,436 vector records were preserved. All original preview sections remained byte-identical with matching v5 settings, minimum line width enabled and compression level 6. The rebuild's main-window Open and Save produced all 126 Win32 files byte for byte.

Marks are initialized when the drawing enters the workspace. For each collection the saved current member becomes marked, preceding members lose their marks, and later marks survive. This affected 48 child-plane flags across twelve drawings in the cut. For a separate input with planes 7–10 marked, opening with plane 8 current produced marks 8–10. With plane 6 current, the resulting marks were 6–10. A storage-only read/save retains the serialized marks.

On `A0001.dga`, two new straight lines used vertex IDs 15062–15065, subcurve IDs 14398 and 14399, model IDs 2042 and 2044, and line IDs 1090 and 1092. The first line filled an internal hole. The second raised the line limit from 1091 to 1092. Two Undos removed both new lines while the live limit remained 1092. Reopening that saved drawing reconstructed 1091. Both edits, both Undos, both Redos and the reopened save matched the corresponding complete Win32 files.

Canonical DGA save passes the selected compression level to the previews. The raster-plane serializer supplies `-1` (zlib default) to its offscreen writer on Win32 (`62C5B0`) and Mac i386 (`1A6F80`). It re-encodes the backing even when the loaded raster was compressed at another level. Tests on the cut also covered v5 conversion in both directions, preview compression levels 1 and 9, a blank v5 page, and the minimum-width switch. Shadow image and matte payloads and a drawing's 1-bit Detail payload matched their Win32 counterparts. Plane-specific bytes following the offscreen are retained. [Storage tests](../tests/native_storage_contracts.cpp)

A public floating-selection move on a Ruler owner preserves its three translated origins through save and reopen. Moving by (3, 1) pixels adds (48, 16) raw units at matching DPI. Undoing the writeback and the capture restores the source file. Replaying both steps reproduces the moved file in CEL and DGA containers. [Selection target tests](../tests/selection_target_contracts.cpp)

## Static evidence and checks

The recovered writer anchors are MC `59FF00`, Face `598A70`, Gradation `59AE20`, Texture `5AB120`, Ruler `5A3930`, Shape `5A8950`, nullable pointer writers `5A13C0`/`5992D0`, and pool enumeration `632B00`/`633830`. Pool loading uses header reservation `632440` and record activation `5A8490`; SC load normalization is in `5A6C70`. rcwCmn Length construction, read/set and raw write are distinct routines.

`vector_canonical_save_contracts` checks independently framed files, seven owner families, flag masks, sparse pool order, pointer occurrences, load/live separation, singleton width, extension releases, raw Texture bytes, unsupported transport, immutable Save and ExactRaw. Codec, storage, history, floating capture and CLI tests cover the affected consumers. The seven-family fixture checks use static evidence and local headless execution. The drawing cases above additionally use the Win32 original and the rebuild’s main-window save path.
