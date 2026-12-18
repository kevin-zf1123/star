#pragma once
#include "../media/stage_catalog.hpp"
#include <deque>

namespace retas::studio {
struct VersionView {
    bool sources{}, follow{true}, layer_list{}, editing{}, confirm{};
    DrawingId focus{}, owner{}, candidate{};
    std::string selected, text;
    FilmStage role{FilmStage::Supervisor};
    std::size_t source{},file{},lane{},frame{},layer{};
    std::optional<media::StagePage> wanted;
};
struct VersionSession {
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
    std::map<spiderui::Id,VersionView> views;
    media::StageCatalog catalog;
    fs::path source;
    bool initialized{};
    std::future<media::StageCatalog> indexing;
    std::future<Picture> loading;
    std::future<Import> inserting;
    std::deque<Picture> cache;
    std::string error;
    std::optional<fs::path> focus_source;
    std::optional<std::pair<spiderui::Id,fs::path>> deferred;
    std::shared_ptr<void> deferred_token;
    std::size_t time_file{}, time_lane{}, time_frame{};
    std::map<spiderui::Id,std::size_t> track_scroll;
    std::uint64_t epoch{},loaded_epoch{};
    const Picture* find(media::StagePage page)const;
};
} // namespace retas::studio
