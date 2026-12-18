#include "main_window.hpp"
#include "dialogs/filter_dialog.hpp"
#include "options/filter_tool_options.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include "retas/fill.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QImage>
#include <QPixmap>
#include <QColor>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QPointer>
#include <QMouseEvent>
#include <QMdiSubWindow>
#include <QProgressDialog>
#include <functional>
#include <utility>
#include <exception>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
template<class T> T* find(QObject& owner,const char* name){auto* found=owner.findChild<T*>(name);check(found,"Gaussian required UI object exists");return found;}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
QAction* command(paintman::MainWindow& window,const char* name){return find<QAction>(window,name);}
void configure(paintman::FilterDialog& dialog,retas::GaussianBlurSettings settings){
    find<QComboBox>(dialog,"filter-gaussian-unit")->setCurrentIndex(settings.use_millimeters?0:1);
    find<QDoubleSpinBox>(dialog,"filter-gaussian-mm")->setValue(settings.size_mm);
    find<QSpinBox>(dialog,"filter-gaussian-px")->setValue(settings.size_px);
}
void accept(paintman::FilterDialog& dialog){auto* box=dialog.findChild<QDialogButtonBox*>();check(box,"Gaussian dialog buttons exist");box->button(QDialogButtonBox::Ok)->click();}
void modal(paintman::MainWindow& window,const std::function<void(paintman::FilterDialog&)>& run){
    std::exception_ptr failure;bool entered{};
    QTimer::singleShot(0,&window,[&]{auto* dialog=dynamic_cast<paintman::FilterDialog*>(QApplication::activeModalWidget());try{check(dialog,"Gaussian action opens actual FilterDialog");entered=true;run(*dialog);}catch(...){failure=std::current_exception();if(dialog)dialog->reject();}});
    command(window,"FILTER_BLUR_GAUSS")->trigger();if(failure)std::rethrow_exception(failure);check(entered,"Gaussian modal callback ran");drain();
}
QImage preview_image(const retas::Raster& raster){
    QImage image(raster.width,raster.height,QImage::Format_RGB32);
    for(int y=0;y<raster.height;++y)for(int x=0;x<raster.width;++x){const auto p=raster.pixel(x,y);const int background=((x/8+y/8)&1)?224:255;
        const auto composite=[&](std::uint16_t channel){return int((std::uint64_t(channel)*p.a/65535+std::uint64_t(background)*257*(65535-p.a)/65535)/257);};
        image.setPixelColor(x,y,QColor(composite(p.r),composite(p.g),composite(p.b)));
    }return image;
}
void gaussian_dialog_preview_contracts(){
    for(int depth:{32,64}){
        auto source=retas::make_document(24,20,depth);auto& raster=*source.active_plane()->raster;
        raster.set_pixel(10,10,retas::Pixel::rgba8(254,127,30,254));raster.set_pixel(11,10,retas::Pixel::rgba8(0,0,0,0));raster.set_pixel(8,8,retas::Pixel::rgba8(255,255,255));
        paintman::FilterDialog dialog(source,retas::FilterKind::GaussianBlur,retas::GaussianBlurSettings{});
        for(auto settings:{retas::GaussianBlurSettings{0.5,4,false},retas::GaussianBlurSettings{0.5,4,true},retas::GaussianBlurSettings{0,0,false}}){
            configure(dialog,settings);auto expected=raster;const auto result=retas::apply_filter(expected,retas::FilterKind::GaussianBlur,settings);check(!result.rejected(),"Gaussian preview reference admits selected settings");
            const auto actual=find<QLabel>(dialog,"filter-preview")->pixmap().toImage();check(actual==preview_image(expected),"small Gaussian preview matches host backend for pixel, metric and zero radius settings");
            check(!dialog.accepted_output()&&raster.pixel(10,10)==retas::Pixel::rgba8(254,127,30,254),"Gaussian preview leaves source and accepted output untouched");
        }
        dialog.reject();check(!dialog.accepted_output(),"rejecting standalone Gaussian preview has no accepted output");
    }
}
void gaussian_menu_history_and_repeat_contracts(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"Gaussian fixture opens");auto owner=canvas->document;const auto original=owner->data;
    auto* repeat=command(window,"FILTER_REEXECUTE");check(!repeat->isEnabled(),"Gaussian fixture begins without repeat slot");
    const retas::GaussianBlurSettings accepted{0.5,4,false};
    modal(window,[&](auto& dialog){configure(dialog,{1.25,9,true});dialog.reject();});
    check(!owner->modified()&&!owner->can_undo()&&!repeat->isEnabled()&&owner->data.composite().same_pixels(original.composite()),"cancelled Gaussian dialog preserves pixels, history and empty repeat slot");
    auto expected=original;check(retas::apply_filter(expected,retas::FilterKind::GaussianBlur,accepted).modified(),"Gaussian accepted reference changes fixture");
    const auto generation=owner->state_generation();modal(window,[&](auto& dialog){configure(dialog,accepted);accept(dialog);});
    check(owner->state_generation()==generation+1&&owner->modified()&&owner->data.composite().same_pixels(expected.composite())&&repeat->isEnabled(),"accepted Gaussian publishes one backend-equivalent transaction and repeat slot");
    command(window,"EDIT_UNDO")->trigger();check(!owner->can_undo()&&owner->modified()&&owner->data.composite().same_pixels(original.composite()),"one undo restores Gaussian source and retains native dirty state");
    command(window,"EDIT_REDO")->trigger();check(owner->data.composite().same_pixels(expected.composite()),"Gaussian redo restores exact accepted output");command(window,"EDIT_UNDO")->trigger();
    const auto before_cancel=owner->state_generation();modal(window,[&](auto& dialog){configure(dialog,{1.5,11,true});dialog.reject();});
    check(owner->state_generation()==before_cancel&&owner->modified()&&owner->can_redo()&&repeat->isEnabled(),"Gaussian cancel preserves existing redo and repeat");
    repeat->trigger();check(owner->data.composite().same_pixels(expected.composite()),"repeat after cancellation uses previously accepted menu settings");command(window,"EDIT_UNDO")->trigger();
    auto* blur=dynamic_cast<paintman::FilterToolOptions*>(find<QWidget>(window,"blur-tool-options"));check(blur,"active BLUR provider exists");
    auto tool_settings=blur->settings();tool_settings.size_px=17;tool_settings.size_mm=2;blur->set_settings(tool_settings);blur->changed();
    repeat->trigger();check(owner->data.composite().same_pixels(expected.composite()),"active BLUR size changes do not replace menu Gaussian repeat settings");command(window,"EDIT_UNDO")->trigger();
    modal(window,[&](auto& dialog){const auto value=std::get<retas::GaussianBlurSettings>(dialog.settings());check(value.size_px==4&&value.size_mm==0.5&&!value.use_millimeters,"Gaussian dialog reopens with accepted menu channels independently of BLUR");dialog.reject();});
    const retas::GaussianBlurSettings metric{0.5,4,true};auto metric_expected=original;check(retas::apply_filter(metric_expected,retas::FilterKind::GaussianBlur,metric).modified(),"Gaussian metric reference changes fixture");
    modal(window,[&](auto& dialog){configure(dialog,metric);accept(dialog);});check(owner->data.composite().same_pixels(metric_expected.composite())&&canvas->fill_settings.use_mm_for_tools==1,"accepted Gaussian millimeters reach backend and global units");
    command(window,"EDIT_UNDO")->trigger();repeat->trigger();check(owner->data.composite().same_pixels(metric_expected.composite()),"Gaussian repeat retains accepted metric settings");command(window,"EDIT_UNDO")->trigger();
}
void gaussian_selection_and_current_plane_contracts(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"Gaussian selection fixture opens");auto owner=canvas->document;
    auto source=owner->data;auto& layer=source.layers[0];layer.common.x=3;layer.common.y=2;layer.planes[0].common.x=2;layer.planes[0].common.y=1;
    layer.planes[0].raster->set_pixel(17,10,retas::Pixel::rgba8(210,30,90));
    auto sibling=layer.planes[0];sibling.common.x=0;sibling.common.y=0;sibling.common.flags[1]=1;layer.planes.push_back(sibling);
    auto hidden=sibling;hidden.common.flags[1]=0;layer.planes.push_back(hidden);layer.current_plane=0;
    owner->data=source;canvas->refresh();drain();
    const retas::GaussianBlurSettings settings{0.5,4,false};const retas::Rect first{14,12,3,3},second{21,12,3,3};
    const auto only_selected_changed=[&](const retas::DocumentData& result,retas::Rect rectangle){
        const auto& before=*source.active_plane()->raster;const auto& after=*result.active_plane()->raster;bool preserved=true;
        for(int y=0;y<before.height;++y)for(int x=0;x<before.width;++x)if(x+3<rectangle.x||x+3>=rectangle.x+rectangle.width||y+2<rectangle.y||y+2>=rectangle.y+rectangle.height)preserved&=before.pixel(x,y)==after.pixel(x,y);
        return preserved;
    };
    auto expected=source;check(retas::apply_gaussian_filter(expected,settings,first).modified(),"offset selection reference changes active target");
    expected.layers[0].current_plane=1;check(retas::apply_gaussian_filter(expected,settings,first).modified(),"first selection also changes marked visible sibling");expected.layers[0].current_plane=0;
    paintman::FilterDialog preview(source,retas::FilterKind::GaussianBlur,settings,nullptr,first);
    check(find<QLabel>(preview,"filter-preview")->pixmap().toImage()==preview_image(*expected.active_plane()->raster),"small Gaussian preview respects document-space selection and target origin");preview.reject();
    canvas->set_selection(first);modal(window,[&](auto& dialog){configure(dialog,settings);accept(dialog);});
    check(owner->data.active_plane()->raster->same_pixels(*expected.active_plane()->raster)&&only_selected_changed(owner->data,first),"Gaussian menu applies only the selected destination rectangle in owner-local coordinates");
    check(owner->data.layers[0].planes[1].raster->same_pixels(*expected.layers[0].planes[1].raster)&&owner->data.layers[0].planes[2].raster->same_pixels(*source.layers[0].planes[2].raster),"Gaussian menu processes marked visible sibling and preserves hidden sibling");
    command(window,"EDIT_UNDO")->trigger();check(!owner->can_undo()&&owner->modified(),"selected Gaussian has one typed undo item and retains native dirty state");
    expected=source;check(retas::apply_gaussian_filter(expected,settings,second).modified(),"second selection reference changes other destination pixels");
    expected.layers[0].current_plane=1;check(retas::apply_gaussian_filter(expected,settings,second).modified(),"second selection also changes marked visible sibling");expected.layers[0].current_plane=0;canvas->set_selection(second);command(window,"FILTER_REEXECUTE")->trigger();
    check(owner->data.active_plane()->raster->same_pixels(*expected.active_plane()->raster)&&only_selected_changed(owner->data,second),"Gaussian repeat reads current selection instead of previous dialog rectangle");
    check(owner->data.layers[0].planes[1].raster->same_pixels(*expected.layers[0].planes[1].raster)&&owner->data.layers[0].planes[2].raster->same_pixels(*source.layers[0].planes[2].raster),"selected Gaussian repeat processes marked sibling and preserves hidden target");command(window,"EDIT_UNDO")->trigger();
    canvas->set_selection(first);const auto generation=owner->state_generation();modal(window,[&](auto& dialog){configure(dialog,settings);canvas->set_selection(second);accept(dialog);});
    check(owner->state_generation()==generation&&!owner->can_undo()&&owner->modified()&&owner->data.active_plane()->raster->same_pixels(*source.active_plane()->raster),"selection drift while Gaussian dialog is open rejects stale output without history");
    canvas->set_selection(first);const auto plane_generation=owner->state_generation();
    modal(window,[&](auto& dialog){configure(dialog,settings);owner->data.layers[0].current_plane=1;accept(dialog);});
    check(owner->state_generation()==plane_generation&&!owner->can_undo()&&owner->modified()&&owner->data.layers[0].current_plane==1,"current plane drift without generation change rejects stale Gaussian output and preserves new selection");
    bool planes_unchanged=true;for(std::size_t i=0;i<source.layers[0].planes.size();++i)planes_unchanged&=owner->data.layers[0].planes[i].raster->same_pixels(*source.layers[0].planes[i].raster);
    check(planes_unchanged,"stale Gaussian acceptance neither writes previous target nor overwrites new target");
}
void gaussian_mask_menu_contracts(const QString& path){
    for(int depth:{32,64}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"Gaussian mask fixture opens");const auto owner=canvas->document;
        owner->data=retas::make_document(32,24,depth);auto& layer=owner->data.layers[0];layer.common.flags[2]=1;layer.planes[0].common.flags[2]=1;layer.common.x=3;layer.common.y=2;
        layer.planes[0].common.x=80;layer.planes[0].common.y=-90;const auto red=retas::Pixel::rgba8(220,30,60);
        layer.planes[0].raster->set_pixel(10,8,red);const auto source=owner->data;
        const auto selection=[](int doc_x){auto bits=std::make_shared<retas::BinaryMask>(32,24);bits->set(doc_x-7,13);
            return retas::RegionSelection{retas::SelectionLayerState::Mask,{0,0,32,24},{7,-3},std::move(bits)};};
        const auto first=selection(12),second=selection(14);owner->set_region_selection(first);canvas->refresh();
        const retas::GaussianBlurSettings settings{0.5,2,false};auto expected=source;
        const auto coverage=retas::project_selection(first,{3,2},32,24);
        check(retas::apply_gaussian_filter(expected,settings,retas::Rect{7,0,25,21},{},coverage).modified(),"masked Gaussian reference changes selected output using unselected input");
        modal(window,[&](auto& dialog){configure(dialog,settings);
            check(find<QLabel>(dialog,"filter-preview")->pixmap().toImage()==preview_image(*expected.active_plane()->raster),"Gaussian menu preview consumes the translated immutable mask");accept(dialog);});
        const auto& output=*owner->data.active_plane()->raster;
        check(owner->can_undo()&&output.same_pixels(*expected.active_plane()->raster)&&output.pixel(9,8).a&&output.pixel(10,8)==red&&!output.pixel(11,8).a,
            "Gaussian menu masks final output, reads unselected halo and ignores child metadata origin");
        command(window,"EDIT_UNDO")->trigger();owner->set_region_selection(second);canvas->refresh();expected=source;
        check(retas::apply_gaussian_filter(expected,settings,retas::Rect{7,0,25,21},{},retas::project_selection(second,{3,2},32,24)).modified(),"second same-bounds Gaussian mask exposes different destination");
        command(window,"FILTER_REEXECUTE")->trigger();check(owner->data.active_plane()->raster->same_pixels(*expected.active_plane()->raster),"Gaussian repeat captures current mask rather than the accepted dialog mask");command(window,"EDIT_UNDO")->trigger();
        for(bool different:{false,true}){
            owner->set_region_selection(first);canvas->refresh();const auto generation=owner->state_generation();
            modal(window,[&](auto& dialog){configure(dialog,settings);owner->set_region_selection(different?second:first);accept(dialog);});
            check(owner->state_generation()==generation&&!owner->can_undo()&&owner->can_redo()&&owner->data.active_plane()->raster->same_pixels(*source.active_plane()->raster)
                &&owner->region_selection==(different?second:first),"same-bounds mask or generation drift rejects obsolete Gaussian acceptance without consuming redo");
        }
    }
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    owner->data=retas::make_document(10,10);auto& layer=owner->data.layers[0];layer.common.flags[2]=1;layer.planes[0].common.flags[2]=1;layer.planes[0].common.width=20;layer.planes[0].raster=retas::Raster(20,10,32,144);
    const auto near_white=retas::Pixel::rgba8(254,254,254);for(int x=0;x<20;++x)layer.planes[0].raster->set_pixel(x,5,near_white);
    const auto source=owner->data;
    for(bool cleared:{false,true}){
        owner->set_region_selection(cleared?retas::cleared_selection({5,0}):retas::rectangle_selection({0,0,10,10},{5,0}));canvas->refresh();
        modal(window,[&](auto& dialog){configure(dialog,{0,0,false});accept(dialog);});
        const auto& image=*owner->data.active_plane()->raster;
        check(owner->can_undo()&&image.pixel(7,5)!=near_white&&image.pixel(12,5)==near_white&&(cleared?image.pixel(2,5)!=near_white:image.pixel(2,5)==near_white),
            "Gaussian separately clips to document page, and cleared state ignores a retained selection origin");
        command(window,"EDIT_UNDO")->trigger();check(owner->data.active_plane()->raster->same_pixels(*source.active_plane()->raster),"page-clipped Gaussian undo restores oversized target");
    }
}
void gaussian_downsampled_mask_contracts(){
    auto source=retas::make_document(401,17);const auto near_white=retas::Pixel::rgba8(254,254,254);
    for(int y=0;y<17;++y)for(int x=0;x<401;++x)source.active_plane()->raster->set_pixel(x,y,near_white);
    auto bits=std::make_shared<retas::BinaryMask>(401,17);for(int y=0;y<17;++y)for(int x:{0,2,8})bits->set(x,y);
    const retas::RegionSelection selection{retas::SelectionLayerState::Mask,{0,0,401,17},{1,0},std::move(bits)};
    const auto coverage=retas::project_selection(selection,{},401,17);const double scale=300.0/401.0;
    retas::Raster expected(300,13);int selected{};
    for(int y=0;y<13;++y)for(int x=0;x<300;++x){const int sx=int(x/scale),sy=int(y/scale);const bool admitted=selection.contains_document(sx,sy);selected+=admitted;
        expected.set_pixel(x,y,admitted?retas::Pixel::rgba8(255,255,255):near_white);}
    check(selected>0&&selected<300*13,"downsampled asymmetric mask has both selected and unselected samples");
    paintman::FilterDialog dialog(source,retas::FilterKind::GaussianBlur,retas::GaussianBlurSettings{0,0,false},nullptr,retas::Rect{0,0,401,17},coverage);
    check(find<QLabel>(dialog,"filter-preview")->pixmap().toImage()==preview_image(expected),"fractional Gaussian preview resampling preserves mask holes using actual source sample membership");dialog.reject();
}
void gaussian_downsampled_selection_contracts(){
    auto source=retas::make_document(401,17,32);const auto near_white=retas::Pixel::rgba8(254,254,254);
    for(int y=0;y<17;++y)for(int x=0;x<401;++x)source.active_plane()->raster->set_pixel(x,y,near_white);
    const double factor=300.0/401.0;const int height=13;const retas::Rect selection{1,0,3,17};const retas::GaussianBlurSettings zero{0,0,false};
    // Derive membership from the actual nearest source sample, independently
    // of the dialog's interval rounding implementation.
    auto sampled=retas::make_document(300,height,32,144*factor);int first=-1,end=-1;
    for(int y=0;y<height;++y)for(int x=0;x<300;++x){const int sx=int(x/factor),sy=int(y/factor);sampled.active_plane()->raster->set_pixel(x,y,source.active_plane()->raster->pixel(sx,sy));if(y==0&&selection.contains(sx,sy)){if(first<0)first=x;end=x+1;}}
    check(first==1&&end==3,"nonintegral preview sampling selects columns one and two only");const auto original_preview=preview_image(*sampled.active_plane()->raster);
    check(retas::apply_gaussian_filter(sampled,zero,retas::Rect{first,0,end-first,height}).modified(),"zero-radius near-white reference exposes destination clipping");
    paintman::FilterDialog dialog(source,retas::FilterKind::GaussianBlur,zero,nullptr,selection);const auto actual=find<QLabel>(dialog,"filter-preview")->pixmap().toImage();
    check(actual==preview_image(*sampled.active_plane()->raster),"downsampled Gaussian preview selection follows source sample membership at fractional boundaries");
    bool outside_preserved=true,inside_changed=false;for(int y=0;y<height;++y)for(int x=0;x<300;++x){if(!selection.contains(int(x/factor),int(y/factor)))outside_preserved&=actual.pixel(x,y)==original_preview.pixel(x,y);else inside_changed|=actual.pixel(x,y)!=original_preview.pixel(x,y);}
    check(outside_preserved&&inside_changed,"Gaussian preview changes selected columns without bleeding into outside column zero");dialog.reject();
}
class RejectUnexpectedGaussian final : public QObject {
public:
    int shown{};
    bool eventFilter(QObject* object,QEvent* event) override {
        if(event->type()==QEvent::Show)if(auto* dialog=dynamic_cast<paintman::FilterDialog*>(object)){
            ++shown;const QPointer<paintman::FilterDialog> guarded(dialog);QTimer::singleShot(0,dialog,[guarded]{if(guarded)guarded->reject();});
        }
        return false;
    }
};
void gaussian_cancel_destruction_contracts(const QString& path){
    for(bool reexecute:{false,true})for(bool destroy_window:{false,true}){
        auto* window=new paintman::MainWindow;QPointer<paintman::MainWindow> alive_window(window);window->show();window->open_file(path);drain();
        auto* canvas=window->active_canvas();check(canvas,"cancellation destruction fixture opens");QPointer<paintman::Canvas> alive_canvas(canvas);auto owner=canvas->document;
        if(reexecute){modal(*window,[&](auto& dialog){configure(dialog,{0.5,4,false});accept(dialog);});command(*window,"EDIT_UNDO")->trigger();check(command(*window,"FILTER_REEXECUTE")->isEnabled(),"destruction fixture establishes remembered Gaussian");}
        else{owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(10,20,30));});owner->undo();canvas->refresh();}
        for(auto p:{QPoint(2,4),QPoint(6,3),QPoint(6,5)})owner->data.active_plane()->raster->set_pixel(p.x(),p.y(),retas::Pixel::rgba8(0,180,0));canvas->refresh();
        const auto before=owner->data;const auto generation=owner->state_generation();check(owner->can_redo()&&!owner->can_undo(),"destruction fixture has pending redo before live gesture");
        QAction* brush{};for(auto* action:window->findChildren<QAction*>())if(action->data().toString()=="BRSH")brush=action;check(brush,"production brush action exists");brush->trigger();
        canvas->set_view_transform(1,{});canvas->options.color=retas::Pixel::rgba8(220,40,20);canvas->options.radius=3;
        const auto empty_preview=canvas->display_cache().copy();
        const auto point=canvas->document_to_viewport().map(QPointF(6,6));QMouseEvent down(QEvent::MouseButtonPress,point,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(canvas,&down);
        const auto next=canvas->document_to_viewport().map(QPointF(8,6));QMouseEvent move(QEvent::MouseMove,next,next,next,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(canvas,&move);
        check(!canvas->document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster)&&canvas->display_cache()!=empty_preview&&owner->state_generation()==generation,"live brush press changes only view-local scratch pixels without committed history");
        canvas->cancel_gesture();check(owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster)&&owner->state_generation()==generation&&owner->can_redo(),"private Brush cancellation preserves content and prior redo");
        canvas->tool="SPFL";canvas->fill_settings.use_mm_for_tools=0;canvas->fill_settings.spread_fill.pen_width_px=1;canvas->fill_settings.spread_fill.effect_choice=2;canvas->fill_settings.undo_time_seconds=60;
        const auto press=canvas->document_to_viewport().map(QPointF(2,4)),drag=canvas->document_to_viewport().map(QPointF(10,4));QMouseEvent begin(QEvent::MouseButtonPress,press,press,press,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(canvas,&begin);QMouseEvent advance(QEvent::MouseMove,drag,drag,drag,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(canvas,&advance);
        check(!canvas->document_handoff_ready()&&!owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster),"Gaussian cancellation fixture has real live Spread Fill pixels");
        QMdiSubWindow* host{};for(auto* parent=canvas->parentWidget();parent;parent=parent->parentWidget())if(auto* candidate=dynamic_cast<QMdiSubWindow*>(parent)){host=candidate;break;}check(host,"canvas has deletable production view host");
        bool restored_callback{};canvas->pixels_changed=[&](QRect){restored_callback=true;if(destroy_window)delete window;else delete host;};
        RejectUnexpectedGaussian observer;qApp->installEventFilter(&observer);auto* action=command(*window,reexecute?"FILTER_REEXECUTE":"FILTER_BLUR_GAUSS");action->trigger();qApp->removeEventFilter(&observer);
        check(restored_callback&&!alive_canvas&&(destroy_window?!alive_window:bool(alive_window)),"Gaussian entry cancellation safely permits synchronous host or MainWindow deletion");
        check(observer.shown==0&&owner->state_generation()==generation&&owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster),"destroyed Gaussian target opens no modal and publishes no filter output after restoration");
        check(owner->modified()==reexecute&&!owner->can_undo()&&owner->can_redo(),"destruction during gesture cancellation preserves prior native dirty state and pending redo");
        if(alive_window)delete alive_window.data();
    }
}
class OnGaussianProgress final : public QObject {
public:
    std::function<void()> once;
    bool eventFilter(QObject* object,QEvent* event) override {
        if(event->type()==QEvent::Show&&dynamic_cast<QProgressDialog*>(object)&&once){auto callback=std::move(once);once={};callback();}
        return false;
    }
};
void gaussian_worker_lifetime_contracts(){
    auto source=retas::make_document(128,128,32);source.active_plane()->raster->set_pixel(64,64,retas::Pixel::rgba8(240,30,90));const auto original=source;
    const retas::GaussianBlurSettings accepted{0.5,4,false};auto expected=source;check(retas::apply_gaussian_filter(expected,accepted).modified(),"worker snapshot reference modifies fixture");
    {
        paintman::FilterDialog dialog(source,retas::FilterKind::GaussianBlur,accepted);OnGaussianProgress observer;bool mutated{};
        observer.once=[&]{find<QSpinBox>(dialog,"filter-gaussian-px")->setValue(13);mutated=std::get<retas::GaussianBlurSettings>(dialog.settings()).size_px==13;};
        qApp->installEventFilter(&observer);accept(dialog);qApp->removeEventFilter(&observer);
        check(mutated,"worker regression mutates dialog settings synchronously when progress is shown");
        const auto retained=std::get<retas::GaussianBlurSettings>(dialog.settings());
        check(dialog.accepted_output()&&dialog.accepted_output()->active_plane()->raster->same_pixels(*expected.active_plane()->raster)&&retained.size_px==accepted.size_px&&retained.size_mm==accepted.size_mm&&retained.use_millimeters==accepted.use_millimeters,"Gaussian worker output and retained repeat settings use the same OK-time snapshot");
    }
    {
        auto* dialog=new paintman::FilterDialog(source,retas::FilterKind::GaussianBlur,accepted);QPointer<paintman::FilterDialog> alive(dialog);OnGaussianProgress observer;bool deleted{};
        observer.once=[&]{QTimer::singleShot(0,qApp,[&]{deleted=true;if(alive)delete alive.data();});};qApp->installEventFilter(&observer);accept(*dialog);qApp->removeEventFilter(&observer);
        check(deleted&&!alive,"heap Gaussian dialog may be deleted in the progress event loop and acceptance returns");
        check(source.active_plane()->raster->same_pixels(*original.active_plane()->raster),"deleted Gaussian dialog leaves held source unchanged after worker joins");
    }
}
void gaussian_zero_noop_contracts(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"ordinary midtone zero-radius fixture opens");auto owner=canvas->document;const auto source=*owner->data.active_plane()->raster;const auto generation=owner->state_generation();
    for(int i=0;i<2;++i)modal(window,[&](auto& dialog){configure(dialog,{0,0,false});accept(dialog);});
    check(owner->state_generation()==generation+2&&owner->can_undo()&&owner->modified()&&owner->data.active_plane()->raster->same_pixels(source),"each cached zero-radius Gaussian records native history without pixel changes");
    check(command(window,"FILTER_REEXECUTE")->isEnabled(),"cached zero-radius Gaussian establishes repeat from native1219");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("GaussianUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        gaussian_worker_lifetime_contracts();gaussian_dialog_preview_contracts();gaussian_downsampled_selection_contracts();gaussian_downsampled_mask_contracts();
        retas::Raster source(24,20,32,144);source.set_pixel(10,10,retas::Pixel::rgba8(254,127,30,254));source.set_pixel(11,10,retas::Pixel::rgba8(80,140,210,120));
        const auto path=temp.path()+"/gaussian.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(source,{false,32}));gaussian_menu_history_and_repeat_contracts(path);gaussian_selection_and_current_plane_contracts(path);gaussian_mask_menu_contracts(path);gaussian_cancel_destruction_contracts(path);
        retas::Raster ordinary(8,8,32,144);for(int y=0;y<8;++y)for(int x=0;x<8;++x)ordinary.set_pixel(x,y,retas::Pixel::rgba8(127,127,127));
        const auto ordinary_path=temp.path()+"/ordinary.tga";retas::write_file_atomic(paintman::native_path(ordinary_path),retas::encode_tga(ordinary,{false,32}));gaussian_zero_noop_contracts(ordinary_path);
        std::cout<<checks<<" Gaussian production UI checks passed\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
