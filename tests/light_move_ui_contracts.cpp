#include "main_window.hpp"
#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>
namespace {
int checks{};void check(bool yes,const char* message){++checks;if(!yes)throw std::runtime_error(message);}
bool close(QPointF a,QPointF b){return QLineF(a,b).length()<1e-7;}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& view,QEvent::Type type,QPointF document,Qt::MouseButton button=Qt::LeftButton,Qt::KeyboardModifiers mods=Qt::NoModifier){const auto p=view.document_to_viewport().map(document);QMouseEvent e(type,p,view.mapToGlobal(p.toPoint()),type==QEvent::MouseMove?Qt::NoButton:button,type==QEvent::MouseButtonRelease?Qt::NoButton:button,mods);QApplication::sendEvent(&view,&e);}
void key(paintman::Canvas& view,int value,Qt::KeyboardModifiers mods=Qt::NoModifier){QKeyEvent e(QEvent::KeyPress,value,mods);QApplication::sendEvent(&view,&e);}
struct Fixture {
    QTemporaryDir tmp;std::shared_ptr<retas::Document> owner=std::make_shared<retas::Document>(retas::make_document(200,160));paintman::Canvas view{owner};std::shared_ptr<paintman::LightTableModel> model=std::make_shared<paintman::LightTableModel>();std::uint64_t id{};
    Fixture(){QImage image(80,40,QImage::Format_ARGB32);image.fill(qRgba(20,40,80,255));check(image.save(tmp.filePath("ref.png")),"reference PNG");check(model->load_paths({tmp.filePath("ref.png")}).loaded==1,"reference loaded");id=model->current_set()->entries.front()->id;model->select_only(id);view.light_table_model=model;view.tool="LTMV";view.resize(240,200);view.set_view_transform(1,{});view.show();drain();}
    QRectF bounds()const {return model->alignment_quads(paintman::LightTableGeometry::from_document(owner->data,false))[0].second.boundingRect();}
    paintman::LightTableTransform transform()const{return model->entry(id)->transform;}
    void press(QPointF p){mouse(view,QEvent::MouseButtonPress,p);}void move(QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(view,QEvent::MouseMove,p,Qt::LeftButton,mods);}void release(QPointF p){mouse(view,QEvent::MouseButtonRelease,p);}
};
void translation(){Fixture f;const auto b=f.bounds();const auto p=b.topLeft()+QPointF(18,12);const auto revision=f.model->revision();f.press(p);f.release(p);check(f.model->revision()==revision&&!f.owner->modified()&&!f.owner->can_undo(),"click does not mutate manager or CEL");
    f.press(p);f.move(p+QPointF(11,7));check(f.transform().offset==QPointF()&&!f.view.document_handoff_ready(),"preview is overlay only");f.release(p+QPointF(11,7));check(close(f.transform().offset,{11,7})&&f.view.document_handoff_ready(),"release publishes item translation");check(!f.owner->modified()&&!f.owner->can_undo(),"LTMV has no CEL history/dirty");
    const auto old=f.transform();const auto shifted=f.bounds().topLeft()+QPointF(18,12);f.press(shifted);f.move(shifted+QPointF(8,2),Qt::ShiftModifier);f.release(shifted);check(close(f.transform().offset,old.offset+QPointF(std::hypot(8.,2.),0)),"Shift constrains translation");
    key(f.view,Qt::Key_Right);check(close(f.transform().offset,old.offset+QPointF(std::hypot(8.,2.)+0.1*144/2.54,0)),"arrow direct manager edit");
    QSettings settings(f.tmp.filePath("state.ini"),QSettings::IniFormat);f.model->save_settings(settings);settings.sync();paintman::LightTableModel reopened;reopened.restore_settings(settings);check(reopened.current_set()->entries.size()==1,"manager settings restore one reference independently of CEL");
    const auto restored=reopened.current_set()->entries[0]->transform,expected=f.transform();
    check(restored.scale_percent==expected.scale_percent&&restored.angle_degrees==expected.angle_degrees&&restored.mirror_horizontal==expected.mirror_horizontal&&restored.mirror_vertical==expected.mirror_vertical,"manager settings preserve scale, angle and mirror flags");
    for(double dpi:{72.,144.,300.})check(close(restored.offset_at(dpi),expected.offset_at(dpi)),"QSettings fallback retains physical offset across target DPI");
    auto physical=f.transform();physical.offset={300,150};physical.offset_dpi=300;check(f.model->set_entry_offsets(f.id,physical),"set explicit physical LightTable offset");f.model->save_settings(settings);settings.sync();paintman::LightTableModel physical_reopened;physical_reopened.restore_settings(settings);
    check(close(physical_reopened.current_set()->entries[0]->transform.offset_at(144),{144,72}),"QSettings fallback preserves a 300-DPI physical offset at 144 DPI");
}
void scale_rotate(){Fixture f;auto b=f.bounds();auto p=b.bottomRight();f.press(p);f.move(b.center()+(p-b.center())*1.5);f.release(p);check(f.transform().scale_percent==150,"corner scales from X ratio");
    b=f.bounds();p=b.bottomRight();f.press(p);f.move({b.center().x()+(p.x()-b.center().x())*100,p.y()});f.release(p);check(f.transform().scale_percent==1600,"materialized scale clamps1600");
    auto reset=f.transform();reset.scale_percent=100;f.model->set_entry_transform(f.id,reset);b=f.bounds();const auto center=b.center();p={b.right()+14,center.y()};f.press(p);const double a=68*std::acos(-1)/180;f.move(center+QPointF(54*std::cos(a),54*std::sin(a)),Qt::ShiftModifier);f.release(p);check(f.transform().angle_degrees==45,"rotation signed truncation snaps to45");
    reset=f.transform();reset.angle_degrees=725;f.model->set_entry_transform(f.id,reset);check(f.transform().angle_degrees==365,"setter makes only one360 correction");key(f.view,Qt::Key_Right);check(f.transform().angle_degrees==365,"translation does not invoke angle setter on unchanged out-of-range stored angle");
    Fixture y;auto box=y.bounds();p=box.bottomRight();y.press(p);y.move(p+QPointF(0,20));y.release(p);check(y.transform().scale_percent==100,"scale is X ratio rather than radial length");
}
void targets_and_cancel(){Fixture f;const auto old=f.transform();auto point=f.bounds().topLeft()+QPointF(18,12);f.press(point);f.move(point+QPointF(9,5));key(f.view,Qt::Key_Escape);check(f.transform()==old&&f.view.document_handoff_ready(),"Escape cancels overlay");
    f.press(point);f.move(point+QPointF(9,5));mouse(f.view,QEvent::MouseButtonRelease,point,Qt::RightButton);check(!f.view.document_handoff_ready(),"right release preserves left gesture");f.release(point);check(close(f.transform().offset,{9,5}),"left release commits last processed move");
    point=f.bounds().topLeft()+QPointF(18,12);const auto prior=f.transform();f.press(point);f.move(point+QPointF(9,5));f.model->set_entry_opacity(f.id,10);f.release(point);check(f.transform()==prior,"manager revision change rejects stale release");
    f.press(point);f.move(point+QPointF(9,5));f.view.set_zoom(2);check(f.transform()==prior&&f.view.document_handoff_ready(),"view change cancels pending transform");
    Fixture group;group.model->set_selected({});const auto center=group.bounds().center();point=group.bounds().topLeft()+QPointF(18,12);const auto view_before=group.view.document_to_viewport();group.press(point);group.move(point+QPointF(5,7));group.release(point);check(close(group.transform().offset,{-5,-7})&&group.view.document_to_viewport()!=view_before,"zero-selection set translation compensates viewport");check(!group.owner->modified(),"set manipulation never dirties CEL");
    Fixture multi;QImage image(80,40,QImage::Format_ARGB32);image.fill(Qt::red);image.save(multi.tmp.filePath("ref2.png"));multi.model->load_paths({multi.tmp.filePath("ref2.png")});const auto second=multi.model->current_set()->entries[1]->id;const std::array ids{multi.id,second};multi.model->set_selected(ids);point=multi.bounds().topLeft()+QPointF(18,12);multi.press(point);multi.move(point+QPointF(5,6));multi.release(point);check(close(multi.model->entry(second)->transform.offset,{5,6})&&close(multi.transform().offset,{5,6}),"selected population moves atomically");
}
void alignment_and_group(){
    Fixture alignment;auto bounds=alignment.bounds();const auto center=bounds.center();const auto before=alignment.transform();alignment.press(center);alignment.move(center+QPointF(7,9));alignment.release(center);check(alignment.transform()==before&&close(alignment.model->current_set()->center,{7,9}),"alignment handle edits pivot without translating reference");check(alignment.bounds()==bounds,"set pivot is excluded from rendered item transform");
    Fixture group;group.model->set_selected({});bounds=group.bounds();const auto corner=bounds.bottomRight();group.press(corner);group.move(bounds.center()+(corner-bounds.center())*2);group.release(corner);check(group.transform().scale_percent==50&&std::abs(group.view.zoom()-2)<1e-9,"set scaling pairs inverse row scale with viewport zoom");
    Fixture invalid;bounds=invalid.bounds();invalid.press(bounds.bottomRight());invalid.move(bounds.center()+(bounds.bottomRight()-bounds.center())*1.5);invalid.move({bounds.left()-10,bounds.bottom()});invalid.release(bounds.bottomRight());check(invalid.transform().scale_percent==100&&invalid.view.document_handoff_ready(),"crossing scale pivot cancels the complete captured transform");
    Fixture hidden;hidden.model->set_entry_visible(hidden.id,false);bounds=hidden.bounds();hidden.press(bounds.topLeft()+QPointF(18,12));hidden.move(bounds.topLeft()+QPointF(22,15));hidden.release(bounds.topLeft());check(close(hidden.transform().offset,{4,3}),"hidden selected rows remain in captured alignment population");
}
void overlay(){Fixture f;const auto before=f.transform();f.view.light_move_show_guideline=false;auto without=f.view.grab().toImage();f.view.light_move_show_guideline=true;auto with=f.view.grab().toImage();check(without!=with&&before==f.transform(),"ShowGuideLine changes overlay pixels only");}
void production(){QTemporaryDir tmp;auto path=tmp.filePath("document.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(200,160)));paintman::MainWindow window;window.open_file(path);auto* c=window.active_canvas();check(c&&c->light_table_model,"production view binds manager");QAction* action{};for(auto* a:window.findChildren<QAction*>())if(a->data().toString()=="LTMV")action=a;check(action,"LTMV action");action->trigger();check(c->tool=="LTMV","LTMV selectable");auto* guide=window.findChild<QCheckBox*>("light-move-show-guideline");check(guide,"provider checkbox");guide->setChecked(false);check(!c->light_move_show_guideline,"provider publishes guideline option");}
}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("retas-t01");QCoreApplication::setApplicationName("light");try{translation();scale_rotate();targets_and_cancel();alignment_and_group();overlay();production();std::cout<<checks<<" light checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL "<<checks<<": "<<e.what()<<'\n';return 1;}}
