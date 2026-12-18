// Read-only instrumentation for the isolated interactive workspace fixture.
// No window activation, native-handle creation, or UI input is performed here.
#import <AppKit/AppKit.h>
#include <QApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include "sidebar_workspace.hpp"
#include <memory>

namespace {
QJsonArray rect(const QRect& r) { return {r.x(),r.y(),r.width(),r.height()}; }
}

void start_cocoa_workspace_observer(QWidget* main_window) {
    const auto path=qEnvironmentVariable("PAINTMAN_QA_STATE");
    if(path.isEmpty() || QGuiApplication::platformName()!="cocoa") return;
    auto* timer=new QTimer(main_window);
    auto previous=std::make_shared<QByteArray>();
    const QPointer<QWidget> main_guard(main_window);
    QObject::connect(timer,&QTimer::timeout,main_window,[main_guard,path,previous] {
        if(!main_guard) return;
        @autoreleasepool {
            // Unlike NSApp.windows, this array is documented front-to-back.
            // Option 0 limits the query to this application and current Space.
            NSArray<NSNumber*>* numbers=[NSWindow windowNumbersWithOptions:0];
            QJsonArray order, windows, screens, columns;
            for(NSNumber* number in numbers) order.append(qint64(number.longLongValue));
            for(auto* screen:QGuiApplication::screens()) screens.append(QJsonObject{
                {"name",screen->name()},{"geometryLogical",rect(screen->geometry())},
                {"availableLogical",rect(screen->availableGeometry())},{"dpr",screen->devicePixelRatio()}});
            if(auto* sidebar=dynamic_cast<paintman::SidebarWorkspace*>(main_guard->findChild<QObject*>("sidebar-workspace")))
                for(const auto& id:sidebar->column_ids()) {
                    const auto state=sidebar->column_state(id);const auto* dock=sidebar->column_widget(id);
                    columns.append(QJsonObject{{"id",id},{"preferredWidth",state.expanded_width},
                        {"preferredMode",int(state.mode)},{"geometryLogical",rect(dock->geometry())},
                        {"visible",dock->isVisible()}});
                }
            NSWindow* key=NSApp.keyWindow;
            NSWindow* modal=NSApp.modalWindow;
            for(QWidget* widget:QApplication::topLevelWidgets()) {
                const bool detached=widget->property("detached").toBool();
                const auto native_id=widget->internalWinId();
                if(!native_id) continue; // Do not call winId(), which can create a native view.
                NSView* view=reinterpret_cast<NSView*>(native_id);
                NSWindow* window=view.window;
                if(!window) continue;
                const auto rank=[numbers indexOfObject:@(window.windowNumber)];
                QJsonObject item{{"role",widget==main_guard?"main":detached?"document":"panel-or-dialog"},
                    {"title",widget->windowTitle()},{"windowNumber",qint64(window.windowNumber)},
                    {"rank",rank==NSNotFound?-1:qint64(rank)},{"visible",bool(window.visible)},
                    {"miniaturized",bool(window.miniaturized)},{"onActiveSpace",bool(window.onActiveSpace)},
                    {"level",qint64(window.level)},{"key",window==key},
                    {"qtFrameLogical",rect(widget->frameGeometry())},
                    {"attachedSheetNumber",qint64(window.attachedSheet?window.attachedSheet.windowNumber:0)}};
                if(auto* screen=widget->screen()) {
                    item.insert("screen",screen->name());
                    item.insert("availableLogical",rect(screen->availableGeometry()));
                    item.insert("dpr",screen->devicePixelRatio());
                }
                windows.append(item);
            }
            QJsonObject state{{"appActive",bool(NSApp.active)},
                {"keyWindowNumber",qint64(key?key.windowNumber:0)},
                {"modalWindowNumber",qint64(modal?modal.windowNumber:0)},
                {"qtModal",QApplication::activeModalWidget()!=nullptr},
                {"qtPopup",QApplication::activePopupWidget()!=nullptr},
                {"frontToBack",order},{"windows",windows},{"screens",screens},{"columns",columns}};
            const auto comparable=QJsonDocument(state).toJson(QJsonDocument::Compact);
            if(comparable==*previous) return;
            state.insert("timestampMs",QDateTime::currentMSecsSinceEpoch());
            QSaveFile file(path);
            if(file.open(QIODevice::WriteOnly)) {
                const auto bytes=QJsonDocument(state).toJson(QJsonDocument::Compact);
                if(file.write(bytes)==bytes.size() && file.commit()) *previous=comparable;
            }
        }
    });
    timer->start(150);
}
