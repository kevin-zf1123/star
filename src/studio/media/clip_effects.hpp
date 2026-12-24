#pragma once
#include "clip_source.hpp"
namespace retas::studio::media::clip_detail {
class ClipStore;
bool stored_layer_graphs(const Chunks&);
void read_layer_graphs(ReaderState&);
bool solid_fill(const ClipLayout::Fill&);
void project_fill(const ClipLayout::Fill&, retas::Raster&);
void write_native_effects(ClipStore&, Id, const ClipLayout::NativeEffects&);
bool has_layer_graphs(const ImportedAnimation&);
void write_layer_graphs(ClipStore&, const ClipLayout&, Chunks* previous = nullptr);
}  // namespace retas::studio::media::clip_detail
