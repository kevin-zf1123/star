#include "main_window.hpp"
#include "dialogs/filter_dialog.hpp"
#include "platform_paths.hpp"
#include "retas/fill.hpp"
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <exception>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
QAction* action(paintman::MainWindow& window,const char* name){auto* result=window.findChild<QAction*>(name);check(result,"public filter action exists");return result;}
void run(paintman::MainWindow& window,const char* name){auto* result=action(window,name);check(result->isEnabled(),"public filter action is enabled");result->trigger();}
void accept(paintman::FilterDialog& dialog){auto* buttons=dialog.findChild<QDialogButtonBox*>();check(buttons,"filter dialog has accept button");buttons->button(QDialogButtonBox::Ok)->click();}
retas::RegionSelection selection(bool masked){
    auto bits=std::make_shared<retas::BinaryMask>(20,20);bits->set(5,3);bits->set(6,4);
    return {masked?retas::SelectionLayerState::Mask:retas::SelectionLayerState::Rectangle,{5,3,2,2},{2,1},bits};
}
retas::DocumentData fixture(int depth){
    auto source=retas::make_document(20,20,depth,100);auto& layer=source.layers[0];layer.common.flags[2]=1;layer.planes[0].common.flags[2]=1;layer.common.x=3;layer.common.y=2;
    auto& raster=*layer.planes[0].raster;for(int y=0;y<20;++y)for(int x=0;x<20;++x)raster.set_pixel(x,y,retas::Pixel::rgba8(40+x*3,50+y*3,60));
    return source;
}
void direct(const QString& path,int depth,bool masked){
    const auto source=fixture(depth);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(source));
    paintman::MainWindow window;window.open_file(path);auto* canvas=window.active_canvas();check(canvas,"selected filter CEL opens");
    const auto owner=canvas->document;owner->data=source;const auto captured=selection(masked);owner->set_region_selection(captured);canvas->refresh();
    const auto before=*owner->data.active_plane()->raster;retas::Document reference(source);check(reference.apply_contrast_filter({24,12}).applied(),"native Contrast reference succeeds");const auto full=*reference.data.active_plane()->raster;
    const auto generation=owner->state_generation();run(window,"FILTER_CONTRAST_APPLY");
    const auto after=*owner->data.active_plane()->raster;std::size_t changed{};
    for(int y=0;y<20;++y)for(int x=0;x<20;++x){const bool hit=captured.contains_document(x+3,y+2);const auto expected=hit?full.pixel(x,y):before.pixel(x,y);
        check(after.pixel(x,y)==expected,"production direct filter respects translated rectangle or physical mask");changed+=after.pixel(x,y)!=before.pixel(x,y);}
    check(changed&&owner->modified()&&owner->state_generation()==generation+1&&owner->region_selection==captured,"selected direct command publishes one transaction and retains selection");
    run(window,"EDIT_UNDO");check(owner->modified()&&!owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(before),"one Undo restores source and retains native dirty state");
    owner->set_region_selection(retas::rectangle_selection({11,9,1,1}));canvas->refresh();run(window,"FILTER_REEXECUTE");
    for(int y=0;y<20;++y)for(int x=0;x<20;++x)check(owner->data.active_plane()->raster->pixel(x,y)==(x==8&&y==7?full.pixel(x,y):before.pixel(x,y)),"repeat uses current selection rather than stored selection");
    run(window,"EDIT_UNDO");auto empty=selection(true);empty.mask=std::make_shared<retas::BinaryMask>(20,20);owner->set_region_selection(empty);canvas->refresh();const auto no_op=owner->state_generation();
    run(window,"FILTER_CONTRAST_APPLY");check(owner->state_generation()==no_op+1&&owner->can_undo()&&!owner->can_redo()&&owner->data.active_plane()->raster->same_pixels(before),"normal empty-mask success records native history and replaces Redo without pixel changes");
}
void modal(const QString& path){
    const auto source=fixture(64);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(source));
    paintman::MainWindow window;window.open_file(path);auto* canvas=window.active_canvas();const auto owner=canvas->document;owner->data=source;
    const auto captured=selection(true);owner->set_region_selection(captured);canvas->refresh();const auto generation=owner->state_generation();
    bool entered{};std::exception_ptr failure;
    QTimer::singleShot(0,&window,[&]{auto* dialog=dynamic_cast<paintman::FilterDialog*>(QApplication::activeModalWidget());try{
        check(dialog,"setup opens the production filter dialog");entered=true;
        auto* preview=dialog->findChild<QLabel*>("filter-preview");check(preview&&!preview->pixmap().isNull(),"selected filter preview is materialized");
        auto full=*source.active_plane()->raster;retas::apply_filter(full,retas::FilterKind::Contrast,retas::ContrastSettings{24,12});const auto image=preview->pixmap().toImage();
        for(int y=0;y<20;++y)for(int x=0;x<20;++x){const auto pixel=(captured.contains_document(x+3,y+2)?full:*source.active_plane()->raster).pixel(x,y);
            check(image.pixelColor(x,y)==QColor(pixel.r/257,pixel.g/257,pixel.b/257),"sampled preview uses the Raster adapter with the captured selection");}
        owner->set_region_selection(retas::rectangle_selection({11,9,1,1}));accept(*dialog);
    }catch(...){failure=std::current_exception();if(dialog)dialog->reject();}});
    run(window,"FILTER_CONTRAST_SETUP");if(failure)std::rethrow_exception(failure);
    check(entered&&owner->state_generation()==generation&&!owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(*source.active_plane()->raster),"selection changed during modal acceptance prevents obsolete worker publication");
    paintman::FilterDialog dialog(source,retas::FilterKind::Contrast,retas::ContrastSettings{24,12},nullptr,captured.document_bounds(),retas::project_selection(captured,{3,2},20,20));
    accept(dialog);check(dialog.result().modified()&&dialog.accepted_output(),"standalone accepted worker uses selection-aware core");
    for(int y=0;y<20;++y)for(int x=0;x<20;++x)if(!captured.contains_document(x+3,y+2))
        check(dialog.accepted_output()->active_plane()->raster->pixel(x,y)==source.active_plane()->raster->pixel(x,y),"accepted dialog leaves unselected pixels unchanged");
}
void secondary_dust_preview(){
    for(int depth:{32,64}){
        auto source=retas::make_document(9,9,depth,100);source.layers[0].family=0x10000400;
        source.active_plane()->common.opacity_mode=4;source.active_plane()->raster->set_pixel(4,4,retas::Pixel::rgba8(100,120,140));
        retas::DustSettings settings;settings.use_millimeters=false;settings.size_px=1;
        paintman::FilterDialog dialog(source,retas::FilterKind::Dust,settings,nullptr,retas::Rect{1,1,7,7});
        auto* preview=dialog.findChild<QLabel*>("filter-preview");
        check(preview&&!preview->pixmap().isNull(),"selected secondary mode4 Dust preview preserves the admitted target context");
        accept(dialog);check(!dialog.result().rejected()&&dialog.accepted_output(),"secondary mode4 Dust acceptance agrees with preview admission");
    }
}
void dust_carrier_scope(const QString& path){
    for(bool full:{false,true}){
        auto source=retas::make_document(20,20,32,100);source.layers[0].common.flags[2]=1;source.active_plane()->common.flags[2]=1;source.layers[0].common.x=5;
        auto& raster=*source.active_plane()->raster;const auto ink=retas::Pixel::rgba8(100,120,140);
        raster.set_pixel(8,8,ink);raster.set_pixel(17,10,ink);
        retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(source));
        paintman::MainWindow window;window.open_file(path);auto* canvas=window.active_canvas();const auto owner=canvas->document;owner->data=source;
        owner->set_region_selection(full?retas::full_selection(20,20):retas::cleared_selection({5,0},{12,12}));canvas->refresh();
        bool entered{};QTimer::singleShot(0,&window,[&]{if(auto* dialog=dynamic_cast<paintman::FilterDialog*>(QApplication::activeModalWidget())){entered=true;accept(*dialog);}});
        run(window,"FILTER_DUST");check(entered,"Dust production dialog is accepted without pointer events");
        check(owner->can_undo()&&!owner->data.active_plane()->raster->pixel(8,8).a&&owner->data.active_plane()->raster->pixel(17,10)==ink,
            "Dust full and cleared states retain their carrier work rectangle and owner-origin mapping");
        run(window,"EDIT_UNDO");check(owner->data.active_plane()->raster->same_pixels(raster),"Dust carrier-scoped menu Undo restores all pixels");
    }
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("FilterSelectionUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temporary;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temporary.path());
    QSettings().setValue("Filter/Contrast/Contrast",24);QSettings().setValue("Filter/Contrast/Brightness",12);
    QSettings().setValue("Filter/Dust/DustSizePx",1);QSettings().setValue("Filter/Dust/DustType",0);QSettings().setValue("PrefInfo/UseMmForTool",false);
    try{check(temporary.isValid(),"temporary test directory exists");for(int depth:{32,64})for(bool masked:{false,true})direct(temporary.filePath(QString("selected-%1-%2.cel").arg(depth).arg(masked)),depth,masked);
        modal(temporary.filePath("modal.cel"));secondary_dust_preview();dust_carrier_scope(temporary.filePath("dust.cel"));std::cout<<checks<<" filter selection command checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
