#pragma once
#include "consecutive_fill.hpp"
#include "preference_archive.hpp"

namespace retas {
class NativePreferenceHost;
// Native CBatchConsecutiveFill ItemType23 RCRegKey FIELD FRAGMENT only.
// There is no invented BFIL magic, item-kind prefix, 24-byte row dump, or BATP
// collection envelope. 69D000/69D240 persist45+4N records:41 inherited common
// fields, AddColumns/DelColumns/ListSize, Color-/TargeX-/TargeY-/Done- rows,
// ShowPos. Family settings use ordinals1..18; rows use0..N-1. current_row and
// row tail are runtime-only. ShowPos is not the executor's current row.
// Native loading pads counts below7 with inactive white rows and normalizes
// ShowDialog to exactly0/1. Other integer bits are retained. Newly grown rows
// with missing fields get deterministic white/zero data (modern safety).
// Raw-record lookup uses first exact byte labels. The native overload uses
// C-string labels and shares one bounded scan budget; append leaves Close
// and the caller-selected BatchSet item path to its caller.
ConsecutiveFillItem load_consecutive_fill_preferences(std::span<const PrefRecord>,
                                                      const ConsecutiveFillItem& current = {});
ConsecutiveFillItem load_consecutive_fill_preferences(NativePreferenceHost&, const ConsecutiveFillItem& current = {});
ConsecutiveFillItem load_consecutive_fill_preferences(NativePreferenceHost&, const ConsecutiveFillItem& current,
                                                      std::uint64_t& used_work);
void append_consecutive_fill_preferences(NativePreferenceHost&, const ConsecutiveFillItem&);
PrefArchive store_consecutive_fill_preferences(const ConsecutiveFillItem&, std::span<const PrefRecord> old = {},
                                               PrefMergeMode mode = PrefMergeMode::PreserveUnshadowed);
struct ConsecutiveFillArchive {
    PrefArchive records;
    ConsecutiveFillItem item;
};
ConsecutiveFillArchive decode_consecutive_fill_archive(std::span<const std::uint8_t>);
// ExactRaw preserves the complete original records (unknowns, duplicates,
// malformed-width fields and raw labels/payloads) when persisted typed fields
// are unchanged. Runtime-only fields do not force a rewrite. A typed edit
// emits native fields followed by unshadowed original records. LegacyCanonical
// always emits typed fields.
Bytes encode_consecutive_fill_archive(const ConsecutiveFillArchive&, SavePolicy policy = SavePolicy::ExactRaw);
}  // namespace retas
