#pragma once
#include "retas/stylos_pen.hpp"
#include <QWidget>

namespace paintman {
retas::StylosPenSettings current_stylos_pen_settings();
QWidget* create_stylos_pen_options(const std::function<void(bool)>& units_changed,const std::function<void()>& size_changed);
QWidget* create_stylos_pen_options(const std::function<void(bool)>& units_changed,const std::function<void()>& size_changed,
                                  retas::StylosInputPlatform platform);
bool stylos_pen_option_supported(std::uint32_t id);
void execute_stylos_pen_option(QWidget* panel,std::uint32_t id);
void refresh_stylos_pen_units(QWidget* panel);
}
