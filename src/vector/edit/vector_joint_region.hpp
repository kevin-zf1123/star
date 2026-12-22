#pragma once
#include "retas/joint_line.hpp"
#include "../geometry/vector_probe.hpp"
namespace retas::vector_joint_region_detail {
// 581E80 dispatches both Face-layer families to 57F310. Select208
// inherits the same Border pools and creates a Paint child in 62C380.
constexpr bool family(std::uint32_t tag) noexcept {
    return tag == 0x21200000 || tag == 0x20800000;
}
bool owner(const DocumentData&, LineEditCaller);
// No-allocation admission of all current content before owner/document copies.
// Owner metadata, graph scratch and four whole current-data snapshots share
// the actual operation storage accounting; old Revision storage is never included.
void reserve_capture(const DocumentData&, std::uint64_t& storage);
JointLineResult apply(DocumentData&, const JointLineSettings&, bool, const std::optional<Rect>&, const BinaryMask*,
                      const std::optional<Rect>&, std::stop_token, LineEditCaller,
                      const std::optional<RasterSelection>&, const vector_probe_detail::Scope* native_scope = nullptr,
                      std::uint64_t setup_work = 0, std::uint64_t setup_storage = 0);
}  // namespace retas::vector_joint_region_detail
