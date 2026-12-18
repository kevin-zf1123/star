#include "tool_integration_ui_fixture.hpp"
#include <QDoubleSpinBox>
#include <QSpinBox>
using namespace tool_test;
int main(int argc,char** argv){QApplication app(argc,argv);QTemporaryDir tmp;init(tmp);try{
    paintman::configure_native_preferences(paintman::native_path(tmp.filePath("preferences")),{65001});
    auto data=retas::make_document(20,12);data.layers[0].common.flags[2]=data.active_plane()->common.flags[2]=1;auto& r=*data.active_plane()->raster;for(int y=0;y<12;++y)for(int x=0;x<20;++x)r.set_pixel(x,y,x<10?retas::Pixel::rgba8(255,0,0):retas::Pixel::rgba8(0,0,255));
    {paintman::MainWindow w;auto* c=open(w,tmp,data);QString error;c->error=[&](auto e){error=e;};const auto owner=c->document;auto* a=tool(w,"ABEF");a->trigger();check(c->tool=="ABEF"&&a->isChecked(),"ABEF selected");page(w,"airbrush-effect-options");
    auto* px=w.findChild<QSpinBox*>("airbrush-effect-px");auto* mm=w.findChild<QDoubleSpinBox*>("airbrush-effect-mm");px->setValue(1);mm->setValue(2.3);
    paintman::PreferenceSettings().setValue("PrefInfo/UseMmForTool",1);if(c->changed)c->changed();check(c->tool=="ABEF"&&mm->isEnabled()&&!px->isEnabled(),"active ABEF page follows unit preference refresh");paintman::PreferenceSettings().setValue("PrefInfo/UseMmForTool",0);if(c->changed)c->changed();check(!mm->isEnabled()&&px->isEnabled(),"pixel unit restores active field");
    click(*c,{8,6});mouse(*c,QEvent::MouseMove,{12,6});check(!owner->can_undo()&&!owner->modified(),"press/move/release keep raster and history unchanged");key(*c,Qt::Key_Return);check(!owner->can_undo(),"move did not append a second sample");
    click(*c,{8,6});click(*c,{12,6});px->setValue(2);px->setValue(1);key(*c,Qt::Key_Return);check(error.isEmpty(),"ABEF accepted without error");check(owner->data.active_plane()->raster->pixel(9,6)==retas::Pixel::rgba8(170,0,85),"independent literal seeded square mean");check(owner->can_undo(),"effect creates history");owner->undo();check(!owner->can_undo()&&owner->can_redo()&&owner->data.active_plane()->raster->pixel(9,6)==retas::Pixel::rgba8(255,0,0),"one Undo restores source");owner->redo();check(!owner->can_redo(),"one Redo restores effect");
    owner->undo();c->refresh();click(*c,{8,6});click(*c,{12,6});px->setValue(2);key(*c,Qt::Key_Return);check(owner->data.active_plane()->raster->pixel(8,6)==retas::Pixel::rgba8(204,0,51),"finish reads radius edited after sampling");px->setValue(1);
    const auto before=retas::encode_cel(owner->data);click(*c,{8,6});click(*c,{12,6});key(*c,Qt::Key_Escape);check(!c->document_handoff_ready(),"Escape pops exactly one pair");key(*c,Qt::Key_Escape);check(c->document_handoff_ready()&&retas::encode_cel(owner->data)==before,"sole-point Escape cancels without publication");
    tool(w,"PNCL")->trigger();c->setFocus();key(*c,Qt::Key_V,"v");check(c->tool=="ABEF","native V shortcut reaches ABEF");
    click(*c,{8,6});owner->data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(1,2,3));const auto stale=retas::encode_cel(owner->data);key(*c,Qt::Key_Return);check(!error.isEmpty()&&retas::encode_cel(owner->data)==stale&&c->document_handoff_ready(),"stale core rejects and cleans up");
    }
    paintman::flush_native_preferences();auto host=retas::NativePreferenceHost::open(*paintman::native_preferences_root(),"Tool\\AirBrushEffectTool",1,{65001});check(retas::read_pref_i32(host->lookup(retas::ascii("EffectSizePx"),4).payload)==1&&retas::read_pref_f64(host->lookup(retas::ascii("EffectSizeMm"),8).payload)==2.3,"dual native PFF fields persist");host->close();paintman::configure_native_preferences(std::nullopt);
    std::cout<<checks<<" ABEF UI checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<checks<<": "<<e.what()<<'\n';return 1;}}
