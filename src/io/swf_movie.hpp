#pragma once
#include "retas/capacity.hpp"
#include "retas/score.hpp"
#include "retas/document.hpp"
#include <functional>
#include <stop_token>
namespace retas::swf_detail {
// Shared across all columns in one export; partial buffers do not reset work.
struct Budget {
    std::stop_token stop;
    std::uint64_t work{}, output{};
    void step(std::uint64_t n = 1) {
        if (stop.stop_requested())
            throw std::runtime_error("SWF export cancelled");
        constexpr auto limit = retas::capacity::counter;
        if (n > limit - work)
            throw std::length_error("SWF work overflow");
        work += n;
    }
    void published(std::size_t n) {
        constexpr auto limit = retas::capacity::bytes;
        if (output > limit || n > limit - output)
            throw std::length_error("SWF aggregate output size overflow");
        output += n;
    }
};
// Sequence calls the loader once per entry; Score calls it only for an
// uncached exact-marker1 cell. Missing inputs return nullopt; errors propagate.
// Borrowed cells must outlive encode_column.
using CelLoader = std::function<std::optional<DocumentData>(std::size_t)>;
struct SequenceMovie {
    Bytes bytes;
    std::size_t frames{};
};
SequenceMovie encode_sequence(std::size_t count, const CelLoader&, Budget&);
Bytes encode_column(std::span<const ScoreCell>, std::uint16_t fps, const CelLoader&, Budget&);
}  // namespace retas::swf_detail
