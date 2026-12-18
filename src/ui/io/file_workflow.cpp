#include "file_workflow.hpp"
#include "../platform_paths.hpp"
#include <QFileInfo>
#include <QDir>
#include "../preference_settings.hpp"
#include <algorithm>

namespace paintman {
retas::CloseSavePolicy close_save_policy(QSettings& settings){
    return {preference_value(settings,"PrefInfo/AutoSaveCel",0).toInt(),preference_value(settings,"PrefInfo/AutoSaveScore",0).toInt(),preference_value(settings,"PrefInfo/AutoSaveChart",0).toInt()};
}
namespace {
QString identity(QString path){while(path.endsWith('\\'))path.chop(1);return path.toCaseFolded();}
bool admitted(const QString& path){const auto extension=QFileInfo(path).suffix().toLower();return !path.isEmpty()&&extension!="tsf"&&extension!="csv";}
}
void RecentFiles::load(QSettings& settings){
    paths_.clear();
    // Keep the even label numbering and stop at the first missing entry.
    const int count=std::clamp(preference_value(settings,"AppPath/RecentPathCount",0).toInt(),0,INT32_MAX);
    for(int i=0;i<count;++i){const auto key=QString("AppPath/RecentPath%1").arg(2LL*i);if(!preference_contains(settings,key))break;
        const auto path=preference_value(settings,key).toString();if(QFileInfo::exists(path))paths_.push_back(path);
    }
}
void RecentFiles::store(QSettings& settings) const {
    set_preference_value(settings,"AppPath/RecentPathCount",paths_.size());
    for(int i=0;i<paths_.size();++i)set_preference_value(settings,QString("AppPath/RecentPath%1").arg(2LL*i),paths_[i]);
}
void RecentFiles::remove_at(int index){if(index>=0&&index<paths_.size())paths_.removeAt(index);}
void RecentFiles::touch(const QString& path){
    if(!admitted(path))return;const auto key=identity(path);
    const auto found=std::find_if(paths_.begin(),paths_.end(),[&](const auto& p){return identity(p)==key;});
    if(found!=paths_.end()){const auto previous=*found;paths_.erase(found);paths_.prepend(previous);return;}
    if(paths_.size()==10)paths_.removeLast();
    if(paths_.size()>=4096)return; // MRU budget must not fail an already committed save.
    paths_.prepend(path);
}
}
