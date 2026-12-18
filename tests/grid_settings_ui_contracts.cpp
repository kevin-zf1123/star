#include "main_window.hpp"
#include "dialogs/grid_settings_dialog.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QRadioButton>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <exception>
#include <iostream>

namespace {
int checks{};
void check(bool value,const char* text){++checks;if(!value)throw std::runtime_error(text);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T>T* control(QObject* root,const char* name){auto* result=dynamic_cast<T*>(root->findChild<QObject*>(name));check(result,"named control exists");return result;}
using Dialog=paintman::GridSettingsDialog;
struct Fixture {
    std::unique_ptr<paintman::MainWindow> window=std::make_unique<paintman::MainWindow>();
    QPointer<paintman::Canvas> canvas;
    std::shared_ptr<retas::Document> owner;
    explicit Fixture(const QString& path){window->resize(900,700);window->show();window->open_file(path);drain();canvas=window->active_canvas();owner=canvas->document;}
    void open(const std::function<void(Dialog*)>& script){
        std::exception_ptr failure;
        QTimer::singleShot(0,[&]{
            QPointer<Dialog> dialog;
            for(auto* top:QApplication::topLevelWidgets())if(auto* candidate=dynamic_cast<Dialog*>(top))dialog=candidate;
            try{check(dialog,"public Grid Settings opens a dialog");dialog->activateWindow();drain();script(dialog);}
            catch(...){failure=std::current_exception();if(dialog)dialog->reject();}
        });
        auto* action=control<QAction>(window.get(),"EDIT_GRIDSETTING");check(action->isEnabled(),"Grid Settings is enabled for the current Cel");action->trigger();
        if(failure)std::rethrow_exception(failure);
    }
};
paintman::GridNumberEdit* spacing(Dialog* d){return control<paintman::GridNumberEdit>(d,"grid-spacing");}
paintman::GridNumberEdit* divisions(Dialog* d){return control<paintman::GridNumberEdit>(d,"grid-subdivisions");}
QCheckBox* origin(Dialog* d){return control<QCheckBox>(d,"grid-move-origin");}
QRadioButton* anchor(Dialog* d,int index){return control<QRadioButton>(d,qPrintable(QString("grid-anchor-%1").arg(index)));}
void key(QWidget* target,int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier,const QString& text={}){
    QKeyEvent event(QEvent::KeyPress,code,modifiers,text);QApplication::sendEvent(target,&event);
}
void mouse(QWidget* target,QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons buttons){
    QMouseEvent event(type,point,point,point,button,buttons,Qt::NoModifier);QApplication::sendEvent(target,&event);
}
QWidget* popup(paintman::GridNumberEdit* edit){
    edit->window()->activateWindow();drain();
    auto* button=control<QToolButton>(edit,"grid-number-popup-button");button->setFocus();button->click();drain();
    auto* result=control<QWidget>(edit,"grid-number-popup");check(result->isVisible(),"numeric button opens a visible popup");return result;
}
void close_popup(QWidget* popup){popup->close();QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);drain();}
struct PaintCounter:QObject {
    int count{};
    bool eventFilter(QObject*,QEvent* event) override {if(event->type()==QEvent::Paint)++count;return false;}
};
void cancel_and_defaults(const QString& path){
    Fixture f(path);f.owner->grid.origin={42,-9};const auto packet=retas::grid_settings(f.owner->grid);
    const auto artwork=retas::encode_cel(f.owner->data);const auto rendered=f.canvas->rendered_pixels;
    f.open([&](Dialog* d){
        check(f.canvas->grid_visible&&f.owner->grid.enabled,"hidden initiating view is revealed for live Grid preview");
        check(spacing(d)->minimum()==0.5&&spacing(d)->maximum()==5&&spacing(d)->singleStep()==0.1
              &&spacing(d)->decimals()==1&&spacing(d)->value()==1&&spacing(d)->suffix()==" cm","spacing uses native fixed centimeters and numeric range");
        check(divisions(d)->minimum()==1&&divisions(d)->maximum()==10&&divisions(d)->value()==4,"subdivision control uses native integer range");
        check(origin(d)->isChecked()&&anchor(d,0)->isChecked(),"default physical origin selects the top-left page anchor");
        spacing(d)->setValue(2.3);divisions(d)->setValue(7);
        check(f.owner->grid.spacing==retas::Length{2.3,1,100}&&f.owner->grid.subdivisions==7&&f.owner->grid.origin==std::array<int,2>{},
              "numeric edits preview cm spacing and reapply checked origin, including cached point normalization");
        d->reject();
    });
    check(retas::grid_settings(f.owner->grid)==packet&&f.owner->grid.origin==std::array<int,2>{}
          &&!f.canvas->grid_visible&&f.owner->grid.enabled&&!f.owner->modified()&&!f.owner->can_undo(),"Cancel restores all typed fields and recomputed cache, hides its forced view but retains support gate");
    check(retas::encode_cel(f.owner->data)==artwork&&f.canvas->rendered_pixels==rendered,"settings preview and cancellation never edit or recomposite artwork");
}
void accepted_settings(const QString& path){
    Fixture f(path);f.owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(1,2,3));});f.owner->undo();
    f.open([&](Dialog* d){spacing(d)->setValue(2);divisions(d)->setValue(8);d->accept();});
    check(!f.owner->modified()&&!f.owner->can_undo()&&f.owner->can_redo()&&f.canvas->grid_visible
          &&f.owner->grid.spacing==retas::Length{2,1,100}&&f.owner->grid.subdivisions==8,"secondary-only acceptance preserves redo and clean state, retaining forced visibility");
    f.open([&](Dialog* d){anchor(d,3)->click();spacing(d)->setValue(1.5);divisions(d)->setValue(3);
        check(f.owner->grid.origin==std::array<int,2>{200,100},"bottom-right anchor previews full page pixel coordinates");d->accept();});
    check(f.owner->can_undo()&&!f.owner->can_redo()&&!f.owner->modified(),"origin acceptance adds one clean Grid item and truncates redo");
    control<QAction>(f.window.get(),"EDIT_UNDO")->trigger();
    check(f.owner->grid.origin==std::array<int,2>{}&&f.owner->grid.spacing==retas::Length{1.5,1,100}
          &&f.owner->grid.subdivisions==3&&!f.owner->can_undo(),"public Undo replays only the origin, preserving accepted spacing and subdivisions");
    control<QAction>(f.window.get(),"EDIT_REDO")->trigger();
    check(f.owner->grid.origin==std::array<int,2>{200,100}&&!f.owner->modified(),"public Redo reapplies the anchored origin without document dirty");
    Fixture typed(path);typed.owner->grid.position[0]={0,1,72};
    typed.open([&](Dialog* d){spacing(d)->setValue(1.1);d->accept();});
    check(typed.owner->can_undo()&&typed.owner->grid.position[0]==retas::Length{0,2,100},"first interaction rebuilds checked origins in mm and document DPI even at equal physical position");
    typed.owner->undo();check(typed.owner->grid.position[0]==retas::Length{0,2,100},"zero-delta history normalizes units instead of restoring the pre-dialog Length representation");
}
void custom_origin(const QString& path){
    Fixture f(path);retas::move_grid(f.owner->grid,7,11);const auto saved=retas::grid_settings(f.owner->grid);
    f.open([&](Dialog* d){
        check(!origin(d)->isChecked(),"custom origin opens with Move Origin off");
        for(int i=0;i<5;++i)check(anchor(d,i)->isEnabled()&&!anchor(d,i)->isChecked(),"native initial custom-origin radios stay enabled but unselected");
        anchor(d,1)->click();check(f.owner->grid.origin==std::array<int,2>{7,11},"radio click while Move Origin is off preserves the custom origin");
        origin(d)->click();check(f.owner->grid.origin==std::array<int,2>{200,0},"enabling Move Origin applies the radio selected while it was off");
        origin(d)->click();check(!anchor(d,1)->isEnabled()&&anchor(d,1)->isChecked(),"explicit checkbox-off disables radio controls while retaining their selection");
        divisions(d)->setValue(2);check(f.owner->grid.origin==std::array<int,2>{200,0},"numeric edits with checkbox off do not reapply origin");
        d->reject();
    });
    check(retas::grid_settings(f.owner->grid)==saved&&!f.owner->can_undo(),"custom origin and original units survive Cancel");
    f.open([&](Dialog* d){origin(d)->click();check(f.owner->grid.origin==std::array<int,2>{100,50},"enabling an initially unmatched origin falls through to center");
        check(!anchor(d,4)->isChecked(),"center fallback does not invent a radio checked state");d->reject();});
}
void stale_sessions(const QString& path){
    Fixture content(path);const auto original=retas::grid_settings(content.owner->grid);
    content.open([&](Dialog* d){spacing(d)->setValue(2);content.owner->transact("new content",[](auto& data){data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(7,8,9));});d->accept();});
    check(content.owner->modified()&&content.owner->data.active_plane()->raster->pixel(1,1)==retas::Pixel::rgba8(7,8,9)
          &&retas::grid_settings(content.owner->grid)==original,"stale acceptance preserves newer artwork while rolling back its still-owned Grid preview");
    Fixture grid(path);
    grid.open([&](Dialog* d){spacing(d)->setValue(2);const auto before=grid.owner->grid.origin;
        retas::move_grid(grid.owner->grid,3,4);grid.owner->commit_grid_move(before,"new Grid operation");d->accept();});
    check(grid.owner->grid.origin==std::array<int,2>{3,4}&&grid.owner->grid.spacing==retas::Length{2,1,100}
          &&grid.owner->can_undo()&&!grid.owner->modified()&&grid.canvas->grid_visible,"a newer Grid history item takes ownership and survives stale dialog cleanup");
    Fixture visibility(path);
    visibility.open([&](Dialog* d){spacing(d)->setValue(2);visibility.canvas->set_grid_visible(false);visibility.canvas->set_grid_visible(true);d->reject();});
    check(visibility.canvas->grid_visible&&retas::grid_settings(visibility.owner->grid)==original,"newer per-view visibility wins over old dialog forced-show cleanup");
    Fixture deleted(path);const auto deleted_owner=deleted.owner;
    deleted.open([&](Dialog* d){spacing(d)->setValue(2);deleted.window.reset();});
    check(!deleted.window&&!deleted.canvas&&retas::grid_settings(deleted_owner->grid)==original&&!deleted_owner->can_undo(),"deleting the parent window during preview restores the owned Grid and avoids dangling dialog access");
}
void raw_numeric_input(const QString& path){
    Fixture f(path);f.owner->grid.spacing={1.234,1,100};f.owner->grid.subdivisions=4;
    f.open([&](Dialog* d){
        auto* size=spacing(d);auto* split=divisions(d);
        check(size->editor()->text()=="1.2 cm","initial numeric display formats one decimal and units without changing the immutable fallback");
        size->editor()->setText("2.345");
        check(f.owner->grid.spacing.value==2.345&&size->editor()->text()=="2.345","raw spacing text retains extra precision and is parsed before the UI clamp");
        size->editor()->clear();
        check(f.owner->grid.spacing.value==1.234&&size->editor()->text().isEmpty(),"empty spacing falls back to original unrounded value while leaving text empty");
        size->editor()->setText("9.25");
        check(f.owner->grid.spacing.value==5&&size->editor()->text()=="9.25","out-of-range spacing clamps live output without rewriting user text");
        size->editor()->setText("2.75xyz");check(f.owner->grid.spacing.value==2.75,"spacing accepts the native numeric prefix from pasted text");
        size->editor()->setText("1e-999");check(f.owner->grid.spacing.value==0.5,"decimal underflow clamps to the lower bound instead of the overflow bound");
        size->editor()->setText("1e999");check(f.owner->grid.spacing.value==5,"positive overflow clamps to the upper bound");
        size->editor()->setText(" 2.5");check(f.owner->grid.spacing.value==0.5,"spacing suffix extraction truncates a leading ASCII space before parsing");
        size->editor()->setText("\t2.5 cm");check(f.owner->grid.spacing.value==2.5,"the native numeric parser skips tabs that precede the numeric prefix");
        split->editor()->setText("2.9xyz");check(f.owner->grid.subdivisions==2,"subdivision uses integer prefix parsing, not nearest rounding");
        split->editor()->setText("10.9");check(f.owner->grid.subdivisions==10,"integer prefix is evaluated before range validation");
        split->editor()->clear();check(f.owner->grid.subdivisions==4&&split->editor()->text().isEmpty(),"empty subdivision reuses original fallback, not the most recent live edit");
        split->editor()->setText(".5");check(f.owner->grid.subdivisions==1,"a missing integer prefix becomes zero then clamps to one");
        split->editor()->setText("2");split->editor()->setCursorPosition(1);
        QKeyEvent decimal(QEvent::KeyPress,Qt::Key_Period,Qt::NoModifier,".");QApplication::sendEvent(split->editor(),&decimal);
        check(split->editor()->text()=="2","ordinary integer typing filters out a decimal point while paste parsing remains independent");
        QKeyEvent erase(QEvent::KeyPress,Qt::Key_Backspace,Qt::NoModifier,"\b");QApplication::sendEvent(split->editor(),&erase);
        check(split->editor()->text().isEmpty()&&f.owner->grid.subdivisions==4,"Backspace remains available and immediately applies the empty-text fallback");
        size->editor()->setFocus();size->setValue(1);key(size->editor(),Qt::Key_End);key(size->editor(),Qt::Key_2,Qt::NoModifier,"2");
        check(size->editor()->text()=="1.0 cm2"&&f.owner->grid.spacing.value==1,"native suffix is part of the editable buffer and parsing stops at its first space");
        for(int i=0;i<4;++i)key(size->editor(),Qt::Key_Backspace,Qt::NoModifier,"\b");
        check(size->editor()->text()=="1.0","Backspace may remove the native suffix without changing the valid numeric prefix");
        split->editor()->setFocus();check(size->editor()->text()=="1.0","valid text remains untouched on blur even when its suffix was deleted");
        size->editor()->setFocus();size->editor()->setText("9.25");split->editor()->setFocus();
        check(size->editor()->text()=="5.0 cm"&&size->editor()->selectedText()=="5.0 cm","invalid spacing is canonicalized and selected on blur");
        size->editor()->setFocus();size->editor()->clear();key(size->editor(),Qt::Key_Return);
        check(size->editor()->text()=="1.2 cm"&&f.owner->grid.spacing.value==1.2&&d->isVisible(),"Enter rewrites empty spacing using the initial fallback then publishes its formatted value without accepting the dialog");
        split->editor()->setFocus();split->editor()->clear();key(split->editor(),Qt::Key_Return);
        check(split->editor()->text()=="4"&&f.owner->grid.subdivisions==4,"empty integer Enter restores and formats its initial value");
        size->editor()->setFocus();size->editor()->setText("9.25");
        auto* buttons=d->findChild<QDialogButtonBox*>();buttons->button(QDialogButtonBox::Ok)->setFocus();
        check(size->editor()->text()=="9.25","moving focus to native IDOK skips the usual invalid-text rewrite");
        size->editor()->setFocus();key(size->editor(),Qt::Key_Escape);
        check(d->isVisible()&&size->editor()->text()=="5.0 cm","editor Escape moves focus and ordinary blur validation corrects invalid text without cancelling the dialog");
        d->reject();
    });
}
void popup_numeric_input(const QString& path){
    Fixture f(path);const auto original=retas::grid_settings(f.owner->grid);
    f.open([&](Dialog* d){
        auto* size=spacing(d);size->editor()->setText("2.39");auto* p=popup(size);
        check(size->editor()->text()=="2.39"&&f.owner->grid.spacing.value==2.39,"opening a popup syncs its controller without publishing or rewriting raw text");
        key(p,Qt::Key_Up);check(size->editor()->text()=="2.4 cm"&&f.owner->grid.spacing.value==2.4,"popup synchronization truncates raw tenths before stepping, then writes formatted units");
        key(p,Qt::Key_Up,Qt::ShiftModifier);check(f.owner->grid.spacing.value==2.5,"Shift does not alter the popup arrow-key single step");
        key(p,Qt::Key_PageUp);check(f.owner->grid.spacing.value==3,"Page Up advances to the next strict raw ten boundary");
        key(p,Qt::Key_PageDown);check(f.owner->grid.spacing.value==2,"Page Down moves even when already at a raw ten boundary");
        QWheelEvent large(QPointF(5,5),QPointF(5,5),{},QPoint(0,-960),Qt::NoButton,Qt::ShiftModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(p,&large);check(f.owner->grid.spacing.value==1,"Shift wheel uses one large step independent of wheel magnitude");
        QWheelEvent small(QPointF(5,5),QPointF(5,5),{},QPoint(0,960),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(p,&small);check(f.owner->grid.spacing.value==1.1,"plain wheel uses its sign for one raw step");
        auto* track=control<QWidget>(p,"grid-number-track");
        mouse(track,QEvent::MouseButtonPress,{12,42},Qt::LeftButton,Qt::LeftButton);
        check(f.owner->grid.spacing.value==2.7,"track uses the native integer fraction and top-to-bottom polarity");
        mouse(track,QEvent::MouseButtonRelease,{12,10},Qt::LeftButton,Qt::NoButton);
        check(f.owner->grid.spacing.value==2.7,"track release ends capture without resampling its release position");
        mouse(track,QEvent::MouseButtonPress,{22,42},Qt::LeftButton,Qt::LeftButton);
        mouse(track,QEvent::MouseMove,{12,10},Qt::NoButton,Qt::NoButton);
        check(f.owner->grid.spacing.value==2.7,"track's right edge is excluded and an outside press cannot start a drag");
        mouse(track,QEvent::MouseButtonPress,{12,42},Qt::LeftButton,Qt::LeftButton);
        QEvent lost(QEvent::UngrabMouse);QApplication::sendEvent(track,&lost);
        mouse(track,QEvent::MouseMove,{12,10},Qt::NoButton,Qt::NoButton);
        check(f.owner->grid.spacing.value==2.7,"lost capture stops tracking so a later hover cannot change values");
        control<QToolButton>(p,"grid-number-big-up")->click();check(f.owner->grid.spacing.value==3,"large up button uses the strict ten boundary");
        control<QToolButton>(p,"grid-number-big-down")->click();check(f.owner->grid.spacing.value==2,"large down button advances from an exact boundary");
        control<QToolButton>(p,"grid-number-down")->click();check(f.owner->grid.spacing.value==1.9,"small down button steps one tenth");
        control<QToolButton>(p,"grid-number-up")->click();check(f.owner->grid.spacing.value==2,"small up button steps one tenth");
        key(p,Qt::Key_Escape);check(p->isVisible(),"Escape is consumed by the native popup rather than cancelling the enclosing dialog");
        control<QToolButton>(p,"grid-number-up")->setFocus();check(p->isVisible(),"focus to a popup child button keeps the popup open");
        const QPointer<QWidget> closing=p;d->activateWindow();drain();divisions(d)->editor()->setFocus();drain();
        check((!closing||!closing->isVisible())&&f.owner->grid.spacing.value==2,"focus outside the numeric popup closes it and keeps its already-live value");
        QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);drain();
        p=popup(size);size->editor()->setText("9.9");key(p,Qt::Key_Up);
        check(f.owner->grid.spacing.value==2.1,"edits while the popup owns focus do not resynchronize its controller raw value");
        close_popup(p);size->editor()->setText("5");p=popup(size);key(p,Qt::Key_Up);
        check(size->editor()->text()=="5","unchanged boundary step does not rewrite valid raw text");
        size->editor()->setText("invalid");key(p,Qt::Key_Up);
        check(size->editor()->text()=="invalid"&&f.owner->grid.spacing.value==0.5,"unchanged boundary step does not rewrite invalid text or publish the controller value");
        key(p,Qt::Key_Down);check(f.owner->grid.spacing.value==4.9,"the next moving step resumes from retained controller raw state");close_popup(p);
        size->editor()->setFocus();size->editor()->setText("9.9");p=popup(size);key(p,Qt::Key_Down);
        check(f.owner->grid.spacing.value==4.9,"ordinary popup-button focus first normalizes invalid input, so opening starts from that corrected value");close_popup(p);
        auto* split=divisions(d);split->editor()->setText("2.9xyz");p=popup(split);key(p,Qt::Key_Up);
        check(f.owner->grid.subdivisions==3,"integer popup synchronization uses the same prefix parser as live editing");
        key(p,Qt::Key_PageUp);check(f.owner->grid.subdivisions==10,"integer large step clamps to ten");
        key(p,Qt::Key_PageDown);check(f.owner->grid.subdivisions==1,"integer large downward step clamps to one");close_popup(p);
        d->reject();
    });
    check(retas::grid_settings(f.owner->grid)==original&&!f.owner->can_undo(),"outer Cancel restores the complete saved Grid packet after multiple live popup edits");
    // A preview subscriber can close the document/window synchronously while
    // the popup is publishing a step; no controller access may follow it.
    auto d=std::make_unique<Dialog>(f.owner->grid,f.owner->data.base);d->show();auto* size=spacing(d.get());auto* p=popup(size);
    QPointer<Dialog> weak=d.get();d->preview=[&](const auto&,bool){d.reset();return QString{};};
    key(p,Qt::Key_Up);check(!weak,"deleting the dialog from a popup preview does not retain controller or track access");
    d=std::make_unique<Dialog>(f.owner->grid,f.owner->data.base);d->show();weak=d.get();size=spacing(d.get());
    d->preview=[&](const auto&,bool){d.reset();return QString{};};size->editor()->setText("2.3");
    check(!weak,"programmatic raw-text preview can delete its dialog after the Qt text mutation has unwound");
    d=std::make_unique<Dialog>(f.owner->grid,f.owner->data.base);d->show();weak=d.get();size=spacing(d.get());size->editor()->selectAll();
    d->preview=[&](const auto&,bool){d.reset();return QString{};};key(size->editor(),Qt::Key_2,Qt::NoModifier,"2");
    check(!weak,"real numeric key preview can delete its dialog after the Qt key event has unwound");
    auto precise=f.owner->grid;precise.spacing={1.299,1,100};d=std::make_unique<Dialog>(precise,f.owner->data.base);d->show();drain();
    size=spacing(d.get());divisions(d.get())->editor()->setFocus();size->editor()->setText("invalid");p=popup(size);key(p,Qt::Key_Up);
    check(size->value()==1.4,"controller initialization parses formatted 1.3 rather than truncating the unrounded 1.299 fallback");close_popup(p);
}
void shared_reveal(const QString& path){
    Fixture f(path);const QPointer<paintman::Canvas> sibling=f.canvas;sibling->set_grid_visible(true);
    control<QAction>(f.window.get(),"WINDOW_NEWCELWINDOW")->trigger();f.canvas=f.window->active_canvas();
    control<QAction>(f.window.get(),"WINDOW_TILE_HORZ")->trigger();drain();
    f.owner->grid.enabled=false;sibling->update();drain();
    check(sibling->isVisible()&&sibling->grid_visible&&!f.canvas->grid_visible,"two visible views reproduce a disabled shared gate after native rebind");
    PaintCounter paints;sibling->installEventFilter(&paints);
    f.open([&](Dialog* d){drain();check(f.owner->grid.enabled&&paints.count>0,"forcing Grid preview repaints already-visible sibling views immediately, before any control edit");d->reject();});
    check(sibling->grid_visible&&!f.canvas->grid_visible&&f.owner->grid.enabled,"Cancel restores only its initiating view while the sibling keeps the enabled overlay");
    f.owner->grid.enabled=false;sibling->update();drain();paints.count=0;
    f.canvas->set_grid_visible(true);drain();
    check(f.owner->grid.enabled&&paints.count>0,"direct per-view Grid enabling also repaints a sibling whose overlay depends on the shared gate");
    f.owner->grid.enabled=false;
    f.open([&](Dialog* d){check(f.canvas->grid_visible&&!f.owner->grid.enabled,"an already-visible initiating view preserves the native disabled-gate quirk on settings open");d->reject();});
    check(f.canvas->grid_visible&&!f.owner->grid.enabled,"settings Cancel preserves the initially visible view and disabled support gate");
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("retas-contracts");app.setApplicationName("grid-settings");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        const auto path=temp.path()+"/grid.cel";retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(200,100,32,100)));
        cancel_and_defaults(path);accepted_settings(path);custom_origin(path);stale_sessions(path);raw_numeric_input(path);popup_numeric_input(path);shared_reveal(path);
        std::cout<<checks<<" Grid Settings UI checks passed\n";
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
