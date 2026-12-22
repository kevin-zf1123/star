#pragma once
#include <nlohmann/json.hpp>
#include <charconv>
#include <set>
#include <string_view>
#include <vector>

namespace retas::studio::exchange {
using Json = nlohmann::ordered_json;

// A JSON integer outside int64/uint64 would otherwise become a floating
// value, changing e.g. an unrelated drawing identifier on re-export.
// Syntax is validated by the JSON reader. Skip quoted strings and treat a
// complete decimal or exponent as one token, regardless of its digit count.
inline void check_integer_tokens(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] == '"') {
            ++i;
            while (i < text.size()) {
                const char c = text[i++];
                if (c == '"')
                    break;
                if (c == '\\' && i < text.size())
                    ++i;
            }
        } else if (text[i] == '-' || (text[i] >= '0' && text[i] <= '9')) {
            const auto start = i;
            i = text.find_first_not_of("-0123456789.+eE", i);
            if (i == text.npos)
                i = text.size();
            const auto token = text.substr(start, i - start);
            if (token.find_first_of(".eE") != token.npos)
                continue;
            const auto* first = token.data();
            const auto* last = first + token.size();
            std::int64_t s;
            std::uint64_t u;
            auto parsed = *first == '-' ? std::from_chars(first, last, s) : std::from_chars(first, last, u);
            if (parsed.ec == std::errc::result_out_of_range)
                throw std::invalid_argument("JSON integer outside the supported 64-bit range");
        } else
            ++i;
    }
}
// Importers edit a subset of the source object. Silently folding repeated
// names into a single property would also change data the editor never owns.
inline Json parse(std::string_view bytes) {
    check_integer_tokens(bytes);
    std::vector<std::set<std::string>> keys;
    return Json::parse(bytes.begin(), bytes.end(), [&](int, Json::parse_event_t event, Json& item) {
        using E = Json::parse_event_t;
        if (event == E::object_start)
            keys.emplace_back();
        else if (event == E::object_end)
            keys.pop_back();
        else if (event == E::key && !keys.back().insert(item.get<std::string>()).second)
            throw std::invalid_argument("Duplicate JSON member");
        return true;
    });
}
}  // namespace retas::studio::exchange
