#include "retas/studio/stage.hpp"
#include "retas/studio/media.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <stdexcept>
#include <utility>

namespace retas::studio {
namespace {
constexpr double epsilon = 1e-7;
void check_stage(bool value) {
    if (!value)
        throw std::invalid_argument("stage.invalid");
}
bool same(double a, double b) {
    return std::abs(a - b) < epsilon;
}
void validate_key(const MotionKey& k) {
    check_stage(std::isfinite(k.frame) && std::abs(k.frame) <= 1.e9 && std::isfinite(k.value) &&
                std::abs(k.value) <= 1.e9 && k.interpolation <= Interpolation::Bezier && std::isfinite(k.incoming) &&
                std::isfinite(k.outgoing) && std::abs(k.incoming) <= 1e9 && std::abs(k.outgoing) <= 1e9 &&
                k.left >= 0 && k.left <= 1 && k.right >= 0 && k.right <= 1);
}
double cubic(double a, double b, double c, double d, double t) {
    double u = 1 - t;
    return a * u * u * u + 3 * b * u * u * t + 3 * c * u * t * t + d * t * t * t;
}
auto locate(auto& keys, double frame) {
    auto it = std::ranges::lower_bound(keys, frame, {}, &MotionKey::frame);
    if (it != keys.begin() && same(std::prev(it)->frame, frame))
        return std::prev(it);
    return it;
}
}  // namespace
double ScalarCurve::at(double time) const {
    if (keys.empty())
        return base;
    auto b = locate(keys, time);
    if (b == keys.end())
        return keys.back().value;
    if (b == keys.begin() || same(b->frame, time))
        return b->value;
    auto& a = *std::prev(b);
    const double length = b->frame - a.frame;
    if (a.interpolation == Interpolation::Hold || length < epsilon)
        return a.value;
    double t = (time - a.frame) / length;
    if (a.interpolation == Interpolation::Linear)
        return std::lerp(a.value, b->value, t);
    if (!same(a.right, 1. / 3) || !same(b->left, 1. / 3)) {
        double lo = 0, hi = 1;
        for (unsigned i = 0; i < 30; ++i) {
            auto mid = (lo + hi) / 2;
            if (cubic(0, a.right, 1 - b->left, 1, mid) < t)
                lo = mid;
            else
                hi = mid;
        }
        t = (lo + hi) / 2;
    }
    return cubic(a.value, a.value + a.outgoing * length * a.right, b->value - b->incoming * length * b->left, b->value,
                 t);
}
const MotionKey* ScalarCurve::find(double frame) const {
    auto it = locate(keys, frame);
    return it == keys.end() || !same(it->frame, frame) ? nullptr : &*it;
}
void ScalarCurve::set(MotionKey key) {
    validate_key(key);
    auto it = locate(keys, key.frame);
    if (it != keys.end() && same(it->frame, key.frame))
        *it = key;
    else
        keys.insert(it, key);
}
bool ScalarCurve::erase(double frame) {
    auto it = locate(keys, frame);
    if (it == keys.end() || !same(it->frame, frame))
        return false;
    if (keys.size() == 1)
        base = it->value;
    keys.erase(it);
    return true;
}
MotionCurves::MotionCurves() {
    for (auto axis : {StageAxis::Scale, StageAxis::ScaleY, StageAxis::Opacity})
        (*this)[axis].base = 100;
}
bool MotionCurves::keyed() const {
    return std::ranges::any_of(channels, [](auto& c) { return !c.keys.empty(); });
}
bool MotionCurves::identity() const {
    using enum StageAxis;
    return !keyed() && (*this)[Scale].base == 100 && (uniform || (*this)[ScaleY].base == 100) &&
           (*this)[Angle].base == 0 && (*this)[Opacity].base == 100 &&
           (*this)[PositionX].base == (*this)[PivotX].base && (*this)[PositionY].base == (*this)[PivotY].base;
}
void StageNode::value(StageAxis axis, double frame, double target, bool recording, Interpolation mode) {
    if (axis == StageAxis::ScaleY && (kind == StageKind::Camera || motion.uniform))
        axis = StageAxis::Scale;
    if (axis == StageAxis::Scale || axis == StageAxis::ScaleY)
        target = std::clamp(target, .01, 100000.);
    if (axis == StageAxis::Opacity)
        target = std::clamp(target, 0., 100.);
    auto& curve = motion[axis];
    if (recording || !curve.keys.empty()) {
        auto before = curve.find(frame);
        auto key = before ? *before : MotionKey{frame, target, mode};
        key.value = target;
        curve.set(key);
    } else
        curve.base = target;
}
Homography StageNode::transform(double frame) const {
    using enum StageAxis;
    auto get = [&](StageAxis a) { return motion[a].at(frame); };
    auto x = get(PositionX), y = get(PositionY);
    const auto scale = std::clamp(get(Scale) * .01, .0001, 1000.);
    const auto sy = kind == StageKind::Camera || motion.uniform ? scale : std::clamp(get(ScaleY) * .01, .0001, 1000.);
    auto anchor = Homography::translate(-get(PivotX), -get(PivotY));
    return Homography::translate(x, y) *
           Homography::rotate(std::remainder(get(Angle), 360.) * std::numbers::pi / 180., {}) *
           Homography::scale(scale, sy) * anchor;
}
void StageNode::key_movie(const MediaClip& clip, int paper_width, int paper_height) {
    using enum StageAxis;
    check_stage(kind == StageKind::Video && clip.info.video());
    if (width && height)
        return;
    auto map = clip.placement(paper_width, paper_height);
    auto origin = map.map({}), right = map.map({1, 0}), bottom = map.map({0, 1}), center = map.map({.5, .5});
    auto ux = right.x - origin.x, uy = right.y - origin.y;
    auto vx = bottom.x - origin.x, vy = bottom.y - origin.y;
    auto x = std::hypot(ux, uy), y = std::hypot(vx, vy);
    check_stage(x > 0 && y > 0 && ux * vy - uy * vx > 0 && std::abs(ux * vx + uy * vy) <= x * y * 1.e-6 &&
                std::abs(map.m[6]) + std::abs(map.m[7]) < 1e-8 && clip.info.width <= capacity::extent &&
                clip.info.height <= capacity::extent);
    width = int(clip.info.width);
    height = int(clip.info.height);
    motion[PivotX].base = width * .5;
    motion[PivotY].base = height * .5;
    motion[PositionX].base = center.x;
    motion[PositionY].base = center.y;
    motion[Scale].base = x * 100. / width;
    motion[ScaleY].base = y * 100. / height;
    motion.uniform = same(motion[Scale].base, motion[ScaleY].base);
    motion[Angle].base = std::atan2(uy, ux) * 180 / std::numbers::pi;
    motion[Opacity].base = 100 * clip.opacity;
}
std::optional<bool> StageLook::eye(std::size_t frame) const {
    auto it = changes.upper_bound(unsigned(std::min<std::size_t>(frame, UINT32_MAX)));
    if (it == changes.begin() || std::prev(it)->second == -1)
        return visible;
    return bool(std::prev(it)->second);
}
void StageLook::set_range(unsigned first, unsigned end, bool open) {
    if (first >= end)
        return;
    auto after = changes.upper_bound(end);
    int resume = after == changes.begin() ? -1 : std::prev(after)->second;
    changes.erase(changes.lower_bound(first), after);
    changes[first] = int(open);
    changes[end] = resume;
    int prior = -1;
    for (auto it = changes.begin(); it != changes.end();)
        if (it->second == prior)
            it = changes.erase(it);
        else {
            prior = it->second;
            ++it;
        }
}
const StageNode* TimelineStage::find(StageId id) const {
    if (!id)
        return nullptr;
    auto it = std::ranges::find(nodes, id, &StageNode::id);
    return it == nodes.end() ? nullptr : &*it;
}
StageNode* TimelineStage::find(StageId id) {
    return const_cast<StageNode*>(std::as_const(*this).find(id));
}
const StageNode* TimelineStage::track(ScoreBank bank, std::size_t row) const {
    for (auto& n : nodes)
        if (n.kind == StageKind::Artwork && n.bank == bank && n.row == row)
            return &n;
    return nullptr;
}
const StageNode* TimelineStage::video(std::uint64_t media) const {
    for (auto& n : nodes)
        if (n.kind == StageKind::Video && n.media == media)
            return &n;
    return nullptr;
}
std::vector<StageId> TimelineStage::children(StageId id) const {
    std::vector<StageId> result;
    for (auto& n : nodes)
        if (n.parent == id)
            result.push_back(n.id);
    return result;
}
std::vector<StageId> TimelineStage::descendants(StageId parent) const {
    std::map<StageId, std::vector<StageId>> by_owner;
    for (auto& n : nodes)
        by_owner[n.parent].push_back(n.id);
    std::vector<StageId> result;
    auto visit = [&](auto&& self, StageId key, unsigned depth) -> void {
        check_stage(depth <= 128);
        auto found = by_owner.find(key);
        if (found == by_owner.end())
            return;
        for (auto id : found->second) {
            result.push_back(id);
            self(self, id, depth + 1);
        }
    };
    visit(visit, parent, 0);
    return result;
}
bool TimelineStage::under(StageId id, StageId group) const {
    auto p = find(id);
    for (unsigned d = 0; p && d <= 128; ++d) {
        if (p->parent == group)
            return true;
        p = find(p->parent);
    }
    return false;
}
std::string TimelineStage::path(StageId id) const {
    auto n = find(id);
    std::string result;
    for (unsigned depth = 0; n && n->parent && depth < 128; ++depth) {
        n = find(n->parent);
        if (n)
            result = n->title + (result.empty() ? "" : " / " + result);
    }
    return result;
}
StageId TimelineStage::add(StageNode node) {
    if (!node.id) {
        for (auto& n : nodes)
            node.id = std::max(node.id, n.id);
        ++node.id;
    }
    check_stage(node.id && !find(node.id) && (!node.parent || (find(node.parent) && find(node.parent)->group())));
    nodes.push_back(std::move(node));
    return nodes.back().id;
}
void TimelineStage::move(std::span<const StageId> list, StageId parent, StageId before) {
    check_stage(!list.empty() && (!parent || (find(parent) && find(parent)->group())) &&
                (!before || (find(before) && find(before)->parent == parent)));
    std::set<StageId> chosen(list.begin(), list.end());
    check_stage(!chosen.contains(before));
    for (auto id : chosen) {
        auto n = find(id);
        check_stage(n && id != parent && !under(parent, id));
        for (auto p = find(n->parent); p; p = find(p->parent))
            check_stage(!chosen.contains(p->id));
    }
    auto copy = *this;
    std::vector<StageNode> moving;
    check_stage(chosen.size() == list.size());
    moving.reserve(list.size());
    for (auto id : list) {
        auto& n = *copy.find(id);
        n.parent = parent;
        moving.push_back(std::move(n));
    }
    std::erase_if(copy.nodes, [&](const auto& n) { return chosen.contains(n.id); });
    auto slot = std::ranges::find(copy.nodes, before, &StageNode::id);
    copy.nodes.insert(slot, std::make_move_iterator(moving.begin()), std::make_move_iterator(moving.end()));
    copy.validate();
    nodes.swap(copy.nodes);
}
StageId TimelineStage::group(std::span<const StageId> list, std::string name, int w, int h) {
    check_stage(!list.empty() && !name.empty() && find(list.front()));
    auto next = *this;
    auto parent = find(list.front())->parent;
    for (auto id : list) {
        check_stage(find(id));
        while (parent && !under(id, parent))
            parent = find(parent)->parent;
    }
    StageNode folder;
    folder.title = std::move(name);
    folder.kind = w || h ? StageKind::Camera : StageKind::Folder;
    folder.width = w;
    folder.height = h;
    folder.parent = parent;
    if (folder.kind == StageKind::Camera) {
        folder.motion[StageAxis::PivotX].base = w * .5;
        folder.motion[StageAxis::PivotY].base = h * .5;
        folder.motion[StageAxis::PositionX].base = w * .5;
        folder.motion[StageAxis::PositionY].base = h * .5;
    }
    const auto id = next.add(std::move(folder));
    auto where = std::ranges::find_if(next.nodes, [&](auto& n) {
        return n.parent == parent &&
               std::ranges::any_of(list, [&](auto key) { return key == n.id || under(key, n.id); });
    });
    if (where != next.nodes.end())
        std::rotate(where, std::prev(next.nodes.end()), next.nodes.end());
    // Grouping preserves the previous sibling order even if the user
    // selected the rows in reverse.
    std::vector<StageId> members;
    for (const auto& n : nodes)
        if (std::ranges::find(list, n.id) != list.end())
            members.push_back(n.id);
    next.move(members, id);
    nodes.swap(next.nodes);
    return id;
}
void TimelineStage::dissolve(StageId id) {
    auto* folder = find(id);
    check_stage(folder && folder->group());
    auto parent = folder->parent;
    auto list = children(id);
    if (!list.empty())
        move(list, parent, id);
    std::erase_if(nodes, [&](const StageNode& n) { return n.id == id; });
}
void TimelineStage::validate() const {
    check_stage(nodes.size() <= 16384);
    std::map<StageId, const StageNode*> index;
    std::set<std::pair<ScoreBank, std::size_t>> tracks;
    std::set<std::uint64_t> videos;
    std::size_t keys = 0;
    for (const auto& n : nodes) {
        check_stage(n.id && n.kind <= StageKind::Camera && n.role <= StageRole::Other &&
                    index.emplace(n.id, &n).second);
        check_stage(n.title.size() <= 4096 && n.title.find('\0') == n.title.npos && n.bank <= ScoreBank::Derived);
        check_stage(n.look.opacity <= 100 && n.look.mode <= PreviewReferenceMode::Halftone &&
                    n.look.tint.value_or(0) <= 0xffffff && n.look.changes.size() <= 1'000'000 - keys);
        keys += n.look.changes.size();
        for (auto [frame, value] : n.look.changes)
            check_stage(frame <= INT32_MAX && value >= -1 && value <= 1);
        if (n.kind == StageKind::Artwork)
            check_stage(tracks.emplace(n.bank, n.row).second);
        if (n.kind == StageKind::Video) {
            check_stage(n.media && videos.insert(n.media).second);
            check_stage((!n.width && !n.height) ||
                        (n.width > 0 && n.height > 0 && n.width <= capacity::extent && n.height <= capacity::extent));
        }
        if (n.kind == StageKind::Camera) {
            check_stage(n.width > 0 && n.height > 0 && n.width <= capacity::extent && n.height <= capacity::extent &&
                        std::uint64_t(n.width) * n.height <= 128u * 1024 * 1024 && n.motion.uniform);
        }
        for (auto& curve : n.motion.channels) {
            check_stage(std::isfinite(curve.base) && std::abs(curve.base) <= 1.e9);
            keys += curve.keys.size();
            check_stage(keys <= 1000000);
            double last = -1.e10;
            for (auto& key : curve.keys) {
                validate_key(key);
                check_stage(key.frame - last >= epsilon);
                last = key.frame;
            }
        }
    }
    for (auto& n : nodes) {
        bool camera = n.kind == StageKind::Camera;
        StageId key = n.parent;
        for (unsigned d = 0; key; ++d) {
            check_stage(d < 128 && index.contains(key));
            auto& parent = *index.at(key);
            check_stage(parent.group() && (!camera || parent.kind != StageKind::Camera));
            camera |= parent.kind == StageKind::Camera;
            key = parent.parent;
        }
    }
}
const StageNode* TimelineStage::camera() const {
    for (auto& n : nodes)
        if (n.kind == StageKind::Camera && n.enabled && !children(n.id).empty())
            return &n;
    return nullptr;
}
bool TimelineStage::animated() const {
    return std::ranges::any_of(
        nodes, [](const auto& n) { return n.enabled && (n.kind == StageKind::Camera || !n.motion.identity()); });
}
std::array<int, 2> TimelineStage::size(int w, int h) const {
    auto cam = camera();
    return cam ? std::array{cam->width, cam->height} : std::array{w, h};
}
StageSample TimelineStage::sample(const StageNode* node, double time, int w, int h, bool through_camera) const {
    auto [ow, oh] = through_camera ? size(w, h) : std::array{w, h};
    auto output = Homography::translate((ow - w) * .5, (oh - h) * .5);
    StageSample result;
    auto source = Homography{};
    double opacity = 1;
    for (unsigned depth = 0; node && depth <= 128; ++depth) {
        if (node->enabled) {
            if (node->kind == StageKind::Camera) {
                if (!through_camera) {
                    node = find(node->parent);
                    continue;
                }
                auto scale = std::min(double(ow) / node->width, double(oh) / node->height);
                const double x = (ow - node->width * scale) * .5, y = (oh - node->height * scale) * .5;
                auto gate = Homography::translate(x, y) * Homography::scale(scale, scale);
                result.inset = {int(std::lround(x)), int(std::lround(y))};
                output = gate * node->transform(time).inverse();
            } else if (!node->motion.identity())
                source = node->transform(time) * source;
            opacity *= std::clamp(node->motion[StageAxis::Opacity].at(time) * .01, 0., 1.);
        }
        node = find(node->parent);
    }
    auto matrix = (output * source).inverse();
    for (std::size_t i = 0; i < 6; ++i) {
        check_stage(std::isfinite(matrix.m[i]));
        result.inverse[i] = matrix.m[i] == 0 ? 0 : matrix.m[i];
    }
    result.opacity = opacity;
    return result;
}
VideoSample TimelineStage::video_sample(const MediaClip& clip, double frame, int w, int h, bool through_camera) const {
    auto n = video(clip.id);
    auto pose = sample(n, frame, w, h, through_camera);
    const bool keyed = n && n->movie_pixels();
    auto content = keyed ? Homography::scale(n->width, n->height) : clip.placement(w, h);
    return {pose.placement() * content, pose.opacity * (keyed ? 1. : clip.opacity), pose.inset};
}
StageRole stage_role(std::string_view name, StageRole fallback) {
    std::string normalized(name);
    for (char& ch : normalized)
        if (ch >= 'A' && ch <= 'Z')
            ch += 32;
    auto any = [&](std::initializer_list<std::string_view> names) {
        for (auto word : names)
            if (normalized.find(word) != name.npos)
                return true;
        return false;
    };
    if (any({"盖修", "蓋修", "かぶせ", "cover correction"}))
        return StageRole::Cover;
    if (any({"総作", "总作", "總作", "chief", "総監督"}))
        return StageRole::Chief;
    if (any({"作監", "作监", "作間", "作间", "作画監督", "作画监督", "supervisor", "sakkan"}))
        return StageRole::Supervisor;
    if (any({"演出", "导演", "director"}))
        return StageRole::Director;
    if (any({"layout", "レイアウト", "构图", "構圖"}) || normalized == "lo" || normalized.starts_with("lo "))
        return StageRole::Layout;
    if (any({"背景", "background", "美术", "美術"}) || normalized == "bg" || normalized.starts_with("bg_") ||
        normalized.starts_with("bg "))
        return StageRole::Background;
    if (any({"草稿", "下描", "ラフ", "draft", "rough"}))
        return StageRole::Draft;
    if (any({"原画", "原畫", "原稿", "key animation", "keyframe"}))
        return StageRole::Key;
    if (any({"動画", "動畫", "动画", "中割", "inbetween", "in-between"}))
        return StageRole::Inbetween;
    return fallback;
}
}  // namespace retas::studio
