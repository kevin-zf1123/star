#pragma once
#include "session.hpp"

namespace retas::studio::sdk {
Json vector_paths(const DocumentData&, const Json&);
void edit_vector(Document&, const Json&);
void edit_layer_list(Project&, Document&, const Json&);
void select_region(Document&, const Json&, std::span<const uint8_t>);
std::vector<uint32_t> layer_types(const Document&);
Json group_list(const DocumentData&);
Json effect_list(const Layer&);
void edit_plane(Project&, Document&, const Json&);
void edit_group(Document&, const Json&);
void protect_art(Document&, const Json&);
void guide_edit(Document&, const Json&);
Json guide_state(const Document&);
Json plane_content(const Project&, const Document&);
void set_content(Project&, Document&, const Json&);
void transform_art(Document&, const Json&);
Json native_tools();
Json describe_tool(const Json&);
Json native_filters();
Json adjustment_content(const Plane&);
void paint(Project&, const std::string&, const Json&);
void filter(Document&, const Json&);
void edit_canvas(Document&, const Json&);
}  // namespace retas::studio::sdk
