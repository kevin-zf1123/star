#include "retas/capacity.hpp"
#include "batch_image_codec_qt.hpp"
#include <QBuffer>
#include <QImageReader>
namespace retas::batch_image_detail {
namespace {QByteArray codec(std::string_view ext){return QByteArray(ext.data(),qsizetype(ext.size()));}}
bool qt_readable(std::string_view ext){return QImageReader::supportedImageFormats().contains(codec(ext));}
Raster qt_decode(std::string_view ext,std::span<const std::uint8_t> bytes,std::stop_token stop){
    if(bytes.size()>retas::capacity::bytes)throw std::length_error("Batch image input size overflow");QByteArray raw=QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()),qsizetype(bytes.size()));QBuffer buffer(&raw);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer,codec(ext));reader.setAutoTransform(false);reader.setDecideFormatFromContent(false);
    const auto size=reader.size();if(!size.isValid()||size.width()>retas::capacity::extent||size.height()>retas::capacity::extent||std::uint64_t(size.width())*size.height()>retas::capacity::pixels)throw std::length_error("Batch image decode size overflow");if(stop.stop_requested())throw std::runtime_error("Batch image cancelled");auto image=reader.read();if(image.isNull())throw std::runtime_error(reader.errorString().toStdString());const double dpi=image.dotsPerMeterX()>0?image.dotsPerMeterX()*.0254:144;
    Raster result(image.width(),image.height(),32,dpi);
    if(ext=="png"&&(image.depth()>32||image.format()==QImage::Format_Grayscale16)){image=image.convertToFormat(QImage::Format_RGBA64);if(image.isNull())throw std::bad_alloc();for(int y=0;y<image.height();++y){if(stop.stop_requested())throw std::runtime_error("Batch image cancelled");const auto* row=reinterpret_cast<const QRgba64*>(image.constScanLine(y));for(int x=0;x<image.width();++x)result.set_pixel(x,y,Pixel::rgba8(row[x].red()>>8,row[x].green()>>8,row[x].blue()>>8,row[x].alpha()>>8));}}
    else{image=image.convertToFormat(QImage::Format_ARGB32);if(image.isNull())throw std::bad_alloc();for(int y=0;y<image.height();++y){if(stop.stop_requested())throw std::runtime_error("Batch image cancelled");const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=0;x<image.width();++x)result.set_pixel(x,y,Pixel::rgba8(qRed(row[x]),qGreen(row[x]),qBlue(row[x]),qAlpha(row[x])));}}
    return result;
}
}
