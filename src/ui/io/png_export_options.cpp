#include "png_export_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPointer>
#include <QVBoxLayout>
namespace paintman {
std::optional<retas::PngSettings> choose_png_settings(QWidget* parent,retas::PngSettings initial){
    QPointer<QDialog> dialog=new QDialog(parent);
    dialog->setObjectName("png-export-settings");
    dialog->setWindowTitle("PNG 导出设置");
    auto* layout=new QVBoxLayout(dialog);
    auto* wide=new QCheckBox("16 位／通道（RGBA）",dialog);
    wide->setObjectName("png-export-16bit");
    wide->setChecked(initial.write_16bit);
    layout->addWidget(wide);
    auto* filter=new QComboBox(dialog);
    filter->setObjectName("png-export-filter");
    filter->addItem("无滤波",unsigned(retas::PngFilter::None));
    filter->addItem("左侧差分（Sub）",unsigned(retas::PngFilter::Sub));
    filter->addItem("上方差分（Up）",unsigned(retas::PngFilter::Up));
    filter->addItem("平均差分（Average）",unsigned(retas::PngFilter::Average));
    filter->addItem("Paeth 预测",unsigned(retas::PngFilter::Paeth));
    const auto index=filter->findData(unsigned(initial.filter));
    filter->setCurrentIndex(index<0?0:index);
    layout->addWidget(filter);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);
    QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    layout->addWidget(buttons);
    const auto result=dialog->exec();
    if(!dialog)return std::nullopt;
    const std::optional<retas::PngSettings> selected=result==QDialog::Accepted
        ?std::optional<retas::PngSettings>({retas::PngFilter(filter->currentData().toUInt()),wide->isChecked()}):std::nullopt;
    delete dialog.data();
    return selected;
}
}
