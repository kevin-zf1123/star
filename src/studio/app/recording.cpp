#include "recording.hpp"
#include "recording_store.hpp"
#include "../paths.hpp"
#include "retas/studio/production.hpp"
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

namespace retas::studio::recording {
namespace {
using Clock = std::chrono::steady_clock;
void lower_priority() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0);
#elif defined(__linux__)
    setpriority(PRIO_PROCESS, 0, 10);
#endif
}
struct Channel {
    std::atomic_bool ready{}, enabled{}, keep{true}, notify{};
    std::atomic_size_t frames{}, tasks{};
    std::mutex mutex;
    std::string problem;
    // Only accessed by the worker.
    std::string location;
    Cut cut{};
    void refresh(Status result) {
        frames = result.count;
        enabled = result.options.enabled;
        keep = result.options.keep_undone;
        ready = notify = true;
    }
    void fail(const std::exception& ex) {
        std::lock_guard lock(mutex);
        problem = ex.what();
        enabled = false;
        ready = notify = true;
    }
};
using Job = std::function<void(Store&, Channel&)>;
using Signature = std::vector<std::uint64_t>;
Signature display(const Document& doc) {
    Signature data;
    auto add = [&](const CommonElement& c) {
        data.push_back(c.runtime_identity);
        data.push_back(c.color);
        data.push_back(unsigned(c.flags[1]));
        data.push_back(unsigned(c.opacity));
        data.push_back(unsigned(c.opacity_mode));
    };
    for (const auto& layer : doc.data.layers) {
        add(layer.common);
        data.push_back(layer.appearance.blend);
        data.push_back(layer.appearance.group_visible);
        data.push_back(layer.appearance.group_opacity);
        data.push_back(layer.appearance.group_blend);
        data.push_back(layer.appearance.mask_enabled);
        data.push_back(layer.planes.size());
        for (const auto& plane : layer.planes)
            add(plane.common);
    }
    return data;
}
std::string name(const fs::path& path) {
    return "file:" + utf8(fs::absolute(path).lexically_normal());
}
}  // namespace

class Writer {
    struct Work {
        std::shared_ptr<Channel> channel;
        Job job;
        std::size_t bytes{};
        bool read_only{};
    };
    fs::path path;
    std::function<void()> wake;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Work> queue;
    std::size_t retained{};
    bool stopping{};
    // A reopened clean document can reuse its actual undo stack. Weak
    // identity follows that stack, including across drawing renames.
    std::map<std::weak_ptr<Document>, std::string, std::owner_less<>> owners;
    std::jthread thread;

    void loop() {
        lower_priority();
        std::unique_ptr<Store> storage;
        for (;;) {
            Work work;
            {
                std::unique_lock lock(mutex);
                auto available = [&] { return stopping || !queue.empty(); };
                if (!changed.wait_for(lock, std::chrono::seconds(30), available)) {
                    lock.unlock();
                    // A pending export may still own segment leases. Keep
                    // those identities across idle periods and encoder resets.
                    if (storage)
                        storage->release_encoder();
                    lock.lock();
                    changed.wait(lock, available);
                }
                if (queue.empty())
                    return;
                work = std::move(queue.front());
                queue.pop_front();
            }
            auto& state = *work.channel;
            try {
                if (!storage && work.read_only && !fs::exists(path)) {
                    state.refresh({});
                } else {
                    if (!storage)
                        storage = std::make_unique<Store>(path);
                    work.job(*storage, state);
                }
            } catch (const std::exception& e) {
                if (storage)
                    storage->release_encoder();
                state.fail(e);
            }
            {
                std::lock_guard lock(mutex);
                retained -= work.bytes;
            }
            --state.tasks;
            if (state.notify && wake)
                wake();
        }
    }

public:
    Writer(fs::path directory, std::function<void()> notifier)
        : path(std::move(directory) / "recordings.sqlite3"), wake(std::move(notifier)), thread([this] { loop(); }) {}
    ~Writer() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_one();
    }
    std::string identity(const std::shared_ptr<Document>& document) {
        if (auto it = owners.find(document); it != owners.end())
            return it->second;
        std::erase_if(owners, [](const auto& x) { return x.first.expired(); });
        return owners.emplace(document, Production::new_id()).first->second;
    }
    bool submit(const std::shared_ptr<Channel>& state, Job job, std::size_t bytes = 0, bool read_only = false) {
        {
            std::lock_guard lock(mutex);
            // A large individual cel is still allowed. Backlog can never
            // retain an unbounded number of full-sized preview textures.
            if (bytes && retained && (retained + bytes > 128u * 1024 * 1024 || queue.size() >= 24))
                return false;
            queue.push_back({state, std::move(job), bytes, read_only});
            ++state->tasks;
            retained += bytes;
        }
        changed.notify_one();
        return true;
    }
};
std::shared_ptr<Writer> writer(fs::path directory, std::function<void()> wake) {
    return std::make_shared<Writer>(std::move(directory), std::move(wake));
}

struct Session::Impl {
    struct Cursor {
        std::weak_ptr<Document> document;
        std::string owner;
        std::uint64_t generation{}, revision{};
        Signature display;
    };
    struct Pending {
        Step step;
        unsigned width{}, height{};
        Clock::time_point deadline;
        spiderui::Picture picture;
        std::optional<bool> rewind;
    };
    std::shared_ptr<Writer> worker;
    std::shared_ptr<Channel> state = std::make_shared<Channel>();
    fs::path source;
    std::map<DrawingId, Cursor> cursors;
    std::deque<Pending> pending;
    DrawingId active{};
    bool boundary{true};

    void seed(const Project& p) {
        cursors.clear();
        active = p.active_id();
        boundary = true;
        for (const auto& d : p.drawings())
            if (!d.reference_only) {
                auto& doc = *d.document;
                cursors.emplace(d.id, Cursor{d.document,
                                             {},
                                             doc.state_generation(),
                                             doc.history_revision(),
                                             d.id == active ? display(doc) : Signature{}});
            }
    }
    void flush(bool final = false) {
        while (!pending.empty()) {
            auto& first = pending.front();
            if (first.rewind) {
                worker->submit(state, [owner = first.step.owner, revision = first.step.revision,
                                       display = first.step.key.generation,
                                       preserve = *first.rewind](Store& db, Channel& out) {
                    if (out.cut && db.undo(out.cut, owner, revision, preserve, display)) {
                        out.frames = db.status(out.cut).count;
                        out.notify = true;
                    }
                });
            } else if (first.picture) {
                const auto bytes = first.picture->rgba.size();
                const auto queued = worker->submit(
                    state,
                    [event = first.step, picture = std::move(first.picture)](Store& db, Channel& out) {
                        if (!out.cut)
                            return;
                        db.append(out.cut, event, picture);
                        if (++out.frames == 1)
                            out.notify = true;
                    },
                    bytes);
                if (!queued)
                    boundary = true;
            } else if (!final && first.deadline > Clock::now()) {
                break;
            } else {
                boundary = true;
            }
            pending.pop_front();
        }
    }
    void settings(Options options) {
        state->enabled = options.enabled;
        state->keep = options.keep_undone;
        worker->submit(state, [options](Store& db, Channel& out) {
            if (!out.cut)
                out.cut = db.find(out.location, true);
            db.configure(out.cut, options);
        });
    }
};
Session::Session(std::shared_ptr<Writer> worker, const Project& p, std::string_view untitled)
    : impl_(std::make_unique<Impl>()) {
    auto& s = *impl_;
    s.worker = std::move(worker);
    s.source = p.source_path();
    s.state->location = s.source.empty() ? "new:" + std::string(untitled) : name(s.source);
    s.seed(p);
    s.worker->submit(
        s.state,
        [](Store& db, Channel& out) {
            out.cut = db.find(out.location);
            out.refresh(db.status(out.cut));
        },
        0, true);
}
Session::~Session() {
    impl_->flush(true);
}
bool Session::ready() const {
    return impl_->state->ready;
}
bool Session::enabled() const {
    return impl_->state->enabled;
}
bool Session::keep_undone() const {
    return impl_->state->keep;
}
bool Session::busy() const {
    return impl_->state->tasks != 0;
}
std::size_t Session::count() const {
    return impl_->state->frames;
}
std::size_t Session::waiting() const {
    return impl_->pending.size();
}
bool Session::pending(DrawingKey key) const {
    return std::ranges::any_of(impl_->pending,
                               [&](const auto& e) { return !e.rewind && e.step.key == key && !e.picture; });
}
bool Session::poll(const Project& project) {
    auto& s = *impl_;
    if (!s.pending.empty())
        s.flush();
    if (s.source != project.source_path() && !project.source_path().empty()) {
        const bool first = s.source.empty();
        s.source = project.source_path();
        s.worker->submit(s.state, [file = name(s.source), first](Store& db, Channel& out) {
            out.location = file;
            out.cut = db.relocate(out.cut, file, first);
            out.refresh(db.status(out.cut));
        });
        s.boundary = true;
    }
    return s.state->notify.exchange(false);
}
std::string Session::error() {
    auto& s = *impl_->state;
    std::lock_guard lock(s.mutex);
    return std::exchange(s.problem, {});
}
void Session::enable(const Project& project, bool on) {
    if (!ready() || on == enabled())
        return;
    auto& s = *impl_;
    s.flush(true);
    s.seed(project);
    s.settings({on, keep_undone()});
}
void Session::keep(bool on) {
    if (ready() && on != keep_undone()) {
        impl_->flush(true);
        impl_->settings({enabled(), on});
    }
}
void Session::observe(const Drawing& d, bool active, std::uint64_t undone_display) {
    if (d.reference_only || !enabled())
        return;
    auto& s = *impl_;
    const auto& doc = *d.document;
    if (active && s.active != d.id) {
        s.active = d.id;
        s.boundary = true;
    }
    auto& c = s.cursors[d.id];
    const auto generation = doc.state_generation();
    const auto revision = doc.history_revision();
    if (c.document.lock() != d.document) {
        c = {d.document, {}, generation, revision, display(doc)};
        s.boundary = true;
        return;
    }
    if (generation == c.generation) {
        if (active && c.display.empty())
            c.display = display(doc);
        return;
    }
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        return;
    auto next = display(doc);
    const bool visible_change = !c.display.empty() && c.display != next;
    const auto previous = c.revision;
    c.generation = generation;
    c.revision = revision;
    c.display = std::move(next);
    if (previous == revision && !visible_change && !undone_display)
        return;
    if (c.owner.empty())
        c.owner = s.worker->identity(d.document);
    // A newer cache request supersedes an unresolved render for this cel.
    // Never substitute a later generation or let out-of-order completions
    // change the order in which the artist drew on different cels.
    const bool undo = revision < previous || undone_display;
    std::erase_if(s.pending, [&](const auto& e) {
        return !e.rewind && e.step.key.id == d.id &&
               (!e.picture ||
                (undo && !keep_undone() &&
                 (undone_display ? e.step.key.generation == undone_display : e.step.revision > revision)));
    });
    if (undo) {
        const bool preserve = keep_undone();
        // Rewind in input order without cancelling another cel's pending cache.
        s.pending.push_back({{c.owner, {d.id, undone_display}, revision}, 0, 0, {}, {}, preserve});
        s.flush();
        s.boundary = true;
        if (!preserve)
            return;
    }
    if (s.pending.size() >= 8)
        s.flush(true);
    s.pending.push_back({{c.owner, {d.id, generation}, revision, visible_change || s.boundary},
                         unsigned(doc.data.base.width()),
                         unsigned(doc.data.base.height()),
                         Clock::now() + std::chrono::seconds(10)});
    s.boundary = false;
    s.flush();
}
void Session::complete(DrawingKey key, spiderui::Picture picture) {
    auto& s = *impl_;
    const auto it = std::ranges::find_if(s.pending, [&](const auto& e) { return !e.rewind && e.step.key == key; });
    if (it == s.pending.end() || it->picture)
        return;
    if (picture && picture->width == it->width && picture->height == it->height) {
        it->picture = std::move(picture);
    } else {
        s.pending.erase(it);
        s.boundary = true;
    }
    s.flush();
}
void Session::clear() {
    auto& s = *impl_;
    s.pending.clear();
    s.boundary = true;
    s.worker->submit(s.state, [](Store& db, Channel& out) {
        if (out.cut)
            db.clear(out.cut);
        out.frames = 0;
        out.notify = true;
    });
}
std::future<media::RecordingExport> Session::snapshot(media::MovieOutput options) {
    auto promise = std::make_shared<std::promise<media::RecordingExport>>();
    auto future = promise->get_future();
    impl_->flush(true);
    impl_->worker->submit(impl_->state, [promise, options](Store& db, Channel& out) {
        try {
            promise->set_value(db.snapshot(out.cut, options));
        } catch (...) {
            promise->set_exception(std::current_exception());
        }
    });
    return future;
}
}  // namespace retas::studio::recording
