#include "retas/capacity.hpp"
#include "print_workflow.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/preview.hpp"
#include "../../canvas/cel_print_image_internal.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QListWidget>
#include <QPageSetupDialog>
#include <QPainter>
#include <QPrintDialog>
#include "../preference_settings.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace paintman {
CelPrintSettings load_cel_print_settings(QSettings& saved){
    CelPrintSettings result;
    result.size_type=std::clamp(preference_value(saved,"CelPrintSetting/SizeType",1).toInt(),1,2);
    result.position_type=std::clamp(preference_value(saved,"CelPrintSetting/PosType",1).toInt(),1,5);
    const auto count=std::clamp(preference_value(saved,"CelPrintSetting/ListSize",0).toInt(),0,INT32_MAX);
    for(int i=0;i<count;++i)result.excluded_families.push_back(preference_value(saved,QString("CelPrintSetting/NotPrint-%1").arg(i),0).toUInt());
    return result;
}
void store_cel_print_settings(QSettings& saved,const CelPrintSettings& value){
    saved.remove("CelPrintSetting");set_preference_value(saved,"CelPrintSetting/SizeType",value.size_type);set_preference_value(saved,"CelPrintSetting/PosType",value.position_type);
    set_preference_value(saved,"CelPrintSetting/ListSize",int(value.excluded_families.size()));
    for(std::size_t i=0;i<value.excluded_families.size();++i)set_preference_value(saved,QString("CelPrintSetting/NotPrint-%1").arg(i),value.excluded_families[i]);
}
namespace {
void validate(const CelPrintSettings& value){if(value.size_type<1||value.size_type>2||value.position_type<1||value.position_type>5)throw std::invalid_argument("无效的打印参数。");if(value.excluded_families.size()>INT32_MAX)throw std::length_error("CEL print NotPrint list count overflow");}
}
QImage cel_print_image(const retas::DocumentData& source,const CelPrintSettings& settings,QSize output_size){
    return cel_print_image(source,settings,output_size,retas::CelPrintPlaneMode::Color);
}
QImage cel_print_image(const retas::DocumentData& source,const CelPrintSettings& settings,QSize output_size,retas::CelPrintPlaneMode plane_mode){
    validate(settings);
    if(plane_mode!=retas::CelPrintPlaneMode::Color&&plane_mode!=retas::CelPrintPlaneMode::LayerPalette)
        throw std::invalid_argument("Invalid CEL print plane mode");
    retas::cel_print_detail::FrameColors colors;
    if(std::any_of(source.layers.begin(),source.layers.end(),[](const auto& l){return l.family==0x40001000u;})){
        PreferenceSettings saved;colors.standard=preference_value(saved,"PrefInfo/StandardFrameColor",qulonglong{colors.standard}).toULongLong();colors.camera=preference_value(saved,"PrefInfo/CameraFrameColor",qulonglong{colors.camera}).toULongLong();
    }
    const bool fonts_available=retas::text_font_backend_available();
    const auto excluded=[&](std::uint32_t family){return std::find(settings.excluded_families.begin(),settings.excluded_families.end(),family)!=settings.excluded_families.end();};
    const bool keep_text=!excluded(0x40000800u),keep_indication=!excluded(0x48040800u);
    const bool retained_text=std::any_of(source.layers.begin(),source.layers.end(),[&](const auto& l){return (keep_text&&l.family==0x40000800u)||(keep_indication&&l.family==0x48040800u);});
    if(fonts_available||plane_mode==retas::CelPrintPlaneMode::LayerPalette||(!settings.excluded_families.empty()&&!retained_text))
    if(auto prepared=retas::cel_print_detail::prepare(source,fonts_available?retas::CelPrintTextFonts::Qt:retas::CelPrintTextFonts::None,colors,plane_mode,settings.excluded_families,{})){
        auto& pixels=prepared->pixels;auto& budget=prepared->budget;
        // Qt's ARGB32 scaler can round partial-alpha RGB through SourceOver.
        // Preserve the existing opaque-before-scale path when no Frame draws.
        if(prepared->frames.empty())retas::cel_print_detail::finish(pixels,budget);
        budget.allocate(std::uint64_t(pixels.width)*pixels.height*4);budget.visit(std::uint64_t(pixels.width)*pixels.height);
        QImage image(pixels.width,pixels.height,QImage::Format_ARGB32);if(image.isNull())throw std::bad_alloc();
        for(int y=0;y<image.height();++y){budget.poll();auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<image.width();++x){const auto p=pixels.pixel(x,y);row[x]=qRgba(p.r>>8,p.g>>8,p.b>>8,p.a>>8);}}
        if(output_size.isValid()&&output_size!=image.size()){
            const auto count=std::uint64_t(output_size.width())*output_size.height();budget.allocate(count*4);budget.visit(count);
            image=image.scaled(output_size,Qt::IgnoreAspectRatio,Qt::FastTransformation);if(image.isNull())throw std::bad_alloc();
        }
        budget.visit(std::uint64_t(image.width())*image.height());
        retas::cel_print_detail::draw_frames(prepared->frames,pixels.width,pixels.height,image.width(),image.height(),budget,
            [&](int x,int y){const auto p=image.pixel(x,y);return retas::Pixel::rgba8(qRed(p),qGreen(p),qBlue(p),qAlpha(p));},
            [&](int x,int y,retas::Pixel p){reinterpret_cast<QRgb*>(image.scanLine(y))[x]=qRgba(p.r/257,p.g/257,p.b/257,p.a/257);});
        for(int y=0;y<image.height();++y){budget.poll();auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<image.width();++x)row[x]=qAlpha(row[x])?row[x]|0xff000000u:0xffffffffu;}
        return image;
    }
    if(plane_mode==retas::CelPrintPlaneMode::LayerPalette)
        throw std::invalid_argument("Unsupported CEL print LAYP graph");
    auto data=source;std::vector<retas::Layer> layers;
    for(std::size_t i=0;i<data.layers.size();++i)if(std::find(settings.excluded_families.begin(),settings.excluded_families.end(),data.layers[i].family)==settings.excluded_families.end())layers.push_back(std::move(data.layers[i]));
    data.layers=std::move(layers);
    const auto admitted=data;std::erase_if(data.layers,[](const auto& layer){return layer.family==0x40001000;});
    if(data.has_unrendered_content())throw std::invalid_argument("画稿含有尚未恢复的内容，无法完整打印。");
    const auto pixels=std::uint64_t(data.base.width())*std::uint64_t(data.base.height());
    if(pixels>retas::capacity::pixels)throw std::length_error("打印图像超过处理范围。");
    const auto bounds=retas::Rect{0,0,data.base.width(),data.base.height()};const auto preview=retas::PreviewScene(data).render_layers(bounds);
    QImage image(bounds.width,bounds.height,QImage::Format_ARGB32);if(image.isNull())throw std::bad_alloc();
    for(int y=0;y<image.height();++y){auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<image.width();++x){const auto p=preview.pixel(x,y);row[x]=qRgba(p.r,p.g,p.b,p.a);}}
    if(output_size.isValid()&&output_size!=image.size()){
        if(std::uint64_t(output_size.width())*output_size.height()>retas::capacity::pixels)throw std::length_error("打印图像超过处理范围。");image=image.scaled(output_size,Qt::IgnoreAspectRatio,Qt::FastTransformation);if(image.isNull())throw std::bad_alloc();
    }
    draw_print_frames(image,admitted,{bounds.width,bounds.height});
    // The compositor/Frame cache is complement-of-white, already resolved on
    // white paper. Interpreting its alpha as straight RGBA would attenuate twice.
    for(int y=0;y<image.height();++y){auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<image.width();++x)row[x]|=0xff000000u;}return image;
}
QRect cel_print_target(QRect page,QSize image,double document_dpi,double printer_dpi,const CelPrintSettings& settings){
    validate(settings);if(page.isEmpty()||image.isEmpty()||!std::isfinite(document_dpi)||document_dpi<=0||!std::isfinite(printer_dpi)||printer_dpi<=0)throw std::invalid_argument("无效的打印尺寸或分辨率。");
    QSize size;
    if(settings.size_type==1){size=image;size.scale(page.size(),Qt::KeepAspectRatio);}
    else{
        const auto width=image.width()*printer_dpi/document_dpi,height=image.height()*printer_dpi/document_dpi;
        if(!std::isfinite(width)||!std::isfinite(height)||width<1||height<1||width>std::numeric_limits<int>::max()/2||height>std::numeric_limits<int>::max()/2)throw std::length_error("打印尺寸超过处理范围。");
        size={int(width),int(height)};
    }
    int x=0,y=0;switch(settings.position_type){
        case 2:x=page.width()-size.width();break;
        case 3:x=page.width()-size.width();y=page.height()-size.height();break;
        case 4:y=page.height()-size.height();break;
        case 5:x=page.width()/2-size.width()/2;y=page.height()/2-size.height()/2;break;
    }
    return {page.topLeft()+QPoint(x,y),size};
}
void PrintWorkflow::copy_to(QPrinter& target) const {target.setPrinterName(printer_.printerName());target.setResolution(printer_.resolution());target.setPageLayout(printer_.pageLayout());target.setColorMode(printer_.colorMode());target.setDuplex(printer_.duplex());target.setCopyCount(printer_.copyCount());target.setCollateCopies(printer_.collateCopies());}
void PrintWorkflow::adopt(const QPrinter& source){printer_.setPrinterName(source.printerName());printer_.setResolution(source.resolution());printer_.setPageLayout(source.pageLayout());printer_.setColorMode(source.colorMode());printer_.setDuplex(source.duplex());printer_.setCopyCount(source.copyCount());printer_.setCollateCopies(source.collateCopies());}
void PrintWorkflow::page_setup(QWidget* parent){QPrinter pending(QPrinter::HighResolution);copy_to(pending);QPageSetupDialog dialog(&pending,parent);dialog.setObjectName("file-page-setting");if(dialog.exec()==QDialog::Accepted)adopt(pending);}
void PrintWorkflow::edit_cel_settings(QWidget* parent){
    PreferenceSettings saved;auto value=load_cel_print_settings(saved);
    QDialog dialog(parent);dialog.setObjectName("file-print-setting");dialog.setWindowTitle("画稿打印设置");QFormLayout layout(&dialog);
    QComboBox size,position;size.setObjectName("print-size-type");position.setObjectName("print-position-type");
    size.addItems({"适合页面","实际尺寸"});size.setCurrentIndex(value.size_type-1);position.addItems({"左上","右上","右下","左下","居中"});position.setCurrentIndex(value.position_type-1);
    layout.addRow("大小",&size);layout.addRow("位置",&position);
    QCheckBox frame("打印相机框");frame.setObjectName("print-frame");
    frame.setChecked(std::find(value.excluded_families.begin(),value.excluded_families.end(),0x40001000u)==value.excluded_families.end());layout.addRow(&frame);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()==QDialog::Accepted){value.size_type=size.currentIndex()+1;value.position_type=position.currentIndex()+1;value.excluded_families.clear();if(!frame.isChecked())value.excluded_families.push_back(0x40001000u);}
    // Native settings destructor also writes loaded values on cancel.
    store_cel_print_settings(saved,value);
}
bool PrintWorkflow::render(QPrinter& printer,const retas::DocumentData& data,const CelPrintSettings& value,const QString& title){
    const auto printable=printer.pageLayout().paintRectPixels(printer.resolution());
    const QRect page=printer.fullPage()?printable:QRect(QPoint(),printable.size());
    const auto target=cel_print_target(page,{data.base.width(),data.base.height()},data.base.dialog_dpi,printer.resolution(),value);
    const auto image=cel_print_image(data,value,target.size());
    printer.setDocName(title);QPainter painter;if(!painter.begin(&printer))throw std::runtime_error("无法开始打印。");
    painter.setClipRect(page);
    const auto copies=printer.supportsMultipleCopies()?1:printer.copyCount();
    if(copies<1)throw std::length_error("打印份数超过处理范围。");
    for(int i=0;i<copies;++i){if(i&&!printer.newPage())throw std::runtime_error("无法开始下一打印页。");painter.drawImage(target,image);}
    if(!painter.end()||printer.printerState()==QPrinter::Error||printer.printerState()==QPrinter::Aborted)throw std::runtime_error("打印未完成。");return true;
}
bool PrintWorkflow::print_cel(QWidget* parent,const retas::DocumentData& data,const QString& title){
    PreferenceSettings saved;const auto value=load_cel_print_settings(saved);
    QPrinter pending(QPrinter::HighResolution);copy_to(pending);QPrintDialog dialog(&pending,parent);dialog.setObjectName("file-print");
    dialog.setOption(QAbstractPrintDialog::PrintToFile,false);dialog.setOption(QAbstractPrintDialog::PrintSelection,false);dialog.setOption(QAbstractPrintDialog::PrintPageRange,false);
    const auto accepted=dialog.exec()==QDialog::Accepted;store_cel_print_settings(saved,value);if(!accepted)return false;
    adopt(pending);return render(pending,data,value,title);
}
}
