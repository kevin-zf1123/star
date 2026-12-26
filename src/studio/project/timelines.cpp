#include "cut_io.hpp"
#include "clip_archive.hpp"
#include "labels.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace retas::studio {
namespace {
using Json = nlohmann::ordered_json;
constexpr std::size_t maximum_timelines = 256;
constexpr std::size_t maximum_cells = 8'000'000;

bool valid_name(std::string_view name) {
    return name.size() <= 1024 && name.find_first_not_of(" \t\r\n") != name.npos &&
           std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; });
}
}  // namespace
namespace clip_archive {
Json write_composition(const TimelineStage& stage, bool recovery) {
    Json nodes = Json::array();
    for (auto& n : stage.nodes) {
        Json row = {{"id", n.id},         {"parent", n.parent},          {"kind", unsigned(n.kind)},
                    {"row", n.row},       {"bank", unsigned(n.bank)},    {"media", n.media},
                    {"title", n.title},   {"role", unsigned(n.role)},    {"width", n.width},
                    {"height", n.height}, {"uniform", n.motion.uniform}, {"enabled", n.enabled}};
        if (recovery && n.source)
            row["source"] = n.source;
        if (n.look != StageLook{}) {
            auto& look = row["appearance"];
            look = {{"opacity", n.look.opacity}, {"mode", unsigned(n.look.mode)}};
            if (n.look.tint)
                look["tint"] = *n.look.tint;
            if (n.look.visible)
                look["visible"] = *n.look.visible;
            for (auto [frame, value] : n.look.changes)
                look["eyes"].push_back({frame, value});
        }
        auto& channels = row["channels"] = Json::array();
        for (auto& c : n.motion.channels) {
            Json k = Json::array();
            for (auto& p : c.keys)
                k.push_back({p.frame, p.value, unsigned(p.interpolation), p.incoming, p.outgoing, p.left, p.right});
            channels.push_back({{"base", c.base}, {"keys", std::move(k)}});
        }
        nodes.push_back(std::move(row));
    }
    return nodes;
}
TimelineStage read_composition(const Json& nodes) {
    TimelineStage stage;
    if (!nodes.is_array() || nodes.size() > 16384)
        throw std::invalid_argument("stage.invalid");
    std::size_t remaining = 1'000'000;
    for (auto& r : nodes) {
        StageNode n;
        n.id = r.at("id");
        n.parent = r.at("parent");
        n.kind = StageKind(r.at("kind").get<unsigned>());
        n.row = r.at("row");
        n.bank = ScoreBank(r.at("bank").get<unsigned>());
        n.source = r.value("source", std::int64_t{});
        n.media = r.at("media");
        n.title = r.at("title").get<std::string>();
        n.role = StageRole(r.at("role").get<unsigned>());
        n.width = r.at("width");
        n.height = r.at("height");
        n.enabled = r.at("enabled");
        if (auto look = r.find("appearance"); look != r.end()) {
            n.look.opacity = look->at("opacity").get<unsigned>();
            n.look.mode = PreviewReferenceMode(look->at("mode").get<unsigned>());
            if (look->contains("tint"))
                n.look.tint = look->at("tint").get<unsigned>();
            if (look->contains("visible"))
                n.look.visible = look->at("visible").get<bool>();
            if (auto eyes = look->find("eyes"); eyes != look->end()) {
                if (!eyes->is_array() || eyes->size() > remaining)
                    throw std::invalid_argument("stage.invalid");
                remaining -= eyes->size();
                for (const auto& marker : *eyes) {
                    if (!marker.is_array() || marker.size() != 2 ||
                        !n.look.changes.emplace(marker[0].get<unsigned>(), marker[1].get<int>()).second)
                        throw std::invalid_argument("stage.invalid");
                }
            }
        }
        n.motion.uniform = r.at("uniform");
        auto& channels = r.at("channels");
        if (!channels.is_array() || channels.size() != MotionCurves::count)
            throw std::invalid_argument("stage.invalid");
        for (std::size_t i = 0; i < channels.size(); ++i) {
            auto& c = n.motion.channels[i];
            c.base = channels[i].at("base");
            const auto& keys = channels[i].at("keys");
            if (!keys.is_array() || keys.size() > remaining)
                throw std::invalid_argument("stage.invalid");
            remaining -= keys.size();
            for (auto& k : keys) {
                if (!k.is_array() || k.size() != 7)
                    throw std::invalid_argument("stage.invalid");
                c.keys.push_back({k[0].get<double>(), k[1].get<double>(), Interpolation(k[2].get<unsigned>()),
                                  k[3].get<double>(), k[4].get<double>(), k[5].get<double>(), k[6].get<double>()});
            }
        }
        stage.nodes.push_back(std::move(n));
    }
    stage.validate();
    return stage;
}
Json frames(const AnimationPaper& f) {
    return {{"base", {f.width, f.height}},
            {"drawing", {f.drawing_width, f.drawing_height}},
            {"offset", {f.offset_x, f.offset_y}},
            {"margins", f.margins},
            {"safe", f.safe},
            {"anchor", f.anchor},
            {"draw", f.drawing},
            {"action", f.action},
            {"show", f.show},
            {"showAction", f.show_action},
            {"designation", f.designation},
            {"flags", f.flags}};
}
AnimationPaper read_frames(const Json& j) {
    AnimationPaper f;
    f.width = j.at("base").at(0);
    f.height = j.at("base").at(1);
    f.drawing_width = j.at("drawing").at(0);
    f.drawing_height = j.at("drawing").at(1);
    f.offset_x = j.at("offset").at(0);
    f.offset_y = j.at("offset").at(1);
    f.margins = j.at("margins").get<std::array<double, 4>>();
    f.safe = j.at("safe").get<std::array<double, 4>>();
    f.anchor = j.at("anchor");
    f.drawing = j.at("draw");
    f.action = j.at("action");
    f.show = j.at("show");
    f.show_action = j.at("showAction");
    f.designation = j.at("designation");
    f.flags = j.at("flags");
    if (!f.valid())
        throw std::invalid_argument("animationPaper.invalid");
    return f;
}
}  // namespace clip_archive
namespace {
using clip_archive::read_composition;
using clip_archive::write_composition;
std::size_t cells(const ScoreDocument& sheet) {
    const auto& g = sheet.data().general;
    return std::size_t(g.layer_count) * g.frame_count;
}
}  // namespace

void Project::set_stage(TimelineStage stage) {
    if (!sheet())
        throw std::invalid_argument("timing.invalidPage");
    stage.validate();
    for (auto& n : stage.nodes)
        if (n.kind == StageKind::Artwork && n.row >= timeline_tracks())
            throw std::invalid_argument("stage.invalid");
    // Match the CLIP reader immediately when a track changes parents or
    // a folder is renamed. Explicit production assignments are applied by
    // the timeline on top of these name-derived categories.
    std::map<StageId, StageNode*> index;
    for (auto& n : stage.nodes)
        index[n.id] = &n;
    for (auto& n : stage.nodes) {
        auto role = stage_role(n.title);
        for (auto p = n.parent; p && role == StageRole::Other; p = index.at(p)->parent)
            role = stage_role(index.at(p)->title);
        if (role == StageRole::Other && n.kind == StageKind::Artwork) {
            if (n.role == StageRole::Draft && n.row >= sheet()->data().derived_layers.size())
                role = StageRole::Draft;
            else if (!n.source || n.role != StageRole::Other)
                role = n.bank == ScoreBank::Primary ? StageRole::Key : StageRole::Inbetween;
        }
        n.role = role;
    }
    auto& target = pages_.at(current_page_).stage;
    if (target == stage)
        return;
    // CLIP has one shared Layer tree and a separate set of curves per
    // timeline. A folder edit on sheet 1 must still be present if the user
    // switches to sheet 2 before saving.
    if (clip_file() && pages_.size() > 1) {
        auto shape = [](const StageNode& a, const StageNode& b) {
            return a.id == b.id && a.kind == b.kind && a.parent == b.parent && a.width == b.width &&
                   a.height == b.height && a.title == b.title && a.role == b.role && a.look.visible == b.look.visible &&
                   a.look.opacity == b.look.opacity && a.look.mode == b.look.mode && a.look.tint == b.look.tint;
        };
        if (!std::ranges::equal(target.nodes, stage.nodes, shape)) {
            std::map<std::size_t, TimelineStage> companions;
            for (std::size_t i = 0; i < pages_.size(); ++i)
                if (i != current_page_) {
                    const auto& prior = pages_[i].stage;
                    auto& next = companions[i];
                    for (auto& n : stage.nodes) {
                        if (n.kind == StageKind::Video)
                            continue;
                        auto old = n.group() ? prior.find(n.id) : prior.track(n.bank, n.row);
                        if (!n.group() && !old)
                            continue;
                        auto& copy = next.nodes.emplace_back(n);
                        if (old && old->kind == n.kind) {
                            copy.motion = old->motion;
                            copy.enabled = old->enabled;
                            copy.source = old->source;
                            copy.look.changes = old->look.changes;
                        } else {
                            copy.look.changes.clear();
                            for (auto& c : copy.motion.channels)
                                c.keys.clear();
                        }
                    }
                    for (auto& n : prior.nodes)
                        if (!n.group() && (n.kind == StageKind::Video || !next.track(n.bank, n.row))) {
                            auto copy = n;
                            if (copy.parent && !next.find(copy.parent))
                                copy.parent = 0;
                            if (next.find(copy.id))
                                copy.id = 0;
                            next.add(std::move(copy));
                        }
                    next.validate();
                }
            for (auto& [i, next] : companions)
                pages_[i].stage = std::move(next);
        }
    }
    target = std::move(stage);
    ++page_generation_;
    ++display_epoch_;
    ++timing_revision_;
}
double Project::timeline_rate(std::size_t index) const {
    const auto& page = pages_.at(index);
    const auto rate = page.score->data().general.fps;
    // The SXF editing grid uses whole frames per second. Retain the host
    // rate for playback and transfer until the author changes the grid rate.
    return std::lround(page.info.source_fps) == rate ? page.info.source_fps : rate;
}
int Project::timeline_frames(std::size_t index) const {
    const auto& page = pages_.at(index);
    const auto& data = page.score->data();
    const auto original = page.info.source_frames;
    // SXF has a minimum length of four. Do not extend a one-to-three frame
    // CSP shot unless a new exposure actually occupies the padding.
    if (original < 1 || original >= 4 || data.general.frame_count != 4)
        return data.general.frame_count;
    for (const auto* rows : {&data.primary_layers, &data.derived_layers})
        for (const auto& row : *rows)
            for (int i = original; i < 4; ++i)
                if (row.cells[i].marker & 1)
                    return 4;
    for (const auto& draft : timeline_drafts(index))
        if (draft.keys.lower_bound(original) != draft.keys.end())
            return 4;
    return original;
}
std::uint32_t Project::paper_color() const {
    if (!clip_paper_)
        return 0xffffff;
    unsigned rgb = 0;
    for (auto c : clip_paper_->color)
        rgb = (rgb << 8) | (c >> 24);
    return rgb;
}
bool Project::set_paper_color(std::uint32_t rgb) {
    if (rgb > 0xffffff)
        throw std::invalid_argument("paper.bad_color");
    auto page = clip_paper_.value_or(ClipPaper{});
    for (int i = 0; i < 3; ++i)
        page.color[i] = ((rgb >> (16 - i * 8)) & 255u) * 0x01010101u;
    return set_paper(std::move(page));
}
bool Project::set_paper(std::optional<ClipPaper> page) {
    if (page && page->opacity > 256)
        throw std::invalid_argument("paper.bad_color");
    if (clip_paper_ == page)
        return false;
    clip_paper_ = std::move(page);
    ++page_generation_;
    return true;
}
TimelineRevision Project::timeline_revision() const {
    TimelineRevision result{current_page_, page_generation_, {}};
    result.pages.reserve(pages_.size());
    for (const auto& page : pages_)
        result.pages.push_back(page.score->content_revision());
    return result;
}
bool Project::timelines_modified() const {
    return page_generation_ != saved_pages_ ||
           std::ranges::any_of(pages_, [](const Page& page) { return page.score->modified(); });
}
void Project::remember_timeline(ScoreBank bank, std::size_t track, std::size_t frame) {
    if (!sheet())
        return;
    pages_[current_page_].info.bank = bank;
    const auto& g = sheet()->data().general;
    sheet()->set_cursor(static_cast<int>(std::min(frame, std::size_t(g.frame_count - 1))),
                        static_cast<int>(std::min(track, std::size_t(g.layer_count - 1))));
}
void Project::select_timeline(std::size_t index) {
    if (index >= pages_.size())
        throw std::out_of_range("timing.invalidPage");
    if (current_page_ == index)
        return;
    drafts_.swap(pages_[current_page_].drafts);
    ++view_epoch_;
    current_page_ = index;
    media_.select_timeline(index);
    drafts_.swap(pages_[index].drafts);
    displays_.clear();
    ++display_epoch_;
    ++timing_revision_;
    blank_ = false;
}

void Project::add_timeline(std::string name, int frames, int fps, bool copy_exposures, ScoreBank bank) {
    if (!valid_name(name) || fps < 1 || fps > UINT16_MAX || frames < 4 || frames > score_max_frames ||
        pages_.size() >= maximum_timelines || (!sheet() && !active_ && !folder_project()) ||
        std::ranges::any_of(pages_, [&](const Page& page) { return page.info.name == name; }))
        throw std::invalid_argument("timing.invalidPage");
    // A scanned timing chart supplies no machine-readable exposures. Start
    // with the film banks, keeping the scan and layout out of the grid.
    const bool from_folder = !sheet() && folder_project();
    std::vector<Bytes> columns;
    if (from_folder) {
        std::set<std::string> seen;
        for (const auto& film : drawings_) {
            const auto& path = film.document->path;
            if (film.pinned || film.track.empty() || cut_io::reference_bank(path.parent_path()) ||
                std::ranges::find(sheet_images_, path, &SheetImage::file) != sheet_images_.end() ||
                !seen.insert(ascii_lower(film.track)).second)
                continue;
            auto title = encode_native_preference_text(film.track, encoding());
            if (title.size() <= 255)
                columns.push_back(std::move(title));
            if (columns.size() == score_max_layers)
                break;
        }
    }
    ScoreGeneral g;
    g.layer_count = sheet() ? sheet()->data().general.layer_count : std::max(1, int(columns.size()));
    g.frame_count = frames;
    g.fps = static_cast<std::uint16_t>(fps);
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    g.settings.resize(6);
    g.visibility.resize(7);
    std::size_t count = std::size_t(g.layer_count) * frames;
    for (const auto& page : pages_)
        count += cells(*page.score);
    if (count > maximum_cells)
        throw std::invalid_argument("timing.invalidPage");
    auto data = ScoreDocument::create(g).data();
    Page next{{std::move(name), 0, bank}, {}, {}};
    if (sheet()) {
        next.stage = stage();
        std::erase_if(next.stage.nodes, [](auto& n) { return n.kind == StageKind::Video; });
        for (auto& n : next.stage.nodes) {
            if (!copy_exposures)
                n.look.changes.clear();
            else
                n.look.changes.erase(n.look.changes.lower_bound(unsigned(frames)), n.look.changes.end());
        }
        for (auto& n : next.stage.nodes)
            for (auto& c : n.motion.channels) {
                if (copy_exposures)
                    std::erase_if(c.keys, [&](auto& key) { return key.frame >= frames; });
                else
                    c.keys.clear();
            }
    }
    if (sheet()) {
        const auto& previous = sheet()->data();
        data.general.scene = previous.general.scene;
        data.general.cut = previous.general.cut;
        auto transfer = [&](const auto& from, auto& to) {
            for (std::size_t i = 0; i < from.size(); ++i) {
                to[i].name = from[i].name;
                to[i].field = from[i].field;
                if (copy_exposures)
                    std::copy_n(from[i].cells.begin(), std::min(from[i].cells.size(), to[i].cells.size()),
                                to[i].cells.begin());
                else if (std::ranges::any_of(drawings_, [&](const Drawing& d) {
                             return d.stationary && d.track == decode_native_preference_text(from[i].name, encoding());
                         }))
                    to[i].cells.front() = from[i].cells.front();
            }
        };
        transfer(previous.primary_layers, data.primary_layers);
        transfer(previous.derived_layers, data.derived_layers);
        if (copy_exposures) {
            next.drafts = drafts_;
            for (auto& lane : next.drafts)
                lane.keys.erase(lane.keys.lower_bound(frames), lane.keys.end());
        }
    } else if (from_folder) {
        if (columns.empty())
            columns.push_back(ascii("A"));
        for (std::size_t i = 0; i < columns.size(); ++i)
            data.primary_layers[i].name = data.derived_layers[i].name = columns[i];
    } else {
        // Keep the existing film and its undo history when enabling animation.
        const auto& film = active();
        auto name_bytes = encode_native_preference_text(film.track.empty() ? "A" : film.track, encoding());
        auto label = encode_native_preference_text(film.number, encoding());
        if (label.empty() || label.size() > ScoreCell{}.label.size())
            label = {'1'};
        auto& row = (bank == ScoreBank::Primary ? data.primary_layers : data.derived_layers).front();
        data.primary_layers.front().name = data.derived_layers.front().name = std::move(name_bytes);
        row.cells.front().marker = 1;
        std::copy(label.begin(), label.end(), row.cells.front().label.begin());
    }
    next.score = std::make_unique<ScoreDocument>(std::move(data));
    if (options_.history_depth)
        next.score->set_history_limit(*options_.history_depth);
    const bool first = pages_.empty();
    pages_.push_back(std::move(next));
    if (first && !from_folder) {
        auto& film = *std::ranges::find(drawings_, active_, &Drawing::id);
        film.track = decode_native_preference_text(sheet()->data().primary_layers.front().name, encoding());
        const auto label = encode_native_preference_text(film.number, encoding());
        if (label.empty() || label.size() > ScoreCell{}.label.size())
            film.number = "1";
        film.bank = bank;
        if (!clip_file() && sheet_path_.empty() && !source_.empty()) {
            imported_from_ = std::move(source_);
            spider_.reset();
            source_.clear();
            root_.clear();
            film.document->path.clear();
            metadata_.path_.clear();
            metadata_.original_.clear();
        }
    }
    if (first) {
        ++timing_revision_;
        ++display_epoch_;
    } else {
        select_timeline(pages_.size() - 1);
    }
    ++page_generation_;
}

ProjectMetadata Project::delivery_metadata() const {
    ProjectMetadata out;
    out.timelines_ = timeline_archive(false, true);
    out.work_time_ms_ = work_time_ms_;
    out.color_ = metadata_.color();
    return out;
}

std::vector<std::uint8_t> Project::timeline_archive(bool recovery, bool delivery) const {
    if (!sheet())
        return {};
    Json archive = {{"version", 1}, {"current", delivery ? 0 : current_page_}, {"pages", Json::array()}};
    archive["canvasPaper"] = clip_paper_ ? clip_archive::paper(*clip_paper_) : Json(nullptr);
    if (frames_on_paper_)
        archive["animationPaper"] = clip_archive::frames(*frames_on_paper_);
    if (recovery)
        archive["changed"] = page_generation_ != saved_pages_;
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        if (delivery && i != current_page_)
            continue;
        const auto& p = pages_[i];
        Json page = {{"name", p.info.name}, {"first", p.info.first}, {"primary", p.info.bank == ScoreBank::Primary}};
        page["sourceFps"] = p.info.source_fps;
        page["sourceFrames"] = p.info.source_frames;
        // The selected score is already the standalone SXF or the session's sheetData.
        if (i != current_page_) {
            const auto bytes = encode_score(p.score->data());
            page["score"] = Json::binary({bytes.begin(), bytes.end()});
            if (recovery)
                page["dirty"] = p.score->modified();
        }
        if (delivery && !p.stage.nodes.empty()) {
            auto stage = p.stage;
            std::erase_if(stage.nodes, [&](const auto& n) {
                return n.kind == StageKind::Video ||
                       (n.kind == StageKind::Artwork && n.row >= layers(p.score->data(), n.bank).size());
            });
            page["composition"] = write_composition(stage, false);
        } else if (!p.stage.nodes.empty())
            page["composition"] = write_composition(p.stage, recovery);
        archive["pages"].push_back(std::move(page));
    }
    return Json::to_msgpack(archive);
}
void Project::restore_timelines(std::span<const std::uint8_t> bytes, bool recovery) {
    if (bytes.empty() || !sheet())
        return;
    const auto archive = Json::from_msgpack(bytes.begin(), bytes.end());
    const auto& list = archive.at("pages");
    const auto selected = archive.at("current").get<std::size_t>();
    if (archive.at("version") != 1 || !list.is_array() || list.size() > maximum_timelines || selected >= list.size())
        throw std::invalid_argument("timing.invalidPage");
    std::vector<Page> restored;
    std::size_t count = cells(*sheet());
    for (const auto& row : list) {
        Page page;
        page.info.name = row.at("name").get<std::string>();
        page.info.first = row.at("first").get<int>();
        page.info.bank = row.at("primary").get<bool>() ? ScoreBank::Primary : ScoreBank::Derived;
        page.info.source_fps = row.value("sourceFps", 0.);
        page.info.source_frames = row.value("sourceFrames", 0);
        if (!valid_name(page.info.name) || !std::isfinite(page.info.source_fps) || page.info.source_fps < 0 ||
            page.info.source_fps > UINT16_MAX || page.info.source_frames < 0 ||
            page.info.source_frames > score_max_frames)
            throw std::invalid_argument("timing.invalidPage");
        if (restored.size() != selected) {
            page.score = std::make_unique<ScoreDocument>(decode_score(row.at("score").get_binary()));
            count += cells(*page.score);
            if (count > maximum_cells)
                throw std::invalid_argument("timing.invalidPage");
            if (options_.history_depth)
                page.score->set_history_limit(*options_.history_depth);
            if (recovery && row.value("dirty", false))
                page.score->mark_recovered();
        }
        if (auto it = row.find("composition"); it != row.end())
            page.stage = read_composition(*it);
        restored.push_back(std::move(page));
    }
    if (auto it = archive.find("animationPaper"); it != archive.end())
        frames_on_paper_ = clip_archive::read_frames(*it);
    if (auto it = archive.find("canvasPaper"); it != archive.end()) {
        if (it->is_null())
            clip_paper_.reset();
        else
            clip_paper_ = clip_archive::read_paper(*it);
    }
    restored[selected].score = std::move(pages_[current_page_].score);
    pages_ = std::move(restored);
    current_page_ = selected;
    media_.select_timeline(selected);
    page_generation_ = recovery && archive.value("changed", false) ? 1 : 0;
    saved_pages_ = 0;
}
void Project::accept_timelines(const TimelineRevision& saved, const fs::path& path) {
    if (saved.pages.size() > pages_.size())
        throw std::logic_error("timing.invalidPage");
    for (std::size_t i = 0; i < saved.pages.size(); ++i) {
        if (i == saved.current && !path.empty())
            pages_[i].score->accept_saved_copy(saved.pages[i], path);
        else
            pages_[i].score->accept_embedded_copy(saved.pages[i]);
    }
    saved_pages_ = saved.structure;
}
}  // namespace retas::studio
