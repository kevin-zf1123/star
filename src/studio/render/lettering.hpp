#pragma once
#include "retas/document.hpp"
#include "retas/text_tool.hpp"
#include "retas/native_preference_host.hpp"

namespace retas::studio::lettering {
inline constexpr unsigned normal = 0x40000800, indication = 0x48040800, plane = 0x40000004;
std::string decode(const Bytes&, NativePreferenceEncoding);
Raster render(const TextParameters&, const CommonElement&, const BaseInfo&, NativePreferenceEncoding,
              std::optional<TextArc> arc = {});
enum class Publish { Create, Indication, Bake, Edit };
void publish(Document&, NativePreferenceEncoding, TextParameters, std::optional<TextArc>, Publish, bool append,
             const std::string& label);
void prepare(DocumentData&, NativePreferenceEncoding);
// Only the worker's immutable display copy receives ordinary RGBA planes.
// Its source document keeps editable native text for saving, undo and redo.
std::optional<DocumentData> worker_copy(const DocumentData&);
}  // namespace retas::studio::lettering
