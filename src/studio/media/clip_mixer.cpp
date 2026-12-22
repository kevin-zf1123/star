#include "clip_output.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <zlib.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio::media::clip_detail {
Bytes compressed(std::span<const std::uint8_t> payload) {
    if (payload.size() > INT32_MAX)
        throw std::length_error("reference.clip_timing");
    auto size = compressBound(uLong(payload.size()));
    Bytes result(size);
    if (compress2(result.data(), &size, payload.data(), uLong(payload.size()), Z_DEFAULT_COMPRESSION) != Z_OK)
        throw std::runtime_error("clip.writeFailed");
    result.resize(size);
    return result;
}

void write_name(Writer& out, std::string_view name) {
    const auto chars = path_of(name).u16string();
    out.u32(static_cast<std::uint32_t>(chars.size()));
    for (char16_t c : chars)
        out.u16(c);
}
namespace {
using Text = std::string_view;
using Attributes = std::initializer_list<std::pair<Text, Text>>;
struct MixerWriter {
    bool legacy;
    Writer tree{Endian::Little};
    std::map<Text, std::uint32_t, std::less<>> index;
    std::vector<Text> strings;
    explicit MixerWriter(bool old) : legacy(old) {
        // The first 22 dictionary slots are the built-in types. Old tracks
        // use 32-bit motion samples, even though clip endpoints are doubles.
        for (auto type : {"null",
                          "Byte",
                          "SByte",
                          "UInt16",
                          "Int16",
                          "UInt32",
                          "Int32",
                          "Single",
                          "Double",
                          "String",
                          old ? "Float2" : "Double2",
                          old ? "Float3" : "Double3",
                          "Quat",
                          "Matrix44",
                          old ? "Single[]" : "Double[]",
                          "Byte[]",
                          "Int32[]",
                          "String[]",
                          old ? "Float2[]" : "Double2[]",
                          old ? "Float3[]" : "Double3[]",
                          "Quat[]",
                          "Matrix44[]"})
            intern(type);
    }
    std::uint32_t intern(Text s) {
        auto [it, fresh] = index.try_emplace(s, static_cast<std::uint32_t>(strings.size()));
        if (fresh)
            strings.push_back(s);
        return it->second;
    }
    void entry(Text name, Text type, const Bytes& value, Attributes attrs, std::size_t children = 0) {
        if (!legacy) {
            const auto at = static_cast<std::uint32_t>(20 + value.size());
            tree.u32(16);
            tree.u32(at);
            tree.u32(at + 4 + 8 * static_cast<std::uint32_t>(attrs.size()));
        }
        tree.u32(intern(name));
        tree.u32(intern(type));
        tree.raw(value);
        tree.u32(static_cast<std::uint32_t>(attrs.size()));
        for (auto [k, v] : attrs) {
            tree.u32(intern(k));
            tree.u32(intern(v));
        }
        tree.u32(static_cast<std::uint32_t>(children));
    }
    void group(Text name, std::size_t count, Attributes attrs = {}) { entry(name, "null", {}, attrs, count); }
    void string(Text name, Text value) {
        Writer w(Endian::Little);
        w.u32(intern(value));
        entry(name, "String", w.data, {});
    }
    void number(Text name, double value, Attributes attrs = {}) {
        Writer w(Endian::Little);
        w.f64(value);
        entry(name, "Double", w.data, attrs);
    }
    void param(int value, Attributes attrs) {
        Writer w(Endian::Little);
        w.i32(value);
        entry("Param", "Int32", w.data, attrs);
    }
    template <class Fn> void array(Text name, Text type, std::size_t count, Fn write) {
        Writer w(Endian::Little);
        w.u32(static_cast<std::uint32_t>(count));
        for (std::size_t i = 0; i < count; ++i)
            write(w, i);
        entry(name, type, w.data, {});
    }
    void header(std::size_t count) {
        group("celsysdocument", 2, {{"version", "1.0.0"}});
        group("Version-Information", 2);
        string("Software", "CLIP STUDIO");
        string("Version", "2.1.0");
        group("General", count, {{"Version", legacy ? "2.0.0" : "2.1.0"}});
    }
    void segment(double first, double end, double source, std::size_t parameters, Text title = {}) {
        group("ActionNodeClip", 5, {{"Name", title}});
        auto clock = [&](Text name, double a, double b) {
            group(name, 3);
            number("Start", a);
            number("End", b);
            number("Rate", 60.);
        };
        clock("TimeClip", first, end);
        clock("MotionClip", source, source == first ? end : source + (end - first));
        group("MotionBlend", 3);
        number("ShiftBlend", -0.);
        number("NextBlend", 0.);
        entry("BlendEnable", "Byte", {0}, {});
        group("TimeInfo", 1);
        number("Rate", 60.);
        group("AnimInfo", parameters);
    }
    void span(double first, double end, bool animated) { segment(first, end, first, animated ? 3 : 0); }
    Mixer finish() {
        Writer body(Endian::Little);
        body.u32(static_cast<std::uint32_t>(strings.size()));
        for (auto s : strings) {
            auto n = s.size();
            while (n >= 128) {
                body.u8(std::uint8_t(n | 128));
                n >>= 7;
            }
            body.u8(std::uint8_t(n));
            body.raw(ascii(s));
        }
        body.raw(tree.data);
        Writer data(Endian::Little);
        data.raw(ascii(legacy ? "cmt 0100binc" : "cmt 0110binc"));
        data.u32(static_cast<std::uint32_t>(crc32(0, body.data.data(), uInt(body.data.size()))));
        data.raw(body.data);
        const auto deflated = compressed(data.data);
        Writer out(Endian::Little);
        out.u32(static_cast<std::uint32_t>(deflated.size()));
        out.raw(deflated);
        return {std::move(out.data), static_cast<std::uint32_t>(data.data.size())};
    }
};
struct Property {
    Text name;
    StageAxis x;
    std::optional<StageAxis> y;
};
std::array<Property, 5> properties(const StageNode& n) {
    using enum StageAxis;
    const bool pair = n.kind != StageKind::Camera && !n.motion.uniform;
    return {Property{"ImageCenter", PivotX, PivotY}, Property{"ImagePosition", PositionX, PositionY},
            Property{"ImageRotation", Angle, {}},
            pair ? Property{"ImageAspectScale", Scale, ScaleY} : Property{"ImageScale", Scale, {}},
            Property{"Opacity", Opacity, {}}};
}
std::size_t parameters(const StageNode* node) {
    // Disabling a layer pauses evaluation. Its FCurve records still belong
    // to the timeline and must survive a later re-enable.
    if (!node || (node->kind != StageKind::Camera && !(node->kind == StageKind::Video && node->width > 0) &&
                  node->motion.identity()))
        return 0;
    return 5 + std::ranges::count_if(node->motion.channels, [&](const auto& c) {
               return !c.keys.empty() && (!node->motion.uniform || &c != &node->motion[StageAxis::ScaleY]);
           });
}
const StageNode* binding(const ImportedTimeline& page, std::size_t column, const StageNode* explicit_node) {
    return explicit_node ? explicit_node : page.stage.track(ScoreBank::Derived, column);
}
void motion_fields(MixerWriter& m, const ImportedTimeline& page, const StageNode* n, double offset = 0) {
    if (!parameters(n))
        return;
    const auto ticks = 60. / page.fps;
    auto curve = [&](Text name, StageAxis axis, Text component) {
        auto& source = n->motion[axis];
        auto& keys = source.keys;
        if (keys.empty())
            return;
        if (component.empty())
            m.group("FCurve", 6, {{"Type", name}});
        else
            m.group("FCurve", 6, {{"Type", name}, {"Axis", component}});
        auto samples = [&](Text label, auto fn) {
            m.array(label, m.legacy ? "Single[]" : "Double[]", keys.size(), [&](Writer& w, std::size_t i) {
                auto v = fn(keys[i]);
                if (m.legacy)
                    w.f32(float(v));
                else
                    w.f64(v);
            });
        };
        samples("Frame", [&](const auto& k) { return (page.first + k.frame + offset) * ticks; });
        samples("Value", [](const auto& k) { return k.value; });
        samples("LeftSlope", [&](const auto& k) { return k.incoming / ticks; });
        samples("RightSlope", [&](const auto& k) { return k.outgoing / ticks; });
        m.array("Interp", "String[]", keys.size(), [&](Writer& w, std::size_t j) {
            auto mode = keys[j].interpolation;
            w.u32(m.intern(mode == Interpolation::Hold     ? "Constant"
                           : mode == Interpolation::Linear ? "Linear"
                                                           : "Hermite"));
        });
        m.array("ReviseConstant", "Byte[]", keys.size(), [](Writer& w, auto) { w.u8(1); });
    };
    for (auto& field : properties(*n)) {
        auto initial = [&](StageAxis a) { return n->motion[a].at(page.current); };
        if (field.y) {
            Writer value(Endian::Little);
            for (auto axis : {field.x, *field.y}) {
                if (m.legacy)
                    value.f32(float(initial(axis)));
                else
                    value.f64(initial(axis));
            }
            m.entry("Param", m.legacy ? "Float2" : "Double2", value.data, {{"Name", field.name}});
        } else
            m.number("Param", initial(field.x), {{"Name", field.name}});
        curve(field.name, field.x, field.y ? "X" : "");
        if (field.y)
            curve(field.name, *field.y, "Y");
    }
}
void map_properties(Writer& map, const StageNode* node, const ImportedTimeline& page) {
    if (!parameters(node))
        return;
    for (auto& prop : properties(*node)) {
        Writer row;
        write_name(row, prop.name);
        write_name(row, "");
        row.u32(prop.y ? 3 : 0);
        row.f64(node->motion[prop.x].at(page.current));
        if (prop.y)
            row.f64(node->motion[*prop.y].at(page.current));
        map.u32(unsigned(row.data.size() + 4));
        map.raw(row.data);
    }
}
int ordinal(const ImportedTrack& track, Text tag) {
    const auto found = std::ranges::find(track.films, tag, &ImportedFilm::name);
    return found == track.films.end() ? 0 : static_cast<int>(found - track.films.begin());
}
}  // namespace

Mixer encode_mixer(const ImportedTimeline& page, std::size_t column, const ImportedTrack& track, bool legacy,
                   const StageNode* node) {
    node = binding(page, column, node);
    const auto properties_count = parameters(node);
    const auto& labels = page.columns.at(column);
    const auto tick = [&](std::size_t frame) { return (page.first + static_cast<double>(frame)) * 60. / page.fps; };
    MixerWriter mixer(legacy);
    if (track.stationary) {
        mixer.header(1);
        mixer.segment(tick(0), tick(labels.size()), tick(0), properties_count);
        motion_fields(mixer, page, node);
        return mixer.finish();
    }
    // A gap ends the current motion clip. Continuing the preceding curve
    // through it would expose a film on frames the artist explicitly cleared.
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    for (std::size_t i = 0; i < labels.size();) {
        if (labels[i].empty()) {
            ++i;
            continue;
        }
        auto start = i++;
        while (i < labels.size() && !labels[i].empty())
            ++i;
        spans.emplace_back(start, i);
    }
    mixer.header(spans.size());
    for (auto [start, end] : spans) {
        std::vector<std::size_t> keys{start};
        for (auto n = start + 1; n < end; ++n)
            if (labels[n] != labels[n - 1])
                keys.push_back(n);
        mixer.segment(tick(start), tick(end), tick(start), 3 + properties_count);
        motion_fields(mixer, page, node);
        mixer.param(0, {{"Name", "ImageCelMark"}});
        mixer.param(ordinal(track, labels[start]), {{"Name", "ImageCelName"}, {"Tag", labels[start]}});
        mixer.group("FCurve", 7, {{"Type", "ImageCelName"}});
        auto samples = [&](Text name, auto value) {
            mixer.array(name, legacy ? "Single[]" : "Double[]", keys.size(), [&](Writer& w, std::size_t i) {
                const auto x = value(keys[i]);
                if (legacy)
                    w.f32(static_cast<float>(x));
                else
                    w.f64(x);
            });
        };
        samples("Frame", tick);
        samples("Value", [&](auto frame) { return ordinal(track, labels[frame]); });
        samples("LeftSlope", [](auto) { return 0.; });
        samples("RightSlope", [](auto) { return 0.; });
        mixer.array("Interp", "String[]", keys.size(), [&](Writer& w, auto) { w.u32(mixer.intern("Constant")); });
        mixer.array("ReviseConstant", "Byte[]", keys.size(), [](Writer& w, auto) { w.u8(1); });
        mixer.array("Tag", "String[]", keys.size(), [&](Writer& w, auto i) { w.u32(mixer.intern(labels[keys[i]])); });
    }
    return mixer.finish();
}
Mixer encode_media_mixer(const ImportedTimeline& page, const MediaClip& clip, Text object, bool legacy) {
    const bool audio = clip.info.audio;
    const auto start = (double(page.first) + clip.start) / page.fps;
    const auto source = (clip.trim + clip.trim_fraction) / page.fps;
    const double duration = clip.duration ? clip.duration : clip.info.seconds - source;
    if (duration <= 0 || !std::isfinite(duration) || !std::isfinite(source))
        throw std::invalid_argument("clip.invalidDocument");
    MixerWriter mixer(legacy);
    mixer.header(1);
    auto node = audio ? nullptr : page.stage.video(clip.id);
    mixer.segment(start * 60., (start + duration) * 60., source * 60., (audio ? 5 : 2) + parameters(node),
                  audio ? Text(clip.name) : Text{});
    motion_fields(mixer, page, node, (source - start) * page.fps);
    auto curve = [&](bool player) {
        const unsigned count = player ? 1 : 2;
        mixer.group("FCurve", player ? 7 : 6, {{"Type", player ? "AudioPlayer" : "PlayTime"}});
        auto numbers = [&](Text name, double first, double last) {
            mixer.array(name, legacy ? "Single[]" : "Double[]", count, [&](Writer& w, auto i) {
                double value = i ? last : first;
                if (legacy)
                    w.f32(static_cast<float>(value));
                else
                    w.f64(value);
            });
        };
        numbers("Frame", 0., clip.info.seconds * 60.);
        numbers("Value", player ? 1. : 0., clip.info.seconds);
        numbers("LeftSlope", 0., 0.);
        numbers("RightSlope", 0., 0.);
        mixer.array("Interp", "String[]", count,
                    [&](Writer& w, auto) { w.u32(mixer.intern(player ? "Constant" : "Linear")); });
        mixer.array("ReviseConstant", "Byte[]", count, [](Writer& w, auto) { w.u8(1); });
        if (player)
            mixer.array("Tag", "String[]", count, [&](Writer& w, auto) { w.u32(mixer.intern(object)); });
    };
    if (audio) {
        mixer.param(1, {{"Name", "AudioPlayer"}, {"Tag", object}});
        curve(true);
        mixer.number("Param", clip.gain * 100., {{"Name", "AudioVolume"}});
    }
    mixer.number("Param", clip.position(page.current, page.fps, audio).value_or(0.), {{"Name", "PlayTime"}});
    curve(false);
    return mixer.finish();
}
Bytes media_value_map(const MediaClip& clip, const ImportedTimeline& page) {
    auto node = clip.info.audio ? nullptr : page.stage.video(clip.id);
    Writer map;
    map.u32(8);
    map.u32((clip.info.audio ? 3 : 1) + (parameters(node) ? 5 : 0));
    map_properties(map, node, page);
    auto put = [&](Text name, double value, bool integer = false) {
        Writer row;
        write_name(row, name);
        write_name(row, "");
        row.u32(integer ? 2 : 0);
        if (integer)
            row.i32(-1);
        else
            row.f64(value);
        map.u32(static_cast<std::uint32_t>(row.data.size() + 4));
        map.raw(row.data);
    };
    if (clip.info.audio) {
        put("AudioPlayer", 0., true);
        put("AudioVolume", clip.gain * 100.);
    }
    put("PlayTime", 0.);
    return std::move(map.data);
}
Bytes track_value_map(const ImportedTimeline& page, std::size_t column, const ImportedTrack& track,
                      const StageNode* node) {
    node = binding(page, column, node);
    const auto& tag = page.columns.at(column).at(page.current);
    Writer map;
    map.u32(8);
    map.u32((track.stationary || tag.empty() ? 0 : 2) + (parameters(node) ? 5 : 0));
    map_properties(map, node, page);
    if (!track.stationary && !tag.empty()) {
        auto put = [&](Text name, Text value, int id) {
            Writer row;
            write_name(row, name);
            write_name(row, value);
            row.u32(2);
            row.i32(id);
            map.u32(static_cast<std::uint32_t>(row.data.size() + 4));
            map.raw(row.data);
        };
        put("ImageCelMark", "", 0);
        put("ImageCelName", tag, ordinal(track, tag));
    }
    return std::move(map.data);
}
}  // namespace retas::studio::media::clip_detail
