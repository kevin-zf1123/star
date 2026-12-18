#pragma once
#include <QStringList>
#include "../native_owner_close_queue.hpp"
class QWidget;
namespace paintman {
void edit_browser_settings(QWidget*);
QString create_film_image(const QString& cut_directory,const QString& film_directory,int position,NativeOwnerCloseQueue&);
void refresh_film_index(const QString& directory,NativeOwnerCloseQueue&);
QStringList cut_film_directories(const QString& root);
QStringList film_slots(const QString& directory);
}
