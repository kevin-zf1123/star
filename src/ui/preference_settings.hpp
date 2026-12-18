#pragma once
#include "retas/native_preference_host.hpp"
#include <QSettings>
#include <QVariant>
#include <optional>

namespace paintman {
// Native application data and modern window layout have distinct owners.
// Explicit configuration also lets tests and embedding applications isolate
// their preference tree. Without it the QSettings adapter remains available.
void configure_native_preferences(std::optional<std::filesystem::path>,retas::NativePreferenceEncoding={65001});
std::optional<std::filesystem::path> native_preferences_root();
retas::NativePreferenceEncoding native_preferences_encoding();
void flush_native_preferences(); // per-leaf Close; errors retain unflushed fields
void invalidate_native_preferences(); // only when there are no pending writes
QVariant preference_value(const QSettings&,const QString&,const QVariant& fallback={});
void set_preference_value(QSettings&,const QString&,const QVariant&);
bool preference_contains(const QSettings&,const QString&);

class PreferenceSettings : public QSettings {
public:
    using QSettings::QSettings;
    QVariant value(const QString& key,const QVariant& fallback={}) const {return preference_value(*this,key,fallback);}
    void setValue(const QString& key,const QVariant& value){set_preference_value(*this,key,value);}
    std::size_t history_limit() const {
        const int count = value("PrefInfo/UndoCount", 10).toInt();
        return count > 0 ? static_cast<std::size_t>(count) : 0;
    }
    bool contains(const QString& key) const {return preference_contains(*this,key);}
};
}
