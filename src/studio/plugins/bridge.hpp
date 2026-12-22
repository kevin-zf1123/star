#pragma once
#include "retas/studio/plugins.hpp"
#include "../process/channel.hpp"

namespace retas::studio::extension {
class Remote {
    transport::Process child_;
    transport::Endpoint pipe_;
    const retas_host_v1& host_;
    bool running_{};

public:
    Remote(const std::filesystem::path& executable, const PluginInfo&, const retas_host_v1&);
    ~Remote();
    int activate(unsigned, double);
    bool running() const { return running_; }
};
int serve();
}  // namespace retas::studio::extension
