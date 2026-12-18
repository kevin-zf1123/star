#pragma once
#include "preference_settings.hpp"
#include <QApplication>
#include <QDialog>
#include <QScreen>
#include <QWidget>
#include <algorithm>
namespace paintman {
inline bool restore_native_window(QWidget& window,const QString& key){
    const auto bytes=PreferenceSettings().value(key).toByteArray();if(bytes.size()!=44)return false;
    retas::Reader reader(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(44)),retas::Endian::Little);
    if(reader.u32()!=44)return false;reader.u32();const auto show=reader.u32();reader.take(16);
    const auto left=reader.i32(),top=reader.i32(),right=reader.i32(),bottom=reader.i32();
    if(right<=left||bottom<=top||std::int64_t(right)-left>INT_MAX||std::int64_t(bottom)-top>INT_MAX)return false;
    QRect rect(left,top,right-left,bottom-top);auto* screen=QApplication::screenAt(rect.center());if(!screen)screen=QApplication::primaryScreen();if(screen){const auto work=screen->availableGeometry();rect.setSize(rect.size().boundedTo(work.size()));rect.moveLeft(std::clamp(rect.x(),work.left(),work.right()-rect.width()+1));rect.moveTop(std::clamp(rect.y(),work.top(),work.bottom()-rect.height()+1));}
    window.setGeometry(rect);if(show==3)window.setWindowState(window.windowState()|Qt::WindowMaximized);return true;
}
inline void save_native_window(QWidget& window,const QString& key){
    const auto rect=window.isMaximized()?window.normalGeometry():window.geometry();retas::Writer writer(retas::Endian::Little);writer.u32(44);writer.u32(0);writer.u32(window.isMaximized()?3:1);for(int i=0;i<4;++i)writer.i32(-1);writer.i32(rect.left());writer.i32(rect.top());writer.i32(rect.x()+rect.width());writer.i32(rect.y()+rect.height());PreferenceSettings().setValue(key,QByteArray(reinterpret_cast<const char*>(writer.data.data()),44));
}
inline void bind_dialog_position(QDialog& dialog,const char* owner){
    const auto prefix=QString(owner)+"/";PreferenceSettings settings;
    const auto native=native_preferences_root();
    const bool exists=native&&retas::NativePreferenceHost::open(*native,owner,1,native_preferences_encoding()).has_value();
    if(exists||settings.contains(prefix+"DialogLeft")||settings.contains(prefix+"DialogTop"))dialog.move(settings.value(prefix+"DialogLeft").toInt(),settings.value(prefix+"DialogTop").toInt());
    QObject::connect(&dialog,&QDialog::finished,&dialog,[&dialog,prefix]{PreferenceSettings settings;settings.setValue(prefix+"DialogLeft",dialog.pos().x());settings.setValue(prefix+"DialogTop",dialog.pos().y());});
}
}
