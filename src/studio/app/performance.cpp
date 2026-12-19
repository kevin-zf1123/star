#include "../render/exposure_gpu.hpp"
#include "app.hpp"
#include <algorithm>
#include <charconv>

namespace retas::studio {
namespace {
constexpr std::uint64_t MiB = 1024 * 1024;
constexpr ui::Id field = 20100, notice = 20120;
std::string size_text(std::uint64_t n) {
    return std::to_string(n / MiB) + " MiB";
}
} // namespace
bool App::performance_changed() const {
    if (!performance_editing) return false;
    const auto& c = preferences_.cache_policy;
    const std::array fields{std::to_string(c.film / MiB), std::to_string(c.exposures / MiB),
                            std::to_string(c.thumbnails / MiB), std::to_string(c.lookahead)};
    return performance_fields != fields || performance_policy != c ||
           performance_film != preferences_.film_cache || performance_exposure != preferences_.exposure_cache ||
           performance_gpu != preferences_.gpu_exposures;
}
bool App::apply_performance() {
    if (!performance_editing)
        return true;
    auto policy = performance_policy;
    std::array<std::uint64_t, 4> input{};
    for (unsigned i = 0; i < input.size(); ++i) {
        const auto& data = performance_fields[i];
        auto [last, ec] = std::from_chars(data.data(), data.data() + data.size(), input[i]);
        if (ec != std::errc{} || last != data.data() + data.size() ||
            input[i] > (i == 3 ? std::uint64_t(UINT_MAX) : UINT64_MAX / MiB)) {
            performance_error = tr("cache.number");
            if (scene().contains(notice))
                scene().set_text(notice, performance_error);
            else {
                settings_page = 6;
                rebuild = true;
            }
            return false;
        }
    }
    policy.film = input[0] * MiB;
    policy.exposures = input[1] * MiB;
    policy.thumbnails = input[2] * MiB;
    policy.lookahead = unsigned(input[3]);
    if (!policy.directory.empty()) {
        std::error_code ec;
        if (!policy.directory.is_absolute() || !fs::is_directory(policy.directory, ec)) {
            performance_error = tr("cache.directory_error");
            settings_page = 6;
            rebuild = true;
            return false;
        }
    }
    if (preferences_.cache_policy != policy) {
        auto saved = preferences_.cache_policy;
        preferences_.cache_policy = std::move(policy);
        try {
            configure_cache();
        } catch (const std::exception& ex) {
            preferences_.cache_policy = std::move(saved);
            performance_error = tr(ex.what());
            settings_page = 6;
            rebuild = true;
            return false;
        }
    }
    if (preferences_.exposure_cache != performance_exposure)
        set_exposure_mode(performance_exposure);
    if(preferences_.gpu_exposures!=performance_gpu){
        preferences_.gpu_exposures=performance_gpu;
        if(!motion)clear_exposures();
    }
    preferences_.film_cache = performance_film;
    performance_editing = false;
    return true;
}
void App::performance_controls(ui::Rect box) {
    if (!performance_editing) {
        performance_policy = preferences_.cache_policy;
        auto& c = performance_policy;
        performance_fields = {std::to_string(c.film / MiB),
                              std::to_string(c.exposures / MiB),
                              std::to_string(c.thumbnails / MiB),
                              std::to_string(c.lookahead)};
        performance_exposure = preferences_.exposure_cache;
        performance_gpu=preferences_.gpu_exposures;
        performance_film = preferences_.film_cache;
        performance_error.clear();
        performance_editing = true;
    }
    const auto width = (box.w - 52) / 2;
    const auto base = box.h - 64;
    put({20121, Dlg, ui::Kind::Group, {8, 54, box.w - 16, base - 54}});
    const auto& limits = frames->limits();
    const std::array<std::uint64_t, 4> current{limits.film, limits.exposures, limits.thumbnails, 0};
    const char* titles[]{"cache.film", "cache.frames", "cache.thumbs", "cache.lookahead"};
    for (unsigned i = 0; i < 4; ++i) {
        const float x = 12 + (i % 2) * (width + 10), y = 5 + (i / 2) * 62;
        label(20104 + i, 20121, {x, y, width - 5, 21}, tr(titles[i]), 12);
        ui::Widget value{
            field + i, 20121, ui::Kind::TextField, {x, y + 22, width * .46f, 31}, 0, performance_fields[i]};
        value.accessible_name = tr(titles[i]);
        value.on_event = [this, i](auto& s, auto id, const auto& ev) {
            if (ev.type == ui::Input::Change)
                performance_fields[i] = s.get(id).text;
        };
        put(value);
        label(20108 + i,
              20121,
              {x + width * .48f, y + 22, width * .51f, 31},
              i == 3 ? tr("cache.drawings") : tr("cache.active") + size_text(current[i]),
              11);
    }
    auto label_x = 12 + width + 10;
    label(20112, 20121, {12, 128, width, 21}, tr("tasks.film"), 12);
    label(20113, 20121, {label_x, 128, width, 21}, tr("tasks.motion"), 12);
    dropdown(20114,
             20121,
             {12, 150, width, 31},
             {tr("tasks.off"), tr("cache.track"), tr("cache.all_tracks")},
             performance_film ? (performance_policy.all_tracks ? 2 : 1) : 0,
             [this](auto n) {
                 performance_film = n != 0;
                 performance_policy.all_tracks = n == 2;
             });
    dropdown(20115,
             20121,
             {label_x, 150, width, 31},
             {tr("tasks.off"), tr("tasks.near"), tr("cache.range")},
             performance_exposure,
             [this](auto n) { performance_exposure = unsigned(n); });
    label(20116, 20121, {12, 185, box.w - 49, 20}, tr("cache.location"), 12);
    auto directory =
        performance_policy.directory.empty() ? FrameStore::default_directory() : performance_policy.directory;
    button(
        20117,
        20121,
        {12, 209, box.w - 144, 31},
        utf8(directory),
        [this] {
            if (dialog)
                return;
            dialog = true;
            window->open_folder([this](auto path) {
                dialog = false;
                if (path.empty() || !performance_editing)
                    return;
                performance_policy.directory = path_of(path);
                rebuild = true;
            });
        },
        false,
        true,
        utf8(directory));
    button(20118, 20121, {box.w - 126, 209, 87, 31}, tr("dialogs.reset"), [this] {
        performance_policy.directory.clear();
        rebuild = true;
    });
    label(notice,
          20121,
          {12, 242, box.w - 44, 23},
          performance_error.empty() ? tr("cache.note") : performance_error,
          11);
    const auto stats = frames->stats();
    label(20119,
          20121,
          {12, 266, box.w - 44, 23},
          tr("cache.ram_hit") + std::to_string(stats.memory_hits) + "    " + tr("cache.disk_hit") +
              std::to_string(stats.disk_hits) + "    " + tr("cache.writes") + std::to_string(stats.writes) +
              "    " + tr("cache.errors") + std::to_string(stats.errors),
          12);
    label(20122, 20121, {12, 293, box.w - 44, 23},
          tr("cache.resident_film") + size_text(stats.films) + "      " +
          tr("cache.resident_exposure") + size_text(stats.exposures), 12);
    label(20123, 20121, {12, 317, box.w - 44, 23}, tr("cache.automatic"), 11);
    const bool can_compute=ExposureMixer::available();
    button(20124,20121,{12,345,width,31},tr("cache.gpu"),[this]{
        performance_gpu=!performance_gpu;
        scene().set_selected(20124,performance_gpu);
    },can_compute&&performance_gpu,can_compute,tr("cache.gpu_tip"));
    auto status=tr("cache.gpu_next");
    if(!can_compute)status=tr("cache.cpu_only");
    else if(warmed) {
        const auto& c=warmed->clip;
        if(!c.compute_fallback.empty())status=tr("cache.cpu_fallback")+c.compute_fallback;
        else status=tr("cache.gpu_count")+std::to_string(c.gpu_exposures);
    }
    label(20125,20121,{label_x,345,width,31},status,11);
    scene().set_vertical_scroll(20121, 383, 0, 26);
}
} // namespace retas::studio
