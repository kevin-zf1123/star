#include "preferences.hpp"
#include <functional>

namespace retas::studio::sdk {
namespace {
void label(const Json& value, size_t max = 256) {
    if (value.is_string()) {
        string(value, max);
        return;
    }
    fields(value, {"en", "zh-Hans", "ja"});
    require(!value.empty(), "Missing setting label");
    for (const auto& translation : value)
        string(translation, max);
}
void sequence(const Json& items, size_t max) {
    require(items.is_array() && !items.empty() && items.size() <= max, "Invalid preference list");
}
void scalar(const Json& field, const Json& value) {
    auto type = string(field.at("type"), 16);
    if (type == "boolean") {
        boolean(value);
        return;
    }
    if (type == "string") {
        auto text = string(value, field.value("maxLength", 4096u), !field.value("required", false));
        if (field.at("ux").at("control") == "color")
            require(text.size() == 7 && text.front() == '#' &&
                        text.find_first_not_of("0123456789ABCDEFabcdef", 1) == text.npos,
                    "Expected #RRGGBB");
        return;
    }
    require(type == "integer" || type == "number", "Unknown setting type");
    if (type == "integer")
        require(value.is_number_integer(), "Expected an integer setting");
    auto lo = field.value("min", -1e9), hi = field.value("max", 1e9);
    auto n = real(value, lo, hi);
    if (field.contains("step")) {
        const double index = (n - field.value("min", 0.)) / field.at("step").get<double>();
        require(std::abs(index - std::round(index)) <= 1e-6, "Value outside step interval");
    }
}
void normalize(Json& field, unsigned grants) {
    fields(field, {"key", "title", "type", "default", "min", "max", "step", "maxLength", "required", "choices", "ux"});
    identifier(field.at("key"));
    label(field.at("title"));
    const auto type = identifier(field.at("type"));
    const bool numeric = type == "integer" || type == "number";
    require(numeric || type == "boolean" || type == "string", "Unknown preference type");
    if (!field.contains("ux"))
        field["ux"] = Json::object();
    auto& ux = field.at("ux");
    fields(ux, {"control", "help", "placeholder", "unit", "visibleWhen", "enabledWhen"});
    if (!ux.contains("control"))
        ux["control"] = field.contains("choices") ? "select"
                        : type == "boolean"       ? "toggle"
                        : numeric                 ? "number"
                                                  : "text";
    const auto control = identifier(ux.at("control"));
    if (ux.contains("help"))
        label(ux.at("help"), 512);
    if (ux.contains("unit")) {
        require(numeric && !field.contains("choices"), "Units need a numeric control");
        label(ux.at("unit"), 24);
    }
    if (ux.contains("placeholder")) {
        require(control == "text" || control == "file" || control == "folder" || control == "number",
                "Invalid placeholder");
        label(ux.at("placeholder"), 160);
    }
    if (field.contains("required")) {
        require(type == "string", "Only text can require a nonempty value");
        boolean(field.at("required"));
    }
    if (field.contains("maxLength")) {
        require(type == "string", "Only strings have a length");
        number(field.at("maxLength"), 4096, 1);
    }
    for (auto name : {"min", "max", "step"})
        if (field.contains(name)) {
            require(numeric, "Bounds need a numeric setting");
            if (type == "integer")
                require(field.at(name).is_number_integer(), "Expected integer bounds");
            real(field.at(name));
        }
    auto lo = field.value("min", -1e9), hi = field.value("max", 1e9);
    require(hi > lo, "Invalid setting range");
    if (field.contains("step")) {
        const auto step = real(field.at("step"), 1e-9);
        require((hi - lo) / step <= 1e12, "Too many setting increments");
    }
    if (control == "select" || control == "segments") {
        const auto& choices = field.at("choices");
        sequence(choices, control == "segments" ? 6 : 128);
        std::vector<Json> seen;
        for (auto& choice : choices) {
            fields(choice, {"title", "value"});
            label(choice.at("title"));
            const auto& option = choice.at("value");
            scalar(field, option);
            require(std::ranges::find(seen, option) == seen.end(), "Duplicate preference option");
            seen.push_back(option);
        }
    } else {
        require(!field.contains("choices"), "Choices need a select or segments control");
        if (control == "slider") {
            require(numeric && field.contains("min") && field.contains("max"), "Slider needs numeric bounds");
            if (field.contains("step")) {
                auto steps = (hi - lo) / field.at("step").get<double>();
                require(steps >= 1 && steps <= 1e8 && std::abs(steps - std::round(steps)) <= 1e-6,
                        "Slider step must cover the full range");
            }
        } else if (control == "number")
            require(numeric, "Number control needs a numeric field");
        else if (control == "toggle")
            require(type == "boolean", "Toggle needs a boolean field");
        else {
            require(type == "string" &&
                        (control == "text" || control == "color" || control == "file" || control == "folder"),
                    "Unknown preference control or incompatible type");
            if (control == "file" || control == "folder")
                require(grants & (STAR_FILE_READ | STAR_FILE_WRITE), "A path picker needs a file grant");
        }
    }
    validate_preference(field, field.at("default"));
}
}  // namespace
std::string preference_text(const Json& value, std::string_view language) {
    if (value.is_string())
        return value.get<std::string>();
    if (value.contains(language))
        return value.at(language).get<std::string>();
    if (value.contains("en"))
        return value.at("en").get<std::string>();
    return value.begin().value().get<std::string>();
}
bool preference_condition(const Json& ux, std::string_view name, const Json& values) {
    if (!ux.contains(name))
        return true;
    const auto& rule = ux.at(name);
    return values.at(rule.at("key").get<std::string>()) == rule.at("equals");
}
void validate_preference(const Json& field, const Json& value) {
    scalar(field, value);
    if (field.contains("choices"))
        require(std::ranges::any_of(field.at("choices"), [&](auto& option) { return option.at("value") == value; }),
                "Unknown preference choice");
}
std::shared_ptr<const PreferenceSchema> preference_schema(const Json& raw, unsigned grants) {
    fields(raw, {"version", "title", "panels"});
    require(grants & RETAS_UI, "A preference panel requires ui");
    auto schema = std::make_shared<PreferenceSchema>();
    schema->version = unsigned(number(raw.at("version"), UINT32_MAX, 1));
    if (raw.contains("title")) {
        label(raw.at("title"));
        schema->title = raw.at("title");
    }
    schema->panels = raw.at("panels");
    sequence(schema->panels, 16);
    std::set<std::string> panels;
    for (auto& panel : schema->panels) {
        fields(panel, {"id", "title", "description", "sections"});
        require(panels.insert(identifier(panel.at("id"))).second, "Duplicate preference panel");
        label(panel.at("title"));
        if (panel.contains("description"))
            label(panel.at("description"), 512);
        auto& sections = panel.at("sections");
        sequence(sections, 32);
        for (auto& section : sections) {
            fields(section, {"title", "items"});
            if (section.contains("title"))
                label(section.at("title"));
            auto& items = section.at("items");
            sequence(items, 128);
            for (auto& field : items) {
                require(schema->items.size() < 256, "Too many preference fields", STAR_LIMIT);
                normalize(field, grants);
                auto key = identifier(field.at("key"));
                require(schema->items.emplace(key, field).second, "Duplicate preference key");
                schema->defaults[key] = field.at("default");
            }
        }
    }
    std::set<std::string> complete, in_progress;
    std::function<void(const std::string&)> visit = [&](const std::string& key) {
        if (complete.contains(key))
            return;
        require(in_progress.insert(key).second, "Preference condition cycle");
        auto& ux = schema->items.at(key).at("ux");
        for (auto name : {"visibleWhen", "enabledWhen"})
            if (ux.contains(name)) {
                auto& rule = ux.at(name);
                fields(rule, {"key", "equals"});
                auto dep = identifier(rule.at("key"));
                auto it = schema->items.find(dep);
                require(it != schema->items.end(), "Missing preference dependency");
                require(it->second.at("type") == "boolean" || it->second.contains("choices"),
                        "A condition needs a toggle or choice");
                validate_preference(it->second, rule.at("equals"));
                visit(dep);
            }
        in_progress.erase(key);
        complete.insert(key);
    };
    for (auto& [key, _] : schema->items)
        visit(key);
    (void)schema->encode(schema->defaults);
    return schema;
}
std::string PreferenceSchema::encode(const Json& values) const {
    require(values.is_object() && values.size() == items.size(), "Incomplete preference snapshot");
    for (auto& [key, field] : items)
        validate_preference(field, values.at(key));
    auto record = Json{{"version", version}, {"values", values}}.dump();
    require(record.size() <= preference_limit, "Preference snapshot too large", STAR_LIMIT);
    return record;
}
Json PreferenceSchema::resolve(std::string_view saved) const {
    auto values = defaults;
    if (saved.empty())
        return values;
    try {
        auto record = parse(saved, preference_limit);
        if (number(record.at("version")) != version || !record.at("values").is_object())
            return values;
        const auto& stored = record.at("values");
        for (auto& [key, field] : items) {
            if (!stored.contains(key))
                continue;
            try {
                validate_preference(field, stored.at(key));
                values[key] = stored.at(key);
            } catch (const Error&) { /* An invalid old field falls back independently. */
            }
        }
        if (Json{{"version", version}, {"values", values}}.dump().size() > preference_limit)
            return defaults;
        return values;
    } catch (const Error&) {
        return defaults;
    } catch (const Json::exception&) {
        return defaults;
    }
}
PluginPreferences preference_records(const Json& raw) {
    PluginPreferences records;
    if (!raw.is_object())
        return records;
    for (auto& [id, entry] : raw.items()) {
        if (!entry.is_object() || id.empty() || id.size() > 128)
            continue;
        auto record = entry.dump();
        if (record.size() <= preference_limit)
            records.emplace(id, std::move(record));
    }
    return records;
}
}  // namespace retas::studio::sdk
