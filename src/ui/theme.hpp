#pragma once
class QApplication;

namespace paintman {
// Installs the neutral dark workspace look: Fusion widget style, a hue-free
// gray palette so the chrome never tints color judgement, and the style sheet
// for toolbars, tabs, sidebar chrome, menus and scroll bars. Call it once
// after constructing QApplication and before creating any window.
void apply_theme(QApplication &app);
} // namespace paintman
