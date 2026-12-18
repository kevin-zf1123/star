#pragma once
#include "../preference_settings.hpp"
#include <QSize>
#include "retas/svd.hpp"
class QWidget;
namespace paintman {
using SvdImportSettings=retas::SvdImportSettings;
SvdImportSettings svd_import_settings();
QSize svd_import_size(std::span<const std::uint8_t>,const SvdImportSettings&);
void edit_svd_import_settings(QWidget*,const QString& path);
}
