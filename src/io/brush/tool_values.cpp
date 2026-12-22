#include "tool_values.hpp"
#include "../../tools/object_targets.hpp"
#include "retas/archive.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace retas::studio::parameters {
namespace {
using J = nlohmann::ordered_json;
constexpr const char* suffixes[] = {"Red", "Green", "Blue"};
constexpr std::array ruler_units{0, 1, 2, 3, 4, 5, 6, 100, 101};
void require(bool test) {
    if (!test)
        throw std::invalid_argument("brush.sut_invalid");
}
double number(const J& input, double lo, double hi, bool integral = false) {
    require(input.is_number() || input.is_boolean());
    auto v = input.is_boolean() ? double(input.get<bool>()) : input.get<double>();
    require(std::isfinite(v) && v >= lo && v <= hi && (!integral || std::trunc(v) == v));
    return v;
}
}  // namespace
void read(const J& row, ToolParameters& settings) {
    require(row.is_object());
    if (auto entry = row.find("IncludeFillColor"); entry != row.end()) {
        if (entry->is_binary()) {
            Reader in(entry->get_binary());
            require(in.u32() == 12);
            const auto count = in.u32(), stride = in.u32();
            require(count <= settings.boundary_colors.size() && stride >= 14 && stride <= 256 &&
                    in.remaining() == count * stride);
            for (auto& item : settings.boundary_colors)
                item.disabled = true;
            for (unsigned i = 0; i < count; ++i) {
                auto& color = settings.boundary_colors[i];
                for (auto& channel : color.color.channels)
                    channel = in.u32();
                color.disabled = in.u16() != 0;
                in.take(stride - 14);
            }
        } else {
            require(entry->is_array() && entry->size() == settings.boundary_colors.size());
            for (unsigned i = 0; i < settings.boundary_colors.size(); ++i) {
                const auto& value = entry->at(i);
                auto& color = settings.boundary_colors[i];
                require(value.is_array() && value.size() == 4);
                for (unsigned k = 0; k < 3; ++k)
                    color.color.channels[k] = std::uint32_t(number(value[k], 0, UINT32_MAX, true));
                color.disabled = number(value[3], 0, 1, true);
            }
        }
    }
    for (const auto& field : fields()) {
        auto it = row.find(field.wire);
        if (it == row.end() && !std::holds_alternative<ToolColor Options::*>(field.member))
            continue;
        std::visit(
            [&](auto member) {
                auto& dest = settings.*member;
                using T = std::remove_reference_t<decltype(dest)>;
                if constexpr (std::is_same_v<T, ToolColor>) {
                    for (unsigned n = 0; n < 3; ++n)
                        if (auto value = row.find(std::string(field.wire) + suffixes[n]); value != row.end())
                            dest.channels[n] =
                                static_cast<std::uint32_t>(std::int64_t(number(*value, INT32_MIN, UINT32_MAX, true)));
                } else if constexpr (std::is_same_v<T, ToolMeasure>) {
                    dest.value = number(*it, 0., double(INT32_MAX));
                    if (auto unit = row.find(std::string(field.wire) + "Unit"); unit != row.end())
                        dest.unit = int(number(*unit, 0, 8, true));
                } else if constexpr (std::is_same_v<T, std::string>) {
                    require(it->is_string());
                    dest = it->get<std::string>();
                    require(dest.size() <= 4096 && dest.find('\0') == std::string::npos);
                } else if (field.member == Member{&Options::tick_unit}) {
                    const auto n = int(number(*it, 0, 101, true));
                    auto unit = std::ranges::find(ruler_units, n);
                    require(unit != ruler_units.end());
                    settings.tick_unit = int(unit - ruler_units.begin());
                } else {
                    dest = static_cast<T>(number(*it, field.lo, field.hi, std::is_integral_v<T>));
                }
            },
            field.member);
    }
    if (row.contains("ObjectSelectable"))
        settings.object_targets = objects::targets(settings.object_targets);
    if (!row.contains("ObjectOperationAtBlank2")) {
        if (row.contains("ObjectOperationAtBlank"))
            settings.blank_gestures = settings.blank_actions;
        if (row.contains("ObjectAllLayer")) {
            if (settings.object_all)
                settings.blank_gestures |= objects::switch_layer;
            else
                settings.blank_gestures &= ~objects::switch_layer;
        }
    }
}
J write(const ToolParameters& settings, const ToolRecipe* recipe, Form form) {
    static const ToolParameters defaults;
    J row = J::object();
    if (!recipe && settings.boundary_colors != defaults.boundary_colors) {
        J colors = J::array();
        for (auto& item : settings.boundary_colors) {
            auto& c = item.color.channels;
            colors.push_back({c[0], c[1], c[2], item.disabled});
        }
        row["IncludeFillColor"] = std::move(colors);
    }
    if (recipe && (form == Form::Flood || recipe->area == AreaRule::Enclosed) &&
        (recipe->tool == Tool::SelectRegion || recipe->tool == Tool::FillRegion)) {
        Writer w;
        w.u32(12);
        w.u32(unsigned(settings.boundary_colors.size()));
        w.u32(14);
        for (const auto& item : settings.boundary_colors) {
            for (auto channel : item.color.channels)
                w.u32(channel);
            w.u16(item.disabled);
        }
        row["IncludeFillColor"] = J::binary({w.data.begin(), w.data.end()});
    }
    for (const auto& field : fields()) {
        if (recipe && !field.applies(*recipe, form))
            continue;
        std::visit(
            [&](auto member) {
                const auto& source = settings.*member;
                if (!recipe && source == defaults.*member)
                    return;
                using T = std::remove_cvref_t<decltype(source)>;
                if constexpr (std::is_same_v<T, ToolColor>) {
                    for (unsigned n = 0; n < 3; ++n)
                        row[std::string(field.wire) + suffixes[n]] = source.channels[n];
                } else if constexpr (std::is_same_v<T, ToolMeasure>) {
                    if (member == &Options::particle_limit && !source.value && recipe)
                        return;
                    row[field.wire] = source.value;
                    row[std::string(field.wire) + "Unit"] = source.unit;
                } else if constexpr (std::is_same_v<T, std::string>) {
                    if (!source.empty())
                        row[field.wire] = source;
                } else if (field.member == Member{&Options::tick_unit})
                    row[field.wire] = ruler_units.at(std::size_t(settings.tick_unit));
                else if constexpr (std::is_same_v<T, bool>)
                    row[field.wire] = int(source);
                else
                    row[field.wire] = source;
            },
            field.member);
    }
    return row;
}
}  // namespace retas::studio::parameters
