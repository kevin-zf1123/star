#pragma once
#include "retas/capacity.hpp"
#include "consecutive_fill.hpp"
#include "batch_operation.hpp"
#include "cut_folder.hpp"
#include "batch_image_codec.hpp"
#include "cel_sequence.hpp"
#include "native_preference_host.hpp"
#include <map>
#include <chrono>
#include <filesystem>
#include <variant>

namespace retas {
struct BatchInputItem {
    BatchItemCommon common;
    // Focus fields are persisted wire values; native append can adjust its
    // runtime focus. Explicit file execution ignores these presentation fields.
    std::int32_t source_kind{2}, focus_file{}, focus_folder{}, focus_file_top{}, focus_folder_top{}, adf_flag{};
    std::vector<std::string> files, folders;
    bool operator==(const BatchInputItem&) const = default;
};
struct BatchOutputItem {
    BatchItemCommon common;
    std::int32_t source_kind{2}, divide_flag{}, wait_time{};
    // The raw archive uses optionals for wire presence. The native preference
    // reader fills known defaults and explicitly supplied machine values.
    // Native Extension="cel", CutFolderName="", WARN depends on list kind;
    // LayerName/Path/Number/NumberKind depend on machine/preferences. Output2
    // consumes none of these fields. Nullopt omits pending writes and retains
    // an old unshadowed record; empty strings explicitly write native space.
    std::optional<std::string> layer_name, path, extension, cut_folder_name;
    std::optional<std::int32_t> number_kind, warn, number;
    bool operator==(const BatchOutputItem&) const = default;
};
using BatchItemValue =
    std::variant<std::monostate, BatchInputItem, BatchOutputItem, ConsecutiveFillItem, BatchOperationItem>;
struct BatchItemSlot {
    std::int32_t kind{};
    bool present{true};  // existing directory without pref.pff is present
    std::int32_t unknown_selected{1}, unknown_show_dialog{};
    BatchItemValue value;
    bool operator==(const BatchItemSlot&) const = default;
};
struct BatchList {
    std::string name;
    std::int32_t focus{-1};
    std::vector<BatchItemSlot> items;
    bool operator==(const BatchList&) const = default;
};
struct BatchListSlot {
    std::int32_t kind{};
    std::optional<BatchList> list;
    bool operator==(const BatchListSlot&) const = default;
};
struct BatchSet {
    // OpenFolder is not a persisted selected-list index. Its native default
    // is machine-dependent; the raw archive retains absence, while the native
    // preference reader can receive an explicit machine default.
    std::optional<std::string> open_folder;
    std::vector<BatchListSlot> lists;
    bool operator==(const BatchSet&) const = default;
};
inline constexpr std::size_t batch_set_max_nodes = retas::capacity::count;
inline constexpr std::size_t batch_set_max_bytes = retas::capacity::bytes;
struct BatchSetRuntime {
    ConsecutiveFillRuntime fill;
    // Optional read-only replacement for live window providers, once per
    // selected item/file. Borrowed references live until this call returns.
    std::function<ConsecutiveFillRuntime(std::size_t file, std::size_t item)> fill_provider;
    // Called after atomic publication of each completed file. A callback
    // exception stops subsequent files but cannot undo completed output.
    std::function<void(std::size_t file, const std::filesystem::path&)> file_completed;
    // Positive native WaitTime is seconds AFTER saving. Empty uses a monotonic
    // stop-aware wait in<=50ms chunks; a provider returns false on cancellation.
    std::function<bool(std::chrono::milliseconds, std::stop_token)> delay_provider;
    // Explicit replacement for the native prompt to skip read-only inputs.
    // False rejects the entire Source0/2 in-place admission before execution.
    bool skip_unwritable_inputs{};
    CelSequence* sequence{};  // borrowed only by Source2
    // Native runtime-only inclusive one-based fields. Either zero selects
    // the full sequence; positive endpoints are ordered and the end clamped.
    std::int32_t sequence_first{}, sequence_last{};
    BatchOperationRuntime operation;
    BatchImageCodecs codecs = default_batch_image_codecs();
    // An accepted settings packet replaces one selected middle item. Nullopt
    // means Cancel. The kind must remain unchanged; the runner consumes the
    // ShowDialog flag only on this private accepted copy.
    std::function<std::optional<BatchItemSlot>(std::size_t file, std::size_t item, const BatchItemSlot&)>
        settings_provider;
    // Raw directory recipes can resolve OwnSetting0 once before traversal.
    // Values use the operation subtype labels, not native global key labels.
    std::map<std::int32_t, PrefArchive> operation_globals;
    // An absent snapshot scans the admitted Output0/1 Path once with these
    // options. A supplied snapshot bypasses discovery; only management_found
    // and ordered folders participate. Output2 ignores both fields.
    MngCatalogOptions catalog_options;
    std::optional<MngOutputCatalog> output_catalog;
    // Encoding of raw recipe strings; paths in callbacks/catalogs are host paths.
    NativePreferenceEncoding text_encoding{};
};
struct BatchFileOutcome {
    std::filesystem::path path;
    std::size_t executed_items{}, changed_pixels{};
    bool saved{};
    std::filesystem::path output_path{};  // actual destination; path remains input
    std::int32_t native_status{1219};
};
struct BatchSetResult {
    bool handled{}, completed{}, cancelled{}, stale{};
    std::vector<BatchFileOutcome> files;
    std::string error;
    bool sequence_restore_attempted{}, sequence_restored{}, sequence_reloaded{};
};
// Native6BC470/6BA9A0 dispatch: actual first/last items are Input1/Output2;
// selected middle items run in order. Each result replaces the1219 accumulator;
// only2 aborts. Source0 forces Save; Source1/2 Save and Wait only on final1219.
// Source1 discovers each root when reached, directories first, preserving the
// host enumeration order within each group. Category1 writer capability gates
// discovery. Output0 numbers successful saves across roots; Output1 mirrors;
// Output2 replaces the input and ignores naming/catalog fields. Source3 is the
// dormant Win32 branch and performs no file work. Source2 needs runtime.sequence.
// The registry supplies the selected image readers and writers.
// ShowDialog uses explicit accepted settings; OwnSetting0 uses frozen globals.
// File publications are independent and atomic. A later failure preserves the
// completed prefix. Root identity and symlink checks precede publication.
// Callback handles and recipe are frozen; source edits reject before publication.
// Concurrent access is unsupported. Current-document execution ignores Output
// and Wait and retains per-item history; file/sequence use native history0, with
// the inner history behavior of individual workers. See the linked contracts.
BatchSetResult execute_batch_set_files(const BatchSet&, std::size_t list_index, const BatchSetRuntime&,
                                       std::stop_token stop = {});
// Native6BB3A0: history1, current live document, no Output or Wait. Every
// selected item owns its own native history; completed prefixes remain live.
BatchSetResult execute_batch_set_current(Document&, const BatchSet&, std::size_t list_index, const BatchSetRuntime&,
                                         std::stop_token stop = {});
BatchSetResult execute_batch_set_sequence(CelSequence&, const BatchSet&, std::size_t list_index, const BatchSetRuntime&,
                                          std::stop_token stop = {});
}  // namespace retas
