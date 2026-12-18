#pragma once
#include <QIcon>
#include <QString>
#include <QStringList>

namespace paintman {
// Resolution-independent monoline icons painted from 24x24 path programs.
// Colors follow the application palette: ButtonText for the normal state,
// HighlightedText for checked buttons and the disabled ButtonText otherwise.
// An unknown name yields a null icon so callers can keep their text label.
QIcon themed_icon(const QString &name);
// Icon for a four-character tool mnemonic such as "BKT " or "SLRC".
QIcon tool_icon(const QString &mnemonic);
// Icon for a sidebar panel identifier such as "WINDOW_LAYER".
QIcon panel_icon(const QString &panel);
// Every registered icon name, used by the contact-sheet check.
QStringList themed_icon_names();
} // namespace paintman
