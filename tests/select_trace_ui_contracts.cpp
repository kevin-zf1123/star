#include "main_window.hpp"
#include "options/select_trace_options.hpp"
#include "platform_paths.hpp"
#include "dialogs/filter_dialog.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QTimer>
#include <exception>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T>T* control(QObject& owner,const char* name){auto* value=owner.findChild<T*>(name);check(value,name);return value;}
void tool(paintman::MainWindow& window,const char* tag){for(auto* action:window.findChildren<QAction*>())if(action->data().toString()==tag){check(action->isEnabled(),"Trace tool action enabled");action->trigger();return;}throw std::runtime_error(std::string("Missing tool: ")+tag);}
void command(paintman::MainWindow& window,std::uint32_t id){for(auto* action:window.findChildren<QAction*>())if(retas::command_id(action->objectName().toStdString())==id){check(action->isEnabled(),"Trace public option enabled");action->trigger();return;}throw std::runtime_error("Missing Trace option");}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point,Qt::KeyboardModifiers mods=Qt::NoModifier){const auto p=canvas.document_to_viewport().map(point);QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&canvas,&event);}
void click(paintman::Canvas& canvas,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(canvas,QEvent::MouseButtonPress,p,mods);mouse(canvas,QEvent::MouseButtonRelease,p,mods);}
void arrow(paintman::Canvas& canvas,QEvent::Type type){QKeyEvent event(type,Qt::Key_Right,Qt::NoModifier);QApplication::sendEvent(&canvas,&event);}
int bits(const retas::RegionSelection& selection){int count=0;for(int y=0;y<24;++y)for(int x=0;x<32;++x)count+=selection.contains_document(x,y);return count;}
void run(const QTemporaryDir& temp,int depth){
    QSettings settings;settings.clear();settings.setValue("PrefInfo/UseMmForTool",0);settings.sync();
    auto data=retas::make_document(32,24,depth);const auto color=depth==64?retas::Pixel{0x1234,0x5678,0x9abc,65535}:retas::Pixel::rgba8(18,86,154);
    retas::fill_rectangle(*data.active_plane()->raster,{0,0,32,24},color);
    const auto path=temp.filePath(QString("trace-%1.cel").arg(depth));retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"Trace fixture opens");canvas->set_view_transform(1,{});
    int errors{};canvas->error=[&](QString){++errors;};const auto doc=canvas->document;const auto bytes=retas::encode_cel(doc->data);
    tool(window,"SLTR");auto* provider=dynamic_cast<paintman::SelectTraceOptions*>(control<QWidget>(window,"select-trace-options"));
    check(provider&&canvas->tool=="SLTR"&&control<QTabWidget>(window,"tool-options-tabs")->currentWidget()==provider,"SLTR action opens its real provider");
    check(!control<QWidget>(window,"legacy-drawing-options")->isEnabled(),"Trace disables unrelated legacy drawing controls");
    canvas->setFocus();drain();QKeyEvent cycle_object(QEvent::KeyPress,Qt::Key_Y,Qt::NoModifier,"y");QApplication::sendEvent(canvas,&cycle_object);
    check(canvas->tool=="SLOB","Y cycles Trace to object selection");check(control<QWidget>(window,"legacy-drawing-options")->isEnabled(),"legacy controls recover outside typed stroke providers");QKeyEvent cycle_trace(QEvent::KeyPress,Qt::Key_Y,Qt::NoModifier,"y");QApplication::sendEvent(canvas,&cycle_trace);
    check(canvas->tool=="SLTR","Y cycles object selection back to Trace");
    auto* width=control<QSpinBox>(*provider,"select-trace-width-px");width->setValue(3);
    auto* pattern=control<QComboBox>(*provider,"select-trace-pattern");pattern->setCurrentIndex(pattern->findData(1));
    auto* combine=control<QComboBox>(*provider,"select-trace-combine");combine->setCurrentIndex(0);
    control<QCheckBox>(*provider,"select-trace-pressure")->setChecked(false);control<QCheckBox>(*provider,"select-trace-sync-view-scale")->setChecked(false);
    command(window,2509);check(canvas->select_trace_settings.pressure_on,"public pressure reaches Trace settings");command(window,2509);
    command(window,2513);check(canvas->select_trace_settings.sync_view_scale,"public sync reaches Trace settings");command(window,2513);
    command(window,2517);check(canvas->select_trace_settings.move_image,"public MoveImage reaches Trace settings");command(window,2517);
    // Trace override sub_569C60 handles 17402 itself (inc; cmp 3; jle),
    // rather than delegating to the shared selection base's three-state cycle.
    for(int expected:{1,2,3,0}){command(window,2503);check(canvas->select_trace_settings.create_type==expected
        &&provider->settings().create_type==expected&&combine->currentIndex()==expected,
        "Trace public action cycles all four modes including intersection3 in provider and Canvas");}
    check(!doc->can_undo()&&!doc->modified(),"Trace parameter changes create no history or dirty state");
    mouse(*canvas,QEvent::MouseButtonPress,{10.9,10.9});mouse(*canvas,QEvent::MouseMove,{12.9,10.9});
    check(!canvas->document_handoff_ready()&&!doc->region_selection.active()&&!doc->can_undo()&&retas::encode_cel(doc->data)==bytes,"Trace scratch preview leaves selection and artwork unpublished");
    canvas->cancel_gesture();check(canvas->document_handoff_ready()&&!doc->can_undo()&&!doc->modified(),"Trace cancel discards private stroke");
    click(*canvas,{10.9,10.9});const auto circle=doc->region_selection;
    check(errors==0&&bits(circle)==5&&circle.bounds==retas::Rect{9,9,4,4}&&circle.contains_document(10,9)&&!circle.contains_document(9,9),"diameter3 circle has five bits and max-plus-one release bounds");
    check(doc->can_undo()&&!doc->modified()&&retas::encode_cel(doc->data)==bytes,"Trace commits selection history without changing CEL pixels");
    doc->undo();canvas->refresh();check(!doc->region_selection.active()&&!doc->can_undo()&&doc->can_redo(),"Trace single Undo restores empty selection");doc->redo();canvas->refresh();check(doc->region_selection==circle,"Trace Redo restores exact mask and bounds");doc->undo();canvas->refresh();
    command(window,2502);click(*canvas,{10.9,10.9});check(bits(doc->region_selection)==9&&doc->region_selection.contains_document(9,9),"public pattern produces actual nine-bit square");doc->undo();canvas->refresh();
    // Center lies outside the old selection, avoiding shared state-4 movement.
    for(int mode=0;mode<4;++mode){doc->set_region_selection(retas::rectangle_selection({8,9,2,3},{},{32,24}));combine->setCurrentIndex(mode);click(*canvas,{10,10});
        const auto& selected=doc->region_selection;check(selected.contains_document(8,10)==(mode==1||mode==2)&&selected.contains_document(9,10)==(mode!=2)&&selected.contains_document(11,10)==(mode==0||mode==1),"four Trace combine choices act on real mask bits");doc->undo();canvas->refresh();}
    combine->setCurrentIndex(0);
    for(auto mods:{Qt::KeyboardModifiers(Qt::ShiftModifier),Qt::KeyboardModifiers(Qt::AltModifier),Qt::KeyboardModifiers(Qt::ShiftModifier|Qt::AltModifier)}){
        doc->set_region_selection(retas::rectangle_selection({8,9,2,3},{},{32,24}));click(*canvas,{10,10},mods);const bool sub=mods==Qt::AltModifier,inter=mods==(Qt::ShiftModifier|Qt::AltModifier);
        check(doc->region_selection.contains_document(8,10)==!inter&&doc->region_selection.contains_document(9,10)==!sub&&doc->region_selection.contains_document(11,10)==(!sub&&!inter),"Shift and Alt select add subtract and intersection");doc->undo();canvas->refresh();}
    doc->set_region_selection(retas::cleared_selection({7,-3},{40,28}));pattern->setCurrentIndex(pattern->findData(1));click(*canvas,{10,10});
    check(doc->region_selection.origin==std::array<int,2>{7,-3}&&doc->region_selection.bounds==retas::Rect{2,12,4,4}&&bits(doc->region_selection)==5,"Trace subtracts nonzero selection origin once");
    tool(window,"BKT ");canvas->options.color=retas::Pixel::rgba8(0,0,255);canvas->fill_settings.active_bucket().include.mode=retas::IncludeFillMode::None;click(*canvas,{10,10});
    check(doc->data.active_plane()->raster->pixel(10,10)==canvas->options.color&&doc->data.active_plane()->raster->pixel(10,9)==canvas->options.color&&doc->data.active_plane()->raster->pixel(9,9)==color,"actual bucket fills Trace mask cross and retains bbox corner");
    doc->undo();canvas->refresh();check(retas::encode_cel(doc->data)==bytes,"Undo fill restores exact32/64 source bytes");
    const auto saved=temp.filePath(QString("trace-saved-%1.cel").arg(depth));doc->save(paintman::native_path(saved));check(retas::decode_cel(retas::read_file(paintman::native_path(saved))).active_plane()->raster->same_pixels(*data.active_plane()->raster),"selection-only CEL save reopens unchanged32/64 pixels");
    tool(window,"SLTR");doc->set_region_selection(retas::rectangle_selection({9,9,3,3},{},{32,24}));
    auto before_move=doc->region_selection;before_move.carrier_dpi=doc->data.base.dpi;doc->set_region_selection(before_move);mouse(*canvas,QEvent::MouseButtonPress,{10,10});mouse(*canvas,QEvent::MouseButtonRelease,{14,10});
    check(!doc->has_floating_selection()&&doc->region_selection.document_bounds()==retas::Rect{13,9,3,3}&&retas::encode_cel(doc->data)==bytes,"MoveImage0 drag moves only selection carrier");
    doc->undo();canvas->refresh();check(doc->region_selection==before_move,"selection drag Undo restores carrier origin and bounds");
    arrow(*canvas,QEvent::KeyPress);arrow(*canvas,QEvent::KeyPress);arrow(*canvas,QEvent::KeyRelease);
    check(doc->region_selection.document_bounds()==retas::Rect{11,9,3,3}&&!doc->has_floating_selection(),"Trace arrow repeats group a two-pixel selection move");doc->undo();canvas->refresh();check(doc->region_selection==before_move,"one Undo reverses the whole Trace arrow group");
    command(window,2517);mouse(*canvas,QEvent::MouseButtonPress,{10,10});mouse(*canvas,QEvent::MouseButtonRelease,{14,10});
    check(doc->has_floating_selection()&&doc->floating_selection()->delta==std::array<int,2>{4,0}&&!doc->data.active_plane()->raster->pixel(10,10).a,"MoveImage1 routes Trace hit-drag to real capture and floating delta");
    doc->undo();canvas->refresh();check(!doc->has_floating_selection()&&retas::encode_cel(doc->data)==bytes,"image drag Undo restores exact source and removes holder");command(window,2517);
    command(window,2517);arrow(*canvas,QEvent::KeyPress);arrow(*canvas,QEvent::KeyPress);arrow(*canvas,QEvent::KeyRelease);
    check(doc->has_floating_selection()&&doc->floating_selection()->delta==std::array<int,2>{2,0},"Trace MoveImage arrows capture and move one shared floating holder");doc->undo();canvas->refresh();check(!doc->has_floating_selection()&&retas::encode_cel(doc->data)==bytes,"one Undo reverses image-arrow group and restores pixels");command(window,2517);
    // An enclosed color island distinguishes source-aware ShrinkType from an
    // unfiltered geometric mask. This fixture is fully materialized, so the
    // validator never relies on unresolved missing-tile sampling behavior.
    doc->set_region_selection(retas::cleared_selection());
    doc->transact("validator source island",[](auto& changed){retas::fill_rectangle(*changed.active_plane()->raster,{0,0,32,24},retas::Pixel{});changed.active_plane()->raster->set_pixel(10,10,retas::Pixel::rgba8(200,30,60));});canvas->refresh();
    auto* validation=control<QComboBox>(*provider,"select-trace-validation");
    validation->setCurrentIndex(0);click(*canvas,{10,10});check(bits(doc->region_selection)==5,"normal Trace retains geometric cross around source island");doc->undo();canvas->refresh();
    validation->setCurrentIndex(1);click(*canvas,{10,10});check(bits(doc->region_selection)==1&&doc->region_selection.contains_document(10,10),"ShrinkType removes boundary-connected transparent color and retains enclosed source island");doc->undo();canvas->refresh();validation->setCurrentIndex(0);doc->undo();canvas->refresh();
    tool(window,"LCOL");control<QComboBox>(window,"line-color-units")->setCurrentIndex(1);tool(window,"SLTR");auto* mm=control<QDoubleSpinBox>(*provider,"select-trace-width-mm");mm->setValue(.2);const auto px=canvas->select_trace_settings.width_px;command(window,2521);
    check(provider->use_mm()&&canvas->fill_settings.use_mm_for_tools&&std::abs(canvas->select_trace_settings.width_mm-.3)<1e-9&&canvas->select_trace_settings.width_px==px,"legacy unit editor routes Trace public width to mm bank");
    command(window,2522);doc->set_region_selection(retas::cleared_selection());click(*canvas,{10,10});
    check(bits(doc->region_selection)>0&&bits(doc->region_selection)<=4,"actual Trace consumes0.2mm instead of retained diameter3 pixels");doc->undo();canvas->refresh();
    control<QComboBox>(*provider,"select-trace-units")->setCurrentIndex(0);tool(window,"PNCL");
    std::exception_ptr modal_failure;bool entered=false;
    QTimer::singleShot(0,&window,[&]{auto* dialog=dynamic_cast<paintman::FilterDialog*>(QApplication::activeModalWidget());try{check(dialog,"real Gaussian unit dialog opens");entered=true;control<QComboBox>(*dialog,"filter-gaussian-unit")->setCurrentIndex(0);control<QDoubleSpinBox>(*dialog,"filter-gaussian-mm")->setValue(0);auto* buttons=dialog->findChild<QDialogButtonBox*>();check(buttons,"Gaussian buttons exist");buttons->button(QDialogButtonBox::Ok)->click();}catch(...){modal_failure=std::current_exception();if(dialog)dialog->reject();}});
    auto* gaussian=control<QAction>(window,"FILTER_BLUR_GAUSS");check(gaussian->isEnabled(),"Gaussian accepts Trace fixture");gaussian->trigger();if(modal_failure)std::rethrow_exception(modal_failure);check(entered,"Gaussian unit dialog accepted");drain();tool(window,"SLTR");mm->setValue(.2);command(window,2521);
    check(provider->use_mm()&&canvas->fill_settings.use_mm_for_tools&&std::abs(canvas->select_trace_settings.width_mm-.3)<1e-9&&canvas->select_trace_settings.width_px==px,"accepted Filter units synchronize Trace public mm width and preserve pixel bank");
    control<QComboBox>(*provider,"select-trace-units")->setCurrentIndex(0);doc->set_region_selection(retas::cleared_selection());
    mouse(*canvas,QEvent::MouseButtonPress,{20,15});mouse(*canvas,QEvent::MouseMove,{22,15});
    paintman::Canvas peer(doc);peer.resize(240,240);peer.tool="SLTR";peer.set_view_transform(1,{});
    peer.cancel_gesture();check(!canvas->document_handoff_ready(),"idle peer cancellation cannot discard another view's private Trace stroke");
    doc->transact("newer artwork",[](auto& changed){changed.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(1,2,3));});const auto generation=doc->state_generation();const auto old_errors=errors;
    mouse(*canvas,QEvent::MouseButtonRelease,{23,15});check(errors>old_errors&&canvas->document_handoff_ready()&&doc->state_generation()==generation&&!doc->region_selection.active()&&doc->data.active_plane()->raster->pixel(0,0)==retas::Pixel::rgba8(1,2,3),"stale Trace release preserves newer artwork and does not publish mask");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("SelectTraceUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());try{for(int depth:{32,64})run(temp,depth);std::cout<<checks<<" Trace UI checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
