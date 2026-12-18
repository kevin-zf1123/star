#include "clip_source.hpp"

namespace retas::studio::media {
clip_detail::Db clip_detail::database(Chunks& chunks) {
    sqlite3* raw{};
    auto status = sqlite3_open_v2(
        ":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    check(status == SQLITE_OK);
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    sqlite3_db_config(raw, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
#endif
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr);
#endif
    check(sqlite3_deserialize(
              raw, "main", chunks.sql.data(), chunks.sql.size(), chunks.sql.size(), SQLITE_DESERIALIZE_READONLY) ==
          SQLITE_OK);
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
            static constexpr std::string_view allowed[] = {
                "Canvas", "Layer", "Mipmap", "MipmapInfo", "Offscreen", "CanvasPreview","TimeLine","Track","VectorObjectList",
                "BrushStyle","BrushEffectorGraphData","BrushPatternImage"};
            return std::ranges::find(allowed, table) != std::end(allowed) ? SQLITE_OK : SQLITE_DENY;
        },
        nullptr);
    return db;
}
ClipImage read_clip_image(const fs::path& file) {
    using namespace clip_detail;
    Chunks chunks(file);
    auto db=database(chunks);
    auto* raw=db.get();
    ReaderState scene(chunks,raw);
    try {
        return {scene.composite(), {}};
    } catch (const Unsupported&) {
    } catch (const FormatError&) {
    }
    try {
        if (auto frame=animation_preview(scene))return {std::move(frame),{}};
    } catch (const Unsupported&) {
    } catch (const std::runtime_error&) {
    } catch (const std::invalid_argument&) {}
    try {
        Query q(raw, "SELECT ImageData FROM CanvasPreview WHERE ImageData IS NOT NULL LIMIT 1");
        check(q.step());
        auto bytes = q.data("ImageData");
        check(bytes.size() > 8 && std::memcmp(bytes.data(), "\211PNG\r\n\032\n", 8) == 0);
        return {{}, std::move(bytes)};
    } catch (const Unsupported&) {
        throw std::runtime_error("reference.unsupported");
    }
}
} // namespace retas::studio::media
