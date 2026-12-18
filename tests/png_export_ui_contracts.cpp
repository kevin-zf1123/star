#include "../src/document/modal_document_guard.hpp"
#include "main_window.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QImageReader>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
QString command_phase;
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void command(paintman::MainWindow& window,const char* id){command_phase=QString::fromLatin1(id);auto* action=window.findChild<QAction*>(id);check(action&&action->isEnabled(),"PNG production QAction is enabled");action->trigger();}
enum class Outcome {Accept,CancelRaster,CancelFile,CancelPng,NoDialogs};
void dialogs(paintman::MainWindow& window,const char* id,const QString& path,Outcome outcome=Outcome::Accept,
    bool wide=true,const std::function<void()>& at_png={}){
    int raster=0,files=0,png=0;std::exception_ptr failure;QString error;QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        auto* modal=QApplication::activeModalWidget();if(!modal)return;
        try{
            if(modal->objectName()=="raster-export-settings-dialog"){
                check(++raster==1,"Export opens one raster preparation dialog");
                auto* dialog=qobject_cast<QDialog*>(modal);check(dialog,"raster preparation dialog exists");
                if(outcome==Outcome::CancelRaster||outcome==Outcome::NoDialogs)dialog->reject();else dialog->accept();return;
            }
            if(auto* file=qobject_cast<QFileDialog*>(modal)){
                if(files)return;++files;
                if(outcome==Outcome::CancelFile||outcome==Outcome::NoDialogs){file->reject();return;}
                file->setOption(QFileDialog::DontConfirmOverwrite,true);file->selectNameFilter("PNG (*.png)");file->selectFile(path);
                QMetaObject::invokeMethod(file,"accept",Qt::DirectConnection);return;
            }
            if(modal->objectName()=="png-export-settings"){
                if(png)return;++png;auto* dialog=qobject_cast<QDialog*>(modal);check(dialog,"actual PNG settings dialog exists");
                auto* checkbox=dialog->findChild<QCheckBox*>("png-export-16bit");check(checkbox,"actual PNG16 checkbox exists");checkbox->setChecked(wide);
                if(at_png)at_png();if(outcome==Outcome::CancelPng||outcome==Outcome::NoDialogs)dialog->reject();else dialog->accept();return;
            }
            if(auto* box=qobject_cast<QMessageBox*>(modal)){error=box->text();box->done(QMessageBox::Ok);}
        }catch(...){failure=std::current_exception();if(auto* dialog=qobject_cast<QDialog*>(modal))dialog->reject();}
    });timer.start(1);command(window,id);timer.stop();if(failure)std::rethrow_exception(failure);
    check(error.isEmpty(),error.isEmpty()?"PNG flow reports no unexpected errors":error.toUtf8().constData());
    check(raster==(QString::fromLatin1(id)=="FILE_EXPORT_RASTER"?1:0),"only Raster Export opens the preparation dialog");
    check(outcome==Outcome::NoDialogs||outcome==Outcome::CancelRaster?(files==0&&png==0):(files==1&&png==(outcome==Outcome::CancelFile?0:1)),
        "PNG command displays exactly its expected file and format dialogs");
}
QByteArray bytes(const QString& path){
    QFile file(path);const bool opened=file.open(QIODevice::ReadOnly);
    const auto message=QString("PNG test file opens after %1: %2 (%3)").arg(command_phase,path,file.errorString()).toStdString();
    check(opened,message.c_str());return file.readAll();
}
void exact_png(const QString& path,int x,int y,retas::Pixel expected){
    const auto raw=bytes(path);check(raw.size()>25&&raw.mid(12,4)=="IHDR"&&static_cast<unsigned char>(raw[24])==16
        &&static_cast<unsigned char>(raw[25])==6,"production PNG writes16-bit RGBA IHDR");
    QImageReader reader(path,"png");const auto decoded=reader.read();check(!decoded.isNull()&&decoded.depth()==64,"independent Qt reader retains PNG16 channels");
    const auto image=decoded.convertToFormat(QImage::Format_RGBA64);const auto pixel=reinterpret_cast<const QRgba64*>(image.constScanLine(y))[x];
    if(pixel.red()!=expected.r||pixel.green()!=expected.g||pixel.blue()!=expected.b||pixel.alpha()!=expected.a)std::cerr<<"PNG actual "<<pixel.red()<<","<<pixel.green()<<","<<pixel.blue()<<","<<pixel.alpha()<<" expected "<<expected.r<<","<<expected.g<<","<<expected.b<<","<<expected.a<<"\n";
    check(pixel.red()==expected.r&&pixel.green()==expected.g&&pixel.blue()==expected.b&&pixel.alpha()==expected.a,
        "production PNG retains independent-reader low bytes and straight alpha");
}
const retas::Pixel precise{0x1234,0x5678,0x9abc,0xdef0},changed{0x3210,0x7654,0xba98,0x9876};
// Raster Export constructs depth32; native normal 32->64 expands RGB by257
// and alpha by256 (native-image-output-contract.md, typed transfer table).
const retas::Pixel exported_precise{0x1212,0x5656,0x9a9a,0xde00};
const retas::Pixel exported_changed{0x3232,0x7676,0xbaba,0x9800};
QString seed(const QTemporaryDir& temp,const char* name){
    const auto path=temp.filePath(QString::fromLatin1(name)+".cel");auto data=retas::make_document(8,8,64);
    data.active_plane()->raster->set_pixel(1,1,precise);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));return path;
}
void export_save_and_cancel(const QTemporaryDir& temp){
    const auto path=seed(temp,"source");paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"PNG fixture opens source Canvas");
    const auto owner=canvas->document;owner->transact("source edit",[](auto& data){data.active_plane()->raster->set_pixel(2,2,changed);});canvas->refresh();if(canvas->changed)canvas->changed();
    const auto original=retas::encode_cel(owner->data);const auto generation=owner->state_generation();const auto old_path=owner->path;
    const auto exported=temp.filePath("exported.png");dialogs(window,"FILE_EXPORT_RASTER",exported);exact_png(exported,1,1,exported_precise);exact_png(exported,2,2,exported_changed);
    check(owner->modified()&&owner->can_undo()&&owner->state_generation()==generation&&owner->path==old_path&&retas::encode_cel(owner->data)==original,
        "ordinary Export preserves source pixels, path, dirty state and history");
    check(QSettings{}.value("export/png/16bit").toBool(),"successful PNG16 export retains its setting");
    const auto existing=bytes(exported);
    for(const auto* id:{"FILE_EXPORT_RASTER","FILE_SAVEAS"}){
        dialogs(window,id,exported,Outcome::CancelPng,false);
        check(bytes(exported)==existing&&owner->path==old_path&&owner->state_generation()==generation&&owner->modified()
            &&retas::encode_cel(owner->data)==original&&QSettings{}.value("export/png/16bit").toBool(),
            "PNG settings Cancel preserves an existing destination, source history/path and previously saved format preference");
    }
    const auto absent=temp.filePath("cancelled-file.png");dialogs(window,"FILE_EXPORT_RASTER",absent,Outcome::CancelFile);
    check(!QFile::exists(absent)&&owner->state_generation()==generation,"file-dialog Cancel writes no output or history");
    dialogs(window,"FILE_EXPORT_RASTER",absent,Outcome::CancelRaster);
    check(!QFile::exists(absent)&&owner->state_generation()==generation,"raster preparation Cancel writes no output or history");
    const auto saved=temp.filePath("save-as.png");dialogs(window,"FILE_SAVEAS",saved);exact_png(saved,1,1,precise);
    check(!owner->modified()&&owner->path==paintman::native_path(saved),"PNG16 Save As clears dirty and updates the document destination");
    owner->transact("later edit",[](auto& data){data.active_plane()->raster->set_pixel(3,3,changed);});canvas->refresh();if(canvas->changed)canvas->changed();
    dialogs(window,"FILE_SAVE",{},Outcome::NoDialogs);exact_png(saved,3,3,changed);
    check(!owner->modified()&&owner->path==paintman::native_path(saved),"direct Save retains PNG16 options without a second format dialog");
}
void modal_source_mutation(const QTemporaryDir& temp){
    const auto path=seed(temp,"mutation-source");paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"mutation fixture opens source");
    const auto owner=canvas->document;const auto generation=owner->state_generation();const auto destination=temp.filePath("stale-export.png");
    const retas::Bytes sentinel{'o','l','d'};retas::write_file_atomic(paintman::native_path(destination),sentinel);QSettings{}.setValue("export/png/16bit",false);
    dialogs(window,"FILE_EXPORT_RASTER",destination,Outcome::Accept,true,[&]{owner->transact("newer modal edit",[](auto& data){data.active_plane()->raster->set_pixel(4,4,changed);});});
    check(retas::read_file(paintman::native_path(destination))==sentinel&&owner->state_generation()==generation+1
        &&owner->data.active_plane()->raster->pixel(4,4)==changed&&owner->path==paintman::native_path(path)&&owner->can_undo()
        &&!QSettings{}.value("export/png/16bit").toBool(),"source mutation during PNG settings aborts stale export and retains the newer edit without publishing preferences");
}
void floating_export(const QTemporaryDir& temp){
    const auto path=seed(temp,"floating-source"),target_path=temp.filePath("floating-target.cel");
    retas::write_file_atomic(paintman::native_path(target_path),retas::encode_cel(retas::make_document(8,8)));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* source=window.active_canvas();check(source,"floating PNG source opens");
    source->document->set_region_selection(retas::rectangle_selection({0,0,4,4},{},{8,8}));source->refresh();command(window,"EDIT_COPY");
    window.open_file(target_path);drain();auto* canvas=window.active_canvas();check(canvas&&canvas!=source,"floating PNG target opens");const auto owner=canvas->document;
    command(window,"EDIT_PASTE");check(owner->has_floating_selection(),"production typed Paste provides pending export content");owner->move_floating_selection(2,1);canvas->refresh();
    const auto payload=owner->floating_selection()->layers;const auto output=temp.filePath("floating-export.png");dialogs(window,"FILE_EXPORT_RASTER",output);exact_png(output,3,2,{0x1212,0x5656,0x9a9b,0xde00}); // Two-owner complement normalization rounds blue up by one WORD.
    check(!owner->has_floating_selection()&&owner->data.layers.size()==2&&owner->modified()&&owner->path==paintman::native_path(target_path),
        "Export settles moved foreign payload into a new layer without treating export as Save");
    command(window,"EDIT_UNDO");
    retas::DocumentData restored_payload,expected_payload;check(owner->has_floating_selection(),"Export Undo restores a pending payload");restored_payload.layers=*owner->floating_selection()->layers;expected_payload.layers=*payload;
    check(retas::modal_detail::data_same(restored_payload,expected_payload)&&owner->floating_selection()->delta==std::array<int,2>{2,1}
        &&owner->data.layers.size()==1,"export settlement remains independently undoable and restores the pending high-depth payload");
}
void explicit_wide_output_from_32(const QTemporaryDir& temp){
    const auto path=temp.filePath("source32.cel"),output=temp.filePath("explicit-wide-from32.png");
    auto data=retas::make_document(8,8,32);const auto sample=retas::Pixel::rgba8(18,86,154,222);
    data.active_plane()->raster->set_pixel(1,1,sample);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"explicit wide-output fixture opens32-bit source");
    const auto owner=canvas->document;const auto original=retas::encode_cel(owner->data);const auto generation=owner->state_generation();
    // Modern explicit output-depth choice: the host requests a 64-bit
    // compositor. This does not assert original PaintMan's host depth choice.
    dialogs(window,"FILE_EXPORT_RASTER",output,Outcome::Accept,true);exact_png(output,1,1,{0x1212,0x5656,0x9a9a,0xde00});
    check(owner->data.active_plane()->raster->depth==32&&retas::encode_cel(owner->data)==original
        &&owner->state_generation()==generation&&!owner->modified()&&!owner->can_undo(),
        "explicit PNG16 output expands eight-bit channels by257 while preserving the32-bit source document");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("PngExportUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    QSettings{}.setValue("Data/AppColor/UseAlpha",1);
    try{export_save_and_cancel(temp);modal_source_mutation(temp);floating_export(temp);explicit_wide_output_from_32(temp);std::cout<<checks<<" PNG export UI checks passed\n";return 0;}
    catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
