#pragma once
#include "retas/document.hpp"

namespace retas::snapshot_detail {
// Each retained step owns its blocks directly. Popping a redo branch or
// trimming old history never leaves another step dependent on a delta chain.
using Storage = std::shared_ptr<const Payload>;
Storage capture(const DocumentData&, const Storage& previous);
void detach(DocumentData&, const Storage&) noexcept;
DocumentData restore(const DocumentData&, const Payload&);
}  // namespace retas::snapshot_detail
