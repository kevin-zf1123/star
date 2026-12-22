#pragma once
#include "sut.hpp"
namespace retas::brush::sut {
// A local catalog is opened explicitly. Imported .sut files never supply
// directories and cannot request files from a user's material library.
struct Catalog {
    std::filesystem::path database;
    std::vector<std::filesystem::path> roots;
};
struct CatalogEntry {
    std::string id, title, group;
    int input{}, output{}, range{};
    std::string box;  // Immediate parent, even if the title itself contains a slash.
};
// Resolve a user data tree, a localized application installation or a copied
// Tool folder. Only fixed, known paths are probed inside a chosen directory.
std::optional<Catalog> installed_catalog(const std::filesystem::path& tools = {},
                                         const std::filesystem::path& materials = {}, std::string_view language = "en");
std::vector<CatalogEntry> list(const Catalog&);
Collection read_installed(const Catalog&, std::string_view id, bool normalize, double dpi);
MaterialFile material_file(const Catalog&, std::string_view name);
// Reassociate the original material container with matching samples from a
// converted local palette. Never substitute a visually similar tip.
void recover_materials(RegisteredTool& tool, const Catalog&, double dpi);
}  // namespace retas::brush::sut
