#pragma once
#include "retas/line_tool_preferences.hpp"
#include "retas/document.hpp"
#include <QWidget>
#include "retas/viewport.hpp"
#include <functional>
#include <vector>
class QCheckBox;class QComboBox;
namespace paintman {
// Parameter owners are independent of Canvas gesture adapters. LINE/CURV
// share LineTool; ShapeTool has its own fields and preference namespace.
class StylosWidthField;
class GeometryToolOptions final : public QWidget {
    retas::LineToolSettings line_;
    retas::ShapeToolSettings shape_;
    QString active_tool_{"LINE"};
    bool use_mm_{},stylos_{};
    retas::StylosInputPlatform width_platform_{retas::StylosInputPlatform::Win32};
    StylosWidthField *line_width_mm_{},*in_mm_{},*out_mm_{};
    std::uint64_t foreground_{0xffff000000000000ull};
    QComboBox* units_{};
    QWidget *line_page_{},*shape_page_{};
    struct Field {QWidget* widget;std::function<void()> refresh,save;};
    std::vector<Field> fields_;
    std::vector<QWidget*> mm_fields_,px_fields_;
    QCheckBox *line_in_{},*line_out_{},*line_magnet_{},*line_pattern_{},*shape_angle_{};
    QWidget *in_px_{},*out_px_{},*line_power_{},*shape_power_{},*ratio_width_{},*ratio_height_{};
    QWidget *polygon_{},*outline_{},*fill_{},*pen_color_{},*fill_color_{},*shape_magnet_{},*shape_ratio_{},*shape_center_{},*shape_rotate_{},*shape_width_mm_{},*shape_width_px_{};
    void refresh();void publish();
public:
    explicit GeometryToolOptions(QWidget* parent=nullptr);
    retas::LineToolSettings line_settings() const;
    retas::ShapeToolSettings shape_settings() const{return shape_;}
    void set_line_settings(const retas::LineToolSettings&);
    void set_shape_settings(const retas::ShapeToolSettings&);
    void set_active_tool(const QString&);
    void set_use_mm(bool);
    void set_stylos_mode(bool);
    void set_stylos_mode(bool,retas::StylosInputPlatform);
    void set_foreground(retas::Pixel);
    int option_state(std::uint32_t) const;
    retas::CommandOutcome execute_option(std::uint32_t);
    std::function<void()> changed;
    std::function<void(bool)> units_changed;
};
}
