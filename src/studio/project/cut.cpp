#include "cut_io.hpp"
#include "cut_presets.hpp"
#include "package.hpp"
#include "labels.hpp"
#include "../media/image_types.hpp"
#include "retas/score_workflow.hpp"
#include "retas/layer_plane.hpp"
#include "retas/capacity.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace retas::studio {
namespace {
void append_paper(DocumentData& data, unsigned color) {
    if (std::uint64_t(data.base.width()) * data.base.height() > capacity::section / 4)
        throw std::invalid_argument("Invalid paper size");
    LayerCreateOptions options;
    options.name = ascii("Paper");
    auto base = make_layer(data.base, options);
    base.common.flags[0] = 1;
    base.common.flags[2] = 0;
    auto& plane = base.planes.front();
    auto& image = *plane.raster;
    // A plain native paper is a locked bottom layer. All uniform tiles
    // can share their immutable bytes until a user unlocks and paints it.
    auto block = std::make_shared<Bytes>(image.tile_bytes());
    for (std::size_t i = 0; i < block->size(); i += 4) {
        (*block)[i] = std::uint8_t(color);
        (*block)[i + 1] = std::uint8_t(color >> 8);
        (*block)[i + 2] = std::uint8_t(color >> 16);
        (*block)[i + 3] = 255;
    }
    for (int y = 0; y < image.height; y += Raster::tile_side)
        for (int x = 0; x < image.width; x += Raster::tile_side)
            image.tiles.emplace(TileCoord{x / Raster::tile_side, y / Raster::tile_side}, block);
    plane.pixels_changed = true;
    data.layers.insert(data.layers.begin(), std::move(base));
    ++data.current_layer;
    for (auto& group : data.groups)
        ++group.gap;
}
std::string wire(std::string_view text, NativePreferenceEncoding encoding) {
    auto b = encode_native_preference_text(text, encoding);
    return std::string(b.begin(), b.end());
}
ScoreNumber score_part(std::string_view text) {
    if (text.empty() || text == "0")
        return {};
    auto n = score_cut_number(ascii(text));
    if (n == ScoreNumber{})
        throw std::invalid_argument("Expected scene/cut 1..9999 with an optional letter suffix");
    return n;
}
std::string portable(const fs::path& name) {
    auto s = name.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
}  // namespace
bool cut_io::project_archive(const fs::path& path) {
    const auto ext = ascii_lower(utf8(path.extension()));
    return ext == ".star" || ext == ".zip";
}
fs::path cut_io::catalog_file(const fs::path& directory) {
    // The reader accepts mixed-case CF06 names. Reuse the actual spelling
    // even on a case-insensitive volume, since a ZIP preserves that spelling.
    fs::path existing;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (ascii_lower(utf8(entry.path().filename())) != "cfinfo.cf6")
            continue;
        if (!existing.empty() || !fs::is_regular_file(entry.symlink_status()))
            throw std::runtime_error("files.catalog_conflict");
        existing = entry.path();
    }
    return existing.empty() ? directory / "cfinfo.cf6" : existing;
}
fs::path cut_io::component(std::string_view name) {
    if (name.empty() || name.front() == '.' || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("<>:\"/\\|?*") != name.npos ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Invalid cut, track or drawing name");
    auto stem = ascii_lower(std::string(name.substr(0, name.find('.'))));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 && stem[3] >= '1' && stem[3] <= '9'))
        throw std::invalid_argument("Reserved filename");
    return path_of(name);
}
bool cut_io::dot_artwork(std::string_view name) {
    // RETAS catalogs can use .bg.jpg and .lo.jpg as real picture names.
    // Never opt a directory, AppleDouble metadata or a staging path into this rule.
    return name.size() > 2 && name.front() == '.' && name[1] != '.' && name[1] != '_' && !name.starts_with(".star-") &&
           name.find_first_of("/\\") == name.npos && media::image_extension(path_of(name));
}
fs::path cut_io::artwork_name(std::string_view name) {
    if (!dot_artwork(name))
        return component(name);
    component(name.substr(1));
    return path_of(name);
}
fs::path cut_io::folder(ScoreBank bank, std::string_view track) {
    return fs::path(bank == ScoreBank::Primary ? "Key Animation" : "Inbetween") / component(track);
}
CelFolderEntry cut_io::registered(std::string_view name, std::string_view label, std::int32_t position,
                                  NativePreferenceEncoding enc) {
    return {wire(name, enc), wire(label, enc), position};
}
Project Project::from_animation(ImportedAnimation book, OpenOptions options) {
    auto legal = [&](std::string_view name, bool short_id) {
        if (name.empty() || name.starts_with("SYMBOL_"))
            return false;
        try {
            cut_io::component(name);
            auto wire = encode_native_preference_text(name, options.encoding);
            return !short_id || wire.size() <= ScoreCell{}.label.size();
        } catch (const std::invalid_argument&) {
            return false;
        } catch (const std::runtime_error&) {
            return false;
        }
    };
    Project p;
    p.options_ = options;
    p.imported_from_ = std::move(book.source);
    p.cut_name_ = legal(book.name, false) ? book.name : utf8(p.imported_from_.stem());
    validate_profile(book.color);
    p.metadata_.color_ = std::move(book.color);
    p.expression_ = book.expression;
    p.clip_paper_ = std::move(book.paper);
    p.work_time_ms_ = std::max<std::int64_t>(0, book.work_time_ms);
    p.frames_on_paper_ = std::move(book.frames_on_paper);
    std::map<std::string, DrawingId> light_ids;
    auto loose = [&] {
        for (auto& item : book.loose) {
            auto& film = item.film;
            const auto extension = film.drawing.dga ? ".dga" : ".cel";
            p.append(std::move(film.drawing), {}, film.name + extension);
            auto& d = p.drawings_.back();
            d.loose_parent = item.parent;
            d.clip_name = d.number = film.name;
            d.document->mark_recovered();
            if (!film.light_key.empty())
                light_ids.emplace(film.light_key, d.id);
        }
    };
    if (book.still) {
        const auto file = p.cut_name_ + (book.still->dga ? ".dga" : ".cel");
        p.append(std::move(*book.still), {}, file);
        auto& item = p.drawings_.front();
        item.track = "A";
        item.number = "1";
        item.position = 1;
        item.document->mark_recovered();
        light_ids.emplace("film/still", item.id);
        loose();
        if (book.light_table) {
            p.restore_light(*book.light_table, std::move(light_ids));
            p.stored_light_ = p.light_version();
        }
        return p;
    }
    if (book.tracks.empty() || book.tracks.size() > score_max_layers)
        throw std::invalid_argument("reference.clip_timing");
    if (book.timelines.empty()) {
        auto& page = book.timelines.emplace_back();
        page.name = book.name.empty() ? "1" : book.name;
        page.fps = book.fps;
        page.track = book.track;
        page.current = book.current;
        for (auto& track : book.tracks)
            page.columns.push_back(std::move(track.sequence));
    }
    if (book.selected >= book.timelines.size() || book.timelines.size() > 256)
        throw std::invalid_argument("reference.clip_timing");
    std::vector<ScoreData> scores;
    std::size_t total = 0;
    for (const auto& page : book.timelines) {
        if (page.columns.size() != book.tracks.size() || !std::isfinite(page.fps) || page.fps < 1 ||
            page.fps > UINT16_MAX || page.columns.front().empty() || page.columns.front().size() > score_max_frames)
            throw std::invalid_argument("reference.clip_timing");
        ScoreGeneral g;
        g.layer_count = int(book.tracks.size());
        g.frame_count = std::max(4, int(page.columns.front().size()));
        total += std::size_t(g.frame_count) * book.tracks.size();
        if (total > 8'000'000)
            throw std::invalid_argument("reference.clip_timing");
        g.fps = std::uint16_t(std::lround(page.fps));
        g.frame_display = 8;
        g.scene = score_cut_number(ascii(std::to_string(page.scene)));
        g.cut = score_cut_number(ascii(std::to_string(page.cut)));
        g.guide_line = static_cast<std::uint16_t>(page.guide);
        g.page = 144;
        g.settings.resize(6);
        g.visibility.resize(7);
        scores.push_back(ScoreDocument::create(g).data());
        auto& general = scores.back().general;
        general.current_layer = std::clamp(page.track, 0, g.layer_count - 1);
        general.current_frame = std::clamp(page.current, 0, g.frame_count - 1);
    }
    std::set<std::string> assigned;
    DrawingId selected_film{};
    std::map<std::string, std::size_t> preferred;
    for (std::size_t i = 0; i < book.tracks.size(); ++i) {
        const auto& track = book.tracks[i];
        auto [it, fresh] = preferred.emplace(ascii_lower(track.name), i);
        if (!fresh && track.visible && !book.tracks[it->second].visible)
            it->second = i;
    }
    for (std::size_t index = 0; index < book.tracks.size(); ++index) {
        auto& track = book.tracks[index];
        auto name = track.name;
        if (!legal(name, false) || preferred.at(ascii_lower(name)) != index ||
            !assigned.insert(ascii_lower(name)).second)
            for (std::size_t n = index + 1;; ++n) {
                name = "T" + std::to_string(n);
                if (!preferred.contains(ascii_lower(name)) && assigned.insert(ascii_lower(name)).second)
                    break;
            }
        std::map<std::string, std::string> mapped;
        std::set<std::string> reserved;
        for (auto& film : track.films)
            if (legal(film.name, true))
                reserved.insert(ascii_lower(film.name));
        for (const auto& page : book.timelines)
            for (const auto& label : page.columns[index])
                if (legal(label, true))
                    reserved.insert(ascii_lower(label));
        unsigned next = 1;
        auto alias = [&](const std::string& value) -> std::string {
            if (auto it = mapped.find(value); it != mapped.end())
                return it->second;
            auto label = value;
            if (!legal(value, true)) {
                while (!reserved.insert(std::to_string(next)).second)
                    ++next;
                label = std::to_string(next++);
                if (!legal(label, true))
                    throw std::invalid_argument("reference.clip_timing");
            }
            return mapped.emplace(value, label).first->second;
        };
        std::set<std::string> names;
        int position = 0;
        for (auto& item : track.films) {
            auto label = alias(item.name);
            if (!names.insert(ascii_lower(label)).second)
                throw std::invalid_argument("reference.duplicate_cel");
            auto stem = ascii_lower(label).starts_with(ascii_lower(name)) ? label : name + label;
            auto file = stem + (item.drawing.dga ? ".dga" : ".cel");
            cut_io::component(file);
            p.append(std::move(item.drawing), {}, std::move(file));
            auto& drawing = p.drawings_.back();
            drawing.track = name;
            drawing.bank = ScoreBank::Derived;
            drawing.number = label;
            drawing.stationary = track.stationary;
            if (label != item.name)
                drawing.clip_name = item.name;
            if (track.name != name)
                drawing.clip_track = track.name;
            drawing.position = ++position;
            if (!item.light_key.empty())
                light_ids.emplace(item.light_key, drawing.id);
            drawing.document->mark_recovered();
            if (int(index) == scores.at(book.selected).general.current_layer && (!selected_film || item.current))
                selected_film = drawing.id;
            if (item.current)
                p.active_ = drawing.id;
        }
        for (std::size_t k = 0; k < scores.size(); ++k) {
            const auto& sequence = book.timelines[k].columns[index];
            if (sequence.size() != book.timelines[k].columns.front().size())
                throw std::invalid_argument("reference.clip_timing");
            auto& row = scores[k].derived_layers[index];
            scores[k].primary_layers[index].name = row.name = encode_native_preference_text(name, p.encoding());
            row.field = track.visible ? 1 : 0;
            for (std::size_t f = 0; f < sequence.size(); ++f) {
                const auto& cel = sequence[f];
                if (f && cel == sequence[f - 1])
                    continue;
                auto& cell = row.cells[f];
                if (cel.empty()) {
                    cell.marker = 8;
                    continue;
                }
                const auto wire = encode_native_preference_text(alias(cel), p.encoding());
                if (wire.empty() || wire.size() > cell.label.size())
                    throw std::invalid_argument("reference.clip_timing");
                cell.marker = 1;
                std::copy(wire.begin(), wire.end(), cell.label.begin());
            }
            if (sequence.size() < row.cells.size())
                row.cells[sequence.size()].marker = 8;
        }
    }
    loose();
    if (p.drawings_.empty()) {
        if (!book.empty_canvas)
            throw std::invalid_argument("reference.unsupported");
        p.empty_canvas_ = std::move(book.empty_canvas);
    }
    for (std::size_t i = 0; i < scores.size(); ++i) {
        const auto& src = book.timelines[i];
        auto score = std::make_unique<ScoreDocument>(std::move(scores[i]));
        if (options.history_depth)
            score->set_history_limit(*options.history_depth);
        TimelineInfo info{src.name, src.first, ScoreBank::Derived, src.fps, int(src.columns.front().size())};
        src.stage.validate();
        p.pages_.push_back({std::move(info), std::move(score), {}, src.stage});
    }
    p.current_page_ = book.selected;
    p.media_ = MediaTimeline::imported(std::move(book.media), book.selected, book.incomplete_media);
    const auto& current = p.sheet()->data().general;
    // The filmstrip still needs a drawing from this lane when its current
    // exposure is blank. seek() keeps that drawing off the canvas.
    if (selected_film)
        p.active_ = selected_film;
    p.seek(ScoreBank::Derived, current.current_layer, current.current_frame);
    if (book.light_table) {
        p.restore_light(*book.light_table, std::move(light_ids));
        p.stored_light_ = p.light_version();
    }
    return p;
}
Project Project::create_single(const CutSpec& spec, OpenOptions options) {
    if (!std::isfinite(spec.dpi) || spec.dpi <= 0 || spec.width < 1 || spec.height < 1)
        throw std::invalid_argument("Invalid paper size");
    Project out;
    out.options_ = options;
    auto name = cut_io::component(spec.name);
    const auto extension = ascii_lower(utf8(name.extension()));
    if (extension == ".dga" || extension == ".cel" || extension == ".clip" || extension == ".spider")
        name.replace_extension();
    out.cut_name_ = utf8(name);
    auto data = make_document(spec.width, spec.height, 32, spec.dpi);
    if (spec.paper.dimensions) {
        const auto& size = *spec.paper.dimensions;
        for (const auto offset : {0, 4, 14}) {
            data.base.lengths[offset] = size[0];
            data.base.lengths[offset + 1] = size[1];
        }
        if (data.base.width() != spec.width || data.base.height() != spec.height)
            throw std::invalid_argument("Invalid paper size");
    }
    validate_profile(spec.paper.profile);
    out.metadata_.color_ = spec.paper.profile;
    out.expression_ = spec.paper.expression;
    if (auto rgb = spec.paper.rgb) {
        for (int i = 0; i < 3; ++i)
            out.clip_paper_->color[i] = ((*rgb >> (16 - 8 * i)) & 255u) * 0x01010101u;
    } else
        out.clip_paper_.reset();
    if (spec.vector) {
        data.dga = true;
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    }
    if (spec.paper.layers != PaperTemplate::Blank) {
        const auto preferences = default_application_preferences();
        auto layer = [&](std::string_view label, std::uint64_t ink, bool draft = false) {
            auto item = spec.vector ? make_stylos_vector_drawing_layer(data.base, preferences)
                                    : make_layer(data.base, LayerCreateOptions{});
            item.common.name = ascii(label);
            item.common.flags[2] = 0;
            item.appearance.draft = draft;
            if (draft)
                item.common.opacity = 40;
            if (spec.vector && spec.paper.layers == PaperTemplate::AnimationLines) {
                const auto family = ink == 0xffff000000000000ull ? 0x21210001u : 0x21220001u;
                item.planes.clear();
                item.planes.push_back(make_plane(item, family, item.common.name, ink));
                item.planes.front().common.flags[2] = 1;
                item.planes.front().common.flags[4] = 1;
                item.current_plane = 0;
            }
            data.layers.push_back(std::move(item));
        };
        data.layers.clear();
        if (spec.paper.layers == PaperTemplate::SketchAndInk) {
            layer("Sketch", 0xffff000000000000ull, true);
            layer("Ink", 0xffff000000000000ull);
        } else {
            layer("Purple", 0xffffffff0000ffffull);
            layer("Blue", 0xffffffff00000000ull);
            layer("Green", 0xffff0000ffff0000ull);
            layer("Red", 0xffff00000000ffffull);
            layer("Black", 0xffff000000000000ull);
        }
        data.current_layer = int(data.layers.size()) - 1;
        data.layers.back().common.flags[2] = 1;
    }
    if (spec.paper.separate_layer && spec.paper.rgb) {
        append_paper(data, *spec.paper.rgb);
        out.clip_paper_.reset();
    }
    out.append(std::move(data), {}, out.cut_name_ + (spec.vector ? ".dga" : ".cel"));
    auto& drawing = out.drawings_.back();
    drawing.track = "A";
    drawing.number = "1";
    drawing.position = 1;
    return out;
}
Project Project::picture(DocumentData image, std::string title, bool paper, OpenOptions options) {
    if (image.layers.empty() || image.base.width() <= 0 || image.base.height() <= 0 || !image.active_plane())
        throw std::invalid_argument("reference.invalid");
    Project out;
    out.options_ = options;
    out.cut_name_ = title.empty() ? "Image" : std::move(title);
    out.expression_ = ExpressionColor::Color;
    out.clip_paper_.reset();
    image.original.reset();
    image.encoded_reference.reset();
    image.dga = false;
    if (paper) {
        append_paper(image, 0xffffff);
    }
    out.append(std::move(image), {}, out.cut_name_ + ".cel");
    auto& drawing = out.drawings_.back();
    drawing.track = "A";
    drawing.number = "1";
    drawing.position = 1;
    return out;
}
void Project::detach_import(std::shared_ptr<void> lease) {
    imported_from_.clear();
    member_package_.reset();
    psd_bytes_.reset();
    if (spider_file()) {
        import_lease_ = std::move(lease);
        source_.clear();
    } else if (clip_file()) {
        // The provider or the parent ZIP owns this URL. Keep it alive for
        // linked media, but never advertise a temporary file as a save target.
        import_lease_ = std::move(lease);
        source_.clear();
        clip_copy_required_ = true;
    } else if (!sheet()) {
        for (auto& item : drawings_)
            item.document->path.clear();
        source_.clear();
        root_.clear();
    }
}
Project Project::create_cut(const CutSpec& spec, OpenOptions options) {
    cut_io::component(spec.name);
    if (spec.drawings < 0 || spec.hold < 1 || std::int64_t(spec.drawings - 1) * spec.hold >= spec.frames ||
        !std::isfinite(spec.dpi) || spec.dpi <= 0 || spec.width < 1 || spec.height < 1)
        throw std::invalid_argument("Check paper size and fit all drawing starts inside the cut");
    if (spec.structure) {
        auto out = from_animation(cut_presets::instantiate(spec), options);
        auto& page = out.pages_.front();
        auto score = page.score->data();
        score.general.scene = score_part(spec.scene);
        score.general.cut = score_part(spec.cut);
        if (spec.bank == ScoreBank::Primary) {
            score.primary_layers.swap(score.derived_layers);
            for (auto& d : out.drawings_)
                d.bank = ScoreBank::Primary;
            for (auto& node : page.stage.nodes)
                if (node.kind == StageKind::Artwork)
                    node.bank = ScoreBank::Primary;
            page.info.bank = ScoreBank::Primary;
        }
        page.score = std::make_unique<ScoreDocument>(std::move(score));
        if (options.history_depth)
            page.score->set_history_limit(*options.history_depth);
        out.seek(spec.bank, std::size_t(page.score->data().general.current_layer), 0);
        return out;
    }
    ScoreGeneral g;
    g.layer_count = spec.tracks;
    g.frame_count = spec.frames;
    g.fps = spec.fps;
    g.frame_display = 8;
    g.guide_line = 6;
    g.page = 144;
    g.settings.resize(6);
    g.visibility.resize(7);
    g.scene = score_part(spec.scene);
    g.cut = score_part(spec.cut);
    auto score = ScoreDocument::create(g).data();
    auto& cells = (spec.bank == ScoreBank::Primary ? score.primary_layers : score.derived_layers).front().cells;
    Project out;
    out.cut_name_ = spec.name;
    out.options_ = options;
    if (spec.frames_on_paper) {
        const auto& paper = *spec.frames_on_paper;
        if (!paper.valid() || std::lround(paper.paper_width()) != spec.width ||
            std::lround(paper.paper_height()) != spec.height)
            throw std::invalid_argument("animationPaper.invalid");
        out.frames_on_paper_ = paper;
    }
    if (!spec.drawings) {
        out.empty_canvas_ = make_document(spec.width, spec.height, 32, spec.dpi).base;
        out.blank_ = true;
    }
    for (int i = 0; i < spec.drawings; ++i) {
        auto data = make_document(spec.width, spec.height, 32, spec.dpi);
        if (spec.vector) {
            data.dga = true;
            data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
        }
        auto number = std::to_string(i + 1);
        out.append(std::move(data), {}, "A" + number + (spec.vector ? ".dga" : ".cel"));
        auto& item = out.drawings_.back();
        item.track = "A";
        item.number = number;
        item.bank = spec.bank;
        item.position = i + 1;
        auto& cell = cells.at(std::size_t(i) * spec.hold);
        cell.marker = 1;
        std::copy(number.begin(), number.end(), cell.label.begin());
    }
    out.set_sheet(std::move(score));
    out.pages_.front().info.bank = spec.bank;
    if (options.history_depth)
        out.sheet()->set_history_limit(*options.history_depth);
    return out;
}
std::vector<DrawingId> Project::add_unexposed(FilmTrack destination, std::vector<ImportedFilm> items, StageId parent) {
    if (!drawing_base() || items.empty() || items.size() > 4096)
        throw std::invalid_argument("film.invalidDrop");
    const bool loose = !destination.bank;
    const auto column = loose ? std::nullopt : film_column(destination);
    if (loose) {
        if (!clip_file())
            throw std::invalid_argument("film.invalidDrop");
        if (parent) {
            bool found = false;
            if (sheet()) {
                const auto* folder = stage().find(parent);
                found = folder && folder->group();
            } else {
                for (const auto& drawing : drawings_)
                    if (!drawing.loose_parent && !drawing.pinned)
                        found |= std::ranges::find(drawing.document->data.groups, parent, &LayerGroup::id) !=
                                 drawing.document->data.groups.end();
            }
            if (!found)
                throw std::invalid_argument("film.invalidDrop");
        }
    } else {
        if (!column || parent)
            throw std::invalid_argument("film.invalidDrop");
        sheet()->require_unlocked(column->first, column->second);
    }
    const auto& canvas = *drawing_base();
    std::set<std::string> used, names;
    int position{};
    std::string display_track;
    auto reserve = [&](const std::string& label) {
        used.insert(ascii_lower(label));
        if (const auto alias = animation_alias(label))
            used.insert(*alias);
    };
    for (const auto& d : drawings_) {
        if (d.pinned || (loose ? d.loose_parent != parent
                               : (d.loose_parent || d.bank != destination.bank ||
                                  ascii_lower(d.track) != ascii_lower(destination.name))))
            continue;
        if (!loose && d.stationary)
            throw std::invalid_argument("film.fixedTrack");
        reserve(d.number);
        names.insert(ascii_lower(d.clip_name.empty() ? d.number : d.clip_name));
        position = std::max(position, d.position);
        if (!d.clip_track.empty())
            display_track = d.clip_track;
    }
    // A blank with a missing file can still have a cel designation. Do not
    // accidentally fill it by choosing the same number as a dropped picture.
    if (column) {
        for (const auto& page : pages_) {
            const auto& score = page.score->data();
            const auto& rows = layers(score, column->first);
            if (column->second >= rows.size())
                continue;
            const auto& cells = rows[column->second].cells;
            for (std::size_t f = 0; f < cells.size(); ++f)
                if (cells[f].marker & 1)
                    if (auto name = held_label(score, column->first, column->second, f, encoding())) {
                        reserve(*name);
                        names.insert(ascii_lower(*name));
                    }
        }
    }
    if (position > INT32_MAX - int(items.size()))
        throw std::length_error("film.invalidDrop");
    std::vector<DrawingId> added;
    added.reserve(items.size());
    const auto size = drawings_.size();
    const auto previous = active_;
    unsigned next = 1;
    try {
        for (auto& item : items) {
            auto& d = item.drawing;
            if (d.layers.empty() || !d.active_plane() || d.base.width() != canvas.width() ||
                d.base.height() != canvas.height() || d.base.dpi != canvas.dpi)
                throw std::invalid_argument("film.invalidDrop");
            while (used.contains(std::to_string(next)) || names.contains(std::to_string(next)))
                ++next;
            auto label = std::to_string(next++);
            reserve(label);
            auto stem = item.name.empty() ? label : item.name;
            if (stem.size() > 1024 || stem.find('\0') != std::string::npos || stem.starts_with("SYMBOL_"))
                throw std::invalid_argument("film.invalidDrop");
            auto name = stem;
            for (unsigned n = 2; !names.insert(ascii_lower(name)).second; ++n)
                name = stem + " " + std::to_string(n);
            const auto suffix = d.dga ? ".dga" : ".cel";
            auto file = loose ? name + suffix : destination.name + label + suffix;
            cut_io::component(file);
            append(std::move(d), {}, std::move(file));
            auto& film = drawings_.back();
            film.bank = destination.bank;
            film.track = destination.name;
            film.position = ++position;
            film.number = loose ? name : label;
            film.clip_track = display_track;
            if (clip_file())
                film.clip_name = name;
            if (loose)
                film.loose_parent = parent;
            film.pending_registration = true;
            film.document->mark_recovered();
            added.push_back(film.id);
        }
    } catch (...) {
        drawings_.resize(size);
        active_ = previous;
        throw;
    }
    return added;
}
DrawingId Project::add_drawing(ScoreBank bank, std::size_t track, std::size_t frame, std::string number, bool vector) {
    if (!sheet() || !drawing_base())
        throw std::logic_error("A cut with a paper size is required");
    sheet()->require_unlocked(bank, track);
    const auto& layer = layers(sheet()->data(), bank).at(track);
    const auto track_name = decode_native_preference_text(layer.name, encoding());
    cut_io::component(track_name);
    cut_io::component(number);
    if (frame >= layer.cells.size() || number.starts_with("SYMBOL_") ||
        encode_native_preference_text(number, encoding()).size() > 8)
        throw std::invalid_argument("Invalid frame or SXF drawing number");
    std::int32_t last = 0;
    auto filename = track_name + number + (vector ? ".dga" : ".cel");
    for (const auto& d : drawings_) {
        if (d.pinned || (d.bank && d.bank != bank) || ascii_lower(d.track) != ascii_lower(track_name))
            continue;
        if (ascii_lower(d.name) == ascii_lower(filename) || d.number == number)
            throw std::invalid_argument("Drawing number already registered on this track");
        last = std::max(last, d.position);
    }
    if (last == INT32_MAX)
        throw std::overflow_error("CF06 drawing position overflow");
    const auto& base = *drawing_base();
    auto data = make_document(base.width(), base.height(), 32, base.dpi);
    data.base = base;
    if (vector) {
        data.dga = true;
        data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    }
    const auto old = active_;
    append(std::move(data), {}, std::move(filename));
    try {
        auto& item = drawings_.back();
        item.track = track_name;
        item.number = number;
        item.bank = bank;
        item.position = last + 1;
        item.pending_registration = true;
        set_exposure(*sheet(), bank, track, frame, {Mark::Drawing, number}, encoding());
    } catch (...) {
        drawings_.pop_back();
        active_ = old;
        throw;
    }
    const auto id = drawings_.back().id;
    clear_mapping(bank, track, frame);
    seek(bank, track, frame);
    return id;
}
std::vector<MissingExposure> Project::missing_in(DrawingRange area) const {
    if (!sheet())
        throw std::logic_error("No timing sheet");
    auto& rows = layers(sheet()->data(), area.bank);
    const auto size = std::size_t(sheet()->data().general.frame_count);
    if (!area.tracks || !area.frames || area.track >= rows.size() || area.tracks > rows.size() - area.track ||
        area.frame >= size || area.frames > size - area.frame)
        throw std::out_of_range("Invalid drawing range");
    std::vector<MissingExposure> missing;
    for (std::size_t t = area.track; t < area.track + area.tracks; ++t) {
        auto& row = rows[t];
        auto name = decode_native_preference_text(row.name, encoding());
        std::map<std::string, std::size_t> seen;
        for (std::size_t f = area.frame; f < area.frame + area.frames; ++f) {
            if (f != area.frame && !(row.cells[f].marker & 1))
                continue;
            if (auto label = held_label(sheet()->data(), area.bank, t, f, encoding())) {
                if (resolve(area.bank, t, f))
                    continue;
                auto [it, newly] = seen.emplace(*label, missing.size());
                if (newly)
                    missing.push_back({{area.bank, t, f}, name, *label});
                ++missing.at(it->second).occurrences;
            }
        }
    }
    return missing;
}
std::future<NewDrawings> Project::prepare_drawings(DrawingRange area, const CutSpec& spec) const {
    auto targets = missing_in(area);
    std::map<std::string, std::int32_t> last;
    std::set<std::pair<std::string, std::string>> files, labels;
    for (auto& d : drawings_) {
        if (d.pinned || (d.bank && d.bank != area.bank))
            continue;
        auto key = ascii_lower(d.track);
        last[key] = std::max(last[key], d.position);
        files.emplace(key, ascii_lower(d.name));
        labels.emplace(key, d.number);
    }
    std::optional<BaseInfo> base;
    if (auto* paper = drawing_base())
        base = *paper;
    NewDrawings batch{sheet()->content_revision(), mapping_generation_, drawings_.size(), {}};
    return std::async(std::launch::async, [targets = std::move(targets), last = std::move(last),
                                           files = std::move(files), labels = std::move(labels),
                                           batch = std::move(batch), base = std::move(base), options = options_,
                                           spec]() mutable {
        Project out;
        out.options_ = options;
        out.drawings_.reserve(targets.size());
        if (!base)
            base = make_document(spec.width, spec.height, 32, spec.dpi).base;
        const auto& paper = *base;
        for (const auto& m : targets) {
            cut_io::component(m.track_name);
            cut_io::component(m.label);
            auto key = ascii_lower(m.track_name);
            auto file = m.track_name + m.label + (spec.vector ? ".dga" : ".cel");
            if (!files.emplace(key, ascii_lower(file)).second || !labels.emplace(key, m.label).second)
                throw std::invalid_argument("Ambiguous drawing name. Confirm the number manually.");
            auto& position = last[key];
            if (position == INT32_MAX)
                throw std::overflow_error("CF06 position overflow");
            DocumentData data;
            if (spec.vector) {
                data.dga = true;
                data.base = paper;
                data.layers = {make_stylos_vector_drawing_layer(paper, default_application_preferences())};
            } else {
                data = make_document(paper.width(), paper.height(), 32, paper.dpi);
                data.base = paper;
            }
            out.append(std::move(data), {}, std::move(file));
            auto& item = out.drawings_.back();
            item.track = m.track_name;
            item.number = m.label;
            item.bank = m.first.bank;
            item.position = ++position;
            item.pending_registration = true;
        }
        batch.drawings = std::move(out.drawings_);
        return std::move(batch);
    });
}
std::size_t Project::attach_drawings(NewDrawings next) {
    if (!sheet() || next.revision != sheet()->content_revision() || next.mappings != mapping_generation_ ||
        next.before != drawings_.size())
        throw std::logic_error("Drawing list or exposures changed during creation");
    if (next.drawings.empty())
        return 0;
    const auto size = next.drawings.size();
    if (size > drawings_.max_size() - drawings_.size())
        throw std::length_error("Drawing count overflow");
    drawings_.reserve(drawings_.size() + size);
    if (drawings_.empty()) {
        // Starting from timing alone creates a new working project on first
        // save. Leave the imported sheet at its original location.
        active_ = next.drawings.front().id;
        if (!working_cut_ && !clip_file() && !sheet()->sound_binding() && sheet()->data().sound_reference.empty()) {
            root_.clear();
            sheet_path_.clear();
            original_sheet_.clear();
            catalogs_.clear();
            working_cut_ = false;
        }
    }
    for (auto& d : next.drawings)
        drawings_.emplace_back(std::move(d));
    return size;
}
std::optional<fs::path> Project::catalog_folder(const FilmTrack& track) const {
    if (!track.bank)
        return {};
    for (const auto& [folder, source] : track_folders_)
        if (cut_io::drawing_bank(folder) == track.bank &&
            ascii_lower(utf8(folder.filename())) == ascii_lower(track.name))
            return folder;
    if (root_.empty())
        return {};
    std::optional<fs::path> found;
    for (const auto& [dir, _] : catalogs_) {
        if (dir.parent_path().parent_path() != root_ || cut_io::drawing_bank(dir) != track.bank ||
            ascii_lower(utf8(dir.filename())) != ascii_lower(track.name))
            continue;
        // An ambiguous directory must not become a guessed write target.
        if (found)
            return {};
        found = dir.lexically_relative(root_);
    }
    return found;
}
fs::path Project::native_directory(const Drawing& item) const {
    if (!item.bank)
        return cut_io::component(item.track);
    if (auto folder = catalog_folder({item.bank, item.track}))
        return *folder;
    return cut_io::folder(*item.bank, item.track);
}
fs::path Project::drawing_destination(DrawingId id) const {
    const auto& d = drawing(id);
    if (!d.document->path.empty())
        return d.document->path;
    if (!working_cut_ || root_.empty() || d.reference_only)
        return {};
    auto dir = root_;
    for (const auto& part : native_directory(d)) {
        dir /= part;
        if (fs::is_symlink(dir))
            throw std::runtime_error("Save to a local drawing folder");
        if (!fs::create_directory(dir) && !fs::is_directory(dir))
            throw std::runtime_error("Cannot create drawing folder");
    }
    return dir / cut_io::artwork_name(d.name);
}
std::pair<Bytes, std::size_t> cut_io::append_records(const Bytes& original, const CelFolderIndex& fresh,
                                                     NativePreferenceEncoding enc) {
    auto raw = original.empty() ? CelFolderMetadata{} : decode_cel_folder_metadata(original);
    auto additions = decode_cel_folder_metadata(save_native_cel_folder_index(fresh, {}, enc));
    const auto index = raw.records.size();
    for (auto& rec : additions.records)
        raw.records.push_back(std::move(rec));
    return {encode_cel_folder_metadata(raw), index};
}
void Project::save_registrations() {
    if (!working_cut_)
        return;
    std::map<fs::path, std::vector<Drawing*>> pending;
    for (auto& d : drawings_) {
        if (!d.pending_registration || d.pinned || d.registration || d.document->path.empty() || d.reference_only)
            continue;
        auto dir = root_ / native_directory(d);
        if (dir == d.document->path.parent_path())
            pending[dir].push_back(&d);
    }
    for (auto& [dir, items] : pending) {
        auto& original = catalogs_[dir];
        CelFolderIndex fresh;
        for (auto d : items)
            fresh.entries.push_back(cut_io::registered(d->name, d->number, d->position, encoding()));
        auto [data, index] = cut_io::append_records(original, fresh, encoding());
        const auto file = cut_io::catalog_file(dir);
        if (package_ && package_->contains(file))
            package_->put(file, data);
        else
            storage_detail::write_matching(file, data, original.empty() ? nullptr : &original);
        original.swap(data);
        for (auto d : items) {
            d->registration = index++;
            d->pending_registration = false;
        }
    }
}
std::vector<ExposureBinding> Project::saved_bindings(const std::map<DrawingId, fs::path>& paths,
                                                     bool selected_only) const {
    std::vector<ExposureBinding> result;
    for (auto& [b, id] : mappings_) {
        if (!id) {
            result.push_back({b.bank == ScoreBank::Primary, b.track, b.name, b.label, {}, true});
            continue;
        }
        auto it = paths.find(*id);
        if (selected_only && it == paths.end())
            continue;
        if (it == paths.end() || it->second.empty() || it->second.is_absolute() || *it->second.begin() == "..")
            throw std::logic_error("Mapped drawing is outside this cut");
        result.push_back({b.bank == ScoreBank::Primary, b.track, b.name, b.label, portable(it->second)});
    }
    return result;
}
void Project::restore_mappings() {
    if (!sheet() || metadata_.bindings().empty())
        return;
    std::map<std::string, DrawingId> files;
    for (const auto& d : drawings_)
        if (!d.pinned)
            files.emplace(portable(d.document->path.lexically_relative(root_)), d.id);
    for (auto& b : metadata_.bindings()) {
        auto item = files.find(b.relative_file);
        if (!b.unlinked && item == files.end())
            continue;
        const auto bank = b.primary ? ScoreBank::Primary : ScoreBank::Derived;
        if (std::ranges::any_of(pages_, [&](const Page& page) {
                const auto& rows = layers(page.score->data(), bank);
                return b.track < rows.size() && decode_native_preference_text(rows[b.track].name, encoding()) == b.name;
            }))
            mappings_[Binding{bank, b.track, b.name, b.label}] =
                b.unlinked ? std::nullopt : std::optional{item->second};
    }
}
void Project::save_mappings() {
    if (saved_mappings_ == mapping_generation_ && !light_modified()) {
        if (!package_)
            if (auto clock = member_time(metadata_.path())) {
                clock->write_time(clock->path());
                accept_time(std::move(clock));
            }
        return;
    }
    if (package_)
        throw std::logic_error("Save the packaged project to update its metadata");
    if (sheet_path_.empty() && saved_mappings_ != mapping_generation_)
        throw std::logic_error("Save the timing sheet before saving mappings");
    auto path = metadata_.path();
    if (!sheet_path_.empty()) {
        path = sheet_path_;
        path += ".retas.msgpack";
    }
    if (path.empty())
        return;
    const auto files = light_paths();
    const auto view = capture_light(files);
    auto next = timed_metadata();
    next.write(path, metadata_.color(), saved_bindings(files), &view);
    metadata_ = std::move(next);
    stored_light_ = view.version;
    saved_mappings_ = mapping_generation_;
}
}  // namespace retas::studio
