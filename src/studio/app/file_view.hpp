#pragma once
#include "../project/files.hpp"
#include <deque>
namespace retas::studio {
struct FileView {
    enum class Editor { None, Folder, Number };
    using Entries = std::vector<ProjectFiles::Entry>;
    bool open{}, from_sheet{}, dirty{true};
    fs::path directory, selected, listed, loading;
    float scroll{};
    std::shared_ptr<const Entries> rows;
    std::future<Entries> scan;
    std::deque<ProjectFiles::Change> pending;
    std::future<ProjectFiles::Receipt> writing;
    std::string status, edit, error;
    Editor editor{Editor::None};
    DrawingId drawing{},next_number{};
    bool conflict() const {
        return !pending.empty() && pending.front().conflict && pending.front().choice == ProjectFiles::Choice::Ask;
    }
    bool modal() const { return conflict() || editor != Editor::None; }
};
} // namespace retas::studio
