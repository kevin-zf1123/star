#include "main_window.hpp"
#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include "retas/numeric.hpp"
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <iostream>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
bool near(double a,double b){return std::abs(a-b)<1e-8;}
void drain(){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();}
QString save(const QString& directory,const char* name,int w,int h,double dpi){
    auto data=retas::make_document(w,h,32,dpi);
    const auto path=directory+"/"+name;
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));return path;
}
QAction* action(paintman::MainWindow& window,const char* name){auto* result=window.findChild<QAction*>(name);check(result,"action exists");return result;}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("Swap");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        using namespace paintman;
        const auto a=save(temp.path(),"a.cel",100,80,100);
        const auto b=save(temp.path(),"b.cel",120,100,200);
        const auto c=save(temp.path(),"c.cel",80,60,100);
        LightTableModel model;check(model.load_paths({b,c}).loaded==2,"model sources load");
        const auto first=model.current_set()->entries[0]->id,second=model.current_set()->entries[1]->id;
        model.select_only(first);model.set_entry_transform(first,{{100,200},200,90,true,false});
        model.set_entry_transform(second,{{300,400},50,120,false,true});model.set_entry_visible(second,false);
        model.set_center({7,9});
        auto old=retas::make_document(100,80,32,100);
        {
            LightTableModel anchor_model;anchor_model.load_paths({b});
            const auto id=anchor_model.selected_entries().front()->id;
            anchor_model.set_entry_transform(id,{{10,20},200,90,false,false});
            auto anchor=anchor_model.prepare_swap(id,a,LightTableGeometry::from_document(old,true),200,{100,80});
            check(anchor.viewport_center()==QPointF(80,10),"SWAP viewport uses pre-load RT centers and final truncation");
        }
        auto plan=model.prepare_swap(first,a,LightTableGeometry::from_document(old,true),200,{100,80});
        check(model.entry(first)->path==b&&model.entry(second)->transform.offset==QPointF(300,400),"preparation leaves all rows untouched");
        check(model.can_commit(plan),"fresh plan can commit");
        LightTableModel other_model;
        while(other_model.revision()<model.revision()){auto policy=other_model.policy();policy.see_through=!policy.see_through;other_model.set_policy(policy);}
        check(other_model.revision()==model.revision()&&other_model.current_set_index()==model.current_set_index(),"cross-model fixture has equal revision and set");
        check(!other_model.can_commit(plan),"prepared plan cannot commit into another model");
        int notified{};model.changed=[&]{++notified;};model.commit_swap(std::move(plan));
        check(notified==0,"model commit has no callback");
        check(near(model.entry(first)->transform.offset.x(),-200)&&near(model.entry(first)->transform.offset.y(),100),"selected physical offset compensation");
        check(near(model.entry(second)->transform.offset.x(),200)&&near(model.entry(second)->transform.offset.y(),-200),"hidden row mixed DPI compensation");
        check(model.entry(first)->transform.scale_percent==50&&model.entry(second)->transform.scale_percent==25&&model.entry(second)->transform.angle_degrees==30,"whole table scale and angle");
        check(model.entry(first)->transform.mirror_horizontal&&model.entry(second)->transform.mirror_vertical&&!model.entry(second)->visible&&model.current_set()->center==QPointF(7,9),"swap preserves mirrors visibility and table center");
        auto stale=model.prepare_swap(first,b,LightTableGeometry::from_document(old,true),100,{50,40});
        model.set_entry_opacity(second,31);check(!model.can_commit(stale),"row mutation invalidates plan");
        bool failed=false;try{model.prepare_swap(first,temp.path()+"/missing.cel",LightTableGeometry::from_document(old,true),100,{});}catch(const std::exception&){failed=true;}
        check(failed&&model.entry(first)->path==a,"decode failure preserves rows");
        {
            alignas(LightTableModel) std::byte storage[sizeof(LightTableModel)];
            auto* creator=std::construct_at(reinterpret_cast<LightTableModel*>(storage));
            creator->load_paths({b});
            auto stale_owner=creator->prepare_swap(creator->selected_entries().front()->id,a,LightTableGeometry::from_document(old,true),200,{});
            std::destroy_at(creator);creator=std::construct_at(reinterpret_cast<LightTableModel*>(storage));creator->load_paths({b});
            check(!creator->can_commit(stale_owner),"model address reuse cannot admit former creator plan");std::destroy_at(creator);
        }
        LightTableGeometry bitmap{{5,7},100,{}};check(bitmap.center_at(100)==QPointF(2,3),"bitmap source uses integer half center");
        old.base.lengths[2]={0.762,1,100};old.base.lengths[3]={0.635,1,100};
        const auto explicit_geometry=LightTableGeometry::from_document(old,true);
        check(explicit_geometry.center_at(100)==QPointF(30,25),"native physical center converts at target DPI");
        {
            auto source=retas::make_document(25,15,32,200);
            source.base.lengths[2]={12.5,0,200};source.base.lengths[3]={7.5,0,200};
            source.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(120,40,80));
            const auto centered=temp.path()+"/centered.dga";retas::write_file_atomic(native_path(centered),retas::encode_cel(source));
            LightTableModel geometry_model;check(geometry_model.load_paths({centered}).loaded==1,"DGA center fixture loads");
            const auto id=geometry_model.current_set()->entries.front()->id;
            auto destination=retas::make_document(80,60,32,100);destination.base.lengths[2]={30.5,0,100};destination.base.lengths[3]={20.5,0,100};
            const auto geometry=LightTableGeometry::from_document(destination,true);
            const auto item=geometry_model.render_items(geometry).front();
            check(item.reference_to_document.map(QPointF{12.5,7.5})==QPointF(30.5,20.5),"forward native centers remain continuous instead of RT half rounding");
            check(item.reference_to_document.map(QPointF{13.5,7.5})==QPointF(31.5,20.5),"native geometry does not multiply source DPI ratio");
            const auto fill=geometry_model.fill_references({},geometry);
            check(fill.light_color.has_value(),"fill receives same geometry reference");
            const auto& matrix=fill.light_color->target_to_reference;
            check(near(matrix[0]*30.5+matrix[1]*20.5+matrix[2],12.5)&&near(matrix[3]*30.5+matrix[4]*20.5+matrix[5],7.5),
                  "fill inverse uses continuous metadata centers from display geometry");
            const auto picked=geometry_model.color_at(item.reference_to_document.map(QPointF{0.25,0.25}),geometry);
            check(picked&&picked->r==120*257,"pick projects native metadata center consistently");
            geometry_model.set_entry_transform(id,{{},100,90,true,false});
            const auto mirrored=geometry_model.render_items(geometry).front().reference_to_document.map(QPointF{12.5,8.5});
            check(near(mirrored.x(),31.5)&&near(mirrored.y(),20.5),"mirror acts in destination axes after rotation");
            QImage bitmap_image(5,7,QImage::Format_ARGB32);bitmap_image.fill(Qt::red);
            const auto bitmap_path=temp.path()+"/odd.png";check(bitmap_image.save(bitmap_path),"odd bitmap fixture saves");
            LightTableModel bitmap_model;bitmap_model.load_paths({bitmap_path});
            const auto bitmap_transform=bitmap_model.render_items(geometry).front().reference_to_document;
            check(bitmap_transform.map(QPointF{2,3})==QPointF(30.5,20.5)&&bitmap_transform.map(QPointF{3,3})==QPointF(31.5,20.5),
                  "generic identity cache is 1:1 with integer-half source center despite DPI difference");
        }
        {
            MainWindow window;window.show();drain();window.open_file(b);auto* target=window.active_canvas();const auto target_owner=target->document;
            target->set_grid_visible(true);retas::move_grid(target_owner->grid,7,9);
            target_owner->guide.records={{{23,0,144},1,7},{{11,2,72},0,-3}};retas::move_guide(target_owner->guide,5,8);
            auto target_guide=target_owner->guide;target_guide.enabled=false;
            target_owner->transact("unsaved",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(230,10,20));});target->refresh();
            window.open_file(a);auto* original=window.active_canvas();const auto old_owner=original->document;
            action(window,"WINDOW_NEWCELWINDOW")->trigger();auto* swapped=window.active_canvas();check(swapped!=original&&swapped->document==old_owner,"duplicate old view fixture");
            old_owner->guide.records={{{91,0,144},1,0}};swapped->set_guide_visible(false);
            auto* panel=dynamic_cast<LightTablePanel*>(window.findChild<QWidget*>("light-table-panel"));check(panel,"light table panel exists");const auto live_model=panel->model();
            live_model->remove_all();check(live_model->load_paths({b}).loaded==1,"UI reference loads");live_model->select_only(live_model->current_set()->entries.front()->id);
            swapped->set_color_check(true);
            swapped->set_measure_visible(true);
            swapped->set_view_transform(1.5,{11,13});swapped->set_selection(retas::Rect{0,0,2,2});original->set_selection(retas::Rect{1,1,2,2});
            const auto measured_center=swapped->map_to_document(swapped->drawable_center());
            const auto count=window.findChildren<QMdiSubWindow*>().size();
            const auto notify=live_model->changed;bool coherent_callback=false;
            live_model->changed=[&]{coherent_callback=swapped->document==target_owner&&live_model->selected_entries().front()->path==a;if(notify)notify();};
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            live_model->changed=notify;
            check(coherent_callback&&swapped->view_cache().size()==QSize(120,100),"publication sees coherent document model and prepared color-check cache");
            check(window.active_canvas()==swapped&&panel->model()==live_model&&near(swapped->zoom(),1.5),"SWAP retains active Canvas model and zoom");
            const auto rebound_center=swapped->map_to_document(swapped->drawable_center());
            const QPointF expected_center(2*(*retas::legacy_rt_double_to_int(measured_center.x()))-40,2*(*retas::legacy_rt_double_to_int(measured_center.y()))-30);
            check(swapped->measure_visible()&&near(rebound_center.x(),expected_center.x())&&near(rebound_center.y(),expected_center.y()),"SWAP maps the drawable center through the reference's native center and DPI conversion");
            check(swapped->document==target_owner&&target->document==target_owner&&target_owner->modified(),"already-open dirty target is reused");
            check(!swapped->grid_visible&&target->grid_visible&&!target_owner->grid.enabled
                  &&target_owner->grid.origin==std::array<int,2>{7,9}&&!action(window,"VIEW_GRID")->isChecked(),
                  "hidden rebound view disables the reused document's shared Grid support while retaining target geometry and sibling view flag");
            check(!swapped->guide_visible&&target->guide_visible&&target_owner->guide==target_guide&&!action(window,"VIEW_GUIDE")->isChecked()
                &&old_owner->guide.records[0].position.value==91,"rebound Guide visibility projects the shared gate while preserving each document's own records and cached origin");
            check(original->document==old_owner&&original->selection().has_value()&&!swapped->selection(),"old duplicate selection and owner survive");
            check(window.findChildren<QMdiSubWindow*>().size()==count,"SWAP does not allocate another view");
            check(target_owner->data.active_plane()->raster->pixel(0,0).r==230*257,"live target edits survive handoff");
            check(target_owner->can_undo(),"live target undo history survives");target_owner->undo();swapped->refresh();
            // Cancel happens before publication, including reentrant model change.
            target_owner->transact("again",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(1,2,3));});swapped->refresh();
            const auto before_model=live_model->revision();
            QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* message=qobject_cast<QMessageBox*>(widget))message->done(QMessageBox::Cancel);});
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            check(swapped->document==target_owner&&live_model->revision()==before_model,"modal cancel preserves model and owner");
            bool discarded_after_measure_change=false;const auto pan_before_measure=swapped->pan();
            QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* message=qobject_cast<QMessageBox*>(widget)){
                if(auto* discard=message->button(QMessageBox::Discard)){swapped->set_measure_visible(false);discarded_after_measure_change=true;discard->click();}
            }});
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            check(discarded_after_measure_change&&swapped->pan()==pan_before_measure&&swapped->document==target_owner&&live_model->revision()==before_model&&!swapped->measure_visible(),"changing ruler geometry during modal SWAP invalidates the frozen view even when zoom/pan/size are unchanged");
            QTimer::singleShot(0,[&]{
                target_owner->transact("modal edit",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(4,5,6));});
                for(auto* widget:QApplication::topLevelWidgets())if(auto* message=qobject_cast<QMessageBox*>(widget))message->done(QMessageBox::Discard);
            });
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            check(swapped->document==target_owner&&live_model->revision()==before_model,"modal document mutation invalidates prepared handoff");
            target_owner->undo();
            QTimer::singleShot(0,[&]{
                old_owner->transact("target modal edit",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(7,8,9));});
                for(auto* widget:QApplication::topLevelWidgets())if(auto* message=qobject_cast<QMessageBox*>(widget))message->done(QMessageBox::Discard);
            });
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            check(swapped->document==target_owner&&live_model->revision()==before_model,"modal mutation of existing target invalidates handoff");
            old_owner->undo();
            // Missing path must fail even when that target has an open live owner.
            target_owner->undo();swapped->refresh();check(QFile::remove(a),"remove target backing file");
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");check(swapped->document==target_owner,"missing backing file refuses live reuse");
            const auto hosts=window.findChildren<QMdiSubWindow*>();for(auto* host:hosts)if(host->widget()==swapped){host->close();break;}drain();
            check(original->document==old_owner&&target->document==target_owner,"closing swapped view keeps both surviving owners valid");
            while(target_owner->modified()&&target_owner->can_undo())target_owner->undo();
        }
        {
            MainWindow window;window.open_file(b);auto* canvas=window.active_canvas();const auto old_owner=canvas->document;
            old_owner->set_history_limit(1);canvas->set_grid_visible(true);retas::move_grid(old_owner->grid,11,13);
            old_owner->guide.records={{{43,0,144},1,0}};retas::move_guide(old_owner->guide,3,7);
            auto* panel=dynamic_cast<LightTablePanel*>(window.findChild<QWidget*>("light-table-panel"));
            panel->model()->remove_all();check(panel->model()->load_paths({c}).loaded==1,"fresh Grid SWAP target reference loads");
            panel->execute_command("LIGHTTABLEPALETTE_SWAPIMAGE");
            check(canvas->document->history_limit()==1,"fresh SWAP retains configured undo depth");
            check(canvas->document!=old_owner&&canvas->grid_visible&&canvas->document->grid.enabled
                  &&canvas->document->grid.origin==std::array<int,2>{}&&action(window,"VIEW_GRID")->isChecked(),
                  "visible rebound view enables fresh target Grid without copying old document origin");
            check(canvas->guide_visible&&canvas->document->guide.enabled&&canvas->document->guide.records.empty()
                &&canvas->document->guide.origin==std::array<int,2>{}&&!old_owner->guide.records.empty(),"fresh SWAP target bootstraps Guide geometry rather than migrating the old document's session records");
        }
        std::cout<<checks<<" swap contracts passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"contract "<<checks<<": "<<error.what()<<'\n';return 1;}
}
