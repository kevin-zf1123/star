#pragma once
#include "retas/png.hpp"
#include <optional>
class QWidget;
namespace paintman {
// Returns no value when cancelled or when the parent closes during the dialog.
std::optional<retas::PngSettings> choose_png_settings(QWidget* parent,retas::PngSettings initial={});
}
