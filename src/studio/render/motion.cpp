#include "motion_stream.hpp"
#include "exposure_gpu.hpp"
#include "ipc.hpp"
#include <algorithm>

namespace retas::studio {
std::vector<MotionTrack>
MotionSelection::resolve(const ScoreData& sheet, ScoreBank current, std::size_t row) const {
    if (mode == Mode::Solo)
        return {{current, row}};
    std::vector<MotionTrack> result;
    for (auto b : {ScoreBank::Primary, ScoreBank::Derived}) {
        if ((mode == Mode::Sheet && b != current) || (mode == Mode::Primary && b != ScoreBank::Primary) ||
            (mode == Mode::Derived && b != ScoreBank::Derived))
            continue;
        const auto& columns = layers(sheet, b);
        for (std::size_t i = 0; i < columns.size(); ++i) {
            // Stylos scores carry per-column visibility. Explicit selection
            // can bring a hidden column back for this playback only.
            if (mode == Mode::Custom ? custom.contains({b, i}) : columns[i].field != 0)
                result.emplace_back(b, i);
        }
    }
    return result;
}
std::size_t MotionFrames::step(std::size_t f, int direction, bool by_exposure) const {
    if (f < first || f - first >= frames.size())
        throw std::out_of_range("Motion frame");
    auto at = f - first;
    auto index = at;
    do {
        index = (index + (direction < 0 ? frames.size() - 1 : 1)) % frames.size();
    } while (by_exposure && index != at && frames[index] == frames[at]);
    return index + first;
}
MotionPlan MotionPlan::capture(const Project& project,
                               std::span<const MotionTrack> tracks,
                               std::size_t first,
                               std::size_t last,
                               bool include_pixels,MotionSource source) {
    auto* sheet = project.sheet();
    if (!sheet || first > last || last >= std::size_t(sheet->data().general.frame_count) || tracks.empty())
        throw std::invalid_argument("Choose a valid playback range and exposure tracks");
    MotionPlan plan;
    auto& r = plan.result;
    r.first = first;
    r.sheet_generation = sheet->state_generation();
    std::map<MotionExposure, std::size_t> seen;
    struct Source {
        DrawingId id{};
        bool missing{};
    };
    std::set<DrawingId> captured;
    std::vector<Source> current(tracks.size());
    for (std::size_t f = first; f <= last; ++f) {
        MotionExposure exposure;
        for (std::size_t i = 0; i < tracks.size(); ++i) {
            auto [bank, row] = tracks[i];
            const auto& rows=layers(sheet->data(),bank);
            auto& held = current[i];
            if(row>=rows.size()) {
                if(source!=MotionSource::Display || row>=project.timeline_tracks())continue;
                auto& lane=project.draft_tracks()[row-rows.size()];
                if(f==first || lane.keys.contains(f))held.id=lane.visible?lane.at(f):0;
            } else if (f == first || (rows[row].cells.at(f).marker & 9)) {
                auto id = source==MotionSource::Display?project.displayed(bank,row,f):project.resolve(bank,row,f);
                held.id = id.value_or(0);
                held.missing = !id && held_label(sheet->data(), bank, row, f, project.encoding()).has_value();
            }
            exposure.missing |= held.missing;
            if (!held.id)
                continue;
            exposure.drawings.push_back(held.id);
            if (!captured.insert(held.id).second)
                continue;
            auto& d = *project.drawing(held.id).document;
            if (d.has_floating_selection() || d.has_frame_move() || d.has_text_preview() ||
                d.has_floating_transform() || d.has_vanishing_point_move())
                throw std::logic_error("Finish temporary edits first");
            r.width = std::max(d.data.base.width(), r.width);
            r.height = std::max(d.data.base.height(), r.height);
            r.sources.push_back(project.key(held.id));
            if (include_pixels) {
                auto& data = plan.sources[held.id];
                data.encoded_reference = d.data.encoded_reference;
                data.version = d.data.version;
                data.base = d.data.base;
                data.dga = d.data.dga;
                data.layers = d.data.layers;
                data.groups = d.data.groups;
                data.current_layer = d.data.current_layer;
                data.unrestored_external_content = d.data.unrestored_external_content;
            }
        }
        auto [it, added] = seen.emplace(exposure, r.unique.size());
        if (added)
            r.unique.push_back(std::move(exposure));
        r.frames.push_back(it->second);
    }
    if (r.sources.empty() && project.active_id()) {
        auto& base = project.active().document->data.base;
        r.width = base.width();
        r.height = base.height();
    }
    if (!r.width || !r.height)
        throw std::invalid_argument("No drawings are linked on these tracks. Check the exposure numbers.");
    return plan;
}
MotionPlan MotionPlan::missing(const Project& project, std::span<const std::size_t> mixtures) const {
    MotionPlan jobs;
    jobs.result.width = result.width;
    jobs.result.height = result.height;
    jobs.result.sheet_generation = result.sheet_generation;
    for (auto i : mixtures) {
        auto& group = result.unique.at(i);
        jobs.result.unique.push_back(group);
        for (auto id : group.drawings) {
            if (jobs.sources.contains(id))
                continue;
            auto it = std::ranges::find(result.sources, id, &DrawingKey::id);
            if (it == result.sources.end() || !project.current(*it))
                throw std::logic_error("Stale exposure source");
            const auto& source = project.drawing(id).document->data;
            auto& copy = jobs.sources[id];
            copy.base = source.base;
            copy.layers = source.layers;
            copy.groups = source.groups;
            copy.encoded_reference = source.encoded_reference;
            copy.version = source.version;
            copy.dga = source.dga;
            copy.current_layer = source.current_layer;
            copy.unrestored_external_content = source.unrestored_external_content;
            jobs.result.sources.push_back(*it);
        }
    }
    return jobs;
}
MotionFrames MotionPlan::render(const std::filesystem::path& worker,
                                unsigned threads,
                                ThumbnailRequest limit,
                                std::stop_token stop,
                                std::atomic_size_t& ready,
                                std::shared_ptr<RenderCache> cache,
                                std::function<void(std::size_t, Thumbnail&&)> publish) && {
    stream_motion(*this, worker, threads, limit, stop, ready, std::move(cache), publish, {});
    return std::move(result);
}

void stream_motion(MotionPlan& plan,
                   const std::filesystem::path& worker,
                   unsigned threads,
                   ThumbnailRequest limit,
                   std::stop_token stop,
                   std::atomic_size_t& ready,
                   std::shared_ptr<RenderCache> cache,
                   const std::function<void(std::size_t, Thumbnail&&)>& publish,
                   const std::function<bool(std::size_t)>& reuse) {
    auto& result = plan.result;
    auto& sources = plan.sources;
    auto poll = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("Playback canceled");
    };
    poll();
    std::optional<ipc::Child> child;
    std::map<DrawingId, std::size_t> remaining;
    for (auto& exposure : result.unique)
        for (auto id : exposure.drawings)
            ++remaining[id];
    std::map<DrawingId, Result> active;
    ExposureMixer mixer(plan.accelerate);
    const int width = result.width, height = result.height;
    for (std::size_t index = 0; index < result.unique.size(); ++index) {
        const auto& exposure = result.unique[index];
        poll();
        // Hold at most the active source layers and a single composite.
        std::optional<Thumbnail> output;
        if (!reuse || !reuse(index)) {
            std::vector<ExposureLayer> layers;
            layers.reserve(exposure.drawings.size());
            for (auto it = exposure.drawings.rbegin(); it != exposure.drawings.rend(); ++it) {
                poll();
                const auto id = *it;
                auto [slot, inserted] = active.try_emplace(id);
                if (inserted) {
                    const auto& data = sources.at(id);
                    const auto key = *std::ranges::find(result.sources, id, &DrawingKey::id);
                    RenderKey request{key, {0, 0, data.base.width(), data.base.height()}};
                    request.motion_check = true;
                    request.motion_show_shadow = limit.show_shadow;
                    slot->second.key = request;
                    if (!cache || !cache->read(slot->second)) {
                        if (!child)
                            child.emplace(worker);
                        std::stop_callback cancel(stop, [&] { child->interrupt(); });
                        poll();
                        slot->second = child->render(request, data, threads);
                        if (cache && slot->second.error.empty())
                            cache->retain(slot->second);
                    }
                    if (!slot->second.error.empty())
                        throw std::runtime_error(slot->second.error);
                    // Keep an immutable source for another run after an LRU
                    // eviction. Non-cached callers keep the decoded plane.
                    if (!cache || remaining.at(id) == 1)
                        sources.erase(id);
                }
                const auto& image = slot->second;
                const auto region = image.key.region;
                layers.push_back({region.width, region.height, image.pixels});
            }
            poll();
            output = mixer.mix(layers, width, height, limit, stop);
            if (mixer.accelerated())
                ++result.gpu_exposures;
            if (!mixer.fallback().empty())
                result.compute_fallback = mixer.fallback();
        }
        // All input spans remain valid until the last compute fence.
        const auto following = index + 1;
        for (auto id : exposure.drawings) {
            if (!--remaining.at(id)) {
                active.erase(id);
                sources.erase(id);
            } else if (cache && following < result.unique.size()) {
                const auto& next = result.unique[following].drawings;
                if (std::ranges::find(next, id) == next.end())
                    active.erase(id);
            }
        }
        poll();
        if (output) {
            if (publish)
                publish(index, std::move(*output));
            else
                result.images.push_back(std::move(*output));
        }
        ++ready;
    }
}
} // namespace retas::studio
