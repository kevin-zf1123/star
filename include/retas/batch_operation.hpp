#pragma once
#include "batch_item.hpp"
#include "preference_archive.hpp"
#include "native_preference_host.hpp"

namespace retas {
// Valid factory IDs are1..35 except12/13/14. Input1, Output2 and BFIL23
// have their own models. Subtype records retain native integer/WORD/f64/POINT
// payloads, including all128 ToneCurve points beyond the active counts.
// Unknown records belong to the containing archive, not this parameter set.
struct BatchOperationItem {
    BatchItemCommon common;
    PrefArchive parameters;
    // Raw BatchSet archives have no global Filter/* owner. OwnSetting0
    // remains unresolved until an explicit provider snapshot is supplied.
    bool global_settings_resolved{true};
    bool operator==(const BatchOperationItem&) const = default;
};
bool batch_operation_kind(std::int32_t kind) noexcept;
std::string_view batch_operation_name(std::int32_t kind);
std::string_view batch_operation_global_key(std::int32_t kind) noexcept;
PrefArchive load_batch_operation_global_preferences(std::int32_t kind, NativePreferenceHost&, std::uint64_t& used_work);
BatchOperationItem default_batch_operation(std::int32_t kind);
// A supplied inherited snapshot replaces global settings when OwnSetting0
// is loaded. It is resolved once at preparation, not on each file execution.
BatchOperationItem load_batch_operation_preferences(std::int32_t kind, std::span<const PrefRecord>,
                                                    const std::optional<PrefArchive>& inherited = {});
BatchOperationItem load_batch_operation_preferences(std::int32_t kind, NativePreferenceHost&, std::uint64_t& used_work,
                                                    const std::optional<PrefArchive>& inherited = {});
PrefArchive store_batch_operation_preferences(std::int32_t kind, const BatchOperationItem&,
                                              std::span<const PrefRecord> old = {}, bool native_object = false);
// Validate and charge the full parameter payload before copying or invoking
// external providers. Existing tree/node/record limits apply independently.
std::size_t batch_operation_storage(std::int32_t kind, const BatchOperationItem&);
struct BatchOperationRuntime {
    bool use_millimeters{true};
    // Native run-current passes1; cross-file/source loops pass0. Individual
    // workers still own their native inner history independently of this flag.
    bool history{true};
    // -1 infers DGA mode2 from the successfully opened path; other modes
    // may be supplied by an embedding application with its native lifecycle.
    std::int32_t document_mode{-1};
    // Data/ChangeCelSizeDlg/ChangeSizeUnit, independent of metric tool units.
    std::int32_t size_unit{};
};
struct BatchOperationResult {
    std::int32_t status{1};  // native skipped1, abort2, completed1219
    std::size_t changed_pixels{};
    bool cancelled{};
    std::string error;
};
BatchOperationResult execute_batch_operation(Document&, std::int32_t kind, const BatchOperationItem&,
                                             const BatchOperationRuntime& = {}, std::stop_token stop = {});
}  // namespace retas
