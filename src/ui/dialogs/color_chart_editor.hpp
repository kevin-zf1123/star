#pragma once

#include "retas/color_chart.hpp"

#include <QSize>
#include <QString>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class QCheckBox;
class QEvent;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTableWidgetItem;

namespace paintman {

enum class ColorChartCommandState : int { Enabled = 1, Disabled = 2, Checked = 5 };
enum class CurrentColorSlot { Primary, Alternate };

class ColorChartEditor : public QWidget {
    static constexpr int columns = 8;
    static constexpr int rows =
        static_cast<int>(retas::color_chart_items_per_page) / columns;

    std::shared_ptr<retas::ColorChartDocument> document_;
    QTableWidget* grid_{};
    QLabel* page_label_{};
    QLineEdit* search_{};
    QCheckBox* exact_{};
    QCheckBox* case_sensitive_{};
    std::size_t page_{};
    QString retained_search_;
    bool retained_exact_{};
    bool retained_case_sensitive_{};
    Qt::KeyboardModifiers click_modifiers_{Qt::NoModifier};

    retas::ColorChartPosition position(int row, int column) const;
    std::optional<retas::ColorChartPosition> current_position() const;
    void refresh(bool preserve_selection = true);
    void refresh_sizes();
    void commit_name(QTableWidgetItem* item);
    void select(retas::ColorChartPosition position);
    std::vector<retas::ColorChartPosition> selected_positions() const;
    void notify_changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

public:
    explicit ColorChartEditor(QWidget* parent = nullptr);
    explicit ColorChartEditor(
        std::shared_ptr<retas::ColorChartDocument> document,
        QWidget* parent = nullptr);

    std::shared_ptr<retas::ColorChartDocument> document() const {
        return document_;
    }
    std::size_t page() const { return page_; }
    QSize sizeHint() const override;
    void set_page(std::size_t page);
    void set_search(QString text, bool exact = false,
                    bool case_sensitive = false);
    bool accept_search();
    void cancel_search();
    bool find_next();
    ColorChartCommandState query(std::string_view command) const;
    bool execute(std::string_view command);
    void save_as(const std::filesystem::path& destination,
                 retas::ColorChartFormat format,
                 retas::ColorChartSavePolicy policy =
                     retas::ColorChartSavePolicy::NativeCanonical);

    std::function<void(retas::Pixel, CurrentColorSlot)> color_picked;
    std::function<retas::Pixel(CurrentColorSlot)> current_color;
    std::function<CurrentColorSlot()> active_color_slot;
    std::function<void(QSize)> preferred_size_changed;
    std::function<void()> changed;
    std::function<void(const QString&)> error;
};

} // namespace paintman
