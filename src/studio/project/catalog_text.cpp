#include "cut_io.hpp"
#include "labels.hpp"
#include "retas/mn6_archive.hpp"
#include <algorithm>
#include <set>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__ANDROID__)
#include "../../platform/android.hpp"
#else
#include <iconv.h>
#endif

namespace retas::studio::cut_io {
namespace {
// Only used to compare paths already present on disk with a CF06 record.
// It must never supply a component for opening or creating a file.
std::string oem_name(std::string_view bytes, unsigned page) {
#ifdef _WIN32
    std::wstring text(bytes.size(), L'\0');
    if (bytes.empty() || bytes.size() > INT_MAX)
        return {};
    auto n = MultiByteToWideChar(page, 0, bytes.data(), int(bytes.size()), text.data(), int(text.size()));
    if (n <= 0)
        return {};
    text.resize(n);
    return utf8(fs::path(text));
#elif defined(__ANDROID__)
    try {
        return android::convert(bytes, page == 850 ? "CP850" : "CP437", "UTF-8");
    } catch (const std::invalid_argument&) {
        return {};
    }
#else
    auto codec = iconv_open("UTF-8", page == 850 ? "CP850" : "CP437");
    if (codec == reinterpret_cast<iconv_t>(-1))
        return {};
    std::string out(bytes.size() * 4, '\0');
    auto in = const_cast<char*>(bytes.data());
    auto dest = out.data();
    auto left = bytes.size(), room = out.size();
    auto n = iconv(codec, &in, &left, &dest, &room);
    iconv_close(codec);
    if (n || left)
        return {};
    out.resize(out.size() - room);
    return out;
#endif
}
std::string decode(std::string_view text, NativePreferenceEncoding enc) {
    return decode_native_preference_text({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, enc);
}
}  // namespace

std::optional<NativePreferenceEncoding> catalog_language(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 4 || !std::ranges::equal(bytes.first(4), ascii("CT06")))
        return {};
    try {
        const auto data = decode_mn6_archive(bytes);
        for (const auto& group : data.categories)
            for (const auto& row : group) {
                if (row.name.empty())
                    continue;
                // Anchors are the native descriptive fields from the scene
                // header. A valid byte sequence alone cannot tell GBK and
                // Shift-JIS apart.
                for (auto pair : {std::pair{936u, "构图"},
                                  {936u, "动画"},
                                  {936u, "原画"},
                                  {936u, "色指定"},
                                  {932u, "レイアウト"},
                                  {932u, "原画"},
                                  {932u, "動画"},
                                  {950u, "動畫"},
                                  {950u, "原畫"}}) {
                    try {
                        if (decode_native_preference_text(row.name, {pair.first}) == pair.second)
                            return NativePreferenceEncoding{pair.first};
                    } catch (const std::invalid_argument&) {
                    }
                }
            }
    } catch (const FormatError&) {
        // A legacy or partial MN6 is not required to read a UTF-8 cut.
    } catch (const std::invalid_argument&) {
    } catch (const std::length_error&) {
    }
    return {};
}
std::string catalog_text(std::string_view bytes, NativePreferenceEncoding enc) {
    // Permit a Unicode member next to legacy records. Prefer the project's
    // selected code page when the name is ambiguous.
    try {
        return decode(bytes, enc);
    } catch (const std::invalid_argument&) {
        if (enc.code_page == 65001 || enc.code_page == 20127)
            throw;
        return decode(bytes, {65001});
    }
}
CatalogName catalog_name(std::string_view raw, const fs::path& parent, NativePreferenceEncoding enc) {
    auto display = catalog_text(raw, enc);
    if (std::ranges::all_of(raw, [](unsigned char c) { return c < 128; }))
        return {display, display};
    auto present = [&](const std::string& name) {
        if (name.empty())
            return false;
        std::error_code ec;
        fs::path leaf;
        try {
            leaf = artwork_name(name);
        } catch (const std::invalid_argument&) {
            return false;
        }
        return fs::is_regular_file(fs::symlink_status(parent / leaf, ec));
    };
    if (present(display))
        return {display, display};
    if (enc.code_page != 65001) {
        try {
            auto alternate = decode(raw, {65001});
            if (present(alternate))
                return {alternate, alternate};
        } catch (const std::invalid_argument&) {
        }
    }
    std::set<std::string> matches;
    for (auto page : {850u, 437u}) {
        auto name = oem_name(raw, page);
        if (present(name))
            matches.insert(std::move(name));
    }
    if (matches.size() == 1)
        return {*matches.begin(), display};
    return {display, display};
}
}  // namespace retas::studio::cut_io
