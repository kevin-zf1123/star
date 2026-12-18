#include "retas/layer_plane.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/document/raster_history.hpp"
#include "main_window.hpp"
#include "panels/layer_tree.hpp"
#include "sidebar_workspace.hpp"
#include "platform_paths.hpp"
#include "retas/floating.hpp"
#include "retas/legacy_text.hpp"
#include <QAction>
#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QMessageBox>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QEventLoop>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLabel>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPointer>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
bool same_payload_layers(const std::shared_ptr<const std::vector<retas::Layer>>& a,const std::shared_ptr<const std::vector<retas::Layer>>& b){if(!a||!b)return a==b;retas::DocumentData left,right;left.layers=*a;right.layers=*b;return retas::modal_detail::data_same(left,right)&&retas::raster_history_detail::same_identity_layout(left,right);}

void mouse(QWidget* widget,QEvent::Type type,QPointF point){
    QMouseEvent event(type,point,widget->mapToGlobal(point.toPoint()),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(widget,&event);
}
QTreeWidgetItem* row(paintman::LayerTree* tree,int layer,int plane=-1){
    for(int i=0;i<tree->topLevelItemCount();++i){
        auto* item=tree->topLevelItem(i);if(item->data(0,Qt::UserRole).toInt()!=layer)continue;
        if(plane<0)return item;
        for(int j=0;j<item->childCount();++j)if(item->child(j)->data(0,Qt::UserRole+1).toInt()==plane)return item->child(j);
    }
    throw std::runtime_error("missing fixture row");
}
QPoint cell(paintman::LayerTree* tree,int layer,int plane,int column){
    auto* item=row(tree,layer,plane);tree->scrollToItem(item);
    return {tree->columnViewportPosition(column)+tree->columnWidth(column)/2,tree->visualItemRect(item).center().y()};
}
void click(paintman::LayerTree* tree,int layer,int plane,int column){
    const auto point=cell(tree,layer,plane,column);
    mouse(tree->viewport(),QEvent::MouseButtonPress,point);mouse(tree->viewport(),QEvent::MouseButtonRelease,point);drain();
}
std::vector<int> selected(const retas::DocumentData& data){
    std::vector<int> result;for(int i=0;i<int(data.layers.size());++i)if(data.layers[i].common.flags[2])result.push_back(i);return result;
}
std::vector<int> selection_state(const retas::DocumentData& data){
    std::vector<int> result{data.current_layer};
    for(const auto& layer:data.layers){
        result.push_back(layer.common.flags[2]);result.push_back(layer.current_plane);
        for(const auto& plane:layer.planes)result.push_back(plane.common.flags[2]);
    }
    return result;
}
void command(paintman::MainWindow& window,const char* id){
    auto* action=window.findChild<QAction*>(id);check(action&&action->isEnabled(),"public fixture command is available");
    if(std::string_view(id)=="CEL_LAYER_NEW")QTimer::singleShot(0,[]{
        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!dialog)return;
        if(auto* family=dialog->findChild<QComboBox*>("element-family"))family->setCurrentIndex(family->findData(0x10000100u));
        dialog->accept();
    });
    QString unexpected_error;QTimer errors;QObject::connect(&errors,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* message=qobject_cast<QMessageBox*>(top);message&&message->isVisible()&&(message->icon()==QMessageBox::Critical||message->icon()==QMessageBox::Warning)){unexpected_error=message->text();message->accept();}});errors.start(10);
    action->trigger();errors.stop();drain();if(!unexpected_error.isEmpty())throw std::runtime_error(std::string(id)+": "+unexpected_error.toStdString());
}
void plane_delete_ui(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    const auto count=owner->data.layers[0].planes.size();owner->data.layers[0].planes[0].raster->set_pixel(1,1,retas::Pixel::rgba8(255,0,0));
    owner->set_region_selection(retas::full_selection(owner->data.base.width(),owner->data.base.height()));owner->data.layers[0].common.flags[2]=1;
    owner->data.layers[0].planes[0].common.flags[2]=1;owner->data.layers[0].planes[1].common.flags[2]=0;owner->begin_floating_selection_move("capture");canvas->refresh();drain();
    const auto captured=*owner->floating_selection();retas::DocumentData payload_snapshot;payload_snapshot.layers=*captured.layers;
    const auto restored_payload=[&]{if(!owner->floating_selection())return false;const auto& restored=*owner->floating_selection();auto actual=payload_snapshot;actual.layers=*restored.layers;if(!retas::modal_detail::data_same(payload_snapshot,actual)||!retas::raster_history_detail::same_identity_layout(payload_snapshot,actual)||restored.kind!=captured.kind||restored.delta!=captured.delta||restored.tight_bounds!=captured.tight_bounds||restored.target!=captured.target||restored.same_document_source!=captured.same_document_source||restored.capture_frame!=retas::Rect{}||bool(restored.sources)!=bool(captured.sources))return false;if(restored.sources){if(restored.sources->size()!=captured.sources->size())return false;for(std::size_t i=0;i<restored.sources->size();++i)if((*restored.sources)[i].layer!=(*captured.sources)[i].layer||(*restored.sources)[i].planes!=(*captured.sources)[i].planes)return false;}return true;};
    command(window,"CEL_PLANE_DELETE");
    check(owner->data.layers[0].planes.size()==count-1&&!owner->has_floating_selection(),"public plane Delete settles and removes in one group");
    command(window,"EDIT_UNDO");check(owner->data.layers[0].planes.size()==count,"one public Undo restores deleted plane count");check(owner->has_floating_selection(),"one public Undo restores floating selection presence");check(restored_payload(),"one public Undo restores complete frozen payload bytes, object identities and source bindings");
    command(window,"EDIT_REDO");check(owner->data.layers[0].planes.size()==count-1&&!owner->has_floating_selection(),"one public Redo reapplies both grouped children");
    command(window,"EDIT_UNDO");check(restored_payload(),"repeated Redo/Undo retains full floating payload semantics");owner->finalize_floating_selection();owner->data.layers[0].planes[0].family=0x11110002;canvas->refresh();drain();
    check(!window.findChild<QAction*>("CEL_PLANE_DELETE")->isEnabled(),"native protected current plane disables Delete menu");
}
void plane_copy_ui(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* copy=window.findChild<QAction*>("CEL_PLANE_COPY");check(copy&&!copy->isEnabled(),"native generic layer disables plane-copy menu");
    owner->data.layers[0].family=0x10020000;canvas->refresh();drain();
    const auto name=owner->data.layers[0].planes[0].common.name;const auto count=owner->data.layers[0].planes.size();
    owner->data.layers[0].planes[0].raster->set_pixel(1,1,retas::Pixel::rgba8(255,0,0));owner->set_region_selection(retas::full_selection(owner->data.base.width(),owner->data.base.height()));
    owner->data.layers[0].common.flags[2]=1;owner->data.layers[0].planes[0].common.flags[2]=1;owner->begin_floating_selection_move("capture");canvas->refresh();drain();
    const auto floating=owner->floating_selection();command(window,"CEL_PLANE_COPY");
    auto expected=name;const auto suffix=retas::encode_cp936("的拷贝");expected.insert(expected.end(),suffix.begin(),suffix.end());
    check(owner->data.layers[0].planes.size()==count+1&&owner->data.layers[0].planes.back().common.name==expected&&owner->floating_selection()==floating,"public plane copy appends a localized live-remainder copy without settling floating pixels");
    command(window,"EDIT_UNDO");check(owner->data.layers[0].planes.size()==count&&owner->data.layers[0].current_plane==int(count)-1&&owner->floating_selection()==floating,"public plane copy Undo repairs current while preserving the floater");
    command(window,"EDIT_REDO");check(owner->data.layers[0].current_plane==int(count)&&owner->floating_selection()==floating,"public plane copy Redo restores its retained node");
}
void exact_save_menu(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* exact=window.findChild<QAction*>("EXACT_SAVE");check(exact&&exact->isEnabled(),"loaded unchanged document enables raw-copy menu");
    auto p=owner->layer_properties(0);p.opacity=37;owner->set_layer_properties(0,p,"opacity");owner->save(paintman::native_path(path));canvas->refresh();drain();
    check(exact->isEnabled(),"successful save refreshes raw-copy eligibility");
    command(window,"EDIT_UNDO");check(!owner->modified()&&!exact->isEnabled(),"raw-copy menu disables clean but different property Undo state");
    command(window,"EDIT_REDO");check(exact->isEnabled(),"raw-copy menu recovers on content-matching Redo");
}
void selected_layer_delete_ui(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
    auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
    click(tree,2,-1,paintman::LayerTree::TargetColumn);command(window,"CEL_LAYER_DELETE");
    check(owner->data.layers.size()==1&&owner->data.current_layer==0,"public Delete removes every selected layer and keeps an unselected sibling");
    command(window,"EDIT_UNDO");check(owner->data.layers.size()==3&&owner->data.current_layer==2&&selected(owner->data)==std::vector<int>{2},"public Delete Undo restores the group and activates its final member");
    command(window,"EDIT_REDO");check(owner->data.layers.size()==1,"public Delete Redo removes the group again");
    command(window,"EDIT_UNDO");click(tree,1,-1,paintman::LayerTree::EyeColumn);command(window,"CEL_LAYER_DELETEINVISIBLE");
    check(owner->data.layers.size()==2,"public Delete Invisible removes the hidden sibling rather than the selected layer");
    command(window,"EDIT_UNDO");check(owner->data.layers.size()==3&&owner->data.current_layer==1&&owner->data.layers[1].common.flags[1],"public hidden deletion Undo restores and reveals the original layer");
}
void adjust_properties_ui(const QString& path){
    for(int scenario=0;scenario<4;++scenario){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto& plane=*owner->data.active_plane();plane.family=0x40000010;plane.raster.reset();plane.specific={0,0,0,4,0,0,0,2,0x12,0x34,0x81};
        if(scenario==2)plane.specific={0,0,0,1};if(scenario==3)plane.specific={0xde,0xad,0xbe,0xef,0,0,0,0};
        const auto specific=plane.specific;const auto name=plane.common.name;window.active_canvas()->refresh();drain();
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("plane-properties-dialog");check(dialog,"Adjust property dialog opens without raster payload");
            const auto* type=dialog->findChild<QLabel*>("plane-property-adjust-type");check(type&&type->text()==(scenario==2?"无法读取":scenario==3?"外部用(不可编辑)":"色调曲线"),"Adjust property displays its bounded archive filter discriminator as read-only information");
            dialog->findChild<QLineEdit*>("plane-property-name")->setText("调整平面");if(scenario==1)plane.specific[3]=2;dialog->accept();});
        command(window,"CEL_PLANE_PROPERTY");
        if(scenario==1){check(plane.common.name==name&&!owner->can_undo(),"changing displayed Adjust kind during modal invalidates acceptance");continue;}
        check(plane.common.name==retas::encode_cp936("调整平面")&&plane.specific==specific,"Adjust rename retains filter parameters including unknown or malformed raw data");
        command(window,"EDIT_UNDO");check(plane.common.name==name&&plane.specific==specific,"Adjust rename Undo preserves archived parameters");
    }
    for(auto kind:{0u,1u,2u,4u,8u,0x10u,0x20u,0x40u,0x80u,0x100u,0x200u,0x1000u,0x2000u,0x4000u,0x8000u}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto& plane=*owner->data.active_plane();plane.family=0x40000010;plane.raster.reset();retas::Writer wrapper;wrapper.u32(kind);if(kind)wrapper.section({});plane.specific=wrapper.data;
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("plane-properties-dialog");check(dialog,"Adjust kind label fixture opens");
            check(dialog->findChild<QLabel*>("plane-property-adjust-type")->text()==(kind==1?"亮度/对比度":kind==2?"水平补正":kind==4?"色调曲线":"外部用(不可编辑)"),"native property label table has only three specific names regardless of filter factory coverage");dialog->reject();});
        command(window,"CEL_PLANE_PROPERTY");check(!owner->can_undo()&&plane.specific==wrapper.data,"reading the Adjust label does not publish history or rewrite the helper");
    }

}
void non_raster_properties_ui(const QString& path){
    for(auto family:{0x22100001u,0x40000004u,0x40000002u,0x40000080u,0x40001008u,0x40002008u}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto& plane=*owner->data.active_plane();plane.family=family;plane.raster.reset();plane.specific={0x41,0x52,0x63};
        const auto index=std::size_t(owner->data.layers[0].current_plane);const auto before=owner->plane_properties(0,index);
        window.active_canvas()->refresh();drain();
        auto* action=window.findChild<QAction*>("CEL_PLANE_PROPERTY");check(action&&action->isEnabled(),"non-raster active plane enables the public property command");
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("plane-properties-dialog");check(dialog,"non-raster property modal opens");
            dialog->findChild<QLineEdit*>("plane-property-name")->setText("非光栅平面");dialog->accept();});
        action->trigger();drain();check(owner->plane_properties(0,index).name==retas::encode_cp936("非光栅平面")&&plane.specific==retas::Bytes({0x41,0x52,0x63}),"non-raster UI edits common name without replacing payload");
        command(window,"EDIT_UNDO");check(owner->plane_properties(0,index)==before,"public non-raster rename Undo restores the name");
    }
}
void plane_properties_ui(const QString& path){
    for(int scenario=0;scenario<4;++scenario){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto& node=*owner->data.active_plane();node.family=0x11210001;node.common.flags[4]=1;node.common.color=0x123456789abcdef0ull;
        const auto index=std::size_t(owner->data.layers[0].current_plane);const auto before=owner->plane_properties(0,index);
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("plane-properties-dialog");check(dialog,"public plane property opens its dialog");
            auto* name=dialog->findChild<QLineEdit*>("plane-property-name");auto* r=dialog->findChild<QSpinBox*>("plane-property-r");
            check(r->isVisible()&&r->value()==0xde,"plane color dialog takes high bytes from 64-bit color");
            name->setText("平面测试");r->setValue(42);
            if(scenario==1){dialog->reject();return;}if(scenario==2)owner->data.current_layer=1;if(scenario==3)owner->set_visibility(0,index,false,true);dialog->accept();});
        command(window,"CEL_PLANE_PROPERTY");
        if(scenario){check(owner->plane_properties(0,index)==before&&!owner->can_undo(),"cancelled or stale plane properties do not publish");continue;}
        const auto after=owner->plane_properties(0,index);check(after.name==retas::encode_cp936("平面测试")&&after.color==0xffff56569a9a2a2aull,"plane dialog expands RGB by 257 and forces opaque alpha");
        command(window,"EDIT_UNDO");check(owner->plane_properties(0,index).name==after.name&&owner->plane_properties(0,index).color==before.color&&!owner->can_undo(),"public plane property Undo restores only color");
        command(window,"EDIT_REDO");check(owner->plane_properties(0,index)==after,"public plane property Redo restores edited color");
    }
    for(bool fixed:{false,true}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto& node=*owner->data.active_plane();node.family=0x11110001;node.common.flags[4]=fixed;node.common.color=0x123456789abcdef0ull;
        const auto index=std::size_t(owner->data.layers[0].current_plane);const auto before=owner->plane_properties(0,index);
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("plane-properties-dialog");check(dialog,"hidden-color plane property opens");
            check(!dialog->findChild<QSpinBox*>("plane-property-r")->isVisible(),"non-color family hides the native color control");dialog->accept();});
        command(window,"CEL_PLANE_PROPERTY");check(owner->plane_properties(0,index).color==(fixed?0xffff000000000000ull:before.color),"hidden native control yields opaque black only when the application color guard allows it");
    }
    {
        auto* window=new paintman::MainWindow;window->show();window->open_file(path);drain();const auto owner=window->active_canvas()->document;
        const auto index=std::size_t(owner->data.layers[0].current_plane);const auto before=owner->plane_properties(0,index);
        auto* action=window->findChild<QAction*>("CEL_PLANE_PROPERTY");QTimer::singleShot(0,window,[window]{delete window;});action->trigger();drain();
        check(owner->plane_properties(0,index)==before&&!owner->can_undo(),"destroying plane property owner during modal does not apply stale data");
    }

}
void layer_properties_ui(const QString& path){
    for(int scenario=0;scenario<5;++scenario){
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        const auto before=owner->layer_properties(0);const auto generation=owner->state_generation();
        bool visited=false;
        QTimer::singleShot(0,&window,[&]{
            auto* dialog=window.findChild<QDialog*>("layer-properties-dialog");check(dialog,"public property command opens its dialog");visited=true;
            auto* name=dialog->findChild<QLineEdit*>("layer-property-name");auto* opacity=dialog->findChild<QSpinBox*>("layer-property-opacity");
            auto* mode=dialog->findChild<QCheckBox*>("layer-property-opaque-mode");auto* buttons=dialog->findChild<QDialogButtonBox*>();
            check(name->text()==QString::fromStdString(retas::decode_cp936(before.name))&&opacity->value()==before.opacity,"property dialog starts with current values");
            name->clear();check(!buttons->button(QDialogButtonBox::Ok)->isEnabled(),"empty layer name disables acceptance");
            name->setText("属性测试");opacity->setValue(37);mode->setChecked(true);
            check(!opacity->isEnabled(),"opaque mode disables the numeric opacity input");
            if(scenario==1){dialog->reject();return;}
            if(scenario==2)owner->data.current_layer=1;
            if(scenario==3)owner->data.layers[0].common.flags[2]=0;
            if(scenario==4)owner->set_visibility(0,{},false,true);
            dialog->accept();
        });
        command(window,"CEL_LAYER_PROPERTY");check(visited,"property modal callback ran");
        if(scenario){check(owner->layer_properties(0)==before&&!owner->can_undo(),"cancelled or stale modal does not apply properties or history");continue;}
        const auto applied=owner->layer_properties(0);
        check(applied.name==retas::encode_cp936("属性测试")&&applied.opacity==37&&applied.opacity_mode==2&&owner->state_generation()==generation+1,"public property command writes all fields in one edit");
        auto encoded=retas::decode_cel(retas::encode_cel(owner->data));check(encoded.layers[0].common.name==applied.name&&encoded.layers[0].common.opacity==37&&encoded.layers[0].common.opacity_mode==2,"changed layer properties roundtrip through CEL");
        command(window,"EDIT_UNDO");check(owner->layer_properties(0).opacity_mode==before.opacity_mode&&owner->layer_properties(0).name==applied.name&&owner->layer_properties(0).opacity==37&&!owner->can_undo(),"one public undo restores only the last changed property");
    }
    {
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        owner->data.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(255,0,0));owner->set_region_selection(retas::full_selection(owner->data.base.width(),owner->data.base.height()));
        owner->data.layers[0].common.flags[2]=1;owner->data.active_plane()->common.flags[2]=1;owner->begin_floating_selection_move("capture");canvas->refresh();drain();
        const auto payload=owner->floating_selection();const auto before=owner->layer_properties(0);
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("layer-rename-dialog");check(dialog,"rename uses the safe typed dialog");dialog->findChild<QLineEdit*>("layer-property-name")->setText("重命名");dialog->accept();});
        command(window,"LAYER_RENAME");check(owner->floating_selection()==payload&&owner->layer_properties(0).name==retas::encode_cp936("重命名"),"rename retains pending floating content");
        command(window,"EDIT_UNDO");check(owner->floating_selection()==payload&&owner->layer_properties(0)==before,"rename undo restores only the name and retains pending content");
    }
    for(auto family:{0x10000100u,0x20000100u,0x40000200u,0x40008000u,0x40010000u}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        if(family==0x40000200u){retas::LayerCreateOptions options;options.family=family;owner->data.layers[0]=retas::make_layer(owner->data.base,options);owner->data.layers[0].common.flags[2]=1;}else owner->data.layers[0].family=family;owner->data.layers[0].common.opacity_mode=7;
        QTimer::singleShot(0,&window,[&]{auto* dialog=window.findChild<QDialog*>("layer-properties-dialog");check(dialog,"raw-mode property dialog opens");
            auto* opacity=dialog->findChild<QSpinBox*>("layer-property-opacity");auto* mode=dialog->findChild<QCheckBox*>("layer-property-opaque-mode");
            check(mode->isEnabled()==(family==0x10000100u)&&!mode->isChecked()&&opacity->isVisible()==(family==0x10000100u),"native family gating leaves non-generic checkbox unchecked and hides its numeric field");dialog->accept();});
        command(window,"CEL_LAYER_PROPERTY");check(owner->layer_properties(0).opacity_mode==1,"native property acceptance normalizes unchecked raw mode to one even when disabled");
        command(window,"EDIT_UNDO");check(owner->layer_properties(0).opacity_mode==7,"typed mode history retains raw archive mode for undo");
    }
    {
        auto* window=new paintman::MainWindow;window->show();window->open_file(path);drain();const auto owner=window->active_canvas()->document;const auto before=owner->layer_properties(0);
        QPointer<paintman::MainWindow> alive(window);auto* action=window->findChild<QAction*>("CEL_LAYER_PROPERTY");
        QTimer::singleShot(0,window,[window]{delete window;});action->trigger();drain();
        check(!alive&&owner->layer_properties(0)==before&&!owner->can_undo(),"destroying the window during the property modal does not commit or double delete its controls");
    }
    {
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        command(window,"CEL_LAYER_NEW");auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
        click(tree,owner->data.current_layer,-1,paintman::LayerTree::EyeColumn);command(window,"EDIT_UNDO");
        check(!owner->modified(),"public Add hide Undo excludes detached visibility dirtiness");
    }
}
void replay_selection(const QString& path,bool brush){
    paintman::MainWindow window;window.show();window.open_file(path);drain();
    auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
    tree->expandAll();drain();const auto before=owner->data.composite();
    if(brush){
        canvas->set_view_transform(1,{});canvas->tool="BRSH";canvas->options.radius=1;
        canvas->options.color=retas::Pixel::rgba8(230,10,20);canvas->pressure_enabled=false;
        const auto point=canvas->document_to_viewport().map(QPointF(10,10));
        mouse(canvas,QEvent::MouseButtonPress,point);mouse(canvas,QEvent::MouseButtonRelease,point);drain();
    }else command(window,"EDIT_FILL");
    const auto painted=owner->data.composite();
    check(owner->can_undo()&&!painted.same_pixels(before),"real brush or menu command publishes a pixel edit");
    click(tree,2,1,paintman::LayerTree::NameColumn);click(tree,1,-1,paintman::LayerTree::TargetColumn);
    const auto latest=selection_state(owner->data);const auto generation=owner->state_generation();
    check(owner->data.current_layer==2&&selected(owner->data)==std::vector<int>({1,2}),"fixture changes both editing owner and movement membership after painting");
    command(window,"EDIT_UNDO");
    check(owner->data.composite().same_pixels(before)&&selection_state(owner->data)==latest
          &&owner->state_generation()==generation+1&&!owner->modified(),"public pixel Undo restores artwork while preserving later layer and plane selection");
    command(window,"EDIT_REDO");
    check(owner->data.composite().same_pixels(painted)&&selection_state(owner->data)==latest
          &&owner->state_generation()==generation+2&&owner->modified(),"public pixel Redo restores artwork without reverting current layer or selection membership");
}
void structural_selection(const QString& path){
    // The offscreen Qt backend keeps this clipboard local to the test process.
    QImage image(2,2,QImage::Format_ARGB32);image.fill(QColor(20,30,40));QApplication::clipboard()->setImage(image);
    for(const char* id:{"CEL_LAYER_NEW","LAYER_DUPLICATE","EDIT_PASTE","LAYER_DELETE"}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
        tree->expandAll();drain();click(tree,2,-1,paintman::LayerTree::TargetColumn);const auto initial=selection_state(owner->data);
        const bool removing=std::string_view(id)=="LAYER_DELETE",creating=std::string_view(id)=="CEL_LAYER_NEW",duplicating=std::string_view(id)=="LAYER_DUPLICATE";
        command(window,id);const int current=removing?0:(creating?1:3);const auto& layer=owner->data.layers[current];
        check(owner->data.layers.size()==(removing?2u:4u)&&owner->data.current_layer==current
              &&selected(owner->data)==std::vector<int>{current}&&layer.planes.at(layer.current_plane).common.flags[2]==1,
              "structural command uses its native insertion position and selects the added owner");
        const auto changed=selection_state(owner->data);command(window,"EDIT_UNDO");
        if(creating||duplicating){const int previous=creating?0:2;
            check(owner->data.layers.size()==3&&owner->data.current_layer==previous&&selected(owner->data)==std::vector<int>{previous},
                "AddLayer undo repairs current selection from the removed position instead of restoring an old full selection snapshot");
        }else if(removing)check(owner->data.layers.size()==3&&owner->data.current_layer==0&&selected(owner->data)==std::vector<int>{0},"Delete Undo selects its restored object instead of restoring earlier multi-selection");
        else check(owner->data.layers.size()==3&&selection_state(owner->data)==initial,"legacy paste history retains its current snapshot behavior");
        command(window,"EDIT_REDO");check(selection_state(owner->data)==changed,"structural redo restores the resulting collection and selection");
    }
}
void floating_layer_creation(const QString& path){
    {auto empty=retas::make_document(32,24);empty.layers.clear();empty.current_layer=-1;retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(empty));
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        command(window,"CEL_LAYER_NEW");check(owner->data.layers.size()==1&&owner->data.current_layer==0,"New can create the first layer when no current layer exists");
        command(window,"EDIT_UNDO");check(owner->data.layers.empty()&&owner->data.current_layer==-1&&!owner->modified(),"first-layer insertion can be undone without an invalid selection or dirty counter");}

    for(bool duplicate:{false,true}){
        auto data=retas::make_document(32,24);data.layers[0].common.name=retas::ascii("Original");
        data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));data.active_plane()->raster->set_pixel(24,16,retas::Pixel::rgba8(0,0,255));
        data.layers.push_back(retas::make_document(32,24).layers[0]);retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        owner->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(8,0);canvas->refresh();
        const auto payload=owner->floating_selection()->layers;command(window,"WINDOW_NEWCELWINDOW");auto* peer=window.active_canvas();
        command(window,duplicate?"LAYER_DUPLICATE":"CEL_LAYER_NEW");const int added=duplicate?2:1;
        check(owner->data.current_layer==added&&owner->has_floating_selection()&&owner->floating_selection()->layers==payload
            &&owner->floating_selection()->delta==std::array<int,2>{8,0}&&!owner->data.layers[0].planes[0].raster->pixel(16,8).a,
            "actual New/Duplicate inserts independently while leaving pending floating content untouched");
        const auto& copy=*owner->data.layers[added].planes[0].raster;
        check(!copy.pixel(8,8).a&&!copy.pixel(16,8).a&&bool(copy.pixel(24,16).a)==duplicate&&canvas->display_cache()==peer->display_cache(),
            "Duplicate copies the cut source remainder once, New is blank, and shared views refresh");
        if(duplicate){check(retas::decode_cp936(owner->data.layers[added].common.name)=="Original的拷贝","Duplicate uses the original Chinese resource suffix");
            command(window,"LAYER_DUPLICATE");check(retas::decode_cp936(owner->data.layers.back().common.name)=="Original的拷贝的拷贝","repeated Duplicate appends the same suffix without a generated number");command(window,"EDIT_UNDO");}
        command(window,"FILE_SAVE");const auto saved=retas::decode_cel(retas::read_file(paintman::native_path(path)));
        check(saved.layers[0].planes[0].raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0)&&!saved.layers[added].planes[0].raster->pixel(16,8).a,
            "save after New/Duplicate writes pending pixels only to the original source");
        command(window,"EDIT_UNDO");command(window,"EDIT_UNDO");
        check(owner->data.layers.size()==2&&owner->has_floating_selection()&&same_payload_layers(owner->floating_selection()->layers,payload)&&owner->floating_selection()->delta==std::array<int,2>{8,0}&&owner->floating_selection()->sources&&owner->floating_selection()->sources->size()==1&&owner->floating_selection()->sources->at(0).layer==0&&owner->floating_selection()->sources->at(0).planes==std::vector<std::size_t>{0},
            "save settlement and layer insertion undo separately restore frozen payload bytes, identities and source mapping");
    }
}
void floating_layer_controls(const QString& path){
    auto data=retas::make_document(32,24);data.layers[0].common.flags[1]=0;data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(255,0,0));
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));tree->expandAll();drain();
    check(!owner->data.layers[0].common.flags[1]&&!owner->modified()&&!owner->can_undo(),"fixture opens a hidden clean layer");
    click(tree,0,-1,paintman::LayerTree::NameColumn);
    check(owner->data.layers[0].common.flags[1]&&!owner->modified()&&!owner->can_undo()&&qRed(canvas->view_cache().pixel(6,6))==255,"activating a hidden layer reveals and refreshes it without dirty or history");
    owner->set_visibility(0,0,false,false);canvas->refresh();click(tree,0,0,paintman::LayerTree::NameColumn);
    check(owner->data.active_plane()->common.flags[1]&&!owner->modified()&&!owner->can_undo(),"activating a hidden plane also reveals it cleanly");
    owner->set_region_selection(retas::rectangle_selection({4,4,6,6},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(2,1);canvas->refresh();
    const auto pending=owner->floating_selection();click(tree,0,-1,0);
    check(owner->floating_selection()==pending&&!owner->data.layers[0].common.flags[1]&&owner->modified(),"row eye keeps the floating payload instead of materializing it");
    command(window,"EDIT_UNDO");
    check(!owner->has_floating_selection()&&!owner->can_undo()&&!owner->data.layers[0].common.flags[1]&&owner->data.active_plane()->raster->pixel(6,6)==retas::Pixel::rgba8(255,0,0),"row eye adds no history and capture Undo preserves current visibility");
    command(window,"EDIT_REDO");const auto restored=owner->floating_selection();click(tree,0,-1,paintman::LayerTree::NameColumn);
    check(owner->floating_selection()==restored&&owner->data.layers[0].common.flags[1],"hidden-layer activation preserves a restored pending payload");
}

void floating_layer_order(const QString& path){
    auto data=retas::make_document(32,24);data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
    auto other=retas::make_document(32,24).layers.front();other.common.name=retas::ascii("other");data.layers.push_back(other);
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    owner->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(8,0);canvas->refresh();
    const auto payload=owner->floating_selection()->layers;const auto selection=owner->region_selection;
    command(window,"WINDOW_NEWCELWINDOW");auto* peer=window.active_canvas();
    command(window,"LAYER_UP");
    check(owner->data.current_layer==1&&owner->floating_selection()->layers==payload&&owner->floating_selection()->sources->at(0).layer==1
        &&owner->region_selection==selection&&!owner->data.layers[1].planes[0].raster->pixel(16,8).a
        &&canvas->display_cache()==peer->display_cache(),"public layer order retains floating content and remaps its source across shared views");
    command(window,"EDIT_UNDO");check(owner->has_floating_selection()&&owner->floating_selection()->sources->at(0).layer==0
        &&owner->data.current_layer==0&&canvas->display_cache()==peer->display_cache(),"one public undo reverses order without settling the floating content");
    command(window,"EDIT_REDO");command(window,"FILE_SAVE");
    auto saved=retas::decode_cel(retas::read_file(paintman::native_path(path)));
    check(saved.layers[1].planes[0].raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0)&&!saved.layers[0].planes[0].raster->pixel(16,8).a,
        "save after reordering writes moved pixels to the original source layer");
}
void group_drag_order(const QString& path){
    for(bool planes:{false,true}){
        auto data=retas::make_document(32,24);if(planes)data.layers[0].planes.resize(5,data.layers[0].planes[0]);else data.layers.resize(5,data.layers[0]);
        for(int i=0;i<5;++i){auto& common=planes?data.layers[0].planes[i].common:data.layers[i].common;
            common.name=retas::ascii(std::to_string(i));common.flags[2]=i==1;}
        if(planes)data.layers[0].current_plane=1;else data.current_layer=1;
        retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        auto* tree=static_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));tree->expandAll();drain();
        click(tree,planes?0:3,planes?3:-1,paintman::LayerTree::TargetColumn);
        check((planes?owner->data.layers[0].planes[3].common:owner->data.layers[3].common).flags[2]==1,"production marker column selects the second member of a layer or plane group");
        if(planes){
            const auto first=cell(tree,0,3,paintman::LayerTree::TargetColumn),last=cell(tree,0,1,paintman::LayerTree::TargetColumn);
            mouse(tree->viewport(),QEvent::MouseButtonPress,first);mouse(tree->viewport(),QEvent::MouseMove,last);mouse(tree->viewport(),QEvent::MouseButtonRelease,last);drain();
            check(!owner->data.layers[0].planes[3].common.flags[2]&&owner->data.layers[0].planes[1].common.flags[2]&&!owner->can_undo(),
                "plane marker range sweep retains the current plane without history");
            click(tree,0,3,paintman::LayerTree::TargetColumn);
        }
        owner->data.layers[planes?0:1].common.flags[2]=1;
        auto& source=planes?owner->data.layers[0].planes[1]:owner->data.layers[1].planes[0];source.common.flags[2]=1;source.raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
        owner->set_region_selection(retas::full_selection(32,24));owner->begin_floating_selection_move("capture");owner->move_floating_selection(2,0);canvas->refresh();
        const auto payload=owner->floating_selection()->layers;
        command(window,"WINDOW_NEWCELWINDOW");auto* peer=window.active_canvas();
        if(planes)tree->expandAll();else tree->collapseAll();drain();
        const auto from=cell(tree,planes?0:3,planes?3:-1,paintman::LayerTree::NameColumn);
        auto target=cell(tree,planes?0:4,planes?4:-1,paintman::LayerTree::NameColumn);
        target.setY(tree->visualItemRect(row(tree,planes?0:4,planes?4:-1)).top()+1);
        mouse(tree->viewport(),QEvent::MouseButtonPress,from);mouse(tree->viewport(),QEvent::MouseMove,target);mouse(tree->viewport(),QEvent::MouseButtonRelease,target);drain();
        const std::vector<int> expected{0,2,4,1,3};
        for(int i=0;i<5;++i)check((planes?owner->data.layers[0].planes[i].common:owner->data.layers[i].common).name==retas::ascii(std::to_string(expected[i])),
            "real row drag stably moves the full selected group to the chosen gap");
        check(owner->has_floating_selection()&&owner->floating_selection()->layers==payload&&owner->floating_selection()->delta==std::array<int,2>{2,0}
            &&(planes?owner->data.layers[0].current_plane:owner->data.current_layer)==3,"group drag preserves current object and floating payload without materialization");
        check(canvas->display_cache()==peer->display_cache(),"shared document views receive group-order preview refresh");
        command(window,"EDIT_UNDO");check((planes?owner->data.layers[0].planes[1].common:owner->data.layers[1].common).name==retas::ascii("1")
            &&owner->has_floating_selection(),"one undo reverses group drag alone");
        command(window,"EDIT_REDO");check((planes?owner->data.layers[0].planes[3].common:owner->data.layers[3].common).name==retas::ascii("1"),"redo restores the group insertion");
    }
}
void group_drag_invalidations(const QString& path){
    auto data=retas::make_document(32,24);data.layers.resize(3,data.layers[0]);
    for(int i=0;i<3;++i){data.layers[i].common.name=retas::ascii(std::to_string(i));data.layers[i].common.flags[2]=i==0||i==2;}
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    for(int mutation=0;mutation<5;++mutation){
        paintman::MainWindow window;window.show();window.open_file(path);drain();const auto owner=window.active_canvas()->document;
        owner->data.layers[2].common.flags[2]=1;window.active_canvas()->refresh();
        auto* tree=static_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));tree->collapseAll();drain();
        const auto start=cell(tree,0,-1,paintman::LayerTree::NameColumn);auto finish=cell(tree,2,-1,paintman::LayerTree::NameColumn);finish.setY(tree->visualItemRect(row(tree,2)).top()+1);
        mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);
        if(mutation==0){QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(tree,&escape);}
        if(mutation==1){QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(tree->viewport(),&ungrab);}
        if(mutation==2)owner->set_region_selection(retas::rectangle_selection({2,2,3,3}));
        if(mutation==3)owner->data.layers[2].common.flags[2]=0;
        if(mutation==4){QMouseEvent right(QEvent::MouseButtonPress,finish,tree->viewport()->mapToGlobal(finish),Qt::RightButton,Qt::RightButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&right);}
        mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);drain();
        check(!owner->can_undo()&&owner->data.layers[0].common.name==retas::ascii("0")&&owner->data.layers[2].common.name==retas::ascii("2"),
            "cancel, grab loss or newer document selection stops the old group drag before history publication");
    }
}
void group_drag_callback_lifetime(){
    const auto make=[](int count=5){auto* tree=new paintman::LayerTree;tree->resize(280,260);
        for(int i=count-1;i>=0;--i){auto* item=new QTreeWidgetItem(tree,{"","",QString::number(i)});item->setData(0,Qt::UserRole,i);item->setData(0,Qt::UserRole+1,-1);item->setData(1,paintman::LayerTree::MoveSelectedRole,i==1||i==3);}
        tree->show();drain();return tree;};
    for(int phase=0;phase<3;++phase){auto* tree=make();QPointer<paintman::LayerTree> alive(tree);
        const auto start=cell(tree,1,-1,2);auto finish=cell(tree,4,-1,2);finish.setY(tree->visualItemRect(row(tree,4)).top()+1);
        tree->begin_reorder=[&](int,int)->paintman::LayerTree::ReorderBinding{
            if(phase==0){delete tree;return {};}
            return {[&]{if(phase==1){delete tree;return false;}return true;},[&](std::size_t){delete tree;}};
        };
        mouse(tree->viewport(),QEvent::MouseButtonPress,start);
        if(alive)mouse(tree->viewport(),QEvent::MouseMove,finish);
        if(alive)mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);
        check(!alive,"drag begin, validation or terminal callback may synchronously destroy its tree");
    }
    for(int phase=0;phase<3;++phase){auto* tree=make();int errors{};bool armed=true;
        tree->interaction_error=[&](const QString&){++errors;};
        tree->begin_reorder=[&](int,int)->paintman::LayerTree::ReorderBinding{
            if(phase==0&&armed)throw std::bad_alloc();
            return {[&]{if(phase==1&&armed)throw std::bad_alloc();return true;},[&](std::size_t){if(phase==2&&armed)throw std::bad_alloc();}};
        };
        const auto start=cell(tree,1,-1,2);auto finish=cell(tree,4,-1,2);finish.setY(tree->visualItemRect(row(tree,4)).top()+1);
        mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);
        check(errors==1,"drag preparation, validation and commit allocation errors are reported without escaping Qt pointer dispatch");
        armed=false;mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);
        check(errors==1,"a failed pointer callback leaves the tree ready for the next gesture");delete tree;
    }
    auto* tree=make();int commits{},validations{};std::size_t gap{};
    tree->begin_reorder=[&](int,int){return paintman::LayerTree::ReorderBinding{[&]{++validations;return true;},[&](std::size_t value){++commits;gap=value;}};};
    auto start=cell(tree,1,-1,2),finish=cell(tree,4,-1,2);finish.setY(tree->visualItemRect(row(tree,4)).top()+1);
    mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,start+QPoint(9,9));
    check(validations==0,"diagonal movement within the native 20 by 20 box does not start ordering");
    mouse(tree->viewport(),QEvent::MouseMove,finish);mouse(tree->viewport(),QEvent::MouseMove,QPoint(finish.x(),tree->viewport()->height()-2));mouse(tree->viewport(),QEvent::MouseButtonRelease,QPoint(finish.x(),tree->viewport()->height()-2));
    check(commits==1&&gap==5,"blank-area release retains the last valid insertion boundaries");
    for(int i=0;i<5;++i)row(tree,i)->setData(1,paintman::LayerTree::MoveSelectedRole,true);
    mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);
    check(commits==2&&gap==5,"native boundary admission may commit even when every row is selected and ordering is unchanged");
    delete tree;
    tree=make();tree->setCurrentItem(row(tree,1),paintman::LayerTree::NameColumn);int activations{};
    tree->edit_target_reactivated=[&](auto*){++activations;};QObject::connect(tree,&QTreeWidget::currentItemChanged,tree,[&](auto*,auto*){++activations;});
    tree->begin_reorder=[](int,int){return paintman::LayerTree::ReorderBinding{[]{return true;},[](std::size_t){throw std::runtime_error("unexpected edge click order");}};};
    start=cell(tree,1,-1,2);start.setY(tree->visualItemRect(row(tree,1)).top()+1);finish=start-QPoint(0,3);
    mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);
    check(activations==1&&tree->currentItem()==row(tree,1),"selected row edge click activates its pressed row even when threshold-contained release lands on its neighbor");delete tree;
    tree=make(30);row(tree,29)->setData(1,paintman::LayerTree::MoveSelectedRole,true);commits=0;
    tree->begin_reorder=[&](int,int){return paintman::LayerTree::ReorderBinding{[]{return true;},[&](std::size_t){++commits;}};};
    start=cell(tree,29,-1,2);finish=cell(tree,27,-1,2);
    mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);
    const QPoint outside(tree->viewport()->width()+2,tree->viewport()->height()+2);mouse(tree->viewport(),QEvent::MouseMove,outside);
    const int before=tree->verticalScrollBar()->value();QEventLoop loop;QTimer::singleShot(160,&loop,&QEventLoop::quit);loop.exec();
    check(tree->verticalScrollBar()->value()>before,"diagonal outside drag scrolls vertically through the bounded timer");
    mouse(tree->viewport(),QEvent::MouseButtonRelease,outside);check(commits==0,"release outside the viewport never commits an earlier candidate while scrolling");delete tree;
}
void floating_command_barriers(const QString& path){
    auto data=retas::make_document(32,24);data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
    data.layers[0].planes.push_back(data.layers[0].planes[0]);data.layers[0].planes[1].raster=retas::Raster(32,24);
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    for(int mutation=0;mutation<3;++mutation){
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        owner->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(8,0);canvas->refresh();
        const auto newer=retas::rectangle_selection({22,2,3,3},{},{32,24});
        canvas->changed=[&]{
            canvas->changed={};
            if(mutation==0)owner->set_region_selection(newer);
            else if(mutation==1)owner->set_region_selection(owner->region_selection);
            else owner->data.layers[0].current_plane=1;
        };
        command(window,"EDIT_FILL");
        check(!owner->has_floating_selection()&&owner->data.layers[0].planes[0].raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0)
            &&(mutation!=0||owner->region_selection==newer)&&owner->data.layers[0].current_plane==(mutation==2?1:0),
            "menu edit stops after a settlement refresh changes selection, selection generation or current plane");
        owner->undo();check(owner->has_floating_selection(),"aborted stale menu edit leaves only the floating settlement history");
    }
}
void floating_save_refresh(const QString& path){
    for(bool new_edit:{false,true}){
        auto data=retas::make_document(32,24);data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
        retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
        paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
        owner->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(8,0);canvas->refresh();
        int refreshes{},save_prompts{},warnings{};
        canvas->changed=[&]{
            ++refreshes;
            if(new_edit)owner->transact("edit after save",[](auto& current){current.active_plane()->raster->set_pixel(24,16,retas::Pixel::rgba8(0,0,255));},retas::HistorySelection::PreserveCurrent);
            throw std::runtime_error("post-save refresh");
        };
        QTimer dialogs;QObject::connect(&dialogs,&QTimer::timeout,[&]{
            for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top);box&&box->isVisible()){
                if(auto* save=box->button(QMessageBox::Save)){++save_prompts;save->click();}
                else {++warnings;box->accept();}
            }
        });dialogs.start(1);const bool closed=window.close();dialogs.stop();canvas->changed={};
        const auto saved=retas::decode_cel(retas::read_file(paintman::native_path(path)));
        check(saved.active_plane()->raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0)&&!saved.active_plane()->raster->pixel(24,16).a
            &&!owner->has_floating_selection(),"save commits materialized pixels before notifying the view");
        check(save_prompts==1&&warnings==0&&refreshes==1&&closed==!new_edit&&owner->modified()==new_edit,
            "refresh failure does not retry or misreport a committed save; a newer dirty edit still prevents close");
    }
}
void save_all_refresh_lifetime(const QString& first_path,const QString& second_path){
    for(bool destroy_window:{false,true}){
        const auto bytes=retas::encode_cel(retas::make_document(32,24));
        retas::write_file_atomic(paintman::native_path(first_path),bytes);retas::write_file_atomic(paintman::native_path(second_path),bytes);
        QPointer<paintman::MainWindow> window=new paintman::MainWindow;window->show();window->open_file(first_path);drain();
        QPointer<paintman::Canvas> first=window->active_canvas();window->open_file(second_path);drain();QPointer<paintman::Canvas> second=window->active_canvas();
        const auto a=first->document,b=second->document;
        for(const auto& owner:{a,b})owner->transact("dirty fixture",[](auto& data){data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));});
        first->refresh();second->refresh();int callbacks{};
        first->changed=[&]{++callbacks;if(destroy_window)delete window.data();else delete second.data();};
        second->changed=[&]{++callbacks;if(destroy_window)delete window.data();else delete first.data();};
        auto* save=window->findChild<QAction*>("FILE_SAVE_ALL");check(save&&save->isEnabled(),"save all fixture command is available");save->trigger();
        check(callbacks==1&&a->modified()!=b->modified()&&bool(window)==!destroy_window,
            "save all survives a refresh deleting the next Canvas or the whole window without touching a stale inventory entry");
        if(window)delete window.data();drain();
    }
}
void close_refresh_changes_prior_document(const QString& first_path,const QString& second_path){
    for(bool delete_prior:{false,true}){
    const auto bytes=retas::encode_cel(retas::make_document(32,24));
    retas::write_file_atomic(paintman::native_path(first_path),bytes);retas::write_file_atomic(paintman::native_path(second_path),bytes);
    paintman::MainWindow window;window.show();window.open_file(first_path);drain();QPointer<paintman::Canvas> first=window.active_canvas();
    window.open_file(second_path);drain();QPointer<paintman::Canvas> second=window.active_canvas();const auto a=first->document,b=second->document;
    for(const auto& owner:{a,b})owner->transact("dirty fixture",[](auto& data){data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));});
    first->refresh();second->refresh();int callbacks{},prompts{};
    const auto change_prior=[&](const auto& other,const QPointer<paintman::Canvas>& view){if(++callbacks==2){
        if(delete_prior)delete view.data();
        other->transact("new edit to saved document",[](auto& data){data.active_plane()->raster->set_pixel(24,16,retas::Pixel::rgba8(0,0,255));});
    }};
    first->changed=[&]{change_prior(b,second);};second->changed=[&]{change_prior(a,first);};
    QTimer dialogs;QObject::connect(&dialogs,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())
        if(auto* box=qobject_cast<QMessageBox*>(top);box&&box->isVisible())if(auto* save=box->button(QMessageBox::Save)){++prompts;save->click();}});
    dialogs.start(1);const bool closed=window.close();dialogs.stop();if(first)first->changed={};if(second)second->changed={};
    check(!closed&&window.isVisible()&&prompts==2&&callbacks==2&&a->modified()!=b->modified(),
        "closing rechecks earlier documents after a later save refresh introduces a new dirty revision");
    }
}
void close_modal_and_cancel_lifetime(const QString& path){
    for(bool destroy_on_cancel:{false,true}){
        paintman::MainWindow window;window.show();window.open_file(path);drain();QPointer<paintman::Canvas> canvas=window.active_canvas();const auto owner=canvas->document;
        auto* area=window.findChild<QMdiArea*>();QPointer<QMdiSubWindow> host=area->activeSubWindow();
        owner->transact("dirty fixture",[](auto& data){data.active_plane()->raster->set_pixel(4,4,retas::Pixel::rgba8(255,0,0));});canvas->refresh();
        if(destroy_on_cancel){
            canvas->tool="LYMV";canvas->set_view_transform(1,{});
            mouse(canvas,QEvent::MouseButtonPress,canvas->document_to_viewport().map(QPointF(8,8)));
            mouse(canvas,QEvent::MouseMove,canvas->document_to_viewport().map(QPointF(12,10)));
            canvas->pixels_changed=[&](QRect){delete canvas.data();};
            host->close();check(!canvas&&owner->modified(),"closing a view tolerates cancellation notification destroying that Canvas");
        }else{
            QTimer dialogs;QObject::connect(&dialogs,&QTimer::timeout,[&]{for(auto* top:QApplication::topLevelWidgets())
                if(auto* box=qobject_cast<QMessageBox*>(top);box&&box->isVisible())if(auto* discard=box->button(QMessageBox::Discard)){
                    owner->transact("new edit during confirmation",[](auto& data){data.active_plane()->raster->set_pixel(20,16,retas::Pixel::rgba8(0,0,255));});discard->click();}});
            dialogs.start(1);const bool closed=host->close();dialogs.stop();
            check(!closed&&canvas&&host&&owner->modified()&&owner->data.active_plane()->raster->pixel(20,16)==retas::Pixel::rgba8(0,0,255),
                "a discard response cannot close over a new revision created during the confirmation dialog");
        }
    }
}
void loaded_selection(const QString& path){
    auto data=retas::make_document(40,30);auto& first=data.layers[0];
    first.planes.push_back(first.planes[0]);first.planes.push_back(first.planes[0]);first.current_plane=1;
    first.planes[0].common.flags[2]=-7;first.planes[1].common.flags[2]=0;first.planes[2].common.flags[2]=-11;
    data.layers.push_back(first);data.layers.push_back(data.layers[0]);data.current_layer=1;
    data.layers[0].common.flags[2]=-7;data.layers[1].common.flags[2]=0;data.layers[2].common.flags[2]=-9;
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();
    auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
    tree->expandAll();drain();const auto loaded=selection_state(owner->data);
    check(owner->data.current_layer==1&&owner->data.layers[0].common.flags[2]==0
          &&owner->data.layers[1].common.flags[2]==1&&owner->data.layers[2].common.flags[2]==-9,
          "fresh load clears earlier layer markers, selects current, and preserves later raw markers");
    for(const auto& layer:owner->data.layers)check(layer.current_plane==1&&layer.planes[0].common.flags[2]==0
          &&layer.planes[1].common.flags[2]==1&&layer.planes[2].common.flags[2]==-11,
          "fresh load applies the same insertion-order selection rule to each plane collection");
    const auto generation=owner->state_generation();const auto start=cell(tree,0,-1,1),finish=cell(tree,2,-1,1);
    mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);
    mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);drain();
    check(owner->data.layers[2].common.flags[2]==1&&selected(owner->data)==std::vector<int>({0,1,2})
          &&owner->state_generation()==generation&&!owner->modified(),"selection sweep writes exact one over an already truthy raw marker without creating history");
    click(tree,0,0,paintman::LayerTree::NameColumn);command(window,"EDIT_FILL");
    bool confirmed=false;QTimer::singleShot(0,[&]{
        for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top)){
            if(auto* yes=box->button(QMessageBox::Yes)){confirmed=true;yes->click();}
        }
    });
    command(window,"FILE_REVERT");
    check(confirmed&&canvas->document==owner&&selection_state(owner->data)==loaded&&!owner->modified()
          &&!owner->can_undo()&&!owner->can_redo(),"public Revert reinitializes saved layer and plane selection in the existing shared document");
}
void interrupted_selection(){
    paintman::LayerTree tree;tree.resize(280,240);
    for(int i=0;i<3;++i){auto* item=new QTreeWidgetItem(&tree,{"","",QString::number(i)});item->setData(0,Qt::UserRole,i);}
    tree.show();drain();int requests=0;tree.move_selection_requested=[&](const auto&,bool){++requests;};
    const auto start=cell(&tree,0,-1,1),finish=cell(&tree,2,-1,1);
    mouse(tree.viewport(),QEvent::MouseButtonPress,start);
    check(requests==1,"interrupted drag fixture starts one selection request");
    QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(tree.viewport(),&ungrab);
    mouse(tree.viewport(),QEvent::MouseMove,finish);mouse(tree.viewport(),QEvent::MouseButtonRelease,finish);
    check(requests==1,"viewport mouse-grab loss stops further selection requests from the old drag");
    int eyes=0;tree.visibility_clicked=[&](auto*){++eyes;};const auto eye=cell(&tree,0,-1,0);
    mouse(tree.viewport(),QEvent::MouseButtonPress,eye);QApplication::sendEvent(tree.viewport(),&ungrab);
    mouse(tree.viewport(),QEvent::MouseButtonRelease,eye);
    check(eyes==0,"viewport mouse-grab loss also cancels a pending visibility click");
}
void reentry(const QString& path,int kind){
    QPointer<paintman::MainWindow> window=new paintman::MainWindow;window->show();window->open_file(path);drain();
    const QPointer<paintman::Canvas> canvas=window->active_canvas();const auto owner=canvas->document;
    const QPointer<paintman::LayerTree> tree=dynamic_cast<paintman::LayerTree*>(window->findChild<QTreeWidget*>("layer-plane-tree"));
    owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(2,2,retas::Pixel::rgba8(10,20,30));});owner->undo();
    const auto before=owner->data.composite();const auto generation=owner->state_generation();
    canvas->error=[](QString){};canvas->refresh();canvas->set_view_transform(1,{});
    // Layer movement publishes live document geometry and therefore has a
    // cancellation notification. Brush scratch is view-local until commit.
    canvas->tool="LYMV";
    mouse(canvas,QEvent::MouseButtonPress,canvas->document_to_viewport().map(QPointF(10,10)));
    mouse(canvas,QEvent::MouseMove,canvas->document_to_viewport().map(QPointF(14,12)));
    check(!canvas->document_handoff_ready()&&owner->data.layers[0].common.x!=0,"selection reentry fixture has live layer geometry");
    bool called=false;canvas->pixels_changed=[&](QRect){
        if(called)return;called=true;canvas->pixels_changed={};
        if(kind==2){delete window.data();return;}
        if(kind==0){const auto inner=tree->move_selection_requested;inner({2},true);}
        else tree->activate_edit_target(tree->model()->index(0,paintman::LayerTree::NameColumn));
    };
    const auto request=tree->move_selection_requested;request({1},true);
    check(called,"outer selection restores live layer geometry and reaches its callback");
    if(kind==2){
        check(!window&&!canvas,"selection cancellation callbacks may destroy the window and canvas");
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        check(!tree,"the detached palette tree is released after its notification returns");
    }
    else {
        check(selected(owner->data)==(kind==0?std::vector<int>{0,2}:std::vector<int>{2}),
              "an outer selection does not overwrite a newer nested membership or edit-target selection");
        check(owner->data.current_layer==(kind==0?0:2),"nested edit ownership survives the obsolete outer operation");
    }
    check(owner->data.composite().same_pixels(before)&&owner->state_generation()==generation&&!owner->can_undo()&&owner->can_redo()&&!owner->modified(),
          "selection settlement restores live pixels without adding history or losing redo");
    if(window)delete window.data();drain();
}
void brush_selection_settlement(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();const auto owner=canvas->document;
    auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
    owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(2,2,retas::Pixel::rgba8(10,20,30));});owner->undo();
    const auto before=owner->data.composite();const auto generation=owner->state_generation();canvas->refresh();canvas->set_view_transform(1,{});
    int notifications{};canvas->pixels_changed=[&](QRect){++notifications;};canvas->tool="BRSH";canvas->pressure_enabled=false;
    mouse(canvas,QEvent::MouseButtonPress,canvas->document_to_viewport().map(QPointF(10,10)));
    check(!canvas->document_handoff_ready(),"brush selection fixture starts scratch gesture");
    tree->move_selection_requested({1},true);
    check(canvas->document_handoff_ready()&&notifications==0&&selected(owner->data)==std::vector<int>({0,1}),"selection cancels view-local brush scratch without a committed-pixel notification");
    check(owner->data.composite().same_pixels(before)&&owner->state_generation()==generation&&!owner->can_undo()&&owner->can_redo()&&!owner->modified(),"brush cancellation preserves pixels, dirty state and redo");
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("retas-contracts");app.setApplicationName("layer-selection");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        auto data=retas::make_document(40,30);data.layers[0].planes.push_back(data.layers[0].planes[0]);
        for(int i=1;i<3;++i){auto layer=data.layers[0];layer.common.name=retas::ascii("Layer "+std::to_string(i+1));data.layers.push_back(std::move(layer));}
        data.layers[0].current_plane=1;data.layers[0].planes[0].common.flags[2]=1;
        const auto path=temp.path()+"/selection.cel";retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
        paintman::MainWindow window;window.show();window.open_file(path);drain();
        auto* canvas=window.active_canvas();check(canvas,"fixture opens a document");const auto owner=canvas->document;
        auto* side=dynamic_cast<paintman::SidebarWorkspace*>(window.findChild<QObject*>("sidebar-workspace"));
        check(side,"fixture has a sidebar");side->reveal_panel("WINDOW_LAYER");drain();
        auto* tree=dynamic_cast<paintman::LayerTree*>(window.findChild<QTreeWidget*>("layer-plane-tree"));
        check(tree&&tree->columnCount()==3,"selection shares the existing three-column layer panel");tree->expandAll();drain();
        const auto generation=owner->state_generation();const auto pixels=owner->data.composite();
        check(selected(owner->data)==std::vector<int>{0},"first document attach makes the valid current owner selected");
        check(owner->data.layers[0].planes[1].common.flags[2]&&!owner->data.layers[0].planes[0].common.flags[2],
              "initial plane selection marks saved-current and clears earlier members in native loader order");
        const QPersistentModelIndex stable=tree->model()->index(0,0);
        click(tree,2,-1,1);
        check(selected(owner->data)==std::vector<int>({0,2})&&owner->data.current_layer==0,
              "selection-column click includes another layer without changing the edit owner");
        click(tree,0,-1,1);
        check(selected(owner->data)==std::vector<int>({0,2}),"current owner cannot be removed through the selection column");
        click(tree,2,1,1);
        check(selected(owner->data)==std::vector<int>({0,2})&&owner->data.layers[2].current_plane==0,
              "another owner plane marker remains read-only and does not switch the editing owner");
        click(tree,0,1,2);
        check(selected(owner->data)==std::vector<int>({0,2})&&owner->data.layers[0].current_plane==1,
              "current-owner child activation keeps the owner multi-selection");
        click(tree,1,1,2);
        check(selected(owner->data)==std::vector<int>{1}&&owner->data.current_layer==1&&owner->data.layers[1].current_plane==1,
              "cross-owner child activation selects the new owner then its child");
        const auto start=cell(tree,2,-1,1),finish=cell(tree,0,-1,1);
        mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);
        mouse(tree->viewport(),QEvent::MouseMove,start);mouse(tree->viewport(),QEvent::MouseButtonRelease,start);drain();
        check(selected(owner->data)==std::vector<int>({0,1,2}),"drag range sets one value across root rows without toggling on a return sweep");
        mouse(tree->viewport(),QEvent::MouseButtonPress,start);mouse(tree->viewport(),QEvent::MouseMove,finish);
        mouse(tree->viewport(),QEvent::MouseButtonRelease,finish);drain();
        check(selected(owner->data)==std::vector<int>{1},"deselection sweep skips the protected current owner");
        check(stable.isValid()&&stable.data(Qt::UserRole).toInt()==2,"selection changes update existing model rows in place");
        check(owner->state_generation()==generation&&!owner->modified()&&!owner->can_undo()&&owner->data.composite().same_pixels(pixels),
              "selection and edit-target changes do not write pixels, history or dirty state");
        owner->data.layers[1].current_plane=-1;canvas->refresh();drain();
        click(tree,2,-1,1);check(selected(owner->data)==std::vector<int>({1,2}),"fixture re-establishes multi-selection with a root editing target");
        click(tree,1,-1,2);
        check(selected(owner->data)==std::vector<int>{1},"repeated activation of the current root name collapses the owner selection");
        window.findChild<QAction*>("WINDOW_NEWCELWINDOW")->trigger();drain();
        check(window.active_canvas()->document==owner&&selected(owner->data)==std::vector<int>{1},
              "same-document new view preserves the existing owner selection");
        for(int kind=0;kind<3;++kind)reentry(path,kind);
        brush_selection_settlement(path);
        const auto exact_path=temp.filePath("exact-menu.cel");retas::write_file_atomic(paintman::native_path(exact_path),retas::encode_cel(retas::make_document(2,2)));exact_save_menu(exact_path);
        adjust_properties_ui(path);non_raster_properties_ui(path);plane_properties_ui(path);plane_delete_ui(path);plane_copy_ui(path);selected_layer_delete_ui(path);layer_properties_ui(path);
        replay_selection(path,true);replay_selection(path,false);structural_selection(path);
        loaded_selection(temp.path()+"/loaded-selection.cel");
        interrupted_selection();floating_layer_controls(temp.path()+"/floating-layer.cel");
        group_drag_callback_lifetime();group_drag_invalidations(temp.filePath("group-invalid.cel"));
        group_drag_order(temp.filePath("group-drag.cel"));
        floating_layer_creation(temp.filePath("floating-creation.cel"));
        floating_layer_order(temp.filePath("floating-order.cel"));
        floating_command_barriers(temp.filePath("floating-command-barriers.cel"));
        floating_save_refresh(temp.filePath("floating-save-refresh.cel"));
        save_all_refresh_lifetime(temp.filePath("save-all-a.cel"),temp.filePath("save-all-b.cel"));
        close_refresh_changes_prior_document(temp.filePath("close-a.cel"),temp.filePath("close-b.cel"));
        close_modal_and_cancel_lifetime(temp.filePath("close-a.cel"));
        std::cout<<checks<<" layer selection UI checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
