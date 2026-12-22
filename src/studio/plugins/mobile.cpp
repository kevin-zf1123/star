#include "retas/studio/plugins.hpp"
#include <stdexcept>

namespace retas::studio {
struct Plugins::State {};
Plugins::Plugins(PluginActions, std::filesystem::path) {
}
Plugins::~Plugins() = default;
void Plugins::scan(const std::filesystem::path&) {
    throw std::logic_error("Desktop plug-ins require a desktop host");
}
std::vector<PluginInfo> Plugins::entries() const {
    return {};
}
std::vector<Control> Plugins::controls() const {
    return {};
}
void Plugins::enable(std::string_view, unsigned, PluginMode) {
    throw std::logic_error("Desktop plug-ins require a desktop host");
}
void Plugins::disable(std::string_view) {
}
int Plugins::activate(std::string_view, unsigned, double) {
    return RETAS_DENIED;
}
}  // namespace retas::studio
