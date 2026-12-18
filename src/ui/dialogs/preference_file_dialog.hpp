#pragma once
#include "retas/capacity.hpp"
#include "../preference_settings.hpp"
#include "../io/svd_import_settings.hpp"
#include <QPushButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
#include <QCheckBox>
#include <QLabel>
#include <QGridLayout>
#include "../io/image_io.hpp"
#include "../platform_paths.hpp"
#include "retas/model_thumbnail.hpp"
#include "retas/document.hpp"

namespace paintman {
inline void restore_preference_file_dialog(QFileDialog& dialog,const char* owner,const QString& initial={}){
    PreferenceSettings settings;const auto prefix="InitialFolder/"+QString(owner)+"/";
    const auto directory=settings.value(prefix+"InitialFolderPath").toString();
    if(initial.isEmpty()&&!directory.isEmpty())dialog.setDirectory(directory);
    const auto filters=dialog.nameFilters();const int index=settings.value(prefix+"InitialFolderIndex",1).toInt();
    if(index>0&&index<=filters.size())dialog.selectNameFilter(filters[index-1]);
}
inline void remember_preference_file_dialog(const QFileDialog& dialog,const char* owner){
    PreferenceSettings settings;const auto prefix="InitialFolder/"+QString(owner)+"/";
    settings.setValue(prefix+"InitialFolderPath",dialog.directory().absolutePath());
    const int filter=dialog.nameFilters().indexOf(dialog.selectedNameFilter());
    if(dialog.fileMode()!=QFileDialog::Directory&&filter>=0)settings.setValue(prefix+"InitialFolderIndex",filter+1);
}
inline void attach_image_preview(QFileDialog& dialog){
    dialog.setOption(QFileDialog::DontUseNativeDialog,true);
    auto* layout=qobject_cast<QGridLayout*>(dialog.layout());if(!layout)return;
    auto* enabled=new QCheckBox("图像预览",&dialog);enabled->setObjectName("image-file-preview-enabled");enabled->setChecked(PreferenceSettings().value("Data/ImageFileDlg/OpenFilePreview",1).toInt()!=0);
    auto* preview=new QLabel(&dialog);preview->setObjectName("image-file-preview");preview->setMinimumSize(128,96);preview->setAlignment(Qt::AlignCenter);layout->addWidget(enabled,layout->rowCount(),0);layout->addWidget(preview,layout->rowCount()-1,1);
    auto* svd=new QPushButton("SVD 导入设置…",&dialog);svd->setObjectName("svd-settings-button");svd->hide();
    layout->addWidget(svd,layout->rowCount(),0,1,2);
    auto selected=std::make_shared<QString>();const auto refresh=[enabled,preview,selected,svd]{preview->clear();
        svd->setVisible(QFileInfo(*selected).suffix().compare("svd",Qt::CaseInsensitive)==0);if(!enabled->isChecked()||selected->isEmpty())return;try{
        const QFileInfo file(*selected);if(!file.isFile()||file.size()>retas::capacity::bytes)return;const auto extension=file.suffix().toLower();const auto container=extension=="cel"?retas::ModelThumbnailContainer::Cel:extension=="dga"?retas::ModelThumbnailContainer::Dga:retas::ModelThumbnailContainer::Generic;
        const auto bytes=retas::read_file(native_path(*selected));
        auto thumbnail=extension=="svd"?std::optional<retas::ModelThumbnail>{}:retas::read_model_thumbnail(bytes,container);if(!thumbnail&&container==retas::ModelThumbnailContainer::Generic)thumbnail=retas::make_model_thumbnail(decode_image(extension,bytes));if(!thumbnail||!thumbnail->image)return;
        const auto& raster=*thumbnail->image;QImage image(raster.width,raster.height,QImage::Format_ARGB32);for(int y=0;y<raster.height;++y)for(int x=0;x<raster.width;++x){const auto pixel=raster.pixel(x,y);image.setPixelColor(x,y,QColor(pixel.r>>8,pixel.g>>8,pixel.b>>8,pixel.a>>8));}preview->setPixmap(QPixmap::fromImage(image));
    }catch(const std::exception&){preview->clear();}};
    QObject::connect(svd,&QPushButton::clicked,&dialog,[parent=QPointer<QFileDialog>(&dialog),selected,preview,refresh]{
        try{edit_svd_import_settings(parent,*selected);if(parent)refresh();}
        catch(const std::exception& e){if(parent)preview->setText(QString::fromUtf8(e.what()));}
    });
    QObject::connect(&dialog,&QFileDialog::currentChanged,&dialog,[selected,refresh](const QString& path){*selected=path;refresh();});
    QObject::connect(enabled,&QCheckBox::toggled,&dialog,[enabled,preview,refresh](bool value){try{PreferenceSettings().setValue("Data/ImageFileDlg/OpenFilePreview",int(value));refresh();}catch(const std::exception& e){preview->setText(QString::fromUtf8(e.what()));}});
}
inline QStringList preference_files(const char* owner,QWidget* parent,const QString& caption,const QString& initial,const QString& filters,QString* selected,bool save,bool many=false,bool directory=false){
    QPointer<QFileDialog> dialog=new QFileDialog(parent,caption,initial,filters);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setAcceptMode(save?QFileDialog::AcceptSave:QFileDialog::AcceptOpen);
    dialog->setFileMode(directory?QFileDialog::Directory:save?QFileDialog::AnyFile:many?QFileDialog::ExistingFiles:QFileDialog::ExistingFile);
    if(!save&&!directory&&(QString(owner)=="OpenImage"||QString(owner)=="OpenSub"||QString(owner)=="LightTable"))attach_image_preview(*dialog);
    QPointer<QCheckBox> white;std::function<void()> update_white;
    if(save&&(QString(owner)=="SaveImage"||QString(owner)=="ExportImage")){
        dialog->setOption(QFileDialog::DontUseNativeDialog,true);white=new QCheckBox("白色背景",dialog);white->setObjectName("image-file-white-background");white->setChecked(false);if(auto* layout=qobject_cast<QGridLayout*>(dialog->layout()))layout->addWidget(white,layout->rowCount(),0,1,2);
        const auto choice=std::make_shared<bool>(false);QObject::connect(white,&QCheckBox::clicked,dialog,[choice](bool value){*choice=value;});update_white=[white,dialog,choice]{if(!white||!dialog)return;const auto filter=dialog->selectedNameFilter();const auto suffix=QFileInfo(dialog->selectedFiles().value(0)).suffix().toLower();const bool native=suffix.isEmpty()?(filter.contains("*.cel",Qt::CaseInsensitive)||filter.contains("*.dga",Qt::CaseInsensitive)):(suffix=="cel"||suffix=="dga");const bool alpha=PreferenceSettings().value("Data/AppColor/UseAlpha",0).toInt()!=0;white->setEnabled(!native&&alpha);white->setChecked(!native&&(!alpha||*choice));};QObject::connect(dialog,&QFileDialog::filterSelected,dialog,[update_white]{update_white();});QObject::connect(dialog,&QFileDialog::currentChanged,dialog,[update_white]{update_white();});
    }
    restore_preference_file_dialog(*dialog,owner,initial);if(selected&&!selected->isEmpty())dialog->selectNameFilter(*selected);if(update_white)update_white();
    const auto accepted=dialog->exec();if(!dialog||accepted!=QDialog::Accepted)return {};remember_preference_file_dialog(*dialog,owner);if(update_white)update_white();if(white)PreferenceSettings().setValue("Data/ImageFileDlg/SaveFileWhiteBack",int(white->isChecked()));
    if(selected)*selected=dialog->selectedNameFilter();return dialog->selectedFiles();
}
inline QString preference_open_file(const char* owner,QWidget* parent,const QString& caption,const QString& initial={},const QString& filters={},QString* selected=nullptr){return preference_files(owner,parent,caption,initial,filters,selected,false).value(0);}
inline QStringList preference_open_files(const char* owner,QWidget* parent,const QString& caption,const QString& initial={},const QString& filters={}){return preference_files(owner,parent,caption,initial,filters,nullptr,false,true);}
inline QString preference_save_file(const char* owner,QWidget* parent,const QString& caption,const QString& initial={},const QString& filters={},QString* selected=nullptr){return preference_files(owner,parent,caption,initial,filters,selected,true).value(0);}
inline QString preference_directory(const char* owner,QWidget* parent,const QString& caption,const QString& initial={}){return preference_files(owner,parent,caption,initial,{},nullptr,false,false,true).value(0);}
}
