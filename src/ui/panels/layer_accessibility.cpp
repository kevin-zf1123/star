#include "layer_accessibility.hpp"
#include "layer_tree.hpp"
#include <QAccessibleObject>
#include <QAccessibleWidget>
#include <QApplication>
#include <QHash>
#include <QItemSelectionModel>
#include <QPointer>
#include <QScrollBar>
#include <array>
#include <utility>

namespace paintman {
namespace {
enum class Part { Row, Eye, Target, Name };
class Nodes;
// Each semantic element has its own QObject/cache identity. In particular, no
// row or eye ever borrows the tree's accessibility ID (Qt's Cocoa table bridge
// synthesizes such rows for multi-column item views).
class Node final : public QObject {
public:
    QPointer<LayerTree> tree;
    QPersistentModelIndex index;
    Part part;
    bool retired{};
    Node(Nodes* owner,LayerTree* view,const QModelIndex& row,Part kind);
    bool valid()const{return !retired&&tree&&index.isValid()&&index.model()==tree->model();}
};
class Nodes final : public QObject {
public:
    QPointer<LayerTree> tree;
    bool resetting{};
    QHash<QPersistentModelIndex,std::array<QPointer<Node>,4>> rows;
    explicit Nodes(LayerTree* view):QObject(view),tree(view){
        setObjectName("layer-accessibility-nodes");
        connect(view->model(),&QAbstractItemModel::modelAboutToBeReset,this,[this]{
            resetting=true;
            const auto old=std::exchange(rows,{});
            for(const auto& parts:old)for(const auto& node:parts)if(node){node->retired=true;node->deleteLater();}
        });
        connect(view->model(),&QAbstractItemModel::modelReset,this,[this]{resetting=false;notify(QAccessible::ObjectReorder);});
        connect(view->model(),&QAbstractItemModel::rowsInserted,this,[this]{notify(QAccessible::ObjectReorder);});
        connect(view->model(),&QAbstractItemModel::rowsRemoved,this,[this]{
            for(auto it=rows.begin();it!=rows.end();)if(!it.key().isValid()){
                for(const auto& node:it.value())if(node){node->retired=true;node->deleteLater();}
                it=rows.erase(it);
            }else ++it;
            notify(QAccessible::ObjectReorder);
        });
        connect(view->model(),&QAbstractItemModel::dataChanged,this,[this](const QModelIndex& first,const QModelIndex& last,const QList<int>& roles){
            const QPointer<Nodes> alive(this);notify(QAccessible::VisibleDataChanged);
            if(!alive||!tree||!QAccessible::isActive()||first.column()>LayerTree::TargetColumn||last.column()<LayerTree::TargetColumn)return;
            if(!roles.isEmpty()&&!roles.contains(LayerTree::MoveSelectedRole)&&!roles.contains(LayerTree::CurrentLayerRole)&&!roles.contains(LayerTree::SelectionEnabledRole))return;
            const auto model=QPointer<QAbstractItemModel>(tree->model());const QPersistentModelIndex parent(first.parent());
            for(int row=first.row();row<=last.row();++row){
                if(!alive||!tree||!model)return;
                auto* target=node(model->index(row,0,parent),Part::Target);if(!target)continue;
                QAccessible::State state;state.checked=true;state.disabled=true;
                QAccessibleStateChangeEvent event(target,state);QAccessible::updateAccessibility(&event);
            }
        });
        connect(view->selectionModel(),&QItemSelectionModel::selectionChanged,this,[this]{notify(QAccessible::SelectionWithin);});
        connect(view,&QTreeView::expanded,this,[this]{notify(QAccessible::ObjectReorder);});
        connect(view,&QTreeView::collapsed,this,[this]{notify(QAccessible::ObjectReorder);});
    }
    void notify(QAccessible::Event type){if(tree&&QAccessible::isActive()){QAccessibleEvent event(tree,type);QAccessible::updateAccessibility(&event);}}
    Node* node(QModelIndex index,Part part){
        if(resetting||!tree||!index.isValid()||index.model()!=tree->model())return nullptr;
        index=index.siblingAtColumn(0);auto& parts=rows[QPersistentModelIndex(index)];auto& value=parts[std::size_t(part)];
        if(!value)value=new Node(this,tree,index,part);
        return value;
    }
};
Node::Node(Nodes* owner,LayerTree* view,const QModelIndex& row,Part kind):QObject(owner),tree(view),index(row),part(kind){}
Nodes* nodes(LayerTree* tree){return tree?dynamic_cast<Nodes*>(tree->findChild<QObject*>("layer-accessibility-nodes",Qt::FindDirectChildrenOnly)):nullptr;}
QAccessibleInterface* element(LayerTree* tree,const QModelIndex& index,Part part){auto* owner=nodes(tree);auto* node=owner?owner->node(index,part):nullptr;return node?QAccessible::queryAccessibleInterface(node):nullptr;}
bool hidden(const Node* node){
    if(!node||!node->valid()||!node->tree->isVisible())return true;
    const auto* tree=node->tree.data();
    for(QModelIndex index=node->index;index.isValid()&&index!=tree->rootIndex();index=index.parent()){
        if(tree->isRowHidden(index.row(),index.parent()))return true;
        if(index.parent().isValid()&&index.parent()!=tree->rootIndex()&&!tree->isExpanded(index.parent()))return true;
    }
    return false;
}
QRect node_rect(const Node* node){
    if(hidden(node))return {};
    const auto* tree=node->tree.data();const int column=node->part==Part::Eye?0:node->part==Part::Target?LayerTree::TargetColumn:LayerTree::NameColumn;
    auto local=tree->visualRect(QModelIndex(node->index).siblingAtColumn(column));
    if(node->part==Part::Row){local.setLeft(0);local.setWidth(tree->viewport()->width());}
    local=local.intersected(tree->viewport()->rect());if(local.isEmpty())return {};
    return {tree->viewport()->mapToGlobal(local.topLeft()),local.size()};
}
bool select_node(Node* node){
    if(!node||!node->valid()||!node->tree->isEnabled())return false;
    QPointer<LayerTree> tree=node->tree;const QPersistentModelIndex index=node->index;
    tree->scrollTo(QModelIndex(index).siblingAtColumn(LayerTree::NameColumn));
    if(!tree||!index.isValid())return false;
    tree->setFocus(Qt::OtherFocusReason);
    if(!tree||!index.isValid())return false;
    tree->activate_edit_target(QModelIndex(index).siblingAtColumn(LayerTree::NameColumn));
    // Selection callbacks may rebuild or destroy the tree. Nothing below reads
    // the node, interface, model index or widget after that callback.
    return true;
}
class AccessibleNode final : public QAccessibleObject,public QAccessibleActionInterface {
    Node* node()const{return dynamic_cast<Node*>(object());}
public:
    explicit AccessibleNode(Node* node):QAccessibleObject(node){}
    bool isValid()const override{const auto* n=node();return n&&n->valid();}
    QWindow* window()const override{const auto* n=node();return n&&n->valid()?n->tree->window()->windowHandle():nullptr;}
    QAccessibleInterface* parent()const override{
        const auto* n=node();if(!n||!n->valid())return nullptr;
        if(n->part!=Part::Row)return element(n->tree,n->index,Part::Row);
        if(n->index.parent().isValid()&&n->index.parent()!=n->tree->rootIndex())return element(n->tree,n->index.parent(),Part::Row);
        return QAccessible::queryAccessibleInterface(n->tree);
    }
    int childCount()const override{const auto* n=node();return n&&n->valid()&&n->part==Part::Row?3+n->tree->model()->rowCount(n->index):0;}
    QAccessibleInterface* child(int index)const override{
        const auto* n=node();if(!n||!n->valid()||n->part!=Part::Row||index<0||index>=childCount())return nullptr;
        if(index<3)return element(n->tree,n->index,index==0?Part::Eye:index==1?Part::Target:Part::Name);
        return element(n->tree,n->tree->model()->index(index-3,0,n->index),Part::Row);
    }
    int indexOfChild(const QAccessibleInterface* child)const override{
        if(!child)return -1;
        for(int i=0;i<childCount();++i)if(this->child(i)==child)return i;
        return -1;
    }
    QAccessibleInterface* childAt(int x,int y)const override{
        for(int i=0;i<childCount();++i)if(auto* item=child(i);item&&item->rect().contains(x,y))return item;
        return nullptr;
    }
    QRect rect()const override{return node_rect(node());}
    QString text(QAccessible::Text type)const override{
        const auto* n=node();if(!n||!n->valid())return {};
        const auto name=QModelIndex(n->index).siblingAtColumn(LayerTree::NameColumn).data().toString();
        const bool visible=n->index.data(Qt::CheckStateRole).toInt()==Qt::Checked;
        if(n->part==Part::Target){
            const auto cell=QModelIndex(n->index).siblingAtColumn(LayerTree::TargetColumn);
            const bool layer=!n->index.parent().isValid();const bool selectable=layer||cell.data(LayerTree::SelectionEnabledRole).toBool();
            if(type==QAccessible::Name)return name+(selectable?QStringLiteral("，移动选择"):QStringLiteral("，编辑标记"));
            if(!selectable)return type==QAccessible::Description&&cell.data(LayerTree::TargetRole).toBool()?QStringLiteral("当前编辑目标"):QString{};
            if(type==QAccessible::Value)return cell.data(LayerTree::MoveSelectedRole).toBool()?QStringLiteral("参与移动"):QStringLiteral("未参与移动");
            if(type==QAccessible::Description)return cell.data(LayerTree::CurrentLayerRole).toBool()?QStringLiteral("当前对象始终参与移动"):QStringLiteral("切换是否参与组移动；不切换编辑目标");
            return {};
        }
        if(type==QAccessible::Name)return n->part==Part::Eye?name+QStringLiteral("，显示开关"):name;
        if(type==QAccessible::Value)return visible?QStringLiteral("显示"):QStringLiteral("隐藏");
        if(type==QAccessible::Description){
            if(n->part==Part::Eye)return visible?QStringLiteral("当前显示；按下隐藏此图层或平面"):QStringLiteral("当前隐藏；按下显示此图层或平面");
            const bool target=QModelIndex(n->index).siblingAtColumn(LayerTree::TargetColumn).data(LayerTree::TargetRole).toBool();
            return (target?QStringLiteral("当前编辑目标；"):QStringLiteral("选择为编辑目标；"))+(visible?QStringLiteral("显示"):QStringLiteral("隐藏"));
        }
        return {};
    }
    QAccessible::Role role()const override{
        const auto* n=node();if(!n)return QAccessible::NoRole;
        if(n->part==Part::Target)return !n->index.parent().isValid()||QModelIndex(n->index).siblingAtColumn(LayerTree::TargetColumn).data(LayerTree::SelectionEnabledRole).toBool()?QAccessible::CheckBox:QAccessible::StaticText;
        return n->part==Part::Row?QAccessible::TreeItem:n->part==Part::Eye?QAccessible::CheckBox:QAccessible::Button;
    }
    QAccessible::State state()const override{
        QAccessible::State state;const auto* n=node();
        if(!n||!n->valid()){state.invalid=true;state.invisible=true;return state;}
        state.disabled=!n->tree->isEnabled();state.invisible=hidden(n);state.offscreen=!state.invisible&&rect().isEmpty();
        if(n->part==Part::Target){
            const auto cell=QModelIndex(n->index).siblingAtColumn(LayerTree::TargetColumn);
            state.checkable=!n->index.parent().isValid()||cell.data(LayerTree::SelectionEnabledRole).toBool();state.checked=state.checkable&&cell.data(LayerTree::MoveSelectedRole).toBool();
            state.readOnly=!state.checkable;state.disabled|=cell.data(LayerTree::CurrentLayerRole).toBool();
        }else if(n->part==Part::Eye){state.checkable=true;state.checked=n->index.data(Qt::CheckStateRole).toInt()==Qt::Checked;}
        else {state.selectable=true;state.selected=n->tree->selectionModel()->isRowSelected(n->index.row(),n->index.parent());state.focusable=true;state.focused=n->tree->hasFocus()&&n->tree->currentIndex().siblingAtColumn(0)==n->index;}
        if(n->part==Part::Row){state.expandable=n->tree->model()->rowCount(n->index)>0;state.expanded=state.expandable&&n->tree->isExpanded(n->index);state.collapsed=state.expandable&&!state.expanded;}
        return state;
    }
    void* interface_cast(QAccessible::InterfaceType type)override{return type==QAccessible::ActionInterface?static_cast<QAccessibleActionInterface*>(this):nullptr;}
    QStringList actionNames()const override{
        const auto* n=node();if(!n||!n->valid())return {};
        // Cocoa translates AXPress on a CheckBox to toggleAction, regardless
        // of the public action's spelling. No physical key is bound to it.
        if(n->part==Part::Target)return !n->index.parent().isValid()||QModelIndex(n->index).siblingAtColumn(LayerTree::TargetColumn).data(LayerTree::SelectionEnabledRole).toBool()?QStringList{toggleAction()}:QStringList{};
        if(n->part==Part::Eye)return {toggleAction()};
        QStringList actions{pressAction(),setFocusAction()};if(n->part==Part::Row&&n->tree->model()->rowCount(n->index))actions.append(toggleAction());return actions;
    }
    QStringList keyBindingsForAction(const QString&)const override{return {};}
    void doAction(const QString& action)override{
        auto* n=node();if(!n||!n->valid()||state().disabled||state().invisible)return;
        if(n->part==Part::Target){if(action==toggleAction()||action==pressAction()){const QPointer<LayerTree> tree=n->tree;const QPersistentModelIndex index=n->index;tree->activate_move_selection(index);}return;}
        if(n->part==Part::Eye){if(action==toggleAction()||action==pressAction()){const QPointer<LayerTree> tree=n->tree;const QPersistentModelIndex index=n->index;tree->activate_visibility(index);}return;}
        if(action==pressAction()||action==setFocusAction()){select_node(n);return;}
        if(action==toggleAction()&&n->part==Part::Row){const QPointer<LayerTree> tree=n->tree;const QPersistentModelIndex index=n->index;const bool expanded=tree->isExpanded(index);tree->setExpanded(index,!expanded);}
    }
};
class AccessibleLayerTree final : public QAccessibleWidget,public QAccessibleSelectionInterface {
    LayerTree* tree()const{return dynamic_cast<LayerTree*>(object());}
public:
    explicit AccessibleLayerTree(LayerTree* tree):QAccessibleWidget(tree,QAccessible::Tree,QStringLiteral("图层和平面")){}
    int childCount()const override{auto* t=tree();auto* n=nodes(t);return t&&n&&!n->resetting?t->model()->rowCount(t->rootIndex()):0;}
    QAccessibleInterface* child(int index)const override{auto* t=tree();return t&&index>=0&&index<childCount()?element(t,t->model()->index(index,0,t->rootIndex()),Part::Row):nullptr;}
    int indexOfChild(const QAccessibleInterface* child)const override{if(!child)return -1;for(int i=0;i<childCount();++i)if(this->child(i)==child)return i;return -1;}
    QAccessibleInterface* childAt(int x,int y)const override{
        auto* t=tree();if(!t)return nullptr;const auto index=t->indexAt(t->viewport()->mapFromGlobal(QPoint(x,y)));
        if(!index.isValid())return nullptr;return element(t,index,index.column()==0?Part::Eye:index.column()==LayerTree::NameColumn?Part::Name:Part::Target);
    }
    QAccessibleInterface* focusChild()const override{auto* t=tree();return t&&t->hasFocus()?element(t,t->currentIndex(),Part::Row):nullptr;}
    void* interface_cast(QAccessible::InterfaceType type)override{
        if(type==QAccessible::SelectionInterface)return static_cast<QAccessibleSelectionInterface*>(this);
        if(type==QAccessible::TableInterface||type==QAccessible::TableCellInterface)return nullptr;
        return QAccessibleWidget::interface_cast(type);
    }
    QList<QAccessibleInterface*> selectedItems()const override{
        QList<QAccessibleInterface*> result;auto* t=tree();auto* n=nodes(t);if(!t||!n||n->resetting)return result;
        for(const auto& index:t->selectionModel()->selectedRows(0))if(auto* item=element(t,index,Part::Row);item&&item->isValid())result.append(item);
        return result;
    }
    int selectedItemCount()const override{return selectedItems().size();}
    bool select(QAccessibleInterface* item)override{
        auto* n=item?dynamic_cast<Node*>(item->object()):nullptr;
        return n&&n->tree==tree()&&n->part==Part::Row&&select_node(n);
    }
    bool unselect(QAccessibleInterface* item)override{
        auto* n=item?dynamic_cast<Node*>(item->object()):nullptr;if(!n||!n->valid()||n->tree!=tree()||n->part!=Part::Row)return false;
        const QPointer<LayerTree> t=n->tree;const QPersistentModelIndex index=n->index;t->selectionModel()->select(index,QItemSelectionModel::Deselect|QItemSelectionModel::Rows);return true;
    }
    bool selectAll()override{return false;}
    bool clear()override{auto* t=tree();if(!t)return false;t->clearSelection();return true;}
};
QAccessibleInterface* factory(const QString&,QObject* object){
    if(auto* tree=dynamic_cast<LayerTree*>(object))return new AccessibleLayerTree(tree);
    if(auto* node=dynamic_cast<Node*>(object))return new AccessibleNode(node);
    return nullptr;
}
}
void install_layer_accessibility(LayerTree* tree){
    static const bool installed=[] {QAccessible::installFactory(factory);return true;}();(void)installed;
    if(!nodes(tree))new Nodes(tree);
    // QTreeWidget's base constructor can publish a model-reset event before
    // this derived constructor runs. With accessibility already active, Qt
    // may therefore have cached its default table interface for this object.
    // There are no application rows yet: replace that one construction-time
    // interface before this LayerTree can be shown or populated.
    if(auto* existing=QAccessible::queryAccessibleInterface(tree);existing&&existing->tableInterface())
        QAccessible::deleteAccessibleInterface(QAccessible::uniqueId(existing));
    auto* installed_interface=QAccessible::queryAccessibleInterface(tree);
    Q_ASSERT(installed_interface&&!installed_interface->tableInterface());
}
void notify_layer_accessibility(LayerTree* tree,const QModelIndex& index,QAccessible::Event type){
    if(!QAccessible::isActive())return;
    auto* owner=nodes(tree);auto* node=owner?owner->node(index,Part::Row):nullptr;
    if(!node||!node->valid())return;
    QAccessibleEvent event(node,type);
    QAccessible::updateAccessibility(&event);
}
}
