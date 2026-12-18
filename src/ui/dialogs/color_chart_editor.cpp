#include "color_chart_editor.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QEvent>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace paintman {
namespace {

std::vector<retas::ColorChartItem> chart_clipboard;

QString display_name(const retas::Bytes& name) {
    try {
        return QString::fromUtf8(retas::decode_color_chart_name(name));
    } catch (const std::exception&) {
        return QString::fromLatin1(reinterpret_cast<const char*>(name.data()),
                                   static_cast<qsizetype>(name.size()));
    }
}

QColor display_color(retas::Pixel color) {
    return QColor::fromRgba64(color.r, color.g, color.b, color.a);
}

QString color_tooltip(const retas::ColorChartItem& item) {
    return QString("%1\nR %2 · G %3 · B %4 · A %5")
        .arg(display_name(item.name))
        .arg(item.color.r)
        .arg(item.color.g)
        .arg(item.color.b)
        .arg(item.color.a);
}

} // namespace

ColorChartEditor::ColorChartEditor(QWidget* parent)
    : ColorChartEditor(std::make_shared<retas::ColorChartDocument>(), parent) {}

ColorChartEditor::ColorChartEditor(
    std::shared_ptr<retas::ColorChartDocument> document, QWidget* parent)
    : QWidget(parent), document_(std::move(document)) {
    if (!document_) throw std::invalid_argument("Color Chart editor needs a document");
    setObjectName("color-chart-editor");

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    auto* navigation = new QHBoxLayout;
    auto button = [this](QHBoxLayout* row, const QString& text,
                         const char* object_name, auto callback) {
        auto* result = new QPushButton(text, this);
        result->setObjectName(object_name);
        connect(result, &QPushButton::clicked, this, callback);
        row->addWidget(result);
        return result;
    };
    button(navigation, "上一页", "chart-previous-page",
           [this] { execute("CHART_PREVPAGE"); });
    page_label_ = new QLabel(this);
    page_label_->setObjectName("chart-page-label");
    page_label_->setAlignment(Qt::AlignCenter);
    navigation->addWidget(page_label_, 1);
    button(navigation, "下一页", "chart-next-page",
           [this] { execute("CHART_NEXTPAGE"); });
    button(navigation, "大", "chart-view-large",
           [this] { execute("CHART_VIEW_LARGE"); });
    button(navigation, "小", "chart-view-small",
           [this] { execute("CHART_VIEW_SMALL"); });
    layout->addLayout(navigation);

    auto* search_row = new QHBoxLayout;
    search_ = new QLineEdit(this);
    search_->setObjectName("chart-search-text");
    search_->setPlaceholderText("查找颜色名称");
    search_row->addWidget(search_, 1);
    exact_ = new QCheckBox("全名", this);
    exact_->setObjectName("chart-search-exact");
    search_row->addWidget(exact_);
    case_sensitive_ = new QCheckBox("区分大小写", this);
    case_sensitive_->setObjectName("chart-search-case-sensitive");
    search_row->addWidget(case_sensitive_);
    button(search_row, "查找", "chart-find", [this] { execute("CHART_FIND"); });
    button(search_row, "下一项", "chart-find-next",
           [this] { execute("CHART_FINDNEXT"); });
    layout->addLayout(search_row);

    grid_ = new QTableWidget(rows, columns, this);
    grid_->setObjectName("color-chart-grid");
    grid_->horizontalHeader()->hide();
    grid_->verticalHeader()->hide();
    grid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    grid_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    grid_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    grid_->setSelectionBehavior(QAbstractItemView::SelectItems);
    grid_->setWordWrap(false);
    grid_->viewport()->installEventFilter(this);
    layout->addWidget(grid_, 1);

    auto* edit_row = new QHBoxLayout;
    button(edit_row, "复制", "chart-copy", [this] { execute("EDIT_COPY"); });
    button(edit_row, "粘贴", "chart-paste", [this] { execute("EDIT_PASTE"); });
    button(edit_row, "重命名", "chart-rename",
           [this] { execute("CHART_RENAME"); });
    edit_row->addStretch();
    layout->addLayout(edit_row);

    connect(grid_, &QTableWidget::itemChanged, this,
            [this](QTableWidgetItem* item) { commit_name(item); });
    connect(grid_, &QTableWidget::cellClicked, this, [this](int row, int column) {
        const auto selected = position(row, column);
        const auto modifiers = click_modifiers_;
        const auto slot = active_color_slot ? active_color_slot()
                                            : CurrentColorSlot::Primary;
        click_modifiers_ = Qt::NoModifier;
        if (modifiers & Qt::AltModifier) {
            if (!(document_->data.mode & 4) && current_color &&
                document_->copy_current_color(selected, current_color(slot))) {
                refresh();
                notify_changed();
            }
            return;
        }
        if (color_picked) color_picked(document_->data.at(selected).color, slot);
    });
    connect(search_, &QLineEdit::returnPressed, this,
            [this] { execute("CHART_FIND"); });

    refresh(false);
}

bool ColorChartEditor::eventFilter(QObject* watched, QEvent* event) {
    if (watched == grid_->viewport() && event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        click_modifiers_ = mouse->modifiers();
    }
    return QWidget::eventFilter(watched, event);
}

retas::ColorChartPosition ColorChartEditor::position(int row, int column) const {
    if (row < 0 || row >= rows || column < 0 || column >= columns)
        throw std::out_of_range("Color Chart grid position is out of range");
    return {page_, static_cast<std::size_t>(row * columns + column)};
}

std::optional<retas::ColorChartPosition> ColorChartEditor::current_position() const {
    if (grid_->currentRow() < 0 || grid_->currentColumn() < 0) return std::nullopt;
    return position(grid_->currentRow(), grid_->currentColumn());
}

void ColorChartEditor::refresh_sizes() {
    const bool large = document_->data.mode & 1;
    const int width = large ? 88 : 54;
    const int height = large ? 42 : 28;
    for (int column = 0; column < columns; ++column)
        grid_->setColumnWidth(column, width);
    for (int row = 0; row < rows; ++row) grid_->setRowHeight(row, height);
    updateGeometry();
}

QSize ColorChartEditor::sizeHint() const {
    const bool large = document_->data.mode & 1;
    const int cell_width = large ? 88 : 54;
    const int cell_height = large ? 42 : 28;
    return {std::max(480, columns * cell_width + 40),
            rows * cell_height + 132};
}

void ColorChartEditor::refresh(bool preserve_selection) {
    const auto selected = preserve_selection ? current_position() : std::nullopt;
    QSignalBlocker blocker(grid_);
    page_label_->setText(QString("第 %1 / %2 页")
                             .arg(page_ + 1)
                             .arg(retas::color_chart_page_count));
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            const auto& source = document_->data.at(position(row, column));
            auto* item = grid_->item(row, column);
            if (!item) {
                item = new QTableWidgetItem;
                grid_->setItem(row, column, item);
            }
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                           Qt::ItemIsEditable);
            item->setText(display_name(source.name));
            const auto color = display_color(source.color);
            item->setBackground(color);
            item->setForeground(color.lightnessF() > 0.55 ? Qt::black : Qt::white);
            item->setToolTip(color_tooltip(source));
            item->setTextAlignment(Qt::AlignCenter);
        }
    }
    grid_->setEditTriggers((document_->data.mode & 4)
                               ? QAbstractItemView::NoEditTriggers
                               : QAbstractItemView::DoubleClicked |
                                     QAbstractItemView::EditKeyPressed);
    refresh_sizes();
    if (selected && selected->page == page_) select(*selected);
}

void ColorChartEditor::commit_name(QTableWidgetItem* item) {
    if (!item) return;
    const auto selected = position(item->row(), item->column());
    try {
        auto bytes = retas::encode_color_chart_name(item->text().toUtf8().toStdString());
        if (document_->rename(selected, std::move(bytes))) notify_changed();
    } catch (const std::exception& exception) {
        QSignalBlocker blocker(grid_);
        item->setText(display_name(document_->data.at(selected).name));
        if (error) error(QString::fromUtf8(exception.what()));
    }
}

void ColorChartEditor::select(retas::ColorChartPosition selected) {
    if (selected.page >= retas::color_chart_page_count ||
        selected.item >= retas::color_chart_items_per_page)
        throw std::out_of_range("Color Chart selection is out of range");
    if (page_ != selected.page) {
        page_ = selected.page;
        refresh(false);
    }
    const auto row = static_cast<int>(selected.item) / columns;
    const auto column = static_cast<int>(selected.item) % columns;
    grid_->setCurrentCell(row, column);
    grid_->scrollToItem(grid_->item(row, column));
}

std::vector<retas::ColorChartPosition> ColorChartEditor::selected_positions() const {
    std::vector<retas::ColorChartPosition> result;
    result.reserve(static_cast<std::size_t>(grid_->selectedItems().size()));
    for (auto* item : grid_->selectedItems())
        result.push_back(position(item->row(), item->column()));
    std::sort(result.begin(), result.end(), [](auto left, auto right) {
        return left.item < right.item;
    });
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

void ColorChartEditor::notify_changed() {
    if (changed) changed();
}

void ColorChartEditor::set_page(std::size_t page) {
    if (page >= retas::color_chart_page_count)
        throw std::out_of_range("Color Chart page is out of range");
    if (page_ == page) return;
    page_ = page;
    refresh(false);
}

void ColorChartEditor::set_search(QString text, bool exact,
                                  bool case_sensitive) {
    search_->setText(std::move(text));
    exact_->setChecked(exact);
    case_sensitive_->setChecked(case_sensitive);
}

bool ColorChartEditor::accept_search() {
    retained_search_ = search_->text();
    retained_exact_ = exact_->isChecked();
    retained_case_sensitive_ = case_sensitive_->isChecked();
    return find_next();
}

void ColorChartEditor::cancel_search() {
    search_->setText(retained_search_);
    exact_->setChecked(retained_exact_);
    case_sensitive_->setChecked(retained_case_sensitive_);
}

bool ColorChartEditor::find_next() {
    const auto& needle = retained_search_;
    if (needle.isEmpty()) return false;
    const auto current = current_position();
    const auto start = current
                           ? current->page * retas::color_chart_items_per_page +
                                 current->item
                           : retas::color_chart_item_count - 1;
    const auto checks = current ? retas::color_chart_item_count - 1
                                : retas::color_chart_item_count;
    const auto sensitivity = retained_case_sensitive_ ? Qt::CaseSensitive
                                                       : Qt::CaseInsensitive;
    for (std::size_t step = 1; step <= checks; ++step) {
        const auto flat = (start + step) % retas::color_chart_item_count;
        const retas::ColorChartPosition candidate{
            flat / retas::color_chart_items_per_page,
            flat % retas::color_chart_items_per_page};
        const auto text = display_name(document_->data.at(candidate).name);
        const bool match = retained_exact_
                               ? text.compare(needle, sensitivity) == 0
                               : text.contains(needle, sensitivity);
        if (match) {
            select(candidate);
            return true;
        }
    }
    return false;
}

ColorChartCommandState ColorChartEditor::query(std::string_view command) const {
    if (command == "CHART_FIND" || command == "CHART_FINDNEXT" ||
        command == "CHART_NEXTPAGE" || command == "CHART_PREVPAGE")
        return ColorChartCommandState::Enabled;
    if (command == "CHART_VIEW_LARGE")
        return document_->data.mode & 1 ? ColorChartCommandState::Checked
                                        : ColorChartCommandState::Enabled;
    if (command == "CHART_VIEW_SMALL")
        return document_->data.mode & 2 ? ColorChartCommandState::Checked
                                        : ColorChartCommandState::Enabled;
    if (command == "CHART_RENAME")
        return document_->data.mode & 4 ? ColorChartCommandState::Disabled
                                        : ColorChartCommandState::Enabled;
    if (command == "EDIT_UNDO")
        return document_->can_undo() ? ColorChartCommandState::Enabled
                                     : ColorChartCommandState::Disabled;
    if (command == "EDIT_REDO")
        return document_->can_redo() ? ColorChartCommandState::Enabled
                                     : ColorChartCommandState::Disabled;
    if (command == "EDIT_COPY" || command == "EDIT_SELECTALL")
        return ColorChartCommandState::Enabled;
    if (command == "EDIT_PASTE")
        return chart_clipboard.empty() ? ColorChartCommandState::Disabled
                                       : ColorChartCommandState::Enabled;
    if (command == "FILE_SAVE")
        return document_->path.empty() ? ColorChartCommandState::Disabled
                                       : ColorChartCommandState::Enabled;
    return ColorChartCommandState::Disabled;
}

bool ColorChartEditor::execute(std::string_view command) {
    try {
        if (command == "CHART_FIND") {
            accept_search();
            return true;
        }
        if (command == "CHART_FINDNEXT") {
            find_next();
            return true;
        }
        if (command == "CHART_NEXTPAGE") {
            set_page((page_ + 1) % retas::color_chart_page_count);
            return true;
        }
        if (command == "CHART_PREVPAGE") {
            set_page((page_ + retas::color_chart_page_count - 1) %
                     retas::color_chart_page_count);
            return true;
        }
        if (command == "CHART_VIEW_LARGE" || command == "CHART_VIEW_SMALL") {
            if (document_->set_large_view(command == "CHART_VIEW_LARGE")) {
                refresh_sizes();
                if (preferred_size_changed) preferred_size_changed(sizeHint());
                notify_changed();
            }
            return true;
        }
        if (command == "CHART_RENAME") {
            auto selected = current_position();
            if (!selected) {
                select({page_, 0});
                selected = current_position();
            }
            const auto row = static_cast<int>(selected->item) / columns;
            const auto column = static_cast<int>(selected->item) % columns;
            grid_->editItem(grid_->item(row, column));
            return true;
        }
        if (command == "EDIT_UNDO" || command == "EDIT_REDO") {
            if (command == "EDIT_UNDO") document_->undo();
            else document_->redo();
            refresh();
            notify_changed();
            return true;
        }
        if (command == "EDIT_COPY") {
            auto positions = selected_positions();
            if (positions.empty()) {
                if (const auto selected = current_position())
                    positions.push_back(*selected);
            }
            chart_clipboard = document_->copy_items(positions);
            return true;
        }
        if (command == "EDIT_PASTE") {
            if (chart_clipboard.empty()) return true;
            const auto first = current_position().value_or(retas::ColorChartPosition{page_, 0});
            const auto available = retas::color_chart_item_count -
                                   first.page * retas::color_chart_items_per_page -
                                   first.item;
            const auto count = std::min(available, chart_clipboard.size());
            if (document_->paste_items(first,
                                       std::span(chart_clipboard).first(count))) {
                refresh();
                notify_changed();
            }
            return true;
        }
        if (command == "EDIT_SELECTALL") {
            grid_->selectAll();
            return true;
        }
        if (command == "FILE_SAVE") {
            if (document_->path.empty()) return false;
            document_->save(document_->path,
                            retas::color_chart_format_from_path(document_->path));
            notify_changed();
            return true;
        }
    } catch (const std::exception& exception) {
        if (error) error(QString::fromUtf8(exception.what()));
        return true;
    }
    return false;
}

void ColorChartEditor::save_as(const std::filesystem::path& destination,
                               retas::ColorChartFormat format,
                               retas::ColorChartSavePolicy policy) {
    document_->save(destination, format, policy);
    notify_changed();
}

} // namespace paintman
