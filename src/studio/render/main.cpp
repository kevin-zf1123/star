#include "ipc.hpp"
#include <iostream>
int main(int argc, char** argv) {
    if (argc != 2 || std::string_view(argv[1]) != "--render-channel")
        return 2;
    try {
        return retas::studio::ipc::serve();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
