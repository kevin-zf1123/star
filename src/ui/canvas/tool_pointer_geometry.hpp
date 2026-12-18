#pragma once
#include <QPointF>
#include "retas/viewport.hpp"
#include <optional>
namespace paintman {
// Round the document width before projecting the real-size cursor to the screen.
std::optional<int> stylos_cursor_diameter(double document_width,double zoom,bool sync,bool quarter,
                                         retas::StylosInputPlatform platform);
// Native605C10 operates in drawable-client pixels before inverse view mapping.
// LINE/CURV use fixed zoom/4096; Polyline and linear Gradation use -1.
QPointF constrain_tool_angle(QPointF anchor,QPointF tip,double scale,
                             retas::StylosInputPlatform platform=retas::StylosInputPlatform::Win32);
}
