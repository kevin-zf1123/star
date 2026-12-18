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
        bool operator==(const Entry&) const = default;
    };
    struct Conflict {
        fs::path existing, alternative;
        bool replaceable{};
        std::uintmax_t bytes{};
        fs::file_time_type modified{};
    };
    enum class Choice { Ask, KeepBoth, Replace };
    struct Change {
        fs::path directory, source;
        std::string folder;
        DrawingId drawing{};
        std::string number;
        std::optional<Conflict> conflict;
        Choice choice{Choice::Ask};
        std::shared_ptr<void> lease;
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
    };
    static bool available(const Project&);
    static bool can_number(const Project&, const Drawing&);
    static std::future<std::vector<Entry>> list(const Project&, fs::path);
    static std::future<Receipt> write(Project&, Change);
    static void finish(Project&, Receipt);
};
} // namespace retas::studio
