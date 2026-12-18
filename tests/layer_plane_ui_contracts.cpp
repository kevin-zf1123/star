#include "main_window.hpp"
#include "platform_paths.hpp"
#include "canvas/tool_pointer_geometry.hpp"
#include "options/stylos_pen_options.hpp"
#include "preference_settings.hpp"
#include "retas/layer_plane.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/legacy_text.hpp"
#include "retas/text_tool.hpp"
#include "retas/vector_geometry.hpp"
#include "io/text_render.hpp"
#include <QApplication>
#include <QAbstractEventDispatcher>
#include <QAction>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTextEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QEventLoop>
#include <QTreeWidget>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QTabletEvent>
#include <iostream>
#include <exception>
#include <bit>
namespace {
int checks{};std::exception_ptr error;
void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();if(error){auto e=std::exchange(error,{});std::rethrow_exception(e);}}
void drawing_primitive_angles(){
    for(double zoom:{1.,2.})for(bool curve:{false,true}){
        for(const auto binding:{0u,0x38u,0x3cu,1u}){
            auto paper=retas::make_document(64,64,32,144);paper.dga=true;
            paper.layers={retas::make_stylos_vector_drawing_layer(paper.base,retas::default_application_preferences())};
            auto owner=std::make_shared<retas::Document>(std::move(paper));paintman::Canvas c(owner);
            c.resize(260,260);c.set_view_transform(zoom,{});c.tool=curve?"CURV":"LINE";
            c.line_tool_settings.angle_lock=binding==1;c.line_tool_settings.magnet_on=0;
            const bool keyboard=binding==0x38||binding==0x3c;
            const auto send=[&](QEvent::Type type,QPointF doc_point,Qt::KeyboardModifiers modifiers){
                const auto p=c.document_to_viewport().map(doc_point);
                QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
                QApplication::sendEvent(&c,&event);
            };
            send(QEvent::MouseButtonPress,{8,8},Qt::NoModifier);
            const auto modifiers=keyboard?Qt::ShiftModifier:Qt::NoModifier;
            if(keyboard){QKeyEvent k(QEvent::KeyPress,Qt::Key_Shift,modifiers,0,binding,0);QApplication::sendEvent(&c,&k);}
            const QPointF end{8+32/zoom,8+32/zoom};
            send(QEvent::MouseMove,end,modifiers);send(QEvent::MouseButtonRelease,end,modifiers);
            if(keyboard){QKeyEvent k(QEvent::KeyRelease,Qt::Key_Shift,Qt::NoModifier,0,binding,0);QApplication::sendEvent(&c,&k);}
            if(curve){send(QEvent::MouseButtonPress,{13,44},Qt::NoModifier);send(QEvent::MouseButtonRelease,{13,44},Qt::NoModifier);}
#ifdef Q_OS_MACOS
            const bool constrained=binding==1||binding==0x38;
#else
            const bool constrained=binding!=0;
#endif
            const auto graph=retas::decode_vector_line_archive(owner->data.layers.front());
            const int x=int(16*(end.x()-(constrained?1:0))),y=int(16*end.y());
            check(owner->can_undo()&&graph.lines.size()==1&&std::ranges::any_of(graph.vertices,[=](const auto& vertex){
                return vertex.value.x==x&&vertex.value.y==y;
            }),"Line and Curve publish the host- and zoom-specific constrained endpoint");
        }
    }
    // At this heading, Mac chooses vertical, while Win32 chooses 225 degrees.
    auto paper=retas::make_document(1600,1600,32,144);paper.dga=true;
    paper.layers={retas::make_stylos_vector_drawing_layer(paper.base,retas::default_application_preferences())};
    auto doc=std::make_shared<retas::Document>(std::move(paper));paintman::Canvas c(doc);
    c.resize(1700,1700);c.set_view_transform(1,{});c.tool="LINE";c.line_tool_settings.angle_lock=1;
    const QPointF start=c.document_to_viewport().map(QPointF(1140,1550)),end=start+QPointF(-577,-1393);
    QMouseEvent press(QEvent::MouseButtonPress,start,start,start,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove,end,end,end,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,end,end,end,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&c,&press);QApplication::sendEvent(&c,&move);QApplication::sendEvent(&c,&release);
    const auto graph=retas::decode_vector_line_archive(doc->data.layers.front());
#ifdef Q_OS_MACOS
    const QPoint tip{18240,675};
#else
    const QPoint tip{1184,7744};
#endif
    check(std::ranges::any_of(graph.vertices,[&](const auto& v){return QPoint(v.value.x,v.value.y)==tip;}),
          "the angle-locked Line uses the host direction sector and fixed zoom for its saved endpoint");
}
void dialog(std::function<void(QDialog*)> edit){QTimer::singleShot(0,[edit=std::move(edit)]{auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());try{check(d,"expected modal dialog");edit(d);}catch(...){error=std::current_exception();if(d)d->reject();}});}
void accept(QDialog* d){auto* buttons=d->findChild<QDialogButtonBox*>();check(buttons,"dialog has buttons");buttons->button(QDialogButtonBox::Ok)->click();}
void command(paintman::MainWindow& w,const char* id){auto* a=w.findChild<QAction*>(id);check(a&&a->isEnabled(),"command enabled");a->trigger();drain();}
void choose(QDialog* d,std::uint32_t family){auto* box=d->findChild<QComboBox*>("element-family");check(box&&box->findData(family)>=0,"family is available");box->setCurrentIndex(box->findData(family));}
void cache_handoff(){
    auto data=retas::make_document(64,64);auto& l=data.layers[0];l.family=0x22100000;
    retas::VectorLineArchive a;a.high_water={1,-1,0,0,-1,0};a.vertices={{0,{16,16,{0}},{}},{1,{128,16,{0}},{}}};a.subcurves={{0,{0,1,72,16,0,{}},{}}};retas::VectorModelCurve m;m.subcurves={0};m.flags=3;m.line=0;m.targets={-1,-1};m.crosspoints={-1,-1};m.scalars={16,16,128,16,8,8,136,24};a.models={{0,m,{}}};retas::VectorLine line;line.members={{0,1}};line.half_width_bits=std::bit_cast<std::uint32_t>(8.f);line.archived_bounds={8,8,136,24};a.lines={{0,line,{}}};l.specific=retas::encode_vector_line_archive(a);
    l.planes={retas::make_plane(l,0x21210001)};l.planes[0].common.color=0;retas::Writer topology,refs,plane;topology.i32(2);topology.i32(0);topology.i32(1);topology.i32(1);topology.i32(0);refs.i32(1);refs.i32(0);plane.section(topology.data);plane.section(refs.data);l.planes[0].specific=plane.data;
    auto replacement=std::make_shared<retas::Document>(std::move(data));auto original=std::make_shared<retas::Document>(retas::make_document(64,64));paintman::Canvas view(original);
    auto prepared=view.prepare_document_view(replacement,{32,32});check(replacement->data.layers[0].runtime_vector_cache_extent.width==0,"prepared vector view does not publish runtime state");view.commit_document_view(std::move(prepared));check(replacement->data.layers[0].runtime_vector_cache_extent.width>0&&!replacement->modified(),"document view handoff publishes rendered shadow extent without dirty state");
}
void drawing_cursor_pixels(){
    for(auto platform:{retas::StylosInputPlatform::Win32,retas::StylosInputPlatform::MacI386}){
        const auto diameter=[&](bool sync,bool quarter){return paintman::stylos_cursor_diameter(.8*144/25.4,1.5,sync,quarter,platform);};
        check(diameter(false,false)==(platform==retas::StylosInputPlatform::Win32?7:8)&&diameter(true,false)==5&&
              diameter(false,true)==(platform==retas::StylosInputPlatform::Win32?1:2)&&diameter(true,true)==1,
              "real cursor rounds document and screen sizes separately on each host");
    }
    auto data=retas::make_document(128,128,32,72);data.dga=true;
    data.layers={retas::make_stylos_vector_drawing_layer(data.base,retas::default_application_preferences())};
    data.layers[0].common.resolution=144;
    for(auto& child:data.layers[0].planes)child.common.resolution=2304;
    auto doc=std::make_shared<retas::Document>(std::move(data));
    paintman::Canvas c(doc);c.resize(260,240);c.set_view_transform(1.5,{});c.tool="ERAS";
    c.eraser_tool_settings.width_mm=.8;c.eraser_tool_settings.pattern_raw=0;
    c.eraser_tool_settings.pressure_on=true;c.eraser_tool_settings.sync_view_scale=false;
    paintman::PreferenceSettings prefs;
    const std::array<QString,3> keys{"PrefInfo/RealCursorSize","PrefInfo/HideCursorOnDraw","PrefInfo/UseMmForTool"};
    std::array<QVariant,3> previous;
    for(size_t i=0;i<keys.size();++i)previous[i]=prefs.value(keys[i],0);
    prefs.setValue(keys[1],0);prefs.setValue(keys[2],1);
    const QPoint center=c.drawable_rect().center();
    const auto mouse=[&](QEvent::Type kind){
        const auto button=kind==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton;
        const auto buttons=kind==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton;
        QMouseEvent e(kind,center,center,center,button,buttons,Qt::NoModifier);
        QApplication::sendEvent(&c,&e);
    };
    const auto capture=[&](bool enabled){
        prefs.setValue(keys[0],int(enabled));c.refresh_preference_cursor();
        QImage image(c.size(),QImage::Format_RGB32);image.fill(Qt::white);c.render(&image);return image;
    };
    const auto difference=[](const QImage& a,const QImage& b){
        QRect r;
        for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x)
            if(a.pixel(x,y)!=b.pixel(x,y))r=r.united(QRect(x,y,1,1));
        return r;
    };
    mouse(QEvent::MouseMove);
    const auto without=capture(false);auto visible=capture(true);
#ifdef Q_OS_MACOS
    constexpr int diameter=8;
#else
    constexpr int diameter=7;
#endif
    const QRect expected(center.x()-diameter/2,center.y()-diameter/2,diameter,diameter);
    check(difference(without,visible)==expected&&without.pixel(center)==visible.pixel(center),
          "hover shows a hollow square using owner DPI, then host zoom rounding");
    c.eraser_tool_settings.sync_view_scale=true;visible=capture(true);
    check(difference(without,visible)==QRect(center-QPoint(8,8),center+QPoint(8,8))&&
          without.pixel(center+QPoint(0,8))!=visible.pixel(center+QPoint(0,8))&&
          without.pixel(center+QPoint(0,7))==visible.pixel(center+QPoint(0,7)),
          "small native cursors show four detached registration dots");
    mouse(QEvent::MouseButtonPress);
    check(difference(capture(false),capture(true))==QRect(center-QPoint(8,8),center+QPoint(8,8)),
          "real-size cursor remains visible at press when hiding is disabled");
    prefs.setValue(keys[1],1);
    check(difference(capture(false),capture(true)).isEmpty(),"hide-on-draw removes the held cursor outline");
    mouse(QEvent::MouseButtonRelease);
    check(!difference(capture(false),capture(true)).isEmpty(),"release restores the hover outline");
    prefs.setValue(keys[1],0);prefs.setValue(keys[2],0);
    c.eraser_tool_settings.width_px=10;
    QPointingDevice nib("Cursor test pen",71,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                        QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
    const auto tablet=[&](QEvent::Type type,double pressure){
        QTabletEvent event(type,&nib,center,center,pressure,0,0,0,0,0,Qt::NoModifier,
                           Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
        QApplication::sendEvent(&c,&event);
    };
    tablet(QEvent::TabletPress,.25);
    check(difference(capture(false),capture(true)).size()==QSize(10,10),
          "quarter tablet pressure leaves the configured cursor diameter intact");
    tablet(QEvent::TabletRelease,0);
    c.tool="LPUS";c.line_push_settings.area_px=20;
    const auto grab_diff=difference(capture(false),capture(true));
    check(grab_diff.size()==QSize(60,60),"Line Push displays twice its grab radius at 150 percent zoom");
    for(const auto* tag:{"JINT","LSMT","LVOL"}){
        c.tool=tag;
        const auto range=[&](int type){
            if(c.tool=="JINT"){auto settings=c.joint_line_settings;settings.range.pen_type=type;
                settings.range.pen_width_px=9;settings.range.sync_view_scale=1;c.set_joint_line_settings(settings);}
            else if(c.tool=="LSMT"){auto settings=c.line_smooth_settings;settings.pen_type=type;
                settings.pen_width_px=9;settings.sync_view_scale=1;c.set_line_smooth_settings(settings);}
            else{auto settings=c.line_volume_settings;settings.range.pen_type=type;
                settings.range.pen_width_px=9;settings.range.sync_view_scale=1;c.set_line_volume_settings(settings);}
        };
        range(0);
        check(difference(capture(false),capture(true)).size()==QSize(9,9),"range-brush hover displays its configured width");
        for(int type:{1,2,3}){
            range(type);
            check(difference(capture(false),capture(true)).isEmpty(),"rectangle, polygon and lasso ranges suppress the brush ring");
        }
    }
    c.tool="LPUS";
    QEvent leave(QEvent::Leave);QApplication::sendEvent(&c,&leave);
    check(difference(capture(false),capture(true)).isEmpty(),"leaving the canvas removes the tool cursor");
    for(size_t i=0;i<keys.size();++i)prefs.setValue(keys[i],previous[i]);
}

}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QApplication::setOrganizationName("RetasStackTests");QApplication::setApplicationName("LayerPlane");QSettings().clear();try{drawing_cursor_pixels();
    QTemporaryDir temp;auto initial=retas::make_document(64,64);initial.layers[0].common.flags[2]=1;initial.layers[0].planes[0].common.flags[2]=1;
    const auto path=temp.filePath("stack.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(initial));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"canvas loaded");auto owner=canvas->document;
    check(!window.findChild<QAction*>("CEL_PLANE_NEW")->isEnabled(),"ordinary layer plane creation gated");
    owner->data.active_plane()->common.opacity_mode=4;canvas->refresh();drain();const auto alpha_generation=owner->state_generation();
    dialog([&](QDialog* d){check(owner->data.active_plane()->common.opacity_mode==1,"Convert resets Alpha before showing modal");d->reject();});command(window,"CEL_LAYER_CONVERT");
    check(owner->data.active_plane()->common.opacity_mode==1&&!owner->modified()&&!owner->can_undo()&&owner->state_generation()>alpha_generation,"cancel retains nonhistorical Alpha reset");
    dialog([](QDialog* d){choose(d,0x11000800);d->findChild<QComboBox*>("element-depth")->setCurrentIndex(1);accept(d);});command(window,"CEL_LAYER_NEW");check(owner->data.layers.size()==2&&owner->data.layers[1].family==0x11000800&&owner->data.layers[1].common.depth==64,"public New Layer chooses family/depth");
    command(window,"EDIT_UNDO");check(owner->data.layers.size()==1,"public new layer undo");command(window,"EDIT_REDO");check(owner->data.layers.size()==2,"public new layer redo");
    dialog([](QDialog* d){choose(d,0x10000001);d->findChild<QLineEdit*>("element-name")->setText("extra");accept(d);});command(window,"CEL_PLANE_NEW");check(owner->data.layers[1].planes.size()==3&&owner->data.active_plane()->common.depth==64,"public New Plane inherits owner depth");
    owner->data.active_plane()->raster->set_pixel(2,3,retas::Pixel::rgba8(30,40,50));
    command(window,"EDIT_UNDO");command(window,"EDIT_REDO");check(owner->data.active_plane()->raster->pixel(2,3)==retas::Pixel::rgba8(30,40,50),"AddPlane retains detached live edits through undo/redo");
    owner->data.layers[1].current_plane=2;for(std::size_t i=0;i<owner->data.layers[1].planes.size();++i)owner->data.layers[1].planes[i].common.flags[2]=i==2;owner->data.active_plane()->raster->set_pixel(2,3,retas::Pixel::rgba8(30,40,50));canvas->refresh();drain();
    dialog([](QDialog* d){choose(d,0x10000001);auto* keep=d->findChild<QCheckBox*>("element-keep-source");check(keep&&!keep->isEnabled()&&keep->isChecked(),"production role conversion forces keep source");accept(d);});command(window,"CEL_PLANE_CONVERT");check(owner->data.active_plane()->family==0x10000001&&owner->data.active_plane()->raster->pixel(2,3)==retas::Pixel::rgba8(30,40,50),"production Plane Convert publishes selected family and pixels");command(window,"EDIT_UNDO");check(owner->data.active_plane()->family==0x11110002,"production Plane Convert Undo restores source");command(window,"EDIT_REDO");check(owner->data.active_plane()->family==0x10000001,"production Plane Convert Redo restores result");command(window,"EDIT_UNDO");
    dialog([](QDialog* d){choose(d,0x10000100);accept(d);});command(window,"CEL_LAYER_CONVERT");check(owner->data.layers.back().family==0x10000100,"public Layer Convert routes");command(window,"EDIT_UNDO");
    const auto count=owner->data.layers.size();dialog([](QDialog* d){d->reject();});command(window,"CEL_LAYER_NEW");check(owner->data.layers.size()==count,"new modal cancel publishes nothing");
    dialog([](QDialog* d){choose(d,0x40000200);dialog([](QDialog* filter){filter->findChild<QSpinBox*>("filter-contrast")->setValue(11);accept(filter);});accept(d);});command(window,"CEL_LAYER_NEW");check(owner->data.active_plane()->family==0x40000010,"Adjust creation includes settings modal");
    check(std::get<retas::ContrastSettings>(retas::decode_adjust_parameters(owner->data.active_plane()->specific).settings).contrast==11,"new Adjust helper installed");
    const auto before=owner->data.active_plane()->specific;dialog([](QDialog* d){check(d->objectName()=="adjust-plane-settings-dialog","layer setting opens selected helper");d->findChild<QSpinBox*>("filter-brightness")->setValue(22);accept(d);});command(window,"CEL_LAYER_SETTING");check(owner->data.active_plane()->specific!=before,"Layer Setting edits plane helper");command(window,"EDIT_UNDO");check(owner->data.active_plane()->specific==before,"public adjust undo");
    dialog([](QDialog* d){d->findChild<QSpinBox*>("filter-brightness")->setValue(33);d->reject();});command(window,"CEL_PLANE_SETTING");check(owner->data.active_plane()->specific==before,"Adjust cancel leaves helper intact");
    owner->data.layers[owner->data.current_layer].common.flags[1]=0; // Edit helper payloads without invoking uncertified active RGB-table rendering.
    for(auto kind:{retas::FilterKind::GaussianBlur,retas::FilterKind::UnsharpMask,retas::FilterKind::Hsv,retas::FilterKind::ColorBalance,retas::FilterKind::Dust}){
        retas::AdjustParameters parameters;parameters.kind=kind;parameters.settings=retas::default_filter_settings(kind);parameters.payload_suffix={0xaa};parameters.wrapper_suffix={0xbb};const auto bytes=retas::encode_adjust_parameters(parameters);owner->data.active_plane()->specific=bytes;canvas->refresh();drain();
        const auto edit=[kind](QDialog* d){const char* field=kind==retas::FilterKind::GaussianBlur?"filter-gaussian-mm":kind==retas::FilterKind::Hsv?"filter-hsv-hue":kind==retas::FilterKind::ColorBalance?"filter-balance-red":"filter-dust-mm";if(kind==retas::FilterKind::UnsharpMask)d->findChild<QSpinBox*>("filter-unsharp-strength")->setValue(75);else d->findChild<QDoubleSpinBox*>(field)->setValue(1.25);};
        dialog([&](QDialog* d){edit(d);d->reject();});command(window,"CEL_PLANE_SETTING");check(owner->data.active_plane()->specific==bytes,"loaded Adjust helper Cancel preserves exact bytes");
        dialog([&](QDialog* d){edit(d);accept(d);});command(window,"CEL_LAYER_SETTING");const auto edited=owner->data.active_plane()->specific;check(edited!=bytes&&retas::decode_adjust_parameters(edited).payload_suffix==retas::Bytes{0xaa},"loaded Adjust helper production Setting edits and retains tails");command(window,"EDIT_UNDO");check(owner->data.active_plane()->specific==bytes,"loaded Adjust helper UI Undo");command(window,"EDIT_REDO");check(owner->data.active_plane()->specific==edited,"loaded Adjust helper UI Redo");
    }
    for(auto kind:{8u,16u,32u,64u,128u,256u}){retas::Writer raw;raw.u32(kind);raw.section(retas::Bytes{0xcc});owner->data.active_plane()->specific=raw.data;canvas->refresh();drain();const auto generation=owner->state_generation();command(window,"CEL_PLANE_SETTING");check(!QApplication::activeModalWidget()&&owner->data.active_plane()->specific==raw.data&&owner->state_generation()==generation,"fixed helper Setting is a successful nonmodal no-op");}
    owner->data.active_plane()->specific=before;owner->data.layers[owner->data.current_layer].common.flags[1]=1;canvas->refresh();drain();
    std::vector<decltype(retas::CommonElement{}.flags)> selection_flags;for(auto& l:owner->data.layers){selection_flags.push_back(l.common.flags);l.common.flags[2]=0;}owner->data.layers[0].common.flags[2]=1;canvas->refresh();drain();
    const auto source_name=QString::fromStdString(retas::decode_cp936(owner->data.layers[0].common.name))+"的转换";
    dialog([&](QDialog* d){check(d->findChild<QLineEdit*>("element-name")->text()==source_name,"conversion name follows eligible selected source when current is Adjust");d->reject();});command(window,"CEL_LAYER_CONVERT");
    for(std::size_t i=0;i<selection_flags.size();++i)owner->data.layers[i].common.flags=selection_flags[i];canvas->refresh();drain();
    // Stale modal cannot target a replaced graph.
    const auto layers=owner->data.layers.size();dialog([&](QDialog* d){choose(d,0x10000100);owner->transact("other",[](auto& data){data.layers[0].common.opacity=71;});accept(d);});command(window,"CEL_LAYER_NEW");check(owner->data.layers.size()==layers&&owner->data.layers[0].common.opacity==71,"stale New dialog preserves intervening edit");
    dialog([](QDialog* d){choose(d,0x40001000);accept(d);});command(window,"CEL_LAYER_NEW");check(owner->data.active_plane()->family==0x40001008,"public frame layer initializes Origin");
    dialog([](QDialog* d){d->findChild<QDoubleSpinBox*>("frame-position-0")->setValue(20);accept(d);});command(window,"CEL_PLANE_SETTING");check(owner->can_undo(),"frame setting publishes typed history");command(window,"EDIT_UNDO");
    const auto before_camera=owner->state_generation();const auto plane_count=owner->data.layers[owner->data.current_layer].planes.size();dialog([](QDialog* d){choose(d,0x40002008);dialog([](QDialog* camera){camera->reject();});accept(d);});command(window,"CEL_PLANE_NEW");check(owner->state_generation()==before_camera&&owner->data.layers[owner->data.current_layer].planes.size()==plane_count,"new Camera settings cancel is atomic");
    dialog([](QDialog* d){choose(d,0x40002008);dialog([](QDialog* camera){camera->findChild<QDoubleSpinBox*>("camera-x")->setValue(12);camera->findChild<QDoubleSpinBox*>("camera-scale")->setValue(125);accept(camera);});accept(d);});command(window,"CEL_PLANE_NEW");check(owner->data.active_plane()->family==0x40002008&&retas::decode_frame_parameters(owner->data.active_plane()->specific).scale==125,"new Camera accepted settings installed");
    const auto before_cancel=owner->data.active_plane()->specific;dialog([](QDialog* d){d->reject();});command(window,"CEL_PLANE_SETTING");check(!owner->has_frame_move()&&owner->data.active_plane()->specific==before_cancel,"Frame Cancel releases modal session");
    dialog([](QDialog* d){choose(d,0x40020000);accept(d);});command(window,"CEL_LAYER_NEW");retas::VanishingPointParameters vp;vp.points={{{1,1,0},{2,2,144},7}};vp.points_suffix={0xa1};owner->data.active_plane()->specific=retas::encode_vanishing_point_parameters(vp);canvas->refresh();drain();
    dialog([](QDialog* d){d->findChild<QSpinBox*>("vanishing-opacity")->setValue(75);accept(d);});command(window,"CEL_PLANE_SETTING");const auto changed=retas::decode_vanishing_point_parameters(owner->data.active_plane()->specific);check(changed.opacity==75&&changed.points[0].x.unit==1&&changed.points[0].y.unit==2&&changed.points[0].selected==7&&changed.points_suffix==vp.points_suffix,"VP settings retain unedited units/markers/tails");
    auto text_layer=retas::make_document(64,64).layers[0];text_layer.family=0x40000800;text_layer.planes[0].family=0x40000004;text_layer.planes[0].raster.reset();text_layer.planes[0].specific=retas::encode_text_parameters({});owner->insert_layer(owner->data.layers.size(),std::move(text_layer),"text");canvas->refresh();drain();
    dialog([](QDialog* d){check(d->objectName()=="text-editor-dialog","Plane Setting routes to Text editor");d->findChild<QTextEdit*>("text-editor-content")->setPlainText("Settings");accept(d);});command(window,"CEL_PLANE_SETTING");check(retas::decode_text_parameters(owner->data.active_plane()->specific).text==retas::ascii("Settings"),"public Text Setting edits text payload");
    owner->data.base.dpi=72;canvas->refresh();drain();
    const auto expected_glyph=paintman::render_text_plane(*owner->data.active_plane());
    dialog([](QDialog* d){choose(d,0x10000100);accept(d);});command(window,"CEL_LAYER_CONVERT");
    check(owner->data.layers[owner->data.current_layer].family==0x10000100&&owner->data.active_plane()->raster&&!owner->data.active_plane()->raster->tiles.empty(),"production Text conversion regenerates glyphs at owner DPI");
    check(owner->data.active_plane()->raster->same_pixels(expected_glyph),"Text conversion pixels match a fresh owner-DPI glyph render");
    dialog([](QDialog* d){d->findChild<QSpinBox*>("new-document-width")->setValue(64);d->findChild<QSpinBox*>("new-document-height")->setValue(64);auto* family=d->findChild<QComboBox*>("new-document-family");family->setCurrentIndex(family->findData(0x10000100u));auto* depth=d->findChild<QComboBox*>("new-document-depth");check(depth->isEnabled(),"Normal New Cel exposes precision selection");depth->setCurrentIndex(1);accept(d);});command(window,"FILE_NEW_CEL");check(window.active_canvas()->document->data.layers[0].family==0x10000100&&window.active_canvas()->document->data.layers[0].common.depth==64,"Normal New Cel uses the selected64-bit precision");
    dialog([](QDialog* d){d->findChild<QSpinBox*>("new-document-width")->setValue(64);d->findChild<QSpinBox*>("new-document-height")->setValue(64);auto* family=d->findChild<QComboBox*>("new-document-family");family->setCurrentIndex(family->findData(0x11001000u));d->findChild<QComboBox*>("new-document-depth")->setCurrentIndex(1);accept(d);});command(window,"FILE_NEW_CEL");check(window.active_canvas()->document->data.layers[0].family==0x11001000&&window.active_canvas()->document->data.layers[0].common.depth==32,"Gradation Paint New Cel uses its native32-bit constructor independently of dormant precision");
    auto merged=window.active_canvas()->document;
    for(int i=0;i<2;++i){dialog([](QDialog* d){choose(d,0x10000001);accept(d);});command(window,"CEL_PLANE_NEW");}
    merged->data.active_plane()->raster->set_pixel(5,6,retas::Pixel::rgba8(12,34,56));command(window,"CEL_PLANE_MERGE_SAME");
    check(merged->data.layers[0].planes.size()==3&&merged->data.active_plane()->raster->pixel(5,6)==retas::Pixel::rgba8(12,34,56),"production Plane Merge Same transfers donor pixels");command(window,"EDIT_UNDO");check(merged->data.layers[0].planes.size()==4,"production plane merge Undo restores donor");command(window,"EDIT_REDO");
    for(int i=0;i<2;++i){dialog([](QDialog* d){choose(d,0x10000100);accept(d);});command(window,"CEL_LAYER_NEW");}
    merged->data.active_plane()->raster->set_pixel(7,8,retas::Pixel::rgba8(65,43,21));command(window,"CEL_LAYER_MERGE_SAME");
    check(merged->data.layers.size()==2&&merged->data.active_plane()->raster->pixel(7,8)==retas::Pixel::rgba8(65,43,21),"production Layer Merge Same transfers donor pixels");command(window,"EDIT_UNDO");check(merged->data.layers.size()==3,"production layer merge Undo restores donor");command(window,"EDIT_REDO");
    dialog([](QDialog* d){
        auto* family=d->findChild<QComboBox*>("new-document-family");
        family->setCurrentIndex(family->findData(0x22100000u));
        accept(d);
    });
    command(window,"FILE_NEW_CEL");
    const auto drawing=window.active_canvas()->document;
    const auto& layer=drawing->data.layers.front();
    check(drawing->data.dga&&layer.family==0x22100000u&&layer.planes.size()==4&&layer.current_plane==3,
        "Stylos New Drawing creates three trace planes followed by the active main line");
    const std::array<std::uint64_t,4> colors{0xffffffff00000000ull,0xffff0000ffff0000ull,
        0xffff00000000ffffull,0xffff000000000000ull};
    for(std::size_t i=0;i<colors.size();++i){
        const auto& plane=layer.planes[i];
        check(plane.family==(i==3?0x21210001u:0x21220001u)&&plane.common.color==colors[i]
            &&plane.common.flags[2]==(i==3)&&plane.common.flags[4]==1
            &&plane.common.resolution==16*layer.common.resolution,"Stylos plane order, color and active marker");
    }
    const auto drawing_path=paintman::native_path(temp.filePath("drawing.dga"));
    drawing->save(drawing_path);
    const auto reopened=retas::decode_cel(retas::read_file(drawing_path));
    check(reopened.dga&&reopened.layers.front().current_plane==3
        &&retas::decode_vector_line_archive(reopened.layers.front()).lines.empty(),
        "New Drawing saves and reopens as CDGA with an empty line pool");
    auto* drawing_canvas=window.active_canvas();
    QAction* pen_action=nullptr;
    for(auto* action:window.findChildren<QAction*>())if(action->data().toString()=="PEN ")pen_action=action;
    check(pen_action&&pen_action->isEnabled(),"Stylos pen is selectable in the drawing palette");
    pen_action->trigger();
    check(drawing_canvas->tool=="PEN ","pen is routed to the active drawing canvas");
    auto* magnet=window.findChild<QCheckBox*>("stylos-pen-magnet");
    check(magnet&&!magnet->isChecked(),"new pen preset starts with magnet disabled");
    command(window,"SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON");
    check(magnet->isChecked(),"Stylos magnet shortcut updates the current pen preset");
    command(window,"SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON");
    {
        auto* bank=window.findChild<QComboBox*>("stylos-pen-profile");
        check(bank&&bank->currentIndex()==0,"initial pen bank");
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_SET");
        check(bank->currentIndex()==1,"menu cycles the active pen bank");
        drawing_canvas->setFocus();drain();
        for(int expected:{2,0}){
            QKeyEvent x(QEvent::KeyPress,Qt::Key_X,Qt::NoModifier,"x");
            QApplication::sendEvent(drawing_canvas,&x);
            check(bank->currentIndex()==expected,"repeating the pen key cycles through three presets");
        }
        command(window,"SHORTCUT_TOOLOPTION_CHANGE_SET");
        const auto before=paintman::current_stylos_pen_settings();
        for(auto id:{"SHORTCUT_TOOLOPTION_TOGGLE_INON","SHORTCUT_TOOLOPTION_TOGGLE_OUTON",
            "SHORTCUT_TOOLOPTION_TOGGLE_SAMPLINGON","SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON",
            "SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON","SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER"})command(window,id);
        const auto after=paintman::current_stylos_pen_settings();
        check(after.in_on!=before.in_on&&after.out_on!=before.out_on&&after.sampling!=before.sampling&&
            after.magnet!=before.magnet&&after.pressure!=before.pressure&&after.sharpen_corner!=before.sharpen_corner,
            "six pen menu toggles update the selected preset");
        auto* units=window.findChild<QComboBox*>("stylos-pen-units");const int old_units=units->currentIndex();
        units->setCurrentIndex(0);command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
        check(paintman::current_stylos_pen_settings().width_px==before.width_px+1,"pixel pen command increments by one");
        units->setCurrentIndex(1);command(window,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE");
        check(std::abs(paintman::current_stylos_pen_settings().width_mm-(before.width_mm-.01))<1e-8,
            "metric pen command decrements by one hundredth");
        units->setCurrentIndex(old_units);bank->setCurrentIndex(0);
    }
    drawing_canvas->set_view_transform(1,{});
    QString pen_error;drawing_canvas->error=[&](const QString& message){pen_error=message;};
    const auto mouse_pen=[&](QEvent::Type type,QPointF at){
        const auto p=drawing_canvas->document_to_viewport().map(at);
        QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
            type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(drawing_canvas,&event);
    };
    const auto clean_display=drawing_canvas->display_cache().copy();
    const auto unchanged_generation=drawing->state_generation();
    mouse_pen(QEvent::MouseButtonPress,{5,20});
    mouse_pen(QEvent::MouseMove,{10,20});
    check(drawing_canvas->display_cache()==clean_display,"press and priming movement do not draw a dot");
    for(int x:{14,18,22,26,30})mouse_pen(QEvent::MouseMove,{double(x),20});
    if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
    check(drawing_canvas->display_cache()!=clean_display&&drawing->state_generation()==unchanged_generation,
        "held pen displays the raw/fitted stroke before committing artwork");
    const auto held_pen=drawing->attached_temporary_layers();
    check(held_pen&&held_pen->vector_main_bitmap&&!held_pen->vector_main_bitmap->tiles.empty()&&
          held_pen->vector&&retas::decode_vector_line_archive(*held_pen->vector).lines.size()==3,
        "held pen publishes all three temporary lines and the independent main bitmap");
    drawing_canvas->cancel_gesture();
    check(drawing_canvas->display_cache()==clean_display&&drawing->state_generation()==unchanged_generation,
        "cancelling clears the temporary drawing without adding history");
    mouse_pen(QEvent::MouseButtonPress,{8,8});
    mouse_pen(QEvent::MouseMove,{12,8});
    check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.empty(),"pen motion only previews");
    mouse_pen(QEvent::MouseButtonRelease,{24,8});
    if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
    check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==1&&drawing->can_undo(),
        "one mouse release appends one persistent line");
    command(window,"EDIT_UNDO");
    check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.empty(),"drawing Undo removes the new line");
    command(window,"EDIT_REDO");
    {
        QAction* push=nullptr;
        for(auto* action:window.findChildren<QAction*>())if(action->data().toString()=="LPUS")push=action;
        check(push&&push->isEnabled(),"Line Push palette action is available");
        drawing_canvas->setFocus();drain();
        for(const char* expected:{"JINT","LSMT","LVOL","LPUS","JINT"}){
            QKeyEvent key(QEvent::KeyPress,Qt::Key_J,Qt::NoModifier,"j");
            QApplication::sendEvent(drawing_canvas,&key);
            check(drawing_canvas->tool==expected,"the drawing J shortcut follows the four Stylos tools and wraps");
        }
        push->trigger();
        auto* mode=window.findChild<QComboBox*>("extended-LinePushType-4");
        auto* strength=window.findChild<QSpinBox*>("extended-PushPower-4");
        check(mode&&strength&&drawing_canvas->tool=="LPUS","Line Push opens its settings and canvas route");
        mode->setCurrentIndex(3);
        check(!strength->isEnabled()&&drawing_canvas->line_push_settings.mode==retas::LinePushMode::Translate,
              "translate disables strength and reaches the canvas");
        const auto original=drawing_canvas->display_cache().copy();
        const auto geometry=drawing->data.layers[0].specific;
        mouse_pen(QEvent::MouseButtonPress,{16,8});mouse_pen(QEvent::MouseMove,{16,18});
        check(drawing_canvas->display_cache()!=original&&drawing->data.layers[0].specific==geometry,
              "held Line Push renders private geometry");
        drawing_canvas->cancel_gesture();
        check(drawing_canvas->display_cache()==original,"cancel restores pixels after Line Push");
        mouse_pen(QEvent::MouseButtonPress,{16,8});
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(drawing_canvas,&escape);
        mouse_pen(QEvent::MouseMove,{16,18});mouse_pen(QEvent::MouseButtonRelease,{16,18});
        if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
        check(drawing->data.layers[0].specific!=geometry,"release publishes Line Push geometry");
        command(window,"EDIT_UNDO");
        check(drawing->data.layers[0].specific==geometry&&drawing_canvas->display_cache()==original,
              "undo restores the previous pen drawing and its display");
    }
    {
        auto scaled=std::make_shared<retas::Document>(drawing->data);
        auto& owner=scaled->data.layers[0];
        owner.common.x=10;owner.common.y=-8;
        owner.common.resolution=144;scaled->data.base.dpi=72;
        for(auto& plane:owner.planes){plane.common.resolution=2304;plane.common.x=7;plane.common.y=3;}
        paintman::Canvas c(scaled);c.resize(240,240);c.set_view_transform(1,{});
        c.set_selection_view_orientation(45);
        c.tool="LPUS";c.line_push_settings.mode=retas::LinePushMode::Translate;c.line_push_settings.area_px=20;
        QString issue;c.error=[&](QString s){issue=s;};
        const auto view=c.document_to_viewport();
        const auto sign=view.m12()>0?1.:-1.;
        const auto origin=view.map(QPointF{});
        const auto send=[&](QEvent::Type kind,QPointF delta){
            const auto p=origin+delta;
            QMouseEvent e(kind,p,p,p,Qt::LeftButton,kind==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&c,&e);
        };
        const auto before=retas::decode_vector_line_archive(owner).vertices.front().value;
        send(QEvent::MouseButtonPress,{17,sign*18});
        send(QEvent::MouseButtonRelease,{17,sign*19});
        if(!issue.isEmpty())throw std::runtime_error(issue.toStdString());
        const auto after=retas::decode_vector_line_archive(scaled->data.layers[0]).vertices.front().value;
        check(after.x-before.x==12,"LPUS uses the native rotated inverse and child/owner DPI before truncation");
    }
    QAction* eraser=nullptr;
    for(auto* action:window.findChildren<QAction*>())if(action->data().toString()=="ERAS")eraser=action;
    check(eraser&&eraser->isEnabled(),"eraser palette action exists on the drawing");
    eraser->trigger();drawing_canvas->eraser_tool_settings.vector_eraser_type=1;
    drawing_canvas->eraser_tool_settings.width_px=5;drawing_canvas->fill_settings.use_mm_for_tools=0;
    const auto ink_display=drawing_canvas->display_cache().copy();
    const auto before_eraser=drawing->state_generation();
    mouse_pen(QEvent::MouseButtonPress,{8,8});
    for(int x:{10,12,14,16,18,20,22,24})mouse_pen(QEvent::MouseMove,{double(x),8});
    if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
    check(drawing_canvas->display_cache()!=ink_display&&drawing->state_generation()==before_eraser,
        "held eraser previews the swept mask while the stored stroke remains intact");
    drawing_canvas->cancel_gesture();
    check(drawing_canvas->display_cache()==ink_display,"cancel restores all pixels under the held eraser");
    const auto flushed=drawing->attached_temporary_layers();
    check(flushed&&flushed->vector&&!flushed->vector_main_bitmap&&retas::decode_vector_line_archive(*flushed->vector).lines.empty(),
        "eraser cancellation flushes the main bitmap and temporary lines");
    check(held_pen->vector_main_bitmap&&!held_pen->vector_main_bitmap->tiles.empty(),"previous held snapshots retain their own bitmap");
    mouse_pen(QEvent::MouseButtonPress,{18,8});
    check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==1,"eraser press leaves the live line in place");
    for(auto code:{Qt::Key_Escape,Qt::Key_J}){
        QKeyEvent held(QEvent::KeyPress,code,Qt::NoModifier,code==Qt::Key_J?QStringLiteral("j"):QString());
        QApplication::sendEvent(drawing_canvas,&held);
    }
    check(drawing_canvas->tool=="ERAS"&&!drawing_canvas->document_handoff_ready(),
        "Escape and the tool shortcut leave a held drawing eraser active");
    mouse_pen(QEvent::MouseButtonRelease,{18,8});
    if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
    check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.empty(),"eraser release removes the hit line");
    command(window,"EDIT_UNDO");check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==1,
        "vector eraser Undo recovers the line through the production canvas");
    {
        pen_action->trigger();
        paintman::PreferenceSettings store;const auto old_set=store.value("Tool/EraserTool/CurrentSet",0);
        store.setValue("Tool/EraserTool/CurrentSet",1);
        store.setValue("Tool/EraserTool/VecEraserType-1",1);
        store.setValue("Tool/EraserTool/PenWidthPx-1",12);
        // The inactive panel can still hold an earlier profile on a fresh canvas.
        drawing_canvas->eraser_tool_settings.vector_eraser_type=99;
        QPointingDevice inverted("Stylus eraser",3,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Eraser,
            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        QPointingDevice nib("Stylus nib",4,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto packet=[&](QEvent::Type type,const QPointingDevice& device,QPointF local){
            const auto p=drawing_canvas->document_to_viewport().map(local);
            QTabletEvent e(type,&device,p,p,type==QEvent::TabletRelease?0.:1.,0,0,0,0,0,Qt::NoModifier,
                type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            QApplication::sendEvent(drawing_canvas,&e);
        };
        packet(QEvent::TabletPress,inverted,{18,8});packet(QEvent::TabletRelease,inverted,{18,8});
        check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.empty(),"inverted tablet tip erases while Pen is selected");
        packet(QEvent::TabletPress,nib,{8,8});packet(QEvent::TabletMove,nib,{16,8});packet(QEvent::TabletRelease,nib,{28,8});
        check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==1&&drawing_canvas->tool=="PEN ",
            "turning the tablet nib back resumes Pen");
        command(window,"EDIT_UNDO");command(window,"EDIT_UNDO");store.setValue("Tool/EraserTool/CurrentSet",old_set);eraser->trigger();
    }
    {
        pen_action->trigger();drawing_canvas->fill_settings.undo_time_seconds=1.5;
        const auto initial=retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size();
        const auto stroke=[&](int y){mouse_pen(QEvent::MouseButtonPress,{8.,double(y)});
            mouse_pen(QEvent::MouseMove,{16.,double(y)});mouse_pen(QEvent::MouseButtonRelease,{28.,double(y)});};
        stroke(30);
        auto* tree=window.findChild<QTreeWidget*>("layer-plane-tree");check(tree!=nullptr,"layer activation tree");
        const int home=drawing->data.layers[0].current_plane;
        const auto activate=[&](int plane){
            QTreeWidgetItemIterator item(tree);
            for(;*item;++item)if((*item)->data(0,Qt::UserRole).toInt()==0&&(*item)->data(0,Qt::UserRole+1).toInt()==plane){
                tree->setCurrentItem(*item);break;
            }
            check(drawing->data.layers[0].current_plane==plane,"activate a visible stroke target");
        };
        activate(home==0?1:0);activate(home);stroke(36);
        command(window,"EDIT_UNDO");check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==initial+1,
            "returning to the original plane starts an independent pen undo group");
        command(window,"EDIT_UNDO");drawing_canvas->fill_settings.undo_time_seconds=.2;eraser->trigger();
    }
    enum class PenGap { Immediate, Timeout, Deactivate, Escape };
    for(const auto gap:{PenGap::Immediate,PenGap::Timeout,PenGap::Deactivate,PenGap::Escape}){
        auto paper=retas::make_document(64,64,32,144);paper.dga=true;
        paper.layers={retas::make_stylos_vector_drawing_layer(paper.base,retas::default_application_preferences())};
        auto doc=std::make_shared<retas::Document>(std::move(paper));
        paintman::Canvas c(doc);c.resize(240,240);c.set_view_transform(1,{});c.tool="PEN ";c.fill_settings.undo_time_seconds=.05;
        const auto send=[&](QEvent::Type type,int x,int y){
            const auto p=c.document_to_viewport().map(QPointF(x,y));
            QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&c,&e);
        };
        const auto draw=[&](int y){
            send(QEvent::MouseButtonPress,10,y);send(QEvent::MouseMove,15,y);send(QEvent::MouseButtonRelease,24,y);
        };
        if(gap==PenGap::Immediate){
            QString rejected;c.error=[&](QString msg){rejected=msg;};
            const auto before=doc->attached_temporary_layers();const auto generation=doc->attached_temporary_generation();
            c.fill_settings.undo_time_seconds=-1;draw(12);
            check(!rejected.isEmpty()&&!doc->can_undo()&&doc->attached_temporary_layers()==before&&
                doc->attached_temporary_generation()==generation,"invalid pen delay leaves the attachment and history intact");
            c.error={};c.fill_settings.undo_time_seconds=.05;
        }
        draw(12);
        if(gap==PenGap::Deactivate||gap==PenGap::Escape){
            send(QEvent::MouseButtonPress,10,18);send(QEvent::MouseMove,15,18);
            if(gap==PenGap::Escape){
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(&c,&escape);
                send(QEvent::MouseMove,20,18);
            }else{
                QEvent deactivate(QEvent::WindowDeactivate);QApplication::sendEvent(&c,&deactivate);
            }
            send(QEvent::MouseButtonRelease,24,18);
        }
        const bool separate=gap==PenGap::Timeout||gap==PenGap::Deactivate;
        if(separate){QEventLoop idle;QTimer::singleShot(120,&idle,&QEventLoop::quit);idle.exec();}
        draw(24);doc->undo();
        check(retas::decode_vector_line_archive(doc->data.layers[0]).lines.size()==(separate?1u:0u)&&
              doc->can_undo()==separate,"pen idle timeout and gesture cancellation finish the previous group");
        doc->redo();check(retas::decode_vector_line_archive(doc->data.layers[0]).lines.size()==(gap==PenGap::Escape?3u:2u),
            "one redo recovers the last pen group");
    }
    drawing_primitive_angles();
    for(bool vector_marked:{true,false}){
        auto mixed=std::make_shared<retas::Document>(drawing->data);
        auto& owner=mixed->data.layers.at(0);
        for(auto& plane:owner.planes)plane.common.flags[2]=0;
        auto& main=owner.planes.at(owner.current_plane);main.common.flags[2]=vector_marked;main.common.flags[1]=vector_marked;
        auto detail=retas::make_plane(owner,0x11240001,{},0xffff00000000ffffull);
        detail.common.flags[2]=1;detail.raster->tiles[{0,0}]=std::make_shared<retas::Bytes>(8192,255);
        owner.planes.push_back(std::move(detail));
        paintman::Canvas c(mixed);c.resize(240,240);c.set_view_transform(1,{});c.tool="ERAS";
        c.eraser_tool_settings.width_px=6;c.eraser_tool_settings.width_mm=1;c.eraser_tool_settings.vector_eraser_type=1;
        QString failure;c.error=[&](QString msg){failure=msg;};
        const auto color_before=c.display_cache().pixelColor(18,8);
        check(color_before.red()>color_before.green(),"mixed drawing displays its topmost red detail");
        const auto at=c.document_to_viewport().map(QPointF(18,8));
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent e(type,at,at,at,Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(&c,&e);
        }
        if(!failure.isEmpty())throw std::runtime_error(failure.toStdString());
        check(!mixed->data.layers[0].planes.back().raster->pixel(18*8,8*8).a&&mixed->can_undo(),
            "canvas erases the marked detail while a vector child is current");
        check(c.display_cache().pixelColor(18,8)!=color_before,"detail erasure updates the displayed page");
        mixed->undo();check(mixed->data.layers[0].planes.back().raster->pixel(18*8,8*8).a!=0,
            "canvas detail undo restores raster ink");
    }
    {
        auto rejected=std::make_shared<retas::Document>(drawing->data);
        paintman::Canvas c(rejected);c.resize(240,240);c.set_view_transform(1,{});c.tool="ERAS";
        c.eraser_tool_settings.vector_eraser_type=99;
        QString failure;c.error=[&](QString message){failure=message;};
        const auto event=[&](QEvent::Type type,int x){
            const auto point=c.document_to_viewport().map(QPointF(x,8));
            QMouseEvent e(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&c,&e);
        };
        event(QEvent::MouseButtonPress,18);
        for(int x:{20,23,26,29,32})event(QEvent::MouseMove,x);
        check(rejected->attached_temporary_layers()->vector_main_bitmap!=nullptr,"eraser has a held bitmap before rejected release");
        event(QEvent::MouseButtonRelease,32);
        check(!failure.isEmpty()&&!rejected->can_undo()&&!rejected->attached_temporary_layers()->vector_main_bitmap,
            "rejected eraser release clears its transient bitmap without changing artwork");
    }
    auto* modes=window.findChild<QComboBox*>("eraser-vector-type");
    check(modes,"canvas eraser exposes all three native modes");
    for(int mode:{0,2}){
        modes->setCurrentIndex(modes->findData(mode));
        drawing_canvas->eraser_tool_settings.width_px=5;
        drawing_canvas->eraser_tool_settings.width_mm=0.5;
        const auto before=drawing->state_generation();
        mouse_pen(QEvent::MouseButtonPress,{18,8});
        mouse_pen(QEvent::MouseMove,{18,9});
        check(drawing->state_generation()==before,"eraser drag only previews");
        mouse_pen(QEvent::MouseButtonRelease,{18,8});
        if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
        check(drawing->state_generation()>before&&drawing->can_undo(),"point and trim release through their palette modes");
        command(window,"EDIT_UNDO");
        check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==1,"undo recovers the original stroke");
    }
    {
        paintman::PreferenceSettings settings;
        settings.setValue("Tool/PenTool/SamplingOn-0",1);
        settings.setValue("Tool/PenTool/SamplingLevel-0",4);
        const auto replay_mouse=[&](int delivery){
            auto doc=std::make_shared<retas::Document>(drawing->data);
            paintman::Canvas c(doc);c.resize(240,240);c.tool="PEN ";c.set_view_transform(1,{});
            QString failure;c.error=[&](QString msg){failure=msg;};
            const auto send=[&](QEvent::Type type,QPointF xy){
                const QPointF pos=c.document_to_viewport().map(xy);
                QMouseEvent e(type,pos,pos,pos,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(&c,&e);
            };
            const std::array<QPointF,7> path{{{9,29},{13,30},{17,28},{21,31},{25,27},{29,33},{33,35}}};
            send(QEvent::MouseButtonPress,path.front());
            for(std::size_t i=0;i<path.size();++i){
                if(i)send(QEvent::MouseMove,path[i]);
                for(int n=0;n<6;++n){
                    if(delivery==1)QCoreApplication::processEvents();
                    if(delivery==2)send(QEvent::MouseMove,path[i]);
                }
            }
            send(QEvent::MouseButtonRelease,path.back());
            check(failure.isEmpty()&&doc->can_undo(),"mouse hold replay commits");
            return doc->data.layers[0].specific;
        };
        const auto settled=replay_mouse(1);
        check(settled==replay_mouse(2)&&settled!=replay_mouse(0),
            "a held mouse fills the five-sample mean with its last position");
    }
    {
        auto different_dpi=retas::make_document(64,64,32,72).layers.front();
        different_dpi.planes.front().raster->set_pixel(1,1,retas::Pixel::rgba8(47,99,130));
        drawing->data.layers.push_back(std::move(different_dpi));
        drawing_canvas->refresh();pen_action->trigger();
        const auto before=retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size();
        mouse_pen(QEvent::MouseButtonPress,{8,22});
        for(int x:{12,16,20,24,28,32})mouse_pen(QEvent::MouseMove,{double(x),22});
        mouse_pen(QEvent::MouseButtonRelease,{36,22});
        if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
        check(retas::decode_vector_line_archive(drawing->data.layers[0]).lines.size()==before+1,
            "a readable-format sibling preserves an otherwise valid held pen release");
    }
    {
        paintman::PreferenceSettings().setValue("Tool/PenTool/PressureOn-0",1);
        QPointingDevice pen("Stylos test pen",2,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
#ifdef Q_OS_MACOS
        const auto replay=[&](int kind){
            auto doc=std::make_shared<retas::Document>(drawing->data);
            paintman::Canvas c(doc);c.resize(240,240);c.tool="PEN ";c.set_view_transform(1,{});
            QString error;c.error=[&](QString text){error=text;};
            const auto send=[&](QEvent::Type type,int x,double pressure){
                const auto at=c.document_to_viewport().map(QPointF(x,36));
                QTabletEvent e(type,&pen,at,at,pressure,0,0,0,0,0,Qt::NoModifier,
                    type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
                QApplication::sendEvent(&c,&e);
            };
            send(QEvent::TabletPress,10,.25);send(QEvent::TabletMove,14,.5);send(QEvent::TabletMove,18,.75);
            if(kind==1)QMetaObject::invokeMethod(QAbstractEventDispatcher::instance(),"aboutToBlock",Qt::DirectConnection);
            if(kind==2)send(QEvent::TabletMove,18,.75);
            send(QEvent::TabletMove,22,1);send(QEvent::TabletMove,29,.4);send(QEvent::TabletRelease,32,0);
            check(error.isEmpty()&&doc->can_undo(),"controlled tablet replay publishes a stroke");
            return doc->data.layers[0].specific;
        };
        const auto polled=replay(1);
        check(polled==replay(2)&&polled!=replay(0),"one Mac input poll reuses the last delivered tablet packet");
#endif
        const std::array<int,7> pressures{16,25,51,211,175,220,0};
        for(std::size_t i=0;i<pressures.size();++i){
            const auto type=i==0?QEvent::TabletPress:i+1==pressures.size()?QEvent::TabletRelease:QEvent::TabletMove;
            const auto point=drawing_canvas->document_to_viewport().map(QPointF(8+2*int(i),30));
            QTabletEvent event(type,&pen,point,point,(pressures[i]+.25)/255,0,0,0,0,0,Qt::NoModifier,
                type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            QApplication::sendEvent(drawing_canvas,&event);
        }
        if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
        const auto graph=retas::decode_vector_line_archive(drawing->data.layers.front());
#ifdef Q_OS_MACOS
        constexpr unsigned expected=0x3e8019b4;
#else
        constexpr unsigned expected=0x3e8019b3;
#endif
        check(std::ranges::any_of(graph.scales,[](const auto& r){return r.value.scale_bits==expected;}),
            "tablet press is dispatched twice before the platform mean of mapped samples 211,51,25,16,16 is stored");
    }
    {
        drawing->guide=retas::make_guide(drawing->data.base.dpi);
        drawing->guide.records={{{40,0,drawing->data.base.dpi},0,0}};
        drawing_canvas->set_guide_visible(true);
        drawing_canvas->set_snap_settings({true,false,false});
        mouse_pen(QEvent::MouseButtonPress,{8,38});
        for(int x:{12,16,20,24,28})mouse_pen(QEvent::MouseMove,{double(x),38});
        mouse_pen(QEvent::MouseButtonRelease,{32,38});
        if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
        auto& drawn=drawing->data.layers.front();
        const auto geometry=retas::decode_vector_line_geometry(drawn,std::size_t(drawn.current_plane));
        check(!geometry.strokes.empty()&&!geometry.strokes.back().spans.empty()&&
            std::ranges::all_of(geometry.strokes.back().spans,[](const auto& s){return s.start.y==640&&s.end.y==640;}),
            "canvas PEN commits the displayed guide in owner raw coordinates");
        const auto before=geometry.strokes.size();
        eraser->trigger();
        auto* units=window.findChild<QComboBox*>("eraser-units");
        auto* width=window.findChild<QSpinBox*>("eraser-width-px");
        auto* shape=window.findChild<QComboBox*>("eraser-pattern");
        auto* variable=window.findChild<QCheckBox*>("eraser-pressure");
        check(units&&width&&shape&&variable,"eraser controls are available");
        units->setCurrentIndex(0);width->setValue(1);shape->setCurrentIndex(shape->findData(1));
        variable->setChecked(false);modes->setCurrentIndex(modes->findData(1));
        const auto erase=[&]{
            mouse_pen(QEvent::MouseButtonPress,{8,35});
            for(int x:{12,16,20,24,28})mouse_pen(QEvent::MouseMove,{double(x),35});
            mouse_pen(QEvent::MouseButtonRelease,{32,35});
            if(!pen_error.isEmpty())throw std::runtime_error(pen_error.toStdString());
            return retas::decode_vector_line_archive(drawing->data.layers.front()).lines.size();
        };
        drawing_canvas->set_snap_settings({});
        const auto free=erase();
        drawing_canvas->set_snap_settings({true,false,false});
        const auto guided_count=erase();
        if(free!=before||guided_count+1!=before)
            throw std::runtime_error("guided whole-line eraser counts before/free/guided "+
                std::to_string(before)+"/"+std::to_string(free)+"/"+std::to_string(guided_count));
        command(window,"EDIT_UNDO");
        check(retas::decode_vector_line_archive(drawing->data.layers.front()).lines.size()==before,
            "undo restores the line erased along the guide");
    }
    drawing_canvas->error={};
    cache_handoff();std::cout<<checks<<" layer/plane UI checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<" after "<<checks<<" checks\n";return 1;}}
