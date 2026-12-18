#pragma once
#include "retas/document.hpp"

namespace retas_test {
// The Brush literals predate native request61 thumbnail generation. Keep
// every independent header/base/pool/Common/tail byte; replace only preview.
// Preview pixels are tested independently by vector_paint_image_contracts.
inline retas::Bytes brush_current_preview(const retas::Bytes& literal) {
    const auto saved=retas::encode_cel(retas::decode_cel(literal));
    retas::Reader current(saved);(void)current.bytes(6);
    const auto preview=current.section().rest();
    retas::Reader original(literal);retas::Writer result;
    result.raw(original.bytes(6));(void)original.section();
    result.section(preview);result.raw(original.rest());return result.data;
}
}
