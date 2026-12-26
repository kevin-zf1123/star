#include "session.hpp"
#include "bridge.hpp"
#include "../project/publish_directory.hpp"
#include <algorithm>
#include <fstream>

namespace retas::studio::sdk {
namespace {
// Time is integral in the stream time base. An audio packet spans 'samples'
// ticks and one video frame spans one. Gaps are legal, overlap is not.
uint64_t packet_bytes(const Json& spec, uint64_t samples) {
    if (spec.at("media") == "video") {
        require(samples == 1, "A video packet contains one frame");
        return number(spec.at("width")) * number(spec.at("height")) * 4;
    }
    auto stride = number(spec.at("channels")) * 2;
    require(samples && samples <= STAR_DATA_LIMIT / stride, "Audio packet size", STAR_LIMIT);
    return samples * stride;
}
void validate_spec(const Json& spec) {
    if (spec.at("media") == "video") {
        fields(spec, {"media", "format", "width", "height", "rate"});
        require(spec.at("format") == "rgba8", "Expected RGBA8 video");
        number(spec.at("width"), 32768, 1);
        number(spec.at("height"), 32768, 1);
        real(spec.at("rate"), .01, 1000);
    } else {
        fields(spec, {"media", "format", "channels", "rate"});
        require(spec.at("media") == "audio" && spec.at("format") == "pcm_s16le", "Expected interleaved PCM16 audio");
        number(spec.at("channels"), 32, 1);
        number(spec.at("rate"), 768000, 1);
    }
    require(packet_bytes(spec, 1) <= STAR_DATA_LIMIT, "Frame exceeds packet limit", STAR_LIMIT);
}
}  // namespace
struct CodecStream {
    PluginCaller owner;
    Contribution item;
    Clock::time_point access;
    bool writing{}, ended{};
    uint64_t size{}, offset{}, want{}, next_pts{}, header{}, packets{}, last_pts{};
    Json spec;
    std::optional<uint64_t> source_revision;
    std::map<DrawingId, uint64_t> originals;
    std::string handle;
    std::vector<uint8_t> frame;
    fs::path path;
    std::unique_ptr<cut_io::DirectoryStage> stage;
    std::ifstream input;
    std::ofstream output;
    retas_host_v1 legacy{};
    std::unique_ptr<extension::Remote> worker;
    star::Packet invoke(Json args, std::vector<uint8_t> bytes = {}) {
        if (!handle.empty())
            args["handle"] = handle;
        auto answer = worker->invoke(item, result(args, std::move(bytes)).packet, 0);
        if (!answer)
            throw Error(answer.status, "Codec rejected the packet");
        return std::move(answer.packet);
    }
    std::vector<uint8_t> read(uint64_t n) {
        std::vector<uint8_t> bytes(std::min(n, size - offset));
        input.seekg(std::streamoff(offset));
        if (!bytes.empty())
            input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
        require(input.good(), "Could not read stream", RETAS_FAILED);
        return bytes;
    }
    void write(const std::vector<uint8_t>& bytes) {
        if (bytes.empty())
            return;
        output.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        require(output.good(), "Could not write stream", RETAS_FAILED);
        size += bytes.size();
    }
    void open(const Json& a) {
        auto options = a.value("options", Json::object());
        require(options.is_object(), "Invalid codec options");
        Json args = {{"operation", "open"}, {"mode", a.at("mode")}, {"options", options}};
        std::vector<uint8_t> probe;
        path = fs::absolute(path_of(string(a.at("path"))));
        if (writing) {
            require(fs::symlink_status(path).type() == fs::file_type::not_found, "Destination exists", STAR_CONFLICT);
            spec = a.at("spec");
            validate_spec(spec);
            args["spec"] = spec;
            stage = std::make_unique<cut_io::DirectoryStage>(path.parent_path());
            output.open(stage->root() / "media", std::ios::binary);
            require(output.good(), "Cannot create staged output", RETAS_FAILED);
        } else {
            require(!a.contains("spec"), "Decoder supplies its own spec");
            require(fs::is_regular_file(fs::symlink_status(path)), "Select a regular file");
            input.open(path, std::ios::binary | std::ios::ate);
            require(input && input.tellg() >= 0, "Cannot open input", RETAS_FAILED);
            size = uint64_t(input.tellg());
            args["size"] = size;
            probe = read(4096);
        }
        const auto probe_size = probe.size();
        auto reply = invoke(std::move(args), std::move(probe));
        auto out = parse(reply.json);
        handle = identifier(out.at("handle"));
        if (writing) {
            fields(out, {"handle"});
            header = reply.data.size();
            write(reply.data);
        } else {
            fields(out, {"handle", "spec", "consumed", "want"});
            require(reply.data.empty(), "Unexpected decoder header bytes");
            spec = out.at("spec");
            validate_spec(spec);
            offset = number(out.at("consumed"), probe_size);
            want = number(out.at("want"), STAR_DATA_LIMIT, 1);
        }
        return;
    }
    star::Result decode(bool binary) {
        if (ended)
            return result({{"state", "end"}});
        auto block = read(want);
        const auto available = block.size();
        auto reply = invoke({{"operation", "read"}, {"eof", offset + available == size}}, std::move(block));
        auto out = parse(reply.json);
        const auto state = identifier(out.at("state"));
        if (state == "end") {
            fields(out, {"state"});
            require(offset == size && reply.data.empty(), "Premature stream end");
            ended = true;
            return result({{"state", "end"}});
        }
        fields(out, {"state", "want", "pts", "samples"});
        require(available > 0, "Decoder made no progress");
        offset += available;
        want = number(out.at("want"), STAR_DATA_LIMIT, 1);
        if (state == "more") {
            require(reply.data.empty(), "Unexpected partial packet");
            return result({{"state", "more"}});
        }
        require(state == "packet", "Unknown stream state");
        auto samples = number(out.at("samples"), STAR_DATA_LIMIT, 1);
        auto pts = number(out.at("pts"), UINT64_MAX - samples, next_pts);
        require(reply.data.size() == packet_bytes(spec, samples), "Malformed decoded packet");
        next_pts = pts + samples;
        last_pts = pts;
        ++packets;
        auto count = reply.data.size();
        if (spec.at("media") == "video")
            frame = reply.data;
        return result({{"state", "packet"}, {"pts", pts}, {"samples", samples}, {"bytes", count}},
                      binary ? std::move(reply.data) : std::vector<uint8_t>{});
    }
    star::Result finish() {
        auto reply = invoke({{"operation", "close"}});
        auto out = parse(reply.json);
        fields(out, {"replaceHeader"});
        if (writing) {
            require(packets > 0, "Cannot publish an empty recording");
            if (out.contains("replaceHeader") && boolean(out.at("replaceHeader"))) {
                require(header && reply.data.size() == header, "Incorrect replacement header");
                output.seekp(0);
                size -= header;
            }
            write(reply.data);
            output.close();
            require(output.good() && size, "Could not finish output", RETAS_FAILED);
            require(fs::symlink_status(path).type() == fs::file_type::not_found, "Destination exists", STAR_CONFLICT);
            try {
                cut_io::move_new(stage->root() / "media", path);
            } catch (const std::system_error&) {
                require(fs::symlink_status(path).type() == fs::file_type::not_found, "Destination exists",
                        STAR_CONFLICT);
                throw;
            }
        } else
            require(reply.data.empty(), "Unexpected close data");
        return result({{"packets", packets}, {"bytes", size}});
    }
};
void Session::State::expire_streams(uint64_t activation) {
    const auto now = Clock::now();
    std::erase_if(streams, [&](auto& pair) {
        const auto& s = *pair.second;
        return (activation && (s.owner.activation == activation || s.item.activation == activation)) ||
               now - s.access > std::chrono::seconds(300);
    });
}
star::Result Session::State::stream(View& v, const PluginCaller& c, const std::string& method, const Json& a,
                                    const std::vector<uint8_t>& data) {
    expire_streams();
    require(method == "stream.write" || data.empty(), "Unexpected stream input");
    if (method == "stream.open") {
        fields(a, {"session", "plugin", "id", "version", "path", "mode", "spec", "options"});
        require(streams.size() < 4, "Stream limit", STAR_LIMIT);
        const auto mode = identifier(a.at("mode"));
        require(mode == "encode" || mode == "decode", "Unknown codec mode");
        grant(c, mode == "encode" ? STAR_FILE_WRITE : STAR_FILE_READ);
        auto item = lookup(v, c, a);
        require(item.streaming, "Expected a streaming provider");
        auto entries = v.plugins->entries();
        auto found = std::ranges::find(entries, item.plugin, &PluginInfo::id);
        current(found != entries.end() && found->activation == item.activation);
        auto exe = v.plugins->executable();
        require(!exe.empty(), "No stream helper", STAR_UNSUPPORTED);
        auto stream = std::make_shared<CodecStream>();
        stream->owner = c;
        stream->item = item;
        stream->writing = mode == "encode";
        stream->worker = std::make_unique<extension::Remote>(exe, *found, stream->legacy, nullptr);
        stream->open(a);
        stream->access = Clock::now();
        auto id = Production::new_id();
        auto response = result({{"stream", id}, {"spec", stream->spec}});
        streams.emplace(id, std::move(stream));
        return response;
    }
    auto id = identifier(a.at("stream"));
    auto it = streams.find(id);
    current(it != streams.end() && same(it->second->owner, c));
    auto& s = *it->second;
    s.access = Clock::now();
    grant(c, s.writing ? STAR_FILE_WRITE : STAR_FILE_READ);
    if (method == "stream.close" || method == "stream.cancel") {
        fields(a, {"session", "stream"});
        auto release = std::move(it->second);
        streams.erase(it);
        // Shutdown destroys the private codec and any unpublished file, including
        // on idle expiry, cut closure or plugin disable. Cancel never finalizes it.
        if (method == "stream.cancel")
            return ok();
        if (s.source_revision) {
            grant(c, STAR_DOCUMENT_READ | STAR_TIMELINE_READ);
            current(*s.source_revision == timing_revision);
        }
        if (!s.originals.empty())
            grant(c, STAR_DOCUMENT_READ);
        for (auto [drawing, generation] : s.originals)
            current(v.project.current({drawing, generation}));
        return release->finish();
    }
    if (method == "stream.apply") {
        fields(a, {"session", "stream", "target", "pts"});
        require(!s.writing && !s.frame.empty(), "No decoded frame", STAR_UNSUPPORTED);
        current(number(a.at("pts")) == s.last_pts);
        Json op = {{"op", "pixels"}, {"x", 0}, {"y", 0}, {"width", s.spec.at("width")}, {"height", s.spec.at("height")},
                   {"offset", 0}};
        return document(v, c, "document.edit",
                        {{"label", s.item.title}, {"target", a.at("target")}, {"operations", Json::array({op})}},
                        s.frame);
    }
    if (method == "stream.read") {
        fields(a, {"session", "stream", "binary"});
        require(!s.writing, "Not a decoder");
        bool binary = a.contains("binary") && boolean(a.at("binary"));
        try {
            return s.decode(binary);
        } catch (...) {
            streams.erase(it);
            throw;
        }
    }
    fields(a, {"session", "stream", "pts", "samples", "source", "target", "surface", "onBlank"});
    require(s.writing, "Not an encoder");
    auto samples = number(a.at("samples"), STAR_DATA_LIMIT, 1);
    auto pts = number(a.at("pts"), UINT64_MAX - samples, s.next_pts);
    auto expected = packet_bytes(s.spec, samples);
    std::vector<uint8_t> bytes;
    std::optional<DrawingKey> captured;
    if (a.contains("onBlank"))
        require(a.contains("source") && a.at("onBlank") == "transparent", "Expected transparent blank policy");
    if (a.contains("source") || a.contains("target")) {
        grant(c, STAR_DOCUMENT_READ);
        require(data.empty() && s.spec.at("media") == "video" && !(a.contains("source") && a.contains("target")),
                "Expected one video source");
        Json area = {{"x", 0},
                     {"y", 0},
                     {"width", s.spec.at("width")},
                     {"height", s.spec.at("height")},
                     {"surface", a.value("surface", "composite")}};
        if (a.contains("target")) {
            area["target"] = a.at("target");
            bytes = document(v, c, "document.read", area, {}).packet.data;
            captured = v.project.key(v.project.active_id());
        } else {
            grant(c, STAR_TIMELINE_READ);
            auto& src = a.at("source");
            fields(src, {"timeline", "revision", "bank", "track", "frame"});
            area.update(
                Json{{"bank", src.at("bank")}, {"track", src.at("track")}, {"frame", src.at("frame")}, {"halo", 0}});
            auto& project = v.project;
            current(project.sheet() && number(src.at("timeline")) == project.current_timeline() &&
                    number(src.at("revision")) == timing_revision &&
                    (!s.source_revision || *s.source_revision == timing_revision));
            auto bank = bank_of(src.at("bank"));
            auto track = number(src.at("track")), frame = number(src.at("frame"));
            require(track < layers(project.sheet()->data(), bank).size() && frame < size_t(project.frame_count()),
                    "Invalid frame");
            auto drawing = project.resolve(bank, track, frame);
            if (!drawing && a.contains("onBlank") &&
                !held_label(project.sheet()->data(), bank, track, frame, project.encoding()))
                bytes.resize(expected);
            else {
                bytes = document(v, c, "document.capture",
                                 {{"timeline", src.at("timeline")},
                                  {"revision", src.at("revision")},
                                  {"sources", Json::array({area})}},
                                 {})
                            .packet.data;
                captured = project.key(drawing.value());
            }
        }
    } else {
        require(!a.contains("surface"), "No source selected");
        bytes = data;
    }
    require(bytes.size() == expected, "Incorrect raw packet size");
    if (captured) {
        auto at = s.originals.find(captured->id);
        current(at == s.originals.end() || at->second == captured->generation);
        require(at != s.originals.end() || s.originals.size() < 65536, "Too many stream dependencies", STAR_LIMIT);
    }
    try {
        auto out = s.invoke({{"operation", "write"}, {"pts", pts}, {"samples", samples}}, std::move(bytes));
        fields(parse(out.json), {});
        s.write(out.data);
        if (a.contains("source"))
            s.source_revision = timing_revision;
        if (captured)
            s.originals.emplace(captured->id, captured->generation);
        s.next_pts = pts + samples;
        return result({{"packets", ++s.packets}, {"bytes", s.size}});
    } catch (...) {
        streams.erase(it);
        throw;
    }
}
}  // namespace retas::studio::sdk
