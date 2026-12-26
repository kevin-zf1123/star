#pragma once
#include "retas/studio/plugins.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <set>

namespace retas::studio::sdk {
using Json = nlohmann::json;
using namespace std::string_view_literals;

struct Error : std::runtime_error {
    int status;
    Json details;
    Error(int code, std::string why, Json extra = Json::object())
        : std::runtime_error(std::move(why)), status(code), details(std::move(extra)) {}
};
inline void require(bool ok, std::string_view message, int code = RETAS_INVALID) {
    if (!ok)
        throw Error(code, std::string(message));
}
inline void grant(const PluginCaller& caller, unsigned bits) {
    require(caller.has(bits), "Missing grant", RETAS_DENIED);
}
inline void fields(const Json& obj, std::initializer_list<std::string_view> allowed) {
    require(obj.is_object(), "Expected an object");
    for (auto it = obj.begin(); it != obj.end(); ++it)
        require(std::find(allowed.begin(), allowed.end(), it.key()) != allowed.end(), "Unknown field");
}
inline std::string string(const Json& value, size_t max = 4096, bool empty = false) {
    require(value.is_string(), "Expected a string");
    const auto& s = value.get_ref<const std::string&>();
    require((empty || !s.empty()) && s.size() <= max && !s.contains('\0'), "Invalid string");
    return s;
}
inline std::string identifier(const Json& v) {
    auto s = string(v, 128);
    require(s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == s.npos,
            "Invalid identifier");
    return s;
}
inline bool boolean(const Json& b) {
    require(b.is_boolean(), "Expected a boolean");
    return b.get<bool>();
}
inline uint64_t number(const Json& n, uint64_t maximum = UINT64_MAX, uint64_t minimum = 0) {
    require(n.is_number_integer() && (n.is_number_unsigned() || n.get<int64_t>() >= 0), "Expected unsigned integer");
    auto value = n.get<uint64_t>();
    require(value >= minimum && value <= maximum, "Integer out of range");
    return value;
}
inline double real(const Json& n, double lo = -1e9, double hi = 1e9) {
    require(n.is_number(), "Expected a number");
    auto value = n.get<double>();
    require(std::isfinite(value) && value >= lo && value <= hi, "Number out of range");
    return value;
}
inline star::Result result(const Json& value, std::vector<uint8_t> bytes = {}, int status = RETAS_OK) {
    require(value.is_object(), "Expected result object");
    auto json = value.dump();
    require(json.size() <= STAR_JSON_LIMIT && bytes.size() <= STAR_DATA_LIMIT, "Reply too large", STAR_LIMIT);
    return {status, {std::move(json), std::move(bytes)}};
}
inline star::Result failure(int status, const char* why) {
    return result({{"message", std::string(why).substr(0, 1024)}}, {}, status);
}
template <class F> star::Result checked(F fn) noexcept {
    try {
        return fn();
    } catch (const Error& e) {
        try {
            return result({{"message", e.what()}, {"details", e.details}}, {}, e.status);
        } catch (...) {
        }
    } catch (const Json::exception&) {
        return {RETAS_INVALID, {R"({"message":"Invalid JSON or missing field"})", {}}};
    } catch (const std::out_of_range&) {
        return {RETAS_INVALID, {R"({"message":"Index out of range"})", {}}};
    } catch (const std::invalid_argument& e) {
        try {
            return failure(RETAS_INVALID, e.what());
        } catch (...) {
        }
    } catch (const std::exception& e) {
        try {
            return failure(RETAS_FAILED, e.what());
        } catch (...) {
        }
    } catch (...) {
    }
    return {RETAS_FAILED, {}};
}
std::vector<uint8_t> read_packet_file(const std::filesystem::path&, size_t limit);
Json parse(std::string_view text, size_t limit = STAR_JSON_LIMIT);
star::Packet copy(const star_packet_v2*);
unsigned grants(const Json& list);
unsigned grant_list(std::string_view csv);
std::vector<std::string> grant_names(unsigned mask);
std::vector<std::string> slots();
void manifest(PluginInfo&, const Json&);
void dependencies(const PluginInfo&, std::span<const Contribution>);
Json arguments(const Contribution&, Json input);
unsigned phase_grants(std::string_view kind);
uint64_t activation_watermark() noexcept;
}  // namespace retas::studio::sdk
