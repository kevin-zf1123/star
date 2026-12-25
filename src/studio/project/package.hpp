#pragma once
#include "retas/studio/profile.hpp"
#include "retas/native_preference_host.hpp"
#include "retas/archive.hpp"
#include "../paths.hpp"
#include <memory>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <mutex>
#include <stop_token>

namespace retas::studio {
// Each open package owns a private native cut. The ZIP is the durable
// project. Its working directory is never a session identity or an export.
struct WrittenDrawing;
class StarPackage final {
    struct Fingerprint {
        std::uintmax_t size{};
        fs::file_time_type modified{};
        bool operator==(const Fingerprint&) const = default;
    };
    fs::path file_, scratch_, root_, prefix_;
    NativePreferenceEncoding fallback_{65001};
    std::optional<Fingerprint> saved_;
    std::atomic_bool detached_{};
    std::mutex writer_;
    explicit StarPackage(fs::path);
    static Fingerprint fingerprint(const fs::path&);
    void check_file() const;
    void publish_locked(const fs::path&, std::span<const fs::path>, bool);
    void publish_member(const fs::path& overlay, ProjectMetadata* clock);

public:
    ~StarPackage();
    StarPackage(const StarPackage&) = delete;
    static std::shared_ptr<StarPackage> create(const fs::path&);
    static std::shared_ptr<StarPackage> open(const fs::path&, std::stop_token, NativePreferenceEncoding);
    const fs::path& path() const { return file_; }
    const fs::path& root() const { return root_; }
    fs::path title() const { return prefix_.empty() ? file_.stem() : prefix_; }
    void detach() noexcept { detached_ = true; }
    bool detached() const noexcept { return detached_; }
    void write_profile(const fs::path&, ProjectMetadata&, const ColorProfile&,
                       std::optional<std::vector<ExposureBinding>> bindings = {});
    bool contains(const fs::path&) const;
    // Overlay a prepared directory onto the current ZIP under an exclusive
    // publication lock. Existing compressed members are copied verbatim.
    void publish(const fs::path& overlay, std::span<const fs::path> removed = {}, bool replace_current = false);
    void write_drawing(WrittenDrawing&, const Bytes* prior_ink);
    void put(const fs::path& member, std::span<const std::uint8_t> contents, ProjectMetadata* clock = nullptr);
    void put_matching(const fs::path& member, std::span<const std::uint8_t> contents, const Bytes* before);
};
}  // namespace retas::studio
