#include "clip_source.hpp"
#include "clip_effects.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../../platform/windows_path.hpp"
namespace retas::studio::media::clip_detail {
// The side view can keep the last committed revision open during a save.
// Windows must grant rename/delete sharing for atomic replacement. The
// reader continues sampling the old revision through its own handle.
void Chunks::CloseFile::operator()(void* f) const noexcept {
    CloseHandle(f);
}
void Chunks::open_reader(const fs::path& path) {
    auto name = windows_filesystem::api_path(path);
    auto handle = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw fs::filesystem_error("Open CLIP", path, std::error_code(int(GetLastError()), std::system_category()));
    input.reset(handle);
    LARGE_INTEGER bytes;
    check(GetFileSizeEx(handle, &bytes) && bytes.QuadPart >= 0 && std::uint64_t(bytes.QuadPart) == length);
}
void Chunks::read_bytes(std::uint64_t offset, std::span<std::uint8_t> data) {
    LARGE_INTEGER where;
    check(offset <= INT64_MAX);
    where.QuadPart = LONGLONG(offset);
    check(SetFilePointerEx(input.get(), where, nullptr, FILE_BEGIN));
    while (!data.empty()) {
        DWORD got{};
        DWORD n = DWORD(std::min<std::size_t>(data.size(), 32u << 20));
        check(ReadFile(input.get(), data.data(), n, &got, nullptr) && got != 0);
        data = data.subspan(got);
    }
}
}  // namespace retas::studio::media::clip_detail
#endif

namespace retas::studio::media {
void clip_detail::ReaderState::placed(const Raster& grid, const std::array<double, 8>& p, Id dx, Id dy,
                                      unsigned opacity) {
    supports(std::uint64_t(grid.width) * grid.height <= max_canvas_pixels);
    // CSP stores top-left, top-right, bottom-left, bottom-right in the
    // embedded image's local coordinates. Sample at destination pixel centers.
    Quadrilateral corners{{{p[0], p[1]}, {p[2], p[3]}, {p[6], p[7]}, {p[4], p[5]}}};
    const auto reverse = (p[2] - p[0]) * (p[5] - p[1]) < (p[3] - p[1]) * (p[4] - p[0]);
    if (reverse) {
        std::swap(corners[0], corners[1]);
        std::swap(corners[2], corners[3]);
    }
    auto map = Homography::unit_to(corners).inverse();
    spiderui::Image pixels(grid.width, grid.height);
    tiles(grid, 0, 0, 256, &pixels);
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            auto uv = map.project({x + .5 - double(dx), y + .5 - double(dy)});
            if (!uv || uv->x < 0 || uv->x >= 1 || uv->y < 0 || uv->y >= 1)
                continue;
            const double sx = (reverse ? 1 - uv->x : uv->x) * grid.width - .5, sy = uv->y * grid.height - .5;
            const int left = int(std::floor(sx)), top = int(std::floor(sy));
            double alpha = 0, values[3]{};
            for (int j = 0; j < 2; ++j) {
                const auto py = std::clamp(top + j, 0, int(grid.height) - 1);
                for (int i = 0; i < 2; ++i) {
                    const auto px = std::clamp(left + i, 0, int(grid.width) - 1);
                    const auto* src = &pixels.rgba[4 * (std::size_t(py) * grid.width + px)];
                    const double weight = (1 - std::abs(sx - (left + i))) * (1 - std::abs(sy - (top + j))) * src[3];
                    alpha += weight;
                    for (int k = 0; k < 3; ++k)
                        values[k] += weight * src[k];
                }
            }
            if (alpha > 0.) {
                std::uint8_t rgb[3];
                for (int k = 0; k < 3; ++k)
                    rgb[k] = std::uint8_t(std::lround(values[k] / alpha));
                auto* dst = &output->rgba[4 * (std::size_t(y) * w + x)];
                over(dst, rgb, unsigned(std::lround(alpha * opacity / 256)));
            }
        }
    }
}
clip_detail::Db clip_detail::database(Chunks& chunks) {
    sqlite3* raw{};
    auto status =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    check(status == SQLITE_OK);
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    sqlite3_db_config(raw, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
#endif
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
#endif
    check(sqlite3_deserialize(raw, "main", chunks.sql.data(), chunks.sql.size(), chunks.sql.size(),
                              SQLITE_DESERIALIZE_READONLY) == SQLITE_OK);
    // All statements below are local, read-only queries on fixed tables.
    // Decline views, triggers, functions and virtual schema side effects.
    sqlite3_set_authorizer(
        raw,
        [](void*, int action, const char* table, const char*, const char* name, const char* context) {
            if (context)
                return SQLITE_DENY;
            if (action == SQLITE_SELECT)
                return SQLITE_OK;
            if (action != SQLITE_READ || !name || std::string_view(name) != "main" || !table)
                return SQLITE_DENY;
            static constexpr std::string_view allowed[] = {"Canvas",
                                                           "Layer",
                                                           "Mipmap",
                                                           "MipmapInfo",
                                                           "Offscreen",
                                                           "CanvasPreview",
                                                           "TimeLine",
                                                           "AnimationCutBank",
                                                           "Track",
                                                           "CanvasItem",
                                                           "CanvasItemBinary",
                                                           "LayerObject",
                                                           "VectorObjectList",
                                                           "BrushStyle",
                                                           "BrushEffectorGraphData",
                                                           "BrushPatternImage",
                                                           "BrushPatternStyle"};
            return std::ranges::find(allowed, table) != std::end(allowed) ? SQLITE_OK : SQLITE_DENY;
        },
        nullptr);
    return db;
}
ClipImage read_clip_image(const fs::path& file, ClipView view) {
    using namespace clip_detail;
    Chunks chunks(file);
    auto db = database(chunks);
    auto* raw = db.get();
    auto saved_preview = [&]() -> Bytes {
        Query q(raw, "SELECT ImageData FROM CanvasPreview WHERE ImageData IS NOT NULL LIMIT 1");
        if (!q.step())
            return {};
        auto bytes = q.data("ImageData");
        if (bytes.size() <= 8 || std::memcmp(bytes.data(), "\211PNG\r\n\032\n", 8))
            return {};
        return bytes;
    };
    if (view == ClipView::Thumbnail && !stored_layer_graphs(chunks))
        try {
            auto bytes = saved_preview();
            if (!bytes.empty())
                return {{}, std::move(bytes)};
        } catch (const Unsupported&) {
        }
    ReaderState scene(chunks, raw);
    try {
        scene.load();
        read_layer_graphs(scene);
        select_exposures(scene);
        // The reference viewer keeps CSP's paper behind the art, even on
        // a still without a timeline. Imports retain the stored eye state.
        if (view == ClipView::Subview && scene.paper_id)
            scene.nodes.at(scene.paper_id).visible = true;
        return {native_preview(scene, scene.root), {}};
    } catch (const Unsupported&) {
    } catch (const FormatError&) {
    }
    try {
        auto bytes = saved_preview();
        supports(!bytes.empty());
        return {{}, std::move(bytes)};
    } catch (const Unsupported&) {
        throw std::runtime_error("reference.unsupported");
    }
}
}  // namespace retas::studio::media
