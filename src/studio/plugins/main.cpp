#include "bridge.hpp"
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 2 || std::string_view(argv[1]) != "--plugin-channel")
        return 2;
    try {
        return retas::studio::extension::serve();
    } catch (...) {
        return 1;
    }
}
