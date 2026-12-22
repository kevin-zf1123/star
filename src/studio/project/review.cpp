#include "retas/studio/review.hpp"
#include "retas/document.hpp"
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace retas::studio {
namespace {
struct Asset {
    bool dga{};
    std::map<std::string, Role> members;
    std::vector<std::shared_ptr<const Bytes>> revisions;
};
void require_id(const std::string& id) {
    if (id.empty() || id.find('\0') != id.npos)
        throw std::invalid_argument("Empty or invalid review identity");
}
void verify(const Asset& asset, const Version& base) {
    if (!base.revision || base.revision > asset.revisions.size() || !base.drawing ||
        *asset.revisions[base.revision - 1] != *base.drawing)
        throw std::invalid_argument("Unknown base version");
}
}  // namespace
struct ReviewBoard::State {
    std::string owner;
    std::map<std::string, Asset> assets;
    std::map<std::uint64_t, Proposal> proposals;
    std::uint64_t next{1};
    mutable std::mutex mutex;
    explicit State(std::string who) : owner(std::move(who)) { require_id(owner); }
    void check_owner(const std::string& principal) const {
        if (principal != owner)
            throw std::logic_error("Only the project owner can change access");
    }
    Role access(const std::string& principal, const Asset& asset) const {
        if (principal == owner)
            return Role::Reviewer;
        auto it = asset.members.find(principal);
        if (it == asset.members.end())
            throw std::logic_error("No access to the requested asset");
        return it->second;
    }
    Proposal& to_review(const std::string& reviewer, std::uint64_t id) {
        auto& p = proposals.at(id);
        if (access(reviewer, assets.at(p.base.asset)) != Role::Reviewer)
            throw std::logic_error("Review permission required");
        if (p.status != ReviewStatus::Pending)
            throw std::logic_error("Proposal has already been reviewed");
        return p;
    }
};
ReviewBoard::ReviewBoard(std::string owner) : state_(std::make_unique<State>(std::move(owner))) {
}
ReviewBoard::~ReviewBoard() = default;
void ReviewBoard::add(const std::string& owner, const std::string& id, Bytes bytes) {
    state_->check_owner(owner);
    require_id(id);
    Asset asset;
    asset.dga = decode_cel(bytes).dga;
    asset.revisions.emplace_back(std::make_shared<const Bytes>(std::move(bytes)));
    std::lock_guard lock(state_->mutex);
    if (!state_->assets.try_emplace(id, std::move(asset)).second)
        throw std::invalid_argument("Duplicate review asset");
}
void ReviewBoard::grant(const std::string& owner, const std::string& id, const std::string& principal, Role role) {
    state_->check_owner(owner);
    require_id(principal);
    if (principal == owner || !(role == Role::Viewer || role == Role::Artist || role == Role::Reviewer))
        throw std::invalid_argument("Invalid access grant");
    std::lock_guard lock(state_->mutex);
    state_->assets.at(id).members.insert_or_assign(principal, role);
}
void ReviewBoard::revoke(const std::string& owner, const std::string& id, const std::string& principal) {
    state_->check_owner(owner);
    if (principal == owner)
        throw std::logic_error("Project owner cannot be revoked");
    std::lock_guard lock(state_->mutex);
    state_->assets.at(id).members.erase(principal);
}
Version ReviewBoard::published(const std::string& actor, const std::string& id) const {
    std::lock_guard lock(state_->mutex);
    auto& item = state_->assets.at(id);
    state_->access(actor, item);
    return {id, item.revisions.size(), item.revisions.back()};
}
std::uint64_t ReviewBoard::submit(const std::string& actor, const Version& base, Bytes bytes) {
    auto check = [&]() -> const Asset& {
        const auto& asset = state_->assets.at(base.asset);
        if (state_->access(actor, asset) != Role::Artist && actor != state_->owner)
            throw std::logic_error("Only an assigned artist or the owner can submit");
        verify(asset, base);
        return asset;
    };
    {
        std::lock_guard lock(state_->mutex);
        (void)check();
    }
    const auto dga = decode_cel(bytes).dga;
    auto revision = std::make_shared<const Bytes>(std::move(bytes));
    std::lock_guard lock(state_->mutex);
    auto& asset = check();
    if (dga != asset.dga)
        throw std::invalid_argument("A proposal cannot change the drawing format");
    if (!state_->next)
        throw std::overflow_error("Proposal IDs exhausted");
    Version actual{base.asset, base.revision, asset.revisions.at(base.revision - 1)};
    const auto id = state_->next;
    state_->proposals.emplace(id, Proposal{id, actor, std::move(actual), std::move(revision)});
    ++state_->next;
    return id;
}
std::vector<Proposal> ReviewBoard::pending(const std::string& actor, const std::string& id) const {
    std::lock_guard lock(state_->mutex);
    auto role = state_->access(actor, state_->assets.at(id));
    std::vector<Proposal> result;
    for (auto& [_, p] : state_->proposals)
        if (p.base.asset == id && p.status == ReviewStatus::Pending && (role == Role::Reviewer || p.author == actor))
            result.push_back(p);
    return result;
}
Version ReviewBoard::accept(const std::string& actor, std::uint64_t id, const Version& reviewed,
                            bool replace_diverged) {
    std::lock_guard lock(state_->mutex);
    auto& p = state_->to_review(actor, id);
    auto& asset = state_->assets.at(p.base.asset);
    if (reviewed.asset != p.base.asset || reviewed.revision != asset.revisions.size())
        throw std::logic_error("The published drawing changed during review");
    verify(asset, reviewed);
    if (p.base.revision != reviewed.revision && !replace_diverged)
        throw std::logic_error("Compare the branch with the new published version before replacing it");
    Version next{reviewed.asset, reviewed.revision + 1, p.candidate};
    asset.revisions.push_back(next.drawing);
    p.status = ReviewStatus::Accepted;
    return next;
}
void ReviewBoard::return_to_artist(const std::string& actor, std::uint64_t id) {
    std::lock_guard lock(state_->mutex);
    state_->to_review(actor, id).status = ReviewStatus::Returned;
}
}  // namespace retas::studio
