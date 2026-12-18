#include "io/image_io.hpp"
#include "retas/document.hpp"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class F> void rejects(F&& fn,const char* message){bool rejected=false;try{fn();}catch(const std::exception&){rejected=true;}check(rejected,message);}
unsigned bit_depth(const retas::Bytes& bytes){check(bytes.size()>25&&bytes[12]=='I'&&bytes[13]=='H'&&bytes[14]=='D'&&bytes[15]=='R',"PNG IHDR exists");return bytes[24];}
QImage independent_read(const retas::Bytes& bytes){QByteArray data(reinterpret_cast<const char*>(bytes.data()),qsizetype(bytes.size()));QBuffer buffer(&data);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer,"png");const auto image=reader.read();check(!image.isNull(),"independent Qt PNG decode");return image;}
QByteArray disk_bytes(const QString& path){QFile file(path);check(file.open(QIODevice::ReadOnly),"read test output");return file.readAll();}
}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
    retas::Raster source(3,2,64,300.0);
    const retas::Pixel samples[]{{0x1234,0x5678,0x9abc,0xdef0},{0xffff,1,0xabab,0x0102},{3,0x2201,0x7f00,0},{0x0100,0x101,0xfeff,0xffff},{0,0xffff,0,0x8001},{0xbeef,0xf00d,0x8123,0x4567}};
    for(int y=0;y<2;++y)for(int x=0;x<3;++x)source.set_pixel(x,y,samples[y*3+x]);
    const auto baseline=source;const auto raw=retas::encode_offscreen(source);
    paintman::ImageExportOptions wide;wide.png_16bit=true;
    const auto encoded=paintman::encode_image("PNG",source,wide);check(bit_depth(encoded)==16,"opt-in source64 writes16 IHDR");
    check(encoded[25]==6,"RGBA color type includes alpha");
    const auto decoded=independent_read(encoded);check(decoded.depth()==64,"reader retains16 bits per channel");
    const auto rgba=decoded.convertToFormat(QImage::Format_RGBA64);
    for(int y=0;y<2;++y){const auto* row=reinterpret_cast<const QRgba64*>(rgba.constScanLine(y));for(int x=0;x<3;++x){const auto p=samples[y*3+x];check(row[x].red()==p.r&&row[x].green()==p.g&&row[x].blue()==p.b&&row[x].alpha()==p.a,"all low bytes and straight alpha preserved including transparent color");}}
    check(decoded.dotsPerMeterX()==int(300.0/0.0254)&&decoded.dotsPerMeterY()==decoded.dotsPerMeterX(),"PNG physical resolution preserved");
    const auto stripped=paintman::decode_image("png",encoded);check(stripped.depth==32,"application import retains native strip16 contract");
    for(int y=0;y<2;++y)for(int x=0;x<3;++x){const auto p=samples[y*3+x];check(stripped.pixel(x,y)==retas::Pixel::rgba8(p.r>>8,p.g>>8,p.b>>8,p.a>>8),"application imports only high bytes");}
    const auto narrow=paintman::encode_image("png",source);check(bit_depth(narrow)==8,"default source64 still writes8");
    const auto narrow_image=independent_read(narrow).convertToFormat(QImage::Format_ARGB32);
    for(int y=0;y<2;++y)for(int x=0;x<3;++x){const auto p=samples[y*3+x];check(narrow_image.pixel(x,y)==qRgba(p.r/257,p.g/257,p.b/257,p.a/257),"default source64 reduction uses native scale by257");}
    retas::Raster source32(1,1);source32.set_pixel(0,0,retas::Pixel::rgba8(12,34,56,78));check(bit_depth(paintman::encode_image("png",source32,wide))==8,"source32 ignores wide flag");
    check(paintman::encode_image("bmp",source,wide)==paintman::encode_image("bmp",source),"PNG flag has no effect on other formats");
    QTemporaryDir directory;check(directory.isValid(),"temporary output directory");const auto path=directory.filePath("wide.png");
    paintman::write_image_file(path,source,wide);const auto on_disk=disk_bytes(path);check(on_disk==QByteArray(reinterpret_cast<const char*>(encoded.data()),qsizetype(encoded.size())),"disk API writes selected16 output");
    const auto reopened=paintman::read_image_file(path);check(reopened.depth==32&&reopened.same_pixels(stripped),"disk reopen preserves established strip16 behavior");
    auto invalid=source;invalid.resolution=std::numeric_limits<double>::quiet_NaN();
    rejects([&]{paintman::write_image_file(path,invalid,wide);},"encode failure propagates");check(disk_bytes(path)==on_disk,"encode failure leaves existing target intact");
    auto oversized=source;
    oversized.width=oversized.height=std::numeric_limits<int>::max();
    rejects([&]{paintman::write_image_file(path,oversized,wide);},"wide PNG byte size cannot be represented");check(disk_bytes(path)==on_disk,"unrepresentable PNG leaves target intact");
    const auto missing=directory.filePath("missing/output.png");rejects([&]{paintman::write_image_file(missing,source,wide);},"missing parent write fails");check(!QFile::exists(missing),"failed write creates no target");
    const auto target_directory=directory.filePath("directory.png");check(QDir{}.mkpath(target_directory),"create unwritable file target directory");rejects([&]{paintman::write_image_file(target_directory,source,wide);},"directory replacement fails safely");check(QDir(target_directory).exists(),"failed replace preserves directory");
    check(source.same_pixels(baseline)&&retas::encode_offscreen(source)==raw,"all writes and failures preserve source raw pixels");
    std::cout<<checks<<" PNG export checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}}
