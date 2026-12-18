#include "../dialogs/preference_file_dialog.hpp"
#include "reference_panel.hpp"

#include "../io/image_io.hpp"
#include "../platform_paths.hpp"
#include "sequence_panel.hpp"
#include "retas/document.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPoint>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace paintman {
namespace {

constexpr std::array reference_scales{
    0.0625, 0.0833, 0.125, 0.1666, 0.25, 0.5, 1.0,
    2.0, 4.0, 6.0, 8.0, 12.0, 16.0,
};

int nearest_scale_index(double scale) {
    int best = 0;
    for (int index = 1; index < int(reference_scales.size()); ++index)
        if (std::abs(reference_scales[index] - scale) <
            std::abs(reference_scales[best] - scale)) best = index;
    return best;
}

QString normalized_path(const QString& path) {
    QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

retas::Raster load_reference_raster(const QString& path) {
    const QString extension = QFileInfo(path).suffix().toLower();
    if (extension == "cel" || extension == "dga")
        return retas::decode_cel(retas::read_file(native_path(path))).composite();
    return read_image_file(path);
}

QImage reference_image(const retas::Raster& raster) {
    QImage image(raster.width, raster.height, QImage::Format_ARGB32);
    if (image.isNull()) return {};
    image.fill(Qt::transparent);
    for (const auto& [position, bytes] : raster.tiles) {
        const int x0 = position.x * retas::Raster::tile_side;
        const int y0 = position.y * retas::Raster::tile_side;
        const int right = std::min(raster.width, x0 + retas::Raster::tile_side);
        const int bottom = std::min(raster.height, y0 + retas::Raster::tile_side);
        for (int y = y0; y < bottom; ++y) {
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            if (raster.depth == 32 && raster.color_order == 3) {
                std::memcpy(row + x0,
                            bytes->data() + std::size_t(y - y0) * retas::Raster::tile_side * 4,
                            std::size_t(right - x0) * 4);
            } else {
                for (int x = x0; x < right; ++x) {
                    const auto pixel = raster.pixel(x, y);
                    row[x] = qRgba(pixel.r / 257, pixel.g / 257,
                                   pixel.b / 257, pixel.a / 257);
                }
            }
        }
    }
    return image;
}

} // namespace

struct ReferencePanel::Impl {
    class View final : public QWidget {
    public:
        explicit View(Impl* implementation, QWidget* parent)
            : QWidget(parent), impl(implementation) {
            setObjectName("reference-image-view");
            setMinimumSize(180, 150);
            setMouseTracking(true);
            setFocusPolicy(Qt::StrongFocus);
            setCursor(Qt::CrossCursor);
        }

        QPointF image_origin(double requested_scale) const {
            return QPointF((width() - impl->image.width() * requested_scale) / 2.0,
                           (height() - impl->image.height() * requested_scale) / 2.0) + impl->view_offset;
        }

        QPointF document_point(QPointF point) const {
            if (impl->view_scale <= 0) return {};
            return (point - image_origin(impl->view_scale)) / impl->view_scale;
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter painter(this);
            painter.fillRect(rect(), QColor(46, 46, 46));
            if (impl->image.isNull()) {
                painter.setPen(QColor(190, 194, 201));
                painter.drawText(rect(), Qt::AlignCenter, "拖入色见本，或点击“打开”…");
                return;
            }
            const QPointF origin = image_origin(impl->view_scale);
            const QRectF canvas(origin, QSizeF(impl->image.width() * impl->view_scale,
                                               impl->image.height() * impl->view_scale));
            painter.fillRect(canvas.adjusted(3, 3, 3, 3), QColor(22, 24, 28));
            painter.fillRect(canvas, Qt::white);
            painter.save();
            painter.setClipRect(canvas);
            painter.translate(origin);
            painter.scale(impl->view_scale, impl->view_scale);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, impl->view_scale < 1.0);
            painter.drawImage(QPointF{}, impl->image);
            painter.restore();
        }

        void mousePressEvent(QMouseEvent* event) override {
            const bool hand_modifier = event->modifiers().testFlag(Qt::ControlModifier) ||
                                       event->modifiers().testFlag(Qt::MetaModifier);
            if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton ||
                (event->button() == Qt::LeftButton && hand_modifier)) {
                panning = true;
                pan_button = event->button();
                pan_start = event->position();
                offset_before = impl->view_offset;
                setCursor(Qt::ClosedHandCursor);
                event->accept();
                return;
            }
            if (event->button() == Qt::LeftButton) {
                picking = true;
                pick(event->position());
                event->accept();
            }
        }

        void mouseMoveEvent(QMouseEvent* event) override {
            if (panning) {
                impl->set_transform(impl->view_scale, offset_before + event->position() - pan_start, true);
                return;
            }
            if (picking && (event->buttons() & Qt::LeftButton)) pick(event->position());
        }

        void mouseReleaseEvent(QMouseEvent* event) override {
            if (event->button() == pan_button && panning) {
                panning = false;
                setCursor(Qt::CrossCursor);
                event->accept();
            }
            if (event->button() == Qt::LeftButton) picking = false;
        }

        void wheelEvent(QWheelEvent* event) override {
            if (impl->image.isNull() || event->angleDelta().y() == 0) return;
            const QPointF anchor = document_point(event->position());
            int index = nearest_scale_index(impl->view_scale);
            if (event->angleDelta().y() > 0 && reference_scales[index] <= impl->view_scale)
                index = std::min(index + 1, int(reference_scales.size()) - 1);
            else if (event->angleDelta().y() < 0 && reference_scales[index] >= impl->view_scale)
                index = std::max(index - 1, 0);
            const double next_scale = reference_scales[index];
            const QPointF centered((width() - impl->image.width() * next_scale) / 2.0,
                                   (height() - impl->image.height() * next_scale) / 2.0);
            const QPointF next_offset = event->position() - centered - anchor * next_scale;
            impl->set_transform(next_scale, next_offset, true);
            event->accept();
        }

    private:
        Impl* impl{};
        bool panning{};
        bool picking{};
        Qt::MouseButton pan_button{Qt::NoButton};
        QPointF pan_start;
        QPointF offset_before;

        void pick(QPointF position) {
            const QPointF point = document_point(position);
            impl->owner->pick_pixel(int(std::floor(point.x())), int(std::floor(point.y())));
        }
    };

    ReferencePanel* owner{};
    QPushButton* open{};
    QPushButton* use_current{};
    QPushButton* previous{};
    QPushButton* next{};
    QPushButton* fit{};
    QLabel* title{};
    QLabel* position{};
    QComboBox* selector{};
    QSpinBox* goto_box{};
    QCheckBox* restore{};
    QCheckBox* synchronize{};
    QCheckBox* add{};
    View* view{};
    std::optional<retas::Raster> raster;
    QImage image;
    QString name;
    QString path;
    QStringList siblings;
    int sibling_index{-1};
    double view_scale{1.0};
    QPointF view_offset;
    quint64 reference_generation{};

    explicit Impl(ReferencePanel* panel) : owner(panel) {
        owner->setObjectName("reference-panel");
        owner->setAcceptDrops(true);
        owner->setMinimumWidth(260);
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(5, 5, 5, 5);

        auto* top = new QHBoxLayout;
        open = new QPushButton("打开…", owner);
        open->setObjectName("reference-open");
        use_current = new QPushButton("当前", owner);
        use_current->setObjectName("reference-use-current");
        previous = new QPushButton("◀", owner);
        next = new QPushButton("▶", owner);
        fit = new QPushButton("适合", owner);
        previous->setToolTip("上一张色见本");
        next->setToolTip("下一张色见本");
        fit->setToolTip("使色见本适合面板");
        use_current->setToolTip("将当前画稿登记为色见本");
        open->setFixedWidth(64);
        use_current->setFixedWidth(48);
        previous->setFixedWidth(30);
        next->setFixedWidth(30);
        fit->setFixedWidth(48);
        title = new QLabel("未载入色见本", owner);
        title->setObjectName("reference-current-name");
        title->setTextInteractionFlags(Qt::TextSelectableByMouse);
        top->addWidget(open);
        top->addWidget(use_current);
        top->addWidget(previous);
        top->addWidget(next);
        top->addWidget(fit);
        top->addStretch();
        layout->addLayout(top);
        layout->addWidget(title);

        auto* reference_navigation = new QHBoxLayout;
        selector = new QComboBox(owner);
        selector->setObjectName("reference-selector");
        selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        selector->setMinimumContentsLength(12);
        goto_box = new QSpinBox(owner);
        goto_box->setObjectName("reference-goto");
        goto_box->setPrefix("编号 ");
        goto_box->setRange(0, 0);
        goto_box->setMaximumWidth(96);
        reference_navigation->addWidget(selector, 1);
        reference_navigation->addWidget(goto_box);
        layout->addLayout(reference_navigation);

        view = new View(this, owner);
        layout->addWidget(view, 1);

        auto* options = new QGridLayout;
        restore = new QCheckBox("自动载入上一张", owner);
        restore->setObjectName("reference-autoload");
        synchronize = new QCheckBox("同步滚动", owner);
        synchronize->setObjectName("reference-sync-scroll");
        add = new QCheckBox("取色时加入色板", owner);
        add->setObjectName("reference-add-color");
        position = new QLabel("0 / 0", owner);
        position->setObjectName("reference-position");
        options->addWidget(restore, 0, 0);
        options->addWidget(synchronize, 0, 1);
        options->addWidget(position, 0, 2, Qt::AlignRight);
        options->addWidget(add, 1, 0, 1, 3);
        layout->addLayout(options);

        PreferenceSettings settings;
        settings.beginGroup("Data/SubPalette");
        const bool has_native_settings = settings.contains("Scale")||settings.contains("LastImagePath");
        int scale_index = std::clamp(settings.value("Scale", 6).toInt(), 0,
                                     int(reference_scales.size()) - 1);
        restore->setChecked(settings.value("AutoLoad", false).toBool());
        synchronize->setChecked(settings.value("SinkScroll", false).toBool());
        add->setChecked(settings.value("AddColor", false).toBool());
        view_offset = settings.value("Offset", QPoint{}).toPoint();
        QString saved_path = settings.value("LastImagePath").toString();
        settings.endGroup();
        if (!has_native_settings) {
            settings.beginGroup("SubPalette");
            if (!settings.childKeys().isEmpty()) {
                const double legacy_scale = settings.value("Scale", 1.0).toDouble();
                scale_index = nearest_scale_index(legacy_scale);
                restore->setChecked(settings.value("AutoLoad", false).toBool());
                synchronize->setChecked(settings.value("SinkScroll", false).toBool());
                add->setChecked(settings.value("AddColor", false).toBool());
                view_offset = settings.value("Offset", QPointF{}).toPointF();
                saved_path = settings.value("LastImagePath").toString();
            }
            settings.endGroup();
        }
        view_scale = reference_scales[scale_index];

        QObject::connect(open, &QPushButton::clicked, owner, [this] {
            const QStringList chosen = preference_open_files("OpenSub",owner, "打开色见本", path,
                                                                     image_open_filter());
            if (!chosen.isEmpty()) owner->open_files(chosen);
        });
        QObject::connect(use_current, &QPushButton::clicked, owner, [this] {
            if (owner->current_reference_requested) owner->current_reference_requested();
        });
        QObject::connect(previous, &QPushButton::clicked, owner, [this] { owner->navigate(-1); });
        QObject::connect(next, &QPushButton::clicked, owner, [this] { owner->navigate(1); });
        QObject::connect(selector, &QComboBox::activated, owner, [this](int index) {
            owner->go_to_reference(index);
        });
        QObject::connect(goto_box, &QSpinBox::valueChanged, owner, [this](int value) {
            if (value > 0 && value - 1 != sibling_index) owner->go_to_reference(value - 1);
        });
        QObject::connect(fit, &QPushButton::clicked, owner, [this] { owner->fit_reference(); });
        QObject::connect(restore, &QCheckBox::toggled, owner, [this] { persist(); });
        QObject::connect(synchronize, &QCheckBox::toggled, owner, [this] { persist(); });
        QObject::connect(add, &QCheckBox::toggled, owner, [this] { persist(); });
        update_navigation();

        if (restore->isChecked() && QFileInfo::exists(saved_path)) {
            const quint64 scheduled_generation = reference_generation;
            QTimer::singleShot(0, owner, [this, saved_path, scheduled_generation] {
                if (scheduled_generation == reference_generation && !raster && restore->isChecked())
                    owner->open_file(saved_path);
            });
        }
    }

    ~Impl() { persist(); }

    void persist() const {
        PreferenceSettings settings;
        settings.beginGroup("Data/SubPalette");
        settings.setValue("LastImagePath", path);
        settings.setValue("Scale", nearest_scale_index(view_scale));
        settings.setValue("Offset", QPoint(qRound(view_offset.x()), qRound(view_offset.y())));
        settings.setValue("AutoLoad", int(restore->isChecked()));
        settings.setValue("SinkScroll", int(synchronize->isChecked()));
        settings.setValue("AddColor", int(add->isChecked()));
        settings.endGroup();
    }

    void set_transform(double scale, QPointF offset, bool notify) {
        if (!std::isfinite(scale) || !std::isfinite(offset.x()) || !std::isfinite(offset.y())) return;
        const double next_scale = std::clamp(scale, reference_scales.front(),
                                             reference_scales.back());
        if (view_scale == next_scale && view_offset == offset) return;
        view_scale = next_scale;
        view_offset = offset;
        view->update();
        persist();
        if (notify && owner->viewport_changed) owner->viewport_changed(view_scale, view_offset);
    }

    void update_navigation() {
        previous->setEnabled(sibling_index > 0);
        next->setEnabled(sibling_index >= 0 && sibling_index + 1 < siblings.size());
        selector->blockSignals(true);
        selector->clear();
        for (const auto& sibling : siblings) selector->addItem(QFileInfo(sibling).fileName(), sibling);
        selector->setCurrentIndex(sibling_index);
        selector->setEnabled(!siblings.isEmpty());
        selector->blockSignals(false);
        goto_box->blockSignals(true);
        goto_box->setRange(siblings.isEmpty() ? 0 : 1, siblings.size());
        goto_box->setValue(sibling_index >= 0 ? sibling_index + 1 : 0);
        goto_box->setEnabled(!siblings.isEmpty());
        goto_box->blockSignals(false);
        position->setText(sibling_index >= 0
            ? QString("%1 / %2").arg(sibling_index + 1).arg(siblings.size())
            : QString("0 / %1").arg(siblings.size()));
    }

    void set_siblings_for(const QString& selected_path) {
        if (selected_path.isEmpty()) {
            siblings.clear();
            sibling_index = -1;
            update_navigation();
            return;
        }
        siblings = sequence_image_paths(QFileInfo(selected_path).absolutePath());
        const QString selected = normalized_path(selected_path);
        sibling_index = -1;
        for (int i = 0; i < siblings.size(); ++i)
            if (normalized_path(siblings[i]) == selected) { sibling_index = i; break; }
        if (sibling_index < 0) {
            siblings = {selected_path};
            sibling_index = 0;
        }
        update_navigation();
    }

    bool open_path(const QString& requested_path) {
        try {
            retas::Raster loaded = load_reference_raster(requested_path);
            owner->set_reference(loaded, QFileInfo(requested_path).fileName(), normalized_path(requested_path));
            if (owner->file_activated) owner->file_activated(path);
            return true;
        } catch (const std::exception& exception) {
            if (owner->error) owner->error(QString("无法打开色见本“%1”：%2")
                                           .arg(QFileInfo(requested_path).fileName(),
                                                QString::fromUtf8(exception.what())));
            return false;
        }
    }

    bool load_sibling(int target) {
        if (target < 0 || target >= siblings.size() || target == sibling_index) return false;
        const QString selected = siblings[target];
        try {
            retas::Raster loaded = load_reference_raster(selected);
            sibling_index = target;
            raster = std::move(loaded);
            image = reference_image(*raster);
            path = selected;
            name = QFileInfo(selected).fileName();
            title->setText(name);
            title->setToolTip(path);
            update_navigation();
            view->update();
            persist();
            if (owner->file_activated) owner->file_activated(path);
            return true;
        } catch (const std::exception& exception) {
            update_navigation();
            if (owner->error) owner->error(QString("无法打开色见本“%1”：%2")
                                           .arg(QFileInfo(selected).fileName(),
                                                QString::fromUtf8(exception.what())));
            return false;
        }
    }
};

ReferencePanel::ReferencePanel(QWidget* parent) : QWidget(parent), impl_(std::make_unique<Impl>(this)) {}
ReferencePanel::~ReferencePanel() = default;

void ReferencePanel::open_file(const QString& requested_path) {
    if (requested_path.isEmpty()) return;
    ++impl_->reference_generation;
    impl_->open_path(requested_path);
}

void ReferencePanel::open_files(const QStringList& requested_paths) {
    ++impl_->reference_generation;
    QStringList valid;
    for (const auto& candidate : requested_paths) {
        const QFileInfo info(candidate);
        if (info.exists() && info.isFile()) valid.push_back(normalized_path(candidate));
    }
    if (valid.isEmpty()) return;
    try {
        retas::Raster raster = load_reference_raster(valid.front());
        impl_->siblings = valid;
        impl_->sibling_index = 0;
        impl_->raster = std::move(raster);
        impl_->image = reference_image(*impl_->raster);
        impl_->path = valid.front();
        impl_->name = QFileInfo(impl_->path).fileName();
        impl_->title->setText(impl_->name);
        impl_->title->setToolTip(impl_->path);
        impl_->view->update();
        impl_->update_navigation();
        impl_->persist();
        if (file_activated) file_activated(impl_->path);
    } catch (const std::exception& exception) {
        if (error) error(QString("无法打开色见本“%1”：%2")
                         .arg(QFileInfo(valid.front()).fileName(), QString::fromUtf8(exception.what())));
    }
}

void ReferencePanel::set_reference(const retas::Raster& raster, const QString& name,
                                   const QString& source_path) {
    ++impl_->reference_generation;
    impl_->raster = raster;
    impl_->image = reference_image(raster);
    impl_->name = name.isEmpty() ? QString("当前画稿") : name;
    impl_->path = source_path.isEmpty() ? QString{} : normalized_path(source_path);
    impl_->title->setText(impl_->name);
    impl_->title->setToolTip(impl_->path);
    impl_->set_siblings_for(impl_->path);
    impl_->view->update();
    impl_->persist();
}

void ReferencePanel::clear_reference() {
    ++impl_->reference_generation;
    impl_->raster.reset();
    impl_->image = {};
    impl_->name.clear();
    impl_->path.clear();
    impl_->siblings.clear();
    impl_->sibling_index = -1;
    impl_->title->setText("未载入色见本");
    impl_->title->setToolTip({});
    impl_->update_navigation();
    impl_->view->update();
    impl_->persist();
}

QString ReferencePanel::current_path() const { return impl_->path; }
QString ReferencePanel::current_name() const { return impl_->name; }
QStringList ReferencePanel::reference_paths() const { return impl_->siblings; }
int ReferencePanel::current_index() const { return impl_->sibling_index; }
const retas::Raster* ReferencePanel::reference() const {
    return impl_->raster ? &*impl_->raster : nullptr;
}

std::optional<retas::Pixel> ReferencePanel::pixel_at(int x, int y) const {
    if (!impl_->raster || !impl_->raster->contains(x, y)) return std::nullopt;
    return impl_->raster->pixel(x, y);
}

bool ReferencePanel::pick_pixel(int x, int y) {
    const auto pixel = pixel_at(x, y);
    if (!pixel) return false;
    const auto callback = color_picked;
    if (callback) callback(*pixel, impl_->add->isChecked());
    return true;
}

bool ReferencePanel::navigate(int delta) {
    if (delta == 0 || impl_->sibling_index < 0) return false;
    const qint64 requested = qint64(impl_->sibling_index) + qint64(delta);
    const int target = int(std::clamp(requested, qint64(0), qint64(impl_->siblings.size()) - 1));
    return impl_->load_sibling(target);
}

bool ReferencePanel::go_to_reference(int zero_based_index) {
    return impl_->load_sibling(zero_based_index);
}

bool ReferencePanel::auto_load_previous_for(const QString& current_document_path) {
    if (!impl_->restore->isChecked() || current_document_path.isEmpty()) return false;
    const QString selected = normalized_path(current_document_path);
    const QStringList candidates = sequence_image_paths(QFileInfo(selected).absolutePath());
    for (int index = 1; index < candidates.size(); ++index) {
        if (normalized_path(candidates[index]) != selected) continue;
        const QString previous_path = candidates[index - 1];
        ++impl_->reference_generation;
        return impl_->open_path(previous_path);
    }
    return false;
}

void ReferencePanel::fit_reference() {
    if (!impl_->raster || impl_->view->width() <= 0 || impl_->view->height() <= 0) return;
    const double scale = std::clamp(std::min((impl_->view->width() - 24.0) / impl_->raster->width,
                                             (impl_->view->height() - 24.0) / impl_->raster->height),
                                    reference_scales.front(), reference_scales.back());
    impl_->set_transform(scale, {}, true);
}

void ReferencePanel::set_view_transform(double scale, QPointF offset) {
    impl_->set_transform(scale, offset, false);
}
double ReferencePanel::scale() const { return impl_->view_scale; }
QPointF ReferencePanel::offset() const { return impl_->view_offset; }
void ReferencePanel::set_sync_scroll(bool enabled) { impl_->synchronize->setChecked(enabled); }
bool ReferencePanel::sync_scroll() const { return impl_->synchronize->isChecked(); }
void ReferencePanel::set_add_color(bool enabled) { impl_->add->setChecked(enabled); }
bool ReferencePanel::add_color() const { return impl_->add->isChecked(); }
void ReferencePanel::set_auto_load(bool enabled) { impl_->restore->setChecked(enabled); }
bool ReferencePanel::auto_load() const { return impl_->restore->isChecked(); }

void ReferencePanel::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void ReferencePanel::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const auto& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isDir()) paths.append(sequence_image_paths(info.absoluteFilePath()));
        else if (info.isFile()) paths.push_back(info.absoluteFilePath());
    }
    if (!paths.isEmpty()) {
        open_files(paths);
        event->acceptProposedAction();
    }
}

} // namespace paintman
