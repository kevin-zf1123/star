#pragma once
#include "../platform_paths.hpp"
#include "retas/archive.hpp"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <functional>
#include <algorithm>
#include <cstring>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <copyfile.h>
#elif defined(Q_OS_LINUX)
#include <sys/xattr.h>
#endif
#endif
namespace paintman {
inline bool publish_thumbnail_cache(const QString& path,const retas::Bytes& expected,const retas::Bytes& replacement,const std::function<bool()>& current={},const std::function<void()>& staged={}){
    QFile source(path);const QFileInfo info(path);if(info.isSymLink()||!info.isFile()||!source.open(QIODevice::ReadWrite))return false;
#ifndef Q_OS_WIN
    struct stat before{};if(fstat(source.handle(),&before)||before.st_uid!=geteuid()||!(before.st_mode&0222)||before.st_nlink!=1)return false;
#else
    BY_HANDLE_FILE_INFORMATION before{};FILE_BASIC_INFO basic{};const auto source_handle=reinterpret_cast<HANDLE>(_get_osfhandle(source.handle()));if(!GetFileInformationByHandle(source_handle,&before)||before.nNumberOfLinks!=1||!GetFileInformationByHandleEx(source_handle,FileBasicInfo,&basic,sizeof(basic)))return false;
#endif
    const auto unchanged=[&]{if(current&&!current())return false;const auto current_info=QFileInfo(path);if(current_info.isSymLink()||!current_info.isFile())return false;
#ifndef Q_OS_WIN
        struct stat now{};if(lstat(native_path(path).c_str(),&now)||now.st_dev!=before.st_dev||now.st_ino!=before.st_ino||now.st_uid!=before.st_uid||now.st_gid!=before.st_gid||now.st_mode!=before.st_mode)return false;
#ifdef Q_OS_MACOS
        if(now.st_mtimespec.tv_sec!=before.st_mtimespec.tv_sec||now.st_mtimespec.tv_nsec!=before.st_mtimespec.tv_nsec||now.st_ctimespec.tv_sec!=before.st_ctimespec.tv_sec||now.st_ctimespec.tv_nsec!=before.st_ctimespec.tv_nsec||now.st_flags!=before.st_flags)return false;
#else
        if(now.st_mtim.tv_sec!=before.st_mtim.tv_sec||now.st_mtim.tv_nsec!=before.st_mtim.tv_nsec||now.st_ctim.tv_sec!=before.st_ctim.tv_sec||now.st_ctim.tv_nsec!=before.st_ctim.tv_nsec)return false;
#endif
#endif
        QFile latest(path);if(!latest.open(QIODevice::ReadOnly)||latest.size()!=qint64(expected.size()))return false;
#ifdef Q_OS_WIN
        BY_HANDLE_FILE_INFORMATION now{};FILE_BASIC_INFO current_basic{};const auto handle=reinterpret_cast<HANDLE>(_get_osfhandle(latest.handle()));if(!GetFileInformationByHandle(handle,&now)||!GetFileInformationByHandleEx(handle,FileBasicInfo,&current_basic,sizeof(current_basic))||now.dwVolumeSerialNumber!=before.dwVolumeSerialNumber||now.nFileIndexHigh!=before.nFileIndexHigh||now.nFileIndexLow!=before.nFileIndexLow||current_basic.LastWriteTime.QuadPart!=basic.LastWriteTime.QuadPart||current_basic.ChangeTime.QuadPart!=basic.ChangeTime.QuadPart||current_basic.FileAttributes!=basic.FileAttributes)return false;
#endif
        const auto bytes=latest.readAll();return bytes.size()==qint64(expected.size())&&std::equal(bytes.begin(),bytes.end(),expected.begin(),[](char a,std::uint8_t b){return std::uint8_t(a)==b;});};
    if(!unchanged())return false;QTemporaryFile temporary(info.absolutePath()+"/.paintman-thumbnail-XXXXXX");if(!temporary.open())return false;
    if(temporary.write(reinterpret_cast<const char*>(replacement.data()),qint64(replacement.size()))!=qint64(replacement.size())||!temporary.flush())return false;
#ifndef Q_OS_WIN
    if(fchown(temporary.handle(),before.st_uid,before.st_gid)||fchmod(temporary.handle(),before.st_mode&07777))return false;
#ifdef Q_OS_MACOS
    if(fcopyfile(source.handle(),temporary.handle(),nullptr,COPYFILE_METADATA))return false;
#elif defined(Q_OS_LINUX)
    const auto count=flistxattr(source.handle(),nullptr,0);if(count<0)return false;QByteArray names(qsizetype(count),'\0');if(flistxattr(source.handle(),names.data(),std::size_t(count))!=count)return false;
    for(const char* name=names.constData();name<names.constData()+names.size();name+=std::strlen(name)+1){const auto size=fgetxattr(source.handle(),name,nullptr,0);if(size<0)return false;QByteArray value(qsizetype(size),'\0');if(fgetxattr(source.handle(),name,value.data(),std::size_t(size))!=size||fsetxattr(temporary.handle(),name,value.constData(),std::size_t(size),0))return false;}
#endif
    struct stat copied{};if(fstat(temporary.handle(),&copied)||copied.st_uid!=before.st_uid||copied.st_gid!=before.st_gid||(copied.st_mode&07777)!=(before.st_mode&07777)||fsync(temporary.handle()))return false;
#endif
    if(staged)staged();if(!unchanged())return false;temporary.close();source.close();
#ifdef Q_OS_WIN
    const bool published=ReplaceFileW(reinterpret_cast<LPCWSTR>(path.utf16()),reinterpret_cast<LPCWSTR>(temporary.fileName().utf16()),nullptr,0,nullptr,nullptr)!=0;
#else
    const bool published=::rename(native_path(temporary.fileName()).c_str(),native_path(path).c_str())==0;
#endif
    if(published)temporary.setAutoRemove(false);return published;
}
}
