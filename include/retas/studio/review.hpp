#pragma once
#include "retas/archive.hpp"
#include <memory>
#include <string>
#include <vector>

namespace retas::studio {
// The caller supplies authenticated principals and stable project asset IDs.
// Nothing in this model treats a socket, file name or transient DrawingId as
// proof of identity. One board owns the version history for one cut.
enum class Role { Viewer, Artist, Reviewer };
enum class ReviewStatus { Pending, Accepted, Returned };
struct Version {
    std::string asset;
    std::uint64_t revision{};
    std::shared_ptr<const Bytes> drawing;
};
struct Proposal {
    std::uint64_t id{};
    std::string author;
    Version base;
    std::shared_ptr<const Bytes> candidate;
    ReviewStatus status{ReviewStatus::Pending};
};
class ReviewBoard {
    struct State;
    std::unique_ptr<State> state_;

public:
    explicit ReviewBoard(std::string owner);
    ~ReviewBoard();
    void add(const std::string& owner, const std::string& asset, Bytes drawing);
    void grant(const std::string& owner, const std::string& asset, const std::string& principal, Role);
    void revoke(const std::string& owner, const std::string& asset, const std::string& principal);
    Version published(const std::string& principal, const std::string& asset) const;
    // A proposal retains the exact base, even after another artist publishes.
    std::uint64_t submit(const std::string& principal, const Version& base, Bytes candidate);
    std::vector<Proposal> pending(const std::string& principal, const std::string& asset) const;
    Version accept(const std::string& reviewer,
                   std::uint64_t proposal,
                   const Version& reviewed_head,
                   bool replace_diverged = false);
    void return_to_artist(const std::string& reviewer, std::uint64_t proposal);
};
} // namespace retas::studio
