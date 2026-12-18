#pragma once
#include <QTreeWidget>
#include <QPersistentModelIndex>
#include <QTimer>
#include <functional>
#include <vector>

namespace paintman {
class LayerTree final : public QTreeWidget {
    QPersistentModelIndex pressed_eye_;
    QPersistentModelIndex selection_anchor_,pressed_name_;
    QPoint press_position_;
    bool selecting_layers_{},selection_value_{};
    void request_selection_range(const QModelIndex& last);
    void cancel_press();
    std::vector<QPersistentModelIndex> reorder_rows_;
    std::function<bool()> reorder_valid_;
    std::function<void(std::size_t)> reorder_commit_;
    QPersistentModelIndex reorder_parent_;
    bool reordering_{},reorder_planes_{};
    int reorder_gap_{-1},reorder_line_y_{},reorder_source_{-1};
    QPoint reorder_position_;
    QTimer reorder_scroll_;
    void pointer_event(QMouseEvent*,void (LayerTree::*)(QMouseEvent*));
    void press_pointer(QMouseEvent*);
    void move_pointer(QMouseEvent*);
    void release_pointer(QMouseEvent*);
    void interaction_failed(const char*) noexcept;
    void prepare_reorder(const QModelIndex&);
    void update_reorder(QPoint);


  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void currentChanged(const QModelIndex&,const QModelIndex&) override;
    void selectionChanged(const QItemSelection&,const QItemSelection&) override;
    bool event(QEvent*) override;
    bool viewportEvent(QEvent*) override;

  public:
    static constexpr int EyeColumn = 0, TargetColumn = 1, NameColumn = 2;
    static constexpr int TargetRole = Qt::UserRole + 2;
    static constexpr int MoveSelectedRole = Qt::UserRole + 3;
    static constexpr int CurrentLayerRole = Qt::UserRole + 4;
    static constexpr int SelectionEnabledRole = Qt::UserRole + 5;
    explicit LayerTree(QWidget *parent = nullptr);
    void activate_visibility(const QModelIndex& index);
    void activate_edit_target(const QModelIndex& index);
    void activate_move_selection(const QModelIndex& index);
    struct ReorderBinding {
        std::function<bool()> valid;
        std::function<void(std::size_t)> commit;
    };
    std::function<ReorderBinding(int layer,int plane)> begin_reorder;
    std::function<void(const QString&)> interaction_error;
    std::function<void(QTreeWidgetItem *)> visibility_clicked;
    std::function<void(QTreeWidgetItem *)> edit_target_reactivated;
    std::function<void(const std::vector<int>&,bool)> move_selection_requested;
    std::function<void(int,const std::vector<int>&,bool)> plane_selection_requested;
};
} // namespace paintman
