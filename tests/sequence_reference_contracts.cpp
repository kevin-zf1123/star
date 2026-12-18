#include "panels/reference_panel.hpp"
#include "panels/sequence_panel.hpp"
#include "retas/raster.hpp"
#include <QApplication>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QImage>
#include <QListWidget>
#include <QMimeData>
#include <QPoint>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrl>
#include <climits>
#include <memory>
#include <stdexcept>

namespace {

int checks{};

void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

QString write_png(const QString& directory, const QString& name, QRgb color) {
    QImage image(3, 2, QImage::Format_ARGB32);
    image.fill(color);
    const QString path = directory + "/" + name;
    if (!image.save(path, "PNG")) throw std::runtime_error("could not create PNG fixture");
    return path;
}

QByteArray bytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("could not read fixture");
    return file.readAll();
}

void drop_local_file(QWidget& target, const QString& path) {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(2, 2), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &enter);
    QDropEvent drop(QPointF(2, 2), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &drop);
}

} // namespace

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    application.setOrganizationName("PaintManContractTests");
    application.setApplicationName("SequenceReference");
    QTemporaryDir settings_directory;
    QTemporaryDir fixtures;
    if (!settings_directory.isValid() || !fixtures.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_directory.path());
    QSettings().clear();
    QSettings().setValue("PrefInfo/LoopClick",0);

    try {
        QDir root(fixtures.path());
        check(root.mkdir("nested"), "nested fixture directory");
        const QString a10 = write_png(fixtures.path(), "a10.png", qRgba(10, 20, 30, 255));
        const QString a02 = write_png(fixtures.path(), "a02.png", qRgba(2, 20, 30, 255));
        const QString a1 = write_png(fixtures.path(), "a1.png", qRgba(1, 20, 30, 255));
        const QString a2 = write_png(fixtures.path(), "a2.png", qRgba(2, 40, 60, 255));
        write_png(fixtures.path() + "/nested", "a3.png", qRgba(3, 20, 30, 255));
        QFile ignored(fixtures.path() + "/notes.txt");
        check(ignored.open(QIODevice::WriteOnly), "unsupported fixture create");
        ignored.write("not an image");
        ignored.close();

        const auto ordered = paintman::sequence_image_paths(fixtures.path());
        check(ordered.size() == 4, "sequence retains supported files and does not recurse");
        check(QFileInfo(ordered[0]).fileName() == "a1.png", "natural sort first");
        check(QFileInfo(ordered[1]).fileName() == "a02.png", "natural equal-number deterministic tie");
        check(QFileInfo(ordered[2]).fileName() == "a2.png", "natural equal-number retains both files");
        check(QFileInfo(ordered[3]).fileName() == "a10.png", "natural sort uses numeric run");

        const QByteArray a2_before = bytes(a2);
        paintman::SequencePanel sequence;
        QStringList activated;
        sequence.file_activated = [&](const QString& path) { activated.push_back(path); };
        sequence.open_directory(fixtures.path());
        check(sequence.paths() == ordered, "panel exposes sorted current-directory sequence");
        check(sequence.current_index() == 0 && sequence.current_path() == ordered[0],
              "opening a directory activates its first frame");
        check(activated.size() == 1 && activated.back() == ordered[0], "first frame callback");
        check(!sequence.navigate(paintman::SequenceNavigation::Previous), "previous clamps at first frame");
        check(sequence.navigate(paintman::SequenceNavigation::Next), "next frame navigation");
        check(sequence.current_path() == ordered[1], "next selects second frame");
        check(sequence.navigate(paintman::SequenceNavigation::Last), "last frame navigation");
        check(sequence.current_path() == a10, "last selects numeric last frame");
        check(!sequence.navigate(paintman::SequenceNavigation::Next), "next clamps at last frame");
        QSettings().setValue("PrefInfo/LoopClick",1);
        check(sequence.navigate(paintman::SequenceNavigation::Next)&&sequence.current_index()==0,"enabled LoopClick wraps last to first");
        check(sequence.navigate(paintman::SequenceNavigation::Previous)&&sequence.current_index()==3,"enabled LoopClick wraps first to last");
        QSettings().setValue("PrefInfo/LoopClick",0);
        check(!sequence.go_to(-1) && !sequence.go_to(99), "goto rejects out-of-range positions");

        sequence.update_dirty(a2, true);
        auto* list = sequence.findChild<QListWidget*>("sequence-file-list");
        check(list != nullptr, "sequence list is discoverable for UI integration");
        check(list->item(2)->data(Qt::UserRole + 1).toBool(), "dirty state is attached to matching row");
        check(list->item(2)->text().startsWith(QString::fromUtf8("●")), "dirty row is visibly marked");
        QString save_current_path;
        QStringList save_all_paths;
        sequence.save_current_requested = [&](const QString& path) { save_current_path = path; };
        sequence.save_all_requested = [&](const QStringList& paths) { save_all_paths = paths; };
        sequence.findChild<QPushButton*>("sequence-save-current")->click();
        sequence.findChild<QPushButton*>("sequence-save-all")->click();
        check(save_current_path == a10, "save-current request names the selected frame without writing it");
        check(save_all_paths == QStringList{QFileInfo(a2).canonicalFilePath()},
              "save-all request contains only dirty source paths");
        sequence.update_dirty(a2, false);
        check(!list->item(2)->data(Qt::UserRole + 1).toBool(), "dirty state can be cleared");
        sequence.update_dirty(a2, true);
        sequence.open_directory(fixtures.path() + "/nested");
        sequence.open_directory(fixtures.path());
        check(list->item(2)->data(Qt::UserRole + 1).toBool(), "dirty state survives browsing another directory");
        sequence.update_dirty(a2, false);
        check(bytes(a2) == a2_before, "sequence navigation and dirty display never mutate source files");

        sequence.open_directory(fixtures.path() + "/nested");
        auto* save_all = sequence.findChild<QPushButton*>("sequence-save-all");
        sequence.update_dirty(a2, true);
        check(save_all->isEnabled(), "off-screen dirty frame enables save-all request");
        save_all_paths.clear();
        save_all->click();
        check(save_all_paths == QStringList{QFileInfo(a2).canonicalFilePath()},
              "save-all includes dirty frames outside the displayed directory");
        sequence.update_dirty(a2, false);
        check(!save_all->isEnabled(), "clearing last off-screen dirty frame disables save-all request");
        QThreadPool::globalInstance()->waitForDone();
        application.processEvents();
        check(sequence.paths().size() == 1 && QFileInfo(sequence.current_path()).fileName() == "a3.png",
              "stale thumbnail completion cannot restore the previous folder");
        activated.clear();
        const QString directory_before_unsupported_drop = sequence.current_directory();
        drop_local_file(sequence, ignored.fileName());
        check(sequence.current_directory() == directory_before_unsupported_drop && activated.isEmpty(),
              "dropping an unsupported file does not switch or activate a sequence");
        drop_local_file(sequence, a2);
        check(activated == QStringList{QFileInfo(a2).canonicalFilePath()},
              "dropping a non-first frame activates only that frame once");
        {
            auto transient = std::make_unique<paintman::SequencePanel>();
            transient->open_directory(fixtures.path());
        }
        QThreadPool::globalInstance()->waitForDone();
        application.processEvents();
        check(true, "queued thumbnail completions tolerate panel destruction");

        {
            paintman::ReferencePanel defaults;
            check(!defaults.auto_load() && defaults.scale() == 1.0 && defaults.offset() == QPointF{},
                  "Sub Palette starts from original 100-percent, zero-offset and autoload-off defaults");
        }
        QSettings().clear();
        QSettings initial;
        initial.beginGroup("SubPalette");
        initial.setValue("AutoLoad", false);
        initial.setValue("Scale", 2.5);
        initial.setValue("Offset", QPointF(3.4, -4.6));
        initial.endGroup();
        initial.sync();

        const QByteArray a1_before = bytes(a1);
        paintman::ReferencePanel reference;
        check(reference.scale() == 2.0 && reference.offset() == QPointF(3.4, -4.6),
              "Sub Palette reads the early rebuild floating-scale settings as a migration fallback");
        reference.open_file(a1);
        check(reference.current_path() == QFileInfo(a1).canonicalFilePath(), "reference stores canonical source path");
        check(reference.reference_paths().size() == 4, "reference discovers direct sibling images");
        auto* reference_selector = reference.findChild<QComboBox*>("reference-selector");
        auto* reference_goto = reference.findChild<QSpinBox*>("reference-goto");
        check(reference_selector && reference_goto && reference_selector->count() == 4,
              "reference exposes an explicit sibling selector and numbered jump");
        reference_selector->activated(2);
        check(reference.current_path() == QFileInfo(a2).canonicalFilePath() && reference_goto->value() == 3,
              "selecting a sibling updates the reference and numbered position");
        reference_goto->setValue(1);
        check(reference.current_path() == QFileInfo(a1).canonicalFilePath() && reference_selector->currentIndex() == 0,
              "numbered jump loads the requested sibling and updates the selector");
        const auto loaded = reference.pixel_at(0, 0);
        check(loaded && *loaded == retas::Pixel::rgba8(1, 20, 30, 255), "reference reads exact RGBA source pixel");

        retas::Raster precise(2, 1, 64);
        const retas::Pixel expected{0x1234, 0x5678, 0x9abc, 0xdef0};
        precise.set_pixel(1, 0, expected);
        reference.set_reference(precise, "当前画稿");
        retas::Pixel picked{};
        bool add_to_palette{};
        int picked_count{};
        reference.color_picked = [&](retas::Pixel pixel, bool add) {
            picked = pixel;
            add_to_palette = add;
            ++picked_count;
        };
        int current_reference_requests{};
        reference.current_reference_requested = [&] { ++current_reference_requests; };
        reference.findChild<QPushButton*>("reference-use-current")->click();
        check(current_reference_requests == 1, "current-reference button delegates registration to its document owner");
        reference.set_add_color(true);
        check(reference.pick_pixel(1, 0), "in-bounds reference pixel can be picked");
        check(picked_count == 1 && picked == expected && add_to_palette,
              "pixel callback preserves all four 16-bit channels and add-color mode");
        check(!reference.pick_pixel(-1, 0) && picked_count == 1, "out-of-bounds pick has no callback");
        check(reference.reference() && reference.reference()->same_pixels(precise),
              "display and picking do not alter registered current raster");
        const QString before_failed_path = reference.current_path();
        const QString before_failed_name = reference.current_name();
        const QStringList before_failed_siblings = reference.reference_paths();
        const int before_failed_index = reference.current_index();
        const retas::Raster before_failed_raster = *reference.reference();
        QFile broken(fixtures.path() + "/broken.png");
        check(broken.open(QIODevice::WriteOnly), "broken reference fixture create");
        broken.write("not a png");
        broken.close();
        reference.open_files({broken.fileName()});
        check(reference.current_path() == before_failed_path && reference.current_name() == before_failed_name &&
              reference.reference_paths() == before_failed_siblings && reference.current_index() == before_failed_index &&
              reference.reference() && reference.reference()->same_pixels(before_failed_raster),
              "failed reference decode leaves path, name, sibling index and raster intact");

        reference.open_file(a1);
        check(!reference.navigate(-1), "reference previous clamps at first sibling");
        check(reference.navigate(1), "reference advances through naturally sorted siblings");
        check(QFileInfo(reference.current_path()).fileName() == "a02.png", "reference sibling order matches film order");
        reference.set_view_transform(2.5, QPointF(17.0, -9.0));
        reference.set_sync_scroll(true);
        check(reference.scale() == 2.5 && reference.offset() == QPointF(17.0, -9.0),
              "reference transform is retained without changing image data");
        check(reference.sync_scroll() && reference.add_color(), "reference options are independently retained");
        check(bytes(a1) == a1_before, "reference load, pick, navigation and transform never mutate source files");

        QSettings persisted;
        persisted.beginGroup("Data/SubPalette");
        check(persisted.value("LastImagePath").toString() == reference.current_path(), "reference persists current source path");
        check(persisted.value("Scale").toInt() == 7, "reference persists the nearest original scale-table index");
        check(persisted.value("Offset").toPoint() == QPoint(17, -9), "reference persists integer POINT offset");
        check(persisted.value("Scale").metaType().id() == QMetaType::Int &&
                  persisted.value("Offset").metaType().id() == QMetaType::QPoint &&
                  persisted.value("AutoLoad").metaType().id() == QMetaType::Int,
              "Sub Palette emits original integer Scale/flags and POINT value types");
        check(persisted.value("SinkScroll").toBool() && persisted.value("AddColor").toBool(),
              "reference persists sync-scroll and add-color options");
        persisted.endGroup();

        QSettings autoload_settings;
        autoload_settings.beginGroup("Data/SubPalette");
        autoload_settings.setValue("AutoLoad", true);
        autoload_settings.setValue("LastImagePath", a1);
        autoload_settings.endGroup();
        autoload_settings.sync();
        {
            paintman::ReferencePanel restored;
            application.processEvents();
            check(restored.current_path() == QFileInfo(a1).canonicalFilePath() &&
                  restored.pixel_at(0, 0) == retas::Pixel::rgba8(1, 20, 30, 255) &&
                  restored.scale() == 2.0 && restored.offset() == QPointF(17, -9),
                  "enabled autoload restores the persisted reference file");
        }
        paintman::ReferencePanel autoload_race;
        autoload_race.set_reference(precise, "同步登记的当前画稿");
        application.processEvents();
        check(autoload_race.current_name() == "同步登记的当前画稿" &&
              autoload_race.reference() && autoload_race.reference()->same_pixels(precise),
              "deferred autoload cannot overwrite a newer synchronous reference");
        QSettings disable_settings;
        disable_settings.beginGroup("Data/SubPalette");
        disable_settings.setValue("AutoLoad", true);
        disable_settings.setValue("LastImagePath", a1);
        disable_settings.endGroup();
        disable_settings.sync();
        paintman::ReferencePanel disabled_autoload;
        disabled_autoload.set_auto_load(false);
        application.processEvents();
        check(!disabled_autoload.reference() && disabled_autoload.current_path().isEmpty(),
              "disabling autoload cancels the deferred persisted-reference load");
        paintman::ReferencePanel automatic_previous;
        automatic_previous.set_auto_load(true);
        check(automatic_previous.auto_load() && automatic_previous.auto_load_previous_for(a02) &&
              automatic_previous.current_path() == QFileInfo(a1).canonicalFilePath(),
              "automatic reference mode loads the preceding naturally sorted sibling");
        check(root.mkdir("navigation"), "reference navigation fixture directory");
        const QString n1 = write_png(fixtures.path() + "/navigation", "n1.png", qRgba(1, 1, 1, 255));
        const QString n2 = write_png(fixtures.path() + "/navigation", "n2.png", qRgba(2, 2, 2, 255));
        paintman::ReferencePanel navigation_bounds;
        navigation_bounds.set_auto_load(false);
        navigation_bounds.open_file(n1);
        check(navigation_bounds.navigate(INT_MAX) && navigation_bounds.current_path() == QFileInfo(n2).canonicalFilePath(),
              "extreme positive reference navigation clamps at the final sibling without overflow");
        check(!navigation_bounds.navigate(INT_MAX), "extreme positive navigation clamps at final boundary");
        check(navigation_bounds.navigate(INT_MIN) && navigation_bounds.current_path() == QFileInfo(n1).canonicalFilePath(),
              "extreme negative reference navigation clamps at the first sibling without overflow");
    } catch (const std::exception& exception) {
        qCritical("contract %d failed: %s", checks, exception.what());
        QThreadPool::globalInstance()->waitForDone();
        return 1;
    }

    QThreadPool::globalInstance()->waitForDone();
    application.processEvents();
    qInfo("%d sequence/reference contracts passed", checks);
    return 0;
}
