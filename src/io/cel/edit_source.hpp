#pragma once
#include "retas/document.hpp"

namespace retas::storage_detail {
// Private local recovery data. Restoring the editor uses the layers
// directly and never consumes CEL/DGA file-browser thumbnails.
Bytes encode_edit_source(const DocumentData& prepared);
}  // namespace retas::storage_detail
