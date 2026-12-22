#include "retas/capacity.hpp"
#include "retas/batch_operation.hpp"
#include "retas/adjust_plane.hpp"
#include "retas/layer_plane.hpp"
#include "retas/line_volume.hpp"
#include "retas/vector_line_smooth.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/color_replace.hpp"
#include "retas/plane_operations.hpp"
#include "retas/document_geometry.hpp"
#include "retas/numeric.hpp"
#include "../canvas/adjust_render.hpp"
#include "../filters/filter_lut.hpp"
#include "../document/modal_document_guard.hpp"
#include "batch_columns.hpp"
#include <algorithm>
#include <cmath>

namespace retas {
namespace {
struct Values {
    const PrefArchive& p;
    std::span<const std::uint8_t> bytes(std::string_view name, std::size_t width) const {
        const auto value = lookup_preference_record(p, ascii(name), width);
        if (value.status != PrefLookupStatus::Found)
            throw std::invalid_argument("Missing Batch parameter " + std::string(name));
        return value.payload;
    }
    std::int32_t integer(std::string_view name) const { return read_pref_i32(bytes(name, 4)); }
    double real(std::string_view name) const { return read_pref_f64(bytes(name, 8)); }
    std::uint64_t color(std::string_view name) const { return read_pref_u64(bytes(name, 8)); }
};
bool matches(const BatchItemCommon& c, std::uint32_t family) {
    const auto at = std::ranges::find(consecutive_fill_families, family);
    if (at == consecutive_fill_families.end())
        return false;
    const auto& r = c.layers[std::size_t(at - consecutive_fill_families.begin())];
    return r.select && r.check;
}
std::pair<FilterKind, FilterSettings> filter(std::int32_t k, const Values& v, bool mm) {
    switch (k) {
    case 3:
        return {FilterKind::Contrast, ContrastSettings{v.integer("Contrast"), v.integer("Brightness")}};
    case 4:
        return {FilterKind::AutoContrast, std::monostate{}};
    case 5: {
        ToneCurveSettings s;
        s.interpolation = v.integer("Interpolation");
        for (int c = 1; c <= 4; ++c) {
            const auto n = std::to_string(c);
            const auto count = v.integer("CtrlCount" + n);
            if (count < 2 || count > 32)
                throw std::invalid_argument("Batch ToneCurve active count must be2..32");
            auto& points = s.curves[c - 1].points;
            points.clear();
            for (int i = 1; i <= count; ++i) {
                const auto p = v.bytes("Ctrl" + n + std::to_string(i), 8);
                points.push_back({read_pref_i32(p.first(4)), read_pref_i32(p.subspan(4))});
            }
        }
        return {FilterKind::ToneCurve, std::move(s)};
    }
    case 6: {
        LevelSettings s;
        for (int c = 1; c <= 4; ++c) {
            const auto n = std::to_string(c);
            s.channels[c - 1] = {v.integer("High" + n), v.integer("Low" + n), v.integer("OutHigh" + n),
                                 v.integer("OutLow" + n), v.real("Gamma" + n)};
        }
        return {FilterKind::Level, s};
    }
    case 7:
        return {FilterKind::BlurSoft, std::monostate{}};
    case 8:
        return {FilterKind::BlurHard, std::monostate{}};
    case 9:
        return {FilterKind::SharpSoft, std::monostate{}};
    case 10:
        return {FilterKind::SharpHard, std::monostate{}};
    case 11:
        return {FilterKind::Invert, std::monostate{}};
    case 15:
        return {FilterKind::UnsharpMask,
                UnsharpMaskSettings{v.integer("BatchUnSharpMaskRange"), v.integer("BatchUnSharpMaskContain"),
                                    v.integer("BatchrUnSharpMaskStrong")}};
    case 16:
        return {FilterKind::GaussianBlur,
                GaussianBlurSettings{v.real("BlurGaussValueMM"), v.integer("BlurGaussValuePX"), mm}};
    case 17:
        return {FilterKind::Hsv, HsvSettings{v.real("Hue"), v.real("Saturation"), v.real("Brightness")}};
    case 18:
        return {FilterKind::ColorBalance,
                ColorBalanceSettings{v.real("ColorBalanceBatchRed"), v.real("ColorBalanceBatchGreen"),
                                     v.real("ColorBalanceBatchBlue"), v.integer("ColorBalanceBatchKeepFlag")}};
    case 21:
        return {FilterKind::Dust,
                DustSettings{DustMode(v.integer("DustType")), v.real("DustSizeMm"), v.integer("DustSizePx"), mm}};
    default:
        throw std::invalid_argument("Batch item is not a Filter");
    }
}
void add_adjust(Document& document, FilterKind kind, const FilterSettings& settings, std::stop_token stop) {
    auto& data = document.data;
    if (data.layers.empty())
        throw std::invalid_argument("Batch MakeAdjust needs a saved owner");
    AdjustParameters request;
    request.kind = kind;
    request.settings = settings;
    const auto last = data.layers.size() - 1;
    const auto& source = data.layers.back();
    const bool existing = source.family == 0x40000200u;
    Layer owner;
    if (existing)
        owner = source;
    else {
        owner.family = 0x40000200u;
        owner.common.width = source.common.width;
        owner.common.height = source.common.height;
        owner.common.depth = source.common.depth;
        owner.common.resolution = source.common.resolution;
        owner.common.position = {Length{0, -1, 0}, Length{0, -1, 0}};
        Writer w;
        w.i32(0);
        owner.specific = std::move(w.data);
    }
    if (owner.opaque || owner.planes.size() >= retas::capacity::count)
        throw std::invalid_argument("Batch MakeAdjust owner is opaque or full");
    auto plane =
        make_plane(owner, 0x40000010u, {}, existing && owner.common.flags[4] ? owner.common.color : 0, request);
    plane.common.runtime_operable = true;
    plane.common.field_14 = -1;
    plane.common.resolution = existing ? data.base.dpi : owner.common.resolution;
    plane.common.flags[4] = existing && owner.common.flags[4] ? 1 : 0;
    auto binding_source = data;
    const auto index = existing ? last : binding_source.layers.size();
    if (!existing)
        binding_source.layers.push_back(owner);
    const auto binding = adjust_render_detail::bind(binding_source, index, plane, document.region_selection, stop);
    if (!binding.succeeded)
        throw std::invalid_argument("Batch MakeAdjust could not bind its helper");
    plane.runtime_adjust_cache = binding.cache;
    plane.pixels_changed = true;
    plane.raster_modified = true;
    if (existing) {
        document.insert_plane(last, owner.planes.size(), std::move(plane), "Batch MakeAdjust");
    } else {
        plane.common.flags[2] = 1;
        owner.current_plane = 0;
        owner.planes.push_back(std::move(plane));
        document.insert_layer(data.layers.size(), std::move(owner), "Batch MakeAdjust");
    }
}
BatchOperationResult filters(Document& document, std::int32_t k, const BatchOperationItem& item,
                             const BatchOperationRuntime& runtime, std::stop_token stop) {
    const auto [kind, settings] = filter(k, Values{item.parameters}, runtime.use_millimeters);
    filter_detail::validate_filter_settings(kind, settings);
    if ((k == 3 || k == 5 || k == 6) && item.common.make_adjust) {
        add_adjust(document, kind, settings, stop);
        return {};
    }
    BatchOperationResult result;
    // Concrete Batch filter helpers enqueue their own per-owner raster items,
    // including in cross-file mode. The outer history argument is not read.
    std::uint64_t storage{}, work{};
    try {
        for (std::size_t l = 0; l < document.data.layers.size(); ++l) {
            modal_detail::poll(stop);
            const auto& owner = document.data.layers[l];
            if (!matches(item.common, owner.family))
                continue;
            if (k != 3 && k != 5 && k != 6 && !owner.common.flags[1])
                continue;
            if (!document_filter_executes_on_layer(kind, owner.family))
                continue;
            // Charge repeated private baseline captures to one operation budget.
            modal_detail::charge(work, owner.planes.size(), modal_detail::max_work,
                                 "Batch filter traversal size overflow");
            auto preview = document.capture_batch_filter_preview(l, kind, stop, {storage, work});
            auto applied = preview.run(settings, false, stop);
            if (!applied.rejected() && !applied.cancelled())
                applied =
                    document.commit_filter_preview(preview, stop, "Batch " + std::string(batch_operation_name(k)));
            if (applied.cancelled()) {
                result.cancelled = true;
                result.status = 2;
                return result;
            }
            if (applied.rejected())
                throw std::runtime_error(applied.error);
            const auto costs = preview.resources();
            storage = costs[0];
            work = costs[1];
            result.changed_pixels += applied.changed_pixels;
            if (applied.status == FilterDriverStatus::WorkerFailed) {
                result.status = 2;
                return result;
            }
            if (applied.applied())
                result.status = 1219;
        }
    } catch (const std::exception& e) {
        result.status = 2;
        result.cancelled = stop.stop_requested();
        if (!result.cancelled)
            result.error = e.what();
    }
    return result;
}
BatchContentTarget content_target(const DocumentData& data, std::size_t layer, bool vector) {
    BatchContentTarget target{layer, vector, {}, {}, {}, false, {}, {}};
    for (std::size_t p = 0; p < data.layers[layer].planes.size(); ++p)
        if (data.layers[layer].planes[p].raster)
            target.raster_planes.push_back(p);
    return target;
}
BatchOperationResult lines(Document& document, std::int32_t kind, const BatchOperationItem& item,
                           const BatchOperationRuntime& runtime, std::stop_token stop) {
    const Values v{item.parameters};
    BatchOperationResult result;
    LineVolumeSettings volume;
    if (kind == 19) {
        volume.type = v.integer("Type");
        volume.add_mm = v.real("AddMm");
        volume.add_px = v.integer("AddPx");
        volume.sub_mm = v.real("SubMm");
        volume.sub_px = v.integer("SubPx");
        volume.mult = v.real("Mult");
        volume.div = v.real("Div");
        volume.const_mm = v.real("ConstMm");
        volume.const_px = v.integer("ConstPx");
        volume.whole_line = 1;
    }
    try {
        for (std::size_t l = 0; l < document.data.layers.size(); ++l) {
            modal_detail::poll(stop);
            const auto& owner = document.data.layers[l];
            if (!owner.common.flags[1] || !matches(item.common, owner.family))
                continue;
            if (kind == 19 && (owner.family == 0x22100000u || owner.family == 0x24400000u))
                for (const auto& p : owner.planes)
                    if ((p.family == 0x21110001u || p.family == 0x21120001u) && p.common.flags[1] &&
                        !vector_line_plane_references(p).empty())
                        throw std::invalid_argument(
                            "Batch Pure-Line history requires a native Face/Paint owner; ordinary Line pairing accesses an absent Border");
            if (kind == 20) {
                bool eligible{};
                for (const auto& p : owner.planes)
                    if ((p.family == 0x21210001u || p.family == 0x21220001u) && p.common.flags[1]) {
                        const auto topology = vector_line_plane_topology(p);
                        eligible |= !topology.lines.empty();
                    }
                if (!eligible) {
                    result.status = 1219;
                    continue;
                }
            }
            auto prepared = document.data;
            bool performed{};
            std::size_t owner_changed{};
            std::vector<BatchContentTarget> targets;
            if (kind == 19) {
                if (volume.type < 0 || volume.type > 4)
                    throw std::invalid_argument("Batch LineVolume Type must be0..4");
                const bool vector = (owner.family & 0x20000000u) || owner.family == 0x40002000u;
                if (!vector && volume.type > 1) {
                    result.status = 1219;
                    continue;
                }
                const auto current = prepared.current_layer;
                prepared.current_layer = int(l);
                const auto applied = apply_line_volume(prepared, volume, runtime.use_millimeters, {}, nullptr, {}, stop,
                                                       LineEditCaller::Batch);
                prepared.current_layer = current;
                if (applied.cancelled)
                    return {2, result.changed_pixels, true, {}};
                if (!applied.handled)
                    throw std::runtime_error(applied.error);
                performed = applied.performed;
                owner_changed += applied.changed_pixels;
                if (vector) {
                    if (volume.type <= 1 && std::ranges::any_of(owner.planes, [](const Plane& p) {
                            return p.raster && p.common.flags[1] && !p.common.flags[0];
                        })) {
                        auto proxy = prepared;
                        auto& raster_owner = proxy.layers[l];
                        const auto family = raster_owner.family;
                        raster_owner.family = 0x10000100u;
                        for (auto& p : raster_owner.planes)
                            if (!p.raster)
                                p.common.flags[1] = 0;
                        proxy.current_layer = int(l);
                        const auto raster = apply_line_volume(proxy, volume, runtime.use_millimeters, {}, nullptr, {},
                                                              stop, LineEditCaller::Batch);
                        if (raster.cancelled)
                            return {2, result.changed_pixels, true, {}};
                        if (!raster.handled)
                            throw std::runtime_error(raster.error);
                        auto& restored_owner = proxy.layers[l];
                        restored_owner.family = family;
                        for (std::size_t p = 0; p < restored_owner.planes.size(); ++p)
                            if (!restored_owner.planes[p].raster)
                                restored_owner.planes[p].common.flags[1] = prepared.layers[l].planes[p].common.flags[1];
                        proxy.current_layer = current;
                        if (raster.performed) {
                            prepared = std::move(proxy);
                            performed = true;
                            owner_changed += raster.changed_pixels;
                            BatchContentTarget target;
                            target.layer = l;
                            for (const auto& damage : raster.raster_damage) {
                                target.raster_planes.push_back(damage.plane);
                                target.raster_regions.push_back(damage.region);
                            }
                            targets.push_back(std::move(target));
                        }
                    }
                    std::optional<std::array<std::int32_t, 4>> pure;
                    for (const auto& damage : applied.vector_damage) {
                        const auto family = owner.planes.at(damage.plane).family;
                        if (family == 0x21210001u || family == 0x21220001u) {
                            auto t = content_target(document.data, l, true);
                            t.raster_planes.clear();
                            t.vector_plane = damage.plane;
                            t.vector_damage = damage.raw_edges;
                            t.vector_draw_history = true;
                            targets.push_back(std::move(t));
                        } else if (owner.family == 0x21200000u || owner.family == 0x40002000u) {
                            const auto b = damage.raw_edges;
                            if (!pure)
                                pure = b;
                            else {
                                (*pure)[0] = std::min((*pure)[0], b[0]);
                                (*pure)[1] = std::min((*pure)[1], b[1]);
                                (*pure)[2] = std::max((*pure)[2], b[2]);
                                (*pure)[3] = std::max((*pure)[3], b[3]);
                            }
                        } else
                            throw std::invalid_argument(
                                "Batch Pure-Line owner history is outside the supported Paint profile");
                    }
                    if (pure) {
                        auto t = content_target(document.data, l, true);
                        t.raster_planes.clear();
                        t.vector_damage = pure;
                        targets.push_back(std::move(t));
                    }
                } else if (performed) {
                    BatchContentTarget target;
                    target.layer = l;
                    for (const auto& damage : applied.raster_damage) {
                        target.raster_planes.push_back(damage.plane);
                        target.raster_regions.push_back(damage.region);
                    }
                    targets.push_back(std::move(target));
                }
            } else {
                const auto applied = apply_batch_vector_line_smooth(prepared, l, v.integer("SmoothLevel"),
                                                                    v.integer("SmoothCorner"), stop);
                if (applied.cancelled)
                    return {2, result.changed_pixels, true, {}};
                if (!applied.handled)
                    throw std::runtime_error(applied.error);
                performed = applied.performed;
                if (applied.positive_raw_damage) {
                    auto target = content_target(document.data, l, true);
                    target.raster_planes.clear();
                    target.vector_draw_history = true;
                    targets.push_back(std::move(target));
                }
            }
            if (performed)
                document.publish_batch_content(std::move(prepared), targets, true,
                                               "Batch " + std::string(batch_operation_name(kind)), stop);
            result.changed_pixels += owner_changed;
            result.status = 1219;
        }
    } catch (const std::exception& e) {
        result.status = 2;
        result.cancelled = stop.stop_requested();
        if (!result.cancelled)
            result.error = e.what();
    }
    return result;
}
BatchOperationResult replace(Document& document, const BatchOperationItem& item, const BatchOperationRuntime& runtime,
                             std::stop_token stop) {
    const Values v{item.parameters};
    ColorReplaceRules rules;
    const auto count = v.integer("ListSize");
    for (int i = 0; i < count; ++i) {
        const auto n = "-" + std::to_string(i);
        rules.push_back({unpack_plane_split_pff_color(v.color("ColorSrc" + n)),
                         unpack_plane_split_pff_color(v.color("ColorDst" + n)), v.integer("Done" + n)});
    }
    std::array<std::uint64_t, 2> costs{};
    modal_detail::data_charge(document.data, costs[0]);
    auto prepared = document.data;
    std::vector<BatchContentTarget> targets;
    BatchOperationResult result;
    result.status = runtime.history ? 2 : 1219;
    for (std::size_t l = 0; l < prepared.layers.size(); ++l) {
        modal_detail::poll(stop);
        const auto& owner = prepared.layers[l];
        if (!owner.common.flags[1] || !matches(item.common, owner.family))
            continue;
        auto target = content_target(prepared, l, owner.family == 0x21200000u);
        if (target.vector_content)
            target.raster_planes.clear();
        targets.push_back(std::move(target));
        const auto applied = replace_colors(prepared, rules, stop, l, &costs);
        if (applied.cancelled)
            return {2, 0, true, {}};
        result.changed_pixels += applied.changed_pixels;
        result.status = 1219;
    }
    if (!targets.empty())
        document.publish_batch_content(std::move(prepared), targets, runtime.history, "Batch ColorReplace", stop);
    return result;
}
BatchOperationResult columns(Document& document, std::int32_t kind, const BatchOperationItem& item,
                             const BatchOperationRuntime& runtime, std::stop_token stop) {
    const Values values{item.parameters};
    PlaneSplitSettings settings;
    if (kind == 25) {
        settings.target = PlaneSplitTarget(values.integer("PlaneType"));
        settings.specify_color_enabled = values.integer("fSpecifyColor");
        settings.specify_color = unpack_plane_split_pff_color(values.color("SpecifyColor"));
        settings.other_colors = values.integer("OtherColor");
        for (int r = 0; r < values.integer("ListSize"); ++r) {
            const auto suffix = "-" + std::to_string(r);
            settings.colors.push_back(
                {unpack_plane_split_pff_color(values.color("Color" + suffix)), values.integer("Done" + suffix)});
        }
    }
    std::array<std::uint64_t, 2> costs{};
    modal_detail::data_charge(document.data, costs[0]);
    auto prepared = document.data;
    std::vector<BatchContentTarget> targets;
    BatchOperationResult result;
    result.status = runtime.history ? 2 : 1219;
    for (std::size_t l = 0; l < prepared.layers.size(); ++l) {
        modal_detail::poll(stop);
        const auto& owner = prepared.layers[l];
        if (!owner.common.flags[1] || !matches(item.common, owner.family))
            continue;
        auto target = content_target(prepared, l, owner.family == 0x21200000u);
        if (target.vector_content)
            target.raster_planes.clear();
        targets.push_back(std::move(target));
        if (kind == 24)
            result.changed_pixels += batch_columns_detail::airbrush(prepared.layers[l], item, stop, &costs);
        else {
            const auto current = prepared.current_layer;
            prepared.current_layer = int(l);
            const auto applied = split_document(prepared, settings, stop, true, &costs);
            prepared.current_layer = current;
            if (applied.cancelled)
                return {2, 0, true, {}};
            if (!applied.handled)
                throw std::runtime_error(applied.error);
            result.changed_pixels += applied.cleared_pixels + applied.recolored_pixels + applied.moved_pixels;
        }
        result.status = 1219;
    }
    if (!targets.empty())
        document.publish_batch_content(std::move(prepared), targets, runtime.history,
                                       "Batch " + std::string(batch_operation_name(kind)), stop);
    return result;
}
BatchOperationResult convert(Document& document, std::int32_t kind, const BatchOperationItem& item,
                             const BatchOperationRuntime& runtime, std::stop_token stop) {
    int mode = runtime.document_mode;
    if (mode == -1) {
        auto extension = document.path.extension().string();
        for (auto& c : extension)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        mode = extension == ".dga" ? 2 : 0;
    }
    if (mode == 2 || !matches(item.common, kind == 32 ? 0x10000100u : 0x11000800u))
        return {};
    std::vector<std::size_t> sources;
    for (std::size_t l = 0; l < document.data.layers.size(); ++l) {
        const auto family = document.data.layers[l].family;
        if (kind == 32 && (family & 0x01000000u))
            return {};
        if (kind == 32 ? family == 0x10000100u : bool(family & 0x01000000u))
            sources.push_back(l);
    }
    if (sources.empty())
        return {};
    modal_detail::poll(stop);
    auto candidate = document;
    for (auto& owner : candidate.data.layers)
        owner.common.flags[2] = 0;
    candidate.data.current_layer = int(sources.back());
    candidate.data.layers[sources.back()].common.flags[2] = 1;
    if (kind == 32)
        for (const auto l : sources)
            candidate.data.layers[l].common.flags[2] = 1;
    const ElementConvertOptions options{
        kind == 32 ? 0x11000800u : 0x10000100u, {}, Values{item.parameters}.integer("LeaveSrc") != 0, 32};
    if (!candidate.edit_layer_plane(LayerPlaneOperation::ConvertLayer, options,
                                    "Batch " + std::string(batch_operation_name(kind)), true))
        return {2, 0, false, {}};
    modal_detail::poll(stop);
    document = std::move(candidate);
    return {1219, 0, false, {}};
}
}  // namespace
BatchOperationResult execute_batch_operation(Document& document, std::int32_t k, const BatchOperationItem& source,
                                             const BatchOperationRuntime& runtime, std::stop_token stop) {
    try {
        batch_operation_storage(k, source);
        modal_detail::poll(stop);
        const auto item = source;
        if (!item.common.own_setting && !batch_operation_global_key(k).empty() && !item.global_settings_resolved)
            throw std::invalid_argument("Batch OwnSetting0 requires a resolved global settings snapshot");
        if (item.common.show_dialog)
            throw std::invalid_argument("Batch ShowDialog needs an accepted settings packet");
        if (k <= 18 || k == 21)
            return filters(document, k, item, runtime, stop);
        if (k == 19 || k == 20)
            return lines(document, k, item, runtime, stop);
        if (k == 22)
            return replace(document, item, runtime, stop);
        if (k == 24 || k == 25)
            return columns(document, k, item, runtime, stop);
        if (k == 32 || k == 34)
            return convert(document, k, item, runtime, stop);
        if (k >= 28 && k <= 31) {
            document.transform_page(k, stop, "Batch " + std::string(batch_operation_name(k)));
            return {1219, 0, false, {}};
        }
        if (k == 26) {
            const Values v{item.parameters};
            const int unit = runtime.size_unit;
            const double live_dpi = document.data.base.dpi;
            std::array<Length, 2> lengths;
            if (unit == 0)
                lengths = {Length{double(v.integer("ViewWidth")), 0, live_dpi},
                           Length{double(v.integer("ViewHeight")), 0, live_dpi}};
            else {
                const double reference = v.real("CelResolution");
                if (!std::isfinite(reference) || reference <= 0)
                    throw std::invalid_argument("Batch size reference DPI must be positive");
                const double factor = unit == 1   ? 2.54
                                      : unit == 2 ? 25.4
                                      : unit == 3 ? 1
                                      : unit == 5 ? 72
                                      : unit == 6 ? 101.6
                                                  : 0;
                if (!factor)
                    throw std::invalid_argument("Unsupported Batch size unit");
                lengths = {Length{numeric_detail::binary64(
                                      numeric_detail::binary64(double(v.integer("CelWidth")) / reference) * factor),
                                  unit, live_dpi},
                           Length{numeric_detail::binary64(
                                      numeric_detail::binary64(double(v.integer("CelHeight")) / reference) * factor),
                                  unit, live_dpi}};
            }
            const auto changed =
                document.change_image_size({lengths[0], lengths[1], v.integer("PosType"), {}}, true, stop);
            return {changed.geometry_changed ? 1219 : 2, 0, false, {}};
        }
        if (k == 27) {
            const Values v{item.parameters};
            const double dpi = v.real("CelResolution");
            const ImageResolutionRequest request{{double(v.integer("CelWidth")), 0, dpi},
                                                 {double(v.integer("CelHeight")), 0, dpi},
                                                 dpi,
                                                 v.integer("ViewWidth"),
                                                 v.integer("ViewHeight"),
                                                 false};
            document.change_image_resolution(request, true, stop);
            return {1219, 0, false, {}};
        }
        if (k == 33) {
            const Values v{item.parameters};
            const double dpi = v.real("BlankRezo");
            if (!std::isfinite(dpi) || dpi <= 0)
                throw std::invalid_argument("Batch blank reference DPI must be positive");
            const int unit = v.integer("BlankUnit");
            std::array<Length, 4> margins;
            std::size_t i{};
            for (const auto name : {"BlankLeft", "BlankTop", "BlankRight", "BlankBottom"})
                margins[i++] = {numeric_detail::binary64(v.real(name) * .01), unit == -2 ? 0 : unit, dpi};
            document.change_batch_blank_size(margins, stop);
            return {1219, 0, false, {}};
        }
        if (k == 35) {
            BatchOperationResult result;
            const auto show = Values{item.parameters}.integer("ShowLayer");
            for (std::size_t l = 0; l < document.data.layers.size(); ++l)
                if (matches(item.common, document.data.layers[l].family)) {
                    document.set_batch_layer_visibility(l, show);
                    result.status = 1219;
                }
            return result;
        }
        throw std::invalid_argument("Batch operation worker is not connected");
    } catch (const std::exception& e) {
        return {2, 0, stop.stop_requested(), stop.stop_requested() ? std::string{} : e.what()};
    }
}
}  // namespace retas
