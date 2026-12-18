#pragma once
#include "clip_source.hpp"
#include "retas/brush/engine.hpp"
namespace retas::studio::media::clip_detail {
class VectorBank {
    ReaderState& source_;
    struct Tip {std::string name;brush::Image mask;};
    std::map<Id,brush::Graph> curves_;
    std::map<Id,Tip> paper_;
    std::map<std::pair<Id,double>,std::pair<std::string,std::shared_ptr<const brush::Style>>> styles_;
    brush::Graph curve(Id);
    brush::Dynamics dynamics(const Bytes&);
    Tip pattern(Id);
    std::shared_ptr<brush::Stroke> stroke(Id,double diameter);
public:
    explicit VectorBank(ReaderState& reader):source_(reader){}
    void draw(DocumentData&,Id layer);
};
} // namespace retas::studio::media::clip_detail
