#pragma once
#include "retas/studio/project.hpp"
#include "../paths.hpp"

namespace retas::studio {
// Directory paths are relative to the current cut, including in a package.
// No path in a request is resolved relative to the process working directory.
struct ProjectFiles {
    struct Entry {
        fs::path name;
        bool folder{};
        std::uintmax_t bytes{};
        fs::file_time_type modified{};
        bool operator==(const Entry&) const = default;
    };
    struct Conflict {
        fs::path existing, alternative;
        bool replaceable{};
        std::uintmax_t bytes{};
        fs::file_time_type modified{};
    };
    enum class Choice { Ask, KeepBoth, Replace };
    enum class Action { Add, Move, Trash, Unlink };
    struct SheetLinks {
        std::size_t films{}, exposures{};
        std::uint64_t revision{}, mappings{}, timing{};
        std::vector<ExposureBinding> numbers;
        bool operator==(const SheetLinks&) const = default;
    };
    using Recycle = bool (*)(const fs::path&) noexcept;
    struct Change {
        fs::path directory, source;
        std::string folder;
        DrawingId drawing{};
        std::string number;
        std::optional<Conflict> conflict;
        Choice choice{Choice::Ask};
        std::shared_ptr<void> lease;
        Action action{Action::Add};
        // Internal operations use a relative item and the exact directory
        // entry seen by the user. External drops continue to use source.
        fs::path item;
        std::optional<Entry> expected;
        Recycle recycle{};
        std::optional<SheetLinks> links;
    };
    struct Receipt {
        fs::path root, relative;
        std::optional<Conflict> conflict;
        std::optional<Drawing> added;
        std::optional<Bytes> catalog;
        DrawingId relabel{};
        std::size_t registration{};
        std::string number;
        bool folder{}, replaced{};
        Action action{Action::Add};
        fs::path previous, recovery;
        std::map<fs::path, Bytes> catalogs;
        std::optional<std::size_t> erased_slot;
        std::map<DrawingId, Drawing> relinked;
        std::vector<Drawing> discovered;
        std::optional<SheetLinks> links;
        std::optional<ProjectMetadata> metadata;
    };
    static bool available(const Project&);
    static bool can_number(const Project&, const Drawing&);
    static SheetLinks sheet_links(const Project&, const fs::path& item);
    static std::future<std::vector<Entry>> list(const Project&, fs::path);
    static std::future<Receipt> write(Project&, Change);
    static void finish(Project&, Receipt);

private:
    static std::future<Receipt> unlink(Project&, Change);
    static std::future<Receipt> organize(Project&, Change);
    static void finish_organization(Project&, Receipt&);
};
}  // namespace retas::studio
