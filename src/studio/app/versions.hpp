#pragma once
#include "../media/stage_catalog.hpp"
#include <deque>

namespace retas::studio {
void paint_version_marks(spiderui::Painter&, spiderui::Rect, const Project&, DrawingId, bool source = false);

struct VersionAssignment {
    enum class Source { Film, File, Blank };
    static constexpr unsigned preview_edge = 480;
    DrawingId owner{}, image{};
    FilmStage stage{FilmStage::Supervisor};
    Source source{Source::Film};
    bool choose_owner{};
    fs::path file;
    std::optional<Placement> cell;
    std::string error;
    std::shared_ptr<void> lease;
};
struct VersionView {
    bool sources{}, follow{true}, layer_list{}, editing{}, confirm{};
    DrawingId focus{}, owner{}, candidate{};
    std::string selected, text;
    FilmStage role{FilmStage::Supervisor};
    std::size_t source{}, file{}, lane{}, frame{}, layer{};
    std::optional<media::StagePage> wanted;
};
struct VersionSession {
    struct TrackEdit {
        FilmTrack source;
        TrackRole role;
        std::string error;
    };
    struct Picture {
        media::StagePage page;
        spiderui::Picture image;
        std::string error;
    };
    struct Import {
        spiderui::Id view{};
        DrawingId owner{};
        FilmStage stage{};
        std::string title;
        std::shared_ptr<const Bytes> bytes;
    };
    std::map<spiderui::Id, VersionView> views;
    std::optional<VersionAssignment> assignment;
    std::optional<TrackEdit> track_edit;
    media::StageCatalog catalog;
    fs::path source;
    bool initialized{};
    std::future<media::StageCatalog> indexing;
    std::future<Picture> loading;
    std::future<Import> inserting;
    std::deque<Picture> cache;
    std::string error;
    std::optional<fs::path> focus_source;
    std::optional<std::pair<spiderui::Id, fs::path>> deferred;
    std::shared_ptr<void> deferred_token;
    std::size_t time_file{}, time_lane{}, time_frame{};
    std::map<spiderui::Id, std::size_t> track_scroll;
    std::uint64_t epoch{}, loaded_epoch{};
    const Picture* find(media::StagePage page) const;
};
}  // namespace retas::studio
