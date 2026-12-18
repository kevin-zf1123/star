#include "io/document_io.hpp"
#include "platform_paths.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QTemporaryDir>
#include <iostream>
#include <zlib.h>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class F>void rejects(F fn,const char* message){bool rejected{};try{fn();}catch(const std::exception&){rejected=true;}check(rejected,message);}
unsigned first_filter(const retas::Bytes& bytes){
    retas::Reader reader(bytes);reader.take(8);retas::Bytes compressed;
    while(reader.remaining()){
        const auto length=reader.u32();const auto type=reader.take(4);const auto body=reader.take(length);reader.u32();
        if(type[0]=='I'&&type[1]=='D'&&type[2]=='A'&&type[3]=='T')compressed.insert(compressed.end(),body.begin(),body.end());
        if(type[0]=='I'&&type[1]=='E'&&type[2]=='N'&&type[3]=='D')break;
    }
    z_stream stream{};check(inflateInit(&stream)==Z_OK,"initialize independent file inflate");
    stream.next_in=compressed.data();stream.avail_in=uInt(compressed.size());unsigned char value{};
    stream.next_out=&value;stream.avail_out=1;const auto status=inflate(&stream,Z_NO_FLUSH);
    inflateEnd(&stream);check((status==Z_OK||status==Z_STREAM_END)&&stream.total_out==1,"decode actual file filter byte");return value;
}
}
int main(int argc,char** argv){
    QCoreApplication application(argc,argv);QTemporaryDir temp;
    try{
        check(temp.isValid(),"temporary directory");
        using namespace retas;using namespace paintman;
        const Pixel precise{0x1234,0x4567,0x9abc,0xdef0};
        const PngFilter filters[]{PngFilter::None,PngFilter::Sub,PngFilter::Up,PngFilter::Average,PngFilter::Paeth};
        for(unsigned i=0;i<5;++i){
            Document document(make_document(3,2,64));
            document.transact("paint",[&](auto& data){data.active_plane()->raster->set_pixel(1,1,precise);});
            DocumentFileState file;file.write_options.png_16bit=true;file.write_options.png_filter=filters[i];
            const auto path=temp.filePath(QString("filter-%1.png").arg(i));
            save_document_file(document,file,path);
            const auto bytes=read_file(native_path(path));
            check(bytes[24]==16&&bytes[25]==6&&first_filter(bytes)==i,"Save As routes selected depth and filter to PNG rows");
            check(!document.modified()&&document.can_undo()&&document.path==native_path(path)&&file.source_path==QFileInfo(path).absoluteFilePath(),"Save As publishes path and saved revision while retaining history");
            check(decode_retas_resource_archive(bytes).has_value(),"Save preserves host RETAS resource archive after IEND");
            auto reopened=load_document_file(path);
            check(reopened.data.active_plane()->raster->pixel(1,1)==Pixel::rgba8(precise.r>>8,precise.g>>8,precise.b>>8,precise.a>>8),"reopen retains established strip16 import");
            document.transact("later paint",[](auto& data){data.active_plane()->raster->set_pixel(2,0,Pixel::rgba8(70,80,90));});
            save_document_file(document,file,path);
            check(first_filter(read_file(native_path(path)))==i&&file.write_options.png_filter==filters[i]&&!document.modified(),"subsequent Save retains per-document PNG filter");
            document.undo();check(document.modified()&&document.data.active_plane()->raster->pixel(2,0).a==0,"Undo after Save restores prior pixels and dirty state");
            document.redo();check(!document.modified(),"Redo reaches the saved PNG revision");
        }
        auto moving_data=make_document(3,4001,64);moving_data.layers[0].common.flags[2]=1;moving_data.active_plane()->common.flags[2]=1;
        moving_data.active_plane()->raster->set_pixel(1,1,precise);Document moving(std::move(moving_data));
        moving.set_region_selection(rectangle_selection({0,0,3,3},{},{3,4001}));
        moving.begin_floating_selection_move("capture");moving.move_floating_selection(0,2);
        check(moving.has_floating_selection(),"large PNG fixture retains floating payload before Save");
        DocumentFileState moving_file;moving_file.write_options.png_16bit=true;const auto moving_path=temp.filePath("moving.png");
        unsigned progress_count{};PngWriteContext moving_progress;
        moving_progress.progress=[&](std::size_t,std::size_t){++progress_count;};moving_progress.cancelled=[]{return false;};
        save_document_file(moving,moving_file,moving_path,SavePolicy::LegacyCanonical,moving_progress);
        check(progress_count==40&&!moving.has_floating_selection()&&!moving.modified(),"post-settlement generation allows all large PNG progress callbacks without false cancellation");
        const auto moved=load_document_file(moving_path);
        check(moved.data.active_plane()->raster->pixel(1,3)==Pixel::rgba8(precise.r>>8,precise.g>>8,precise.b>>8,precise.a>>8)&&!moved.data.active_plane()->raster->pixel(1,1).a,"large PNG Save serializes settled moved content");
        moving.undo();check(moving.has_floating_selection()&&moving.modified(),"floating settlement remains independently undoable after large PNG Save");
        Document document(make_document(1,4001,64));
        document.transact("paint",[&](auto& data){data.active_plane()->raster->set_pixel(0,200,precise);});
        DocumentFileState file;file.write_options.png_16bit=true;file.write_options.png_filter=PngFilter::Paeth;
        const auto path=temp.filePath("protected.png");const Bytes sentinel{'o','l','d'};write_file_atomic(native_path(path),sentinel);
        const auto original=encode_cel(document.data);const auto generation=document.state_generation();
        bool cancelled{};PngWriteContext cancel;
        cancel.progress=[](std::size_t rows,std::size_t total){check(rows==100&&total==4001,"cancel occurs at the first large-image row boundary");};
        cancel.cancelled=[]{return true;};
        try{save_document_file(document,file,path,SavePolicy::LegacyCanonical,cancel);}catch(const PngWriteCancelled&){cancelled=true;}
        check(cancelled&&read_file(native_path(path))==sentinel&&encode_cel(document.data)==original&&document.state_generation()==generation&&document.modified()&&file.source_path.isEmpty(),"cancelled Save preserves destination, pixels, history, dirty state and file identity");
        bool mutated{};PngWriteContext reentrant;
        reentrant.progress=[&](std::size_t,std::size_t){if(!mutated){mutated=true;document.transact("newer edit",[](auto& data){data.active_plane()->raster->set_pixel(0,300,Pixel::rgba8(7,8,9));});}};
        rejects([&]{save_document_file(document,file,path,SavePolicy::LegacyCanonical,reentrant);},"source mutation during row progress rejects stale save publication");
        check(mutated&&read_file(native_path(path))==sentinel&&file.source_path.isEmpty()&&document.state_generation()==generation+1&&document.modified()&&document.data.active_plane()->raster->pixel(0,300)==Pixel::rgba8(7,8,9),"stale Save preserves destination and the newer document edit");
        document.undo();check(encode_cel(document.data)==original,"newer callback edit remains independently undoable");
        file.write_options.png_filter=static_cast<PngFilter>(0);
        rejects([&]{save_document_file(document,file,path);},"invalid PNG settings reject Save");
        check(read_file(native_path(path))==sentinel&&document.modified()&&file.source_path.isEmpty(),"failed Save publishes no file state");
        std::cout<<checks<<" PNG document checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
