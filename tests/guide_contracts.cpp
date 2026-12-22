#include "retas/document.hpp"
#include "retas/numeric.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::GuideState sample() {
    auto guide = retas::make_guide(100);
    guide.records = {{{40, 0, 100}, 1, 7}, {{1, 3, 72}, 0, -3}, {{8, 2, 144}, -7, 0}};
    return guide;
}
}  // namespace
int main() {
    try {
        using retas::numeric_detail::binary64;
        auto guide = sample();
        const auto initial = guide;
        check(guide.enabled && guide.origin == std::array<int, 2>{} &&
                  guide.position == std::array<retas::Length, 2>{retas::Length{0, 2, 100}, retas::Length{0, 2, 100}},
              "Guide starts enabled with zero pixel cache and millimeter typed origins at document DPI");
        check(retas::guide_coordinate(guide, guide.records[0]) == 40 &&
                  retas::guide_coordinate(guide, guide.records[1]) == 100,
              "Guide records convert their own units/reference at owner DPI");
        const auto selected = retas::selected_guides(guide);
        check(selected == std::vector<retas::GuideSnapshot>{{0, guide.records[0]}, {1, guide.records[1]}},
              "pending edit captures only nonzero interaction markers, retaining slot order and full record fields");
        retas::move_guide(guide, 3, 5);
        check(guide.origin == std::array<int, 2>{3, 5} && guide.position == initial.position && guide.enabled,
              "whole Guide movement updates cached origin while preserving common typed origins and support gate");
        const double dx = binary64(binary64(3.0 / 100) * 25.4), dy = binary64(binary64(5.0 / 100) * 25.4);
        check(guide.records[0].position == retas::Length{binary64(binary64(binary64(40.0 / 100) * 25.4) + dx), 2, 100},
              "orientation one takes horizontal delta and normalizes its Length to mm at Guide DPI");
        check(guide.records[1].position == retas::Length{binary64(25.4 + dy), 2, 100} &&
                  guide.records[2].position == retas::Length{binary64(8 + dy), 2, 100},
              "all non-one orientations take the vertical delta");
        for (std::size_t i = 0; i < guide.records.size(); ++i)
            check(guide.records[i].orientation == initial.records[i].orientation &&
                      guide.records[i].marker == initial.records[i].marker,
                  "whole movement preserves orientation, marker and order");
        guide.enabled = false;
        retas::move_guide_to(guide, {0, 0});
        check(guide.origin == std::array<int, 2>{} && !guide.enabled && guide.records[0].position.unit == 2,
              "delta replay preserves the current support gate and does not restore prior Length representation");
        auto empty = retas::make_guide(72);
        retas::move_guide(empty, 9, -4);
        check(empty.records.empty() && empty.origin == std::array<int, 2>{9, -4},
              "empty support still has a movable cached origin");
        for (int invalid = 0; invalid < 3; ++invalid) {
            auto bad = sample();
            if (invalid == 0)
                bad.dpi = 0;
            if (invalid == 1)
                bad.records.back().position.value = std::numeric_limits<double>::infinity();
            if (invalid == 2)
                bad.origin[1] = std::numeric_limits<int>::max();
            const auto before = bad;
            bool threw = false;
            try {
                retas::move_guide(bad, 4, 5);
            } catch (const std::exception&) {
                threw = true;
            }
            check(threw && bad == before, "invalid Guide movement leaves both axes and every record untouched");
        }
        auto doc = retas::Document(retas::make_document(8, 8));
        const auto bytes = retas::encode_cel(doc.data);
        doc.guide = sample();
        doc.commit_guide_created(0, "create");
        check(doc.modified() && retas::encode_cel(doc.data) == bytes,
              "Guide creation dirties the document without serializing secondary records");
        auto reopened = retas::Document(retas::decode_cel(bytes));
        check(reopened.guide.records.empty() && reopened.guide.enabled,
              "reopening CEL bootstraps an empty enabled Guide support");
        std::cout << checks << " Guide checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
