#include "retas/capacity.hpp"
#include "svd_import_settings.hpp"
#include "../platform_paths.hpp"
#include "retas/document.hpp"
#include "retas/numeric.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QPointer>
#include <QScopeGuard>
#include <QSpinBox>
#include <cmath>

namespace paintman {
SvdImportSettings svd_import_settings(){
    const auto block=PreferenceSettings().value("svd/FPIData").toByteArray();
    if(block.size()!=24)return {};
    retas::Reader r(std::span(reinterpret_cast<const std::uint8_t*>(block.data()),24),retas::Endian::Little);
    return {r.f64(),r.i32(),r.i32(),r.i32(),r.i32()};
}
QSize svd_import_size(std::span<const std::uint8_t> bytes,const SvdImportSettings& settings){
    const auto size=retas::svd_image_size(bytes,settings);
    return {size[0],size[1]};
}
void edit_svd_import_settings(QWidget* parent,const QString& path){
    if(QFileInfo(path).size()>retas::capacity::bytes)throw std::length_error("SVD 尺寸预览超过文件大小限制。");
    const auto bytes=retas::read_file(native_path(path));
    const auto initial=svd_import_settings();
    QPointer<QDialog> dialog=new QDialog(parent);const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setWindowTitle("STYLOS 矢量图导入设置");dialog->setObjectName("svd-import-settings");
    auto* form=new QFormLayout(dialog);auto* dpi=new QSpinBox(dialog);dpi->setObjectName("svd-dpi");
    dpi->setRange(20,1440);dpi->setValue(std::isfinite(initial.dpi)?int(std::clamp(initial.dpi,20.,1440.)):144);
    form->addRow("栅格化 DPI",dpi);
    const char* labels[]{"裁剪到上色画框","显示画框","显示指示","抗锯齿"};
    const std::int32_t values[]{initial.clip,initial.frame,initial.direction,initial.antialias};
    std::array<QCheckBox*,4> flags;
    for(int i=0;i<4;++i){flags[i]=new QCheckBox(labels[i],dialog);flags[i]->setChecked(values[i]!=0);form->addRow(flags[i]);}
    auto* result=new QLabel(dialog);form->addRow("导入尺寸",result);
    const auto selected=[&]{return SvdImportSettings{double(dpi->value()),flags[0]->isChecked(),flags[1]->isChecked(),flags[2]->isChecked(),flags[3]->isChecked()};};
    const auto preview=[&]{try{const auto size=svd_import_size(bytes,selected());result->setText(QString("%1 × %2 px").arg(size.width()).arg(size.height()));}
        catch(const std::exception& e){result->setText(QString::fromUtf8(e.what()));}};
    QObject::connect(dpi,&QSpinBox::valueChanged,dialog,preview);QObject::connect(flags[0],&QCheckBox::toggled,dialog,preview);preview();
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog)return;
    const auto out=selected();retas::Writer w(retas::Endian::Little);w.f64(out.dpi);
    for(int v:{out.clip,out.frame,out.direction,out.antialias})w.i32(v);
    PreferenceSettings().setValue("svd/FPIData",QByteArray(reinterpret_cast<const char*>(w.data.data()),w.data.size()));flush_native_preferences();
}
}
