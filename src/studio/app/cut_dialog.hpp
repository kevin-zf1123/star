#pragma once
#include "retas/studio/project.hpp"
#include <array>

namespace retas::studio {
enum class CutPage { None, Menu, Create, Add, Save, Export, Close, Complete, Local, NewLayer, NewPlane, Layer, Plane, Type, Convert, Revert, LightTint };
struct FilmPicker {
    using Counts=std::array<std::size_t,3>; // key animation, inbetween, other
    std::map<std::string, Counts> counts;
    std::optional<FilmSelection> selection;
    FilmSelection draft;
    float scroll{};
    bool open{};
    std::size_t format{}; // native directory, .star, .zip
    void collect(const Project&);
    std::pair<std::size_t,std::size_t> totals(const FilmSelection* filter) const;
};
struct CutWindow {
    FilmPicker films;
    CutPage page{};
    bool vector{true}, work_save{}, local{};
    ScoreBank bank{ScoreBank::Derived};
    std::array<std::string, 11> fields;
    bool correction_paper{true};
    std::uint64_t plane_color{}, original_color{};
    std::uint32_t plane_family{}, layer_family{};
    std::string original_name;
    std::size_t color_page{};
    float plane_hue{};
    std::string error;
    std::filesystem::path parent, completed;
    std::vector<std::filesystem::path> locals;
    std::size_t selected{}, missing{};
    std::future<CutDelivery> job;
    DrawingKey drawing{};
    Reference tint_preview{};
    bool circular{};
    TextArc arc;
    bool edit_text{}, line{}, use_ink{};
    std::array<int,2> point{};
    bool save_again{}, creating{};
    bool visible() const { return page != CutPage::None; }
};
} // namespace retas::studio
