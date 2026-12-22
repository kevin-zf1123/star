#include "retas/text_font_backend.hpp"
#include <iostream>
#include <stdexcept>

int main() {
    if (retas::text_font_backend_available()) {
        std::cerr << "disabled font capability reported available\n";
        return 1;
    }
    try {
        retas::TextFontBackend backend;
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find("unavailable") != std::string::npos) {
            std::cout << "2 unavailable Text font checks passed\n";
            return 0;
        }
    }
    std::cerr << "disabled font constructor did not fail explicitly\n";
    return 1;
}
