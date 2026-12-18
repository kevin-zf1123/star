#include "main_window.hpp"
#include "panels/layer_tree.hpp"
#include "panels/light_table.hpp"
#include "sidebar_workspace.hpp"
#include "platform_paths.hpp"
#include <QApplication>
#include <QAction>
#include <QFocusEvent>
#include <QHeaderView>
#include <QDialog>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QToolButton>
#include <iostream>
namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();}}
QAction* action(paintman::MainWindow& w,const char* name){auto* a=w.findChild<QAction*>(name);if(!a)throw std::runtime_error(name);return a;}
void mouse(QWidget* w,QEvent::Type type,QPoint global){QMouseEvent e(type,QPointF(w->mapFromGlobal(global)),QPointF(global),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(w,&e);}
void click(QWidget* w,QPoint local){const auto point=w->mapToGlobal(local);mouse(w,QEvent::MouseButtonPress,point);mouse(w,QEvent::MouseButtonRelease,point);drain();}
QTreeWidgetItem* row(QTreeWidget* tree,int layer,int plane){for(int i=0;i<tree->topLevelItemCount();++i){auto* item=tree->topLevelItem(i);if(item->data(0,Qt::UserRole).toInt()!=layer)continue;if(plane<0)return item;for(int j=0;j<item->childCount();++j)if(item->child(j)->data(0,Qt::UserRole+1).toInt()==plane)return item->child(j);}return nullptr;}
QPoint cell(QTreeWidget* tree,QTreeWidgetItem* item,int column){return {tree->columnViewportPosition(column)+tree->columnWidth(column)/2,tree->visualItemRect(item).center().y()};}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("WorkspaceUX");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        auto data=retas::make_document(40,30);auto& base=data.layers.front();base.common.name=retas::ascii("ImportedImage");base.planes.front().common.name=retas::ascii("MainLine");auto color=base.planes.front();color.common.name=retas::ascii("Color");base.planes.push_back(color);auto shadow=base;shadow.common.name=retas::ascii("Shadow");shadow.planes[0].common.name=retas::ascii("BoundaryLine");shadow.planes[1].common.name=retas::ascii("ShadowPaint");data.layers.push_back(shadow);
        const auto a_path=temp.path()+"/A.cel",b_path=temp.path()+"/B.cel";retas::write_file_atomic(paintman::native_path(a_path),retas::encode_cel(data));retas::write_file_atomic(paintman::native_path(b_path),retas::encode_cel(retas::make_document(40,30)));
        paintman::MainWindow w;w.show();w.activateWindow();w.open_file(a_path);drain();auto* a=w.active_canvas();const auto a_owner=a->document;auto* area=w.findChild<QMdiArea*>();auto* a_host=area->activeSubWindow();
        auto* side=dynamic_cast<paintman::SidebarWorkspace*>(w.findChild<QObject*>("sidebar-workspace"));side->reveal_panel("WINDOW_LAYER");drain();auto* tree=dynamic_cast<paintman::LayerTree*>(w.findChild<QTreeWidget*>("layer-plane-tree"));check(tree&&tree->columnCount()==3,"layer panel has independent eye, target and name columns");tree->expandAll();drain();
        check(row(tree,1,-1)->text(2).contains("背涂参考")&&row(tree,1,1)->text(2).contains("背涂参考"),"Shadow names gain a display-only back-paint alias");
        const auto generation=a_owner->state_generation();click(tree->viewport(),cell(tree,row(tree,0,1),2));check(a_owner->data.current_layer==0&&a_owner->data.layers[0].current_plane==1,"name click selects the edit target");check(a_owner->state_generation()==generation&&!a_owner->modified(),"name click never toggles visibility or adds history");
        check(row(tree,0,1)->data(1,paintman::LayerTree::TargetRole).toBool(),"selected editing plane has a pencil marker");QKeyEvent space(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(tree,&space);check(a_owner->data.layers[0].planes[1].common.flags[1]&&a_owner->state_generation()==generation,"Space after name selection does not hide a plane");
        click(tree->viewport(),cell(tree,row(tree,0,1),0));check(!a_owner->data.layers[0].planes[1].common.flags[1]&&a_owner->data.layers[0].planes[0].common.flags[1]&&a_owner->data.layers[1].planes[1].common.flags[1],"only the clicked plane visibility changes");const auto hidden_generation=a_owner->state_generation();QApplication::sendEvent(tree,&space);check(a_owner->state_generation()==hidden_generation&&!a_owner->data.layers[0].planes[1].common.flags[1],"Space after an eye click does not toggle again");action(w,"EDIT_UNDO")->trigger();check(!a_owner->data.layers[0].planes[1].common.flags[1]&&a_owner->modified()&&!a_owner->can_undo(),"row eye is serialized and dirty without owning an undo item");
        tree->expandAll();click(tree->viewport(),cell(tree,row(tree,1,-1),0));check(!a_owner->data.layers[1].common.flags[1]&&a_owner->data.layers[1].planes[1].common.flags[1],"layer visibility does not overwrite independent child visibility");action(w,"FILE_SAVE")->trigger();auto saved=retas::decode_cel(retas::read_file(paintman::native_path(a_path)));check(saved.layers[1].common.name==retas::ascii("Shadow")&&saved.layers[1].planes[1].common.name==retas::ascii("ShadowPaint")&&!saved.layers[1].common.flags[1],"save preserves original name bytes and independent visibility");
        side->resize_column(side->panel_column("WINDOW_LAYER"),110);drain();check(tree->columnViewportPosition(0)==0&&tree->columnWidth(0)>=24&&tree->viewport()->width()>=tree->columnWidth(0),"eye lane stays accessible in a narrow panel");
        w.open_file(b_path);drain();auto* b=w.active_canvas();auto* b_host=area->activeSubWindow();const auto b_owner=b->document;b->set_view_transform(2.25,{17,-9});const auto zoom=b->zoom();const auto pan=b->pan();b_owner->transact("fixture",[](retas::DocumentData& d){d.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(3,4,5));});b->refresh();const auto b_generation=b_owner->state_generation();
        auto* light=w.findChild<QWidget*>("light-table-panel");(void)light;
        paintman::LightTablePanel* light_panel{};for(auto* child:w.findChildren<QWidget*>())if(auto* p=dynamic_cast<paintman::LightTablePanel*>(child))light_panel=p;check(light_panel,"fixture has a LightTable panel");const auto model=light_panel->model();
        action(w,"WINDOW_DETACH")->trigger();drain();check(b_host->isWindow()&&w.active_canvas()==b,"fixture establishes detached B as command owner");
        side->reveal_panel("WINDOW_LAYER");drain();
        const auto layer_column=side->panel_column("WINDOW_COLORPALETTE");auto* layer_dock=w.findChild<QDockWidget*>("WINDOW_LAYER");
        auto* panel_header=layer_dock->findChild<QWidget*>("sidebar-panel-header");
        b_host->raise();drain();const auto panel_drop=b->mapToGlobal(b->rect().center());
        auto* panel_hit=QApplication::widgetAt(panel_drop);check(panel_hit&&(panel_hit==b_host||b_host->isAncestorOf(panel_hit)),"panel drop fixture hits the detached drawing window");
        mouse(panel_header,QEvent::MouseButtonPress,panel_header->mapToGlobal(panel_header->rect().center()));mouse(panel_header,QEvent::MouseMove,panel_drop);mouse(panel_header,QEvent::MouseButtonRelease,panel_drop);drain();
        check(side->column_widget(side->panel_column("WINDOW_LAYER"))->isFloating(),"panel release over a detached drawing floats the original panel");
        check(w.active_canvas()==b&&b->document==b_owner&&b_owner->state_generation()==b_generation&&b_owner->modified()&&b->zoom()==zoom&&b->pan()==pan&&light_panel->model()==model,"panel tear-off preserves detached owner, document history, dirty flag and view state");
        check(side->move_panel("WINDOW_LAYER",layer_column),"floating layer panel redocks to the color column");drain();
        check(w.active_canvas()==b&&b_owner->state_generation()==b_generation&&b->zoom()==zoom&&b->pan()==pan,"panel redock preserves the detached document and view");
        QMetaObject::invokeMethod(area,"subWindowActivated",Qt::DirectConnection,Q_ARG(QMdiSubWindow*,a_host));QEvent activation(QEvent::WindowActivate);QApplication::sendEvent(a_host,&activation);QFocusEvent automatic_focus(QEvent::FocusIn,Qt::ActiveWindowFocusReason);QApplication::sendEvent(a,&automatic_focus);side->reveal_panel("WINDOW_SUBPALETTE");drain();check(w.active_canvas()==b&&light_panel->model()==model,"all three passive activation paths preserve detached owner through panel interaction");
        {
            QDialog modal(&w);modal.setWindowModality(Qt::ApplicationModal);auto* layout=new QVBoxLayout(&modal);auto* pages=new QTabWidget(&modal);auto* input=new QLineEdit;pages->addTab(input,"One");pages->addTab(new QWidget,"Two");layout->addWidget(pages);modal.show();input->setFocus();drain();
            const auto binding=QKeySequence::keyBindings(QKeySequence::NextChild).front()[0];QKeyEvent next(QEvent::KeyPress,binding.key(),binding.keyboardModifiers());QApplication::sendEvent(input,&next);check(w.active_canvas()==b,"parented modal dialog navigation never changes the underlying document owner");modal.close();drain();
        }
        a->tool="HAND";click(a,QPoint(20,45));check(w.active_canvas()==a,"explicit canvas click selects the MDI drawing");w.open_file(b_path);check(w.active_canvas()==b,"explicit open selects the existing detached drawing");w.open_file(a_path);check(w.active_canvas()==a,"explicit open selects an existing MDI drawing despite detached previous owner");w.open_file(b_path);
        w.activateWindow();drain();check(w.active_canvas()==b,"activating the main window alone preserves detached command owner");
        auto* tabs=area->findChild<QTabBar*>(QString{},Qt::FindDirectChildrenOnly);click(tabs,tabs->tabRect(0).center());check(w.active_canvas()==a,"explicit click of the already-current MDI tab selects it");w.open_file(b_path);b->setFocus();const auto binding=QKeySequence::keyBindings(QKeySequence::NextChild).front()[0];QKeyEvent next(QEvent::KeyPress,binding.key(),binding.keyboardModifiers());QApplication::sendEvent(b,&next);check(w.active_canvas()==a,"explicit document keyboard navigation changes owner");w.open_file(b_path);
        auto* handle=b->findChild<QWidget*>("document-return-handle");auto* button=b->findChild<QToolButton*>("document-return-button");check(handle&&handle->isVisible()&&button,"detached drawing exposes a drag handle and return button");button->click();check(b_host->property("detached").toBool(),"return waits until button release stack unwinds");drain();check(area->subWindowList().contains(b_host)&&b_host->widget()==b&&!b_host->isWindow()&&w.active_canvas()==b,"return reuses the original MDI host and Canvas");check(b->document==b_owner&&b_owner->state_generation()==b_generation&&b_owner->modified()&&b->zoom()==zoom&&b->pan()==pan&&light_panel->model()==model,"return preserves document, history, dirty flag, zoom, pan and LightTable model");check(b_host->isMaximized(),"returned tab fills the MDI workspace");
        check(b_host->geometry().contains(area->viewport()->rect()),"returned active host covers the entire tab viewport");
        action(w,"WINDOW_DETACH")->trigger();drain();b_host->setGeometry(w.x(),w.y()+180,300,180);drain();tabs=area->findChild<QTabBar*>(QString{},Qt::FindDirectChildrenOnly);const auto drop=tabs->mapToGlobal(tabs->tabRect(0).center());const auto start=handle->mapToGlobal(QPoint(35,15));mouse(handle,QEvent::MouseButtonPress,start);mouse(handle,QEvent::MouseMove,drop);QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(handle,&escape);mouse(handle,QEvent::MouseButtonRelease,drop);drain();check(b_host->property("detached").toBool(),"Escape cancels returning a detached drawing");
        mouse(handle,QEvent::MouseButtonPress,start);mouse(handle,QEvent::MouseMove,drop);mouse(handle,QEvent::MouseButtonRelease,drop);drain();check(!b_host->property("detached").toBool()&&b_host->widget()==b,"real handle drag returns the same drawing into the tab area");check(b->document==b_owner&&b->zoom()==zoom&&b->pan()==pan&&b_owner->state_generation()==b_generation,"repeated detach/return never reloads or refits the drawing");
        action(w,"FILE_SAVE")->trigger();action(w,"WINDOW_DETACH")->trigger();drain();QPointer<QMdiSubWindow> closing(b_host);button->click();b_host->close();drain();check(!closing,"closing a view before queued return safely cancels the transfer");
        std::cout<<checks<<" workspace UX contracts passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
