#include "tool_integration_ui_fixture.hpp"
using namespace tool_test;
int main(int argc,char** argv){QApplication app(argc,argv);QTemporaryDir tmp;init(tmp);try{
    auto data=retas::make_document(64,64);data.active_plane()->raster->set_pixel(14,14,retas::Pixel::rgba8(250,10,20));paintman::MainWindow w;auto* c=open(w,tmp,data);auto owner=c->document;owner->set_region_selection(retas::rectangle_selection({10,10,20,20}));c->refresh();if(c->changed)c->changed();tool(w,"TRNS")->trigger();check(c->tool=="TRNS"&&!owner->has_floating_transform(),"TRNS choice does not invent capture");page(w,"transform-tool-options");auto* start=w.findChild<QPushButton*>("transform-tool-scale");
    modal(w,"transform-dialog",[&]{start->click();},[&](QDialog& d){
        mouse(*c,QEvent::MouseButtonPress,{30,30});mouse(*c,QEvent::MouseMove,{36,32},Qt::ShiftModifier);
        auto p=owner->floating_transform()->state().packet;check(p.quad[2].x==32&&p.quad[2].y==32,"signed dy<dx selects Y ratio for first uniform move");
        mouse(*c,QEvent::MouseMove,{32,38},Qt::ShiftModifier);mouse(*c,QEvent::MouseButtonRelease,{50,50},Qt::ShiftModifier);
        p=owner->floating_transform()->state().packet;check(p.quad[2].x==38&&p.quad[2].y==38,"uniform driver stays latched and release uses last move");d.reject();
    });
    modal(w,"transform-dialog",[&]{start->click();},[&](QDialog& d){auto p=owner->floating_transform()->state().packet;const auto n=owner->floating_transform()->state().records;click(*c,{p.quad[0].x,p.quad[0].y});check(owner->floating_transform()->state().records==n,"handle click without move creates no local record");mouse(*c,QEvent::MouseButtonPress,{14,14});mouse(*c,QEvent::MouseMove,{19,17});mouse(*c,QEvent::MouseButtonRelease,{29,27});check(owner->has_floating_transform()&&!owner->can_undo(),"release leaves modal open");d.accept();});
    check(!owner->has_floating_transform()&&owner->data.composite().pixel(19,17).r>60000&&owner->can_undo(),"accept uses last moved coordinates and creates history");owner->undo();check(!owner->can_undo()&&owner->data.composite().pixel(14,14).r>60000,"one Undo restores transformed content");owner->redo();check(!owner->can_redo(),"one Redo");owner->undo();c->refresh();
    const auto before=retas::encode_cel(owner->data);modal(w,"transform-dialog",[&]{start->click();},[&](QDialog& d){mouse(*c,QEvent::MouseButtonPress,{14,14});mouse(*c,QEvent::MouseMove,{22,22});key(*c,Qt::Key_Escape);});check(retas::encode_cel(owner->data)==before&&!owner->can_undo()&&owner->can_redo(),"Escape restores capture and retains prior history");
    check(paintman::PreferenceSettings().contains("TransformDlg/DialogLeft"),"only native dialog position persistence");std::cout<<checks<<" TRNS UI checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<checks<<": "<<e.what()<<'\n';return 1;}}
