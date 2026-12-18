#pragma once
#include "retas/stylos_line_push.hpp"
#include "retas/tool_preferences.hpp"
#include "retas/gradation_tool_preferences.hpp"
#include "retas/stamp_tool_preferences.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "stylos_width_field.hpp"
#include <QTabWidget>
#include <functional>
namespace paintman {
class ExtendedToolOptions final : public QTabWidget {
    void save(int page);
    void bind_active_range();
    std::function<void()> refresh_smooth_,refresh_push_;
    bool metric_{};
    int active_range_page_{-1};
    StylosWidthField *push_radius_{},*smooth_width_{};

public:
    retas::LinePushSettings push;
    retas::PolylineToolSettings polyline;
    retas::GradationToolSettings gradation;
    retas::StampToolSettings stamp;
    retas::LineSmoothToolSettings smooth;
    explicit ExtendedToolOptions(QWidget* parent=nullptr,retas::StylosInputPlatform platform=width_field_platform);
    void set_active_tool(const QString&);
    void set_smooth_metric(bool);
    bool smooth_option_supported(std::uint32_t) const;
    void execute_smooth_option(std::uint32_t);
    std::function<void()> changed,smooth_requested;
};
}
