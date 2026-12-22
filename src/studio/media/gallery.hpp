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
    std::vector<std::string> albums;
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
    std::shared_ptr<void> access_;
    ReferenceRecord prepare_file(const fs::path&, bool, const std::string&);
    void publish();

public:
    static Gallery open(const fs::path& settings_directory);
    const auto& root() const { return root_; }
    void retain(std::shared_ptr<void> lease) { access_ = std::move(lease); }
    Gallery relocated(const fs::path& directory, bool copy) const;
    bool available() const { return !root_.empty(); }
    const auto& entries() const { return entries_; }
    const ReferenceRecord* find(std::uint64_t id) const;
    const auto& folders() const { return folders_; }
    LibraryImage import_file(const fs::path&, bool copy, std::uint64_t replace = 0, std::string folder = {});
    std::string import_folder(const fs::path&, bool copy);
    void add_folder(const std::string&);
    void add_folder(const std::string&, std::span<const std::uint64_t> ids);
    void rename(std::uint64_t id, const std::string& name);
    void move_folder(const std::string& from, const std::string& target, const std::string& before = {});
    void move_to(std::uint64_t id, const std::string& folder);
    void move_to(std::span<const std::uint64_t> ids, const std::string& folder, bool also = false,
                 const std::string& from = {});
    void dissolve(const std::string& folder);
    LibraryImage load(std::uint64_t) const;
    void remove(std::uint64_t);
};
}  // namespace retas::studio::media
