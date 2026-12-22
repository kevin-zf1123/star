#include "parallel.hpp"
#include <algorithm>
#include <exception>
#include <atomic>
#include <mutex>
#include <system_error>
#include <stdexcept>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <condition_variable>
#include <thread>
#include <vector>
#endif

namespace retas::canvas {
namespace {
struct Batch {
    const std::function<void(std::size_t)>& fn;
    std::stop_token stop;
    std::atomic_flag failed{};
    std::exception_ptr first;
    void run(std::size_t i) noexcept {
        if (failed.test() || stop.stop_requested())
            return;
        try {
            fn(i);
        } catch (...) {
            if (!failed.test_and_set())
                first = std::current_exception();
        }
    }
};
#if !defined(__APPLE__) && !defined(_WIN32)
class Team {
    std::mutex mutex_;
    std::condition_variable start_, finish_;
    Batch* batch_{};
    std::size_t count_{}, serial_{}, participants_{}, finished_{};
    std::atomic_size_t next_{};
    bool done_{};
    std::vector<std::jthread> workers_;
    void consume() {
        for (;;) {
            auto i = next_.fetch_add(1, std::memory_order_relaxed);
            if (i >= count_)
                break;
            batch_->run(i);
        }
    }
    void work(std::size_t id, std::size_t last) {
        std::unique_lock lock(mutex_);
        for (;;) {
            start_.wait(lock, [&] { return done_ || last != serial_; });
            if (done_)
                return;
            last = serial_;
            if (id >= participants_)
                continue;
            lock.unlock();
            consume();
            lock.lock();
            if (++finished_ == participants_)
                finish_.notify_one();
        }
    }

public:
    ~Team() {
        {
            std::lock_guard lock(mutex_);
            done_ = true;
        }
        start_.notify_all();
    }
    void run(Batch& b, std::size_t n) {
        auto participants = std::min<std::size_t>(n, std::max(1u, std::thread::hardware_concurrency())) - 1;
        {
            std::lock_guard lock(mutex_);
            while (workers_.size() < participants) {
                try {
                    workers_.emplace_back([this, index = workers_.size(), old = serial_] { work(index, old); });
                } catch (const std::system_error&) {
                    participants = workers_.size();
                    break;
                }
            }
            batch_ = &b;
            count_ = n;
            next_ = 0;
            participants_ = participants;
            finished_ = 0;
            ++serial_;
        }
        start_.notify_all();
        consume();
        std::unique_lock lock(mutex_);
        finish_.wait(lock, [&] { return participants_ == finished_; });
        batch_ = nullptr;
    }
};
#endif
}  // namespace
void parallel_tiles(std::size_t n, bool enabled, std::stop_token stop, const std::function<void(std::size_t)>& fn) {
    Batch b{fn, stop};
    if (n <= 1 || !enabled)
        for (std::size_t i = 0; i < n; ++i)
            b.run(i);
    else {
#ifdef __APPLE__
        dispatch_apply_f(n, DISPATCH_APPLY_AUTO, &b,
                         [](void* ctx, std::size_t i) { static_cast<Batch*>(ctx)->run(i); });
#elif defined(_WIN32)
        // Windows tears down thread-local objects under the loader lock.
        // A DLL thread must never join a worker from that destructor.
        struct Work {
            Batch& batch;
            std::size_t count;
            std::atomic_size_t next{};
            void run() {
                for (;;) {
                    auto i = next.fetch_add(1, std::memory_order_relaxed);
                    if (i >= count)
                        break;
                    batch.run(i);
                }
            }
            static void CALLBACK execute(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) {
                static_cast<Work*>(context)->run();
            }
        } work{b, n};
        auto task = CreateThreadpoolWork(Work::execute, &work, nullptr);
        if (task) {
            auto count = std::min<std::size_t>(n, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
            for (std::size_t i = 1; i < count; ++i)
                SubmitThreadpoolWork(task);
        }
        work.run();
        if (task) {
            WaitForThreadpoolWorkCallbacks(task, FALSE);
            CloseThreadpoolWork(task);
        }
#else
        static thread_local Team team;
        team.run(b, n);
#endif
    }
    if (b.first)
        std::rethrow_exception(b.first);
    if (stop.stop_requested())
        throw std::runtime_error("fill.cancelled");
}
}  // namespace retas::canvas
