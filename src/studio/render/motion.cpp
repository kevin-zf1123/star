#include "motion_stream.hpp"
#include "exposure_gpu.hpp"
#include "ipc.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
std::vector<MotionTrack> MotionSelection::resolve(const ScoreData& sheet, ScoreBank current, std::size_t row,
                                                  const TimelineStage* authored) const {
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
            bool visible = columns[i].field != 0;
            if (auto node = authored ? authored->track(b, i) : nullptr)
                visible = node->look.opacity &&
                          (node->look.visible.value_or(visible) ||
                           std::ranges::any_of(node->look.changes, [](auto& e) { return e.second == 1; }));
            if (mode == Mode::Custom ? custom.contains({b, i}) : visible)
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
namespace {
bool in_camera(const TimelineStage& stage, const StageNode* node) {
    for (unsigned depth = 0; node && depth <= 128; ++depth, node = stage.find(node->parent))
        if (node->kind == StageKind::Camera && node->enabled)
            return true;
    return false;
}
}  // namespace
ExposurePaper ExposurePaper::resolve(const Project& project, const TimelineStage& stage) {
    ExposurePaper out;
    out.anchor = project.paper_alignment().track;
    const auto& paper = project.animation_paper();
    if (paper && paper->valid()) {
        out.width = int(std::lround(paper->paper_width()));
        out.height = int(std::lround(paper->paper_height()));
    } else {
        // Some Stylos cuts have a placeholder MN6 and an Xsheet scan
        // registered at the root. Use one real paper size from the track
        // folders. Never combine a width and height from different cels.
        using Size = std::pair<int, int>;
        std::map<Size, std::size_t> counts;
        int best_rank = -1;
        for (const auto& cel : project.drawings()) {
            if (cel.pinned || cel.loose_parent || cel.root_picture() || cel.track.empty() || !cel.document)
                continue;
            const bool root = !cel.bank && !project.root().empty() && cel.document->path.parent_path() == project.root();
            const int rank = root ? 0 : cel.stationary ? 1 : 2;
            if (rank < best_rank)
                continue;
            if (rank > best_rank) {
                counts.clear();
                best_rank = rank;
            }
            auto& page = cel.document->data.base;
            ++counts[{page.width(), page.height()}];
        }
        if (!counts.empty()) {
            auto score = [](const auto& entry) {
                const auto [w, h] = entry.first;
                return std::pair{entry.second, std::int64_t(w) * h};
            };
            std::tie(out.width, out.height) = std::ranges::max_element(counts, {}, score)->first;
        } else if (auto* page = project.drawing_base()) {
            out.width = page->width();
            out.height = page->height();
        }
    }
    auto [w, h] = stage.size(out.width, out.height);
    out.gate = {(out.width - w) / 2, (out.height - h) / 2, w, h};
    if (paper && paper->valid() && stage.camera()) {
        auto base = paper->base_box();
        if (out.width > w)
            out.gate.x = std::clamp(int(std::lround(base.x + (base.width - w) * .5)), 0, out.width - w);
        if (out.height > h)
            out.gate.y = std::clamp(int(std::lround(base.y + (base.height - h) * .5)), 0, out.height - h);
    }
    return out;
}
std::optional<ExposurePaper> ExposurePaper::workspace(const Project& project, const TimelineStage& stage) {
    if (!project.active_id())
        return {};
    if (!stage.animated()) {
        const auto& page = project.active().document->data.base;
        const auto& sheet = project.animation_paper();
        if (sheet && sheet->valid() && (std::lround(sheet->paper_width()) != page.width() ||
                                        std::lround(sheet->paper_height()) != page.height()))
            return resolve(project, stage);
        const bool mixed = std::ranges::any_of(project.drawings(), [&](const auto& cel) {
            if (cel.pinned || cel.loose_parent || cel.root_picture() || cel.track.empty() || !cel.document)
                return false;
            const auto& source = cel.document->data.base;
            return source.width() != page.width() || source.height() != page.height();
        });
        if (!mixed)
            return {};
    }
    return resolve(project, stage);
}
StageSample ExposurePaper::sample(const TimelineStage& stage, const StageNode* node, double frame, int sw, int sh) const {
    const bool lens = in_camera(stage, node);
    auto output = stage.sample(node, frame, width, height, lens);
    auto& m = output.inverse;
    if (lens) {
        m[2] -= m[0] * gate.x + m[1] * gate.y;
        m[5] -= m[3] * gate.x + m[4] * gate.y;
        if (output.inset[0] || output.inset[1]) {
            // Clip letterbox bars to the card even when the primary
            // camera is larger than the drawing paper.
            output.gate = {std::max(0, gate.x), std::max(0, gate.y), std::min(width, gate.width),
                           std::min(height, gate.height)};
            for (int i = 0; i < 2; ++i) {
                const auto margin = i == 0 ? gate.x : gate.y;
                output.inset[i] = std::clamp(output.inset[i] + std::min(0, margin), 0, (output.gate[i + 2] + 1) / 2);
            }
        }
    }
    const auto [x, y] = paper_offset(anchor, width, height, sw, sh);
    m[2] -= x;
    m[5] -= y;
    return output;
}
VideoSample ExposurePaper::video(const TimelineStage& stage, const MediaClip& clip, double frame) const {
    const bool lens = in_camera(stage, stage.video(clip.id));
    auto shot = stage.video_sample(clip, frame, width, height, lens);
    if (lens)
        shot.placement = Homography::translate(gate.x, gate.y) * shot.placement;
    return shot;
}
MotionPlan MotionPlan::capture(const Project& project, std::span<const MotionTrack> tracks, std::size_t first,
                               std::size_t last, bool include_pixels, MotionSource source,
                               std::span<const ExposureStyle> styles, const TimelineStage* preview) {
    auto* sheet = project.sheet();
    if (!sheet || first > last || last >= std::size_t(sheet->data().general.frame_count) || tracks.empty())
        throw std::invalid_argument("Choose a valid playback range and exposure tracks");
    if (!styles.empty() && (source != MotionSource::Display || tracks.size() != styles.size()))
        throw std::invalid_argument("Invalid preview track settings");
    for (std::size_t i = 0; i < styles.size(); ++i)
        if (styles[i].bank != tracks[i].first || styles[i].opacity > 100 ||
            styles[i].mode > PreviewReferenceMode::Halftone)
            throw std::invalid_argument("Invalid timeline track style");
    MotionPlan plan;
    auto& r = plan.result;
    r.first = first;
    r.sheet_generation = sheet->state_generation();
    r.stage_version = project.stage_version();
    const auto& stage = source == MotionSource::Display && preview ? *preview : project.stage();
    const bool animated = stage.animated();
    if (source == MotionSource::Display)
        r.paper = ExposurePaper::workspace(project, stage);
    const auto reference = project.active_id() ? &project.active().document->data.base : nullptr;
    const int page_width = reference ? reference->width() : 0, page_height = reference ? reference->height() : 0;
    const auto output = stage.size(page_width, page_height);
    std::vector<std::size_t> indices(tracks.size());
    for (std::size_t i = 0; i < indices.size(); ++i)
        indices[i] = i;
    // A styled display request already carries the preview's complete
    // back-to-front order. Authored playback keeps its native stage order.
    if (!stage.nodes.empty() && styles.empty()) {
        std::map<MotionTrack, std::size_t> order;
        for (auto id : stage.descendants(0)) {
            auto n = stage.find(id);
            if (n->kind == StageKind::Artwork)
                order[{n->bank, n->row}] = order.size();
        }
        std::vector<std::size_t> positions(tracks.size(), order.size());
        for (std::size_t i = 0; i < positions.size(); ++i)
            if (auto it = order.find(tracks[i]); it != order.end())
                positions[i] = it->second;
        std::stable_sort(indices.begin(), indices.end(), [&](auto a, auto b) { return positions[a] < positions[b]; });
    }
    std::vector<const StageNode*> nodes;
    bool styled = !styles.empty();
    for (auto [bank, row] : tracks) {
        const auto* node = stage.track(bank, row);
        nodes.push_back(node);
        styled |= node && node->look != StageLook{};
    }
    std::map<MotionExposure, std::size_t> seen;
    struct Source {
        DrawingId id{};
        bool missing{};
    };
    std::set<DrawingId> captured;
    std::vector<Source> current(tracks.size());
    for (std::size_t f = first; f <= last; ++f) {
        MotionExposure exposure;
        for (auto i : indices) {
            auto [bank, row] = tracks[i];
            const auto& rows = layers(sheet->data(), bank);
            auto& held = current[i];
            if (row >= rows.size()) {
                if (source != MotionSource::Display || row >= project.timeline_tracks())
                    continue;
                auto& lane = project.draft_tracks()[row - rows.size()];
                if (f == first || lane.keys.contains(f))
                    held.id = (!styles.empty() || lane.visible) ? lane.at(f) : 0;
            } else if (f == first || (rows[row].cells.at(f).marker & 9)) {
                auto id =
                    source == MotionSource::Display ? project.displayed(bank, row, f) : project.resolve(bank, row, f);
                held.id = id.value_or(0);
                held.missing = !id && held_label(sheet->data(), bank, row, f, project.encoding()).has_value();
            }
            // Advance the hold even when a scoped eye hides its first
            // frame. It may become visible again before the next cel key.
            ExposureStyle style = styles.empty() ? ExposureStyle{bank} : styles[i];
            if (auto* node = nodes[i]) {
                const auto& look = node->look;
                if (styles.empty())
                    style = {bank, look.opacity, look.mode, look.tint.value_or(0)};
                if (!look.changes.empty()) {
                    const bool fallback = row >= rows.size() || rows[row].field != 0;
                    if (!look.eye(f).value_or(fallback))
                        continue;
                } else if (styles.empty() && look.visible == false)
                    continue;
            }
            if (!style.opacity)
                continue;
            exposure.missing |= held.missing;
            if (!held.id)
                continue;
            if (r.paper) {
                const auto& page = project.drawing(held.id).document->data.base;
                exposure.samples.push_back(r.paper->sample(stage, nodes[i], double(f), page.width(), page.height()));
            } else if (animated)
                exposure.samples.push_back(stage.sample(nodes[i], double(f), page_width, page_height));
            exposure.drawings.push_back(held.id);
            if (styled)
                exposure.styles.push_back(style);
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
    if (r.paper) {
        r.width = r.paper->width;
        r.height = r.paper->height;
    } else if (stage.camera()) {
        r.width = output[0];
        r.height = output[1];
    }
    if (!r.width || !r.height)
        throw std::invalid_argument("No drawings are linked on these tracks. Check the exposure numbers.");
    // Align source paper before applying any camera or keyed track transform.
    // The sampled inverse is part of the exposure cache key. Leave equal-sized
    // layers on the direct path and copy integer translations without filtering.
    const auto anchor = project.paper_alignment().track;
    if (!r.paper && anchor != PaperAnchor::TopLeft) {
        const int w = stage.camera() ? page_width : r.width, h = stage.camera() ? page_height : r.height;
        for (auto& exposure : r.unique)
            for (std::size_t i = 0; i < exposure.drawings.size(); ++i) {
                const auto& page = project.drawing(exposure.drawings[i]).document->data.base;
                const auto [x, y] = paper_offset(anchor, w, h, page.width(), page.height());
                if (!x && !y)
                    continue;
                if (exposure.samples.empty())
                    exposure.samples.resize(exposure.drawings.size());
                auto& inverse = exposure.samples[i].inverse;
                inverse[2] -= x;
                inverse[5] -= y;
            }
    }
    return plan;
}
MotionPlan MotionPlan::missing(const Project& project, std::span<const std::size_t> mixtures) const {
    MotionPlan jobs;
    jobs.result.width = result.width;
    jobs.result.height = result.height;
    jobs.result.paper = result.paper;
    jobs.result.sheet_generation = result.sheet_generation;
    jobs.result.stage_version = result.stage_version;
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
MotionFrames MotionPlan::render(const std::filesystem::path& worker, unsigned threads, ThumbnailRequest limit,
                                std::stop_token stop, std::atomic_size_t& ready, std::shared_ptr<RenderCache> cache,
                                std::function<void(std::size_t, Thumbnail&&)> publish) && {
    stream_motion(*this, worker, threads, limit, stop, ready, std::move(cache), publish, {});
    return std::move(result);
}

void stream_motion(MotionPlan& plan, const std::filesystem::path& worker, unsigned threads, ThumbnailRequest limit,
                   std::stop_token stop, std::atomic_size_t& ready, std::shared_ptr<RenderCache> cache,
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
    // Adjacent mixtures can share a static background, but never a moving
    // camera. The cache is per source and exact evaluated sampling matrix.
    std::map<std::pair<DrawingId, StageSample>, std::vector<PreviewPixel>> projected;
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
            std::erase_if(projected, [&](auto& item) {
                for (std::size_t n = 0; n < exposure.samples.size(); ++n)
                    if (exposure.drawings[n] == item.first.first && exposure.samples[n] == item.first.second)
                        return false;
                return true;
            });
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
                const auto at = exposure.drawings.size() - layers.size() - 1;
                auto style = exposure.styles.empty() ? std::nullopt : std::optional(exposure.styles.at(at));
                if (!exposure.samples.empty() &&
                    (!exposure.samples[at].neutral() || region.width > width || region.height > height)) {
                    const auto& sample = exposure.samples[at];
                    auto [entry, first] = projected.try_emplace(std::pair{id, sample});
                    if (first) {
                        entry->second.resize(std::size_t(width) * height);
                        resample_exposure(image.pixels, region.width, region.height, entry->second, width, height,
                                          sample, stop);
                    }
                    layers.push_back({width, height, entry->second, style});
                } else
                    layers.push_back({region.width, region.height, image.pixels, style});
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
}  // namespace retas::studio
