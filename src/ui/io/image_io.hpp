#pragma once
#include "retas/tga.hpp"
#include "retas/svd.hpp"
#include "retas/image_codecs.hpp"
#include "retas/png.hpp"
#include <optional>
#include <QString>
#include <QStringList>

namespace paintman {
struct ImageFormat {QString name;QByteArray codec;QStringList extensions;bool readable{},writable{};QString filter() const;};
QList<ImageFormat> image_formats();
QString image_open_filter();
QString image_export_filter();
QString image_export_path(QString path,const QString& selected_filter);
struct ImageExportOptions {retas::TgaSettings tga;bool sgi_compressed{true};bool bmp_force24{true};int quality{100};retas::YuvSettings yuv;bool png_16bit{false};retas::PngFilter png_filter{retas::PngFilter::None};};
ImageExportOptions preference_image_export_options(ImageExportOptions fallback={});
struct ImageReadOptions {int psd_layer{-1};unsigned rla_selection{};std::optional<double> default_resolution;std::optional<retas::SvdImportSettings> svd;};
retas::Raster read_image_file(const QString& path,ImageReadOptions options={});
retas::Raster decode_image(const QString& extension,std::span<const std::uint8_t> bytes,ImageReadOptions options={});
retas::Bytes encode_image(const QString& extension,const retas::Raster& image,ImageExportOptions options={},const retas::PngWriteContext& png_context={});
void write_image_file(const QString& path,const retas::Raster& image,ImageExportOptions options={},const retas::PngWriteContext& png_context={});
}
