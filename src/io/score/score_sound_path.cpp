#include "retas/score_sound.hpp"
#include "retas/native_preference_host.hpp"
#include <limits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace retas {
namespace {
void require(bool yes, const char* why) {
    if (!yes)
        throw std::invalid_argument(why);
}
void component(std::string_view text) {
    require(!text.empty(), "Empty Score sound path component");
    for (unsigned char c : text)
        require(c >= 32 && c != 127 && c != ':' && c != '/' && c != '\\', "Invalid Score sound path component");
}
std::string utf8(const std::filesystem::path& p) {
    const auto text = p.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
std::filesystem::path physical(const std::filesystem::path& p) {
    return std::filesystem::weakly_canonical(std::filesystem::absolute(p));
}
} // namespace
ScoreSoundPathEncoding normalize_score_sound_path_encoding(ScoreSoundPathEncoding encoding) {
#ifdef _WIN32
    if (!encoding.code_page)
        encoding.code_page = ::GetACP();
#endif
    switch (encoding.code_page) {
    case 20127:
    case 932:
    case 936:
    case 949:
    case 950:
    case 1252:
    case 65001:
        return encoding;
    default:
        throw std::invalid_argument("Unsupported Score sound code page");
    }
}
Bytes score_sound_relative_reference(const std::filesystem::path& score_file,
                                     const std::filesystem::path& audio_file,
                                     ScoreSoundPathEncoding encoding) {
    encoding = normalize_score_sound_path_encoding(encoding);
    const auto folder =
        physical(score_file.parent_path().empty() ? std::filesystem::current_path() : score_file.parent_path());
    // Resolve the parent, retaining a cached filename even after file removal.
    const auto target =
        physical(audio_file.parent_path().empty() ? std::filesystem::current_path() : audio_file.parent_path()) /
        audio_file.filename();
    const auto relative = target.lexically_relative(folder);
    require(!relative.empty() && !relative.is_absolute(), "Cannot form relative Score sound path");
    Bytes result;
    for (const auto& part : relative) {
        const auto text = utf8(part);
        component(text);
        const auto encoded = encode_native_preference_text(text, {encoding.code_page});
        constexpr auto field_max = std::numeric_limits<std::uint16_t>::max();
        const std::size_t prefix = result.empty() ? 0 : 1;
        require(result.size() + prefix <= field_max && encoded.size() <= field_max - result.size() - prefix,
                "Score sound reference exceeds RCString limit");
        if (prefix)
            result.push_back(':');
        result.insert(result.end(), encoded.begin(), encoded.end());
    }
    return result;
}
std::filesystem::path resolve_score_sound_reference(std::span<const std::uint8_t> reference,
                                                    const std::filesystem::path& score_file,
                                                    ScoreSoundPathEncoding encoding) {
    encoding = normalize_score_sound_path_encoding(encoding);
    require(!reference.empty() && reference.size() <= 65535, "Invalid Score sound reference length");
    const auto decoded = decode_native_preference_text(reference, {encoding.code_page});
    std::filesystem::path relative;
    std::size_t begin{};
    for (std::size_t i = 0; i <= decoded.size(); ++i)
        if (i == decoded.size() || decoded[i] == ':') {
            const auto part = std::string_view(decoded).substr(begin, i - begin);
            component(part);
            relative /=
                std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(part.data()), part.size()));
            begin = i + 1;
        }
    require(!relative.is_absolute(), "Unsupported absolute Score sound reference");
    return physical(score_file.parent_path() / relative);
}
} // namespace retas
