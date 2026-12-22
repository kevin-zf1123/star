#pragma once
#include "plot.hpp"
namespace retas::brush::plot {
struct Coat {
    int coverage{};
    Pixel color;
};
int combine_masks(int mode, int p, int q, int gain = one);
Coat combine_brushes(int mode, bool rgb, Coat p, Coat q);
Coat vivid(Coat source, int mask, double strength, double vividness);
struct MaterialSurface {
    const MaskTiles& mask;
    const WetState& wet;
    Pixel color;
    int opacity{one};
    Coat at(int x, int y) const;
};
// Effect inputs are the two original brush planes. The output is a separate
// COW view of the artwork: previous results are never fed back as source ink.
class Effects {
    const Stroke& stroke_;
    Raster resolved_;
    Rect total_{}, pending_{}, last_tip_{}, preview_{}, changed_{};
    double radius_{}, softness_{};
    bool predicting_{}, dirty_{}, done_{};
    void render_edge(const Raster&, const MaterialSurface&, Rect);

public:
    Effects(const Stroke&, const Raster&);
    void mark(Rect);
    void predicting(bool value) { predicting_ = value; }
    void clear_tip() {
        dirty_ |= preview_.width > 0;
        preview_ = {};
    }
    Rect area() const;
    Rect take_damage() {
        const Rect r = changed_;
        changed_ = {};
        return r;
    }
    const Raster& resolve(const Raster&, const MaterialSurface&, const MaterialSurface* second, bool finished);
};
}  // namespace retas::brush::plot
