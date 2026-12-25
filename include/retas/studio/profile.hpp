#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <span>
#include <map>
#include <filesystem>

namespace retas::studio {
using ICC = std::vector<std::uint8_t>;
enum class RenderingIntent { Relative, Perceptual, Saturation, Absolute };
struct ColorProfile {
    // Empty working data selects sRGB. Proof data is optional and never
    // substitutes for the drawing profile on export.
    ICC working, proof;
    RenderingIntent intent{RenderingIntent::Relative};
    bool compensate_black{true}, preview{};
    bool operator==(const ColorProfile&) const = default;
};
enum class ProfileSpace { RGB, CMYK, Gray };
ProfileSpace inspect_icc(std::span<const std::uint8_t>);
void validate_profile(const ColorProfile&);
struct ExposureBinding {
    bool primary{};
    std::size_t track{};
    std::string name, label, relative_file;
    // An explicitly unlinked label keeps the native sheet number and must
    // not fall back to a same-number registration on the next open.
    bool unlinked{};
    bool operator==(const ExposureBinding&) const = default;
};
struct LightSnapshot;
struct FilmTrack;
class ProjectMetadata {
    friend class Project;
    friend class StarPackage;
    void write_time(const std::filesystem::path& output);
    friend struct ProjectFiles;
    bool remap_files(const std::map<std::string, std::string>&, std::span<const ExposureBinding>,
                     const std::map<FilmTrack, FilmTrack>&);
    friend class SessionArchive;
    std::filesystem::path path_;
    std::vector<std::uint8_t> original_;
    ColorProfile color_;
    std::vector<ExposureBinding> bindings_;
    std::map<std::string, std::string> picture_edits_;
    std::vector<std::uint8_t> timelines_;
    std::int64_t work_time_ms_{};
    std::string error_;

public:
    static ProjectMetadata read(const std::filesystem::path& path);
    // Compares against the bytes originally loaded and preserves other fields.
    void write(const std::filesystem::path&, const ColorProfile&);
    void write(const std::filesystem::path&, const ColorProfile&, std::vector<ExposureBinding>,
               const LightSnapshot* light = nullptr);
    const std::vector<ExposureBinding>& bindings() const { return bindings_; }
    const std::filesystem::path& path() const { return path_; }
    const ColorProfile& color() const { return color_; }
    const std::string& error() const { return error_; }
};
}  // namespace retas::studio
