#pragma once
#include <QString>
#include <filesystem>

namespace paintman {
inline std::filesystem::path native_path(const QString& path){
#ifdef _WIN32
    return std::filesystem::path(path.toStdWString());
#else
    auto bytes=path.toUtf8();return std::filesystem::path(std::string(bytes.constData(),bytes.size()));
#endif
}
inline QString ui_path(const std::filesystem::path& path){
#ifdef _WIN32
    return QString::fromStdWString(path.wstring());
#else
    return QString::fromUtf8(path.c_str());
#endif
}
}
