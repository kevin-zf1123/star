#pragma once

#include "retas/raster.hpp"
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

class QDragEnterEvent;
class QDropEvent;

namespace paintman {

class ReferencePanel final : public QWidget {
public:
    explicit ReferencePanel(QWidget* parent = nullptr);
    ~ReferencePanel() override;

    void open_file(const QString& path);
    void open_files(const QStringList& paths);
    void set_reference(const retas::Raster& raster, const QString& name = "当前画稿",
                       const QString& source_path = {});
    void clear_reference();

    QString current_path() const;
    QString current_name() const;
    QStringList reference_paths() const;
    int current_index() const;
    const retas::Raster* reference() const;
    std::optional<retas::Pixel> pixel_at(int x, int y) const;
    bool pick_pixel(int x, int y);

    bool navigate(int delta);
    bool go_to_reference(int zero_based_index);
    bool auto_load_previous_for(const QString& current_document_path);
    void fit_reference();
    void set_view_transform(double scale, QPointF offset);
    double scale() const;
    QPointF offset() const;
    void set_sync_scroll(bool enabled);
    bool sync_scroll() const;
    void set_add_color(bool enabled);
    bool add_color() const;
    void set_auto_load(bool enabled);
    bool auto_load() const;

    std::function<void()> current_reference_requested;
    std::function<void(retas::Pixel, bool add_to_palette)> color_picked;
    std::function<void(const QString&)> file_activated;
    std::function<void(double, QPointF)> viewport_changed;
    std::function<void(const QString&)> error;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace paintman
