#include "main_window.hpp"
#include "dialogs/color_replace_dialog.hpp"
#include "platform_paths.hpp"
#include "panels/sequence_panel.hpp"
#include "dialogs/plane_split_dialog.hpp"
#include <QDir>
#include <QLabel>
#include <QAction>
#include <QApplication>
#include <QProgressDialog>
#include <QPointer>
#include <QMdiSubWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QMouseEvent>
#include <QKeyEvent>
#include <iostream>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void begin_guide(paintman::Canvas* canvas){
    canvas->tool="LYMV";canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});canvas->set_guide_visible(true);canvas->set_view_transform(1,{});
    const auto start=canvas->document_to_viewport().map(QPointF(10,10));
    for(const auto type:{QEvent::MouseButtonPress,QEvent::MouseMove}){
        const auto point=type==QEvent::MouseMove?start+QPointF(3,5):start;
        QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(canvas,&event);
    }
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("ColorReplace");
    QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    QSettings settings;settings.beginGroup("ColorReplace");settings.setValue("ListSize",1);
    settings.setValue("ColorLayoutVersion",2);
    settings.setValue("ColorSrc-0",qulonglong(0xffff00000000ffffull));
    settings.setValue("ColorDst-0",qulonglong(0xffffffff00000000ull));settings.setValue("Done-0",1);settings.endGroup();settings.sync();
    using namespace retas;using namespace paintman;
    try{
        settings.beginGroup("ColorReplace");
        settings.setValue("ColorSrc-1",qulonglong(0x807f34cd12abff00ull));settings.setValue("ListSize",2);settings.endGroup();settings.sync();
        {
            ColorReplaceDialog precision;
            check(precision.rules()[1].source==Pixel{0xff00,0x12ab,0x34cd,0x807f},"settings preserve all four 16-bit channels");
            auto* table=precision.findChild<QTableWidget*>("color-replace-rules");
            check(table->item(1,1)->text().startsWith("#FF1234"),"rule label uses the same high-byte conversion as matching");
            int captures=0;precision.current_color=[&]{++captures;return Pixel{0xff00,0x12ab,0x34cd,0x807f};};
            table->cellClicked(1,1);
            check(captures==1,"source cell click captures the current color through the real callback");
            check(precision.rules()[1].source==Pixel{0xff00,0x12ab,0x34cd,0x807f},"capturing the same current color preserves literal rule precision");
        }
        {
            ColorReplaceDialog reloaded;
            check(reloaded.rules()[1].source==Pixel{0xff00,0x12ab,0x34cd,0x807f},"settings destructor/reconstruction preserves low bytes and alpha");
        }
        MainWindow window;window.show();app.processEvents();
        auto* source_command=window.findChild<QAction*>("FILE_COLORFIX_CEL_TO_COLORREPLACE");
        check(source_command&&source_command->isEnabled(),"two-Cel source command is enabled without an active document");
        source_command->trigger();auto* source_dialog=window.findChild<QDialog*>("color-replace-source-dialog");
        check(source_dialog,"two-Cel source command opens its dedicated generator");source_dialog->hide();
        auto* command=window.findChild<QAction*>("BATCH_REPLACE_COLORS");check(command&&command->isEnabled(),"batch palette command is enabled without a document");
        command->trigger();auto* dialog=dynamic_cast<ColorReplaceDialog*>(window.findChild<QDialog*>("color-replace-dialog"));
        check(dialog&&dialog->rules().size()==7,"batch command creates settings window with padded persistent rows");
        command->trigger();check(window.findChildren<QDialog*>("color-replace-dialog").size()==1,"batch command reuses settings window");
        auto* current=dialog->findChild<QPushButton*>("replace-current");check(current,"current-document execution button");
        auto data=make_document(32,32);data.active_plane()->raster->set_pixel(4,4,Pixel::rgba8(255,0,0));
        const auto path=temp.path()+"/颜色测试.cel";write_file_atomic(native_path(path),encode_cel(data));window.open_file(path);
        auto* canvas=window.active_canvas();check(canvas&&!canvas->document->modified(),"open does not dirty document");
        command->trigger();check(!canvas->document->modified(),"showing replacement settings does not mutate pixels/history");
        current->click();check(canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(0,0,255),"UI applies replacement to active document");
        check(canvas->document->can_undo()&&canvas->document->modified(),"UI commits replacement history");
        window.findChild<QAction*>("EDIT_UNDO")->trigger();
        check(!canvas->document->modified()&&canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(255,0,0),"UI undo restores pixels and saved state");
        QTimer::singleShot(0,[&]{auto* progress=dialog->findChild<QProgressDialog*>();if(progress){progress->cancel();progress->reject();}});
        current->click();check(!canvas->document->modified()&&canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(255,0,0),"cancelled UI application discards worker snapshots");
        check(canvas->document->can_redo(),"cancel preserves pre-existing redo history");
        QTimer::singleShot(0,[&]{canvas->document->transact("queued edit",[](DocumentData& d){d.active_plane()->raster->set_pixel(5,5,Pixel::rgba8(0,255,0));});});
        current->click();
        check(canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(255,0,0)&&
              canvas->document->data.active_plane()->raster->pixel(5,5)==Pixel::rgba8(0,255,0),"queued edit invalidates replacement snapshot and retains new pixels");
        canvas->document->undo();check(!canvas->document->modified(),"queued edit history survives rejected replacement");
        bool guide_started=false;
        QTimer::singleShot(0,[&]{begin_guide(canvas);guide_started=!canvas->document_handoff_ready();});current->click();
        check(guide_started&&!canvas->document_handoff_ready()&&!canvas->document->modified()
            &&canvas->document->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0),"a Guide gesture started inside batch progress prevents publication of the stale worker snapshot");
        canvas->cancel_gesture();
        begin_guide(canvas);canvas->pixels_changed=[&](QRect){canvas->pixels_changed={};canvas->document->transact("settlement callback",[](auto& d){d.active_plane()->raster->set_pixel(6,6,Pixel::rgba8(0,255,0));});};
        current->click();
        check(canvas->document->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0)&&canvas->document->data.composite_pixel(6,6)==Pixel::rgba8(0,255,0)
            &&canvas->document->guide.origin==std::array<int,2>{},"a new content commit from Guide rollback aborts the outer replacement instead of becoming its baseline");
        canvas->document->undo();
        auto second=temp.path()+"/第二张.cel";write_file_atomic(native_path(second),encode_cel(data));window.open_file(second);
        auto* second_canvas=window.active_canvas();dialog->findChild<QPushButton*>("replace-all-open")->click();
        check(second_canvas->document->modified()&&canvas->document->modified(),"all-open action commits each document");
        check(second_canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(0,0,255),"all-open action replaces second document");
        canvas->document->undo();second_canvas->document->undo();
        QPointer<Canvas> closed=second_canvas;
        auto* sub=window.findChild<QMdiArea*>()->activeSubWindow();QTimer::singleShot(0,[sub]{sub->close();});
        dialog->findChild<QPushButton*>("replace-all-open")->click();
        check(!closed,"target is destroyed during the nested progress event loop");
        check(!canvas->document->modified()&&canvas->document->data.active_plane()->raster->pixel(4,4)==Pixel::rgba8(255,0,0),"closed target cancels the entire all-open commit");
        const auto folder=temp.path()+"/sequence";QDir().mkpath(folder);
        const auto frame1=folder+"/frame1.cel",frame2=folder+"/frame2.cel";
        write_file_atomic(native_path(frame1),encode_cel(data));write_file_atomic(native_path(frame2),Bytes{0,1,2});
        SequencePanel* sequence=nullptr;for(auto* w:window.findChildren<QWidget*>())if(auto* panel=dynamic_cast<SequencePanel*>(w))sequence=panel;
        check(sequence,"sequence panel is available for batch execution");sequence->open_directory(folder);sequence->go_to(0);
        auto frame_document=window.active_canvas()->document;
        // Initial progress setup can dispatch events before entry settlement.
        // Observe the processing status before injecting the new gesture.
        bool sequence_guide_started=false;QTimer processing;processing.setInterval(0);
        QObject::connect(&processing,&QTimer::timeout,[&]{
            auto* progress=window.findChild<QProgressDialog*>("sequence-progress");
            if(!progress||!progress->labelText().endsWith("正在处理…"))return;
            processing.stop();progress->activateWindow();QApplication::processEvents();
            if(auto* cancel=progress->findChild<QPushButton*>())cancel->setFocus();
            auto* target=window.active_canvas();target->tool="LYMV";target->set_layer_move_settings({LayerMoveTarget::Guide});
            target->set_guide_visible(true);QKeyEvent nudge(QEvent::KeyPress,Qt::Key_Right,Qt::NoModifier);QApplication::sendEvent(target,&nudge);
            sequence_guide_started=!target->document_handoff_ready();
        });processing.start();dialog->apply_sequence();processing.stop();
        check(sequence_guide_started&&!frame_document->modified()&&frame_document->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0)
            &&load_document_file(frame1).data.composite_pixel(4,4)==Pixel::rgba8(255,0,0),"sequence preparation refuses a Guide preview started during the worker wait before writing the frame");
        window.active_canvas()->cancel_gesture();
        QTimer::singleShot(0,[&]{if(auto* progress=window.findChild<QProgressDialog*>("sequence-progress"))progress->cancel();});
        dialog->apply_sequence();
        check(!frame_document->modified()&&load_document_file(frame1).data.composite_pixel(4,4)==Pixel::rgba8(255,0,0),"sequence cancellation during preparation leaves current frame and disk unchanged");
        dialog->apply_sequence();
        check(!frame_document->modified()&&frame_document->data.composite_pixel(4,4)==Pixel::rgba8(0,0,255)&&load_document_file(frame1).data.composite_pixel(4,4)==Pixel::rgba8(0,0,255),"later sequence decode failure preserves the completed frame in memory and on disk");
        window.findChild<QAction*>("BATCH_SPLIT")->trigger();PlaneSplitDialog* split=nullptr;
        for(auto* w:window.findChildren<QWidget*>())if(auto* candidate=dynamic_cast<PlaneSplitDialog*>(w))split=candidate;
        check(split,"sequence split dialog exists");
        auto split_settings=default_plane_split_settings();split_settings.target=PlaneSplitTarget::Color;split->set_settings(split_settings);
        const auto split_before=frame_document->state_generation();
        QTimer::singleShot(0,[&]{if(auto* progress=window.findChild<QProgressDialog*>("sequence-progress"))progress->cancel();});
        split->apply(true);
        check(frame_document->state_generation()==split_before&&split->findChild<QLabel*>("plane-split-status")->text().contains("取消"),"sequence split cancellation is responsive and leaves the live frame unchanged");
        // Snapshot the document scope before any Guide rollback callback.
        for(const bool remove:{false,true}){
            auto scoped=std::make_unique<MainWindow>();scoped->show();scoped->open_file(path);auto* first=scoped->active_canvas();const auto first_owner=first->document;
            scoped->open_file(second);QPointer<Canvas> other=scoped->active_canvas();const auto other_owner=other->document;
            scoped->findChild<QAction*>("BATCH_REPLACE_COLORS")->trigger();auto* controls=dynamic_cast<ColorReplaceDialog*>(scoped->findChild<QDialog*>("color-replace-dialog"));
            const auto apply=controls->apply;auto replacement=std::make_shared<Document>(data);bool changed_scope=false;
            begin_guide(first);first->pixels_changed=[&](QRect){first->pixels_changed={};changed_scope=true;if(remove)delete other.data();else other->document=replacement;};
            apply(true);
            check(changed_scope&&first_owner->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0)
                &&other_owner->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0)&&replacement->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0),
                "all-open replacement rejects a rollback callback that deletes or rebinds another entry target");
        }
        for(int kind=0;kind<4;++kind){
            auto scoped=std::make_unique<MainWindow>();scoped->show();scoped->open_file(path);
            const QPointer<Canvas> target=scoped->active_canvas();const auto owner=target->document;
            scoped->findChild<QAction*>("BATCH_REPLACE_COLORS")->trigger();QPointer<ColorReplaceDialog> controls=dynamic_cast<ColorReplaceDialog*>(scoped->findChild<QDialog*>("color-replace-dialog"));
            const auto apply=controls->apply;
            if(kind==0){begin_guide(target);target->pixels_changed=[&](QRect){scoped.reset();};apply(false);}
            else if(kind==1){QTimer::singleShot(0,[&]{delete controls.data();});apply(false);}
            else if(kind==2){QTimer::singleShot(0,[&]{scoped.reset();});apply(false);}
            else{
                auto* film=dynamic_cast<SequencePanel*>(scoped->findChild<QWidget*>("sequence-panel"));
                if(!film)for(auto* widget:scoped->findChildren<QWidget*>())if(auto* candidate=dynamic_cast<SequencePanel*>(widget))film=candidate;
                check(film,"sequence fixture has a film panel");film->open_directory(folder);film->go_to(0);
                const auto apply_sequence=controls->apply_sequence;QTimer::singleShot(0,[&]{scoped.reset();});apply_sequence();
            }
            check((kind==1?!controls:!scoped)&&!owner->modified()&&owner->data.composite_pixel(4,4)==Pixel::rgba8(255,0,0),
                "Guide settlement or nested progress may delete controls/window without publishing stale pixels or accessing destroyed receivers");
            if(kind==1){scoped->findChild<QAction*>("BATCH_REPLACE_COLORS")->trigger();check(scoped->findChild<QDialog*>("color-replace-dialog"),"deleted batch controls can be reopened safely");}
        }
        window.close();
        std::cout<<checks<<" color replacement UI checks passed.\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
