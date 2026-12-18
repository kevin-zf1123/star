#pragma once
#include "retas/file_workflow.hpp"
#include <QStringList>
class QSettings;
namespace paintman {
retas::CloseSavePolicy close_save_policy(QSettings&);
class RecentFiles {
    QStringList paths_;
public:
    void load(QSettings&);
    void store(QSettings&) const;
    void touch(const QString&);
    void remove_at(int index);
    const QStringList& paths() const noexcept {return paths_;}
};
}
