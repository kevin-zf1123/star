#include "vector_joint_connect.hpp"
#include "../geometry/vector_curve_query.hpp"

namespace retas::vector_joint_detail {
namespace {
using namespace vector_graph_detail;
struct Segment {
    int model, sub;
    bool forward;
};
using Hit = vector_query_detail::LineBodyHit;
struct Match {
    int source;
    float t, width;
    int peer;
    float q, peer_width;
};
P point(Editor& e, int v) {
    const auto& p = e.vertex(v);
    return {p.x, p.y};
}
Curve curve(Editor& e, int sc) {
    const auto s = e.sub(sc);
    return {point(e, s.vertex_a), {s.control_x, s.control_y}, point(e, s.vertex_b), bool(e.model(s.model).flags & 1)};
}
std::vector<Segment> segments(Editor& e, int lc) {
    std::vector<Segment> out;
    for (auto m : e.line(lc).members) {
        auto ids = e.model(m.model).subcurves;
        if (!m.selector)
            std::reverse(ids.begin(), ids.end());
        for (int s : ids) {
            e.budget.charge();
            out.push_back({m.model, s, m.selector != 0});
        }
    }
    return out;
}
std::optional<Hit> nearest(Editor& e, const std::vector<int>& candidates, int source, P p, int gap) {
    std::optional<Hit> result;
    int best = gap * gap;
    for (int lc : candidates)
        if (lc != source) {
            if (auto h = vector_query_detail::nearest_on_line(e, lc, p, gap, best)) {
                best = h->distance;
                result = h;
            }
        }
    return result;
}
float parameter(Editor& e, int id) {
    return std::bit_cast<float>(e.value(e.a.scales, id).parameter_bits);
}
float width(Editor& e, int id) {
    return std::bit_cast<float>(e.value(e.a.scales, id).scale_bits);
}
void validate_profile(Editor& e, int sc, bool nonempty) {
    const auto ids = e.sub(sc).scales;
    if (nonempty && ids.empty())
        throw std::invalid_argument("JointLine consumed width chain is empty");
    float last = -1;
    for (int id : ids) {
        const auto t = parameter(e, id), w = width(e, id);
        if (!std::isfinite(t) || !std::isfinite(w) || t < 0 || t > 1 || t < last || w < 0)
            throw std::invalid_argument("JointLine consumed width chain is invalid");
        last = t;
    }
}
float scale(Editor& e, int sc, float t) {
    validate_profile(e, sc, false);
    const auto ids = e.sub(sc).scales;
    if (ids.empty())
        return 1;
    if (t <= 0)
        return width(e, ids.front());
    if (t >= 1)
        return width(e, ids.back());
    for (std::size_t i = 1; i < ids.size(); ++i) {
        const float a = parameter(e, ids[i - 1]), b = parameter(e, ids[i]);
        if (b > t)
            return f32(binary64(binary64(binary64(binary64(double(b) - t) * width(e, ids[i - 1])) +
                                         binary64(binary64(double(t) - a) * width(e, ids[i]))) /
                                binary64(double(b) - a)));
    }
    return 1;
}
void activate(Editor& e, int lc, float factor, bool multiply) {
    for (auto member : e.line(lc).members) {
        e.model(member.model).flags &= ~2u;
        for (int sc : e.model(member.model).subcurves) {
            validate_profile(e, sc, false);
            const auto ids = e.sub(sc).scales;
            if (ids.empty()) {
                for (float t : {0.f, 1.f}) {
                    const int id = e.create(
                        e.a.scales, 1, VectorLineScale{std::bit_cast<unsigned>(factor), std::bit_cast<unsigned>(t)});
                    e.sub(sc).scales.push_back(id);
                    e.reference();
                }
            } else if (multiply)
                for (int id : ids)
                    e.value(e.a.scales, id).scale_bits =
                        std::bit_cast<unsigned>(f32(binary64(double(factor) * width(e, id))));
        }
    }
}
int insert(Editor& e, int sc, float t, float w, int before = -1) {
    const int id = e.create(e.a.scales, 1, VectorLineScale{std::bit_cast<unsigned>(w), std::bit_cast<unsigned>(t)});
    auto& ids = e.sub(sc).scales;
    const auto at = before < 0 ? ids.end() : std::ranges::find(ids, before);
    if (before >= 0 && at == ids.end())
        throw std::invalid_argument("JointLine width insertion cursor is dead");
    ids.insert(at, id);
    e.reference();
    return id;
}
template <class Predicate> void erase_nodes(Editor& e, int sc, Predicate predicate) {
    const auto ids = e.sub(sc).scales;
    for (int id : ids)
        if (predicate(parameter(e, id))) {
            Editor::remove(e.sub(sc).scales, id);
            e.erase(e.a.scales, 1, id);
        }
}
void cover(Editor& e, int sc) {
    const auto ids = e.sub(sc).scales;
    if (ids.empty())
        throw std::invalid_argument("JointLine cannot extend an empty width profile");
    if (parameter(e, ids.front()) > 0)
        insert(e, sc, 0, width(e, ids.front()), ids.front());
    if (parameter(e, ids.back()) < 1)
        insert(e, sc, 1, width(e, ids.back()));
}
float desired(Editor& e, const Match& m, int source, int peer, int result) {
    const double a = binary64(double(std::bit_cast<float>(e.line(source).half_width_bits)) * m.width);
    const float b = f32(binary64(double(std::bit_cast<float>(e.line(peer).half_width_bits)) * m.peer_width));
    return f32(binary64((a <= b ? double(b) : a) / std::bit_cast<float>(e.line(result).half_width_bits)));
}
// 5AE7A0. Partial lists preserve duplicate parameters and inactive outside nodes;
// full lists alone filter nonincreasing samples. Release/allocation order matters.
void rewrite(Editor& e, const std::vector<Match>& match, int source, int peer, int result) {
    const auto logical = segments(e, source);
    const int first = match.front().source, last = match.back().source;
    const auto append_records = [&](int sc, bool reverse, int cursor, bool filter) {
        auto records = match;
        if (reverse && filter)
            std::reverse(records.begin(), records.end());
        for (const auto& m : records)
            if (m.source == sc) {
                const auto ids = e.sub(sc).scales;
                if (filter && !ids.empty() && m.t <= parameter(e, ids.back()))
                    continue;
                const int id = insert(e, sc, m.t, desired(e, m, source, peer, result), cursor);
                if (reverse && !filter)
                    cursor = id;
            }
    };
    if (first == last) {
        validate_profile(e, first, true);
        const float low = std::min(match.front().t, match.back().t), high = std::max(match.front().t, match.back().t);
        erase_nodes(e, first, [&](float t) { return t >= low && t <= high; });
        int cursor = -1;
        for (int id : e.sub(first).scales)
            if (parameter(e, id) > high) {
                cursor = id;
                break;
            }
        const auto at = std::ranges::find(logical, first, &Segment::sub);
        append_records(first, !at->forward, cursor, false);
        cover(e, first);
        return;
    }
    bool active{};
    for (const auto& s : logical) {
        if (s.sub == first)
            active = true;
        if (!active)
            continue;
        std::vector<Match> group;
        for (auto m : match)
            if (m.source == s.sub)
                group.push_back(m);
        if (group.empty()) {
            if (s.sub == last)
                break;
            continue;
        }
        validate_profile(e, s.sub, true);
        if (s.sub == first && ((s.forward && match.front().t > 0) || (!s.forward && match.front().t < 1))) {
            const float t = match.front().t;
            erase_nodes(e, s.sub, [&](float q) { return s.forward ? q >= t : q <= t; });
            const auto ids = e.sub(s.sub).scales;
            append_records(s.sub, !s.forward, s.forward || ids.empty() ? -1 : ids.front(), false);
            cover(e, s.sub);
        } else if (s.sub == last) {
            const float t = match.back().t;
            erase_nodes(e, s.sub, [&](float q) { return s.forward ? q <= t : q >= t; });
            const auto ids = e.sub(s.sub).scales;
            if (s.forward)
                append_records(s.sub, false, ids.empty() ? -1 : ids.front(), false);
            else {
                const auto& m = group.front();
                int cursor = ids.empty() ? -1 : ids.back();
                if (ids.empty() || m.t > parameter(e, ids.back()))
                    cursor = insert(e, s.sub, m.t, desired(e, m, source, peer, result));
                for (std::size_t i = 1; i < group.size(); ++i)
                    cursor = insert(e, s.sub, group[i].t, desired(e, group[i], source, peer, result), cursor);
            }
            cover(e, s.sub);
            break;
        } else {
            erase_nodes(e, s.sub, [](float) { return true; });
            append_records(s.sub, !s.forward, -1, true);
            cover(e, s.sub);
        }
    }
}
int boundary(Editor& e, int sc, double q) {
    validate_profile(e, sc, true);
    const auto ids = e.sub(sc).scales;
    for (int id : ids)
        if (!(q > parameter(e, id)))
            return id;
    return ids.back();
}
// 5ADF60 uses length/distance in the partial-SC branch, and previous cumulative
// length as denominator in the walking branch. Neither ratio is conventional.
void plateau(Editor& e, int lc, const std::vector<Match>& match, int distance) {
    const auto list = segments(e, lc);
    const auto locate = [&](int sc) {
        const auto it = std::ranges::find(list, sc, &Segment::sub);
        if (it == list.end())
            throw std::invalid_argument("JointLine width MATCH lost its source SC");
        return std::size_t(it - list.begin());
    };
    const auto choose = [&](const Match& m, bool left) {
        std::size_t at = locate(m.source);
        bool forward = list[at].forward;
        double length = binary64(insertion_length(curve(e, m.source), e.budget, e.platform) *
                                 (left ? (forward ? double(m.t) : binary64(1 - double(m.t)))
                                       : (forward ? binary64(1 - double(m.t)) : double(m.t))));
        if (length > distance) {
            const double ratio = binary64(length / distance);
            double q;
            if (left)
                q = forward ? binary64(binary64(1 - ratio) * m.t)
                            : binary64(binary64(ratio * binary64(1 - double(m.t))) + m.t);
            else
                q = forward ? binary64(binary64(ratio * binary64(1 - double(m.t))) + m.t)
                            : binary64(binary64(1 - ratio) * m.t);
            return std::pair{at, boundary(e, list[at].sub, q)};
        }
        for (;;) {
            const double previous = length;
            if (left ? at == 0 : at + 1 == list.size()) {
                const auto terminal = left ? list.front() : list.back();
                validate_profile(e, terminal.sub, true);
                const auto ids = e.sub(terminal.sub).scales;
                return std::pair{left ? std::size_t(0) : list.size() - 1,
                                 left ? (forward ? ids.front() : ids.back()) : (forward ? ids.back() : ids.front())};
            }
            at = left ? at - 1 : at + 1;
            forward = list[at].forward;
            length = binary64(length + insertion_length(curve(e, list[at].sub), e.budget, e.platform));
            if (length >= distance) {
                double q = binary64(binary64(double(distance) - previous) / previous);
                if (left ? forward : !forward)
                    q = binary64(1 - q);
                return std::pair{at, boundary(e, list[at].sub, q)};
            }
        }
    };
    const auto [begin, left] = choose(match.front(), true);
    const auto [end, right] = choose(match.back(), false);
    if (begin > end)
        throw std::invalid_argument("JointLine plateau is not an ordered retained corridor");
    const auto a = width(e, left), b = width(e, right), w = a <= b ? b : a;
    bool writing{};
    for (std::size_t i = begin; i <= end; ++i) {
        validate_profile(e, list[i].sub, true);
        auto ids = e.sub(list[i].sub).scales;
        if (!list[i].forward)
            std::reverse(ids.begin(), ids.end());
        for (int id : ids) {
            if (id == left)
                writing = true;
            if (writing)
                e.value(e.a.scales, id).scale_bits = std::bit_cast<unsigned>(w);
            if (id == right && writing)
                return;
        }
    }
    throw std::invalid_argument("JointLine plateau boundary is unreachable");
}
double chord(P a, P b) {
    const double x = double(std::int64_t(a.x) - b.x), y = double(std::int64_t(a.y) - b.y);
    return binary64(std::sqrt(binary64(binary64(x * x) + binary64(y * y))));
}
struct Context {
    Editor& e;
    std::size_t plane;
    const Scope& scope;
    int gap, smooth;
    std::map<int, std::size_t>& planes;
    std::map<int, int>& next;
    VectorBounds& dirty;
    int source, peer{-1}, prepend{}, append{};
    bool source_fixed{}, peer_fixed{}, fallback{}, shortcut{};
    std::vector<int> candidates;
    std::vector<Match> matches;
    Context(Editor& edit, std::size_t p, const Scope& area, int g, int distance, std::map<int, std::size_t>& owners,
            std::map<int, int>& links, VectorBounds& damage, int lc)
        : e(edit), plane(p), scope(area), gap(g), smooth(distance), planes(owners), next(links), dirty(damage),
          source(lc) {}
    std::optional<std::pair<std::size_t, float>> find(const std::vector<Segment>& list, std::size_t at) {
        const auto first = curve(e, list.at(at).sub);
        const P start = list[at].forward ? first.start : first.end;
        if (auto h = nearest(e, candidates, source, start, gap)) {
            peer = h->line;
            return std::pair{at, list[at].forward ? 0.f : 1.f};
        }
        for (; at < list.size(); ++at) {
            const auto& s = list[at];
            const auto c = curve(e, s.sub);
            if (!curve_matches(c, scope, false, e.budget, e.platform))
                continue;
            const auto end = s.forward ? c.end : c.start;
            // 5AE390 queries the far endpoint before permitting internal samples.
            if (!nearest(e, candidates, source, end, gap))
                continue;
            const int n = integer(std::trunc(chord(c.start, c.end))) / gap + 1;
            const float step = f32(binary64((s.forward ? 1.0 : -1.0) / n));
            float t = s.forward ? 0.f : 1.f;
            for (int k = 0; k <= n; ++k) {
                e.budget.charge(128);
                const auto p = k == n ? end : node_position(c, t, e.budget, e.platform);
                if (k == n)
                    t = s.forward ? 1.f : 0.f;
                if (scope.point(p, e.budget))
                    if (auto h = nearest(e, candidates, source, p, gap)) {
                        peer = h->line;
                        return std::pair{at, t};
                    }
                t = f32(binary64(double(t) + step));
            }
        }
        return {};
    }
    std::size_t match(const std::vector<Segment>& list, std::size_t at, float t) {
        matches.clear();
        P previous = node_position(curve(e, list[at].sub), t, e.budget, e.platform);
        for (; at < list.size(); ++at) {
            const auto& s = list[at];
            const auto c = curve(e, s.sub);
            if (!curve_matches(c, scope, false, e.budget, e.platform))
                return at;
            const auto end = s.forward ? c.end : c.start;
            const float end_t = s.forward ? 1.f : 0.f;
            const int n = integer(std::trunc(chord(previous, end))) / gap + 1;
            const bool mac = e.platform == StylosInputPlatform::MacI386;
            // Mac 392330 rounds the remaining parameter span before the division.
            const float step = mac ? (end_t - t) / float(n) : f32(binary64(binary64(double(end_t) - t) / n));
            int last_sc = -1, best{};
            float last_t{};
            for (int k = 0; k <= n; ++k) {
                e.budget.charge(128);
                const auto p = k == n ? end : node_position(c, t, e.budget, e.platform);
                if (k == n)
                    t = end_t;
                const auto h = scope.point(p, e.budget)
                                   ? vector_query_detail::nearest_on_line(e, peer, p, gap, gap * gap)
                                   : std::optional<Hit>{};
                if (!h)
                    return at;
                const Match value{s.sub,  t,    source_fixed ? 1.f : scale(e, s.sub, t),
                                  h->sub, h->t, scale(e, h->sub, h->t)};
                const double separation = mac ? double(h->t - last_t) : binary64(double(h->t) - last_t);
                if (k > 0 && h->sub == last_sc && std::abs(separation) < double(.1f)) {
                    if (k < n) {
                        if (h->distance < best) {
                            matches.back() = value;
                            best = h->distance;
                            last_t = h->t;
                        }
                    } else if (matches.back().t == 0 || std::bit_cast<unsigned>(matches.back().t) == 0x3f800000)
                        matches.pop_back();
                    else {
                        matches.push_back(value);
                        last_sc = h->sub;
                        last_t = h->t;
                        best = h->distance;
                    }
                } else {
                    matches.push_back(value);
                    last_sc = h->sub;
                    last_t = h->t;
                    best = h->distance;
                }
                t = f32(binary64(double(t) + step));
                // 5ACCD0 retains the preceding member's start parameter across a
                // selector change; the next member does not reset this stored word.
            }
            previous = end;
            t = s.forward ? 0.f : 1.f;
        }
        return list.size();
    }
    bool corridor(bool& forward) {
        forward = true;
        bool first{}, last{}, enabled = true;
        for (const auto& s : segments(e, peer)) {
            if (enabled) {
                const auto c = curve(e, s.sub);
                if (!curve_matches(c, scope, false, e.budget, e.platform) ||
                    !vector_query_detail::nearest_on_line(e, source, s.forward ? c.start : c.end, gap, gap * gap)) {
                    if (!first) {
                        if (last)
                            return false;
                        enabled = false;
                    } else
                        return last;
                }
            }
            if (s.sub == matches.front().peer) {
                first = true;
                enabled = true;
                if (!last && s.sub == matches.back().peer &&
                    (s.forward ? matches.front().q > matches.back().q : matches.front().q < matches.back().q))
                    forward = false;
            }
            if (s.sub == matches.back().peer) {
                last = true;
                enabled = true;
                if (!first)
                    forward = false;
            }
        }
        return true;
    }
    bool modes(bool orientation) {
        const auto s = segments(e, source), p = segments(e, peer);
        if (s.empty() || p.empty())
            throw std::invalid_argument("JointLine empty matched Line");
        const auto first = matches.front(), last = matches.back();
        const auto position_of = [&](int sc, float t) { return node_position(curve(e, sc), t, e.budget, e.platform); };
        const auto logical_start = [&](Segment m) {
            const auto c = curve(e, m.sub);
            return m.forward ? c.start : c.end;
        };
        const auto logical_end = [&](Segment m) {
            const auto c = curve(e, m.sub);
            return m.forward ? c.end : c.start;
        };
        const bool A = first.source == s.front().sub &&
                       sq(position_of(first.source, first.t), logical_start(s.front())) <= gap * gap;
        bool Z =
            last.source == s.back().sub && sq(position_of(last.source, last.t), logical_end(s.back())) <= gap * gap;
        bool P = first.peer == p.front().sub &&
                 sq(position_of(first.peer, first.q), logical_start(p.front())) <= gap * gap,
             Q = first.peer == p.back().sub && sq(position_of(first.peer, first.q), logical_end(p.back())) <= gap * gap,
             R = last.peer == p.front().sub &&
                 sq(position_of(last.peer, last.q), logical_start(p.front())) <= gap * gap,
             S = last.peer == p.back().sub && sq(position_of(last.peer, last.q), logical_end(p.back())) <= gap * gap;
        const bool d = p.front().forward, f = s.front().forward;
        const auto t0 = first.q, t1 = last.q;
        fallback = false;
        prepend = append = 0;
        if (P && R) {
            if (t0 < t1) {
                if (d)
                    R = false;
                else
                    P = false;
            } else if (t0 > t1) {
                if (d)
                    P = false;
                else
                    R = false;
            } else if (A)
                P = false;
            else if (Z)
                R = false;
        }
        if (Q && S) {
            if (t0 < t1) {
                if (d)
                    Q = false;
                else
                    S = false;
            } else if (t0 > t1) {
                if (d)
                    S = false;
                else
                    Q = false;
            } else if (A)
                Q = false;
            else if (Z)
                S = false;
            else
                goto final;
        }
        if (A) {
            if (Z && first.peer == last.peer && t0 == t1) {
                if (f == (first.t < .5f))
                    Z = false;
                else
                    goto not_a;
            }
            if (S) {
                prepend = P ? 0 : 2;
                append = !Z;
                return true;
            }
            if (R) {
                prepend = Q ? 0 : 3;
                append = !Z;
                return true;
            }
            if (Z) {
                prepend = append = orientation ? 2 : 3;
                if (P || Q)
                    prepend = 0;
                return true;
            }
            if (P || Q) {
                matches = {first};
                fallback = true;
                prepend = P ? 3 : 2;
                append = 1;
                return true;
            }
            return false;
        }
    not_a:
        if (Z) {
            if (P) {
                prepend = 1;
                append = S ? 0 : 2;
                return true;
            }
            if (Q) {
                prepend = 1;
                append = R ? 0 : 3;
                return true;
            }
            if (R || S) {
                matches = {last};
                fallback = true;
                prepend = 1;
                append = R ? 2 : 3;
                return true;
            }
            return false;
        }
    final:
        if ((P && S) || (Q && R)) {
            prepend = append = 1;
            return true;
        }
        return false;
    }
    void reverse(int lc) {
        auto& list = e.line(lc).members;
        std::reverse(list.begin(), list.end());
        for (auto& m : list)
            m.selector = m.selector == 0;
    }
    // Return the member boundary after the physical cut in logical peer order.
    std::pair<int, Editor::Split> cut(int sc, float t) {
        const int mc = e.sub(sc).model;
        const auto split = e.split(mc, sc, t);
        const int model = split.cut ? split.right : mc;
        const auto& list = e.line(peer).members;
        const auto it = std::ranges::find(list, model, &VectorLineMember::model);
        if (it == list.end())
            return {-1, split};
        int at = int(it - list.begin());
        const auto member = *it;
        const auto m = e.model(member.model);
        const int end = member.selector ? e.sub(m.subcurves.back()).vertex_b : e.sub(m.subcurves.front()).vertex_a;
        if (split.cut ? !member.selector : split.vertex == end)
            ++at;
        return {at, split};
    }
    void move(int from, int result, std::size_t begin, std::size_t end) {
        const auto members = e.line(from).members;
        if (begin > end || end > members.size())
            throw std::invalid_argument("JointLine invalid member transfer");
        const std::vector<VectorLineMember> part(members.begin() + begin, members.begin() + end);
        auto& old = e.line(from).members;
        old.erase(old.begin() + begin, old.begin() + end);
        auto& fresh = e.line(result).members;
        fresh.insert(fresh.end(), part.begin(), part.end());
        for (auto m : part)
            e.model(m.model).line = result;
    }
    void commit() {
        const float a = std::bit_cast<float>(e.line(source).half_width_bits),
                    b = std::bit_cast<float>(e.line(peer).half_width_bits);
        if (!std::isfinite(a) || !std::isfinite(b) || a < 0 || b < 0)
            throw std::invalid_argument("JointLine overlap requires nonnegative finite base widths");
        float result_width = a;
        shortcut = false;
        if (a > b) {
            if (source_fixed)
                activate(e, source, 1, false);
            activate(e, peer, f32(binary64(double(b) / a)), true);
        } else if (a < b) {
            result_width = b;
            activate(e, source, f32(binary64(double(a) / b)), true);
            if (peer_fixed)
                activate(e, peer, 1, false);
        } else if (source_fixed && peer_fixed)
            shortcut = true;
        else {
            if (source_fixed)
                activate(e, source, 1, false);
            if (peer_fixed)
                activate(e, peer, 1, false);
        }
        const int tail = e.owner.lines.empty() ? -1 : e.owner.lines.back();
        const int result = e.new_line(e.line(source));
        next[result] = -1;
        if (tail >= 0)
            next[tail] = result;
        e.line(result).half_width_bits = std::bit_cast<unsigned>(result_width);
        planes[result] = plane;
        if (!smooth && !shortcut && !fallback)
            rewrite(e, matches, source, peer, result);
        auto first = matches.front(), last = matches.back();
        if (prepend == 2 || prepend == 3) {
            const int first_model = e.sub(first.peer).model;
            const auto& peer_members = e.line(peer).members;
            const bool peer_forward =
                std::ranges::find(peer_members, first_model, &VectorLineMember::model)->selector != 0;
            const auto [at, s] = cut(first.peer, first.q);
            if (at < 0)
                throw std::invalid_argument("JointLine first peer cut lost membership");
            if (s.cut && first.peer == last.peer) {
                const bool prefix = (prepend == 2 && peer_forward) || (prepend == 3 && !peer_forward);
                last.peer = prefix ? e.model(s.left).subcurves.back() : e.model(s.right).subcurves.front();
                last.q = prefix ? 1.f : 0.f;
            }
            const auto source_list = segments(e, source);
            const auto seed = e.sub(source_list.front().sub);
            const int keep = source_list.front().forward ? seed.vertex_a : seed.vertex_b;
            weld(e, keep, s.vertex);
            if (prepend == 2)
                move(peer, result, 0, at);
            else {
                move(peer, result, at, e.line(peer).members.size());
                reverse(result);
            }
        }
        move(source, result, 0, e.line(source).members.size());
        if (append == 2 || append == 3) {
            const auto [at, s] = cut(last.peer, last.q);
            if (at >= 0) {
                const auto list = segments(e, result);
                const auto seed = e.sub(list.back().sub);
                const int keep = list.back().forward ? seed.vertex_b : seed.vertex_a;
                weld(e, keep, s.vertex);
                if (append == 2)
                    move(peer, result, at, e.line(peer).members.size());
                else {
                    const auto members = e.line(peer).members;
                    for (int i = 0; i < at; ++i)
                        e.line(peer).members[std::size_t(i)].selector = members[std::size_t(i)].selector == 0;
                    std::reverse(e.line(peer).members.begin(), e.line(peer).members.end());
                    move(peer, result, members.size() - std::size_t(at), members.size());
                }
            }
        }
        if (smooth && !shortcut)
            plateau(e, result, matches, smooth);
        // Native deep deletion never repairs a live side Loop; reject that input.
        for (int lc : {source, peer}) {
            const auto it = std::ranges::find(e.owner.lines, lc);
            if (it == e.owner.lines.end())
                throw std::invalid_argument("JointLine released LC has no plane");
            if (it != e.owner.lines.begin())
                next[*std::prev(it)] = next.at(lc);
            erase_line(e, lc);
            planes.erase(lc);
        }
        vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, result, planes, e.wire, e.nodes, e.refs, e.storage,
                                                   e.budget.work, e.budget.stop, &e);
        e.slots[4].reset();
        e.cache(result, true);
        Editor::remove(candidates, source);
        Editor::remove(candidates, peer);
        candidates.push_back(result);
        source = result;
    }
};
}  // namespace
void smooth_width(vector_graph_detail::Editor& e, int lc, bool start, int distance) {
    using namespace vector_graph_detail;
    auto list = segments(e, lc);
    if (!start) {
        std::reverse(list.begin(), list.end());
        for (auto& segment : list)
            segment.forward = !segment.forward;
    }
    if (list.empty())
        throw std::invalid_argument("JointLine width smoothing requires nonempty Line");
    if (e.model(list.front().model).flags & 2)
        return;

    double accumulated{};
    int chosen = -1;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto& s = list[i];
        const double total = binary64(accumulated + insertion_length(curve(e, s.sub), e.budget, e.platform));
        validate_profile(e, s.sub, false);
        if (total < distance) {
            accumulated = total;
            continue;
        }
        const auto& ids = e.sub(s.sub).scales;
        if (ids.empty()) {
            // Stylos 5812BE..5812DB advances to the next LC member when
            // the threshold lands on an empty list, retaining accumulated.
            while (i + 1 < list.size() && list[i + 1].model == s.model)
                ++i;
            continue;
        }
        const float ratio = float(binary64(binary64(double(distance) - accumulated) / accumulated));
        if (s.forward) {
            chosen = ids.back();
            for (int id : ids)
                if (!(parameter(e, id) < ratio)) {
                    chosen = id;
                    break;
                }
        } else {
            const float q = float(binary64(1 - double(ratio)));
            chosen = ids.front();
            for (int id : ids) {
                if (parameter(e, id) > q)
                    break;
                chosen = id;
            }
        }
        break;
    }
    if (chosen < 0) {
        const auto& last = list.back();
        validate_profile(e, last.sub, true);
        const auto& ids = e.sub(last.sub).scales;
        chosen = last.forward ? ids.back() : ids.front();
    }
    const auto bits = e.value(e.a.scales, chosen).scale_bits;
    for (const auto& s : list) {
        auto ids = e.sub(s.sub).scales;
        if (!s.forward)
            std::reverse(ids.begin(), ids.end());
        for (int id : ids) {
            if (id == chosen)
                return;
            e.value(e.a.scales, id).scale_bits = bits;
        }
    }
    throw std::invalid_argument("JointLine width plateau is unreachable");
}
bool close_loop(vector_graph_detail::Editor& e, int lc, const vector_probe_detail::Scope& scope, int gap,
                const std::map<int, std::size_t>& planes, VectorBounds& dirty) {
    const auto list = segments(e, lc);
    if (list.empty())
        return false;
    const auto first = e.sub(list.front().sub), last = e.sub(list.back().sub);
    const int a = list.front().forward ? first.vertex_a : first.vertex_b,
              b = list.back().forward ? last.vertex_b : last.vertex_a;
    const auto x = point(e, a), y = point(e, b);
    const int distance = sq(x, y);
    if (distance <= 0 || distance >= gap * gap || !scope.point(x, e.budget) || !scope.point(y, e.budget))
        return false;
    const double threshold = binary64(4 * std::sqrt(double(distance)));
    double sum{};
    for (auto member : e.line(lc).members) {
        double model_sum{};
        const double remaining = binary64(threshold - sum);
        for (int sc : e.model(member.model).subcurves) {
            const auto c = curve(e, sc);
            model_sum = binary64(model_sum + chord(c.start, c.end));
            if (model_sum > remaining)
                break;
        }
        sum = binary64(sum + model_sum);
        if (sum > threshold)
            break;
    }
    if (sum <= threshold)
        return false;
    const auto middle = [](int u, int v) {
        const auto n = std::bit_cast<int>(unsigned(u) + unsigned(v));
        return n >= 0 ? n / 2 : -int((-(std::int64_t)n + 1) / 2);
    };
    const P mean{middle(x.x, y.x), middle(x.y, y.y)};
    unite(dirty, e.line(lc).archived_bounds);
    for (int id : {a, b}) {
        e.vertex(id).x = mean.x;
        e.vertex(id).y = mean.y;
    }
    normalize(e, lc, planes);
    if (std::ranges::find(e.a.lines, lc, &VectorPoolRecord<VectorLine>::index) != e.a.lines.end())
        unite(dirty, e.line(lc).archived_bounds);
    return true;
}
bool connect(vector_graph_detail::Editor& e, int& lc, std::size_t plane, const vector_probe_detail::Scope& scope,
             int gap, int smooth, std::map<int, std::size_t>& planes, std::map<int, int>& next, VectorBounds& dirty) {
    Context c{e, plane, scope, gap, smooth, planes, next, dirty, lc};
    const auto b = e.line(lc).archived_bounds;
    const VectorBounds inflated{integer(double(b.left) - gap), integer(double(b.top) - gap),
                                integer(double(b.right) + gap), integer(double(b.bottom) + gap)};
    for (int id : e.owner.lines)
        if (overlap(inflated, e.line(id).archived_bounds))
            c.candidates.push_back(id);
    bool changed{};
    for (;;) {
        const auto list = segments(e, c.source);
        if (list.empty())
            break;
        c.source_fixed = e.model(list.front().model).flags & 2;
        std::size_t at{};
        bool committed{};
        while (at < list.size()) {
            const auto found = c.find(list, at);
            if (!found)
                break;
            c.peer_fixed = e.model(e.line(c.peer).members.front().model).flags & 2;
            const auto resume = c.match(list, found->first, found->second);
            bool orientation{};
            if (!c.matches.empty() && c.corridor(orientation) && c.modes(orientation)) {
                unite(dirty, e.line(c.source).archived_bounds);
                unite(dirty, e.line(c.peer).archived_bounds);
                c.commit();
                unite(dirty, e.line(c.source).archived_bounds);
                changed = committed = true;
                break;
            }
            at = resume == list.size() ? resume : resume + 1;
        }
        if (!committed)
            break;
    }
    lc = c.source;
    return changed;
}
}  // namespace retas::vector_joint_detail
