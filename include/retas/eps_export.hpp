#pragma once
#include "document.hpp"
#include <stop_token>

namespace retas {
// Native EPS query: first visible exact Line221 or Paint212 root, regardless
// of saved bounds, current selection, marks, depth or later roots.
bool can_export_eps(const DocumentData&) noexcept;
// Read-only EPS generation. Empty bytes mean no root or a degenerate saved
// page, so callers must leave an existing output untouched. Uses native stored
// plane/member order, WORD RGB, average raw width nodes and path grammar.
// Fixed3 uses locale-independent binary64 formatting; native CRT/x87 halfway
// equivalence is not claimed. Malformed consumed references/nonfinite numbers
// and bounded resource exhaustion throw, as does cancellation. No raster,
// preview, path, dirty state or Document history is changed.
Bytes encode_eps(const DocumentData&, std::stop_token stop = {});
}  // namespace retas
