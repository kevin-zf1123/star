#pragma once
#include "consecutive_fill.hpp"

namespace retas {
struct BatchItemCommon {
    std::int32_t selected{1}, focused{}, show_dialog{}, own_setting{1}, make_adjust{};
    std::array<ConsecutiveFillLayerRule, 18> layers{};
    bool operator==(const BatchItemCommon&) const = default;
};
}  // namespace retas
