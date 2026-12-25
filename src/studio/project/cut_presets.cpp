#include "cut_presets.hpp"
#include "clip_archive.hpp"
#include "cut_io.hpp"
#include "labels.hpp"
#include "../media/clip.hpp"
#include "../../io/cel/layer_style.hpp"
#include "../../document/layer_groups.hpp"
#include "retas/brush/archive.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "retas/retas_resources.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace retas::studio::cut_presets {
namespace {
using exchange::Json;
constexpr std::size_t max_file = 512u * 1024 * 1024;
constexpr std::size_t max_header = 4u * 1024 * 1024;
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("cutPreset.invalid");
}
unsigned artwork_count(const TimelineStage& stage) {
    return unsigned(std::ranges::count(stage.nodes, StageKind::Artwork, &StageNode::kind));
}
void validate(const CutSpec& spec) {
    check(spec.width > 0 && spec.width <= 20000 && spec.height > 0 && spec.height <= 20000 && spec.dpi > 0 &&
          spec.dpi <= 12000 && spec.frames >= 4 && spec.frames <= score_max_frames && spec.fps && spec.tracks >= 1 &&
          spec.tracks <= score_max_layers && spec.drawings >= 0 && spec.hold >= 1 &&
          std::int64_t(spec.drawings - 1) * spec.hold < spec.frames &&
          std::uint64_t(spec.tracks) * spec.frames <= 8000000 && spec.structure);
    const auto& structure = *spec.structure;
    structure.stage.validate();
    const auto* first = structure.stage.find(structure.drawing);
    check(first && first->kind == StageKind::Artwork && !structure.fixed.contains(first->id) &&
          artwork_count(structure.stage) == unsigned(spec.tracks));
    for (const auto& node : structure.stage.nodes)
        check(node.kind != StageKind::Video &&
              (node.group() || (node.bank == ScoreBank::Derived && node.row < std::size_t(spec.tracks))) &&
              !node.title.empty() && folders::valid_name(node.title));
    if (spec.frames_on_paper)
        check(spec.frames_on_paper->valid() && std::lround(spec.frames_on_paper->paper_width()) == spec.width &&
              std::lround(spec.frames_on_paper->paper_height()) == spec.height);
    for (const auto& [id, data] : structure.fixed) {
        const auto* row = structure.stage.find(id);
        check(row && row->kind == StageKind::Artwork && !data.layers.empty() && !data.unrestored_external_content);
        if (data.base.width() != spec.width || data.base.height() != spec.height || data.base.dpi != spec.dpi)
            throw std::invalid_argument("cutPreset.paperMismatch");
    }
    validate_profile(spec.paper.profile);
}
std::string name_for(std::size_t i) {
    std::string out;
    for (++i; i; i = (i - 1) / 26)
        out.insert(out.begin(), char('A' + (i - 1) % 26));
    return out;
}
bool paper_hold(const ImportedTrack& track, const std::vector<std::string>& frames) {
    if (track.films.size() != 1 || frames.empty() || frames.front().empty() ||
        !std::ranges::all_of(frames, [&](const auto& frame) { return frame == track.films.front().name; }))
        return false;
    if (track.stationary)
        return true;
    // A cel held for the entire cut may be original animation. Reuse it
    // only when it is a solid sheet, never just because it is held.
    const auto& d = track.films.front().drawing;
    if (d.layers.size() != 1 || d.layers.front().planes.size() != 1 || d.layers.front().appearance.mask)
        return false;
    const auto& plane = d.layers.front().planes.front();
    if (!plane.raster || !plane.raster->can_edit())
        return false;
    const auto& pixels = *plane.raster;
    auto color = pixels.pixel(0, 0);
    if (!color.a || pixels.width != d.base.width() || pixels.height != d.base.height())
        return false;
    for (int y = 0; y < pixels.height; ++y)
        for (int x = 0; x < pixels.width;)
            if (pixels.depth == 32) {
                auto span = pixels.read_row8(x, y);
                for (int j = 0; j < span.count; ++j)
                    if (span.at(j) != color)
                        return false;
                x += span.count;
            } else if (pixels.pixel(x++, y) != color)
                return false;
    return true;
}
}  // namespace
CutStructure standard(unsigned tracks) {
    check(tracks && tracks <= score_max_layers);
    CutStructure result;
    result.paper.emplace();
    for (unsigned i = 0; i < tracks; ++i) {
        StageNode n;
        n.row = i;
        n.title = name_for(i);
        const auto id = result.stage.add(std::move(n));
        if (!i)
            result.drawing = id;
    }
    return result;
}
void normalize(CutStructure& structure) {
    std::size_t row = 0;
    StageId candidate{};
    bool found = false;
    for (auto& n : structure.stage.nodes) {
        n.source = 0;
        if (n.kind != StageKind::Artwork)
            continue;
        n.bank = ScoreBank::Derived;
        n.row = row++;
        if (structure.fixed.contains(n.id))
            continue;
        if (!candidate)
            candidate = n.id;
        found |= structure.drawing == n.id;
    }
    if (!found)
        structure.drawing = candidate;
    std::erase_if(structure.fixed, [&](const auto& p) { return !structure.stage.find(p.first); });
    check(row <= score_max_layers);
    structure.stage.validate();
}
Preset from_clip(const fs::path& path, NativePreferenceEncoding encoding) {
    BaseInfo canvas;
    auto imported = media::read_clip_template(path, encoding, canvas);
    if (!imported || imported->timelines.empty() || imported->selected >= imported->timelines.size())
        throw std::invalid_argument("cutPreset.needTimeline");
    auto& book = *imported;
    const auto& page = book.timelines.at(book.selected);
    check(!book.tracks.empty() && !page.columns.empty());
    Preset result;
    result.title = utf8(path.stem());
    result.format = 3;
    auto& spec = result.spec;
    spec.frames = std::max(4, int(page.columns.front().size()));
    spec.fps = std::uint16_t(std::clamp(std::round(page.fps), 1., double(UINT16_MAX)));
    spec.frames_on_paper = book.frames_on_paper;
    spec.paper.profile = book.color;
    spec.paper.expression = book.expression;
    auto structure = std::make_shared<CutStructure>();
    structure->stage = page.stage;
    structure->paper = book.paper;
    std::erase_if(structure->stage.nodes, [](const auto& n) { return n.kind == StageKind::Video; });
    spec.width = canvas.width();
    spec.height = canvas.height();
    spec.dpi = canvas.dpi;
    StageId visible{};
    for (auto& n : structure->stage.nodes) {
        for (auto& channel : n.motion.channels) {
            if (!channel.keys.empty())
                channel.base = channel.at(0);
            channel.keys.clear();
        }
        n.look.changes.clear();
        if (n.kind != StageKind::Artwork)
            continue;
        auto& track = book.tracks.at(n.row);
        if (!track.visible)
            n.look.visible = false;
        if (paper_hold(track, page.columns.at(n.row))) {
            structure->fixed.emplace(n.id, std::move(track.films.front().drawing));
            continue;
        }
        if (int(n.row) == page.track)
            structure->drawing = n.id;
        if (track.visible && !visible)
            visible = n.id;
    }
    if (!structure->drawing)
        structure->drawing = visible;
    normalize(*structure);
    if (!structure->drawing) {
        StageNode row;
        row.title = "A";
        row.row = artwork_count(structure->stage);
        structure->drawing = structure->stage.add(row);
    }
    spec.tracks = int(artwork_count(structure->stage));
    spec.structure = std::move(structure);
    validate(spec);
    return result;
}

ImportedAnimation instantiate(const CutSpec& spec) {
    validate(spec);
    const auto& structure = *spec.structure;
    ImportedAnimation book;
    book.name = spec.name;
    book.color = spec.paper.profile;
    book.expression = spec.paper.expression;
    book.paper = structure.paper;
    book.frames_on_paper = spec.frames_on_paper;
    auto& timeline = book.timelines.emplace_back();
    timeline.name = spec.name;
    timeline.fps = spec.fps;
    timeline.stage = structure.stage;
    timeline.columns.resize(spec.tracks, std::vector<std::string>(spec.frames));
    if (!spec.drawings && structure.fixed.empty())
        book.empty_canvas = make_document(spec.width, spec.height, 32, spec.dpi).base;
    book.tracks.resize(spec.tracks);
    for (auto& n : timeline.stage.nodes) {
        n.source = 0;
        if (n.kind != StageKind::Artwork)
            continue;
        auto& track = book.tracks.at(n.row);
        auto& exposures = timeline.columns.at(n.row);
        track.name = n.title;
        track.visible = n.look.visible.value_or(true);
        if (auto it = structure.fixed.find(n.id); it != structure.fixed.end()) {
            track.stationary = true;
            track.films.push_back({"1", it->second});
            std::ranges::fill(exposures, "1");
        } else if (n.id == structure.drawing) {
            timeline.track = int(n.row);
            track.visible = true;
            n.look.visible.reset();
            for (int i = 0; i < spec.drawings; ++i) {
                auto blank = make_document(spec.width, spec.height, 32, spec.dpi);
                if (spec.vector) {
                    blank.dga = true;
                    blank.layers = {make_stylos_vector_drawing_layer(blank.base, default_application_preferences())};
                }
                track.films.push_back({std::to_string(i + 1), std::move(blank), i == 0});
            }
            if (spec.drawings)
                for (int f = 0; f < spec.frames; ++f)
                    exposures[f] = std::to_string(1 + std::min(f / spec.hold, spec.drawings - 1));
        }
    }
    return book;
}
Bytes encode(const Preset& preset) {
    const auto& s = preset.spec;
    validate(s);
    check(!preset.title.empty() && folders::valid_name(preset.title) && preset.format <= 3);
    const auto& t = *s.structure;
    Json meta = {{"name", preset.title},
                 {"format", preset.format},
                 {"width", s.width},
                 {"height", s.height},
                 {"dpi", s.dpi},
                 {"fps", s.fps},
                 {"frames", s.frames},
                 {"drawings", s.drawings},
                 {"hold", s.hold},
                 {"primary", s.bank == ScoreBank::Primary},
                 {"vector", s.vector},
                 {"target", t.drawing},
                 {"expression", unsigned(s.paper.expression)},
                 {"stage", clip_archive::write_composition(t.stage, false)}};
    if (t.paper)
        meta["paper"] = clip_archive::paper(*t.paper);
    if (s.frames_on_paper)
        meta["framesOnPaper"] = clip_archive::frames(*s.frames_on_paper);
    const auto json = meta.dump();
    check(json.size() <= max_header);
    Writer w;
    w.raw(ascii("STARCUT1"));
    w.section(ascii(json));
    w.section(s.paper.profile.working);
    w.u32(unsigned(t.fixed.size()));
    for (const auto& [id, d] : t.fixed) {
        w.u64(id);
        w.section(encode_cel(d, SavePolicy::LegacyCanonical, false));
        w.section(encode_appearance(d));
        w.section(brush::encode_ink(d));
        check(w.data.size() <= max_file);
    }
    return std::move(w.data);
}
Preset decode(std::span<const std::uint8_t> bytes) {
    check(bytes.size() <= max_file);
    Reader reader(bytes);
    check(reader.bytes(8) == ascii("STARCUT1"));
    auto header = reader.section();
    check(header.remaining() <= max_header);
    auto raw = header.take(header.remaining());
    auto meta = exchange::parse({reinterpret_cast<const char*>(raw.data()), raw.size()});
    Preset result;
    auto& s = result.spec;
    result.title = meta.at("name").get<std::string>();
    result.format = meta.at("format").get<unsigned>();
    check(result.format <= 3 && !result.title.empty() && folders::valid_name(result.title));
    s.width = meta.at("width");
    s.height = meta.at("height");
    s.dpi = meta.at("dpi");
    const auto fps = meta.at("fps").get<unsigned>();
    check(fps <= UINT16_MAX);
    s.fps = std::uint16_t(fps);
    s.frames = meta.at("frames");
    s.drawings = meta.at("drawings");
    s.hold = meta.at("hold");
    s.bank = meta.at("primary").get<bool>() ? ScoreBank::Primary : ScoreBank::Derived;
    s.vector = meta.at("vector");
    const auto expression = meta.at("expression").get<unsigned>();
    check(expression <= unsigned(ExpressionColor::Monochrome));
    s.paper.expression = ExpressionColor(expression);
    auto t = std::make_shared<CutStructure>();
    t->drawing = meta.at("target");
    t->stage = clip_archive::read_composition(meta.at("stage"));
    s.tracks = int(artwork_count(t->stage));
    if (auto at = meta.find("paper"); at != meta.end())
        t->paper = clip_archive::read_paper(*at);
    if (auto at = meta.find("framesOnPaper"); at != meta.end())
        s.frames_on_paper = clip_archive::read_frames(*at);
    auto icc = reader.section();
    auto profile = icc.take(icc.remaining());
    s.paper.profile.working.assign(profile.begin(), profile.end());
    const auto count = reader.u32();
    check(count <= unsigned(s.tracks));
    for (unsigned i = 0; i < count; ++i) {
        const auto id = reader.u64();
        check(t->stage.find(id) && !t->fixed.contains(id));
        auto part = reader.section();
        auto d = decode_cel(part.take(part.remaining()));
        auto style = reader.section();
        if (style.remaining())
            apply_appearance(d, style.take(style.remaining()));
        auto ink = reader.section();
        if (ink.remaining())
            check(brush::attach_ink(d, ink.take(ink.remaining())));
        t->fixed.emplace(id, std::move(d));
    }
    check(!reader.remaining());
    s.structure = std::move(t);
    validate(s);
    return result;
}
Preset read(const fs::path& file) {
    check(fs::is_regular_file(file) && fs::file_size(file) <= max_file);
    return decode(read_file(file));
}
void write(const fs::path& file, const Preset& preset) {
    auto saved = encode(preset);
    write_file_atomic(file, saved);
}
fs::path location(const fs::path& settings, std::string_view name) {
    check(!settings.empty() && name.size() <= 200);
    return settings.parent_path() / "Cut Presets" / (cut_io::component(name) += ".starcut");
}
std::vector<fs::path> list(const fs::path& settings) {
    std::vector<fs::path> result;
    if (settings.empty())
        return result;
    std::error_code error;
    const auto dir = settings.parent_path() / "Cut Presets";
    for (auto it = fs::directory_iterator(dir, error); !error && it != fs::directory_iterator{}; it.increment(error)) {
        std::error_code status;
        if (fs::is_regular_file(it->symlink_status(status)) && ascii_lower(utf8(it->path().extension())) == ".starcut")
            result.push_back(it->path());
    }
    std::ranges::sort(result);
    return result;
}
}  // namespace retas::studio::cut_presets
