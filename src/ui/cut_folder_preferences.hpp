#pragma once
#include "retas/cut_folder_root.hpp"
#include "retas/batch_image_codec.hpp"
#include <QtGlobal>
#include <QSettings>
#include "platform_paths.hpp"
namespace paintman {
inline retas::CutFolderRootLoadSettings cut_folder_load_settings(){
    retas::CutFolderRootLoadSettings settings;settings.metadata_encoding={936};
#ifndef Q_OS_WIN
    settings.model_root="C:\\ScoreCut";
    const auto mappings=QSettings().value("cut/model-locations").toMap();
    for(auto i=mappings.begin();i!=mappings.end();++i)settings.model_locations.push_back({i.key().toStdString(),native_path(i.value().toString())});
#endif
    // Portable resource labels. Archive storage and path admission remain in
    // the core native ASCII profile; these are not localized resource bytes.
    const char* labels[]{"Layout","Key Animation","Inbetween","Background","Color","Camera","Sound","Reference","Other"};
    for(int i=0;i<9;++i)settings.category_names[i]=retas::ascii(labels[i]);
    for(const auto& codec:retas::default_batch_image_codecs().formats)if(codec.decode)for(const auto& extension:codec.extensions)settings.image_extensions.push_back(extension);
    return settings;
}
}
