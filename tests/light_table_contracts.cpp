#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include "retas/document.hpp"
#include "retas/layer_plane.hpp"
#include "retas/text_tool.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/vector_geometry.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {

int checks{};

void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

bool near(double left, double right, double tolerance = 1e-9) {
    return std::abs(left - right) <= tolerance;
}

QString write_png(const QString& directory, const QString& name, QRgb color) {
    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(color);
    const QString path = directory + "/" + name;
    if (!image.save(path, "PNG")) throw std::runtime_error("could not create PNG fixture");
    return path;
}

void write_bytes(const QString& path, const retas::Bytes& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) throw std::runtime_error("could not create binary fixture");
    if (file.write(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())) != qsizetype(bytes.size()))
        throw std::runtime_error("short fixture write");
}

QByteArray read_bytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("could not read fixture");
    return file.readAll();
}

QString write_line_paint_cel(const QString& directory) {
    auto document = retas::make_document(4, 4, 32, 144);
    auto& layer = document.layers.front();
    layer.family = 0x11000800;
    auto& paint = layer.planes.front();
    paint.family = 0x12100001;
    paint.raster->set_pixel(1, 1, retas::Pixel::rgba8(220, 30, 40));
    retas::Plane line;
    line.family = 0x11110002;
    line.common = paint.common;
    line.raster = retas::Raster(4, 4, 32, 144);
    line.raster->set_pixel(0, 0, retas::Pixel::rgba8(0, 0, 0));
    line.pixels_changed = true;
    layer.planes.push_back(std::move(line));
    const QString path = directory + "/line-paint.cel";
    write_bytes(path, retas::encode_cel(document));
    return path;
}

QString write_layer_family_cel(const QString& directory) {
    auto document = retas::make_document(14, 1, 32, 144);
    const auto common = document.layers.front().common;
    document.layers.clear();
    constexpr std::array<std::uint32_t, 14> families{
        0x12000200, 0x11000800, 0x10000400, 0x10010000, 0x40001000,
        0x14002000, 0x10000100, 0x40000800, 0x18004000, 0x40020000,
        0x48040800, 0x40000200, 0x10008000, 0x22100000,
    };
    for (int index = 0; index < int(families.size()); ++index) {
        retas::Layer layer;
        layer.family = families[index];
        layer.common = common;
        layer.common.flags[1] = index == 13 ? 0 : 1;
        const auto color=retas::Pixel::rgba8(10+index,20,30);
        std::uint32_t child=0x10000001;
        if(index==0||index==5)child=0x11210001;
        if(index==1)child=0x12100001;
        if(index==4)child=0x40001008;
        if(index==9)child=0x40000080;
        if(index==11)child=0x40000010;
        if(index==13)child=0x21210001;
        retas::Plane plane;
        if(index==7||index==10){
            plane.family=0x40000004;plane.common=common;
            retas::TextParameters text;text.text=retas::ascii(" ");text.font_name=retas::ascii("Arial");text.font_size=1;
            text.line_enabled=1;text.line_anchor={index,0};text.text_anchor={index+1,100};
            text.line_color=std::uint32_t(10+index)|(20u<<8)|(30u<<16);
            plane.specific=retas::encode_text_parameters(text);
        }else{
            const auto packed=std::uint64_t(color.r)|(std::uint64_t(color.g)<<16)|(std::uint64_t(color.b)<<32)|(std::uint64_t(color.a)<<48);
            plane=retas::make_plane(layer,child,{},packed,{});
            if(plane.raster){
                if(index==0||index==5){auto tile=std::make_shared<retas::Bytes>(plane.raster->tile_bytes(),0);for(int y=0;y<8;++y)(*tile)[y*32+index]=0xff;plane.raster->tiles[{0,0}]=std::move(tile);}
                else plane.raster->set_pixel(index,0,color);
                plane.pixels_changed=true;
            }
        }
        if(index==11){retas::Writer scope;scope.i32(0);layer.specific=scope.data;retas::AdjustParameters adjust;adjust.settings=retas::ContrastSettings{0,10};plane.specific=retas::encode_adjust_parameters(adjust);}
        if(index==13){retas::VectorLineArchive archive;archive.high_water.fill(-1);layer.specific=retas::encode_vector_line_archive(archive);}
        layer.planes.push_back(std::move(plane));
        document.layers.push_back(std::move(layer));
    }
    // Apply the nonidentity Adjust only to Draw/Paint before it. Ordinary
    // Text keeps its native colors; this does not depend on legacy font-cache
    // adapters' handling of tables. Draw masks ignore RGB tables; Paint adds10.
    std::rotate(document.layers.begin()+2,document.layers.begin()+11,document.layers.begin()+12);
    const QString path = directory + "/layer-families.cel";
    write_bytes(path, retas::encode_cel(document));
    return path;
}

retas::Pixel mapped_pixel(const retas::FillReference& reference, int x, int y) {
    const auto& m = reference.target_to_reference;
    const int rx = int(std::floor(m[0] * x + m[1] * y + m[2]));
    const int ry = int(std::floor(m[3] * x + m[4] * y + m[5]));
    return reference.raster->pixel(rx, ry);
}

} // namespace

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    application.setOrganizationName("PaintManContractTests");
    application.setApplicationName("LightTable");
    QTemporaryDir settings_directory;
    QTemporaryDir fixtures;
    if (!settings_directory.isValid() || !fixtures.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_directory.path());
    QSettings().clear();

    using namespace paintman;
    try {
        auto unknown = retas::make_document(2, 2);unknown.layers.front().family = 0x77777777;
        const auto unknown_path=fixtures.path()+"/unknown-family.cel";
        write_bytes(unknown_path,retas::encode_cel(unknown));
        LightTableModel unknown_model;const auto unknown_result=unknown_model.load_paths({unknown_path});
        check(unknown_result.loaded==0&&unknown_result.failures.size()==1,
              "Light Table independently rejects unknown source layer families instead of partially rendering them");
        const QString cel = write_line_paint_cel(fixtures.path());
        const QString layer_families = write_layer_family_cel(fixtures.path());
        const QByteArray cel_before = read_bytes(cel);
        const QByteArray layer_families_before = read_bytes(layer_families);
        const QString missing = fixtures.path() + "/missing.png";

        LightTableModel model;
        check(model.policy() == LightTablePolicy{},
              "Light Table policy starts from the recovered ten-field defaults");
        int model_changes{};
        model.changed = [&] { ++model_changes; };
        const auto load = model.load_paths({cel, missing});
        check(load.loaded == 1 && load.failures.size() == 1, "LOAD commits valid references and reports failures per item");
        check(model.current_set() && model.current_set()->entries.size() == 1, "loaded entry belongs to current set");
        const auto* item = model.current_set()->entries.front().get();
        const std::uint64_t id = item->id;
        check(item->selected && item->source_document && item->composite_raster,
              "entry owns decoded source document and composite raster");
        check(item->opacity == 90, "new rows retain the recovered default opacity");
        check(item->line_raster && item->paint_raster, "line and paint reference rasters are materialized separately");
        check(item->line_raster->pixel(0, 0) == retas::Pixel::rgba8(0, 0, 0), "line cache contains main-line pixel");
        check(item->paint_raster->pixel(1, 1) == retas::Pixel::rgba8(220, 30, 40), "paint cache contains paint pixel");
        check(model_changes == 1, "multi-path load emits one model change");

        auto render = model.render_items({10, 10}, 144);
        check(render.size() == 1 && render.front().raster == item->composite_raster, "color render uses composite source");
        check(render.front().reference_to_document.map(QPointF(2, 2)) == QPointF(5, 5),
              "default transform aligns source and document centers");
        LightTableTransform transform;
        transform.offset = {1, -1};
        transform.scale_percent = 200;
        check(model.set_entry_transform(id, transform), "entry transform mutation");
        check(model.set_entry_opacity(id, 50) && model.set_all_opacity(40), "item and set opacity mutation");
        render = model.render_items({10, 10}, 144);
        check(render.front().reference_to_document.map(QPointF(2, 2)) == QPointF(6, 4),
              "transform keeps source center anchored before applying offset");
        check(near(render.front().opacity, 0.2), "render opacity multiplies item and set percentages");
        check(model.set_entry_opacity(id, 1) && model.set_all_opacity(50),
              "fractional effective-opacity fixture setup");
        render = model.render_items({10, 10}, 144);
        check(render.empty(), "effective opacity uses original RT half-tie-to-zero and skips zero-opacity rows");
        model.set_entry_opacity(id, 25);
        render = model.render_items({10, 10}, 144);
        check(render.size() == 1 && render.front().effective_opacity_percent == 12 &&
                  near(render.front().opacity, 0.12),
              "row opacity matches original DLL MulDiv 25 times 50 percent vector");
        model.set_entry_opacity(id, 50);
        model.set_all_opacity(40);
        check(model.reset_selected_alignment(), "alignment reset applies to selected entries");
        check(model.entry(id)->transform == LightTableTransform{}, "alignment reset restores zero offset, 100 scale and zero angle");

        transform.scale_percent = 1;
        transform.angle_degrees = 181;
        transform.offset = {std::numeric_limits<double>::quiet_NaN(),
                            std::numeric_limits<double>::infinity()};
        check(model.set_entry_transform(id, transform) && model.entry(id)->transform.scale_percent == 5 &&
                  model.entry(id)->transform.angle_degrees == -179 &&
                  model.entry(id)->transform.offset == QPointF{},
              "transform setter clamps scale, sanitizes offsets and applies one angle correction");
        transform = model.entry(id)->transform;
        transform.angle_degrees = 725;
        check(model.set_entry_transform(id, transform) && model.entry(id)->transform.angle_degrees == 365,
              "angle normalization performs exactly one correction for large positive values");
        transform.angle_degrees = -725;
        check(model.set_entry_transform(id, transform) && model.entry(id)->transform.angle_degrees == -365,
              "angle normalization performs exactly one correction for large negative values");
        transform = model.entry(id)->transform;
        transform.mirror_horizontal = true;
        transform.offset = {5, 7};
        transform.scale_percent = 125;
        transform.angle_degrees = 30;
        model.set_entry_transform(id, transform);
        check(model.reset_selected_alignment(), "alignment reset clears corrected transform values");
        check(model.entry(id)->transform.offset == QPointF{} &&
                  model.entry(id)->transform.scale_percent == 100 &&
                  model.entry(id)->transform.angle_degrees == 0 &&
                  model.entry(id)->transform.mirror_horizontal,
              "alignment reset preserves independent mirror flags");
        model.set_entry_transform(id, LightTableTransform{});

        const auto references = model.fill_references({}, {4, 4}, 144);
        check(references.light_line && references.light_color, "fill provider exposes aligned line and color sources");
        check(mapped_pixel(*references.light_line, 0, 0) == retas::Pixel::rgba8(0, 0, 0),
              "light-line matrix maps active-plane coordinates to reference pixels");
        check(mapped_pixel(*references.light_color, 1, 1) == retas::Pixel::rgba8(220, 30, 40),
              "light-color matrix maps active-plane coordinates to reference pixels");
        const auto offset_references = model.fill_references({3, 4}, {4, 4}, 144);
        check(offset_references.light_line && near(offset_references.light_line->target_to_reference[2], 3) &&
                  near(offset_references.light_line->target_to_reference[5], 4),
              "fill matrix folds the active plane origin into target-local coordinates");
        check(model.color_at({1, 1}, {4, 4}, 144) == retas::Pixel::rgba8(220, 30, 40),
              "Light Table picker returns the visible raw paint color");
        check(model.has_light_line() && model.has_light_color(), "fill option availability follows visible sources");

        LightTableModel layer_view_model;
        check(layer_view_model.load_paths({layer_families}).loaded == 1,
              "ViewLayers family fixture loads");
        // Source payloads survive private no-image preparation, including
        // both auxiliary families and the hidden typed Vector archive.
        const auto& retained=*layer_view_model.current_set()->entries.front()->source_document;
        check(retained.layers[5].planes[0].family==0x40001008&&retained.layers[10].planes[0].family==0x40000080&&retained.layers[13].planes[0].family==0x21210001,"LightTable retains typed source children");
        for(int kind=0;kind<6;++kind){
            auto malformed=retained;auto& owner=malformed.layers[kind<3?5:10];owner.common.flags[1]=0;
            auto& child=owner.planes[0];if(kind%3==0)child.family=0x12100001;if(kind%3==1)child.specific={1};if(kind%3==2)child.family=kind<3?0x40000080:0x40001008;
            const auto path=fixtures.path()+"/invalid-helper-"+QString::number(kind)+".cel";write_bytes(path,retas::encode_cel(malformed));
            LightTableModel rejected;const auto result=rejected.load_paths({path});check(result.loaded==0&&result.failures.size()==1,"hidden malformed Frame/VP is rejected before ViewLayers filtering");
        }
        const auto layer_view_id = layer_view_model.current_set()->entries.front()->id;
        check(layer_view_model.entry(layer_view_id)->view_layers ==
                  std::uint32_t(LightTableViewLayer::AllKnown),
              "new Light Table rows default to all ten recovered ViewLayers bits");
        auto layer_view_raster = layer_view_model.render_items({14, 1}, 144).front().raster;
        const auto check_view_pixels=[&](std::uint32_t mask){
            auto raster=layer_view_model.render_items({14,1},144).front().raster;
            constexpr std::array<std::uint32_t,14> required{1,2,4,8,16,32,64,128,256,512,384,0,0,1};
            for(int x=0;x<14;++x){
                const bool drawable=x!=4&&x!=9&&x!=11&&x!=12&&x!=13;
                const auto expected=drawable&&(mask&required[x])==required[x]?retas::Pixel::rgba8(10+x+(x==1?10:0),20+(x==1?10:0),30+(x==1?10:0)):retas::Pixel{};
                if(raster->pixel(x,0)!=expected){auto got=raster->pixel(x,0);qWarning("View mask %x x%d got %u,%u,%u,%u expected %u,%u,%u,%u",mask,x,got.r,got.g,got.b,got.a,expected.r,expected.g,expected.b,expected.a);}check(raster->pixel(x,0)==expected,"ViewLayers complete independent owner-family RGBA row");
            }
        };
        check_view_pixels(0x3ff);
        const auto previous_layer_cache=layer_view_raster;
        check(layer_view_model.set_entry_view_layers(layer_view_id,0),"explicit zero ViewLayers mask is accepted");
        check(layer_view_model.render_items({14,1},144).front().raster!=previous_layer_cache,"ViewLayers mutation rebuilds derived caches");
        check_view_pixels(0);
        for(std::uint32_t bit=1;bit<=0x200;bit<<=1){
            check(layer_view_model.set_entry_view_layers(layer_view_id,bit),"individual ViewLayers bit mutation");
            check_view_pixels(bit);
        }
        check(layer_view_model.set_entry_view_layers(layer_view_id,0x080),"Text-only mask mutation");check_view_pixels(0x080);
        check(layer_view_model.set_entry_view_layers(layer_view_id,0x180),"Text and Indicate mask mutation");check_view_pixels(0x180);

        check(model.set_only_line(true) && model.current_set()->only_line && !model.current_set()->only_paint,
              "OnlyLine is enabled exclusively");
        render = model.render_items({4, 4}, 144);
        check(render.size() == 1 && render.front().raster == model.entry(id)->only_line_raster,
              "OnlyLine selects the line cache for display");
        check(model.set_only_paint(true) && !model.current_set()->only_line && model.current_set()->only_paint,
              "OnlyPaint clears OnlyLine");
        render = model.render_items({4, 4}, 144);
        check(render.size() == 1 && render.front().raster == model.entry(id)->only_paint_raster,
              "OnlyPaint selects the paint cache for display");
        model.set_only_paint(false);

        check(model.set_entry_visible(id, false), "visibility mutation");
        check(model.toggle_show_all() && model.entry(id)->visible, "SHOWALL captures and reveals hidden entries");
        check(model.toggle_show_all() && !model.entry(id)->visible, "second SHOWALL restores visibility snapshot");
        check(model.toggle_hide_all() && !model.entry(id)->visible, "HIDEALL captures and hides entries");
        check(model.set_entry_visible(id, true), "direct visibility edit clears transient snapshot");
        check(model.render_items({4, 4}, 144).size() == 1, "visible color entry participates in render list");

        check(model.set_entry_display_mode(id, LightTableDisplayMode::Monotone),
              "model enters recovered monotone mode");
        render = model.render_items({4, 4}, 144);
        check(render.size() == 1 && render.front().display_mode == LightTableDisplayMode::Monotone &&
                  render.front().raster->pixel(1, 1) == retas::Pixel::rgba8(60, 60, 60),
              "monotone mode applies the recovered 1:4:2 luminance and black tint formula");
        check(model.set_entry_monotone_color(id, QColor(12, 34, 56)),
              "monotone tint mutation rebuilds display caches");
        render = model.render_items({4, 4}, 144);
        check(render.front().raster->pixel(0, 0) == retas::Pixel::rgba8(12, 34, 56),
              "black pixels map exactly to MonotoneColor");
        check(model.set_entry_display_mode(id, LightTableDisplayMode::Halftone),
              "model enters recovered halftone mode");
        render = model.render_items({4, 4}, 144);
        check(render.front().display_mode == LightTableDisplayMode::Halftone &&
                  render.front().raster->pixel(1, 1) == retas::Pixel::rgba8(116, 32, 48),
              "halftone mode independently halves source and tint channels without spatial dithering");
        check(model.set_entry_display_mode(id, LightTableDisplayMode::Color) &&
                  model.render_items({4, 4}, 144).front().raster == model.entry(id)->composite_raster,
              "color mode returns to the unmodified source cache");
        check(model.set_entry_view_layers(id, 0x1234567a),
              "monotone color and raw layer mask remain persistable state");
        check(model.set_entry_display_mode(id, LightTableDisplayMode::Monotone),
              "monotone mode remains serializable after tint setup");

        check(model.add_set("辅助灯箱") == 1 && model.current_set_index() == 1, "set creation selects new set");
        check(model.rename_current_set("动作参考") && model.current_set()->name == "动作参考", "set rename");
        check(model.remove_current_set() && model.current_set_index() == 0, "set removal returns to surviving set");
        check(!model.remove_current_set(), "last Light Table set cannot be removed");

        QSettings settings;
        model.save_settings(settings);
        settings.sync();
        settings.beginGroup("Data/LightTable");
        check(settings.value("SetCount").toInt() == 1, "persistence emits exact set-count root");
        settings.beginGroup("TableSet1/Table1");
        check(settings.value("Path").toString() == QFileInfo(cel).canonicalFilePath(), "persistence emits source Path");
        check(settings.contains("Visible") && settings.contains("Resolution") && settings.contains("ViewLayers"),
              "persistence emits recovered row fields");
        check(settings.value("MonotoneColor").toUInt() == 0x0038220c,
              "MonotoneColor persists in original COLORREF byte order");
        settings.endGroup();
        settings.endGroup();
        settings.beginGroup("Data/LightTablePalette");
        check(settings.value("Sequence").toInt() == 1 &&
                  !settings.value("HiQualityRotateImage").toBool() &&
                  settings.value("OpacityMax").toInt() == 90 &&
                  settings.value("OpacityDown").toInt() == 10 &&
                  settings.value("3DStep").toInt() == 1,
              "policy persistence emits the recovered ten-field defaults");
        settings.endGroup();

        LightTableModel restored;
        const auto restored_result = restored.restore_settings(settings);
        check(restored_result.loaded == 1 && restored.current_set()->entries.size() == 1,
              "settings restore materializes existing source rows");
        const auto* restored_item = restored.current_set()->entries.front().get();
        check(!restored_item->selected, "selection remains transient across persistence");
        check(restored_item->monotone_color == QColor(12, 34, 56) &&
                  restored_item->monotone_color_wire == 0x0038220c &&
                  restored_item->view_layers == 0x1234567a,
              "row color and layer mask round trip");
        const auto restored_render = restored.render_items({4, 4}, 144);
        check(restored_render.size() == 1 &&
                  restored_render.front().display_mode == LightTableDisplayMode::Monotone &&
                  restored_render.front().raster->pixel(0, 0) == retas::Pixel::rgba8(12, 34, 56),
              "restored display mode rebuilds its derived raster from persisted COLORREF tint");
        check(read_bytes(cel) == cel_before, "Light Table load, display, fill and persistence never mutate source Cel");

        check(QDir(fixtures.path()).mkdir("sequence"), "sequence fixture directory");
        const QString s1 = write_png(fixtures.path() + "/sequence", "s1.png", qRgba(10, 20, 30, 255));
        const QString s2 = write_png(fixtures.path() + "/sequence", "s2.png", qRgba(40, 50, 60, 255));
        const QString s10 = write_png(fixtures.path() + "/sequence", "s10.png", qRgba(70, 80, 90, 255));
        check(QDir(fixtures.path()).mkdir("display-mode"), "display-mode fixture directory");
        const QString mode_source = write_png(fixtures.path() + "/display-mode", "odd.png",
                                              qRgba(3, 5, 7, 127));
        LightTableModel display_mode_model;
        check(display_mode_model.load_paths({mode_source}).loaded == 1,
              "display-mode alpha fixture loads");
        const auto display_mode_id = display_mode_model.selected_entries().front()->id;
        display_mode_model.set_entry_monotone_color(display_mode_id, QColor(1, 3, 5));
        display_mode_model.set_entry_display_mode(display_mode_id, LightTableDisplayMode::Halftone);
        const auto halftone_pixel = display_mode_model.render_items({4, 4}, 144).front().raster->pixel(0, 0);
        check(halftone_pixel == retas::Pixel::rgba8(1, 3, 5, 127),
              "halftone halves odd source and tint lanes separately and preserves source alpha");
        display_mode_model.set_entry_display_mode(display_mode_id, LightTableDisplayMode::Monotone);
        const auto monotone_pixel = display_mode_model.render_items({4, 4}, 144).front().raster->pixel(0, 0);
        check(monotone_pixel.a == 127 * 257,
              "monotone display transformation preserves source alpha");
        check(display_mode_model.set_only_line(true) &&
                  display_mode_model.render_items({4, 4}, 144).front().raster->pixel(0, 0).a == 127 * 257,
              "OnlyLine falls back to the full source for ordinary images without filterable PaintMan layers");
        display_mode_model.set_only_line(false);
        LightTableModel sequence_model;
        check(sequence_model.load_paths({s1}).loaded == 1, "standalone sequence source load");
        check(sequence_model.navigate_selected(-1) && sequence_model.selected_entries().front()->path == QFileInfo(s10).canonicalFilePath(),
              "PREV wraps selected source to last sibling");
        check(sequence_model.navigate_selected(1) && sequence_model.selected_entries().front()->path == QFileInfo(s1).canonicalFilePath(),
              "NEXT wraps selected source to first sibling");
        check(sequence_model.goto_selected_frame(1) && sequence_model.selected_entries().front()->path == QFileInfo(s2).canonicalFilePath(),
              "GOTOFRAME materializes requested sibling");

        LightTableModel multi_navigation;
        check(multi_navigation.load_paths({s1, s2}, true).loaded == 2, "multi-selection navigation fixtures load");
        const std::array<std::uint64_t, 2> navigation_ids{
            multi_navigation.current_set()->entries[0]->id,
            multi_navigation.current_set()->entries[1]->id};
        multi_navigation.set_selected(navigation_ids);
        auto step_policy = multi_navigation.policy();
        step_policy.step_3d = 2;
        multi_navigation.set_policy(step_policy);
        check(multi_navigation.navigate_selected(1) &&
                  QFileInfo(multi_navigation.entry(navigation_ids[0])->path).fileName() == "s10.png" &&
                  QFileInfo(multi_navigation.entry(navigation_ids[1])->path).fileName() == "s1.png",
              "NEXT advances every selected sequence source by configured step with wrapping");
        check(!multi_navigation.goto_selected_frame(0),
              "GOTOFRAME rejects multiple selected reference sources");

        LightTableModel reference_priority;
        check(reference_priority.load_paths({s1, s2}).loaded == 2, "fill-reference priority fixtures load");
        auto priority_refs = reference_priority.fill_references({}, {4, 4}, 144);
        check(priority_refs.light_color && mapped_pixel(*priority_refs.light_color, 0, 0) ==
                  retas::Pixel::rgba8(10, 20, 30),
              "selected reference has priority for LightColor fill sampling");
        reference_priority.set_selected(std::span<const std::uint64_t>{});
        priority_refs = reference_priority.fill_references({}, {4, 4}, 144);
        check(priority_refs.light_color && mapped_pixel(*priority_refs.light_color, 0, 0) ==
                  retas::Pixel::rgba8(40, 50, 60),
              "fill reference fallback retains its independently configured candidate order");
        check(reference_priority.color_at({0, 0}, {4, 4}, 144) == retas::Pixel::rgba8(10, 20, 30),
              "Light Table direct picker samples the first visible native table record");
        const auto first_priority_id = reference_priority.current_set()->entries[0]->id;
        reference_priority.set_entry_visible(first_priority_id, false);
        check(reference_priority.toggle_show_all() &&
                  reference_priority.current_set()->entries[0]->visible &&
                  reference_priority.current_set()->entries[1]->visible,
              "SHOWALL snapshots mixed visibility before revealing every row");
        check(reference_priority.toggle_hide_all() &&
                  !reference_priority.current_set()->entries[0]->visible &&
                  !reference_priority.current_set()->entries[1]->visible,
              "direct SHOWALL to HIDEALL switch replaces the opposite snapshot mode");
        check(reference_priority.toggle_hide_all() &&
                  reference_priority.current_set()->entries[0]->visible &&
                  reference_priority.current_set()->entries[1]->visible,
              "second HIDEALL restores the visibility captured at the direct switch");

        LightTableModel automatic_opacity;
        auto opacity_policy = automatic_opacity.policy();
        opacity_policy.auto_opacity = true;
        opacity_policy.opacity_max = 35;
        opacity_policy.opacity_down = 20;
        automatic_opacity.set_policy(opacity_policy);
        check(automatic_opacity.load_paths({s1, s2, s10}).loaded == 3 &&
                  automatic_opacity.current_set()->entries[0]->opacity == 35 &&
                  automatic_opacity.current_set()->entries[1]->opacity == 15 &&
                  automatic_opacity.current_set()->entries[2]->opacity == 10,
              "automatic opacity covers the entire set and floors values at ten");
        automatic_opacity.select_only(automatic_opacity.current_set()->entries[1]->id);
        check(automatic_opacity.remove_selected() &&
                  automatic_opacity.current_set()->entries[0]->opacity == 35 &&
                  automatic_opacity.current_set()->entries[1]->opacity == 15,
              "deleting rows reapplies automatic opacity to surviving order");

        LightTableModel registered;
        LightTablePolicy clear_policy = registered.policy();
        clear_policy.clear_current_table = true;
        registered.set_policy(clear_policy);
        check(registered.load_paths({cel}).loaded == 1, "preexisting sequence-registration row");
        const auto registration = registered.register_sequence({{s1, s2, s10}, 1, 1});
        check(registration.loaded == 3 && registration.removed == 1 && registered.current_set()->entries.size() == 3,
              "sequence registration clears by policy and imports bounded neighborhood per item");
        check(registered.selected_entries().size() == 1 && registered.selected_entries().front()->sequence_source,
              "registered sequence rows retain source category and first-survivor selection");

        check(QDir(fixtures.path()).mkdir("reload"), "reload fixture directory");
        const QString r1 = write_png(fixtures.path() + "/reload", "r1.png", qRgba(1, 2, 3, 255));
        const QString r2 = write_png(fixtures.path() + "/reload", "r2.png", qRgba(4, 5, 6, 255));
        LightTableModel reload_model;
        check(reload_model.load_paths({r1, r2}).loaded == 2, "reload fixtures load");
        const auto first_id = reload_model.current_set()->entries.front()->id;
        reload_model.select_only(first_id);
        check(QFile::remove(r2), "remove unselected source fixture");
        const auto reload = reload_model.reload_selected();
        check(reload.loaded == 1 && reload.removed == 1 && reload_model.current_set()->entries.size() == 1,
              "RELOAD refreshes selected existing rows and removes every missing row");

        QSettings invalid_rows;
        invalid_rows.beginGroup("MissingLightTable");
        invalid_rows.setValue("SetCount", 1);
        invalid_rows.beginGroup("TableSet1");
        invalid_rows.setValue("TableCount", 2);
        invalid_rows.beginGroup("Table1");
        invalid_rows.setValue("Path", missing);
        invalid_rows.endGroup();
        invalid_rows.beginGroup("Table2");
        invalid_rows.setValue("Path3D", fixtures.path() + "/unsupported.3d");
        invalid_rows.endGroup();
        invalid_rows.endGroup();
        invalid_rows.endGroup();
        LightTableModel missing_rows;
        const auto missing_restore = missing_rows.restore_settings(invalid_rows, "MissingLightTable");
        check(missing_restore.loaded == 0 && missing_restore.removed == 2 &&
                  missing_rows.current_set()->entries.empty(),
              "restore destroys missing and unsupported 3D rows without placeholders");

        QSettings missing_view_layers;
        missing_view_layers.beginGroup("LegacyLightTable");
        missing_view_layers.setValue("SetCount", 1);
        missing_view_layers.beginGroup("TableSet1");
        missing_view_layers.setValue("TableCount", 1);
        missing_view_layers.beginGroup("Table1");
        missing_view_layers.setValue("Path", layer_families);
        missing_view_layers.setValue("Flags", 0x0c);
        missing_view_layers.setValue("MonotoneColor", qulonglong(0xa038220c));
        missing_view_layers.endGroup();
        missing_view_layers.endGroup();
        missing_view_layers.endGroup();
        LightTableModel legacy_view_layers;
        check(legacy_view_layers.restore_settings(missing_view_layers, "LegacyLightTable").loaded == 1 &&
                  legacy_view_layers.current_set()->entries.front()->view_layers ==
                      std::uint32_t(LightTableViewLayer::AllKnown) &&
                  legacy_view_layers.current_set()->entries.front()->monotone_color_wire == 0xa038220c &&
                  legacy_view_layers.current_set()->entries.front()->monotone_color == QColor(12, 34, 56) &&
                  legacy_view_layers.render_items({14, 1}, 144).front().display_mode ==
                      LightTableDisplayMode::Monotone,
              "missing ViewLayers retains 0x3ff and malformed dual mode bits prefer Monotone");

        auto panel_model = std::make_shared<LightTableModel>();
        check(panel_model->load_paths({cel}).loaded == 1, "panel model source load");
        LightTablePanel panel;
        panel.set_model(panel_model);
        check(panel.findChild<QListWidget*>("light-table-entry-list") &&
                  panel.findChild<QPushButton*>("light-table-command-lighttablepalette_load") &&
                  panel.findChild<QPushButton*>("light-table-mode-color"),
              "panel exposes stable entry-list and command object names");
        check(panel.command_state("LIGHTTABLEPALETTE_VIEW_COLOR") == LightTableCommandState::Checked,
              "color mode query is checked for selected color entry");
        check(panel.command_state("LIGHTTABLEPALETTE_VIEW_MONOTONE") == LightTableCommandState::Enabled &&
                  panel.command_state("LIGHTTABLEPALETTE_VIEW_HALFTONE") == LightTableCommandState::Enabled,
              "statically closed monochrome and halftone commands are enabled for selected rows");
        check(panel.execute_command("LIGHTTABLEPALETTE_VIEW_MONOTONE") &&
                  panel.command_state("LIGHTTABLEPALETTE_VIEW_MONOTONE") == LightTableCommandState::Checked &&
                  panel.execute_command("LIGHTTABLEPALETTE_VIEW_COLOR"),
              "view-mode public commands normalize selected row mode bits and checked state");
        check(panel.command_state("LIGHTTABLEPALETTE_SWAPIMAGE") == LightTableCommandState::Disabled,
              "SWAP query requires an active owner handoff callback");
        panel.set_interaction_blocked(true);
        check(panel.interaction_blocked() &&
                  panel.command_state("LIGHTTABLEPALETTE_SETTING") == LightTableCommandState::Disabled &&
                  !panel.execute_command("LIGHTTABLEPALETTE_SETTING"),
              "Layer Palette busy gate disables and rejects every Light Table command");
        panel.set_interaction_blocked(false);
        QString opened;
        panel.open_copy_requested = [&](const QString& path) { opened = path; };
        check(panel.execute_command("LIGHTTABLEPALETTE_OPEN") && opened == QFileInfo(cel).canonicalFilePath(),
              "OPEN delegates a copy without rebinding the row");
        QString swapped_reference;
        panel.swap_image_requested = [&](const QString& reference_path) -> bool {
            swapped_reference = reference_path;
            return panel_model->replace_selected_source(s1);
        };
        check(panel.execute_command("LIGHTTABLEPALETTE_SWAPIMAGE") &&
              swapped_reference == QFileInfo(cel).canonicalFilePath() &&
              panel_model->selected_entries().front()->path == QFileInfo(s1).canonicalFilePath(),
              "SWAP owner commits row handoff without a second panel mutation");
        const QString before_same_path_swap = panel_model->selected_entries().front()->path;
        panel.swap_image_requested = [](const QString& reference_path) -> bool {
            return false;
        };
        check(panel.execute_command("LIGHTTABLEPALETTE_SWAPIMAGE") &&
                  panel_model->selected_entries().front()->path == before_same_path_swap,
              "same-path SWAP is handled without rebinding the row");
        const QString before_cancelled_swap = panel_model->selected_entries().front()->path;
        panel.swap_image_requested = [](const QString&) -> bool { return false; };
        check(panel.execute_command("LIGHTTABLEPALETTE_SWAPIMAGE") &&
              panel_model->selected_entries().front()->path == before_cancelled_swap,
              "cancelled SWAP is handled without row mutation");
        panel.sequence_context_requested = [&] {
            return std::optional<LightTableSequenceContext>{{{s1, s2, s10}, 1, 0}};
        };
        check(panel.command_state("LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE") == LightTableCommandState::Enabled,
              "sequence registration query follows owner context availability");
        check(panel.execute_command("LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE"),
              "sequence registration command is handled through owner context");

        auto linked_model = std::make_shared<LightTableModel>();
        LightTablePanel linked_panel;
        linked_panel.set_model(linked_model);
        int linked_index = 0;
        linked_panel.sequence_context_requested = [&] {
            return std::optional<LightTableSequenceContext>{{{s1, s2, s10}, linked_index, 1}};
        };
        linked_panel.linked_sequence_step_requested = [&](int direction) { linked_index += direction; };
        linked_panel.linked_sequence_goto_requested = [] {};
        check(linked_panel.command_state("LIGHTTABLEPALETTE_PREV") == LightTableCommandState::Disabled &&
                  linked_panel.command_state("LIGHTTABLEPALETTE_NEXT") == LightTableCommandState::Enabled &&
                  linked_panel.command_state("LIGHTTABLEPALETTE_GOTOFRAME") == LightTableCommandState::Enabled,
              "linked navigation query reflects first-frame boundaries and multi-frame goto");
        linked_index = 2;
        check(linked_panel.command_state("LIGHTTABLEPALETTE_PREV") == LightTableCommandState::Enabled &&
                  linked_panel.command_state("LIGHTTABLEPALETTE_NEXT") == LightTableCommandState::Disabled,
              "linked navigation query reflects last-frame boundaries");
        linked_panel.sequence_context_requested = [] {
            return std::optional<LightTableSequenceContext>{LightTableSequenceContext{}};
        };
        check(linked_panel.command_state("LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE") == LightTableCommandState::Disabled,
              "sequence registration query rejects an empty owner sequence");
        const int linked_index_before_noop = linked_index;
        check(linked_panel.execute_command("LIGHTTABLEPALETTE_PREV") &&
                  linked_panel.execute_command("LIGHTTABLEPALETTE_DELETE") &&
                  linked_index == linked_index_before_noop &&
                  !linked_panel.execute_command("LIGHTTABLEPALETTE_UNKNOWN"),
              "recognized disabled/no-op commands stay handled while unknown commands are rejected");

        auto sequence_swap_model = std::make_shared<LightTableModel>();
        check(sequence_swap_model->load_paths({s1}, true).loaded == 1,
              "sequence-source swap fixture loads");
        LightTablePanel sequence_swap_panel;
        sequence_swap_panel.set_model(sequence_swap_model);
        int sequence_swap_callbacks = 0;
        sequence_swap_panel.swap_image_requested = [&](const QString&) -> bool {
            ++sequence_swap_callbacks;
            return true;
        };
        check(sequence_swap_panel.command_state("LIGHTTABLEPALETTE_SWAPIMAGE") == LightTableCommandState::Disabled &&
                  sequence_swap_panel.execute_command("LIGHTTABLEPALETTE_SWAPIMAGE") &&
                  sequence_swap_callbacks == 0 &&
                  sequence_swap_model->selected_entries().front()->path == QFileInfo(s1).canonicalFilePath(),
              "sequence-source SWAP is handled before invoking document handoff and leaves the row unchanged");

        auto layer_dialog_model = std::make_shared<LightTableModel>();
        check(layer_dialog_model->load_paths({layer_families}).loaded == 1,
              "layer-view dialog fixture loads");
        LightTablePanel layer_dialog_panel;
        layer_dialog_panel.set_model(layer_dialog_model);
        const auto dialog_entry_id = layer_dialog_model->selected_entries().front()->id;
        bool cancel_dialog_seen = false;
        bool preview_seen = false;
        QTimer::singleShot(0, &layer_dialog_panel, [&] {
            auto* dialog = layer_dialog_panel.findChild<QDialog*>("light-table-view-layer-dialog");
            auto* draw = dialog ? dialog->findChild<QCheckBox*>("light-table-view-layer-001") : nullptr;
            auto* buttons = dialog ? dialog->findChild<QDialogButtonBox*>() : nullptr;
            cancel_dialog_seen = dialog && draw && buttons;
            if (!cancel_dialog_seen) { if (dialog) dialog->reject(); return; }
            draw->click();
            const auto items = layer_dialog_model->render_items({14, 1}, 144);
            preview_seen = (layer_dialog_model->entry(dialog_entry_id)->view_layers & 0x001) == 0 &&
                           !items.empty() && items.front().raster->pixel(0, 0).a == 0;
            buttons->button(QDialogButtonBox::Cancel)->click();
        });
        check(layer_dialog_panel.execute_command("LIGHTTABLEPALETTE_CHANGELAYERVIEW") &&
                  cancel_dialog_seen && preview_seen &&
                  layer_dialog_model->entry(dialog_entry_id)->view_layers ==
                      std::uint32_t(LightTableViewLayer::AllKnown) &&
                  layer_dialog_model->render_items({14, 1}, 144).front().raster->pixel(0, 0).a != 0,
              "ViewLayers dialog previews immediately and Cancel restores each row and cache");

        bool accept_dialog_seen = false;
        QTimer::singleShot(0, &layer_dialog_panel, [&] {
            auto* dialog = layer_dialog_panel.findChild<QDialog*>("light-table-view-layer-dialog");
            auto* draw = dialog ? dialog->findChild<QCheckBox*>("light-table-view-layer-001") : nullptr;
            auto* buttons = dialog ? dialog->findChild<QDialogButtonBox*>() : nullptr;
            accept_dialog_seen = dialog && draw && buttons;
            if (!accept_dialog_seen) { if (dialog) dialog->reject(); return; }
            draw->click();
            buttons->button(QDialogButtonBox::Ok)->click();
        });
        check(layer_dialog_panel.execute_command("LIGHTTABLEPALETTE_CHANGELAYERVIEW") &&
                  accept_dialog_seen &&
                  (layer_dialog_model->entry(dialog_entry_id)->view_layers & 0x001) == 0 &&
                  layer_dialog_model->render_items({14, 1}, 144).front().raster->pixel(0, 0).a == 0,
              "ViewLayers dialog retains accepted live edits without touching source data");

        check(layer_dialog_model->load_paths({layer_families}).loaded == 1,
              "multi-row layer dialog fixture loads");
        const auto first_dialog_id = layer_dialog_model->current_set()->entries[0]->id;
        const auto second_dialog_id = layer_dialog_model->current_set()->entries[1]->id;
        constexpr std::uint32_t unknown_view_bit = 0x80000000u;
        layer_dialog_model->set_entry_view_layers(
            first_dialog_id, std::uint32_t(LightTableViewLayer::AllKnown) | unknown_view_bit);
        layer_dialog_model->set_entry_view_layers(
            second_dialog_id, std::uint32_t(LightTableViewLayer::AllKnown) & ~0x002u);
        const std::array<std::uint64_t, 2> dialog_ids{first_dialog_id, second_dialog_id};
        layer_dialog_model->set_selected(dialog_ids);
        bool mixed_state_seen = false;
        QTimer::singleShot(0, &layer_dialog_panel, [&] {
            auto* dialog = layer_dialog_panel.findChild<QDialog*>("light-table-view-layer-dialog");
            auto* paint = dialog ? dialog->findChild<QCheckBox*>("light-table-view-layer-002") : nullptr;
            auto* buttons = dialog ? dialog->findChild<QDialogButtonBox*>() : nullptr;
            mixed_state_seen = paint && paint->checkState() == Qt::PartiallyChecked && buttons;
            if (!mixed_state_seen) { if (dialog) dialog->reject(); return; }
            paint->click();
            buttons->button(QDialogButtonBox::Ok)->click();
        });
        check(layer_dialog_panel.execute_command("LIGHTTABLEPALETTE_CHANGELAYERVIEW") && mixed_state_seen &&
                  (layer_dialog_model->entry(first_dialog_id)->view_layers & 0x002) != 0 &&
                  (layer_dialog_model->entry(second_dialog_id)->view_layers & 0x002) != 0 &&
                  (layer_dialog_model->entry(first_dialog_id)->view_layers & unknown_view_bit) != 0,
              "multi-row ViewLayers dialog exposes tri-state bits and preserves unknown high bits");
        check(read_bytes(cel) == cel_before, "panel commands do not mutate reference files");
        check(read_bytes(layer_families) == layer_families_before,
              "ViewLayers preview, accept and rollback never mutate the reference Cel");

        retas::Document unrelated(retas::make_document(2, 2));
        check(!unrelated.modified() && !unrelated.can_undo(), "view-only Light Table activity creates no Cel dirty or history state");
    } catch (const std::exception& exception) {
        qCritical("contract %d failed: %s", checks, exception.what());
        return 1;
    }
    qInfo("%d Light Table contracts passed", checks);
    return 0;
}
