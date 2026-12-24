#pragma once
#include "retas/studio/project.hpp"
#include "retas/cel_folder.hpp"
#include "../paths.hpp"

namespace retas::studio::cut_io {
struct CatalogName {
    std::string file, display;
};
std::optional<NativePreferenceEncoding> catalog_language(std::span<const std::uint8_t>);
std::string catalog_text(std::string_view, NativePreferenceEncoding);
CatalogName catalog_name(std::string_view raw, const fs::path& parent, NativePreferenceEncoding);
std::optional<ScoreBank> drawing_bank(const fs::path& folder);
bool drawing_file(const fs::path&);
bool bank_folder(const fs::path&);
bool reference_bank(const fs::path& folder);
bool project_archive(const fs::path&);
Bytes new_root(const BaseInfo&, const ScoreGeneral&, NativePreferenceEncoding, std::uint16_t kind = 1);
fs::path catalog_file(const fs::path& directory);
fs::path component(std::string_view name);
bool dot_artwork(std::string_view name);
fs::path artwork_name(std::string_view name);
fs::path folder(ScoreBank, std::string_view track);
CelFolderEntry registered(std::string_view name, std::string_view label, std::int32_t position,
                          NativePreferenceEncoding);
// Append only new records. Existing CF06 fields, ordering and opaque bytes survive.
std::pair<Bytes, std::size_t> append_records(const Bytes& original, const CelFolderIndex&, NativePreferenceEncoding);
void publish_native(WrittenDrawing&, const Bytes* original, const Bytes* ink_source);
void load_ink(Drawing&, NativePreferenceEncoding);
inline std::string picture_member(const fs::path& file) {
    auto name = file.generic_u8string();
    return {name.begin(), name.end()};
}
std::shared_ptr<const PictureEdit> picture_snapshot(const PictureEdit&, DocumentData, NativePreferenceEncoding,
                                                    const ColorProfile&);
WrittenDrawing native_snapshot(DrawingKey, DocumentData, fs::path, std::optional<NativePreviewOptions>,
                               std::optional<bool>);
}  // namespace retas::studio::cut_io
