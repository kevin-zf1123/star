#include <retas/star.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace {
using Json = nlohmann::json;
using Data = std::vector<uint8_t>;
star::Result reply(const Json& value, Data data = {}) {
    return {RETAS_OK, {value.dump(), std::move(data)}};
}
star::Result codec(const Json& input, Data pixels) {
    // This sample format is intentionally small: four magic bytes, two little-endian
    // uint32 dimensions and straight RGBA pixels. The host owns destination paths.
    const Data signature{'S', 'R', 'G', 'B'};
    auto good = pixels.size() >= 12 && std::equal(signature.begin(), signature.end(), pixels.begin());
    if (input.at("operation") == "probe")
        return reply({{"confidence", good ? 1 : 0}});
    const auto w = input.at("width").get<uint32_t>(), h = input.at("height").get<uint32_t>();
    if (!w || !h || w > (STAR_DATA_LIMIT - 12) / 4 / h)
        return {STAR_LIMIT, {}};
    Data header = signature;
    for (auto dimension : {w, h})
        for (int shift = 0; shift < 32; shift += 8)
            header.push_back(uint8_t(dimension >> shift));
    if (input.at("operation") == "encode") {
        if (pixels.size() != size_t(w) * h * 4)
            return {RETAS_INVALID, {}};
        pixels.insert(pixels.begin(), header.begin(), header.end());
    } else if (input.at("operation") == "decode") {
        if (!good || pixels.size() != 12 + size_t(w) * h * 4 ||
            !std::equal(header.begin(), header.end(), pixels.begin()))
            return {RETAS_INVALID, {}};
        pixels.erase(pixels.begin(), pixels.begin() + 12);
    } else
        return {STAR_UNSUPPORTED, {}};
    return reply({{"width", w}, {"height", h}, {"format", "rgba8"}}, std::move(pixels));
}
star::Result thumbnail(const Json& input, const Data& bytes) {
    if (bytes.size() < 12 || !std::equal(bytes.begin(), bytes.begin() + 4, "SRGB"))
        return {STAR_UNSUPPORTED, {}};
    auto word = [&](size_t offset) {
        uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i)
            v |= uint32_t(bytes[offset + i]) << (i * 8);
        return v;
    };
    auto w = word(4), h = word(8);
    if (!w || !h || w > (STAR_DATA_LIMIT - 12) / 4 / h || bytes.size() != 12 + 4 * size_t(w) * h)
        return {RETAS_INVALID, {}};
    auto mw = input.at("maxWidth").get<uint32_t>(), mh = input.at("maxHeight").get<uint32_t>();
    if (!mw || !mh || mw > 2048 || mh > 2048)
        return {RETAS_INVALID, {}};
    double scale = std::min({1., double(mw) / w, double(mh) / h});
    auto width = std::max(1u, uint32_t(w * scale)), height = std::max(1u, uint32_t(h * scale));
    Data output(size_t(width) * height * 4);
    for (size_t y = 0; y < height; ++y)
        for (size_t x = 0; x < width; ++x) {
            auto at = (y * h / height * w + x * w / width) * 4 + 12;
            std::copy_n(bytes.begin() + at, 4, output.begin() + (y * width + x) * 4);
        }
    return reply({{"format", "rgba8"}, {"width", width}, {"height", height}}, std::move(output));
}
void invert(Data& bytes) {
    for (size_t i = 0; i + 3 < bytes.size(); i += 4)
        for (size_t n = i; n < i + 3; n++)
            bytes[n] = uint8_t(255 - bytes[n]);
}
struct DrawingLab {
    star::Host host;
    unsigned work{}, art{}, done{}, cancelled{}, preference_changes{};
    explicit DrawingLab(const star_host_v2& table) : host(table) {}
    star::Result request(const std::string& method, const Json& params, const Data& data = {}) {
        return host.request(Json{{"method", method}, {"params", params}}.dump(), data);
    }
    star::Result run(const Json& params, Data data) {
        auto id = params.at("id").get<std::string>();
        auto& arg = params.at("input");
        const auto& settings = params.at("settings").at("values");
        if (params.at("kind") == "event") {
            if (id == "preferences")
                ++preference_changes;
            if (id == "work")
                ++work;
            if (id == "art")
                ++art;
            if (id == "done")
                ++done;
            return {};
        }
        if ((id == "pressure" || id == "ink") && arg.value("phase", "") == "cancel") {
            ++cancelled;
            return {};
        }
        if (id == "stats")
            return reply({{"cancelled", cancelled},
                          {"settingsChanges", preference_changes},
                          {"work", work},
                          {"art", art},
                          {"jobs", done},
                          {"inheritedToken", std::getenv("STAR_SDK_TOKEN") != nullptr}});
        if (id == "cross") {
            if (arg.at("phase") == "up")
                return reply({{"command", "inspect"}});
            if (arg.at("phase") == "down")
                return reply({{"capture", true}});
            return {
                RETAS_OK,
                {R"({"primitives":[{"kind":"line","points":[10,10,50,50],"rgba":1378548735},{"kind":"line","points":[10,50,50,10],"rgba":1378548735}]})",
                 {}}};
        }
        if (id == "small")
            return thumbnail(arg, data);
        if (id == "rgba")
            return codec(arg, std::move(data));
        if (id == "checker" || id == "average" || id == "gray") {
            auto w = arg.at("width").get<uint32_t>(), h = arg.at("height").get<uint32_t>();
            if (!w || !h || w > STAR_DATA_LIMIT / 4 / h)
                return {RETAS_INVALID, {}};
            auto n = size_t(w) * h * 4;
            if (id == "checker") {
                data.resize(n);
                auto size = settings.at("squareSize").get<unsigned>();
                const auto originX = arg.value("x", 0u), originY = arg.value("y", 0u);
                auto light = std::stoul(settings.at("lightSquare").get<std::string>().substr(1), nullptr, 16);
                for (size_t i = 0; i < n; i += 4) {
                    auto px = i / 4;
                    auto rgb = ((((originX + px % w) / size) ^ ((originY + px / w) / size)) & 1) ? 0xd0d0d0u : light;
                    data[i] = uint8_t(rgb >> 16);
                    data[i + 1] = uint8_t(rgb >> 8);
                    data[i + 2] = uint8_t(rgb);
                    data[i + 3] = 255;
                }
            } else if (id == "average") {
                if (data.size() != n * 2)
                    return {RETAS_INVALID, {}};
                double amount = arg.at("parameters").value("amount", .5);
                if (!std::isfinite(amount) || amount < 0 || amount > 1)
                    return {RETAS_INVALID, {}};
                for (size_t i = 0; i < n; i += 4) {
                    auto a = data[i + 3] * (1. - amount), b = data[n + i + 3] * amount;
                    for (size_t j = 0; j < 3; ++j)
                        data[i + j] =
                            (a + b) > 0 ? uint8_t(std::round((a * data[i + j] + b * data[n + i + j]) / (a + b))) : 0;
                    data[i + 3] = uint8_t(std::round(a + b));
                }
                data.resize(n);
            } else {
                if (data.size() != n)
                    return {RETAS_INVALID, {}};
                for (size_t i = 0; i < n; i += 4)
                    data[i] = data[i + 1] = data[i + 2] =
                        uint8_t((54 * data[i] + 183 * data[i + 1] + 19 * data[i + 2] + 128) / 256);
            }
            return reply({{"width", w}, {"height", h}, {"format", "rgba8"}}, std::move(data));
        }
        if (id == "negative") {
            if (data.size() % 4)
                return {RETAS_INVALID, {}};
            invert(data);
            const auto n = data.size();
            return reply({{"format", "rgba8"}, {"bytes", n}}, std::move(data));
        }
        if (id == "marquee" || id == "chord") {
            if (arg.at("phase") == "cancel")
                return {};
            const auto& points = arg.at("points");
            if (points.empty())
                return {RETAS_INVALID, {}};
            if (id == "chord")
                return reply({{"points", Json::array({points.front(), points.back()})},
                              {"color", arg.at("color")},
                              {"width", arg.at("width")}});
            auto interval = [&](size_t i) {
                auto maximum = arg.at("paper").at(i).get<int>();
                if (maximum <= 0)
                    throw std::invalid_argument("Empty paper");
                auto at = [&](const auto& p) {
                    auto value = p.at(i).template get<double>();
                    if (!std::isfinite(value))
                        throw std::invalid_argument("Non-finite coordinate");
                    return int(std::clamp(value, 0., double(maximum - 1)));
                };
                int start = at(points.front()), end = at(points.back());
                return std::pair<int, int>{std::min(start, end), std::abs(end - start) + 1};
            };
            auto x = interval(0), y = interval(1);
            return reply(
                {{"selection",
                  {{"op", "rectangle"}, {"x", x.first}, {"y", y.first}, {"width", x.second}, {"height", y.second}}}});
        }
        if (id == "pressure") {
            auto points = arg.at("points");
            for (auto& point : points) {
                auto p = point.at(2).get<double>();
                if (settings.at("pressureEnabled") == true)
                    point[2] = std::pow(p, settings.at("exponent").get<double>());
            }
            return reply({{"points", points}});
        }
        if (id == "ink") {
            auto color = arg.at("color").get<uint64_t>();
            if (settings.at("inkMode") == "fixed") {
                uint64_t rgb = std::stoul(settings.at("inkColor").get<std::string>().substr(1), nullptr, 16);
                color = (color & 0xffff000000000000ull) | ((rgb >> 16) * 257) | (((rgb >> 8) & 255) * 257 << 16) |
                        ((rgb & 255) * 257 << 32);
            }
            return reply({{"points", arg.at("points")}, {"color", color}, {"width", settings.at("inkWidth")}});
        }
        auto project = request("project.get", Json::object());
        if (!project)
            return project;
        const auto session = Json::parse(project.packet.json).at("session");
        auto document = request("document.get", {{"session", session}});
        if (!document)
            return document;
        const auto d = Json::parse(document.packet.json);
        auto target = d.at("target");
        if (id == "inspect")
            return reply(
                {{"target", target},
                 {"message", settings.at("prefix").get<std::string>() + std::to_string(d.at("width").get<int>()) +
                                 " x " + std::to_string(d.at("height").get<int>()) + " px, " +
                                 std::to_string(d.at("layers").size()) + " layers"}});
        Json operation;
        if (id == "opacity")
            operation = {{"op", "layer"},
                         {"id", target.at("layer")},
                         {"opacity", int(std::round(arg.at("value").get<double>()))}};
        else if (id == "negativeMix") {
            const auto& layers = d.at("layers");
            auto at = std::find_if(layers.begin(), layers.end(),
                                   [&](const auto& layer) { return layer.at("id") == target.at("layer"); });
            if (at == layers.end())
                return {RETAS_STALE, {}};
            const bool update = at->contains("object");
            const auto amount = arg.at("value").get<double>() / 100.;
            operation = {{"op", "object"}, {"action", update ? "update" : "create"}, {"type", "negative"},
                         {"schema", 1},    {"value", {{"amount", amount}}},          {"offset", 0}};
            if (update) {
                auto original = request("object.get", {{"session", session}, {"target", target}});
                if (!original)
                    return original;
                auto binding = Json::parse(original.packet.json);
                if (binding.at("type") != "negative" || binding.at("schema") != 1)
                    return {STAR_UNSUPPORTED, {}};
                operation["id"] = binding.at("id");
                data = std::move(original.packet.data);
            } else {
                auto& plane = at->at("planes").at(at->at("activePlane").get<size_t>());
                auto input = request("document.read", {{"session", session},
                                                       {"target", target},
                                                       {"x", 0},
                                                       {"y", 0},
                                                       {"width", plane.at("width")},
                                                       {"height", plane.at("height")}});
                if (!input)
                    return input;
                data = std::move(input.packet.data);
            }
            // Always sample the original. Moving the slider back to zero
            // recovers the input even after a save and a plugin reload.
            for (size_t i = 0; i < data.size(); ++i)
                if (i % 4 != 3)
                    data[i] = uint8_t(std::round((1. - amount) * data[i] + amount * (255 - data[i])));
        } else if (id == "invert") {
            Json tile = {{"session", session},     {"target", target},        {"x", 0}, {"y", 0},
                         {"width", d.at("width")}, {"height", d.at("height")}};
            auto r = request("document.read", tile);
            if (!r)
                return r;
            data = std::move(r.packet.data);
            invert(data);
            operation = {{"op", "pixels"},           {"x", 0},     {"y", 0}, {"width", d.at("width")},
                         {"height", d.at("height")}, {"offset", 0}};
        } else
            return {STAR_UNSUPPORTED, {}};
        return request("document.edit",
                       {{"session", session},
                        {"target", target},
                        {"label", "Drawing lab"},
                        {"operations", Json::array({operation})}},
                       data);
    }
};
int32_t RETAS_CALL invoke(void* ptr, const star_packet_v2* p, star_reply_v2 send, void* user) noexcept {
    try {
        auto request = Json::parse(p->json, p->json + p->length);
        Data data;
        if (p->bytes)
            data.assign(p->data, p->data + p->bytes);
        auto r = static_cast<DrawingLab*>(ptr)->run(request.at("params"), std::move(data));
        auto status = r.packet.send(send, user);
        return status == RETAS_OK ? r.status : status;
    } catch (...) {
        return RETAS_INVALID;
    }
}
void RETAS_CALL shutdown(void* p) noexcept {
    delete static_cast<DrawingLab*>(p);
}
}  // namespace
extern "C" RETAS_EXPORT int32_t RETAS_CALL star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* out) {
    if (!star::compatible(host, out))
        return RETAS_INVALID;
    try {
        *out = {sizeof(*out), STAR_ABI_V2, new DrawingLab(*host), invoke, shutdown};
        return RETAS_OK;
    } catch (...) {
        return RETAS_FAILED;
    }
}
