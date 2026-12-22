#include "app.hpp"
#include <algorithm>

namespace retas::studio {
spiderui::Translations& translations() {
    thread_local spiderui::Translations service;
    return service;
}
std::string tr(std::string_view key) {
    return translations().text(key);
}
std::string display_title(std::string_view name) {
    if (name.starts_with("@")) {
        auto k = name.find(' ');
        return k == name.npos ? tr(name.substr(1)) : tr(name.substr(1, k - 1)) + std::string(name.substr(k));
    }
    return std::string(name);
}
void App::start_translations() {
    auto& service = translations();
    auto root = opts.worker.parent_path() / "locales";
#ifdef __APPLE__
    if (opts.worker.parent_path().filename() == "MacOS")
        root = opts.worker.parent_path().parent_path() / "Resources" / "locales";
#endif
    service.fallback("zh-Hans");
    if (!service.pending())
        for (auto lang : languages)
            if (!service.ready(lang))
                service.load(std::string(lang), root / (std::string(lang) + ".msgpack"));
    if (!opts.language.empty())
        preferences_.language = opts.language;
    service.select(preferences_.language);
}
void App::switch_language(std::string locale) {
    preferences_.language = std::move(locale);
    auto& service = translations();
    if (service.select(preferences_.language)) {
        message(tr("locale.changed"));
        rebuild = true;
    } else if (service.language() != preferences_.language)
        message(tr("locale.notReady"));
}
}  // namespace retas::studio
