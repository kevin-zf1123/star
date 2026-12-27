#include "retas/studio/plugins.hpp"
#include <stdexcept>

namespace retas::studio {
struct Plugins::State {};
Plugins::Plugins(PluginActions, std::filesystem::path, bool) {
}
Plugins::~Plugins() = default;
void Plugins::scan(const std::filesystem::path&) {
    throw std::logic_error("Desktop plug-ins require a desktop host");
}
void Plugins::configure(const PluginPreferences&) {
}
const std::filesystem::path& Plugins::directory() const {
    return executable();
}
void Plugins::apply(const std::filesystem::path&, std::span<const PluginInfo>, const std::function<void()>&) {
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
std::vector<Contribution> Plugins::contributions(std::string_view) const {
    return {};
}
star::Result Plugins::invoke(const Contribution&, const star::Packet&, unsigned) {
    return {RETAS_DENIED, {}};
}
const std::filesystem::path& Plugins::executable() const {
    static const std::filesystem::path empty;
    return empty;
}
}  // namespace retas::studio
