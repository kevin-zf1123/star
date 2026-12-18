#include "panels/color_palette.hpp"
#include "platform_paths.hpp"

#include "retas/document.hpp"

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QToolButton>

#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    application.setOrganizationName("PaintManContractTests");
    application.setApplicationName("ColorPalette");
    QTemporaryDir temporary;
    if (!temporary.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temporary.path());

    using namespace paintman;
    using namespace retas;
    try {
        Pixel persisted;
        {
            ColorPalette palette;
            palette.resize(320, 520);
            palette.show();
            application.processEvents();
            check(palette.collection_count() == 1 && palette.collection_name(0) == "标准色板",
                  "first launch has one standard collection");
            check(palette.findChild<QComboBox*>("palette-collection-selector") &&
                      palette.findChild<QWidget*>("palette-swatch-grid") &&
                      palette.findChild<QWidget*>("palette-color-wheel"),
                  "CSP-style selector, adaptive grid and real color wheel exist");
            check(palette.findChild<QSpinBox*>("palette-red") &&
                      palette.findChild<QSpinBox*>("palette-hue") &&
                      palette.findChild<QSpinBox*>("palette-alpha"),
                  "RGB, HSV and alpha numeric editors exist");
            check(palette.findChild<QToolButton*>("palette-primary-color") &&
                      palette.findChild<QToolButton*>("palette-alternate-color"),
                  "explicit primary and alternate color-slot selectors exist");

            int notifications = 0;
            Pixel notified;
            palette.current_color_changed = [&](Pixel color) {
                ++notifications;
                notified = color;
            };
            const Pixel literal{0x1234, 0x5678, 0x9abc, 0xdef0};
            palette.set_swatch(0, literal);
            palette.activate_swatch(0);
            check(palette.current_color() == literal && notified == literal && notifications == 1,
                  "ordinary swatch activation copies exact RGBA16 to live color");
            palette.activate_swatch(0);
            check(notifications == 1, "unchanged primary color suppresses duplicate notification");

            int alternate_notifications = 0;
            int slot_notifications = 0;
            Pixel alternate_notified;
            palette.alternate_color_changed = [&](Pixel color) {
                ++alternate_notifications;
                alternate_notified = color;
            };
            palette.active_slot_changed = [&](bool) { ++slot_notifications; };
            const Pixel alternate_literal{0x0f0f, 0x1e1e, 0x2d2d, 0x3c3c};
            palette.set_alternate_color(alternate_literal);
            check(palette.alternate_color() == alternate_literal && !palette.alternate_active() &&
                      alternate_notifications == 0,
                  "external alternate-color synchronization does not publish a callback loop");
            palette.findChild<QToolButton*>("palette-alternate-color")->click();
            check(palette.alternate_active() && slot_notifications == 1 &&
                      palette.findChild<QSpinBox*>("palette-red")->value() == alternate_literal.r,
                  "explicit alternate selector changes the active numeric color service slot");
            const auto alternate_pick = palette.active_palette().entries[6];
            palette.activate_swatch(6);
            palette.activate_swatch(6);
            check(palette.alternate_color() == alternate_pick && alternate_notified == alternate_pick &&
                      alternate_notifications == 2 && palette.current_color() == literal,
                  "alternate swatch selection publishes through alternate slot on every call");
            palette.set_alternate_color(alternate_literal);
            palette.activate_swatch(2, true);
            check(palette.active_palette().entries[2] == alternate_literal &&
                      alternate_notifications == 2,
                  "Alt registration copies the selected alternate slot without publishing it");
            const auto primary_during_alternate = palette.current_color();
            const int before_alternate_numeric = alternate_notifications;
            palette.findChild<QSpinBox*>("palette-red")->setValue(0x1111);
            check(palette.alternate_color().r == 0x1111 &&
                      alternate_notifications == before_alternate_numeric + 1 &&
                      palette.current_color() == primary_during_alternate,
                  "RGB editor publishes only through the selected alternate slot");
            palette.findChild<QSpinBox*>("palette-saturation")->setValue(100);
            palette.findChild<QSpinBox*>("palette-value")->setValue(100);
            palette.findChild<QSpinBox*>("palette-hue")->setValue(120);
            check(palette.alternate_color().g > palette.alternate_color().r &&
                      palette.alternate_color().g > palette.alternate_color().b &&
                      palette.current_color() == primary_during_alternate,
                  "HSV editor targets alternate without changing primary");
            auto* alternate_wheel = palette.findChild<QWidget*>("palette-color-wheel");
            const QPointF alternate_ring(alternate_wheel->width() - 5.0,
                                         alternate_wheel->height() / 2.0);
            QMouseEvent alternate_wheel_event(QEvent::MouseButtonPress, alternate_ring,
                                              alternate_ring, alternate_ring, Qt::LeftButton,
                                              Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(alternate_wheel, &alternate_wheel_event);
            check(palette.alternate_color().r > palette.alternate_color().g &&
                      palette.alternate_color().r > palette.alternate_color().b &&
                      palette.current_color() == primary_during_alternate,
                  "color wheel targets alternate without changing primary");
            palette.findChild<QToolButton*>("palette-primary-color")->click();
            check(!palette.alternate_active() && slot_notifications == 2 && palette.current_color() == literal,
                  "primary selector restores the existing foreground slot");

            const Pixel foreground{0xfedc, 0xba98, 0x7654, 0x3210};
            palette.set_current_color(foreground);
            palette.activate_swatch(1, true);
            check(palette.active_palette().entries[1] == foreground &&
                      palette.current_color() == foreground && notifications == 1,
                  "Alt/Option activation assigns foreground without publishing a color change");
            palette.move_swatch(1, 9);
            check(palette.active_palette().entries[9] == foreground &&
                      palette.selected_swatch() == 9 && palette.active_palette().current_sample == 0,
                  "drag model swaps complete 16-bit entries and selected index");

            palette.set_swatch(10, Pixel::rgba8(17, 34, 51, 68));
            palette.activate_swatch(0);
            palette.next_group();
            palette.activate_digit(1);
            check(palette.current_group() == 1 && palette.current_color() == Pixel::rgba8(17, 34, 51, 68),
                  "explicit group command plus digit one selects slot ten");
            palette.set_swatch(19, Pixel::rgba8(1, 2, 3));
            palette.activate_digit(0);
            check(palette.current_color() == Pixel::rgba8(1, 2, 3),
                  "digit zero selects the tenth slot in the active bank");
            const auto keyboard_color = Pixel::rgba8(91, 82, 73);
            palette.set_swatch(20, keyboard_color);
            palette.activate_swatch(19);
            auto* grid = palette.findChild<QWidget*>("palette-swatch-grid");
            QKeyEvent tab_event(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
            QApplication::sendEvent(grid, &tab_event);
            check(palette.current_group()==2,"palette Tab advances the shortcut group");
            QKeyEvent digit_event(QEvent::KeyPress, Qt::Key_1, Qt::NoModifier);
            QApplication::sendEvent(grid, &digit_event);
            check(palette.current_group() == 2 && palette.current_color() == keyboard_color,
                  "palette uses explicit group switching and real digit key events");

            grid->resize(320, grid->height());
            const auto mouse = [&](QEvent::Type type, QPointF position, Qt::MouseButton button,
                                   Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
                QMouseEvent event(type, position, position, position, button, buttons, modifiers);
                QApplication::sendEvent(grid, &event);
            };
            const Pixel mouse_color{0x2222, 0x4444, 0x8888, 0xaaaa};
            palette.set_current_color(mouse_color);
            mouse(QEvent::MouseButtonPress, {8, 8}, Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
            mouse(QEvent::MouseButtonRelease, {8, 8}, Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
            check(palette.active_palette().entries[0] == mouse_color && palette.current_color() == mouse_color,
                  "real Alt/Option mouse click assigns foreground without changing it");
            const auto displaced = palette.active_palette().entries[1];
            mouse(QEvent::MouseButtonPress, {8, 8}, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            mouse(QEvent::MouseButtonRelease, {26, 8}, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            check(palette.active_palette().entries[1] == mouse_color &&
                      palette.active_palette().entries[0] == displaced && palette.selected_swatch() == 1,
                  "real cross-slot mouse drag reorders complete colors");
            const auto selected_before_margin = palette.selected_swatch();
            mouse(QEvent::MouseButtonPress, {319, 8}, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            mouse(QEvent::MouseButtonRelease, {319, 8}, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            check(palette.selected_swatch() == selected_before_margin,
                  "unpainted adaptive-grid remainder does not activate the last cell");
            const auto primary_before_right = palette.current_color();
            const auto alternate_before_right = palette.alternate_color();
            mouse(QEvent::MouseButtonPress, {80, 8}, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
            mouse(QEvent::MouseButtonRelease, {80, 8}, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
            check(palette.current_color() == primary_before_right &&
                      palette.alternate_color() == alternate_before_right &&
                      palette.selected_swatch() == selected_before_margin,
                  "right click does not invent a current-color slot gesture");

            auto* wheel = palette.findChild<QWidget*>("palette-color-wheel");
            wheel->resize(140, 140);
            QMouseEvent wheel_event(QEvent::MouseButtonPress, QPointF(135, 70), QPointF(135, 70),
                                    QPointF(135, 70), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(wheel, &wheel_event);
            check(palette.current_color().r > palette.current_color().g &&
                      palette.current_color().r > palette.current_color().b,
                  "real hue-ring mouse event publishes a red-sector color");

            const int second = palette.add_collection("角色色板");
            const int third = palette.add_collection("角色色板");
            check(second == 1 && third == 2 && palette.collection_name(2) == "角色色板 2",
                  "collection names remain nonempty and unique");
            check(palette.rename_collection(2, "场景色板") && palette.collection_name(2) == "场景色板",
                  "collection rename updates the selector model");
            check(palette.remove_collection(1) && palette.collection_count() == 2 &&
                      palette.active_collection() == 1 && palette.collection_name(1) == "场景色板",
                  "removing before active preserves the same logical collection");
            palette.add_collection("临时色板");
            palette.set_active_collection(0);
            check(palette.remove_collection(2) && palette.active_collection() == 0 &&
                      palette.collection_name(0) == "标准色板",
                  "removing after active does not switch collections");
            check(!palette.remove_collection(-1), "invalid collection deletion is bounded");
            check(palette.set_active_collection(1), "scene collection can be restored after deletion tests");

            auto* red = palette.findChild<QSpinBox*>("palette-red");
            auto* green = palette.findChild<QSpinBox*>("palette-green");
            auto* blue = palette.findChild<QSpinBox*>("palette-blue");
            auto* alpha = palette.findChild<QSpinBox*>("palette-alpha");
            red->setValue(0x1111);
            green->setValue(0x2222);
            blue->setValue(0x3333);
            alpha->setValue(0x4444);
            check(palette.current_color() == Pixel{0x1111, 0x2222, 0x3333, 0x4444},
                  "RGB numeric controls preserve all 16 bits and alpha");

            persisted = {0xabcd, 0x2468, 0x1357, 0xface};
            palette.set_swatch(42, persisted);
            check(palette.set_active_collection(0), "existing collection can be activated");
            check(!palette.set_active_collection(99), "invalid active collection is rejected");

            const auto scs_path = temporary.path() + "/色板输出.scs";
            QString error;
            check(palette.export_file(scs_path, PaletteSavePolicy::SafeCanonical, &error),
                  "Unicode SCS export succeeds through platform path adapter");
            const auto exported = decode_palette(read_file(native_path(scs_path)),
                                                 PaletteFormat::Scs);
            check(exported.palette.entries == palette.active_palette().entries,
                  "UI SCS export preserves RGBA16 slots");

            palette.set_swatch(0, Pixel{1, 2, 3, 4});
            const auto cpf_path = temporary.path() + "/lossy.cpf";
            check(!palette.export_file(cpf_path, PaletteSavePolicy::SafeCanonical, &error) &&
                      error.contains("丢失"),
                  "programmatic safe CPF export reports data loss");
            check(palette.export_file(cpf_path, PaletteSavePolicy::NativeCanonical, &error),
                  "explicit native CPF export permits legacy quantization");
            palette.next_group();
            const auto group_before_import = palette.current_group();
            check(palette.import_file(cpf_path, &error) &&
                      palette.active_palette().entries[0] == Pixel{0, 0, 0, 0xffff} &&
                      palette.current_group() == group_before_import,
                  "UI CPF import restores entries without resetting palette presentation state");

            auto cpf_with_tail = read_file(native_path(cpf_path));
            cpf_with_tail.push_back(0x7e);
            const auto tailed_path = temporary.path() + "/附加数据.cpf";
            write_file_atomic(native_path(tailed_path), cpf_with_tail);
            check(palette.import_file(tailed_path, &error), "UI imports bounded CPF trailing data");
            const auto safe_copy = temporary.path() + "/safe-copy.cpf";
            check(!palette.export_file(safe_copy, PaletteSavePolicy::SafeCanonical, &error) &&
                      error.contains("未知附加数据"),
                  "safe UI export surfaces imported unknown-data loss");
            const auto exact_copy = temporary.path() + "/exact-copy.cpf";
            check(palette.export_file(exact_copy, PaletteSavePolicy::ExactRaw, &error) &&
                      read_file(native_path(exact_copy)) == cpf_with_tail,
                  "UI exact export preserves unchanged imported bytes");
            const auto canonical_copy = temporary.path() + "/canonical-copy.cpf";
            check(palette.export_file(canonical_copy, PaletteSavePolicy::NativeCanonical, &error) &&
                      read_file(native_path(canonical_copy)).size() == 266,
                  "explicit native UI export drops unknown tail canonically");
            const auto large_path = temporary.path() + "/large.cpf";
            auto large = read_file(native_path(canonical_copy));
            large.resize((16u << 20) + 1);
            write_file_atomic(native_path(large_path), large);
            check(palette.import_file(large_path, &error), "large palette with an opaque tail imports");
        }

        {
            ColorPalette restored;
            check(restored.collection_count() == 2 && restored.collection_name(1) == "场景色板",
                  "modern collection list persists independently in QSettings");
            check(restored.set_active_collection(1) && restored.active_palette().entries[42] == persisted,
                  "modern settings preserve every 16-bit channel and collection");
            const auto sample_before_reset = restored.active_palette().current_sample;
            const auto mode_before_reset = restored.active_palette().color_mode;
            const auto selected_before_reset = restored.selected_swatch();
            restored.clear_active_palette();
            check(restored.active_palette().entries[0] == Pixel{0xffff, 0xffff, 0xffff, 0xffff} &&
                      restored.active_palette().entries[79] == restored.active_palette().entries[0] &&
                      restored.active_palette().current_sample == sample_before_reset &&
                      restored.active_palette().color_mode == mode_before_reset &&
                      restored.selected_swatch() == selected_before_reset,
                  "clear changes 80 entries without resetting palette UI state");
            restored.restore_active_defaults();
            check(restored.active_palette().entries == default_palette().entries &&
                      restored.active_palette().current_sample == sample_before_reset &&
                      restored.active_palette().color_mode == mode_before_reset &&
                      restored.selected_swatch() == selected_before_reset,
                  "default action restores recovered entries while preserving sample and mode");
            check(restored.remove_collection(0) && restored.collection_count() == 1 &&
                      !restored.remove_collection(0),
                  "collection operations never remove the final collection");
            while (restored.collection_count() < 64)
                check(restored.add_collection("容量测试") >= 0, "collection below cap rejected");
            check(restored.add_collection("第 65 个") == -1 && restored.collection_count() == 64,
                  "collection cap rejects state that could not be restored");
        }

        {
            ColorPalette capped;
            check(capped.collection_count() == 64,
                  "maximum collection count survives a settings round trip");
        }

        std::cout << checks << " palette UI checks passed.\n";
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
