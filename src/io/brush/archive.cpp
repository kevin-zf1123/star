#include "../../tools/brush/tip_cache.hpp"
#include "../../tools/brush/reference.hpp"
#include "../../tools/brush/plot.hpp"
#include "../../tools/brush/vector_ink.hpp"
#include "../cel/layer_style.hpp"
#include "library_data.hpp"
#include "sut_write.hpp"
#include "retas/studio/process.hpp"
#include "../../tools/brush/path_order.hpp"
#include "retas/brush/archive.hpp"
#include <nlohmann/json.hpp>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace retas::brush {
namespace {
using J = nlohmann::ordered_json;
using Blob = std::vector<std::uint8_t>;
constexpr const char* channels[]{"size", "flow",       "opacity", "thickness", "interval",
                                 "ink",  "inkDensity", "texture", "blur",      "secondary",
                                 "hue",  "saturation", "value",   "particle",  "particleCount"};
static_assert(std::size(channels) == std::size_t(Channel::Count));
void require(bool ok) {
    if (!ok)
        throw std::invalid_argument("Invalid Studio brush archive");
}
J binary(const Bytes& data) {
    return J::binary(Blob(data.begin(), data.end()));
}
Blob compress_plane(const Blob& pixels, const Blob& packed) {
    if (!packed.empty())
        return packed;
    require(pixels.size() <= std::numeric_limits<uInt>::max());
    uLongf size = compressBound(static_cast<uLong>(pixels.size()));
    require(size >= pixels.size());
    Blob encoded(size);
    require(compress2(encoded.data(), &size, pixels.data(), static_cast<uLong>(pixels.size()), Z_DEFAULT_COMPRESSION) ==
            Z_OK);
    encoded.resize(size);
    return encoded;
}
Blob read_plane(const Blob& data, std::size_t count) {
    Blob result_pixels;
    require(data.size() <= std::numeric_limits<uInt>::max());
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(data.data());
    stream.avail_in = uInt(data.size());
    require(inflateInit(&stream) == Z_OK);
    struct End {
        z_stream& s;
        ~End() { inflateEnd(&s); }
    } end{stream};
    // Grow from actual decoded bytes. A bogus width and height must not
    // trigger an allocation based solely on values in an imported file.
    std::array<Bytef, 65536> block;
    int result = Z_OK;
    while (result == Z_OK) {
        stream.next_out = block.data();
        stream.avail_out = uInt(block.size());
        result = inflate(&stream, Z_NO_FLUSH);
        const auto n = block.size() - stream.avail_out;
        require(n <= count - result_pixels.size());
        result_pixels.insert(result_pixels.end(), block.begin(), block.begin() + n);
    }
    require(result == Z_STREAM_END && stream.avail_in == 0 && result_pixels.size() == count);
    return result_pixels;
}
std::shared_ptr<Mask> unpack(const J& item, bool color) {
    auto mask = std::make_shared<Mask>();
    for (auto name : {"width", "height"}) {
        const auto& value = item.at(name);
        require(value.is_number_integer() && value > 0 && value <= INT_MAX);
    }
    mask->width = item.at("width").get<int>();
    mask->height = item.at("height").get<int>();
    const auto count = std::size_t(mask->width) * mask->height;
    if (auto saved = item.find("material"); saved != item.end()) {
        auto package = std::make_shared<MaterialFile>();
        package->path = saved->at("path").get<std::string>();
        package->catalog = saved->at("catalog").get<std::string>();
        package->uuid = saved->value("uuid", "");
        package->folder = saved->value("folder", 0);
        package->legacy = saved->value("legacy", 0);
        const auto& contents = saved->at("data").get_binary();
        require(!contents.empty() && !package->path.empty() && package->path.size() <= 8192 &&
                package->path.find('\0') == std::string::npos);
        package->data.assign(contents.begin(), contents.end());
        mask->material = std::move(package);
    }
    mask->compressed = item.at("pixels").get_binary();
    mask->pixels = read_plane(mask->compressed, count);
    if (item.contains("tones") || item.contains("channels")) {
        const auto& n = item.at("channels");
        require(color && n.is_number_integer() && (n == 1 || n == 3));
        const auto channels = n.get<unsigned>();
        require(count <= mask->tones.max_size() / channels);
        mask->compressed_tones = item.at("tones").get_binary();
        mask->tones = read_plane(mask->compressed_tones, count * channels);
    }
    return mask;
}
struct Assets {
    std::vector<std::shared_ptr<Mask>> decoded;
    std::vector<Image> data;
    std::map<const Mask*, std::size_t> indices;
    std::size_t add(const Image& img) {
        require(bool(img));
        auto [it, added] = indices.emplace(img.get(), data.size());
        if (added)
            data.push_back(img);
        return it->second;
    }
    Image get(const J& id, bool sampled = true) const {
        require(id.is_number_unsigned());
        auto& image = decoded.at(id.get<std::size_t>());
        if (sampled && !image->levels)
            image->levels = std::make_shared<const MaskLevels>(*image);
        return image;
    }
    void load(const J& entries, bool color) {
        require(entries.is_array());
        for (auto& entry : entries)
            decoded.push_back(unpack(entry, color));
    }
    bool colored() const {
        return std::ranges::any_of(data, [](const auto& i) { return !i->tones.empty(); });
    }
    J encode(bool portable = false) const {
        J list = J::array();
        for (auto& img : data) {
            J item = {{"width", img->width},
                      {"height", img->height},
                      {"pixels", J::binary(compress_plane(img->pixels, img->compressed))}};
            if (auto channels = img->color_channels()) {
                item["channels"] = channels;
                item["tones"] = J::binary(compress_plane(img->tones, img->compressed_tones));
            }
            if (portable && img->material) {
                const auto& file = *img->material;
                item["material"] = {{"path", file.path},     {"catalog", file.catalog}, {"uuid", file.uuid},
                                    {"folder", file.folder}, {"legacy", file.legacy},   {"data", binary(file.data)}};
            }
            list.push_back(std::move(item));
        }
        return list;
    }
};
// The import utility preserves the source's percentage units. Locally saved
// brush styles use normalized doubles to avoid losing bits on repeated edits.
template <class S, class F> void fields(S& s, F field) {
    field("size", s.size);
    field("unit", s.unit);
    field("opacity", s.opacity, true);
    field("flow", s.flow, true);
    field("hardness", s.hardness, true);
    field("thickness", s.thickness, true);
    field("interval", s.interval, true);
    field("spacing", s.spacing);
    field("aa", s.aa);
    field("quality", s.quality);
    field("stabilization", s.stabilization);
    field("stabilizeBySpeed", s.stabilize_by_speed);
    field("adaptiveWindow", s.adaptive_window);
    field("adjustVelocity", s.adjust_velocity);
    field("flick", s.flick);
    field("snap", s.snap);
    field("vectorMagnet", s.vector_magnet);
    field("magnetPower", s.magnet_power, true);
    field("vectorErase", s.vector_erase);
    field("vectorEraseMode", s.erase_mode);
    field("intersectAll", s.erase_intersections_all);
    field("eraseAll", s.erase_all);
    field("eraseScope", s.erase_scope);
    field("limitReference", s.limit_reference);
    field("referenceCenter", s.reference_center);
    field("referenceTolerance", s.reference_tolerance, true);
    field("expandReference", s.expand_reference);
    field("referenceGrowth", s.reference_growth);
    field("referenceUnit", s.reference_unit);
    field("referenceMethod", s.reference_method);
    field("fixedSize", s.fixed_size);
    field("minimumPixel", s.minimum_pixel);
    field("adjustFlow", s.adjust_flow);
    field("vertical", s.vertical);
    field("angle", s.angle);
    field("rotationRandom", s.rotation_random, true);
    field("rotationSource", s.rotation_source);
    field("patternOrder", s.pattern_order);
    field("mirrorX", s.mirror_x);
    field("mirrorY", s.mirror_y);
    field("tipColor", s.tip_color);
    field("missingTip", s.missing_tip);
    field("sourceBlend", s.source_blend);
    field("darkenOverlap", s.darken_overlap);
    field("continuous", s.continuous);
    field("ribbon", s.ribbon);
    field("mix", s.mix);
    field("ink", s.ink, true);
    field("inkDensity", s.ink_density, true);
    field("extension", s.extension, true);
    field("blur", s.blur);
    field("waterMode", s.water_mode);
    field("colorMix", s.color_mix);
    field("luminance", s.luminance);
    field("blurFixed", s.blur_fixed);
    field("blurQuality", s.blur_quality);
    field("blurUnit", s.blur_unit);
    field("varyColor", s.vary_color);
    field("varyStroke", s.vary_stroke);
    field("colorTarget", s.color_target);
    field("hue", s.hue);
    field("saturation", s.saturation, true);
    field("value", s.value, true);
    field("secondary", s.secondary, true);
    field("strokeHue", s.stroke_hue);
    field("strokeSaturation", s.stroke_saturation, true);
    field("strokeValue", s.stroke_value, true);
    field("strokeSecondary", s.stroke_secondary, true);
    field("spray", s.spray);
    field("particleSync", s.particle_sync);
    field("particleSize", s.particle_size);
    field("particleUnit", s.particle_unit);
    field("particles", s.particles);
    field("particleDirection", s.particle_direction);
    field("particleRandom", s.particle_random, true);
    field("particleRotation", s.particle_rotation);
    field("bias", s.bias, true);
    field("fixedParticles", s.fixed_particles);
    field("dualEnabled", s.dual_enabled);
    field("dualMode", s.dual_mode);
    field("dualRGB", s.dual_rgb);
    field("dualLink", s.dual_link);
    field("linkSize", s.link_size);
    field("linkUnit", s.link_unit);
    field("edge", s.edge);
    field("edgeAfter", s.edge_after);
    field("edgeMode", s.edge_mode);
    field("edgeRadius", s.edge_radius);
    field("edgeUnit", s.edge_unit);
    field("edgeAlpha", s.edge_opacity, true);
    field("edgeDarkness", s.edge_darkness, true);
    field("edgeStrength", s.edge_strength, true);
    field("vividness", s.vividness, true);
    field("edgeBlur", s.edge_blur);
    field("edgeBlurUnit", s.edge_blur_unit);
    field("textureMode", s.texture_mode);
    field("textureScale", s.texture_scale, true);
    field("textureAngle", s.texture_angle);
    field("textureStrength", s.texture_strength, true);
    field("textureBrightness", s.texture_brightness, true);
    field("textureContrast", s.texture_contrast, true);
    field("textureEach", s.texture_each);
    field("textureReverse", s.texture_reverse);
    field("textureStress", s.texture_stress);
    field("start", s.start);
    field("end", s.end);
    field("taperSpeed", s.taper_speed);
    field("taperType", s.taper_type);
    field("startLength", s.start_length);
    field("endLength", s.end_length);
    field("startUnit", s.start_unit);
    field("endUnit", s.end_unit);
    field("startRatio", s.start_ratio, true);
    field("endRatio", s.end_ratio, true);
    field("sharpen", s.sharpen);
    field("correct", s.correct);
    field("correction", s.correction);
    field("correctBySpeed", s.correct_speed);
    field("correctByView", s.correct_view);
    field("correctBezier", s.correct_bezier);
}
std::shared_ptr<const Style> decode_style(const J& config, const Assets& assets, const Style* material = nullptr) {
    require(config.is_object() && config.contains("size"));
    auto style = std::make_shared<Style>();
    if (material) {
        style->tips = material->tips;
        style->parked_tips = material->parked_tips;
        style->paper = material->paper;
        style->dual = material->dual;
    }
    const bool normalized = config.value("normalized", false);
    auto percentage = [&](double x) { return normalized ? x : x / 100.; };
    fields(*style, [&](const char* name, auto& target, bool percent = false) {
        auto it = config.find(name);
        if (it == config.end())
            return;
        using T = std::remove_reference_t<decltype(target)>;
        if constexpr (std::is_same_v<T, bool>) {
            require(it->is_boolean() || it->is_number_integer());
            target = it->is_boolean() ? it->get<bool>() : it->get<int>() != 0;
        } else if constexpr (std::is_same_v<T, studio::EraseScope>) {
            require(it->is_number_integer() && *it >= 0 && *it <= unsigned(studio::EraseScope::All));
            target = studio::EraseScope(it->get<unsigned>());
        } else if constexpr (std::is_integral_v<T>) {
            if (it->is_boolean() && (std::string_view(name) == "mirrorX" || std::string_view(name) == "mirrorY")) {
                target = it->get<bool>() ? 1 : 0;
                return;
            }
            require(it->is_number_integer() && it->get<double>() >= double(std::numeric_limits<T>::min()) &&
                    it->get<double>() <= double(std::numeric_limits<T>::max()));
            target = it->get<T>();
        } else
            target = percent ? percentage(it->get<double>()) : it->get<double>();
    });
    style->blend = Composite(config.value("blend", 0u));
    if (config.contains("tips"))
        for (auto& index : config.at("tips"))
            style->tips.push_back(assets.get(index));
    if (config.value("roundTip", false))
        style->pattern_enabled(false);
    if (config.contains("paper") && !config.at("paper").empty())
        style->paper = assets.get(config.at("paper").at(0));
    if (auto it = config.find("dual"); it != config.end()) {
        require(!it->contains("dual"));
        style->dual = decode_style(*it, assets);
    }
    if (!style->link_size && (style->dual_link || style->particle_sync)) {
        style->link_size = style->size;
        style->link_unit = style->unit;
    }
    if (auto it = config.find("particlesXY"); it != config.end()) {
        require(it->is_array());
        for (auto& point : *it) {
            require(point.is_array() && point.size() == 2);
            style->points.push_back({point.at(0).get<double>(), point.at(1).get<double>()});
        }
    }
    if (auto it = config.find("taper"); it != config.end())
        for (auto& [id, v] : it->items())
            style->taper[std::stoi(id)] = percentage(v.get<double>());
    if (auto it = config.find("dynamics"); it != config.end()) {
        for (std::size_t i = 0; i < std::size(channels); ++i) {
            auto where = it->find(channels[i]);
            if (where == it->end())
                continue;
            style->dynamics[i] = library_data::decode_dynamics(*where, normalized);
        }
    }
    style->validate();
    return style;
}
J encode_style(const Style& s, Assets& assets) {
    s.validate();
    J out = {{"normalized", true}, {"blend", unsigned(s.blend)}};
    fields(s, [&](const char* key, const auto& value, bool = false) { out[key] = value; });
    for (auto& tip : s.tip_list())
        out["tips"].push_back(assets.add(tip));
    if (!s.parked_tips.empty())
        out["roundTip"] = true;
    if (s.paper)
        out["paper"] = J::array({assets.add(s.paper)});
    if (s.dual)
        out["dual"] = encode_style(*s.dual, assets);
    for (auto p : s.points)
        out["particlesXY"].push_back(J::array({p.x, p.y}));
    for (auto [id, value] : s.taper)
        out["taper"][std::to_string(id)] = value;
    for (std::size_t i = 0; i < std::size(channels); ++i) {
        out["dynamics"][channels[i]] = library_data::encode_dynamics(s.dynamics[i]);
    }
    return out;
}
J points(const std::vector<Sample>& samples) {
    J result = J::array();
    for (const auto& q : samples) {
        result.push_back(J::array({q.x, q.y, q.pressure, q.tilt_x, q.tilt_y, q.rotation, q.time_ns, q.width}));
        if (q.pulses || q.velocity >= 0)
            result.back().push_back(q.pulses);
        if (q.velocity >= 0)
            result.back().push_back(q.velocity);
    }
    return result;
}
std::vector<Sample> samples(const J& values, unsigned edition, std::optional<std::size_t> budget = {}) {
    require(values.is_array() && !values.empty());
    std::vector<Sample> result;
    for (const auto& q : values) {
        require(q.is_array() && (q.size() == 8 || (q.size() == 9 && edition >= 5) || (q.size() == 10 && edition >= 6)));
        Sample s{q.at(0).get<double>(), q.at(1).get<double>(), q.at(2).get<double>(),        q.at(3).get<double>(),
                 q.at(4).get<double>(), q.at(5).get<double>(), q.at(6).get<std::uint64_t>(), q.at(7).get<double>()};
        if (q.size() == 10) {
            require(q[9].is_number());
            s.velocity = q[9].get<double>();
            require(s.velocity >= 0 && s.velocity <= 1);
        }
        if (q.size() >= 9) {
            require(q.at(8).is_number_unsigned());
            const auto n = q.at(8).get<std::uint64_t>();
            require(n <= UINT32_MAX && n <= budget.value_or(1));
            if (budget)
                *budget -= std::size_t(n);
            s.pulses = std::uint32_t(n);
        }
        require(std::isfinite(s.x) && std::isfinite(s.y) && s.pressure >= 0 && s.pressure <= 1 &&
                std::isfinite(s.tilt_x) && std::isfinite(s.tilt_y) && std::isfinite(s.rotation) &&
                std::isfinite(s.width) && s.width >= 0);
        result.push_back(s);
    }
    return result;
}
// Read coordinates and widths exclusively from the DGA. A moved point or
// reused LC slot in another editor must never revive an old brush texture.
J binding(const NativeStroke& g) {
    J spans = J::array();
    for (auto& s : g.spans) {
        J width = J::array();
        for (auto& w : s.width)
            width.push_back(J::array({w.parameter_bits, w.scale_bits}));
        spans.push_back(J::array(
            {s.x0, s.y0, s.control_x, s.control_y, s.x1, s.y1, s.linear, s.fixed_width, s.selector, std::move(width)}));
    }
    return J::array({g.line, g.half_width_bits, g.color, std::move(spans)});
}
}  // namespace
Library read_library(const std::filesystem::path& file) {
    return read_overrides(file, {});
}
Dynamics library_data::decode_dynamics(const J& input, bool normalized) {
    Dynamics target;
    auto percentage = [&](double x) { return normalized ? x : x / 100.; };
    target.flags = input.value("flags", 0u);
    target.minimum = percentage(input.value("minimum", 0.));
    target.random_min = percentage(input.value("randomMin", 0.));
    target.tilt_min = percentage(input.value("tiltMin", 0.));
    target.tilt_max = percentage(input.value("tiltMax", normalized ? 1. : 100.));
    target.speed_min = percentage(input.value("speedMin", 0.));
    auto read = [&](const char* name, Graph& g) {
        if (!input.contains(name))
            return;
        auto& points = input.at(name);
        require(points.is_array());
        for (auto& pair : points) {
            require(pair.is_array() && pair.size() == 2);
            g.points.push_back({pair.at(0).get<double>(), pair.at(1).get<double>()});
        }
    };
    read("pressure", target.pressure);
    read("tilt", target.tilt);
    read("speed", target.speed);
    return target;
}
J library_data::encode_dynamics(const Dynamics& d) {
    J data = {{"flags", d.flags},      {"minimum", d.minimum},      {"tiltMin", d.tilt_min},
              {"tiltMax", d.tilt_max}, {"randomMin", d.random_min}, {"speedMin", d.speed_min}};
    auto put = [&](const char* name, const Graph& g) {
        for (auto p : g.points)
            data[name].push_back(J::array({p.x, p.y}));
    };
    put("pressure", d.pressure);
    put("tilt", d.tilt);
    put("speed", d.speed);
    return data;
}
J library_data::source_parameters(const Style& style) {
    J result = {{"blend", unsigned(style.blend)}};
    fields(style, [&](const char* key, const auto& value, bool percent = false) {
        if constexpr (std::is_floating_point_v<std::remove_cvref_t<decltype(value)>>)
            result[key] = percent ? value * 100. : value;
        else
            result[key] = value;
    });
    return result;
}
std::shared_ptr<const ToolSource> sut::decode_source(std::span<const std::uint8_t> records) {
    auto source = std::make_shared<ToolSource>();
    require(!records.empty() && records.size() <= 64u * 1024 * 1024);
    auto object = J::from_msgpack(records.begin(), records.end());
    require(object.at("node").is_object() && object.at("current").is_object() && object.at("initial").is_object());
    auto read = [&](std::string_view name, auto& result) {
        const auto& row = object.at(std::string(name));
        auto it = row.find("VariantShowParam");
        if (it == row.end() || it->is_null())
            return;
        Reader data(it->get_binary());
        require(data.u32() == 12);
        auto count = data.u32();
        require(data.u32() == 4 && count <= 8192 && count * 4 == data.remaining());
        auto& pins = result.emplace();
        for (unsigned i = 0; i < count; ++i)
            pins.push_back(data.u32());
    };
    read("current", source->visible);
    read("initial", source->initial_visible);
    source->records.assign(records.begin(), records.end());
    return source;
}
J library_data::parameters(const Style& style) {
    Assets assets;
    auto data = encode_style(style, assets);
    for (const auto* field : {"tips", "paper", "dual", "missingTip", "roundTip"})
        data.erase(field);
    return data;
}
std::shared_ptr<const Style> library_data::with_parameters(const Style& material, const J& fields) {
    require(fields.is_object() && fields.value("normalized", false) && !fields.contains("tips") &&
            !fields.contains("paper") && !fields.contains("dual"));
    auto data = fields;
    data["missingTip"] = material.missing_tip;
    return decode_style(data, Assets{}, &material);
}
Library read_overrides(const std::filesystem::path& file, std::span<const Preset> factory) {
    return library_data::decode(J::from_msgpack(read_file(file)), factory);
}
Library library_data::decode(const J& root, std::span<const Preset> factory) {
    require((root.at("version") == 1 || root.at("version") == 2) && root.at("presets").is_array());
    Assets assets;
    assets.load(root.at("assets"), root.at("version") == 2);
    Library result;
    std::set<std::string> unique;
    std::size_t remaining = 32u << 20;
    auto load_tips = [&](const Style& s, const J& cfg) {
        auto it = cfg.find("tipLut");
        if (it != cfg.end() && it->is_binary())
            remaining -= std::min(remaining, plot::unpack_tips(s, it->get_binary(), remaining));
    };
    for (const auto& entry : root.at("presets")) {
        auto id = entry.at("id").get<std::string>(), title = entry.at("title").get<std::string>();
        require(!id.empty() && !title.empty() && unique.insert(id).second);
        const auto& recorded = entry.at("settings");
        auto base = std::ranges::find(factory, id, &Preset::id);
        const bool eraser = entry.value("eraserTool", base != factory.end() && base->eraser_tool);
        auto input = base == factory.end() ? studio::Form::Brush : base->initial_input;
        if (auto i = entry.find("gesture"); i != entry.end()) {
            auto name = i->get<std::string>();
            auto forms = studio::compatible_inputs(*studio::direct_output(studio::Tool::Ink));
            auto it = std::ranges::find_if(forms, [&](auto f) { return studio::input_name(f) == name; });
            require(it != forms.end());
            input = *it;
        }
        auto metadata = [&](Preset& preset) {
            if (auto it = entry.find("native"); it != entry.end())
                preset.source = sut::decode_source(it->get_binary());
            if (auto it = entry.find("initial"); it != entry.end())
                preset.initial_style = decode_style(*it, assets);
            if (auto it = entry.find("nativeSource"); it != entry.end()) {
                // External converters retain the same native rows. Compute
                // round-trip overrides once, before the first local edit.
                require(!preset.source && it->is_object() && it->size() == 3);
                auto raw = J::to_msgpack(*it);
                preset.source = sut::decode_source(raw);
                preset.source = sut::detail::remember_conversion(sut::drawing_tool(preset), 200.);
            }
        };
        if (base == factory.end() || !base->style || !recorded.value("normalized", false)) {
            result.push_back({id, title, decode_style(recorded, assets), eraser, input});
            metadata(result.back());
            auto& loaded = *result.back().style;
            load_tips(loaded, recorded);
            if (loaded.dual && recorded.contains("dual"))
                load_tips(*loaded.dual, recorded.at("dual"));
            continue;
        }
        // The local editor writes every supported field and dynamics channel.
        // Older versions may lack newly exposed properties. Never override
        // explicit false, zero, or empty user settings and never import a
        // material index from a different library's asset table.
        auto config = recorded;
        fields(*base->style, [&](const char* key, const auto& value, bool = false) {
            if (!config.contains(key))
                config[key] = value;
        });
        auto style = std::make_shared<Style>(*decode_style(config, assets));
        for (std::size_t i = 0; i < std::size(channels); ++i)
            if (!config.contains("dynamics") || !config.at("dynamics").contains(channels[i]))
                style->dynamics[i] = base->style->dynamics[i];
        style->validate();
        load_tips(*style, config);
        if (style->dual && config.contains("dual"))
            load_tips(*style->dual, config.at("dual"));
        result.push_back({id, title, std::move(style), eraser, input});
        metadata(result.back());
    }
    return result;
}
J library_data::encode(const Library& entries, bool include_cache) {
    J root = {{"version", 1}, {"presets", J::array()}};
    Assets assets;
    std::set<std::string> unique;
    std::size_t remaining = 32u << 20;
    auto save_tips = [&](const Style& s, J& cfg) {
        auto packed = plot::pack_tips(s, remaining);
        if (packed.empty())
            return;
        remaining -= std::min(remaining, tip_cache_stats(s).bytes);
        cfg["tipLut"] = binary(packed);
    };
    for (auto& p : entries) {
        require(p.style && !p.id.empty() && !p.title.empty() && unique.insert(p.id).second);
        auto settings = encode_style(*p.style, assets);
        if (include_cache) {
            save_tips(*p.style, settings);
            if (p.style->dual)
                save_tips(*p.style->dual, settings["dual"]);
        }
        root["presets"].push_back({{"id", p.id}, {"title", p.title}, {"settings", std::move(settings)}});
        if (p.source)
            root["presets"].back()["native"] = binary(p.source->records);
        if (p.initial_style)
            root["presets"].back()["initial"] = encode_style(*p.initial_style, assets);
        if (p.eraser_tool)
            root["presets"].back()["eraserTool"] = true;
        if (p.initial_input != studio::Form::Brush) {
            require(studio::accepts_input(*studio::direct_output(studio::Tool::Ink), p.initial_input));
            root["presets"].back()["gesture"] = studio::input_name(p.initial_input);
        }
    }
    if (assets.colored())
        root["version"] = 2;
    root["assets"] = assets.encode(true);
    return root;
}
void save_library(const std::filesystem::path& file, const Library& entries) {
    auto root = library_data::encode(entries, true);
    if (!file.parent_path().empty())
        std::filesystem::create_directories(file.parent_path());
    write_file_atomic(file, J::to_msgpack(root));
}
std::filesystem::path ink_path(const std::filesystem::path& file) {
    auto path = file;
    path += ".ink.msgpack";
    return path;
}
Bytes encode_ink(const DocumentData& data, bool include_empty) {
    J root = {{"application", "RETAS Studio Rebuild"}, {"version", 1}, {"styles", J::array()}, {"layers", J::array()}};
    Assets assets;
    bool boundaries = false, point_opacity = false;
    unsigned sampler_version = 0;
    std::map<const Style*, std::size_t> styles;
    for (std::size_t i = 0; i < data.layers.size(); ++i)
        for (std::size_t j = 0; j < data.layers[i].planes.size(); ++j) {
            auto& plane = data.layers[i].planes[j];
            if (!plane.ink || (plane.ink->vector ? !vector_ink::matches(data.layers[i], j, *plane.ink)
                                                 : !plane.raster || !plane.ink->rendered.same_pixels(*plane.raster)))
                continue;
            const auto& ink = *plane.ink;
            J layer = {
                {"layer", i}, {"plane", j}, {"base", binary(encode_offscreen(ink.base))}, {"strokes", J::array()}};
            if (ink.vector) {
                root["version"] = 2;
                layer["vector"] = true;
            }
            for (std::size_t owner = 0; owner < data.layers.size(); ++owner) {
                const auto& l = data.layers[owner];
                if (l.common.runtime_identity != ink.owner)
                    continue;
                for (std::size_t child = 0; child < l.planes.size(); ++child)
                    if (l.planes[child].common.runtime_identity == ink.plane)
                        layer["boundTo"] = J::array({owner, child});
            }
            for (auto& stroke : ink.strokes) {
                const auto& line = *stroke;
                auto [it, added] = styles.emplace(line.style.get(), styles.size());
                if (added)
                    root["styles"].push_back(encode_style(*line.style, assets));
                const auto& c = line.color;
                J item = {{"style", it->second},
                          {"name", line.name},
                          {"seed", line.seed},
                          {"diameter", line.diameter},
                          {"color", {c.r, c.g, c.b, c.a}},
                          {"points", J::array()},
                          {"clip", {line.clip.x, line.clip.y, line.clip.width, line.clip.height}}};
                if (line.keep_alpha)
                    item["keepAlpha"] = true;
                if (auto sampler = effective_sampler(line); sampler != Sampler::Legacy) {
                    require(sampler == Sampler::FixedPoint || sampler == Sampler::Material);
                    item["sampler"] = sampler == Sampler::FixedPoint ? 1 : 2;
                    if (sampler == Sampler::Material) {
                        const auto& b = line.secondary;
                        item["secondary"] = {b.r, b.g, b.b, b.a};
                    }
                    sampler_version = std::max(sampler_version, sampler == Sampler::Material ? 4u : 3u);
                }
                const auto& style = *line.style;
                if (style.continuous || style.ribbon ||
                    (style.dual && (style.dual->continuous || style.dual->ribbon)) ||
                    std::ranges::any_of(line.samples, [](auto& s) { return s.pulses != 0; }))
                    sampler_version = std::max(sampler_version, 5u);
                if (line.revises() || line.tracks_input() || style.quality || (style.dual && style.dual->quality) ||
                    (line.path &&
                     std::ranges::any_of(line.path->keys, [](const auto& q) { return q.velocity >= 0; })) ||
                    std::ranges::any_of(line.samples, [](const auto& q) { return q.velocity >= 0; })) {
                    if (line.input_zoom > 0) {
                        item["inputZoom"] = line.input_zoom;
                        item["device"] = unsigned(line.device);
                    }
                    sampler_version = 6;
                }
                if (style.colored_tips() || (style.dual && style.dual->colored_tips()))
                    item["fixedInk"] = line.fixed_ink;
                if (line.stencil)
                    item["stencil"] = assets.add(line.stencil);
                if (line.references) {
                    boundaries = true;
                    auto& tiles = item["referenceTiles"] = J::array();
                    for (const auto& [p, image] : line.references->tiles)
                        if (image)
                            tiles.push_back({p.x, p.y, assets.add(image)});
                }
                item["points"] = points(line.samples);
                if (line.path) {
                    if (std::ranges::any_of(line.path->keys, [](const auto& s) { return s.opacity != 1.; })) {
                        auto& alpha = item["pointOpacity"] = J::array();
                        for (const auto& s : line.path->keys) {
                            require(s.opacity >= 0 && s.opacity <= 1);
                            alpha.push_back(s.opacity);
                        }
                        point_opacity = true;
                    }
                    item["binding"] = binding(line.path->geometry);
                    if (!line.path->storage_order && has_reversed_model(line.path->geometry))
                        item["modelOrder"] = true;
                    item["keys"] = points(line.path->keys);
                }
                layer["strokes"].push_back(std::move(item));
            }
            root["layers"].push_back(std::move(layer));
        }
    if (point_opacity)
        root["version"] = 9;
    else if (boundaries)
        root["version"] = 8;
    else if (assets.colored())
        root["version"] = 7;
    else if (sampler_version)
        root["version"] = sampler_version;
    auto appearance = studio::encode_appearance(data);
    if (!appearance.empty())
        root["appearance"] = binary(appearance);
    if (!include_empty && root["layers"].empty() && appearance.empty())
        return {};
    root["assets"] = assets.encode();
    auto encoded = J::to_msgpack(root);
    return {encoded.begin(), encoded.end()};
}
bool attach_ink(DocumentData& data, std::span<const std::uint8_t> bytes) {
    if (bytes.empty())
        return false;
    auto root = J::from_msgpack(bytes.begin(), bytes.end());
    const auto& version = root.at("version");
    require(root.at("application") == "RETAS Studio Rebuild" &&
            (version.is_number_integer() && version >= 1 && version <= 9));
    Assets assets;
    assets.load(root.at("assets"), version >= 7);
    std::vector<std::shared_ptr<const Style>> styles;
    for (auto& s : root.at("styles"))
        styles.push_back(decode_style(s, assets));
    std::vector<std::pair<Plane*, std::shared_ptr<InkLayer>>> ready;
    for (const auto& layer : root.at("layers")) {
        auto i = layer.at("layer").get<std::size_t>(), j = layer.at("plane").get<std::size_t>();
        if (i >= data.layers.size() || j >= data.layers[i].planes.size())
            return false;
        auto& plane = data.layers[i].planes[j];
        auto ink = std::make_shared<InkLayer>();
        ink->vector = version != 1 && layer.value("vector", false);
        std::map<int, NativeStroke> native;
        if (ink->vector) {
            if (!vector_ink::supported(data.layers[i], plane))
                return false;
            for (auto& s : drawing_strokes(data.layers[i], j))
                native.emplace(s.line, std::move(s));
        } else if (!plane.raster || !plane.raster->can_edit())
            return false;
        auto& ref = layer.at("base").get_binary();
        Reader reader(ref);
        ink->base = decode_offscreen(reader);
        require(!reader.remaining() && ink->base.can_edit());
        if (ink->vector) {
            const auto& c = data.layers[i].common;
            if (ink->base.width != c.width || ink->base.height != c.height || ink->base.resolution != c.resolution ||
                ink->base.depth != 32 || !ink->base.tiles.empty())
                return false;
        } else if (ink->base.width != plane.raster->width || ink->base.height != plane.raster->height ||
                   ink->base.depth != plane.raster->depth)
            return false;
        auto owner = i, child = j;
        if (layer.contains("boundTo")) {
            auto& pair = layer.at("boundTo");
            owner = pair.at(0).get<std::size_t>();
            child = pair.at(1).get<std::size_t>();
        }
        if (owner >= data.layers.size() || child >= data.layers[owner].planes.size())
            return false;
        ink->owner = data.layers[owner].common.runtime_identity;
        ink->plane = data.layers[owner].planes[child].common.runtime_identity;
        for (auto& s : layer.at("strokes")) {
            auto stroke = std::make_shared<Stroke>();
            stroke->sampler = Sampler::Legacy;
            stroke->input_zoom = 0;
            if (s.contains("inputZoom")) {
                require(version >= 6 && s.at("inputZoom").is_number());
                if (s.contains("device")) {
                    require(s.at("device").is_number_unsigned() &&
                            s.at("device").get<std::uint64_t>() <= unsigned(ContactSource::Touch));
                    stroke->device = ContactSource(s.at("device").get<unsigned>());
                }
                stroke->input_zoom = s.at("inputZoom").get<double>();
                require(stroke->input_zoom > 0 && std::isfinite(stroke->input_zoom) &&
                        std::isfinite(1. / stroke->input_zoom));
            }
            if (s.contains("sampler")) {
                auto& tag = s.at("sampler");
                require(tag.is_number_unsigned() && ((tag == 1 && version >= 3) || (tag == 2 && version >= 4)));
                stroke->sampler = tag == 2 ? Sampler::Material : Sampler::FixedPoint;
            }
            stroke->style = styles.at(s.at("style").get<std::size_t>());
            stroke->keep_alpha = s.value("keepAlpha", false);
            if (s.contains("fixedInk")) {
                require(version >= 7 && s.at("fixedInk").is_boolean());
                stroke->fixed_ink = s.at("fixedInk").get<bool>();
            }
            if (stroke->style->colored_tips() || (stroke->style->dual && stroke->style->dual->colored_tips()))
                require(version >= 7 && s.contains("fixedInk") && stroke->sampler == Sampler::Material);
            stroke->name = s.at("name").get<std::string>();
            stroke->seed = s.at("seed").get<std::uint32_t>();
            stroke->diameter = s.at("diameter").get<double>();
            const auto& c = s.at("color");
            stroke->color = {c.at(0).get<std::uint16_t>(), c.at(1).get<std::uint16_t>(), c.at(2).get<std::uint16_t>(),
                             c.at(3).get<std::uint16_t>()};
            if (s.contains("secondary")) {
                const auto& secondary = s.at("secondary");
                require(secondary.is_array() && secondary.size() == 4);
                stroke->secondary = {secondary.at(0).get<std::uint16_t>(), secondary.at(1).get<std::uint16_t>(),
                                     secondary.at(2).get<std::uint16_t>(), secondary.at(3).get<std::uint16_t>()};
            } else if (ink->vector && plane.common.flags[4]) {
                // Dry samplers omit the second pigment. Fixed drawing planes
                // still use the same ink for both ends of a material tip.
                stroke->secondary = stroke->color;
            }
            const auto& b = s.at("clip");
            stroke->clip = {b.at(0).get<int>(), b.at(1).get<int>(), b.at(2).get<int>(), b.at(3).get<int>()};
            if (s.contains("stencil"))
                stroke->stencil = assets.get(s.at("stencil"), false);
            if (auto list = s.find("referenceTiles"); list != s.end()) {
                require(version >= 8 && list->is_array() && stroke->style->limit_reference &&
                        stroke->sampler != Sampler::Legacy);
                auto boundaries = std::make_shared<ReferenceTiles>(*stroke->style, ink->base.resolution);
                constexpr int edge = ReferenceTiles::side;
                for (const auto& entry : *list) {
                    require(entry.is_array() && entry.size() == 3 && entry[0].is_number_unsigned() &&
                            entry[0] <= (ink->base.width - 1) / edge && entry[1].is_number_unsigned() &&
                            entry[1] <= (ink->base.height - 1) / edge);
                    TileCoord pos{entry[0].get<int>(), entry[1].get<int>()};
                    auto tile = assets.get(entry[2], false);
                    require(tile->width == edge && tile->height == edge && tile->color_channels() == 3 &&
                            boundaries->tiles.emplace(pos, tile).second);
                }
                stroke->references = std::move(boundaries);
            }
            if (s.contains("pointOpacity"))
                require(ink->vector && version >= 9);
            stroke->samples = samples(s.at("points"), version.get<unsigned>());
            if (ink->vector) {
                const auto& saved = s.at("binding");
                const auto ref = native.find(saved.at(0).get<int>());
                if (ref == native.end() || binding(ref->second) != saved)
                    return false;
                auto path = std::make_shared<VectorStroke>();
                const auto ticks = std::ranges::count_if(stroke->samples, [](const auto& q) { return q.pulses != 0; });
                path->keys = samples(s.at("keys"), version.get<unsigned>(), std::size_t(ticks));
                path->geometry = std::move(ref->second);
                path->storage_order = has_reversed_model(path->geometry) && !s.value("modelOrder", false);
                require(path->keys.size() == path->geometry.spans.size() + 1);
                native.erase(ref);
                if (auto alpha = s.find("pointOpacity"); alpha != s.end()) {
                    require(alpha->is_array() && alpha->size() == path->keys.size());
                    for (std::size_t n = 0; n < path->keys.size(); ++n) {
                        auto& item = alpha->at(n);
                        require(item.is_number());
                        auto value = item.get<double>();
                        require(value >= 0 && value <= 1);
                        path->keys[n].opacity = value;
                    }
                }
                stroke->path = std::move(path);
            }
            ink->strokes.push_back(std::move(stroke));
        }
        // An externally edited raster remains authoritative. Reject the entire
        // stale attachment before installing any editable data on the drawing.
        if (ink->vector) {
            vector_ink::update(*ink);
        } else {
            if (!replay(ink->base, ink->strokes).same_pixels(*plane.raster))
                return false;
            ink->rendered = *plane.raster;
        }
        ready.emplace_back(&plane, std::move(ink));
    }
    if (auto style = root.find("appearance"); style != root.end())
        studio::apply_appearance(data, style->get_binary());
    for (auto& [plane, ink] : ready)
        plane->ink = std::move(ink);
    return true;
}
}  // namespace retas::brush
