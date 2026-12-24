#pragma once
#include "retas/studio/project.hpp"
namespace retas::studio::media {
enum class DeliveryKind { Clip, Photoshop, Drawing };
// Materialize filtered owners on a detached export snapshot. Do not call
// this when saving the working document.
DocumentData bake_export(DocumentData, DeliveryKind, NativePreferenceEncoding, std::stop_token = {});
void bake_clip(ImportedAnimation&, NativePreferenceEncoding);
}  // namespace retas::studio::media
