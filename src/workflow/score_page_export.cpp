#include "retas/capacity.hpp"
#include "retas/score_page_export.hpp"
#include "score_page_internal.hpp"
#include "batch_path.hpp"
#include "../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <set>

namespace retas {
namespace score_page_detail {
void Budget::poll() const {
    if (stop.stop_requested())
        throw std::runtime_error("Score page export cancelled");
}
void Budget::allocate(std::uint64_t n) {
    poll();
    constexpr auto cap = retas::capacity::bytes;
    if (n > cap - bytes)
        throw std::length_error("Score page cumulative storage overflow");
    bytes += n;
}
void Budget::visit(std::uint64_t n) {
    poll();
    constexpr auto cap = retas::capacity::counter;
    if (n > cap - work)
        throw std::length_error("Score page cumulative work overflow");
    work += n;
}
}  // namespace score_page_detail
ScorePageLayout score_page_layout(const ScoreData& d, int page, ScorePageSettings s) {
    validate_score(d);
    if (!d.general.guide_line)
        throw std::invalid_argument("Score page guide divisor must be positive");
    const int group = s.three_seconds ? 16 : 8, g = (d.general.layer_count + group - 1) / group;
    ScorePageLayout p;
    p.rounded_layers = g * group;
    p.half_frames = 72 * g;
    p.capacity = p.half_frames * (s.three_seconds ? 1 : 2);
    p.pages = (d.general.frame_count - 1) / p.capacity + 1;
    if (page < 0 || page >= p.pages)
        throw std::out_of_range("Score page index is out of range");
    p.first = page * p.capacity;
    p.end = s.all_frames ? p.first + p.capacity : std::min(d.general.frame_count, p.first + p.capacity);
    p.first_right = 52 * p.rounded_layers + (s.three_seconds ? 478 : 254);
    p.width = s.three_seconds ? p.first_right + 6 : 2 * p.first_right + 11;
    p.height = 301 + 22 * p.half_frames;
    return p;
}
DocumentData render_score_page(const ScoreData& d, int page, ScorePageSettings s, const ScorePageMetadata& m,
                               const ScorePageFont& f, std::stop_token stop) {
    score_page_detail::Budget budget{stop};
    const auto plan = score_page_detail::prepare(d, page, s, m, budget);
    return score_page_detail::rasterize(plan, f, budget);
}
namespace {
std::string fold(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
void component(std::string_view s) {
    if (s.empty() || s == "." || s == ".." || s.size() > 255 ||
        std::ranges::any_of(s, [](unsigned char c) { return c < 32 || c >= 127 || c == '/' || c == '\\' || c == ':'; }))
        throw std::invalid_argument("Unsafe Score page filename");
}
struct Snapshot {
    ScoreData data;
    ScorePageMetadata metadata;
};
void charge_score(const ScoreData& d, score_page_detail::Budget& b) {
    // Account for both banks, dynamic cell tails and all wire text before copy.
    b.allocate(sizeof(ScoreData));
    b.visit(1);
    const auto bytes = [&](const Bytes& s) {
        b.allocate(s.size());
        b.visit(s.size());
    };
    bytes(d.direction);
    bytes(d.direction_suffix);
    bytes(d.objects);
    bytes(d.trailing);
    for (const auto* v : {&d.general.suffix, &d.primary_suffix, &d.derived_suffix, &d.voice_suffix, &d.sound_reference,
                          &d.sound_suffix})
        bytes(*v);
    b.allocate(d.general.settings.size() * sizeof(std::uint16_t) + d.general.visibility.size() * sizeof(std::int32_t));
    for (const auto* bank : {&d.primary_layers, &d.derived_layers}) {
        b.allocate(bank->size() * sizeof(ScoreLayer));
        for (const auto& layer : *bank) {
            bytes(layer.name);
            bytes(layer.suffix);
            b.allocate(layer.cells.size() * sizeof(ScoreCell));
            for (const auto& cell : layer.cells)
                bytes(cell.suffix);
        }
    }
    b.allocate(d.voice.size() * sizeof(Bytes));
    for (const auto& v : d.voice)
        bytes(v);
    // validate_score checks the representation of each native section.
}
}  // namespace
std::vector<ScorePageResult> export_score_pages(std::span<const ScorePageSource> input,
                                                const std::filesystem::path& output, ScorePageSettings settings,
                                                const ScorePageFont& font, std::string_view requested,
                                                BatchImageCodecs codecs, std::stop_token stop) {
    score_page_detail::validate_font(font);
    const ScorePageFont frozen_font = font;
    score_page_detail::Budget budget{stop};
    budget.allocate(codecs.storage());
    budget.poll();
    if (input.size() > retas::capacity::count)
        throw std::length_error("Too many registered Score sources");
    const auto directory = batch_path_detail::safe_path(output);
    if (requested.starts_with('.'))
        requested.remove_prefix(1);
    if (fold(std::string(requested)) == "swf")
        throw std::invalid_argument("ScoreImage mode2 has no bitmap SWF writer");
    const auto* codec = codecs.find(requested);
    if (!codec || codec->category != 1 || !codec->ordinary_cel || !codec->encode)
        codec = codecs.find("cel");
    const std::string extension = codec && !codec->extensions.empty() ? codec->extensions.front() : "cel";
    component(extension);
    std::vector<Snapshot> sources;
    std::vector<std::filesystem::path> protected_paths;
    std::vector<ScorePageResult> jobs;
    std::set<std::string> names;
    budget.allocate(input.size() * sizeof(Snapshot));
    sources.reserve(input.size());
    const auto protect = [&](const std::filesystem::path& p) {
        if (p.empty())
            return;
        budget.allocate(p.native().size() * 4 + sizeof(std::filesystem::path));
        protected_paths.push_back(batch_path_detail::safe_path(p));
    };
    for (std::size_t i = 0; i < input.size(); ++i) {
        budget.poll();
        const auto& in = input[i];
        if (!in.data)
            throw std::invalid_argument("Null registered Score");
        const auto layout = score_page_layout(*in.data, 0, settings);
        protect(in.path);
        for (const auto& p : in.protected_paths)
            protect(p);
        const auto basename = in.path.stem().string();
        component(basename);
        charge_score(*in.data, budget);
        budget.allocate(in.metadata.title.size() + in.metadata.episode.size());
        sources.push_back({*in.data, in.metadata});
        for (int page = 0; page < layout.pages; ++page) {
            const auto filename = basename + (layout.pages > 1 ? "_" + std::to_string(page + 1) : "") + "." + extension;
            component(filename);
            const auto path = directory / filename;
            if (!names.insert(fold(filename)).second)
                throw std::invalid_argument("Registered Score page outputs collide");
            budget.allocate(sizeof(ScorePageResult) + path.native().size() * 4 + filename.size() * 2);
            jobs.push_back({i, page, path, 0, false, {}});
        }
    }
    const auto check = [&](const std::filesystem::path& path) {
        budget.poll();
        if (batch_path_detail::safe_path(path) != path)
            throw std::invalid_argument("Score page output identity changed");
        const auto state = std::filesystem::symlink_status(path);
        const bool exists = state.type() != std::filesystem::file_type::not_found;
        if (exists && !std::filesystem::is_regular_file(state))
            throw std::invalid_argument("Score page output must be a direct regular file");
        for (const auto& source : protected_paths) {
            budget.visit(1);
            if (path == source ||
                (exists && std::filesystem::exists(source) && std::filesystem::equivalent(path, source)))
                throw std::invalid_argument("Score page output aliases a source");
        }
    };
    for (const auto& job : jobs)
        check(job.path);
    for (auto& job : jobs) {
        const auto& source = sources[job.source];
        const auto plan = score_page_detail::prepare(source.data, job.page, settings, source.metadata, budget);
        const auto document = score_page_detail::rasterize(plan, frozen_font, budget);
        check(job.path);
        if (!codec || !codec->encode) {
            job.error = "No ordinary raster page writer";
            continue;
        }
        Bytes bytes;
        try {
            bytes = codec->encode(extension, document, {}, stop);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::length_error&) {
            throw;
        } catch (const std::exception& e) {
            budget.poll();
            job.error = e.what();
            continue;
        }
        budget.poll();
        budget.allocate(bytes.size());
        budget.visit(bytes.size());
        check(job.path);
        try {
            std::filesystem::create_directories(directory);
            check(job.path);
            storage_detail::write_checked(job.path, bytes, [&] { check(job.path); });
            job.bytes = bytes.size();
            job.saved = true;
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::length_error&) {
            throw;
        } catch (const std::invalid_argument&) {
            throw;
        } catch (const std::exception& e) {
            budget.poll();
            job.error = e.what();
        }
    }
    return jobs;
}
}  // namespace retas
