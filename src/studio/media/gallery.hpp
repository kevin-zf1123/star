#pragma once
#include "image.hpp"
#include <map>
namespace retas::studio::media {
struct ReferenceRecord {
    std::uint64_t id{};
    std::string name;
    fs::path file;
    bool stored{};
    std::string folder;
    Bytes locator;
};
struct LibraryImage {
    ReferenceImage image;
    std::uint64_t id{};
};
// The reference library is local to this software installation. Its records
// never participate in drawing registration, exposure lookup or cut delivery.
class Gallery {
    fs::path root_;
    std::vector<ReferenceRecord> entries_;
    std::vector<std::string> folders_;
    std::uint64_t next_{1};
    Bytes original_;
    ReferenceRecord prepare_file(const fs::path&, bool, const std::string&);
    void publish();

public:
    static Gallery open(const fs::path& settings_directory);
    bool available() const { return !root_.empty(); }
    const auto& entries() const { return entries_; }
    const ReferenceRecord* find(std::uint64_t id) const;
    const auto& folders() const { return folders_; }
    LibraryImage import_file(const fs::path&, bool copy, std::uint64_t replace = 0, std::string folder = {});
    std::string import_folder(const fs::path&, bool copy);
    void add_folder(const std::string&);
    void move_to(std::uint64_t id, const std::string& folder);
    void dissolve(const std::string& folder);
    LibraryImage load(std::uint64_t) const;
    void remove(std::uint64_t);
};
} // namespace retas::studio::media
