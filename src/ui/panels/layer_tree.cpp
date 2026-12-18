#include "layer_tree.hpp"
#include "layer_accessibility.hpp"
#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QApplication>
#include <QPointer>
#include <QSet>
#include <QScrollBar>

namespace paintman {
namespace {
class LayerDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        if (index.column() == LayerTree::NameColumn) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem background(option);
        initStyleOption(&background, index);
        background.features &= ~QStyleOptionViewItem::HasCheckIndicator;
        background.text.clear();
        background.icon = {};
        const auto *style = option.widget ? option.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &background, painter, option.widget);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QColor ink = option.palette.color(
            option.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
        painter->setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto center = QPointF(option.rect.center());
        if (index.column() == LayerTree::EyeColumn) {
            const bool visible = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
            QPainterPath eye;
            eye.moveTo(center + QPointF(-9, 0));
            eye.quadTo(center + QPointF(0, -9), center + QPointF(9, 0));
            eye.quadTo(center + QPointF(0, 9), center + QPointF(-9, 0));
            painter->drawPath(eye);
            if (visible) {
                painter->setBrush(ink);
                painter->drawEllipse(center, 2.5, 2.5);
            } else
                painter->drawLine(center + QPointF(-8, 7), center + QPointF(8, -7));
        } else if (index.data(LayerTree::TargetRole).toBool()) {
            painter->translate(center);
            painter->rotate(-40);
            painter->drawRect(QRectF(-2.5, -7, 5, 11));
            painter->setBrush(ink);
            painter->drawPolygon(QPolygonF{{-2.5, 4}, {2.5, 4}, {0, 8}});
        } else if (!index.parent().isValid()||index.data(LayerTree::SelectionEnabledRole).toBool()) {
            painter->drawRoundedRect(QRectF(center-QPointF(6,6),QSizeF(12,12)),2,2);
            if(index.data(LayerTree::MoveSelectedRole).toBool()){
                painter->drawLine(center+QPointF(-3,0),center+QPointF(-1,3));
                painter->drawLine(center+QPointF(-1,3),center+QPointF(4,-3));
            }
        }
        painter->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        auto size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(26, size.height()));
        return size;
    }
    bool editorEvent(QEvent *, QAbstractItemModel *, const QStyleOptionViewItem &,
                     const QModelIndex &) override {
        return false;
    }
};
} // namespace
LayerTree::LayerTree(QWidget *parent) : QTreeWidget(parent) {
    install_layer_accessibility(this);
    setObjectName("layer-plane-tree");
    setColumnCount(3);
    setHeaderLabels({"显示", "编辑", "图层／平面"});
    setTreePosition(NameColumn);
    setRootIsDecorated(true);
    setIndentation(14);
    setTextElideMode(Qt::ElideRight);
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setUniformRowHeights(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    header()->setMinimumSectionSize(24);
    header()->setSectionResizeMode(EyeColumn, QHeaderView::Fixed);
    header()->resizeSection(EyeColumn, 34);
    header()->setSectionResizeMode(TargetColumn, QHeaderView::Fixed);
    header()->resizeSection(TargetColumn, 32);
    header()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    setItemDelegate(new LayerDelegate(this));
    reorder_scroll_.setInterval(100);
    connect(&reorder_scroll_,&QTimer::timeout,this,[this]{
        if(!reordering_)return;
        const QPointer<LayerTree> alive(this);
        try{const auto point=reorder_position_;auto* bar=verticalScrollBar();
        const auto before=bar->value();
        if(point.y()<0)bar->setValue(before-20);
        else if(point.y()>=viewport()->height())bar->setValue(before+20);
        if(!alive)return;
        update_reorder(point);
        if(alive&&reordering_)reorder_position_=point;
        }catch(const std::exception& e){if(alive)interaction_failed(e.what());}
        catch(...){if(alive)interaction_failed("图层拖动失败。");}
    });
}
void LayerTree::interaction_failed(const char* message) noexcept{
    try{cancel_press();const auto report=interaction_error;if(report)report(QString::fromUtf8(message));}catch(...){}
}
void LayerTree::pointer_event(QMouseEvent* event,void (LayerTree::*operation)(QMouseEvent*)){
    const QPointer<LayerTree> alive(this);
    try{(this->*operation)(event);}
    catch(const std::exception& e){if(alive)interaction_failed(e.what());event->accept();}
    catch(...){if(alive)interaction_failed("图层操作失败。");event->accept();}
}
void LayerTree::mousePressEvent(QMouseEvent* event){pointer_event(event,&LayerTree::press_pointer);}
void LayerTree::mouseMoveEvent(QMouseEvent* event){pointer_event(event,&LayerTree::move_pointer);}
void LayerTree::mouseReleaseEvent(QMouseEvent* event){pointer_event(event,&LayerTree::release_pointer);}
void LayerTree::press_pointer(QMouseEvent *event) {
    if((reordering_||reorder_commit_)&&event->button()==Qt::RightButton){cancel_press();event->accept();return;}
    cancel_press();
    pressed_eye_ = QPersistentModelIndex();
    pressed_name_=QPersistentModelIndex();selection_anchor_=QPersistentModelIndex();selecting_layers_=false;
    const auto index = indexAt(event->position().toPoint());
    if(event->button()==Qt::LeftButton&&index.isValid()&&index.column()==TargetColumn){
        selecting_layers_=true;
        if(!index.parent().isValid()||index.data(SelectionEnabledRole).toBool()){
            selection_anchor_=index;
            selection_value_=!index.data(MoveSelectedRole).toBool();
        }
        const QPointer<LayerTree> alive(this);setFocus(Qt::MouseFocusReason);
        if(alive&&selection_anchor_.isValid())request_selection_range(selection_anchor_);
        event->accept();return;
    }
    if (event->button() == Qt::LeftButton && index.isValid() && index.column() == EyeColumn) {
        pressed_eye_ = index;
        setFocus(Qt::MouseFocusReason);
        event->accept();
        return;
    }
    const bool name=event->button()==Qt::LeftButton&&index.isValid()&&index.column()==NameColumn
        &&event->position().x()>=visualRect(index).left();
    const QPersistentModelIndex candidate(index);const QPointer<LayerTree> alive(this);
    if(name&&index.siblingAtColumn(TargetColumn).data(MoveSelectedRole).toBool()
        &&(!index.parent().isValid()||index.siblingAtColumn(TargetColumn).data(SelectionEnabledRole).toBool())){
        // Defer a selected row's ordinary activation until click release so
        // starting a group drag does not collapse its marked siblings.
        pressed_name_=index;setFocus(Qt::MouseFocusReason);
    }else QTreeWidget::mousePressEvent(event);
    if(!alive||!name||!candidate.isValid())return;
    press_position_=event->position().toPoint();prepare_reorder(candidate);

}
void LayerTree::move_pointer(QMouseEvent* event){
    if(selecting_layers_){
        if(event->buttons()&Qt::LeftButton)request_selection_range(indexAt(event->position().toPoint()));
        event->accept();return;
    }
    if(reorder_commit_&&(event->buttons()&Qt::LeftButton)){
        if(!reordering_&&!QRect(press_position_-QPoint(10,10),QSize(20,20)).contains(event->position().toPoint())){
            reordering_=true;pressed_name_=QPersistentModelIndex();reorder_scroll_.start();
        }
        if(reordering_)update_reorder(event->position().toPoint());
        event->accept();return;
    }
    if(pressed_name_.isValid()&&!QRect(press_position_-QPoint(10,10),QSize(20,20)).contains(event->position().toPoint()))pressed_name_=QPersistentModelIndex();
    QTreeWidget::mouseMoveEvent(event);
}
void LayerTree::release_pointer(QMouseEvent *event) {
    if(reordering_&&event->button()==Qt::LeftButton){
        const QPointer<LayerTree> alive(this);update_reorder(event->position().toPoint());if(!alive)return;
        const int gap=reorder_gap_;auto commit=reorder_commit_;cancel_press();event->accept();
        if(gap>=0&&commit)commit(std::size_t(gap));return;
    }
    if(reorder_commit_){const QPointer<LayerTree> alive(this);const auto valid=reorder_valid_;const bool accepted=valid&&valid();
        if(!alive)return;if(!accepted){cancel_press();event->accept();return;}}
    reorder_rows_.clear();reorder_valid_={};reorder_commit_={};
    if(selecting_layers_){
        if(event->button()==Qt::LeftButton){selecting_layers_=false;selection_anchor_=QPersistentModelIndex();}
        event->accept();return;
    }
    const auto index = pressed_eye_;
    pressed_eye_ = QPersistentModelIndex();
    if (index.isValid()) {
        if (event->button() == Qt::LeftButton && index == indexAt(event->position().toPoint())) {
            activate_visibility(index);
        }
        event->accept();
        return;
    }
    const auto name=pressed_name_;pressed_name_=QPersistentModelIndex();
    const QPointer<LayerTree> alive(this);
    QTreeWidget::mouseReleaseEvent(event);
    if(alive&&event->button()==Qt::LeftButton&&name.isValid())activate_edit_target(name);
}
void LayerTree::prepare_reorder(const QModelIndex& index){
    if(!begin_reorder)return;
    const QPointer<LayerTree> alive(this);const QPersistentModelIndex source(index);
    const auto first=index.siblingAtColumn(0);const auto begin=begin_reorder;
    auto binding=begin(first.data(Qt::UserRole).toInt(),first.data(Qt::UserRole+1).toInt());
    if(!alive||!source.isValid()||!binding.valid||!binding.commit)return;
    reorder_planes_=source.parent().isValid();reorder_parent_=source.parent();
    reorder_source_=source.sibling(source.row(),0).data(reorder_planes_?Qt::UserRole+1:Qt::UserRole).toInt();
    const int count=reorder_planes_?model()->rowCount(reorder_parent_):topLevelItemCount();
    for(int i=0;i<count;++i)reorder_rows_.emplace_back(model()->index(i,NameColumn,reorder_parent_));
    reorder_valid_=std::move(binding.valid);reorder_commit_=std::move(binding.commit);
}
void LayerTree::update_reorder(QPoint point){
    const QPointer<LayerTree> alive(this);const auto valid=reorder_valid_;
    const bool accepted=valid&&valid();if(!alive)return;
    if(!accepted||reorder_rows_.empty()||(reorder_planes_&&!reorder_parent_.isValid())){cancel_press();return;}
    for(const auto& row:reorder_rows_)if(!row.isValid()){cancel_press();return;}
    reorder_position_=point;
    if(viewport()->rect().contains(point)){
        auto hit=indexAt(point);
        if(!reorder_planes_)while(hit.parent().isValid())hit=hit.parent();
        if(hit.isValid()&&hit.parent()==reorder_parent_){
            const auto cell=hit.siblingAtColumn(NameColumn);auto rect=visualRect(cell);
            const bool above=point.y()<rect.top()+rect.height()/2;
            const int id=hit.siblingAtColumn(0).data(reorder_planes_?Qt::UserRole+1:Qt::UserRole).toInt();
            reorder_gap_=id+(above?1:0);reorder_line_y_=above?rect.top():rect.bottom()+1;
            if(!above&&!reorder_planes_){auto* item=itemFromIndex(cell);
                if(item&&item->isExpanded()&&item->childCount())reorder_line_y_=visualItemRect(item->child(item->childCount()-1)).bottom()+1;}
            // Native release requires both neighboring boundary indices to
            // differ from the pressed row. It does not filter equal orders.
            if(id==reorder_source_||reorder_gap_==reorder_source_||reorder_gap_==reorder_source_+1)reorder_gap_=-1;
        }else if(hit.isValid())reorder_gap_=-1; // merged-tree cross-owner drop
        // Native blank-area sampling retains the last valid boundary pair.
    }else reorder_gap_=-1; // native outside sampling resets boundaries before scrolling
    viewport()->setCursor(reorder_gap_>=0?Qt::ClosedHandCursor:Qt::ForbiddenCursor);viewport()->update();
}
void LayerTree::paintEvent(QPaintEvent* event){
    QTreeWidget::paintEvent(event);
    if(reordering_&&reorder_gap_>=0){QPainter painter(viewport());painter.setPen(QPen(palette().highlight().color(),2));
        painter.drawLine(columnViewportPosition(NameColumn),reorder_line_y_,viewport()->width(),reorder_line_y_);}
}
void LayerTree::request_selection_range(const QModelIndex& last){
    if(!isEnabled()||!selection_anchor_.isValid()||!last.isValid()||last.model()!=model())return;
    const bool planes=selection_anchor_.parent().isValid();auto target=last;
    if(planes){if(target.parent()!=selection_anchor_.parent())return;}
    else while(target.parent().isValid())target=target.parent();
    std::vector<int> selected;
    for(int row=std::min(selection_anchor_.row(),target.row());row<=std::max(selection_anchor_.row(),target.row());++row){
        const auto index=model()->index(row,0,selection_anchor_.parent());
        selected.push_back(index.data(planes?Qt::UserRole+1:Qt::UserRole).toInt());
    }
    const bool value=selection_value_;
    if(planes){const auto callback=plane_selection_requested;const int layer=QModelIndex(selection_anchor_).siblingAtColumn(0).data(Qt::UserRole).toInt();if(callback)callback(layer,selected,value);}
    else {const auto callback=move_selection_requested;if(callback)callback(selected,value);}
}
void LayerTree::activate_move_selection(const QModelIndex& index){
    if(!isEnabled()||!index.isValid()||index.model()!=model())return;
    const auto cell=index.siblingAtColumn(TargetColumn);const bool planes=index.parent().isValid();
    if(planes&&!cell.data(SelectionEnabledRole).toBool())return;
    const bool selected=cell.data(MoveSelectedRole).toBool();
    if(selected&&cell.data(CurrentLayerRole).toBool())return;
    const auto first=index.siblingAtColumn(0);const std::vector<int> target{first.data(planes?Qt::UserRole+1:Qt::UserRole).toInt()};
    if(planes){const auto callback=plane_selection_requested;const int layer=first.data(Qt::UserRole).toInt();if(callback)callback(layer,target,!selected);}
    else {const auto callback=move_selection_requested;if(callback)callback(target,!selected);}
}
void LayerTree::activate_edit_target(const QModelIndex& index){
    if(!isEnabled()||!index.isValid()||index.model()!=model())return;
    const bool repeated=index.siblingAtColumn(0)==currentIndex().siblingAtColumn(0);
    const QPersistentModelIndex target(index.siblingAtColumn(NameColumn));
    const QPointer<LayerTree> alive(this);
    setCurrentIndex(target);
    if(!alive||!target.isValid()||!repeated)return;
    auto* item=itemFromIndex(target);const auto callback=edit_target_reactivated;
    if(item&&callback)callback(item);
}
void LayerTree::cancel_press(){
    reorder_scroll_.stop();reordering_=false;reorder_gap_=-1;reorder_rows_.clear();reorder_parent_=QPersistentModelIndex();
    reorder_valid_={};reorder_commit_={};viewport()->unsetCursor();viewport()->update();
    selecting_layers_=false;selection_anchor_=QPersistentModelIndex();pressed_name_=QPersistentModelIndex();pressed_eye_=QPersistentModelIndex();
}
bool LayerTree::event(QEvent* event){
    if(event->type()==QEvent::ShortcutOverride&&(reordering_||reorder_commit_)){event->accept();return true;}
    if(event->type()==QEvent::WindowDeactivate||event->type()==QEvent::UngrabMouse)cancel_press();
    return QTreeWidget::event(event);
}
bool LayerTree::viewportEvent(QEvent* event){
    // QAbstractScrollArea routes the actual mouse receiver's grab-loss event
    // here; it does not pass through the outer tree's event handler.
    if(event->type()==QEvent::UngrabMouse)cancel_press();
    return QTreeWidget::viewportEvent(event);
}
void LayerTree::activate_visibility(const QModelIndex& index){
    if(!isEnabled()||!index.isValid()||index.model()!=model())return;
    auto* item=itemFromIndex(index.siblingAtColumn(EyeColumn));const auto callback=visibility_clicked;
    if(item&&callback)callback(item);
}
void LayerTree::mouseDoubleClickEvent(QMouseEvent *event) {
    if (columnAt(int(event->position().x())) != NameColumn) {
        pressed_eye_ = QPersistentModelIndex();
        selecting_layers_=false;selection_anchor_=QPersistentModelIndex();
        event->accept();
        return;
    }
    QTreeWidget::mouseDoubleClickEvent(event);
}
void LayerTree::keyPressEvent(QKeyEvent *event) {
    if(reordering_||reorder_commit_){if(event->key()==Qt::Key_Escape)cancel_press();event->accept();return;}
    if (event->key() == Qt::Key_Space) {
        event->accept();
        return;
    }
    QTreeWidget::keyPressEvent(event);
}
void LayerTree::currentChanged(const QModelIndex& current,const QModelIndex& previous){
    const QPointer<LayerTree> alive(this);
    const QPersistentModelIndex target(current);
    // QTreeView adds flat table-cell accessibility notifications to these
    // base view updates. This tree instead addresses its semantic row nodes.
    QAbstractItemView::currentChanged(current,previous);
    if(!alive)return;
    if(allColumnsShowFocus())viewport()->update();
    if(hasFocus())notify_layer_accessibility(this,target,QAccessible::Focus);
}
void LayerTree::selectionChanged(const QItemSelection& selected,const QItemSelection& deselected){
    const QPointer<LayerTree> alive(this);
    const auto rows=[](const QItemSelection& selection){
        QList<QPersistentModelIndex> result;
        QSet<QPersistentModelIndex> seen;
        for(const auto& index:selection.indexes()){
            const QPersistentModelIndex row(index.siblingAtColumn(0));
            if(!seen.contains(row)){seen.insert(row);result.append(row);}
        }
        return result;
    };
    const auto added=rows(selected),removed=rows(deselected);
    QAbstractItemView::selectionChanged(selected,deselected);
    for(const auto& index:removed){if(!alive)return;notify_layer_accessibility(this,index,QAccessible::SelectionRemove);}
    for(const auto& index:added){if(!alive)return;notify_layer_accessibility(this,index,QAccessible::SelectionAdd);}
}
} // namespace paintman
