#include "retas/studio/production.hpp"
#include "labels.hpp"
#include <algorithm>
#include <set>
#include <map>
#include <numeric>

namespace retas::studio {
namespace {
using Row = std::vector<Exposure>;
struct Group {
    std::size_t first{};
    std::string key;
    std::vector<std::size_t> middle;
    bool connected{};
    bool split{};
};

void assign_segment(Group& g, const std::string& next, const TransferHints& hints, std::vector<std::string>& ids) {
    g.connected = !next.empty() && !g.key.empty();
    const auto pattern = g.key + ">" + next + "#" + std::to_string(g.middle.size());
    auto occurrence = std::to_string(g.first) + ":" + pattern;
    g.split = hints.split.contains(occurrence);
    auto base = g.split ? "split:" + occurrence : "segment:" + pattern;
    for (std::size_t i = 0; i < g.middle.size(); ++i) {
        const auto f = g.middle[i];
        ids[f] = g.connected ? base + ":" + std::to_string(i) : "loose:" + std::to_string(f);
    }
}

void cycle_order(const std::vector<Group>& groups,
                 std::vector<std::size_t>& order,
                 std::vector<std::string>& ids,
                 const Row& row) {
    if (groups.empty() || order.empty() || groups.front().key == "1")
        return;
    auto one = std::ranges::find(groups, "1", &Group::key);
    if (one == groups.end())
        return;
    auto anchor = std::size_t(one - groups.begin());
    auto head = groups.front().first;
    bool prefix = order.front() < head;
    if (prefix && std::any_of(row.begin(), row.begin() + head, [](auto& c) { return c.mark == Mark::Blank; }))
        return;
    // A single descending edge is not proof of a loop. Require a closed
    // directed sequence or the consecutive runs on both sides of key 1.
    std::set<std::string> seen{groups.front().key};
    std::size_t last = 0;
    while (last + 1 < groups.size() && groups[last].connected) {
        if (!seen.insert(groups[++last].key).second)
            break;
    }
    const bool closed = last > anchor && seen.size() > 1 && groups[last].key == groups.front().key;
    if (prefix) {
        if (!closed && (last != anchor || one->first != order.back()))
            return;
        const auto n = std::size_t(std::lower_bound(order.begin(), order.end(), head) - order.begin());
        if (closed && !groups[last - 1].split && groups[last - 1].middle.size() >= n) {
            auto& closing = groups[last - 1].middle;
            for (std::size_t i = 0; i < n; ++i)
                ids[order[i]] = ids[closing[closing.size() - n + i]];
        }
    } else if (!closed) {
        if (anchor < 2 || last < anchor + 2)
            return;
        for (std::size_t i = 1; i <= last; ++i) {
            auto a = drawing_number(groups[i - 1].key), b = drawing_number(groups[i].key);
            if (!a || !b || (i == anchor ? *a <= 1 : std::uint64_t(*a) + 1 != *b))
                return;
        }
    }
    auto pivot = std::lower_bound(order.begin(), order.end(), one->first);
    auto end = closed ? std::lower_bound(pivot, order.end(), groups[last].first) : order.end();
    std::rotate(order.begin(), pivot, end);
}

Row number_row(const Row& originals,
               const Row& previous,
               const TransferHints& hints,
               NumberingOrder mode,
               std::vector<std::string>& ids,
               std::size_t column) {
    std::vector<Group> groups;
    std::vector<std::size_t> order;
    std::vector<std::size_t> owner(originals.size());
    ids.resize(originals.size());
    Row output(originals.size());
    std::optional<std::size_t> active;
    for (std::size_t f = 0; f < originals.size(); ++f) {
        const auto& cell = originals[f];
        if (cell.mark == Mark::Hold)
            continue;
        if (cell.mark == Mark::Blank) {
            if (active)
                assign_segment(groups[*active], "", hints, ids);
            active.reset();
            output[f] = cell;
            continue;
        }
        if (cell.mark == Mark::Drawing) {
            if (!portable_label(cell.label))
                throw TransferError(column, f, cell.label);
            if (active)
                assign_segment(groups[*active], cell.label, hints, ids);
            active = groups.size();
            groups.push_back({f, cell.label, {}});
            ids[f] = "genga:" + cell.label;
        } else if (active)
            groups[*active].middle.push_back(f);
        else
            ids[f] = "loose:" + std::to_string(f);
        if (active)
            owner[f] = *active + 1;
        order.push_back(f);
    }
    if (active)
        assign_segment(groups[*active], "", hints, ids);
    if (order.empty()) {
        // A layer drawn only on the animation side has no source to transfer.
        output = previous;
        for (std::size_t f = 0; f < originals.size(); ++f)
            if (originals[f].mark == Mark::Blank)
                output[f] = originals[f];
        return output;
    }
    if (mode == NumberingOrder::KeyNumber) {
        // Keep each key's outgoing inbetweens in positional order. Sorting
        // the entire list of labels would detach those marks from their key.
        std::ranges::stable_sort(order, [&](auto a, auto b) {
            const auto left = owner[a], right = owner[b];
            if (!left || !right)
                return left < right;
            return number_less(groups[left - 1].key, groups[right - 1].key);
        });
    } else
        cycle_order(groups, order, ids, originals);
    if (hints.mouth) {
        const auto middle = std::ranges::find(ids, "genga:2") != ids.end() ? "genga:2" : "mouth:2";
        for (auto f : order)
            if (originals[f].mark == Mark::Inbetween || ids[f] == "genga:2")
                ids[f] = middle;
    }
    auto manual = [&](std::size_t f) { return hints.manual.contains(f) || (hints.tail && f >= *hints.tail); };
    std::map<std::string, std::string> numbers;
    std::set<std::string> reserved;
    if (hints.mouth) {
        numbers = {{"genga:1", "1"}, {"genga:2", "2"}, {"mouth:2", "2"}, {"genga:3", "3"}};
        reserved = {"1", "2", "3"};
    }
    for (std::size_t f = 0; f < output.size(); ++f) {
        if (manual(f)) {
            output[f] = previous[f];
            if (output[f].mark == Mark::Drawing)
                reserved.insert(output[f].label);
            continue;
        }
        auto& id = ids[f];
        if (id.empty())
            continue;
        auto lock = hints.fixed.find(id);
        auto here = hints.fixed_at.find(f);
        if (lock == hints.fixed.end() && here == hints.fixed_at.end())
            continue;
        auto& value = lock != hints.fixed.end() ? lock->second : here->second;
        if (auto prior = numbers.find(id); prior != numbers.end() && prior->second != value)
            throw std::invalid_argument("xsheet.lock_conflict");
        numbers[id] = value;
        reserved.insert(value);
    }
    unsigned n = 0;
    for (auto f : order) {
        if (manual(f))
            continue;
        auto [it, fresh] = numbers.try_emplace(ids[f]);
        if (fresh)
            do {
                it->second = std::to_string(++n);
            } while (reserved.contains(it->second));
        output[f] = {Mark::Drawing, it->second};
    }
    return output;
}
} // namespace
TransferPreview preview_transcription(const ScoreData& data,
                                      std::size_t track,
                                      std::size_t tracks,
                                      NativePreferenceEncoding enc,
                                      NumberingOrder order,
                                      const Production* production) {
    auto frames = std::size_t(data.general.frame_count);
    auto primary = read_exposures(data, ScoreBank::Primary, track, 0, tracks, frames, enc);
    auto prior = read_exposures(data, ScoreBank::Derived, track, 0, tracks, frames, enc);
    TransferPreview result;
    if (production && !production->fits(data, enc))
        throw std::invalid_argument("xsheet.ats_mismatch");
    for (std::size_t i = 0; i < tracks; ++i) {
        auto hints = production ? production->transfer_hints(track + i) : TransferHints{};
        auto& origins = result.origins.emplace_back();
        result.animation.push_back(number_row(primary[i], prior[i], hints, order, origins, track + i));
    }
    return result;
}
bool transcribe_exposures(ScoreDocument& doc,
                          std::size_t track,
                          std::size_t frame,
                          std::size_t tracks,
                          std::size_t frames,
                          NativePreferenceEncoding enc,
                          NumberingOrder order,
                          const Production* production) {
    const auto length = std::size_t(doc.data().general.frame_count);
    if (frame >= length || !frames || frames > length - frame)
        throw std::out_of_range("Invalid exposure range");
    auto converted = preview_transcription(doc.data(), track, tracks, enc, order, production);
    const auto end = frame + frames;
    ExposureBlock selected;
    for (std::size_t i = 0; i < tracks; ++i) {
        auto& all = converted.animation[i];
        auto& out = selected.emplace_back(all.begin() + frame, all.begin() + end);
        if (end == length)
            continue;
        // Preserve the visible hold immediately after a partial write.
        auto old = exposure(doc.data().derived_layers[track + i].cells[end], enc);
        if (old.mark == Mark::Hold) {
            auto prior = held_label(doc.data(), ScoreBank::Derived, track + i, end, enc);
            auto result =
                frame ? held_label(doc.data(), ScoreBank::Derived, track + i, frame - 1, enc) : std::nullopt;
            for (auto& c : out)
                if (c.mark == Mark::Drawing)
                    result = c.label;
                else if (c.mark == Mark::Blank)
                    result.reset();
            if (prior != result)
                old = prior ? Exposure{Mark::Drawing, *prior} : Exposure{Mark::Blank, {}};
        }
        out.push_back(std::move(old));
    }
    return write_exposures(doc, ScoreBank::Derived, track, frame, selected, enc);
}
} // namespace retas::studio
