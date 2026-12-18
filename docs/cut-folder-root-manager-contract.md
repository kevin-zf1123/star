# CutFolder root reference manager

```cpp
class CutFolderRootManager {
public:
    CutFolderRoot* acquire(const std::filesystem::path& metadata,
        const CutFolderRootLoadSettings&, std::stop_token stop = {});
    CutFolderRoot* acquire(const std::filesystem::path& metadata,
        const CutFolderRootLoadSettings&, CelFolderBudget&,
        std::stop_token stop = {});
    bool release(CutFolderRoot*&, std::stop_token stop = {});
    std::uint32_t references(const CutFolderRoot*) const noexcept;
    std::size_t size() const noexcept;
    void close(std::stop_token stop = {});
};
```

The manager owns an ordered vector of heap-allocated [CutFolder roots](cut-folder-root-load-contract.md). Each successful acquire grants one explicit reference and returns a stable borrowed pointer. Copying that pointer leaves the count unchanged. Callers balance successful acquires with releases, or explicitly close the manager when all borrowers have finished. They synchronize manager, root, budget and filesystem access.

Roots retain their addresses while the vector grows or other roots are removed. Borrowers may edit metadata, Save and operate on [persistent children](cut-folder-children-contract.md). They leave root moves, root Close and destruction to the manager. The manager is neither copyable nor movable. Its destructor releases memory without I/O; dirty root metadata and pending CF06 changes require explicit release or Close to publish.

## Acquire and identity

Acquire maps the requested metadata path to its absolute host spelling. Lookup scans entries in acquisition order and compares the request with each root's current `archive_path()`. The portable adapter folds ASCII case and removes trailing generic host slashes. It preserves `.`/`..` components and path spelling rather than canonicalizing file identity or resolving Shell aliases. This is the same host delimiter mapping used for child identity. Native RCFilePath equality instead removes trailing backslashes and uses narrow case-insensitive comparison.

A hit increments the count and returns the same root. It retains live metadata, model bindings, pending writes and child owners, bypassing the new load settings and root/model/child loading. The requested file can therefore be missing or corrupt after the first load. Path bounds, cancellation and lookup resource admission still apply before a reference is granted.

A miss uses the [existing-root loader](cut-folder-root-load-contract.md), then appends a new owner with count1. Container capacity is prepared before loading. Failure publishes no cache entry or new reference; already completed model-thumbnail source writes retain the loader's normal effects. Settings are validated and frozen by that loader only on a miss.

MNG loading binds a same-stem MN6 archive target. The manager permits duplicate targets and selects the first match:

| Call | Returned owner | References | Cached archive target |
| --- | --- | --- | --- |
| acquire `R/shot.mng` | A | A=1 | `R/shot.mn6` |
| acquire `R/shot.mng` again | B | A=1, B=1 | Both `R/shot.mn6` |
| acquire `R/shot.mn6` | A | A=2, B=1 | Unchanged |

The third call can succeed without an MN6 file. After A's last release, the same MN6 request can reach B. The manager neither combines roots by directory nor deduplicates their targets.

## Release and explicit shutdown

Release searches by root pointer identity. For a recognized reference with count greater than1, it decrements the count and clears that caller's pointer. At count1 it first calls root Close, which saves dirty root metadata and then closes children. Only successful Close removes the entry and clears the caller's pointer. The return value is true for either recognized release. A null or foreign live pointer returns false and remains unchanged.

Close failure preserves the entry, count1 and caller pointer for retry. Root Save and child removals that already succeeded remain completed. This is a modern safety policy: the native last release decrements to zero before destruction and cannot safely retry a throwing destructor. Passing a stale pointer after its final release, using an uncounted pointer copy as another reference, or accessing a root beyond the manager's lifetime violates the borrowing contract.

Manager Close processes entries in acquisition order, regardless of reference count. It removes each completed owner; on failure it retains the failed and later owners with their counts. Successful shutdown invalidates all outstanding borrowed pointers. The empty manager remains reusable for later acquires. Cancellation is checked before acquire, release and shutdown mutations and at nested loader/child processing points. A completed file publication or removal survives a later cancellation.

## Limits and headless command

Key conversion, lookup comparisons, allocation, vector growth and a root load on a cache miss share work and storage counters. The `CelFolderBudget&` overload carries consumption across calls. Default acquisition starts with fresh counters. Host paths reject embedded NUL. The root count and positive reference counts must fit signed 32-bit fields. [Resource accounting](resource-accounting-contract.md)

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-cache \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --root-cache-expand 0 1 \
  --root-cache-acquire /work/CUT/cut.mn6 \
  --root-cache-release 0 --root-cache-expand 1 1 \
  --root-cache-release 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-cache` accepts the root-load settings and output `-`. It acquires the input as lease0, then executes the three action flags in argument order. Every successful acquire appends a lease index, including hits. Release consumes a live lease; expand uses a live lease and its mask with the child options. Release of a missing or consumed CLI lease is an input error. Final manager Close publishes remaining owners.

JSON is buffered until final Close succeeds. Each stage reports action, lease index, stable session owner identity, remaining references for that lease, root count and child count. A released lease reports references0 and children0; other live leases can still refer to its owner. A new owner receives a new session identity after prior owners are removed. Earlier filesystem effects survive an error that suppresses JSON. Stage fields have fixed meanings independent of the size of the images and metadata. Child counts use the four group lengths without constructing borrowed views. One shared budget covers all acquire/load/expand actions. Other commands reject these action flags.

## Static evidence and boundaries

Saved PaintMan6.6.0.0 x86 ASM `4CCB90` (332331–332515) establishes ordered acquire, count increment, load-on-miss and failure propagation. `4C5050` (319263–319282) reads the cached MN6 target; MNG loading assigns it at330943–330965. `4CAF10→4CAE80` (329470–329568) establishes identity release and clearing the wrapper's root field. Saved rcwCmn ASM60180–60240 and59080–59158 establishes native equality.

The original `4A8690` browser wrapper first applies its type/existence gate and can run directory admission before manager lookup. This explicit-path manager covers the internal acquire/release behavior; its cache-hit guarantee does not describe that wrapper's earlier admission effects. Original atexit cleanup (`929650→4CAE40`,329436–329462) frees cache records without closing roots. Rebuild explicit shutdown and memory cleanup are modern ownership policies.

`paintman_cut_folder_root_manager_contracts` checks shared identity/state, ignored hit settings, duplicate MNG targets, first-match removal, pointer clearing, last-release publication, failure retry, shutdown order, budgets, cancellation, abandonment and actual headless CLI behavior. Catalog output execution, native Shell/alias providers and GUI routing retain independent scope. Evidence is static original ASM and rebuilt headless execution; original runtime, Windows, UI, mouse and physical-pen behavior are unverified.
