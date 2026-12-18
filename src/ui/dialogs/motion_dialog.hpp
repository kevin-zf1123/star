#pragma once
#include "retas/motion_check.hpp"
#include <QDialog>
#include <QElapsedTimer>
#include <functional>
class QLabel;
class QTimer;
namespace paintman {
retas::MotionCheckSettings motion_preferences();
void save_motion_preferences(const retas::MotionCheckSettings&);
bool edit_motion_preferences(QWidget*);
struct MotionDisplayFrame {std::shared_ptr<const retas::Raster> frame;bool blank{},exited{},playing{};QString caption;};
class MotionDialog final : public QDialog {
    QLabel *image_{},*caption_{};
    QTimer* timer_{};
    QElapsedTimer clock_;
    std::function<MotionDisplayFrame(std::int64_t,std::span<const int>)> tick_;
    std::function<void()> close_;
    std::vector<int> commands_;
    std::shared_ptr<const retas::Raster> displayed_;
    std::uint32_t blank_color_{};
    double scale_{100};
    bool blank_{},failed_{},closed_{},closing_{};
    void advance();
protected:
    void keyPressEvent(QKeyEvent*) override;
    void done(int) override;
public:
    MotionDialog(std::function<MotionDisplayFrame(std::int64_t,std::span<const int>)>,std::function<void()>,std::uint32_t blank,QWidget* parent=nullptr,double scale=100);
    void place_on_preferred_monitor();
};
}
