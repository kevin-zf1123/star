#include "retas/pressure_setting.hpp"
#include "retas/document.hpp"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
namespace {
using namespace retas;int checks{};
void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
std::filesystem::path native(const QString& path){const auto b=path.toUtf8();return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(b.data()),std::size_t(b.size())));}
struct Run{int code;QByteArray out,error;};
Run run(const QString& exe,const QString& in,const QString& out,const QStringList& args={}){QProcess p;p.start(exe,QStringList{in,out,"pressure-setting"}+args);check(p.waitForStarted(10000),"start actual pressure CLI");check(p.waitForFinished(30000),"pressure CLI completes");check(p.exitStatus()==QProcess::NormalExit,"pressure CLI exits normally");return {p.exitCode(),p.readAllStandardOutput(),p.readAllStandardError()};}
QJsonObject success(const QString& exe,const QString& in,const QString& out,const QStringList& args={}){auto r=run(exe,in,out,args);if(r.code)throw std::runtime_error(r.error.toStdString());check(r.error.isEmpty(),"pressure CLI has no diagnostics on success");const auto json=QJsonDocument::fromJson(r.out);check(json.isObject()&&json.object()["operation"].toString()=="pressure-setting","pressure CLI returns its actual operation");return json.object();}
void rejected(const QString& exe,const QString& in,const QString& out,const QStringList& args){const auto before=read_file(native(out));const auto r=run(exe,in,out,args);check(r.code!=0&&!r.error.isEmpty()&&read_file(native(out))==before,"rejected pressure CLI preserves existing output");}
}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
    check(argc==2,"CLI test receives process path");const auto exe=QString::fromUtf8(argv[1]);QTemporaryDir temp;check(temp.isValid(),"create pressure test directory");const auto file=temp.filePath("pressure.bin"),out=temp.filePath("output.bin"),pff=temp.filePath("raw.pff"),root=temp.filePath("native-圧力");
    auto json=success(exe,"-",file);check(read_file(native(file))==encode_pressure_setting(PressureSetting{})&&json["count"].toInt()==2,"CLI creates native identity pressure file");
    json=success(exe,file,"-",{"--sample","0","--sample","0.5","--sample","1","--dump-table"});const auto samples=json["samples"].toArray();check(samples.size()==3&&samples[0].toDouble()==0&&samples[1].toDouble()==127.0/255&&samples[2].toDouble()==1&&json["table"].toArray().size()==256,"CLI consumes table with native quantization");
    json=success(exe,file,"-",{"--input-source","mouse","--sample","-1","--sample","2"});check(json["samples"].toArray()[0].toDouble()==1&&json["samples"].toArray()[1].toDouble()==1,"CLI mouse bypass is explicit");
    PressureSetting raw;raw.count=-17;raw.points[2]={INT32_MIN,INT32_MAX};for(unsigned i=0;i<256;++i)raw.table[i]=std::uint8_t(255-i);auto bytes=encode_pressure_setting(raw);bytes.push_back(0xee);write_file_atomic(native(file),bytes);
    json=success(exe,file,out,{"--sample","0.5"});check(read_file(native(out))==encode_pressure_setting(raw)&&read_file(native(file))==bytes&&json["samples"].toArray()[0].toDouble()==128.0/255,"CLI import/export preserves raw count, inactive slots and custom LUT without rebuild");
    rejected(exe,file,out,{"--rebuild"});
    const QStringList points{"--point","100","0","--point","200","255"};success(exe,file,out,points);const auto edited=decode_pressure_setting(read_file(native(out)));check(edited.count==2&&edited.points[2]==raw.points[2]&&edited.table[100]==2&&edited.table[150]==129,"CLI point editing rebuilds native slope bug while preserving inactive slots");
    success(exe,out,pff,{"--output-kind","pff"});auto records=decode_preference_archive(read_file(native(pff)));check(records.size()==3&&records[1].label==ascii("CtrlPoint%d1")&&records[1].payload==Bytes{0,0,0,100,0,0,0,0},"CLI exports exact typed PFF keys and BE point payload");
    records.push_back({ascii("opaque"),Bytes{8,9}});records.push_back({ascii("CtrlPoint%d4"),Bytes{7}});write_file_atomic(native(pff),encode_preference_archive(records));const auto pff_out=temp.filePath("copy.pff");success(exe,pff,pff_out,{"--input-kind","pff","--output-kind","pff"});check(decode_preference_archive(read_file(native(pff_out)))==records,"raw PFF copy preserves unshadowed unknown and inactive fields");
    success(exe,pff,root,{"--input-kind","pff","--output-kind","native","--pref-code-page","1252"});check(std::filesystem::exists(native(root)/"Data"/"PressureSetting"/"pref.pff"),"actual native CLI targets correct owner tree");
    auto host=NativePreferenceHost::open(native(root),"Data\\PressureSetting",2,{1252});host->append({ascii("unknown"),Bytes{11}});host->close();success(exe,pff,root,{"--input-kind","pff","--output-kind","native","--pref-code-page","1252"});
    auto reader=NativePreferenceHost::open(native(root),"Data\\PressureSetting",1,{1252});check(reader->lookup(ascii("unknown"),1).status==PrefLookupStatus::Found,"native CLI Close preserves old unknown records");reader->close();
    success(exe,root,file,{"--input-kind","native","--pref-code-page","1252"});auto native_value=decode_pressure_setting(read_file(native(file)));check(native_value.points[0]==edited.points[0]&&native_value.points[1]==edited.points[1]&&native_value.table==edited.table&&native_value.points[2]==PressureControlPoint{},"native CLI loads active points and reconstructs LUT; fresh inactive slots remain defaults");
    for(const QStringList bad:{QStringList{"--point","1","1"},QStringList{"--point","0","0","--point","256","255"},QStringList{"--sample","1.1"},QStringList{"--sample","nan"},QStringList{"--input-kind","wrong"},QStringList{"--output-kind","none"},QStringList{"--pref-code-page","1252"},QStringList{"--rebuild","--rebuild"},QStringList{"--unknown"}})rejected(exe,file,out,bad);
    const auto missing=temp.filePath("must-not-create");const auto fail=run(exe,"-",missing,{"--output-kind","native","--sample","2"});check(fail.code!=0&&!std::filesystem::exists(native(missing)),"invalid sample is checked before native output directory creation");
    rejected(exe,root,out,{"--input-kind","native","--pref-code-page","0"});write_file_atomic(native(file),Bytes(291));rejected(exe,file,out,{});
    std::cout<<checks<<" pressure CLI checks passed\n";
}catch(const std::exception& e){std::cerr<<"pressure CLI after "<<checks<<": "<<e.what()<<'\n';return 1;}}
