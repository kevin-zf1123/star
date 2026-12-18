#include "retas/capacity.hpp"
#include <cmath>
#include <algorithm>
#include "../preference_settings.hpp"
#include "image_io.hpp"
#include "svd_import_settings.hpp"
#include "../canvas/canvas.hpp"
#include "../platform_paths.hpp"
#include "retas/document.hpp"
#include "retas/image_codecs.hpp"
#include "retas/pict.hpp"
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QBuffer>
#include <cmath>

namespace paintman {
QString ImageFormat::filter() const {
    QStringList patterns;for(const auto& ext:extensions)patterns<<"*."+ext;
    return name+" ("+patterns.join(' ')+")";
}
QList<ImageFormat> image_formats(){
    QList<ImageFormat> formats{{"PNG","png",{"png"}}, {"BMP","bmp",{"bmp","dib"}},
        {"JPEG","jpeg",{"jpg","jpeg"}}, {"TIFF","tiff",{"tif","tiff"}}, {"Targa","tga",{"tga"}},
        {"SGI","sgi",{"sgi"}}, {"SOFTIMAGE PIC","pic",{"pic"}}, {"PICT","pict",{"pict","pct"}}, {"LIF","lif",{"lif"}}, {"STYLOS Sketch","skf",{"skf"}}, {"Photoshop","psd",{"psd"}}, {"3D Studio MAX RLA","rla",{"rla"}}, {"Raw Format","raw",{"raw"}}, {"YUV","yuv",{"yuv"}}};
    const auto readers=QImageReader::supportedImageFormats(),writers=QImageWriter::supportedImageFormats();
    for(auto& format:formats){
        const bool native=format.codec=="tga"||format.codec=="tiff"||format.codec=="sgi"||format.codec=="raw"||format.codec=="pic"||format.codec=="pict"||format.codec=="lif"||format.codec=="yuv"||format.codec=="psd"||format.codec=="bmp"||format.codec=="rla"||format.codec=="skf";
        format.readable=native?(format.codec!="raw"&&format.codec!="yuv"):readers.contains(format.codec);format.writable=format.codec=="png"||(native?(format.codec!="lif"&&format.codec!="psd"&&format.codec!="rla"&&format.codec!="skf"):writers.contains(format.codec));
    }
    formats.append({"STYLOS 矢量画稿","svd",{"svd"},true,false});
    return formats;
}
QString image_open_filter(){
    QStringList patterns{"*.cel","*.dga"},filters;
    for(const auto& f:image_formats())if(f.readable){for(const auto& e:f.extensions)patterns<<"*."+e;filters<<f.filter();}
    filters.prepend("画稿与图像 ("+patterns.join(' ')+")");filters<<"所有文件 (*)";return filters.join(";;");
}
QString image_export_filter(){
    QStringList filters;for(const auto& f:image_formats())if(f.writable)filters<<f.filter();return filters.join(";;");
}
QString image_export_path(QString path,const QString& selected_filter){
    if(QFileInfo(path).suffix().isEmpty())for(const auto& f:image_formats())if(f.writable&&f.filter()==selected_filter)return path+"."+f.extensions.front();
    return path;
}
retas::Raster read_image_file(const QString& path,ImageReadOptions options){
    const auto bytes=retas::read_file(native_path(path));
    return decode_image(QFileInfo(path).suffix(),bytes,options);
}
namespace {
double import_resolution(double reported,std::optional<double> fallback){
    double dpi=reported==-1?(fallback?*fallback:PreferenceSettings().value("PrefInfo/RasterDPI",144).toDouble()):reported;
    if(!std::isfinite(dpi))throw std::invalid_argument("Image resolution is not finite");return std::clamp(dpi,37.5,1440.0);
}
double png_resolution(std::span<const std::uint8_t> bytes){
    if(bytes.size()<8)return -1;std::size_t offset=8;
    while(bytes.size()-offset>=12){retas::Reader reader(bytes.subspan(offset));const auto size=reader.u32();if(size>reader.remaining()-8)return -1;const auto type=reader.bytes(4);
        if(type==retas::ascii("pHYs")&&size==9){const auto x=reader.u32();reader.u32();return reader.u8()==1?double(x)*2.54/100:-1;}
        offset+=std::size_t(size)+12;
    }return -1;
}
double jpeg_resolution(std::span<const std::uint8_t> bytes){
    std::size_t offset=2;while(offset<bytes.size()){
        if(bytes[offset++]!=0xff)return -1;while(offset<bytes.size()&&bytes[offset]==0xff)++offset;if(offset==bytes.size())return -1;const auto marker=bytes[offset++];if(marker==0xda||marker==0xd9)return -1;if(marker==1||(marker>=0xd0&&marker<=0xd8))continue;if(bytes.size()-offset<2)return -1;
        const auto length=std::size_t(bytes[offset])*256+bytes[offset+1];if(length<2||length>bytes.size()-offset)return -1;const auto payload=bytes.subspan(offset+2,length-2);
        if(marker==0xe0&&payload.size()>=12&&std::equal(payload.begin(),payload.begin()+5,reinterpret_cast<const std::uint8_t*>("JFIF"))){const auto density=unsigned(payload[8])*256+payload[9];return payload[7]==1?double(density):payload[7]==2?density*2.54:-1;}
        offset+=length;
    }return -1;
}
}
retas::Raster decode_image(const QString& requested_extension,std::span<const std::uint8_t> bytes,ImageReadOptions options){
    if(bytes.size()>retas::capacity::bytes)throw std::length_error("Image input exceeds supported limit");
    const auto extension=requested_extension.toLower();
    QByteArray codec;
    for(const auto& format:image_formats())if(format.readable&&format.extensions.contains(extension)){codec=format.codec;break;}
    if(codec.isEmpty())throw std::invalid_argument("Unsupported image import extension");
    if(extension=="bmp"||extension=="dib"){auto result=retas::decode_bmp(bytes);double reported=0;retas::Reader info(bytes,retas::Endian::Little);info.take(14);if(info.u32()==40){info.take(20);reported=std::round(double(info.i32())*2.54/100*10)/10;}result.resolution=import_resolution(reported,options.default_resolution);return result;}
    if(extension=="tga"){auto result=retas::decode_tga(bytes);result.resolution=import_resolution(-1,options.default_resolution);return result;}
    if(extension=="tif"||extension=="tiff")return retas::decode_tiff(bytes);
    if(extension=="sgi"){auto result=retas::decode_sgi(bytes);result.resolution=import_resolution(-1,options.default_resolution);return result;}
    if(extension=="pic"){auto result=retas::decode_pic(bytes);result.resolution=import_resolution(-1,options.default_resolution);return result;}
    if(extension=="pict"||extension=="pct")return retas::decode_pict(bytes);
    if(extension=="svd")return retas::decode_svd(bytes,options.svd?*options.svd:svd_import_settings());
    if(extension=="skf")return retas::decode_skf(bytes);
    if(extension=="lif"){auto result=retas::decode_lif(bytes);result.resolution=import_resolution(-1,options.default_resolution);return result;}
    if(extension=="psd")return retas::decode_psd(bytes,options.psd_layer);
    if(extension=="rla")return retas::decode_rla(bytes,options.rla_selection).raster;
    QByteArray encoded=QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()),qsizetype(bytes.size()));
    QBuffer input(&encoded);input.open(QIODevice::ReadOnly);
    QImageReader reader(&input,codec);reader.setAutoTransform(false);reader.setDecideFormatFromContent(false);
    if(extension=="dib")reader.setFormat("bmp");
    const auto image=reader.read();if(image.isNull())throw std::runtime_error(reader.errorString().toStdString());
    const double dpi=import_resolution(extension=="png"?png_resolution(bytes):(extension=="jpg"||extension=="jpeg")?jpeg_resolution(bytes):image.dotsPerMeterX()>0?image.dotsPerMeterX()*0.0254:-1,options.default_resolution);
    retas::Raster result(image.width(),image.height(),32,dpi);
    if(extension=="png"&&(image.depth()>32||image.format()==QImage::Format_Grayscale16)){
        const auto wide=image.convertToFormat(QImage::Format_RGBA64);
        for(int y=0;y<wide.height();++y){const auto* row=reinterpret_cast<const QRgba64*>(wide.constScanLine(y));
            for(int x=0;x<wide.width();++x)result.set_pixel(x,y,retas::Pixel::rgba8(row[x].red()>>8,row[x].green()>>8,row[x].blue()>>8,row[x].alpha()>>8));}
    }else{
        const auto narrow=image.convertToFormat(QImage::Format_ARGB32);
        for(int y=0;y<narrow.height();++y){const auto* row=reinterpret_cast<const QRgb*>(narrow.constScanLine(y));
            for(int x=0;x<narrow.width();++x)result.set_pixel(x,y,retas::Pixel::rgba8(qRed(row[x]),qGreen(row[x]),qBlue(row[x]),qAlpha(row[x])));}
    }
    return result;
}
ImageExportOptions preference_image_export_options(ImageExportOptions value){
    PreferenceSettings settings;value.bmp_force24=settings.value("export/bmp/force24",value.bmp_force24).toBool();value.quality=settings.value("export/jpeg/quality",value.quality).toInt();value.sgi_compressed=settings.value("export/sgi/compressed",value.sgi_compressed).toBool();value.tga.compressed=settings.value("export/tga/compressed",value.tga.compressed).toBool();value.tga.depth=settings.value("export/tga/depth",value.tga.depth).toInt();value.yuv.interlaced=settings.value("export/yuv/interlaced",value.yuv.interlaced).toBool();value.yuv.pal=settings.value("export/yuv/pal",value.yuv.pal).toBool();value.png_16bit=settings.value("export/png/16bit",value.png_16bit).toBool();value.png_filter=retas::PngFilter(settings.value("export/png/filter",unsigned(value.png_filter)).toUInt());return value;
}
retas::Bytes encode_image(const QString& requested_extension,const retas::Raster& image,ImageExportOptions options,const retas::PngWriteContext& png_context){
    const auto extension=requested_extension.toLower();QByteArray codec;
    for(const auto& f:image_formats())if(f.writable&&f.extensions.contains(extension)){codec=f.codec;break;}
    if(codec.isEmpty())throw std::invalid_argument("Unsupported image export extension");
    if(codec=="png")return retas::encode_png(image,{options.png_filter,options.png_16bit},png_context);
    if(codec=="bmp")return retas::encode_bmp(image,options.bmp_force24);
    if(codec=="tga")return retas::encode_tga(image,options.tga);
    if(codec=="tiff")return retas::encode_tiff(image);
    if(codec=="sgi")return retas::encode_sgi(image,options.sgi_compressed);
    if(codec=="pic")return retas::encode_pic(image);
    if(codec=="pict")return retas::encode_pict(image);
    if(codec=="yuv")return retas::encode_yuv(image,options.yuv);
    if(codec=="raw")return retas::encode_raw(image);
    QByteArray bytes;QBuffer output(&bytes);if(!output.open(QIODevice::WriteOnly))throw std::runtime_error("Cannot open image buffer");
    QImageWriter writer(&output,codec);writer.setQuality(options.quality);
    const unsigned bytes_per_pixel=4;
    if((!image.can_edit()&&!(image.depth==24&&image.color_order==4))||image.width<=0||image.height<=0||
       std::uint64_t(image.width)*image.height>retas::capacity::bytes/bytes_per_pixel)throw std::invalid_argument("Unsupported image export layout or dimensions");
    QImage converted(image.width,image.height,QImage::Format_ARGB32);if(converted.isNull())throw std::bad_alloc();
    for(int y=0;y<image.height;++y){
        auto* row=reinterpret_cast<QRgb*>(converted.scanLine(y));
        for(int x=0;x<image.width;++x){const auto p=image.pixel(x,y);row[x]=qRgba(p.r>>8,p.g>>8,p.b>>8,p.a>>8);}
    }
    if(!writer.write(converted))throw std::runtime_error(writer.errorString().toStdString());
    return retas::Bytes(bytes.begin(),bytes.end());
}
void write_image_file(const QString& path,const retas::Raster& image,ImageExportOptions options,const retas::PngWriteContext& png_context){
    retas::write_file_atomic(native_path(path),encode_image(QFileInfo(path).suffix(),image,options,png_context));
}
}
