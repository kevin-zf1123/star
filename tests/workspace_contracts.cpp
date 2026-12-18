#include "main_window.hpp"
#include "panels/light_table.hpp"
#include "panels/color_palette.hpp"
#include "sidebar_workspace.hpp"
#include "workspace_geometry.hpp"
#include <QLineEdit>
#include <QLayout>
#include <QToolButton>
#include <QSplitter>
#include "platform_paths.hpp"
#include <QApplication>
#include <QAction>
#include <QFocusEvent>
#include <QTabWidget>
#include <QDockWidget>
#include <QKeyEvent>
#include <QListWidget>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QSettings>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

#ifdef Q_OS_MACOS
void start_cocoa_workspace_observer(QWidget* main_window);
#else
#include "workspace_qt_observer.hpp"
#endif

namespace {
int checks{};
void check(bool ok,const char* text){++checks;if(!ok)throw std::runtime_error(text);}
void drain(){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();QCoreApplication::processEvents();}
QAction* action(paintman::MainWindow& window,const char* id){auto* a=window.findChild<QAction*>(id);check(a,"workspace command exists");return a;}
QTabBar* mdi_tabs(paintman::MainWindow& window){return window.findChild<QMdiArea*>()->findChild<QTabBar*>(QString{},Qt::FindDirectChildrenOnly);}
void mouse(QWidget* widget,QEvent::Type type,QPoint global){
    const auto local=widget->mapFromGlobal(global);
    QMouseEvent event(type,QPointF(local),QPointF(global),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                      type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(widget,&event);
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("Workspace");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        {
            QMainWindow host;host.setCentralWidget(new QWidget);host.resize(800,400);
            auto* sidebar=new paintman::SidebarWorkspace(&host);
            for(const auto* id:{"first","second"}){auto* dock=new QDockWidget(id,&host);dock->setWidget(new QLineEdit);sidebar->register_panel(id,dock,QString(id)=="first",id,Qt::LeftDockWidgetArea);}
            QSettings empty(temp.path()+"/fresh-columns.ini",QSettings::IniFormat);sidebar->restore(empty);
            host.show();drain();
            sidebar->reveal_panel("second");drain();
            for(const auto& id:sidebar->column_ids())check(sidebar->column_widget(id)->width()>=200,"same-side columns each receive their preferred width on first show");
        }
        {
            QMainWindow host;host.setCentralWidget(new QWidget);host.resize(800,400);
            auto* sidebar=new paintman::SidebarWorkspace(&host);
            for(const auto* id:{"width-first","width-second"}){auto* dock=new QDockWidget(id,&host);dock->setWidget(new QLineEdit);sidebar->register_panel(id,dock,true,id,Qt::LeftDockWidgetArea);}
            QSettings empty(temp.path()+"/adapt-widths.ini",QSettings::IniFormat);sidebar->restore(empty);
            host.show();drain();drain();
            const auto ids=sidebar->column_ids();check(ids.size()==2,"adaptive width fixture has two columns");
            host.resize(480,400);drain();drain();
            check(std::abs(sidebar->column_widget(ids[0])->width()-220)<=2&&sidebar->column_widget(ids[1])->width()==48,
                  "automatic collapse restores unchanged expanded sibling preferred width");
            check(host.centralWidget()->width()>=160,"automatic collapse reserves canvas budget");
            check(sidebar->column_state(ids[0]).expanded_width==220&&sidebar->column_state(ids[1]).expanded_width==220,
                  "adaptive layout does not capture transient width as preference");
            host.resize(800,400);drain();drain();
            check(std::abs(sidebar->column_widget(ids[0])->width()-220)<=2&&std::abs(sidebar->column_widget(ids[1])->width()-220)<=2,
                  "widening restores both preferred column widths");
        }
        paintman::MainWindow window;window.show();drain();
        auto* sidebar=dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"));check(sidebar,"sidebar workspace exists");
        for(const auto& id:sidebar->column_ids()){
            const auto state=sidebar->column_state(id);auto* column=sidebar->column_widget(id);
            check(state.expanded_width==220,"fresh workspace preserves default expanded width before any interaction");
            if(column->isVisible()&&column->width()>48)check(column->width()>=200,"first layout gives expanded columns their preferred width");
        }
        if(app.arguments().contains("--interactive-workspace") || qEnvironmentVariableIsSet("PAINTMAN_INTERACTIVE_WORKSPACE")){
            for(int i=1;i<=2;++i){
                auto sample=retas::make_document(640,480);auto& image=*sample.active_plane()->raster;
                retas::fill_rectangle(image,{0,0,640,480},retas::Pixel::rgba8(245,245,245));
                retas::fill_rectangle(image,{100,100,440,280},retas::Pixel::rgba8(i==1?40:160,90,i==1?170:60));
                const auto path=temp.path()+QString("/Workspace-%1.cel").arg(i);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(sample));window.open_file(path);
            }
            action(window,"WINDOW_NEWCELWINDOW")->trigger();
            for(const auto* id:{"WINDOW_LIGHTTABLE","WINDOW_SUBPALETTE","WINDOW_LAYER","WINDOW_COLORPALETTE"})sidebar->reveal_panel(id);
            if(const auto name=qEnvironmentVariable("PAINTMAN_QA_SCREEN");!name.isEmpty())
                for(auto* screen:app.screens())if(screen->name()==name){window.windowHandle()->setScreen(screen);window.move(screen->availableGeometry().topLeft());}
            const auto size=qEnvironmentVariable("PAINTMAN_QA_SIZE").split('x');
            if(size.size()==2&&size[0].toInt()>0&&size[1].toInt()>0)window.resize(size[0].toInt(),size[1].toInt());
            paintman::fit_workspace_window(&window);window.activateWindow();
#ifdef Q_OS_MACOS
            start_cocoa_workspace_observer(&window);
#else
            start_qt_workspace_observer(&window);
#endif
            return app.exec();
        }
        auto* layers=window.findChild<QDockWidget*>("WINDOW_LAYER");auto* colors=window.findChild<QDockWidget*>("WINDOW_COLORPALETTE");
        const auto colors_column=sidebar->panel_column("WINDOW_COLORPALETTE");
        check(sidebar->column_ids().size()==4,"default workspace has two columns on each side");
        QString group;for(const auto& candidate:sidebar->column_state(colors_column).groups)if(candidate.panels.contains("WINDOW_COLORPALETTE"))group=candidate.id;
        check(!group.isEmpty(),"ColorPalette has its own registered sidebar group");
        check(sidebar->move_panel_to_group("WINDOW_LAYER",colors_column,group),"panel merges into real group");drain();
        auto* dock_tabs=sidebar->column_widget(colors_column)->findChild<QTabBar*>("sidebar-panel-tabs");
        for(auto* bar:sidebar->column_widget(colors_column)->findChildren<QTabBar*>("sidebar-panel-tabs"))if(bar->count()==2)dock_tabs=bar;
        check(dock_tabs&&dock_tabs->isVisible()&&dock_tabs->count()==2,"merged panels retain two visible tabs");
        check(action(window,"WINDOW_LAYER")->isChecked()&&action(window,"WINDOW_COLORPALETTE")->isChecked(),"inactive panel remains logically open");
        dock_tabs->setCurrentIndex(0);drain();check(sidebar->panel_presented("WINDOW_COLORPALETTE"),"real tab activates the color panel");
        dock_tabs->setCurrentIndex(1);drain();check(sidebar->panel_presented("WINDOW_LAYER"),"real tab activates layers");
        check(sidebar->split_panel("WINDOW_LAYER",colors_column,group,true),"panel splits into a vertical group");drain();
        check(sidebar->panel_presented("WINDOW_LAYER")&&sidebar->panel_presented("WINDOW_COLORPALETTE"),"two vertical groups present their own active panels concurrently");
        for(const auto& g:sidebar->column_state(colors_column).groups)sidebar->set_group_collapsed(colors_column,g.id,true);drain();
        for(auto* group_widget:sidebar->column_widget(colors_column)->findChildren<QWidget*>())if(group_widget->objectName().startsWith("sidebar-group-group-"))check(group_widget->height()<=24,"groups fold to title-only height");
        for(const auto& g:sidebar->column_state(colors_column).groups)sidebar->set_group_collapsed(colors_column,g.id,false);drain();
        sidebar->set_column_mode(colors_column,paintman::SidebarMode::Icons);drain();
        auto* icon=sidebar->column_widget(colors_column)->findChild<QToolButton*>("sidebar-icon-WINDOW_LAYER");check(icon&&icon->isVisible(),"icon rail lists each member panel");icon->click();drain();check(sidebar->panel_presented("WINDOW_LAYER"),"icon expands column and activates its panel");
        sidebar->set_column_mode(colors_column,paintman::SidebarMode::Icons);sidebar->toggle_double(colors_column);check(sidebar->column_state(colors_column).mode==paintman::SidebarMode::Collapsed,"double arrow collapses to rail");sidebar->toggle_double(colors_column);check(sidebar->column_state(colors_column).mode==paintman::SidebarMode::Icons,"double arrow restores prior icon mode");
        sidebar->reveal_panel("WINDOW_COLORPALETTE");drain();
        check(sidebar->column_widget(colors_column)->findChild<QToolButton*>("sidebar-single-toggle")->text()=="›","right expanded column collapses outward to the right");
        const auto before=sidebar->column_state(colors_column);sidebar->toggle_temporarily_hidden();drain();
        check(sidebar->column_widget(colors_column)->isVisible()&&sidebar->column_widget(colors_column)->width()==18,"temporary hide retains reverse-arrow thin rail");
        check(sidebar->column_widget(colors_column)->findChild<QToolButton*>("sidebar-double-toggle")->text()=="«","right temporary thin rail expands inward to the left");
        QSettings snapshot(temp.path()+"/snapshot.ini",QSettings::IniFormat);sidebar->save(snapshot);sidebar->toggle_temporarily_hidden();drain();
        check(sidebar->column_state(colors_column).mode==before.mode&&sidebar->column_state(colors_column).active_panel==before.active_panel,"temporary state restores mode and active panel");
        check(paintman::bounded_workspace_geometry(QRect(-200,40,1360,900),QRect(0,25,1128,675))==QRect(0,25,1128,675),"geometry clamps in small-screen logical coordinates");
        if(!QRect(window.screen()->availableGeometry()).contains(window.frameGeometry()))std::cerr<<"bounds "<<window.width()<<"x"<<window.height()<<" min "<<window.minimumSizeHint().width()<<"x"<<window.minimumSizeHint().height()<<" available "<<window.screen()->availableGeometry().width()<<"x"<<window.screen()->availableGeometry().height()<<"\n";
        check(QRect(window.screen()->availableGeometry()).contains(window.frameGeometry()),"main window fits available logical screen");
        check(!window.isAnimated(),"dock movement avoids animated intermediate relayouts");

        auto data=retas::make_document(20,16);data.active_plane()->raster->set_pixel(2,2,retas::Pixel::rgba8(20,30,40));
        const auto first_path=temp.path()+"/frame1.cel";retas::write_file_atomic(paintman::native_path(first_path),retas::encode_cel(data));
        window.open_file(first_path);drain();auto* first=window.active_canvas();auto document=first->document;
        window.activateWindow();first->setFocus();drain();
        QKeyEvent tab_key(QEvent::KeyPress,Qt::Key_Tab,Qt::NoModifier);auto* palette=dynamic_cast<paintman::ColorPalette*>(window.findChild<QWidget*>("color-palette"));const int bank=palette->current_group();QApplication::sendEvent(first,&tab_key);check(palette->current_group()==(bank+1)%8&&!sidebar->temporarily_hidden(),"Canvas Tab advances color group and leaves panels open");action(window,"WORKSPACE_HIDE_PANELS")->trigger();check(sidebar->temporarily_hidden(),"independent hide action collapses columns");action(window,"WORKSPACE_HIDE_PANELS")->trigger();check(!sidebar->temporarily_hidden(),"independent hide action restores columns");
        auto* editor=new QLineEdit(&window);editor->show();editor->setFocus();drain();QApplication::sendEvent(editor,&tab_key);check(!sidebar->temporarily_hidden(),"form input Tab does not collapse columns");delete editor;
        check(!action(window,"PALETTE_NEXT_GROUP")->shortcut().isEmpty(),"palette group has independent configurable shortcut");check(action(window,"WINDOW_BROWSER")->shortcut()==QKeySequence(Qt::Key_F12)&&action(window,"WORKSPACE_HIDE_PANELS")->shortcut()==QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_F12),"panel hide preserves legacy Browser F12 and chooses unoccupied modified F12");first->setFocus();
        sidebar->reveal_panel("WINDOW_COLORPALETTE");auto* palette_grid=window.findChild<QWidget*>("palette-swatch-grid");palette_grid->setFocus();drain();
        const int palette_bank=palette->current_group();QApplication::sendEvent(palette_grid,&tab_key);check(palette->current_group()==(palette_bank+1)%8&&!sidebar->temporarily_hidden(),"palette Tab advances colors without hiding panels");
        QKeyEvent override_tab(QEvent::ShortcutOverride,Qt::Key_Tab,Qt::NoModifier);QApplication::sendEvent(palette_grid,&override_tab);check(override_tab.isAccepted(),"bare Tab is reserved before QAction shortcut lookup");
        sidebar->reveal_panel("WINDOW_LAYER");window.findChild<QTreeWidget*>("layer-plane-tree")->setFocus();drain();QApplication::sendEvent(window.findChild<QTreeWidget*>("layer-plane-tree"),&tab_key);check(!sidebar->temporarily_hidden(),"other panels keep ordinary Tab navigation");first->setFocus();
        const auto original_geometry=window.geometry();window.move(window.screen()->availableGeometry().bottomRight()+QPoint(30,30));
        QMetaObject::invokeMethod(window.screen(),"availableGeometryChanged",Qt::DirectConnection,Q_ARG(QRect,window.screen()->availableGeometry()));drain();check(window.screen()->availableGeometry().contains(window.frameGeometry()),"available-area changes trigger a full safe-window fit");window.setGeometry(original_geometry);
        auto* tree=window.findChild<QTreeWidget*>("layer-plane-tree");QPersistentModelIndex tree_row(tree->model()->index(0,0));
        paintman::LightTablePanel* light=nullptr;for(auto* widget:window.findChildren<QWidget*>())if(auto* p=dynamic_cast<paintman::LightTablePanel*>(widget))light=p;
        check(light&&light->model()->load_paths({first_path}).loaded==1,"Light Table fixture loads one real row");
        auto* list=light->findChild<QListWidget*>();check(list&&list->count()==1,"Light Table shows its model row");
        QPersistentModelIndex light_row(list->model()->index(0,0));const auto rendered=first->rendered_pixels;
        for(int i=0;i<3;++i){QFocusEvent focus(QEvent::FocusIn);QApplication::sendEvent(first,&focus);sidebar->column_widget(colors_column)->setFloating(true);drain();sidebar->column_widget(colors_column)->setFloating(false);drain();}
        check(tree_row.isValid()&&light_row.isValid(),"focus and redocking preserve existing tree/list items");
        check(first->rendered_pixels==rendered,"pure workspace changes do not recomposite document pixels");
        document->transact("rename",[](retas::DocumentData& d){d.layers.front().common.name=retas::ascii("Renamed");});first->refresh();
        check(tree->topLevelItem(0)->text(2)=="Renamed","real layer metadata changes still update the tree");document->undo();first->refresh();
        light->model()->load_paths({first_path});check(list->count()==2,"real model changes still refresh Light Table rows");

        auto* lock=action(window,"WINDOW_LOCK_PANELS");lock->trigger();drain();check(lock->isChecked(),"workspace lock is enabled");
        auto* column=sidebar->column_widget(colors_column);
        check(!(column->features()&QDockWidget::DockWidgetMovable)&&column->allowedAreas()==Qt::NoDockWidgetArea,"locked columns cannot float or redock");
        check(!sidebar->move_panel("WINDOW_LAYER","left-tools"),"lock rejects custom regrouping");
        sidebar->set_column_mode(colors_column,paintman::SidebarMode::Icons);check(column->width()==48,"lock still permits collapse");sidebar->reveal_panel("WINDOW_COLORPALETTE");
        lock->trigger();check(sidebar->float_panel("WINDOW_COLORPALETTE",window.pos()+QPoint(150,100)),"explicit float preserves panel");drain();lock->trigger();
        auto* floating=sidebar->column_widget(sidebar->panel_column("WINDOW_COLORPALETTE"));const auto old_size=floating->size();floating->resize(old_size+QSize(30,20));drain();check(floating->isFloating()&&floating->size()!=old_size&&floating->allowedAreas()==Qt::NoDockWidgetArea,"floating locked column remains resizable");

        action(window,"WINDOW_NEWCELWINDOW")->trigger();drain();auto* area=window.findChild<QMdiArea*>();
        const auto second_path=temp.path()+"/frame2.cel";retas::write_file_atomic(paintman::native_path(second_path),retas::encode_cel(data));window.open_file(second_path);drain();
        auto* dragged=area->activeSubWindow();const auto other_document=static_cast<paintman::Canvas*>(dragged->widget())->document;
        auto* tabs=mdi_tabs(window);check(tabs&&tabs->count()==3&&other_document!=document,"shared and distinct documents have separate MDI tabs");
        tabs->moveTab(tabs->currentIndex(),0);drain();
        check(area->activeSubWindow()==dragged,"preexisting tab reorder keeps the distinct document active");
        window.showMaximized();drain();const auto outside=area->viewport()->mapToGlobal(area->viewport()->rect().center());check(window.frameGeometry().contains(outside),"tear-off fixture releases inside a maximized main window");
        mouse(tabs,QEvent::MouseButtonPress,tabs->mapToGlobal(tabs->tabRect(tabs->currentIndex()).center()));
        tabs->moveTab(tabs->currentIndex(),2);mouse(tabs,QEvent::MouseMove,outside);mouse(tabs,QEvent::MouseButtonRelease,outside);drain();
        check(dragged->property("detached").toBool()&&dragged->isWindow()&&area->subWindowList().size()==2,"dragging a reordered document tab outside detaches the captured view even while panels are locked");
        check(static_cast<paintman::Canvas*>(dragged->widget())->document==other_document&&!other_document->modified(),"tab tear-off retains the distinct document captured after a prior reorder");
        check(!(dragged->windowFlags()&Qt::WindowStaysOnTopHint)&&!(window.windowFlags()&Qt::WindowStaysOnBottomHint),"workspace ordering never uses global top or bottom window flags");
        check(area->activeSubWindow()&&area->activeSubWindow()->isMaximized(),"remaining tab stays maximized after active tear-off");
        check(area->activeSubWindow()->geometry().contains(area->viewport()->rect()),"remaining active tab fills viewport");
        for(auto* sub:area->subWindowList()){area->setActiveSubWindow(sub);drain();check(sub->isMaximized()&&sub->geometry().contains(area->viewport()->rect()),"every remaining tab fills viewport on activation");}
        window.resize(window.width()-40,window.height()-40);drain();check(area->activeSubWindow()->geometry().contains(area->viewport()->rect()),"active MDI page follows viewport resize");
        dragged->close();drain();auto* remaining=area->subWindowList().front();area->setActiveSubWindow(remaining);drain();
        tabs=mdi_tabs(window);mouse(tabs,QEvent::MouseButtonPress,tabs->mapToGlobal(tabs->tabRect(0).center()));mouse(tabs,QEvent::MouseMove,outside);
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(tabs,&escape);
        mouse(tabs,QEvent::MouseButtonRelease,outside);drain();check(!remaining->property("detached").toBool(),"Escape cancels pending document tear-off");
        const auto inside=tabs->mapToGlobal(tabs->tabRect(0).center());mouse(tabs,QEvent::MouseButtonPress,inside);mouse(tabs,QEvent::MouseButtonRelease,inside);drain();
        check(area->subWindowList().size()==2,"ordinary tab click never detaches a document");
        lock->trigger();sidebar->reveal_panel("WINDOW_COLORCHART_A");sidebar->reveal_panel("WINDOW_COLORCHART_B");
        const auto chart_column=sidebar->panel_column("WINDOW_COLORCHART_A"),chart_group=sidebar->column_state(chart_column).groups.front().id;
        sidebar->move_panel_to_group("WINDOW_COLORCHART_B",chart_column,chart_group);drain();
        check(sidebar->panel_open("WINDOW_COLORCHART_A")&&!sidebar->panel_presented("WINDOW_COLORCHART_A"),"inactive chart tab stays logically open");lock->trigger();
        window.close();drain();check(QSettings().value("workspace/panels-locked").toBool(),"panel lock persists independently of native profile");
        check(QSettings().value("ColorChartPalette/ColorChartPaletteA/ColorChartPaletteVisivle").toBool(),"inactive chart tab persists open");
        paintman::MainWindow restored;auto* restored_sidebar=dynamic_cast<paintman::SidebarWorkspace*>(restored.findChild<QObject*>("sidebar-workspace"));
        check(restored_sidebar->panel_open("WINDOW_COLORCHART_A"),"inactive chart tab restores");check(restored.findChild<QAction*>("WINDOW_LOCK_PANELS")->isChecked(),"lock restores");
        {
            QMainWindow host;host.setCentralWidget(new QWidget);host.resize(QSize(800,500).boundedTo(app.primaryScreen()->availableGeometry().size()-QSize(4,4)));auto* ws=new paintman::SidebarWorkspace(&host);
            auto panel=[&](const QString& id,const QString& col,Qt::DockWidgetArea side){auto* d=new QDockWidget(id,&host);d->setWidget(new QLineEdit);ws->register_panel(id,d,true,col,side);return d;};
            auto* a=panel("a","left",Qt::LeftDockWidgetArea);auto* b=panel("b","right",Qt::RightDockWidgetArea);host.show();host.activateWindow();paintman::fit_workspace_window(&host);drain();ws->reveal_panel("a");ws->reveal_panel("b");drain();
            auto* header=a->findChild<QWidget*>("sidebar-panel-header");const auto start=header->mapToGlobal(header->rect().center());
            auto* target=ws->column_widget("right")->findChild<QWidget*>("sidebar-group-"+ws->column_state("right").groups.front().id);
            const auto center=target->mapToGlobal(target->rect().center());mouse(header,QEvent::MouseButtonPress,start);mouse(header,QEvent::MouseMove,center);mouse(header,QEvent::MouseButtonRelease,center);check(ws->panel_column("a")=="left","release finishes before queued panel transfer");drain();
            check(ws->panel_column("a")=="right"&&a->widget()&&ws->column_state("right").groups.front().panels.size()==2,"actual header drag merges panels into target group");
            const auto canvas_drop=host.centralWidget()->mapToGlobal(host.centralWidget()->rect().center());
            check(host.frameGeometry().contains(canvas_drop)&&QApplication::widgetAt(canvas_drop)==host.centralWidget(),"panel tear-off fixture releases over the main workspace");
            mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,canvas_drop);mouse(header,QEvent::MouseButtonRelease,canvas_drop);drain();
            check(ws->column_widget(ws->panel_column("a"))->isFloating()&&a->widget(),"header drag floats the original panel over the main workspace");
            ws->move_panel("a","right");drain();
            auto* panel_tabs=ws->column_widget("right")->findChild<QTabBar*>("sidebar-panel-tabs");
            int panel_tab=-1;for(int i=0;i<panel_tabs->count();++i)if(panel_tabs->tabData(i).toString()=="a")panel_tab=i;
            check(panel_tab>=0,"merged panel has a draggable tab");
            const auto tab_start=panel_tabs->mapToGlobal(panel_tabs->tabRect(panel_tab).center());
            mouse(panel_tabs,QEvent::MouseButtonPress,tab_start);mouse(panel_tabs,QEvent::MouseButtonRelease,tab_start);drain();
            check(ws->panel_column("a")=="right","ordinary panel tab click does not float");
            ws->set_locked(true);mouse(panel_tabs,QEvent::MouseButtonPress,tab_start);mouse(panel_tabs,QEvent::MouseMove,canvas_drop);mouse(panel_tabs,QEvent::MouseButtonRelease,canvas_drop);drain();
            check(ws->panel_column("a")=="right","layout lock blocks tab tear-off over the workspace");ws->set_locked(false);
            mouse(panel_tabs,QEvent::MouseButtonPress,panel_tabs->mapToGlobal(panel_tabs->tabRect(panel_tab).center()));mouse(panel_tabs,QEvent::MouseMove,canvas_drop);mouse(panel_tabs,QEvent::MouseButtonRelease,canvas_drop);drain();
            check(ws->column_widget(ws->panel_column("a"))->isFloating(),"tab drag floats the captured panel over the main workspace");
            ws->move_panel("a","right");drain();
            const auto outside=host.frameGeometry().bottomRight()+QPoint(50,50);mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,outside);
            QKeyEvent escape_panel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(header,&escape_panel);mouse(header,QEvent::MouseButtonRelease,outside);drain();check(ws->panel_column("a")=="right","Escape cancels panel tear-off without float fallback");
            mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,outside);mouse(header,QEvent::MouseButtonRelease,outside);drain();check(ws->column_widget(ws->panel_column("a"))->isFloating(),"observed desktop release floats original panel");
            const auto floating_column=ws->panel_column("a");const auto group_id=ws->column_state(floating_column).groups.front().id;ws->column_widget(floating_column)->resize(315,280);drain();
            ws->add_column(Qt::LeftDockWidgetArea);ws->column_widget(floating_column)->resize(350,280);drain();
            check(ws->column_widget(floating_column)->width()==350,"queued dock topology sizing never overwrites a floating window resize");
            ws->column_widget(floating_column)->resize(315,280);drain();
            QSettings persistent(temp.path()+"/sidebar-restore.ini",QSettings::IniFormat);ws->save(persistent);ws->set_column_mode(floating_column,paintman::SidebarMode::Icons);ws->restore(persistent);drain();
            check(ws->column_state(floating_column).expanded_width==315,"native resize persists without a collapse cycle");check(ws->column_state(floating_column).groups.front().id==group_id,"group identity persists across restore");
            ws->column_widget(floating_column)->resize(96,120);ws->column_widget(floating_column)->move(app.primaryScreen()->availableGeometry().topLeft());drain();
            const auto return_center=target->mapToGlobal(target->rect().center());mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,return_center);mouse(header,QEvent::MouseButtonRelease,return_center);drain();
            check(ws->panel_column("a")=="right"&&!ws->column_widget("right")->isFloating(),"floating panel drags back into an existing docked group");
            mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,outside);ws->set_locked(true);mouse(header,QEvent::MouseButtonRelease,outside);drain();check(ws->panel_column("a")=="right","locking during drag cancels pending layout change");ws->set_locked(false);
            for(int i=0;i<12;++i){ws->float_panel("a",host.pos()+QPoint(70,70));drain();ws->move_panel("a","right");drain();}
            drain();check(ws->column_ids().size()==1&&host.findChildren<QDockWidget*>().size()==3,"repeated float/redock prunes empty columns and dock objects");
            check(ws->column_state("right").groups.size()==1&&ws->column_widget("right")->findChildren<QTabBar*>("sidebar-panel-tabs").size()==1,"empty groups and widgets are reclaimed");
            check(ws->column_widget("right")->features()==QDockWidget::NoDockWidgetFeatures&&ws->column_widget("right")->allowedAreas()==Qt::NoDockWidgetArea,"native topology changes are disabled in the one-dimensional column model");
            const auto preferred_mode=ws->column_state("right").mode;host.resize(280,200);drain();check(ws->column_widget("right")->width()<=48&&ws->column_state("right").mode==preferred_mode,"narrow width automatically reduces rail without overwriting preference");auto* single=ws->column_widget("right")->findChild<QToolButton*>("sidebar-single-toggle");single->click();drain();
            check(ws->column_widget("right")->width()>48&&ws->column_state("right").mode==preferred_mode,"one click expands an automatically reduced icon rail without changing its preferred mode");
            host.resize(200,200);drain();check(ws->column_widget("right")->width()==18,"very narrow workspace automatically uses a thin rail");
            auto* dual=ws->column_widget("right")->findChild<QToolButton*>("sidebar-double-toggle");dual->click();drain();
            check(ws->column_widget("right")->width()>48&&ws->column_state("right").mode==preferred_mode,"one click restores the preferred mode from an automatic thin rail");
            host.resize(QSize(800,500).boundedTo(app.primaryScreen()->availableGeometry().size()-QSize(4,4)));drain();check(ws->column_widget("right")->width()>48&&ws->column_state("right").mode==preferred_mode,"wider workspace restores preferred expanded mode");
            const auto docked_origin=ws->column_widget("right")->mapToGlobal(QPoint(0,70));ws->float_panel("b",docked_origin);drain();
            auto* covering=ws->column_widget(ws->panel_column("b"));covering->move(docked_origin);covering->resize(220,260);covering->raise();drain();
            auto* cover_group=covering->findChild<QWidget*>("sidebar-group-"+ws->column_state(ws->panel_column("b")).groups.front().id);const auto cover_point=cover_group->mapToGlobal(cover_group->rect().center());
            auto* hit=QApplication::widgetAt(cover_point);check(hit&&(hit==covering||covering->isAncestorOf(hit)),"occlusion fixture targets the actual front floating column");
            mouse(header,QEvent::MouseButtonPress,header->mapToGlobal(header->rect().center()));mouse(header,QEvent::MouseMove,cover_point);mouse(header,QEvent::MouseButtonRelease,cover_point);drain();check(ws->panel_column("a")==ws->panel_column("b"),"release over floating column never targets the docked column behind it");
            ws->close_panel("a");ws->panel_open_changed=[&](const QString& id,bool open){if(id=="a"&&open)ws->close_panel(id);};ws->reveal_panel("a");check(!ws->panel_open("a"),"reentrant open callback can close the requested panel");
            ws->panel_open_changed={};ws->close_panel("b");QPointer<paintman::SidebarWorkspace> guarded(ws);ws->panel_open_changed=[&](const QString&,bool){delete ws;};ws->reveal_panel("b");check(!guarded,"open callback may delete workspace without continuation access");
        }
        std::cout<<checks<<" workspace contracts passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
