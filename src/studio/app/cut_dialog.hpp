#pragma once
#include "retas/studio/project.hpp"
#include "../render/text_layout.hpp"
#include "../project/file_rename.hpp"
#include "../project/cut_presets.hpp"
#include <array>

namespace retas::studio {
enum class CutPage {
    None,
    Menu,
    Create,
    Single,
    Timeline,
    ClipSave,
    ClipExport,
    SpiderSave,
    Add,
    Save,
    Export,
    Close,
    ClearRecording,
    PaperFrames,
    Complete,
    Local,
    NewLayer,
    NewPlane,
    Layer,
    Plane,
    Type,
    Convert,
    Revert,
    LightTint
};
struct FilmPicker {
    ExportNames names;
    using Counts = std::array<std::size_t, 3>;  // key animation, inbetween, other
    std::map<std::string, Counts> counts;
    std::optional<FilmSelection> selection;
    FilmSelection draft;
    float scroll{};
    bool open{};
    std::size_t format{};  // native directory, .star, .zip, .clip
    static constexpr std::size_t clip_format = 3, spider_format = 4;
    void collect(const Project&);
    std::pair<std::size_t, std::size_t> totals(const FilmSelection* filter) const;
};
struct PaperPreset {
    std::string name;
    double width{}, height{}, dpi{};
    int unit{};
    bool vector{}, clip{}, spider{};
    std::optional<std::uint32_t> color;
    ExpressionColor expression{};
    PaperTemplate layers{};
    ICC profile;
    CutSpec spec() const;
};
struct PaperForm {
    int unit{};
    std::size_t preset{}, standard{};
    std::string name, hex{"#FFFFFF"};
    bool paper{true}, remove_pending{};
    ExpressionColor expression{};
    PaperTemplate layers{};
    ICC profile;
    float scroll{};
    std::vector<PaperPreset> saved;
    static std::vector<PaperPreset> read(const std::filesystem::path&);
    static void write(const std::filesystem::path&, std::span<const PaperPreset>);
    static std::filesystem::path path(const std::filesystem::path& settings);
};

struct CutPresetForm {
    std::vector<std::filesystem::path> saved;
    std::filesystem::path source;
    std::string title;
    std::shared_ptr<const CutStructure> structure;
    PaperSettings paper;
    struct Editor {
        CutStructure layout;
        std::string title;
        StageId selected{};
        float scroll{};
        bool remove_pending{};
    };
    std::optional<Editor> draft;
    bool busy{};
};
struct CutPresetJob {
    enum Type { Open, Save, Export } type{};
    std::weak_ptr<CutPresetForm> owner;
    std::filesystem::path local;
    std::future<cut_presets::Preset> pending;
};
struct CutWindow {
    std::shared_ptr<CutPresetForm> preset;
    CutPresetJob preset_job;
    CutSpec creation_spec(std::shared_ptr<const CutStructure> layout) const;
    std::shared_ptr<struct AnimationPage> frame_edit;
    std::optional<AnimationPaper> frames_on_paper;
    bool creating_frames{};
    FilmPicker films;
    PaperForm paper;
    CutPage page{};
    bool vector{true}, work_save{}, local{};
    ScoreBank bank{ScoreBank::Derived};
    std::array<std::string, 13> fields;
    bool seconds_frames{};
    static int last_tracks(const std::filesystem::path&);
    static void remember_tracks(const std::filesystem::path&, int);
    int duration_frames() const;
    std::string duration_summary() const;
    bool correction_paper{true};
    std::uint64_t plane_color{}, original_color{};
    std::uint32_t plane_family{}, layer_family{};
    std::string original_name;
    std::size_t color_page{};
    float plane_hue{};
    std::vector<unsigned> trace_colors, trace_palette;
    std::size_t trace_selected{};
    std::string trace_hex;
    float trace_scroll{};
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
    lettering::Layout text_layout;
    std::array<int, 2> point{};
    bool save_again{};
    CutPage creating{};
    bool copy_exposures{}, clip_job{}, spider_job{}, saving_original{}, local_backup{};
    PaperPreset single_preset() const;
    void apply_paper(const PaperPreset&);
    bool visible() const { return page != CutPage::None; }
};
}  // namespace retas::studio
