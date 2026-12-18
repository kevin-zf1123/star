#include "window_preferences.hpp"
#include "main_window.hpp"
#include "canvas/edit_target_snapshot.hpp"
#include "dialogs/filter_dialog.hpp"
#include "io/text_render.hpp"
#include "retas/layer_plane.hpp"
#include "retas/legacy_text.hpp"
#include <QComboBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTableWidget>
#include "preference_settings.hpp"
#include <QHeaderView>
#include <algorithm>

namespace paintman {
namespace {
QString text(const retas::Bytes& b){return QString::fromStdString(retas::decode_cp936(b));}
void buttons(QDialog* dialog,QFormLayout* layout){auto* box=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addRow(box);QObject::connect(box,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(box,&QDialogButtonBox::rejected,dialog,&QDialog::reject);}
QDoubleSpinBox* number(QDialog* parent,double value,double low=-1000000,double high=1000000){auto* box=new QDoubleSpinBox(parent);box->setRange(low,high);box->setDecimals(4);box->setValue(value);return box;}
void family_rows(QComboBox* box,const std::vector<std::uint32_t>& ids,bool layer){for(auto f:ids)box->addItem(QString::fromUtf8((layer?retas::layer_family_name(f):retas::plane_family_name(f)).data()),QVariant::fromValue(f));}
}
void MainWindow::edit_layer_plane(const QString& command){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
    const auto owner=settle_active_edit(canvas);if(!owner||!alive||!canvas)return;
    auto& data=owner->data;
    const bool layer=command.startsWith("CEL_LAYER_");const bool create=command.endsWith("NEW");const bool merge=command.endsWith("MERGE_SAME");
    //4789C0 runs before Convert's dialog: cancelling keeps Alpha mode reset.
    if(!create&&owner->data.active_plane()&&owner->data.active_plane()->common.opacity_mode==4){
        owner->reset_plane_alpha_editing();refresh_document_views(owner.get());
        if(!alive||!canvas||canvas->document!=owner||active_canvas()!=canvas)return;
    }
    if(merge){owner->edit_layer_plane(layer?retas::LayerPlaneOperation::MergeLayers:retas::LayerPlaneOperation::MergePlanes,{},layer?"合并同类图层":"合并同类平面");if(alive)refresh_document_views(owner.get());return;}
    if(!layer&&(data.current_layer<0||data.current_layer>=int(data.layers.size())))return;
    std::vector<std::uint32_t> ids;
    if(layer&&create)ids=retas::new_layer_families(*owner);
    else if(layer){if(data.current_layer<0||data.current_layer>=int(data.layers.size()))return;ids=retas::convert_layer_families(data);}
    else ids=create?retas::new_plane_families(data.layers[data.current_layer]):retas::convert_plane_families(data.layers[data.current_layer]);
    if(ids.empty())return;
    const EditTargetSnapshot target(*owner);const auto generation=owner->state_generation(),floating_generation=owner->floating_selection_generation();const auto floating=owner->floating_selection();
    const auto valid=[&]{return alive&&canvas&&canvas->document==owner&&active_canvas()==canvas&&owner->state_generation()==generation&&owner->floating_selection_generation()==floating_generation&&owner->floating_selection()==floating&&target.matches(*owner)&&document_views_ready(owner.get());};
    QPointer<QDialog> dialog(new QDialog(this));const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName(create?(layer?"new-layer-dialog":"new-plane-dialog"):(layer?"convert-layer-dialog":"convert-plane-dialog"));dialog->setWindowTitle(create?(layer?"新建图层":"新建平面"):(layer?"转换图层":"转换平面"));
    auto* layout=new QFormLayout(dialog);auto* family=new QComboBox(dialog);family->setObjectName("element-family");family_rows(family,ids,layer);if(create&&layer){const int saved=family->findData(PreferenceSettings().value("Data/NewLayerDlg/LayerType",0x10000100u).toUInt());if(saved>=0)family->setCurrentIndex(saved);}layout->addRow("类型",family);
    if(create&&!layer){const auto last=data.layers[data.current_layer].runtime_new_plane_type;const int index=family->findData(last);if(index>=0)family->setCurrentIndex(index);}
    auto* name=new QLineEdit(dialog);name->setObjectName("element-name");if(create&&layer)name->setText(PreferenceSettings().value("Data/NewLayerDlg/LayerName").toString());
    const auto plane_owner_family=create&&!layer?data.layers[data.current_layer].family:0u;
    QString plane_initial_name;
    if(create&&!layer){
        QStringList occupied;for(const auto& plane:data.layers[data.current_layer].planes)occupied.push_back(text(plane.common.name));
        const auto automatic_name=[occupied](std::uint32_t type){const auto base=QString::fromUtf8(retas::plane_family_name(type).data());auto candidate=base;int serial=2;while(occupied.contains(candidate))candidate=base+QString::number(serial++);return candidate;};
        plane_initial_name=automatic_name(family->currentData().toUInt());name->setText(plane_initial_name);
        connect(family,&QComboBox::currentIndexChanged,dialog,[family,name,automatic_name,previous=plane_initial_name]()mutable{
            const auto next=automatic_name(family->currentData().toUInt());if(name->text()==previous)name->setText(next);previous=next;
        });
    }
    if(!create){if(layer){
        const auto eligible=[](const retas::Layer& source){return source.common.flags[2]&&source.common.flags[1]&&source.common.flags[0]!=1&&!retas::convert_layer_families(source).empty();};
        const auto& current=data.layers[data.current_layer];
        const auto source=eligible(current)?&current:&*std::find_if(data.layers.rbegin(),data.layers.rend(),eligible);
        name->setText(text(source->common.name)+"的转换");
    }else if(data.active_plane())name->setText(text(data.active_plane()->common.name));}layout->addRow("名称",name);
    auto* depth=new QComboBox(dialog);depth->setObjectName("element-depth");depth->addItem("8 bit / 通道",32);depth->addItem("16 bit / 通道",64);if(create&&layer)depth->setCurrentIndex(PreferenceSettings().value("Data/NewLayerDlg/LayerBitCount",32).toInt()==64?1:0);if(layer)layout->addRow("精度",depth);else depth->hide();
    auto* keep=new QCheckBox("保留原对象",dialog);keep->setObjectName("element-keep-source");if(!create)layout->addRow(keep);else keep->hide();
    auto* adjust=new QComboBox(dialog);adjust->setObjectName("element-adjust-kind");adjust->addItem("亮度 / 对比度",1);adjust->addItem("色阶",2);adjust->addItem("色调曲线",4);layout->addRow("调整类型",adjust);
    std::array<QSpinBox*,3> rgb{};auto* colors=new QWidget(dialog);auto* row=new QHBoxLayout(colors);row->setContentsMargins(0,0,0,0);
    for(int i=0;i<3;++i){rgb[i]=new QSpinBox(colors);rgb[i]->setRange(0,255);rgb[i]->setObjectName(QString("element-color-%1").arg(i));row->addWidget(rgb[i]);}layout->addRow("固定颜色 RGB",colors);
    const auto controls=[&]{const auto f=family->currentData().toUInt();const bool adjusting=f==0x40000200||f==0x40000010;adjust->setVisible(adjusting);layout->labelForField(adjust)->setVisible(adjusting);colors->setVisible(create&&!layer&&(f&0x00200000u));layout->labelForField(colors)->setVisible(colors->isVisible());depth->setEnabled(layer&&(create||f==0x10000100));
        if(!create){const bool zero=layer?retas::layer_conversion_keep_source(data,f,false):retas::plane_conversion_keep_source(data.layers[data.current_layer],f,false);const bool one=layer?retas::layer_conversion_keep_source(data,f,true):retas::plane_conversion_keep_source(data.layers[data.current_layer],f,true);keep->setEnabled(zero!=one);if(zero==one)keep->setChecked(zero);}};
    connect(family,&QComboBox::currentIndexChanged,dialog,controls);controls();buttons(dialog,layout);
    if(!valid())return;const int dialog_result=dialog->exec();if(!dialog||!alive)return;
    if(create&&!layer){PreferenceSettings saved;const auto prefix=QString("Data/NewPlaneDlg/");saved.setValue(prefix+"LayerType",plane_owner_family);saved.setValue(prefix+"PlaneType",family->currentData().toUInt());saved.setValue(prefix+"PlaneBitCount",32);saved.setValue(prefix+"PlaneName",dialog_result==QDialog::Accepted?name->text():plane_initial_name);unsigned packed=0;if(dialog_result==QDialog::Accepted)packed=0xff000000u|unsigned(rgb[0]->value())|(unsigned(rgb[1]->value())<<8)|(unsigned(rgb[2]->value())<<16);saved.setValue(prefix+"PlaneColor",packed);}
    if(dialog_result!=QDialog::Accepted||!valid())return;
    const auto f=family->currentData().toUInt();const auto name_bytes=retas::encode_cp936(name->text().toStdString());
    if(create&&layer){PreferenceSettings saved;saved.setValue("Data/NewLayerDlg/LayerType",f);saved.setValue("Data/NewLayerDlg/LayerName",name->text());saved.setValue("Data/NewLayerDlg/LayerBitCount",depth->currentData().toInt());saved.setValue("Data/NewLayerDlg/LayerColor",0xff000000u);}

    retas::AdjustParameters parameters;parameters.kind=adjust->currentData().toInt()==2?retas::FilterKind::Level:adjust->currentData().toInt()==4?retas::FilterKind::ToneCurve:retas::FilterKind::Contrast;parameters.settings=retas::default_filter_settings(parameters.kind);
    if(create&&(f==0x40000200||f==0x40000010)){
        QPointer<FilterDialog> settings(new FilterDialog(static_cast<const retas::DocumentData*>(nullptr),parameters.kind,parameters.settings,this));const auto clean=qScopeGuard([&]{if(settings)delete settings.data();});
        if(settings->exec()!=QDialog::Accepted||!settings||!valid())return;parameters.settings=settings->settings();
    }
    retas::FrameParameters camera;
    if(create&&f==0x40002008){
        QPointer<QDialog> settings(new QDialog(this));const auto clean=qScopeGuard([&]{if(settings)delete settings.data();});settings->setObjectName("new-camera-settings-dialog");settings->setWindowTitle("摄影画框设置");auto* form=new QFormLayout(settings);
        auto* x=number(settings,0),*y=number(settings,0),*scale=number(settings,100,10,1000),*angle=number(settings,0,-36000,36000);x->setObjectName("camera-x");y->setObjectName("camera-y");scale->setObjectName("camera-scale");angle->setObjectName("camera-angle");form->addRow("X (px)",x);form->addRow("Y (px)",y);form->addRow("缩放 %",scale);form->addRow("旋转角度",angle);buttons(settings,form);
        if(settings->exec()!=QDialog::Accepted||!settings||!valid())return;camera={{int(x->value()),int(y->value())},scale->value(),angle->value()};
    }
    if(create){
        if(layer){retas::LayerCreateOptions options;options.family=f;options.depth=depth->currentData().toInt();options.name=name_bytes;options.adjust=parameters;
            auto created=retas::make_layer(data.base,options);const auto index=data.current_layer<0?0u:std::min(data.layers.size(),std::size_t(data.current_layer)+1);owner->insert_layer(index,std::move(created),"新建图层");}
        else{const auto li=std::size_t(data.current_layer);const auto& l=data.layers[li];std::uint64_t color=0xffff000000000000ull;for(int i=0;i<3;++i)color|=std::uint64_t(rgb[i]->value()*257)<<(16*i);
            auto created=retas::make_plane(l,f,name_bytes,color,parameters);if(f==0x40002008)created.specific=retas::encode_frame_parameters(camera);const auto index=(f&0x10000u)?l.planes.size():((f&0x20000u)||f==0x22100001u)?0u:l.current_plane<0?0u:std::min(l.planes.size(),std::size_t(l.current_plane)+1);owner->insert_plane(li,index,std::move(created),"新建平面");owner->data.layers[li].runtime_new_plane_type=f;}
    }else{
        if(layer)for(auto& source:data.layers)if(source.common.flags[2]&&source.common.flags[1]&&source.common.flags[0]!=1)
            for(auto& p:source.planes)if(!p.opaque&&p.family==0x40000004)cache_text_raster(p,{source.common.width,source.common.height},source.common.resolution);
        retas::ElementConvertOptions options{f,name_bytes,keep->isChecked(),depth->currentData().toInt()};owner->edit_layer_plane(layer?retas::LayerPlaneOperation::ConvertLayer:retas::LayerPlaneOperation::ConvertPlane,options,layer?"转换图层":"转换平面");}
    if(alive)refresh_document_views(owner.get());
}
void MainWindow::edit_plane_settings(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());const auto owner=settle_active_edit(canvas);
    if(!owner||!alive||!canvas||!retas::can_set_current_plane(owner->data))return;
    const auto li=std::size_t(owner->data.current_layer),pi=std::size_t(owner->data.layers[li].current_plane);const auto family=owner->data.layers[li].planes[pi].family;
    if(family==0x40000004){canvas->edit_current_text_settings();return;}
    const EditTargetSnapshot target(*owner);auto generation=owner->state_generation();auto specific=owner->data.layers[li].planes[pi].specific;
    const auto valid=[&]{return alive&&canvas&&canvas->document==owner&&active_canvas()==canvas&&owner->state_generation()==generation&&target.matches(*owner)&&document_views_ready(owner.get())&&owner->data.layers[li].planes[pi].specific==specific;};
    if(family==0x40000010){
        auto parameters=retas::decode_adjust_parameters(specific);
        //651B20: fixed helpers accept Setting without a modal or mutation.
        if(parameters.parameterless_kind)return;
        QPointer<FilterDialog> dialog(new FilterDialog(static_cast<const retas::DocumentData*>(nullptr),parameters.kind,parameters.settings,this));const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("adjust-plane-settings-dialog");
        if(dialog->exec()!=QDialog::Accepted||!dialog||!valid())return;parameters.settings=dialog->settings();owner->set_adjust_parameters(li,pi,parameters,"调整平面设置");
    }else if(family==0x40001008||family==0x40002008){
        owner->begin_frame_move({li,pi});const auto cancel=qScopeGuard([&]{if(owner->has_frame_move())try{owner->cancel_frame_move();if(alive)refresh_document_views(owner.get());}catch(...){}});generation=owner->state_generation();specific=owner->data.layers[li].planes[pi].specific;
        auto packet=retas::frame_settings(owner->data,{li,pi});QPointer<QDialog> dialog(new QDialog(this));const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("frame-plane-settings-dialog");dialog->setWindowTitle("画框设置");auto* layout=new QFormLayout(dialog);
        std::array<QDoubleSpinBox*,2> position{};std::array<QComboBox*,2> unit{};
        for(int i=0;i<2;++i){auto* row=new QWidget(dialog);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);position[i]=number(dialog,packet.position[i].value);position[i]->setObjectName(QString("frame-position-%1").arg(i));unit[i]=new QComboBox(dialog);for(const auto& item:{std::pair{"像素",0},std::pair{"厘米",1},std::pair{"毫米",2},std::pair{"英寸",3}})unit[i]->addItem(item.first,item.second);unit[i]->setCurrentIndex(unit[i]->findData(packet.position[i].unit));h->addWidget(position[i]);h->addWidget(unit[i]);layout->addRow(i?"Y":"X",row);}
        auto* scale=number(dialog,packet.scale,10,1000);scale->setObjectName("frame-scale");auto* angle=number(dialog,packet.angle,-36000,36000);angle->setObjectName("frame-angle");layout->addRow("缩放 %",scale);layout->addRow("旋转角度",angle);scale->setEnabled(family==0x40002008);angle->setEnabled(family==0x40002008);buttons(dialog,layout);
        if(dialog->exec()!=QDialog::Accepted||!dialog||!valid())return;for(int i=0;i<2;++i){packet.position[i].value=position[i]->value();packet.position[i].unit=unit[i]->currentData().toInt();}packet.scale=scale->value();packet.angle=angle->value();
        try{owner->apply_frame_settings(packet);owner->accept_frame_move("画框设置");}catch(...){owner->cancel_frame_move();throw;}
    }else{
        owner->begin_vanishing_point_move({li,pi});const auto cancel=qScopeGuard([&]{if(owner->has_vanishing_point_move())try{owner->cancel_vanishing_point_move();if(alive)refresh_document_views(owner.get());}catch(...){}});generation=owner->state_generation();specific=owner->data.layers[li].planes[pi].specific;
        auto parameters=retas::vanishing_point_parameters(owner->data,{li,pi});const auto pixels=retas::vanishing_point_pixels(parameters,owner->data.base.dpi);
        QPointer<QDialog> dialog(new QDialog(this));const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});bind_dialog_position(*dialog,"TanishingPointDlg");dialog->setObjectName("vanishing-plane-settings-dialog");dialog->setWindowTitle("消失点设置");auto* layout=new QFormLayout(dialog);
        auto* step=new QComboBox(dialog);step->setObjectName("vanishing-angle-step");for(int n:{1,5,10,15,30})step->addItem(QString::number(n),n);step->setCurrentIndex(step->findData(parameters.angle_step));layout->addRow("角度间隔",step);
        auto* opacity=new QSpinBox(dialog);opacity->setObjectName("vanishing-opacity");opacity->setRange(0,100);opacity->setValue(parameters.opacity);layout->addRow("不透明度",opacity);
        auto* color=new QPushButton("选择颜色",dialog);color->setObjectName("vanishing-color");layout->addRow("参考线颜色",color);auto selected_color=parameters.color;
        connect(color,&QPushButton::clicked,dialog,[&]{const auto picked=QColorDialog::getColor(QColor(selected_color&255,(selected_color>>8)&255,(selected_color>>16)&255),dialog);if(picked.isValid())selected_color=(selected_color&0xff000000u)|unsigned(picked.red())|(unsigned(picked.green())<<8)|(unsigned(picked.blue())<<16);});
        auto* table=new QTableWidget(int(parameters.points.size()),2,dialog);table->setObjectName("vanishing-points");table->setHorizontalHeaderLabels({"X (px)","Y (px)"});table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        for(int i=0;i<table->rowCount();++i){table->setItem(i,0,new QTableWidgetItem(QString::number(pixels[i].x)));table->item(i,0)->setData(Qt::UserRole,i);table->setItem(i,1,new QTableWidgetItem(QString::number(pixels[i].y)));}layout->addRow(table);
        auto* add=new QPushButton("添加消失点",dialog);add->setObjectName("vanishing-add-point");layout->addRow(add);connect(add,&QPushButton::clicked,table,[table]{if(table->rowCount()>=10)return;const int row=table->rowCount();table->insertRow(row);for(int i=0;i<2;++i)table->setItem(row,i,new QTableWidgetItem("0"));});
        auto* remove=new QPushButton("删除选中点",dialog);remove->setObjectName("vanishing-remove-point");layout->addRow(remove);connect(remove,&QPushButton::clicked,table,[table]{if(table->currentRow()>=0)table->removeRow(table->currentRow());});buttons(dialog,layout);
        if(dialog->exec()!=QDialog::Accepted||!dialog||!valid())return;parameters.angle_step=step->currentData().toInt();parameters.opacity=opacity->value();parameters.color=selected_color;const auto original_points=parameters.points;parameters.points.clear();
        for(int i=0;i<table->rowCount();++i){bool xok=false,yok=false;const int x=table->item(i,0)->text().toInt(&xok),y=table->item(i,1)->text().toInt(&yok);if(!xok||!yok)throw std::invalid_argument("消失点坐标无效");const auto identity=table->item(i,0)->data(Qt::UserRole);const int index=identity.isValid()?identity.toInt():-1;retas::VanishingPoint point;if(index>=0&&index<int(original_points.size()))point=original_points[index];if(index<0||pixels[index].x!=x)point.x={double(x),0,owner->data.base.dpi};if(index<0||pixels[index].y!=y)point.y={double(y),0,owner->data.base.dpi};parameters.points.push_back(point);}
        try{owner->apply_vanishing_point_parameters(parameters);owner->accept_vanishing_point_move("消失点设置");}catch(...){owner->cancel_vanishing_point_move();throw;}
    }
    if(alive)refresh_document_views(owner.get());
}
}
