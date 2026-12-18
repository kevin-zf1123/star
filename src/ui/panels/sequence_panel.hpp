#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <memory>

class QDragEnterEvent;
class QDropEvent;

namespace paintman {

class NativeOwnerCloseQueue;
enum class SequenceNavigation { First, Previous, Next, Last };

// Returns the directly contained, readable PaintMan image/document files in a
// deterministic natural-number order. Subdirectories are intentionally not
// traversed.
QStringList sequence_image_paths(const QString& directory);

class SequencePanel final : public QWidget {
public:
    explicit SequencePanel(QWidget* parent = nullptr);
    ~SequencePanel() override;

    QWidget* make_previewer(QWidget* parent);
    bool open_directory(const QString& directory);
    QString root_directory() const;
    QString current_directory() const;
    QString current_path() const;
    QStringList paths() const;
    QStringList dirty_paths() const;
    int current_index() const;

    bool navigate(SequenceNavigation direction);
    bool go_to(int zero_based_index);
    void update_dirty(const QString& path, bool dirty);

    std::shared_ptr<NativeOwnerCloseQueue> close_queue;
    std::function<bool(const QString&)> path_is_open;
    std::function<void(const QString&)> file_activated;
    std::function<void(const QString&)> save_current_requested;
    std::function<void(const QStringList&)> save_all_requested;
    std::function<void(const QString&)> error;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace paintman
