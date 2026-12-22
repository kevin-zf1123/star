#include "print.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../paths.hpp"
#include <SDL3/SDL.h>
#include <chrono>
namespace retas::studio::print {
bool present(const Book& book) {
    // Leave printer choice and authorization to the desktop PDF viewer.
    std::unique_ptr<char, decltype(&SDL_free)> root(SDL_GetPrefPath(nullptr, "STAR"), SDL_free);
    if (!root)
        return false;
    auto dir = path_of(root.get()) / "Print";
    fs::create_directories(dir);
    auto filename =
        dir / ("print-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".pdf");
    storage_detail::write_new_checked(filename, book.pdf(), {});
    std::string url = "file://";
    constexpr char digits[] = "0123456789ABCDEF";
    for (unsigned char c : utf8(filename)) {
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '/' || c == '.' ||
            c == '_' || c == '-')
            url += char(c);
        else {
            url += '%';
            url += digits[c >> 4];
            url += digits[c & 15];
        }
    }
    return SDL_OpenURL(url.c_str());
}
}  // namespace retas::studio::print
