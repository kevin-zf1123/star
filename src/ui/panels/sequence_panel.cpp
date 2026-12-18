#include "../dialogs/preference_file_dialog.hpp"
#include "sequence_panel.hpp"
#include "browser_settings.hpp"
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QTabWidget>
#include "thumbnail_cache.hpp"
#include "retas/model_thumbnail.hpp"
#include <QFile>
#include "../preference_settings.hpp"

#include "../io/image_io.hpp"
#include "../platform_paths.hpp"
#include "retas/document.hpp"
#include <QComboBox>
#include <QCheckBox>
#include <QFileSystemModel>
#include <QTreeView>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QTreeWidget>
#include <QHeaderView>
#include <QSplitter>
#include <QStackedWidget>
#include <QSignalBlocker>
#include <QDateTime>
#include <QPointer>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QThreadPool>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

namespace paintman {
namespace {

int natural_compare(QStringView left_view, QStringView right_view) {
    const QString left = left_view.toString().toCaseFolded();
    const QString right = right_view.toString().toCaseFolded();
    qsizetype li = 0;
    qsizetype ri = 0;
    while (li < left.size() && ri < right.size()) {
        if (left[li].isDigit() && right[ri].isDigit()) {
            const qsizetype left_begin = li;
            const qsizetype right_begin = ri;
            while (li < left.size() && left[li].isDigit()) ++li;
            while (ri < right.size() && right[ri].isDigit()) ++ri;

            qsizetype left_significant = left_begin;
            qsizetype right_significant = right_begin;
            while (left_significant < li && left[left_significant].digitValue() == 0) ++left_significant;
            while (right_significant < ri && right[right_significant].digitValue() == 0) ++right_significant;
            const qsizetype left_length = li - left_significant;
            const qsizetype right_length = ri - right_significant;
            if (left_length != right_length) return left_length < right_length ? -1 : 1;
            for (qsizetype i = 0; i < left_length; ++i) {
                const int l = left[left_significant + i].digitValue();
                const int r = right[right_significant + i].digitValue();
                if (l != r) return l < r ? -1 : 1;
            }
            continue;
        }
        const auto l = left[li].unicode();
        const auto r = right[ri].unicode();
        if (l != r) return l < r ? -1 : 1;
        ++li;
        ++ri;
    }
    if (li != left.size()) return 1;
    if (ri != right.size()) return -1;
    return 0;
}

bool protected_from_removal(const QString& path){
#ifdef Q_OS_WIN
    const auto native=native_path(path);
    const auto flags=GetFileAttributesW(native.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES||(flags&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_TEMPORARY)))return true;
    const auto file=QDir::fromNativeSeparators(QFileInfo(path).canonicalFilePath());
    for(const auto* key:{"SystemRoot","ProgramFiles","ProgramFiles(x86)","ProgramW6432"}){
        const auto base=QDir::fromNativeSeparators(qEnvironmentVariable(key));
        if(!base.isEmpty()&&(file.compare(base,Qt::CaseInsensitive)==0||file.startsWith(base+'/',Qt::CaseInsensitive)))return true;
    }
#else
    Q_UNUSED(path)
#endif
    return false;
}
bool natural_path_less(const QString& left, const QString& right) {
    const QString left_name = QFileInfo(left).fileName();
    const QString right_name = QFileInfo(right).fileName();
    const int natural = natural_compare(left_name, right_name);
    if (natural != 0) return natural < 0;
    const int exact = QString::compare(left_name, right_name, Qt::CaseSensitive);
    if (exact != 0) return exact < 0;
    return QString::compare(left, right, Qt::CaseSensitive) < 0;
}

QString normalized_path(const QString& path) {
    QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QStringList supported_extensions() {
    QStringList extensions{"cel", "dga"};
    for (const auto& format : image_formats()) {
        if (!format.readable) continue;
        for (const auto& extension : format.extensions)
            if (!extensions.contains(extension, Qt::CaseInsensitive)) extensions.push_back(extension.toLower());
    }
    return extensions;
}

retas::Bytes thumbnail_source(const QString& path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("缩略图来源无法读取");
    const auto size=file.size();
    const auto bytes=file.readAll();
    if(file.error()!=QFileDevice::NoError||bytes.size()!=size)
        throw std::runtime_error("缩略图来源读取不完整");
    return {bytes.begin(),bytes.end()};
}

QImage make_thumbnail(const retas::Raster& raster) {
    constexpr int maximum_width = 144;
    constexpr int maximum_height = 96;
    if (raster.width <= 0 || raster.height <= 0) return {};
    const double scale = std::min({1.0, double(maximum_width) / raster.width,
                                  double(maximum_height) / raster.height});
    const int width = std::max(1, int(raster.width * scale));
    const int height = std::max(1, int(raster.height * scale));
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull()) return {};
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        const int source_y = std::min(raster.height - 1, int((std::int64_t(y) * raster.height) / height));
        for (int x = 0; x < width; ++x) {
            const int source_x = std::min(raster.width - 1, int((std::int64_t(x) * raster.width) / width));
            const auto pixel = raster.pixel(source_x, source_y);
            row[x] = qRgba(pixel.r / 257, pixel.g / 257, pixel.b / 257, pixel.a / 257);
        }
    }
    return image;
}

struct ThumbnailResult {
    QImage image;
    QString message;
    retas::Bytes source,replacement;
};

} // namespace

QStringList sequence_image_paths(const QString& directory) {
    const QDir folder(directory);
    if (!folder.exists()) return {};
    const QStringList extensions = supported_extensions();
    QStringList result;
    const auto entries = folder.entryInfoList(QDir::Files | QDir::Readable | QDir::NoDotAndDotDot,
                                               QDir::NoSort);
    for (const auto& entry : entries)
        if (extensions.contains(entry.suffix(), Qt::CaseInsensitive)) result.push_back(entry.absoluteFilePath());
    std::stable_sort(result.begin(), result.end(), natural_path_less);
    return result;
}

struct SequencePanel::Impl {
    struct AsyncState { std::atomic<SequencePanel*> owner{}; };
    struct PendingThumbnail { quint64 generation{}; int row{}; QString path; bool write_thumbnail{};double raster_dpi{144};retas::SvdImportSettings svd; };

    SequencePanel* owner{};
    QPushButton* browse{};
    QComboBox* folders{};
    QListWidget* list{};
    QTreeWidget* details{};QTreeView* tree{};QFileSystemModel* directories{};QStackedWidget* pages{};
    QSplitter *horizontal{},*vertical{};QComboBox *mode{},*sort{},*recent{};QCheckBox *show_tree{},*descending{};QLabel* information{};
    QTabWidget* browser_tabs{};
    QScrollArea* films_page{};
    QList<QListWidget*> films;
    QString displayed_films_root;
    QStringList history;unsigned sort_flags{1};bool configured{};

    QPushButton* first{};
    QPushButton* previous{};
    QPushButton* next{};
    QPushButton* last{};
    QPushButton* save_current{};
    QPushButton* save_all{};
    QSpinBox* frame{};
    QLabel* count{};
    QString root;
    QString current;
    QStringList files;
    QList<bool> dirty;
    QHash<QString, bool> dirty_state;
    quint64 generation{};
    int active_jobs{};
    std::deque<PendingThumbnail> pending;
    std::shared_ptr<AsyncState> state{std::make_shared<AsyncState>()};

    template<class F>void attempt(F action){const QPointer<SequencePanel> alive(owner);const auto notify=owner->error;try{action();}catch(const std::exception& e){if(alive&&notify)try{notify(QString::fromUtf8(e.what()));}catch(...){}}}
    explicit Impl(SequencePanel* panel) : owner(panel) {
        owner->setObjectName("sequence-panel");
        owner->setAcceptDrops(true);
        owner->setMinimumWidth(220);
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(5, 5, 5, 5);

        auto* directory_row = new QHBoxLayout;
        browse = new QPushButton("打开文件夹…", owner);
        browse->setObjectName("sequence-open-directory");
        folders = new QComboBox(owner);
        folders->setObjectName("sequence-directory-selector");
        folders->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        directory_row->addWidget(browse);
        directory_row->addWidget(folders, 1);
        auto* more=new QPushButton("操作",owner);
        auto* menu=new QMenu(more);
        auto* settings=menu->addAction("浏览器设置…");
        settings->setObjectName("edit-browser-settings");
        QObject::connect(settings,&QAction::triggered,owner,[this]{attempt([&]{edit_browser_settings(owner);});});
        auto* create=menu->addAction("在胶片位置新建画稿…");
        create->setObjectName("browser-create-frame");
        QObject::connect(create,&QAction::triggered,owner,[this]{attempt([&]{
            const QPointer<SequencePanel> alive(owner);
            const auto directory=current,cut=root;
            bool ok{};
            const int frame=QInputDialog::getInt(owner,"新建画稿","胶片位置",files.size()+1,1,6000,1,&ok);
            if(!alive||!ok||current!=directory||root!=cut)return;
            const auto path=create_film_image(cut,directory,frame-1,*owner->close_queue);
            displayed_films_root.clear();show_directory(directory,false);
            const auto row=files.indexOf(path);if(row>=0)owner->go_to(row);
        });});
        auto* remove=menu->addAction("从文件夹删除画稿…");
        remove->setObjectName("browser-delete-files");
        QObject::connect(remove,&QAction::triggered,owner,[this]{attempt([&]{
            if(current.isEmpty())return;
            const auto directory=current;const QPointer<SequencePanel> alive(owner);
            QPointer<QFileDialog> dialog=new QFileDialog(owner,"选择要删除的画稿",directory,image_open_filter());
            const auto dispose=qScopeGuard([&]{if(dialog)delete dialog.data();});
            dialog->setObjectName("browser-delete-selection");dialog->setOption(QFileDialog::DontUseNativeDialog);
            dialog->setFileMode(QFileDialog::ExistingFiles);
            if(dialog->exec()==QDialog::Accepted&&dialog&&alive&&current==directory)delete_files(dialog->selectedFiles());
        });});
        more->setMenu(menu);directory_row->addWidget(more);
        layout->addLayout(directory_row);

        list = new QListWidget(owner);
        list->setObjectName("sequence-file-list");
        list->setViewMode(QListView::ListMode);
        list->setMovement(QListView::Static);
        list->setIconSize(QSize(144, 96));
        list->setSelectionMode(QAbstractItemView::SingleSelection);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        PreferenceSettings preferences;
        auto* options=new QHBoxLayout;mode=new QComboBox(owner);mode->setObjectName("browser-view-mode");mode->addItems({"缩略图","图像列表","详细信息"});mode->setCurrentIndex(std::clamp(preferences.value("Data/Browser/ListViewMode",0).toInt(),0,2));options->addWidget(mode);
        sort=new QComboBox(owner);sort->setObjectName("browser-sort");sort->addItems({"名称","大小","类型","修改时间"});sort_flags=preferences.value("Data/Browser/ListSort",1).toUInt();sort->setCurrentIndex(sort_flags&1?0:sort_flags&2?1:sort_flags&4?2:3);options->addWidget(sort);
        descending=new QCheckBox("倒序",owner);descending->setObjectName("browser-descending");descending->setChecked(sort_flags&0x1000);options->addWidget(descending);layout->addLayout(options);
        show_tree=new QCheckBox("显示目录树",owner);show_tree->setObjectName("browser-show-tree");show_tree->setChecked(preferences.value("Data/Browser/ShowTreeView",1).toInt()!=0);layout->addWidget(show_tree);
        recent=new QComboBox(owner);recent->setObjectName("browser-recent-folders");recent->addItem("最近的文件夹");const int history_count=std::clamp(preferences.value("Data/Browser/BrowsePathCount",0).toInt(),0,256);for(int i=1;i<=history_count;++i){const auto path=preferences.value("Data/Browser/BrowsePath"+QString::number(i)).toString();if(!path.isEmpty()&&!history.contains(path)){history.append(path);recent->addItem(path,path);}}layout->addWidget(recent);
        horizontal=new QSplitter(Qt::Horizontal,owner);horizontal->setObjectName("browser-horizontal-splitter");directories=new QFileSystemModel(owner);directories->setFilter(QDir::AllDirs|QDir::NoDotAndDotDot);directories->setRootPath(QDir::rootPath());tree=new QTreeView(horizontal);tree->setObjectName("browser-directory-tree");tree->setModel(directories);for(int i=1;i<4;++i)tree->hideColumn(i);tree->setHeaderHidden(true);tree->setVisible(show_tree->isChecked());
        vertical=new QSplitter(Qt::Vertical,horizontal);vertical->setObjectName("browser-vertical-splitter");
        browser_tabs=new QTabWidget(vertical);browser_tabs->setObjectName("browser-tabs");
        pages=new QStackedWidget(browser_tabs);
        browser_tabs->addTab(pages,"文件");
        films_page=new QScrollArea(browser_tabs);films_page->setWidgetResizable(true);
        browser_tabs->addTab(films_page,"胶片");
        browser_tabs->setCurrentIndex(preferences.value("Data/Browser/ActivateTab",0).toInt()==1?1:0);
        QObject::connect(browser_tabs,&QTabWidget::currentChanged,owner,[this](int index){attempt([&]{
            PreferenceSettings().setValue("Data/Browser/ActivateTab",index);
            if(index==1)refresh_films();
        });});pages->addWidget(list);details=new QTreeWidget(pages);details->setObjectName("browser-details");details->setHeaderLabels({"名称","大小","类型","修改时间"});details->setRootIsDecorated(false);details->setSelectionMode(QAbstractItemView::SingleSelection);pages->addWidget(details);information=new QLabel(vertical);information->setWordWrap(true);vertical->addWidget(information);horizontal->addWidget(vertical);layout->addWidget(horizontal,1);
        for(int i=0;i<4;++i){const char* keys[]{"Name","Size","Type","Time"};details->setColumnWidth(i,std::clamp(preferences.value("Data/Browser/ListSeparate"+QString(keys[i]),i?i==1?80:120:160).toInt(),24,4096));}
        const int h=std::clamp(preferences.value("Data/Browser/SeparatorHorz",120).toInt(),0,4096),v=std::clamp(preferences.value("Data/Browser/SeparatorVert",260).toInt(),0,4096);horizontal->setSizes({h,240});vertical->setSizes({v,80});
        const auto presentation=[this]{const int value=mode->currentIndex();pages->setCurrentIndex(value==2?1:0);list->setViewMode(value==0?QListView::IconMode:QListView::ListMode);list->setResizeMode(QListView::Adjust);list->setGridSize(value==0?QSize(132,118):QSize{});list->setIconSize(QSize(128,96));};presentation();
        QObject::connect(mode,&QComboBox::currentIndexChanged,owner,[this,presentation](int value){presentation();PreferenceSettings().setValue("Data/Browser/ListViewMode",value);});
        const auto sorted=[this]{attempt([&]{sort_flags=(sort_flags&~0x100fu)|(1u<<sort->currentIndex())|(descending->isChecked()?0x1000u:0);PreferenceSettings().setValue("Data/Browser/ListSort",sort_flags);if(!current.isEmpty())show_directory(current,false);});};QObject::connect(sort,&QComboBox::currentIndexChanged,owner,sorted);QObject::connect(descending,&QCheckBox::toggled,owner,sorted);
        QObject::connect(show_tree,&QCheckBox::toggled,owner,[this](bool visible){tree->setVisible(visible);PreferenceSettings().setValue("Data/Browser/ShowTreeView",int(visible));});
        QObject::connect(tree,&QTreeView::clicked,owner,[this](const QModelIndex& index){const auto path=directories->filePath(index);if(QFileInfo(path).isDir())owner->open_directory(path);});
        QObject::connect(recent,&QComboBox::activated,owner,[this](int index){if(index>0)owner->open_directory(recent->itemData(index).toString());});
        QObject::connect(details,&QTreeWidget::currentItemChanged,owner,[this](QTreeWidgetItem* item){if(item)list->setCurrentRow(details->indexOfTopLevelItem(item));});
        QObject::connect(horizontal,&QSplitter::splitterMoved,owner,[](int position,int){PreferenceSettings().setValue("Data/Browser/SeparatorHorz",position);});QObject::connect(vertical,&QSplitter::splitterMoved,owner,[](int position,int){PreferenceSettings().setValue("Data/Browser/SeparatorVert",position);});
        QObject::connect(details->header(),&QHeaderView::sectionResized,owner,[](int index,int,int width){const char* keys[]{"Name","Size","Type","Time"};if(index>=0&&index<4)PreferenceSettings().setValue("Data/Browser/ListSeparate"+QString(keys[index]),width);});


        auto* navigation = new QHBoxLayout;
        first = new QPushButton("|◀", owner);
        previous = new QPushButton("◀", owner);
        next = new QPushButton("▶", owner);
        last = new QPushButton("▶|", owner);
        first->setToolTip("第一张");
        previous->setToolTip("上一张");
        next->setToolTip("下一张");
        last->setToolTip("最后一张");
        for (auto* button : {first, previous, next, last}) button->setFixedWidth(30);
        frame = new QSpinBox(owner);
        frame->setObjectName("sequence-goto-frame");
        frame->setPrefix("第 ");
        frame->setSuffix(" 张");
        frame->setRange(0, 0);
        frame->setMaximumWidth(88);
        count = new QLabel("0 张", owner);
        count->setObjectName("sequence-count");
        navigation->addWidget(first);
        navigation->addWidget(previous);
        navigation->addWidget(frame);
        navigation->addWidget(count);
        navigation->addWidget(next);
        navigation->addWidget(last);
        layout->addLayout(navigation);

        auto* save_row = new QHBoxLayout;
        save_current = new QPushButton("保存当前张", owner);
        save_current->setObjectName("sequence-save-current");
        save_all = new QPushButton("保存全部修改", owner);
        save_all->setObjectName("sequence-save-all");
        save_row->addWidget(save_current);
        save_row->addWidget(save_all);
        layout->addLayout(save_row);

        QObject::connect(browse, &QPushButton::clicked, owner, [this] {
            attempt([&]{const QPointer<SequencePanel> alive(owner);const QString chosen=preference_directory("General",owner,"打开胶片文件夹",root);if(alive&&!chosen.isEmpty())alive->open_directory(chosen);});
        });
        QObject::connect(folders, &QComboBox::activated, owner, [this](int index) {
            const QString directory = folders->itemData(index).toString();
            if (!directory.isEmpty()) attempt([&]{show_directory(directory,true);});
        });
        QObject::connect(list, &QListWidget::currentRowChanged, owner, [this](int row) {
            activate(row);
        });
        QObject::connect(first, &QPushButton::clicked, owner, [this] { owner->navigate(SequenceNavigation::First); });
        QObject::connect(previous, &QPushButton::clicked, owner, [this] { owner->navigate(SequenceNavigation::Previous); });
        QObject::connect(next, &QPushButton::clicked, owner, [this] { owner->navigate(SequenceNavigation::Next); });
        QObject::connect(last, &QPushButton::clicked, owner, [this] { owner->navigate(SequenceNavigation::Last); });
        QObject::connect(frame, &QSpinBox::valueChanged, owner, [this](int value) {
            if (value > 0 && value - 1 != list->currentRow()) owner->go_to(value - 1);
        });
        QObject::connect(save_current, &QPushButton::clicked, owner, [this] {
            const QString selected = owner->current_path();
            if (!selected.isEmpty() && owner->save_current_requested)
                owner->save_current_requested(selected);
        });
        QObject::connect(save_all, &QPushButton::clicked, owner, [this] {
            if (owner->save_all_requested) owner->save_all_requested(owner->dirty_paths());
        });
        update_navigation();configured=true;
        const auto restored=preferences.value("Data/Browser/FolderPath").toString();if(QFileInfo(restored).isDir()){root=normalized_path(restored);populate_folder_selector();show_directory(root,false);}
    }

    ~Impl() { state->owner.store(nullptr, std::memory_order_release); }

    void populate_folder_selector() {
        folders->blockSignals(true);
        folders->clear();
        if (root.isEmpty()) {
            folders->blockSignals(false);
            return;
        }
        const QFileInfo root_info(root);
        folders->addItem(root_info.fileName().isEmpty() ? root : root_info.fileName(), root);
        QStringList children;
        const QDir directory(root);
        for (const auto& info : directory.entryInfoList(QDir::Dirs | QDir::Readable | QDir::NoDotAndDotDot,
                                                        QDir::NoSort))
            children.push_back(info.absoluteFilePath());
        try{const auto catalog=cut_film_directories(root);if(!catalog.isEmpty())children=catalog;}
        catch(const std::exception& e){information->setText(QString::fromUtf8(e.what()));}
        std::stable_sort(children.begin(), children.end(), natural_path_less);
        for (const auto& child : children) folders->addItem("↳ " + directory.relativeFilePath(child), child);
        folders->setCurrentIndex(0);
        folders->blockSignals(false);
    }

    void refresh_films(){
        if(root.isEmpty()||displayed_films_root==root)return;
        QList<QListWidget*> next_films;
        auto page=std::make_unique<QWidget>();
        auto* layout=new QVBoxLayout(page.get());
        // Each folder has a separate film and pixel scrollbar. The active
        // folder still owns navigation, saving and the document open callback.
        for(int f=0;f<folders->count();++f){
            const auto directory=folders->itemData(f).toString();
            auto frames=film_slots(directory);
            if(frames.isEmpty())frames=sequence_image_paths(directory);
            if(f==0&&frames.isEmpty())continue;
            layout->addWidget(new QLabel(QDir(root).relativeFilePath(directory),page.get()));
            auto* film=new QListWidget(page.get());film->setObjectName("browser-film");
            film->setProperty("directory",directory);
            film->setFlow(QListView::LeftToRight);film->setWrapping(false);film->setMovement(QListView::Static);
            film->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            film->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            film->setFixedHeight(65);layout->addWidget(film);next_films.append(film);
            for(const auto& frame:frames){auto* item=new QListWidgetItem(frame.isEmpty()?QString("—"):QFileInfo(frame).fileName(),film);
                item->setData(Qt::UserRole,frame);item->setSizeHint(QSize(106,42));}
            QObject::connect(film->horizontalScrollBar(),&QScrollBar::valueChanged,owner,[this,film](int value){
                if(!PreferenceSettings().value("Data/BrowseSettingDlg/LinkHScroll",0).toInt())return;
                for(auto* other:films)if(other!=film){
                    auto* bar=other->horizontalScrollBar();
                    // Keep the view's own scrolling signals active.
                    if(!syncing_films){QScopedValueRollback<bool> lock(syncing_films,true);bar->setValue(value);}
                }
            });
            QObject::connect(film,&QListWidget::itemActivated,owner,[this,directory,f](QListWidgetItem* item){attempt([&]{
                const auto path=item->data(Qt::UserRole).toString();
                if(path.isEmpty())return;folders->setCurrentIndex(f);show_directory(directory,false);
                const auto row=files.indexOf(path);if(row>=0){if(list->currentRow()==row)activate(row);else owner->go_to(row);}
            });});
        }
        layout->addStretch();films=std::move(next_films);films_page->setWidget(page.release());displayed_films_root=root;
    }
    bool syncing_films{};
    void delete_files(const QStringList& paths){
        const auto directory=current;
        const auto allowed=[&](const QString& path){
            const QFileInfo file(path);
            return !protected_from_removal(path)&&file.isFile()&&!file.isHidden()&&!file.isSymLink()&&file.canonicalPath()==directory&&
                files.contains(file.absoluteFilePath())&&!dirty_state.value(normalized_path(path),false)&&
                (!owner->path_is_open||!owner->path_is_open(path));
        };
        QStringList eligible;for(const auto& path:paths)if(allowed(path)&&!eligible.contains(path))eligible<<path;
        if(eligible.isEmpty())return;
        const QPointer<SequencePanel> alive(owner);
        const bool trash=PreferenceSettings().value("Data/BrowseSettingDlg/MoveTrash",1).toInt()!=0;
        if(PreferenceSettings().value("Data/BrowseSettingDlg/ShowAlertOnDelete",1).toInt()!=0){
            const auto prompt=(trash?QString("将 %1 个画稿移入废纸篓？"):QString("永久删除 %1 个画稿？")).arg(eligible.size());
            if(QMessageBox::question(owner,"删除画稿",prompt,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        }
        if(!alive||current!=directory)return;
        ++generation;pending.clear();
        QString failed;
        for(const auto& path:eligible){
            if(!allowed(path))continue;
            if(!(trash?QFile::moveToTrash(path):QFile::remove(path))){failed=path;break;}
        }
        displayed_films_root.clear();
        show_directory(directory,false);
        if(QFileInfo::exists(QDir(directory).filePath("cfinfo.cf6")))refresh_film_index(directory,*owner->close_queue);
        if(!failed.isEmpty())throw std::runtime_error(("删除失败："+failed).toStdString());
    }
    void show_directory(const QString& directory, bool activate_first) {
        const int old_row=list->currentRow();const auto previous_path=old_row>=0&&old_row<files.size()?files[old_row]:QString{};
        const auto destination=normalized_path(directory);
        if(native_preferences_root()){(void)retas::encode_native_preference_text(destination.toUtf8().toStdString(),native_preferences_encoding());for(const auto& old:history)(void)retas::encode_native_preference_text(old.toUtf8().toStdString(),native_preferences_encoding());}
        auto candidates=sequence_image_paths(destination);
        std::stable_sort(candidates.begin(),candidates.end(),[this](const QString& a,const QString& b){const QFileInfo left(a),right(b);int compare{};if(sort_flags&1)compare=natural_compare(left.fileName(),right.fileName());else if(sort_flags&2)compare=left.size()<right.size()?-1:left.size()>right.size()?1:0;else if(sort_flags&4)compare=QString::compare(left.suffix(),right.suffix(),Qt::CaseInsensitive);else if(sort_flags&8)compare=left.lastModified()<right.lastModified()?-1:left.lastModified()>right.lastModified()?1:0;if(!compare)compare=QString::compare(left.fileName(),right.fileName());return sort_flags&0x1000?compare>0:compare<0;});
        if(configured)PreferenceSettings().setValue("Data/Browser/FolderPath",destination);
        current=destination;files=std::move(candidates);
        if(configured){history.removeAll(current);history.prepend(current);while(history.size()>256)history.removeLast();PreferenceSettings saved;saved.setValue("Data/Browser/BrowsePathCount",history.size());const QSignalBlocker guard(recent);recent->clear();recent->addItem("最近的文件夹");for(int i=0;i<history.size();++i){saved.setValue("Data/Browser/BrowsePath"+QString::number(i+1),history[i]);recent->addItem(history[i],history[i]);}}
        dirty.clear();
        dirty.reserve(files.size());
        for (const auto& file : files) dirty.push_back(dirty_state.value(normalized_path(file), false));
        ++generation;
        pending.clear();
        if(browser_tabs->currentIndex()==1)refresh_films();
        list->blockSignals(true);
        list->clear();{const QSignalBlocker detail_guard(details);details->clear();
        for (int row = 0; row < files.size(); ++row) {
            auto* item = new QListWidgetItem(QFileInfo(files[row]).fileName(), list);
            const QFileInfo info(files[row]);auto* detail=new QTreeWidgetItem(details,{info.fileName(),QString::number(info.size()),info.suffix().toUpper(),info.lastModified().toString(Qt::ISODate)});detail->setData(0,Qt::UserRole,files[row]);
            item->setData(Qt::UserRole, files[row]);
            item->setData(Qt::UserRole + 1, dirty[row]);
            const QString name = QFileInfo(files[row]).fileName();
            item->setText(dirty[row] ? "●  " + name : name);
            item->setToolTip(files[row] + (dirty[row] ? "\n尚未保存" : QString{}));
            pending.push_back({generation, row, files[row],PreferenceSettings().value("Data/BrowseSettingDlg/WriteThumbnail",1).toInt()!=0,PreferenceSettings().value("PrefInfo/RasterDPI",144).toDouble(),svd_import_settings()});
        }
        const int selected=activate_first?(files.isEmpty()?-1:0):int(files.indexOf(previous_path));list->setCurrentRow(selected);details->setCurrentItem(selected>=0?details->topLevelItem(selected):nullptr);
        list->blockSignals(false);}
        const int selected=list->currentRow();
        frame->blockSignals(true);
        frame->setRange(selected<0?0:1,files.size());frame->setValue(selected+1);
        frame->blockSignals(false);
        count->setText(QString("%1 张").arg(files.size()));
        update_navigation();
        dispatch_thumbnails();
        if (activate_first && !files.isEmpty()) activate(0);
    }

    void activate(int row) {
        if (row < 0 || row >= files.size()) {
            update_navigation();
            return;
        }
        frame->blockSignals(true);
        frame->setValue(row + 1);
        frame->blockSignals(false);
        update_navigation();{const QSignalBlocker guard(details);details->setCurrentItem(details->topLevelItem(row));}information->setText(files[row]);
        if (owner->file_activated) owner->file_activated(files[row]);
    }

    void update_navigation() {
        const int row = list ? list->currentRow() : -1;
        const bool has = !files.isEmpty();
        first->setEnabled(has && row != 0);
        previous->setEnabled(has && row >= 0 && (row > 0 || PreferenceSettings().value("PrefInfo/LoopClick",1).toInt()!=0));
        next->setEnabled(has && row >= 0 && (row + 1 < files.size() || PreferenceSettings().value("PrefInfo/LoopClick",1).toInt()!=0));
        last->setEnabled(has && row >= 0 && row + 1 < files.size());
        frame->setEnabled(has);
        save_current->setEnabled(has && row >= 0);
        save_all->setEnabled(std::any_of(dirty_state.cbegin(), dirty_state.cend(),
                                         [](bool value) { return value; }));
    }

    void refresh_row(int row) {
        if (row < 0 || row >= files.size()) return;
        if (auto* item = list->item(row)) {
            const QString name = QFileInfo(files[row]).fileName();
            item->setText(dirty[row] ? "●  " + name : name);
            item->setData(Qt::UserRole + 1, dirty[row]);
            item->setToolTip(files[row] + (dirty[row] ? "\n尚未保存" : QString{}));
        }
    }

    void dispatch_thumbnails() {
        if(!state->owner.load(std::memory_order_acquire))return;
        while (active_jobs < 2 && !pending.empty()) {
            PendingThumbnail task = std::move(pending.front());
            pending.pop_front();
            ++active_jobs;
            auto shared_state = state;
            QThreadPool::globalInstance()->start([task = std::move(task), shared_state]() mutable {
                ThumbnailResult result;
                try {
                    auto bytes=thumbnail_source(task.path);const auto extension=QFileInfo(task.path).suffix().toLower();const auto container=extension=="cel"?retas::ModelThumbnailContainer::Cel:extension=="dga"?retas::ModelThumbnailContainer::Dga:retas::ModelThumbnailContainer::Generic;
                    auto thumbnail=extension=="svd"?std::optional<retas::ModelThumbnail>{}:retas::read_model_thumbnail(bytes,container);bool generated{};
                    if(!thumbnail){const auto raster=container==retas::ModelThumbnailContainer::Generic?decode_image(extension,bytes,{-1,0,task.raster_dpi,task.svd}):retas::decode_cel(bytes).composite();thumbnail=retas::make_model_thumbnail(raster);generated=true;}
                    if(thumbnail->image)result.image=make_thumbnail(*thumbnail->image);
                    if(extension!="svd"&&task.write_thumbnail&&generated&&container==retas::ModelThumbnailContainer::Generic&&thumbnail->image){result.replacement=retas::store_model_thumbnail(bytes,*thumbnail);result.source=std::move(bytes);}
                    if(result.image.isNull())result.message="无法生成缩略图";
                } catch (const std::exception& exception) {
                    result.message = QString::fromUtf8(exception.what());
                }
                auto* application = QCoreApplication::instance();
                if (!application || !shared_state->owner.load(std::memory_order_acquire)) return;
                QMetaObject::invokeMethod(application,
                    [task = std::move(task), result = std::move(result), shared_state]() mutable {
                        auto* guarded_owner = shared_state->owner.load(std::memory_order_acquire);
                        if (!guarded_owner) return;
                        guarded_owner->impl_->thumbnail_finished(task, std::move(result));
                    }, Qt::QueuedConnection);
            });
        }
    }

    void thumbnail_finished(const PendingThumbnail& task, ThumbnailResult result) {
        active_jobs = std::max(0, active_jobs - 1);
        if (task.generation == generation && task.row >= 0 && task.row < files.size() &&
            files[task.row] == task.path) {
            if(!result.replacement.empty()&&!dirty_state.value(task.path,false))try{
                const QPointer<SequencePanel> alive(owner);publish_thumbnail_cache(task.path,result.source,result.replacement,[alive,task]{return alive&&alive->impl_->generation==task.generation&&!alive->impl_->dirty_state.value(task.path,false);});
            }catch(const std::exception& e){result.message=QString::fromUtf8(e.what());}
            if (auto* item = list->item(task.row)) {
                if (!result.image.isNull()){const auto icon=QIcon(QPixmap::fromImage(result.image));item->setIcon(icon);if(auto* row=details->topLevelItem(task.row))row->setIcon(0,icon);}
                if(!result.message.isEmpty())item->setToolTip(item->toolTip() + "\n缩略图：" + result.message);
            }
        }
        dispatch_thumbnails();
    }
};

SequencePanel::SequencePanel(QWidget* parent) : QWidget(parent), impl_(std::make_unique<Impl>(this)) {close_queue=std::make_shared<NativeOwnerCloseQueue>();impl_->state->owner.store(this,std::memory_order_release);impl_->dispatch_thumbnails();}
SequencePanel::~SequencePanel() = default;

namespace {
class FrameThumbnail final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&)const override{return {68,52};}
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        painter->save();
        const bool selected=option.state.testFlag(QStyle::State_Selected);
        painter->fillRect(option.rect,selected?option.palette.highlight():option.palette.base());
        const auto icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        icon.paint(painter,option.rect.adjusted(2,2,-2,-15));
        painter->setPen(selected?option.palette.highlightedText().color():option.palette.text().color());
        painter->drawText(option.rect.adjusted(1,1,-1,-1),Qt::AlignBottom|Qt::AlignHCenter,QString::number(index.row()+1));
        painter->restore();
    }
};
}
QWidget* SequencePanel::make_previewer(QWidget* parent){
    auto* view=new QListView(parent);view->setObjectName("sequence-previewer");
    view->setViewMode(QListView::IconMode);view->setResizeMode(QListView::Adjust);
    view->setMovement(QListView::Static);view->setUniformItemSizes(true);
    view->setItemDelegate(new FrameThumbnail(view));view->setModel(impl_->list->model());
    view->setSelectionModel(impl_->list->selectionModel());
    connect(view->selectionModel(),&QItemSelectionModel::currentChanged,view,[view](const QModelIndex& index){if(index.isValid())view->scrollTo(index);});
    return view;
}
bool SequencePanel::open_directory(const QString& directory) {
    const QPointer<SequencePanel> alive(this);const auto notify=error;try{
    const QFileInfo info(directory);
    if (!info.exists() || !info.isDir() || !info.isReadable()) {
        if (error) error("文件夹不存在或无法读取：" + directory);
        return false;
    }
    const auto normalized=normalized_path(directory);if(native_preferences_root())(void)retas::encode_native_preference_text(normalized.toUtf8().toStdString(),native_preferences_encoding());
    impl_->displayed_films_root.clear();
    impl_->root = normalized;
    impl_->populate_folder_selector();
    impl_->show_directory(impl_->root, true);
    return alive&&impl_->root==normalized&&impl_->current==normalized;
    }catch(const std::exception& e){if(alive&&notify)try{notify(QString::fromUtf8(e.what()));}catch(...){}}
    return false;
}

QString SequencePanel::root_directory() const { return impl_->root; }
QString SequencePanel::current_directory() const { return impl_->current; }
QString SequencePanel::current_path() const {
    const int row = impl_->list->currentRow();
    return row >= 0 && row < impl_->files.size() ? impl_->files[row] : QString{};
}
QStringList SequencePanel::paths() const { return impl_->files; }
QStringList SequencePanel::dirty_paths() const {
    QStringList result;
    for (auto entry = impl_->dirty_state.cbegin(); entry != impl_->dirty_state.cend(); ++entry)
        if (entry.value()) result.push_back(entry.key());
    std::stable_sort(result.begin(), result.end(), natural_path_less);
    return result;
}
int SequencePanel::current_index() const { return impl_->list->currentRow(); }

bool SequencePanel::navigate(SequenceNavigation direction) {
    if (impl_->files.isEmpty()) return false;
    const int current = std::max(0, impl_->list->currentRow());
    int target = current;
    const bool loop=PreferenceSettings().value("PrefInfo/LoopClick",1).toInt()!=0;
    switch (direction) {
    case SequenceNavigation::First: target = 0; break;
    case SequenceNavigation::Previous: target = current==0&&loop?int(impl_->files.size())-1:std::max(0, current - 1); break;
    case SequenceNavigation::Next: target = current+1==impl_->files.size()&&loop?0:std::min(int(impl_->files.size()) - 1, current + 1); break;
    case SequenceNavigation::Last: target = int(impl_->files.size()) - 1; break;
    }
    if (target == impl_->list->currentRow()) return false;
    return go_to(target);
}

bool SequencePanel::go_to(int zero_based_index) {
    if (zero_based_index < 0 || zero_based_index >= impl_->files.size()) return false;
    if (impl_->list->currentRow() == zero_based_index) return false;
    impl_->list->setCurrentRow(zero_based_index);
    impl_->list->scrollToItem(impl_->list->item(zero_based_index), QAbstractItemView::PositionAtCenter);
    return true;
}

void SequencePanel::update_dirty(const QString& path, bool value) {
    const QString normalized = normalized_path(path);
    impl_->dirty_state.insert(normalized, value);
    for (int row = 0; row < impl_->files.size(); ++row) {
        if (normalized_path(impl_->files[row]) != normalized) continue;
        impl_->dirty[row] = value;
        impl_->refresh_row(row);
        break;
    }
    impl_->update_navigation();
}

void SequencePanel::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void SequencePanel::dropEvent(QDropEvent* event) {
    const QPointer<SequencePanel> alive(this);const auto notify=error;try{
    for (const auto& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isDir()) {
            open_directory(info.absoluteFilePath());
            event->acceptProposedAction();
            return;
        }
        if (!info.isFile()) continue;
        const QString selected = normalized_path(info.absoluteFilePath());
        const QStringList candidates = sequence_image_paths(info.absolutePath());
        const auto selected_entry = std::find_if(candidates.cbegin(), candidates.cend(), [&](const QString& candidate) {
            return normalized_path(candidate) == selected;
        });
        if (selected_entry == candidates.cend()) continue;
        const auto folder=normalized_path(info.absolutePath());if(native_preferences_root())(void)retas::encode_native_preference_text(folder.toUtf8().toStdString(),native_preferences_encoding());impl_->root=folder;
        impl_->populate_folder_selector();
        impl_->show_directory(impl_->root, false);
        for (int row = 0; row < impl_->files.size(); ++row) {
            if (normalized_path(impl_->files[row]) != selected) continue;
            if (impl_->list->currentRow() == row) impl_->activate(row);
            else go_to(row);
            break;
        }
        event->acceptProposedAction();
        return;
    }
    }catch(const std::exception& e){if(alive&&notify)try{notify(QString::fromUtf8(e.what()));}catch(...){}}
}

} // namespace paintman
