# Persistent CutFolder children

```cpp
struct CutFolderChildView {
    const std::filesystem::path& path;
    std::uint16_t flags;
    const CelFolder& owner;
};
void CutFolderRoot::expand_children(std::uint32_t mask = 0,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
void CutFolderRoot::expand_children(std::uint32_t mask,
    const MngCatalogOptions&, CelFolderBudget&, std::stop_token stop = {});
std::size_t CutFolderRoot::child_count(std::uint32_t mask = 0) const;
std::vector<CutFolderChildView> CutFolderRoot::child_folders(
    std::uint32_t mask = 0) const;
const std::vector<MngFolderFailure>& CutFolderRoot::child_failures() const;
void CutFolderRoot::clear_children(std::uint32_t mask = 0,
    std::stop_token stop = {});
```

The root owns four groups of heap-allocated child owners. Each child holds its admitted directory spelling, flags and a [CelFolder](cel-folder-contract.md). Expansion coordinates membership while retaining existing owners and their pending CF06 changes. [Root loading](cut-folder-root-load-contract.md) and creation leave these groups empty until explicit expansion.

`child_count()` sums the selected group lengths without allocation. `child_folders()` returns an owned vector of borrowed const views. The referenced path and CelFolder retain their addresses through sorting, new insertions and root moves. Pruning, clearing, successful Close, destruction or overwriting the owning root can invalidate them. The caller keeps the owner alive and externally synchronizes root, budget and filesystem access. C++ consumers use matching headers and library builds.

## Groups and discovery

For kind1, mask selection uses the low16 bits. Zero selects all groups; otherwise only bits1/2/4/8 participate. Thus `0x10000` selects all, while `0x100` and `0x10` select none. Views flatten selected groups in Layout, Key Animation, Inbetween, BG order.

| Group | Mask bit | Discovered directories | Initial flags |
| --- | --- | --- | --- |
| Layout | 1 | Exact direct `Layout` | `0x1001` |
| Key Animation | 4 | Visible direct directories inside exact `Key Animation` | `0x1004` |
| Inbetween | 8 | Visible direct directories inside exact `Inbetween` | `0x1008` |
| BG | 2 | Exact direct `BG` | `0x1002` |

Role names compare case-sensitively. Layout and BG open directly even when they contain directories; animation containers open their children rather than themselves. Unselected groups retain their membership.

Kind2 ignores the mask and uses only the Inbetween storage group. It enumerates visible direct directories except exact `-Key`. Any visible inner directory suppresses the outer candidate, including when all inner Open attempts fail. Inner candidates have flags`0x2018`; an outer without inner candidates has flags`0x2008`. A final basename exactly `Layout`/`-LO` adds bit1, and `BG`/`-BG` adds bit2, in both root kinds.

Other root kinds have no discovery route. A missing root directory returns before pruning and retains its cache. The portable adapter uses host iterator order, skips direct symlinks and hidden directories, and applies the existing Windows/macOS/POSIX hidden-file mapping. Reached child basenames use the bounded ASCII profile.

## Membership and pending state

Expansion first prunes selected owners whose stored paths no longer exist. Existing paths retain the owner even if they have become ordinary files. The modern implementation closes a missing owner before removing it; a failed Close retains that owner and later unprocessed owners for retry.

Candidate identity is local to a group. The portable adapter compares ASCII-folded generic host path spellings, with trailing host slashes removed. It retains spelling rather than canonicalizing file identity or resolving Shell aliases. Original Win32 equality removes trailing backslashes and uses case-insensitive narrow comparison; the portable conversion maps host delimiters explicitly.

A matching candidate reuses the first owner, retaining its flags, index and address. It performs no Open, CF06 read, directory refresh or registry reclassification. A new source image or external CF06 edit becomes visible only after clearing that child and expanding again. Kind2 can therefore retain a prior outer owner after inner directories are later added, alongside newly admitted inner owners.

New candidates call `CelFolder::open` with the supplied image extensions and shared budget. Missing CF06 publishes during Open. Existing CF06 refresh can leave a pending write. Ordinary Open errors skip that child and append a path/error diagnostic; they do not enable a kind2 outer fallback. The diagnostic vector describes the most recent reached expansion attempt; a missing-root early return and explicit clear retain it.

Root Save writes only root metadata. Root Close first saves dirty root metadata, then closes children in Layout, Key Animation, Inbetween, BG order and current within-group order; kind2 closes only its one group. A clean root and a read-only primary MN6 still close children, whose CF06 read-only handling is independent. Successful child Close precedes removal. On failure, completed removals remain completed and the failed/later owners remain available; the root becomes closed only after all required work succeeds. Explicit clear uses the same child ordering and retry rule for its selected groups. Destruction and move assignment perform no implicit I/O.

## Sorting and error boundaries

Successful kind1 expansion sorts all four groups, even when the mask selected none. Kind2 sorts its single group. Exact reserved basenames rank first in this order: Layout/`-LO`, BG/`-BG`, Key Animation/`-Key`, Inbetween, then ordinary names. Equal ranks use `MngCatalogOptions::compare_paths` when it returns an integer; `nullopt` or an absent provider selects ASCII basename comparison without case sensitivity. The provider must keep a consistent strict weak order and preserve files and root state.

Sorting uses private owned keys and publishes one group's permutation only after success. A failing group retains its prior order; earlier sorted groups remain published. Heap owners retain their identity. Reentrant expansion, clear, Save, metadata edits, Close and child-view snapshots reject during a child operation. Root moves made by a comparison provider are detected before publication; private keys remain valid while the operation unwinds. Object destruction during an active member call and unsynchronized concurrent access remain outside the caller's lifetime contract.

| Failure location | Cache effect |
| --- | --- |
| Settings/snapshot preparation | Existing cache retained |
| Prune | Completed removals retained; failed/later owners preserved |
| Ordinary new child Open | That child skipped, diagnostic appended |
| Ordinary directory enumeration/preparation | Selected groups explicitly closed/cleared, then error rethrown; unselected groups retained |
| Sorting | Failed group order/cache retained; earlier sorted groups retained |
| Cancellation, allocation failure or resource limit | Valid admitted owners retained; completed filesystem effects/removals stay completed |

Enumeration cleanup can itself fail during Close, retaining its unfinished owners and propagating that failure. This explicit retry behavior avoids the native destructor's write-during-unwind path. It is a modern safety policy. Native EH selection also distinguishes enumeration from prune and sorting; a single catch around the complete expansion would erase the wrong state.

## Bounds and CLI

One expansion shares its work and allocation counters with each new CelFolder Open. Lookup comparisons, visits, options and sort keys contribute to those totals. An explicit `CelFolderBudget&` carries consumption across expansions. Default calls start fresh counters. The totals are independent of resident memory. Prune and clear compact vectors linearly, including on failure. [Resource accounting](resource-accounting-contract.md)

Child and visit counts use the native signed count range. Host paths reject embedded NUL. Reached basenames reject separators, controls and `.` or `..`. Resource failures and cancellation propagate to the caller. Exact Windows Shell comparison requires its provider.

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-children \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --root-child-mask 4 --root-child-mask 4 \
  --root-child-clear-mask 4 --root-child-mask 4 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-children` accepts the root-load settings and output `-`. It loads once, executes the two action flags in argument order, then explicitly closes the root. With no action it expands mask0. Repeated expansion retains child owners; clear flushes and removes selected owners before later expansion. Root load/model-thumbnail effects still apply. Each stage reports the complete current child view, flags, pending state, fields70/74, entries and last expansion diagnostics. JSON is emitted only after final Close succeeds; earlier filesystem effects survive a later error.

The CLI checks folder visits, entry visits and the estimated JSON length for overflow. Action flags are local to this command. Sorting uses the portable ASCII fallback. The [root reference manager](cut-folder-root-manager-contract.md), catalog output and native Shell providers have separate entry points.

## Static evidence

Saved PaintMan6.6.0.0 x86 ASM `4CD890` (333800–334465) establishes expansion and group selection; `4CAC80` (329222–329317) establishes reuse; `4CAD60` (329317–329423) establishes existence pruning; `4CD740`/`4CCE40` establish flags and Open results. EH TryBlockMap2981869–2981875 covers enumeration states2–8/10–15; cleanup is `4C9CF0` (327669–327777). Root Save `4C9A00` is metadata-only; root destruction `4CB4D0` and child destruction `4CCD00` establish write order. `4C8960→4C6060→4A7950` establishes private-copy sorting, reserved ranks, Shell comparison and narrow fallback. Saved rcwCmn ASM60180–60240 and59080–59158 establish native path equality.

`paintman_cut_folder_root_children_contracts` checks independent role/mask/flag literals, stable identity and no rescan, failure-layer effects, write order/retry, shared admission, cancellation, sorting/provider reentry, moves and actual headless CLI publication. Static original evidence and rebuilt tests do not establish original execution, Windows, UI, mouse or physical-pen behavior.
