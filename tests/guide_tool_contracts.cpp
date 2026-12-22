#include "retas/guide_tool.hpp"
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
retas::GuideRecord record(double value, int orientation = 1) {
    return {{value, 0, 100}, orientation, 0};
}
}  // namespace
int main() {
    try {
        using namespace retas;
        check(guide_hit_tolerance(1) == 4 && guide_hit_tolerance(.5) == 8,
              "native tolerance rounds inverse zoom before multiplying by four");
        check(guide_hit_tolerance(1.5) == 4 && guide_hit_tolerance(2) == 1 && guide_hit_tolerance(4) == 1,
              "half-tie zoom rounding and zero fallback are retained");
        auto guide = make_guide(300);
        guide.records = {record(10)};
        check(hit_guide(guide, {10, 0}, 100, 1) == 0, "hit uses actual document DPI rather than cached Guide DPI");
        check(!hit_guide(guide, {14, 0}, 100, 1) && hit_guide(guide, {13, 0}, 100, 1) == 0,
              "candidate prefilter has strict open bounds");
        guide.records = {record(10.6), record(11.4)};
        check(hit_guide(guide, {12, 0}, 100, 1) == 1,
              "nearest ranking separately truncates continuous inches times DPI rather than reusing rounded pixels");
        guide.records = {record(10.6)};
        check(hit_guide(guide, {14, 0}, 100, 1) == 0,
              "truncated distance may equal tolerance after the strict rounded prefilter");
        guide.records = {record(-10.6)};
        check(hit_guide(guide, {-14, 0}, 100, 1) == 0,
              "negative fractional lengths retain the two different conversion bridges");
        guide.records = {record(9), record(11)};
        check(hit_guide(guide, {10, 0}, 100, 1) == 0, "same-axis equal-distance tie retains the earlier index");
        guide.records = {record(10), record(33, 0)};
        check(hit_guide(guide, {10, 30}, 100, 1) == 1,
              "a later improvement on the other axis can override the globally nearer guide");
        guide.records = {record(33, 0), record(10)};
        check(hit_guide(guide, {10, 30}, 100, 1) == 1,
              "cross-axis winner follows traversal rather than a fixed axis priority");
        guide.records = {record(10, -7)};
        guide.records[0].marker = 9;
        check(hit_guide(guide, {10, 30}, 100, 1) == 0,
              "every nonzero orientation is X and marker does not filter candidates");
        guide.enabled = false;
        check(!hit_guide(guide, {10, 30}, 100, 1), "shared Guide gate disables hit candidates");
        guide.enabled = true;
        guide.records = {{{.005, 4, 100}, 1, 0}};
        check(guide_coordinate(guide, guide.records[0]) == 0 && hit_guide(guide, {0, 0}, 100, 1) == 0,
              "unit four retains native GetAsPixel zero and separate GetAs-inches distance");
        guide.records[0].position.value = .01;
        check(!hit_guide(guide, {0, 0}, 100, 1),
              "unit-four continuous ranking may reject its zero-pixel prefilter candidate");
        const Rect area{22, 22, 200, 160};
        check(guide_edit_release({22, 80}, area, 1, true) == GuideRelease::Modified,
              "left/top inclusive drawable admission takes precedence over strict span removal");
        check(guide_edit_release({222, 80}, area, 1, true) == GuideRelease::Removed,
              "right boundary outside drawable removes a moved vertical guide");
        check(guide_edit_release({100, 200}, area, 1, true) == GuideRelease::KeepWithoutHistory,
              "outside drawable but valid perpendicular span keeps live edit without history");
        check(guide_edit_release({0, 80}, area, 0, true) == GuideRelease::KeepWithoutHistory &&
                  guide_edit_release({80, 182}, area, 0, true) == GuideRelease::Removed,
              "horizontal release uses Y span");
        check(guide_edit_release({0, 0}, area, 1, false) == GuideRelease::Unchanged,
              "no observed different point never removes a guide");
        std::cout << "PASS " << checks << " Guide tool contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << "\n";
        return 1;
    }
}
