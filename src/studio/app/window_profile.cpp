#ifndef RETAS_MOBILE
#include "window_profile.hpp"
#include <iostream>
#include <utility>

namespace retas::studio {
int run_desktop(const spiderui::WindowOptions& options, spiderui::Callbacks callbacks,
                const std::filesystem::path& profile) {
    if (options.hidden || profile.empty())
        return spiderui::run(options, std::move(callbacks));
    auto placement = read_window_placement(profile);
    const auto result = spiderui::run(options, std::move(callbacks), placement);
    if (result == 0 && placement.valid()) {
        try {
            save_window_placement(profile, placement);
        } catch (const std::exception& e) {
            // A disconnected settings volume must not block a normal quit.
            std::cerr << "Unable to save the window position: " << e.what() << '\n';
        }
    }
    return result;
}
}  // namespace retas::studio
#endif
