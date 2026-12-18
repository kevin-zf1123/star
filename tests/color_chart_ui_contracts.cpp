#include "dialogs/color_chart_editor.hpp"

#include <QApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTableWidget>

#include <iostream>
#include <stdexcept>

namespace {

int checks = 0;

void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}

} // namespace

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    using namespace paintman;
    using namespace retas;
    try {
        auto document = std::make_shared<ColorChartDocument>();
        document->rename({0, 0}, encode_color_chart_name("基础色"));
        document->rename({1, 3}, encode_color_chart_name("影色"));
        document->undo();
        document->undo();

        ColorChartEditor editor(document);
        check(editor.document() == document, "editor retains the shared Chart document");
        check(editor.objectName() == "color-chart-editor", "editor object identity");
        auto* grid = editor.findChild<QTableWidget*>("color-chart-grid");
        check(grid && grid->rowCount() * grid->columnCount() == 128,
              "editor displays one 128-item page");
        editor.show();
        application.processEvents();
        check(editor.query("CHART_VIEW_SMALL") == ColorChartCommandState::Checked &&
                  editor.query("CHART_VIEW_LARGE") == ColorChartCommandState::Enabled &&
                  editor.query("CHART_RENAME") == ColorChartCommandState::Enabled,
              "Chart query reports enabled and checked command states");

        document->rename({0, 0}, encode_color_chart_name("基础色"));
        document->rename({1, 3}, encode_color_chart_name("影色"));
        document->rename({2, 4}, encode_color_chart_name("影色"));
        document->rename({3, 0}, ascii("Base"));
        document->rename({3, 1}, ascii("base tint"));
        document->rename({4, 0}, ascii("Unique"));
        const auto dirty_before_search = document->modified_count();
        editor.set_search("影色", true, false);
        check(editor.accept_search() && editor.page() == 1 &&
                  grid->currentRow() * grid->columnCount() + grid->currentColumn() == 3,
              "search wraps pages and selects the matching name");
        check(document->modified_count() == dirty_before_search,
              "search does not change document dirty state");
        editor.set_search("未接受的查找", true, true);
        check(editor.find_next() && editor.page() == 2,
              "Find Next uses retained accepted search state");
        editor.cancel_search();
        check(editor.findChild<QLineEdit*>("chart-search-text")->text() == "影色",
              "cancelled Find working state restores retained search");
        editor.set_search("影", false, false);
        check(editor.accept_search() && editor.page() == 1,
              "substring search is case-insensitive when requested");
        editor.set_search("不存在", true, true);
        check(!editor.accept_search(), "search reports no match without mutation");
        editor.set_search({}, false, false);
        check(!editor.accept_search(), "empty search is a no-op");
        editor.set_search("base", true, true);
        check(!editor.accept_search(), "exact case-sensitive search distinguishes case");
        editor.set_search("base", true, false);
        check(editor.accept_search() && editor.page() == 3 &&
                  grid->currentRow() * grid->columnCount() + grid->currentColumn() == 0,
              "exact case-insensitive search matches a differently cased name");
        editor.set_search("BASE", false, false);
        check(editor.accept_search() && editor.page() == 3 &&
                  grid->currentRow() * grid->columnCount() + grid->currentColumn() == 1,
              "substring case-insensitive search advances to the next item");
        editor.set_search("BASE", false, true);
        check(!editor.accept_search(), "substring case-sensitive search distinguishes case");
        editor.set_search("Unique", true, true);
        check(editor.accept_search() && editor.page() == 4 && !editor.find_next() &&
                  editor.page() == 4 &&
                  grid->currentRow() * grid->columnCount() + grid->currentColumn() == 0,
              "Find Next does not re-test its unique origin item after wrapping");
        const auto dirty_before_view = document->modified_count();
        const auto small_hint = editor.sizeHint();
        int geometry_changes = 0;
        QSize requested_size;
        editor.preferred_size_changed = [&](QSize size) {
            ++geometry_changes;
            requested_size = size;
        };
        check(editor.execute("CHART_VIEW_LARGE") && (document->data.mode & 1) &&
                  document->modified_count() == dirty_before_view &&
                  editor.sizeHint() != small_hint &&
                  requested_size == editor.sizeHint() && geometry_changes == 1,
              "large view changes serialized mode and requests new host geometry");
        const auto large_hint = editor.sizeHint();
        editor.execute("CHART_VIEW_LARGE");
        check(editor.sizeHint() == large_hint && geometry_changes == 1,
              "already-active large view does not request another resize");
        check(editor.execute("CHART_VIEW_SMALL") && (document->data.mode & 2) &&
                  document->modified_count() == dirty_before_view &&
                  editor.sizeHint() == small_hint && geometry_changes == 2,
              "small view restores preferred geometry without dirty history");
        document->data.mode |= 4;
        check(editor.query("CHART_RENAME") == ColorChartCommandState::Disabled,
              "edit-lock mode disables Rename query");
        const auto dirty_before_forced_rename = document->modified_count();
        check(editor.execute("CHART_RENAME") &&
                  document->modified_count() == dirty_before_forced_rename,
              "forced Rename only opens editing and does not synchronously mutate");
        application.processEvents();
        auto* inline_editor = grid->viewport()->findChild<QLineEdit*>();
        check(inline_editor && inline_editor->isVisible(),
              "forced Rename opens an inline editor even while query is disabled");
        const auto old_name = inline_editor->text();
        inline_editor->setText(old_name);
        editor.findChild<QLineEdit*>("chart-search-text")->setFocus();
        application.processEvents();
        check(document->modified_count() == dirty_before_forced_rename,
              "focus-loss commit with unchanged text creates no history");
        editor.execute("CHART_RENAME");
        application.processEvents();
        inline_editor = grid->viewport()->findChild<QLineEdit*>();
        check(inline_editor, "forced Rename editor can be reopened");
        inline_editor->setText(old_name + "X");
        editor.findChild<QLineEdit*>("chart-search-text")->setFocus();
        application.processEvents();
        check(document->modified_count() == dirty_before_forced_rename + 1,
              "changed inline text commits one history item on focus loss");
        document->data.mode &= ~std::uint16_t(4);

        editor.set_page(1);
        check(editor.execute("CHART_NEXTPAGE") && editor.page() == 2,
              "next-page command advances the view");
        for (int index = 0; index < 8; ++index)
            editor.execute("CHART_NEXTPAGE");
        check(editor.page() == 0, "next-page command wraps page nine to zero");
        editor.execute("CHART_PREVPAGE");
        check(editor.page() == 9, "previous-page command wraps page zero to nine");
        editor.set_page(0);

        Pixel picked;
        int picks = 0;
        CurrentColorSlot picked_slot = CurrentColorSlot::Alternate;
        editor.color_picked = [&](Pixel color, CurrentColorSlot slot) {
            picked = color;
            picked_slot = slot;
            ++picks;
        };
        document->set_color({0, 0}, Pixel::rgba8(7, 8, 9));
        grid->cellClicked(0, 0);
        check(picks == 1 && picked == Pixel::rgba8(7, 8, 9) &&
                  picked_slot == CurrentColorSlot::Primary,
              "ordinary left Chart click copies the item to primary color");
        auto click = [&](int item, Qt::MouseButton button,
                         Qt::KeyboardModifiers modifiers) {
            const auto point = grid->visualItemRect(
                grid->item(item / grid->columnCount(), item % grid->columnCount()))
                                   .center();
            QMouseEvent press(QEvent::MouseButtonPress, point, point, button,
                              button, modifiers);
            QApplication::sendEvent(grid->viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, point, point, button,
                                Qt::NoButton, modifiers);
            QApplication::sendEvent(grid->viewport(), &release);
        };
        auto active_slot = CurrentColorSlot::Alternate;
        editor.active_color_slot = [&] { return active_slot; };
        click(0, Qt::LeftButton, Qt::NoModifier);
        check(picks == 2 && picked_slot == CurrentColorSlot::Alternate,
              "ordinary Chart click targets the owner's active alternate color");
        CurrentColorSlot requested_slot = CurrentColorSlot::Alternate;
        editor.current_color = [&](CurrentColorSlot slot) {
            requested_slot = slot;
            return slot == CurrentColorSlot::Primary
                       ? Pixel::rgba8(90, 80, 70, 77)
                       : Pixel::rgba8(60, 50, 40, 55);
        };
        const auto dirty_before_alt = document->modified_count();
        active_slot = CurrentColorSlot::Primary;
        click(2, Qt::LeftButton, Qt::AltModifier);
        check(document->data.at({0, 2}).color == Pixel::rgba8(90, 80, 70, 77) &&
                  requested_slot == CurrentColorSlot::Primary &&
                  document->modified_count() == dirty_before_alt + 1,
              "Alt/Option click copies active primary color and alpha into Chart history");
        active_slot = CurrentColorSlot::Alternate;
        click(3, Qt::LeftButton, Qt::AltModifier);
        check(document->data.at({0, 3}).color == Pixel::rgba8(60, 50, 40, 55) &&
                  requested_slot == CurrentColorSlot::Alternate &&
                  document->modified_count() == dirty_before_alt + 2,
              "Alt/Option click copies active alternate color and alpha into Chart history");
        const auto locked_before = document->data.at({0, 4});
        const auto dirty_before_locked_alt = document->modified_count();
        document->data.mode |= 4;
        click(4, Qt::LeftButton, Qt::AltModifier);
        check(document->data.at({0, 4}) == locked_before &&
                  document->modified_count() == dirty_before_locked_alt,
              "edit-lock mode blocks Alt/Option current-to-Chart assignment");
        document->data.mode &= ~std::uint16_t(4);

        grid->setCurrentCell(0, 0);
        check(editor.execute("EDIT_COPY"), "copy command handled");
        grid->setCurrentCell(0, 1);
        const auto dirty_before_paste = document->modified_count();
        check(editor.execute("EDIT_PASTE") &&
                  document->data.at({0, 1}) == document->data.at({0, 0}) &&
                  document->modified_count() == dirty_before_paste + 1,
              "paste commits one item transaction");
        editor.execute("EDIT_UNDO");
        check(document->data.at({0, 1}) == ColorChartItem{},
              "editor undo restores pasted item");
        editor.execute("EDIT_REDO");
        check(document->data.at({0, 1}) == document->data.at({0, 0}),
              "editor redo reapplies pasted item");

        int changes = 0;
        editor.changed = [&] { ++changes; };
        grid->item(0, 1)->setText("重命名");
        check(decode_color_chart_name(document->data.at({0, 1}).name) == "重命名" &&
                  changes == 1,
              "inline editing commits a CP936 Chart rename and notification");
        check(!editor.execute("UNKNOWN_COMMAND"), "unknown command is not handled");

        std::cout << "PASS " << checks << " Color Chart UI checks\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "FAIL after " << checks << " checks: " << exception.what()
                  << '\n';
        return 1;
    }
}
