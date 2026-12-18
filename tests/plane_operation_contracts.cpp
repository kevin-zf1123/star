#include "retas/document.hpp"
#include "retas/legacy_text.hpp"
#include "retas/plane_operations.hpp"

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <thread>

#ifdef PAINTMAN_PLANE_SPLIT_UI_CONTRACTS
#include "dialogs/plane_split_dialog.hpp"

#include <QApplication>
#include <QContextMenuEvent>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#endif

namespace {

int checks{};

void check(bool value, const char* label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}

const retas::Plane& plane(const retas::Layer& layer, std::uint32_t family) {
    for (const auto& value : layer.planes) {
        if (value.family == family) return value;
    }
    throw std::runtime_error("expected plane family");
}

retas::Plane& plane(retas::Layer& layer, std::uint32_t family) {
    for (auto& value : layer.planes) {
        if (value.family == family) return value;
    }
    throw std::runtime_error("expected plane family");
}

retas::PlaneSplitSettings select(retas::Pixel color,
                                 retas::PlaneSplitTarget target) {
    auto settings = retas::default_plane_split_settings();
    settings.colors[0] = {color, 1};
    settings.target = target;
    return settings;
}

void defaults_and_flat_split() {
    using namespace retas;
    const auto defaults = default_plane_split_settings();
    check(defaults.colors.size() == 7, "BatchSplit starts with seven rows");
    check(defaults.colors[0].color == Pixel{65535, 65535, 65535, 65535} &&
              defaults.colors[0].done == 0,
          "BatchSplit rows start as disabled opaque white");

    auto document = make_document(8, 2, 32, 144);
    document.layers[0].common.name = ascii("Imported A0013");
    document.layers[0].common.x = 17;
    document.layers[0].planes[0].common.x = 3;
    auto& raster = *document.active_plane()->raster;
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    const auto dark_trace = Pixel::rgba8(31, 12, 7);
    raster.set_pixel(0, 0, black);
    raster.set_pixel(1, 0, red);
    raster.set_pixel(2, 0, dark_trace);
    raster.set_pixel(3, 0, Pixel::rgba8(255, 255, 255));
    raster.set_pixel(4, 0, Pixel::rgba8(90, 10, 20, 0));

    auto result = split_document(
        document, select(black, PlaneSplitTarget::MainLine));
    check(result.handled && !result.changed && !result.cancelled &&
              document.layers[0].family == 0x10000100,
          "original BatchSplit send mode is a handled no-op on a flat raster");
    result = prepare_binary_color_layer(document);
    check(result.handled && result.changed && result.topology_changed,
          "flat-image preparation explicitly creates the binary-color pair");
    result = split_document(document, select(black, PlaneSplitTarget::MainLine));
    check(result.handled && result.changed && !result.cancelled &&
              result.moved_pixels == 1,
          "flat split reports selected main-line pixels");
    check(document.layers[0].family == 0x11000800 &&
              document.layers[0].planes.size() == 2 &&
              document.layers[0].planes[0].family == 0x12100001 &&
              document.layers[0].planes[1].family == 0x11110002,
          "flat split creates canonical binary-color topology");
    auto converted_name = ascii("Imported A0013");
    const auto converted_suffix = encode_cp936("的转换");
    converted_name.insert(converted_name.end(), converted_suffix.begin(),
                          converted_suffix.end());
    check(document.layers[0].common.name == converted_name &&
              document.layers[0].common.x == 17 &&
              document.layers[0].planes[0].common.x == 3 &&
              document.layers[0].planes[0].common.name == encode_cp936("彩色平面") &&
              document.layers[0].planes[1].common.name == encode_cp936("主线平面"),
          "flat preparation applies native conversion names and retains placement");
    const auto& color = *plane(document.layers[0], 0x12100001).raster;
    const auto& line = *plane(document.layers[0], 0x11110002).raster;
    check(line.pixel(0, 0) == black && !color.pixel(0, 0).a,
          "selected black enters main-line plane");
    check(color.pixel(1, 0) == red && color.pixel(2, 0) == dark_trace,
          "nonselected colors stay in color plane without black thresholding");
    check(color.pixel(3, 0) == Pixel::rgba8(255, 255, 255) &&
              !line.pixel(3, 0).a &&
              color.pixel(4, 0) == Pixel::rgba8(90, 10, 20, 0) &&
              !line.pixel(4, 0).a,
          "flat preparation preserves source payload while the new line plane stays empty");

    const auto reopened = decode_cel(encode_cel(document));
    check(reopened.layers[0].family == 0x11000800 &&
              plane(reopened.layers[0], 0x11110002).raster->pixel(0, 0) == black &&
              plane(reopened.layers[0], 0x12100001).raster->pixel(2, 0) == dark_trace,
          "split plane topology and exact colors survive native roundtrip");
}

void pff_color_and_activation_contracts() {
    using namespace retas;
    const Pixel value{0x1122, 0x3344, 0x5566, 0x7788};
    check(pack_plane_split_pff_color(value) == 0x7788556633441122ull,
          "BatchSplit PFF u64 stores little-endian R G B A words");
    check(unpack_plane_split_pff_color(0x7788556633441122ull) == value,
          "BatchSplit PFF u64 restores exact 16-bit channels");
    check(plane_split_color_can_enable(Pixel::rgba8(1, 2, 3)) &&
              !plane_split_color_can_enable(Pixel::rgba8(255, 255, 255)) &&
              !plane_split_color_can_enable(Pixel::rgba8(1, 2, 3, 0)),
          "only visible nonwhite line colors can be enabled");
}

void inverse_and_existing_pair_transfer() {
    using namespace retas;
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    const auto blue = Pixel::rgba8(0, 0, 255);
    auto document = make_document(6, 1);
    auto& source = *document.active_plane()->raster;
    source.set_pixel(0, 0, black);
    source.set_pixel(1, 0, red);
    source.set_pixel(2, 0, blue);

    auto result = prepare_binary_color_layer(document);
    check(result.changed && result.topology_changed,
          "flat conversion is separate from original BatchSplit");
    auto settings = select(black, PlaneSplitTarget::MainLine);
    result = split_document(document, settings);
    check(result.changed && result.moved_pixels == 1 &&
              plane(document.layers[0], 0x12100001).raster->pixel(1, 0) == red &&
              plane(document.layers[0], 0x12100001).raster->pixel(2, 0) == blue &&
              plane(document.layers[0], 0x11110002).raster->pixel(0, 0) == black,
          "flat workflow moves selected black and leaves colored traces in color plane");

    auto& line = *plane(document.layers[0], 0x11110002).raster;
    line.set_pixel(3, 0, red);
    document.layers[0].planes[1].common.color = 0x123456789abcdef0ull;
    settings = select(red, PlaneSplitTarget::Color);
    result = split_document(document, settings);
    check(result.changed && result.moved_pixels == 1,
          "existing pair reports a one-pixel transfer");
    check(plane(document.layers[0], 0x12100001).raster->pixel(3, 0) == red &&
              !plane(document.layers[0], 0x11110002).raster->pixel(3, 0).a &&
              plane(document.layers[0], 0x12100001).raster->pixel(2, 0) == blue,
          "send-to-color moves matching source pixels and leaves siblings intact");
    check(document.layers[0].planes[1].common.color == 0x123456789abcdef0ull,
          "plane display-color metadata is independent from raster color matching");
}

void masking_and_wide_color() {
    using namespace retas;
    auto document = make_document(4, 1, 64, 144);
    const Pixel wide{0x1234, 0x4567, 0x89ab, 0xcdef};
    const Pixel other{0x1235, 0x4567, 0x89ab, 0xcdef};
    const Pixel replacement{0x0a0b, 0x1c1d, 0x2e2f, 0x9091};
    document.active_plane()->raster->set_pixel(0, 0, wide);
    document.active_plane()->raster->set_pixel(1, 0, other);
    document.active_plane()->raster->set_pixel(
        2, 0, Pixel{65535, 65535, 65535, 65535});

    auto settings = select(wide, PlaneSplitTarget::MaskCurrent);
    settings.specify_color_enabled = 1;
    settings.specify_color = replacement;
    const auto result = split_document(document, settings);
    check(result.changed && result.recolored_pixels == 1 &&
              result.cleared_pixels == 2,
          "masking distinguishes exact 16-bit RGBA and reports both operations");
    check(document.active_plane()->raster->pixel(0, 0) == replacement,
          "masking preserves full-width replacement color");
    check(!document.active_plane()->raster->pixel(1, 0).a &&
              !document.active_plane()->raster->pixel(2, 0).a,
          "masking clears unlisted nonwhite and opaque-white pixels");
}

void mask_polarity_and_grad_line_contracts() {
    using namespace retas;
    const auto red = Pixel::rgba8(255, 0, 0);
    const auto blue = Pixel::rgba8(0, 0, 255);
    auto selected = make_document(3, 1);
    selected.active_plane()->raster->set_pixel(0, 0, red);
    selected.active_plane()->raster->set_pixel(1, 0, blue);
    auto settings = select(red, PlaneSplitTarget::MaskCurrent);
    auto result = split_document(selected, settings);
    check(result.changed && result.cleared_pixels == 1 &&
              selected.active_plane()->raster->pixel(0, 0) == red &&
              !selected.active_plane()->raster->pixel(1, 0).a,
          "mask without SpecifyColor keeps listed color and clears its complement");

    auto inverse = make_document(3, 1);
    inverse.active_plane()->raster->set_pixel(0, 0, red);
    inverse.active_plane()->raster->set_pixel(1, 0, blue);
    settings.other_colors = 1;
    result = split_document(inverse, settings);
    check(result.changed && result.cleared_pixels == 1 &&
              !inverse.active_plane()->raster->pixel(0, 0).a &&
              inverse.active_plane()->raster->pixel(1, 0) == blue,
          "mask OtherColor keeps the complement and clears listed color");

    auto grad = make_document(4, 1);
    grad.layers[0].family = 0x11001000;
    grad.layers[0].planes[0].family = 0x11110001;
    const auto alpha_a = Pixel::rgba8(10, 20, 30, 77);
    const auto alpha_b = Pixel::rgba8(10, 20, 30, 119);
    grad.active_plane()->raster->set_pixel(0, 0, alpha_a);
    grad.active_plane()->raster->set_pixel(1, 0, alpha_b);
    grad.active_plane()->raster->set_pixel(2, 0, blue);
    settings = select(Pixel::rgba8(10, 20, 30, 255),
                      PlaneSplitTarget::MaskCurrent);
    settings.specify_color_enabled = 1;
    settings.specify_color = Pixel{0x0100, 0x02ff, 0x0301, 0x0400};
    result = split_document(grad, settings);
    const Pixel expected_a{0x0101, 0x0202, 0x0303, alpha_a.a};
    const Pixel expected_b{0x0101, 0x0202, 0x0303, alpha_b.a};
    check(result.changed && result.recolored_pixels == 2 &&
              result.cleared_pixels == 1,
          "color-scale main line uses RGB-only membership");
    check(grad.active_plane()->raster->pixel(0, 0) == expected_a &&
              grad.active_plane()->raster->pixel(1, 0) == expected_b,
          "32-bit SpecifyColor takes high bytes and preserves grad-line alpha");
}

void color_scale_multi_plane_transfer() {
    using namespace retas;
    const auto red = Pixel::rgba8(210, 20, 30, 77);
    const auto blue = Pixel::rgba8(20, 40, 220, 99);
    auto document = make_document(5, 1);
    auto prepared = prepare_binary_color_layer(document);
    check(prepared.changed, "multi-plane fixture preparation");
    auto& layer = document.layers[0];
    layer.family = 0x11001000;

    Plane color_first = plane(layer, 0x12100001);
    color_first.raster.emplace(5, 1, 32, 144);
    color_first.pixels_changed = true;
    Plane line_first = plane(layer, 0x11110002);
    line_first.family = 0x11110001;
    line_first.raster.emplace(5, 1, 32, 144);
    line_first.raster->set_pixel(0, 0, red);
    line_first.pixels_changed = true;
    Plane color_last = color_first;
    color_last.raster.emplace(5, 1, 32, 144);
    Plane line_last = line_first;
    line_last.raster.emplace(5, 1, 32, 144);
    line_last.raster->set_pixel(1, 0, blue);
    layer.planes = {std::move(color_first), std::move(line_first),
                    std::move(color_last), std::move(line_last)};

    auto settings = select(red, PlaneSplitTarget::Color);
    settings.colors[1] = {blue, 1};
    const auto result = split_document(document, settings);
    check(result.changed && result.moved_pixels == 2,
          "color-scale split enumerates every source-category plane");
    const auto& changed_layer = document.layers[0];
    check(!changed_layer.planes[0].raster->pixel(0, 0).a &&
              changed_layer.planes[2].raster->pixel(0, 0) == red &&
              changed_layer.planes[2].raster->pixel(1, 0) == blue,
          "send mode chooses the final matching destination plane");
    check(!changed_layer.planes[1].raster->pixel(0, 0).a &&
              !changed_layer.planes[3].raster->pixel(1, 0).a,
          "all moved color-scale sources are cleared atomically");
}

void mid_operation_cancel_is_atomic() {
    using namespace retas;
    constexpr int size = 4096;
    auto document = make_document(size, size);
    check(prepare_binary_color_layer(document).changed,
          "cancellation fixture preparation");
    auto& color = *plane(document.layers[0], 0x12100001).raster;
    auto red_tile = std::make_shared<Bytes>(color.tile_bytes(), 0);
    for (std::size_t offset = 0; offset < red_tile->size(); offset += 4) {
        (*red_tile)[offset + 2] = 255;
        (*red_tile)[offset + 3] = 255;
    }
    for (int y = 0; y < size / Raster::tile_side; ++y)
        for (int x = 0; x < size / Raster::tile_side; ++x)
            color.tiles[{x, y}] = red_tile;

    std::stop_source stop;
    std::atomic_bool started{};
    std::atomic_bool finished{};
    PlaneSplitResult result;
    std::jthread worker([&] {
        started.store(true, std::memory_order_release);
        result = split_document(document,
                                select(Pixel::rgba8(255, 0, 0),
                                       PlaneSplitTarget::MainLine),
                                stop.get_token());
        finished.store(true, std::memory_order_release);
    });
    while (!started.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const bool was_running = !finished.load(std::memory_order_acquire);
    stop.request_stop();
    worker.join();
    check(was_running && result.handled && result.cancelled && !result.changed,
          "in-flight cancellation is observed before the worker completes");
    check(color.tiles.begin()->second == red_tile &&
              color.pixel(0, 0) == Pixel::rgba8(255, 0, 0) &&
              !plane(document.layers[0], 0x11110002).raster->pixel(0, 0).a,
          "in-flight cancellation publishes no partial raster or graph change");
}

void no_match_cancel_failure_and_undo() {
    using namespace retas;
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    auto initial = make_document(8, 1);
    initial.active_plane()->raster->set_pixel(0, 0, black);

    auto no_match = initial;
    auto result = split_document(
        no_match, select(red, PlaneSplitTarget::MainLine));
    check(result.handled && !result.changed && !result.cancelled &&
              no_match.layers[0].family == 0x10000100 &&
              no_match.layers[0].planes.size() == 1 &&
              no_match.active_plane()->raster->pixel(0, 0) == black,
          "send-to-plane no-match leaves flat topology untouched");

    std::stop_source stop;
    stop.request_stop();
    auto cancelled = initial;
    result = split_document(cancelled,
                            select(black, PlaneSplitTarget::MainLine),
                            stop.get_token());
    check(result.handled && result.cancelled && !result.changed &&
              cancelled.layers[0].family == 0x10000100 &&
              cancelled.active_plane()->raster->pixel(0, 0) == black,
          "pre-cancel leaves document and topology unchanged");

    auto unsupported = make_document(8, 1, 8);
    const auto before_family = unsupported.layers[0].family;
    result = prepare_binary_color_layer(unsupported);
    check(!result.handled && !result.changed && !result.error.empty() &&
              unsupported.layers[0].family == before_family &&
              unsupported.layers[0].planes.size() == 1,
          "unsupported raster failure is atomic and returns an error");

    auto vector = make_document(8, 1);
    vector.layers[0].family = 0x21200000;
    vector.layers[0].planes[0].family = 0x21210001;
    vector.layers[0].planes[0].raster->set_pixel(0, 0, black);
    auto vector_color = vector.layers[0].planes[0];
    vector_color.family = 0x22100001;
    vector_color.raster.emplace(8, 1, 32, 144);
    vector.layers[0].planes.push_back(std::move(vector_color));
    result = split_document(vector,
                            select(black, PlaneSplitTarget::Color));
    check(result.handled && !result.changed && !result.cancelled &&
              vector.layers[0].planes[0].raster->pixel(0, 0) == black &&
              !vector.layers[0].planes[1].raster->pixel(0, 0).a,
          "vector category planes are a safe handled no-op in send mode");

    Document editor(initial);
    auto before = editor.data;
    result = prepare_binary_color_layer(editor.data);
    check(result.changed, "flat preparation produces caller-committable result");
    result = split_document(editor.data,
                            select(black, PlaneSplitTarget::MainLine));
    check(result.changed, "split produces caller-committable result");
    editor.commit(std::move(before), "分离");
    check(editor.modified() && editor.can_undo(),
          "caller-owned transaction records split as one edit");
    editor.undo();
    check(!editor.modified() && editor.data.layers[0].family == 0x10000100 &&
              editor.data.active_plane()->raster->pixel(0, 0) == black,
          "one undo restores pre-split pixels and plane graph");
}

#ifdef PAINTMAN_PLANE_SPLIT_UI_CONTRACTS
void plane_split_ui_contracts() {
    using namespace retas;
    QTemporaryDir settings_root;
    check(settings_root.isValid(), "temporary UI settings root");
    QCoreApplication::setOrganizationName("RETASRebuildPlaneSplitTest");
    QCoreApplication::setApplicationName("PaintManPlaneSplitTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       settings_root.path());
    QSettings().clear();

    paintman::PlaneSplitDialog dialog;
    auto settings = default_plane_split_settings();
    settings.colors[0] = {Pixel{0x1122, 0x3344, 0x5566, 0x7788}, 1};
    settings.specify_color_enabled = 1;
    dialog.set_settings(settings);
    auto* table = dialog.findChild<QTableWidget*>("plane-split-colors");
    auto* remove = dialog.findChild<QPushButton*>("plane-split-delete-color");
    auto* capture = dialog.findChild<QPushButton*>("plane-split-capture-color");
    auto* specify = dialog.findChild<QPushButton*>("plane-split-mask-color");
    check(table && remove && capture && specify, "split dialog exposes stable controls");

    table->selectRow(0);
    remove->click();
    check(table->rowCount() == 7 && dialog.settings().colors.size() == 7,
          "split dialog refuses deletion below seven rows");

    dialog.current_color = [] { return Pixel::rgba8(255, 255, 255); };
    capture->click();
    check(dialog.settings().colors[0].done == 0,
          "captured pure white cannot auto-enable a split row");
    dialog.current_color = [] { return Pixel::rgba8(12, 34, 56, 0); };
    capture->click();
    check(dialog.settings().colors[0].done == 0,
          "captured transparent color cannot auto-enable a split row");
    dialog.current_color = [] { return Pixel::rgba8(12, 34, 56, 19); };
    capture->click();
    check(dialog.settings().colors[0].done == 1,
          "captured visible nonwhite color enables a split row");

    QContextMenuEvent context(QContextMenuEvent::Mouse, QPoint(1, 1),
                              specify->mapToGlobal(QPoint(1, 1)));
    QApplication::sendEvent(specify, &context);
    check(dialog.settings().specify_color.a == 65535 &&
              dialog.settings().specify_color_enabled == 1,
          "SpecifyColor capture forces opaque alpha and enables masking color");

    settings = dialog.settings();
    settings.colors[0].color = {0x1122, 0x3344, 0x5566, 0x7788};
    dialog.set_settings(settings);
    QSettings persisted;
    persisted.beginGroup("BatchSplit");
    check(persisted.value("Color-0").toULongLong() == 0x7788556633441122ull,
          "split dialog persists native RTCOLORREF64 word order");
    check(persisted.value("ListSize").toInt() == 7,
          "split dialog persists the seven-row minimum");
}
#endif

} // namespace

int main(int argc, char** argv) {
    try {
#ifdef PAINTMAN_PLANE_SPLIT_UI_CONTRACTS
        QApplication application(argc, argv);
#else
        (void)argc;
        (void)argv;
#endif
        defaults_and_flat_split();
        pff_color_and_activation_contracts();
        inverse_and_existing_pair_transfer();
        masking_and_wide_color();
        mask_polarity_and_grad_line_contracts();
        color_scale_multi_plane_transfer();
        mid_operation_cancel_is_atomic();
        no_match_cancel_failure_and_undo();
#ifdef PAINTMAN_PLANE_SPLIT_UI_CONTRACTS
        plane_split_ui_contracts();
#endif
        std::cout << checks << " plane operation checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
