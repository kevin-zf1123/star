#pragma once
// Read-only state from the interactive fixture. Never creates native handles.
#include "main_window.hpp"
#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <memory>

inline void start_qt_workspace_observer(paintman::MainWindow* window) {
    const auto path=qEnvironmentVariable("PAINTMAN_QA_STATE");
    if(path.isEmpty())return;
    auto* timer=new QTimer(window);
    auto previous=std::make_shared<QByteArray>();
    const QPointer<paintman::MainWindow> main(window);
    QObject::connect(timer,&QTimer::timeout,window,[main,path,previous]{
        if(!main)return;
        const auto rect=[](QRect r){return QJsonArray{r.x(),r.y(),r.width(),r.height()};};
        const auto id=[](const void* pointer){return QString::number(quintptr(pointer),16);};
        auto* area=main->findChild<QMdiArea*>();
        if(!area)return;
        QJsonArray hosts,stack;
        for(auto* child:area->viewport()->children())if(auto* host=qobject_cast<QMdiSubWindow*>(child))stack.append(id(host));
        for(auto* widget:QApplication::allWidgets())if(auto* host=qobject_cast<QMdiSubWindow*>(widget);host&&host->property("base-title").isValid()){
            auto* view=host->widget();
            hosts.append(QJsonObject{{"id",id(host)},{"title",host->windowTitle()},
                {"detached",host->property("detached").toBool()},{"mdi",area->subWindowList().contains(host)},
                {"maximized",host->isMaximized()},{"windowState",int(host->windowState())},
                {"isWindow",host->isWindow()},{"visible",host->isVisible()},
                {"geometry",rect(host->geometry())},{"normalGeometry",rect(host->normalGeometry())},
                {"native",host->testAttribute(Qt::WA_NativeWindow)},{"nativeId",QString::number(quintptr(host->internalWinId()),16)},
                {"view",id(view)},{"viewNative",view&&view->testAttribute(Qt::WA_NativeWindow)},
                {"viewNativeId",QString::number(view?quintptr(view->internalWinId()):0,16)},
                {"viewGeometry",view?rect(view->geometry()):QJsonArray{}}});
        }
        QJsonObject state{{"active",id(area->activeSubWindow())},{"current",id(area->currentSubWindow())},
            {"owner",id(main->active_canvas())},{"mode",int(area->viewMode())},
            {"viewport",rect(area->viewport()->rect())},{"stack",stack},{"hosts",hosts}};
        const auto comparable=QJsonDocument(state).toJson(QJsonDocument::Compact);
        if(comparable==*previous)return;
        state.insert("timestampMs",QDateTime::currentMSecsSinceEpoch());
        QFile file(path);
        if(file.open(QIODevice::WriteOnly|QIODevice::Append)){
            file.write(QJsonDocument(state).toJson(QJsonDocument::Compact)+"\n");
            *previous=comparable;
        }
    });
    timer->start(150);
}
