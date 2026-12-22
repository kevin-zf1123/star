#include "retas/capacity.hpp"
#include "retas/color_replace_transaction.hpp"
#include "modal_document_guard.hpp"
#include "raster_history.hpp"
#include <cmath>
#include <set>

namespace retas {
namespace {
void settled(const Document& d) {
    if (d.has_text_preview() || d.has_floating_selection() || d.has_floating_transform() || d.has_frame_move() ||
        d.has_vanishing_point_move())
        throw std::logic_error("Color replacement requires settled document content");
}
bool raster_family(std::uint32_t family) {
    switch (family) {
    case 0x10000001:
    case 0x11110002:
    case 0x11410001:
    case 0x11210001:
    case 0x11220001:
    case 0x11240001:
    case 0x12100001:
    case 0x12400001:
    case 0x11110001:
        return true;
    default:
        return false;
    }
}
void reserve_resources(const DocumentData& data, std::uint64_t& bytes, std::uint64_t& work, std::stop_token stop) {
    modal_detail::data_charge(data, bytes);
    // Frozen witness and private candidate may both own backing after COW.
    modal_detail::data_charge(data, bytes);
    for (const auto& layer : data.layers) {
        if (layer.opaque)
            continue;
        for (const auto& plane : layer.planes) {
            modal_detail::poll(stop);
            if (!(plane.family & 0x10000000))
                continue;
            if (!raster_family(plane.family) || plane.opaque || !plane.raster) {
                if (layer.common.depth == 64)
                    break;
                continue;
            }
            const auto& r = *plane.raster;
            if (r.width <= 0 || r.height <= 0 || r.width > retas::capacity::extent ||
                r.height > retas::capacity::extent || !std::isfinite(r.resolution) || r.resolution <= 0 ||
                r.depth != (layer.common.depth == 64 ? 64 : 32) || r.color_order != 3)
                throw std::invalid_argument("Invalid color replacement raster");
            const auto tx = (std::uint64_t(r.width) + 255) / 256, ty = (std::uint64_t(r.height) + 255) / 256;
            modal_detail::charge(work, std::uint64_t(r.width) * r.height, modal_detail::max_work,
                                 "Color replacement size overflow");
            // A transparent-source rule can materialize every tile. Reserve
            // the worst case before copying or modifying any target.
            modal_detail::charge(bytes, tx * ty * r.tile_bytes(), modal_detail::max_bytes,
                                 "Color replacement size overflow");
            for (const auto& [key, tile] : r.tiles)
                if (key.x < 0 || key.y < 0 || std::uint64_t(key.x) >= tx || std::uint64_t(key.y) >= ty || !tile ||
                    tile->size() != r.tile_bytes())
                    throw std::invalid_argument("Invalid color replacement tile");
        }
    }
}
DocumentData comparison(const DocumentData& witness, const DocumentData& live) {
    auto result = witness;
    if (result.layers.size() != live.layers.size())
        throw std::runtime_error("Color replacement document membership changed");
    result.current_layer = live.current_layer;
    // The same selection/visibility fields adopted by Document's typed history
    // are allowed to change without overwriting newer caller state.
    for (std::size_t i = 0; i < result.layers.size(); ++i) {
        auto& to = result.layers[i];
        const auto& from = live.layers[i];
        if (to.planes.size() != from.planes.size())
            throw std::runtime_error("Color replacement plane membership changed");
        to.current_plane = from.current_plane;
        to.visibility_modified = from.visibility_modified;
        to.common.flags[1] = from.common.flags[1];
        to.common.flags[2] = from.common.flags[2];
        for (std::size_t p = 0; p < to.planes.size(); ++p) {
            auto& a = to.planes[p];
            const auto& b = from.planes[p];
            a.visibility_modified = b.visibility_modified;
            a.raster_modified = b.raster_modified;
            a.frame_modified = b.frame_modified;
            a.vanishing_modified = b.vanishing_modified;
            a.common.flags[1] = b.common.flags[1];
            a.common.flags[2] = b.common.flags[2];
        }
    }
    return result;
}
}  // namespace
ColorReplaceTransaction::ColorReplaceTransaction(std::span<const std::shared_ptr<Document>> targets,
                                                 std::span<const ColorReplaceRule> rules, std::string label,
                                                 std::stop_token stop)
    : label_(std::move(label)) {
    if (targets.empty() || targets.size() > retas::capacity::count || rules.size() > retas::capacity::count)
        throw std::length_error("Color replacement target/rule limit exceeded");
    std::uint64_t bytes = rules.size() * sizeof(ColorReplaceRule), work{};
    std::set<Document*> seen;
    std::vector<std::shared_ptr<Document>> owners;
    for (const auto& owner : targets) {
        modal_detail::poll(stop);
        if (!owner)
            throw std::invalid_argument("Null color replacement document");
        if (!seen.insert(owner.get()).second)
            continue;
        settled(*owner);
        reserve_resources(owner->data, bytes, work, stop);
        owners.push_back(owner);
    }
    rules_.assign(rules.begin(), rules.end());
    targets_.reserve(owners.size());
    results_.resize(owners.size());
    for (const auto& owner : owners) {
        const auto generation = owner->state_generation();
        auto witness = modal_detail::frozen(owner->data, stop);
        Document candidate = *owner;
        candidate.data = witness;
        settled(*owner);
        if (owner->state_generation() != generation || owner->path != candidate.path ||
            !modal_detail::data_same(witness, owner->data) ||
            !raster_history_detail::same_identity_layout(witness, owner->data))
            throw std::runtime_error("Color replacement document changed during capture");
        targets_.push_back({owner, generation, std::move(witness), std::move(candidate)});
    }
}
void ColorReplaceTransaction::execute(std::stop_token stop) {
    if (stage_ != Stage::Captured)
        throw std::logic_error("Color replacement transaction is not captured");
    stage_ = Stage::Failed;
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        modal_detail::poll(stop);
        auto& d = targets_[i].candidate;
        auto before = d.data;
        results_[i] = replace_colors(d.data, rules_, stop);
        if (results_[i].cancelled)
            throw std::runtime_error("Color replacement cancelled");
        if (results_[i].modified())
            d.commit(std::move(before), label_, HistorySelection::PreserveCurrent);
    }
    modal_detail::poll(stop);
    stage_ = Stage::Executed;
}
void ColorReplaceTransaction::publish(std::stop_token stop) {
    if (stage_ != Stage::Executed)
        throw std::logic_error("Color replacement transaction is not executed");
    stage_ = Stage::Failed;
    std::vector<DocumentData> comparable;
    comparable.reserve(targets_.size());
    for (auto& target : targets_) {
        modal_detail::poll(stop);
        settled(*target.live);
        comparable.push_back(comparison(target.witness, target.live->data));
        if (target.live->state_generation() != target.generation || target.live->path != target.candidate.path ||
            !modal_detail::data_same(comparable.back(), target.live->data) ||
            !raster_history_detail::same_identity_layout(target.witness, target.live->data))
            throw std::runtime_error("Color replacement document changed before publication");
    }
    for (std::size_t i = 0; i < targets_.size(); ++i)
        if (results_[i].modified()) {
            auto& target = targets_[i];
            target.candidate.adopt_current_selection(*target.live);
            target.candidate.adopt_current_runtime(*target.live);
        }
    // Recheck every source after all potentially throwing preparation. No
    // allocation, callback or cancellation point follows the first live swap.
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        modal_detail::poll(stop);
        const auto& target = targets_[i];
        settled(*target.live);
        if (target.live->state_generation() != target.generation || target.live->path != target.candidate.path ||
            !modal_detail::data_same(comparable[i], target.live->data) ||
            !raster_history_detail::same_identity_layout(target.witness, target.live->data))
            throw std::runtime_error("Color replacement document changed during publication preparation");
    }
    static_assert(std::is_nothrow_swappable_v<Document>);
    modal_detail::poll(stop);
    for (std::size_t i = 0; i < targets_.size(); ++i)
        if (results_[i].modified())
            std::swap(*targets_[i].live, targets_[i].candidate);
    stage_ = Stage::Published;
}
}  // namespace retas
