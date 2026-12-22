#pragma once

#include "application_preferences.hpp"
#include "document.hpp"

namespace retas {
// Stylos Win32 CVectorLineLayer creation for an original drawing (CDGA).
Layer make_stylos_vector_drawing_layer(const BaseInfo&, const ApplicationPreferences&);
}  // namespace retas
