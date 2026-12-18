#include "../dialogs/preference_file_dialog.hpp"
#include "color_palette.hpp"

#include "../platform_paths.hpp"
#include "retas/document.hpp"

#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QPointer>
#include <QResizeEvent>
#include "../preference_settings.hpp"
#include "retas/color_preferences.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace paintman {
namespace {

constexpr int settings_color_bytes = static_cast<int>(retas::palette_entry_count * 8);
constexpr int maximum_collections = 64;

QColor to_qcolor(retas::Pixel color) {
    return QColor::fromRgba64(QRgba64::fromRgba64(color.r, color.g, color.b, color.a));
}

retas::Pixel to_pixel(const QColor& color) {
    const auto rgba = color.rgba64();
    return {rgba.red(), rgba.green(), rgba.blue(), rgba.alpha()};
}

retas::Pixel opaque_white() { return {0xffff, 0xffff, 0xffff, 0xffff}; }

QByteArray pack_entries(const retas::Palette80& palette) {
    QByteArray bytes;
    bytes.reserve(settings_color_bytes);
    const auto append = [&bytes](std::uint16_t value) {
        bytes.append(static_cast<char>(value >> 8U));
        bytes.append(static_cast<char>(value));
    };
    for (const auto color : palette.entries) {
        append(color.r);
        append(color.g);
        append(color.b);
        append(color.a);
    }
    return bytes;
}

bool unpack_entries(const QByteArray& bytes, retas::Palette80& palette) {
    if (bytes.size() != settings_color_bytes) return false;
    const auto word = [&bytes](int offset) {
        return static_cast<std::uint16_t>((static_cast<unsigned char>(bytes[offset]) << 8U) |
                                          static_cast<unsigned char>(bytes[offset + 1]));
    };
    for (std::size_t index = 0; index < retas::palette_entry_count; ++index) {
        const int offset = static_cast<int>(index * 8);
        palette.entries[index] = {word(offset), word(offset + 2), word(offset + 4),
                                  word(offset + 6)};
    }
    return true;
}

QString unique_name(const QString& requested, const std::vector<QString>& names) {
    const auto base = requested.trimmed().isEmpty() ? QStringLiteral("新建色板") : requested.trimmed();
    if (std::find(names.begin(), names.end(), base) == names.end()) return base;
    for (int suffix = 2;; ++suffix) {
        const auto candidate = QStringLiteral("%1 %2").arg(base).arg(suffix);
        if (std::find(names.begin(), names.end(), candidate) == names.end()) return candidate;
    }
}

class HsvWheel final : public QWidget {
    double hue_{};
    double saturation_{};
    double value_{};

    void apply(const QPointF& position) {
        const double side = std::min(width(), height());
        const QPointF center(width() / 2.0, height() / 2.0);
        const QPointF delta = position - center;
        const double radius = side / 2.0 - 4.0;
        const double distance = std::hypot(delta.x(), delta.y());
        if (distance >= radius * 0.70 && distance <= radius + 3.0) {
            double degrees = std::atan2(-delta.y(), delta.x()) * 180.0 / std::numbers::pi;
            if (degrees < 0) degrees += 360.0;
            hue_ = degrees;
        } else {
            const double half = radius * 0.68 / std::sqrt(2.0);
            if (std::abs(delta.x()) > half + 3.0 || std::abs(delta.y()) > half + 3.0) return;
            saturation_ = std::clamp((delta.x() + half) / (2.0 * half), 0.0, 1.0);
            value_ = std::clamp(1.0 - (delta.y() + half) / (2.0 * half), 0.0, 1.0);
        }
        update();
        if (changed) changed(hue_, saturation_, value_);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QImage image(size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        const double side = std::min(width(), height());
        const double radius = side / 2.0 - 4.0;
        const double inner = radius * 0.70;
        const double half = radius * 0.68 / std::sqrt(2.0);
        const QPointF center(width() / 2.0, height() / 2.0);
        for (int y = 0; y < height(); ++y) {
            auto* scan = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < width(); ++x) {
                const double dx = x + 0.5 - center.x();
                const double dy = y + 0.5 - center.y();
                const double distance = std::hypot(dx, dy);
                QColor color;
                if (distance >= inner && distance <= radius) {
                    double degrees = std::atan2(-dy, dx) * 180.0 / std::numbers::pi;
                    if (degrees < 0) degrees += 360.0;
                    color = QColor::fromHsvF(degrees / 360.0, 1.0, 1.0);
                } else if (std::abs(dx) <= half && std::abs(dy) <= half) {
                    const double saturation = (dx + half) / (2.0 * half);
                    const double value = 1.0 - (dy + half) / (2.0 * half);
                    color = QColor::fromHsvF(hue_ / 360.0, saturation, value);
                } else {
                    scan[x] = 0;
                    continue;
                }
                scan[x] = color.rgba();
            }
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.drawImage(0, 0, image);
        const double angle = hue_ * std::numbers::pi / 180.0;
        const double ring_radius = (radius + inner) / 2.0;
        const QPointF ring(center.x() + std::cos(angle) * ring_radius,
                           center.y() - std::sin(angle) * ring_radius);
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(ring, 4.0, 4.0);
        painter.setPen(QPen(Qt::black, 1));
        painter.drawEllipse(ring, 5.0, 5.0);
        const QPointF sv(center.x() - half + saturation_ * 2.0 * half,
                         center.y() + half - value_ * 2.0 * half);
        painter.setPen(QPen(Qt::white, 2));
        painter.drawEllipse(sv, 4.0, 4.0);
        painter.setPen(QPen(Qt::black, 1));
        painter.drawEllipse(sv, 5.0, 5.0);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) apply(event->position());
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() & Qt::LeftButton) apply(event->position());
    }

public:
    explicit HsvWheel(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName("palette-color-wheel");
        setMinimumSize(132, 132);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setToolTip("外圈调整色相，内框调整饱和度和明度");
    }

    std::function<void(double, double, double)> changed;

    void set_color(retas::Pixel pixel) {
        const auto color = to_qcolor(pixel);
        float hue = 0.0F;
        float saturation = 0.0F;
        float value = 0.0F;
        color.getHsvF(&hue, &saturation, &value);
        if (hue >= 0.0) hue_ = hue * 360.0;
        saturation_ = saturation;
        value_ = value;
        update();
    }
};

class SwatchGrid final : public QWidget {
    int pressed_{-1};
    QPoint press_position_;

    int columns() const { return std::clamp(width() / 18, 5, 20); }
    int rows() const {
        return (static_cast<int>(retas::palette_entry_count) + columns() - 1) / columns();
    }
    QRect cell_rect(int index) const {
        const int count = columns();
        const int cell_width = std::max(1, width() / count);
        const int cell_height = 18;
        return {index % count * cell_width, index / count * cell_height, cell_width, cell_height};
    }
    int index_at(QPoint position) const {
        if (position.x() < 0 || position.y() < 0 || position.x() >= width() || position.y() >= height())
            return -1;
        const int count = columns();
        const int cell_width = std::max(1, width() / count);
        const int column = position.x() / cell_width;
        if (column >= count) return -1;
        const int index = position.y() / 18 * count + column;
        if (index >= static_cast<int>(retas::palette_entry_count) || !cell_rect(index).contains(position))
            return -1;
        return index;
    }

protected:
    bool event(QEvent* event) override {
        if(event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);if(key->key()==Qt::Key_Tab&&key->modifiers()==Qt::NoModifier&&next_group){next_group();key->accept();return true;}}
        return QWidget::event(event);
    }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override {
        const int count = std::clamp(width / 18, 5, 20);
        return ((static_cast<int>(retas::palette_entry_count) + count - 1) / count) * 18;
    }
    QSize sizeHint() const override { return {288, heightForWidth(288)}; }

    void paintEvent(QPaintEvent*) override {
        if (!palette) return;
        QPainter painter(this);
        const QColor checker_a(214, 214, 214);
        const QColor checker_b(248, 248, 248);
        for (int index = 0; index < static_cast<int>(retas::palette_entry_count); ++index) {
            auto rect = cell_rect(index).adjusted(0, 0, -1, -1);
            const auto color = palette().entries[static_cast<std::size_t>(index)];
            const int tile = std::max(2, rect.height() / 2);
            for (int y = rect.top(); y <= rect.bottom(); y += tile)
                for (int x = rect.left(); x <= rect.right(); x += tile)
                    painter.fillRect(QRect(x, y, tile, tile).intersected(rect),
                                     ((x / tile + y / tile) & 1) ? checker_a : checker_b);
            painter.fillRect(rect, to_qcolor(color));
            painter.setPen(QColor(60, 60, 60));
            painter.drawRect(rect);
            if (index / 10 == group) {
                painter.setPen(QPen(QColor(66, 133, 244), 1));
                painter.drawRect(rect.adjusted(1, 1, -1, -1));
            }
            if (selected && index == selected()) {
                painter.setPen(QPen(Qt::white, 2));
                painter.drawRect(rect.adjusted(2, 2, -2, -2));
                painter.setPen(QPen(Qt::black, 1));
                painter.drawRect(rect.adjusted(3, 3, -3, -3));
            }
        }
    }

    void resizeEvent(QResizeEvent* event) override {
        setMinimumHeight(heightForWidth(event->size().width()));
        QWidget::resizeEvent(event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            pressed_ = index_at(event->position().toPoint());
            press_position_ = event->position().toPoint();
        }
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton || pressed_ < 0) return;
        const int released = index_at(event->position().toPoint());
        const bool dragged = (event->position().toPoint() - press_position_).manhattanLength() >=
                             QApplication::startDragDistance();
        const auto pressed = std::exchange(pressed_, -1);
        if (dragged && released >= 0 && released != pressed && move) {
            const auto callback = move;
            callback(static_cast<std::size_t>(pressed), static_cast<std::size_t>(released));
        } else if (released >= 0 && activate) {
            const auto callback = activate;
            callback(static_cast<std::size_t>(released), event->modifiers().testFlag(Qt::AltModifier));
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const int index = index_at(event->position().toPoint());
        if (event->button() == Qt::LeftButton && index >= 0 && edit)
            edit(static_cast<std::size_t>(index));
    }
    void keyPressEvent(QKeyEvent* event) override {
        const auto blocked = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        if (!blocked && event->key() >= Qt::Key_0 && event->key() <= Qt::Key_9 && digit) {
            digit(event->key() - Qt::Key_0);
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && clear_selected) {
            clear_selected();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

public:
    explicit SwatchGrid(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName("palette-swatch-grid");
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setToolTip("单击选色；Alt/Option 单击登记当前色；拖动可交换色块；双击可编辑");
    }

    std::function<const retas::Palette80&()> palette;
    std::function<int()> selected;
    std::function<void(std::size_t, bool)> activate;
    std::function<void(std::size_t, std::size_t)> move;
    std::function<void(std::size_t)> edit;
    std::function<void()> clear_selected;
    std::function<void(int)> digit;
    std::function<void()> next_group;
    int group{};
};

struct Collection {
    QString name;
    retas::Palette80 palette{retas::default_palette()};
    int selected{};
    std::optional<retas::PaletteFile> imported;
};

} // namespace

struct ColorPalette::Impl {
    ColorPalette* owner{};
    QComboBox* selector{};
    SwatchGrid* grid{};
    HsvWheel* wheel{};
    QLabel* group_label{};
    QLabel* status{};
    QToolButton* primary_button{};
    QToolButton* alternate_button{};
    QSpinBox *red{}, *green{}, *blue{}, *alpha{}, *hue{}, *saturation{}, *value{};
    std::vector<Collection> collections;
    int active{};
    retas::Pixel current{0, 0, 0, 0xffff};
    retas::Pixel alternate{0xffff, 0xffff, 0xffff, 0xffff};
    bool use_alternate{};
    bool refreshing{};

    explicit Impl(ColorPalette* widget) : owner(widget) {
        load_settings();
        build_ui();
        refresh_collections();
        refresh_all();
    }

    ~Impl() { persist(); }

    Collection& collection() { return collections.at(static_cast<std::size_t>(active)); }
    const Collection& collection() const { return collections.at(static_cast<std::size_t>(active)); }
    retas::Pixel active_color() const { return use_alternate ? alternate : current; }

    void load_settings() {
        PreferenceSettings settings;
        settings.beginGroup("ColorPalette/ModernCollections");
        const int count = std::clamp(settings.beginReadArray("items"), 0, maximum_collections);
        for (int index = 0; index < count; ++index) {
            settings.setArrayIndex(index);
            Collection candidate;
            candidate.name = settings.value("name").toString().trimmed();
            candidate.palette.current_sample = std::clamp(
                settings.value("current-sample", settings.value("shortcut-group", 0)).toInt(), 0, 7);
            candidate.selected = std::clamp(settings.value("selected-index", 0).toInt(), 0, 79);
            candidate.palette.color_mode = static_cast<std::uint16_t>(settings.value("mode", 0x0036).toUInt());
            if (candidate.name.isEmpty() || !unpack_entries(settings.value("rgba16").toByteArray(), candidate.palette))
                continue;
            collections.push_back(std::move(candidate));
        }
        settings.endArray();
        if (collections.empty())
            collections.push_back(Collection{QStringLiteral("标准色板"), retas::default_palette(), 0,
                                             std::nullopt});
        active = std::clamp(settings.value("active", 0).toInt(), 0, static_cast<int>(collections.size()) - 1);
        settings.endGroup();
        if(auto root=native_preferences_root())if(auto host=retas::NativePreferenceHost::open(*root,"Data\\ColorPalette",1,native_preferences_encoding())){
            collection().palette=retas::load_palette_preferences(*host,collection().palette);host->close();
            collection().palette.current_sample=std::clamp(collection().palette.current_sample,0,7);
        }
    }

    void persist() const {
        PreferenceSettings settings;
        settings.beginGroup("ColorPalette/ModernCollections");
        settings.setValue("version", 1);
        settings.setValue("active", active);
        settings.beginWriteArray("items", static_cast<int>(collections.size()));
        for (int index = 0; index < static_cast<int>(collections.size()); ++index) {
            settings.setArrayIndex(index);
            const auto& candidate = collections[static_cast<std::size_t>(index)];
            settings.setValue("name", candidate.name);
            settings.setValue("current-sample", candidate.palette.current_sample);
            settings.setValue("selected-index", candidate.selected);
            settings.setValue("mode", candidate.palette.color_mode);
            settings.setValue("rgba16", pack_entries(candidate.palette));
        }
        settings.endArray();
        settings.endGroup();
        if(native_preferences_root()){
            const auto& palette=collection().palette;
            settings.setValue("Data/ColorPalette/CurrentSample",palette.current_sample);settings.setValue("Data/ColorPalette/ColorMode",palette.color_mode);settings.setValue("Data/ColorPalette/ColorCount",80);
            for(std::size_t i=0;i<80;++i)settings.setValue(QString("Data/ColorPalette/Color%1").arg(i+1),qulonglong(retas::color_state_word(palette.entries[i])));
        }
    }

    static QToolButton* tool(QWidget* parent, const QString& text, const QString& tooltip,
                             const char* object_name) {
        auto* button = new QToolButton(parent);
        button->setText(text);
        button->setToolTip(tooltip);
        button->setObjectName(object_name);
        button->setAutoRaise(true);
        return button;
    }

    void build_ui() {
        owner->setObjectName("color-palette");
        owner->setMinimumWidth(220);
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(4, 4, 4, 4);
        layout->setSpacing(4);

        auto* collection_row = new QHBoxLayout;
        selector = new QComboBox(owner);
        selector->setObjectName("palette-collection-selector");
        selector->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        collection_row->addWidget(selector, 1);
        auto* add = tool(owner, "+", "新建色板集合", "palette-add-collection");
        auto* rename = tool(owner, "改", "重命名当前色板集合", "palette-rename-collection");
        auto* remove = tool(owner, "−", "删除当前色板集合", "palette-remove-collection");
        collection_row->addWidget(add);
        collection_row->addWidget(rename);
        collection_row->addWidget(remove);
        layout->addLayout(collection_row);

        auto* slot_row = new QHBoxLayout;
        primary_button = tool(owner, "前景", "选择前景色槽", "palette-primary-color");
        alternate_button = tool(owner, "背景", "选择背景色槽", "palette-alternate-color");
        primary_button->setCheckable(true);
        alternate_button->setCheckable(true);
        primary_button->setAutoExclusive(true);
        alternate_button->setAutoExclusive(true);
        primary_button->setMinimumHeight(30);
        alternate_button->setMinimumHeight(30);
        slot_row->addWidget(primary_button, 1);
        slot_row->addWidget(alternate_button, 1);
        layout->addLayout(slot_row);

        grid = new SwatchGrid(owner);
        grid->palette = [this]() -> const retas::Palette80& { return collection().palette; };
        grid->selected = [this] { return collection().selected; };
        grid->activate = [this](std::size_t index, bool assign) { activate_swatch(index, assign); };
        grid->move = [this](std::size_t from, std::size_t to) { move_swatch(from, to); };
        grid->edit = [this](std::size_t index) { edit_swatch(index); };
        grid->next_group = [this]{next_shortcut_group();};
        grid->digit = [this](int digit) { activate_digit(digit); };
        grid->clear_selected = [this] {
            set_swatch(static_cast<std::size_t>(collection().selected), opaque_white());
        };
        layout->addWidget(grid);

        auto* shortcut_row = new QHBoxLayout;
        group_label = new QLabel(owner);
        group_label->setObjectName("palette-shortcut-group");
        shortcut_row->addWidget(group_label);
        shortcut_row->addStretch();
        auto* edit = tool(owner, "编辑色块", "编辑当前色块", "palette-edit-swatch");
        shortcut_row->addWidget(edit);
        layout->addLayout(shortcut_row);

        auto* color_area = new QHBoxLayout;
        wheel = new HsvWheel(owner);
        color_area->addWidget(wheel, 1);
        auto* numbers = new QGridLayout;
        numbers->setHorizontalSpacing(3);
        numbers->setVerticalSpacing(2);
        const auto spin = [this, numbers](const QString& label, int row, int maximum, const char* name) {
            auto* caption = new QLabel(label, owner);
            auto* field = new QSpinBox(owner);
            field->setObjectName(name);
            field->setRange(0, maximum);
            field->setKeyboardTracking(false);
            numbers->addWidget(caption, row, 0);
            numbers->addWidget(field, row, 1);
            return field;
        };
        red = spin("R", 0, 65535, "palette-red");
        green = spin("G", 1, 65535, "palette-green");
        blue = spin("B", 2, 65535, "palette-blue");
        alpha = spin("A", 3, 65535, "palette-alpha");
        hue = spin("H°", 4, 359, "palette-hue");
        saturation = spin("S%", 5, 100, "palette-saturation");
        value = spin("V%", 6, 100, "palette-value");
        color_area->addLayout(numbers);
        layout->addLayout(color_area);

        auto* palette_actions = new QHBoxLayout;
        auto* import = tool(owner, "导入…", "导入 PaintMan 色板 (.scs/.cpf)", "palette-import");
        auto* export_button = tool(owner, "导出…", "导出 PaintMan 色板 (.scs/.cpf)", "palette-export");
        auto* clear = tool(owner, "清空", "将全部 80 个槽设为不透明白色", "palette-clear");
        auto* defaults = tool(owner, "默认", "恢复 PaintMan 默认 80 色", "palette-defaults");
        palette_actions->addWidget(import);
        palette_actions->addWidget(export_button);
        palette_actions->addStretch();
        palette_actions->addWidget(clear);
        palette_actions->addWidget(defaults);
        layout->addLayout(palette_actions);
        status = new QLabel("1–0 选取当前十槽组；Tab 切换组；窗口菜单收起面板；Alt/Option 单击登记当前色", owner);
        status->setObjectName("palette-status");
        status->setWordWrap(true);
        layout->addWidget(status);

        QObject::connect(selector, &QComboBox::currentIndexChanged, owner,
                         [this](int index) { set_active(index); });
        QObject::connect(primary_button, &QToolButton::clicked, owner,
                         [this] { select_alternate(false, true); });
        QObject::connect(alternate_button, &QToolButton::clicked, owner,
                         [this] { select_alternate(true, true); });
        QObject::connect(add, &QToolButton::clicked, owner, [this] {
            bool accepted = false;
            const auto name = QInputDialog::getText(owner, "新建色板", "名称", QLineEdit::Normal,
                                                    QStringLiteral("新建色板"), &accepted);
            if (accepted && add_collection(name) < 0)
                QMessageBox::information(owner, "新建色板", "最多可保存 64 个色板集合。");
        });
        QObject::connect(rename, &QToolButton::clicked, owner, [this] {
            bool accepted = false;
            const auto name = QInputDialog::getText(owner, "重命名色板", "名称", QLineEdit::Normal,
                                                    collection().name, &accepted);
            if (accepted) rename_collection(active, name);
        });
        QObject::connect(remove, &QToolButton::clicked, owner, [this] {
            if (collections.size() == 1) {
                QMessageBox::information(owner, "删除色板", "至少保留一个色板集合。");
                return;
            }
            if (QMessageBox::question(owner, "删除色板", QStringLiteral("删除“%1”？").arg(collection().name)) ==
                QMessageBox::Yes)
                remove_collection(active);
        });
        QObject::connect(edit, &QToolButton::clicked, owner, [this] {
            edit_swatch(static_cast<std::size_t>(collection().selected));
        });
        QObject::connect(clear, &QToolButton::clicked, owner, [this] {
            if (QMessageBox::question(owner, "清空色板", "将全部色块设为不透明白色？") == QMessageBox::Yes)
                clear_palette();
        });
        QObject::connect(defaults, &QToolButton::clicked, owner, [this] {
            if (QMessageBox::question(owner, "恢复默认", "恢复 PaintMan 默认 80 色？") == QMessageBox::Yes)
                restore_defaults();
        });
        QObject::connect(import, &QToolButton::clicked, owner, [this] { import_dialog(); });
        QObject::connect(export_button, &QToolButton::clicked, owner, [this] { export_dialog(); });

        for (auto* field : {red, green, blue, alpha})
            QObject::connect(field, &QSpinBox::valueChanged, owner, [this] { numeric_rgb_changed(); });
        for (auto* field : {hue, saturation, value})
            QObject::connect(field, &QSpinBox::valueChanged, owner, [this] { numeric_hsv_changed(); });
        wheel->changed = [this](double h, double s, double v) {
            auto color = QColor::fromHsvF(h / 360.0, s, v, active_color().a / 65535.0);
            publish_active(to_pixel(color));
        };
    }

    void refresh_collections() {
        QSignalBlocker blocker(selector);
        selector->clear();
        for (const auto& candidate : collections) selector->addItem(candidate.name);
        selector->setCurrentIndex(active);
    }

    static void refresh_slot_button(QToolButton* button, const QString& label,
                                    retas::Pixel color, bool checked) {
        const auto base = QApplication::palette().color(QPalette::Button);
        const auto alpha = color.a / 257U;
        const auto composite = [alpha](std::uint16_t channel, int background) {
            return (unsigned(channel / 257U) * alpha + unsigned(background) * (255U - alpha)) / 255U;
        };
        const auto display_r = composite(color.r, base.red());
        const auto display_g = composite(color.g, base.green());
        const auto display_b = composite(color.b, base.blue());
        const bool dark = display_r * 299U + display_g * 587U + display_b * 114U < 140000U;
        button->setChecked(checked);
        button->setText(label);
        button->setStyleSheet(QStringLiteral(
            "QToolButton{background:rgba(%1,%2,%3,%4);color:%5;border:1px solid #666;padding:3px;}"
            "QToolButton:checked{border:3px solid #4285f4;padding:1px;}")
                                  .arg(color.r / 257)
                                  .arg(color.g / 257)
                                  .arg(color.b / 257)
                                  .arg(color.a / 257)
                                  .arg(dark ? "white" : "black"));
        button->setToolTip(QStringLiteral("%1 · R %2 · G %3 · B %4 · A %5")
                               .arg(label)
                               .arg(color.r)
                               .arg(color.g)
                               .arg(color.b)
                               .arg(color.a));
    }

    void refresh_all() {
        refreshing = true;
        refresh_slot_button(primary_button, "前景", current, !use_alternate);
        refresh_slot_button(alternate_button, "背景", alternate, use_alternate);
        group_label->setText(QStringLiteral("快捷组 %1 / 8").arg(collection().palette.current_sample + 1));
        grid->group = collection().palette.current_sample;
        grid->update();
        const QSignalBlocker r(red), g(green), b(blue), a(alpha), h(hue), s(saturation), v(value);
        const auto active = active_color();
        red->setValue(active.r);
        green->setValue(active.g);
        blue->setValue(active.b);
        alpha->setValue(active.a);
        const auto color = to_qcolor(active);
        float hue_value = 0.0F;
        float saturation_value = 0.0F;
        float brightness = 0.0F;
        color.getHsvF(&hue_value, &saturation_value, &brightness);
        if (hue_value >= 0.0) hue->setValue(std::clamp(qRound(hue_value * 360.0), 0, 359));
        saturation->setValue(std::clamp(qRound(saturation_value * 100.0), 0, 100));
        value->setValue(std::clamp(qRound(brightness * 100.0), 0, 100));
        wheel->set_color(active);
        refreshing = false;
    }

    void select_alternate(bool selected, bool notify) {
        if (use_alternate == selected) return;
        use_alternate = selected;
        refresh_all();
        if (notify && owner->active_slot_changed) owner->active_slot_changed(use_alternate);
    }

    void publish_active(retas::Pixel color) {
        if (use_alternate) {
            // PaintMan's alternate writer broadcasts even for an unchanged
            // pair; preserve that observable service behavior.
            alternate = color;
            refresh_all();
            if (owner->alternate_color_changed) owner->alternate_color_changed(alternate);
            return;
        }
        if (color == current) return;
        current = color;
        refresh_all();
        const auto callback = owner->current_color_changed;
        if (callback) callback(current);
    }

    void numeric_rgb_changed() {
        if (refreshing) return;
        publish_active({static_cast<std::uint16_t>(red->value()), static_cast<std::uint16_t>(green->value()),
                        static_cast<std::uint16_t>(blue->value()), static_cast<std::uint16_t>(alpha->value())});
    }

    void numeric_hsv_changed() {
        if (refreshing) return;
        const auto color = QColor::fromHsvF(hue->value() / 360.0, saturation->value() / 100.0,
                                            value->value() / 100.0, active_color().a / 65535.0);
        publish_active(to_pixel(color));
    }

    void set_active(int index) {
        if (index < 0 || index >= static_cast<int>(collections.size()) || index == active) return;
        active = index;
        refresh_all();
        persist();
    }

    void activate_digit(int digit) {
        if (digit < 0 || digit > 9) return;
        const int offset = digit == 0 ? 9 : digit - 1;
        activate_swatch(static_cast<std::size_t>(collection().palette.current_sample * 10 + offset), false);
    }

    void next_shortcut_group() {
        collection().palette.current_sample = (collection().palette.current_sample + 1) % 8;
        refresh_all();
        persist();
    }

    void activate_swatch(std::size_t index, bool assign_current) {
        if (index >= retas::palette_entry_count) return;
        collection().selected = static_cast<int>(index);
        collection().palette.current_sample = static_cast<std::int32_t>(index / 10);
        const QPointer<ColorPalette> alive(owner);
        if (assign_current)
            collection().palette.entries[index] = active_color();
        else
            publish_active(collection().palette.entries[index]);
        if (!alive) return;
        grid->update();
        persist();
    }

    void set_swatch(std::size_t index, retas::Pixel color) {
        if (index >= retas::palette_entry_count) return;
        collection().palette.entries[index] = color;
        collection().selected = static_cast<int>(index);
        collection().palette.current_sample = static_cast<std::int32_t>(index / 10);
        grid->update();
        persist();
    }

    void move_swatch(std::size_t from, std::size_t to) {
        if (from >= retas::palette_entry_count || to >= retas::palette_entry_count || from == to) return;
        auto& palette = collection().palette;
        std::swap(palette.entries[from], palette.entries[to]);
        if (collection().selected == static_cast<int>(from))
            collection().selected = static_cast<int>(to);
        else if (collection().selected == static_cast<int>(to))
            collection().selected = static_cast<int>(from);
        palette.current_sample = collection().selected / 10;
        grid->update();
        persist();
    }

    void edit_swatch(std::size_t index) {
        if (index >= retas::palette_entry_count) return;
        const auto initial = to_qcolor(collection().palette.entries[index]);
        const auto selected = QColorDialog::getColor(initial, owner, "编辑色块", QColorDialog::ShowAlphaChannel);
        if (selected.isValid() && selected != initial) set_swatch(index, to_pixel(selected));
    }

    void clear_palette() {
        collection().palette.entries.fill(opaque_white());
        grid->update();
        persist();
    }

    void restore_defaults() {
        collection().palette.entries = retas::default_palette().entries;
        grid->update();
        persist();
    }

    int add_collection(const QString& requested) {
        if (collections.size() >= maximum_collections) return -1;
        std::vector<QString> names;
        names.reserve(collections.size());
        for (const auto& candidate : collections) names.push_back(candidate.name);
        collections.push_back(Collection{unique_name(requested, names), retas::default_palette(), 0,
                                         std::nullopt});
        active = static_cast<int>(collections.size()) - 1;
        refresh_collections();
        refresh_all();
        persist();
        return active;
    }

    bool remove_collection(int index) {
        if (collections.size() <= 1 || index < 0 || index >= static_cast<int>(collections.size())) return false;
        const int previous_active = active;
        collections.erase(collections.begin() + index);
        if (index < previous_active)
            active = previous_active - 1;
        else if (index == previous_active)
            active = std::min(previous_active, static_cast<int>(collections.size()) - 1);
        refresh_collections();
        refresh_all();
        persist();
        return true;
    }

    bool rename_collection(int index, const QString& requested) {
        if (index < 0 || index >= static_cast<int>(collections.size()) || requested.trimmed().isEmpty()) return false;
        std::vector<QString> names;
        for (int candidate = 0; candidate < static_cast<int>(collections.size()); ++candidate)
            if (candidate != index) names.push_back(collections[static_cast<std::size_t>(candidate)].name);
        collections[static_cast<std::size_t>(index)].name = unique_name(requested, names);
        refresh_collections();
        persist();
        return true;
    }

    bool import_file(const QString& path, QString* error) {
        try {
            const QFileInfo info(path);
            if (info.exists() && static_cast<quint64>(info.size()) > retas::palette_max_file_bytes) {
                if (error) *error = QStringLiteral("色板文件过大，无法安全读取。");
                return false;
            }
            const auto format = retas::palette_format_from_extension(info.suffix().toStdString());
            auto decoded = retas::decode_palette(retas::read_file(native_path(path)), format);
            // Palette files contain entries only. Import must not reset the
            // active ten-swatch bank or the palette's presentation mode.
            collection().palette.entries = decoded.palette.entries;
            collection().imported = std::move(decoded);
            grid->update();
            persist();
            status->setText("色板已导入；文件路径不会绑定到色板集合。");
            return true;
        } catch (const retas::FormatError& exception) {
            if (error) *error = QStringLiteral("色板文件格式错误或数据不完整（偏移 %1）。").arg(exception.offset);
            return false;
        } catch (const std::invalid_argument&) {
            if (error) *error = QStringLiteral("仅支持 .scs 和 .cpf 色板文件。");
            return false;
        } catch (const std::exception&) {
            if (error) *error = QStringLiteral("无法读取色板文件。");
            return false;
        }
    }

    QString canonical_destination(const QString& requested, retas::PaletteFormat& format) const {
        const QFileInfo info(requested);
        try {
            format = retas::palette_format_from_extension(info.suffix().toStdString());
            return requested;
        } catch (const std::invalid_argument&) {
            format = retas::PaletteFormat::Scs;
            const auto base = info.completeBaseName().isEmpty() ? info.fileName() : info.completeBaseName();
            return QDir(info.absolutePath()).filePath(base + ".scs");
        }
    }

    retas::PaletteExportLoss export_loss(retas::PaletteFormat format) const {
        if (!collection().imported) return retas::palette_export_loss(collection().palette, format);
        auto source = *collection().imported;
        source.palette = collection().palette;
        return retas::palette_export_loss(source, format);
    }

    bool exact_raw_available(retas::PaletteFormat format) const {
        if (!collection().imported) return false;
        auto source = *collection().imported;
        source.palette = collection().palette;
        try {
            static_cast<void>(retas::encode_palette(source, format, retas::PaletteSavePolicy::ExactRaw));
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    bool export_file(const QString& requested, retas::PaletteSavePolicy policy, QString* error,
                     QString* actual_path) const {
        try {
            retas::PaletteFormat format;
            const auto destination = canonical_destination(requested, format);
            retas::Bytes bytes;
            if (collection().imported) {
                auto source = *collection().imported;
                source.palette = collection().palette;
                bytes = retas::encode_palette(source, format, policy);
            } else {
                bytes = retas::encode_palette(collection().palette, format, policy);
            }
            retas::write_file_atomic(native_path(destination), bytes);
            if (actual_path) *actual_path = destination;
            return true;
        } catch (const std::domain_error&) {
            if (error) *error = QStringLiteral("所选格式会丢失颜色精度、透明度或未知附加数据。");
            return false;
        } catch (const std::invalid_argument&) {
            if (error) *error = QStringLiteral("无法原样导出：格式或色块已改变，或缺少原始字节。");
            return false;
        } catch (const std::exception&) {
            if (error) *error = QStringLiteral("无法写入色板文件。");
            return false;
        }
    }

    void import_dialog() {
        PreferenceSettings settings;
        const auto initial = settings.value("ColorPalette/Dialogs/OpenColor").toString();
        const auto path = preference_open_file("OpenColor",owner, "导入色板", initial,
                                                       "PaintMan 色板 (*.scs *.cpf);;所有文件 (*)");
        if (path.isEmpty()) return;
        settings.setValue("ColorPalette/Dialogs/OpenColor", QFileInfo(path).absolutePath());
        QString error;
        if (!import_file(path, &error)) QMessageBox::warning(owner, "导入失败", error);
    }

    void export_dialog() {
        PreferenceSettings settings;
        auto initial = settings.value("ColorPalette/Dialogs/SaveColor").toString();
        if (initial.isEmpty()) initial = QStringLiteral("palette.scs");
        const auto path = preference_save_file("SaveColor",owner, "导出色板", initial,
                                                       "PaintMan 色板 (*.scs);;旧版色板 (*.cpf)");
        if (path.isEmpty()) return;
        // PaintMan advances the accepted dialog folder even if validation or
        // the downstream writer subsequently fails.
        settings.setValue("ColorPalette/Dialogs/SaveColor", QFileInfo(path).absolutePath());
        retas::PaletteFormat format;
        const auto destination = canonical_destination(path, format);
        auto policy = retas::PaletteSavePolicy::SafeCanonical;
        const auto loss = export_loss(format);
        if (loss != retas::PaletteExportLoss::None) {
            QString details;
            if (retas::has_loss(loss, retas::PaletteExportLoss::RgbPrecision)) details += "\n• 16 位 RGB 的低位精度";
            if (retas::has_loss(loss, retas::PaletteExportLoss::Alpha)) details += "\n• Alpha 透明度";
            if (retas::has_loss(loss, retas::PaletteExportLoss::UnknownData)) details += "\n• 文件中的未知附加数据";
            if (exact_raw_available(format)) {
                QMessageBox choice(QMessageBox::Warning, "选择色板保存方式",
                                   "规范化导出会丢失：" + details, QMessageBox::NoButton, owner);
                auto* exact = choice.addButton("原始字节另存", QMessageBox::AcceptRole);
                auto* canonical = choice.addButton("按原版规范化", QMessageBox::DestructiveRole);
                choice.addButton(QMessageBox::Cancel);
                choice.setDefaultButton(qobject_cast<QPushButton*>(exact));
                choice.exec();
                if (choice.clickedButton() == exact)
                    policy = retas::PaletteSavePolicy::ExactRaw;
                else if (choice.clickedButton() == canonical)
                    policy = retas::PaletteSavePolicy::NativeCanonical;
                else
                    return;
            } else {
                if (QMessageBox::warning(owner, "色板会丢失数据", "继续规范化导出将丢失：" + details,
                                         QMessageBox::Save | QMessageBox::Cancel,
                                         QMessageBox::Cancel) != QMessageBox::Save)
                    return;
                policy = retas::PaletteSavePolicy::NativeCanonical;
            }
        }
        QString error;
        QString written;
        if (!export_file(destination, policy, &error, &written)) {
            QMessageBox::warning(owner, "导出失败", error);
            return;
        }
        status->setText(QStringLiteral("已导出：%1").arg(written));
    }
};

ColorPalette::ColorPalette(QWidget* parent) : QWidget(parent), impl_(std::make_unique<Impl>(this)) {}
ColorPalette::~ColorPalette() = default;

void ColorPalette::set_current_color(retas::Pixel color) {
    impl_->current = color;
    impl_->refresh_all();
}

retas::Pixel ColorPalette::current_color() const { return impl_->current; }

void ColorPalette::set_alternate_color(retas::Pixel color) {
    impl_->alternate = color;
    impl_->refresh_all();
}

retas::Pixel ColorPalette::alternate_color() const { return impl_->alternate; }

void ColorPalette::set_alternate_active(bool active) { impl_->select_alternate(active, false); }

bool ColorPalette::alternate_active() const { return impl_->use_alternate; }

void ColorPalette::activate_digit(int digit) {
    impl_->activate_digit(digit);
}

void ColorPalette::next_group() { impl_->next_shortcut_group(); }

int ColorPalette::current_group() const { return impl_->collection().palette.current_sample; }

int ColorPalette::selected_swatch() const { return impl_->collection().selected; }

void ColorPalette::activate_swatch(std::size_t index, bool assign_current) {
    impl_->activate_swatch(index, assign_current);
}

void ColorPalette::set_swatch(std::size_t index, retas::Pixel color) { impl_->set_swatch(index, color); }

void ColorPalette::move_swatch(std::size_t from, std::size_t to) { impl_->move_swatch(from, to); }

void ColorPalette::clear_active_palette() { impl_->clear_palette(); }

void ColorPalette::restore_active_defaults() { impl_->restore_defaults(); }

int ColorPalette::add_collection(const QString& name) { return impl_->add_collection(name); }

bool ColorPalette::remove_collection(int index) { return impl_->remove_collection(index); }

bool ColorPalette::rename_collection(int index, const QString& name) {
    return impl_->rename_collection(index, name);
}

bool ColorPalette::set_active_collection(int index) {
    if (index < 0 || index >= static_cast<int>(impl_->collections.size())) return false;
    impl_->set_active(index);
    impl_->refresh_collections();
    return true;
}

int ColorPalette::active_collection() const { return impl_->active; }

int ColorPalette::collection_count() const { return static_cast<int>(impl_->collections.size()); }

QString ColorPalette::collection_name(int index) const {
    if (index < 0 || index >= collection_count()) return {};
    return impl_->collections[static_cast<std::size_t>(index)].name;
}

const retas::Palette80& ColorPalette::active_palette() const { return impl_->collection().palette; }

bool ColorPalette::import_file(const QString& path, QString* error) { return impl_->import_file(path, error); }

bool ColorPalette::export_file(const QString& path, retas::PaletteSavePolicy policy, QString* error,
                               QString* actual_path) const {
    return impl_->export_file(path, policy, error, actual_path);
}

} // namespace paintman
