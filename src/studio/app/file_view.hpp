#pragma once
#include "../project/files.hpp"
#include "../project/file_rename.hpp"
#include <spiderui/ui.hpp>
#include <chrono>
#include <deque>
namespace retas::studio {
struct FilePosition {
    using Entries = std::vector<ProjectFiles::Entry>;
    fs::path directory, selected;
    float scroll{};
    std::shared_ptr<const Entries> rows;
    std::set<fs::path> marked;
    fs::path anchor;
    // An absolute folder belongs to the OS. Relative folders always use
    // the project's transaction path, including in a ZIP.
    std::shared_ptr<void> access;
    bool external() const { return directory.is_absolute(); }
    bool contains(const fs::path& name) const { return marked.empty() ? selected == name : marked.contains(name); }
    std::size_t count() const { return marked.empty() ? std::size_t(!selected.empty()) : marked.size(); }
    std::set<fs::path> selection() const;
    void choose(const fs::path& name, unsigned modifiers = 0);
    void select_all();
    void reconcile();
};
struct FilePane : FilePosition {
    bool dirty{true};
    fs::path listed, loading;
    std::future<Entries> scan;
};
struct FileTarget {
    bool right{};
    fs::path folder;
    spiderui::Rect highlight;
};
struct CelDestination {
    FilmTrack track;
    StageId parent{};
    bool operator==(const CelDestination&) const = default;
};
struct CelLanding {
    CelDestination to;
    spiderui::Rect area;
    std::uint64_t serial{};
    bool valid{true};
};
struct CelImport {
    CelDestination to;
    std::size_t timeline{};
    fs::path source;
    std::shared_ptr<void> access;
};
struct FileView : FilePane {
    bool clip_directory{};
    std::string clip_item;
    std::set<std::string> clip_folds;
    float clip_scroll{};
    DrawingId clip_film{};
    enum class Editor { None, Folder, Number, Delete, Unlink, Rename };
    struct Rename : ExportNames {
        std::vector<fs::path> outputs;
        std::set<fs::path> core;
        NativePreferenceEncoding encoding{};
        std::optional<fs::path> active;
        bool external{};
        float scroll{};
        RenamePreview preview;
        fs::path folder;
        std::shared_ptr<const Entries> rows;
        std::set<fs::path> names;
        bool focus{true};
        bool output() const { return !outputs.empty(); }
        std::size_t count() const { return output() ? outputs.size() : names.size(); }
        bool ready() const { return output() ? !preview.conflicts && preview.error.empty() : preview.ready(); }
        void refresh() {
            preview = output() ? ExportNames::preview(outputs, encoding, core)
                               : preview_rename(*rows, names, rules, external);
        }
    };
    std::optional<Rename> rename;
    struct Drag {
        bool right{}, moving{}, copy{}, twice{};
        unsigned modifiers{};
        spiderui::Point start{}, pointer{};
        std::chrono::steady_clock::time_point scrolled{};
        ProjectFiles::Entry source;
        std::optional<FileTarget> target;
    };
    bool open{}, from_sheet{}, split{}, right{}, second_opened{}, standalone{};
    FilePane second;
    FilePane& pane(bool side) { return side ? second : static_cast<FilePane&>(*this); }
    const FilePane& pane(bool side) const { return side ? second : static_cast<const FilePane&>(*this); }
    FilePane& current() { return pane(right); }
    const FilePane& current() const { return pane(right); }
    std::optional<Drag> drag;
    struct Tap {
        bool right{};
        fs::path path;
        spiderui::Point point;
        std::chrono::steady_clock::time_point time;
    };
    std::optional<Tap> tap;
    std::optional<ProjectFiles::Change> confirmation;
    std::deque<ProjectFiles::Change> pending;
    std::future<ProjectFiles::Receipt> writing;
    std::string status, edit, error;
    Editor editor{Editor::None};
    DrawingId drawing{}, next_number{};
    bool conflict() const {
        return !pending.empty() && pending.front().conflict && pending.front().choice == ProjectFiles::Choice::Ask;
    }
    bool modal() const { return conflict() || editor != Editor::None || organizing(); }
    bool organizing() const { return !pending.empty() && pending.front().action != ProjectFiles::Action::Add; }
};
std::string file_location(const Project&, const fs::path&);
void paint_file_preview(spiderui::Painter&, spiderui::Rect, const spiderui::Palette&, const Project&,
                        const FilePosition&, const FilePosition* other, bool right);
}  // namespace retas::studio
