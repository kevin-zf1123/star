#pragma once
#include "../liquify_flow.hpp"
#include "vector_sweep.hpp"
#include <map>
#include <unordered_map>
#include <functional>
namespace retas::drawing_edit {
struct FittedArc {
    double first{}, last{};
    VectorPoint a, c, b;
    bool linear{};
    VectorPoint at(double source_parameter) const;
};
VectorPoint evaluate_span(const VectorLineSpan&, double t);
// Coordinates are the DGA owner's integer 1/16 grid. Each applied stamp is
// in that same space. Fractional samples survive successive display updates.
class WarpedCurve {
public:
    using Inside = std::function<bool(VectorPoint)>;
    explicit WarpedCurve(VectorLineSpan, Inside = {});
    bool advance(const studio::Deformation&);
    const std::vector<FittedArc>& fit(double resolution = 1);
    const std::vector<FittedArc>& arcs() const { return arcs_; }
    const VectorLineSpan& original() const { return source_; }
    bool changed() const;
    bool pending() const { return dirty_; }
    VectorBounds bounds() const { return bounds_; }
    std::size_t probes() const { return used_probes_; }

private:
    struct Probe {
        VectorPoint point;
        bool selected;
    };
    VectorLineSpan source_;
    VectorBounds bounds_;
    Inside inside_;
    std::map<double, Probe> probes_;
    // Witnesses used to validate a fit are not contact knots. Reusing
    // them must not alter how a later stamp is bracketed or subdivided.
    struct Witness {
        VectorPoint point;
        double t{-1};
        std::size_t next{};
        bool selected{};
    };
    std::vector<Witness> witnesses_;
    std::unordered_map<double, Witness> contacts_;
    std::size_t watermark_{};
    Probe evaluate(double);
    std::vector<studio::Deformation> history_;
    std::size_t used_probes_{};
    std::vector<FittedArc> arcs_;
    double detail_{1};
    bool dirty_{};
    VectorPoint sample(double);
    void split(double a, double b, std::vector<FittedArc>&);
    bool fit_interval(double, double, FittedArc&) const;
    void simplify(std::vector<FittedArc>&);
};
}  // namespace retas::drawing_edit
