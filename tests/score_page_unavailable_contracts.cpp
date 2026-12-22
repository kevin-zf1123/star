#include "retas/score_page_export.hpp"
#include <iostream>
int main() {
    try {
        retas::ScoreGeneral g;
        g.frame_count = 4;
        g.layer_count = 1;
        g.fps = 24;
        g.guide_line = 6;
        g.settings.resize(6);
        g.visibility.resize(7);
        auto score = retas::ScoreDocument::create(g);
        const auto p = retas::score_page_layout(score.data(), 0, {0, 0});
        if (p.width != 1351)
            return 1;
        try {
            retas::render_score_page(score.data(), 0, {0, 0}, {}, {});
        } catch (const std::runtime_error& e) {
            if (std::string(e.what()) == "Score page rendering requires the optional platform font backend") {
                std::cout << "Score page unavailable renderer and available layout passed\n";
                return 0;
            }
            throw;
        }
        return 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
