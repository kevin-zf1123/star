#pragma once

#include "retas/filters.hpp"

#include <QDialog>
#include <optional>

class QCheckBox;
class QLabel;
class QVBoxLayout;

namespace paintman {

class FilterDialog : public QDialog {
    std::optional<retas::DocumentData> source_;
    retas::FilterKind kind_;
    retas::FilterSettings settings_;
    std::optional<retas::Rect> selection_;
    std::optional<retas::RasterSelection> coverage_;
    std::optional<retas::DocumentData> accepted_output_;
    retas::FilterResult result_;
    std::shared_ptr<retas::FilterPreview> filter_preview_;
    QVBoxLayout* parameter_layout_{};
    QCheckBox* preview_enabled_{};
    QLabel* preview_{};
    QLabel* status_{};

    void build_controls();
    void refresh_preview();
    void accept_settings();

public:
    explicit FilterDialog(const retas::DocumentData& snapshot,
                          retas::FilterKind kind,
                          retas::FilterSettings settings,
                          QWidget* parent = nullptr,
                          std::optional<retas::Rect> selection = {},
                          std::optional<retas::RasterSelection> coverage = {},
                          std::shared_ptr<retas::FilterPreview> filter_preview = {});
    explicit FilterDialog(const retas::DocumentData* snapshot,
                          retas::FilterKind kind,
                          retas::FilterSettings settings,
                          QWidget* parent = nullptr,
                          std::optional<retas::Rect> selection = {},
                          std::optional<retas::RasterSelection> coverage = {},
                          std::shared_ptr<retas::FilterPreview> filter_preview = {});

    const retas::FilterSettings& settings() const { return settings_; }
    const std::optional<retas::DocumentData>& accepted_output() const {
        return accepted_output_;
    }
    const retas::FilterResult& result() const { return result_; }
    std::shared_ptr<retas::FilterPreview> accepted_filter_preview() const {
        return filter_preview_&&filter_preview_->ready()?filter_preview_:nullptr;
    }
};

} // namespace paintman
