#pragma once
#include "finish_export.hpp"
#include "../media/resample.hpp"
#include <stop_token>
namespace retas::studio::still {
enum class Format { Png, Jpeg, Tiff, Tga, Bmp, WebP, Sgi, Pic };
enum class Region { Canvas, Selection, Content, Active, Base, Drawing, Action };
enum class Color { RGB, Gray, Mono };
struct Options {
    Format format{};
    Region area{};
    Color color{};
    unsigned quality{94}, compression{3}, threshold{128}, profile{};
    bool embed{true}, alpha{true}, draft{}, lettering{true}, frame{}, shadow{true}, rle{true}, lossless{};
    bool binary{}, join{}, width_lock{true};
    unsigned vector_level{100}, raster_level{100};
    std::array<int, 4> crop{};
    double scale{100.}, dpi{};
    int width{}, height{};
    media::ScaleFilter sampler{media::ScaleFilter::Cubic};
    bool operator==(const Options&) const = default;
};
struct Source {
    DocumentData drawing;
    RegionSelection selection;
    std::optional<AnimationPaper> paper;
    ColorProfile profile;
    NativePreferenceEncoding code{65001};
    static Source capture(const Project&);
};
struct Result {
    int width{}, height{};
    double dpi{};
    Bytes rgba;
    ICC profile;
};
std::string_view suffix(Format);
Result process(const Source&, const Options&, std::stop_token = {});
Bytes encode(const Result&, const Options&, std::stop_token = {});
void write(const std::filesystem::path&, const Source&, const Options&, std::stop_token = {});
}  // namespace retas::studio::still
