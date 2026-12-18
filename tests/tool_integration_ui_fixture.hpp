#pragma once
#include "main_window.hpp"
#include "platform_paths.hpp"
#include "preference_settings.hpp"
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <iostream>
#include <exception>
#include <stdexcept>
namespace tool_test {
inline int checks{};
inline void check(bool v,const char* message){++checks;if(!v)throw std::runtime_error(message);}
inline void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
inline void init(QTemporaryDir& settings){QStandardPaths::setTestModeEnabled(true);QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("RetasToolContracts");QCoreApplication::setApplicationName("Integration");}
inline QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* b:w.findChildren<QToolButton*>()){auto* a=b->defaultAction();if(a&&a->data().toString()==tag){check(!b->icon().isNull(),"tool has original path icon");return a;}}throw std::runtime_error("missing production palette button");}
inline void page(paintman::MainWindow& w,const char* name){auto* tabs=w.findChild<QTabWidget*>("tool-options-tabs");check(tabs&&tabs->currentWidget()->objectName()==name,"active options page");}
inline void mouse(paintman::Canvas& c,QEvent::Type type,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){p=c.document_to_viewport().map(p);QMouseEvent e(type,p,c.mapToGlobal(p.toPoint()),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&c,&e);}
inline void click(paintman::Canvas& c,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(c,QEvent::MouseButtonPress,p,mods);mouse(c,QEvent::MouseButtonRelease,p,mods);}
inline void key(paintman::Canvas& c,int code,QString text={}){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,text);QApplication::sendEvent(&c,&e);}
inline paintman::Canvas* open(paintman::MainWindow& w,QTemporaryDir& tmp,const retas::DocumentData& data){const auto file=tmp.filePath("document.cel");retas::write_file_atomic(paintman::native_path(file),retas::encode_cel(data));w.show();w.open_file(file);drain();auto* c=w.active_canvas();check(c,"production canvas opens temporary CEL");c->set_view_transform(2,{});return c;}
template<class Trigger,class Body>void modal(paintman::MainWindow& w,const char* name,Trigger trigger,Body body){
    std::exception_ptr failure;bool ran=false;QTimer run;run.setSingleShot(true);
    QObject::connect(&run,&QTimer::timeout,&w,[&]{auto* d=w.findChild<QDialog*>(name);try{check(d,"production editor dialog opens");ran=true;body(*d);}catch(...){failure=std::current_exception();if(d)d->reject();}});
    QTimer errors;QObject::connect(&errors,&QTimer::timeout,&w,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top)){if(!failure)failure=std::make_exception_ptr(std::runtime_error(box->text().toStdString()));box->accept();}});
    run.start(0);errors.start(10);trigger();run.stop();errors.stop();if(failure)std::rethrow_exception(failure);check(ran,"editor body executed");
}

inline retas::DocumentData frame(bool origin=false){auto d=retas::make_document(160,120);d.base.lengths[4]={40,0,144};d.base.lengths[5]={30,0,144};d.base.lengths[2]={80,0,144};d.base.lengths[3]={60,0,144};retas::Layer l;l.family=0x40001000;l.current_plane=0;l.common.flags={0,1,1,0,1};retas::Plane p;p.family=origin?0x40001008:0x40002008;p.common.flags={0,1,1,0,1};p.common.width=p.common.height=p.common.depth=0;p.specific=retas::encode_frame_parameters({{80,60},100,0});l.planes.push_back(p);d.layers.push_back(l);d.current_layer=1;return d;}
inline retas::DocumentData vanishing(){auto d=retas::make_document(160,120);retas::Layer l;l.family=0x40020000;l.current_plane=0;l.common.flags={0,1,1,0,1};retas::Plane p;p.family=0x40000080;p.common.flags={0,1,1,0,1};p.common.width=p.common.height=p.common.depth=0;p.specific=retas::encode_vanishing_point_parameters({});l.planes.push_back(p);d.layers.push_back(l);d.current_layer=1;return d;}
}
