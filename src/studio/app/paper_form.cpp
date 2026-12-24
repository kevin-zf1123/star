#include "cut_dialog.hpp"
#include "../strict_json.hpp"
#include "rgb_hex.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using exchange::Json;

double positive(std::string_view text) {
    double value{};
    // Accept the decimal separator used by either software keyboard.
    std::string input(text);
    std::ranges::replace(input, ',', '.');
    std::istringstream stream(input);
    stream.imbue(std::locale::classic());
    if (!(stream >> value) || !(stream >> std::ws).eof() || !std::isfinite(value) || value <= 0)
        throw std::invalid_argument("paper.positive");
    return value;
}
std::string number(double n) {
    char text[64];
    auto [end, ec] = std::to_chars(text, text + sizeof(text), n, std::chars_format::general, 12);
    if (ec != std::errc{})
        throw std::invalid_argument("paper.positive");
    return {text, end};
}
void valid_name(std::string_view name) {
    const auto control = [](unsigned char c) { return c < 32; };
    if (name.size() > 255 || name.find_first_not_of(' ') == name.npos || std::ranges::any_of(name, control))
        throw std::invalid_argument("paper.invalid_name");
}
}  // namespace

CutSpec PaperPreset::spec() const {
    if (!(unit == 0 || unit == 1 || unit == 2 || unit == 3 || unit == 5) || !std::isfinite(dpi) || dpi <= 0 ||
        !std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
        (unit == 0 && (width != std::round(width) || height != std::round(height))) ||
        expression > ExpressionColor::Monochrome || layers > PaperTemplate::AnimationLines ||
        (color && *color > 0xffffff))
        throw std::invalid_argument("paper.positive");
    BaseInfo measured;
    measured.dpi = dpi;
    measured.lengths[0] = {width, unit, dpi};
    measured.lengths[1] = {height, unit, dpi};
    CutSpec out;
    out.width = measured.width();
    out.height = measured.height();
    out.vector = vector;
    out.dpi = dpi;
    out.paper.dimensions = std::array{measured.lengths[0], measured.lengths[1]};
    out.paper.expression = expression;
    out.paper.layers = layers;
    out.paper.rgb = color;
    out.paper.separate_layer = !clip && !spider && color && *color != 0xffffff;
    out.paper.profile.working = profile;
    return out;
}
PaperPreset CutWindow::single_preset() const {
    PaperPreset preset;
    preset.name = paper.name;
    preset.width = positive(fields[3]);
    preset.height = positive(fields[4]);
    preset.dpi = positive(fields[5]);
    preset.unit = paper.unit;
    preset.expression = paper.expression;
    preset.layers = paper.layers;
    preset.vector = vector;
    preset.clip = films.format == FilmPicker::clip_format;
    preset.spider = films.format == FilmPicker::spider_format;
    preset.profile = paper.profile;
    if (paper.paper) {
        preset.color = rgb_hex::parse_color(paper.hex);
        if (!preset.color)
            throw std::invalid_argument("display.bad_color");
    }
    return preset;
}
void CutWindow::apply_paper(const PaperPreset& preset) {
    preset.spec();
    fields[3] = number(preset.width);
    fields[4] = number(preset.height);
    fields[5] = number(preset.dpi);
    vector = preset.vector;
    films.format = preset.spider ? FilmPicker::spider_format : preset.clip ? FilmPicker::clip_format : 0;
    paper.unit = preset.unit;
    paper.expression = preset.expression;
    paper.layers = preset.layers;
    paper.paper = preset.color.has_value();
    paper.hex = rgb_hex::hex(preset.color.value_or(0xffffff));
    paper.profile = preset.profile;
    paper.standard = 0;
    paper.remove_pending = false;
    error.clear();
}

std::filesystem::path PaperForm::path(const std::filesystem::path& settings) {
    if (settings.empty())
        return {};
    auto file = settings;
    return file.replace_extension(".paper.json");
}
std::vector<PaperPreset> PaperForm::read(const std::filesystem::path& file) {
    if (file.empty() || !is_regular_file(file) || file_size(file) > 32 * 1024 * 1024)
        throw std::invalid_argument("paper.bad_preset");
    const auto bytes = read_file(file);
    const auto json = exchange::parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (json.value("format", "") != "STAR-Paper-1" || !json.at("presets").is_array())
        throw std::invalid_argument("paper.bad_preset");
    std::vector<PaperPreset> result;
    std::set<std::string> names;
    for (const auto& item : json.at("presets")) {
        auto& p = result.emplace_back();
        p.name = item.at("name").get<std::string>();
        valid_name(p.name);
        if (!names.insert(p.name).second)
            throw std::invalid_argument("paper.bad_preset");
        p.width = item.at("width").get<double>();
        p.height = item.at("height").get<double>();
        p.dpi = item.at("dpi").get<double>();
        auto option = [&](const char* key, unsigned last) {
            const auto& n = item.at(key);
            if (!n.is_number_unsigned() || n.get<std::uint64_t>() > last)
                throw std::invalid_argument("paper.bad_preset");
            return n.get<unsigned>();
        };
        p.unit = static_cast<int>(option("unit", 5));
        p.vector = item.at("vector").get<bool>();
        p.clip = item.at("clip").get<bool>();
        p.spider = item.value("spider", false);
        p.expression = ExpressionColor(option("expression", unsigned(ExpressionColor::Monochrome)));
        p.layers = PaperTemplate(option("layers", unsigned(PaperTemplate::AnimationLines)));
        if (!item.at("paper").is_null()) {
            p.color = rgb_hex::parse_color(item.at("paper").get<std::string>());
            if (!p.color)
                throw std::invalid_argument("paper.bad_preset");
        }
        if (item.contains("icc")) {
            const auto& profile = item.at("icc");
            if (!profile.is_array())
                throw std::invalid_argument("paper.bad_preset");
            for (const auto& channel : profile) {
                if (!channel.is_number_unsigned() || channel.get<std::uint64_t>() > 255)
                    throw std::invalid_argument("paper.bad_preset");
                p.profile.push_back(channel.get<std::uint8_t>());
            }
        }
        validate_profile(p.spec().paper.profile);
    }
    return result;
}
void PaperForm::write(const std::filesystem::path& file, std::span<const PaperPreset> presets) {
    Json items = Json::array();
    for (auto& p : presets) {
        valid_name(p.name);
        validate_profile(p.spec().paper.profile);
        Json entry{{"name", p.name},
                   {"width", p.width},
                   {"height", p.height},
                   {"dpi", p.dpi},
                   {"unit", p.unit},
                   {"vector", p.vector},
                   {"clip", p.clip},
                   {"spider", p.spider},
                   {"expression", unsigned(p.expression)},
                   {"layers", unsigned(p.layers)},
                   {"paper", p.color ? Json(rgb_hex::hex(*p.color)) : Json(nullptr)}};
        if (!p.profile.empty())
            entry["icc"] = p.profile;
        items.push_back(std::move(entry));
    }
    if (file.empty())
        return;
    if (is_symlink(file))
        throw std::invalid_argument("paper.bad_preset");
    const Json json{{"format", "STAR-Paper-1"}, {"presets", std::move(items)}};
    auto text = json.dump();
    if (text.size() > 32 * 1024 * 1024)
        throw std::invalid_argument("paper.bad_preset");
    if (file.has_parent_path())
        create_directories(file.parent_path());
    write_file_atomic(file, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}
}  // namespace retas::studio
