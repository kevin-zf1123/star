#pragma once
#include "retas/studio/plugins.hpp"
#include "../process/channel.hpp"
#include <stop_token>
#include <chrono>
#include <condition_variable>
#include <thread>
#include <mutex>

namespace retas::studio::extension {
class Remote {
    transport::Process child_;
    transport::Endpoint pipe_;
    const retas_host_v1& host_;
    const star_host_v2* host2_{};
    struct Stop {
        transport::Process& child;
        void operator()() const noexcept { child.terminate(); }
    };
    std::stop_callback<Stop> stop_;
    struct Timeout {
        std::mutex mutex;
        std::condition_variable changed;
        std::chrono::steady_clock::time_point until{};
        bool closed{};
        std::thread worker;
        explicit Timeout(transport::Process&);
        ~Timeout();
        void arm(bool on, std::chrono::milliseconds budget = std::chrono::seconds(10));
    };
    std::unique_ptr<Timeout> timeout_;
    bool running_{};
    std::string initial_settings_, sent_settings_;

public:
    Remote(const std::filesystem::path& executable, const PluginInfo&, const retas_host_v1&, const star_host_v2*,
           std::stop_token stop = {});
    ~Remote();
    int activate(unsigned, double);
    star::Result invoke(const Contribution&, const star::Packet&, unsigned grants, std::string_view settings = {});
    bool running() const { return running_; }
};
int serve();
}  // namespace retas::studio::extension
