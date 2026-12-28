#pragma once
#include "protocol.hpp"
#include "retas/studio/sdk.hpp"
#include <deque>
#include <chrono>
#include <stop_token>

namespace retas::studio::sdk {
using Clock = std::chrono::steady_clock;
// A drawing read grant covers materialized artwork. Private provider parameters
// and pre-effect originals are available only through object.get by their owner.
inline DocumentData share_artwork(const DocumentData& data) {
    auto copy = data;
    for (auto& layer : copy.layers)
        layer.provider_object.reset();
    return copy;
}
struct JournalEntry {
    uint64_t seq;
    unsigned required;
    Json body;
    PluginCaller private_to;
    unsigned authority;
    uint64_t watermark;
};
struct Receipt {
    PluginCaller caller;
    std::string id, intent;
    Json result;
};
struct CodecStream;
struct ImageEdit {
    Json edit;
    size_t bytes{};
    unsigned grants{};
};
struct PendingJob {
    PluginCaller owner;
    uint64_t provider{};
    Clock::time_point access;
    std::stop_source stop;
    std::future<star::Result> worker;
    std::optional<star::Result> ready;
    std::optional<ImageEdit> image;
    bool cancel{};
    ~PendingJob() { stop.request_stop(); }
};
struct SavedCheckpoint {
    Json header;
    std::vector<Contribution> observers;
    std::future<std::shared_ptr<const Bytes>> encoding;
    std::shared_ptr<const Bytes> bytes;
    size_t offset{};
};
struct Chain {
    Json target, chain;
    std::vector<Contribution> stages;
    unsigned grants{};
    std::string interaction;
    void cancel(Plugins*) noexcept;
    Json points = Json::array(), axes = Json::array();
};
struct Timing {
    const ScoreDocument* sheet{};
    uint64_t state{}, mapping{}, timing{}, page{}, stage{}, media{};
    bool operator==(const Timing&) const = default;
};
struct Artwork {
    const Document* doc{};
    DrawingKey key;
    uint64_t layer{}, plane{}, selection{}, mask{}, navigation{};
    bool blank{};
    bool operator==(const Artwork&) const = default;
};
inline bool same(const PluginCaller& a, const PluginCaller& b) {
    return a.origin == b.origin && a.activation == b.activation;
}
inline ScoreBank bank_of(const Json& bank) {
    require(bank == "primary" || bank == "derived", "Invalid bank");
    return bank == "primary" ? ScoreBank::Primary : ScoreBank::Derived;
}
inline std::string bank_name(ScoreBank b) {
    return b == ScoreBank::Primary ? "primary" : "derived";
}
inline void writable(const View& v) {
    require(!v.busy && !v.work.valid(), "Cut is busy", STAR_BUSY);
}
inline bool expired(const Json& current, const Json& request, std::string_view key) {
    return request.at(key) != current;
}
inline void current(bool ok) {
    require(ok, "Target has changed", RETAS_STALE);
}
inline void refresh(View& view) {
    if (view.refresh)
        view.refresh();
}
inline star::Result ok() {
    return result(Json::object());
}
inline bool ready(const auto& job) {
    return job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
Json check_step(View&, const PluginCaller&, const Json&);
Contribution lookup(View&, const PluginCaller&, const Json&, std::string_view kind = {});
struct Session::State {
    const std::string token = Production::new_id(), epoch = Production::new_id();
    uint64_t seq{}, delivered{}, revision{1}, timing_revision{1}, selection_stamp{1}, view_serial{1}, next_job{};
    bool observed{}, focus_change{true}, delivering{};
    std::optional<Production> source;
    Timing timing;
    struct CatalogEntry {
        DrawingKey key;
        std::string name, track, number;
        std::optional<ScoreBank> bank;
        bool reference;
        bool operator==(const CatalogEntry&) const = default;
    };
    std::vector<CatalogEntry> catalog;
    uint64_t catalog_revision{};
    Artwork artwork;
    std::weak_ptr<Document> owner;
    std::deque<JournalEntry> events;
    std::deque<SavedCheckpoint> checkpoints;
    void deliver_checkpoint(View&);
    std::deque<Receipt> receipts;
    std::optional<Receipt> pending;
    struct Companion {
        std::string client, project;
        std::filesystem::path path;
        std::unique_ptr<Endpoint> endpoint;
        Clock::time_point expires;
    };
    std::map<uint64_t, Companion> companions;
    star::Result companion(View&, const PluginCaller&, const std::string&, const Json&);
    void poll_companions(Session&, View&);
    std::map<std::string, std::unique_ptr<PendingJob>> jobs;
    std::map<std::string, std::shared_ptr<CodecStream>> streams;
    void expire_streams(uint64_t activation = 0);
    star::Result stream(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    std::map<std::string, Chain> chains;
    std::deque<Chain> cancelled;
    std::map<std::pair<std::string, std::string>, Json> memory;
    std::set<TimelinePoint> selection;
    std::optional<std::array<size_t, 4>> rectangle;
    Json cursor() const { return {{"epoch", epoch}, {"seq", seq}}; }
    void emit(std::string topic, unsigned required, Json body, PluginCaller private_to = {}, unsigned authority = ~0u);
    void observe(Project&, const PluginCaller& caller = {}, std::string request = {});
    void deliver(View&);
    Json event_page(const Json&, const PluginCaller&) const;
    Json context(View&, const PluginCaller&, const Json&);
    star::Result dispatch(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result production(View&, const PluginCaller&, const std::string&, const Json&);
    star::Result document(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result sequence(View&, const PluginCaller&, const std::string&, const Json&);
    star::Result timeline(View&, const PluginCaller&, const std::string&, const Json&);
    star::Result services(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result extension(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result image(View&, const PluginCaller&, const std::string&, const Json&);
    star::Result job(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result tools(View&, const PluginCaller&, const Json&);
    star::Result files(View&, const PluginCaller&, const std::string&, const Json&, const std::vector<uint8_t>&);
    star::Result storage(View&, const PluginCaller&, const std::string&, const Json&);
    void poll_jobs();
    Json target(const Project&, DrawingId) const;
};
}  // namespace retas::studio::sdk
