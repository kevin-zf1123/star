#include "retas/document.hpp"
namespace retas {
std::optional<FloatingTransformCommand> floating_transform_command(std::string_view name) noexcept {
    if (name == "EDIT_TRANSFORM_SCALING" || name == "transform-scale")
        return FloatingTransformCommand::Scale;
    if (name == "EDIT_TRANSFORM_ROTATE" || name == "transform-rotate")
        return FloatingTransformCommand::Rotate;
    if (name == "EDIT_TRANSFORM_REVERSE_H" || name == "transform-reverse-horizontal")
        return FloatingTransformCommand::ReverseHorizontal;
    if (name == "EDIT_TRANSFORM_REVERSE_V" || name == "transform-reverse-vertical")
        return FloatingTransformCommand::ReverseVertical;
    return {};
}
int query_floating_transform_command(const Document& d) noexcept {
    if (d.region_selection.state == SelectionLayerState::Cleared && !d.vector_indication_active)
        return 2;
    const auto* plane = d.data.active_plane();
    if (!plane || plane->opaque || d.data.layers[std::size_t(d.data.current_layer)].opaque)
        return 2;
    return plane->common.opacity_mode == 4 ? 2 : 1;
}
}  // namespace retas
