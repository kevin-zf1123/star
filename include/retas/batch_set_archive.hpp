#pragma once
#include "batch_set.hpp"
#include "consecutive_fill_archive.hpp"
#include "cut_folder.hpp"
#include "native_preference_host.hpp"

namespace retas {
// Machine-dependent constructor values are supplied explicitly; absent values
// remain absent. Known Output defaults (cel, empty cut name, list-kind WARN)
// are resolved by the field reader. The separate environment loader owns
// explicit Documents fallback and MNG catalog side effects.
struct NativeBatchSetDefaults {
    std::optional<std::string> open_folder, layer_name, output_path;
    std::optional<std::int32_t> number_kind, number;
};
// Global preference roots: leaves live below BatchSet/BatchListN/BatchItemN.
// Native loads omit absent directories, share one scan budget across the tree,
// and retain Input's reused path string and append-adjusted focus. All32 native
// factory kinds are admitted; OwnSetting0 resolves the corresponding global
// Filter owner. Unknown kinds reject explicitly.
BatchSet load_native_batch_set_preferences(const std::filesystem::path& preference_root,
                                           const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
// Explicit profiles retain raw ACP strings in BatchSet and defaults.
BatchSet load_native_batch_set_preferences(const std::filesystem::path&, const NativeBatchSetDefaults&, std::stop_token,
                                           NativePreferenceEncoding);
struct NativeBatchSetEnvironment {
    // Explicit host equivalent of SHGetFolderPathA(CSIDL_PERSONAL, CURRENT).
    // Only consulted on the missing/nonexistent stored Path branch.
    std::filesystem::path documents_directory;
    MngCatalogOptions catalog;
};
struct NativeBatchOutputCatalog {
    std::size_t list{}, item{};  // compacted returned collection indices
    bool used_documents{};
    MngOutputCatalog catalog;
};
struct NativeBatchSetResolved {
    BatchSet set;
    std::vector<NativeBatchOutputCatalog> outputs;
};
// Full Output-load filesystem step: absent wire Path first becomes empty,
// missing/nonexistent paths use Documents without scanning it. Existing files
// and directories scan for MNG; first catalog basename replaces CutFolderName.
// Directory scans reject caller symlink/reparse ancestors before CF06 writes;
// the protected macOS /tmp and /var aliases remain admitted.
// CF06 side effects publish per child; exceptions retain prior file writes.
NativeBatchSetResolved load_native_batch_set_environment(const std::filesystem::path& preference_root,
                                                         const NativeBatchSetEnvironment&,
                                                         const NativeBatchSetDefaults& defaults = {},
                                                         std::stop_token stop = {});
NativeBatchSetResolved load_native_batch_set_environment(const std::filesystem::path&, const NativeBatchSetEnvironment&,
                                                         const NativeBatchSetDefaults&, std::stop_token,
                                                         NativePreferenceEncoding);
// Native per-leaf Close: items, then their list, then the root. Unshadowed
// destination records and stale directories remain in place. Complete typed
// validation precedes writes; a later I/O/Close failure retains prior leaves.
// OpenFolder and all optional Output fields must be resolved before saving.
void save_native_batch_set_preferences(const std::filesystem::path& preference_root, const BatchSet&,
                                       std::stop_token stop = {});

void save_native_batch_set_preferences(const std::filesystem::path&, const BatchSet&, std::stop_token,
                                       NativePreferenceEncoding);

struct BatchSetFile {
    std::filesystem::path relative_path;
    Bytes bytes;
    bool operator==(const BatchSetFile&) const = default;
};
struct BatchSetSourceEntry {
    std::filesystem::path relative_path;
    std::uint64_t device{}, inode{}, size{}, modified_seconds{}, modified_nanoseconds{};
    bool directory{};
    std::uint64_t inode_high{};  // high word of the Windows 128-bit file ID; zero on POSIX
};
struct BatchSetArchive {
    BatchSet set;
    // Complete root-relative snapshot, including orphan/stale files and empty
    // directories. Symlinks and special files are outside this profile.
    std::vector<std::filesystem::path> directories;
    std::vector<BatchSetFile> files;
    // Read-time filesystem generation rejects stale same-root saves.
    std::filesystem::path source_directory;
    std::vector<BatchSetSourceEntry> source_entries;
};
// Exact BatchSet DIRECTORY, not a flat BFF/BFIL container. Native leaves are
// pref.pff; numbered keys/directories are1-based. Missing child directories
// leave absent ordinal slots, existing directory/missing leaf uses defaults.
// Signed counts<=0 produce no slots; unchanged ExactRaw retains the raw count.
// Raw unknown fields and unsupported text retain their bytes. The load ledger conservatively reserves PFF decoded payload,
// record metadata and typed projection memory before reading leaf bytes.
// Typed text maps single-space to empty; canonical edits require
// ASCII without NUL/CR (no codepage/DBCS claim). Input missing-path fields use
// deterministic empty entries, not the native reused-previous-string quirk.
BatchSetArchive load_batch_set_directory(const std::filesystem::path& root, std::stop_token stop = {});
// Pre-encode the entire candidate before publication. Preserves all loaded
// orphan/stale files. An existing destination must be the captured source root
// with unchanged filesystem generation; unrelated existing trees reject.
// On Windows and FreeBSD 15.1, same-parent directory renames preserve the original in
// a backup and attempt rollback if candidate publication fails; the root can
// briefly be absent. This is not a crash transaction or atomic exchange.
// On macOS and Linux a staged tree is atomically exchanged with the existing tree.
// this is a modern whole-tree policy, stronger than native per-leaf Close.
// Path ancestors/relative members reject symlinks and traversal (macOS's
// protected /tmp and /var aliases are admitted).
// The filesystem checks component and path lengths. Storage accounting uses
// native bytes. Named streams and ACLs are not captured.
// Missing slots describe absent directories; deletion uses count/vector edits, never converts
// a retained existing directory into an absent slot by deleting its files.
// Concurrent mutation of source/destination directories is unsupported.
// Cancellation before publication leaves the destination intact. Read-only
// cleanup targets reject before staging. macOS and FreeBSD check immutable
// and append-only flags. Normal cleanup removes the displaced tree.
// An exceptional cleanup failure is reported explicitly as published/not-published; it is never silently ignored.
// Nullopt typed optional fields omit pending writes and retain unshadowed old
// records; empty strings explicitly write native space. Orphan PFF bytes are
// opaque preserved files, not parsed item records.
void save_batch_set_directory(const std::filesystem::path& root, const BatchSetArchive&,
                              SavePolicy policy = SavePolicy::ExactRaw, std::stop_token stop = {});
}  // namespace retas
