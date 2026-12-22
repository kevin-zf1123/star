#include "retas/batch_operation.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace retas {
namespace {
using Lookup = std::function<std::optional<Bytes>(std::string_view, std::size_t)>;
constexpr std::size_t row_limit = INT32_MAX;
void integer(PrefArchive& p, std::string_view name, std::int32_t value) {
    p.push_back({ascii(name), pref_i32_payload(value)});
}
void real(PrefArchive& p, std::string_view name, double value) {
    p.push_back({ascii(name), pref_f64_payload(value)});
}
void color(PrefArchive& p, std::string_view name, std::uint64_t value) {
    p.push_back({ascii(name), pref_u64_payload(value)});
}
void rule(BatchItemCommon& c, std::uint32_t family, bool checked) {
    const auto at = std::ranges::find(consecutive_fill_families, family);
    if (at == consecutive_fill_families.end())
        throw std::logic_error("Unknown Batch material family");
    c.layers[std::size_t(at - consecutive_fill_families.begin())] = {1, checked ? 1 : 0};
}
bool inherits(std::int32_t kind) {
    return !batch_operation_global_key(kind).empty();
}
std::int32_t get(const PrefArchive& p, std::string_view key, std::int32_t fallback) {
    const auto r = lookup_preference_record(p, ascii(key), 4);
    return r.status == PrefLookupStatus::Found ? read_pref_i32(r.payload) : fallback;
}
std::size_t rows(std::int32_t n) {
    if (n <= 0)
        return 0;
    if (std::size_t(n) > row_limit)
        throw std::length_error("Batch column count overflow");
    return std::size_t(n);
}
void columns(PrefArchive& p, std::int32_t kind, std::int32_t count, const Lookup* source = nullptr) {
    integer(p, "ListSize", count);
    for (std::size_t r = 0; r < rows(count); ++r) {
        const auto suffix = "-" + std::to_string(r);
        if (kind == 22) {
            color(p, "ColorSrc" + suffix, ~std::uint64_t{});
            color(p, "ColorDst" + suffix, ~std::uint64_t{});
            integer(p, "Done" + suffix, 0);
        } else if (kind == 25) {
            color(p, "Color" + suffix, ~std::uint64_t{});
            integer(p, "Done" + suffix, 0);
        } else {
            // Native failed ColorNum getters consume an uninitialized pointer
            // temporary. Reject that state before it can control a color loop.
            std::int32_t n{};
            if (source) {
                const auto value = (*source)("ColorNum" + suffix, 4);
                if (!value)
                    throw std::invalid_argument("Batch AirBrush requires explicit ColorNum per row");
                n = read_pref_i32(*value);
            }
            if (n < 0 || n > 5)
                throw std::invalid_argument("Batch AirBrush ColorNum must be0..5");
            integer(p, "ColorNum" + suffix, n);
            real(p, "EffectSizeMm" + suffix, 1);
            integer(p, "EffectSizePx" + suffix, 10);
            integer(p, "Done" + suffix, 0);
            for (std::int32_t c = 0; c < n; ++c)
                color(p, "Color" + suffix + "-" + std::to_string(c), 0);
        }
    }
}
PrefArchive parameters(std::int32_t k, std::int32_t count = 7, const Lookup* source = nullptr) {
    PrefArchive p;
    switch (k) {
    case 3:
        integer(p, "Contrast", 0);
        integer(p, "Brightness", 0);
        break;
    case 5:
        integer(p, "Interpolation", 0);
        for (int c = 1; c <= 4; ++c) {
            const auto channel = std::to_string(c);
            integer(p, "CtrlCount" + channel, 2);
            for (int i = 1; i <= 32; ++i) {
                auto point = pref_i32_payload(i == 2 ? 255 : 0);
                const auto y = point;
                point.insert(point.end(), y.begin(), y.end());
                p.push_back({ascii("Ctrl" + channel + std::to_string(i)), std::move(point)});
            }
        }
        break;
    case 6:
        for (int c = 1; c <= 4; ++c) {
            const auto n = std::to_string(c);
            integer(p, "High" + n, 255);
            integer(p, "Low" + n, 0);
            integer(p, "OutHigh" + n, 255);
            integer(p, "OutLow" + n, 0);
            real(p, "Gamma" + n, 1);
        }
        break;
    case 15:
        integer(p, "BatchUnSharpMaskRange", 3);
        integer(p, "BatchUnSharpMaskContain", 3);
        integer(p, "BatchrUnSharpMaskStrong", 50);
        break;
    case 16:
        real(p, "BlurGaussValueMM", 2);
        integer(p, "BlurGaussValuePX", 4);
        break;
    case 17:
        real(p, "Hue", 0);
        real(p, "Saturation", 0);
        real(p, "Brightness", 0);
        break;
    case 18:
        real(p, "ColorBalanceBatchRed", 0);
        real(p, "ColorBalanceBatchGreen", 0);
        real(p, "ColorBalanceBatchBlue", 0);
        integer(p, "ColorBalanceBatchKeepFlag", 0);
        break;
    case 19:
        integer(p, "Type", 0);
        real(p, "AddMm", .1);
        integer(p, "AddPx", 1);
        real(p, "SubMm", .1);
        integer(p, "SubPx", 1);
        real(p, "Mult", 1.2);
        real(p, "Div", .8);
        real(p, "ConstMm", .5);
        integer(p, "ConstPx", 5);
        break;
    case 20:
        integer(p, "SmoothLevel", 5);
        integer(p, "SmoothCorner", 0);
        break;
    case 21:
        integer(p, "DustType", 0);
        real(p, "DustSizeMm", .5);
        integer(p, "DustSizePx", 5);
        break;
    case 22:
    case 24:
    case 25:
        integer(p, "AddColumns", 1);
        integer(p, "DelColumns", 1);
        columns(p, k, count, source);
        if (k == 24)
            integer(p, "UseMm", 0);
        if (k == 25) {
            color(p, "SpecifyColor", ~std::uint64_t{});
            integer(p, "fSpecifyColor", 0);
            integer(p, "PlaneType", 0);
            integer(p, "OtherColor", 0);
        }
        break;
    case 26:
    case 27:
        integer(p, "CelWidth", 720);
        integer(p, "CelHeight", 540);
        real(p, "CelResolution", 144);
        integer(p, "ViewWidth", 720);
        integer(p, "ViewHeight", 540);
        real(p, "ViewResolutiont", 144);
        integer(p, "PosType", 1);
        break;
    case 32:
    case 34:
        integer(p, "LeaveSrc", 0);
        break;
    case 33:
        integer(p, "BlankUnit", 0);
        real(p, "BlankRezo", 144);
        real(p, "BlankLeft", 0);
        real(p, "BlankTop", 0);
        real(p, "BlankRight", 0);
        real(p, "BlankBottom", 0);
        break;
    case 35:
        integer(p, "ShowLayer", 1);
        break;
    default:
        break;
    }
    return p;
}
std::string global_label(std::int32_t k, std::string label) {
    if (k == 17) {
        if (label == "Hue")
            return "FilterHueValue";
        if (label == "Saturation")
            return "FilterSaturationValue";
        return "FilterBrightnessValue";
    }
    if (k == 18) {
        if (label == "ColorBalanceBatchRed")
            return "FilterRedLevel";
        if (label == "ColorBalanceBatchGreen")
            return "FilterGreenLevel";
        if (label == "ColorBalanceBatchBlue")
            return "FilterBlueLevel";
        return "FilterKeepFlag";
    }
    if (k == 15) {
        if (label == "BatchUnSharpMaskRange")
            return "FilterUnSharpMaskRange";
        if (label == "BatchUnSharpMaskContain")
            return "FilterUnSharpMaskContain";
        return "FilterUnSharpMaskStrong";
    }
    return label;
}
Lookup index(std::span<const PrefRecord> raw) {
    // Index first labels once. Lookup must not turn a first width mismatch
    // into a successful later duplicate.
    std::map<std::string, Bytes, std::less<>> fields;
    std::size_t bytes{};
    if (raw.size() > preference_archive_max_records)
        throw std::length_error("Batch parameter record limit");
    for (const auto& r : raw) {
        if (r.label.size() + r.payload.size() > preference_archive_max_bytes - bytes)
            throw std::length_error("Batch parameter byte limit");
        bytes += r.label.size() + r.payload.size();
        fields.try_emplace(std::string(r.label.begin(), r.label.end()), r.payload);
    }
    return [fields = std::move(fields)](std::string_view name, std::size_t width) -> std::optional<Bytes> {
        const auto at = fields.find(name);
        if (at == fields.end() || at->second.size() != width)
            return {};
        return at->second;
    };
}
BatchOperationItem load(std::int32_t k, const Lookup& source, const std::optional<PrefArchive>& inherited) {
    auto item = default_batch_operation(k);
    auto& c = item.common;
    std::size_t loaded_rows{};
    const auto read = [&](std::string_view name, std::int32_t& value) {
        if (const auto p = source(name, 4))
            value = read_pref_i32(*p);
    };
    read("BatchItemSelect", c.selected);
    read("BatchItemFocus", c.focused);
    read("BatchItemShowDialog", c.show_dialog);
    c.show_dialog = c.show_dialog == 1 ? 1 : 0;
    read("BatchItemOwnSetting", c.own_setting);
    for (std::size_t i = 0; i < 18; ++i) {
        const auto n = std::to_string(i + 1);
        read("BatchItemMatLayerSelect" + n, c.layers[i].select);
        read("BatchItemMatLayerCheck" + n, c.layers[i].check);
    }
    read("BatchItemMakeAdjust", c.make_adjust);
    if (!c.own_setting && inherits(k)) {
        item.global_settings_resolved = inherited.has_value();
        if (inherited) {
            const auto values = index(*inherited);
            for (auto& r : item.parameters)
                if (auto p = values(std::string(r.label.begin(), r.label.end()), r.payload.size()))
                    r.payload = std::move(*p);
        }
        return item;
    }
    if (k == 22 || k == 24 || k == 25) {
        std::int32_t count = 0;
        const auto p = source("ListSize", 4);
        if (k == 24 && !p)
            throw std::invalid_argument("Batch AirBrush requires explicit ListSize");
        if (p)
            count = read_pref_i32(*p);
        loaded_rows = rows(count);
        if (k == 24 && count < 0)
            throw std::invalid_argument("Negative Batch AirBrush count");
        count = k == 22 ? std::max(count, 7) : std::max(count, 0);
        item.parameters = parameters(k, count, k == 24 ? &source : nullptr);
    }
    for (auto& r : item.parameters) {
        const auto name = std::string(r.label.begin(), r.label.end());
        const auto p = source(name, r.payload.size());
        // These native readers use failed-output temporaries, not fields.
        const auto dash = name.find('-');
        bool new_column = false;
        if ((k == 22 || k == 24 || k == 25) && dash != std::string::npos) {
            const auto end = name.find('-', dash + 1);
            const auto row = std::stoul(name.substr(dash + 1, end - dash - 1));
            if (k == 22 && row >= loaded_rows)
                continue;
            new_column = row >= 7;
        }
        const bool required = new_column || ((k == 26 || k == 27) && (name == "CelWidth" || name == "CelHeight")) ||
                              (k == 33 && name != "BlankUnit" && name != "BlankRezo");
        if (required && !p)
            throw std::invalid_argument("Batch geometry requires explicit " + name);
        // ColorReplace appends default rows to a short loaded list.
        if (p && name != "ListSize")
            r.payload = *p;
    }
    return item;
}
void common_records(PrefArchive& p, const BatchItemCommon& c) {
    integer(p, "BatchItemSelect", c.selected);
    integer(p, "BatchItemFocus", c.focused);
    integer(p, "BatchItemShowDialog", c.show_dialog);
    integer(p, "BatchItemOwnSetting", c.own_setting);
    for (std::size_t i = 0; i < 18; ++i) {
        const auto n = std::to_string(i + 1);
        integer(p, "BatchItemMatLayerSelect" + n, c.layers[i].select);
        integer(p, "BatchItemMatLayerCheck" + n, c.layers[i].check);
    }
    integer(p, "BatchItemMakeAdjust", c.make_adjust);
}
}  // namespace
bool batch_operation_kind(std::int32_t k) noexcept {
    return k >= 3 && k <= 35 && k != 12 && k != 13 && k != 14 && k != 23;
}
std::string_view batch_operation_name(std::int32_t k) {
    static constexpr std::string_view names[]{"",
                                              "Input",
                                              "Output",
                                              "Contrast",
                                              "AutoContrast",
                                              "ToneCurve",
                                              "Level",
                                              "BlurSoft",
                                              "BlurHard",
                                              "SharpSoft",
                                              "SharpHard",
                                              "Invert",
                                              "",
                                              "",
                                              "",
                                              "Unsharp",
                                              "Gaussian",
                                              "HSV",
                                              "ColorBalance",
                                              "LineVolume",
                                              "LineSmooth",
                                              "Dust",
                                              "ColorReplace",
                                              "ConsecutiveFill",
                                              "AirBrush",
                                              "Split",
                                              "ChangeSize",
                                              "ChangeResolution",
                                              "MirrorH",
                                              "MirrorV",
                                              "RotateLeft",
                                              "RotateRight",
                                              "ConvertLayerToPaint",
                                              "ChangeBlankSize",
                                              "ConvertLayerToRasterNormal",
                                              "LayerVisibility"};
    if (k < 1 || k > 35 || names[k].empty())
        throw std::invalid_argument("Invalid Batch factory kind");
    return names[k];
}
std::string_view batch_operation_global_key(std::int32_t k) noexcept {
    switch (k) {
    case 3:
        return "Filter\\Contrast";
    case 5:
        return "Filter\\ToneCurve";
    case 6:
        return "Filter\\Level";
    case 15:
        return "Filter\\FilterUnSharpMask";
    case 16:
        return "Filter\\BlurGauss";
    case 17:
        return "Filter\\FilterHue";
    case 18:
        return "Filter\\FilterColorBalance";
    case 21:
        return "Filter\\Dust";
    default:
        return {};
    }
}
BatchOperationItem default_batch_operation(std::int32_t k) {
    if (!batch_operation_kind(k))
        throw std::invalid_argument("Invalid Batch operation kind");
    BatchOperationItem item;
    item.parameters = parameters(k);
    auto& c = item.common;
    if (k <= 18) {
        const bool all = k == 5 || k >= 15;
        for (const auto f : {0x10000100u, 0x11000800u, 0x11001000u, 0x18004000u})
            rule(c, f, all || f == 0x10000100u);
    } else if (k == 19) {
        for (const auto f : {0x10000100u, 0x18004000u, 0x11000800u, 0x21200000u, 0x10008000u})
            rule(c, f, f == 0x11000800u || f == 0x21200000u);
    } else if (k == 20) {
        rule(c, 0x22100000u, true);
        rule(c, 0x24400000u, false);
    } else if (k == 21) {
        for (const auto f : {0x10000100u, 0x11000800u, 0x11001000u, 0x18004000u, 0x10008000u})
            rule(c, f, f != 0x18004000u && f != 0x10008000u);
    } else if (k == 22 || k == 24 || k == 25) {
        for (const auto f : {0x10000100u, 0x11000800u, 0x11001000u, 0x21200000u})
            rule(c, f, f != 0x10000100u);
    } else if (k == 32)
        rule(c, 0x10000100u, true);
    else if (k == 34)
        rule(c, 0x11000800u, true);
    else if (k == 35) {
        for (const auto f : {0x11000800u, 0x11001000u, 0x21200000u, 0x40000200u, 0x10000100u, 0x18004000u, 0x10008000u,
                             0x10000400u, 0x10040000u, 0x40000800u, 0x48040800u, 0x40001000u, 0x40020000u})
            rule(c, f, f == 0x18004000u || f == 0x10040000u);
    }
    return item;
}
BatchOperationItem load_batch_operation_preferences(std::int32_t k, std::span<const PrefRecord> records,
                                                    const std::optional<PrefArchive>& inherited) {
    return load(k, index(records), inherited);
}
BatchOperationItem load_batch_operation_preferences(std::int32_t k, NativePreferenceHost& host, std::uint64_t& work,
                                                    const std::optional<PrefArchive>& inherited) {
    return load(
        k,
        [&](std::string_view name, std::size_t width) -> std::optional<Bytes> {
            const auto r = host.lookup(ascii(name), width, work);
            if (r.status != PrefLookupStatus::Found)
                return {};
            return Bytes(r.payload.begin(), r.payload.end());
        },
        inherited);
}
PrefArchive load_batch_operation_global_preferences(std::int32_t k, NativePreferenceHost& host, std::uint64_t& work) {
    if (!inherits(k))
        return {};
    auto p = parameters(k);
    for (auto& r : p) {
        const auto key = global_label(k, std::string(r.label.begin(), r.label.end()));
        const auto value = host.lookup(ascii(key), r.payload.size(), work);
        if (value.status == PrefLookupStatus::Found)
            r.payload.assign(value.payload.begin(), value.payload.end());
    }
    return p;
}
std::size_t batch_operation_storage(std::int32_t k, const BatchOperationItem& item) {
    if (!batch_operation_kind(k))
        throw std::invalid_argument("Invalid Batch operation kind");
    // AirBrush's dynamic color records need its own count-bearing schema.
    PrefArchive schema;
    if (k == 24) {
        const auto source = index(item.parameters);
        schema = parameters(k, get(item.parameters, "ListSize", 7), &source);
    } else
        schema = parameters(k, get(item.parameters, "ListSize", 7));
    if (schema.size() != item.parameters.size())
        throw std::invalid_argument("Batch parameters do not match native schema");
    std::size_t bytes = sizeof(item);
    for (std::size_t i = 0; i < schema.size(); ++i) {
        const auto& r = item.parameters[i];
        if (r.label != schema[i].label || r.payload.size() != schema[i].payload.size())
            throw std::invalid_argument("Batch parameter order/name/width mismatch");
        const auto n = sizeof(PrefRecord) + r.label.size() + r.payload.size();
        if (n > preference_archive_max_bytes - bytes)
            throw std::length_error("Batch parameters size overflow");
        bytes += n;
    }
    return bytes;
}
PrefArchive store_batch_operation_preferences(std::int32_t k, const BatchOperationItem& item,
                                              std::span<const PrefRecord> old, bool native_object) {
    batch_operation_storage(k, item);
    PrefArchive p;
    common_records(p, item.common);
    if (item.common.own_setting || !inherits(k)) {
        auto values = item.parameters;
        if (native_object && k == 33) {
            const auto read = [&](std::string_view key) {
                const auto r = lookup_preference_record(values, ascii(key), 8);
                return read_pref_f64(r.payload);
            };
            const double dpi = read("BlankRezo");
            if (!std::isfinite(dpi) || dpi <= 0)
                throw std::invalid_argument("Native Batch blank writer requires positive reference DPI");
            int unit = get(values, "BlankUnit", 0);
            if (unit == -2) {
                unit = 0;
                for (auto& r : values)
                    if (r.label == ascii("BlankUnit"))
                        r.payload = pref_i32_payload(0);
            }
            for (auto& r : values)
                if (r.label == ascii("BlankLeft") || r.label == ascii("BlankTop") || r.label == ascii("BlankRight") ||
                    r.label == ascii("BlankBottom")) {
                    const auto value = numeric_detail::binary64(read_pref_f64(r.payload) * .01);
                    if (unit == 0) {
                        const auto pixel = legacy_rt_double_to_int(
                            numeric_detail::binary64(numeric_detail::binary64(value / dpi) * dpi));
                        if (!pixel)
                            throw std::invalid_argument("Native Batch blank margin exceeds numeric domain");
                        r.payload = pref_f64_payload(double(*pixel) * 100);
                    } else
                        r.payload = pref_f64_payload(unit < 0 || unit > 6 ? 0 : numeric_detail::binary64(value * 100));
                }
        }
        p.insert(p.end(), values.begin(), values.end());
    }
    return merge_preference_archives(p, old, PrefMergeMode::PreserveUnshadowed);
}
}  // namespace retas
