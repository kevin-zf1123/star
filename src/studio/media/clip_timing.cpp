#include "clip_timing.hpp"
#include "retas/score.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <zlib.h>

namespace retas::studio::media {
namespace {
using Span = std::span<const std::uint8_t>;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("reference.clip_timing");
}
Bytes inflate_mixer(Span source) {
    Reader r(source, Endian::Little);
    auto len = r.u32();
    require(r.remaining() == len && len > 0);
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(r.take(len).data());
    stream.avail_in = len;
    require(inflateInit(&stream) == Z_OK);
    struct End {
        z_stream* s;
        ~End() { inflateEnd(s); }
    } end{&stream};
    std::array<std::uint8_t, 32768> block;
    Bytes data;
    for (;;) {
        stream.next_out = block.data();
        stream.avail_out = block.size();
        int status = inflate(&stream, Z_NO_FLUSH);
        require(status == Z_OK || status == Z_STREAM_END);
        auto written = block.size() - stream.avail_out;
        // Object offsets and string indices in this stream are uint32.
        constexpr std::size_t max_mixer_bytes = 64 * 1024 * 1024;
        require(written <= max_mixer_bytes - data.size());
        data.insert(data.end(), block.begin(), block.begin() + written);
        if (status == Z_STREAM_END)
            break;
        require(written || stream.avail_in);
    }
    require(!stream.avail_in);
    return data;
}
struct Clip {
    std::optional<double> start, end, rate, offset, scale, hz, motion_end, volume;
    std::optional<std::string_view> initial, object;
    std::vector<double> frames, play_frames, play_values;
    std::vector<std::string_view> names;
    bool timestamps{}, tags{};
};
using Text = std::string_view;
Text str(Span bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
struct Channel {
    std::optional<double> initial;
    std::vector<double> frames, values, left, right;
    std::vector<Interpolation> modes;
};
using MotionFields = std::map<std::size_t, std::map<StageAxis, Channel>>;
std::optional<StageAxis> axis_for(Text type, Text axis) {
    using enum StageAxis;
    if (type == "ImagePosition")
        return axis == "Y" ? PositionY : PositionX;
    if (type == "ImageCenter")
        return axis == "Y" ? PivotY : PivotX;
    if (type == "ImageRotation")
        return Angle;
    if (type == "ImageScale")
        return Scale;
    if (type == "ImageAspectScale")
        return axis == "Y" ? ScaleY : Scale;
    if (type == "Opacity")
        return Opacity;
    return {};
}
std::vector<Clip> parse(Span bytes, bool media = false, MotionFields* properties_out = nullptr) {
    Reader input(bytes, Endian::Little);
    auto magic = str(input.take(12));
    const bool old = magic == "cmt 0100binc";
    require(old || magic == "cmt 0110binc");
    const auto sum = input.u32();
    require(sum == crc32(0, bytes.data() + 16, uInt(bytes.size() - 16)));
    auto count = input.u32();
    require(count <= input.remaining());
    std::vector<Text> dictionary;
    while (count--) {
        std::uint64_t n = 0;
        for (int shift = 0;; shift += 7) {
            require(shift < 35);
            auto byte = input.u8();
            n |= std::uint64_t(byte & 127) << shift;
            if (!(byte & 128))
                break;
        }
        require(n <= input.remaining());
        dictionary.push_back(str(input.take(std::size_t(n))));
    }
    auto ref = [&](Reader& r) {
        auto k = r.u32();
        require(k < dictionary.size());
        return dictionary[k];
    };
    struct Frame {
        Text name;
        std::uint32_t children;
        std::size_t clip;
        Text curve, axis;
    };
    std::vector<Frame> stack{{{}, 1, SIZE_MAX, {}}};
    std::vector<Clip> clips;
    while (!stack.empty()) {
        if (!stack.back().children) {
            stack.pop_back();
            continue;
        }
        --stack.back().children;
        const auto parent = stack.back();
        auto current = parent.clip;
        const auto start = input.offset();
        std::size_t properties = 0, nested = 0;
        if (!old) {
            input.u32();
            properties = input.u32();
            nested = input.u32();
        }
        auto name = ref(input), type = ref(input);
        if (old) {
            auto kind = type;
            const bool array = kind.ends_with("[]");
            if (array)
                kind.remove_suffix(2);
            const auto stride = (kind == "null" && !array)                                                    ? 0
                                : kind == "Byte" || kind == "SByte"                                           ? 1
                                : kind == "UInt16" || kind == "Int16"                                         ? 2
                                : kind == "Single" || kind == "String" || kind == "UInt32" || kind == "Int32" ? 4
                                : kind == "Double" || kind == "Float2"                                        ? 8
                                : kind == "Float3"                                                            ? 12
                                : kind == "Quat" || kind == "Double2"                                         ? 16
                                : kind == "Double3"                                                           ? 24
                                : kind == "Matrix44"                                                          ? 64
                                                                                                              : -1;
            require(stride >= 0);
            Reader length(bytes.subspan(input.offset()), Endian::Little);
            std::size_t n = array ? length.u32() : 1;
            require(!stride || n <= length.remaining() / stride);
            properties = input.offset() - start + (array ? 4u : 0u) + n * stride;
        }
        require(properties >= input.offset() - start && properties <= bytes.size() - start);
        Reader value(input.take(properties - (input.offset() - start)), Endian::Little);
        auto attributes = input.u32();
        require(attributes <= input.remaining() / 8);
        Text curve, param, axis;
        std::optional<Text> initial;
        for (std::uint32_t i = 0; i < attributes; ++i) {
            auto k = ref(input), v = ref(input);
            if (k == "Axis")
                axis = v;
            if (k == "Type")
                curve = v;
            if (k == "Name")
                param = v;
            if (k == "Tag")
                initial = v;
        }
        if (!old) {
            require(nested >= input.offset() - start && nested <= bytes.size() - start);
            input.take(nested - (input.offset() - start));
        }
        if (name == "ActionNodeClip") {
            current = clips.size();
            clips.emplace_back();
        }
        if (current != SIZE_MAX) {
            auto& c = clips.at(current);
            auto read = [&](std::optional<double>& to) {
                require(type == "Double" && !to);
                const auto v = value.f64();
                require(std::isfinite(v));
                to = v;
            };
            auto numbers = [&](std::vector<double>& out, bool sorted) {
                require((type == "Double[]" || type == "Single[]") && out.empty());
                auto total = value.u32();
                require(total <= value.remaining() / (type == "Double[]" ? 8 : 4));
                while (total--) {
                    const double v = type == "Double[]" ? value.f64() : value.f32();
                    require(std::isfinite(v) && (!sorted || out.empty() || v >= out.back()));
                    out.push_back(v);
                }
            };
            if (properties_out && parent.name == "AnimInfo" && name == "Param" && axis_for(param, "X")) {
                auto& fields = (*properties_out)[current];
                auto component = [&](Text axis, double v) {
                    require(std::isfinite(v) && std::abs(v) <= 1e9);
                    fields[*axis_for(param, axis)].initial = v;
                };
                if (type == "Double" || type == "Single")
                    component("X", type == "Single" ? value.f32() : value.f64());
                if (type == "Double2" || type == "Float2") {
                    component("X", type == "Float2" ? value.f32() : value.f64());
                    component("Y", type == "Float2" ? value.f32() : value.f64());
                }
            } else if (properties_out && parent.name == "FCurve" && axis_for(parent.curve, parent.axis)) {
                auto& field = (*properties_out)[current][*axis_for(parent.curve, parent.axis)];
                if (name == "Frame")
                    numbers(field.frames, true);
                else if (name == "Value")
                    numbers(field.values, false);
                else if (name == "LeftSlope")
                    numbers(field.left, false);
                else if (name == "RightSlope")
                    numbers(field.right, false);
                else if (name == "Interp" && type == "String[]") {
                    auto total = value.u32();
                    require(total <= value.remaining() / 4);
                    while (total--) {
                        const auto mode = ref(value);
                        field.modes.push_back(mode == "Constant" ? Interpolation::Hold
                                              : mode == "Linear" ? Interpolation::Linear
                                                                 : Interpolation::Bezier);
                    }
                }
            } else if (parent.name == "TimeClip") {
                if (name == "Start")
                    read(c.start);
                if (name == "End")
                    read(c.end);
                if (name == "Rate")
                    read(c.rate);
            } else if (parent.name == "MotionClip") {
                if (name == "Start")
                    read(c.offset);
                if (media && name == "End")
                    read(c.motion_end);
                if (name == "Rate")
                    read(c.scale);
            } else if (parent.name == "TimeInfo" && name == "Rate")
                read(c.hz);
            else if (parent.name == "AnimInfo" && name == "Param") {
                if (param == "ImageCelName")
                    c.initial = initial;
                else if (media && param == "AudioPlayer")
                    c.object = initial;
                else if (media && param == "AudioVolume" && type == "Double")
                    read(c.volume);
            } else if (media && parent.curve == "PlayTime") {
                // The PlayTime parameter itself is only the last preview
                // position. The curve maps motion ticks to source seconds.
                if (name == "Frame")
                    numbers(c.play_frames, true);
                if (name == "Value")
                    numbers(c.play_values, false);
            } else if (media && parent.curve == "AudioPlayer" && name == "Tag" && type == "String[]") {
                auto total = value.u32();
                require(total <= value.remaining() / 4);
                while (total--) {
                    auto object = ref(value);
                    if (!object.empty()) {
                        require(!c.object || c.object->empty() || *c.object == object);
                        c.object = object;
                    }
                }
            } else if (parent.curve == "ImageCelName") {
                if (name == "Frame") {
                    require(!c.timestamps);
                    c.timestamps = true;
                    numbers(c.frames, true);
                } else if (name == "Tag") {
                    require(type == "String[]" && !c.tags);
                    c.tags = true;
                    auto total = value.u32();
                    require(total <= value.remaining() / 4);
                    while (total--)
                        c.names.push_back(ref(value));
                }
            }
        }
        auto children = input.u32();
        require(children <= input.remaining() / (old ? 16 : 28));
        if (children)
            stack.push_back({name, children, current, name == "FCurve" ? curve : Text{}, axis});
    }
    require(!input.remaining());
    for (auto& c : clips)
        require(c.start && c.end && c.rate && c.offset && c.scale && *c.rate > 0 && *c.scale > 0 &&
                (!c.hz || *c.hz > 0) && *c.end >= *c.start && c.timestamps == c.tags &&
                c.frames.size() == c.names.size());
    return clips;
}
}  // namespace

bool read_motion(Span mixer, double fps, int first, MotionCurves& result) {
    require(std::isfinite(fps) && fps > 0);
    MotionFields fields;
    auto inflated = inflate_mixer(mixer);
    auto clips = parse(inflated, false, &fields);
    std::size_t remaining = 1000000;
    auto motion = result;
    for (auto& [segment, parameters] : fields) {
        auto& clip = clips.at(segment);
        auto hz = clip.hz.value_or(*clip.scale);
        for (auto& [axis, channel] : parameters) {
            if (axis == StageAxis::ScaleY)
                motion.uniform = false;
            auto& curve = motion[axis];
            if (channel.initial)
                curve.base = *channel.initial;
            auto count = channel.frames.size();
            require(count == channel.values.size() && count <= remaining);
            remaining -= count;
            for (std::size_t i = 0; i < count; ++i) {
                auto frame =
                    (*clip.start / *clip.rate + channel.frames[i] / hz - *clip.offset / *clip.scale) * fps - first;
                if (std::abs(frame - std::round(frame)) < .00001)
                    frame = std::round(frame);
                MotionKey k{frame, channel.values[i]};
                if (i < channel.modes.size())
                    k.interpolation = channel.modes[i];
                if (i < channel.left.size())
                    k.incoming = channel.left[i] * hz / fps;
                if (i < channel.right.size())
                    k.outgoing = channel.right[i] * hz / fps;
                curve.set(k);
            }
        }
    }
    if (fields.empty())
        return false;
    result = std::move(motion);
    return true;
}
std::vector<MediaSpan> media_spans(Span mixer) {
    auto stream = inflate_mixer(mixer);
    auto clips = parse(stream, true);
    std::vector<MediaSpan> result;
    for (const auto& c : clips) {
        const double first = *c.start / *c.rate, end = *c.end / *c.rate;
        if (end <= first)
            continue;
        const double hz = c.hz.value_or(*c.scale);
        const double offset = *c.offset / *c.scale;
        double origin = 0;
        require(c.play_frames.size() == c.play_values.size());
        if (!c.play_frames.empty()) {
            origin = c.play_values.front() - c.play_frames.front() / hz;
            for (std::size_t i = 1; i < c.play_frames.size(); ++i)
                require(std::abs(c.play_values[i] - (origin + c.play_frames[i] / hz)) < 0.001);
        }
        const double source = origin + offset;
        double length = c.motion_end ? origin + *c.motion_end / *c.scale : source + end - first;
        if (c.play_values.size() > 1)
            length = c.play_values.back();
        require(std::isfinite(first) && std::isfinite(end) && std::isfinite(length) && length > 0 &&
                std::isfinite(source) && source >= -0.000001);
        result.push_back({first, end, std::max(0., source), length, std::clamp(c.volume.value_or(100.) / 100., 0., 1.),
                          std::string(c.object.value_or(""))});
    }
    return result;
}

std::vector<std::string> cel_sequence(Span mixer, double fps, int first, int count) {
    require(std::isfinite(fps) && fps > 0 && count > 0 && count <= score_max_frames);
    auto stream = inflate_mixer(mixer);
    const bool legacy = stream.size() >= 12 && str(Span(stream).first(12)) == "cmt 0100binc";
    auto clips = parse(stream);
    std::ranges::sort(clips, {}, [](const auto& c) { return *c.start / *c.rate; });
    for (std::size_t n = 1; n < clips.size(); ++n)
        require(*clips[n - 1].end / *clips[n - 1].rate <= *clips[n].start / *clips[n].rate);
    std::vector<std::string> result(count);
    std::size_t next = 0;
    for (int i = 0; i < count; ++i) {
        const double f = double(first) + i;
        while (next < clips.size() && f * *clips[next].rate / fps >= *clips[next].end)
            ++next;
        if (next == clips.size())
            break;
        auto& c = clips[next];
        double tick = f * *c.rate / fps;
        if (tick < *c.start)
            continue;
        auto point = (*c.offset / *c.scale + (tick - *c.start) / *c.rate) * c.hz.value_or(*c.scale);
        // The same key time may be computed through several rate conversions.
        const auto tolerance =
            (legacy ? std::numeric_limits<float>::epsilon() : 16 * std::numeric_limits<double>::epsilon()) *
            std::max(1., std::abs(point));
        auto key = std::upper_bound(c.frames.begin(), c.frames.end(), point + tolerance);
        if (key != c.frames.begin())
            result[i] = c.names[std::size_t(key - c.frames.begin() - 1)];
        else if (c.frames.empty() && c.initial)
            result[i] = *c.initial;
    }
    return result;
}
}  // namespace retas::studio::media
