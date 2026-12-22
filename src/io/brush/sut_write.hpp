#pragma once
#include "sut.hpp"
#include <nlohmann/json_fwd.hpp>

namespace retas::brush::sut::detail {
using Object = nlohmann::ordered_json;
struct Operation {
    int input{}, output{}, range{}, icon{};
    std::vector<unsigned> pins;
};
Operation operation(const RegisteredTool& tool, Object& values, double dpi);
std::shared_ptr<const ToolSource> remember_conversion(const RegisteredTool&, double dpi);
void gesture(Operation& op, studio::Form input, Object& values);
Object point_data(std::span<const Point> points);
Object effect_data(const Dynamics& effect, unsigned supported = 0x1f0);
}  // namespace retas::brush::sut::detail
