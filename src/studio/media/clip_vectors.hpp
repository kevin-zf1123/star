#pragma once
#include "clip_source.hpp"
#include "retas/brush/engine.hpp"
#include <tuple>
namespace retas::studio::media::clip_detail {
class VectorBank {
    ReaderState& source_;
    struct Tip {
        std::string name;
        brush::Image mask;
    };
    std::map<Id, brush::Graph> curves_;
    std::map<std::pair<Id, bool>, Tip> images_;
    std::map<std::tuple<Id, double, double>, std::pair<std::string, std::shared_ptr<const brush::Style>>> styles_;
    brush::Graph curve(Id);
    brush::Dynamics dynamics(const Bytes&);
    Tip pattern(Id, bool tip);
    std::shared_ptr<brush::Stroke> stroke(Id, double diameter, double opacity = 1.);

public:
    explicit VectorBank(ReaderState& reader) : source_(reader) {}
    std::shared_ptr<const brush::Style> style(Id id) { return stroke(id, 1.)->style; }
    void draw(DocumentData&, Id layer);
};
}  // namespace retas::studio::media::clip_detail
