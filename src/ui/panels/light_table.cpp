#include "../dialogs/preference_file_dialog.hpp"
#include "light_table.hpp"
#include "../window_preferences.hpp"
#include <QScopeGuard>
#include "../preference_settings.hpp"
#include "retas/paper_preferences.hpp"

#include "../io/document_io.hpp"
#include "../io/image_io.hpp"
#include "sequence_panel.hpp"
#include "retas/numeric.hpp"
#include "retas/light_table.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QPixmap>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>
#include <array>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <stdexcept>
#include <utility>

namespace paintman {
namespace {

constexpr std::uint32_t mirror_horizontal_flag = 0x01;
constexpr std::uint32_t mirror_vertical_flag = 0x02;
constexpr std::uint32_t display_mode_mask = 0x0c;
constexpr std::uint32_t monotone_flag = 0x04;
constexpr std::uint32_t halftone_flag = 0x08;

bool recognized_light_table_command(const QString& command) {
    static const QStringList commands{
        "LIGHTTABLEPALETTE_EDITTABLESET", "LIGHTTABLEPALETTE_SETTING",
        "LIGHTTABLEPALETTE_LOAD", "LIGHTTABLEPALETTE_DELETE",
        "LIGHTTABLEPALETTE_RELOAD", "LIGHTTABLEPALETTE_NEXT",
        "LIGHTTABLEPALETTE_PREV", "LIGHTTABLEPALETTE_GOTOFRAME",
        "LIGHTTABLEPALETTE_DELETEALL", "LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE",
        "LIGHTTABLEPALETTE_OPEN", "LIGHTTABLEPALETTE_SWAPIMAGE",
        "LIGHTTABLEPALETTE_SHOWALL", "LIGHTTABLEPALETTE_HIDEALL",
        "LIGHTTABLEPALETTE_VIEW_COLOR", "LIGHTTABLEPALETTE_VIEW_MONOTONE",
        "LIGHTTABLEPALETTE_VIEW_HALFTONE", "LIGHTTABLEPALETTE_CHANGELAYERVIEW",
        "LIGHTTABLEPALETTE_ALIGNMENT_RESET", "LIGHTTABLEPALETTE_ALIGNMENT_INPUT",
        "LIGHTTABLEPALETTE_ONLYLINE", "LIGHTTABLEPALETTE_ONLYPAINT",
    };
    return commands.contains(command);
}

QString normalized_path(const QString& path) {
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString file_time(const QString& path) {
    return QFileInfo(path).lastModified().toString(Qt::ISODateWithMs);
}

bool line_family(std::uint32_t family) {
    switch (family) {
    case 0x11110001:
    case 0x11110002:
    case 0x11410001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
        return true;
    default:
        return false;
    }
}

bool paint_family(std::uint32_t family) {
    return family == 0x12100001 || family == 0x12100002 || family == 0x12400001 ||
           family == 0x10000001;
}

bool view_layer_visible(std::uint32_t mask, std::uint32_t family) {
    switch (family) {
    case 0x12000200:
    case 0x22100000: return mask & std::uint32_t(LightTableViewLayer::Draw);
    case 0x11000800:
    case 0x11001000:
    case 0x21200000: return mask & std::uint32_t(LightTableViewLayer::Paint);
    case 0x10000400: return mask & std::uint32_t(LightTableViewLayer::Draft);
    case 0x10010000:
    case 0x10040000: return mask & std::uint32_t(LightTableViewLayer::Shadow);
    case 0x40001000: return mask & std::uint32_t(LightTableViewLayer::CameraFrame);
    case 0x14002000:
    case 0x24400000: return mask & std::uint32_t(LightTableViewLayer::Modify);
    // Plain decoded image documents currently use family zero for their one
    // synthetic raster layer. It participates in the original Raster Normal
    // category at this adapter boundary.
    case 0:
    case 0x10000100: return mask & std::uint32_t(LightTableViewLayer::RasterNormal);
    case 0x40000800: return mask & std::uint32_t(LightTableViewLayer::Text);
    case 0x18004000: return mask & std::uint32_t(LightTableViewLayer::Indicate);
    case 0x40020000: return mask & std::uint32_t(LightTableViewLayer::VanishingPoint);
    case 0x48040800:
        return (mask & (std::uint32_t(LightTableViewLayer::Text) |
                        std::uint32_t(LightTableViewLayer::Indicate))) ==
               (std::uint32_t(LightTableViewLayer::Text) |
                std::uint32_t(LightTableViewLayer::Indicate));
    case 0x40000200: return true;
    default: return false;
    }
}

template<class Predicate>
std::shared_ptr<const retas::Raster> composite_subset(const retas::DocumentData& source,
                                                       Predicate include) {
    retas::DocumentData filtered = source;
    bool any = false;
    for (auto& layer : filtered.layers) {
        for (auto& plane : layer.planes) {
            const bool selected = plane.raster && include(plane.family);
            plane.common.flags[1] = selected ? 1 : 0;
            any = any || (selected && layer.common.flags[1]);
        }
    }
    if (!any) return {};
    return std::make_shared<const retas::Raster>(retas::prepare_light_table_source(filtered));
}

struct DerivedReferenceRasters {
    std::shared_ptr<const retas::Raster> composite;
    std::shared_ptr<const retas::Raster> line;
    std::shared_ptr<const retas::Raster> paint;
    std::shared_ptr<const retas::Raster> only_line;
    std::shared_ptr<const retas::Raster> only_paint;
};

DerivedReferenceRasters derive_reference_rasters(const retas::DocumentData& source,
                                                  std::uint32_t view_layers) {
    retas::DocumentData filtered = source;
    // 611D80 -> 440500 calls the ordinary image virtual (+A8). Frame and
    // VanishingPoint implement it as a no-op; their overlays use 6120E0.
    // Validate even hidden children, then omit them only in this private
    // image carrier. The retained source still owns every typed parameter.
    for (auto& layer : filtered.layers) {
        const bool frame = layer.family == 0x40001000;
        const bool vanishing = layer.family == 0x40020000;
        if (!frame && !vanishing) continue;
        if (layer.opaque) throw std::runtime_error("灯箱辅助图层未完整解码");
        for (const auto& plane : layer.planes) {
            if (plane.opaque || plane.raster ||
                (frame ? plane.family != 0x40001008 && plane.family != 0x40002008
                       : plane.family != 0x40000080))
                throw std::runtime_error("灯箱辅助平面类型无效");
            if (frame) (void)retas::decode_frame_parameters(plane.specific);
            else (void)retas::decode_vanishing_point_parameters(plane.specific);
        }
        layer.planes.clear();
        layer.current_plane = -1;
    }
    if (filtered.has_unrendered_content())
        throw std::runtime_error("灯箱源含有尚未完整恢复的平面，已拒绝部分渲染");
    for (auto& layer : filtered.layers)
        layer.common.flags[1] = layer.common.flags[1] &&
                                view_layer_visible(view_layers, layer.family);
    DerivedReferenceRasters result;
    result.composite = std::make_shared<const retas::Raster>(retas::prepare_light_table_source(filtered));
    result.line = composite_subset(filtered, line_family);
    result.paint = composite_subset(filtered, paint_family);
    if (!result.paint) result.paint = result.composite;
    const bool material=std::any_of(filtered.layers.begin(),filtered.layers.end(),[](const auto& layer){return (layer.family&0x01000000u)!=0;});
    result.only_line = material?std::make_shared<const retas::Raster>(retas::prepare_light_table_source(filtered,retas::LightTableSourceMode::OnlyLine)):result.composite;
    result.only_paint = material?std::make_shared<const retas::Raster>(retas::prepare_light_table_source(filtered,retas::LightTableSourceMode::OnlyPaint)):result.composite;
    return result;
}

LightTableDisplayMode display_mode(const LightTableEntry& entry) {
    if (entry.flags & monotone_flag) return LightTableDisplayMode::Monotone;
    if (entry.flags & halftone_flag) return LightTableDisplayMode::Halftone;
    return LightTableDisplayMode::Color;
}

std::uint32_t display_flag(LightTableDisplayMode mode) {
    switch (mode) {
    case LightTableDisplayMode::Monotone: return monotone_flag;
    case LightTableDisplayMode::Halftone: return halftone_flag;
    case LightTableDisplayMode::Color: return 0;
    }
    return 0;
}

std::uint32_t monotone_color_wire(QColor color) {
    return std::uint32_t(color.red()) | (std::uint32_t(color.green()) << 8) |
           (std::uint32_t(color.blue()) << 16);
}

QColor monotone_color_from_wire(std::uint32_t value) {
    return QColor(int(value & 0xff), int((value >> 8) & 0xff), int((value >> 16) & 0xff));
}

std::shared_ptr<const retas::Raster> apply_display_mode(
    const std::shared_ptr<const retas::Raster>& source,
    LightTableDisplayMode mode, QColor monotone_color) {
    if (!source || mode == LightTableDisplayMode::Color) return source;
    retas::Raster output(source->width, source->height, 32, source->resolution);
    for (const auto& [position, bytes] : source->tiles) {
        (void)bytes;
        const int left = position.x * retas::Raster::tile_side;
        const int top = position.y * retas::Raster::tile_side;
        const int right = std::min(source->width, left + retas::Raster::tile_side);
        const int bottom = std::min(source->height, top + retas::Raster::tile_side);
        for (int y = top; y < bottom; ++y) {
            for (int x = left; x < right; ++x) {
                const auto source_pixel = source->pixel(x, y);
                if (!source_pixel.a) continue;
                const int red = source_pixel.r / 257;
                const int green = source_pixel.g / 257;
                const int blue = source_pixel.b / 257;
                int output_red{};
                int output_green{};
                int output_blue{};
                if (mode == LightTableDisplayMode::Monotone) {
                    const int luminance = (red + 4 * green + 2 * blue) / 7;
                    const int inverse = 255 - luminance;
                    const auto lane = [inverse](int tint) {
                        return 255 - (inverse * (255 - tint) + 255) / 256;
                    };
                    output_red = lane(monotone_color.red());
                    output_green = lane(monotone_color.green());
                    output_blue = lane(monotone_color.blue());
                } else {
                    output_red = (red >> 1) + (monotone_color.red() >> 1);
                    output_green = (green >> 1) + (monotone_color.green() >> 1);
                    output_blue = (blue >> 1) + (monotone_color.blue() >> 1);
                }
                output.set_pixel(x, y, retas::Pixel::rgba8(
                    output_red, output_green, output_blue, source_pixel.a / 257));
            }
        }
    }
    return std::make_shared<const retas::Raster>(std::move(output));
}

DerivedReferenceRasters derive_display_rasters(const DerivedReferenceRasters& source,
                                                LightTableDisplayMode mode,
                                                QColor monotone_color) {
    return {apply_display_mode(source.composite, mode, monotone_color),
            {}, {},
            apply_display_mode(source.only_line, mode, monotone_color),
            apply_display_mode(source.only_paint, mode, monotone_color)};
}

DerivedReferenceRasters current_source_rasters(const LightTableEntry& entry) {
    return {entry.composite_raster, entry.line_raster, entry.paint_raster,
            entry.only_line_raster, entry.only_paint_raster};
}

void assign_display_rasters(LightTableEntry& entry, DerivedReferenceRasters rasters) {
    entry.display_composite_raster = std::move(rasters.composite);
    entry.display_line_raster = std::move(rasters.only_line);
    entry.display_paint_raster = std::move(rasters.only_paint);
}

int rounded_mul_div(int left, int right, int denominator) {
    return retas::legacy_rt_mul_div(left, right, denominator).value();
}

int normalize_angle_once(int angle) {
    if (angle > 180) angle -= 360;
    else if (angle < -180) angle += 360;
    return angle;
}

LightTableTransform normalized_transform(LightTableTransform transform) {
    if (!std::isfinite(transform.offset.x())) transform.offset.setX(0.0);
    if (!std::isfinite(transform.offset.y())) transform.offset.setY(0.0);
    transform.scale_percent = std::clamp(transform.scale_percent, 5, 1600);
    transform.angle_degrees = normalize_angle_once(transform.angle_degrees);
    return transform;
}

QTransform reference_transform(const LightTableSet& set, const LightTableEntry& entry,
                               const retas::Raster& raster, const LightTableGeometry& document) {
    // sub_60EBF0: continuous centers; rotate, then mirror in destination axes.
    // Bitmap identity caches are 1:1 pixels, independent of source DPI.
    const int scale = std::clamp(entry.transform.scale_percent, 5, 1600);
    const QPointF center = document.continuous_center_at(document.dpi) + entry.transform.offset_at(document.dpi);
    auto source_geometry = entry.geometry;
    if (source_geometry.size.isEmpty()) source_geometry = {{raster.width,raster.height},raster.resolution,{}};
    const QPointF source_center = source_geometry.continuous_center_at(source_geometry.dpi);
    const auto matrix=retas::light_table_matrix({source_center.x(),source_center.y()},
        {center.x(),center.y()},{},scale,entry.transform.angle_degrees,
        entry.transform.mirror_horizontal,entry.transform.mirror_vertical);
    return QTransform(matrix[0],matrix[1],matrix[2],matrix[3],matrix[4],matrix[5]);
}

std::array<double, 6> plane_to_reference(const QTransform& document_to_reference,
                                          QPointF active_plane_origin) {
    const QPointF origin = document_to_reference.map(active_plane_origin);
    const QPointF x = document_to_reference.map(active_plane_origin + QPointF(1, 0));
    const QPointF y = document_to_reference.map(active_plane_origin + QPointF(0, 1));
    return {x.x() - origin.x(), y.x() - origin.x(), origin.x(),
            x.y() - origin.y(), y.y() - origin.y(), origin.y()};
}

const std::shared_ptr<const retas::Raster>& display_raster_for_set(const LightTableSet& set,
                                                                   const LightTableEntry& entry) {
    if (set.only_line) return entry.display_line_raster;
    if (set.only_paint) return entry.display_paint_raster;
    return entry.display_composite_raster;
}

QImage thumbnail(const retas::Raster& raster) {
    constexpr int maximum_width = 96;
    constexpr int maximum_height = 72;
    if (raster.width <= 0 || raster.height <= 0) return {};
    const double scale = std::min({1.0, double(maximum_width) / raster.width,
                                  double(maximum_height) / raster.height});
    const int width = std::max(1, int(raster.width * scale));
    const int height = std::max(1, int(raster.height * scale));
    QImage image(width, height, QImage::Format_ARGB32);
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        const int sy = std::min(raster.height - 1, int(std::int64_t(y) * raster.height / height));
        for (int x = 0; x < width; ++x) {
            const int sx = std::min(raster.width - 1, int(std::int64_t(x) * raster.width / width));
            const auto pixel = raster.pixel(sx, sy);
            row[x] = qRgba(pixel.r / 257, pixel.g / 257, pixel.b / 257, pixel.a / 257);
        }
    }
    return image;
}

} // namespace

LightTableGeometry LightTableGeometry::from_document(const retas::DocumentData& data, bool native_center) {
    LightTableGeometry geometry{{data.base.width(), data.base.height()}, data.base.dpi, {}};
    if (native_center) geometry.center = std::array{data.base.lengths[2], data.base.lengths[3]};
    return geometry;
}

namespace {
int rt_pixel(double value) {
    const auto result = retas::legacy_rt_double_to_int(value);
    if (!result) throw std::invalid_argument("灯箱几何超出有效像素范围");
    return *result;
}
double length_pixel_value(const retas::Length& length, double dpi) {
    using retas::numeric_detail::binary64;
    if (!std::isfinite(dpi) || dpi <= 0 || !std::isfinite(length.value))
        throw std::invalid_argument("灯箱分辨率或中心无效");
    double value{};
    // rcwCmn RCLength::GetAsPixel, 0x10522450. Keep operation order.
    switch (length.unit) {
    case 0:
        if (!std::isfinite(length.reference) || length.reference <= 0)
            throw std::invalid_argument("灯箱像素长度参考分辨率无效");
        value = binary64(binary64(length.value / length.reference) * dpi); break;
    case 1: value = binary64(binary64(dpi * length.value) * 0.3937007874015748); break;
    case 2: value = binary64(binary64(dpi * length.value) * 0.03937007874015748); break;
    case 3: value = binary64(dpi * length.value); break;
    case 5: value = binary64(binary64(dpi * length.value) * 0.01388888888888889); break;
    case 6: value = binary64(binary64(dpi * length.value) * 0.00984251968503937); break;
    default: return 0;
    }
    if (!std::isfinite(value)) throw std::invalid_argument("灯箱中心无效");
    return value;
}
int length_pixel(const retas::Length& length, double dpi) { return rt_pixel(length_pixel_value(length,dpi)); }
QPointF rt_point(QPointF point) { return {double(rt_pixel(point.x())), double(rt_pixel(point.y()))}; }
QPointF truncated_point(QPointF point) {
    auto component = [](double value) {
        value = std::trunc(value);
        if (!std::isfinite(value) || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
            throw std::invalid_argument("灯箱视图中心超出有效像素范围");
        return value;
    };
    return {component(point.x()), component(point.y())};
}
}

QPointF LightTableGeometry::center_at(double target_dpi) const {
    const auto lengths = center.value_or(std::array{
        retas::Length{double(size.width()/2), 0, dpi},
        retas::Length{double(size.height()/2), 0, dpi}});
    return {double(length_pixel(lengths[0], target_dpi)), double(length_pixel(lengths[1], target_dpi))};
}

QPointF LightTableGeometry::continuous_center_at(double target_dpi) const {
    const auto lengths = center.value_or(std::array{
        retas::Length{double(size.width()/2),0,dpi}, retas::Length{double(size.height()/2),0,dpi}});
    return {length_pixel_value(lengths[0],target_dpi),length_pixel_value(lengths[1],target_dpi)};
}

LightTableModel::PreparedSwap LightTableModel::prepare_swap(
    std::uint64_t selected_id, const QString& former_path, const LightTableGeometry& old_document,
    double new_document_dpi, QPointF old_viewport_center) const {
    const auto selected = selected_entries();
    if (selected.size() != 1 || selected.front()->id != selected_id || selected.front()->sequence_source)
        throw std::invalid_argument("灯箱交换目标已改变");
    const auto& source = *selected.front();
    if (normalized_path(former_path) == source.path || !QFileInfo::exists(source.path))
        throw std::invalid_argument("灯箱交换路径无效");
    if (!std::isfinite(new_document_dpi) || new_document_dpi <= 0 ||
        !std::isfinite(old_document.dpi) || old_document.dpi <= 0 ||
        !std::isfinite(source.geometry.dpi) || source.geometry.dpi <= 0)
        throw std::invalid_argument("灯箱交换分辨率无效");
    PreparedSwap plan;
    plan.owner_ = this; plan.owner_token_ = owner_token_; plan.revision_ = revision_; plan.set_ = current_set_;
    // Native RCMatrix uses fsin/fcos, not Qt's exact-right-angle shortcut.
    // Last-bit libm/x87 transcendental parity remains outside the numeric oracle.
    const double radians = retas::numeric_detail::binary64(-double(source.transform.angle_degrees) * (std::numbers::pi / 180.0));
    const double sine = std::sin(radians), cosine = std::cos(radians);
    auto inverse_rotation = [=](QPointF point) {
        return QPointF(cosine * point.x() - sine * point.y(), sine * point.x() + cosine * point.y());
    };
    const double inverse_scale = 100.0 / source.transform.scale_percent;
    const auto old_point = rt_point(old_viewport_center);
    const auto centered = old_point - rt_point(source.transform.offset_at(old_document.dpi)) - old_document.center_at(old_document.dpi);
    plan.viewport_center_ = truncated_point((source.geometry.center_at(old_document.dpi) +
        inverse_rotation(centered) * inverse_scale) * (source.geometry.dpi / old_document.dpi));
    const double dpi_ratio = new_document_dpi / old_document.dpi;
    plan.entries_.reserve(current_set()->entries.size());
    for (const auto& entry : current_set()->entries) {
        auto copy = std::make_shared<LightTableEntry>(*entry);
        const bool replaced = entry->id == selected_id;
        if (replaced) replace_entry_source(*copy, former_path);
        copy->transform.offset = inverse_rotation((replaced ? QPointF{} : entry->transform.offset_at(old_document.dpi)) -
            source.transform.offset_at(old_document.dpi)) * inverse_scale * dpi_ratio;
        if (!std::isfinite(copy->transform.offset.x()) || !std::isfinite(copy->transform.offset.y()))
            throw std::invalid_argument("灯箱交换偏移无效");
        if(copy->transform.offset_dpi>0){copy->transform.native_offset={};copy->transform.offset_dpi=new_document_dpi;}
        copy->transform.scale_percent = std::clamp(rounded_mul_div(replaced ? 100 : entry->transform.scale_percent,
            100, source.transform.scale_percent), 5, 1600);
        const auto angle = std::int64_t(replaced ? 0 : entry->transform.angle_degrees) - source.transform.angle_degrees;
        if (angle < std::numeric_limits<int>::min() || angle > std::numeric_limits<int>::max())
            throw std::invalid_argument("灯箱交换角度无效");
        copy->transform.angle_degrees = normalize_angle_once(int(angle));
        plan.entries_.push_back(std::move(copy));
    }
    return plan;
}
bool LightTableModel::can_commit(const PreparedSwap& plan) const noexcept {
    return plan.owner_ == this && plan.owner_token_ == owner_token_ && plan.revision_ == revision_ && plan.set_ == current_set_ && !plan.entries_.empty();
}
void LightTableModel::commit_swap(PreparedSwap&& plan) noexcept {
    Q_ASSERT(can_commit(plan));
    sets_[current_set_].entries.swap(plan.entries_);
    clear_visibility_snapshot();
    ++revision_;
}
void LightTableModel::publish_swap() { notify_changed(); }

LightTableModel::LightTableModel() { sets_.emplace_back(); }

const LightTableSet* LightTableModel::current_set() const {
    return current_set_ >= 0 && current_set_ < int(sets_.size()) ? &sets_[current_set_] : nullptr;
}

const LightTableEntry* LightTableModel::entry(std::uint64_t id) const {
    for (const auto& set : sets_)
        for (const auto& candidate : set.entries)
            if (candidate->id == id) return candidate.get();
    return nullptr;
}

std::vector<const LightTableEntry*> LightTableModel::selected_entries() const {
    std::vector<const LightTableEntry*> result;
    if (const auto* set = current_set())
        for (const auto& item : set->entries) if (item->selected) result.push_back(item.get());
    return result;
}

void LightTableModel::notify_changed() {
    ++revision_;
    if (changed) {
        try { changed(); } catch (...) {}
    }
}

void LightTableModel::clear_visibility_snapshot() {
    visibility_snapshot_mode_ = VisibilitySnapshot::None;
    visibility_snapshot_.clear();
}

bool LightTableModel::set_current_set(int index) {
    if (index < 0 || index >= int(sets_.size()) || index == current_set_) return false;
    current_set_ = index;
    clear_visibility_snapshot();
    notify_changed();
    return true;
}

int LightTableModel::add_set(const QString& requested_name) {
    LightTableSet set;
    set.name = requested_name.trimmed().isEmpty()
        ? QString("灯箱 %1").arg(sets_.size() + 1) : requested_name.trimmed();
    sets_.push_back(std::move(set));
    current_set_ = int(sets_.size()) - 1;
    clear_visibility_snapshot();
    notify_changed();
    return current_set_;
}

bool LightTableModel::rename_current_set(const QString& requested_name) {
    if (requested_name.trimmed().isEmpty() || !current_set()) return false;
    auto& name = sets_[current_set_].name;
    if (name == requested_name.trimmed()) return false;
    name = requested_name.trimmed();
    notify_changed();
    return true;
}

bool LightTableModel::remove_current_set() {
    if (sets_.size() <= 1 || !current_set()) return false;
    sets_.erase(sets_.begin() + current_set_);
    current_set_ = std::min(current_set_, int(sets_.size()) - 1);
    clear_visibility_snapshot();
    notify_changed();
    return true;
}

void LightTableModel::set_policy(LightTablePolicy policy) {
    policy.sequence = std::clamp(policy.sequence, 0, 100);
    policy.opacity_max = std::clamp(policy.opacity_max, 0, 100);
    policy.opacity_down = std::clamp(policy.opacity_down, 0, 100);
    policy.step_3d = std::clamp(policy.step_3d, 1, 100);
    if (policy_ == policy) return;
    policy_ = policy;
    if (policy_.auto_opacity && current_set()) apply_auto_opacity(sets_[current_set_]);
    notify_changed();
}

void LightTableModel::apply_auto_opacity(LightTableSet& set) const {
    if (!policy_.auto_opacity) return;
    for (int index = 0; index < int(set.entries.size()); ++index)
        set.entries[index]->opacity = std::clamp(
            policy_.opacity_max - index * policy_.opacity_down, 10, 100);
}

std::shared_ptr<LightTableEntry> LightTableModel::materialize(const QString& requested_path,
                                                              bool sequence_source) const {
    const QFileInfo info(requested_path);
    if (!info.exists() || !info.isFile() || !info.isReadable())
        throw std::runtime_error("灯箱源文件不存在或无法读取");
    auto loaded = load_document_file(info.absoluteFilePath());
    auto document = std::make_shared<const retas::DocumentData>(std::move(loaded.data));
    auto item = std::make_shared<LightTableEntry>();
    item->path = normalized_path(requested_path);
    item->file_time = file_time(item->path);
    item->source_document = document;
    item->geometry = LightTableGeometry::from_document(*document, loaded.file.is_native());
    auto rasters = derive_reference_rasters(*document, item->view_layers);
    item->composite_raster = std::move(rasters.composite);
    item->line_raster = std::move(rasters.line);
    item->paint_raster = std::move(rasters.paint);
    item->only_line_raster = std::move(rasters.only_line);
    item->only_paint_raster = std::move(rasters.only_paint);
    assign_display_rasters(*item, derive_display_rasters(
        current_source_rasters(*item), display_mode(*item), item->monotone_color));
    item->resolution = item->composite_raster->resolution;
    item->sequence_source = sequence_source;
    item->sibling_paths = sequence_image_paths(info.absolutePath());
    const QString identity = normalized_path(item->path);
    for (int index = 0; index < item->sibling_paths.size(); ++index)
        if (normalized_path(item->sibling_paths[index]) == identity) { item->sibling_index = index; break; }
    return item;
}

bool LightTableModel::replace_entry_source(LightTableEntry& target, const QString& path) const {
    auto replacement = materialize(path, target.sequence_source);
    auto rasters = derive_reference_rasters(*replacement->source_document, target.view_layers);
    auto display_rasters = derive_display_rasters(rasters, display_mode(target), target.monotone_color);
    target.path = replacement->path;
    target.file_time = replacement->file_time;
    target.source_document = std::move(replacement->source_document);
    target.composite_raster = std::move(rasters.composite);
    target.line_raster = std::move(rasters.line);
    target.paint_raster = std::move(rasters.paint);
    target.only_line_raster = std::move(rasters.only_line);
    target.only_paint_raster = std::move(rasters.only_paint);
    assign_display_rasters(target, std::move(display_rasters));
    target.sibling_paths = std::move(replacement->sibling_paths);
    target.sibling_index = replacement->sibling_index;
    target.resolution = replacement->resolution;
    target.geometry = replacement->geometry;
    return true;
}

LightTableLoadResult LightTableModel::load_paths(const QStringList& paths, bool sequence_source) {
    LightTableLoadResult result;
    if (!current_set()) return result;
    auto& set = sets_[current_set_];
    const std::size_t first_new = set.entries.size();
    for (const auto& path : paths) {
        try {
            auto item = materialize(path, sequence_source);
            item->id = next_id_++;
            set.recent_directory = QFileInfo(item->path).absolutePath();
            set.entries.push_back(std::move(item));
            ++result.loaded;
        } catch (const std::exception& exception) {
            result.failures.push_back({path, QString::fromUtf8(exception.what())});
        }
    }
    if (result.loaded) {
        apply_auto_opacity(set);
        for (auto& item : set.entries) item->selected = false;
        set.entries[first_new]->selected = true;
        clear_visibility_snapshot();
        notify_changed();
    }
    return result;
}

LightTableLoadResult LightTableModel::reload_selected() {
    LightTableLoadResult result;
    if (!current_set()) return result;
    auto& entries = sets_[current_set_].entries;
    int nearest = -1;
    bool refreshed = false;
    for (int index = 0; index < int(entries.size());) {
        auto& item = *entries[index];
        const bool missing = !QFileInfo::exists(item.path);
        if (!missing && !item.selected) { ++index; continue; }
        if (nearest < 0 && item.selected) nearest = index;
        if (missing) {
            result.failures.push_back({item.path, "源文件已不存在"});
            entries.erase(entries.begin() + index);
            ++result.removed;
            continue;
        }
        try {
            replace_entry_source(item, item.path);
            refreshed = true;
            ++result.loaded;
            ++index;
        } catch (const std::exception& exception) {
            result.failures.push_back({item.path, QString::fromUtf8(exception.what())});
            entries.erase(entries.begin() + index);
            ++result.removed;
        }
    }
    if (nearest >= 0 && !entries.empty() &&
        std::none_of(entries.begin(), entries.end(), [](const auto& item) { return item->selected; }))
        entries[std::min(nearest, int(entries.size()) - 1)]->selected = true;
    if (result.changed() || refreshed) {
        clear_visibility_snapshot();
        notify_changed();
    }
    return result;
}

LightTableLoadResult LightTableModel::register_sequence(const LightTableSequenceContext& sequence) {
    LightTableLoadResult result;
    if (sequence.paths.isEmpty() || sequence.current_index < 0 ||
        sequence.current_index >= sequence.paths.size()) return result;
    const int previous_count = current_set() ? int(current_set()->entries.size()) : 0;
    if (policy_.clear_current_table && remove_all()) result.removed += previous_count;
    const int radius = std::clamp(sequence.radius, 0, 100);
    const int first = std::max(0, sequence.current_index - radius);
    const int last = std::min(int(sequence.paths.size()) - 1, sequence.current_index + radius);
    QStringList selected;
    for (int index = first; index <= last; ++index) selected.push_back(sequence.paths[index]);
    auto loaded = load_paths(selected, true);
    result.loaded += loaded.loaded;
    result.removed += loaded.removed;
    result.failures.insert(result.failures.end(), loaded.failures.begin(), loaded.failures.end());
    return result;
}

bool LightTableModel::remove_selected() {
    if (!current_set()) return false;
    auto& entries = sets_[current_set_].entries;
    const auto first = std::find_if(entries.begin(), entries.end(), [](const auto& item) { return item->selected; });
    if (first == entries.end()) return false;
    const int nearest = int(first - entries.begin());
    std::erase_if(entries, [](const auto& item) { return item->selected; });
    if (!entries.empty()) entries[std::min(nearest, int(entries.size()) - 1)]->selected = true;
    apply_auto_opacity(sets_[current_set_]);
    clear_visibility_snapshot();
    notify_changed();
    return true;
}

bool LightTableModel::remove_all() {
    if (!current_set() || sets_[current_set_].entries.empty()) return false;
    sets_[current_set_].entries.clear();
    clear_visibility_snapshot();
    notify_changed();
    return true;
}

bool LightTableModel::replace_selected_source(const QString& path) {
    auto selected = selected_entries();
    if (selected.size() != 1 || selected.front()->sequence_source || path.isEmpty() ||
        normalized_path(selected.front()->path) == normalized_path(path)) return false;
    auto* mutable_entry = const_cast<LightTableEntry*>(selected.front());
    try {
        replace_entry_source(*mutable_entry, path);
        clear_visibility_snapshot();
        notify_changed();
        return true;
    } catch (const std::exception& exception) {
        if (error) error(QString::fromUtf8(exception.what()));
        return false;
    }
}

bool LightTableModel::navigate_selected(int direction) {
    auto selected = selected_entries();
    if (selected.empty() || direction == 0) return false;
    bool modified = false;
    QStringList failures;
    for (const auto* selected_item : selected) {
        auto* item = const_cast<LightTableEntry*>(selected_item);
        if (item->sibling_paths.size() < 2 || item->sibling_index < 0) continue;
        const int count = item->sibling_paths.size();
        const int magnitude = item->sequence_source ? std::max(1, policy_.step_3d) : 1;
        const int signed_step = direction > 0 ? magnitude : -magnitude;
        const int target = ((item->sibling_index + signed_step) % count + count) % count;
        const QString selected_path = item->sibling_paths[target];
        try {
            replace_entry_source(*item, selected_path);
            modified = true;
        } catch (const std::exception& exception) {
            failures.push_back(QString("%1：%2").arg(QFileInfo(item->path).fileName(),
                                                     QString::fromUtf8(exception.what())));
        }
    }
    if (!failures.isEmpty() && error) error(failures.join('\n'));
    if (modified) notify_changed();
    return modified;
}

bool LightTableModel::goto_selected_frame(int zero_based_index) {
    auto selected = selected_entries();
    if (selected.size() != 1) return false;
    auto* item = const_cast<LightTableEntry*>(selected.front());
    if (zero_based_index < 0 || zero_based_index >= item->sibling_paths.size() ||
        zero_based_index == item->sibling_index) return false;
    try {
        replace_entry_source(*item, item->sibling_paths[zero_based_index]);
        notify_changed();
        return true;
    } catch (const std::exception& exception) {
        if (error) error(QString::fromUtf8(exception.what()));
        return false;
    }
}

bool LightTableModel::select_only(std::uint64_t id) {
    return set_selected(std::span<const std::uint64_t>(&id, 1));
}

bool LightTableModel::set_selected(std::span<const std::uint64_t> ids) {
    if (!current_set()) return false;
    const std::set<std::uint64_t> wanted(ids.begin(), ids.end());
    bool changed_state = false;
    for (auto& item : sets_[current_set_].entries) {
        const bool selected = wanted.contains(item->id);
        changed_state = changed_state || selected != item->selected;
        item->selected = selected;
    }
    if (changed_state) notify_changed();
    return changed_state;
}

bool LightTableModel::set_entry_visible(std::uint64_t id, bool visible) {
    auto* item = const_cast<LightTableEntry*>(entry(id));
    if (!item || item->visible == visible) return false;
    item->visible = visible;
    clear_visibility_snapshot();
    notify_changed();
    return true;
}

bool LightTableModel::set_entry_opacity(std::uint64_t id, int opacity) {
    auto* item = const_cast<LightTableEntry*>(entry(id));
    opacity = std::clamp(opacity, 0, 100);
    if (!item || item->opacity == opacity) return false;
    item->opacity = opacity;
    notify_changed();
    return true;
}

bool LightTableModel::apply_tool_transforms(std::uint64_t expected,const std::vector<std::pair<std::uint64_t,LightTableTransform>>& transforms,std::optional<QPointF> center,bool notify,double coordinates_dpi){
    if(revision_!=expected||!current_set())return false;
    if(center&&(!std::isfinite(center->x())||!std::isfinite(center->y())))throw std::invalid_argument("Invalid light table center");
    std::vector<std::pair<LightTableEntry*,LightTableTransform>> prepared;prepared.reserve(transforms.size());
    bool changed_state=center&&*center!=current_set()->center;
    for(const auto& [id,value]:transforms){
        auto* target=const_cast<LightTableEntry*>(entry(id));if(!target)return false;
        if(!std::isfinite(value.offset.x())||!std::isfinite(value.offset.y()))throw std::invalid_argument("Invalid light table position");
        auto normalized=normalized_transform(value);if(value.angle_degrees==target->transform.angle_degrees)normalized.angle_degrees=target->transform.angle_degrees;changed_state|=target->transform!=normalized;prepared.emplace_back(target,normalized);
    }
    if(!changed_state)return true;
    for(const auto& [target,value]:prepared)target->transform=value;
    if(center){auto& set=sets_[current_set_];if(coordinates_dpi>0&&set.center_dpi>0){set.center_dpi=coordinates_dpi;set.native_center={};}set.center=*center;}
    if(notify)notify_changed();else ++revision_;return true;
}
void LightTableModel::publish_alignment(){if(changed)changed();}
bool LightTableModel::set_entry_offsets(std::uint64_t id,const LightTableTransform& value){
    auto* item=const_cast<LightTableEntry*>(entry(id));if(!item)return false;
    if(!std::isfinite(value.offset.x())||!std::isfinite(value.offset.y())||!std::isfinite(value.offset_dpi)||value.offset_dpi<0)throw std::invalid_argument("Invalid light table offsets");
    auto& current=item->transform;
    if(current.offset==value.offset&&current.offset_dpi==value.offset_dpi&&current.native_offset==value.native_offset&&current.native_offset_display==value.native_offset_display)return false;
    // QByteArray copies share their existing allocation. Preview rollback does
    // not allocate a batch or normalize unrelated rotation/scale/flags.
    current.offset=value.offset;current.offset_dpi=value.offset_dpi;current.native_offset=value.native_offset;current.native_offset_display=value.native_offset_display;notify_changed();return true;
}
bool LightTableModel::set_entry_transform(std::uint64_t id, LightTableTransform transform) {
    auto* item = const_cast<LightTableEntry*>(entry(id));
    if (!item) return false;
    transform = normalized_transform(transform);
    if (item->transform == transform) return false;
    item->transform = transform;
    item->flags &= ~(mirror_horizontal_flag | mirror_vertical_flag);
    if (transform.mirror_horizontal) item->flags |= mirror_horizontal_flag;
    if (transform.mirror_vertical) item->flags |= mirror_vertical_flag;
    notify_changed();
    return true;
}

bool LightTableModel::set_entry_display_mode(std::uint64_t id, LightTableDisplayMode mode) {
    auto* item = const_cast<LightTableEntry*>(entry(id));
    if (!item || display_mode(*item) == mode) return false;
    auto display_rasters = derive_display_rasters(current_source_rasters(*item), mode,
                                                   item->monotone_color);
    item->flags = (item->flags & ~display_mode_mask) | display_flag(mode);
    assign_display_rasters(*item, std::move(display_rasters));
    notify_changed();
    return true;
}

bool LightTableModel::set_selected_display_mode(LightTableDisplayMode mode) {
    if (!current_set()) return false;
    struct Prepared {
        LightTableEntry* entry{};
        DerivedReferenceRasters display_rasters;
    };
    std::vector<Prepared> prepared;
    for (auto& item : sets_[current_set_].entries) {
        if (!item->selected || display_mode(*item) == mode) continue;
        prepared.push_back({item.get(), derive_display_rasters(
            current_source_rasters(*item), mode, item->monotone_color)});
    }
    if (prepared.empty()) return false;
    for (auto& value : prepared) {
        value.entry->flags = (value.entry->flags & ~display_mode_mask) | display_flag(mode);
        assign_display_rasters(*value.entry, std::move(value.display_rasters));
    }
    notify_changed();
    return true;
}

bool LightTableModel::set_entry_monotone_color(std::uint64_t id, QColor color) {
    auto* item = const_cast<LightTableEntry*>(entry(id));
    if (!item || !color.isValid()) return false;
    color = QColor(color.red(), color.green(), color.blue());
    if (item->monotone_color == color) return false;
    auto display_rasters = derive_display_rasters(current_source_rasters(*item),
                                                   display_mode(*item), color);
    item->monotone_color = color;
    item->monotone_color_wire = (item->monotone_color_wire & 0xff000000u) |
                                monotone_color_wire(color);
    assign_display_rasters(*item, std::move(display_rasters));
    notify_changed();
    return true;
}

bool LightTableModel::set_selected_monotone_color(QColor color) {
    if (!current_set() || !color.isValid()) return false;
    color = QColor(color.red(), color.green(), color.blue());
    struct Prepared {
        LightTableEntry* entry{};
        DerivedReferenceRasters display_rasters;
    };
    std::vector<Prepared> prepared;
    for (auto& item : sets_[current_set_].entries) {
        if (!item->selected || item->monotone_color == color) continue;
        prepared.push_back({item.get(), derive_display_rasters(
            current_source_rasters(*item), display_mode(*item), color)});
    }
    if (prepared.empty()) return false;
    for (auto& value : prepared) {
        value.entry->monotone_color = color;
        value.entry->monotone_color_wire = (value.entry->monotone_color_wire & 0xff000000u) |
                                           monotone_color_wire(color);
        assign_display_rasters(*value.entry, std::move(value.display_rasters));
    }
    notify_changed();
    return true;
}

bool LightTableModel::set_entry_view_layers(std::uint64_t id, std::uint32_t mask) {
    const LightTableViewLayerState state{id, mask};
    return set_entries_view_layers(std::span<const LightTableViewLayerState>(&state, 1));
}

bool LightTableModel::set_entries_view_layers(std::span<const LightTableViewLayerState> states) {
    struct Prepared {
        LightTableEntry* entry{};
        std::uint32_t mask{};
        DerivedReferenceRasters rasters;
        DerivedReferenceRasters display_rasters;
    };
    std::vector<Prepared> prepared;
    prepared.reserve(states.size());
    std::set<std::uint64_t> seen;
    for (const auto& state : states) {
        if (!seen.insert(state.id).second) continue;
        auto* item = const_cast<LightTableEntry*>(entry(state.id));
        if (!item || !item->source_document || item->view_layers == state.mask) continue;
        auto rasters = derive_reference_rasters(*item->source_document, state.mask);
        auto display_rasters = derive_display_rasters(rasters, display_mode(*item),
                                                       item->monotone_color);
        prepared.push_back({item, state.mask, std::move(rasters),
                            std::move(display_rasters)});
    }
    if (prepared.empty()) return false;
    for (auto& value : prepared) {
        value.entry->view_layers = value.mask;
        value.entry->composite_raster = std::move(value.rasters.composite);
        value.entry->line_raster = std::move(value.rasters.line);
        value.entry->paint_raster = std::move(value.rasters.paint);
        value.entry->only_line_raster = std::move(value.rasters.only_line);
        value.entry->only_paint_raster = std::move(value.rasters.only_paint);
        assign_display_rasters(*value.entry, std::move(value.display_rasters));
    }
    notify_changed();
    return true;
}

bool LightTableModel::set_all_opacity(int opacity) {
    if (!current_set()) return false;
    opacity = std::clamp(opacity, 0, 100);
    auto& value = sets_[current_set_].all_opacity;
    if (value == opacity) return false;
    value = opacity;
    notify_changed();
    return true;
}

bool LightTableModel::set_center(QPointF center) {
    if (!current_set() || !std::isfinite(center.x()) || !std::isfinite(center.y()) ||
        sets_[current_set_].center == center) return false;
    sets_[current_set_].center = center;
    notify_changed();
    return true;
}

bool LightTableModel::set_only_line(bool enabled) {
    if (!current_set()) return false;
    auto& set = sets_[current_set_];
    if (set.only_line == enabled && (!enabled || !set.only_paint)) return false;
    set.only_line = enabled;
    if (enabled) set.only_paint = false;
    notify_changed();
    return true;
}

bool LightTableModel::set_only_paint(bool enabled) {
    if (!current_set()) return false;
    auto& set = sets_[current_set_];
    if (set.only_paint == enabled && (!enabled || !set.only_line)) return false;
    set.only_paint = enabled;
    if (enabled) set.only_line = false;
    notify_changed();
    return true;
}

bool LightTableModel::reset_selected_alignment() {
    if (!current_set()) return false;
    bool modified = false;
    for (auto& item : sets_[current_set_].entries) {
        if (!item->selected) continue;
        LightTableTransform reset;
        reset.mirror_horizontal = item->transform.mirror_horizontal;
        reset.mirror_vertical = item->transform.mirror_vertical;
        if (item->transform == reset) continue;
        item->transform = reset;
        modified = true;
    }
    if (modified) notify_changed();
    return modified;
}

bool LightTableModel::toggle_show_all() {
    if (!current_set() || sets_[current_set_].entries.empty()) return false;
    auto& entries = sets_[current_set_].entries;
    if (visibility_snapshot_mode_ == VisibilitySnapshot::ShowAll &&
        visibility_snapshot_.size() == entries.size()) {
        for (std::size_t index = 0; index < entries.size(); ++index)
            entries[index]->visible = visibility_snapshot_[index];
        clear_visibility_snapshot();
    } else {
        visibility_snapshot_.clear();
        for (const auto& item : entries) visibility_snapshot_.push_back(item->visible);
        visibility_snapshot_mode_ = VisibilitySnapshot::ShowAll;
        for (auto& item : entries) item->visible = true;
    }
    notify_changed();
    return true;
}

bool LightTableModel::toggle_hide_all() {
    if (!current_set() || sets_[current_set_].entries.empty()) return false;
    auto& entries = sets_[current_set_].entries;
    if (visibility_snapshot_mode_ == VisibilitySnapshot::HideAll &&
        visibility_snapshot_.size() == entries.size()) {
        for (std::size_t index = 0; index < entries.size(); ++index)
            entries[index]->visible = visibility_snapshot_[index];
        clear_visibility_snapshot();
    } else {
        visibility_snapshot_.clear();
        for (const auto& item : entries) visibility_snapshot_.push_back(item->visible);
        visibility_snapshot_mode_ = VisibilitySnapshot::HideAll;
        for (auto& item : entries) item->visible = false;
    }
    notify_changed();
    return true;
}

std::vector<std::pair<std::uint64_t,QPolygonF>> LightTableModel::alignment_quads(const LightTableGeometry& document) const {
    std::vector<std::pair<std::uint64_t,QPolygonF>> result;const auto* set=current_set();if(!set)return result;
    for(const auto& item:set->entries){const auto& raster=item->composite_raster;if(!raster)continue;
        result.emplace_back(item->id,reference_transform(*set,*item,*raster,document).map(QPolygonF(QRectF(0,0,raster->width,raster->height))));}
    return result;
}
std::vector<LightTableRenderItem> LightTableModel::render_items(QSize document_size,
                                                                 double document_dpi) const {
    return render_items(LightTableGeometry{document_size,document_dpi,{}});
}
std::vector<LightTableRenderItem> LightTableModel::render_items(const LightTableGeometry& document) const {
    const auto document_size=document.size;
    std::vector<LightTableRenderItem> result;
    const auto* set = current_set();
    if (!set || document_size.isEmpty()) return result;
    for (const auto& entry : set->entries) {
        if (!entry->visible) continue;
        const int effective_opacity = rounded_mul_div(std::clamp(entry->opacity, 0, 100),
                                                       std::clamp(set->all_opacity, 0, 100), 100);
        if (effective_opacity <= 0) continue;
        const auto& raster = display_raster_for_set(*set, *entry);
        if (!raster) continue;
        const QTransform transform = reference_transform(*set, *entry, *raster, document);
        bool invertible = false;
        const QTransform inverse = transform.inverted(&invertible);
        if (!invertible) continue;
        result.push_back({entry->id, raster, transform, inverse,
                          double(effective_opacity) / 100.0, effective_opacity,
                          policy_.see_through, display_mode(*entry), entry->monotone_color});
        result.back().unmapped_raster=set->only_line?entry->only_line_raster:set->only_paint?entry->only_paint_raster:entry->composite_raster;
    }
    return result;
}

retas::FillReferences LightTableModel::fill_references(QPointF active_plane_origin,
                                                        QSize document_size,
                                                        double document_dpi) const {
    return fill_references(active_plane_origin,LightTableGeometry{document_size,document_dpi,{}});
}
retas::FillReferences LightTableModel::fill_references(QPointF active_plane_origin,const LightTableGeometry& document) const {
    const auto document_size=document.size;
    retas::FillReferences result;
    const auto* set = current_set();
    if (!set || document_size.isEmpty()) return result;
    std::vector<const LightTableEntry*> candidates;
    for (const auto& item : set->entries)
        if (item->visible && item->selected) candidates.push_back(item.get());
    for (auto item = set->entries.rbegin(); item != set->entries.rend(); ++item)
        if ((*item)->visible && !(*item)->selected) candidates.push_back(item->get());
    for (const auto* item : candidates) {
        if (!result.light_line && item->line_raster) {
            const auto forward = reference_transform(*set, *item, *item->line_raster,
                                                     document);
            bool ok = false;
            const auto inverse = forward.inverted(&ok);
            if (ok) result.light_line = retas::FillReference{
                item->line_raster.get(), plane_to_reference(inverse, active_plane_origin), true};
        }
        const auto color = item->paint_raster ? item->paint_raster : item->composite_raster;
        if (!result.light_color && color) {
            const auto forward = reference_transform(*set, *item, *color, document);
            bool ok = false;
            const auto inverse = forward.inverted(&ok);
            if (ok) result.light_color = retas::FillReference{
                color.get(), plane_to_reference(inverse, active_plane_origin), false};
        }
        if (result.light_line && result.light_color) break;
    }
    return result;
}

std::optional<retas::Pixel> LightTableModel::color_at(QPointF document_point,
                                                       QSize document_size,
                                                       double document_dpi) const {
    return color_at(document_point,LightTableGeometry{document_size,document_dpi,{}});
}
std::optional<retas::Pixel> LightTableModel::color_at(QPointF document_point,const LightTableGeometry& document) const {
    const auto document_size=document.size;
    const auto* set = current_set();
    if (!set || document_size.isEmpty() || !std::isfinite(document_point.x()) || !std::isfinite(document_point.y())) return {};
    const auto sample_x=std::trunc(document_point.x()),sample_y=std::trunc(document_point.y());
    // sub_56E830 scans the persisted Table1..N array forward, just like the
    // native front-to-back renderer. White is a valid Light Table sample.
    for (const auto& item : set->entries) {
        const auto& entry = *item;
        if (!entry.visible) continue;
        const auto raster = entry.paint_raster ? entry.paint_raster : entry.composite_raster;
        if (!raster) continue;
        const auto transform=reference_transform(*set,entry,*raster,document);
        const auto first=transform.map(QPointF(0,0)),last=transform.map(QPointF(raster->width,raster->height));
        const auto left=retas::legacy_rt_double_to_int(first.x()),top=retas::legacy_rt_double_to_int(first.y());
        const auto right=retas::legacy_rt_double_to_int(last.x()),bottom=retas::legacy_rt_double_to_int(last.y());
        if(!left||!top||!right||!bottom||sample_x<*left||sample_y<*top||sample_x>=*right||sample_y>=*bottom)continue;
        // Native sub_56E830 uses transformed corner 0/2 as a half-open hit
        // rectangle, then indexes by subtracting corner 0. It does not apply
        // the row's inverse transform to the sampling point.
        const auto local_x=sample_x-*left,local_y=sample_y-*top;
        if(local_x<0||local_y<0||local_x>=raster->width||local_y>=raster->height)continue;
        const int x=int(local_x),y=int(local_y);
        const auto pixel = raster->pixel(x, y);
        if (pixel.a) return pixel;
    }
    return {};
}

bool LightTableModel::has_light_line() const {
    const auto* set = current_set();
    if (!set) return false;
    return std::any_of(set->entries.begin(), set->entries.end(), [](const auto& item) {
        return item->visible && bool(item->line_raster);
    });
}

bool LightTableModel::has_light_color() const {
    const auto* set = current_set();
    if (!set) return false;
    return std::any_of(set->entries.begin(), set->entries.end(), [](const auto& item) {
        return item->visible && bool(item->paint_raster || item->composite_raster);
    });
}

namespace {
retas::Length raw_length(const QByteArray& bytes){
    retas::Reader r(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(bytes.size())),retas::Endian::Little);
    const auto value=r.f64();const auto unit=r.i32();r.u32();return {value,unit,r.f64()};
}
QVariant saved_length(double value,double baseline,const QByteArray& raw,double dpi=144){
    if(!native_preferences_root()&&raw.isEmpty()&&dpi<=0)return value;
    if(raw.size()==24&&value==baseline)return raw;
    const auto bytes=retas::paper_preference_length({value,0,dpi>0?dpi:144});return QByteArray(reinterpret_cast<const char*>(bytes.data()),int(bytes.size()));
}
double restored_length(QSettings& settings,const char* key,QByteArray& raw){
    const auto value=preference_value(settings,key,0.0);
    if(value.metaType().id()!=QMetaType::QByteArray)return value.toDouble();
    raw=value.toByteArray();if(raw.size()!=24){raw.clear();return 0;}
    return length_pixel_value(raw_length(raw),144);
}
}
QPointF LightTableTransform::offset_at(double dpi) const {
    QPointF result=offset_dpi>0?offset*(dpi/offset_dpi):offset;
    if(native_offset[0].size()==24&&offset.x()==native_offset_display.x())result.setX(length_pixel_value(raw_length(native_offset[0]),dpi));
    if(native_offset[1].size()==24&&offset.y()==native_offset_display.y())result.setY(length_pixel_value(raw_length(native_offset[1]),dpi));
    return result;
}

LightTableTransform LightTableTransform::at_dpi(double dpi) const {
    auto result=*this;if(native_offset[0].isEmpty()&&native_offset[1].isEmpty()&&offset_dpi==0)return result;
    result.offset=offset_at(dpi);result.offset_dpi=dpi;
    for(int i=0;i<2;++i)if(native_offset[i].size()==24){const double projected=length_pixel_value(raw_length(native_offset[i]),dpi);if(i)result.native_offset_display.setY(projected);else result.native_offset_display.setX(projected);}
    return result;
}
QPointF LightTableSet::center_at(double dpi) const {
    QPointF result=center_dpi>0?center*(dpi/center_dpi):center;
    if(native_center[0].size()==24&&center.x()==native_center_display.x())result.setX(length_pixel_value(raw_length(native_center[0]),dpi));
    if(native_center[1].size()==24&&center.y()==native_center_display.y())result.setY(length_pixel_value(raw_length(native_center[1]),dpi));return result;
}

void LightTableModel::save_settings(QSettings& settings, const QString& root) const {
    const bool transfer=root=="Data/LightTableSet";
    if(!transfer){
    const QString palette_root = root + "Palette";
    settings.beginGroup(palette_root);
    if(!native_preferences_root())settings.remove("");
    set_preference_value(settings,"Sequence", policy_.sequence);
    set_preference_value(settings,"ClearCurrentTable", int(policy_.clear_current_table));
    set_preference_value(settings,"HiQualityRotateImage", int(policy_.high_quality_rotation));
    set_preference_value(settings,"AutoOpacity", int(policy_.auto_opacity));
    set_preference_value(settings,"OpacityMax", policy_.opacity_max);
    set_preference_value(settings,"OpacityDown", policy_.opacity_down);
    set_preference_value(settings,"SeeThrough", int(policy_.see_through));
    set_preference_value(settings,"PutOrgImage", int(policy_.put_original_image));
    set_preference_value(settings,"3DSync", int(policy_.sync_3d));
    set_preference_value(settings,"3DStep", policy_.step_3d);
    settings.endGroup();
    }

    settings.beginGroup(root);
    if(!native_preferences_root())settings.remove("");
    if(!transfer)set_preference_value(settings,"SetCount", int(sets_.size()));
    for (int set_index = 0; set_index < (transfer?1:int(sets_.size())); ++set_index) {
        const auto& set = sets_[transfer?current_set_:set_index];
        settings.beginGroup(QString("TableSet%1").arg(set_index + 1));
        set_preference_value(settings,"TableCount", int(set.entries.size()));
        set_preference_value(settings,"SetName", set.name);
        set_preference_value(settings,"AllOpacity", set.all_opacity);
        set_preference_value(settings,"CenterY", saved_length(set.center.y(),set.native_center_display.y(),set.native_center[1],set.center_dpi));
        set_preference_value(settings,"CenterX", saved_length(set.center.x(),set.native_center_display.x(),set.native_center[0],set.center_dpi));
        set_preference_value(settings,"OnlyLine", int(set.only_line));
        set_preference_value(settings,"OnlyPaint", int(set.only_paint));
        set_preference_value(settings,"RecentFilePath", set.recent_directory);
        for (int entry_index = 0; entry_index < int(set.entries.size()); ++entry_index) {
            const auto& entry = *set.entries[entry_index];
            settings.beginGroup(QString("Table%1").arg(entry_index + 1));
            set_preference_value(settings,"Visible", int(entry.visible));
            set_preference_value(settings,"Opacity", entry.opacity);
            set_preference_value(settings,"Resolution", entry.resolution);
            set_preference_value(settings,"OffsetY", saved_length(entry.transform.offset.y(),entry.transform.native_offset_display.y(),entry.transform.native_offset[1],entry.transform.offset_dpi));
            set_preference_value(settings,"OffsetX", saved_length(entry.transform.offset.x(),entry.transform.native_offset_display.x(),entry.transform.native_offset[0],entry.transform.offset_dpi));
            set_preference_value(settings,"Scale", entry.transform.scale_percent);
            set_preference_value(settings,"Angle", entry.transform.angle_degrees);
            set_preference_value(settings,"MonotoneColor", uint(entry.monotone_color_wire));
            set_preference_value(settings,"Flags", uint(entry.flags));
            set_preference_value(settings,"ViewLayers", uint(entry.view_layers));
            set_preference_value(settings,"FileTime", entry.file_time);
            set_preference_value(settings,"Path", entry.path);
            set_preference_value(settings,"Path3D", entry.path_3d);
            set_preference_value(settings,"3DInfo", entry.info_3d);
            settings.endGroup();
        }
        settings.endGroup();
    }
    settings.endGroup();
}

LightTableLoadResult LightTableModel::restore_settings(QSettings& settings, const QString& root) {
    LightTableLoadResult result;
    LightTablePolicy restored_policy = policy_;
    const bool transfer=root=="Data/LightTableSet";
    if(!transfer){
    settings.beginGroup(root + "Palette");
    restored_policy.sequence = preference_value(settings,"Sequence", restored_policy.sequence).toInt();
    restored_policy.clear_current_table = preference_value(settings,"ClearCurrentTable", restored_policy.clear_current_table).toBool();
    restored_policy.high_quality_rotation = preference_value(settings,"HiQualityRotateImage", restored_policy.high_quality_rotation).toBool();
    restored_policy.auto_opacity = preference_value(settings,"AutoOpacity", restored_policy.auto_opacity).toBool();
    restored_policy.opacity_max = preference_value(settings,"OpacityMax", restored_policy.opacity_max).toInt();
    restored_policy.opacity_down = preference_value(settings,"OpacityDown", restored_policy.opacity_down).toInt();
    restored_policy.see_through = preference_value(settings,"SeeThrough", restored_policy.see_through).toBool();
    restored_policy.put_original_image = preference_value(settings,"PutOrgImage", restored_policy.put_original_image).toBool();
    restored_policy.sync_3d = preference_value(settings,"3DSync", restored_policy.sync_3d).toBool();
    restored_policy.step_3d = preference_value(settings,"3DStep", restored_policy.step_3d).toInt();
    settings.endGroup();
    }
    restored_policy.sequence = std::clamp(restored_policy.sequence, 0, 100);
    restored_policy.opacity_max = std::clamp(restored_policy.opacity_max, 0, 100);
    restored_policy.opacity_down = std::clamp(restored_policy.opacity_down, 0, 100);
    restored_policy.step_3d = std::clamp(restored_policy.step_3d, 1, 100);

    std::vector<LightTableSet> restored_sets;
    settings.beginGroup(root);
    const int set_count = transfer?1:std::clamp(preference_value(settings,"SetCount", 0).toInt(), 0, 64);
    for (int set_index = 0; set_index < set_count; ++set_index) {
        settings.beginGroup(QString("TableSet%1").arg(set_index + 1));
        if(auto base=native_preferences_root();base&&retas::NativePreferenceHost::open(*base,QString(root).replace('/','\\').toStdString(),1,native_preferences_encoding())&&!retas::NativePreferenceHost::open(*base,QString(settings.group()).replace('/','\\').toStdString(),1,native_preferences_encoding())){settings.endGroup();continue;}
        LightTableSet set;
        set.name = preference_value(settings,"SetName", set.name).toString();
        set.all_opacity = std::clamp(preference_value(settings,"AllOpacity", 100).toInt(), 0, 100);
        set.center = {restored_length(settings,"CenterX",set.native_center[0]),restored_length(settings,"CenterY",set.native_center[1])};
        set.native_center_display=set.center;if(!set.native_center[0].isEmpty()||!set.native_center[1].isEmpty())set.center_dpi=144;
        if (!std::isfinite(set.center.x())) set.center.setX(0.0);
        if (!std::isfinite(set.center.y())) set.center.setY(0.0);
        set.only_line = preference_value(settings,"OnlyLine", false).toBool();
        set.only_paint = preference_value(settings,"OnlyPaint", false).toBool();
        if (set.only_line && set.only_paint) set.only_paint = false;
        set.recent_directory = preference_value(settings,"RecentFilePath").toString();
        const int table_count = std::clamp(preference_value(settings,"TableCount", 0).toInt(), 0, 4096);
        for (int entry_index = 0; entry_index < table_count; ++entry_index) {
            settings.beginGroup(QString("Table%1").arg(entry_index + 1));
            const QString path = preference_value(settings,"Path").toString();
            const QString path_3d = preference_value(settings,"Path3D").toString();
            const bool source3d=preference_value(settings,"3DInfo",0).toInt()!=0;
            if (path.isEmpty()||source3d) {
                result.failures.push_back({path_3d, path_3d.isEmpty()&&!source3d
                    ? QString("灯箱记录没有二维源路径") : QString("尚未支持恢复三维灯箱源")});
                ++result.removed;
                settings.endGroup();
                continue;
            }
            try {
                auto item = materialize(path, false);
                item->id = next_id_++;
                item->visible = preference_value(settings,"Visible", true).toBool();
                item->opacity = std::clamp(preference_value(settings,"Opacity", item->opacity).toInt(), 0, 100);
                const double resolution = preference_value(settings,"Resolution", item->resolution).toDouble();
                if (std::isfinite(resolution) && resolution > 0) item->resolution = resolution;
                item->transform.offset = {restored_length(settings,"OffsetX",item->transform.native_offset[0]),restored_length(settings,"OffsetY",item->transform.native_offset[1])};
                item->transform.native_offset_display=item->transform.offset;if(!item->transform.native_offset[0].isEmpty()||!item->transform.native_offset[1].isEmpty())item->transform.offset_dpi=144;
                item->transform.scale_percent = preference_value(settings,"Scale", 100).toInt();
                item->transform.angle_degrees = preference_value(settings,"Angle", 0).toInt();
                item->flags = preference_value(settings,"Flags", 0).toUInt();
                item->transform.mirror_horizontal = item->flags & mirror_horizontal_flag;
                item->transform.mirror_vertical = item->flags & mirror_vertical_flag;
                item->transform = normalized_transform(item->transform);
                item->monotone_color_wire = preference_value(settings,"MonotoneColor", item->monotone_color_wire).toUInt();
                item->monotone_color = monotone_color_from_wire(item->monotone_color_wire);
                item->view_layers = preference_value(settings,"ViewLayers", item->view_layers).toUInt();
                auto rasters = derive_reference_rasters(*item->source_document, item->view_layers);
                auto display_rasters = derive_display_rasters(
                    rasters, display_mode(*item), item->monotone_color);
                item->composite_raster = std::move(rasters.composite);
                item->line_raster = std::move(rasters.line);
                item->paint_raster = std::move(rasters.paint);
                item->only_line_raster = std::move(rasters.only_line);
                item->only_paint_raster = std::move(rasters.only_paint);
                assign_display_rasters(*item, std::move(display_rasters));
                item->file_time = preference_value(settings,"FileTime", item->file_time).toString();
                item->path_3d = path_3d;
                item->info_3d = preference_value(settings,"3DInfo", 0).toInt();
                set.entries.push_back(std::move(item));
                ++result.loaded;
            } catch (const std::exception& exception) {
                result.failures.push_back({path, QString::fromUtf8(exception.what())});
                ++result.removed;
            }
            settings.endGroup();
        }
        settings.endGroup();
        restored_sets.push_back(std::move(set));
    }
    settings.endGroup();
    if (restored_sets.empty()) restored_sets.emplace_back();
    sets_ = std::move(restored_sets);
    current_set_ = 0;
    policy_ = restored_policy;
    clear_visibility_snapshot();
    notify_changed();
    return result;
}

void LightTableModel::store_transfer(QSettings& settings) const {if(!current_set())return;save_settings(settings,"Data/LightTableSet");flush_native_preferences();}
LightTableLoadResult LightTableModel::load_transfer(QSettings& settings){
    if(sets_.size()>=64)throw std::length_error("灯箱集合数量已达上限");
    if(auto root=native_preferences_root();root&&!retas::NativePreferenceHost::open(*root,"Data\\LightTableSet\\TableSet1",1,native_preferences_encoding()))return {};
    LightTableModel restored;auto result=restored.restore_settings(settings,"Data/LightTableSet");auto set=*restored.current_set();
    for(auto& item:set.entries)item->id=next_id_++;sets_.push_back(std::move(set));current_set_=int(sets_.size())-1;clear_visibility_snapshot();notify_changed();return result;
}

struct LightTablePanel::Impl {
    LightTablePanel* owner{};
    std::shared_ptr<LightTableModel> model{std::make_shared<LightTableModel>()};
    QComboBox* set_selector{};
    QListWidget* entries{};
    QSpinBox* goto_frame{};
    QSpinBox* item_opacity{};
    QSpinBox* all_opacity{};
    QSpinBox* scale{};
    QSpinBox* angle{};
    QDoubleSpinBox* offset_x{};
    QDoubleSpinBox* offset_y{};
    QComboBox* display{};
    QPushButton* mode_color{};
    QCheckBox* only_line{};
    QCheckBox* only_paint{};
    QHash<QString, QPushButton*> command_buttons;
    bool refreshing{};
    bool interaction_blocked{};

    explicit Impl(LightTablePanel* panel) : owner(panel) {
        owner->setObjectName("light-table-panel");
        owner->setAcceptDrops(true);
        owner->setMinimumWidth(290);
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(5, 5, 5, 5);

        auto* sets = new QHBoxLayout;
        set_selector = new QComboBox(owner);
        set_selector->setObjectName("light-table-set-selector");
        auto* add_set = new QPushButton("+", owner);
        auto* rename_set = new QPushButton("改名", owner);
        auto* remove_set = new QPushButton("−", owner);
        add_set->setObjectName("light-table-add-set");
        rename_set->setObjectName("light-table-rename-set");
        remove_set->setObjectName("light-table-remove-set");
        add_set->setFixedWidth(30);
        remove_set->setFixedWidth(30);
        rename_set->setFixedWidth(48);
        sets->addWidget(set_selector, 1);
        sets->addWidget(add_set);
        sets->addWidget(rename_set);
        sets->addWidget(remove_set);
        layout->addLayout(sets);
        auto* transfer=new QHBoxLayout;auto* store=new QPushButton("保存集合模板",owner);auto* load=new QPushButton("载入集合模板",owner);store->setObjectName("light-table-store-template");load->setObjectName("light-table-load-template");transfer->addWidget(store);transfer->addWidget(load);layout->addLayout(transfer);
        QObject::connect(store,&QPushButton::clicked,owner,[this]{if(interaction_blocked)return;try{QSettings settings;model->store_transfer(settings);}catch(const std::exception& e){if(owner->error)owner->error(QString::fromUtf8(e.what()));}});
        QObject::connect(load,&QPushButton::clicked,owner,[this]{if(interaction_blocked)return;QPointer<LightTablePanel> guard(owner);try{QSettings settings;const auto result=model->load_transfer(settings);if(guard&&!result.failures.empty()&&guard->error)guard->error(result.failures.front().message);}catch(const std::exception& e){if(guard&&guard->error)guard->error(QString::fromUtf8(e.what()));}});


        auto* file_actions = new QHBoxLayout;
        add_command_button(file_actions, "LIGHTTABLEPALETTE_LOAD", "载入");
        add_command_button(file_actions, "LIGHTTABLEPALETTE_RELOAD", "重载");
        add_command_button(file_actions, "LIGHTTABLEPALETTE_DELETE", "删除");
        add_command_button(file_actions, "LIGHTTABLEPALETTE_DELETEALL", "清空");
        layout->addLayout(file_actions);

        entries = new QListWidget(owner);
        entries->setObjectName("light-table-entry-list");
        entries->setSelectionMode(QAbstractItemView::ExtendedSelection);
        entries->setIconSize(QSize(96, 72));
        entries->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        layout->addWidget(entries, 1);

        auto* handoff_actions = new QHBoxLayout;
        add_command_button(handoff_actions, "LIGHTTABLEPALETTE_OPEN", "打开副本");
        add_command_button(handoff_actions, "LIGHTTABLEPALETTE_SWAPIMAGE", "交换图像");
        add_command_button(handoff_actions, "LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE", "登记序列");
        layout->addLayout(handoff_actions);

        auto* navigation = new QHBoxLayout;
        add_command_button(navigation, "LIGHTTABLEPALETTE_PREV", "◀")->setFixedWidth(34);
        goto_frame = new QSpinBox(owner);
        goto_frame->setObjectName("light-table-goto-frame");
        goto_frame->setPrefix("帧 ");
        goto_frame->setRange(0, 0);
        navigation->addWidget(goto_frame, 1);
        add_command_button(navigation, "LIGHTTABLEPALETTE_GOTOFRAME", "跳转");
        add_command_button(navigation, "LIGHTTABLEPALETTE_NEXT", "▶")->setFixedWidth(34);
        layout->addLayout(navigation);

        auto* visibility = new QHBoxLayout;
        add_command_button(visibility, "LIGHTTABLEPALETTE_SHOWALL", "显示全部");
        add_command_button(visibility, "LIGHTTABLEPALETTE_HIDEALL", "隐藏全部");
        add_command_button(visibility, "LIGHTTABLEPALETTE_ALIGNMENT_RESET", "重置对齐");
        layout->addLayout(visibility);

        auto* controls = new QGridLayout;
        item_opacity = spin(0, 100, "light-table-item-opacity", "%");
        all_opacity = spin(0, 100, "light-table-all-opacity", "%");
        scale = spin(5, 1600, "light-table-scale", "%");
        angle = spin(-100000, 100000, "light-table-angle", "°");
        offset_x = decimal_spin("light-table-offset-x");
        offset_y = decimal_spin("light-table-offset-y");
        display = new QComboBox(owner);
        display->setObjectName("light-table-display-mode");
        display->addItem("彩色", int(LightTableDisplayMode::Color));
        display->addItem("单色", int(LightTableDisplayMode::Monotone));
        display->addItem("网点", int(LightTableDisplayMode::Halftone));
        only_line = new QCheckBox("只显示线", owner);
        only_line->setObjectName("light-table-only-line");
        only_paint = new QCheckBox("只显示上色", owner);
        only_paint->setObjectName("light-table-only-paint");
        mode_color = new QPushButton("模式颜色…", owner);
        mode_color->setObjectName("light-table-mode-color");
        controls->addWidget(new QLabel("项目不透明度", owner), 0, 0);
        controls->addWidget(item_opacity, 0, 1);
        controls->addWidget(new QLabel("整体不透明度", owner), 0, 2);
        controls->addWidget(all_opacity, 0, 3);
        controls->addWidget(new QLabel("缩放", owner), 1, 0);
        controls->addWidget(scale, 1, 1);
        controls->addWidget(new QLabel("角度", owner), 1, 2);
        controls->addWidget(angle, 1, 3);
        controls->addWidget(new QLabel("水平偏移", owner), 2, 0);
        controls->addWidget(offset_x, 2, 1);
        controls->addWidget(new QLabel("垂直偏移", owner), 2, 2);
        controls->addWidget(offset_y, 2, 3);
        controls->addWidget(display, 3, 0, 1, 2);
        controls->addWidget(only_line, 3, 2);
        controls->addWidget(only_paint, 3, 3);
        controls->addWidget(new QLabel("单色／网点颜色", owner), 4, 0, 1, 2);
        controls->addWidget(mode_color, 4, 2, 1, 2);
        layout->addLayout(controls);

        QObject::connect(set_selector, &QComboBox::activated, owner, [this](int index) {
            if (!refreshing && model->set_current_set(index)) after_change();
        });
        QObject::connect(add_set, &QPushButton::clicked, owner, [this] {
            bool accepted = false;
            const QString name = QInputDialog::getText(owner, "新建灯箱集合", "名称", QLineEdit::Normal,
                                                       {}, &accepted);
            if (accepted) { model->add_set(name); after_change(); }
        });
        QObject::connect(rename_set, &QPushButton::clicked, owner, [this] {
            if (!model->current_set()) return;
            bool accepted = false;
            const QString name = QInputDialog::getText(owner, "重命名灯箱集合", "名称", QLineEdit::Normal,
                                                       model->current_set()->name, &accepted);
            if (accepted && model->rename_current_set(name)) after_change();
        });
        QObject::connect(remove_set, &QPushButton::clicked, owner, [this] {
            if (model->remove_current_set()) after_change();
        });
        QObject::connect(entries, &QListWidget::itemSelectionChanged, owner, [this] {
            if (refreshing) return;
            std::vector<std::uint64_t> ids;
            for (const auto* item : entries->selectedItems()) ids.push_back(item->data(Qt::UserRole).toULongLong());
            if (model->set_selected(ids)) after_change(false);
            refresh_controls();
        });
        QObject::connect(entries, &QListWidget::itemChanged, owner, [this](QListWidgetItem* row) {
            if (refreshing) return;
            if (model->set_entry_visible(row->data(Qt::UserRole).toULongLong(),
                                         row->checkState() == Qt::Checked)) after_change(false);
        });
        QObject::connect(item_opacity, &QSpinBox::valueChanged, owner, [this](int value) {
            if (refreshing) return;
            bool changed = false;
            for (const auto* item : model->selected_entries()) changed |= model->set_entry_opacity(item->id, value);
            if (changed) after_change(false);
        });
        QObject::connect(all_opacity, &QSpinBox::valueChanged, owner, [this](int value) {
            if (!refreshing && model->set_all_opacity(value)) after_change(false);
        });
        auto apply_transform = [this] {
            if (refreshing) return;
            bool changed = false;
            for (const auto* item : model->selected_entries()) {
                auto transform = item->transform.at_dpi(owner->target_dpi?owner->target_dpi():144);
                transform.scale_percent = scale->value();
                transform.angle_degrees = angle->value();
                transform.offset = {offset_x->value(), offset_y->value()};
                changed |= model->set_entry_transform(item->id, transform);
            }
            if (changed) after_change(false);
        };
        QObject::connect(scale, &QSpinBox::valueChanged, owner, [apply_transform](int) { apply_transform(); });
        QObject::connect(angle, &QSpinBox::valueChanged, owner, [apply_transform](int) { apply_transform(); });
        QObject::connect(offset_x, &QDoubleSpinBox::valueChanged, owner, [apply_transform](double) { apply_transform(); });
        QObject::connect(offset_y, &QDoubleSpinBox::valueChanged, owner, [apply_transform](double) { apply_transform(); });
        QObject::connect(display, &QComboBox::activated, owner, [this](int index) {
            if (refreshing) return;
            const auto mode = static_cast<LightTableDisplayMode>(display->itemData(index).toInt());
            if (model->set_selected_display_mode(mode)) after_change(false);
        });
        QObject::connect(mode_color, &QPushButton::clicked, owner, [this] {
            const auto selected = model->selected_entries();
            if (selected.empty()) return;
            const QColor color = QColorDialog::getColor(selected.front()->monotone_color, owner,
                                                         "选择灯箱模式颜色");
            if (color.isValid() && model->set_selected_monotone_color(color)) after_change(false);
        });
        QObject::connect(only_line, &QCheckBox::toggled, owner, [this](bool enabled) {
            if (!refreshing && model->set_only_line(enabled)) after_change();
        });
        QObject::connect(only_paint, &QCheckBox::toggled, owner, [this](bool enabled) {
            if (!refreshing && model->set_only_paint(enabled)) after_change();
        });
    }

    QPushButton* add_command_button(QHBoxLayout* row, const QString& command, const QString& text) {
        auto* button = new QPushButton(text, owner);
        button->setObjectName("light-table-command-" + command.toLower());
        command_buttons.insert(command, button);
        row->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, owner, [this, command] {
            owner->execute_command(command);
        });
        return button;
    }

    QSpinBox* spin(int minimum, int maximum, const QString& name, const QString& suffix) {
        auto* result = new QSpinBox(owner);
        result->setRange(minimum, maximum);
        result->setObjectName(name);
        result->setSuffix(suffix);
        return result;
    }

    QDoubleSpinBox* decimal_spin(const QString& name) {
        auto* result = new QDoubleSpinBox(owner);
        result->setRange(-100000, 100000);
        result->setDecimals(2);
        result->setObjectName(name);
        return result;
    }

    void report(const LightTableLoadResult& result) {
        if (result.failures.empty() || !owner->error) return;
        QStringList messages;
        for (const auto& failure : result.failures)
            messages.push_back(QString("%1：%2").arg(QFileInfo(failure.path).fileName(), failure.message));
        owner->error(messages.join('\n'));
    }

    void after_change(bool rebuild = true) {
        if (rebuild) refresh();
        else refresh_controls();
        if (owner->model_changed) owner->model_changed();
    }

    void refresh_controls() {
        refreshing = true;
        const auto selected = model->selected_entries();
        const auto* first = selected.empty() ? nullptr : selected.front();
        item_opacity->setEnabled(first);
        scale->setEnabled(first);
        angle->setEnabled(first);
        offset_x->setEnabled(first);
        offset_y->setEnabled(first);
        display->setEnabled(first);
        mode_color->setEnabled(first);
        if (first) {
            item_opacity->setValue(first->opacity);
            scale->setValue(first->transform.scale_percent);
            angle->setValue(first->transform.angle_degrees);
            offset_x->setValue(first->transform.offset_at(owner->target_dpi?owner->target_dpi():144).x());
            offset_y->setValue(first->transform.offset_at(owner->target_dpi?owner->target_dpi():144).y());
            display->setCurrentIndex(display->findData(int(display_mode(*first))));
            const QColor color = first->monotone_color;
            mode_color->setStyleSheet(QString("background-color:rgb(%1,%2,%3)")
                                          .arg(color.red()).arg(color.green()).arg(color.blue()));
            goto_frame->setRange(first->sibling_paths.isEmpty() ? 0 : 1, first->sibling_paths.size());
            goto_frame->setValue(first->sibling_index >= 0 ? first->sibling_index + 1 : 0);
        } else {
            goto_frame->setRange(0, 0);
            mode_color->setStyleSheet(QString{});
        }
        const auto* set = model->current_set();
        all_opacity->setEnabled(set);
        only_line->setEnabled(set);
        only_paint->setEnabled(set);
        if (set) {
            all_opacity->setValue(set->all_opacity);
            only_line->setChecked(set->only_line);
            only_paint->setChecked(set->only_paint);
        }
        for (auto iterator = command_buttons.begin(); iterator != command_buttons.end(); ++iterator) {
            const auto state = owner->command_state(iterator.key());
            iterator.value()->setEnabled(state != LightTableCommandState::Disabled);
            iterator.value()->setChecked(state == LightTableCommandState::Checked);
        }
        refreshing = false;
    }

    void refresh() {
        refreshing = true;
        set_selector->clear();
        for (int index = 0; index < int(model->sets().size()); ++index) {
            const auto& set = model->sets()[index];
            set_selector->addItem(set.name.isEmpty() ? QString("默认灯箱 %1").arg(index + 1)
                                                     : set.name);
        }
        set_selector->setCurrentIndex(model->current_set_index());
        entries->clear();
        if (const auto* set = model->current_set()) {
            for (const auto& entry : set->entries) {
                auto* row = new QListWidgetItem(QFileInfo(entry->path).fileName(), entries);
                row->setData(Qt::UserRole, qulonglong(entry->id));
                row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
                row->setCheckState(entry->visible ? Qt::Checked : Qt::Unchecked);
                row->setSelected(entry->selected);
                row->setToolTip(entry->path);
                if (entry->composite_raster)
                    row->setIcon(QIcon(QPixmap::fromImage(thumbnail(*entry->composite_raster))));
            }
        }
        refreshing = false;
        refresh_controls();
    }

    bool settings_dialog() {
        auto policy = model->policy();
        QDialog dialog(owner);
        dialog.setWindowTitle("灯箱设置");
        QFormLayout form(&dialog);
        QSpinBox sequence;
        sequence.setRange(0, 100);
        sequence.setValue(policy.sequence);
        QCheckBox clear("登记序列时清空当前集合");
        clear.setChecked(policy.clear_current_table);
        QCheckBox quality("旋转时使用高质量显示");
        quality.setChecked(policy.high_quality_rotation);
        QCheckBox automatic("自动设置不透明度");
        automatic.setChecked(policy.auto_opacity);
        QSpinBox maximum;
        maximum.setRange(0, 100);
        maximum.setValue(policy.opacity_max);
        QSpinBox decrement;
        decrement.setRange(0, 100);
        decrement.setValue(policy.opacity_down);
        QCheckBox see_through("透视显示");
        see_through.setChecked(policy.see_through);
        QCheckBox original("登记原图");
        original.setChecked(policy.put_original_image);
        form.addRow("序列范围", &sequence);
        form.addRow(&clear);
        form.addRow(&quality);
        form.addRow(&automatic);
        form.addRow("最大不透明度", &maximum);
        form.addRow("递减量", &decrement);
        form.addRow(&see_through);
        form.addRow(&original);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form.addRow(&buttons);
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return false;
        policy.sequence = sequence.value();
        policy.clear_current_table = clear.isChecked();
        policy.high_quality_rotation = quality.isChecked();
        policy.auto_opacity = automatic.isChecked();
        policy.opacity_max = maximum.value();
        policy.opacity_down = decrement.value();
        policy.see_through = see_through.isChecked();
        policy.put_original_image = original.isChecked();
        model->set_policy(policy);
        return true;
    }

    bool alignment_dialog() {
        const auto selected=model->selected_entries();if(selected.size()!=1)return false;
        const QPointer<LightTablePanel> alive(owner);const auto captured=model;const auto id=selected.front()->id;
        const auto original=selected.front()->transform;auto last=original;auto revision=captured->revision();const auto geometry=selected.front()->geometry;const auto source=selected.front()->source_document;
        const auto dpi_provider=owner->target_dpi;const auto base_provider=owner->target_base;
        const double dpi=dpi_provider?dpi_provider():144;if(!alive||alive->model()!=captured||captured->revision()!=revision)return false;
        const auto target=base_provider?base_provider():std::optional<retas::BaseInfo>{};if(!alive||alive->model()!=captured||captured->revision()!=revision)return false;
        QPointer<QDialog> dialog=new QDialog(owner);const auto cleanup=qScopeGuard([&]{if(dialog)delete dialog.data();});dialog->setObjectName("light-table-alignment-dialog");dialog->setWindowTitle("灯箱位置");bind_dialog_position(*dialog,"LightTableImageSettingDlg");auto* form=new QFormLayout(dialog);
        std::array<QDoubleSpinBox*,2> offsets{};const auto initial=original.offset_at(dpi)* (2.54/dpi);
        for(int i=0;i<2;++i){offsets[i]=new QDoubleSpinBox(dialog);offsets[i]->setObjectName(i?"light-table-offset-y-cm":"light-table-offset-x-cm");offsets[i]->setDecimals(2);offsets[i]->setRange(-100,100);offsets[i]->setValue(i?initial.y():initial.x());form->addRow(i?"Y (cm)":"X (cm)",offsets[i]);}
        auto* message=new QLabel(dialog);form->addRow(message);
        const auto current=[&]{const auto* entry=captured->entry(id);return entry&&captured->revision()==revision&&entry->transform==last;};
        const auto publish=[&](QPointF centimeters,int axis=-1){
            if(!alive||alive->model()!=captured||!current()){if(dialog)dialog->reject();return;}
            auto transform=last.at_dpi(dpi);transform.offset_dpi=dpi;
            for(int i=0;i<2;++i){if(axis>=0&&axis!=i)continue;const auto value=i?centimeters.y():centimeters.x();const auto pixels=length_pixel_value({value,1,dpi},dpi);if(i){transform.offset.setY(pixels);transform.native_offset_display.setY(pixels);}else{transform.offset.setX(pixels);transform.native_offset_display.setX(pixels);}double reference=0;if(original.native_offset[i].size()==24)reference=raw_length(original.native_offset[i]).reference;const auto raw=retas::paper_preference_length({value,1,reference});transform.native_offset[i]=QByteArray(reinterpret_cast<const char*>(raw.data()),int(raw.size()));}
            const auto expected=revision+(transform!=last);captured->set_entry_offsets(id,transform);last=transform;revision=expected;
            if(alive&&alive->model()==captured&&current()&&alive->model_changed)alive->model_changed();
        };
        for(int i=0;i<2;++i)QObject::connect(offsets[i],&QDoubleSpinBox::valueChanged,dialog,[&,i]{try{publish({offsets[0]->value(),offsets[1]->value()},i);}catch(const std::exception& e){if(dialog)message->setText(QString::fromUtf8(e.what()));}});
        auto* positions=new QWidget(dialog);auto* row=new QHBoxLayout(positions);row->setContentsMargins(0,0,0,0);form->addRow("对齐",positions);
        const char* labels[]{"左上","左下","中央","右上","右下"};for(int i=0;i<5;++i){auto* button=new QPushButton(labels[i],positions);button->setObjectName(QString("light-table-align-%1").arg(i));button->setEnabled(target.has_value());row->addWidget(button);QObject::connect(button,&QPushButton::clicked,dialog,[&,i]{try{
            if(!target)return;const double scale=original.scale_percent*.01;
            const double source_dpi=source?source->base.dpi:geometry.dpi;
            const double width=(source?length_pixel_value(source->base.lengths[4],source_dpi):geometry.size.width())*scale;
            const double height=(source?length_pixel_value(source->base.lengths[5],source_dpi):geometry.size.height())*scale;
            const double x=(length_pixel_value(target->lengths[4],target->dpi)-width)*1.27/target->dpi,y=(length_pixel_value(target->lengths[5],target->dpi)-height)*1.27/target->dpi;
            const QPointF value=i==2?QPointF{}:QPointF(i<2?-x:x,(i==0||i==3)?-y:y);
            {const QSignalBlocker a(offsets[0]),b(offsets[1]);offsets[0]->setValue(value.x());offsets[1]->setValue(value.y());}publish(value);
        }catch(const std::exception& e){if(dialog)message->setText(QString::fromUtf8(e.what()));}});}
        auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,dialog);form->addRow(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
        const auto result=dialog->exec();if(result!=QDialog::Accepted){if(current()&&last!=original)captured->set_entry_offsets(id,original);if(alive&&alive->model()==captured&&alive->model_changed)alive->model_changed();return false;}
        return current()&&last!=original;
    }

    bool view_layer_dialog() {
        const auto selected = model->selected_entries();
        if (selected.empty()) return false;
        std::vector<LightTableViewLayerState> baseline;
        baseline.reserve(selected.size());
        for (const auto* item : selected) baseline.push_back({item->id, item->view_layers});

        struct Option { std::uint32_t bit; const char* label; };
        constexpr std::array options{
            Option{0x001, "作画"}, Option{0x002, "彩色"}, Option{0x004, "草稿"},
            Option{0x008, "阴影指定"}, Option{0x010, "帧"}, Option{0x020, "修正"},
            Option{0x040, "光栅通用"}, Option{0x080, "文本"}, Option{0x100, "指示"},
            Option{0x200, "消失点"},
        };

        QDialog dialog(owner);
        dialog.setObjectName("light-table-view-layer-dialog");
        dialog.setWindowTitle("灯箱显示图层");
        QVBoxLayout layout(&dialog);
        layout.addWidget(new QLabel("选择参考图中参与灯箱显示的图层类别：", &dialog));
        for (const auto& option : options) {
            auto* box = new QCheckBox(QString::fromUtf8(option.label), &dialog);
            box->setObjectName(QString("light-table-view-layer-%1")
                                   .arg(option.bit, 3, 16, QChar('0')));
            box->setTristate(true);
            const int enabled_count = int(std::count_if(
                baseline.begin(), baseline.end(), [bit = option.bit](const auto& value) {
                    return (value.mask & bit) != 0;
                }));
            box->setCheckState(enabled_count == 0 ? Qt::Unchecked
                               : enabled_count == int(baseline.size()) ? Qt::Checked
                                                                       : Qt::PartiallyChecked);
            QObject::connect(box, &QCheckBox::checkStateChanged, &dialog,
                             [this, bit = option.bit](Qt::CheckState state) {
                if (state == Qt::PartiallyChecked) return;
                std::vector<LightTableViewLayerState> values;
                for (const auto* item : model->selected_entries()) {
                    const std::uint32_t mask = state == Qt::Checked
                        ? item->view_layers | bit : item->view_layers & ~bit;
                    values.push_back({item->id, mask});
                }
                if (model->set_entries_view_layers(values) && owner->model_changed)
                    owner->model_changed();
            });
            layout.addWidget(box);
        }
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout.addWidget(&buttons);
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        const bool accepted = dialog.exec() == QDialog::Accepted;
        if (!accepted && model->set_entries_view_layers(baseline) && owner->model_changed)
            owner->model_changed();
        refresh();
        if (!accepted) return false;
        return std::any_of(baseline.begin(), baseline.end(), [this](const auto& value) {
            const auto* item = model->entry(value.id);
            return item && item->view_layers != value.mask;
        });
    }
};

LightTablePanel::LightTablePanel(QWidget* parent) : QWidget(parent), impl_(std::make_unique<Impl>(this)) {
    impl_->refresh();
}
LightTablePanel::~LightTablePanel() = default;

void LightTablePanel::set_model(std::shared_ptr<LightTableModel> model) {
    if (model && impl_->model == model) return;
    impl_->model = model ? std::move(model) : std::make_shared<LightTableModel>();
    impl_->refresh();
}

std::shared_ptr<LightTableModel> LightTablePanel::model() const { return impl_->model; }
void LightTablePanel::set_interaction_blocked(bool blocked) {
    if (impl_->interaction_blocked == blocked) return;
    impl_->interaction_blocked = blocked;
    impl_->refresh_controls();
}
bool LightTablePanel::interaction_blocked() const { return impl_->interaction_blocked; }
void LightTablePanel::refresh() { impl_->refresh(); }

LightTableCommandState LightTablePanel::command_state(const QString& command) const {
    if (impl_->interaction_blocked) return LightTableCommandState::Disabled;
    const auto selected = impl_->model->selected_entries();
    const auto* set = impl_->model->current_set();
    const bool has_set = set != nullptr;
    const bool has_entries = has_set && !set->entries.empty();
    const bool one = selected.size() == 1;
    if (command == "LIGHTTABLEPALETTE_EDITTABLESET" || command == "LIGHTTABLEPALETTE_SETTING")
        return LightTableCommandState::Enabled;
    if (command == "LIGHTTABLEPALETTE_LOAD")
        return has_set ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_DELETE" || command == "LIGHTTABLEPALETTE_RELOAD" ||
        command == "LIGHTTABLEPALETTE_CHANGELAYERVIEW" || command == "LIGHTTABLEPALETTE_ALIGNMENT_RESET")
        return selected.empty() ? LightTableCommandState::Disabled : LightTableCommandState::Enabled;
    if (command == "LIGHTTABLEPALETTE_DELETEALL" || command == "LIGHTTABLEPALETTE_SHOWALL" ||
        command == "LIGHTTABLEPALETTE_HIDEALL")
        return has_entries ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_OPEN" || command == "LIGHTTABLEPALETTE_ALIGNMENT_INPUT")
        return one ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_SWAPIMAGE")
        return one && !selected.front()->sequence_source && bool(swap_image_requested)
            ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE") {
        const auto sequence = sequence_context_requested ? sequence_context_requested()
                                                         : std::optional<LightTableSequenceContext>{};
        return sequence && has_set && !sequence->paths.isEmpty() && sequence->current_index >= 0 &&
                       sequence->current_index < sequence->paths.size()
            ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    }
    std::optional<LightTableSequenceContext> linked_sequence;
    if (selected.empty() && sequence_context_requested) linked_sequence = sequence_context_requested();
    const bool valid_linked_sequence = linked_sequence && !linked_sequence->paths.isEmpty() &&
        linked_sequence->current_index >= 0 && linked_sequence->current_index < linked_sequence->paths.size();
    if (command == "LIGHTTABLEPALETTE_PREV")
        return !selected.empty() || (valid_linked_sequence && linked_sequence_step_requested &&
                                     linked_sequence->current_index > 0)
            ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_NEXT")
        return !selected.empty() || (valid_linked_sequence && linked_sequence_step_requested &&
                                     linked_sequence->current_index + 1 < linked_sequence->paths.size())
            ? LightTableCommandState::Enabled : LightTableCommandState::Disabled;
    if (command == "LIGHTTABLEPALETTE_GOTOFRAME") {
        const bool selected_source = one && selected.front()->sibling_paths.size() > 1;
        const bool linked_source = selected.empty() && valid_linked_sequence &&
                                   linked_sequence->paths.size() > 1 && linked_sequence_goto_requested;
        return selected_source || linked_source ? LightTableCommandState::Enabled
                                                : LightTableCommandState::Disabled;
    }
    if (command == "LIGHTTABLEPALETTE_VIEW_COLOR" || command == "LIGHTTABLEPALETTE_VIEW_MONOTONE" ||
        command == "LIGHTTABLEPALETTE_VIEW_HALFTONE") {
        if (selected.empty()) return LightTableCommandState::Disabled;
        const auto wanted = command.endsWith("COLOR") ? LightTableDisplayMode::Color
            : command.endsWith("MONOTONE") ? LightTableDisplayMode::Monotone : LightTableDisplayMode::Halftone;
        return display_mode(*selected.front()) == wanted
            ? LightTableCommandState::Checked : LightTableCommandState::Enabled;
    }
    if (command == "LIGHTTABLEPALETTE_ONLYLINE") {
        if (!has_set) return LightTableCommandState::Disabled;
        return set->only_line ? LightTableCommandState::Checked : LightTableCommandState::Enabled;
    }
    if (command == "LIGHTTABLEPALETTE_ONLYPAINT") {
        if (!has_set) return LightTableCommandState::Disabled;
        return set->only_paint ? LightTableCommandState::Checked : LightTableCommandState::Enabled;
    }
    return LightTableCommandState::Disabled;
}

bool LightTablePanel::execute_command(const QString& command) {
    const QPointer<LightTablePanel> alive(this);
    if (impl_->interaction_blocked || !recognized_light_table_command(command)) return false;
    bool changed = false;
    if (command == "LIGHTTABLEPALETTE_EDITTABLESET") {
        impl_->set_selector->setFocus();
        return true;
    }
    if (command == "LIGHTTABLEPALETTE_SETTING") {
        changed = impl_->settings_dialog();
    } else if (command == "LIGHTTABLEPALETTE_LOAD") {
        const QString initial = impl_->model->current_set() ? impl_->model->current_set()->recent_directory : QString{};
        const QStringList paths = preference_open_files("LightTable",this, "载入灯箱图像", initial, image_open_filter());
        if (!paths.isEmpty()) {
            const auto result = impl_->model->load_paths(paths);
            changed = result.changed();
            impl_->report(result);
        }
    } else if (command == "LIGHTTABLEPALETTE_DELETE") {
        changed = impl_->model->remove_selected();
    } else if (command == "LIGHTTABLEPALETTE_DELETEALL") {
        changed = impl_->model->remove_all();
    } else if (command == "LIGHTTABLEPALETTE_RELOAD") {
        const auto result = impl_->model->reload_selected();
        changed = result.changed() || result.loaded != 0;
        impl_->report(result);
    } else if (command == "LIGHTTABLEPALETTE_OPEN") {
        const auto selected = impl_->model->selected_entries();
        if (selected.size() == 1 && open_copy_requested) open_copy_requested(selected.front()->path);
        return true;
    } else if (command == "LIGHTTABLEPALETTE_SWAPIMAGE") {
        const auto selected = impl_->model->selected_entries();
        if (selected.size() == 1 && !selected.front()->sequence_source && swap_image_requested) {
            const QString path = selected.front()->path;
            swap_image_requested(path);
            return true;
        }
    } else if (command == "LIGHTTABLEPALETTE_REGIST_SEQUENCEIMAGE") {
        if (sequence_context_requested) {
            const auto sequence = sequence_context_requested();
            if (sequence) {
                const auto result = impl_->model->register_sequence(*sequence);
                changed = result.changed();
                impl_->report(result);
            }
        }
    } else if (command == "LIGHTTABLEPALETTE_PREV" || command == "LIGHTTABLEPALETTE_NEXT") {
        const int direction = command.endsWith("NEXT") ? 1 : -1;
        if (!impl_->model->selected_entries().empty()) changed = impl_->model->navigate_selected(direction);
        else if (linked_sequence_step_requested && sequence_context_requested) {
            const auto sequence = sequence_context_requested();
            const bool valid = sequence && sequence->current_index >= 0 &&
                sequence->current_index < sequence->paths.size();
            const bool can_step = valid && (direction < 0 ? sequence->current_index > 0
                : sequence->current_index + 1 < sequence->paths.size());
            if (can_step) linked_sequence_step_requested(direction);
        }
    } else if (command == "LIGHTTABLEPALETTE_GOTOFRAME") {
        if (!impl_->model->selected_entries().empty())
            changed = impl_->model->goto_selected_frame(impl_->goto_frame->value() - 1);
        else if (linked_sequence_goto_requested && sequence_context_requested) {
            const auto sequence = sequence_context_requested();
            if (sequence && sequence->paths.size() > 1 && sequence->current_index >= 0 &&
                sequence->current_index < sequence->paths.size()) linked_sequence_goto_requested();
        }
    } else if (command == "LIGHTTABLEPALETTE_SHOWALL") {
        changed = impl_->model->toggle_show_all();
    } else if (command == "LIGHTTABLEPALETTE_HIDEALL") {
        changed = impl_->model->toggle_hide_all();
    } else if (command == "LIGHTTABLEPALETTE_VIEW_COLOR") {
        changed = impl_->model->set_selected_display_mode(LightTableDisplayMode::Color);
    } else if (command == "LIGHTTABLEPALETTE_VIEW_MONOTONE") {
        changed = impl_->model->set_selected_display_mode(LightTableDisplayMode::Monotone);
    } else if (command == "LIGHTTABLEPALETTE_VIEW_HALFTONE") {
        changed = impl_->model->set_selected_display_mode(LightTableDisplayMode::Halftone);
    } else if (command == "LIGHTTABLEPALETTE_ONLYLINE") {
        changed = impl_->model->set_only_line(!impl_->model->current_set()->only_line);
    } else if (command == "LIGHTTABLEPALETTE_ONLYPAINT") {
        changed = impl_->model->set_only_paint(!impl_->model->current_set()->only_paint);
    } else if (command == "LIGHTTABLEPALETTE_ALIGNMENT_RESET") {
        changed = impl_->model->reset_selected_alignment();
    } else if (command == "LIGHTTABLEPALETTE_ALIGNMENT_INPUT") {
        changed = impl_->alignment_dialog();
    } else if (command == "LIGHTTABLEPALETTE_CHANGELAYERVIEW") {
        changed = impl_->view_layer_dialog();
    } else {
        return false;
    }
    if(!alive)return true;
    if (changed) impl_->after_change();
    else impl_->refresh_controls();
    return true;
}

void LightTablePanel::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void LightTablePanel::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const auto& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.isDir()) paths.append(sequence_image_paths(info.absoluteFilePath()));
        else if (info.isFile()) paths.push_back(info.absoluteFilePath());
    }
    if (paths.isEmpty()) return;
    const auto result = impl_->model->load_paths(paths);
    impl_->report(result);
    if (result.changed()) impl_->after_change();
    event->acceptProposedAction();
}

} // namespace paintman
