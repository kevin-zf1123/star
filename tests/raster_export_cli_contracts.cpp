#include "retas/raster_export.hpp"
#include "retas/layer_plane.hpp"
#include "retas/png.hpp"
#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>

using namespace retas;
namespace {
int checks{};QString diagnostics;
void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(std::string(why)+": "+diagnostics.toStdString());}
std::filesystem::path path(const QString& value){return std::filesystem::path(value.toStdU16String());}
int run(const QString& executable,const QStringList& args){QProcess p;p.start(executable,args);check(p.waitForStarted(10000),"start real headless export CLI");
    if(!p.waitForFinished(30000)){p.kill();p.waitForFinished();throw std::runtime_error("export CLI timeout");}
    diagnostics=QString::fromUtf8(p.readAllStandardError());check(p.exitStatus()==QProcess::NormalExit,"export CLI exits normally");return p.exitCode();}
}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
    check(argc==2,"CLI executable argument");const auto executable=QString::fromLocal8Bit(argv[1]);QTemporaryDir directory;check(directory.isValid(),"temporary directory");
    const auto input=directory.filePath(QString::fromUtf8("调整.cel")),output=directory.filePath(QString::fromUtf8("导出.cel")),dga=directory.filePath("output.dga"),png=directory.filePath("output.png");
    auto data=make_document(8,8,32,100);for(int y=0;y<8;++y)for(int x=0;x<8;++x)data.active_plane()->raster->set_pixel(x,y,Pixel::rgba8(100,60,20));
    LayerCreateOptions factory;factory.family=0x40000200;auto adjust=make_layer(data.base,factory);AdjustParameters parameters;parameters.settings=ContrastSettings{0,20};adjust.planes[0].specific=encode_adjust_parameters(parameters);data.layers.push_back(adjust);
    const auto original=encode_cel(data);write_file_atomic(path(input),original);
    check(run(executable,{input,output,"raster-export"})==0,"CLI produces an export-owned CEL");
    const auto bytes=read_file(path(output));const auto reopened=decode_cel(bytes);
    check(reopened.layers.size()==2&&reopened.layers[0].family==0x10000100&&reopened.layers[1].family==0x10000100&&reopened.layers[0].planes[0].raster->pixel(3,3)==Pixel::rgba8(120,80,40),"saved CLI CEL bakes the independent mapped pixel and removes active Adjust ownership");
    check(run(executable,{output,png,"render"})==0,"actual export document renders through the real CLI");
    Raster expected(8,8,32,100);for(int y=0;y<8;++y)for(int x=0;x<8;++x)expected.set_pixel(x,y,Pixel::rgba8(120,80,40));
    check(read_file(path(png))==encode_png(expected),"complete PNG output matches independently specified mapped pixels");
    check(run(executable,{input,dga,"raster-export","--export-size","pixels","--export-width","16","--export-height","99","--export-whole","1","--export-include","raster","0","--export-include","raster","1"})==0,"CLI accepts independent sizing and ordered repeated category flags");
    const auto scaled=decode_cel(read_file(path(dga)));check(scaled.dga&&scaled.base.width()==16&&scaled.base.height()==16&&scaled.base.dpi==200&&scaled.layers[0].planes[0].raster->pixel(7,7)==Pixel::rgba8(120,80,40),"actual DGA writer preserves export depth, geometry and pixels");
    check(read_file(path(input))==original,"all export and render calls preserve original input bytes");
    for(const auto& args:std::vector<QStringList>{{input,output,"raster-export","--export-size","invalid"},{input,output,"raster-export","--export-include","unknown","1"},{input,output,"raster-export","--export-whole","2"},{input,output,"raster-export","--export-size","pixels","--export-width","-1"},{input,output,"raster-export","--export-trace-type","2147483648"},{input,output,"raster-export","--depth","64"}})
        check(run(executable,args)!=0&&read_file(path(output))==bytes,"invalid export options preserve prior output bytes");
    check(run(executable,{input,input,"raster-export"})!=0&&read_file(path(input))==original,"export refuses to overwrite its source CEL");
    Writer unsafe;unsafe.u32(0x100);unsafe.section({});data.layers[1].planes[0].specific=unsafe.data;write_file_atomic(path(input),encode_cel(data));
    check(run(executable,{input,output,"raster-export"})!=0&&read_file(path(output))==bytes,"unsafe active Adjust rejects without replacing an existing export");
    std::cout<<checks<<" raster export CLI checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
