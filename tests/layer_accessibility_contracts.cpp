#include "panels/layer_tree.hpp"
#include <QAccessible>
#include <QApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QTreeWidget>
#include <private/qguiapplication_p.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformaccessibility.h>
#include <iostream>
namespace {
int checks{};
struct AccessibleNotice { QAccessible::Event type; QObject* object; int child; };
QList<AccessibleNotice>* notices{};
void record_notice(QAccessibleEvent* event){
    if(notices){auto* iface=event->accessibleInterface();notices->append({event->type(),iface?iface->object():nullptr,event->child()});}
}
struct NoticeCapture {
    QList<AccessibleNotice> events;
    QAccessible::UpdateHandler previous;
    NoticeCapture():previous(QAccessible::installUpdateHandler(record_notice)){notices=&events;}
    ~NoticeCapture(){QAccessible::installUpdateHandler(previous);notices=nullptr;}
};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();}
QTreeWidgetItem* add(QTreeWidget* tree,QTreeWidgetItem* parent,const QString& name){
    auto* item=parent?new QTreeWidgetItem(parent,{QString{},QString{},name}):new QTreeWidgetItem(tree,{QString{},QString{},name});item->setFlags(item->flags()&~Qt::ItemIsUserCheckable);item->setCheckState(0,Qt::Checked);return item;
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    try{
        auto* platform=QGuiApplicationPrivate::platformIntegration()->accessibility();
        check(platform,"offscreen fixture has an accessibility backend");
        platform->setActive(true);
        check(QAccessible::isActive(),"fixture activates the backend rather than only notifying activation observers");
        for(int i=0;i<2;++i){paintman::LayerTree active_tree;auto* iface=QAccessible::queryAccessibleInterface(&active_tree);check(iface&&!iface->tableInterface(),"already-active accessibility never retains the base constructor table interface");}
        QTreeWidget ordinary;ordinary.setColumnCount(3);check(QAccessible::queryAccessibleInterface(&ordinary)->tableInterface(),"ordinary Qt trees keep their original accessible table interface");
        auto* tree=new paintman::LayerTree;tree->resize(330,220);auto* layer=add(tree,nullptr,"ImportedImage");auto* color=add(tree,layer,"Color");auto* shadow=add(tree,nullptr,"背涂参考 · Shadow");layer->setExpanded(true);tree->show();tree->activateWindow();drain();
        auto* root=QAccessible::queryAccessibleInterface(tree);check(root&&root->role()==QAccessible::Tree&&!root->tableInterface()&&!root->tableCellInterface(),"LayerTree exposes semantic Tree without the Cocoa table bridge");
        auto* selection=root->selectionInterface();check(selection&&root->childCount()==2,"root exposes its layer rows and selection interface");auto* first=root->child(0);auto* eye=first->child(0);auto* target=first->child(1);auto* name=first->child(2);auto* child=first->child(3);
        check(first->role()==QAccessible::TreeItem&&first->childCount()==4&&first->parent()==root&&child->parent()==first,"hierarchical rows contain eye, move selection, name and child-plane rows");
        check(root->indexOfChild(first)==0&&first->indexOfChild(child)==3&&first->indexOfChild(eye)==0,"parent child index mapping is stable");
        const auto root_id=QAccessible::uniqueId(root),row_id=QAccessible::uniqueId(first),eye_id=QAccessible::uniqueId(eye);check(root_id!=row_id&&row_id!=eye_id&&root_id!=eye_id,"root row and eye have independent accessibility cache identities");
        for(int i=0;i<30;++i)check(root->child(0)==first&&first->child(0)==eye&&!first->tableInterface()&&!eye->tableCellInterface(),"repeated bridge queries reuse valid non-table interfaces");
        check(first->text(QAccessible::Name)=="ImportedImage"&&child->text(QAccessible::Name)=="Color"&&root->child(1)->text(QAccessible::Name).contains("背涂参考"),"layer and plane display names remain readable");
        check(eye->role()==QAccessible::CheckBox&&eye->state().checked&&eye->actionInterface()->actionNames()==QStringList{QAccessibleActionInterface::toggleAction()},"eye advertises a checked explicit toggle action");
        check(eye->actionInterface()->keyBindingsForAction(QAccessibleActionInterface::toggleAction()).isEmpty(),"eye does not advertise Space as a shortcut");
        int visibility_calls=0;tree->visibility_clicked=[&](QTreeWidgetItem* item){++visibility_calls;item->setCheckState(0,item->checkState(0)==Qt::Checked?Qt::Unchecked:Qt::Checked);};
        eye->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(visibility_calls==1&&!eye->state().checked&&first->text(QAccessible::Value)=="隐藏","assistive eye press follows the explicit visibility operation");
        name->actionInterface()->doAction(QAccessibleActionInterface::pressAction());check(tree->currentItem()==layer&&selection->selectedItemCount()==1&&selection->selectedItem(0)==first&&first->state().selected,"name press selects a stable row without toggling visibility");
        layer->setData(0,Qt::UserRole,0);shadow->setData(0,Qt::UserRole,1);
        layer->setData(1,paintman::LayerTree::CurrentLayerRole,true);layer->setData(1,paintman::LayerTree::MoveSelectedRole,true);
        auto* other_target=root->child(1)->child(1);int move_selection_calls{};
        tree->move_selection_requested=[&](const std::vector<int>& ids,bool selected){
            ++move_selection_calls;
            for(const auto id:ids)if(id==1)shadow->setData(1,paintman::LayerTree::MoveSelectedRole,selected);
        };
        check(target->role()==QAccessible::CheckBox&&target->state().checked&&target->state().disabled,
              "current-owner move selection is exposed as a protected checked control");
        target->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
        check(move_selection_calls==0,"assistive selection cannot unselect the current owner");
        {
            NoticeCapture capture;other_target->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
            bool checked=false,flat=false;
            for(const auto& notice:capture.events){
                checked|=notice.type==QAccessible::StateChanged&&notice.object==other_target->object();
                flat|=notice.object==tree&&notice.child>=0;
            }
            check(move_selection_calls==1&&other_target->state().checked&&checked&&!flat,
                  "assistive move selection publishes the checkbox state through its semantic identity");
        }
        check(tree->currentItem()==layer&&selection->selectedItemCount()==1&&selection->selectedItem(0)==first,
              "move membership remains independent of accessible row focus and selection");
        check(child->child(1)->role()==QAccessible::StaticText&&child->child(1)->actionInterface()->actionNames().isEmpty(),
              "child pencil marker does not advertise a layer-membership checkbox");
        color->setData(0,Qt::UserRole,0);color->setData(0,Qt::UserRole+1,0);color->setData(1,paintman::LayerTree::SelectionEnabledRole,true);
        int plane_calls{};tree->plane_selection_requested=[&](int owner,const std::vector<int>& ids,bool selected){
            check(owner==0&&ids==std::vector<int>{0},"accessible plane selection routes the owner and plane index");++plane_calls;color->setData(1,paintman::LayerTree::MoveSelectedRole,selected);
        };
        auto* plane_target=child->child(1);check(plane_target->role()==QAccessible::CheckBox&&plane_target->state().checkable,
            "current-owner plane marker exposes an accessible group checkbox");
        plane_target->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(plane_calls==1&&plane_target->state().checked,"assistive plane toggle updates group membership");
        color->setData(1,paintman::LayerTree::CurrentLayerRole,true);plane_target->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
        check(plane_calls==1&&plane_target->state().disabled,"current plane remains selected under accessible toggling");
        color->setData(1,paintman::LayerTree::SelectionEnabledRole,false);color->setData(1,paintman::LayerTree::CurrentLayerRole,false);
        check(root->childAt(other_target->rect().center().x(),other_target->rect().center().y())==other_target,
              "second-column hit testing resolves the move selection control");
        QKeyEvent space(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(tree,&space);check(visibility_calls==1,"keyboard Space remains suppressed");
        {
            NoticeCapture capture;
            check(selection->select(child)&&tree->currentItem()==color&&selection->selectedItems().front()==child,"selection interface selects child planes");
            bool focused=false,selected=false,flat=false;
            for(const auto& notice:capture.events){
                focused|=notice.type==QAccessible::Focus&&notice.object==child->object();
                selected|=notice.type==QAccessible::SelectionAdd&&notice.object==child->object();
                flat|=notice.object==tree&&notice.child>=0;
            }
            check(focused&&selected,"native focus and selection notifications identify the semantic child plane");
            check(!flat,"semantic layer events never contain Qt flat table cell indexes");
        }
        color->setData(1,paintman::LayerTree::TargetRole,true);check(child->text(QAccessible::Description).contains("当前编辑目标"),"editing target is available to readers");
        check(!eye->rect().isEmpty()&&root->childAt(eye->rect().center().x(),eye->rect().center().y())==eye,"eye hit geometry is in viewport-adjusted global coordinates");
        layer->setExpanded(false);check(first->state().collapsed&&child->state().invisible&&child->rect().isEmpty(),"collapsed descendants are not exposed as visible cells");first->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(first->state().expanded&&!child->state().invisible,"row disclosure action expands the hierarchy");
        const auto child_id=QAccessible::uniqueId(child);tree->clear();check(!first->isValid()&&!eye->isValid()&&!child->isValid()&&root->childCount()==0,"model reset invalidates all retained semantic nodes safely");eye->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(visibility_calls==1,"stale eye action cannot modify a replacement model");
        add(tree,nullptr,"Replacement");auto* replacement=root->child(0);check(replacement&&replacement!=first&&QAccessible::uniqueId(replacement)!=row_id,"replacement rows never reuse a retired row identity");drain();check(!QAccessible::accessibleInterface(row_id)&&!QAccessible::accessibleInterface(eye_id)&&!QAccessible::accessibleInterface(child_id)&&QAccessible::accessibleInterface(root_id)==root,"deferred node cleanup removes only node cache entries");
        for(int i=0;i<40;++i){tree->clear();auto* item=add(tree,nullptr,QString::number(i));tree->setCurrentItem(item);auto* current=root->child(0);const auto id=QAccessible::uniqueId(current);check(selection->selectedItems().value(0)==current&&QAccessible::accessibleInterface(root_id)==root,"repeated resets preserve the root and current selection");tree->clear();drain();check(!QAccessible::accessibleInterface(id),"retired row caches are bounded across repeated rebuilds");}
        add(tree,nullptr,"Final");const auto final_id=QAccessible::uniqueId(root->child(0));delete tree;drain();check(!QAccessible::accessibleInterface(root_id)&&!QAccessible::accessibleInterface(final_id),"tree destruction releases root and semantic-node cache entries");
        auto* deleting=new paintman::LayerTree;auto* deleting_item=add(deleting,nullptr,"Delete owner");deleting->show();drain();auto* deleting_root=QAccessible::queryAccessibleInterface(deleting);auto* deleting_eye=deleting_root->child(0)->child(0);const auto deleting_id=QAccessible::uniqueId(deleting_eye);QPointer<paintman::LayerTree> alive(deleting);deleting->visibility_clicked=[deleting](QTreeWidgetItem*){delete deleting;};deleting_eye->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());check(!alive&&!QAccessible::accessibleInterface(deleting_id),"eye callbacks may destroy their owner without subsequent interface access");(void)shadow;(void)deleting_item;
        auto* deleting_selection=new paintman::LayerTree;add(deleting_selection,nullptr,"Delete selection owner");deleting_selection->show();drain();
        auto* selection_target=QAccessible::queryAccessibleInterface(deleting_selection)->child(0)->child(1);
        const auto selection_id=QAccessible::uniqueId(selection_target);QPointer<paintman::LayerTree> selection_alive(deleting_selection);
        deleting_selection->move_selection_requested=[deleting_selection](const std::vector<int>&,bool){delete deleting_selection;};
        selection_target->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
        check(!selection_alive&&!QAccessible::accessibleInterface(selection_id),"move selection action may destroy its owner without reading retired nodes");
        std::cout<<checks<<" layer accessibility contracts passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
