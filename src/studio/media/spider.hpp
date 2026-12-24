#pragma once
#include "retas/studio/render.hpp"
#include <stop_token>
namespace retas::studio::media {
// The container owns the compressed bytes. Its index borrows immutable COW
// tiles, so a second save can copy an unchanged stream without recompressing.
struct SpiderCache;
struct SpiderFile {
    std::shared_ptr<const Bytes> bytes;
    std::shared_ptr<const SpiderCache> cache;
    std::map<std::uint64_t, Bytes> extensions;
    std::size_t logical_tiles{}, stored_tiles{}, reused_tiles{};
};
struct SpiderInfo {
    std::string name;
    NativePreferenceEncoding encoding{65001};
    std::optional<ClipPaper> paper;
    std::optional<AnimationPaper> frames;
    ExpressionColor expression{};
    ColorProfile profile;
    std::int64_t work_time_ms{};
    std::optional<LightSnapshot> light;
    std::shared_ptr<const Thumbnail> thumbnail;
};
struct SpiderDrawing {
    DocumentData drawing;
    SpiderInfo info;
    SpiderFile file;
};
SpiderFile encode_spider(const DocumentData&, const SpiderInfo& = {}, const SpiderFile* previous = nullptr,
                         std::stop_token = {});
SpiderDrawing decode_spider(std::shared_ptr<const Bytes>, std::stop_token = {});
std::shared_ptr<const Thumbnail> read_spider_thumbnail(const std::filesystem::path&);
SpiderDrawing read_spider(const std::filesystem::path&, std::stop_token = {});
}  // namespace retas::studio::media
