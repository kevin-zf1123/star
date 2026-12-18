#include "browser_settings.hpp"
#include "../cut_folder_preferences.hpp"
#include "../io/document_io.hpp"
#include "../platform_paths.hpp"
#include "../preference_settings.hpp"
#include "retas/layer_plane.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QLabel>
#include <QPointer>
#include <QScopeGuard>
#include <QTemporaryDir>

namespace paintman {
namespace {
const QString prefix="Data/BrowseSettingDlg/";
struct FilmFormat {quint32 type;QString name,extension;};
QList<FilmFormat> film_formats(){
    QList<FilmFormat> out{{0x4343454c,"RETAS CEL","cel"}};
    const QMap<QByteArray,quint32> ids{{"bmp",0x424d5020},{"jpeg",0x4a504547},{"pic",0x534f4654},
        {"pict",0x50494354},{"png",0x504e4766},{"sgi",0x53474920},{"tga",0x54504943},{"tiff",0x54494646}};
    for(const auto& format:image_formats())if(format.writable&&ids.contains(format.codec))
        out.append({ids.value(format.codec),format.name,format.extensions.first()});
    return out;
}
std::vector<std::string> film_extensions(){return cut_folder_load_settings().image_extensions;}
}
void edit_browser_settings(QWidget* parent){
    PreferenceSettings saved;
    QPointer<QDialog> dialog=new QDialog(parent);
    const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
    dialog->setObjectName("browser-settings");dialog->setWindowTitle("浏览器设置");
    auto* form=new QFormLayout(dialog);
    auto* formats=new QComboBox(dialog);formats->setObjectName("browser-format");
    for(const auto& fmt:film_formats())formats->addItem(fmt.name,fmt.type);
    formats->setCurrentIndex(std::max(0,formats->findData(saved.value(prefix+"FileType",0x4343454cu))));
    form->addRow("新画稿格式",formats);
    auto* layers=new QComboBox(dialog);layers->setObjectName("browser-family");
    for(auto family:{0x11000800u,0x11001000u,0x21200000u,0x10000100u})
        for(const auto& item:retas::new_layer_families())if(item.id==family)layers->addItem(QString::fromUtf8(item.name.data()),family);
    layers->setCurrentIndex(std::max(0,layers->findData(saved.value(prefix+"LayerType",0x11000800u))));
    form->addRow("初始图层",layers);
    auto* depth=new QComboBox(dialog);depth->setObjectName("browser-depth");
    depth->addItem("8 bit / 通道",32);depth->addItem("16 bit / 通道",64);
    depth->setCurrentIndex(saved.value(prefix+"BitCount",32).toInt()==64);
    const auto depth_state=[=]{depth->setEnabled(layers->currentData().toUInt()==0x10000100u);};depth_state();
    QObject::connect(layers,&QComboBox::currentIndexChanged,dialog,depth_state);form->addRow("精度",depth);
    const char* keys[]{"MoveTrash","ShowAlertOnDelete","WriteThumbnail","LinkHScroll"};
    const char* labels[]{"删除时移入废纸篓","删除前确认","将缩略图写入文件","同步胶片横向滚动"};
    std::array<QCheckBox*,4> flags;
    for(int i=0;i<4;++i){flags[i]=new QCheckBox(labels[i],dialog);flags[i]->setObjectName(keys[i]);
        flags[i]->setChecked(saved.value(prefix+keys[i],int(i!=3)).toInt()!=0);form->addRow(flags[i]);}
    auto* message=new QLabel(dialog);form->addRow(message);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,[=]{
        if(layers->currentData().toUInt()==0x21200000u&&formats->currentIndex()!=0){
            formats->setCurrentIndex(0);formats->setFocus();message->setText("矢量图层需要 CEL 格式。");return;
        }
        dialog->accept();
    });
    if(dialog->exec()!=QDialog::Accepted||!dialog)return;
    saved.setValue(prefix+"FileType",formats->currentData());saved.setValue(prefix+"LayerType",layers->currentData());
    saved.setValue(prefix+"BitCount",depth->isEnabled()?depth->currentData().toInt():32);
    for(int i=0;i<4;++i)saved.setValue(prefix+keys[i],int(flags[i]->isChecked()));
    flush_native_preferences();
}
QStringList cut_film_directories(const QString& root){
    const QDir folder(root);
    // Only metadata files identify a CutFolder. Plain directory browsing
    // never initializes CF06 files or opens a model thumbnail.
    if(folder.entryList({"*.mn6","*.mng"},QDir::Files).isEmpty())return {};
    // The directory selector only needs the kind. Avoid binding model images
    // or writing thumbnails while building the directory tree.
    int kind=2;
    const auto entries=folder.entryInfoList({"*.mn6"},QDir::Files|QDir::NoSymLinks,QDir::NoSort);
    if(!entries.isEmpty()){
        const auto& meta=entries.back();
        if(meta.size()>qint64(retas::mn6_max_bytes))throw std::length_error("镜头信息文件过大。");
        kind=retas::decode_mn6_archive(retas::read_file(native_path(meta.absoluteFilePath()))).info.kind;
    }
    QStringList out;
    const auto children=[](QDir directory){return directory.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name);};
    for(const auto& name:children(folder)){
        QDir outer(folder.filePath(name));
        if(kind==2){
            if(name=="-Key")continue;
            const auto nested=children(outer);
            if(nested.isEmpty())out<<outer.absolutePath();
            else for(const auto& child:nested)out<<outer.filePath(child);
        }else if(name=="Layout"||name=="BG")out<<outer.absolutePath();
        else if(name=="Key Animation"||name=="Inbetween")
            for(const auto& child:children(outer))out<<outer.filePath(child);
    }
    return out;
}
QStringList film_slots(const QString& directory){
    const auto path=native_path(directory)/"cfinfo.cf6";
    if(!std::filesystem::exists(path))return {};
    if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(path))||std::filesystem::file_size(path)>retas::cel_folder_max_bytes)
        throw std::length_error("胶片索引过大或不可读取。");
    const auto index=retas::load_native_cel_folder_index(retas::read_file(path),{},native_preferences_encoding());
    QStringList paths;
    for(const auto& frame:index.entries){
        if(frame.position<0||frame.position>=int(retas::cel_folder_max_records))throw std::out_of_range("胶片位置超出范围。");
        while(paths.size()<=frame.position)paths.append(QString{});
        const auto name=QString::fromStdString(retas::decode_native_preference_text(std::span(reinterpret_cast<const std::uint8_t*>(frame.filename.data()),frame.filename.size()),native_preferences_encoding()));
        if(QFileInfo(name).fileName()!=name||name==".."||name.contains('\\'))throw std::invalid_argument("无效的胶片文件名。");
        paths[frame.position]=QDir(directory).filePath(name);
    }
    return paths;
}
void refresh_film_index(const QString& directory,NativeOwnerCloseQueue& queue){
    retas::CelFolderBudget budget;
    queue.flush();
    auto folder=std::make_shared<retas::CelFolder>(retas::CelFolder::open(native_path(directory),film_extensions(),budget,{},native_preferences_encoding()));
    queue.add([folder]{folder->close();});queue.flush();
}
QString create_film_image(const QString& cut_directory,const QString& film_directory,int position,NativeOwnerCloseQueue& queue){
    queue.flush();
    if(position<0||position>=6000)throw std::invalid_argument("胶片位置须为 1 至 6000。");
    auto settings=cut_folder_load_settings();
#ifdef Q_OS_WIN
    settings.model_root=native_path(cut_directory).string();
#endif
    const auto admission=retas::admit_cut_folder_root(native_path(cut_directory),settings);
    if(!admission.kind||!admission.error.empty())throw std::invalid_argument("请先打开镜头文件夹并选择其中的胶片。");
    if(!QFileInfo(ui_path(admission.selected_path)).isWritable())throw std::invalid_argument("镜头信息只读。");
    auto root=retas::CutFolderRoot::load(admission.selected_path,settings);
    const auto& paper=root.archive().info.base;
    retas::BaseInfo base;
    base.dpi=std::bit_cast<double>(paper.dpi_bits);base.scale=std::bit_cast<double>(paper.scale_bits);
    base.dialog_dpi=std::bit_cast<double>(paper.dialog_dpi_bits);base.frame_mode=paper.frame_mode;base.flags=paper.flags;
    for(std::size_t i=0;i<base.lengths.size();++i){const auto& l=paper.lengths[i];
        base.lengths[i]={std::bit_cast<double>(l.value_bits),std::bit_cast<std::int32_t>(l.unit),std::bit_cast<double>(l.dpi_bits)};}
    root.close();
    const auto film=native_path(film_directory);
    if(!cut_film_directories(cut_directory).contains(film_directory))
        throw std::invalid_argument("请选择镜头内的胶片目录。");
    const auto ext=film_extensions();
    retas::CelFolderBudget budget;
    auto index=retas::CelFolder::open(film,ext,budget,{},native_preferences_encoding());
    if(index.write_suppressed()||!QFileInfo(ui_path(film/"cfinfo.cf6")).isWritable())throw std::invalid_argument("胶片索引只读。");
    if(std::ranges::any_of(index.index().entries,[&](const auto& entry){return entry.position==position;}))
        throw std::invalid_argument("胶片位置已被占用。");
    index.close();
    PreferenceSettings saved;
    const auto type=saved.value(prefix+"FileType",0x4343454cu).toUInt();
    QString suffix;
    for(const auto& fmt:film_formats())if(fmt.type==type)suffix=fmt.extension;
    if(type==0x43444741u)suffix="dga";
    if(suffix.isEmpty()){suffix="cel";saved.setValue(prefix+"FileType",0x4343454cu);flush_native_preferences();}
    retas::LayerCreateOptions options;options.family=saved.value(prefix+"LayerType",0x11000800u).toUInt();
    options.depth=options.family==0x10000100u&&saved.value(prefix+"BitCount",32).toInt()==64?64:32;
    auto data=retas::make_document(base.width(),base.height(),options.depth,base.dpi);
    data.base=base;data.layers={retas::make_layer(base,options)};data.dga=suffix=="dga";
    retas::Document document(std::move(data));
    QTemporaryDir stage(QDir(film_directory).filePath(".paintman-XXXXXX"));
    if(!stage.isValid())throw std::runtime_error("无法创建临时画稿。");
    const auto source=stage.filePath("frame."+suffix);
    DocumentFileState output;output.write_options=preference_image_export_options();
    save_document_file(document,output,source);
    const auto stem=QFileInfo(film_directory).fileName();
    for(int number=position+1;number<=100000;++number){
        const auto filename=QString("%1%2.%3").arg(stem).arg(number,4,10,QChar('0')).arg(suffix);
        const auto path=QDir(film_directory).filePath(filename);
        if(QFileInfo::exists(path))continue;
        const auto encoding=native_preferences_encoding();
        const auto bytes=retas::encode_native_preference_text(filename.toStdString(),encoding);
        if(!QFile::rename(source,path)){if(QFileInfo::exists(path))continue;throw std::runtime_error("无法发布新画稿。");}
        queue.add([film,ext,encoding,name=std::string(bytes.begin(),bytes.end()),position,
                   owner=std::shared_ptr<retas::CelFolder>{}]()mutable{
            if(!owner){
                retas::CelFolderBudget update_budget;
                auto next=std::make_shared<retas::CelFolder>(retas::CelFolder::open(film,ext,update_budget,{},encoding));
                next->set_position(name,position);owner=std::move(next);
            }
            owner->close();
        });
        queue.flush();return path;
    }
    throw std::length_error("胶片编号已用完。");
}
}
