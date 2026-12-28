#include "retas/studio/stroke_queue.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "../../vector/edit/vector_clear_menu_driver.hpp"
#include "../render/warp_gpu.hpp"
#include "stroke_surface.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <numeric>
#include <thread>
#include <utility>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace retas::studio {
namespace {
using Clock = std::chrono::steady_clock;
struct Packet {
    VectorBrushStrokeSample sample;
    PenAxes axes;
    Clock::time_point received;
    bool release{};
};
// For equal steps this is the distance of the corner from the shortcut
// joining its neighbours. Use the shorter step to avoid amplifying jitter.
double turn_error(ContinuousViewPoint a, ContinuousViewPoint b, ContinuousViewPoint c) {
    const double ux = b.x - a.x, uy = b.y - a.y, vx = c.x - b.x, vy = c.y - b.y;
    const double u = std::hypot(ux, uy), v = std::hypot(vx, vy);
    if (!(u > 0 && v > 0))
        return 0;
    return .5 * std::min(u, v) * std::hypot(ux / u - vx / v, uy / u - vy / v);
}
std::uint64_t mask_generation(const Document& doc) {
    return doc.region_selection.mask ? doc.region_selection.mask->mutation_generation() : 0;
}
bool settled(const Document& d) {
    return !d.has_floating_selection() && !d.has_floating_transform() && !d.has_frame_move() &&
           !d.has_vanishing_point_move() && !d.has_text_preview();
}
}  // namespace
namespace {
struct Origin {
    DrawingKey key{};
    std::uint64_t layer{};
    bool antialias{};
    bool operator==(const Origin&) const = default;
};
Origin origin(const Project& p, bool aa) {
    const auto& d = p.active().document->data;
    return {p.key(p.active_id()), d.layers.at(d.current_layer).common.runtime_identity, aa};
}
std::shared_ptr<const PreviewScene> prepare(const DocumentData& data, bool aa, std::stop_token stop) {
    PreviewOptions options;
    options.edit_stop = stop;
    options.retain_edit_buffers = true;
    options.drawing_vector_antialias = aa;
    return std::make_shared<const PreviewScene>(data, nullptr, nullptr, options);
}
}  // namespace
namespace {
struct DisplayJob {
    StrokeQueue::Update value;
    std::shared_ptr<const PreviewScene> scene;
    StrokeTiles::Damage changes;
    void absorb(DisplayJob& previous) {
        if (!scene) {
            if (value.complete || value.patch)
                return;
            value.patch = std::move(previous.value.patch);
            scene = std::move(previous.scene);
            changes = std::move(previous.changes);
            return;
        }
        for (auto& [tile, part] : previous.changes) {
            auto [it, added] = changes.try_emplace(tile, part);
            if (added || !part.width || !part.height)
                continue;
            auto& b = it->second;
            if (b.width <= 0 || b.height <= 0) {
                b = part;
                continue;
            }
            auto x = std::min(b.x, part.x), y = std::min(b.y, part.y);
            b = {x, y, std::max(b.x + b.width, part.x + part.width) - x,
                 std::max(b.y + b.height, part.y + part.height) - y};
        }
    }
};
}  // namespace
struct StrokeQueue::Stream {
    // Inbox entries are never discarded while the stroke is live. Display
    // publications can supersede one another because each covers the stroke.
    std::deque<Packet> inbox;
    std::mutex outbox;
    std::optional<Update> newest;
    std::exception_ptr failure;
    std::atomic_bool cancelled{};
    std::function<void()> wake;
    std::string label;
    Origin source;
    std::shared_ptr<StrokeSurface> surface, prepared;
    std::optional<DocumentData> preload;
    std::stop_source stop_prepare;
    Project shadow;
    StrokeOptions style;
    std::unique_ptr<Gesture> gesture;
    std::size_t received{}, inserted{};
    std::optional<Packet> prior_drag;
    std::optional<ContinuousViewPoint> before_drag;
    double queue_max{}, work_max{};
    void refine_turn(const Packet& a, const Packet& b, double error) {
        // More straight knots can flatten a free spline. Only add support for
        // a moving average, and never extrapolate beyond either real sample.
        const int maximum = std::clamp(style.stabilization(), 1, 4);
        const int parts = int(std::min(double(maximum), std::ceil(error / style.turn_tolerance)));
        for (int i = 1; i < parts; ++i) {
            const double t = double(i) / parts;
            auto sample = a.sample;
            sample.client.x = std::lerp(sample.client.x, b.sample.client.x, t);
            sample.client.y = std::lerp(sample.client.y, b.sample.client.y, t);
            sample.pressure = std::lerp(sample.pressure, b.sample.pressure, t);
            auto axes = a.axes;
            axes.tilt_x = std::lerp(axes.tilt_x, b.axes.tilt_x, t);
            axes.tilt_y = std::lerp(axes.tilt_y, b.axes.tilt_y, t);
            const double turn = std::remainder(b.axes.rotation - axes.rotation, 360.);
            axes.rotation = std::fmod(axes.rotation + turn * t + 360., 360.);
            if (axes.time_ns && b.axes.time_ns > axes.time_ns) {
                const auto dt = b.axes.time_ns - axes.time_ns;
                axes.time_ns += dt / parts * i + dt % parts * i / parts;
            }
            gesture->feed(sample, axes);
            ++inserted;
        }
    }
    void drag(const Packet& p) {
        if (p.axes.stationary || p.sample.shift) {
            // Neither a paint timer nor a constrained line continues a free drag.
            gesture->feed(p.sample, p.axes);
            prior_drag.reset();
            before_drag.reset();
            return;
        }
        const auto limit = style.midpoint_interval_ns;
        const bool moving = prior_drag && prior_drag->sample.client != p.sample.client;
        const bool check_turn =
            moving && before_drag && style.tablet && style.turn_tolerance > 0 && style.stabilization() >= 0;
        const auto error =
            check_turn ? turn_error(*before_drag, prior_drag->sample.client, p.sample.client) * style.view_scale : 0.;
        if (check_turn && error > style.turn_tolerance) {
            refine_turn(*prior_drag, p, error);
        } else if (limit && style.tablet && moving && prior_drag->axes.time_ns &&
                   p.axes.time_ns > prior_drag->axes.time_ns && p.axes.time_ns - prior_drag->axes.time_ns > limit) {
            // CSP's drag-gap event takes position and clock midpoints.
            // The previous physical packet supplies its pressure and pose.
            auto mid = *prior_drag;
            mid.sample.client.x = std::midpoint(mid.sample.client.x, p.sample.client.x);
            mid.sample.client.y = std::midpoint(mid.sample.client.y, p.sample.client.y);
            mid.axes.time_ns = std::midpoint(mid.axes.time_ns, p.axes.time_ns);
            gesture->feed(mid.sample, mid.axes);
            ++inserted;
        }
        gesture->feed(p.sample, p.axes);
        if (moving)
            before_drag = prior_drag->sample.client;
        prior_drag = p;
    }
    std::optional<DisplayJob> queued;  // worker presentation mutex
    StrokeTiles published;             // presentation thread only
    void signal() noexcept {
        if (wake)
            try {
                wake();
            } catch (...) { /* the UI also polls */
            }
    }
    void fail() noexcept {
        {
            std::lock_guard lock(outbox);
            if (cancelled.exchange(true))
                return;
            failure = std::current_exception();
        }
        stop_prepare.request_stop();
        signal();
    }
    void present(DisplayJob frame) noexcept {
        try {
            if (cancelled.load())
                return;
            const auto start = Clock::now();
            auto& next = frame.value;
            if (frame.scene) {
                auto painted = published.paint(*frame.scene, frame.changes);
                if (next.patch && painted) {
                    painted->settled_spans = next.patch->settled_spans;
                    painted->tip_spans = next.patch->tip_spans;
                }
                next.patch = std::move(painted);
            }
            next.display_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            {
                std::lock_guard lock(outbox);
                if (cancelled.load())
                    return;
                if (newest && !next.patch && !next.complete)
                    next.patch = std::move(newest->patch);
                newest = std::move(next);
            }
            signal();
        } catch (...) {
            fail();
        }
    }
    bool clear_lines() {
        auto& doc = *shadow.active().document;
        if (doc.region_selection.state != SelectionLayerState::FullPlane || !doc.data.dga)
            throw std::invalid_argument("brush.target");
        // The queue already holds a private snapshot and the UI owns the
        // single undo transaction. A whole plane needs neither a spatial
        // extraction nor the native clipboard's per-line history packet.
        std::uint64_t storage{}, work{};
        bool changed = false;
        for (const auto& [i, planes] : *style.targets) {
            auto& layer = doc.data.layers.at(i);
            if ((layer.family != 0x22100000 && layer.family != 0x24400000) || layer.opaque ||
                !layer.common.runtime_operable || layer.common.flags[0] || !layer.common.flags[1] ||
                !layer.appearance.visible() || layer.appearance.group_locked || layer.appearance.lock_alpha)
                throw std::invalid_argument("brush.target");
            for (const auto index : planes) {
                const auto& plane = layer.planes.at(index);
                if (plane.opaque || plane.raster || plane.common.flags[0] || !plane.common.flags[1] ||
                    (plane.family != 0x21210001 && plane.family != 0x21220001))
                    throw std::invalid_argument("brush.target");
            }
            vector_clear_detail::admit_clear_driver_owner(layer, work, style.cancellation);
            const auto result = vector_clear_detail::clear_driver_owner(
                doc.data, i, {style.clear_flags, true}, doc.region_selection, false, storage, work, style.cancellation);
            if (!result.handled || result.cancelled || !result.error.empty())
                throw std::runtime_error(result.error.empty() ? "brush.target" : result.error);
            if (result.storage_changed)
                for (auto index : planes)
                    doc.data.layers.at(i).planes.at(index).ink.reset();
            changed |= result.storage_changed;
        }
        return changed;
    }
    template <class Submit> void consume(std::deque<Packet>& input, Submit&& submit) noexcept {
        Update next;
        const auto start = Clock::now();
        try {
            for (const auto& p : input) {
                if (cancelled.load())
                    return;
                if (style.clear_selection && style.implicit_full && style.targets) {
                    if (p.release) {
                        next.changed = clear_lines();
                        next.complete = true;
                    }
                } else if (!gesture) {
                    gesture = std::make_unique<Gesture>(shadow, style, p.sample, p.axes, surface);
                    if (!p.sample.shift)
                        before_drag = p.sample.client;
                } else if (p.release) {
                    next.changed = gesture->finish(p.sample, &next.patch, p.axes);
                    next.complete = true;
                    gesture.reset();
                } else
                    drag(p);
                ++received;
            }
            if (gesture && !next.complete && !cancelled.load())
                next.patch = gesture->preview();
            next.inserted = inserted;
            queue_max =
                std::max(queue_max, std::chrono::duration<double, std::milli>(start - input.front().received).count());
            next.max_queue_ms = queue_max;
            next.time_ns = input.back().axes.time_ns;
            next.received = input.back().received;
            next.packets = received;
            next.work_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            work_max = std::max(work_max, next.work_ms);
            next.max_batch_ms = work_max;
            if (cancelled.load())
                return;
            DisplayJob job;
            job.value = std::move(next);
            if (surface->updates) {
                job.changes = std::move(*surface->updates);
                surface->updates.reset();
                job.scene = surface->result;
            }
            submit(std::move(job));
        } catch (...) {
            fail();
        }
    }
};
struct StrokeQueue::Worker {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::shared_ptr<Stream>> ready;
    // Queued target and committed projections are owned by the UI thread.
    // The stamp worker alone publishes the base image of a priming surface.
    Origin target;
    std::weak_ptr<Document> prepared_owner;
    std::shared_ptr<StrokeSurface> next_surface;
    // One reversible indexed edit, never a chain of retained scenes. The
    // opposite projection shares unchanged raster tiles with next_surface.
    struct Peer {
        std::shared_ptr<StrokeSurface> surface;
        HistoryStep direction{};
    } peer;
    bool request_device{};
    std::weak_ptr<Stream> pending_prime;
    struct BuildIndex {
        Layer layer;
        std::promise<StrokeSurface::IndexSlot::Ptr> publish;
        std::stop_token cancelled;
    };
    struct FillJob {
        DocumentData data;
        std::promise<StrokeSurface::Scene> publish;
        std::stop_token cancelled;
    };
    std::optional<FillJob> fill_job;
    std::stop_source stop_fill;
    std::condition_variable index_cv;
    std::optional<BuildIndex> job;
    void index(const Layer& layer, StrokeSurface& surface, std::stop_token cancel = {}) {
        if (!drawing_edit::Index::supported(layer))
            return;
        BuildIndex task{layer, {}, cancel};
        surface.index.pending = task.publish.get_future().share();
        {
            std::lock_guard lock(mutex);
            job.emplace(std::move(task));
        }
        index_cv.notify_one();
    }
    void index_loop(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::optional<BuildIndex> task;
            std::optional<FillJob> fill;
            {
                std::unique_lock lock(mutex);
                index_cv.wait(lock, [&] { return stop.stop_requested() || job || fill_job; });
                if (stop.stop_requested())
                    return;
                if (job)
                    task.swap(job);
                else
                    fill.swap(fill_job);
            }
            if (fill) {
                StrokeSurface::Scene source;
                if (!fill->cancelled.stop_requested())
                    try {
                        source = prepare(fill->data, true, fill->cancelled);
                    } catch (const std::exception&) { /* the operation can prepare its own view */
                    }
                fill->publish.set_value(std::move(source));
                continue;
            }
            StrokeSurface::IndexSlot::Ptr result;
            if (!task->cancelled.stop_requested())
                try {
                    result = std::make_shared<const drawing_edit::Index>(task->layer);
                } catch (const std::exception&) {
                }
            if (task->cancelled.stop_requested())
                result.reset();
            task->publish.set_value(std::move(result));
        }
    }
    std::mutex display_mutex;
    std::condition_variable display_cv;
    std::deque<std::shared_ptr<Stream>> displays;
    void display(const std::shared_ptr<Stream>& stream, DisplayJob job) {
        {
            std::lock_guard lock(display_mutex);
            if (stream->cancelled)
                return;
            if (stream->queued)
                job.absorb(*stream->queued);
            else
                displays.push_back(stream);
            stream->queued = std::move(job);
        }
        display_cv.notify_one();
    }
    void display_loop(std::stop_token stop) {
#ifdef __APPLE__
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        while (!stop.stop_requested()) {
            std::shared_ptr<Stream> stream;
            std::optional<DisplayJob> frame;
            {
                std::unique_lock lock(display_mutex);
                display_cv.wait(lock, [&] { return stop.stop_requested() || !displays.empty(); });
                if (stop.stop_requested())
                    return;
                stream = std::move(displays.front());
                displays.pop_front();
                frame.swap(stream->queued);
            }
            stream->present(std::move(*frame));
        }
    }
    std::jthread presentation;
    std::jthread indexer;
    std::jthread thread;
    Worker()
        : presentation([this](std::stop_token stop) { display_loop(stop); }),
          indexer([this](std::stop_token stop) { index_loop(stop); }),
          thread([this](std::stop_token stop) { run(stop); }) {}
    ~Worker() {
        {
            std::lock_guard lock(mutex);
            job.reset();
            stop_fill.request_stop();
            fill_job.reset();
            indexer.request_stop();
            thread.request_stop();
        }
        {
            std::lock_guard lock(display_mutex);
            presentation.request_stop();
        }
        display_cv.notify_all();
        index_cv.notify_one();
        cv.notify_one();
    }
    void post(const std::shared_ptr<Stream>& stream, Packet p) {
        {
            std::lock_guard lock(mutex);
            if (stream->cancelled)
                return;
            if (stream->inbox.empty())
                ready.push_back(stream);
            stream->inbox.push_back(std::move(p));
        }
        cv.notify_one();
    }
    void run(std::stop_token stop) {
#ifdef __APPLE__
        // The main thread waits for this work to show a new pen sample.
        // The spatial index and asset scans keep their normal priority.
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        auto sampler = std::make_shared<WarpSampler>(true);
        for (;;) {
            std::shared_ptr<Stream> stream;
            std::deque<Packet> input;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return stop.stop_requested() || request_device || !ready.empty(); });
                if (stop.stop_requested())
                    return;
                if (std::exchange(request_device, false)) {
                    lock.unlock();
                    sampler->warm();
                    continue;
                }
                stream = std::move(ready.front());
                ready.pop_front();
                stream->inbox.swap(input);
            }
            if (stream->cancelled)
                continue;
            if (stream->preload) {
                try {
                    stream->surface->base =
                        prepare(*stream->preload, stream->source.antialias, stream->stop_prepare.get_token());
                    stream->surface->published.store(true, std::memory_order_release);
                } catch (const std::exception&) { /* ordinary rendering will report any unsupported source */
                }
                continue;
            }
            if (!input.empty()) {
                if (stream->prepared) {
                    stream->surface->base = stream->prepared->base;
                    stream->prepared.reset();
                }
                if (stream->style.tool == Tool::Liquify && stream->style.process.gpu)
                    sampler->warm();
                stream->surface->sampler = sampler;
                stream->consume(input, [&](DisplayJob job) {
                    job.value.gpu_batches = sampler->on_device();
                    job.value.cpu_batches = sampler->on_cpu();
                    display(stream, std::move(job));
                });
            }
        }
    }
};
StrokeQueue::StrokeQueue() : worker_(std::make_shared<Worker>()) {
}
void StrokeQueue::warm_liquify() {
    if (!worker_ || !WarpSampler::available())
        return;
    {
        std::lock_guard lock(worker_->mutex);
        worker_->request_device = true;
    }
    worker_->cv.notify_one();
}
void StrokeQueue::shutdown() {
    worker_.reset();
}
StrokeQueue::~StrokeQueue() = default;
std::shared_ptr<const PreviewScene> StrokeQueue::drawing_scene(const Project& p) const {
    if (!worker_ || !worker_->target.antialias || !worker_->next_surface || !p.active_id() ||
        !p.current(worker_->target.key) || worker_->prepared_owner.lock() != p.active().document ||
        !worker_->next_surface->published.load(std::memory_order_acquire))
        return {};
    return worker_->next_surface->base;
}
StrokeQueue::Spatial StrokeQueue::spatial(const Project& p, std::shared_future<Spatial>* pending) const {
    if (pending)
        *pending = {};
    if (!worker_ || !p.active_id() || !worker_->next_surface || !p.current(worker_->target.key) ||
        worker_->prepared_owner.lock() != p.active().document || !p.active().document->data.active_plane() ||
        origin(p, worker_->target.antialias) != worker_->target)
        return {};
    const auto& index = worker_->next_surface->index;
    if (pending)
        *pending = index.pending;
    return index.load();
}
Document::SelectionEffect StrokeQueue::select_region(Project& p, RegionSelection next, const std::string& label) {
    auto& doc = *p.active().document;
    const bool matches = worker_->next_surface && worker_->prepared_owner.lock() == p.active().document &&
                         settled(doc) && doc.data.active_plane() &&
                         origin(p, worker_->target.antialias) == worker_->target;
    const auto effect = doc.select_region_with_effect(std::move(next), label);
    worker_->peer = {};
    // The mask is copied afresh on begin(). Only retag the UI-owned target,
    // never an outstanding contact or a priming job owned by the worker.
    if (matches && effect == Document::SelectionEffect::MaskOnly)
        worker_->target.key = p.key(p.active_id());
    return effect;
}
void StrokeQueue::history_step(Project& p, HistoryStep direction) {
    auto owner = p.active().document;
    auto& worker = *worker_;
    auto& peer = worker.peer;
    auto expected = worker.target;
    const bool paired = peer.surface && peer.direction == direction && worker.prepared_owner.lock() == owner &&
                        settled(*owner) && owner->data.active_plane() && origin(p, expected.antialias) == expected;
    if (direction == HistoryStep::Redo)
        owner->redo();
    else
        owner->undo();
    // Always replay Document history first. A different edit, layer,
    // generation or requested direction requires a fresh preparation.
    ++expected.key.generation;
    if (!paired || !settled(*owner) || !owner->data.active_plane() || origin(p, expected.antialias) != expected) {
        peer = {};
        return;
    }
    worker.target = expected;
    worker.next_surface.swap(peer.surface);
    peer.direction = direction == HistoryStep::Undo ? HistoryStep::Redo : HistoryStep::Undo;
}
void StrokeQueue::discard_prepared() {
    // An undoable stroke owns its own snapshot. Only cancel speculative
    // scene/index construction. An already running job keeps its own data.
    if (auto older = worker_->pending_prime.lock()) {
        older->stop_prepare.request_stop();
        older->cancelled = true;
        std::lock_guard lock(worker_->mutex);
        std::erase(worker_->ready, older);
    }
    worker_->stop_fill.request_stop();
    worker_->pending_prime.reset();
    worker_->peer = {};
    worker_->next_surface.reset();
    worker_->prepared_owner.reset();
    worker_->target = {};
}
void StrokeQueue::prime(Project& project, bool aa) {
    if (!project.editable() || !project.active().document->data.active_plane()) {
        if (worker_->next_surface)
            discard_prepared();
        return;
    }
    auto key = origin(project, aa);
    if (worker_->next_surface && worker_->prepared_owner.lock() == project.active().document &&
        worker_->target.key == key.key && worker_->target.antialias == aa) {
        if (worker_->target.layer == key.layer)
            return;
        // Selection alone changes the spatial index, not the composited
        // drawing. Keep any in-flight preparation ahead of contacts in FIFO.
        worker_->peer = {};
        auto& surface = *worker_->next_surface;
        surface.index = {};
        worker_->target = key;
        const auto& data = project.active().document->data;
        auto pending = worker_->pending_prime.lock();
        worker_->index(data.layers.at(data.current_layer), surface,
                       pending ? pending->stop_prepare.get_token() : std::stop_token{});
        return;
    }
    discard_prepared();
    auto s = std::make_shared<Stream>();
    s->source = key;
    s->surface = std::make_shared<StrokeSurface>();
    const auto& d = project.active().document->data;
    auto& view = s->preload.emplace();
    view.dga = d.dga;
    view.base = d.base;
    view.layers = d.layers;
    view.groups = d.groups;
    view.encoded_reference = d.encoded_reference;
    view.current_layer = d.current_layer;
    view.unrestored_external_content = d.unrestored_external_content;
    worker_->next_surface = s->surface;
    worker_->target = key;
    worker_->prepared_owner = project.active().document;
    worker_->index(d.layers.at(d.current_layer), *s->surface, s->stop_prepare.get_token());
    worker_->pending_prime = s;
    {
        std::lock_guard lock(worker_->mutex);
        worker_->ready.push_back(s);
    }
    worker_->cv.notify_one();
}
void StrokeQueue::warm_fill(Project& p, Tool tool, const ProcessSettings& settings) {
    if (!worker_ || !worker_->next_surface || worker_->target.antialias ||
        (tool != Tool::SelectRegion && tool != Tool::FillRegion) || settings.centerline || !settings.all_layers ||
        !p.editable() || !p.current(worker_->target.key) || worker_->prepared_owner.lock() != p.active().document)
        return;
    auto& reference = worker_->next_surface->reference;
    if (reference.view || reference.pending.valid())
        return;
    const auto& d = p.active().document->data;
    if (!d.active_plane())
        return;
    worker_->stop_fill.request_stop();
    worker_->stop_fill = std::stop_source{};
    Worker::FillJob job;
    job.cancelled = worker_->stop_fill.get_token();
    job.data.dga = d.dga;
    job.data.base = d.base;
    job.data.layers = d.layers;
    job.data.groups = d.groups;
    job.data.current_layer = d.current_layer;
    job.data.encoded_reference = d.encoded_reference;
    job.data.unrestored_external_content = d.unrestored_external_content;
    reference.pending = job.publish.get_future().share();
    {
        std::lock_guard lock(worker_->mutex);
        worker_->fill_job.emplace(std::move(job));
    }
    worker_->index_cv.notify_one();
}
std::unique_ptr<StrokeQueue::Contact> StrokeQueue::begin(Project& project, const StrokeOptions& style,
                                                         VectorBrushStrokeSample press, PenAxes axes, std::string label,
                                                         std::function<void()> wake) {
    auto received = Clock::now();
    if (!project.editable())
        throw std::logic_error("No editable exposure");
    auto original = project.active().document;
    if (!settled(*original) || !original->data.active_plane())
        throw std::logic_error("brush.target");
    auto handle = std::unique_ptr<Contact>(new Contact);
    handle->worker_ = worker_;
    handle->key_ = project.key(project.active_id());
    handle->owner_ = original;
    handle->layer_ = original->data.layers.at(original->data.current_layer).common.runtime_identity;
    handle->plane_ = original->data.active_plane()->common.runtime_identity;
    handle->selection_ = original->region_selection_generation();
    handle->mask_ = mask_generation(*original);
    auto s = std::make_shared<Stream>();
    handle->stream_ = s;
    s->surface = std::make_shared<StrokeSurface>();
    s->surface->defer_display = true;
    if (style.clear_selection && style.implicit_full && style.targets) {
        // A full vector clear has no stroke preview and consumes no drawing
        // index. Do not queue a render of the old lines ahead of their removal.
        discard_prepared();
        s->source = origin(project, style.live_antialias);
    } else {
        prime(project, style.live_antialias);
        s->source = worker_->target;
        s->prepared = worker_->next_surface;
        // Snapshot the layer-specific future on the UI thread. The stamp worker
        // reads only the shared scene after its preparation has completed.
        if (style.input_path && (style.tool == Tool::FillRegion || style.tool == Tool::SelectRegion) &&
            style.process.all_layers && !style.process.centerline)
            s->surface->reference = s->prepared->reference;
        s->surface->index = s->prepared->index;
    }
    s->style = style;
    s->style.cancellation = s->stop_prepare.get_token();
    s->wake = std::move(wake);
    s->label = std::move(label);
    Drawing item;
    item.id = handle->key_.id;
    item.document = std::make_shared<Document>(original->data);
    auto& copy = *item.document;
    copy.region_selection = style.clear_selection && style.implicit_full && !original->region_selection.active()
                                ? full_selection(copy.data.base.width(), copy.data.base.height())
                                : original->region_selection;
    if (style.clear_selection && style.implicit_full && copy.data.active_plane()) {
        auto i = std::size_t(copy.data.current_layer);
        if (style.targets)
            mark_art(copy.data, *style.targets);
        else
            mark_art(copy.data, {{i, {std::size_t(copy.data.layers[i].current_plane)}}});
    }
    if (copy.region_selection.mask)
        copy.region_selection.mask = std::make_shared<BinaryMask>(*copy.region_selection.mask);
    copy.application_vector_selection_flags = original->application_vector_selection_flags;
    copy.vector_indication_active = original->vector_indication_active;
    copy.publish_attached_temporary_layers(original->attached_temporary_layers());
    s->shadow.active_ = item.id;
    s->shadow.drawings_.push_back(std::move(item));
    worker_->post(s, {press, axes, received, false});
    return handle;
}
StrokeQueue::Contact::~Contact() {
    if (stream_) {
        stream_->cancelled = true;
        stream_->stop_prepare.request_stop();
    }
}
void StrokeQueue::Contact::send(VectorBrushStrokeSample sample, PenAxes axes, bool release) {
    auto worker = worker_.lock();
    if (closed_ || releasing_ || !worker)
        throw std::logic_error("Stroke is closed");
    worker->post(stream_, {sample, axes, Clock::now(), release});
    ++sent_;
    releasing_ = release;
}
void StrokeQueue::Contact::feed(VectorBrushStrokeSample sample, PenAxes axes) {
    send(sample, axes, false);
}
void StrokeQueue::Contact::end(VectorBrushStrokeSample sample, PenAxes axes) {
    send(sample, axes, true);
}
std::optional<StrokeQueue::Update> StrokeQueue::Contact::poll(Project& p) {
    if (closed_)
        return {};
    std::optional<Update> result;
    {
        std::lock_guard lock(stream_->outbox);
        if (stream_->failure) {
            closed_ = true;
            std::rethrow_exception(stream_->failure);
        }
        // A native event burst can arrive while the worker is already
        // drawing packet one. Leave its cumulative result in the outbox for
        // one pump turn so a fresher frame can supersede it. Never wait or
        // keep deferring under sustained input.
        if (!deferred_ && stream_->newest && !stream_->newest->complete && stream_->newest->packets < sent_) {
            deferred_ = true;
            return {};
        }
        deferred_ = false;
        result.swap(stream_->newest);
    }
    if (!result)
        return {};
    auto doc = owner_.lock();
    if (!doc || !p.editable() || p.active_id() != key_.id || !p.current(key_) || doc != p.active().document ||
        !settled(*doc) || doc->region_selection_generation() != selection_ || mask_generation(*doc) != mask_ ||
        !doc->data.active_plane() || doc->data.active_plane()->common.runtime_identity != plane_ ||
        doc->data.layers.at(doc->data.current_layer).common.runtime_identity != layer_) {
        closed_ = true;
        stream_->cancelled = true;
        stream_->stop_prepare.request_stop();
        throw std::logic_error("brush.stale");
    }
    if (!result->complete)
        return result;
    closed_ = true;
    if (result->changed && stream_->style.tool == Tool::SelectRegion) {
        // A selection has its own mask history. Swapping a duplicate art
        // snapshot here would lose the mask and incorrectly dirty the cel.
        auto& next = stream_->shadow.active().document->region_selection;
        auto effect = doc->select_region_with_effect(std::move(next), stream_->label);
        if (auto worker = worker_.lock()) {
            worker->peer = {};
            if (effect == Document::SelectionEffect::MaskOnly && worker->target == stream_->source &&
                worker->prepared_owner.lock() == doc)
                worker->target.key = p.key(p.active_id());
        }
        return result;
    }
    if (result->changed) {
        auto& ready = stream_->shadow.active().document->data;
        const auto preserve = ready.layers.size() == doc->data.layers.size() ? HistorySelection::PreserveCurrent
                                                                             : HistorySelection::RestoreSnapshot;
        // The background writer can advance the on-disk baseline without
        // changing the drawing. Keep it when the worker publishes its edit.
        if (stream_->style.clear_selection && stream_->style.implicit_full)
            restore_art_marks(ready, doc->data);
        ready.original = doc->data.original;
        ready.original_content = doc->data.original_content;
        std::swap(doc->data, ready);
        try {
            doc->commit(std::move(ready), stream_->label, preserve);
        } catch (...) {
            std::swap(doc->data, ready);
            throw;
        }
    }
    if (auto worker = worker_.lock(); worker && result->changed) {
        worker->peer = {};
        if (!stream_->surface->result)
            return result;
        // Transfer the completed projection without allocating a second
        // container after the document has already accepted the edit.
        auto ready = std::move(stream_->surface);
        // Retain a single previous surface for raster edits as well. Their
        // scene is equally reversible even though they have no vector index.
        if ((ready->revised ||
             (doc->data.active_plane() && (doc->data.active_plane()->raster || doc->data.active_plane()->ink))) &&
            worker->next_surface && worker->target == stream_->source && worker->prepared_owner.lock() == doc &&
            doc->can_undo() && !doc->vector_indication_active)
            worker->peer = {worker->next_surface, HistoryStep::Undo};
        ready->base = std::move(ready->result);
        ready->published.store(true, std::memory_order_release);
        ready->index.store(std::move(ready->revised));
        worker->target = origin(p, stream_->style.live_antialias);
        worker->prepared_owner = doc;
        worker->next_surface = std::move(ready);
        if (!worker->next_surface->index.value)
            try {
                worker->index(doc->data.layers.at(doc->data.current_layer), *worker->next_surface);
            } catch (const std::bad_alloc&) {
                // The next indexed tool can build it on demand.
            }
    }
    return result;
}
}  // namespace retas::studio
