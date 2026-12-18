#include "../workflow/tool_shortcut.hpp"
#include "retas/capacity.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "options/stylos_pen_options.hpp"
#include "panels/batch_palette.hpp"
#include "panels/native_layer_palette.hpp"
#include "panels/color_locator.hpp"
#include "dialogs/raster_export_dialog.hpp"
#include "native_palette_placement.hpp"
#include "window_preferences.hpp"
#include "options/extended_tool_options.hpp"
#include "retas/vector_line_smooth_command.hpp"
#include "dialogs/preference_file_dialog.hpp"
#include "retas/text_font_backend.hpp"
#include "main_window.hpp"
#include "icons.hpp"
#include "workspace_chrome.hpp"
#include "retas/color_replace_transaction.hpp"
#include "retas/layer_plane.hpp"
#include "retas/selection_color.hpp"
#include "io/print_workflow.hpp"
#include "retas/raster_stroke_session.hpp"
#include "canvas/edit_target_snapshot.hpp"
#include "io/selection_clipboard.hpp"
#include "dialogs/grid_settings_dialog.hpp"
#include "dialogs/color_chart_editor.hpp"
#include "dialogs/score_editor.hpp"
#include "panels/color_palette.hpp"
#include "dialogs/color_replace_dialog.hpp"
#include "dialogs/color_replace_source_dialog.hpp"
#include "options/fill_options.hpp"
#include "options/geometry_tool_options.hpp"
#include "options/line_color_options.hpp"
#include "options/select_lasso_options.hpp"
#include "options/select_rect_options.hpp"
#include "options/select_wand_options.hpp"
#include "options/select_trace_options.hpp"
#include "options/raster_stroke_options.hpp"
#include "options/eraser_options.hpp"
#include "io/png_export_options.hpp"
#include "options/line_volume_options.hpp"
#include "options/joint_line_options.hpp"
#include "options/filter_tool_options.hpp"
#include "options/spuit_options.hpp"
#include "options/layer_move_options.hpp"
#include "dialogs/filter_dialog.hpp"
#include "panels/light_table.hpp"
#include "panels/layer_tree.hpp"
#include "document_return_handle.hpp"
#include <QRubberBand>
#include <QHBoxLayout>
#include "platform_paths.hpp"
#include "dialogs/plane_split_dialog.hpp"
#include "panels/reference_panel.hpp"
#include "panels/sequence_panel.hpp"
#include "sidebar_workspace.hpp"
#include "workspace_geometry.hpp"
#include "retas/color_chart.hpp"
#include "retas/filters.hpp"
#include "retas/legacy_text.hpp"
#include "retas/line_color.hpp"
#include "retas/airbrush_effect.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <QActionGroup>
#include <QApplication>
#include <QScopeGuard>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDataStream>
#include <QDockWidget>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QEventLoop>
#include <QScopedValueRollback>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QShowEvent>
#include <QWindow>
#include <QLabel>
#include <QLineEdit>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QAbstractSpinBox>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QScreen>
#include <QPainter>
#include <QPrintDialog>
#include <QPointer>
#include <QProgressDialog>
#include <QProgressBar>
#include <QPushButton>
#include <QPrinter>
#include "preference_settings.hpp"
#include "dialogs/preferences_dialog.hpp"
#include "dialogs/pressure_dialog.hpp"
#include "retas/paper_preferences.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QFrame>
#include <QRegularExpression>
#include <QToolButton>
#include <QTreeWidget>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <filesystem>
#include <future>
#include <map>
#include <limits>
#include <set>

namespace paintman {
struct FilterState {
    std::map<retas::FilterKind,retas::FilterSettings> settings;
    std::optional<retas::FilterKind> repeat;
};
namespace {
retas::PngSettings png_export_settings(){
    PreferenceSettings settings;const auto value=settings.value("export/png/filter",8).toUInt();
    const auto filter=value==8||value==16||value==32||value==64||value==128
        ?retas::PngFilter(value):retas::PngFilter::None;
    return {filter,settings.value("export/png/16bit",false).toBool()};
}
void persist_png_settings(const ImageExportOptions& options){
    PreferenceSettings settings;settings.setValue("export/png/16bit",options.png_16bit);
    settings.setValue("export/png/filter",unsigned(options.png_filter));
}
struct PngExportProgress {
    QPointer<QDialog> dialog;
    retas::PngWriteContext context;
    PngExportProgress(QWidget* parent,const QString& extension,int width,int height,std::function<bool()> current){
        if(extension!="png"||(width<=4000&&height<=4000)||height<=100)return;
        dialog=new QDialog(parent);dialog->setWindowTitle("导出 PNG");
        dialog->setObjectName("png-export-progress");dialog->setWindowModality(Qt::WindowModal);
        auto* layout=new QVBoxLayout(dialog);layout->addWidget(new QLabel("正在准备 PNG 图像…",dialog));
        QPointer<QProgressBar> bar=new QProgressBar(dialog);bar->setRange(0,height);layout->addWidget(bar);
        auto* cancel=new QPushButton("取消",dialog);layout->addWidget(cancel);
        const auto cancelled=std::make_shared<bool>(false);
        QObject::connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
        QObject::connect(dialog,&QDialog::rejected,dialog,[cancelled]{*cancelled=true;});
        const auto guarded=dialog;
        context.progress=[guarded,bar](std::size_t rows,std::size_t){
            if(!guarded||!bar)return;bar->setValue(int(rows));
            if(!guarded)return;guarded->show();
            // Pump after widget calls return: events may delete the parent and
            // dialog. Only guarded handles are consulted at the cancel boundary.
            QApplication::processEvents(QEventLoop::AllEvents);
        };
        context.cancelled=[guarded,cancelled,current=std::move(current)]{return !guarded||*cancelled||!current();};
    }
    ~PngExportProgress(){if(dialog)delete dialog.data();}
};
// Native66D920: selection state, visible enabled owner, visible current
// plane; vector menus admit only the first Paint alias. Worker admission is
// checked separately so malformed/opaque payloads never reach a writer.
bool close_fill_menu_target(const retas::Document& document){
    const auto& data=document.data;
    if(!document.region_selection.active()||data.current_layer<0||data.current_layer>=int(data.layers.size()))return false;
    const auto& owner=data.layers[std::size_t(data.current_layer)];const auto* plane=data.active_plane();
    return !owner.opaque&&owner.common.flags[1]&&owner.common.width>0&&owner.common.height>0&&plane&&!plane->opaque&&plane->common.flags[1]
        &&!(plane->family&0x40000000u)&&(!(plane->family&0x20000000u)||plane->family==0x22100001u)
        &&(plane->raster?retas::raster_stroke_surface_supported(*plane->raster):plane->family==0x22100001u);
}
bool same_resolution_menu_target(const retas::DocumentData& data){
    if(data.current_layer<0||data.current_layer>=int(data.layers.size()))return false;
    const auto& layer=data.layers[std::size_t(data.current_layer)];const auto* plane=data.active_plane();
    const auto dpi=data.base.dpi;
    return plane&&plane->raster&&std::isfinite(dpi)&&dpi>0&&layer.common.resolution==dpi
        &&plane->common.resolution==dpi&&plane->raster->resolution==dpi;
}
retas::Rect menu_selection_bounds(const retas::Document& document){
    auto selection=document.region_selection;
    // These three native menus retain the selection carrier point even for
    // state 0: child-page bounds still map through selectionOrigin-ownerOrigin.
    // Gaussian instead clips against an independently mapped document page.
    if(!selection.active())selection.bounds={0,0,document.data.base.width(),document.data.base.height()};
    return selection.document_bounds();
}
retas::Rect gaussian_menu_bounds(const retas::Document& document){
    const auto width=document.data.base.width(),height=document.data.base.height();
    if(!document.region_selection.active())return {0,0,width,height};
    const auto r=document.region_selection.document_bounds();
    const auto left=std::clamp<std::int64_t>(r.x,0,width),top=std::clamp<std::int64_t>(r.y,0,height);
    const auto right=std::clamp<std::int64_t>(std::int64_t(r.x)+std::max(0,r.width),left,width);
    const auto bottom=std::clamp<std::int64_t>(std::int64_t(r.y)+std::max(0,r.height),top,height);
    return {int(left),int(top),int(right-left),int(bottom-top)};
}
std::optional<retas::Rect> filter_menu_bounds(const retas::Document& document,retas::FilterKind kind){
    if(kind==retas::FilterKind::GaussianBlur)return gaussian_menu_bounds(document);
    const auto& selection=document.region_selection;
    if(kind==retas::FilterKind::Dust){
        //6618A0 retains state1 bounds. State0 instead uses the actual
        //selection carrier offscreen rectangle, with its retained origin.
        if(selection.active())return selection.document_bounds();
        const auto size=retas::selection_carrier_size(selection,document.data.base.width(),document.data.base.height());
        return retas::Rect{selection.origin[0],selection.origin[1],size[0],size[1]};
    }
    if(int(selection.state)>=2)return selection.document_bounds();
    return {};
}
std::optional<retas::RasterSelection> menu_selection_mask(const retas::Document& document){
    const auto& selection=document.region_selection;
    if(selection.state!=retas::SelectionLayerState::Mask&&selection.state!=retas::SelectionLayerState::VectorIndicated)return {};
    const auto& layer=document.data.layers.at(std::size_t(document.data.current_layer));
    const auto* plane=document.data.active_plane();const auto dpi=document.data.base.dpi;
    if(!plane||!plane->raster||!std::isfinite(dpi)||dpi<=0||layer.common.resolution!=dpi
        ||plane->common.resolution!=dpi||plane->raster->resolution!=dpi)
        throw std::invalid_argument("菜单选区的不同分辨率映射尚未接入。");
    // A menu runner may visit larger siblings. Keep owner-space coverage;
    // each worker clips to its own raster instead of the active plane's size.
    return retas::project_selection(selection,{layer.common.x,layer.common.y},
        std::numeric_limits<int>::max(),std::numeric_limits<int>::max());
}
retas::Rect line_edit_bounds(const retas::DocumentData& data,const std::optional<retas::Rect>& selected,bool joint_line){
    const auto& layer=data.layers.at(std::size_t(data.current_layer));
    const auto source=selected.value_or(retas::Rect{0,0,data.base.width(),data.base.height()});
    const auto x=std::int64_t(source.x)-layer.common.x,y=std::int64_t(source.y)-layer.common.y;
    // The reference owner is the document's selection surface. JINT first
    // intersects its bounds with the current owner; LVOL clips in each worker.
    // Child-plane metadata origins are not another coordinate translation.
    const auto right_limit=joint_line?layer.common.width:std::numeric_limits<int>::max();
    const auto bottom_limit=joint_line?layer.common.height:std::numeric_limits<int>::max();
    const auto left=std::max<std::int64_t>(0,x),top=std::max<std::int64_t>(0,y);
    const auto right=std::min<std::int64_t>(right_limit,x+std::max(0,source.width));
    const auto bottom=std::min<std::int64_t>(bottom_limit,y+std::max(0,source.height));
    if(left>=right||top>=bottom)return {};
    return {int(left),int(top),int(right-left),int(bottom-top)};
}
void initialize_loaded_selection(retas::DocumentData& data){
    const auto initialize=[](auto& members,int current){
        if(current<0||current>=int(members.size()))return;
        for(int i=0;i<=current;++i)members[i].common.flags[2]=i==current;
    };
    initialize(data.layers,data.current_layer);
    for(auto& layer:data.layers)initialize(layer.planes,layer.current_plane);
}
void select_current_layer(retas::DocumentData& data,int current){
    data.current_layer=current;
    for(int i=0;i<int(data.layers.size());++i)data.layers[i].common.flags[2]=i==current;
    if(current<0||current>=int(data.layers.size()))return;
    auto& layer=data.layers[current];const int plane=layer.current_plane;
    if(plane>=0&&plane<int(layer.planes.size()))layer.planes[plane].common.flags[2]=1;
}
QKeySequence key_sequence(retas::Accelerator accelerator){
    int key=accelerator.key;
    bool keypad=false;
    if(key==0x900)key=Qt::Key_Delete;
    else if(key==0x1100){key=Qt::Key_Plus;keypad=true;}
    else if(key==0x1200){key=Qt::Key_Minus;keypad=true;}
    else if(key>=0x100){
        constexpr int codes[]={0x1500,0x1600,0x1700,0x1800,0x1900,0x2000,0x2100,0x2200,0x2300,0x2400,0x2500};
        auto found=std::find(std::begin(codes),std::end(codes),key);
        if(found==std::end(codes))return {};
        key=Qt::Key_F2+int(found-std::begin(codes));
    }
    Qt::KeyboardModifiers modifiers;
    if(accelerator.modifiers&1)modifiers|=Qt::ControlModifier;
    if(accelerator.modifiers&2)modifiers|=Qt::ShiftModifier;
    if(accelerator.modifiers&4)modifiers|=Qt::AltModifier;
    if(keypad)modifiers|=Qt::KeypadModifier;
    return QKeySequence(QKeyCombination(modifiers,Qt::Key(key)));
}

QString path_identity(const QString& path){
    if(path.isEmpty())return {};
    QFileInfo info(path);
    auto canonical=info.canonicalFilePath();
    if(canonical.isEmpty())canonical=QDir::cleanPath(info.absoluteFilePath());
#ifdef Q_OS_WIN
    canonical=canonical.toCaseFolded();
#endif
    return canonical;
}

bool is_filter_command(const QString& id){return id.startsWith("FILTER_");}
bool is_light_table_command(const QString& id){return id.startsWith("LIGHTTABLEPALETTE_");}
bool filter_primary_layer(std::uint32_t family){
    return family==0x10000100||family==0x11000800||family==0x11001000||family==0x18004000;
}
bool document_filter_driver(retas::FilterKind kind){
    switch(kind){
    case retas::FilterKind::Contrast:case retas::FilterKind::ToneCurve:case retas::FilterKind::Level:case retas::FilterKind::AutoContrast:
    case retas::FilterKind::SharpHard:case retas::FilterKind::SharpSoft:case retas::FilterKind::UnsharpMask:
    case retas::FilterKind::BlurHard:case retas::FilterKind::BlurSoft:case retas::FilterKind::GaussianBlur:
    case retas::FilterKind::Hsv:case retas::FilterKind::ColorBalance:case retas::FilterKind::Dust:return true;
    }return false;
}
bool raster_filter_target(const retas::DocumentData& document,retas::FilterKind kind){
    if(document_filter_driver(kind))return retas::can_apply_document_filter(document,kind);
    if(document.current_layer<0||document.current_layer>=int(document.layers.size()))return false;
    const auto& layer=document.layers[std::size_t(document.current_layer)];
    if(layer.opaque||layer.family==0x40000200||(layer.family&0xf0000000u)==0x40000000u)return false;
    const bool fixed=kind==retas::FilterKind::SharpHard||kind==retas::FilterKind::SharpSoft||
        kind==retas::FilterKind::BlurHard||kind==retas::FilterKind::BlurSoft;
    const bool family_supported=fixed?(filter_primary_layer(layer.family)||layer.family==0x14002000):
        kind==retas::FilterKind::Dust?(filter_primary_layer(layer.family)||layer.family==0x10000400||
            layer.family==0x10008000||layer.family==0x12000200||layer.family==0x14002000):filter_primary_layer(layer.family);
    if(!family_supported||layer.current_plane<0||layer.current_plane>=int(layer.planes.size()))return false;
    const auto& active=layer.planes[std::size_t(layer.current_plane)];
    if(active.opaque||!active.raster||!active.raster->can_edit())return false;
    if(filter_primary_layer(layer.family)&&active.common.opacity_mode==4&&
       (kind==retas::FilterKind::AutoContrast||kind==retas::FilterKind::Dust))return false;
    if(active.common.opacity_mode==4)return true;
    for(const auto& plane:layer.planes)if(plane.common.flags[1]&&plane.raster&&
        (plane.opaque||!plane.raster->can_edit()))return false;
    return true;
}
bool chart_filter_target(retas::FilterKind kind){
    return kind==retas::FilterKind::Contrast||kind==retas::FilterKind::ToneCurve;
}
bool chart_setup_target(retas::FilterKind kind){
    return chart_filter_target(kind)||kind==retas::FilterKind::Level||kind==retas::FilterKind::Hsv||kind==retas::FilterKind::ColorBalance;
}
bool apply_chart_filter(ColorChartEditor* editor,retas::FilterKind kind,const retas::FilterSettings& settings,QString* failure){
    if(!editor)return false;
    auto document=editor->document();
    auto items=document->copy_items({0,0},retas::color_chart_item_count);
    retas::Raster colors(int(retas::color_chart_item_count),1,64);
    std::vector<bool> sentinel(items.size());
    const retas::Pixel empty{65535,65535,65535,65535};
    for(std::size_t index=0;index<items.size();++index){
        sentinel[index]=items[index].color==empty;
        if(!sentinel[index]){auto color=items[index].color;color.a=65535;colors.set_pixel(int(index),0,color);}
    }
    const auto result=retas::apply_filter(colors,kind,settings);
    if(result.rejected()){if(failure)*failure=QString::fromStdString(result.error);return false;}
    if(result.cancelled()||!result.modified())return false;
    for(std::size_t index=0;index<items.size();++index)if(!sentinel[index]){
        const auto alpha=items[index].color.a;items[index].color=colors.pixel(int(index),0);items[index].color.a=alpha;
    }
    if(!document->paste_items({0,0},items,"Color Chart Filter"))return false;
    const auto page=editor->page();editor->set_page((page+1)%retas::color_chart_page_count);editor->set_page(page);
    if(editor->changed)editor->changed();
    return true;
}
bool writable_document_extension(const QString& extension){
    if(extension=="cel"||extension=="dga")return true;
    for(const auto& format:image_formats())if(format.writable&&format.extensions.contains(extension,Qt::CaseInsensitive))return true;
    return false;
}
QString filter_group(retas::FilterKind kind){
    using enum retas::FilterKind;
    switch(kind){
    case Contrast:return "Filter/Contrast";case ToneCurve:return "Filter/ToneCurve";case Level:return "Filter/Level";
    case UnsharpMask:return "Filter/FilterUnSharpMask";case GaussianBlur:return "Filter/BlurGauss";case Hsv:return "Filter/FilterHue";
    case ColorBalance:return "Filter/FilterColorBalance";case Dust:return "Filter/Dust";
    default:return {};
    }
}
retas::FilterSettings load_filter_settings(retas::FilterKind kind){
    auto value=retas::default_filter_settings(kind);const auto group=filter_group(kind);if(group.isEmpty())return value;
    PreferenceSettings settings;const bool use_mm=settings.value("PrefInfo/UseMmForTool",false).toBool();settings.beginGroup(group);
    if(auto* item=std::get_if<retas::ContrastSettings>(&value)){item->contrast=settings.value("Contrast",item->contrast).toInt();item->brightness=settings.value("Brightness",item->brightness).toInt();}
    else if(auto* item=std::get_if<retas::ToneCurveSettings>(&value)){
        item->interpolation=settings.value("Interpolation",item->interpolation).toInt();
        for(int channel=1;channel<=4;++channel){
            const auto count=std::clamp(settings.value(QString("CtrlCount%1").arg(channel),int(item->curves[std::size_t(channel-1)].points.size())).toInt(),0,32);
            std::vector<retas::ToneCurvePoint> points;points.reserve(std::size_t(count));
            for(int point_index=1;point_index<=count;++point_index){const auto point=settings.value(QString("Ctrl%1%2").arg(channel).arg(point_index)).toPoint();points.push_back({point.x(),point.y()});}
            if(!points.empty())item->curves[std::size_t(channel-1)].points=std::move(points);
        }
    }else if(auto* item=std::get_if<retas::LevelSettings>(&value))for(int channel=0;channel<4;++channel){
        auto& c=item->channels[std::size_t(channel)];const auto suffix=QString::number(channel+1);c.high=settings.value("High"+suffix,c.high).toInt();c.low=settings.value("Low"+suffix,c.low).toInt();
        c.output_high=settings.value("OutHigh"+suffix,c.output_high).toInt();c.output_low=settings.value("OutLow"+suffix,c.output_low).toInt();c.gamma=settings.value("Gamma"+suffix,c.gamma).toDouble();
    }else if(auto* item=std::get_if<retas::UnsharpMaskSettings>(&value)){item->range=settings.value("UnSharpMaskRange",item->range).toInt();item->contain=settings.value("UnSharpMaskContain",item->contain).toInt();item->strength=settings.value("UnSharpMaskStrong",item->strength).toInt();}
    else if(auto* item=std::get_if<retas::GaussianBlurSettings>(&value)){item->size_mm=settings.value("BlurGaussValueMM",item->size_mm).toDouble();item->size_px=settings.value("BlurGaussValuePX",item->size_px).toInt();item->use_millimeters=use_mm;}
    else if(auto* item=std::get_if<retas::HsvSettings>(&value)){item->hue=settings.value("Hue",item->hue).toDouble();item->saturation=settings.value("Saturation",item->saturation).toDouble();item->brightness=settings.value("Brightness",item->brightness).toDouble();}
    else if(auto* item=std::get_if<retas::ColorBalanceSettings>(&value)){item->red=settings.value("ColorBalanceRed",item->red).toDouble();item->green=settings.value("ColorBalanceGreen",item->green).toDouble();item->blue=settings.value("ColorBalanceBlue",item->blue).toDouble();item->keep_luminosity=settings.value("ColorBalanceKeepFlag",item->keep_luminosity).toInt();}
    else if(auto* item=std::get_if<retas::DustSettings>(&value)){item->mode=static_cast<retas::DustMode>(settings.value("DustType",int(item->mode)).toInt());item->size_mm=settings.value("DustSizeMm",item->size_mm).toDouble();item->size_px=settings.value("DustSizePx",item->size_px).toInt();item->use_millimeters=use_mm;}
    settings.endGroup();return retas::settings_match_filter(kind,value)?value:retas::default_filter_settings(kind);
}
void save_filter_settings(retas::FilterKind kind,const retas::FilterSettings& value){
    const auto group=filter_group(kind);if(group.isEmpty())return;PreferenceSettings settings;
    if(const auto* item=std::get_if<retas::GaussianBlurSettings>(&value))settings.setValue("PrefInfo/UseMmForTool",item->use_millimeters);
    else if(const auto* item=std::get_if<retas::DustSettings>(&value))settings.setValue("PrefInfo/UseMmForTool",item->use_millimeters);
    settings.beginGroup(group);
    if(const auto* item=std::get_if<retas::ContrastSettings>(&value)){settings.setValue("Contrast",item->contrast);settings.setValue("Brightness",item->brightness);}
    else if(const auto* item=std::get_if<retas::ToneCurveSettings>(&value)){settings.setValue("Interpolation",item->interpolation);for(int channel=1;channel<=4;++channel){const auto& points=item->curves[std::size_t(channel-1)].points;settings.setValue(QString("CtrlCount%1").arg(channel),int(points.size()));for(int point_index=1;point_index<=int(points.size())&&point_index<=32;++point_index){const auto point=points[std::size_t(point_index-1)];settings.setValue(QString("Ctrl%1%2").arg(channel).arg(point_index),QPoint(point.x,point.y));}}}
    else if(const auto* item=std::get_if<retas::LevelSettings>(&value))for(int channel=0;channel<4;++channel){const auto& c=item->channels[std::size_t(channel)];const auto suffix=QString::number(channel+1);settings.setValue("High"+suffix,c.high);settings.setValue("Low"+suffix,c.low);settings.setValue("OutHigh"+suffix,c.output_high);settings.setValue("OutLow"+suffix,c.output_low);settings.setValue("Gamma"+suffix,c.gamma);}
    else if(const auto* item=std::get_if<retas::UnsharpMaskSettings>(&value)){settings.setValue("UnSharpMaskRange",item->range);settings.setValue("UnSharpMaskContain",item->contain);settings.setValue("UnSharpMaskStrong",item->strength);}
    else if(const auto* item=std::get_if<retas::GaussianBlurSettings>(&value)){settings.setValue("BlurGaussValueMM",item->size_mm);settings.setValue("BlurGaussValuePX",item->size_px);}
    else if(const auto* item=std::get_if<retas::HsvSettings>(&value)){settings.setValue("Hue",item->hue);settings.setValue("Saturation",item->saturation);settings.setValue("Brightness",item->brightness);}
    else if(const auto* item=std::get_if<retas::ColorBalanceSettings>(&value)){settings.setValue("ColorBalanceRed",item->red);settings.setValue("ColorBalanceGreen",item->green);settings.setValue("ColorBalanceBlue",item->blue);settings.setValue("ColorBalanceKeepFlag",item->keep_luminosity);}
    else if(const auto* item=std::get_if<retas::DustSettings>(&value)){settings.setValue("DustType",int(item->mode));settings.setValue("DustSizeMm",item->size_mm);settings.setValue("DustSizePx",item->size_px);}
    settings.endGroup();
}
}
MainWindow::MainWindow(){
    if(auto root=native_preferences_root())*pressure_setting_=retas::load_native_pressure_setting(*root,{},native_preferences_encoding());
    else {const auto bytes=QSettings().value("PressureSetting/Curve").toByteArray();if(bytes.size()>=292)*pressure_setting_=retas::decode_pressure_setting(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(bytes.size())));}
    {
        PreferenceSettings saved;use_alpha_=saved.value("AppColor/UseAlpha",0).toInt()!=0;
        const auto color=[&](const char* key,retas::Pixel fallback){
            bool ok{};const auto packed=saved.value(key).toULongLong(&ok);
            return ok?retas::Pixel{std::uint16_t(packed),std::uint16_t(packed>>16),std::uint16_t(packed>>32),std::uint16_t(packed>>48)}:fallback;
        };
        foreground_=color("AppColor/ForegroundColor",foreground_);alternate_=color("AppColor/BackgroundColor",alternate_);
    }
    setWindowTitle("PaintMan · 开发版");resize(1360,900);setAcceptDrops(true);
    setDockOptions(QMainWindow::AllowNestedDocks);
    setTabPosition(Qt::AllDockWidgetAreas,QTabWidget::North);setDocumentMode(true);
    workspace_=new QMdiArea(this);workspace_->setMinimumSize(0,0);workspace_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);workspace_->setViewMode(QMdiArea::TabbedView);workspace_->setTabsClosable(true);
    workspace_->setTabsMovable(true);workspace_->setDocumentMode(true);workspace_->setBackground(QColor(38,38,38));setCentralWidget(workspace_);
    start_page_=new StartPage(workspace_);
    start_page_->command=[this](const QString& id){if(auto* a=actions_.value(id))a->trigger();};
    start_page_->open_path=[this](const QString& path){open_file(path);};
    filter_state_=std::make_unique<FilterState>();
    for(const auto kind:{retas::FilterKind::Contrast,retas::FilterKind::ToneCurve,retas::FilterKind::Level,retas::FilterKind::AutoContrast,
        retas::FilterKind::SharpHard,retas::FilterKind::SharpSoft,retas::FilterKind::UnsharpMask,retas::FilterKind::BlurHard,
        retas::FilterKind::BlurSoft,retas::FilterKind::GaussianBlur,retas::FilterKind::Hsv,retas::FilterKind::ColorBalance,retas::FilterKind::Dust})
        filter_state_->settings[kind]=load_filter_settings(kind);
    shortcuts_=retas::default_shortcuts();menus();panels();apply_shortcuts();
    auto* toolbar=addToolBar("常用操作");toolbar->setObjectName("main-toolbar");toolbar->setMovable(false);toolbar->setVisible(PreferenceSettings().value("Data/CelView/CelView",1).toInt()!=0);
    build_toolbar(toolbar);build_status_bar();refresh_tool_tips();
    connect(workspace_,&QMdiArea::subWindowActivated,this,[this](QMdiSubWindow* sub){
        if(sub){ensure_tabbed_maximized(sub);observe_view_activation(sub->widget());}else update_context();
    });
    PreferenceSettings settings;setup_sidebar();if(!restore_native_window(*this,"WindowPlacement/MainFrm/wndpl"))restoreGeometry(settings.value("window/geometry").toByteArray());statusBar()->setVisible(settings.value("WindowPlacement/MainFrm/StatusBarVisible",1).toInt()!=0);sidebar_->restore(settings);restore_native_palettes(*sidebar_);for(auto it=docks_.begin();it!=docks_.end();++it)if(auto* a=actions_.value(it.key()))a->setChecked(sidebar_->panel_open(it.key()));fit_workspace_window(this);
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)+"/shortcut.rac";
    if(QFileInfo::exists(config)){
        try{shortcuts_=retas::decode_shortcuts(retas::read_file(native_path(config)));apply_shortcuts();}
        catch(const std::exception&){statusBar()->showMessage("快捷键配置读取失败，已使用原版默认配置",10000);}
    }
    connect(this,&QMainWindow::tabifiedDockWidgetActivated,this,[this](QDockWidget* dock){
        if(sidebar_)return;
        if(auto* chart=dynamic_cast<ColorChartEditor*>(dock->widget()))activate_view(chart);
        else if(active_chart()&&!host_for(active_view_)){
            if(auto* host=workspace_->activeSubWindow())activate_view(host->widget());
            else{active_view_.clear();update_context();}
        }
    });
    set_panels_locked(settings.value("workspace/panels-locked",false).toBool());configure_dock_tabs();
    connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){if(state==Qt::ApplicationActive)schedule_document_stacking();else cancel_tab_drag();});
    connect(QApplication::clipboard(),&QClipboard::dataChanged,this,[this]{update_context();});
    qApp->installEventFilter(this);update_context();
    int group_index=0;if(settings.value("Tool/ToolMng/GroupCount",34).toInt()==34)group_index=settings.value("Tool/ToolMng/CurrentGroup",0).toInt();if(group_index<0||group_index>=int(retas::factory_tools.size()))group_index=0;
    const auto suffix=QString::number(group_index+1);if(settings.value("Tool/ToolMng/ToolCount"+suffix,1).toInt()==1&&settings.value("Tool/ToolMng/CurrentTool"+suffix,0).toInt()!=0)group_index=0;
    const auto mnemonic=retas::factory_tools[std::size_t(group_index)].mnemonic;const auto restored=QString::fromLatin1(mnemonic.data(),qsizetype(mnemonic.size()));bool available=false;for(auto* candidate:findChildren<QAction*>())if(candidate->isCheckable()&&candidate->data().toString()==restored){available=true;break;}select_tool(available?restored:QString("SLRC"));
}
MainWindow::~MainWindow(){
    closing_=true;
    if(qApp)qApp->removeEventFilter(this);
    if(workspace_)disconnect(workspace_,nullptr,this,nullptr);
    for(auto it=light_tables_.begin();it!=light_tables_.end();++it)if(it.value())it.value()->changed={};
    for(const auto& host:views_)if(host){
        host->removeEventFilter(this);disconnect(host,nullptr,this,nullptr);
        if(host->property("detached").toBool())host->setParent(this);
    }
}
void MainWindow::apply_preferences(){
    PreferenceSettings settings;
    auto fill=fill_options_->settings();fill.use_mm_for_tools=settings.value("PrefInfo/UseMmForTool",0).toInt();fill.undo_time_seconds=settings.value("PrefInfo/UndoTime",.2).toDouble();fill_options_->set_settings(fill);
    const bool metric=fill.use_mm_for_tools!=0;
    if(raster_stroke_options_)raster_stroke_options_->set_use_mm(metric);
    if(geometry_options_)geometry_options_->set_use_mm(metric);
    if(eraser_options_)eraser_options_->set_use_mm(metric);
    if(select_trace_options_)select_trace_options_->set_use_mm(metric);
    if(line_color_options_)line_color_options_->set_use_mm(metric);
    if(line_volume_options_)line_volume_options_->set_use_mm(metric);
    if(joint_line_options_)joint_line_options_->set_use_mm(metric);
    if(blur_tool_options_)blur_tool_options_->set_use_mm(metric);
    if(dust_tool_options_)dust_tool_options_->set_use_mm(metric);
    if(select_wand_options_)select_wand_options_->set_metric(metric);
    for(auto& [kind,value]:filter_state_->settings){
        if(auto* gaussian=std::get_if<retas::GaussianBlurSettings>(&value))gaussian->use_millimeters=metric;
        if(auto* dust=std::get_if<retas::DustSettings>(&value))dust->use_millimeters=metric;
    }
    for(const auto& pair:std::initializer_list<std::pair<const char*,const char*>>{{"PAINT_CHECK_RGB","PaintCheckRGB"},{"CLIPBOARD_PAINT_AND_LINE","CopyPaintAndLine"},{"CLIPBOARD_CONTENT_SELECTION","ShrinkSelectOnPaste"}})
        if(auto* action=actions_.value(pair.first))action->setChecked(settings.value("PrefInfo/"+QString(pair.second),pair.second==QString("ShrinkSelectOnPaste")?0:1).toInt()!=0);
    const auto depth=settings.history_limit();
    for(const auto& host:views_)if(host){
        if(auto* score=dynamic_cast<ScoreEditor*>(host->widget()))score->document()->set_history_limit(depth);
        if(auto* chart=dynamic_cast<ColorChartEditor*>(host->widget()))chart->document()->set_history_limit(depth);
    }
    for(auto* chart:chart_palettes_)if(chart)chart->document()->set_history_limit(depth);
    for(auto* canvas:canvases()){
        canvas->document->set_history_limit(depth);
        canvas->refresh_preference_cursor();canvas->select_wand_metric=metric;canvas->set_fill_settings(fill);canvas->set_paint_check_rgb(settings.value("PrefInfo/PaintCheckRGB",1).toInt()!=0);canvas->refresh();
    }
    Canvas::set_guide_color(settings.value("PrefInfo/GuideColor",qulonglong(0xffffc8c864640000ull)).toULongLong());
    update_context();
}
void MainWindow::edit_preferences(){
    for(auto* canvas:canvases())canvas->cancel_gesture();
    const QPointer<MainWindow> alive(this);QPointer<PreferencesDialog> dialog(new PreferencesDialog(this));
    const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->applied=[alive]{if(alive)alive->apply_preferences();};dialog->exec();
}
void MainWindow::edit_pressure_setting(){
    const QPointer<MainWindow> alive(this);QPointer<PressureDialog> dialog(new PressureDialog(pressure_setting_,this));
    const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->exec();if(!alive||!dialog)return;
    if(auto root=native_preferences_root())retas::save_native_pressure_setting(*root,*pressure_setting_,native_preferences_encoding());
    else {const auto bytes=retas::encode_pressure_setting(*pressure_setting_);QSettings().setValue("PressureSetting/Curve",QByteArray(reinterpret_cast<const char*>(bytes.data()),qsizetype(bytes.size())));}
}
QAction* MainWindow::action(const QString& id,const QString& text){
    auto* a=new QAction(text,this);a->setObjectName(id);actions_[id]=a;
    connect(a,&QAction::triggered,this,[this,id]{const QPointer<MainWindow> alive(this);try{execute(id);}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}});
    return a;
}
void MainWindow::menus(){
    print_workflow_=std::make_unique<PrintWorkflow>();
    {PreferenceSettings settings;recent_files_.load(settings);}
    auto* file=menuBar()->addMenu("文件(&F)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"FILE_NEW_CEL","新建画稿…"},{"FILE_NEW_CHART","新建色指定表"},{"FILE_NEW_SCORE","新建摄影表…"},{"FILE_NEW_CUTFOLDER","新建镜头文件夹…"},
        {"CUT_INFORMATION","镜头信息…"},{"CUT_PROGRESS","工序进度…"},{"CUT_CHECK","添加检查记录…"},{"CUT_DIRECTION","制作指示…"},
        {"FILE_OPEN_CEL","打开画稿／图像…"},{"FILE_OPEN_CHART","打开色指定表…"},{"FILE_OPEN_SCORE","打开摄影表…"},{"OPEN_SEQUENCE","打开胶片文件夹…"},
        {"FILE_SAVE","保存"},{"FILE_SAVEAS","另存为…"},{"FILE_SAVE_ALL","全部保存"},
        {"EXACT_SAVE","原始字节无损另存…"},{"FILE_EXPORT_RASTER","导出图像…"},{"FILE_EXPORT_SWF","导出 Flash 动画…"},{"FILE_REVERT","恢复已保存版本"},
        {"FILE_LAYERREVERT","恢复选区中的已保存图层…"},{"FILE_PAGE_SETTING","页面设置…"},{"FILE_PRINT_SETTING","打印设置…"},{"FILE_CLOSE_SAVE_POLICY","关闭时保存设置…"},{"FILE_PRINT","打印…"},{"FILE_CLOSE","关闭"},{"FILE_QUIT","退出"}})file->addAction(action(pair.first,pair.second));
    auto* recent=new QMenu("最近文件",file);file->insertMenu(actions_["FILE_CLOSE"],recent);recent_files_menu_=recent;recent->setObjectName("recent-files-menu");
    for(int i=0;i<10;++i)recent->addAction(action(QString("FILE_RECENT_%1").arg(i),QString()));
    refresh_recent_files();
    auto* score_menu=menuBar()->addMenu("摄影表");
    score_menu->addAction(action("SCORE_LAYER_INSERT","插入层…"));
    score_menu->addAction(action("SCORE_FRAME_INSERT","插入帧…"));score_menu->addAction(action("SCORE_FRAME_DELETE","删除帧…"));
    auto* edit=menuBar()->addMenu("编辑(&E)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"EDIT_UNDO","撤销"},{"EDIT_REDO","重做"},{"EDIT_UNDOANDREDO","撤销／重做"},{"EDIT_COPY","复制"},{"EDIT_CUT","剪切"},{"EDIT_PASTE","粘贴"},{"EDIT_SELECTPASTE","粘贴到当前平面"},{"EDIT_CONVERTPASTE","转换粘贴…"},
        {"EDIT_TRANSFORM_SCALING","缩放浮动选区…"},{"EDIT_TRANSFORM_ROTATE","旋转浮动选区…"},{"EDIT_TRANSFORM_REVERSE_H","水平翻转浮动选区"},{"EDIT_TRANSFORM_REVERSE_V","垂直翻转浮动选区"},{"EDIT_SELECT_VECTOR_TYPE","矢量选择类型…"},{"EDIT_CLOSEFILL","封闭填充"},{"EDIT_CLEAR","清除"},{"EDIT_SELECTALL","全选"},{"EDIT_DESELECT","取消选择"},{"EDIT_FILL","填充选区"},{"EDIT_CHANGEGRAY","替换线条颜色"},{"EDIT_USEALPHA","使用透明度"},{"EDIT_GRIDSETTING","网格设置…"},
        {"EDIT_SNAP_GUIDE","吸附参考线"},{"EDIT_SNAP_GRID","吸附网格"},{"EDIT_SNAP_RULER","吸附尺规"},
        {"EDIT_PREFERENCE","偏好设置…"},{"EDIT_PRESSURESETTING","笔压设置…"},{"IMPORT_SHORTCUTS","导入原版快捷键…"},{"EXPORT_SHORTCUTS","导出原版快捷键…"}})edit->addAction(action(pair.first,pair.second));
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{{"CLIPBOARD_CURRENT_PLANE","仅复制当前平面"},{"CLIPBOARD_PAINT_AND_LINE","复制颜色时合成主线"},{"CLIPBOARD_CONTENT_SELECTION","按粘贴内容生成选区"}}){auto* option=action(pair.first,pair.second);option->setCheckable(true);edit->addAction(option);}
    actions_["CLIPBOARD_CURRENT_PLANE"]->setChecked(PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0);
    actions_["CLIPBOARD_PAINT_AND_LINE"]->setChecked(PreferenceSettings().value("PrefInfo/CopyPaintAndLine",1).toInt()!=0);
    actions_["CLIPBOARD_CONTENT_SELECTION"]->setChecked(PreferenceSettings().value("PrefInfo/ShrinkSelectOnPaste",0).toInt()!=0);
    auto* line_correction=edit->addMenu("线条修正(&I)");line_correction->setObjectName("line-correction-menu");
    line_correction->addAction(action("EDIT_JOINTLINE","连接线(&L)"));
    line_correction->addAction(action("EDIT_LINEWIDTH","线宽修正(&W)"));
    line_correction->addAction(action("EDIT_AIRBRUSH","柔化边缘…"));
    actions_["EDIT_USEALPHA"]->setCheckable(true);actions_["EDIT_USEALPHA"]->setChecked(use_alpha_);
    actions_["EDIT_SNAP_GUIDE"]->setCheckable(true);actions_["EDIT_SNAP_GRID"]->setCheckable(true);
    actions_["EDIT_SNAP_RULER"]->setCheckable(true);
    auto* selection=menuBar()->addMenu("选择(&S)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"EDIT_SELECTINVERT","反选"},{"SELECT_EXPAND","扩大选区…"},{"SELECT_SHRINK","缩小选区…"},
        {"SELECT_COLOR","选择当前颜色"},{"SELECT_NOTCOLOR","选择其他颜色"},{"SELECT_COLORADD","追加当前颜色"},{"SELECT_COLORSPACE","选择颜色区域"},
        {"SELECT_SELECT_TO_LAYER","选区转图层"},{"SELECT_LAYER_TO_SELECT","图层转选区"},{"SELECT_ADD_LAYER","追加选区层"},{"SELECT_DELETE_LAYER","减去选区层"}})selection->addAction(action(pair.first,pair.second));
    auto* chart=menuBar()->addMenu("色指定表(&C)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"CHART_FIND","查找…"},{"CHART_FINDNEXT","查找下一个"},{"CHART_PREVPAGE","上一页"},{"CHART_NEXTPAGE","下一页"},
        {"CHART_VIEW_LARGE","大色块"},{"CHART_VIEW_SMALL","小色块"},{"CHART_RENAME","重命名颜色"}})chart->addAction(action(pair.first,pair.second));
    actions_["CHART_VIEW_LARGE"]->setCheckable(true);actions_["CHART_VIEW_SMALL"]->setCheckable(true);
    auto* layer=menuBar()->addMenu("图层(&L)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"CEL_LAYER_NEW","新建图层…"},{"CEL_LAYER_CONVERT","转换图层…"},{"CEL_LAYER_SETTING","图层设置…"},{"CEL_LAYER_MERGE_SAME","合并同类图层"},{"CEL_PLANE_NEW","新建平面…"},{"CEL_PLANE_CONVERT","转换平面…"},{"CEL_PLANE_SETTING","平面设置…"},{"CEL_PLANE_MERGE_SAME","合并同类平面"},{"SHADOW_CREATE","创建阴影指定层"},{"SHADOW_SETTINGS","阴影指定设置…"},{"LAYER_DUPLICATE","复制当前图层"},{"CEL_PLANE_PROPERTY","平面属性…"},{"CEL_PLANE_COPY","复制当前平面"},{"CEL_PLANE_DELETE","删除选中平面"},{"LAYER_RENAME","重命名图层…"},{"CEL_LAYER_PROPERTY","图层属性…"},
        {"CEL_LAYER_DELETE","删除选中图层"},{"CEL_LAYER_DELETEINVISIBLE","删除隐藏图层"},{"LAYER_DELETE","删除当前图层"},{"LAYER_UP","上移"},{"LAYER_DOWN","下移"}})layer->addAction(action(pair.first,pair.second));
    auto* tool_options=menuBar()->addMenu("工具选项(&O)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"SHORTCUT_TOOLOPTION_CHANGE_SET","切换填充预设"},{"SHORTCUT_TOOLOPTION_CHANGE_FORM","切换范围模式"},
        {"SHORTCUT_TOOLOPTION_CHANGE_EDITTARGET","切换取样来源"},
        {"SHORTCUT_TOOLOPTION_TOGGLE_INON","切换入锋"},{"SHORTCUT_TOOLOPTION_TOGGLE_OUTON","切换出锋"},
        {"SHORTCUT_TOOLOPTION_TOGGLE_SAMPLINGON","切换取样"},{"SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER","切换保留尖角"},{"SHORTCUT_TOOLOPTION_TOGGLE_MAGNETON","切换磁吸"},
        {"SHORTCUT_TOOLOPTION_CHANGE_SELECT","切换选择组合"},{"SHORTCUT_TOOLOPTION_TOGGLE_MOVEIMAGE","切换移动图像"},
        {"SHORTCUT_TOOLOPTION_TOGGLE_ANGLELOCK","切换角度锁定"},{"SHORTCUT_TOOLOPTION_TOGGLE_HVRATELOCK","切换比例锁定"},
        {"SHORTCUT_TOOLOPTION_TOGGLE_STARTCENTER","切换中心起点"},{"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON","切换笔压"},{"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE","切换线宽随视图倍率同步"},
        {"SHORTCUT_TOOLOPTION_TOGGLE_CLOSEGAPON","切换补缝"},{"SHORTCUT_TOOLOPTION_TOGGLE_STOPIFLEAKED","切换漏色停止"},
        {"SHORTCUT_TOOLOPTION_TOGLLE_USELIGHTLINE","切换灯箱线参照"},{"SHORTCUT_TOOLOPTION_TOGLLE_USELIGHTCOLOR","切换灯箱颜色参照"},
        {"SHORTCUT_TOOLOPTION_TOGLLE_FILLSEPARATED","切换分离填充"},{"SHORTCUT_TOOLOPTION_PLUS_GAP","增加补缝距离"},
        {"SHORTCUT_TOOLOPTION_MINUS_GAP","减少补缝距离"},{"SHORTCUT_TOOLOPTION_PLUS_LINESIZE","增加工具大小"},
        {"SHORTCUT_TOOLOPTION_MINUS_LINESIZE","减少工具大小"},
        {"SHORTCUT_TOOLOPTION_PLUS_JOINTLINESIZE","增加连接线宽"},
        {"SHORTCUT_TOOLOPTION_MINUS_JOINTLINESIZE","减少连接线宽"}})tool_options->addAction(action(pair.first,pair.second));
    auto* image=menuBar()->addMenu("图像(&I)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"CEL_IMAGERESOLUTION","图像分辨率…"},{"CEL_IMAGESIZE","画布尺寸…"},{"MIRROR_H","水平翻转"},{"MIRROR_V","垂直翻转"},{"ROTATE_RIGHT","顺时针旋转 90°"},{"ROTATE_LEFT","逆时针旋转 90°"},
        {"INVERT","反相"},{"BATCH_SPLIT","主线／彩色线分离…"},{"FILE_COLORFIX_CEL_TO_COLORCHART","从画稿创建色指定表"},
        {"FILE_COLORFIX_CEL_TO_COLORREPLACE","从两张画稿创建颜色替换表…"}})image->addAction(action(pair.first,pair.second));
    auto* filters=menuBar()->addMenu("滤镜(&T)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"FILTER_REEXECUTE","重复上次滤镜"},
        {"FILTER_CONTRAST_APPLY","应用对比度"},{"FILTER_CONTRAST_SETUP","对比度…"},
        {"FILTER_TONECURVE_APPLY","应用色调曲线"},{"FILTER_TONECURVE_SETUP","色调曲线…"},
        {"FILTER_LEVEL_APPLY","应用色阶"},{"FILTER_LEVEL_SETUP","色阶…"},
        {"FILTER_AUTOCONTRAST","自动对比度"},{"FILTER_SHARP_HARD","强锐化"},{"FILTER_SHARP_SOFT","弱锐化"},
        {"FILTER_SHARP_UNSHARPMASK","USM 锐化…"},{"FILTER_BLUR_HARD","强模糊"},{"FILTER_BLUR_SOFT","弱模糊"},
        {"FILTER_BLUR_GAUSS","高斯模糊…"},{"FILTER_HSV_APPLY","应用 HSV"},{"FILTER_HSV_SETUP","HSV…"},
        {"FILTER_COLORBALANCE_APPLY","应用色彩平衡"},{"FILTER_COLORBALANCE_SETUP","色彩平衡…"},{"FILTER_DUST","除尘…"}})
        filters->addAction(action(pair.first,pair.second));
    auto* film=menuBar()->addMenu("胶片(&R)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"CEL_FIRSTCEL","第一张"},{"CEL_PREVCEL","上一张"},{"CEL_NEXTCEL","下一张"},{"CEL_LASTCEL","最后一张"},{"CEL_PREVIEW","预览序列"}})
        film->addAction(action(pair.first,pair.second));
    auto* light=menuBar()->addMenu("灯箱(&G)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"LIGHTTABLEPALETTE_LOAD","载入图像…"},{"LIGHTTABLEPALETTE_DELETE","删除所选"},{"LIGHTTABLEPALETTE_DELETEALL","全部删除"},
        {"LIGHTTABLEPALETTE_RELOAD","重新载入"},{"LIGHTTABLEPALETTE_OPEN","打开副本"},{"LIGHTTABLEPALETTE_SWAPIMAGE","交换图像"},
        {"LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE","登记序列"},{"LIGHTTABLEPALETTE_PREV","上一张参考"},{"LIGHTTABLEPALETTE_NEXT","下一张参考"},
        {"LIGHTTABLEPALETTE_GOTOFRAME","跳转参考帧"},{"LIGHTTABLEPALETTE_SHOWALL","显示全部"},{"LIGHTTABLEPALETTE_HIDEALL","隐藏全部"},
        {"LIGHTTABLEPALETTE_VIEW_COLOR","彩色显示"},{"LIGHTTABLEPALETTE_VIEW_MONOTONE","单色显示"},{"LIGHTTABLEPALETTE_VIEW_HALFTONE","网点显示"},
        {"LIGHTTABLEPALETTE_ONLYLINE","仅线稿"},{"LIGHTTABLEPALETTE_ONLYPAINT","仅上色"},{"LIGHTTABLEPALETTE_ALIGNMENT_INPUT","输入对齐…"},
        {"LIGHTTABLEPALETTE_ALIGNMENT_RESET","重置对齐"},{"LIGHTTABLEPALETTE_CHANGELAYERVIEW","图层显示…"},
        {"LIGHTTABLEPALETTE_SETTING","灯箱设置…"},{"LIGHTTABLEPALETTE_EDITTABLESET","编辑灯箱集合"}})light->addAction(action(pair.first,pair.second));
    for(auto id:{"LIGHTTABLEPALETTE_VIEW_COLOR","LIGHTTABLEPALETTE_VIEW_MONOTONE","LIGHTTABLEPALETTE_VIEW_HALFTONE","LIGHTTABLEPALETTE_ONLYLINE","LIGHTTABLEPALETTE_ONLYPAINT"})actions_[id]->setCheckable(true);
    auto* view=menuBar()->addMenu("视图(&V)");
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"VIEW_REVERSE_VERT","垂直镜像视图"},{"VIEW_REVERSE_HORZ","水平镜像视图"},{"VIEW_SELECTION_ANGLE","旋转视图…"},{"VIEW_ZOOMIN","放大"},{"VIEW_ZOOMOUT","缩小"},{"VIEW_DEFAULT","实际像素"},{"VIEW_WHOLE","适合窗口"},
        {"ZOOM_MODE","缩放工具默认放大"},{"ZOOM_DRAG","缩放工具框选适配"},{"ZOOM_SNAP","缩放倍率吸附"},{"VIEW_MEASURE","显示标尺"},{"VIEW_GRID","显示网格"},{"VIEW_GUIDE","显示参考线"},
        {"VIEW_MOTIONCHECK","画稿动检"},{"SCORE_MOTIONCHECK","摄影表动检"},{"SCORE_MOTIONCHECK_SETTING","动检设置…"},{"VIEW_TRANSPARENT","显示透明区域颜色"},{"VIEW_TOOLBAR","显示画稿工具栏"},{"VIEW_COLORCHECK","漏涂检查"},{"PAINT_CHECK_RGB","漏涂检查保留 RGB 色线"}})
        view->addAction(action(pair.first,pair.second));
    for(auto id:{"ZOOM_MODE","ZOOM_DRAG","ZOOM_SNAP","VIEW_MEASURE","VIEW_GRID","VIEW_GUIDE","VIEW_TRANSPARENT","VIEW_TOOLBAR","VIEW_COLORCHECK","PAINT_CHECK_RGB"})actions_[id]->setCheckable(true);
    // Keep the earlier rebuild command callable while routing native id40145.
    action("TOGGLE_GRID","显示网格")->setCheckable(true);
    PreferenceSettings view_settings;
    actions_["ZOOM_MODE"]->setChecked(view_settings.value("Tool/ZoomTool/Mode",true).toBool());
    actions_["ZOOM_DRAG"]->setChecked(view_settings.value("Tool/ZoomTool/Drag",false).toBool());
    actions_["ZOOM_SNAP"]->setChecked(view_settings.value("Tool/ZoomTool/Snap",false).toBool());
    actions_["PAINT_CHECK_RGB"]->setChecked(view_settings.value("PrefInfo/PaintCheckRGB",true).toBool());
    auto* windows=menuBar()->addMenu("窗口(&W)");
    windows->addAction(action("WINDOW_ORDER","恢复保存的面板位置"));
    windows->addAction(action("WINDOW_ORDERSAVE","保存面板位置"));
    windows->addAction(action("WINDOW_DEFAULTORDER","恢复默认面板位置"));
    for(auto pair:std::initializer_list<std::pair<const char*,const char*>>{
        {"WINDOW_NEWCELWINDOW","同一画稿的新视图"},{"WINDOW_NEW_SCORE_VIEW","同一摄影表的新视图"},{"WINDOW_DETACH","将当前视图移为独立窗口"},
        {"WINDOW_TABBED","标签式文档"},{"WINDOW_CASCADE","层叠"},{"WINDOW_TILE_VERT","垂直平铺"},{"WINDOW_TILE_HORZ","水平平铺"},
        {"WINDOW_TOOL","工具"},{"WINDOW_TOOLOPTION","工具选项"},{"WINDOW_LAYER","图层／平面"},
        {"WINDOW_COLORLOCATOR","局部放大与坐标"},{"WINDOW_COLORPALETTE","颜色面板"},{"WINDOW_SUBPALETTE","色见本"},{"WINDOW_LIGHTTABLE","灯箱"},{"WINDOW_BROWSER","胶片／文件浏览器"},{"WINDOW_PREVIEWER","胶片预览"},
        {"REFERENCE_CURRENT","将当前画稿登记为色见本"},{"WINDOW_BATCH","批处理集合"},{"BATCH_REPLACE_COLORS","批处理颜色替换"}})windows->addAction(action(pair.first,pair.second));
    auto* chart_palettes=windows->addMenu("色指定表面板");
    for(int i=0;i<5;++i){const auto id=QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i));chart_palettes->addAction(action(id,QString("色指定表 %1").arg(QChar('A'+i))));}
    auto* next_group=action("PALETTE_NEXT_GROUP","色盘下一组");next_group->setShortcutContext(Qt::ApplicationShortcut);windows->addAction(next_group);
    windows->addAction(action("PALETTE_GROUP_SHORTCUT","设置色盘切组快捷键…"));
    auto* hide_panels=action("WORKSPACE_HIDE_PANELS","收起／恢复所有面板");hide_panels->setShortcutContext(Qt::ApplicationShortcut);windows->addAction(hide_panels);
    windows->addAction(action("WORKSPACE_HIDE_SHORTCUT","设置收起面板快捷键…"));
    auto* lock=action("WINDOW_LOCK_PANELS","锁定面板排布");lock->setCheckable(true);windows->addSeparator();windows->addAction(lock);
    auto* help=menuBar()->addMenu("帮助(&H)");help->addAction(action("HELP_VERSION","关于 PaintMan Rebuild"));
    // Group related commands and follow the original menu-bar order:
    // File, Edit, Select, Cel, Score, Color Chart, Light Table, Filter, View, Window, Help.
    const auto separate=[this](QMenu* menu,std::initializer_list<const char*> before){for(const auto* id:before)if(auto* a=actions_.value(id))menu->insertSeparator(a);};
    separate(file,{"CUT_INFORMATION","FILE_OPEN_CEL","FILE_SAVE","EXACT_SAVE","FILE_REVERT","FILE_PAGE_SETTING","FILE_QUIT"});file->insertSeparator(recent->menuAction());
    separate(edit,{"EDIT_COPY","EDIT_TRANSFORM_SCALING","EDIT_SELECT_VECTOR_TYPE","EDIT_SELECTALL","EDIT_FILL","EDIT_GRIDSETTING","EDIT_PREFERENCE","CLIPBOARD_CURRENT_PLANE"});edit->insertSeparator(line_correction->menuAction());
    separate(selection,{"SELECT_EXPAND","SELECT_COLOR","SELECT_SELECT_TO_LAYER"});
    separate(chart,{"CHART_PREVPAGE","CHART_VIEW_LARGE","CHART_RENAME"});
    separate(layer,{"CEL_PLANE_NEW","SHADOW_CREATE","LAYER_DUPLICATE","CEL_LAYER_DELETE","LAYER_UP"});
    separate(image,{"MIRROR_H","INVERT","BATCH_SPLIT"});
    separate(filters,{"FILTER_CONTRAST_APPLY","FILTER_SHARP_HARD","FILTER_BLUR_HARD","FILTER_HSV_APPLY","FILTER_DUST"});
    separate(film,{"CEL_PREVIEW"});
    separate(light,{"LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE","LIGHTTABLEPALETTE_SHOWALL","LIGHTTABLEPALETTE_VIEW_COLOR","LIGHTTABLEPALETTE_ALIGNMENT_INPUT","LIGHTTABLEPALETTE_SETTING"});
    separate(view,{"VIEW_ZOOMIN","ZOOM_MODE","VIEW_MEASURE","VIEW_MOTIONCHECK","VIEW_TRANSPARENT"});
    separate(windows,{"WINDOW_NEWCELWINDOW","WINDOW_TABBED","WINDOW_TOOL","REFERENCE_CURRENT"});
    for(auto* menu:{file,edit,selection,layer,image,film,score_menu,chart,light,filters,view,tool_options,windows,help}){menuBar()->removeAction(menu->menuAction());menuBar()->addAction(menu->menuAction());}
}
bool MainWindow::publish_fill_settings(){
    const auto serial=++fill_provider_serial_;
    const QPointer<MainWindow> alive(this);const QPointer<FillOptions> provider(fill_options_);
    const auto settings=fill_options_->settings();
    std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
    for(const auto& c:targets){
        if(c)c->set_fill_settings(settings);
        if(!alive||!provider||fill_provider_serial_!=serial)return false;
    }
    return true;
}
void MainWindow::panels(){
    auto dock=[&](const QString& key,const QString& title,QWidget* widget,Qt::DockWidgetArea area){
        auto* d=new QDockWidget(title,this);d->setObjectName(key);d->setWidget(widget);
        d->setFeatures(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable);
        addDockWidget(area,d);docks_[key]=d;
        dock_features_[d]=d->features();dock_areas_[d]=d->allowedAreas();
        connect(d,&QDockWidget::dockLocationChanged,this,[this]{schedule_dock_tabs();});
        connect(d,&QDockWidget::topLevelChanged,this,[this]{schedule_dock_tabs();});
        if(auto* toggle=actions_.value(key)){
            toggle->setCheckable(true);toggle->setChecked(d->isVisible());
            connect(d,&QDockWidget::visibilityChanged,this,[this,d,toggle](bool){
                if(sidebar_)return;
                const QSignalBlocker blocker(toggle);toggle->setChecked(!d->isHidden());schedule_dock_tabs();
            });
        }
        return d;
    };
    // Icon palette ordered by the stages of a paint job. Every tool stays one
    // click away; the flow layout reshapes the grid to the column width.
    auto* tools=new QWidget;tools->setObjectName("tool-palette");auto* flow=new FlowLayout(tools,6,2);
    auto* group=new QActionGroup(this);group->setExclusive(true);
    int palette_group=0;
    for(const auto& tool:tool_presentations()){
        if(tool.group!=palette_group){
            palette_group=tool.group;auto* line=new QFrame;line->setObjectName("tool-palette-separator");
            line->setProperty("flow-break",true);line->setFixedHeight(1);flow->addWidget(line);
        }
        const auto tag=QString::fromLatin1(tool.tag);
        auto* a=new QAction(tool_icon(tag),QString::fromUtf8(tool.name),group);a->setCheckable(true);a->setChecked(tag==current_tool_);
        connect(a,&QAction::triggered,this,[this,tag]{select_tool(tag);});
        a->setData(tag);auto* b=new QToolButton;b->setDefaultAction(a);b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize({20,20});b->setFixedSize(32,32);b->setAutoRaise(true);b->setAccessibleName(QString::fromUtf8(tool.name));
        flow->addWidget(b);
    }
    dock("WINDOW_TOOL","工具",tools,Qt::LeftDockWidgetArea);

    auto* options=new QTabWidget;options->setObjectName("tool-options-tabs");
    // The page follows the active tool, as the original Tool Option palette does.
    options->tabBar()->hide();options->setDocumentMode(true);
    auto* drawing_options=new QWidget;drawing_options->setObjectName("legacy-drawing-options");auto* form=new QFormLayout(drawing_options);radius_=new QDoubleSpinBox;radius_->setRange(0.5,1000);radius_->setValue(8);
    radius_->setSuffix(" px");form->addRow("笔刷半径",radius_);
    opacity_=new QSpinBox;opacity_->setRange(1,100);opacity_->setValue(100);opacity_->setSuffix(" %");form->addRow("不透明度",opacity_);
    pressure_=new QCheckBox("压感控制大小（笔刷／喷枪）");
    pressure_->setChecked(PreferenceSettings().value("Tool/BrushTool/PressureOn",true).toBool());form->addRow(pressure_);
    pressure_value_=new QLabel("笔压：等待数位笔输入");form->addRow(pressure_value_);
    auto* pencil_note=new QLabel("原版铅笔为固定笔触，不使用压感。");pencil_note->setWordWrap(true);form->addRow(pencil_note);
    connect(radius_,&QDoubleSpinBox::valueChanged,this,[this](double value){
        for(auto* c:canvases())c->options.radius=value;
    });
    connect(opacity_,&QSpinBox::valueChanged,this,[this](int value){
        for(auto* c:canvases())c->options.opacity=std::uint16_t(value*65535/100);
    });
    connect(pressure_,&QCheckBox::toggled,this,[this](bool value){
        PreferenceSettings().setValue("Tool/BrushTool/PressureOn",value);
        for(auto* c:canvases())c->pressure_enabled=value;
    });
    options->addTab(drawing_options,"绘图");
    fill_options_=new FillOptions;options->addTab(fill_options_,"填充");
    fill_options_->changed=[this]{
        if(!publish_fill_settings())return;
        const bool metric=fill_options_->settings().use_mm_for_tools!=0;
        if(line_color_options_)line_color_options_->set_use_mm(metric);
        if(line_volume_options_)line_volume_options_->set_use_mm(metric);
        if(joint_line_options_)joint_line_options_->set_use_mm(metric);
        if(blur_tool_options_)blur_tool_options_->set_use_mm(metric);
        if(dust_tool_options_)dust_tool_options_->set_use_mm(metric);
        if(select_wand_options_)select_wand_options_->set_metric(metric);
        if(raster_stroke_options_)raster_stroke_options_->set_use_mm(metric);
        if(eraser_options_)eraser_options_->set_use_mm(metric);
        if(geometry_options_)geometry_options_->set_use_mm(metric);
        if(select_trace_options_)select_trace_options_->set_use_mm(metric);
        for(auto* canvas:canvases()){canvas->refresh_preference_cursor();canvas->select_wand_metric=metric;}
        update_context();
    };
    line_color_options_=new LineColorOptions;options->addTab(line_color_options_,"线色");
    line_color_options_->changed=[this]{
        const auto serial=++filter_provider_serial_[0];
        const QPointer<MainWindow> alive(this);
        const QPointer<LineColorOptions> provider(line_color_options_);
        const auto settings=line_color_options_->settings();
        std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
        for(const auto& c:targets){if(c)c->set_line_color_settings(settings);if(!alive||!provider||filter_provider_serial_[0]!=serial)return;}
        update_context();
    };
    blur_tool_options_=new FilterToolOptions(retas::FilterToolKind::Blur);options->addTab(blur_tool_options_,"模糊");
    dust_tool_options_=new FilterToolOptions(retas::FilterToolKind::Dust);options->addTab(dust_tool_options_,"除尘");
    for(auto* provider:{blur_tool_options_,dust_tool_options_}){
        const auto kind=provider==blur_tool_options_?retas::FilterToolKind::Blur:retas::FilterToolKind::Dust;
        provider->changed=[this,provider,kind]{
            const auto index=kind==retas::FilterToolKind::Blur?1:2;const auto serial=++filter_provider_serial_[index];
            const QPointer<MainWindow> alive(this);const auto settings=provider->settings();
            const QPointer<FilterToolOptions> source(provider);
            std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
            for(const auto& c:targets){if(c)c->set_filter_tool_settings(kind,settings);if(!alive||!source||filter_provider_serial_[index]!=serial)return;}
            update_context();
        };
    }
    const auto units_changed=[this](bool enabled){
        auto settings=fill_options_->settings();settings.use_mm_for_tools=enabled;fill_options_->set_settings(settings);
        if(!publish_fill_settings())return;
        line_color_options_->set_use_mm(enabled);if(geometry_options_)geometry_options_->set_use_mm(enabled);blur_tool_options_->set_use_mm(enabled);dust_tool_options_->set_use_mm(enabled);
        if(extended_tool_options_)extended_tool_options_->set_smooth_metric(enabled);
        if(line_volume_options_)line_volume_options_->set_use_mm(enabled);
        if(joint_line_options_)joint_line_options_->set_use_mm(enabled);
        if(raster_stroke_options_)raster_stroke_options_->set_use_mm(enabled);
        if(eraser_options_)eraser_options_->set_use_mm(enabled);
        if(select_trace_options_)select_trace_options_->set_use_mm(enabled);
        if(select_wand_options_)select_wand_options_->set_metric(enabled);
        for(auto* canvas:canvases()){canvas->select_wand_metric=enabled;canvas->refresh_preference_cursor();}
    };
    line_color_options_->units_changed=units_changed;
    blur_tool_options_->units_changed=units_changed;dust_tool_options_->units_changed=units_changed;
    spuit_options_=new SpuitOptions;options->addTab(spuit_options_,"取色");
    spuit_options_->changed=[this]{
        const auto settings=spuit_options_->settings();
        for(auto* c:canvases())c->spuit_settings=settings;
        update_context();
    };
    layer_move_options_=new LayerMoveOptions;options->addTab(layer_move_options_,"图层移动");
    layer_move_options_->changed=[this]{
        const auto serial=++layer_move_provider_serial_;const QPointer<MainWindow> alive(this);
        const QPointer<LayerMoveOptions> source(layer_move_options_);if(!source)return;
        const auto settings=source->settings();std::vector<QPointer<Canvas>> targets;
        for(auto* canvas:canvases())targets.emplace_back(canvas);
        for(const auto& canvas:targets){
            if(canvas)canvas->set_layer_move_settings(settings);
            if(!alive||!source||serial!=layer_move_provider_serial_)return;
        }
        update_context();
    };
    auto* guide_options=new QWidget;guide_options->setObjectName("guide-tool-options");auto* guide_form=new QFormLayout(guide_options);
    auto* guide_note=new QLabel("按住参考线拖动，沿对应轴拖出画布可删除。Delete 仍用于清除图像选区。");
    guide_note->setWordWrap(true);guide_form->addRow(guide_note);
    auto* guide_color_button=new QToolButton;guide_color_button->setObjectName("guide-color");guide_color_button->setText("参考线颜色…");
    guide_color_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);guide_form->addRow(guide_color_button);
    const auto guide_display=[](std::uint64_t color){return QColor((color>>8)&255,(color>>24)&255,(color>>40)&255,(color>>56)&255);};
    const QPointer<QToolButton> guide_button(guide_color_button);
    const auto refresh_guide_color=[guide_button,guide_display]{if(guide_button){QPixmap swatch(24,16);swatch.fill(guide_display(Canvas::guide_color()));guide_button->setIcon(QIcon(swatch));}};
    refresh_guide_color();
    connect(guide_color_button,&QToolButton::clicked,this,[this,guide_button,guide_display,refresh_guide_color]{
        const QPointer<MainWindow> alive(this);const auto original=Canvas::guide_color();const auto displayed=guide_display(original);
        const auto selected=QColorDialog::getColor(displayed,this,"参考线颜色",QColorDialog::ShowAlphaChannel);
        if(!alive||!guide_button||!selected.isValid()||selected.rgba()==displayed.rgba())return;
        // An unchanged 8-bit swatch must not overwrite the original 16-bit
        // low bytes. Actual edits expand each chosen byte by native *0x101.
        const auto wide=[](int value){return std::uint64_t(value)*0x101u;};
        Canvas::set_guide_color(wide(selected.red())|(wide(selected.green())<<16)|(wide(selected.blue())<<32)|(wide(selected.alpha())<<48));
        refresh_guide_color();
    });
    options->addTab(guide_options,"对象选择");
    line_volume_options_=new LineVolumeOptions;options->addTab(line_volume_options_,"线宽");
    line_volume_options_->units_changed=units_changed;
    line_volume_options_->changed=[this]{
        const auto serial=++filter_provider_serial_[3];const QPointer<MainWindow> alive(this);
        const auto provider=line_volume_options_;if(!provider)return;const auto settings=provider->settings();
        std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
        for(const auto& c:targets){if(c)c->set_line_volume_settings(settings);if(!alive||!provider||filter_provider_serial_[3]!=serial)return;}
        update_context();
    };
    joint_line_options_=new JointLineOptions;options->addTab(joint_line_options_,"接线");
    joint_line_options_->units_changed=units_changed;
    joint_line_options_->changed=[this]{
        const auto serial=++filter_provider_serial_[4];const QPointer<MainWindow> alive(this);
        const auto provider=joint_line_options_;if(!provider)return;const auto settings=provider->settings();
        std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
        for(const auto& c:targets){if(c)c->set_joint_line_settings(settings);if(!alive||!provider||filter_provider_serial_[4]!=serial)return;}
        update_context();
    };
    select_lasso_options_=new SelectLassoOptions;options->addTab(select_lasso_options_,"套索选择");
    select_lasso_options_->changed=[this]{
        const auto serial=++select_lasso_provider_serial_;const QPointer<MainWindow> alive(this);const auto provider=select_lasso_options_;
        if(!provider)return;const auto settings=provider->settings();std::vector<QPointer<Canvas>> targets;
        for(auto* canvas:canvases())targets.emplace_back(canvas);
        for(const auto& canvas:targets){if(canvas)canvas->set_select_lasso_settings(settings);if(!alive||!provider||serial!=select_lasso_provider_serial_)return;}
        update_context();
    };
    select_wand_options_=new SelectWandOptions;options->addTab(select_wand_options_,"魔棒选择");
    select_wand_options_->set_metric(fill_options_->settings().use_mm_for_tools!=0);
    select_wand_options_->changed=[this]{
        if(!select_wand_options_)return;
        const auto settings=select_wand_options_->settings();
        for(auto* canvas:canvases()){canvas->select_wand_settings=settings;canvas->select_wand_metric=fill_options_->settings().use_mm_for_tools!=0;}
        update_context();
    };
    raster_stroke_options_=new RasterStrokeOptions;options->addTab(raster_stroke_options_,"画笔／喷枪");
    raster_stroke_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    raster_stroke_options_->set_active_tool(current_tool_);
    raster_stroke_options_->changed=[this]{
        const QPointer<MainWindow> alive(this);const auto provider=raster_stroke_options_;if(!provider)return;
        if((fill_options_->settings().use_mm_for_tools!=0)!=provider->use_mm()){
            auto settings=fill_options_->settings();settings.use_mm_for_tools=provider->use_mm();fill_options_->set_settings(settings);
            const auto callback=fill_options_->changed;if(callback)callback();if(!alive||!provider)return;
        }
        const auto brush=provider->brush_settings();const auto airbrush=provider->airbrush_settings();
        for(auto* canvas:canvases()){canvas->brush_tool_settings=brush;canvas->airbrush_tool_settings=airbrush;}
        update_context();
    };
    eraser_options_=new EraserOptions;options->addTab(eraser_options_,"橡皮");
    eraser_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    eraser_options_->set_active(current_tool_=="ERAS");
    eraser_options_->changed=[this]{
        const QPointer<MainWindow> alive(this);const auto provider=eraser_options_;if(!provider)return;
        if((fill_options_->settings().use_mm_for_tools!=0)!=provider->use_mm()){
            auto settings=fill_options_->settings();settings.use_mm_for_tools=provider->use_mm();fill_options_->set_settings(settings);
            const auto callback=fill_options_->changed;if(callback)callback();if(!alive||!provider)return;
        }
        const auto settings=provider->settings();for(auto* canvas:canvases()){canvas->eraser_tool_settings=settings;canvas->refresh_preference_cursor();}
        update_context();
    };

    select_trace_options_=new SelectTraceOptions;options->addTab(select_trace_options_,"描画选择");
    select_trace_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    select_trace_options_->set_active(current_tool_=="SLTR");
    select_trace_options_->changed=[this]{
        const QPointer<MainWindow> alive(this);const auto provider=select_trace_options_;if(!provider)return;
        if((fill_options_->settings().use_mm_for_tools!=0)!=provider->use_mm()){
            auto settings=fill_options_->settings();settings.use_mm_for_tools=provider->use_mm();fill_options_->set_settings(settings);
            const auto callback=fill_options_->changed;if(callback)callback();if(!alive||!provider)return;
        }
        const auto settings=provider->settings();for(auto* view:canvases())view->select_trace_settings=settings;
        update_context();
    };
    select_rect_options_=new SelectRectOptions;options->addTab(select_rect_options_,"矩形／椭圆选择");
    select_rect_options_->changed=[this]{const auto provider=select_rect_options_;if(!provider)return;
        const auto settings=provider->settings();for(auto* view:canvases())view->select_rect_settings=settings;update_context();};
    geometry_options_=new GeometryToolOptions;
    geometry_options_->changed=[this]{for(auto* view:canvases()){view->line_tool_settings=geometry_options_->line_settings();view->shape_tool_settings=geometry_options_->shape_settings();}update_context();};
    geometry_options_->units_changed=units_changed;
    dock("WINDOW_TOOLOPTION","工具选项",options,Qt::LeftDockWidgetArea);

    auto* colors=new QWidget;auto* color_layout=new QVBoxLayout(colors);color_layout->setContentsMargins(0,0,0,0);
    swatch_=new QPushButton("当前颜色");swatch_->setObjectName("foreground-color");swatch_->setMinimumHeight(36);color_layout->addWidget(swatch_);
    connect(swatch_,&QPushButton::clicked,this,[this]{
        const QPointer<MainWindow> alive(this);const auto before=foreground_;const auto alpha=use_alpha_;
        const QColor displayed(before.r/257,before.g/257,before.b/257,before.a/257);
        const auto c=QColorDialog::getColor(displayed,this,"颜色",QColorDialog::ShowAlphaChannel);
        if(alive&&foreground_==before&&use_alpha_==alpha&&c.isValid()&&c!=displayed)
            set_foreground(retas::Pixel::rgba8(c.red(),c.green(),c.blue(),c.alpha()));
    });
    palette_=new ColorPalette;palette_->current_color_changed=[this](retas::Pixel color){set_foreground(color);};
    palette_->alternate_color_changed=[this](retas::Pixel color){set_alternate(color);};palette_->set_alternate_color(alternate_);
    color_layout->addWidget(palette_,1);dock("WINDOW_COLORPALETTE","颜色面板",colors,Qt::RightDockWidgetArea);

    reference_=new ReferencePanel;
    reference_->color_picked=[this](retas::Pixel color,bool add){
        const QPointer<MainWindow> alive(this);set_foreground(color);if(!alive)return;
        if(add&&palette_){palette_->set_swatch(std::size_t(picked_palette_slot_%80),color);picked_palette_slot_=(picked_palette_slot_+1)%80;}
    };
    reference_->current_reference_requested=[this]{execute("REFERENCE_CURRENT");};
    reference_->file_activated=[this](const QString& path){statusBar()->showMessage("色见本："+QFileInfo(path).fileName(),3000);};
    reference_->viewport_changed=[this](double scale,QPointF offset){if(reference_->sync_scroll())if(auto* canvas=active_canvas())canvas->set_view_transform(scale,offset);};
    reference_->error=[this](const QString& message){error(message);};
    auto* reference_dock=dock("WINDOW_SUBPALETTE","色见本",reference_,Qt::RightDockWidgetArea);reference_dock->hide();

    sequence_=new SequencePanel;
    sequence_->close_queue=native_owner_closes_;
    sequence_->path_is_open=[this](const QString& path){
        const auto identity=path_identity(path);
        return std::ranges::any_of(file_states_,[&](const auto& file){
            return path_identity(file.source_path)==identity||path_identity(file.sequence_path)==identity;
        });
    };
    sequence_->file_activated=[this](const QString& path){open_sequence_document(path);};
    sequence_->save_current_requested=[this](const QString& path){
        const auto identity=path_identity(path);
        for(auto* canvas:canvases()){
            const auto found=file_states_.find(canvas->document.get());
            if(found!=file_states_.end()&&path_identity(found->sequence_path)==identity){save_document(canvas);return;}
        }
    };
    sequence_->save_all_requested=[this](const QStringList& paths){save_all_documents(paths);};
    sequence_->error=[this](const QString& message){error(message);};
    locator_=new ColorLocator(this);dock("WINDOW_COLORLOCATOR","局部放大与坐标",locator_,Qt::RightDockWidgetArea)->hide();
    batch_palette_=new BatchPalette(this);
    batch_palette_->bucket_settings=[this]{return fill_options_->settings();};
    batch_palette_->sequence_paths=[this]{return sequence_->paths();};
    batch_palette_->current_path=[this]{return sequence_->current_path();};
    batch_palette_->pending_documents=[this]{
        QStringList pending;
        for(auto it=file_states_.cbegin();it!=file_states_.cend();++it)
            if(it.key()->modified()||!document_views_ready(it.key()))pending<<it->source_path;
        return pending;
    };
    batch_palette_->saved_frame=[this](const QString& path){
        for(auto* view:canvases()){
            const auto doc=view->document;
            const auto it=file_states_.find(doc.get());
            if(it==file_states_.end()||path_identity(it->source_path)!=path_identity(path)||doc->modified()||!document_views_ready(doc.get()))continue;
            auto loaded=load_document_file(path,it->read_options);
            retas::Document refreshed(std::move(loaded.data));refreshed.path=native_path(path);
            refreshed.set_history_limit(doc->history_limit());
            std::swap(*doc,refreshed);*it=std::move(loaded.file);refresh_document_views(doc.get());return;
        }
    };
    batch_palette_->apply_current=[this](const retas::BatchSet& set,std::size_t list){
        const QPointer<MainWindow> alive(this);
        const QPointer<Canvas> canvas(active_canvas());if(!canvas)throw std::invalid_argument("请打开画稿。");
        const auto document=canvas->document;
        cancel_document_gestures(document.get());
        if(!alive||!canvas||canvas->document!=document||active_canvas()!=canvas)return;
        auto runtime=batch_palette_->runtime();
        const auto result=retas::execute_batch_set_current(*document,set,list,runtime);
        if(alive)refresh_document_views(document.get());
        if(!result.completed)throw std::runtime_error(result.error.empty()?"批处理未完成。":result.error);
    };
    dock("WINDOW_BATCH","批处理集合",batch_palette_,Qt::RightDockWidgetArea)->hide();
    dock("WINDOW_PREVIEWER","胶片预览",sequence_->make_previewer(this),Qt::RightDockWidgetArea)->hide();
    auto* sequence_dock=dock("WINDOW_BROWSER","胶片／文件浏览器",sequence_,Qt::LeftDockWidgetArea);sequence_dock->hide();

    auto* text_options=new QWidget;auto* text_form=new QFormLayout(text_options);
    auto* operation=new QComboBox;operation->setObjectName("text-operation");operation->addItems({"描画选中的光栅平面","建立文本图层","建立指示文本图层"});
    operation->setCurrentIndex(std::clamp(PreferenceSettings().value("TextTool/Operation",0).toInt(),0,2));text_form->addRow("输出",operation);
    auto* indication=new QCheckBox("为文本附加指示线");indication->setObjectName("text-attach-line");indication->setChecked(PreferenceSettings().value("TextTool/DirectionText",false).toBool());text_form->addRow(indication);
    options->addTab(text_options,"文本");
    const auto update_text=[this,operation,indication]{
        const QPointer<MainWindow> alive(this);const int value=operation->currentIndex();const bool attach=indication->isChecked();
        PreferenceSettings settings;settings.setValue("TextTool/Operation",value);settings.setValue("TextTool/DirectionText",attach);
        std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
        for(const auto& target:targets){if(target){target->text_operation=value;target->text_attach_line=attach;target->cancel_gesture();}
            if(!alive||operation->currentIndex()!=value||indication->isChecked()!=attach)return;}
    };
    connect(operation,&QComboBox::currentIndexChanged,this,update_text);connect(indication,&QCheckBox::toggled,this,update_text);
    auto* light_options=new QWidget;auto* light_form=new QFormLayout(light_options);
    auto* guideline=new QCheckBox("显示对齐辅助线");guideline->setObjectName("light-move-show-guideline");guideline->setChecked(PreferenceSettings().value("LightMoveTool/ShowGuideLine",true).toBool());light_form->addRow(guideline);options->addTab(light_options,"灯箱移动");
    connect(guideline,&QCheckBox::toggled,this,[this](bool value){PreferenceSettings().setValue("LightMoveTool/ShowGuideLine",value);for(auto* c:canvases()){c->light_move_show_guideline=value;c->update();}});
    options->addTab(geometry_options_,"线条／形状参数");
    extended_tool_options_=new ExtendedToolOptions;options->addTab(extended_tool_options_,"折线／渐变／印章／平滑");
    extended_tool_options_->changed=[this]{for(auto* view:canvases()){view->line_push_settings=extended_tool_options_->push;view->polyline_tool_settings=extended_tool_options_->polyline;view->gradation_tool_settings=extended_tool_options_->gradation;view->stamp_tool_settings=extended_tool_options_->stamp;view->set_line_smooth_settings(extended_tool_options_->smooth);}update_context();};
    extended_tool_options_->smooth_requested=[this]{const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(active_canvas());if(!owner||!alive)return;try{const auto result=retas::execute_vector_line_smooth_command(*owner,extended_tool_options_->smooth,{owner->application_vector_selection_flags.value_or(1),true});if(!result.error.empty())throw std::invalid_argument(result.error);refresh_document_views(owner.get());}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}};
    auto* effect_options=new QWidget;effect_options->setObjectName("airbrush-effect-options");auto* effect_form=new QFormLayout(effect_options);
    auto* effect_mm=new QDoubleSpinBox;effect_mm->setObjectName("airbrush-effect-mm");effect_mm->setRange(0.1,20);effect_mm->setDecimals(1);effect_mm->setSingleStep(0.1);effect_mm->setSuffix(" mm");effect_mm->setValue(PreferenceSettings().value("Tool/AirBrushEffectTool/EffectSizeMm",1.0).toDouble());
    auto* effect_px=new QSpinBox;effect_px->setObjectName("airbrush-effect-px");effect_px->setRange(1,200);effect_px->setSuffix(" px");effect_px->setValue(PreferenceSettings().value("Tool/AirBrushEffectTool/EffectSizePx",10).toInt());
    effect_form->addRow("毫米半径",effect_mm);effect_form->addRow("像素半径",effect_px);
    auto* effect_help=new QLabel("点击至少两个颜色区域，Enter 确认；Escape 撤回最后一点。支持普通、标记且可见的同 DPI 32/64 位光栅平面。");effect_help->setWordWrap(true);effect_form->addRow(effect_help);
    connect(effect_mm,&QDoubleSpinBox::valueChanged,this,[](double value){PreferenceSettings().setValue("Tool/AirBrushEffectTool/EffectSizeMm",value);});
    connect(effect_px,&QSpinBox::valueChanged,this,[](int value){PreferenceSettings().setValue("Tool/AirBrushEffectTool/EffectSizePx",value);});
    options->addTab(effect_options,"柔化效果");
    auto* transform_options=new QWidget;transform_options->setObjectName("transform-tool-options");auto* transform_form=new QFormLayout(transform_options);
    for(const auto& entry:{std::pair{"缩放",retas::FloatingTransformCommand::Scale},std::pair{"旋转",retas::FloatingTransformCommand::Rotate}}){
        auto* button=new QPushButton(entry.first);button->setObjectName(entry.second==retas::FloatingTransformCommand::Scale?"transform-tool-scale":"transform-tool-rotate");transform_form->addRow(button);
        connect(button,&QPushButton::clicked,this,[this,command=entry.second]{try{transform_selection(command);}catch(const std::exception& e){error(QString::fromUtf8(e.what()));}});
    }
    auto* transform_help=new QLabel("先建立选区，再选择缩放或旋转。对话框打开后可拖动画布手柄，确认提交或取消还原。");transform_help->setWordWrap(true);transform_form->addRow(transform_help);options->addTab(transform_options,"变换");
    for(const auto tag:{QString("FRMV"),QString("VPMV")}){
        auto* page=new QWidget;page->setObjectName(tag+"-options");auto* form=new QFormLayout(page);
        auto* help=new QLabel(tag=="FRMV"?"选择画框图层的原点或摄影画框平面后，打开编辑器。":"选择消失点图层的消失点平面后，打开编辑器。");help->setWordWrap(true);form->addRow(help);
        auto* start=new QPushButton("打开编辑器");start->setObjectName(tag+"-edit");form->addRow(start);options->addTab(page,tag=="FRMV"?"画框移动":"消失点移动");
        connect(start,&QPushButton::clicked,this,[this,tag]{try{edit_geometry_tool(tag=="VPMV");}catch(const std::exception& e){error(QString::fromUtf8(e.what()));}});
    }
    options->addTab(create_stylos_pen_options(units_changed,[this]{for(auto* view:canvases())view->refresh_preference_cursor();}),"钢笔");
    light_table_=new LightTablePanel;light_table_->target_base=[this]()->std::optional<retas::BaseInfo>{const auto* canvas=active_canvas();if(!canvas)return {};return canvas->document->data.base;};light_table_->target_dpi=[this]{const auto* canvas=active_canvas();return canvas?canvas->document->data.base.dpi:144;};
    light_table_->set_interaction_blocked(true);
    light_table_->open_copy_requested=[this](const QString& path){open_file(path);};
    light_table_->swap_image_requested=[this](const QString& path){return swap_light_table_image(path);};
    light_table_->sequence_context_requested=[this]()->std::optional<LightTableSequenceContext>{
        if(!active_canvas()||sequence_->paths().isEmpty())return std::nullopt;
        return LightTableSequenceContext{sequence_->paths(),std::max(0,sequence_->current_index()),std::clamp(light_table_->model()->policy().sequence,0,100)};
    };
    light_table_->linked_sequence_step_requested=[this](int direction){sequence_->navigate(direction>0?SequenceNavigation::Next:SequenceNavigation::Previous);};
    light_table_->linked_sequence_goto_requested=[this]{show_panel("WINDOW_BROWSER");if(auto* frame=sequence_->findChild<QSpinBox*>("sequence-goto-frame")){frame->setFocus();frame->selectAll();}};
    light_table_->model_changed=[this]{
        const auto model=light_table_->model();for(auto it=light_tables_.begin();it!=light_tables_.end();++it)if(it.value()==model&&it.key())it.key()->update();
        if(auto* canvas=active_canvas();canvas&&light_tables_.value(canvas)==model)fill_options_->set_light_references_available(model->has_light_line(),model->has_light_color());
        update_context();
    };
    light_table_->error=[this](const QString& message){error(message);};
    auto* light_dock=dock("WINDOW_LIGHTTABLE","灯箱",light_table_,Qt::LeftDockWidgetArea);light_dock->hide();

    layer_palette_=new NativeLayerPalette(this);layers_=layer_palette_->layers();
    dock("WINDOW_LAYER","图层／平面",layer_palette_,Qt::RightDockWidgetArea);
    const auto activate_layer_target=[this](QTreeWidgetItem* item){
        if(auto* c=active_canvas();c&&item){
            const auto serial=++layer_selection_serial_;const QPointer<MainWindow> alive(this);
            const int layer=item->data(0,Qt::UserRole).toInt();const int plane=item->data(0,Qt::UserRole+1).toInt();
            if(layer<0||layer>=int(c->document->data.layers.size()))return;
            const auto owner=settle_active_edit(c);if(!alive||layer_selection_serial_!=serial||!owner)return;
            if(layer>=int(owner->data.layers.size())||(plane>=0&&plane>=int(owner->data.layers[layer].planes.size())))return;
            if(layer!=owner->data.current_layer||(plane>=0&&plane!=owner->data.layers[layer].current_plane))
                for(auto* view:canvases())if(view->document==owner)view->end_pen_history_group();
            const bool activate_owner=plane<0||layer!=owner->data.current_layer;
            // Native layer-name activation replaces the owner selection;
            // plane-name activation within that owner preserves its siblings.
            // A child of another owner is a merged-tree adaptation: activate
            // its owner first, then its plane.
            if(activate_owner)
                for(auto& item:owner->data.layers)item.common.flags[2]=0;
            owner->data.current_layer=layer;
            auto& target=owner->data.layers[layer];target.common.flags[2]=1;
            if(plane>=0&&plane<int(target.planes.size())){
                target.current_plane=plane;
                for(auto& item:target.planes)item.common.flags[2]=0;
                target.planes[plane].common.flags[2]=1;
            }
            // Native hidden-target activation reveals the node without
            // raster history, floating settlement or a dirty increment.
            bool revealed=false;
            if(activate_owner)revealed=owner->set_visibility(std::size_t(layer),{},true,false);
            if(plane>=0)revealed=owner->set_visibility(std::size_t(layer),std::size_t(plane),true,false)||revealed;
            if(revealed)refresh_document_views(owner.get());else update_context();
        }
    };
    connect(layers_,&QTreeWidget::currentItemChanged,this,activate_layer_target);
    static_cast<LayerTree*>(layers_)->edit_target_reactivated=activate_layer_target;
    static_cast<LayerTree*>(layers_)->move_selection_requested=[this](const std::vector<int>& indices,bool selected){
        auto* canvas=active_canvas();if(!canvas)return;
        const auto serial=++layer_selection_serial_;const QPointer<MainWindow> alive(this);
        const auto owner=settle_active_edit(canvas);if(!alive||layer_selection_serial_!=serial||!owner)return;
        bool changed=false;
        for(const int index:indices){
            if(index<0||index>=int(owner->data.layers.size())||(!selected&&index==owner->data.current_layer))continue;
            auto& flag=owner->data.layers[index].common.flags[2];
            if(flag!=int(selected)){flag=int(selected);changed=true;}
        }
        if(changed)update_context();
    };
    static_cast<LayerTree*>(layers_)->plane_selection_requested=[this](int layer,const std::vector<int>& indices,bool selected){
        const auto serial=++layer_selection_serial_;const QPointer<MainWindow> alive(this);
        const auto owner=settle_active_edit(active_canvas());if(!alive||layer_selection_serial_!=serial||!owner)return;
        if(layer!=owner->data.current_layer||layer<0||layer>=int(owner->data.layers.size()))return;
        auto& target=owner->data.layers[layer];bool changed=false;
        for(int index:indices){if(index<0||index>=int(target.planes.size())||(!selected&&index==target.current_plane))continue;
            auto& flag=target.planes[index].common.flags[2];if(flag!=int(selected)){flag=int(selected);changed=true;}}
        if(changed)update_context();
    };
    static_cast<LayerTree*>(layers_)->interaction_error=[this](const QString& message){error(message);};
    static_cast<LayerTree*>(layers_)->begin_reorder=[this](int layer,int plane)->LayerTree::ReorderBinding{
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
        const auto owner=settle_active_edit(canvas);if(!alive||!canvas||!owner)return {};
        if(layer<0||layer>=int(owner->data.layers.size()))return {};
        const auto& source=owner->data.layers[layer];
        if(plane>=0){if(plane>=int(source.planes.size())||!source.planes[plane].common.flags[2])return {};}
        else if(!source.common.flags[2])return {};
        const auto target=std::make_shared<const EditTargetSnapshot>(*owner);const auto generation=owner->state_generation();
        const auto floating=owner->floating_selection();const auto floating_generation=owner->floating_selection_generation();
        const auto serial=layer_selection_serial_;
        const auto valid=[alive,canvas,owner,target,generation,floating,floating_generation,serial]{
            return alive&&canvas&&alive->active_canvas()==canvas&&canvas->document==owner&&alive->layer_selection_serial_==serial
                &&owner->state_generation()==generation&&owner->floating_selection()==floating&&owner->floating_selection_generation()==floating_generation
                &&target->matches(*owner)&&alive->document_views_ready(owner.get());
        };
        return {valid,[alive,owner,valid,layer,plane](std::size_t gap){
            if(!valid())return;
            try{if(plane>=0)owner->move_selected_planes(std::size_t(layer),gap,"移动平面组");else owner->move_selected_layers(gap,"移动图层组");
                if(alive)alive->refresh_document_views(owner.get());
            }catch(const std::exception& e){if(alive)alive->error(QString::fromUtf8(e.what()));}
        }};
    };
    static_cast<LayerTree*>(layers_)->visibility_clicked=[this](QTreeWidgetItem* item){
        if(auto* c=active_canvas();c&&item){
            const int layer=item->data(0,Qt::UserRole).toInt(),plane=item->data(0,Qt::UserRole+1).toInt();
            const bool visible=item->checkState(0)!=Qt::Checked;
            QPointer<MainWindow> alive(this);QPointer<Canvas> canvas(c);const auto owner=c->document;const auto generation=owner->state_generation();
            cancel_document_gestures(owner.get());if(!alive||!canvas||canvas->document!=owner||active_canvas()!=canvas||owner->state_generation()!=generation)return;
            if(layer<0||layer>=int(owner->data.layers.size())||(plane>=0&&plane>=int(owner->data.layers[layer].planes.size())))return;
            if(owner->set_visibility(std::size_t(layer),plane>=0?std::optional<std::size_t>(std::size_t(plane)):std::nullopt,visible))
                refresh_document_views(owner.get());
        }
    };

    auto* plane_view=layer_palette_->planes();auto* layer_view=static_cast<LayerTree*>(layers_);connect(plane_view,&QTreeWidget::currentItemChanged,this,activate_layer_target);plane_view->edit_target_reactivated=activate_layer_target;plane_view->move_selection_requested=layer_view->move_selection_requested;plane_view->plane_selection_requested=layer_view->plane_selection_requested;plane_view->visibility_clicked=layer_view->visibility_clicked;plane_view->begin_reorder=layer_view->begin_reorder;plane_view->interaction_error=layer_view->interaction_error;

    for(int i=0;i<5;++i){
        std::shared_ptr<retas::ColorChartDocument> document;
        const auto group=QString("ColorChartPalette/ColorChartPalette%1").arg(QChar('A'+i));
        const auto path=PreferenceSettings().value(group+"/ColorChartPath").toString();
        try{if(QFileInfo::exists(path))document=std::make_shared<retas::ColorChartDocument>(retas::load_color_chart(native_path(path)));}
        catch(const std::exception& e){statusBar()->showMessage(QString("色指定表 %1 恢复失败：%2").arg(QChar('A'+i),QString::fromUtf8(e.what())),10000);}
        if(!document)document=std::make_shared<retas::ColorChartDocument>();
        document->set_history_limit(PreferenceSettings().history_limit());
        auto* editor=new ColorChartEditor(document);chart_palettes_[std::size_t(i)]=editor;
        editor->color_picked=[this](retas::Pixel color,CurrentColorSlot slot){if(slot==CurrentColorSlot::Primary)set_foreground(color);else set_alternate(color);};
        editor->current_color=[this](CurrentColorSlot slot){return slot==CurrentColorSlot::Primary?foreground_:alternate_;};
        editor->active_color_slot=[this] {return palette_&&palette_->alternate_active()?CurrentColorSlot::Alternate:CurrentColorSlot::Primary;};
        editor->changed=[this]{update_context();};editor->error=[this](const QString& message){error(message);};
        auto* chart_dock=dock(QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i)),QString("色指定表 %1").arg(QChar('A'+i)),editor,Qt::RightDockWidgetArea);
        connect(chart_dock,&QDockWidget::visibilityChanged,this,[this,editor,chart_dock](bool visible){if(sidebar_)return;if(!visible&&chart_dock->isHidden()&&active_view_==editor){if(auto* host=workspace_->activeSubWindow())activate_view(host->widget());else{active_view_.clear();light_table_->set_interaction_blocked(true);update_context();}}});
        chart_dock->setVisible(PreferenceSettings().value(group+"/ColorChartPaletteVisivle",false).toBool());
    }
    set_foreground(foreground_,true);
}
void MainWindow::setup_sidebar(){
    sidebar_=new SidebarWorkspace(this);
    const QStringList order{"WINDOW_TOOL","WINDOW_TOOLOPTION","WINDOW_LIGHTTABLE","WINDOW_BROWSER","WINDOW_PREVIEWER","WINDOW_BATCH","WINDOW_COLORLOCATOR","WINDOW_COLORPALETTE","WINDOW_LAYER","WINDOW_SUBPALETTE","WINDOW_COLORCHART_A","WINDOW_COLORCHART_B","WINDOW_COLORCHART_C","WINDOW_COLORCHART_D","WINDOW_COLORCHART_E"};
    for(const auto& id:order){auto* dock=docks_.value(id);if(!dock)continue;
        const bool left=id=="WINDOW_TOOL"||id=="WINDOW_TOOLOPTION"||id=="WINDOW_LIGHTTABLE"||id=="WINDOW_BROWSER"||id=="WINDOW_PREVIEWER";
        const QString column=left?((id=="WINDOW_TOOL"||id=="WINDOW_TOOLOPTION")?"left-tools":"left-reference"):(id.startsWith("WINDOW_COLORCHART_")?"right-charts":"right-color");
        const bool open=!dock->isHidden();sidebar_->register_panel(id,dock,open,column,left?Qt::LeftDockWidgetArea:Qt::RightDockWidgetArea,id=="WINDOW_TOOL"?272:240);
        if(auto* toggle=actions_.value(id))toggle->setChecked(open);
        QList<QAction*> commands;for(auto it=actions_.begin();it!=actions_.end();++it){
            const auto& key=it.key();if((id=="WINDOW_LAYER"&&(key.startsWith("LAYER_")||key.startsWith("CEL_LAYER_")||key.startsWith("CEL_PLANE_")))||(id.startsWith("WINDOW_COLORCHART_")&&key.startsWith("CHART_"))||(id=="WINDOW_SUBPALETTE"&&key=="REFERENCE_CURRENT")||(id=="WINDOW_COLORPALETTE"&&key=="PALETTE_NEXT_GROUP"))commands.append(it.value());
        }sidebar_->set_panel_actions(id,commands);
    }
    sidebar_->presentation_changed=[this]{update_context();};
    sidebar_->panel_open_changed=[this](const QString& id,bool open){if(auto* a=actions_.value(id)){QSignalBlocker guard(a);a->setChecked(open);}if(!open&&docks_.value(id)&&active_view_==docks_.value(id)->widget()){if(auto* host=workspace_->activeSubWindow())activate_view(host->widget());else{active_view_.clear();update_context();}}update_context();};
    sidebar_->panel_activated=[this](const QString& id){
        if(auto* dock=docks_.value(id)){
            if(auto* chart=dynamic_cast<ColorChartEditor*>(dock->widget()))activate_view(chart);
            // A detached document can legitimately be active while the MDI
            // selection names another document. Ordinary panels keep that owner.
            else if(!active_view_||!host_for(active_view_)){
                if(auto* host=workspace_->activeSubWindow())activate_view(host->widget());
            }
        }
    };
    if(!screen()||screen()->availableGeometry().width()<1400){sidebar_->set_column_mode("left-reference",SidebarMode::Icons);sidebar_->set_column_mode("right-charts",SidebarMode::Icons);}
}
void MainWindow::show_panel(const QString& id){if(sidebar_)sidebar_->reveal_panel(id);else if(auto* dock=docks_.value(id)){dock->show();dock->raise();}}
void MainWindow::ensure_tabbed_maximized(QMdiSubWindow* host){
    if(maximizing_tab_||!host||workspace_->viewMode()!=QMdiArea::TabbedView||!workspace_->subWindowList().contains(host)||host->property("detached").toBool())return;
    QScopedValueRollback guard(maximizing_tab_,true);if(!host->isMaximized())host->showMaximized();
}
void MainWindow::showEvent(QShowEvent* event){
    QMainWindow::showEvent(event);QTimer::singleShot(0,this,[this]{fit_workspace_window(this);});
    watch_workspace_screen(this);
}
void MainWindow::set_foreground(retas::Pixel color,bool force_refresh){
    if(!use_alpha_)color.a=65535;
    if(!force_refresh&&foreground_==color){
        // A numeric palette edit can temporarily show input alpha that the
        // disabled-alpha service rejects. Restore that UI mirror only.
        if(palette_&&palette_->current_color()!=color)palette_->set_current_color(color);
        return;
    }
    foreground_=color;
    if(swatch_){
        const bool dark=std::uint64_t(color.r)+color.g+color.b<90000;
        swatch_->setStyleSheet(QString("background:rgba(%1,%2,%3,%4);color:%5")
            .arg(color.r/257).arg(color.g/257).arg(color.b/257).arg(color.a/257).arg(dark?"white":"black"));
    }
    if(palette_)palette_->set_current_color(color);
    if(fill_options_)fill_options_->set_foreground(color);
    for(auto* canvas:canvases())canvas->options.color=color;
    persist_current_colors();
    if(const auto provider=geometry_options_)provider->set_foreground(color);
}
void MainWindow::set_alternate(retas::Pixel color){
    if(!use_alpha_)color.a=65535;
    alternate_=color;if(palette_)palette_->set_alternate_color(color);persist_current_colors();
}
void MainWindow::persist_current_colors() const {
    const auto packed=[](retas::Pixel p){return (qulonglong(p.a)<<48)|(qulonglong(p.b)<<32)|(qulonglong(p.g)<<16)|p.r;};
    PreferenceSettings saved;saved.setValue("AppColor/UseAlpha",int(use_alpha_));
    saved.setValue("AppColor/ForegroundColor",packed(foreground_));saved.setValue("AppColor/BackgroundColor",packed(alternate_));
}
void MainWindow::set_use_alpha(bool enabled){
    // sub_425DA0 changes both slots before publication. Re-enabling does not
    // recover alpha that was discarded when the flag was turned off.
    use_alpha_=enabled;if(!enabled){foreground_.a=65535;alternate_.a=65535;}
    for(auto* canvas:canvases()){canvas->use_alpha=enabled;canvas->options.color=foreground_;}
    const QPointer<MainWindow> alive(this);
    set_foreground(foreground_,true);if(!alive)return;
    set_alternate(alternate_);update_context();
}
std::vector<Canvas*> MainWindow::canvases() const{
    std::vector<Canvas*> result;
    for(const auto& guarded:views_)if(guarded)if(auto* canvas=dynamic_cast<Canvas*>(guarded->widget()))result.push_back(canvas);
    return result;
}
QMdiSubWindow* MainWindow::host_for(QWidget* view) const{
    for(const auto& guarded:views_)if(guarded&&guarded->widget()==view)return guarded;
    return nullptr;
}
QMdiSubWindow* MainWindow::add_view(QWidget* view,const QString& title){
    auto* canvas_key=dynamic_cast<Canvas*>(view);
    if(canvas_key)view_document_owners_[canvas_key]=canvas_key->document;
    auto* host=workspace_->addSubWindow(view);host->setAttribute(Qt::WA_DeleteOnClose);host->setProperty("base-title",title);
    host->setProperty("detached",false);host->setWindowTitle(title);views_.push_back(host);host->installEventFilter(this);
    connect(host,&QObject::destroyed,this,[this,canvas_key]{
        auto document_owner=view_document_owners_.take(canvas_key);
        if(auto model=light_tables_.take(canvas_key))model->changed={};
        std::erase_if(views_,[](const QPointer<QMdiSubWindow>& item){return item.isNull();});
        QTimer::singleShot(0,this,[this,document_owner=std::move(document_owner)]{
            (void)document_owner;
            std::set<retas::Document*> alive;for(auto* canvas:canvases())alive.insert(canvas->document.get());
            for(auto it=file_states_.begin();it!=file_states_.end();)if(!alive.contains(it.key())){
                if(sequence_&&!it->sequence_path.isEmpty())sequence_->update_dirty(it->sequence_path,false);
                rendered_generations_.remove(it.key());it=file_states_.erase(it);
            }else ++it;
            if(active_view_&&!host_for(active_view_))active_view_.clear();update_context();
        });
    });
    host->show();activate_view(view);return host;
}
void MainWindow::activate_view(QWidget* view){
    if(active_view_==view){update_context();return;}
    active_view_=view;
    if(auto* canvas=dynamic_cast<Canvas*>(view)){
        canvas->stamp_tool=stamp_tool_;canvas->stamp_source=stamp_source_;
    if(geometry_options_){canvas->line_tool_settings=geometry_options_->line_settings();canvas->shape_tool_settings=geometry_options_->shape_settings();}
    if(extended_tool_options_){canvas->line_push_settings=extended_tool_options_->push;canvas->polyline_tool_settings=extended_tool_options_->polyline;canvas->gradation_tool_settings=extended_tool_options_->gradation;canvas->stamp_tool_settings=extended_tool_options_->stamp;canvas->set_line_smooth_settings(extended_tool_options_->smooth);}
    bind_light_table(canvas);const auto model=light_tables_.value(canvas);light_table_->set_model(model);light_table_->set_interaction_blocked(false);
        fill_options_->set_light_references_available(model->has_light_line(),model->has_light_color());
    }else if(light_table_)light_table_->set_interaction_blocked(true);
    update_context();
}
void MainWindow::observe_view_activation(QWidget* view){
    if(reparenting_view_)return;
    auto* previous=host_for(active_view_);auto* candidate=host_for(view);
    // Qt reactivates its remembered MDI page when a main-window palette gains
    // focus. That is not a request to replace a live detached command owner.
    if(previous&&previous->property("detached").toBool()&&candidate&&!candidate->property("detached").toBool())return;
    activate_view(view);
}
void MainWindow::select_document_view(QMdiSubWindow* target){
    QPointer<MainWindow> alive(this);QPointer<QMdiSubWindow> host(target);
    if(!host||!host_for(host->widget()))return;
    activate_view(host->widget());if(!alive||!host)return;
    if(workspace_->subWindowList().contains(host))workspace_->setActiveSubWindow(host);
    if(alive&&host)activate_view(host->widget());
}
void MainWindow::bind_light_table(Canvas* canvas){
    if(!canvas||light_tables_.contains(canvas))return;
    auto model=std::make_shared<LightTableModel>();PreferenceSettings settings;model->restore_settings(settings);
    canvas->light_table_model=model;
    light_tables_[canvas]=model;QPointer<Canvas> guarded=canvas;
    model->changed=[this,guarded,weak=std::weak_ptr<LightTableModel>(model)]{
        if(!guarded)return;guarded->update();
        if(auto current=weak.lock();light_table_&&active_canvas()==guarded){if(light_table_->model()==current)light_table_->refresh();else light_table_->set_model(current);fill_options_->set_light_references_available(current->has_light_line(),current->has_light_color());}
        update_context();
    };
    canvas->light_table_render_items=[this,guarded,model]{
        if(!guarded)return std::vector<LightTableRenderItem>{};const auto& data=guarded->document->data;
        return model->render_items(LightTableGeometry::from_document(data,file_states_.value(guarded->document.get()).is_native()||file_states_.value(guarded->document.get()).source_path.isEmpty()));
    };
    canvas->fill_references=[this,guarded,model]{
        if(!guarded)return retas::FillReferences{};const auto& data=guarded->document->data;QPointF origin;
        if(data.current_layer>=0&&data.current_layer<int(data.layers.size())){
            const auto& layer=data.layers[std::size_t(data.current_layer)];origin+=QPointF(layer.common.x,layer.common.y);
        }
        return model->fill_references(origin,LightTableGeometry::from_document(data,file_states_.value(guarded->document.get()).is_native()||file_states_.value(guarded->document.get()).source_path.isEmpty()));
    };
    canvas->light_table_color_at=[this,guarded,model](QPointF point){
        if(!guarded)return std::optional<retas::Pixel>{};const auto& data=guarded->document->data;
        return model->color_at(point,LightTableGeometry::from_document(data,file_states_.value(guarded->document.get()).is_native()||file_states_.value(guarded->document.get()).source_path.isEmpty()));
    };
}
void MainWindow::cancel_document_gestures(retas::Document* document){
    if(!document)return;
    const QPointer<MainWindow> alive(this);
    std::vector<QPointer<Canvas>> targets;for(auto* canvas:canvases())targets.emplace_back(canvas);
    for(const auto& canvas:targets){
        if(canvas&&(canvas->document.get()==document||canvas->gesture_document().get()==document))canvas->cancel_gesture();
        if(!alive)return;
    }
}
bool MainWindow::document_views_ready(const retas::Document* owner) const noexcept{
    for(const auto& host:views_)if(host)if(auto* view=dynamic_cast<Canvas*>(host->widget()))
        if((view->document.get()==owner||view->gesture_document().get()==owner)&&!view->document_handoff_ready())return false;
    return true;
}
bool MainWindow::settle_document_views(const std::shared_ptr<retas::Document>& owner){
    const QPointer<MainWindow> alive(this);
    std::vector<QPointer<Canvas>> pending;
    for(auto* view:canvases())if((view->document==owner||view->gesture_document()==owner)&&!view->document_handoff_ready())pending.emplace_back(view);
    for(const auto& view:pending){
        if(!view||(view->document!=owner&&view->gesture_document()!=owner)||!view->settle_for_edit())return false;
        if(!alive)return false;
    }
    return document_views_ready(owner.get());
}
bool MainWindow::settle_document_content(const std::shared_ptr<retas::Document>& owner){
    const QPointer<MainWindow> alive(this);
    if(!settle_document_views(owner)||!alive)return false;
    if(!owner->has_floating_selection())return true;
    // Foreign finalization legitimately appends layers and changes current.
    // Prepare the post-finalization notification guard before publication, so
    // allocating that guard cannot leave a newly committed target unrefreshed.
    auto settled=*owner;settled.finalize_floating_selection();
    const EditTargetSnapshot target(settled);const auto generation=settled.state_generation();
    static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,settled);
    const auto valid=[&]{return alive&&owner->state_generation()==generation&&target.matches(*owner)&&document_views_ready(owner.get());};
    try{refresh_document_views(owner.get());}
    catch(...){if(!valid())return false;throw;}
    return valid();
}
Canvas* MainWindow::active_canvas() const{
    if(active_view_)return dynamic_cast<Canvas*>(active_view_.data());
    auto* host=workspace_->activeSubWindow();return host?dynamic_cast<Canvas*>(host->widget()):nullptr;
}
ColorChartEditor* MainWindow::active_chart() const{
    if(active_view_)return dynamic_cast<ColorChartEditor*>(active_view_.data());
    auto* host=workspace_->activeSubWindow();return host?dynamic_cast<ColorChartEditor*>(host->widget()):nullptr;
}
ColorChartEditor* MainWindow::command_chart(const QString& command) const{
    if(auto* chart=active_chart();chart&&host_for(chart))return chart;
    if(!(active_view_&&host_for(active_view_)))if(auto* host=workspace_->activeSubWindow())if(auto* chart=dynamic_cast<ColorChartEditor*>(host->widget()))return chart;
    if(command=="CHART_VIEW_LARGE"||command=="CHART_VIEW_SMALL")return nullptr;
    for(int index=0;index<5;++index){
        const auto key=QString("WINDOW_COLORCHART_%1").arg(QChar('A'+index));
        if(auto* dock=docks_.value(key);dock&&(sidebar_?sidebar_->panel_presented(key):dock->isVisible()))return chart_palettes_[std::size_t(index)];
    }
    return nullptr;
}
void MainWindow::refresh_document_views(retas::Document* document,Canvas* source){
    if(!document||synchronizing_)return;
    const QPointer<MainWindow> alive(this);std::shared_ptr<retas::Document> owner;
    std::vector<QPointer<Canvas>> targets;
    for(auto* canvas:canvases())if(canvas->document.get()==document){owner=canvas->document;if(canvas!=source)targets.emplace_back(canvas);}
    if(!owner)return;
    synchronizing_=true;const auto reset=qScopeGuard([alive]{if(alive)alive->synchronizing_=false;});
    for(const auto& canvas:targets){
        if(canvas&&canvas->document==owner)canvas->refresh();
        if(!alive)return;
    }
    rendered_generations_[owner.get()]=owner->state_generation();update_context();
}
void MainWindow::synchronize_document(Canvas* source){
    if(!source||synchronizing_)return;
    if(source==active_canvas()&&reference_&&reference_->sync_scroll())reference_->set_view_transform(source->zoom(),source->pan());
    if(auto* host=host_for(source)){
        const auto previous=host->property("preference-last-zoom");host->setProperty("preference-last-zoom",source->zoom());
        if(previous.isValid()&&previous.toDouble()!=source->zoom()&&!host->isMaximized()&&PreferenceSettings().value("PrefInfo/InterlockWindowSize",1).toInt()){
            const auto page=source->document_to_viewport().mapRect(QRectF(0,0,source->document->data.base.width(),source->document->data.base.height()));
            const auto available=host->isWindow()&&host->screen()?host->screen()->availableGeometry():workspace_->viewport()->rect();const auto extra=host->size()-source->drawable_rect().size();const QSize desired(int(std::clamp(std::ceil(page.width())+extra.width(),1.0,double(std::max(1,available.width())))),int(std::clamp(std::ceil(page.height())+extra.height(),1.0,double(std::max(1,available.height())))));host->resize(desired);host->move(std::clamp(host->x(),available.left(),std::max(available.left(),available.right()-desired.width()+1)),std::clamp(host->y(),available.top(),std::max(available.top(),available.bottom()-desired.height()+1)));
        }
    }
    auto* document=source->document.get();const auto generation=document->state_generation();
    if(rendered_generations_.value(document,generation)!=generation)refresh_document_views(document,source);
    else update_context();
}
void MainWindow::add_document(std::shared_ptr<retas::Document> doc,const QString& title,std::optional<DocumentFileState> file){
    doc->application_vector_selection_flags=PreferenceSettings().value("VecselectType",0x321u).toUInt();
    auto selected=doc->region_selection;selected.vector_flags=*doc->application_vector_selection_flags;doc->set_region_selection(std::move(selected));
    auto* identity=doc.get();
    if(!file_states_.contains(identity)){
        // Native collection loading selects the saved-current member after
        // inserting it: earlier markers are cleared, later raw markers remain.
        // Do this only on initial workspace entry, never on sibling views or
        // subsequent panel refreshes.
        initialize_loaded_selection(doc->data);
    }
    if(file){
        if(doc->path.empty()&&!file->source_path.isEmpty())doc->path=native_path(file->source_path);
        file_states_[identity]=std::move(*file);
    }else if(!file_states_.contains(identity))file_states_[identity]=DocumentFileState{};
    rendered_generations_[identity]=doc->state_generation();
    retas::ensure_attached_temporary_layers(*doc,current_tool_=="PNCL"?8:1);
    auto* canvas=new Canvas(std::move(doc));canvas->pressure_setting=pressure_setting_;canvas->document->set_history_limit(PreferenceSettings().history_limit());canvas->tool=current_tool_.toStdString();canvas->options.color=foreground_;
    canvas->text_operation=std::clamp(PreferenceSettings().value("TextTool/Operation",0).toInt(),0,2);canvas->text_attach_line=PreferenceSettings().value("TextTool/DirectionText",false).toBool();canvas->light_move_show_guideline=PreferenceSettings().value("LightMoveTool/ShowGuideLine",true).toBool();
    bind_light_table(canvas);
    canvas->options.radius=radius_->value();canvas->options.opacity=std::uint16_t(opacity_->value()*65535/100);canvas->pressure_enabled=pressure_->isChecked();
    canvas->set_fill_settings(fill_options_->settings());
    if(raster_stroke_options_){canvas->brush_tool_settings=raster_stroke_options_->brush_settings();canvas->airbrush_tool_settings=raster_stroke_options_->airbrush_settings();}
    if(eraser_options_)canvas->eraser_tool_settings=eraser_options_->settings();
    if(select_trace_options_)canvas->select_trace_settings=select_trace_options_->settings();
    canvas->spuit_settings=spuit_options_->settings();
    canvas->layer_move_settings=layer_move_options_?layer_move_options_->settings():retas::LayerMoveSettings{};canvas->layer_move_phase=layer_move_phase_;
    canvas->use_alpha=use_alpha_;
    canvas->line_color_settings=line_color_options_->settings();
    if(select_rect_options_)canvas->select_rect_settings=select_rect_options_->settings();
    if(select_lasso_options_)canvas->select_lasso_settings=select_lasso_options_->settings();
    if(select_wand_options_)canvas->select_wand_settings=select_wand_options_->settings();
    canvas->select_wand_metric=fill_options_->settings().use_mm_for_tools!=0;
    if(line_volume_options_)canvas->line_volume_settings=line_volume_options_->settings();
    if(joint_line_options_)canvas->joint_line_settings=joint_line_options_->settings();
    canvas->blur_tool_settings=blur_tool_options_->settings();canvas->dust_tool_settings=dust_tool_options_->settings();
    canvas->set_zoom_options({actions_["ZOOM_MODE"]->isChecked(),actions_["ZOOM_DRAG"]->isChecked(),actions_["ZOOM_SNAP"]->isChecked()});
    canvas->set_paint_check_rgb(actions_["PAINT_CHECK_RGB"]->isChecked());
    canvas->pressure_changed=[this](double value){pressure_value_->setText(QString("笔压：%1%").arg(value*100,0,'f',0));};
    canvas->changed=[this,canvas]{synchronize_document(canvas);};
    canvas->pixels_changed=[this,canvas](QRect damage){
        for(auto* sibling:canvases())if(sibling!=canvas&&sibling->document==canvas->document){
            if(damage.isEmpty())sibling->update();else sibling->refresh_damage(damage);
        }
        rendered_generations_[canvas->document.get()]=canvas->document->state_generation();
    };
    canvas->error=[this](const QString& message){error(message);};
    canvas->consecutive_fill_point=[this](retas::Point p,std::uint64_t color){if(batch_palette_)batch_palette_->record_fill_point(int(p.x),int(p.y),color);};
    canvas->geometry_tool_requested=[this]{try{edit_geometry_tool(current_tool_=="VPMV");}catch(const std::exception& e){error(QString::fromUtf8(e.what()));}};
    canvas->color_picked=[this](retas::Pixel color){set_foreground(color);};
    canvas->context_menu_requested=[this,canvas](QPoint position){if(active_canvas()!=canvas)return;QMenu menu(this);for(const auto* id:{"EDIT_UNDO","EDIT_REDO","EDIT_CUT","EDIT_COPY","EDIT_PASTE"})if(auto* action=actions_.value(id))menu.addAction(action);menu.exec(position);};
    auto* host=add_view(canvas,title);
    const auto screens=QApplication::screens();int monitor=PreferenceSettings().value("PrefInfo/CelWindowMonitor",0).toInt();if(monitor<0||monitor>=screens.size())monitor=0;
    if(!screens.isEmpty()&&!host->isMaximized()){const auto area=workspace_->viewport()->rect();const auto work=screens[monitor]->availableGeometry();const QRect mapped(work.topLeft()-workspace_->viewport()->mapToGlobal(QPoint{}),work.size());const auto intersection=area.intersected(mapped);const auto available=intersection.isEmpty()?area:intersection;host->setGeometry(QRect(available.topLeft(),host->size().boundedTo(available.size())));}
    host->setProperty("preference-last-zoom",canvas->zoom());canvas->initialize_preference_view();canvas->refresh_preference_cursor();update_context();
}
void MainWindow::add_chart(std::shared_ptr<retas::ColorChartDocument> document,const QString& title){
    document->set_history_limit(PreferenceSettings().history_limit());
    auto* editor=new ColorChartEditor(std::move(document));editor->color_picked=[this](retas::Pixel color,CurrentColorSlot slot){if(slot==CurrentColorSlot::Primary)set_foreground(color);else set_alternate(color);};
    editor->current_color=[this](CurrentColorSlot slot){return slot==CurrentColorSlot::Primary?foreground_:alternate_;};editor->changed=[this]{update_context();};editor->error=[this](const QString& message){error(message);};
    editor->active_color_slot=[this] {return palette_&&palette_->alternate_active()?CurrentColorSlot::Alternate:CurrentColorSlot::Primary;};
    QPointer<QMdiSubWindow> host=add_view(editor,title);editor->preferred_size_changed=[host](QSize size){if(host)host->resize(size);};update_context();
}
void MainWindow::open_chart(const QString& path){
    const auto identity=path_identity(path);
    for(const auto& guarded:views_)if(guarded)if(auto* editor=dynamic_cast<ColorChartEditor*>(guarded->widget()))
        if(path_identity(ui_path(editor->document()->path))==identity){if(guarded->property("detached").toBool()){guarded->show();guarded->raise();guarded->activateWindow();activate_view(editor);}else select_document_view(guarded);return;}
    for(int i=0;i<5;++i)if(auto* editor=chart_palettes_[std::size_t(i)];editor&&path_identity(ui_path(editor->document()->path))==identity){
        show_panel(QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i)));activate_view(editor);return;
    }
    auto document=std::make_shared<retas::ColorChartDocument>(retas::load_color_chart(native_path(path)));
    add_chart(std::move(document),QFileInfo(path).fileName());
}
bool MainWindow::save_chart(ColorChartEditor* editor,bool save_as,bool exact){
    if(!editor)return false;auto document=editor->document();QString path=ui_path(document->path);
    if(save_as||path.isEmpty()||exact){
        path=preference_save_file("SaveChart",this,exact?"色指定表原始字节无损另存":"保存色指定表",path,"PaintMan Color Chart (*.rcc);;旧版 Color Chart (*.ccf)");
        if(path.isEmpty())return false;
    }
    if(QFileInfo(path).suffix().isEmpty())path+=".rcc";
    const auto destination=path_identity(path);
    if(score_path_in_use(path)){error("一个已打开摄影表已占用此保存路径。");return false;}
    for(auto it=file_states_.begin();it!=file_states_.end();++it)if(path_identity(it->source_path)==destination){error("另一个已打开画稿已占用此保存路径。");return false;}
    for(const auto& guarded:views_)if(guarded)if(auto* other=dynamic_cast<ColorChartEditor*>(guarded->widget());other&&other->document()!=document&&path_identity(ui_path(other->document()->path))==destination){error("另一个已打开色指定表已占用此保存路径。");return false;}
    for(auto* other:chart_palettes_)if(other&&other->document()!=document&&path_identity(ui_path(other->document()->path))==destination){error("另一个常驻色指定表已占用此保存路径。");return false;}
    try{
        editor->save_as(native_path(path),retas::color_chart_format_from_path(native_path(path)),exact?retas::ColorChartSavePolicy::ExactRaw:retas::ColorChartSavePolicy::NativeCanonical);
        if(!exact)for(const auto& guarded:views_)if(guarded)if(auto* sibling=dynamic_cast<ColorChartEditor*>(guarded->widget());sibling&&sibling->document()==document)guarded->setProperty("base-title",QFileInfo(path).fileName());
        if(!exact)for(int i=0;i<5;++i)if(chart_palettes_[std::size_t(i)]==editor)PreferenceSettings().setValue(QString("ColorChartPalette/ColorChartPalette%1/ColorChartPath").arg(QChar('A'+i)),QFileInfo(path).absoluteFilePath());
        touch_recent_file(path);update_context();return true;
    }catch(const std::exception& e){error(QString::fromUtf8(e.what()));return false;}
}
void MainWindow::new_document(){
    const QPointer<MainWindow> alive(this);QPointer<QDialog> dialog(new QDialog(this));const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("new-document-dialog");dialog->setWindowTitle("新建画稿");auto* layout=new QFormLayout(dialog);
    PreferenceSettings saved;const QString prefix="Data/NewCelDlg/";
    const auto raw_length=[&](const char* key,double fallback){const auto bytes=saved.value(prefix+key).toByteArray();if(bytes.size()!=24)return retas::Length{fallback,0,144};retas::Reader r(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(24)),retas::Endian::Little);const auto value=r.f64();const auto unit=r.i32();r.u32();return retas::Length{value,unit,r.f64()};};
    std::array<retas::Length,2> custom{raw_length("CelImageWidth",1920),raw_length("CelImageHeight",1080)};const auto original_custom=custom;
    const auto pixel_value=[](const retas::Length& length,double dpi){retas::BaseInfo b;b.dpi=dpi;b.lengths[0]=length;return b.width();};
    auto* dpi=new QDoubleSpinBox(dialog);dpi->setObjectName("new-document-dpi");dpi->setRange(37.5,1440);dpi->setDecimals(4);dpi->setValue(saved.value(prefix+"CelResolution",144).toDouble());
    auto* width=new QSpinBox(dialog);auto* height=new QSpinBox(dialog);width->setObjectName("new-document-width");height->setObjectName("new-document-height");width->setRange(64,20000);height->setRange(64,20000);
    width->setValue(pixel_value(custom[0],dpi->value()));height->setValue(pixel_value(custom[1],dpi->value()));
    auto* unit=new QComboBox(dialog);unit->setObjectName("new-document-unit");unit->addItems({"像素","厘米","毫米","英寸"});unit->setCurrentIndex(std::clamp(saved.value(prefix+"CelUnit",0).toInt(),0,3));
    std::array<QDoubleSpinBox*,2> physical{new QDoubleSpinBox(dialog),new QDoubleSpinBox(dialog)};for(int i=0;i<2;++i){physical[i]->setDecimals(8);physical[i]->setRange(.000001,100000);physical[i]->setObjectName(i?"new-document-physical-height":"new-document-physical-width");}
    layout->addRow("单位",unit);layout->addRow("宽度（像素）",width);layout->addRow("高度（像素）",height);layout->addRow("宽度",physical[0]);layout->addRow("高度",physical[1]);layout->addRow("分辨率（dpi）",dpi);
    auto papers=native_preferences_root()?retas::load_paper_preferences(*native_preferences_root(),native_preferences_encoding()):retas::default_paper_preferences();
    auto* paper=new QComboBox(dialog);paper->setObjectName("new-document-paper");paper->addItem("自定义尺寸");for(const auto& p:papers.papers)paper->addItem(QString::fromStdString(p.name));layout->insertRow(0,"纸张预设",paper);
    auto* details=new QCheckBox("详细设置",dialog);details->setChecked(saved.value(prefix+"CelDescription",0).toInt()!=0);layout->addRow(details);auto* detail_widget=new QWidget(dialog);auto* detail_form=new QFormLayout(detail_widget);layout->addRow(detail_widget);detail_widget->setVisible(details->isChecked());connect(details,&QCheckBox::toggled,detail_widget,&QWidget::setVisible);
    auto* maximum=new QDoubleSpinBox(dialog);maximum->setObjectName("new-document-maximum-percent");maximum->setRange(1,10000);maximum->setDecimals(4);maximum->setValue(saved.value(prefix+"CelMaxUpFrame",100).toDouble());detail_form->addRow("最大放大画框 %",maximum);
    auto* horizontal=new QDoubleSpinBox(dialog);auto* vertical=new QDoubleSpinBox(dialog);horizontal->setObjectName("new-document-ratio-horizontal");vertical->setObjectName("new-document-ratio-vertical");for(auto* box:{horizontal,vertical}){box->setRange(.01,100);box->setDecimals(6);}horizontal->setValue(saved.value(prefix+"CelRateHorizontal",1).toDouble());vertical->setValue(saved.value(prefix+"CelRateVertical",1).toDouble());detail_form->addRow("画布横向比例",horizontal);detail_form->addRow("画布纵向比例",vertical);
    auto* position=new QComboBox(dialog);position->setObjectName("new-document-frame-position");position->addItems({"左上","右上","右下","左下","中央"});position->setCurrentIndex(std::clamp(saved.value(prefix+"CelFramePos",5).toInt()-1,0,4));detail_form->addRow("画框位置",position);
    const auto paper_options=[&]{return retas::PaperCreateOptions{maximum->value(),horizontal->value(),vertical->value(),position->currentIndex()+1};};
    auto* geometry_error=new QLabel(dialog);geometry_error->setObjectName("new-document-geometry-error");geometry_error->setWordWrap(true);layout->addRow(geometry_error);double accepted_dpi=dpi->value();
    const auto update_units=[&]{const QSignalBlocker a(physical[0]),b(physical[1]);const auto u=unit->currentIndex();layout->setRowVisible(width,u==0);layout->setRowVisible(height,u==0);layout->setRowVisible(physical[0],u!=0);layout->setRowVisible(physical[1],u!=0);for(int i=0;i<2;++i){const auto pixels=i?height->value():width->value();physical[i]->setValue(pixels/dpi->value()*(u==1?2.54:u==2?25.4:1));}};
    const auto update_paper=[&]{if(paper->currentIndex()<=0)return;try{const auto base=retas::paper_preference_base(papers.papers.at(std::size_t(paper->currentIndex()-1)),paper_options());if(base.width()>20000||base.height()>20000||base.width()<64||base.height()<64)throw std::invalid_argument("纸张尺寸超出新建画稿支持范围。");const QSignalBlocker a(width),b(height),c(dpi);width->setValue(base.width());height->setValue(base.height());dpi->setValue(base.dpi);update_units();}catch(const std::exception& e){QMessageBox::warning(dialog,"纸张预设",QString::fromUtf8(e.what()));}};
    connect(paper,&QComboBox::currentIndexChanged,dialog,[&](int index){if(index>0)update_paper();});
    for(auto* box:{maximum,horizontal,vertical})connect(box,&QDoubleSpinBox::valueChanged,dialog,[&]{update_paper();});connect(position,&QComboBox::currentIndexChanged,dialog,[&]{update_paper();});
    for(int i=0;i<2;++i){auto* pixels=i?height:width;connect(pixels,&QSpinBox::valueChanged,dialog,[&,i](int value){custom[i]={double(value),0,dpi->value()};paper->setCurrentIndex(0);update_units();});connect(physical[i],&QDoubleSpinBox::valueChanged,dialog,[&,i,pixels](double value){const retas::Length candidate{value,unit->currentIndex(),dpi->value()};int converted{};try{converted=pixel_value(candidate,dpi->value());if(converted<64||converted>20000)throw std::invalid_argument("尺寸须在64至20000像素之间。");}catch(const std::exception& e){geometry_error->setText(QString::fromUtf8(e.what()));update_units();return;}geometry_error->clear();custom[i]=candidate;paper->setCurrentIndex(0);const QSignalBlocker guard(pixels);pixels->setValue(converted);});}
    connect(unit,&QComboBox::currentIndexChanged,dialog,[&]{update_units();});connect(dpi,&QDoubleSpinBox::valueChanged,dialog,[&]{int w{},h{};try{w=pixel_value(custom[0],dpi->value());h=pixel_value(custom[1],dpi->value());if(w<64||w>20000||h<64||h>20000)throw std::invalid_argument("分辨率变化后的尺寸须在64至20000像素之间。");}catch(const std::exception& e){geometry_error->setText(QString::fromUtf8(e.what()));const QSignalBlocker guard(dpi);dpi->setValue(accepted_dpi);return;}geometry_error->clear();accepted_dpi=dpi->value();paper->setCurrentIndex(0);const QSignalBlocker a(width),b(height);width->setValue(w);height->setValue(h);update_units();});update_units();
    if(saved.value(prefix+"CelSizeType",0).toInt()==1&&papers.current>=0&&papers.current<int(papers.papers.size()))paper->setCurrentIndex(papers.current+1);
    if(!alive||!dialog)return;
    auto* family=new QComboBox(dialog);family->setObjectName("new-document-family");for(const auto& item:retas::new_layer_families())if(item.id==0x11000800u||item.id==0x11001000u||item.id==0x21200000u||item.id==0x10000100u)family->addItem(QString::fromUtf8(item.name.data()),QVariant::fromValue(item.id));family->addItem("Stylos 矢量作画图层（DGA）",0x22100000u);const int saved_family=family->findData(saved.value(prefix+"CelNewLayerType",0x11000800u).toUInt());family->setCurrentIndex(saved_family>=0?saved_family:0);layout->addRow("初始图层",family);
    auto* depth=new QComboBox(dialog);depth->setObjectName("new-document-depth");depth->addItem("8 bit / 通道",32);depth->addItem("16 bit / 通道",64);depth->setCurrentIndex(saved.value(prefix+"CelNewLayerBitCount",32).toInt()==64?1:0);layout->addRow("精度",depth);
    auto* adjust=new QComboBox(dialog);adjust->setObjectName("new-document-adjust-kind");adjust->addItem("亮度 / 对比度",1);adjust->addItem("色阶",2);adjust->addItem("色调曲线",4);layout->addRow("调整类型",adjust);
    const auto controls=[&]{const bool visible=family->currentData().toUInt()==0x40000200u;adjust->setVisible(visible);layout->labelForField(adjust)->setVisible(visible);depth->setEnabled(family->currentData().toUInt()==0x10000100u);};connect(family,&QComboBox::currentIndexChanged,dialog,controls);controls();
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(dialog->exec()!=QDialog::Accepted||!dialog||!alive)return;
    const int bit_count=family->currentData().toUInt()==0x10000100u?depth->currentData().toInt():32;
    auto data=retas::make_document(width->value(),height->value(),bit_count,dpi->value());retas::LayerCreateOptions options;options.family=family->currentData().toUInt();options.depth=bit_count;
    if(paper->currentIndex()>0)data.base=retas::paper_preference_base(papers.papers.at(std::size_t(paper->currentIndex()-1)),paper_options());
    else{for(int i=0;i<2;++i)data.base.lengths[i]=data.base.lengths[i+4]=data.base.lengths[i+14]=custom[i];if(data.base.width()!=width->value()||data.base.height()!=height->value())throw std::invalid_argument("自定义画稿尺寸超出范围。");}
    options.adjust.kind=adjust->currentData().toInt()==2?retas::FilterKind::Level:adjust->currentData().toInt()==4?retas::FilterKind::ToneCurve:retas::FilterKind::Contrast;options.adjust.settings=retas::default_filter_settings(options.adjust.kind);
    if(options.family==0x40000200){QPointer<FilterDialog> settings(new FilterDialog(static_cast<const retas::DocumentData*>(nullptr),options.adjust.kind,options.adjust.settings,this));const auto dispose=qScopeGuard([&]{if(settings)delete settings.data();});if(settings->exec()!=QDialog::Accepted||!settings||!alive||!dialog)return;options.adjust.settings=settings->settings();}
    data.layers.clear();
    if(options.family==0x22100000u){
        auto prefs=retas::default_application_preferences();
        auto& count=std::get<std::int32_t>(prefs.at("ColorTracePlaneNum"));
        count=saved.value("PrefInfo/ColorTracePlaneNum",count).toInt();
        const auto read_color=[&](const std::string& key){
            auto& color=std::get<std::uint64_t>(prefs.at(key));
            color=saved.value("PrefInfo/"+QString::fromStdString(key),qulonglong(color)).toULongLong();
        };
        read_color("MainLineColor");
        for(int i=0;i<6;++i)read_color("ColorTraceColor"+std::to_string(i));
        data.layers.push_back(retas::make_stylos_vector_drawing_layer(data.base,prefs));
        data.dga=true;
    }else data.layers.push_back(retas::make_layer(data.base,options));
    data.current_layer=0;
    saved.setValue(prefix+"CelNewLayerType",options.family);saved.setValue(prefix+"CelNewLayerBitCount",bit_count);saved.setValue(prefix+"CelSizeType",paper->currentIndex()>0?1:0);saved.setValue(prefix+"CelUnit",unit->currentIndex());saved.setValue(prefix+"CelDescription",int(details->isChecked()));saved.setValue(prefix+"CelMaxUpFrame",maximum->value());saved.setValue(prefix+"CelRateHorizontal",horizontal->value());saved.setValue(prefix+"CelRateVertical",vertical->value());saved.setValue(prefix+"CelFramePos",position->currentIndex()+1);
    if(paper->currentIndex()==0){saved.setValue(prefix+"CelResolution",dpi->value());for(int i=0;i<2;++i){const QString key=prefix+(i?"CelImageHeight":"CelImageWidth");if(custom[i]!=original_custom[i]||!saved.contains(key)){const auto bytes=retas::paper_preference_length(custom[i]);saved.setValue(key,QByteArray(reinterpret_cast<const char*>(bytes.data()),24));}}}
    if(paper->currentIndex()>0){retas::LayerCreateOptions frame;frame.family=0x40001000u;frame.depth=32;if(options.family!=frame.family)data.layers.push_back(retas::make_layer(data.base,frame));papers.current=paper->currentIndex()-1;if(auto root=native_preferences_root())retas::save_paper_preferences(*root,papers,native_preferences_encoding());}
    auto names=retas::default_application_preferences();names["NewFileName"]=saved.value("PrefInfo/NewFileName","untitled").toString().toStdString();names["NewFileNumber"]=std::int32_t(saved.value("PrefInfo/NewFileNumber",1).toInt());names["IncrementFileNumber"]=std::int32_t(saved.value("PrefInfo/IncrementFileNumber",1).toInt());const auto title=retas::next_document_name(names);add_document(std::make_shared<retas::Document>(std::move(data)),QString::fromStdString(title));saved.setValue("PrefInfo/NewFileNumber",std::get<std::int32_t>(names.at("NewFileNumber")));
}
std::optional<LoadedDocument> MainWindow::prepare_file_document(const QString& path){
        const auto ext=QFileInfo(path).suffix().toLower();ImageReadOptions options;
        if(ext=="psd"){
                const auto layers=retas::psd_layers(retas::read_file(native_path(path)));
                if(!layers.empty()){
                    QDialog dialog(this);dialog.setWindowTitle("Photoshop 图层导入");QFormLayout layout(&dialog);QComboBox layer;
                    layer.addItem("合并图像",-1);for(std::size_t i=0;i<layers.size();++i){const auto& name=layers[i].name;
                        layer.addItem(QString("%1 · %2").arg(i+1).arg(QString::fromLocal8Bit(reinterpret_cast<const char*>(name.data()),name.size())),int(i));}
                    layout.addRow("读取内容",&layer);QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
                    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
                    if(dialog.exec()!=QDialog::Accepted)return std::nullopt;options.psd_layer=layer.currentData().toInt();
                }
        }
        if(ext=="rla"){
                const auto probe=retas::decode_rla(retas::read_file(native_path(path)));
                if(probe.max_object_id){
                    QDialog dialog(this);dialog.setWindowTitle("RLA 导入设置");QFormLayout layout(&dialog);
                    QCheckBox filter("仅导入指定 Object ID");QSpinBox object;object.setRange(1,int(probe.max_object_id));object.setEnabled(false);
                    connect(&filter,&QCheckBox::toggled,&object,&QSpinBox::setEnabled);layout.addRow(&filter);layout.addRow("Object ID",&object);
                    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
                    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
                    if(dialog.exec()!=QDialog::Accepted)return std::nullopt;if(filter.isChecked()){if(object.value()==10000)throw std::invalid_argument("Object ID 10000 is reserved for RLA Z depth");options.rla_selection=unsigned(object.value());}
                }
        }
    auto loaded=load_document_file(path,options);initialize_loaded_selection(loaded.data);loaded.file.sequence_path.clear();return loaded;
}
Canvas* MainWindow::open_file_document(const QString& path){
    try{
        const auto identity=path_identity(path);
        for(auto* canvas:canvases()){
            const auto state=file_states_.find(canvas->document.get());
            if(state!=file_states_.end()&&path_identity(state->source_path)==identity){
                auto* host=host_for(canvas);
                if(host->property("detached").toBool()){host->show();host->raise();host->activateWindow();activate_view(canvas);}
                else select_document_view(host);
                return canvas;
            }
        }
        auto prepared=prepare_file_document(path);if(!prepared)return nullptr;
        auto loaded=std::move(*prepared);auto doc=std::make_shared<retas::Document>(std::move(loaded.data));const auto identity_document=doc.get();
        doc->path=native_path(loaded.file.source_path);add_document(std::move(doc),QFileInfo(path).fileName(),std::move(loaded.file));
        reference_->auto_load_previous_for(path);
        for(auto* canvas:canvases())if(canvas->document.get()==identity_document)return canvas;return nullptr;
    }catch(const std::exception& e){error(QString::fromUtf8(e.what()));return nullptr;}
}
bool MainWindow::swap_light_table_image(const QString& requested_path){
    if(swapping_light_table_||sequence_running_)return false;
    const QPointer<MainWindow> alive(this);swapping_light_table_=true;
    const auto guard=qScopeGuard([alive]{if(alive)alive->swapping_light_table_=false;});
    QPointer<Canvas> canvas=active_canvas();if(!canvas)return false;
    QPointer<QMdiSubWindow> host=host_for(canvas);const auto old=canvas->document;
    const auto model=light_tables_.value(canvas);if(!model||light_table_->model()!=model)return false;
    const QString target_path=path_identity(requested_path);
    const auto selected=model->selected_entries();
    if(selected.size()!=1||selected.front()->sequence_source||path_identity(selected.front()->path)!=target_path)return false;
    const auto row_id=selected.front()->id;const auto revision=model->revision();
    auto existing_target=[&]()->std::shared_ptr<retas::Document>{
        for(auto* view:canvases()){
            const auto state=file_states_.constFind(view->document.get());
            if(state!=file_states_.cend()&&!state->source_path.isEmpty()&&path_identity(state->source_path)==target_path)return view->document;
        }
        return {};
    };
    auto replacement=existing_target();const bool reused=bool(replacement);
    bool armed=false;std::uint64_t expected_old{},expected_target{};
    double expected_zoom{};QPointF expected_pan;QSize expected_size;QRect expected_drawable;
    auto valid=[&]{
        if(!alive||!canvas||!host||host_for(canvas)!=host||active_canvas()!=canvas||canvas->document!=old||
            light_tables_.value(canvas)!=model||light_table_->model()!=model||model->revision()!=revision)return false;
        if(!armed)return true;
        if(old->state_generation()!=expected_old||canvas->zoom()!=expected_zoom||canvas->pan()!=expected_pan||canvas->size()!=expected_size||canvas->drawable_rect()!=expected_drawable)return false;
        for(auto* view:canvases())if((view->document==old||view->document==replacement)&&!view->document_handoff_ready())return false;
        return existing_target()==(reused?replacement:std::shared_ptr<retas::Document>{})&&
            (!reused||replacement->state_generation()==expected_target);
    };
    auto save_old=[&](bool save_as){
        if(!save_document(canvas,save_as))return false;
        ++expected_old;return valid();
    };
    try{
        auto state=file_states_.value(old.get());
        if(!QFileInfo::exists(target_path)||(!state.source_path.isEmpty()&&path_identity(state.source_path)==target_path))return false;
        cancel_document_gestures(old.get());if(!valid())return false;
        if(replacement){cancel_document_gestures(replacement.get());if(!valid()||existing_target()!=replacement)return false;}
        expected_old=old->state_generation();expected_target=replacement?replacement->state_generation():0;
        expected_zoom=canvas->zoom();expected_pan=canvas->pan();expected_size=canvas->size();expected_drawable=canvas->drawable_rect();armed=true;
        if(!valid())return false;
        if(old->modified()){
            const auto response=QMessageBox::question(this,"交换画稿","交换前保存当前画稿的更改？",
                QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
            if(!valid()||(response!=QMessageBox::Save&&response!=QMessageBox::Discard))return false;
            if(response==QMessageBox::Save&&!save_old(false))return false;
            if(!valid())return false;
        }
        state=file_states_.value(old.get());
        if(state.source_path.isEmpty()||!QFileInfo::exists(state.source_path)){
            if(!save_old(true))return false;
            state=file_states_.value(old.get());
        }
        if(state.source_path.isEmpty()||path_identity(state.source_path)==target_path)return false;
        DocumentFileState replacement_file;
        if(replacement){
            replacement_file=file_states_.value(replacement.get());
        }else{
            auto loaded=prepare_file_document(target_path);
            if(!loaded||!valid()||existing_target())return false;
            replacement_file=std::move(loaded->file);
            replacement=std::make_shared<retas::Document>(std::move(loaded->data));
            replacement->set_history_limit(old->history_limit());
            replacement->path=native_path(replacement_file.source_path);
        }
        if(!valid()||!QFileInfo::exists(target_path))return false;
        const auto old_generation=old->state_generation();const auto replacement_generation=replacement->state_generation();
        const auto old_geometry=LightTableGeometry::from_document(old->data,state.is_native()||state.source_path.isEmpty());
        auto plan=model->prepare_swap(row_id,state.source_path,old_geometry,replacement->data.base.dpi,
            canvas->map_to_document(canvas->drawable_center()));
        auto view=canvas->prepare_document_view(replacement,plan.viewport_center());
        auto files=file_states_;auto generations=rendered_generations_;auto owners=view_document_owners_;
        bool old_survives=false;for(auto* other:canvases())if(other!=canvas&&other->document==old)old_survives=true;
        if(!old_survives){files.remove(old.get());generations.remove(old.get());}
        if(!reused)files.insert(replacement.get(),replacement_file);
        generations.insert(replacement.get(),replacement_generation);owners.insert(canvas,replacement);
        const QString title=QFileInfo(replacement_file.source_path).fileName();
        if(!valid()||!model->can_commit(plan)||old->state_generation()!=old_generation||
            replacement->state_generation()!=replacement_generation||(reused&&existing_target()!=replacement))return false;
        // No allocation, callback, event-loop turn or modal between validation and publication.
        model->commit_swap(std::move(plan));canvas->commit_document_view(std::move(view));
        file_states_.swap(files);rendered_generations_.swap(generations);view_document_owners_.swap(owners);
        host->setProperty("base-title",title);
        if(!alive)return true;
        if(!old_survives&&sequence_&&!state.sequence_path.isEmpty())sequence_->update_dirty(state.sequence_path,false);
        if(!alive)return true;
        for(auto* sibling:canvases())if(sibling->document==replacement)sibling->update();
        model->publish_swap();
        if(!alive)return true;
        if(canvas)canvas->update();
        if(reference_){reference_->auto_load_previous_for(target_path);if(canvas&&reference_->sync_scroll())reference_->set_view_transform(canvas->zoom(),canvas->pan());}
        update_context();return true;
    }catch(const std::exception& exception){if(alive)error(QString::fromUtf8(exception.what()));return false;}
}
void MainWindow::open_file(const QString& path){
    try{
        const auto ext=QFileInfo(path).suffix().toLower();
        if(ext=="rcc"||ext=="ccf")open_chart(path);
        else if(ext=="sxf")open_score(path);
        else if(ext=="scs"||ext=="cpf"){QString message;if(!palette_->import_file(path,&message))error(message);}
        else (void)open_file_document(path);
    }catch(const std::exception& e){error(QString::fromUtf8(e.what()));}
}
bool MainWindow::save_document(Canvas* canvas,bool saveAs,bool exact){
    const QPointer<MainWindow> window(this);
    if(!canvas)return false;QPointer<Canvas> alive=canvas;const auto owner=canvas->document;
    cancel_document_gestures(owner.get());if(!window||!alive||alive->document!=owner)return false;
    auto& doc=*owner;auto state=file_states_.value(owner.get());if(!exact)state.write_options=preference_image_export_options(state.write_options);const auto generation=doc.state_generation();
    if(!exact&&!saveAs&&!writable_document_extension(state.extension))saveAs=true;
    const auto old_sequence=state.sequence_path;auto path=state.source_path;
    QString selected_filter=state.extension.isEmpty()?(doc.data.dga?"PaintMan DGA (*.dga)":"PaintMan Cel (*.cel)"):QString();
    const auto filters=QString("PaintMan Cel (*.cel);;PaintMan DGA (*.dga);;%1").arg(image_export_filter());
    const bool chose_destination=saveAs||path.isEmpty()||exact;
    if(chose_destination)path=preference_save_file(exact?"General":"SaveImage",this,exact?"原始字节无损另存":"保存画稿",path,exact?"原始文件 (*);;所有文件 (*)":filters,&selected_filter);
    if(!window||!alive||alive->document!=owner||doc.state_generation()!=generation||!alive->document_handoff_ready()||file_states_.value(owner.get()).source_path!=state.source_path||path.isEmpty())return false;
    if(chose_destination&&!exact){state.white_background=PreferenceSettings().value("Data/ImageFileDlg/SaveFileWhiteBack",1).toInt()!=0;file_states_[owner.get()].white_background=state.white_background;}
    for(auto* view:canvases())if(view->document==owner&&!view->document_handoff_ready())return false;
    if(QFileInfo(path).suffix().isEmpty()){
        if(!exact&&selected_filter.contains("*.cel"))path+=".cel";
        else if(!exact&&selected_filter.contains("*.dga"))path+=".dga";
        else if(!exact&&!selected_filter.isEmpty())path=image_export_path(path,selected_filter);
        if(QFileInfo(path).suffix().isEmpty())path+="."+(state.extension.isEmpty()?QString("cel"):state.extension);
    }
    if(!exact&&QFileInfo(path).suffix().compare("png",Qt::CaseInsensitive)==0&&(saveAs||state.source_path.isEmpty())){
        const auto selected=choose_png_settings(this,png_export_settings());
        if(!selected||!window||!alive||alive->document!=owner||doc.state_generation()!=generation
            ||!alive->document_handoff_ready()||file_states_.value(owner.get()).source_path!=state.source_path)return false;
        for(auto* view:canvases())if(view->document==owner&&!view->document_handoff_ready())return false;
        state.write_options.png_16bit=selected->write_16bit;
        state.write_options.png_filter=selected->filter;
    }
    {
        const auto destination=path_identity(path);
        if(score_path_in_use(path)){error("一个已打开摄影表已占用此保存路径。");return false;}
        for(auto it=file_states_.begin();it!=file_states_.end();++it)if(it.key()!=canvas->document.get()&&path_identity(it->source_path)==destination){error("另一个已打开画稿已占用此保存路径。");return false;}
        for(const auto& guarded:views_)if(guarded)if(auto* chart=dynamic_cast<ColorChartEditor*>(guarded->widget());chart&&path_identity(ui_path(chart->document()->path))==destination){error("一个已打开色指定表已占用此保存路径。");return false;}
        for(auto* chart:chart_palettes_)if(chart&&path_identity(ui_path(chart->document()->path))==destination){error("一个常驻色指定表已占用此保存路径。");return false;}
    }
    try{
        PngExportProgress progress(this,exact?QString():QFileInfo(path).suffix().toLower(),doc.data.base.width(),doc.data.base.height(),
            [window,alive,owner]{return window&&alive&&alive->document==owner;});
        save_document_file(doc,state,path,exact?retas::SavePolicy::ExactRaw:retas::SavePolicy::LegacyCanonical,progress.context);
    }catch(const retas::PngWriteCancelled&){
        if(window&&doc.state_generation()!=generation)try{refresh_document_views(owner.get());}catch(...){}return false;
    }catch(const std::exception& e){
        // Save may have completed the separately undoable floating writeback
        // before I/O failed. All views must show that current document state.
        if(window&&doc.state_generation()!=generation)try{refresh_document_views(owner.get());}catch(...){}
        if(window)error(QString::fromUtf8(e.what()));return false;
    }
    // Disk replacement and document publication have committed. A notifying
    // display refresh can fail independently and must not turn Save into an
    // I/O failure or cause Close/Save All to retry the committed write.
    if(!window)return true;
    if(exact){try{touch_recent_file(path);}catch(...){}return true;}
    file_states_[owner.get()]=std::move(state);
    try{
        if(file_states_[owner.get()].extension=="png")persist_png_settings(file_states_[owner.get()].write_options);
        touch_recent_file(path);
        if(!exact){
            std::vector<QPointer<QMdiSubWindow>> hosts;
            for(auto* sibling:canvases())if(sibling->document==owner)if(auto* host=host_for(sibling))hosts.emplace_back(host);
            for(const auto& host:hosts){if(host)host->setProperty("base-title",QFileInfo(path).fileName());if(!window)return true;}
            if(sequence_&&!old_sequence.isEmpty())sequence_->update_dirty(old_sequence,false);
        }
        if(window)refresh_document_views(owner.get());
    }catch(...){
        if(window)try{statusBar()->showMessage("文件已保存，视图刷新失败。",10000);}catch(...){}
    }
    return !doc.modified();
}
bool MainWindow::save_all_documents(const QStringList& paths){
    const QPointer<MainWindow> alive(this);
    std::set<QString> selected;for(const auto& path:paths)selected.insert(path_identity(path));
    std::set<retas::Document*> visited;
    std::vector<QPointer<Canvas>> targets;for(auto* canvas:canvases())targets.emplace_back(canvas);
    for(const auto& canvas:targets){
        if(!canvas)continue;
        auto* document=canvas->document.get();if(!visited.insert(document).second||!document->modified())continue;
        const auto state=file_states_.find(document);
        if(!selected.empty()&&(state==file_states_.end()||!selected.contains(path_identity(state->sequence_path))))continue;
        if(!save_document(canvas)||!alive)return false;
    }
    if(paths.isEmpty()){
        const auto hosts=views_;std::set<retas::ScoreDocument*> scores;
        for(const auto& host:hosts)if(host)if(auto* score=dynamic_cast<ScoreEditor*>(host->widget());score&&scores.insert(score->document().get()).second){
            const QPointer<ScoreEditor> view(score);const auto document=score->document();
            if(!settle_score_views(document)||!alive||!view||view->document()!=document)return false;
            if(document->modified()&&(!save_score(view)||!alive))return false;
        }
        std::set<retas::ColorChartDocument*> charts;
        for(const auto& guarded:hosts)if(guarded)if(auto* editor=dynamic_cast<ColorChartEditor*>(guarded->widget());editor&&charts.insert(editor->document().get()).second&&editor->document()->modified())if(!save_chart(editor)||!alive)return false;
        for(auto* editor:chart_palettes_)if(editor&&charts.insert(editor->document().get()).second&&editor->document()->modified())if(!save_chart(editor))return false;
    }
    return true;
}
bool MainWindow::confirm_close(Canvas* c){
    if(!c)return true;
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(c);const auto owner=c->document;
    const auto valid=[&]{return alive&&target&&target->document==owner;};
    cancel_document_gestures(owner.get());if(!valid())return false;if(!owner->modified())return true;
    PreferenceSettings settings;const auto state=file_states_.value(owner.get());
    const bool eligible=!state.source_path.isEmpty()&&QFileInfo::exists(state.source_path)&&writable_document_extension(state.extension)&&(state.is_native()||!owner->data.has_unrendered_content());
    if(close_save_policy(settings).decide(retas::FileDocumentKind::Cel,true,true,eligible)==retas::CloseSaveDecision::Save)return save_document(c);
    const auto generation=owner->state_generation();
    auto response=QMessageBox::question(this,"保存更改","关闭前保存当前画稿的更改？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
    if(!valid()||owner->state_generation()!=generation)return false;
    if(response==QMessageBox::Cancel)return false;
    return response!=QMessageBox::Save||save_document(c);
}
std::shared_ptr<retas::Document> MainWindow::settle_active_edit(Canvas* canvas){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(canvas);
    if(!target||active_canvas()!=target||!target->document)return {};
    const auto owner=target->document;const auto selected=owner->region_selection;
    const auto layer_index=owner->data.current_layer;
    const auto active_plane_index=[](const retas::DocumentData& data){
        return data.current_layer>=0&&data.current_layer<int(data.layers.size())
            ?data.layers[std::size_t(data.current_layer)].current_plane:-1;
    };
    const auto plane_index=active_plane_index(owner->data);
    std::vector<QPointer<Canvas>> pending;
    for(auto* view:canvases())if((view->document==owner||view->gesture_document()==owner)&&!view->document_handoff_ready())pending.emplace_back(view);
    for(const auto& view:pending){
        if(!view||(view->document!=owner&&view->gesture_document()!=owner))return {};
        const auto gesture_owner=view->gesture_document();
        if(!view->settle_for_edit()){
            if(alive&&gesture_owner!=owner)refresh_document_views(gesture_owner.get());
            if(alive)refresh_document_views(owner.get());
            return {};
        }
        if(!alive||!target||target->document!=owner||active_canvas()!=target)return {};
    }
    if(!alive||!target||target->document!=owner||active_canvas()!=target
        ||owner->data.current_layer!=layer_index||active_plane_index(owner->data)!=plane_index)return {};
    if(owner->region_selection!=selected)return {};
    // Only settle views that were pending at entry. A notification may have
    // started a new gesture in another view; leave it intact and abort this edit.
    for(auto* view:canvases())if((view->document==owner||view->gesture_document()==owner)&&!view->document_handoff_ready())return {};
    return owner;
}
std::shared_ptr<retas::Document> MainWindow::settle_active_content(Canvas* canvas){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(canvas);
    const auto owner=settle_active_edit(canvas);
    if(!owner||!settle_document_content(owner)||!alive||!target||target->document!=owner||active_canvas()!=target)return {};
    return owner;
}
QPointer<Canvas> MainWindow::change_active(const QString& label,const std::function<void(retas::DocumentData&)>& op,retas::HistorySelection selection){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
    const auto owner=settle_active_content(canvas);
    if(!owner)return {};
    owner->transact(label.toStdString(),op,selection);
    const auto generation=owner->state_generation();
    if(alive&&canvas&&canvas->document==owner)canvas->refresh();
    if(!alive||!canvas||canvas->document!=owner||owner->state_generation()!=generation
        ||!canvas->document_handoff_ready()||active_canvas()!=canvas)return {};
    return canvas;
}
void MainWindow::select_tool(const QString& tag,bool launch_editor){
    const auto previous_tool=current_tool_;
    const auto serial=++tool_selection_serial_;const QPointer<MainWindow> alive(this);
    std::vector<QPointer<Canvas>> targets;for(auto* c:canvases())targets.emplace_back(c);
    for(const auto& canvas:targets){
        if(canvas)canvas->cancel_gesture();
        if(!alive||tool_selection_serial_!=serial)return;
    }
    current_tool_=tag;
    if(const auto provider=geometry_options_){
        provider->set_active_tool(tag);if(!alive||!provider||tool_selection_serial_!=serial)return;
        provider->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);if(!alive||!provider||tool_selection_serial_!=serial)return;
    }
    for(auto* canvas:canvases()){canvas->tool=tag.toStdString();canvas->refresh_preference_cursor();}
    if(auto* legacy=findChild<QWidget*>("legacy-drawing-options"))legacy->setEnabled(tag!="BRSH"&&tag!="ABRS"&&tag!="PNCL"&&tag!="ERAS"&&tag!="SLTR");
    if(const auto provider=raster_stroke_options_){
        provider->set_active_tool(tag);
        if(!alive||!provider||tool_selection_serial_!=serial)return;
        const auto brush=provider->brush_settings();const auto airbrush=provider->airbrush_settings();
        for(auto* canvas:canvases()){canvas->brush_tool_settings=brush;canvas->airbrush_tool_settings=airbrush;}
    }
    if(const auto provider=eraser_options_){
        provider->set_active(tag=="ERAS");
        if(!alive||!provider||tool_selection_serial_!=serial)return;
        const auto settings=provider->settings();for(auto* canvas:canvases()){canvas->eraser_tool_settings=settings;canvas->refresh_preference_cursor();}
    }
    if(const auto provider=select_trace_options_){
        provider->set_active(tag=="SLTR");
        if(!alive||!provider||tool_selection_serial_!=serial)return;
        const auto settings=provider->settings();for(auto* view:canvases())view->select_trace_settings=settings;
    }
    radius_->setEnabled(tag!="PNCL");
    if(!alive||tool_selection_serial_!=serial)return;
    const bool fill_tool=tag=="BKT "||tag=="BFIL"||tag=="CLFL"||tag=="SPFL";
    fill_options_->set_active_tool(fill_tool&&tag!="BFIL"?tag:QString("BKT "));
    if(!alive||tool_selection_serial_!=serial)return;
    if(auto* action=actions_.value("SHORTCUT_TOOLOPTION_PLUS_GAP"))action->setText(tag=="JINT"?"增加接线距离":"增加补缝距离");
    if(!alive||tool_selection_serial_!=serial)return;
    if(auto* action=actions_.value("SHORTCUT_TOOLOPTION_MINUS_GAP"))action->setText(tag=="JINT"?"减少接线距离":"减少补缝距离");
    if(!alive||tool_selection_serial_!=serial)return;
    if(extended_tool_options_)extended_tool_options_->set_active_tool(tag);
    if(!alive||tool_selection_serial_!=serial)return;
    if(tag=="JINT"&&joint_line_options_)joint_line_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    if(tag=="LVOL"&&line_volume_options_)line_volume_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    if(tag=="LCOL")line_color_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    if(tag=="BLUR")blur_tool_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    if(tag=="DUST")dust_tool_options_->set_use_mm(fill_options_->settings().use_mm_for_tools!=0);
    if(!alive||tool_selection_serial_!=serial)return;
    if(auto* tabs=findChild<QTabWidget*>("tool-options-tabs")){
        if(tag=="ABEF"){
            tabs->setCurrentWidget(findChild<QWidget*>("airbrush-effect-options"));
            const bool metric=fill_options_->settings().use_mm_for_tools!=0;
            findChild<QDoubleSpinBox*>("airbrush-effect-mm")->setEnabled(metric);findChild<QSpinBox*>("airbrush-effect-px")->setEnabled(!metric);
        }else if(tag=="PEN "){
            auto* panel=findChild<QWidget*>("stylos-pen-options");
            tabs->setCurrentWidget(panel);refresh_stylos_pen_units(panel);
        }
        else if(tag=="TRNS")tabs->setCurrentWidget(findChild<QWidget*>("transform-tool-options"));
        else if(tag=="FRMV"||tag=="VPMV")tabs->setCurrentWidget(findChild<QWidget*>(tag+"-options"));
        else if(geometry_options_&&(tag=="LINE"||tag=="SHAP"||tag=="CURV"))tabs->setCurrentWidget(geometry_options_);
        else if(extended_tool_options_&&(tag=="PLLN"||tag=="GRAD"||tag=="STMP"||tag=="LSMT"||tag=="LPUS"))tabs->setCurrentWidget(extended_tool_options_);
        else tabs->setCurrentIndex(tag=="LTMV"?17:tag=="TEXT"?16:tag=="SLRC"?15:tag=="SLTR"?14:tag=="ERAS"?13:(tag=="BRSH"||tag=="ABRS")?12:tag=="SLWD"?11:tag=="SLLA"?10:tag=="JINT"?9:tag=="LVOL"?8:tag=="SLOB"?7:tag=="LYMV"?6:tag=="SPUI"?5:tag=="DUST"?4:tag=="BLUR"?3:tag=="LCOL"?2:fill_tool?1:0);
    }
    if(!alive||tool_selection_serial_!=serial)return;
    if(tag=="BFIL"&&sidebar_)sidebar_->reveal_panel("WINDOW_BATCH");
    if(auto* dock=docks_.value("WINDOW_TOOLOPTION"))if(const auto* info=tool_presentation(tag))dock->setWindowTitle(QString::fromUtf8("工具选项 · ")+QString::fromUtf8(info->name));
    if(!alive||tool_selection_serial_!=serial)return;
    update_context();
    if(!alive||tool_selection_serial_!=serial)return;
    std::vector<QPointer<QAction>> tools;
    for(auto* group:findChildren<QActionGroup*>())for(auto* item:group->actions())if(item->data().isValid())tools.emplace_back(item);
    for(const auto& item:tools){
        if(item)item->setChecked(item->data().toString()==tag);
        if(!alive||tool_selection_serial_!=serial)return;
    }
    if(launch_editor&&(tag=="FRMV"||tag=="VPMV")){
        try{edit_geometry_tool(tag=="VPMV");}catch(const std::exception& e){if(alive)error(QString::fromUtf8(e.what()));}
        if(alive&&tool_selection_serial_==serial)select_tool(previous_tool,false);
    }
}
void MainWindow::apply_shortcuts(){
    for(auto* a:actions_)a->setShortcut({});
    for(auto row:shortcuts_.commands){
        auto name=retas::shortcut_command_name(row.id);auto* a=actions_.value(QString::fromUtf8(name.data(),qsizetype(name.size())));
        if(a)a->setShortcut(key_sequence(row));
    }
    actions_["PALETTE_NEXT_GROUP"]->setShortcut(QKeySequence(PreferenceSettings().value("workspace/palette-next-group-shortcut","Ctrl+Alt+G").toString(),QKeySequence::PortableText));
    QKeySequence hide_default;
    for(const auto& candidate:{QKeySequence(Qt::Key_F12),QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_F12),QKeySequence(Qt::Key_F11)}){
        bool used=false;for(auto* a:actions_)if(a!=actions_.value("WORKSPACE_HIDE_PANELS"))used|=a->shortcut()==candidate;if(!used){hide_default=candidate;break;}
    }
    auto hide=QKeySequence(PreferenceSettings().value("workspace/hide-panels-shortcut",hide_default.toString(QKeySequence::PortableText)).toString(),QKeySequence::PortableText);
    if(!hide.isEmpty()&&(hide[0].key()==Qt::Key_Tab||hide[0].key()==Qt::Key_Backtab))hide=hide_default;
    actions_["WORKSPACE_HIDE_PANELS"]->setShortcut(hide);
    refresh_tool_tips();

}
namespace {
QString adjust_filter_label(std::optional<std::uint32_t> kind){
    if(!kind)return "无法读取";
    switch(*kind){
    case 1:return "亮度/对比度";case 2:return "水平补正";case 4:return "色调曲线";
    default:return "外部用(不可编辑)";
    }
}
}
void MainWindow::edit_plane_properties(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
    const auto owner=settle_active_edit(canvas);if(!alive||!canvas||!owner||!owner->can_edit_current_plane_properties())return;
    const auto layer=std::size_t(owner->data.current_layer),plane=std::size_t(owner->data.layers[layer].current_plane);
    const auto before=owner->plane_properties(layer,plane);const EditTargetSnapshot target(*owner);
    const auto generation=owner->state_generation(),floating_generation=owner->floating_selection_generation();
    const auto floating=owner->floating_selection();const auto family=owner->data.layers[layer].planes[plane].family;
    const auto flags=owner->data.layers[layer].planes[plane].common.flags;
    const auto adjust_kind=retas::archived_adjust_filter_kind(owner->data.layers[layer].planes[plane]);
    const auto valid=[&]{return alive&&canvas&&canvas->document==owner&&active_canvas()==canvas
        &&owner->state_generation()==generation&&target.matches(*owner)&&owner->can_edit_current_plane_properties()
        &&owner->floating_selection_generation()==floating_generation&&owner->floating_selection()==floating
        &&owner->plane_properties(layer,plane)==before&&owner->data.layers[layer].planes[plane].family==family&&owner->data.layers[layer].planes[plane].common.flags==flags
        &&retas::archived_adjust_filter_kind(owner->data.layers[layer].planes[plane])==adjust_kind&&document_views_ready(owner.get());};
    QPointer<QDialog> dialog(new QDialog(this));const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName("plane-properties-dialog");dialog->setWindowTitle("平面属性");auto* layout=new QFormLayout(dialog);
    auto* name=new QLineEdit(QString::fromStdString(retas::decode_cp936(before.name)),dialog);
    name->setObjectName("plane-property-name");layout->addRow("名称",name);
    if(family==0x40000010u){auto* type=new QLabel(adjust_filter_label(adjust_kind),dialog);type->setObjectName("plane-property-adjust-type");layout->addRow("调整类型",type);}
    const bool visible_color=(family&0x200000u)||family==0x40000001u;
    std::array<QSpinBox*,3> rgb{};
    for(int i=0;i<3;++i){auto* channel=new QSpinBox(dialog);rgb[i]=channel;channel->setRange(0,255);
        channel->setObjectName(QString("plane-property-%1").arg(QStringList{"r","g","b"}[i]));channel->setValue(visible_color?((before.color>>(16*i+8))&255):0);
        if(visible_color)layout->addRow(QStringList{"红","绿","蓝"}[i],channel);else channel->hide();}
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().isEmpty());
    connect(name,&QLineEdit::textChanged,buttons,[buttons](const QString& text){buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.isEmpty());});
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(!valid()||dialog->exec()!=QDialog::Accepted||!dialog||!valid()||name->text().isEmpty())return;
    auto properties=before;properties.name=retas::encode_cp936(name->text().toStdString());
    if(properties.name.size()>255)throw std::invalid_argument("平面名称最多为 255 个字节，请缩短名称。");
    if(flags[4]&&family!=0x10000001u){properties.color=0xffff000000000000ull;
        for(int i=0;i<3;++i)properties.color|=(std::uint64_t(rgb[i]->value())*257)<<(16*i);}
    if(owner->set_plane_properties(layer,plane,std::move(properties),"平面属性")&&alive)refresh_document_views(owner.get());
}
void MainWindow::edit_layer_properties(bool name_only){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> canvas(active_canvas());
    const auto owner=settle_active_edit(canvas);if(!alive||!canvas||!owner)return;
    const int index=owner->data.current_layer;if(index<0||index>=int(owner->data.layers.size()))return;
    const auto before=owner->layer_properties(index);const EditTargetSnapshot target(*owner);
    const auto generation=owner->state_generation(),floating_generation=owner->floating_selection_generation();
    const auto floating=owner->floating_selection();const auto family=owner->data.layers[index].family;
    const auto valid=[&]{return alive&&canvas&&canvas->document==owner&&active_canvas()==canvas
        &&owner->state_generation()==generation&&target.matches(*owner)
        &&owner->floating_selection_generation()==floating_generation&&owner->floating_selection()==floating
        &&owner->layer_properties(index)==before&&document_views_ready(owner.get());};
    QPointer<QDialog> dialog(new QDialog(this));
    const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName(name_only?"layer-rename-dialog":"layer-properties-dialog");
    dialog->setWindowTitle(name_only?"重命名图层":"图层属性");
    auto* layout=new QFormLayout(dialog);
    auto* name=new QLineEdit(QString::fromStdString(retas::decode_cp936(before.name)),dialog);
    name->setObjectName("layer-property-name");layout->addRow("名称",name);
    auto* opacity=new QSpinBox(dialog);opacity->setObjectName("layer-property-opacity");
    opacity->setRange(0,100);opacity->setValue(before.opacity);opacity->setSuffix(" %");
    auto* mode=new QCheckBox("不透明模式",dialog);mode->setObjectName("layer-property-opaque-mode");
    const bool generic=family==0x10000100;
    const bool numeric=family!=0x20000100&&family!=0x40000200&&family!=0x40008000&&family!=0x40010000;
    mode->setEnabled(generic);mode->setChecked(generic&&before.opacity_mode==2);
    opacity->setEnabled(numeric&&!mode->isChecked());
    if(!name_only){if(numeric)layout->addRow("不透明度",opacity);else opacity->hide();layout->addRow(mode);}
    else {opacity->hide();mode->hide();}
    connect(mode,&QCheckBox::toggled,opacity,[opacity,numeric](bool checked){opacity->setEnabled(numeric&&!checked);});
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addRow(buttons);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().isEmpty());
    connect(name,&QLineEdit::textChanged,buttons,[buttons](const QString& text){buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.isEmpty());});
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    if(!valid()||dialog->exec()!=QDialog::Accepted||!dialog||!valid()||name->text().isEmpty())return;
    auto properties=before;properties.name=retas::encode_cp936(name->text().toStdString());
    if(properties.name.size()>255)throw std::invalid_argument("图层名称最多为 255 个字节，请缩短名称。");
    if(!name_only){if(numeric)properties.opacity=opacity->value();properties.opacity_mode=mode->isChecked()?2:1;}
    if(owner->set_layer_properties(index,std::move(properties),name_only?"重命名图层":"图层属性")&&alive)refresh_document_views(owner.get());
}
void MainWindow::edit_grid_settings(){
    if(grid_settings_dialog_)return;
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(active_canvas());
    const auto owner=settle_active_edit(target);if(!owner)return;
    const auto before=owner->grid;auto expected=before;auto cancelled=before;
    retas::set_grid_settings(cancelled,retas::grid_settings(before),true);
    const auto generation=owner->state_generation(),grid_generation=owner->grid_generation();
    const bool reveal=!target->grid_visible;
    std::uint64_t visibility_revision=target->grid_visibility_revision();
    QPointer<GridSettingsDialog> dialog(new GridSettingsDialog(before,owner->data.base,this));
    if(!alive){if(dialog)delete dialog.data();return;}grid_settings_dialog_=dialog;
    bool committed=false;
    const auto same_grid=[&]{
        return owner->grid.dpi==expected.dpi&&owner->grid.origin==expected.origin
            &&retas::grid_settings(owner->grid)==retas::grid_settings(expected);
    };
    const auto views_ready=[&]() noexcept{
        if(!alive)return true;
        for(const auto& host:views_)if(host)if(auto* view=dynamic_cast<Canvas*>(host->widget()))
            if(view->document==owner&&!view->document_handoff_ready())return false;
        return true;
    };
    const auto redraw=[&]() noexcept{
        if(!alive)return;
        const auto count=views_.size();
        for(std::size_t index=0;alive&&index<count&&index<views_.size();++index){
            const QPointer<QMdiSubWindow> host=views_[index];
            if(host)if(auto* view=dynamic_cast<Canvas*>(host->widget());view&&view->document==owner)
                try{view->update();}catch(...){}
        }
    };
    const auto valid=[&]{return alive&&target&&target->document==owner&&active_canvas()==target
        &&owner->state_generation()==generation&&owner->grid_generation()==grid_generation&&same_grid()&&views_ready();};
    const auto cleanup=qScopeGuard([&]() noexcept{
        if(!committed){
            // A newer Grid edit owns its own baseline. Unrelated content
            // commits may survive while this still-owned preview rolls back.
            if(owner->grid_generation()==grid_generation&&same_grid()&&views_ready()){
                const bool enabled=owner->grid.enabled;owner->grid=cancelled;owner->grid.enabled=enabled;
            }
            if(reveal&&target&&target->document==owner&&target->document_handoff_ready()
                &&owner->grid_generation()==grid_generation&&target->grid_visibility_revision()==visibility_revision)
                try{target->set_grid_visible(false);}catch(...){}
        }
        if(dialog)delete dialog.data();
        redraw();if(alive)try{update_context();}catch(...){}
    });
    if(!valid())return;
    if(reveal){target->set_grid_visible(true);visibility_revision=target->grid_visibility_revision();expected=owner->grid;}
    if(!valid())return;
    dialog->preview=[&](const retas::GridSettings& settings,bool origins)->QString{
        if(!valid()){if(dialog)dialog->reject();return "画稿或网格已改变，设置已取消。";}
        try{
            auto candidate=owner->grid;retas::set_grid_settings(candidate,settings,origins);
            owner->grid=candidate;expected=candidate;redraw();
            if(!valid()){if(dialog)dialog->reject();return "画稿或网格已改变，设置已取消。";}
            return {};
        }catch(const std::exception& error){return QString::fromUtf8(error.what());}
    };
    if(dialog->exec()!=QDialog::Accepted||!valid())return;
    owner->commit_grid_settings(before,"网格设置");committed=true;
    if(alive)rendered_generations_[owner.get()]=owner->state_generation();
}
void MainWindow::update_layer_tree(Canvas* c){
    QByteArray signature;QDataStream stream(&signature,QIODevice::WriteOnly);
    stream<<bool(c);
    if(c){
        stream<<quint64(c->document->data.layers.size());
        for(const auto& layer:c->document->data.layers){
            stream<<quint32(layer.family)<<QByteArray(reinterpret_cast<const char*>(layer.common.name.data()),qsizetype(layer.common.name.size()))<<qint32(layer.common.flags[1])<<quint64(layer.planes.size());
            for(const auto& plane:layer.planes)stream<<quint32(plane.family)<<QByteArray(reinterpret_cast<const char*>(plane.common.name.data()),qsizetype(plane.common.name.size()))<<qint32(plane.common.flags[1]);
        }
    }
    const QSignalBlocker blocker(layers_);
    if(signature!=layer_tree_signature_){
        layer_tree_signature_=std::move(signature);layers_->clear();
        if(c){
            for(int layer=int(c->document->data.layers.size())-1;layer>=0;--layer){
                const auto& source=c->document->data.layers[std::size_t(layer)];QString name;
                try{name=QString::fromStdString(retas::decode_cp936(source.common.name));}catch(const std::exception&){name="无法解码的原始名称";}
                if(name.isEmpty())name=QString("Layer %1").arg(layer+1);
                auto* item=new QTreeWidgetItem(layers_,{QString{},QString{},name=="Shadow"?QString("背涂参考 · Shadow"):name});item->setData(0,Qt::UserRole,layer);item->setData(0,Qt::UserRole+1,-1);
                item->setFlags(item->flags()&~Qt::ItemIsUserCheckable);item->setToolTip(0,"单击眼睛显示／隐藏；空格不改变显示状态");item->setToolTip(2,name);item->setCheckState(0,source.common.flags[1]?Qt::Checked:Qt::Unchecked);

                for(int plane=int(source.planes.size())-1;plane>=0;--plane){
                    const auto& plane_source=source.planes[std::size_t(plane)];QString plane_name;
                    try{plane_name=QString::fromStdString(retas::decode_cp936(plane_source.common.name));}catch(const std::exception&){plane_name="无法解码的原始名称";}
                    if(plane_name.isEmpty())plane_name=QString("Plane %1 · 0x%2").arg(plane+1).arg(plane_source.family,8,16,QChar('0'));
                    auto* child=new QTreeWidgetItem(item,{QString{},QString{},(plane_name=="ShadowPaint"||plane_name=="Shadow Paint")?QString("背涂参考 · ")+plane_name:plane_name});child->setData(0,Qt::UserRole,layer);child->setData(0,Qt::UserRole+1,plane);
                    child->setFlags(child->flags()&~Qt::ItemIsUserCheckable);child->setToolTip(0,"单击眼睛显示／隐藏；空格不改变显示状态");child->setToolTip(2,plane_name);child->setCheckState(0,plane_source.common.flags[1]?Qt::Checked:Qt::Unchecked);

                }
                item->setExpanded(layer==c->document->data.current_layer);
            }
        }
    }
    if(!c){layer_palette_->refresh();return;}
    const auto& data=c->document->data;QTreeWidgetItem* selected{};
    for(int i=0;i<layers_->topLevelItemCount();++i){
        auto* item=layers_->topLevelItem(i);const int layer=item->data(0,Qt::UserRole).toInt();
        if(layer!=data.current_layer||layer<0||layer>=int(data.layers.size()))continue;
        selected=item;const int plane=data.layers[std::size_t(layer)].current_plane;
        for(int p=0;p<item->childCount();++p)if(item->child(p)->data(0,Qt::UserRole+1).toInt()==plane){selected=item->child(p);break;}
        break;
    }
    for(int i=0;i<layers_->topLevelItemCount();++i){
        auto* row=layers_->topLevelItem(i);const int index=row->data(0,Qt::UserRole).toInt();
        const bool current=index==data.current_layer;
        row->setData(1,LayerTree::TargetRole,row==selected);
        row->setData(1,LayerTree::CurrentLayerRole,current);
        row->setData(1,LayerTree::MoveSelectedRole,index>=0&&index<int(data.layers.size())&&data.layers[index].common.flags[2]);
        row->setToolTip(1,current?"当前图层始终参与移动；单击名称切换编辑目标":"单击或拖过本列选择参与移动的图层；不会切换编辑目标");
        for(int j=0;j<row->childCount();++j){
            auto* child=row->child(j);child->setData(1,LayerTree::TargetRole,child==selected);
            const int plane=child->data(0,Qt::UserRole+1).toInt();
            child->setData(1,LayerTree::MoveSelectedRole,index>=0&&index<int(data.layers.size())&&plane>=0
                &&plane<int(data.layers[index].planes.size())&&data.layers[index].planes[plane].common.flags[2]);
            child->setData(1,LayerTree::SelectionEnabledRole,current);
            child->setData(1,LayerTree::CurrentLayerRole,current&&plane==data.layers[index].current_plane);
            child->setToolTip(1,current?(child==selected?"当前平面始终参与移动":"单击或拖过本列选择平面组；不切换编辑目标"):"单击名称切换到此图层后可选择平面组");
        }
    }
    if(layers_->currentItem()!=selected)layers_->setCurrentItem(selected,LayerTree::NameColumn);
    layer_palette_->refresh();
}
void MainWindow::update_context(){
    const QPointer<MainWindow> context_alive(this);if(locator_)locator_->set_canvas(active_canvas());if(!context_alive)return;
    const auto chrome=qScopeGuard([context_alive]{if(context_alive)context_alive->refresh_chrome();});
    for(const auto& guarded:views_)if(guarded){
        bool modified=false;
        if(auto* canvas=dynamic_cast<Canvas*>(guarded->widget()))modified=canvas->document->modified();
        else if(auto* chart=dynamic_cast<ColorChartEditor*>(guarded->widget()))modified=chart->document()->modified();
        else if(auto* score=dynamic_cast<ScoreEditor*>(guarded->widget()))modified=score->document()->modified();
        guarded->setWindowTitle(guarded->property("base-title").toString()+(modified?" *":""));
    }
    for(int i=0;i<5;++i)if(chart_palettes_[std::size_t(i)]){
        const auto key=QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i));
        docks_[key]->setWindowTitle(QString("色指定表 %1%2").arg(QChar('A'+i)).arg(chart_palettes_[std::size_t(i)]->document()->modified()?" *":""));
    }
    auto* c=active_canvas();auto* chart=active_chart();auto* score=active_score();auto* filter_chart=(c||score)?nullptr:command_chart("CHART_VIEW_LARGE");update_layer_tree(c);
    if(!c){
        if(joint_line_options_)joint_line_options_->set_stylos_active(false);
        if(line_volume_options_)line_volume_options_->set_stylos_active(false);
    }
    if(c&&eraser_options_){
        const auto& data=c->document->data;
        const auto family=data.current_layer>=0&&std::size_t(data.current_layer)<data.layers.size()
            ?data.layers[data.current_layer].family:0u;
        const bool stylos=data.dga||family==0x22100000u||family==0x24400000u;
        if(joint_line_options_&&joint_line_options_->set_stylos_active(stylos&&current_tool_=="JINT"))return;
        if(line_volume_options_&&line_volume_options_->set_stylos_active(stylos&&current_tool_=="LVOL"))return;
        if(geometry_options_){
            geometry_options_->set_stylos_mode(stylos);
            if(current_tool_=="LINE"||current_tool_=="CURV")c->line_tool_settings=geometry_options_->line_settings();
        }
        eraser_options_->set_stylos_mode(stylos);
        eraser_options_->set_use_mm(PreferenceSettings().value("PrefInfo/UseMmForTool",stylos?1:0).toBool());
        if(current_tool_=="ERAS")c->eraser_tool_settings=eraser_options_->settings();
    }
    if(auto* mm=findChild<QDoubleSpinBox*>("airbrush-effect-mm"))if(auto* px=findChild<QSpinBox*>("airbrush-effect-px")){
        PreferenceSettings preferences;const QSignalBlocker block_mm(mm),block_px(px);
        mm->setValue(preferences.value("Tool/AirBrushEffectTool/EffectSizeMm",1.0).toDouble());px->setValue(preferences.value("Tool/AirBrushEffectTool/EffectSizePx",10).toInt());
        const bool metric=preferences.value("PrefInfo/UseMmForTool",0).toBool();mm->setEnabled(metric);px->setEnabled(!metric);
    }
    const auto* target_plane=c?c->document->data.active_plane():nullptr;
    const auto* target_layer=c&&c->document->data.current_layer>=0&&c->document->data.current_layer<int(c->document->data.layers.size())?&c->document->data.layers[c->document->data.current_layer]:nullptr;
    const bool frame_ready=target_layer&&target_plane&&!target_layer->opaque&&!target_plane->opaque&&!target_plane->raster&&target_layer->family==0x40001000&&(target_plane->family==0x40001008||target_plane->family==0x40002008)&&target_plane->specific.size()>=24&&!c->document->has_floating_selection();
    const bool vanishing_ready=target_layer&&target_plane&&!target_layer->opaque&&!target_plane->opaque&&!target_plane->raster&&target_layer->family==0x40020000&&target_plane->family==0x40000080&&!c->document->has_floating_selection();
    for(auto* action:findChildren<QAction*>()){const auto tag=action->data().toString();if(tag=="FRMV")action->setEnabled(frame_ready);else if(tag=="VPMV")action->setEnabled(vanishing_ready);else if(tag=="LPUS")action->setEnabled(c&&retas::can_stylos_line_push(c->document->data));}
    if(auto* start=findChild<QPushButton*>("FRMV-edit"))start->setEnabled(frame_ready);
    if(auto* start=findChild<QPushButton*>("VPMV-edit"))start->setEnabled(vanishing_ready);
    for(const auto name:{"transform-tool-scale","transform-tool-rotate"})if(auto* start=findChild<QPushButton*>(name))start->setEnabled(c&&retas::query_floating_transform_command(*c->document)==1);
    if(c){
        auto* host=host_for(c);const auto title=(host?host->property("base-title").toString():QString("画稿"))+(c->document->modified()?" *":"");
        if(host)host->setWindowTitle(title);setWindowTitle(title+" — PaintMan · 开发版");
    }else if(chart){
        auto* host=host_for(chart);QString base=host?host->property("base-title").toString():QString("色指定表");
        if(!host)for(int i=0;i<5;++i)if(chart_palettes_[std::size_t(i)]==chart){base=QString("色指定表 %1").arg(QChar('A'+i));break;}
        const auto title=base+(chart->document()->modified()?" *":"");
        if(host)host->setWindowTitle(title);setWindowTitle(title+" — PaintMan · 开发版");statusBar()->showMessage(QString("色指定表 · 第 %1 / 10 页").arg(chart->page()+1));
    }else if(score){auto* host=host_for(score);setWindowTitle((host?host->property("base-title").toString():QString("摄影表"))+(score->document()->modified()?" *":"")+" — PaintMan · 开发版");}
    else setWindowTitle("PaintMan · 开发版");

    bool any_modified=false;for(auto* canvas:canvases())any_modified=any_modified||canvas->document->modified();
    for(const auto& guarded:views_)if(guarded)if(auto* editor=dynamic_cast<ColorChartEditor*>(guarded->widget()))any_modified=any_modified||editor->document()->modified();
    for(auto* editor:chart_palettes_)if(editor)any_modified=any_modified||editor->document()->modified();
    for(const auto& host:views_)if(host)if(auto* score_view=dynamic_cast<ScoreEditor*>(host->widget()))any_modified=any_modified||score_view->document()->modified()||score_view->has_pending_edit();
    const std::set<QString> independent{"EDIT_PREFERENCE","EDIT_PRESSURESETTING","CLIPBOARD_CURRENT_PLANE","CLIPBOARD_PAINT_AND_LINE","CLIPBOARD_CONTENT_SELECTION","EDIT_USEALPHA","FILE_NEW_CEL","FILE_NEW_CHART","FILE_OPEN_CEL","FILE_OPEN_CHART","OPEN_SEQUENCE","FILE_QUIT","HELP_VERSION","FILE_PAGE_SETTING","FILE_CLOSE_SAVE_POLICY",
        "FILE_COLORFIX_CEL_TO_COLORREPLACE","BATCH_REPLACE_COLORS","WINDOW_BATCH","WINDOW_ORDER","WINDOW_ORDERSAVE","WINDOW_DEFAULTORDER","WINDOW_LOCK_PANELS","PALETTE_NEXT_GROUP","PALETTE_GROUP_SHORTCUT","WORKSPACE_HIDE_PANELS","WORKSPACE_HIDE_SHORTCUT","IMPORT_SHORTCUTS","EXPORT_SHORTCUTS","WINDOW_TABBED","WINDOW_CASCADE","WINDOW_TILE_VERT","WINDOW_TILE_HORZ"};
    const std::set<QString> chart_commands{"CHART_FIND","CHART_FINDNEXT","CHART_NEXTPAGE","CHART_PREVPAGE","CHART_VIEW_LARGE","CHART_VIEW_SMALL","CHART_RENAME"};
    const std::set<QString> shared_chart_edit_commands{"EDIT_COPY","EDIT_PASTE","EDIT_SELECTALL"};
    for(auto it=actions_.begin();it!=actions_.end();++it){
        const auto& id=it.key();bool enabled=independent.contains(id)||id.startsWith("WINDOW_COLORCHART_")||id=="WINDOW_TOOL"||id=="WINDOW_TOOLOPTION"||id=="WINDOW_LAYER"||id=="WINDOW_COLORPALETTE"||id=="WINDOW_COLORLOCATOR"||id=="WINDOW_SUBPALETTE"||id=="WINDOW_LIGHTTABLE"||id=="WINDOW_BROWSER"||id=="WINDOW_PREVIEWER";
        if(id=="EDIT_USEALPHA")it.value()->setChecked(use_alpha_);
        if(id=="SHORTCUT_TOOLOPTION_TOGGLE_SHARPENCORNER")it.value()->setVisible(c&&c->document->data.dga);
        if(id=="FILE_NEW_SCORE"||id=="FILE_OPEN_SCORE"||id=="FILE_NEW_CUTFOLDER"||id.startsWith("CUT_"))enabled=true;
        else if(id=="FILE_SAVE"||id=="FILE_SAVEAS"||id=="FILE_CLOSE")enabled=c||chart||score;
        else if(id=="FILE_SAVE_ALL")enabled=any_modified;
        else if(id.startsWith("FILE_RECENT_"))enabled=!it.value()->data().toString().isEmpty();
        else if(id=="FILE_PRINT"||id=="FILE_PRINT_SETTING")enabled=c||score;
        else if(id=="FILE_LAYERREVERT"){const auto state=c?file_states_.find(c->document.get()):file_states_.end();enabled=c&&state!=file_states_.end()&&!state->source_path.isEmpty()&&retas::can_revert_raster_selection(*c->document);}
        else if(id.startsWith("EDIT_TRANSFORM_"))enabled=c&&retas::query_floating_transform_command(*c->document)==1;
        else if(id=="SHADOW_CREATE"||id=="SHADOW_SETTINGS")enabled=c;
        else if(chart_commands.contains(id))enabled=command_chart(id);
        else if(id=="EDIT_COPY"||id=="EDIT_CUT"){const retas::SelectionCopyOptions options{1,PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0};enabled=c?(id=="EDIT_COPY"?c->document->can_copy_selection(options):c->document->can_cut_clipboard(options)):(id=="EDIT_COPY"&&chart);}
        else if(id=="EDIT_PASTE"){
            const auto packet=native_selection_clipboard().packet;const auto* typed=dynamic_cast<const SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());
            enabled=c&&(packet?(packet->layers&&!packet->layers->empty()):(typed&&typed->payload&&typed->payload->layers&&!typed->payload->layers->empty())||(QApplication::clipboard()->mimeData()&&QApplication::clipboard()->mimeData()->hasImage()));
        }
        else if(id=="EDIT_CONVERTPASTE")enabled=c&&native_selection_clipboard().packet&&!retas::convert_paste_candidates(c->document->data,*native_selection_clipboard().packet,PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0).layers.empty();
        else if(id=="EDIT_SELECTPASTE"){
            const auto* holder=dynamic_cast<const SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());const auto packet=native_selection_clipboard().packet;const auto* plane=c?c->document->data.active_plane():nullptr;
            const auto payload=packet?packet->layers:holder&&holder->payload?holder->payload->layers:nullptr;
            enabled=payload&&!payload->empty()&&plane;
            if(enabled){const auto& owner=c->document->data.layers[std::size_t(c->document->data.current_layer)];const auto f=plane->family;
                enabled=owner.common.flags[1]&&owner.common.runtime_operable&&plane->common.flags[1]&&!owner.opaque&&!plane->opaque&&((plane->raster&&retas::raster_stroke_surface_supported(*plane->raster))||f==0x21110001||f==0x21120001||f==0x21210001||f==0x21220001||f==0x22100001||f==0x22100002||f==0x40000001||f==0x40000002||f==0x24100001);}
            if(enabled)for(const auto& l:*payload)for(const auto& p:l.planes)enabled=enabled&&retas::floating_target_family_compatible(plane->family,p.family);
        }
        else if(shared_chart_edit_commands.contains(id))enabled=c||chart;
        else if(is_filter_command(id)){
            const auto numeric=retas::command_id(id.toStdString());
            const auto command=numeric?static_cast<retas::FilterCommand>(numeric):retas::FilterCommand::Reexecute;
            if(numeric&&retas::is_setup_command(command))enabled=true;
            else{
                const auto kind=id=="FILTER_REEXECUTE"?filter_state_->repeat:(numeric?retas::filter_kind_for_command(command):std::nullopt);
                enabled=kind.has_value()&&((c&&raster_filter_target(c->document->data,*kind))||(filter_chart&&chart_filter_target(*kind)));
            }
        }
        else if(is_light_table_command(id)){
            const auto state=c?light_table_->command_state(id):LightTableCommandState::Disabled;enabled=state!=LightTableCommandState::Disabled;
            if(it.value()->isCheckable())it.value()->setChecked(state==LightTableCommandState::Checked);
        }
        else if(id=="CEL_FIRSTCEL"||id=="CEL_PREVCEL"||id=="CEL_NEXTCEL"||id=="CEL_LASTCEL")enabled=sequence_&&!sequence_->paths().isEmpty();
        else if(id=="CEL_PREVIEW")enabled=false;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="ERAS")
            enabled=c&&eraser_options_&&int(eraser_options_->option_state(retas::command_id(id.toStdString())))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="PEN "){
            enabled=c&&c->document->data.dga&&stylos_pen_option_supported(retas::shortcut_command_id(id.toStdString()));
        }
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="PNCL")enabled=false;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&(current_tool_=="BRSH"||current_tool_=="ABRS"))
            enabled=c&&raster_stroke_options_&&raster_stroke_options_->option_state(retas::command_id(id.toStdString()))==RasterStrokeOptions::OptionState::Enabled;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="SLRC")
            enabled=c&&select_rect_options_&&select_rect_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="SLTR")
            enabled=c&&select_trace_options_&&select_trace_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="SLWD")
            enabled=c&&select_wand_options_&&select_wand_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="SLLA")
            enabled=c&&select_lasso_options_&&select_lasso_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id=="SHORTCUT_TOOLOPTION_CHANGE_SELECT"||id=="SHORTCUT_TOOLOPTION_TOGGLE_MOVEIMAGE")enabled=false;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="SPUI")
            enabled=c&&spuit_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="LYMV")
            enabled=c&&layer_move_options_&&layer_move_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&(current_tool_=="BLUR"||current_tool_=="DUST"))
            enabled=c&&(current_tool_=="BLUR"?blur_tool_options_:dust_tool_options_)->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="LSMT")
            enabled=c&&extended_tool_options_&&extended_tool_options_->smooth_option_supported(retas::command_id(id.toStdString()));
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="JINT")
            enabled=c&&joint_line_options_&&joint_line_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="LVOL")
            enabled=c&&line_volume_options_&&line_volume_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&current_tool_=="LCOL")
            enabled=c&&line_color_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&(current_tool_=="BKT "||current_tool_=="BFIL"||current_tool_=="CLFL"||current_tool_=="SPFL"))
            enabled=c&&fill_options_->option_state(retas::command_id(id.toStdString()))!=FillOptions::OptionState::Disabled;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_")&&(current_tool_=="LINE"||current_tool_=="CURV"||current_tool_=="SHAP"))
            enabled=c&&geometry_options_&&geometry_options_->option_state(retas::command_id(id.toStdString()))==1;
        else if(id.startsWith("SHORTCUT_TOOLOPTION_"))enabled=false;
        else if(id=="WINDOW_DETACH"){
            auto* host=active_view_?host_for(active_view_):nullptr;enabled=host&&!host->property("detached").toBool();
        }
        else if(id=="EDIT_CHANGEGRAY")enabled=c&&retas::can_change_line_color(c->document->data)&&same_resolution_menu_target(c->document->data);
        else if(id=="EDIT_SELECT_VECTOR_TYPE")enabled=c;
        else if(id=="EDIT_CLOSEFILL")enabled=c&&close_fill_menu_target(*c->document);
        else if(id=="EDIT_DESELECT")enabled=c&&c->document->region_selection.active();
        else if(id=="EDIT_SELECTINVERT")enabled=c&&c->document->region_selection.active();
        else if(id=="SELECT_EXPAND"||id=="SELECT_SHRINK")enabled=c&&int(c->document->region_selection.state)>=2;
        else if(id=="SELECT_ADD_LAYER"||id=="SELECT_DELETE_LAYER")enabled=c&&c->document->region_selection.active()&&c->document->data.current_layer>=0&&c->document->data.layers.at(std::size_t(c->document->data.current_layer)).family==0x10008000u;
        else if(id=="SELECT_LAYER_TO_SELECT")enabled=c&&c->document->data.current_layer>=0&&c->document->data.layers[std::size_t(c->document->data.current_layer)].family==0x10008000;
        else if(id=="SELECT_SELECT_TO_LAYER")enabled=c&&c->document->region_selection.active();
        else if(id=="SELECT_COLOR"||id=="SELECT_NOTCOLOR"||id=="SELECT_COLORADD"||id=="SELECT_COLORSPACE"){
            const auto command=id=="SELECT_COLOR"?retas::SelectionColorCommand::Color:id=="SELECT_NOTCOLOR"?retas::SelectionColorCommand::NotColor:id=="SELECT_COLORADD"?retas::SelectionColorCommand::ColorAdd:retas::SelectionColorCommand::ColorSpace;
            enabled=c&&c->document->can_select_color(command);
        }
        else if(id=="EDIT_JOINTLINE")enabled=c&&joint_line_options_&&retas::can_apply_joint_line(c->document->data,joint_line_options_->settings(),retas::LineEditCaller::Menu);
        else if(id=="EDIT_LINEWIDTH")enabled=c&&line_volume_options_&&retas::can_apply_line_volume(c->document->data,line_volume_options_->settings(),retas::LineEditCaller::Menu);
        else if(id=="EDIT_AIRBRUSH")enabled=c&&retas::can_apply_airbrush_effect(c->document->data);
        else if(id=="FILE_REVERT"){
            const auto state=c?file_states_.find(c->document.get()):file_states_.end();
            enabled=c&&c->document->modified()&&state!=file_states_.end()&&!state->source_path.isEmpty();
        }
        else if(id=="FILE_EXPORT_SWF")enabled=score||sequence_;
        else if(id=="SCORE_FRAME_INSERT"||id=="SCORE_FRAME_DELETE"||id=="SCORE_LAYER_INSERT")enabled=score;
        else if(id=="SCORE_MOTIONCHECK")enabled=score;
        else if(id=="SCORE_MOTIONCHECK_SETTING")enabled=true;
        else if(id=="WINDOW_NEW_SCORE_VIEW")enabled=score;
        else if(id=="FILE_COLORFIX_CEL_TO_COLORCHART"||id=="REFERENCE_CURRENT"||id=="WINDOW_NEWCELWINDOW")enabled=c;
        else if(!enabled)enabled=c;
        it.value()->setEnabled(enabled);
    }
    if(auto* undo=actions_.value("EDIT_UNDO"))undo->setEnabled(c?c->document->can_undo():score?score->document()->can_undo():(chart&&chart->document()->can_undo()));
    if(auto* redo=actions_.value("EDIT_REDO"))redo->setEnabled(c?c->document->can_redo():score?score->document()->can_redo():(chart&&chart->document()->can_redo()));
    if(auto* combined=actions_.value("EDIT_UNDOANDREDO")){combined->setEnabled((c&&(c->document->can_undo()||c->document->can_redo()))||(score&&(score->document()->can_undo()||score->document()->can_redo())));combined->setText((c&&!c->document->undo_next())||(score&&!score->document()->undo_next())?"重做／撤销":"撤销／重做");}
    for(const auto id:{"CEL_LAYER_SETTING","CEL_PLANE_SETTING"})if(auto* a=actions_.value(id))a->setEnabled(c&&retas::can_set_current_plane(c->document->data));
    if(c){const auto& data=c->document->data;const auto* layer=data.current_layer>=0&&data.current_layer<int(data.layers.size())?&data.layers[data.current_layer]:nullptr;
        actions_["CEL_PLANE_NEW"]->setEnabled(layer&&!retas::new_plane_families(*layer).empty());
        actions_["CEL_PLANE_CONVERT"]->setEnabled(layer&&!retas::convert_plane_families(*layer).empty());
        actions_["CEL_LAYER_CONVERT"]->setEnabled(layer&&!retas::convert_layer_families(data).empty());
        actions_["CEL_PLANE_MERGE_SAME"]->setEnabled(layer&&((layer->family&0x07000000u)||layer->family==0x18004000));
    }
    if(auto* property=actions_.value("CEL_PLANE_PROPERTY"))property->setEnabled(c&&c->document->can_edit_current_plane_properties());
    if(auto* remove=actions_.value("CEL_PLANE_DELETE"))remove->setEnabled(c&&c->document->can_delete_selected_planes());
    if(auto* copy=actions_.value("CEL_PLANE_COPY"))copy->setEnabled(c&&c->document->can_copy_current_plane());
    if(auto* exact=actions_.value("EXACT_SAVE")){
        bool chart_exact=false;
        if(chart&&!chart->document()->path.empty()){
            try{chart_exact=chart->document()->can_save_exact(retas::color_chart_format_from_path(chart->document()->path));}catch(const std::exception&){}
        }
        exact->setEnabled(c?c->document->can_save_exact():chart_exact);
    }
    if(auto* checked=actions_.value("VIEW_TRANSPARENT"))checked->setChecked(c&&c->transparent_view&&!c->color_check());
    if(auto* checked=actions_.value("VIEW_TOOLBAR"))checked->setChecked(PreferenceSettings().value("Data/CelView/CelView",1).toInt()!=0);
    if(auto* checked=actions_.value("VIEW_COLORCHECK"))checked->setChecked(c&&c->color_check());
    for(const auto id:{"VIEW_GRID","TOGGLE_GRID"})if(auto* checked=actions_.value(id))checked->setChecked(c&&c->grid_visible&&c->document->grid.enabled);
    actions_["VIEW_GUIDE"]->setChecked(c&&c->guide_visible&&c->document->guide.enabled);
    actions_["VIEW_MEASURE"]->setChecked(c&&c->measure_visible());
    actions_["EDIT_SNAP_GUIDE"]->setChecked(c&&c->snap_settings().guides);
    actions_["EDIT_SNAP_GRID"]->setChecked(c&&c->snap_settings().grid);
    actions_["EDIT_SNAP_RULER"]->setChecked(c&&c->snap_settings().rulers);
    {
        const auto update_chart_action=[&](const QString& id){
            auto* target=command_chart(id);const auto state=target?target->query(id.toStdString()):ColorChartCommandState::Disabled;actions_[id]->setEnabled(state!=ColorChartCommandState::Disabled);
            if(actions_[id]->isCheckable())actions_[id]->setChecked(state==ColorChartCommandState::Checked);
        };
        for(const auto& id:chart_commands)update_chart_action(id);
        if(chart)for(const auto& id:shared_chart_edit_commands){
            const auto state=chart->query(id.toStdString());actions_[id]->setEnabled(state!=ColorChartCommandState::Disabled);
        }
    }
    if(sequence_)for(auto it=file_states_.begin();it!=file_states_.end();++it)if(!it->sequence_path.isEmpty())sequence_->update_dirty(it->sequence_path,it.key()->modified());
}
void MainWindow::build_toolbar(QToolBar* toolbar){
    toolbar->setIconSize({18,18});toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    const auto add=[&](const char* id,const char* icon){if(auto* a=actions_.value(id)){a->setIcon(themed_icon(icon));toolbar->addAction(a);}};
    add("FILE_NEW_CEL","new");add("FILE_OPEN_CEL","open");add("OPEN_SEQUENCE","open-sequence");add("FILE_SAVE","save");add("FILE_SAVE_ALL","save-all");
    toolbar->addSeparator();add("EDIT_UNDO","undo");add("EDIT_REDO","redo");
    // Cel navigation: painting moves through a cel folder one frame at a time.
    toolbar->addSeparator();add("CEL_FIRSTCEL","first");add("CEL_PREVCEL","previous");
    cel_button_=new QToolButton(toolbar);cel_button_->setObjectName("toolbar-cel");cel_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    cel_button_->setToolTip("当前张／总张数。点击显示胶片浏览器");cel_button_->setMinimumWidth(64);
    connect(cel_button_,&QToolButton::clicked,this,[this]{show_panel("WINDOW_BROWSER");});toolbar->addWidget(cel_button_);
    add("CEL_NEXTCEL","next");add("CEL_LASTCEL","last");
    toolbar->addSeparator();add("VIEW_ZOOMOUT","zoom-out");
    zoom_button_=new QToolButton(toolbar);zoom_button_->setObjectName("toolbar-zoom");zoom_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    zoom_button_->setPopupMode(QToolButton::InstantPopup);zoom_button_->setToolTip("视图倍率");zoom_button_->setMinimumWidth(58);
    auto* zoom_menu=new QMenu(zoom_button_);zoom_menu->addAction(actions_.value("VIEW_WHOLE"));zoom_menu->addAction(actions_.value("VIEW_DEFAULT"));zoom_menu->addSeparator();
    for(const double percent:{12.5,25.0,50.0,100.0,200.0,400.0,800.0,1600.0}){
        auto* preset=zoom_menu->addAction(QString("%1%").arg(percent));
        connect(preset,&QAction::triggered,this,[this,percent]{if(auto* c=active_canvas()){c->set_zoom(percent/100.0);update_context();}});
    }
    zoom_button_->setMenu(zoom_menu);toolbar->addWidget(zoom_button_);
    add("VIEW_ZOOMIN","zoom-in");add("VIEW_WHOLE","fit");add("VIEW_DEFAULT","actual");
    // Display checks used while filling: transparency, missed paint, grid, guides, rulers.
    toolbar->addSeparator();add("VIEW_TRANSPARENT","transparent");add("VIEW_COLORCHECK","color-check");add("VIEW_GRID","grid");add("VIEW_GUIDE","guide");add("VIEW_MEASURE","ruler");
    toolbar->addSeparator();add("WINDOW_SUBPALETTE","reference");add("WINDOW_LIGHTTABLE","light-table");add("WINDOW_BROWSER","browser");
    auto* spacer=new QWidget(toolbar);spacer->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);toolbar->addWidget(spacer);
    add("WORKSPACE_HIDE_PANELS","panels");
}
void MainWindow::build_status_bar(){
    status_document_=new QLabel(this);status_document_->setObjectName("status-document");statusBar()->addPermanentWidget(status_document_);
    status_tool_=new QLabel(this);status_tool_->setObjectName("status-tool");statusBar()->addPermanentWidget(status_tool_);
}
void MainWindow::refresh_tool_tips(){
    const auto with_shortcut=[](const QString& text,const QString& key){auto label=text;label.remove(QChar(0x2026));label.remove(QRegularExpression("\\(&\\w\\)"));label.remove('&');return key.isEmpty()?label:QString("%1  (%2)").arg(label,key);};
    for(auto* group:findChildren<QActionGroup*>())for(auto* item:group->actions()){
        const auto* info=item->data().isValid()?tool_presentation(item->data().toString()):nullptr;if(!info)continue;
        QString key;
        for(const auto& tool:retas::factory_tools)if(item->data().toString().toStdString()==tool.mnemonic){
            const auto found=std::find_if(shortcuts_.tools.begin(),shortcuts_.tools.end(),[&](const auto& binding){return binding.tag==tool.tag;});
            if(found!=shortcuts_.tools.end()&&found->key>32)key=QString(QChar(found->key));
        }
        item->setToolTip(QString("<b>%1</b><br>%2").arg(with_shortcut(QString::fromUtf8(info->name),key).toHtmlEscaped(),QString::fromUtf8(info->hint).toHtmlEscaped()));
    }
    if(auto* bar=findChild<QToolBar*>("main-toolbar"))for(auto* item:bar->actions())if(!item->isSeparator()&&!item->text().isEmpty())
        item->setToolTip(with_shortcut(item->text(),item->shortcut().toString(QKeySequence::NativeText)));
}
void MainWindow::refresh_chrome(){
    if(closing_)return;
    auto* c=active_canvas();
    if(status_tool_){const auto* info=tool_presentation(current_tool_);status_tool_->setText(info?QString::fromUtf8(info->name):current_tool_);}
    if(status_document_)status_document_->setText(c?QString("%1 × %2 px  ·  %3 dpi  ·  %4%").arg(c->document->data.base.width()).arg(c->document->data.base.height()).arg(c->document->data.base.dpi).arg(c->zoom()*100,0,'f',c->zoom()<0.1?1:0):QString());
    if(zoom_button_){zoom_button_->setEnabled(c);zoom_button_->setText(c?QString("%1%").arg(c->zoom()*100,0,'f',c->zoom()<0.1?1:0):QString("—"));}
    if(cel_button_){
        const int count=sequence_?int(sequence_->paths().size()):0;const int index=sequence_?sequence_->current_index():-1;
        cel_button_->setText(count?QString("%1 / %2").arg(index>=0?QString::number(index+1):QString("—")).arg(count):QString("— / —"));
    }
    if(start_page_){
        bool any_view=false;for(const auto& host:views_)any_view=any_view||host;
        if(any_view)start_page_->hide();
        else{
            if(start_page_->property("recent").toStringList()!=recent_files_.paths()||!start_page_->property("recent").isValid()){start_page_->set_recent_files(recent_files_.paths());start_page_->setProperty("recent",recent_files_.paths());}
            if(start_page_->isHidden()){start_page_->show();start_page_->raise();}
        }
    }
}
void MainWindow::execute(const QString& id){
    if(transform_dialog_)return;
    if(auto command=retas::floating_transform_command(id.toStdString())){transform_selection(*command);return;}
    if(id=="SHADOW_CREATE"||id=="SHADOW_SETTINGS"){shadow_layer(id=="SHADOW_SETTINGS");return;}
    if(id=="CEL_IMAGESIZE"){edit_image_size();return;}
    if(id=="CEL_IMAGERESOLUTION"){edit_image_resolution();return;}
    if(id=="VIEW_MOTIONCHECK"||id=="SCORE_MOTIONCHECK"||id=="SCORE_MOTIONCHECK_SETTING"){show_motion_check(id=="SCORE_MOTIONCHECK_SETTING");return;}
    auto* c=active_canvas();auto* chart=active_chart();auto* score=active_score();
    if(id=="FILE_PAGE_SETTING"){print_workflow_->page_setup(this);return;}
    if(id=="EDIT_PREFERENCE"){edit_preferences();return;}
    if(id=="EDIT_PRESSURESETTING"){edit_pressure_setting();return;}
    if(id=="FILE_CLOSE_SAVE_POLICY"){edit_close_save_policy();return;}
    if(id.startsWith("FILE_RECENT_")){
        const auto path=actions_.value(id)->data().toString();if(path.isEmpty())return;
        if(!QFileInfo::exists(path)){recent_files_.remove_at(id.mid(12).toInt());refresh_recent_files();error("最近打开的文件已不存在。");return;}
        open_file(path);return;
    }
    if(id=="FILE_NEW_CEL"){new_document();return;}
    if(id=="SCORE_LAYER_INSERT"){insert_score_layer();return;}
    if(id=="FILE_EXPORT_SWF"){export_swf();return;}
    if(id=="SCORE_FRAME_INSERT"||id=="SCORE_FRAME_DELETE"){edit_score_frames(id=="SCORE_FRAME_INSERT");return;}
    if(id.startsWith("CUT_")){edit_cut(id);return;}
    if(id=="FILE_NEW_CUTFOLDER"){new_cut_folder();return;}
    if(id=="FILE_NEW_SCORE"){new_score();return;}
    if(id=="FILE_OPEN_SCORE"){auto path=preference_open_file("OpenScore",this,"打开摄影表",{},"RETAS Score (*.sxf)");if(!path.isEmpty())open_score(path);return;}
    if(id=="FILE_NEW_CHART"){add_chart(std::make_shared<retas::ColorChartDocument>(),QString("未命名色指定表 %1").arg(++unnamed_));return;}
    if(id=="FILE_OPEN_CEL"){auto file=preference_open_file("OpenImage",this,"打开画稿",{},image_open_filter());if(!file.isEmpty())open_file(file);return;}
    if(id=="FILE_OPEN_CHART"){auto file=preference_open_file("OpenChart",this,"打开色指定表",{},"PaintMan Color Chart (*.rcc *.ccf)");if(!file.isEmpty())open_chart(file);return;}
    if(id=="OPEN_SEQUENCE"){auto directory=preference_directory("General",this,"打开胶片文件夹");if(!directory.isEmpty())open_sequence(directory);return;}
    if(id=="FILE_QUIT"){close();return;}
    if(id=="FILE_SAVE_ALL"){save_all_documents();return;}
    if(id=="FILE_COLORFIX_CEL_TO_COLORREPLACE"){
        if(!replace_source_){
            replace_source_=new ColorReplaceSourceDialog(this);
            replace_source_->generated=[this](retas::ColorReplaceRules rules){show_color_replace();color_replace_->set_rules(std::move(rules));color_replace_->set_status("已从两张画稿生成并保存颜色替换表。");};
        }
        replace_source_->show();replace_source_->raise();replace_source_->activateWindow();return;
    }
    if(id=="WINDOW_ORDERSAVE"){save_palette_preset(*sidebar_);return;}
    if(id=="WINDOW_ORDER"){apply_palette_preset(*sidebar_);return;}
    if(id=="WINDOW_DEFAULTORDER"){
        auto* client=workspace_->viewport();
        apply_default_palette_positions(*sidebar_,QRect(client->mapToGlobal(QPoint{}),client->size()));return;
    }
    if(id=="BATCH_REPLACE_COLORS"){show_color_replace();return;}
    if(id=="HELP_VERSION"){QMessageBox::about(this,"PaintMan Rebuild","PaintMan Rebuild 0.1\nC++23 / Qt 6\n\n当前为持续开发版本；完整原版兼容验证尚未完成。");return;}
    if(id=="IMPORT_SHORTCUTS"){
        auto file=preference_open_file("General",this,"导入原版快捷键",{},"PaintMan shortcuts (*.rac)");
        if(!file.isEmpty()){shortcuts_=retas::decode_shortcuts(retas::read_file(native_path(file)));apply_shortcuts();}return;
    }
    if(id=="EXPORT_SHORTCUTS"){
        auto file=preference_save_file("General",this,"导出原版快捷键","shortcut.rac","PaintMan shortcuts (*.rac)");
        if(!file.isEmpty())retas::write_file_atomic(native_path(file),retas::encode_shortcuts(shortcuts_));return;
    }
    if(auto* panel=docks_.value(id)){if(sidebar_){if(sidebar_->panel_open(id)&&sidebar_->panel_presented(id))sidebar_->close_panel(id);else sidebar_->reveal_panel(id);}else{panel->setVisible(panel->isHidden());if(panel->isVisible()){panel->raise();panel->activateWindow();}}return;}
    if(id=="WINDOW_TABBED"){workspace_->setViewMode(QMdiArea::TabbedView);return;}
    if(id=="WINDOW_CASCADE"){workspace_->setViewMode(QMdiArea::SubWindowView);workspace_->cascadeSubWindows();return;}
    if(id=="WINDOW_TILE_VERT"||id=="WINDOW_TILE_HORZ"){
        workspace_->setViewMode(QMdiArea::SubWindowView);const auto windows=workspace_->subWindowList();if(windows.isEmpty())return;
        const auto area=workspace_->viewport()->rect();
        for(int i=0;i<windows.size();++i){
            if(id=="WINDOW_TILE_VERT")windows[i]->setGeometry(area.x()+i*area.width()/windows.size(),area.y(),area.width()/windows.size(),area.height());
            else windows[i]->setGeometry(area.x(),area.y()+i*area.height()/windows.size(),area.width(),area.height()/windows.size());
        }return;
    }
    if(id=="CLIPBOARD_CURRENT_PLANE"||id=="CLIPBOARD_PAINT_AND_LINE"||id=="CLIPBOARD_CONTENT_SELECTION"){
        const auto key=id=="CLIPBOARD_CURRENT_PLANE"?"LayerPalette/CurrentPlaneOnly":id=="CLIPBOARD_PAINT_AND_LINE"?"PrefInfo/CopyPaintAndLine":"PrefInfo/ShrinkSelectOnPaste";
        PreferenceSettings().setValue(key,int(actions_.value(id)->isChecked()));update_context();return;
    }
    if(id=="EDIT_SELECT_VECTOR_TYPE"){
        if(!c)return;
        const auto raw=PreferenceSettings().value("VecselectType",0x321u).toUInt();
        QDialog dialog(this);dialog.setObjectName("vector-selection-options");dialog.setWindowTitle("矢量选择类型");QFormLayout layout(&dialog);
        QComboBox relation;relation.setObjectName("vector-selection-relation");relation.addItems({"点／空间选择","对象相交","对象完整包含"});relation.setCurrentIndex(raw&1?0:raw&2?1:raw&4?2:0);layout.addRow("选择关系",&relation);
        QCheckBox lines("线条"),fills("填充"),rulers("标尺／形状");
        QComboBox line_mode;line_mode.setObjectName("vector-selection-line-mode");line_mode.addItems({"整条线","修剪","分段"});line_mode.setCurrentIndex(raw&0x10?1:raw&0x20?0:raw&0x40?2:0);layout.addRow("线条处理",&line_mode);
        lines.setObjectName("vector-selection-lines");fills.setObjectName("vector-selection-fills");rulers.setObjectName("vector-selection-rulers");
        lines.setChecked(raw&0x100);fills.setChecked(raw&0x200);rulers.setChecked(raw&0x400);
        for(auto* box:{&lines,&fills,&rulers})layout.addRow(box);
        const auto refresh=[&]{line_mode.setEnabled(relation.currentIndex()!=0&&lines.isChecked());rulers.setEnabled(relation.currentIndex()!=0);};
        connect(&relation,&QComboBox::currentIndexChanged,&dialog,refresh);connect(&lines,&QCheckBox::toggled,&dialog,refresh);refresh();
        QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()==QDialog::Accepted){
            const std::uint32_t value=(relation.currentIndex()==0?1u:relation.currentIndex()==2?4u:2u)|(lines.isChecked()?0x100u:0u)|(fills.isChecked()?0x200u:0u)|(relation.currentIndex()!=0&&rulers.isChecked()?0x400u:0u)|(relation.currentIndex()!=0&&lines.isChecked()?(line_mode.currentIndex()==0?0x20u:line_mode.currentIndex()==1?0x10u:0x40u):0u);
            PreferenceSettings().setValue("VecselectType",value);
            std::set<retas::Document*> updated;for(auto* canvas:canvases())if(updated.insert(canvas->document.get()).second){canvas->document->application_vector_selection_flags=value;auto selected=canvas->document->region_selection;selected.vector_flags=value;canvas->document->set_region_selection(std::move(selected));}
            update_context();
        }return;
    }
    if(id=="EDIT_USEALPHA"){set_use_alpha(!use_alpha_);return;}
    if(id=="PALETTE_NEXT_GROUP"){palette_->next_group();return;}
    if(id=="WORKSPACE_HIDE_PANELS"){sidebar_->toggle_temporarily_hidden();return;}
    if(id=="PALETTE_GROUP_SHORTCUT"||id=="WORKSPACE_HIDE_SHORTCUT"){
        const bool hide=id=="WORKSPACE_HIDE_SHORTCUT";const auto target=hide?"WORKSPACE_HIDE_PANELS":"PALETTE_NEXT_GROUP";
        QDialog dialog(this);dialog.setWindowTitle(hide?"收起面板快捷键":"色盘切组快捷键");auto* layout=new QVBoxLayout(&dialog);
        auto* editor=new QKeySequenceEdit(actions_[target]->shortcut(),&dialog);layout->addWidget(editor);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);layout->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()==QDialog::Accepted){const auto sequence=editor->keySequence();if(hide&&!sequence.isEmpty()&&(sequence[0].key()==Qt::Key_Tab||sequence[0].key()==Qt::Key_Backtab)){error("Tab 保留用于颜色组及输入导航，请选择其他按键。");return;}actions_[target]->setShortcut(sequence);PreferenceSettings().setValue(hide?"workspace/hide-panels-shortcut":"workspace/palette-next-group-shortcut",sequence.toString(QKeySequence::PortableText));}return;
    }
    if(id=="WINDOW_LOCK_PANELS"){set_panels_locked(actions_[id]->isChecked());return;}
    if(id=="WINDOW_DETACH"){detach_active_view();return;}
    if(id.startsWith("CHART_")){if(auto* target=command_chart(id)){target->execute(id.toStdString());update_context();}return;}
    if(score){
        if(id=="WINDOW_NEW_SCORE_VIEW"){const QPointer<MainWindow> alive(this);const QPointer<ScoreEditor> view(score);const auto document=score->document();if(!settle_score_views(document)||!alive||!view)return;if(auto* host=host_for(view))add_score(document,host->property("base-title").toString());return;}
        if(id=="FILE_PRINT_SETTING"){print_workflow_->edit_score_settings(this);return;}
        if(id=="FILE_PRINT"){const QPointer<MainWindow> alive(this);const auto document=score->document();if(!settle_score_views(document)||!alive)return;const auto data=document->data();print_workflow_->print_score(this,data,ui_path(document->path()));return;}
        if(id=="FILE_SAVE"||id=="FILE_SAVEAS"){save_score(score,id=="FILE_SAVEAS");return;}
        if(id=="FILE_CLOSE"){if(auto* host=host_for(score))host->close();return;}
        if(id=="EDIT_UNDO"||id=="EDIT_REDO"||id=="EDIT_UNDOANDREDO"){
            const QPointer<MainWindow> alive(this);const auto document=score->document();if(!settle_score_views(document)||!alive)return;if(id=="EDIT_UNDO")document->undo();else if(id=="EDIT_REDO")document->redo();else document->undo_or_redo();refresh_score_views(document);return;
        }
    }
    if(chart){
        if(id=="FILE_SAVE"||id=="FILE_SAVEAS"||id=="EXACT_SAVE"){save_chart(chart,id!="FILE_SAVE",id=="EXACT_SAVE");return;}
        if(id=="FILE_CLOSE"){
            if(auto* host=host_for(chart))host->close();
            else for(int i=0;i<5;++i)if(chart_palettes_[std::size_t(i)]==chart){if(sidebar_)sidebar_->close_panel(QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i)));else docks_[QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i))]->hide();if(active_view_==chart){active_view_.clear();if(auto* active=workspace_->activeSubWindow())activate_view(active->widget());else update_context();}}
            return;
        }
        if(id=="EDIT_UNDO"||id=="EDIT_REDO"||id=="EDIT_COPY"||id=="EDIT_PASTE"||id=="EDIT_SELECTALL"){
            chart->execute(id.toStdString());update_context();return;
        }
    }
    if(is_light_table_command(id)){if(c)light_table_->execute_command(id);update_context();return;}
    if(is_filter_command(id)){apply_filter_command(id);return;}
    if(!c)return;
    if(id=="EDIT_JOINTLINE"||id=="EDIT_LINEWIDTH"){apply_line_edit_command(id=="EDIT_JOINTLINE");return;}
    if(id=="EDIT_AIRBRUSH"){apply_airbrush_effect_command();return;}
    if(id=="EDIT_CLOSEFILL"){apply_close_fill_command();return;}
    if(id=="EDIT_GRIDSETTING"){edit_grid_settings();return;}
    if(id=="BATCH_SPLIT"){
        if(!plane_split_){plane_split_=new PlaneSplitDialog(this);plane_split_->current_color=[this]{return foreground_;};plane_split_->apply=[this](bool all){apply_plane_split(all);};}
        plane_split_->show();plane_split_->raise();plane_split_->activateWindow();return;
    }
    if(id.startsWith("SHORTCUT_TOOLOPTION_")){
        if(current_tool_=="PNCL")return;
        if(current_tool_=="PEN "){
            const auto option=retas::shortcut_command_id(id.toStdString());
            if(!c->document->data.dga||(option==2501&&!c->document_handoff_ready()))return;
            execute_stylos_pen_option(findChild<QWidget*>("stylos-pen-options"),option);
            return;
        }
        if(current_tool_=="ERAS"){
            const auto option=retas::command_id(id.toStdString());
            if(option==2501&&active_canvas()&&!active_canvas()->document_handoff_ready())return;
            if(eraser_options_)eraser_options_->execute_option(option);return;
        }
        if(current_tool_=="BRSH"||current_tool_=="ABRS"){
            if(raster_stroke_options_)raster_stroke_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="SLRC"){
            if(select_rect_options_)select_rect_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="SLTR"){
            if(select_trace_options_)select_trace_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="SLWD"){
            if(select_wand_options_)select_wand_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="SLLA"){
            if(select_lasso_options_)select_lasso_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="LYMV"){
            if(layer_move_options_)layer_move_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="SPUI"){
            spuit_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="BLUR"||current_tool_=="DUST"){
            (current_tool_=="BLUR"?blur_tool_options_:dust_tool_options_)->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="LSMT"){
            if(extended_tool_options_)extended_tool_options_->execute_smooth_option(retas::command_id(id.toStdString()));
            return;
        }
        if(current_tool_=="JINT"){
            if(joint_line_options_)joint_line_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="LVOL"){
            if(line_volume_options_)line_volume_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        if(current_tool_=="LCOL"){
            line_color_options_->execute_option(retas::command_id(id.toStdString()));
            return;
        }
        if(current_tool_=="BKT "||current_tool_=="BFIL"||current_tool_=="CLFL"||current_tool_=="SPFL"){
            fill_options_->execute_option(retas::command_id(id.toStdString()));
            return;
        }
        if(current_tool_=="LINE"||current_tool_=="CURV"||current_tool_=="SHAP"){
            if(geometry_options_)geometry_options_->execute_option(retas::command_id(id.toStdString()));return;
        }
        // No active provider: unsupported options never mutate another tool.
        return;
    }
    if(id=="WINDOW_NEWCELWINDOW"){add_document(c->document,(host_for(c)?host_for(c)->property("base-title").toString():QString("画稿")));return;}
    if(id=="REFERENCE_CURRENT"){
        cancel_document_gestures(c->document.get());
        reference_->set_reference(c->document->data.composite(),host_for(c)?host_for(c)->property("base-title").toString():QString("当前画稿"));
        show_panel("WINDOW_SUBPALETTE");return;
    }
    if(id=="FILE_COLORFIX_CEL_TO_COLORCHART"){
        cancel_document_gestures(c->document.get());
        auto extracted=retas::extract_color_chart(c->document->data);
        if(!extracted){statusBar()->showMessage("当前画稿没有可登记的颜色。",5000);return;}
        add_chart(std::make_shared<retas::ColorChartDocument>(std::move(*extracted)),QString("从画稿提取的色指定表 %1").arg(++unnamed_));return;
    }
    if(id=="FILE_SAVE"||id=="FILE_SAVEAS"||id=="EXACT_SAVE"){save_document(c,id!="FILE_SAVE",id=="EXACT_SAVE");return;}
    if(id=="FILE_CLOSE"){if(auto* host=host_for(c))host->close();return;}
    if(id=="FILE_LAYERREVERT"){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(c);const auto owner=settle_active_content(target);if(!owner)return;
        const auto state=file_states_.value(owner.get());if(state.source_path.isEmpty()||!retas::can_revert_raster_selection(*owner))return;
        const EditTargetSnapshot selected(*owner);const auto generation=owner->state_generation();
        const auto valid=[&]{return alive&&target&&target->document==owner&&active_canvas()==target&&owner->state_generation()==generation&&selected.matches(*owner)&&document_views_ready(owner.get())&&file_states_.value(owner.get()).source_path==state.source_path;};
        if(QMessageBox::question(this,"恢复选区","从磁盘恢复所选图层在活动选区内的像素？")!=QMessageBox::Yes||!valid())return;
        auto loaded=load_document_file(state.source_path,state.read_options);if(!valid())return;
        if(retas::revert_raster_selection(*owner,loaded.data,state.saved_rasters,state.is_native()))refresh_document_views(owner.get());return;
    }
    if(id=="FILE_REVERT"){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(c);
        const auto owner=settle_active_edit(target);if(!owner)return;
        const auto state=file_states_.value(owner.get());const auto generation=owner->state_generation();
        if(state.source_path.isEmpty()||!owner->modified())return;
        const auto valid=[&]{
            if(!alive||!target||target->document!=owner||active_canvas()!=target||owner->state_generation()!=generation
                ||file_states_.value(owner.get()).source_path!=state.source_path)return false;
            for(auto* view:canvases())if(view->document==owner&&!view->document_handoff_ready())return false;
            return true;
        };
        if(QMessageBox::question(this,"恢复","放弃当前修改并重新打开磁盘中的版本？")!=QMessageBox::Yes||!valid())return;
        auto loaded=load_document_file(state.source_path,state.read_options);initialize_loaded_selection(loaded.data);
        auto replacement=retas::Document(std::move(loaded.data));replacement.path=native_path(loaded.file.source_path);
        loaded.file.sequence_path=state.sequence_path;
        auto files=file_states_;files[owner.get()]=std::move(loaded.file);
        if(!valid())return;
        // sub_46CC10 keeps support geometry across reopen but discards its
        // old history. Ordinary close/open still gets bootstrap defaults.
        replacement.set_history_limit(owner->history_limit());
        replacement.adopt_current_runtime(*owner);
        // Whole-document Revert recreates the selection service, unlike
        // staged raster publication, which preserves the current selection.
        replacement.set_region_selection({});
        std::swap(*owner,replacement);file_states_.swap(files);refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_UNDO"||id=="EDIT_REDO"||id=="EDIT_UNDOANDREDO"){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(c);
        const auto owner=settle_active_edit(target);if(!owner)return;
        if(id=="EDIT_UNDOANDREDO")owner->undo_or_redo();else if(id=="EDIT_UNDO")owner->undo();else owner->redo();
        if(alive&&target&&target->document==owner)target->refresh();return;
    }
    if(id=="VIEW_WHOLE"){c->fit();update_context();return;}
    if(id=="VIEW_DEFAULT"){c->set_zoom(1);return;}
    if(id=="VIEW_ZOOMIN"||id=="VIEW_ZOOMOUT"){c->step_zoom(id=="VIEW_ZOOMIN");return;}
    if(id=="ZOOM_MODE"||id=="ZOOM_DRAG"||id=="ZOOM_SNAP"){
        PreferenceSettings settings;settings.setValue("Tool/ZoomTool/Mode",actions_["ZOOM_MODE"]->isChecked());settings.setValue("Tool/ZoomTool/Drag",actions_["ZOOM_DRAG"]->isChecked());settings.setValue("Tool/ZoomTool/Snap",actions_["ZOOM_SNAP"]->isChecked());
        for(auto* canvas:canvases())canvas->set_zoom_options({actions_["ZOOM_MODE"]->isChecked(),actions_["ZOOM_DRAG"]->isChecked(),actions_["ZOOM_SNAP"]->isChecked()});return;
    }
    if(id=="EDIT_SNAP_GUIDE"||id=="EDIT_SNAP_GRID"||id=="EDIT_SNAP_RULER"){
        auto settings=c->snap_settings();
        if(id=="EDIT_SNAP_GUIDE")settings.guides=!settings.guides;
        else if(id=="EDIT_SNAP_GRID")settings.grid=!settings.grid;else settings.rulers=!settings.rulers;
        c->set_snap_settings(settings);update_context();return;
    }
    if(id=="VIEW_GRID"||id=="TOGGLE_GRID"){
        const QPointer<MainWindow> alive(this);c->set_grid_visible(!c->grid_visible||!c->document->grid.enabled);
        if(alive)update_context();return;
    }
    if(id=="VIEW_GUIDE"){
        const QPointer<MainWindow> alive(this);c->set_guide_visible(!c->guide_visible||!c->document->guide.enabled);
        if(alive)update_context();return;
    }
    if(id=="VIEW_MEASURE"){
        const QPointer<MainWindow> alive(this);c->set_measure_visible(!c->measure_visible());
        if(alive)update_context();return;
    }
    if(id=="VIEW_REVERSE_VERT"||id=="VIEW_REVERSE_HORZ"||id=="VIEW_SELECTION_ANGLE"){
        const QPointer<Canvas> view(active_canvas());if(!view)return;auto orientation=view->selection_view_orientation();
        if(id=="VIEW_SELECTION_ANGLE"){bool ok{};const auto degrees=QInputDialog::getInt(this,"旋转视图","角度",orientation[0],-360,360,1,&ok);if(!ok||!view||view!=active_canvas())return;orientation[0]=degrees;}
        else orientation[id=="VIEW_REVERSE_HORZ"?1:2]=!orientation[id=="VIEW_REVERSE_HORZ"?1:2];
        view->set_selection_view_orientation(orientation[0],orientation[1],orientation[2]);return;
    }
    if(id=="VIEW_TOOLBAR"){const bool visible=actions_[id]->isChecked();PreferenceSettings().setValue("Data/CelView/CelView",int(visible));if(auto* bar=findChild<QToolBar*>("main-toolbar"))bar->setVisible(visible);return;}
    if(id=="VIEW_TRANSPARENT"){c->set_transparent_view(actions_[id]->isChecked());return;}
    if(id=="VIEW_COLORCHECK"){c->set_color_check(actions_[id]->isChecked());return;}
    if(id=="PAINT_CHECK_RGB"){
        PreferenceSettings().setValue("PrefInfo/PaintCheckRGB",actions_[id]->isChecked());for(auto* canvas:canvases())canvas->set_paint_check_rgb(actions_[id]->isChecked());return;
    }
    if(id=="CEL_FIRSTCEL"||id=="CEL_PREVCEL"||id=="CEL_NEXTCEL"||id=="CEL_LASTCEL"){
        const auto direction=id=="CEL_FIRSTCEL"?SequenceNavigation::First:id=="CEL_PREVCEL"?SequenceNavigation::Previous:id=="CEL_NEXTCEL"?SequenceNavigation::Next:SequenceNavigation::Last;
        sequence_->navigate(direction);return;
    }
    if(id=="EDIT_SELECTINVERT"||id=="SELECT_EXPAND"||id=="SELECT_SHRINK"||id=="SELECT_SELECT_TO_LAYER"||id=="SELECT_LAYER_TO_SELECT"
        ||id=="SELECT_COLOR"||id=="SELECT_NOTCOLOR"||id=="SELECT_COLORADD"||id=="SELECT_COLORSPACE"||id=="SELECT_ADD_LAYER"||id=="SELECT_DELETE_LAYER"){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> view(c);const auto owner=settle_active_edit(c);if(!alive||!owner)return;
        if(id=="EDIT_SELECTINVERT")owner->invert_region_selection("反选");
        else if(id=="SELECT_SELECT_TO_LAYER")owner->selection_to_layer("选区转图层");
        else if(id=="SELECT_LAYER_TO_SELECT")owner->layer_to_selection("图层转选区");
        else if(id=="SELECT_ADD_LAYER"||id=="SELECT_DELETE_LAYER")owner->combine_selection_layer(id=="SELECT_DELETE_LAYER",id=="SELECT_DELETE_LAYER"?"减去选区层":"追加选区层");
        else if(id=="SELECT_EXPAND"||id=="SELECT_SHRINK"){
            if(int(owner->region_selection.state)<2)return;
            const auto generation=owner->state_generation(),selection_generation=owner->region_selection_generation();const EditTargetSnapshot target(*owner);
            const QString group=id=="SELECT_EXPAND"?"Data/SelectExpand/":"Data/SelectShrink/";
            const bool metric=PreferenceSettings().value("PrefInfo/UseMmForTool",0).toInt()!=0;
            bool accepted{};const auto amount=metric?QInputDialog::getDouble(this,"选区范围","距离 (mm)",PreferenceSettings().value(group+"ExpandMm",.1).toDouble(),0,1000,4,&accepted):
                QInputDialog::getInt(this,"选区范围","距离 (px)",PreferenceSettings().value(group+"ExpandPx",1).toInt(),0,100000,1,&accepted);
            if(!accepted||!alive||!view||view->document!=owner||active_canvas()!=view||owner->state_generation()!=generation||owner->region_selection_generation()!=selection_generation||!target.matches(*owner))return;
            const auto radius=metric?retas::selection_morphology_radius(amount,retas::selection_carrier_dpi(owner->region_selection,owner->data.base.dpi)):int(amount);
            owner->morph_region_selection(id=="SELECT_EXPAND"?retas::SelectionMorphology::Expand:retas::SelectionMorphology::Shrink,radius,id=="SELECT_EXPAND"?"扩大选区":"缩小选区");
            PreferenceSettings().setValue(group+(metric?"ExpandMm":"ExpandPx"),amount);
        }else{
            const auto command=id=="SELECT_COLOR"?retas::SelectionColorCommand::Color:id=="SELECT_NOTCOLOR"?retas::SelectionColorCommand::NotColor:id=="SELECT_COLORADD"?retas::SelectionColorCommand::ColorAdd:retas::SelectionColorCommand::ColorSpace;
            owner->select_color(command,foreground_,"颜色选择",QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier),PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toInt()!=0);
        }
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_SELECTALL"||id=="EDIT_DESELECT"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!alive||!owner)return;
        if(id=="EDIT_DESELECT"&&!owner->region_selection.active())return;
        const auto carrier=retas::selection_carrier_size(owner->region_selection,owner->data.base.width(),owner->data.base.height());
        owner->select_region(id=="EDIT_SELECTALL"?retas::full_selection(owner->data.base.width(),owner->data.base.height(),{},carrier):retas::cleared_selection({},carrier),
            id=="EDIT_SELECTALL"?"全选":"取消选择");
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="FILE_EXPORT_RASTER"){
        const QPointer<MainWindow> window(this);QPointer<Canvas> export_canvas=c;const auto export_document=c->document;
        const auto export_generation=export_document->state_generation();
        const auto export_profile=choose_raster_export(this,export_document->data);
        if(!export_profile||!window||!export_canvas||export_canvas->document!=export_document||export_document->state_generation()!=export_generation)return;
        QString filter="PNG (*.png)";
        auto file=preference_save_file("ExportImage",this,"导出图像",{},image_export_filter(),&filter);
        if(!window||!export_canvas||export_canvas->document!=export_document||file.isEmpty())return;file=image_export_path(file,filter);
        if(export_document->state_generation()!=export_generation)return;
        export_profile->save();const bool white_background=PreferenceSettings().value("Data/ImageFileDlg/SaveFileWhiteBack",1).toInt()!=0;
        ImageExportOptions options=preference_image_export_options();
        const auto extension=QFileInfo(file).suffix().toLower();
        if(extension=="png"){
            if(!window||!export_canvas||export_canvas->document!=export_document)return;
            const auto selected=choose_png_settings(this,png_export_settings());
            if(!selected||!window||!export_canvas||export_canvas->document!=export_document
                ||export_document->state_generation()!=export_generation)return;
            options.png_16bit=selected->write_16bit;
            options.png_filter=selected->filter;
        }
        if(extension=="bmp"||extension=="dib"){
            PreferenceSettings settings;QDialog dialog(this);dialog.setWindowTitle("BMP 导出设置");QFormLayout layout(&dialog);
            QCheckBox force24("24 位 RGB（不保留透明度）");force24.setChecked(settings.value("export/bmp/force24",true).toBool());layout.addRow(&force24);
            QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if(dialog.exec()!=QDialog::Accepted)return;options.bmp_force24=force24.isChecked();settings.setValue("export/bmp/force24",options.bmp_force24);
        }
        if(extension=="jpg"||extension=="jpeg"){
            PreferenceSettings settings;QDialog dialog(this);dialog.setWindowTitle("JPEG 导出设置");QFormLayout layout(&dialog);
            QSpinBox quality;quality.setRange(0,100);quality.setValue(settings.value("export/jpeg/quality",100).toInt());layout.addRow("图像质量",&quality);
            QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if(dialog.exec()!=QDialog::Accepted)return;options.quality=quality.value();settings.setValue("export/jpeg/quality",options.quality);
        }
        if(QFileInfo(file).suffix().compare("tga",Qt::CaseInsensitive)==0){
            PreferenceSettings settings;QDialog dialog(this);dialog.setWindowTitle("Targa 导出设置");QFormLayout layout(&dialog);
            QCheckBox compressed("RLE 压缩");compressed.setChecked(settings.value("export/tga/compressed",true).toBool());layout.addRow(&compressed);
            QComboBox depth;depth.addItem("24 位 RGB（不保留透明度）",24);depth.addItem("32 位 RGBA（保留透明度）",32);
            depth.setCurrentIndex(settings.value("export/tga/depth",24).toInt()==32?1:0);layout.addRow("颜色位深",&depth);
            QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if(dialog.exec()!=QDialog::Accepted)return;
            options.tga={compressed.isChecked(),depth.currentData().toInt()};
            settings.setValue("export/tga/compressed",options.tga.compressed);settings.setValue("export/tga/depth",options.tga.depth);
        }
        if(QFileInfo(file).suffix().compare("sgi",Qt::CaseInsensitive)==0){
            PreferenceSettings settings;QDialog dialog(this);dialog.setWindowTitle("SGI 导出设置");QFormLayout layout(&dialog);
            QCheckBox compressed("RLE 压缩");compressed.setChecked(settings.value("export/sgi/compressed",true).toBool());layout.addRow(&compressed);
            QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if(dialog.exec()!=QDialog::Accepted)return;options.sgi_compressed=compressed.isChecked();settings.setValue("export/sgi/compressed",options.sgi_compressed);
        }
        if(QFileInfo(file).suffix().compare("yuv",Qt::CaseInsensitive)==0){
            PreferenceSettings settings;QDialog dialog(this);dialog.setWindowTitle("YUV 导出设置");QFormLayout layout(&dialog);
            QComboBox standard;standard.addItem("NTSC · 720 × 486",false);standard.addItem("PAL · 720 × 576",true);
            standard.setCurrentIndex(settings.value("export/yuv/pal",false).toBool()?1:0);layout.addRow("视频制式",&standard);
            QCheckBox interlaced("场顺序输出（先偶数行，后奇数行）");interlaced.setChecked(settings.value("export/yuv/interlaced",false).toBool());layout.addRow(&interlaced);
            QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if(dialog.exec()!=QDialog::Accepted)return;options.yuv={interlaced.isChecked(),standard.currentData().toBool()};
            settings.setValue("export/yuv/pal",options.yuv.pal);settings.setValue("export/yuv/interlaced",options.yuv.interlaced);
        }
        if(!window||!export_canvas||export_canvas->document!=export_document||export_document->state_generation()!=export_generation)return;
        if(settle_active_content(export_canvas)!=export_document||!window||!export_canvas||export_canvas->document!=export_document)return;
        const auto expected=export_document->state_generation();const auto snapshot=retas::prepare_raster_export(export_document->data,export_profile->options);
        PngExportProgress progress(this,extension,snapshot.base.width(),snapshot.base.height(),
            [window,export_canvas,export_document,expected]{return window&&export_canvas&&export_canvas->document==export_document&&export_document->state_generation()==expected;});
        retas::Bytes bytes;
        try{auto raster=retas::render_retas_image_base(snapshot,extension=="png"&&options.png_16bit?64:32,white_background);
            bytes=encode_image(QFileInfo(file).suffix(),raster,options,progress.context);}
        catch(const retas::PngWriteCancelled&){return;}
        if(!window||!export_canvas||export_canvas->document!=export_document||export_document->state_generation()!=expected)return;
        const auto state=file_states_.find(export_document.get());const auto* existing=state!=file_states_.end()&&state->resources?&*state->resources:nullptr;
        const auto resources=retas::prepare_retas_image_resources(snapshot,existing);
        if(!resources.can_write_compatible())throw std::logic_error("画稿包含尚未支持重新生成的 RETAS 资源，无法完整导出");
        bytes=retas::rewrite_retas_resource_archive(bytes,resources.updates);retas::write_file_atomic(native_path(file),bytes);touch_recent_file(file);
        if(extension=="png")persist_png_settings(options);return;
    }
    if(id=="FILE_PRINT"||id=="FILE_PRINT_SETTING"){
        const auto owner=settle_active_content(c);if(!owner)return;
        // Freeze the admitted content before modal event delivery. Print never
        // writes it back; a later edit belongs to the live document alone.
        const auto data=owner->data;
        if(id=="FILE_PRINT_SETTING")print_workflow_->edit_cel_settings(this);
        else print_workflow_->print_cel(this,data,ui_path(owner->path));return;
    }
    if(id=="EDIT_COPY"||id=="EDIT_CUT"){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> view(c);const auto owner=settle_active_edit(c);if(!owner)return;
        const auto generation=owner->state_generation();const EditTargetSnapshot target(*owner);const auto selection_generation=owner->region_selection_generation();const auto attached_generation=owner->attached_temporary_generation();
        auto staged=*owner;std::optional<retas::TextFontBackend> copy_fonts;if(!owner->has_floating_selection()&&std::ranges::any_of(owner->data.layers,[](const auto& l){return l.common.flags[2]&&(l.family==0x40000800u||l.family==0x48040800u);}))copy_fonts.emplace();retas::SelectionCopyOptions options;options.text_fonts=copy_fonts?&*copy_fonts:nullptr;options.copy_paint_and_line=PreferenceSettings().value("PrefInfo/CopyPaintAndLine",1).toInt();options.current_plane_only=PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0;
        const auto packet=id=="EDIT_CUT"?staged.cut_clipboard(options,"剪切"):staged.copy_selection(options,{});if(!packet)return;
        const auto exported=prepare_selection_clipboard(staged.data,*packet);auto published=std::make_unique<SelectionClipboardMimeData>(exported,owner);
        if(!alive||!view||view->document!=owner||active_canvas()!=view||owner->state_generation()!=generation||owner->region_selection_generation()!=selection_generation||owner->attached_temporary_generation()!=attached_generation||!target.matches(*owner))return;
        for(auto* peer:canvases())if((peer->document==owner||peer->gesture_document()==owner)&&!peer->document_handoff_ready())return;
        static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
        auto& holder=native_selection_clipboard();holder.packet=packet;holder.source=owner;
        QApplication::clipboard()->setMimeData(published.release());
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_CONVERTPASTE"){
        auto packet=native_selection_clipboard().packet;if(!packet)return;const auto held_packet=packet;
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> view(c);const auto owner=settle_active_edit(c);if(!owner)return;
        packet=prepare_native_paste(std::move(packet),owner->data);
        const auto candidates=retas::convert_paste_candidates(owner->data,*packet,PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0);if(candidates.layers.empty())return;
        const auto generation=owner->state_generation(),selection_generation=owner->region_selection_generation();const EditTargetSnapshot target(*owner);
        QDialog dialog(this);dialog.setObjectName("convert-paste-dialog");dialog.setWindowTitle("转换粘贴");auto* form=new QFormLayout(&dialog);
        auto* kind=new QComboBox;kind->setObjectName("convert-paste-kind");kind->addItem("新图层",true);if(!candidates.planes.empty())kind->addItem("新建平面",false);
        auto* family=new QComboBox;family->setObjectName("convert-paste-family");auto populate=[&]{family->clear();const bool layer=kind->currentData().toBool();for(auto f:layer?candidates.layers:candidates.planes)family->addItem(QString::fromUtf8((layer?retas::layer_family_name(f):retas::plane_family_name(f)).data()),f);};populate();connect(kind,&QComboBox::currentIndexChanged,&dialog,[&]{populate();});form->addRow("目标",kind);form->addRow("类型",family);
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()!=QDialog::Accepted||!alive||!view||view->document!=owner||active_canvas()!=view||owner->state_generation()!=generation||owner->region_selection_generation()!=selection_generation||!target.matches(*owner)||native_selection_clipboard().packet!=held_packet)return;
        retas::ConvertPasteOptions options;options.current_plane_only=PreferenceSettings().value("LayerPalette/CurrentPlaneOnly",0).toInt()!=0;options.new_layer=kind->currentData().toBool();options.family=family->currentData().toUInt();
        owner->convert_paste(*packet,options,"转换粘贴",PreferenceSettings().value("PrefInfo/ShrinkSelectOnPaste",0).toInt()?retas::PasteSelection::Content:retas::PasteSelection::SourceFrame,[view,owner](const auto& data,auto floating){if(!view||view->document!=owner)throw std::runtime_error("粘贴目标视图已改变。");view->validate_floating_preview(data,std::move(floating));});
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_PASTE"||id=="EDIT_SELECTPASTE"){
        if(native_selection_clipboard().packet){
            auto packet=native_selection_clipboard().packet;const auto source=native_selection_clipboard().source.lock();
            const QPointer<MainWindow> alive(this);const QPointer<Canvas> view(c);const auto owner=settle_active_edit(c);if(!owner)return;
            packet=prepare_native_paste(std::move(packet),owner->data);
            const auto policy=PreferenceSettings().value("PrefInfo/ShrinkSelectOnPaste",0).toInt()?retas::PasteSelection::Content:retas::PasteSelection::SourceFrame;
            const auto validate=[view,owner](const auto& data,auto floating){if(!view||view->document!=owner)throw std::runtime_error("粘贴目标视图已改变。");view->validate_floating_preview(data,std::move(floating));};
            if(id=="EDIT_SELECTPASTE"){const auto& data=owner->data;if(!data.active_plane())return;retas::FloatingSelection exported;exported.kind=retas::FloatingKind::General;exported.layers=packet->layers;exported.tight_bounds=packet->tight_bounds;exported.capture_frame=packet->capture_frame;owner->paste_targeted_floating(exported,{std::size_t(data.current_layer),std::size_t(data.layers[std::size_t(data.current_layer)].current_plane)},"粘贴到当前平面",policy,validate);}
            else owner->paste_clipboard(*packet,source==owner,"粘贴",policy,validate);
            if(alive)refresh_document_views(owner.get());return;
        }
        if(const auto* typed=dynamic_cast<const SelectionClipboardMimeData*>(QApplication::clipboard()->mimeData());typed&&typed->payload){
            const auto payload=typed->payload;const auto source=typed->source_document.lock();
            const QPointer<MainWindow> alive(this);const QPointer<Canvas> view(c);
            const auto owner=settle_active_edit(c);if(!owner)return;
            if(id=="EDIT_SELECTPASTE"){
                const auto& data=owner->data;if(!data.active_plane())return;owner->paste_targeted_floating(*payload,{std::size_t(data.current_layer),std::size_t(data.layers[data.current_layer].current_plane)},"粘贴到当前平面",[view,owner](const auto& candidate,auto floating){
                    if(!view||view->document!=owner)throw std::runtime_error("粘贴目标视图已改变。");view->validate_floating_preview(candidate,std::move(floating));
                });if(alive)refresh_document_views(owner.get());return;
            }
            owner->paste_foreign_floating(*payload,"粘贴",[view,owner](const retas::DocumentData& data,std::shared_ptr<const retas::FloatingSelection> floating){
                if(!view||view->document!=owner)throw std::runtime_error("粘贴目标视图已改变。");
                view->validate_floating_preview(data,std::move(floating));
            });
            if(alive)refresh_document_views(owner.get());return;
        }
        auto image=QApplication::clipboard()->image();if(image.isNull())return;
        change_active("粘贴",[image](retas::DocumentData& data){
            auto added=retas::make_document(image.width(),image.height(),32,data.base.dpi).layers.front();
            added.common.name=retas::ascii("Pasted");added.planes.front().raster=import_image(image,data.base.dpi);
            data.layers.push_back(std::move(added));select_current_layer(data,int(data.layers.size())-1);
        });return;
    }
    if(id=="CEL_LAYER_NEW"||id=="CEL_LAYER_CONVERT"||id=="CEL_LAYER_MERGE_SAME"||id=="CEL_PLANE_NEW"||id=="CEL_PLANE_CONVERT"||id=="CEL_PLANE_MERGE_SAME"){edit_layer_plane(id);return;}
    if(id=="CEL_LAYER_SETTING"||id=="CEL_PLANE_SETTING"){edit_plane_settings();return;}
    if(id=="LAYER_DUPLICATE"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!owner)return;
        const auto& data=owner->data;const bool duplicate=id=="LAYER_DUPLICATE";
        if(duplicate&&(data.current_layer<0||data.current_layer>=int(data.layers.size())))return;
        auto layer=duplicate?data.layers[data.current_layer]:retas::make_document(data.base.width(),data.base.height(),32,data.base.dpi).layers.front();
        if(duplicate){const auto suffix=retas::encode_cp936("的拷贝");layer.common.name.insert(layer.common.name.end(),suffix.begin(),suffix.end());}
        else {layer.common.name=retas::ascii("Layer "+std::to_string(data.layers.size()+1));layer.planes[0].common.flags[2]=1;}
        owner->insert_layer(duplicate?data.layers.size():std::min(data.layers.size(),data.current_layer<0?std::size_t(0):std::size_t(data.current_layer)+1),std::move(layer),duplicate?"复制图层":"新建图层");
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="CEL_PLANE_PROPERTY"){edit_plane_properties();return;}
    if(id=="CEL_PLANE_DELETE"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!alive||!owner)return;
        if(owner->delete_selected_planes("删除选中平面")&&alive)refresh_document_views(owner.get());return;
    }
    if(id=="CEL_PLANE_COPY"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!alive||!owner)return;
        if(owner->copy_current_plane("复制平面")&&alive)refresh_document_views(owner.get());return;
    }
    if(id=="LAYER_DELETE"||id=="CEL_LAYER_DELETE"||id=="CEL_LAYER_DELETEINVISIBLE"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!alive||!owner)return;
        if(id=="CEL_LAYER_DELETE")owner->delete_selected_layers("删除选中图层");
        else if(id=="CEL_LAYER_DELETEINVISIBLE")owner->delete_invisible_layers("删除隐藏图层");
        else if(owner->data.current_layer>=0)owner->delete_layers({std::size_t(owner->data.current_layer)},"删除当前图层");
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="LAYER_UP"||id=="LAYER_DOWN"){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!owner)return;
        const auto& data=owner->data;const int current=data.current_layer,next=current+(id=="LAYER_UP"?1:-1);
        if(current<0||current>=int(data.layers.size())||next<0||next>=int(data.layers.size()))return;
        std::vector<std::size_t> order(data.layers.size());for(std::size_t i=0;i<order.size();++i)order[i]=i;
        std::swap(order[current],order[next]);owner->order_layers(order,"移动图层");
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="LAYER_RENAME"||id=="CEL_LAYER_PROPERTY"){
        edit_layer_properties(id=="LAYER_RENAME");return;
    }
    if(id=="EDIT_CLEAR"&&c->document->has_floating_selection()){
        const QPointer<MainWindow> alive(this);const auto owner=settle_active_edit(c);if(!owner)return;owner->discard_floating_selection("清除浮动图像");if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_CLEAR"||id=="EDIT_FILL"){
        const QPointer<MainWindow> alive(this);const auto color=id=="EDIT_CLEAR"?retas::Pixel{}:foreground_;
        const auto owner=settle_active_content(c);if(!owner)return;
        const auto* plane=owner->data.active_plane();
        if(!plane||!plane->raster||!plane->raster->can_edit())throw std::runtime_error("无可编辑平面");
        const auto selected=retas::raster_selection(*owner,owner->data.layers.at(std::size_t(owner->data.current_layer)),
            *plane->raster,retas::RasterSelectionSource::BackingSurface);
        owner->transact("填充／清除",[selected,color](retas::DocumentData& d){auto* target=d.active_plane();
            const auto region=retas::Rect{0,0,target->raster->width,target->raster->height};
            const auto before=*target->raster;
            retas::fill_rectangle(*target->raster,region,color,selected);
            if(!target->raster->same_pixels(before))target->pixels_changed=true;
        },retas::HistorySelection::PreserveCurrent);
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="EDIT_CHANGEGRAY"){
        const QPointer<MainWindow> alive(this);const auto color=foreground_;
        const auto owner=settle_active_content(c);
        if(!owner)return;
        if(!retas::can_change_line_color(owner->data))return;
        if(!same_resolution_menu_target(owner->data)){error("菜单选区的不同分辨率映射尚未接入。");return;}
        auto& data=owner->data;const auto& layer=data.layers[std::size_t(data.current_layer)];const auto* plane=data.active_plane();
        const auto source_bounds=menu_selection_bounds(*owner);
        const auto local=retas::raster_local_rect(layer,*plane->raster,source_bounds);
        const auto coverage=menu_selection_mask(*owner);
        auto output=data;const auto result=retas::change_line_color_document(output,color,local,nullptr,{},coverage);
        if(!result.handled){error(QString::fromStdString(result.error));return;}
        if(!result.changed)return;
        auto staged=*owner;staged.data=std::move(output);staged.adopt_current_selection(*owner);staged.adopt_current_runtime(*owner);
        staged.commit(data,"替换线条颜色",retas::HistorySelection::PreserveCurrent);
        static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="INVERT"){
        const QPointer<MainWindow> alive(this);
        const auto owner=settle_active_content(c);if(!owner)return;
        const auto* plane=owner->data.active_plane();
        if(!plane||!plane->raster||!plane->raster->can_edit())throw std::runtime_error("无可编辑平面");
        const auto selected=retas::raster_selection(*owner,owner->data.layers.at(std::size_t(owner->data.current_layer)),*plane->raster);
        auto mapped=*plane->raster;
        retas::map_pixels(mapped,[](retas::Pixel color){color.r=65535-color.r;color.g=65535-color.g;color.b=65535-color.b;return color;},selected);
        if(mapped.same_pixels(*plane->raster))return;
        owner->transact("颜色反相",[mapped=std::move(mapped)](retas::DocumentData& d) mutable {
            auto* target=d.active_plane();target->raster=std::move(mapped);target->pixels_changed=true;
        },retas::HistorySelection::PreserveCurrent);
        if(alive)refresh_document_views(owner.get());return;
    }
    if(id=="MIRROR_H"||id=="MIRROR_V"||id=="ROTATE_RIGHT"||id=="ROTATE_LEFT"){
        auto transformed=change_active("画稿变换",[id](retas::DocumentData& d){
            int turns=id=="ROTATE_RIGHT"?1:(id=="ROTATE_LEFT"?3:0);
            for(auto& l:d.layers)for(auto& p:l.planes){
                if(!p.raster||!p.raster->can_edit())throw std::runtime_error("此图层的变换尚不可用");
                p.raster=retas::transform_raster(*p.raster,turns,id=="MIRROR_H",id=="MIRROR_V");p.common.width=p.raster->width;p.common.height=p.raster->height;p.pixels_changed=true;
            }
            if(turns){std::swap(d.base.lengths[0],d.base.lengths[1]);std::swap(d.base.lengths[4],d.base.lengths[5]);for(auto& l:d.layers)std::swap(l.common.width,l.common.height);}
        },retas::HistorySelection::PreserveCurrent);if(transformed)transformed->fit();return;
    }
}
void MainWindow::apply_close_fill_command(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(active_canvas());
    const auto owner=settle_active_content(target);
    if(!alive||!target||!owner||!close_fill_menu_target(*owner))return;
    const auto& layer=owner->data.layers[std::size_t(owner->data.current_layer)];
    const auto& plane=*owner->data.active_plane();
    const int width=plane.raster?plane.raster->width:layer.common.width;
    const int height=plane.raster?plane.raster->height:layer.common.height;
    if(width<=0||height<=0||std::uint64_t(width)*height>retas::capacity::pixels)
        throw std::invalid_argument("封闭填充范围超出支持的资源限制。");
    auto selected=owner->region_selection;
    const auto carrier=retas::selection_carrier_size(selected,owner->data.base.width(),owner->data.base.height());
    if(selected.mask&&selected.state==retas::SelectionLayerState::Rectangle)selected.state=retas::SelectionLayerState::Mask;
    const auto coverage=retas::project_selection(selected,{layer.common.x,layer.common.y},width,height);
    if(!coverage||!coverage->has_materialized_mask())throw std::invalid_argument("封闭填充需要可读的选区掩模。");
    //670450 intersects the stored selection bounds with the current owner,
    // then passes the actual selection surface and the independent state2 bit.
    const auto source=owner->region_selection.document_bounds();
    const auto left=std::clamp<std::int64_t>(std::int64_t(source.x)-layer.common.x,0,std::min(width,layer.common.width));
    const auto top=std::clamp<std::int64_t>(std::int64_t(source.y)-layer.common.y,0,std::min(height,layer.common.height));
    const auto right=std::clamp<std::int64_t>(std::int64_t(source.x)+std::max(0,source.width)-layer.common.x,left,std::min(width,layer.common.width));
    const auto bottom=std::clamp<std::int64_t>(std::int64_t(source.y)+std::max(0,source.height)-layer.common.y,top,std::min(height,layer.common.height));
    if(left==right||top==bottom)return;
    const retas::Rect bounds{int(left),int(top),int(right-left),int(bottom-top)};
    retas::BinaryMask request(width,height);
    // Preserve the physical bitmap outside its logical bounds too. The native
    // solver probes an inflated work rectangle and its neighbor bits.
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        const auto sx=std::int64_t(x)+layer.common.x-selected.origin[0],sy=std::int64_t(y)+layer.common.y-selected.origin[1];
        if(sx<0||sy<0||sx>=carrier[0]||sy>=carrier[1])continue;
        if(selected.mask?selected.mask->test(int(sx),int(sy)):selected.bounds.contains(int(sx),int(sy)))request.set(x,y);
    }
    auto staged=*owner;
    const auto settings=fill_options_->settings().close_fill;
    const auto color=foreground_;
    const bool rectangle=owner->region_selection.state==retas::SelectionLayerState::Rectangle;
    const auto result=plane.raster?retas::close_fill_document(staged.data,request,bounds,color,settings):
        retas::close_fill_vector_document(staged.data,request,bounds,color,settings,{}, {},rectangle);
    if(!result.handled)throw std::runtime_error(result.error);
    if(result.cancelled||(!result.changed&&!result.storage_changed&&!result.performed))return;
    staged.adopt_current_selection(*owner);staged.adopt_current_runtime(*owner);
    staged.commit(owner->data,"封闭填充",retas::HistorySelection::PreserveCurrent);
    static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
    if(alive)refresh_document_views(owner.get());
}
void MainWindow::apply_line_edit_command(bool joint_line){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(active_canvas());
    const auto owner=settle_active_content(target);if(!alive||!target||!owner)return;
    const auto joint=joint_line_options_?joint_line_options_->settings():retas::JointLineSettings{};
    const auto volume=line_volume_options_?line_volume_options_->settings():retas::LineVolumeSettings{};
    if(joint_line?(!joint_line_options_||!retas::can_apply_joint_line(owner->data,joint,retas::LineEditCaller::Menu))
                 :(!line_volume_options_||!retas::can_apply_line_volume(owner->data,volume,retas::LineEditCaller::Menu)))return;
    const auto bounds=line_edit_bounds(owner->data,menu_selection_bounds(*owner),joint_line);
    // Do not inflate an already empty intersection into a runnable JINT ROI.
    if(bounds.width<=0||bounds.height<=0)return;
    auto output=owner->data;const bool metric=fill_options_->settings().use_mm_for_tools!=0;
    const auto coverage=menu_selection_mask(*owner);
    bool performed{},storage_changed{},record_history{};std::string failure;
    if(joint_line){
        const auto result=retas::apply_joint_line(output,joint,metric,bounds,nullptr,{},{},retas::LineEditCaller::Menu,coverage);
        performed=result.performed;storage_changed=result.storage_changed;
        // Paint/Select Region cutting can change topology while the native BOOL is
        // false. Its converter damage, independently of BOOL, owns history.
        const auto family=owner->data.layers.at(std::size_t(owner->data.current_layer)).family;
        record_history=(performed||((family==0x21200000||family==0x20800000)&&storage_changed))
            &&result.dirty.width>0&&result.dirty.height>0;
        if(!result.handled)failure=result.error;
    }else{
        const auto result=retas::apply_line_volume(output,volume,metric,bounds,nullptr,{},{},retas::LineEditCaller::Menu,coverage);
        performed=result.performed;record_history=performed;if(!result.handled)failure=result.error;
    }
    if(!failure.empty()){error(QString::fromStdString(failure));return;}
    if(!performed&&!storage_changed)return;
    if(record_history)owner->transact(joint_line?"接线":"调整线宽",[&](auto& data){data=std::move(output);},retas::HistorySelection::PreserveCurrent);
    else owner->publish_prepared_without_history(std::move(output),owner->state_generation());
    if(alive)refresh_document_views(owner.get());
}
void MainWindow::apply_airbrush_effect_command(){
    const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(active_canvas());
    const auto owner=settle_active_content(target);
    if(!alive||!target||!owner||!retas::can_apply_airbrush_effect(owner->data))return;
    const auto generation=owner->state_generation();const EditTargetSnapshot captured_target(*owner);
    const bool metric=fill_options_->settings().use_mm_for_tools!=0;
    PreferenceSettings preferences;preferences.beginGroup("Tool/AirBrushEffectTool");
    retas::AirbrushEffectSettings settings;
    settings.effect_size_mm=preferences.value("EffectSizeMm",settings.effect_size_mm).toDouble();
    settings.effect_size_px=preferences.value("EffectSizePx",settings.effect_size_px).toInt();
    QPointer<QDialog> dialog=new QDialog(this);dialog->setWindowTitle("柔化边缘");
    dialog->setObjectName("airbrush-effect-settings");
    auto* layout=new QFormLayout(dialog);
    auto* mm=new QDoubleSpinBox(dialog);mm->setRange(0.1,20.0);mm->setSingleStep(0.1);mm->setDecimals(1);
    mm->setValue(std::isfinite(settings.effect_size_mm)?settings.effect_size_mm:1.0);mm->setSuffix(" mm");mm->setEnabled(metric);
    auto* px=new QSpinBox(dialog);px->setRange(1,200);px->setValue(settings.effect_size_px);px->setSuffix(" px");px->setEnabled(!metric);
    layout->addRow("毫米半径",mm);layout->addRow("像素半径",px);
    bool mm_edited{},px_edited{};
    connect(mm,&QDoubleSpinBox::valueChanged,dialog,[&]{mm_edited=true;});
    connect(px,&QSpinBox::valueChanged,dialog,[&]{px_edited=true;});
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);layout->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    const auto accepted=dialog->exec();if(!dialog)return;
    if(accepted==QDialog::Accepted){if(mm_edited)settings.effect_size_mm=mm->value();if(px_edited)settings.effect_size_px=px->value();}
    delete dialog.data();
    if(accepted!=QDialog::Accepted||!alive||!target||active_canvas()!=target||target->document!=owner||owner->state_generation()!=generation
        ||!captured_target.matches(*owner)||!document_views_ready(owner.get())||metric!=(fill_options_->settings().use_mm_for_tools!=0)
        ||!retas::can_apply_airbrush_effect(owner->data))return;
    const auto bounds=line_edit_bounds(owner->data,menu_selection_bounds(*owner),false);
    std::optional<retas::RasterSelection> coverage;
    if(owner->region_selection.active()){
        const auto& layer=owner->data.layers.at(std::size_t(owner->data.current_layer));
        coverage=retas::project_selection(owner->region_selection,{layer.common.x,layer.common.y},
            std::numeric_limits<int>::max(),std::numeric_limits<int>::max());
    }
    auto output=owner->data;
    const auto result=retas::apply_airbrush_effect(output,settings,metric,bounds,coverage);
    if(!result.handled){error(QString::fromStdString(result.error));return;}
    if(result.cancelled)return;
    if(result.performed){
        auto staged=*owner;staged.data=std::move(output);staged.adopt_current_selection(*owner);staged.adopt_current_runtime(*owner);
        staged.commit(owner->data,"柔化边缘",retas::HistorySelection::PreserveCurrent);
        static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
    }
    preferences.setValue("EffectSizeMm",settings.effect_size_mm);preferences.setValue("EffectSizePx",settings.effect_size_px);
    if(alive&&result.performed)refresh_document_views(owner.get());
}
void MainWindow::show_color_replace(){
    if(!color_replace_){
        color_replace_=new ColorReplaceDialog(this);
        color_replace_->current_color=[this]{return foreground_;};
        color_replace_->apply=[this](bool all){apply_color_replace(all);};
        color_replace_->apply_sequence=[this]{apply_sequence_color_replace();};
    }
    color_replace_->show();color_replace_->raise();color_replace_->activateWindow();
}
void MainWindow::apply_color_replace(bool all_documents){
    const QPointer<MainWindow> alive(this);const QPointer<ColorReplaceDialog> controls(color_replace_);
    if(!controls)return;
    bool committed=false;
    try{
        struct Target {QPointer<Canvas> canvas;std::shared_ptr<retas::Document> document;std::uint64_t generation;};
        std::vector<Target> targets;
        std::vector<std::shared_ptr<retas::Document>> owners;
        std::set<retas::Document*> seen;
        struct Entry {QPointer<Canvas> canvas;std::shared_ptr<retas::Document> owner;};
        std::vector<Entry> inventory;const QPointer<Canvas> initial_active(active_canvas());
        for(auto* canvas:canvases())if((all_documents||canvas==initial_active)&&seen.insert(canvas->document.get()).second)
            inventory.push_back({canvas,canvas->document});
        const auto inventory_valid=[&]{
            return std::all_of(inventory.begin(),inventory.end(),[](const auto& entry){return entry.canvas&&entry.canvas->document==entry.owner;});
        };
        for(const auto& entry:inventory){
            const auto canvas=entry.canvas;const auto owner=entry.owner;
            if(!inventory_valid()){controls->set_status("画稿在结算过程中已改变或关闭，替换未提交。");return;}
            const bool settled=settle_document_content(owner);
            if(!alive||!controls)return;
            if(!settled||!inventory_valid()||!document_views_ready(owner.get())){
                controls->set_status("画稿或手势在结算过程中已改变，替换未提交。");return;
            }
            targets.push_back({canvas,owner,owner->state_generation()});
            owners.push_back(owner);
        }
        if(targets.empty()){color_replace_->set_status("请先打开需要替换的画稿。");return;}
        const auto rules=color_replace_->rules();std::stop_source stop;
        QPointer<QProgressDialog> progress(new QProgressDialog("正在替换颜色…","取消",0,0,controls));
        const auto close_progress=qScopeGuard([&]{if(progress)delete progress.data();});
        progress->setWindowModality(Qt::ApplicationModal);progress->setMinimumDuration(0);progress->setAutoClose(false);
        connect(progress,&QProgressDialog::canceled,progress,[&]{stop.request_stop();});
        retas::ColorReplaceTransaction transaction(owners,rules,"颜色批量替换",stop.get_token());
        auto job=std::async(std::launch::async,[transaction=std::move(transaction),token=stop.get_token()]() mutable {
            try{transaction.execute(token);}catch(...){if(!token.stop_requested())throw;}
            return std::move(transaction);
        });
        QTimer poll;poll.setInterval(20);
        connect(&poll,&QTimer::timeout,progress,[&]{
            if(progress&&job.wait_for(std::chrono::seconds(0))==std::future_status::ready)progress->accept();
        });
        poll.start();if(progress->exec()!=QDialog::Accepted)stop.request_stop();
        auto completed=job.get();
        if(!alive||!controls)return;
        if(stop.stop_requested()){color_replace_->set_status("已取消，画稿未发生替换。");return;}
        for(const auto& target:targets){
            if(!target.canvas||target.canvas->document!=target.document||target.document->state_generation()!=target.generation
                ||!document_views_ready(target.document.get())){
                color_replace_->set_status("画稿在处理中已改变或关闭，替换未提交。");return;
            }
        }
        std::uint64_t pixels=0;int documents=0;
        completed.publish(stop.get_token());const auto results=completed.results();
        for(const auto& result:results){
            if(!result.modified())continue;
            pixels+=result.changed_pixels;++documents;
        }
        committed=true;
        for(std::size_t i=0;i<results.size();++i)if(results[i].modified()){
            rendered_generations_[targets[i].document.get()]=targets[i].document->state_generation();
            refresh_document_views(targets[i].document.get());
            if(!alive||!controls)return;
        }
        color_replace_->set_status(QString("已替换 %1 个画稿中的 %2 个像素；可在各画稿中撤销。").arg(documents).arg(pixels));
    }catch(const std::exception& e){
        if(!alive||!controls)return;
        color_replace_->set_status(committed?"替换已提交，但画布刷新失败；可以撤销。":"替换未提交。");error(QString::fromUtf8(e.what()));
    }
}
QString MainWindow::run_sequence(const QString& label,const std::function<SequenceChange(retas::DocumentData&,std::stop_token)>& transform,retas::HistorySelection selection){
    if(sequence_running_)return "序列处理正在进行。";
    const QPointer<MainWindow> alive(this);sequence_running_=true;
    const auto running=qScopeGuard([alive]{if(alive)alive->sequence_running_=false;});
    const auto paths=sequence_->paths();std::stop_source stop;
    QPointer<QProgressDialog> progress(new QProgressDialog(label,"取消",0,paths.size(),this));
    const auto close_progress=qScopeGuard([&]{if(progress)delete progress.data();});
    progress->setObjectName("sequence-progress");progress->setWindowModality(Qt::ApplicationModal);
    progress->setMinimumDuration(0);progress->setAutoClose(false);progress->setAutoReset(false);
    connect(progress,&QProgressDialog::canceled,progress,[&]{stop.request_stop();});
    // Keep dispatching events until I/O has finished even after Cancel. A writer
    // cannot be interrupted midway through its atomic replacement.
    const auto wait=[&](auto& job){
        QEventLoop loop;QTimer poll;poll.setInterval(10);
        connect(&poll,&QTimer::timeout,&loop,[&]{
            if(!progress||progress->wasCanceled())stop.request_stop();
            if(job.wait_for(std::chrono::seconds(0))==std::future_status::ready)loop.quit();
        });poll.start();loop.exec();
    };
    int completed=0,saved=0;std::uint64_t pixels=0;QString failure;
    progress->show();
    try{for(const auto& path:paths){
        progress->setLabelText(label+"\n"+QFileInfo(path).fileName());progress->setValue(completed);
        if(!alive||!progress)return "序列处理已停止：窗口已关闭。";
        if(!progress||progress->wasCanceled())stop.request_stop();if(stop.stop_requested())break;
        QPointer<Canvas> live;const auto identity=path_identity(path);
        for(auto* candidate:canvases()){
            const auto state=file_states_.constFind(candidate->document.get());
            if(state!=file_states_.cend()&&path_identity(state->sequence_path)==identity){live=candidate;break;}
        }
        const auto document=live?live->document:std::shared_ptr<retas::Document>{};
        const bool settled=!document||settle_document_content(document);
        if(!alive||!progress)return "序列处理已停止：窗口已关闭。";
        if(!settled||(document&&(!live||live->document!=document||!document_views_ready(document.get()))))
            throw std::runtime_error("当前帧或手势在结算过程中已改变，未保存该帧。");
        const auto generation=document?document->state_generation():0;
        struct Prepared {retas::Document document;DocumentFileState file;SequenceChange change;};
        std::optional<retas::Document> snapshot;if(document)snapshot=*document;
        auto file=document?file_states_.value(document.get()):DocumentFileState{};
        auto prepare=std::async(std::launch::async,[snapshot=std::move(snapshot),file,path,transform,token=stop.get_token(),label,selection]() mutable {
            if(!snapshot){auto loaded=load_document_file(path);initialize_loaded_selection(loaded.data);snapshot.emplace(std::move(loaded.data));file=std::move(loaded.file);}
            auto before=snapshot->data;const auto change=transform(snapshot->data,token);
            if(change.modified&&!change.cancelled)snapshot->commit(std::move(before),label.toStdString(),selection);
            return Prepared{std::move(*snapshot),std::move(file),change};
        });
        progress->setLabelText(label+"\n"+QFileInfo(path).fileName()+"\n正在处理…");
        wait(prepare);auto item=prepare.get();
        if(!alive||!progress)return "序列处理已停止：窗口已关闭。";
        if(stop.stop_requested()||item.change.cancelled){stop.request_stop();break;}
        const auto valid=[&]{return !document||(live&&live->document==document&&document->state_generation()==generation&&document_views_ready(document.get()));};
        if(!valid())throw std::runtime_error("当前帧在处理中已改变或关闭，未保存该帧。");
        if(item.change.modified){
            if(document&&selection==retas::HistorySelection::PreserveCurrent)item.document.adopt_current_selection(*document);
            progress->setLabelText(label+"\n"+QFileInfo(path).fileName()+"\n正在保存…");
            auto writer=std::async(std::launch::async,[item=std::move(item),path]() mutable {
                save_document_file(item.document,item.file,path);return std::move(item);
            });
            wait(writer);item=writer.get();++saved;pixels+=item.change.pixels;
            if(!alive||!progress)return "当前帧已保存；窗口关闭，序列已停止。";
            if(!valid())throw std::runtime_error("当前帧已保存，但其打开的视图随后改变或关闭；保留视图的新修改，序列已停止。");
            if(document){
                if(selection==retas::HistorySelection::PreserveCurrent)item.document.adopt_current_selection(*document);
                // The writer has committed: retain the latest live runtime
                // using two adjacent noexcept swaps, with no allocation or
                // callback between runtime transfer and document publication.
                item.document.swap_runtime(*document);
                static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*document,item.document);
                file_states_[document.get()]=std::move(item.file);refresh_document_views(document.get());
                if(!alive||!progress)return "当前帧已保存；窗口关闭，序列已停止。";
            }
            sequence_->update_dirty(path,false);
        }
        ++completed;
        if(stop.stop_requested())break;
    }}catch(const std::exception& e){failure=QString::fromUtf8(e.what());}
    if(progress)progress->hide();
    const auto summary=QString("已处理 %1/%2 帧，保存 %3 帧，改变 %4 个像素；已保存帧保持有效。").arg(completed).arg(paths.size()).arg(saved).arg(pixels);
    if(!failure.isEmpty())return "序列处理停止："+failure+"\n"+summary;
    return (stop.stop_requested()?QString("已取消。 "):QString())+summary;
}
void MainWindow::apply_sequence_color_replace(){
    if(!color_replace_||sequence_->paths().isEmpty()){if(color_replace_)color_replace_->set_status("请先在胶片面板打开序列文件夹。");return;}
    const auto rules=color_replace_->rules();
    const QPointer<ColorReplaceDialog> controls(color_replace_);
    const auto result=run_sequence("颜色序列替换",[rules](retas::DocumentData& data,std::stop_token stop){
        const auto result=retas::replace_colors(data,rules,stop);
        return SequenceChange{result.modified(),result.cancelled,result.changed_pixels};
    },retas::HistorySelection::PreserveCurrent);
    if(controls)controls->set_status(result);
}
void MainWindow::apply_plane_split(bool all_sequence){
    if(!plane_split_)return;const auto requested=plane_split_->settings();
    const QPointer<MainWindow> alive(this);const QPointer<PlaneSplitDialog> controls(plane_split_);
    const auto transform=[requested](retas::DocumentData& candidate,std::stop_token stop={}){
        retas::PlaneSplitResult combined;
        bool prepared_flat=false;
        const bool ordinary_flat=candidate.current_layer>=0&&candidate.current_layer<int(candidate.layers.size())&&
            candidate.layers[std::size_t(candidate.current_layer)].family==0x10000100&&
            candidate.layers[std::size_t(candidate.current_layer)].planes.size()==1&&
            candidate.layers[std::size_t(candidate.current_layer)].planes.front().family==0x10000001&&
            candidate.layers[std::size_t(candidate.current_layer)].planes.front().raster.has_value();
        if(requested.target!=retas::PlaneSplitTarget::MaskCurrent&&ordinary_flat){
            auto prepared=retas::prepare_binary_color_layer(candidate,stop);
            if(!prepared.handled||prepared.cancelled||!prepared.error.empty())return prepared;
            prepared_flat=prepared.topology_changed;combined=prepared;
        }
        auto effective=requested;
        if(prepared_flat&&requested.target==retas::PlaneSplitTarget::Color){
            effective.target=retas::PlaneSplitTarget::MainLine;effective.other_colors=requested.other_colors?0:1;
        }
        auto split=retas::split_document(candidate,effective,stop);
        if(!split.handled||split.cancelled||!split.error.empty())return split;
        combined.changed=combined.changed||split.changed;combined.topology_changed=combined.topology_changed||split.topology_changed;
        combined.moved_pixels+=split.moved_pixels;combined.cleared_pixels+=split.cleared_pixels;combined.recolored_pixels+=split.recolored_pixels;
        return combined;
    };
    if(!all_sequence){
        const QPointer<Canvas> canvas(active_canvas());if(!canvas){controls->set_status("请先打开需要分离的画稿。");return;}
        const auto owner=settle_active_content(canvas);if(!alive||!controls||!owner)return;
        auto candidate=owner->data;const auto result=transform(candidate);
        if(!result.handled||!result.error.empty()){plane_split_->set_status(QString::fromStdString(result.error.empty()?"当前画稿不支持分离。":result.error));return;}
        if(result.cancelled){plane_split_->set_status("已取消，画稿未改变。");return;}
        if(!result.modified()){plane_split_->set_status("没有符合当前规则的线色，画稿未改变。");return;}
        owner->transact("主线／彩色线分离",[&](retas::DocumentData& data){data=std::move(candidate);});canvas->refresh();
        if(controls)controls->set_status(QString("已移动 %1 个像素；可撤销。").arg(result.moved_pixels));return;
    }

    const auto paths=sequence_->paths();if(paths.isEmpty()){plane_split_->set_status("请先在胶片面板打开序列文件夹。");return;}
    const auto result=run_sequence("主线／彩色线序列分离",[transform](retas::DocumentData& data,std::stop_token stop){
        const auto result=transform(data,stop);
        if(!result.handled||!result.error.empty())throw std::runtime_error(result.error.empty()?"序列中存在不支持分离的画稿":result.error);
        return SequenceChange{result.modified(),result.cancelled,result.moved_pixels+result.cleared_pixels+result.recolored_pixels};
    });
    if(controls)controls->set_status(result);
}
void MainWindow::open_sequence(const QString& directory){
    if(directory.isEmpty())return;show_panel("WINDOW_BROWSER");sequence_->open_directory(directory);
}
void MainWindow::open_sequence_document(const QString& path){
    const auto identity=path_identity(path);
    for(auto* canvas:canvases()){
        const auto state=file_states_.find(canvas->document.get());if(state==file_states_.end()||path_identity(state->sequence_path)!=identity)continue;
        if(auto* host=host_for(canvas);host&&host->property("detached").toBool()){host->show();host->raise();host->activateWindow();activate_view(canvas);}else if(host)select_document_view(host);
        reference_->auto_load_previous_for(path);return;
    }
    if(auto* canvas=open_file_document(path))file_states_[canvas->document.get()].sequence_path=QFileInfo(path).absoluteFilePath();update_context();
}
void MainWindow::apply_filter_command(const QString& command_name){
    const auto numeric=retas::command_id(command_name.toStdString());
    if(!numeric)return;
    const QPointer<MainWindow> alive(this);QPointer<Canvas> canvas=active_canvas();
    auto* chart=canvas?nullptr:command_chart("CHART_VIEW_LARGE");retas::FilterKind kind;retas::FilterSettings settings;
    const auto settle_canvas=[&]{
        if(!canvas)return true;
        const auto owner=settle_active_content(canvas);
        return alive&&canvas&&owner&&canvas->document==owner&&active_canvas()==canvas;
    };
    const auto command=static_cast<retas::FilterCommand>(numeric);
    if(command==retas::FilterCommand::Reexecute){
        if(!filter_state_->repeat)return;kind=*filter_state_->repeat;settings=filter_state_->settings[kind];
    }else{
        const auto mapped=retas::filter_kind_for_command(command);if(!mapped)return;kind=*mapped;
        auto [entry,inserted]=filter_state_->settings.try_emplace(kind,retas::default_filter_settings(kind));settings=entry->second;
    }
    const auto retain_settings=[this,kind,alive](retas::FilterSettings accepted){
        filter_state_->settings[kind]=accepted;
        std::optional<bool> use_millimeters;
        if(const auto* value=std::get_if<retas::GaussianBlurSettings>(&accepted))use_millimeters=value->use_millimeters;
        else if(const auto* value=std::get_if<retas::DustSettings>(&accepted))use_millimeters=value->use_millimeters;
        if(use_millimeters){
            if(auto found=filter_state_->settings.find(retas::FilterKind::GaussianBlur);found!=filter_state_->settings.end())if(auto* value=std::get_if<retas::GaussianBlurSettings>(&found->second))value->use_millimeters=*use_millimeters;
            if(auto found=filter_state_->settings.find(retas::FilterKind::Dust);found!=filter_state_->settings.end())if(auto* value=std::get_if<retas::DustSettings>(&found->second))value->use_millimeters=*use_millimeters;
            auto fill=fill_options_->settings();fill.use_mm_for_tools=*use_millimeters;fill_options_->set_settings(fill);if(!publish_fill_settings())return false;
            line_color_options_->set_use_mm(*use_millimeters);
            if(line_volume_options_)line_volume_options_->set_use_mm(*use_millimeters);
            if(joint_line_options_)joint_line_options_->set_use_mm(*use_millimeters);
            blur_tool_options_->set_use_mm(*use_millimeters);dust_tool_options_->set_use_mm(*use_millimeters);
            if(!alive)return false;
            if(const auto provider=eraser_options_){provider->set_use_mm(*use_millimeters);if(!alive||!provider)return false;}
            if(const auto provider=select_trace_options_){provider->set_use_mm(*use_millimeters);if(!alive||!provider)return false;}
            if(const auto provider=raster_stroke_options_){provider->set_use_mm(*use_millimeters);if(!alive||!provider)return false;}
            if(const auto provider=select_wand_options_){provider->set_metric(*use_millimeters);if(!alive||!provider)return false;}
            for(auto* view:canvases())view->select_wand_metric=*use_millimeters;
        }
        save_filter_settings(kind,accepted);
        return true;
    };

    if(retas::is_interactive_command(command)){
        if(!settle_canvas())return;
        const bool canvas_target=canvas&&raster_filter_target(canvas->document->data,kind)
            &&(!document_filter_driver(kind)||retas::document_filter_executes_on_layer(kind,
                canvas->document->data.layers[std::size_t(canvas->document->data.current_layer)].family));
        QPointer<Canvas> guarded=canvas;const auto document=canvas?canvas->document:std::shared_ptr<retas::Document>{};
        const auto generation=document?document->state_generation():0;
        const auto selection=canvas?filter_menu_bounds(*document,kind):std::optional<retas::Rect>{};
        const auto selection_state=document?document->region_selection:retas::RegionSelection{};
        const auto selection_generation=document?document->region_selection_generation():0;
        const auto coverage=[&]()->std::optional<retas::RasterSelection>{
            if(!canvas_target)return {};
            if(!document_filter_driver(kind))return menu_selection_mask(*document);
            // This projection serves only the sampled visual preview. Full
            // Filter preparation reads the capture's actual carrier and DPI.
            const auto& owner=document->data.layers[std::size_t(document->data.current_layer)];
            return retas::project_selection(selection_state,{owner.common.x,owner.common.y},
                std::numeric_limits<int>::max(),std::numeric_limits<int>::max());
        }();
        const auto edit_targets=[](const retas::DocumentData& data){
            std::vector<int> target{data.current_layer};
            for(const auto& layer:data.layers)target.push_back(layer.current_plane);
            return target;
        };
        const auto targets=document?edit_targets(document->data):std::vector<int>{};
        QPointer<ColorChartEditor> guarded_chart=chart;const auto chart_document=chart?chart->document():std::shared_ptr<retas::ColorChartDocument>{};
        const auto chart_generation=chart_document?chart_document->state_generation():0;
        std::optional<retas::DocumentData> chart_preview;
        if(chart_document&&chart_setup_target(kind)){
            // Preview a visible grid from the immutable Chart records. The real
            // Chart, selection, dirty state and history remain untouched on Cancel.
            chart_preview=retas::make_document(128,256,64);
            auto& raster=*chart_preview->active_plane()->raster;
            for(std::size_t i=0;i<retas::color_chart_items_per_page;++i){
                auto color=chart_document->data.at({chart->page(),i}).color;
                if(color==retas::Pixel{65535,65535,65535,65535})continue;
                color.a=65535;
                for(int y=0;y<16;++y)for(int x=0;x<16;++x)raster.set_pixel(int(i%8)*16+x,int(i/8)*16+y,color);
            }
        }
        std::shared_ptr<retas::FilterPreview> filter_preview;
        if(canvas_target&&document_filter_driver(kind)){
            try{filter_preview=std::make_shared<retas::FilterPreview>(document->capture_filter_preview(kind));}
            catch(const std::exception& failure){error(QString::fromUtf8(failure.what()));return;}
        }
        QPointer<FilterDialog> dialog=new FilterDialog(canvas_target?&document->data:chart_preview?&*chart_preview:nullptr,kind,settings,this,selection,coverage,filter_preview);
        const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
        const auto outcome=dialog->exec();
        if(!alive||!dialog||outcome!=QDialog::Accepted)return;
        if(chart_document){
            if(!chart_setup_target(kind)){if(!retain_settings(dialog->settings()))return;return;}
            if(!guarded_chart||guarded_chart->document()!=chart_document||chart_document->state_generation()!=chart_generation){if(!retain_settings(dialog->settings()))return;statusBar()->showMessage("色指定表在滤镜对话框中已改变，结果未提交。",5000);return;}
            QString failure;
            if(!apply_chart_filter(guarded_chart,kind,dialog->settings(),&failure)){if(!failure.isEmpty()){error(failure);return;}if(!retain_settings(dialog->settings()))return;statusBar()->showMessage("滤镜没有改变当前色指定表。",3000);return;}
            if(!retain_settings(dialog->settings()))return;
            filter_state_->repeat=kind;update_context();return;
        }
        if(!document||!canvas_target){if(!retain_settings(dialog->settings()))return;return;}
        if(dialog->result().rejected()){error(QString::fromStdString(dialog->result().error));return;}
        if(!document_filter_driver(kind)&&(!retain_settings(dialog->settings())||!dialog))return;
        if(!guarded||guarded->document!=document||document->state_generation()!=generation){statusBar()->showMessage("画稿在滤镜对话框中已改变，结果未提交。",5000);return;}
        if(edit_targets(document->data)!=targets||!raster_filter_target(document->data,kind)){
            statusBar()->showMessage("编辑目标在滤镜对话框中已改变，结果未提交。",5000);return;
        }
        {
            const bool same=document->region_selection==selection_state&&document->region_selection_generation()==selection_generation;
            if(!same){statusBar()->showMessage("选区在滤镜对话框中已改变，结果未提交。",5000);return;}
        }
        if(document_filter_driver(kind)){
            const auto prepared=dialog->accepted_filter_preview();if(!prepared)return;
            const auto result=document->commit_filter_preview(*prepared,{},command_name.toStdString());
            if(!alive||!guarded||guarded->document!=document)return;
            if(result.rejected()){error(QString::fromStdString(result.error));return;}
            if(result.cancelled())return;
            if((result.applied()||result.status==retas::DustFilterStatus::Skipped)&&!retain_settings(dialog->settings()))return;
            if(!alive||!guarded||guarded->document!=document)return;
            if(result.applied())filter_state_->repeat=kind;
            refresh_document_views(document.get());return;
        }
        if(!dialog->result().modified()||!dialog->accepted_output()){statusBar()->showMessage("滤镜没有改变当前画稿。",3000);return;}
        document->transact(command_name.toStdString(),[&](retas::DocumentData& data){data=*dialog->accepted_output();},retas::HistorySelection::PreserveCurrent);
        filter_state_->repeat=kind;refresh_document_views(document.get());return;
    }

    if(chart){
        if(!chart_filter_target(kind))return;
        QString failure;
        if(!apply_chart_filter(chart,kind,settings,&failure)){if(!failure.isEmpty())error(failure);else statusBar()->showMessage("滤镜没有改变当前色指定表。",3000);return;}
        filter_state_->repeat=kind;update_context();return;
    }
    if(!canvas||!settle_canvas())return;
    if(!raster_filter_target(canvas->document->data,kind))return;
    if(document_filter_driver(kind)){
        const auto owner=canvas->document;
        if(!retas::document_filter_executes_on_layer(kind,owner->data.layers[std::size_t(owner->data.current_layer)].family))return;
        const auto result=kind==retas::FilterKind::Dust?owner->apply_dust_filter(std::get<retas::DustSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::GaussianBlur?owner->apply_gaussian_filter(std::get<retas::GaussianBlurSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::Contrast?owner->apply_contrast_filter(std::get<retas::ContrastSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::Level?owner->apply_level_filter(std::get<retas::LevelSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::ToneCurve?owner->apply_tone_curve_filter(std::get<retas::ToneCurveSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::AutoContrast?owner->apply_auto_contrast_filter({},command_name.toStdString())
            :kind==retas::FilterKind::Hsv?owner->apply_hsv_filter(std::get<retas::HsvSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::ColorBalance?owner->apply_color_balance_filter(std::get<retas::ColorBalanceSettings>(settings),{},command_name.toStdString())
            :kind==retas::FilterKind::UnsharpMask?owner->apply_unsharp_filter(std::get<retas::UnsharpMaskSettings>(settings),{},command_name.toStdString())
            :owner->apply_fixed_convolution_filter(kind,{},command_name.toStdString());
        if(!alive||!canvas||canvas->document!=owner)return;
        if(result.rejected()){error(QString::fromStdString(result.error));return;}
        if(result.cancelled())return;
        if(result.applied()){filter_state_->repeat=kind;refresh_document_views(owner.get());}
        return;
    }
    auto before=canvas->document->data;auto output=before;
    const auto selection=filter_menu_bounds(*canvas->document,kind);
    const auto result=retas::apply_filter_region(output,kind,settings,selection,{},menu_selection_mask(*canvas->document));
    if(result.rejected()){error(QString::fromStdString(result.error));return;}
    if(result.cancelled()||!result.modified()){statusBar()->showMessage("滤镜没有改变当前画稿。",3000);return;}
    canvas->document->transact(command_name.toStdString(),[&](retas::DocumentData& data){data=std::move(output);},retas::HistorySelection::PreserveCurrent);
    filter_state_->repeat=kind;refresh_document_views(canvas->document.get());
}
void MainWindow::schedule_dock_tabs(){
    if(dock_tabs_pending_)return;dock_tabs_pending_=true;
    QTimer::singleShot(0,this,[this]{dock_tabs_pending_=false;configure_dock_tabs();});
}
void MainWindow::configure_dock_tabs(){
    for(auto* bar:findChildren<QTabBar*>(QString{},Qt::FindDirectChildrenOnly)){
        if(bar->objectName()!="workspace-dock-tabs"){
            bar->setObjectName("workspace-dock-tabs");bar->setExpanding(false);bar->setElideMode(Qt::ElideRight);bar->setUsesScrollButtons(true);
            bar->setMinimumHeight(30);
            bar->setStyleSheet("QTabBar::tab { min-width: 60px; min-height: 22px; padding: 3px 8px; } QTabBar::tab:selected { border-bottom: 2px solid palette(highlight); }");
        }
        bar->setMovable(!panels_locked_);
    }
}
void MainWindow::set_panels_locked(bool locked){
    panels_locked_=locked;
    if(auto* toggle=actions_.value("WINDOW_LOCK_PANELS")){const QSignalBlocker blocker(toggle);toggle->setChecked(locked);}
    if(sidebar_){sidebar_->set_locked(locked);PreferenceSettings().setValue("workspace/panels-locked",locked);return;}
    for(auto* dock:docks_){
        dock->setFeatures(locked?(dock_features_.value(dock)&~(QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable)):dock_features_.value(dock));
        dock->setAllowedAreas(locked?Qt::NoDockWidgetArea:dock_areas_.value(dock));
    }
    configure_dock_tabs();PreferenceSettings().setValue("workspace/panels-locked",locked);
}
void MainWindow::schedule_document_stacking(){
    if(stacking_pending_||restacking_)return;stacking_pending_=true;
    QTimer::singleShot(0,this,[this]{
        stacking_pending_=false;
        if(closing_||!isVisible()||isMinimized()||qApp->applicationState()!=Qt::ApplicationActive||QApplication::activeModalWidget()||QApplication::activePopupWidget())return;
        QScopedValueRollback guard(restacking_,true);
        std::erase_if(detached_order_,[](const auto& host){return !host;});const auto order=detached_order_;
        // Raise only our documents, without activating them or changing native
        // window levels. Inactive applications and modal UI are never restacked.
        for(const auto& host:order)if(host&&host->isVisible()&&!host->isMinimized())host->raise();
    });
}
void MainWindow::cancel_tab_drag(){if(dragged_tab_bar_)dragged_tab_bar_->unsetCursor();dragged_tab_bar_.clear();dragged_tab_host_.clear();tab_drag_moved_=false;}
void MainWindow::detach_active_view(){if(active_view_)detach_view(host_for(active_view_));}
void MainWindow::detach_view(QMdiSubWindow* target,std::optional<QPoint> drop_position){
    QPointer<QMdiSubWindow> host=target;
    if(!host||host->property("detached").toBool()||!workspace_->subWindowList().contains(host))return;
    if(auto* canvas=dynamic_cast<Canvas*>(host->widget()))canvas->cancel_gesture();if(!host)return;
    const auto title=host->windowTitle();host->setProperty("detaching",true);workspace_->removeSubWindow(host);ensure_tabbed_maximized(workspace_->activeSubWindow());host->setProperty("detaching",false);host->setProperty("closing-view",false);host->setParent(nullptr,Qt::Window);host->setWindowState(Qt::WindowNoState);host->setProperty("detached",true);
    host->setWindowTitle(title);host->resize(std::max(640,host->width()),std::max(480,host->height()));
    if(drop_position){
        const auto* screen=QGuiApplication::screenAt(*drop_position);if(!screen)screen=QGuiApplication::primaryScreen();
        const auto available=screen->availableGeometry();host->resize(host->size().boundedTo(available.size()));
        const auto origin=*drop_position-QPoint(60,20);
        host->move(std::clamp(origin.x(),available.left(),std::max(available.left(),available.right()-host->width()+1)),
                   std::clamp(origin.y(),available.top(),std::max(available.top(),available.bottom()-host->height()+1)));
    }
    install_return_handle(host);detached_order_.push_back(host);host->show();fit_workspace_window(host);watch_workspace_screen(host);host->raise();host->activateWindow();activate_view(host->widget());
}
void MainWindow::install_return_handle(QMdiSubWindow* target){
    QPointer<QMdiSubWindow> host(target);if(!host||!host->widget())return;
    auto* view=host->widget();auto* handle=view->findChild<QWidget*>("document-return-handle",Qt::FindDirectChildrenOnly);
    if(!handle){
        handle=new DocumentReturnHandle(view);handle->setObjectName("document-return-handle");handle->setAutoFillBackground(true);handle->setBackgroundRole(QPalette::Button);handle->setCursor(Qt::OpenHandCursor);
        handle->setToolTip("拖动此条到主窗口的画稿区／标签条，返回主窗口；Esc 取消");
        auto* row=new QHBoxLayout(handle);row->setContentsMargins(6,1,3,1);row->setSpacing(5);
        auto* title=new QLabel("⋮⋮ 拖回主窗口",handle);title->setAttribute(Qt::WA_TransparentForMouseEvents);row->addWidget(title,1);
        auto* button=new QToolButton(handle);button->setObjectName("document-return-button");button->setText("返回主窗口");button->setToolTip("将此画稿放回主窗口标签区");row->addWidget(button);
        connect(button,&QToolButton::clicked,this,[this,host]{if(host)queue_return_view(host);});
        connect(host,&QObject::destroyed,this,[this]{cancel_return_drag();});
    }
    handle->setGeometry(0,0,std::min(300,view->width()),30);handle->show();handle->raise();
}
bool MainWindow::document_drop_target(QPoint global)const{
    if(!isVisible()||isMinimized())return false;
    auto* hit=QApplication::widgetAt(global);
    return hit&&hit->window()==this&&(hit==workspace_||workspace_->isAncestorOf(hit));
}
void MainWindow::cancel_return_drag(){
    ++return_drag_serial_;return_drag_host_.clear();return_drag_view_.clear();return_drag_owner_.reset();return_drag_moved_=false;
    if(document_drop_zone_)document_drop_zone_->hide();
}
void MainWindow::queue_return_view(QMdiSubWindow* target){
    QPointer<QMdiSubWindow> host(target);if(!host)return;QPointer<QWidget> view(host->widget());
    const auto owner=dynamic_cast<Canvas*>(view.data())?static_cast<Canvas*>(view.data())->document:std::shared_ptr<retas::Document>{};
    QTimer::singleShot(0,this,[this,host,view,owner]{if(host&&view)return_view(host,view,owner);});
}
void MainWindow::return_view(QMdiSubWindow* target,QWidget* original_view,const std::shared_ptr<retas::Document>& owner){
    QPointer<QMdiSubWindow> host(target);QPointer<QWidget> view(original_view);
    if(closing_||sequence_running_||!host||!view||host->widget()!=view||host_for(view)!=host||!host->property("detached").toBool()||host->property("closing-view").toBool()||QApplication::activeModalWidget()||QApplication::activePopupWidget()||qApp->applicationState()!=Qt::ApplicationActive)return;
    if(auto* canvas=dynamic_cast<Canvas*>(view.data());canvas&&(canvas->document!=owner||!canvas->document_handoff_ready()))return;
    {
        QScopedValueRollback guard(reparenting_view_,true);
        if(auto* handle=view->findChild<QWidget*>("document-return-handle",Qt::FindDirectChildrenOnly))handle->hide();
        host->hide();host->setProperty("detaching",true);host->setProperty("detached",false);
        std::erase(detached_order_,host);
        // Adopt the window and its child flags together. Setting SubWindow on
        // a parentless QWidget first adds Window back on Windows. ParentChange
        // also resets QMdiSubWindow's private maximize mode, so establish a
        // fresh state edge after adoption rather than trusting a stale flag.
        workspace_->addSubWindow(host,Qt::SubWindow);host->setWindowState(Qt::WindowNoState);
        host->setProperty("detaching",false);host->show();
        watch_workspace_screen(host);
    }
    select_document_view(host);
    if(host&&view&&host->widget()==view&&!host->property("detached").toBool())ensure_tabbed_maximized(host);
}
bool MainWindow::confirm_close_view(QMdiSubWindow* host){
    if(auto* score=dynamic_cast<ScoreEditor*>(host->widget())){
        if(!score->finish_edit())return false;
        const auto document=score->document();int count=0;for(const auto& view:views_)if(view)if(auto* sibling=dynamic_cast<ScoreEditor*>(view->widget());sibling&&sibling->document()==document)++count;
        return count>1||confirm_close_score(score);
    }
    if(!host)return true;
    if(auto* canvas=dynamic_cast<Canvas*>(host->widget())){
        const QPointer<MainWindow> alive(this);const QPointer<Canvas> target(canvas);const QPointer<QMdiSubWindow> window(host);const auto document=canvas->document;
        canvas->cancel_gesture();if(!alive||!target||!window||window->widget()!=target||target->document!=document)return false;
        int count=0;for(auto* sibling:canvases())if(sibling->document==document)++count;
        return count>1||confirm_close(canvas);
    }
    if(auto* chart=dynamic_cast<ColorChartEditor*>(host->widget())){
        const auto document=chart->document();int count=0;
        for(const auto& guarded:views_)if(guarded)if(auto* sibling=dynamic_cast<ColorChartEditor*>(guarded->widget());sibling&&sibling->document()==document)++count;
        for(auto* sibling:chart_palettes_)if(sibling&&sibling->document()==document)++count;
        if(count<=1&&!confirm_close_chart(chart))return false;
        if(!document->path.empty())touch_recent_file(ui_path(document->path));return true;
    }
    return true;
}
bool MainWindow::eventFilter(QObject* object,QEvent* event){
    if(object==this&&(event->type()==QEvent::KeyPress||event->type()==QEvent::ShortcutOverride)){
        auto* canvas=dynamic_cast<Canvas*>(qApp->focusWidget());
        if(canvas&&canvas==active_canvas()&&canvas->route_stylos_contour_key(static_cast<QKeyEvent*>(event)))return true;
    }
    if(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress){
        if(auto* canvas=dynamic_cast<Canvas*>(qApp->focusWidget());canvas&&canvas->lasso_pointer_down()){
            const auto own=canvases();if(std::find(own.begin(),own.end(),canvas)!=own.end()){event->accept();return true;}
        }
    }
    if(event->type()==QEvent::KeyPress||event->type()==QEvent::KeyRelease||event->type()==QEvent::ShortcutOverride){
        // Native SLOB's synchronous input pump discards held-session keys.
        // Let Canvas consume them before palette digits or tool cycling.
        if(auto* canvas=dynamic_cast<Canvas*>(qApp->focusWidget());canvas&&(canvas->guide_edit_active()||canvas->stylos_modal_drag_active()))return false;
    }
    if(event->type()==QEvent::ApplicationDeactivate||(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape))cancel_return_drag();
    if(event->type()==QEvent::Resize){if(auto* view=qobject_cast<QWidget*>(object);view&&host_for(view)){if(auto* handle=view->findChild<QWidget*>("document-return-handle",Qt::FindDirectChildrenOnly);handle&&handle->isVisible())handle->setGeometry(0,0,std::min(300,view->width()),30);}}
    if(auto* handle=dynamic_cast<DocumentReturnHandle*>(object)){
        if(event->type()==QEvent::MouseButtonPress){
            auto* mouse=static_cast<QMouseEvent*>(event);cancel_return_drag();auto* host=host_for(handle->parentWidget());
            if(mouse->button()==Qt::LeftButton&&host&&host->property("detached").toBool()){
                return_drag_host_=host;return_drag_view_=host->widget();if(auto* canvas=dynamic_cast<Canvas*>(host->widget()))return_drag_owner_=canvas->document;return_drag_start_=mouse->globalPosition().toPoint();
            }
        }
    }
    if(return_drag_host_){
        if(event->type()==QEvent::UngrabMouse)cancel_return_drag();
        else if(event->type()==QEvent::MouseMove){auto* mouse=static_cast<QMouseEvent*>(event);if(!(mouse->buttons()&Qt::LeftButton))cancel_return_drag();else{
            if((mouse->globalPosition().toPoint()-return_drag_start_).manhattanLength()>=QApplication::startDragDistance())return_drag_moved_=true;
            const bool hit=return_drag_moved_&&document_drop_target(mouse->globalPosition().toPoint());
            if(!document_drop_zone_){document_drop_zone_=new QRubberBand(QRubberBand::Rectangle,workspace_->viewport());document_drop_zone_->setObjectName("document-return-drop-zone");document_drop_zone_->setAttribute(Qt::WA_TransparentForMouseEvents);}
            document_drop_zone_->setGeometry(workspace_->viewport()->rect().adjusted(3,3,-3,-3));document_drop_zone_->setVisible(hit);
        }}else if(event->type()==QEvent::MouseButtonRelease&&static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton){
            const auto host=return_drag_host_;const auto view=return_drag_view_;const auto owner=return_drag_owner_;const auto position=static_cast<QMouseEvent*>(event)->globalPosition().toPoint();const bool hit=return_drag_moved_&&document_drop_target(position);cancel_return_drag();const auto serial=return_drag_serial_;
            if(hit)QTimer::singleShot(0,this,[this,host,view,owner,position,serial]{if(serial==return_drag_serial_&&host&&view&&document_drop_target(position))return_view(host,view,owner);});
        }
    }
    if(!QApplication::activeModalWidget()&&!QApplication::activePopupWidget()&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::TabletPress||event->type()==QEvent::Wheel)){
        for(auto* view=qobject_cast<QWidget*>(object);view;view=view->parentWidget())if(auto* host=host_for(view)){select_document_view(host);break;}
    }
    if(event->type()==QEvent::KeyPress){
        auto* key=static_cast<QKeyEvent*>(event);auto* focus=qApp->focusWidget();bool ours=focus&&isAncestorOf(focus);
        for(auto* w=focus;w;w=w->parentWidget())if(host_for(w))ours=true;
        if(ours&&!QApplication::activeModalWidget()&&!QApplication::activePopupWidget()&&(key->matches(QKeySequence::NextChild)||key->matches(QKeySequence::PreviousChild))){
            const auto hosts=workspace_->subWindowList();if(!hosts.isEmpty()){const int current=hosts.indexOf(workspace_->activeSubWindow());const int direction=key->matches(QKeySequence::PreviousChild)?-1:1;select_document_view(hosts[(current+direction+hosts.size())%hosts.size()]);}return true;
        }
    }
    if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::NonClientAreaMouseButtonPress){
        if(auto* widget=qobject_cast<QWidget*>(object);widget&&widget->window()==this)schedule_document_stacking();
    }
    if(object==this&&(event->type()==QEvent::ChildAdded||event->type()==QEvent::ChildPolished))schedule_dock_tabs();
    if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape)cancel_tab_drag();
    if(event->type()==QEvent::UngrabMouse&&object==dragged_tab_bar_)cancel_tab_drag();
    if(auto* bar=qobject_cast<QTabBar*>(object);bar&&bar->parentWidget()==workspace_&&workspace_->viewMode()==QMdiArea::TabbedView){
        const QString hint="拖动标签可排序；拖离标签条后松开，弹出独立画稿窗口（Esc 取消）";if(bar->toolTip()!=hint)bar->setToolTip(hint);
        for(int i=0;i<bar->count();++i)if(bar->tabToolTip(i)!=hint)bar->setTabToolTip(i,hint);
        if(event->type()==QEvent::KeyPress){
            auto* key=static_cast<QKeyEvent*>(event);int index=bar->currentIndex();
            if(key->key()==Qt::Key_Left) --index;else if(key->key()==Qt::Key_Right)++index;else if(key->key()==Qt::Key_Home)index=0;else if(key->key()==Qt::Key_End)index=bar->count()-1;else index=-1;
            const auto hosts=workspace_->subWindowList();if(index>=0&&index<hosts.size()){select_document_view(hosts[index]);bar->setCurrentIndex(index);return true;}
        }
        if(event->type()==QEvent::MouseButtonPress){
            auto* mouse=static_cast<QMouseEvent*>(event);cancel_tab_drag();
            const int index=bar->tabAt(mouse->position().toPoint());const auto hosts=workspace_->subWindowList(QMdiArea::CreationOrder);
            if(mouse->button()==Qt::LeftButton&&index>=0&&index<hosts.size()){
                dragged_tab_bar_=bar;dragged_tab_host_=hosts[index];tab_drag_start_=mouse->globalPosition().toPoint();
                select_document_view(hosts[index]);
            }
        }else if(event->type()==QEvent::MouseMove&&dragged_tab_bar_==bar){
            auto* mouse=static_cast<QMouseEvent*>(event);
            if(!(mouse->buttons()&Qt::LeftButton))cancel_tab_drag();
            else if((mouse->globalPosition().toPoint()-tab_drag_start_).manhattanLength()>=QApplication::startDragDistance()){tab_drag_moved_=true;const bool outside=!bar->rect().adjusted(-8,-8,8,8).contains(bar->mapFromGlobal(mouse->globalPosition().toPoint()));bar->setCursor(outside?Qt::OpenHandCursor:Qt::ArrowCursor);statusBar()->showMessage(outside?"松开以弹出独立画稿窗口；Esc 取消":"在标签条内拖动可排序，拖离标签条可弹出画稿");}
        }else if(event->type()==QEvent::MouseButtonRelease&&dragged_tab_bar_==bar){
            auto* mouse=static_cast<QMouseEvent*>(event);const auto host=dragged_tab_host_;const auto position=mouse->globalPosition().toPoint();
            const bool detach=mouse->button()==Qt::LeftButton&&tab_drag_moved_&&!bar->rect().adjusted(-8,-8,8,8).contains(bar->mapFromGlobal(position));cancel_tab_drag();
            // Let QTabBar finish its own reorder/mouse-grab state before the
            // captured host leaves the MDI area. Never resolve by stale index.
            if(detach)QTimer::singleShot(0,this,[this,host,position]{if(host)detach_view(host,position);});
        }
    }

    if(event->type()==QEvent::WindowActivate){
        if(object==this)schedule_document_stacking();
        if(auto* host=qobject_cast<QMdiSubWindow*>(object);host&&host_for(host->widget())){
            if(host->property("detached").toBool()&&!restacking_){std::erase(detached_order_,QPointer<QMdiSubWindow>(host));detached_order_.push_back(host);}
            if(!restacking_)observe_view_activation(host->widget());
        }
    }
    if(event->type()==QEvent::FocusIn){
        for(auto* view=qobject_cast<QWidget*>(object);view;view=view->parentWidget()){
            if(dynamic_cast<Canvas*>(view)||dynamic_cast<ColorChartEditor*>(view)){observe_view_activation(view);break;}
        }
    }
    if(event->type()==QEvent::Close){
        auto* sub=qobject_cast<QMdiSubWindow*>(object);
        if(sub&&host_for(sub->widget())&&!sub->property("detaching").toBool()&&!sub->property("close-approved").toBool()){
            if(!confirm_close_view(sub)){static_cast<QCloseEvent*>(event)->ignore();return true;}
            // The application filter and the host filter see the same Close.
            // Once accepted, do not prompt again during its object dispatch.
            sub->setProperty("close-approved",true);
            sub->setProperty("closing-view",true);
        }
    }
    if(sidebar_&&(event->type()==QEvent::KeyPress||event->type()==QEvent::ShortcutOverride)){
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Tab&&key->modifiers()==Qt::NoModifier&&!QApplication::activeModalWidget()&&!QApplication::activePopupWidget()){
            auto* focus=qApp->focusWidget();bool ours=focus&&(focus==this||isAncestorOf(focus)),input=false;
            for(auto* w=focus;w;w=w->parentWidget()){
                input|=qobject_cast<QLineEdit*>(w)||qobject_cast<QTextEdit*>(w)||qobject_cast<QPlainTextEdit*>(w)||qobject_cast<QAbstractSpinBox*>(w)||qobject_cast<QKeySequenceEdit*>(w);
                if(host_for(w))ours=true;
            }
            if(ours){
                // Reserve bare Tab before QAction lookup, including text editors,
                // where its ordinary widget navigation remains authoritative.
                if(event->type()==QEvent::ShortcutOverride){key->accept();return true;}
                if(!input&&(dynamic_cast<Canvas*>(focus)||(focus&&focus->objectName()=="palette-swatch-grid"))){if(!key->isAutoRepeat())palette_->next_group();return true;}
            }
        }
    }
    if(event->type()==QEvent::KeyPress&&dynamic_cast<Canvas*>(qApp->focusWidget())){
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->modifiers()==Qt::NoModifier&&!key->isAutoRepeat()){
            if(key->key()>=Qt::Key_0&&key->key()<=Qt::Key_9){palette_->activate_digit(key->key()-Qt::Key_0);return true;}
            const auto ch=key->text().toUpper();if(ch.size()!=1)return false;
            const auto* canvas=active_canvas();
            const auto tag=retas::next_tool_shortcut(shortcuts_,ch[0].unicode(),current_tool_.toStdString(),
                                                     canvas ? &canvas->document->data : nullptr);
            if(!tag.empty()){
                const auto next=QString::fromLatin1(tag.data(),qsizetype(tag.size()));
                if(next=="PEN "&&current_tool_=="PEN "){
                    if(active_canvas()->document_handoff_ready())
                        execute_stylos_pen_option(findChild<QWidget*>("stylos-pen-options"),2501);
                    return true;
                }
                if(next=="ERAS"&&current_tool_=="ERAS"&&eraser_options_){
                    if(!eraser_options_->stylos_mode()||active_canvas()->document_handoff_ready())eraser_options_->repeat_tool_shortcut();
                    return true;
                }
                if(next=="BRSH"&&current_tool_=="BRSH"&&raster_stroke_options_){raster_stroke_options_->repeat_tool_shortcut();return true;}
                select_tool(next);return true;
            }
        }
    }
    return QMainWindow::eventFilter(object,event);
}
void MainWindow::closeEvent(QCloseEvent* event){
    if(sequence_running_){event->ignore();return;}
    if(closing_){event->accept();return;}
    const QPointer<MainWindow> alive(this);
    std::set<retas::Document*> documents;
    std::vector<std::pair<std::shared_ptr<retas::Document>,std::uint64_t>> approved_documents;
    std::vector<QPointer<Canvas>> targets;for(auto* canvas:canvases())targets.emplace_back(canvas);
    for(const auto& canvas:targets)if(canvas&&documents.insert(canvas->document.get()).second){
        const auto owner=canvas->document;
        if(!confirm_close(canvas)||!alive){event->ignore();return;}
        approved_documents.emplace_back(owner,owner->state_generation());
    }
    std::set<retas::ColorChartDocument*> charts;
    std::vector<std::pair<std::shared_ptr<retas::ScoreDocument>,std::uint64_t>> approved_scores;std::set<retas::ScoreDocument*> scores;
    const auto score_hosts=views_;
    for(const auto& host:score_hosts)if(host)if(auto* score=dynamic_cast<ScoreEditor*>(host->widget());score&&scores.insert(score->document().get()).second){
        const auto document=score->document();if(!confirm_close_score(score)||!alive){event->ignore();return;}approved_scores.emplace_back(document,document->state_generation());
    }
    std::vector<std::pair<std::shared_ptr<retas::ColorChartDocument>,std::uint64_t>> approved_charts;
    const auto chart_hosts=views_;
    for(const auto& guarded:chart_hosts)if(guarded)if(auto* chart=dynamic_cast<ColorChartEditor*>(guarded->widget())){
        auto document=chart->document();if(!charts.insert(document.get()).second)continue;
        if(!confirm_close_chart(chart)||!alive){event->ignore();return;}
        if(!document->path.empty())touch_recent_file(ui_path(document->path));
        approved_charts.emplace_back(document,document->state_generation());
    }
    for(auto* chart:chart_palettes_)if(chart){
        auto document=chart->document();if(!charts.insert(document.get()).second)continue;
        if(!confirm_close_chart(chart)||!alive){event->ignore();return;}
        approved_charts.emplace_back(document,document->state_generation());
    }
    const auto chart_current=[&](const std::shared_ptr<retas::ColorChartDocument>& document){
        const auto found=std::find_if(approved_charts.begin(),approved_charts.end(),[&](const auto& item){return item.first==document;});
        return found!=approved_charts.end()&&found->second==document->state_generation();
    };
    for(const auto& [document,generation]:approved_charts)if(document->state_generation()!=generation){event->ignore();return;}
    for(const auto& host:views_)if(host)if(auto* chart=dynamic_cast<ColorChartEditor*>(host->widget());chart&&chart->document()->modified()&&!chart_current(chart->document())){event->ignore();return;}
    for(auto* chart:chart_palettes_)if(chart&&chart->document()->modified()&&!chart_current(chart->document())){event->ignore();return;}
    try{native_owner_closes_->flush();}catch(const std::exception& e){error(QString::fromUtf8(e.what()));event->ignore();return;}
    // A later save refresh can edit an already handled document. Original
    for(const auto& [document,generation]:approved_scores)if(document->state_generation()!=generation){event->ignore();return;}
    for(const auto& host:views_)if(host)if(auto* score=dynamic_cast<ScoreEditor*>(host->widget());score&&(score->document()->modified()||score->has_pending_edit())){
        if(score->has_pending_edit()){event->ignore();return;}
        const auto found=std::find_if(approved_scores.begin(),approved_scores.end(),[&](const auto& item){return item.first==score->document();});if(found==approved_scores.end()||found->second!=score->document()->state_generation()){event->ignore();return;}
    }
    // Discard decisions are valid only for the generation that was approved.
    for(const auto& [owner,generation]:approved_documents)if(owner->modified()&&owner->state_generation()!=generation){event->ignore();return;}
    for(auto* canvas:canvases())if(canvas->document->modified()){
        const auto found=std::find_if(approved_documents.begin(),approved_documents.end(),[&](const auto& item){return item.first==canvas->document;});
        if(found==approved_documents.end()||found->second!=canvas->document->state_generation()){event->ignore();return;}
    }
    const auto hosts=views_;
    try{
    PreferenceSettings settings;recent_files_.store(settings);if(light_table_&&light_table_->model())light_table_->model()->save_settings(settings);
    if(layer_palette_)layer_palette_->save();
    int native_group=0;for(std::size_t i=0;i<retas::factory_tools.size();++i)if(current_tool_.toStdString()==retas::factory_tools[i].mnemonic)native_group=int(i);settings.setValue("Tool/ToolMng/GroupCount",34);settings.setValue("Tool/ToolMng/CurrentGroup",native_group);for(int i=1;i<=34;++i){settings.setValue("Tool/ToolMng/ToolCount"+QString::number(i),1);settings.setValue("Tool/ToolMng/CurrentTool"+QString::number(i),0);}
    save_native_window(*this,"WindowPlacement/MainFrm/wndpl");settings.setValue("WindowPlacement/MainFrm/StatusBarVisible",int(!statusBar()->isHidden()));
    settings.setValue("window/geometry",saveGeometry());if(batch_palette_)batch_palette_->save();if(sidebar_){sidebar_->save(settings);save_native_palettes(*sidebar_);}else settings.setValue("window/state",saveState());
    for(int i=0;i<5;++i){
        const auto group=QString("ColorChartPalette/ColorChartPalette%1").arg(QChar('A'+i));const auto document=chart_palettes_[std::size_t(i)]->document();
        settings.setValue(group+"/ColorChartPath",ui_path(document->path));settings.setValue(group+"/ColorChartPaletteVisivle",sidebar_?sidebar_->panel_open(QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i))):!docks_.value(QString("WINDOW_COLORCHART_%1").arg(QChar('A'+i)))->isHidden());
    }
    if(raster_stroke_options_)raster_stroke_options_->save_preferences();
    if(eraser_options_)eraser_options_->save_preferences();
    if(select_trace_options_)select_trace_options_->save_preferences();
    flush_native_preferences();
    }catch(const std::exception& e){error(QString::fromUtf8(e.what()));event->ignore();return;}
    for(const auto& host:hosts)if(host)host->setProperty("close-approved",true);
    closing_=true;
    try{
        const auto dir=native_path(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
        std::filesystem::create_directories(dir);retas::write_file_atomic(dir/"shortcut.rac",retas::encode_shortcuts(shortcuts_));
    }catch(const std::exception& e){error(QString::fromUtf8(e.what()));}
    for(const auto& host:hosts)if(host&&host->property("detached").toBool())host->close();event->accept();
}
void MainWindow::dragEnterEvent(QDragEnterEvent* event){if(event->mimeData()->hasUrls())event->acceptProposedAction();}
void MainWindow::dropEvent(QDropEvent* event){for(const auto& url:event->mimeData()->urls())if(url.isLocalFile()){
    const QFileInfo info(url.toLocalFile());if(info.isDir())open_sequence(info.absoluteFilePath());else open_file(info.absoluteFilePath());
}}
void MainWindow::error(const QString& message){QMessageBox::warning(this,"PaintMan",message);}
}
