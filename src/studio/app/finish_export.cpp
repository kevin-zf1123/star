#include "finish_export.hpp"
#include "../project/cut_io.hpp"
#include "../project/labels.hpp"
#include "../project/publish_directory.hpp"
#include "../project/package.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/tsf.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <set>

namespace retas::studio::finish {
namespace {
using namespace std::string_view_literals;
using Bank = ScoreBank;
constexpr auto extensions =
    std::array{"cel"sv, "png"sv, "bmp"sv, "jpg"sv, "sgi"sv, "pic"sv, "tif"sv, "tga"sv, "yuv"sv, "pct"sv};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("finish.cancelled");
}
fs::path location(Group group, const std::string& name) {
    switch (group) {
    case Group::Layout:
        return "-LO";
    case Group::Key:
        return fs::path("-Key") / cut_io::component(name);
    case Group::Background:
        return "-BG";
    case Group::Animation:
        return cut_io::component(name);
    }
    throw std::invalid_argument("finish.bad_group");
}
std::string filename(Group group, const std::string& track, const std::string& label, Format format) {
    auto name = group == Group::Layout ? "LO" : group == Group::Background ? "BG" : track;
    // Core resolves the final run of digits in the basename. Isolate the
    // exposure when a studio uses a numbered track (A1, B2, etc.).
    if (!name.empty() && name.back() >= '0' && name.back() <= '9' && !label.empty() && label.front() >= '0' &&
        label.front() <= '9')
        name += '_';
    if (auto n = drawing_number(label)) {
        auto digits = std::to_string(*n);
        if (digits.size() < 4)
            name.append(4 - digits.size(), '0');
        name += digits;
    } else
        name += label;
    return name + "." + std::string(suffix(format));
}
void replace_label(ScoreCell& cell, std::string_view number) {
    if (number.size() > cell.label.size())
        throw std::invalid_argument("finish.label");
    cell.label = {};
    std::copy(number.begin(), number.end(), cell.label.begin());
}
struct GroupKeys {
    std::set<std::string> enabled;
    std::set<DrawingId> exposed;
    std::map<DrawingId, std::vector<std::pair<std::size_t, std::size_t>>> cells;
};
void put(const fs::path& target, const Bytes& bytes) {
    storage_detail::write_new_checked(target, bytes, {});
}
Bytes encode_flat(Raster image, const Options& o, std::stop_token stop) {
    poll(stop);
    switch (o.format) {
    case Format::Tga: {
        auto bytes = encode_tga(image, {o.compressed, o.white ? 24 : 32});
        if (!o.white)
            bytes[17] |= 8;  // signal eight stored alpha bits to other editors
        return bytes;
    }
    case Format::Bmp:
        return encode_bmp(image, o.white);
    case Format::Sgi:
        return encode_sgi(image, o.compressed);
    case Format::Pic:
        return encode_pic(image);
    case Format::Tiff:
        return encode_tiff(image);
    case Format::Png:
        return encode_png(image, {PngFilter::None, o.png16}, {{}, [stop] { return stop.stop_requested(); }});
    case Format::Yuv:
        return encode_yuv(image, {o.interlaced, o.pal});
    default:
        break;
    }
    const auto ext = suffix(o.format);
    auto codecs = default_batch_image_codecs();
    auto codec = codecs.find(ext);
    if (!codec || !codec->encode)
        throw std::invalid_argument("finish.codec");
    auto flat = make_document(image.width, image.height, 32, image.resolution);
    flat.active_plane()->raster = std::move(image);
    BatchImageContext settings;
    settings.write.jpeg_quality = o.jpeg_quality;
    return codec->encode(ext, flat, settings, stop);
}
Bytes encode_art(const DocumentData& document, const Options& opts, std::stop_token stop) {
    if (opts.format == Format::Cel)
        return encode_cel(document, SavePolicy::LegacyCanonical, false);
    auto bytes = encode_flat(flatten(document, opts.white || opaque(opts.format), stop), opts, stop);
    // The ordinary TGA image stays clean. PaintMan receives the main-line
    // mask and the authored shadow fills as separate, page-aligned resources.
    if (opts.format == Format::Tga) {
        std::vector<RetasResourceUpdate> updates;
        bool main{}, shadow{};
        const int width = document.base.width(), height = document.base.height();
        for (auto& layer : document.layers) {
            if (layer.family != 0x11000800 && layer.family != 0x10040000)
                continue;
            for (auto& plane : layer.planes) {
                const bool fill = layer.family == 0x10040000 && plane.family == 0x12400001;
                const bool ink = layer.family == 0x11000800 && plane.family == 0x11110002;
                if ((!fill && !ink) || !plane.raster || (fill ? shadow : main))
                    continue;
                const auto& source = *plane.raster;
                const Raster* pixels = &source;
                std::optional<Raster> clipped;
                if (layer.common.x || layer.common.y || source.width != width || source.height != height) {
                    clipped.emplace(width, height, 32, document.base.dpi);
                    for (const auto& [tile, block] : source.tiles) {
                        poll(stop);
                        const auto x0 = tile.x * Raster::tile_side, y0 = tile.y * Raster::tile_side;
                        for (int y = y0; y < std::min(y0 + Raster::tile_side, source.height); ++y)
                            for (int x = x0; x < std::min(x0 + Raster::tile_side, source.width); ++x) {
                                auto dx = std::int64_t(x) + layer.common.x, dy = std::int64_t(y) + layer.common.y;
                                if (dx < 0 || dy < 0 || dx >= width || dy >= height)
                                    continue;
                                auto value = source.pixel(x, y);
                                if (value.a)
                                    clipped->set_pixel(int(dx), int(dy), value);
                            }
                    }
                    pixels = &*clipped;
                }
                poll(stop);
                if (fill) {
                    updates.push_back({retas_resource_document_data, encode_retas_ff06_raster(*pixels)});
                    shadow = true;
                } else {
                    updates.push_back({retas_resource_mainline_mask, encode_retas_nonwhite_mask(*pixels)});
                    main = true;
                }
            }
        }
        if (!updates.empty())
            return rewrite_retas_resource_archive(bytes, updates);
    }
    return bytes;
}
struct OutputGroup {
    CelFolderIndex index;
    std::vector<TsfChild> children;
    Group group{};
};
Bytes timing(const ScoreData& data, const BaseInfo& base, const std::map<fs::path, OutputGroup>& output,
             NativePreferenceEncoding enc) {
    TsfSwfSidecarContext context{std::uint32_t(base.width()), std::uint32_t(base.height()), std::uint32_t(base.dpi)};
    auto wire = [&](const fs::path& path) { return encode_native_preference_text(utf8(path), enc); };
    for (const auto& [folder, group] : output)
        if (group.group == Group::Animation && !group.children.empty())
            context.groups.push_back(wire(folder));
    auto tsf = make_tsf_swf_sidecar(data, context);
    // Keep each page aligned with its material index, including empty
    // columns. Source track order need not match the directory sort order.
    tsf.items.resize(tsf.pages.size());
    std::map<std::string, std::size_t> slots;
    for (std::size_t i = 1; i < tsf.pages.size(); ++i) {
        auto& page = tsf.pages[i];
        const auto key = ascii_lower(decode_native_preference_text(page.name, enc));
        auto [match, created] = slots.try_emplace(key, i);
        if (!created)
            page.words0[1] = std::uint32_t(match->second);
        tsf.items[i].name = page.name;
    }
    for (const auto& [folder, group] : output) {
        if (group.group != Group::Animation || group.children.empty())
            continue;
        auto name = wire(folder);
        auto key = ascii_lower(utf8(folder));
        auto [match, created] = slots.try_emplace(key, tsf.items.size());
        // Unexposed folders belong after all timing columns, never in a
        // blank slot reserved by another track.
        if (created)
            tsf.items.emplace_back();
        auto& item = tsf.items.at(match->second);
        if (!item.children.empty())
            throw std::invalid_argument("finish.duplicate");
        item.name = name;
        item.path = name;
        item.children = group.children;
        item.tail = {1, context.width, context.height};
    }
    tsf.main.item_count = std::uint32_t(tsf.items.size());
    return encode_tsf(tsf);
}
void sheets(const Plan& plan, const fs::path& root, Result& result, std::stop_token stop) {
    const auto which = plan.options.selected[2] ? Bank::Derived : Bank::Primary;
    auto book = print::sheet(*plan.score, which, plan.encoding, plan.page, plan.stem, plan.legend);
    auto options = plan.options;
    options.white = true;
    if (options.format == Format::Cel || options.format == Format::Yuv)
        options.format = Format::Tga;
    for (auto& page : book.pages) {
        poll(stop);
        auto rgb = page.rgb();
        Raster sheet(page.width, page.height, 32);
        for (int y = 0; y < page.height; ++y) {
            poll(stop);
            auto src = rgb.data() + std::size_t(y) * page.width * 3;
            for (int x = 0; x < page.width; ++x, src += 3)
                sheet.set_pixel(x, y, Pixel::rgba8(src[0], src[1], src[2]));
        }
        const auto index = book.pages.size() > 1 ? "_" + std::to_string(++result.pages) : std::string{};
        if (book.pages.size() == 1)
            ++result.pages;
        put(root / path_of(plan.stem + index + "." + std::string(suffix(options.format))),
            encode_flat(std::move(sheet), options, stop));
    }
}
}  // namespace

std::string_view suffix(Format format) {
    return extensions.at(std::size_t(format));
}
bool opaque(Format f) {
    return f == Format::Jpeg || f == Format::Yuv || f == Format::Pict;
}
std::future<void> export_image(const Project& project, DrawingId id, const fs::path& target, Format format) {
    auto ext = ascii_lower(utf8(target.extension()));
    if (ext == ".jpeg")
        ext = ".jpg";
    if (ext == ".tiff")
        ext = ".tif";
    if (ext != "." + std::string(suffix(format)) || format == Format::Cel)
        throw std::invalid_argument("finish.codec");
    const auto& doc = *project.drawing(id).document;
    if (doc.has_frame_move() || doc.has_floating_selection() || doc.has_floating_transform() ||
        doc.has_vanishing_point_move() || doc.has_text_preview())
        throw std::logic_error("session.finish_tool");
    return std::async(std::launch::async,
                      [data = doc.data, format, target, icc = project.metadata().color().working]() mutable {
                          if (data.encoded_reference)
                              data = data.materialize_reference();
                          if (fs::symlink_status(target).type() != fs::file_type::not_found)
                              throw std::invalid_argument("finish.exists");
                          Options opts;
                          opts.format = format;
                          opts.white = opaque(format);
                          auto flat = data.composite(32, {}, opts.white);
                          if (format == Format::Png) {
                              PngSettings settings;
                              settings.icc = std::move(icc);
                              put(target, encode_png(flat, settings));
                          } else
                              put(target, encode_flat(std::move(flat), opts, {}));
                      });
}
std::optional<Group> category(const Drawing& d) {
    if (d.pinned)
        return {};
    auto folder = d.document->path.parent_path();
    for (auto& part : {utf8(folder.filename()), utf8(folder.parent_path().filename()), d.track}) {
        auto name = ascii_lower(part);
        if (name == "-lo" || name == "layout" || name == "lo" || name == "レイアウト")
            return Group::Layout;
        if (name == "bg" || name == "-bg" || name == "background" || name == "背景")
            return Group::Background;
    }
    if (!d.bank && d.reference_only && !d.registration)
        return {};
    return d.bank == Bank::Primary ? Group::Key : Group::Animation;
}
static Plan build_plan(const Project& project, const Options& opts, bool paths_only) {
    Plan plan;
    plan.options = opts;
    plan.encoding = project.encoding();
    plan.stem = project.cut_name();
    if (plan.stem.empty() && project.active_id())
        plan.stem = utf8(path_of(project.active().name).stem());
    if (plan.stem.empty())
        plan.stem = "STAR";
    cut_io::component(plan.stem);
    struct MappedFilm {
        DrawingId source{};
        std::vector<std::pair<std::size_t, std::size_t>> starts;
    };
    std::map<std::pair<std::string, std::string>, MappedFilm> mapped;
    std::array<GroupKeys, 4> keys;
    std::map<std::string, std::set<std::string>> reserved;
    auto reserve = [&](const std::string& track, const std::string& label) {
        if (auto key = animation_alias(label))
            reserved[ascii_lower(track)].insert(*key);
    };
    if (auto sheet = project.sheet()) {
        plan.score = sheet->data();
        plan.core_score = opts.core_sheet ? plan.score : std::nullopt;
        const auto& stage = project.stage();
        if (!paths_only && (!stage.nodes.empty() || project.animation_paper() ||
                            (project.clip_paper() && project.clip_paper() != ClipPaper{})))
            plan.metadata = project.delivery_metadata();
        if (plan.core_score && !stage.nodes.empty()) {
            // Core renders the delivered animation columns in paint order.
            // Keep their original indices until the last filename substitution.
            std::set<std::size_t> seen;
            const auto size = plan.core_score->derived_layers.size();
            for (auto id : stage.descendants(0)) {
                const auto* n = stage.find(id);
                if (n->kind == StageKind::Artwork && n->bank == Bank::Derived && n->row < size &&
                    seen.insert(n->row).second) {
                    plan.core_order.push_back(n->row);
                    if (n->look.visible)
                        plan.core_score->derived_layers[n->row].field = *n->look.visible;
                }
            }
            for (std::size_t i = 0; i < size; ++i)
                if (!seen.contains(i))
                    plan.core_order.push_back(i);
        }
        for (auto bank : {Bank::Primary, Bank::Derived}) {
            const auto group = bank == Bank::Primary ? Group::Key : Group::Animation;
            if (!opts.selected[std::size_t(group)])
                continue;
            auto& seen = keys[std::size_t(group)];
            const auto& rows = layers(*plan.score, bank);
            for (std::size_t r = 0; r < rows.size(); ++r) {
                const auto& row = rows[r];
                auto name = decode_native_preference_text(row.name, plan.encoding);
                auto physical = project.production() ? project.production()->catalog_track(r, name) : name;
                bool visible = row.field != 0;
                if (const auto* node = stage.track(bank, r))
                    visible =
                        node->look.opacity &&
                        (node->look.visible.value_or(visible) ||
                         std::ranges::any_of(node->look.changes, [](auto& change) { return change.second == 1; }));
                if (visible)
                    seen.enabled.insert(ascii_lower(physical));
                if (!opts.skip_empty && !name.empty() && (!opts.enabled || visible))
                    plan.folders.insert(location(group, physical));
                for (std::size_t f = 0; f < row.cells.size(); ++f) {
                    if (!(row.cells[f].marker & 1))
                        continue;
                    if (group == Group::Animation)
                        reserve(physical, exposure(row.cells[f], plan.encoding).label);
                    // Only actual deliveries below can repopulate the TSF
                    // exposure. A missing decimal label must not resolve to
                    // some other cel with the same final run of digits.
                    if (plan.core_score && group == Group::Animation) {
                        auto& cell = plan.core_score->derived_layers[r].cells[f];
                        cell.marker = 8;
                        cell.label = {};
                    }
                    if (opts.enabled && !visible)
                        continue;
                    if (auto id = project.resolve(bank, r, f)) {
                        const auto& film = project.drawing(*id);
                        if (group == Group::Animation && project.manual_mapping(bank, r, f) &&
                            (ascii_lower(film.track) != ascii_lower(physical) || category(film) != group ||
                             film.number != exposure(row.cells[f], plan.encoding).label)) {
                            // Core resolves by destination column and number. A user link
                            // across tracks needs a local delivery, without renaming the source.
                            auto label = exposure(row.cells[f], plan.encoding).label;
                            auto& copy = mapped[{physical, label}];
                            if (copy.source && copy.source != *id)
                                throw std::invalid_argument("finish.duplicate");
                            copy.source = *id;
                            copy.starts.emplace_back(r, f);
                        } else {
                            seen.exposed.insert(*id);
                            seen.cells[*id].push_back({r, f});
                        }
                    } else
                        ++plan.unmatched;
                }
                if (plan.core_score && group == Group::Animation && physical != name)
                    plan.core_score->derived_layers[r].name = encode_native_preference_text(physical, plan.encoding);
            }
        }
    }
    if (!opts.skip_empty) {
        if (opts.selected[0])
            plan.folders.emplace("-LO");
        if (opts.selected[1])
            plan.folders.emplace("-Key");
        if (opts.selected[3])
            plan.folders.emplace("-BG");
    }
    for (const auto& d : project.drawings())
        if (category(d) == Group::Animation)
            reserve(d.track, d.number);
    std::set<std::string> used;
    std::map<std::string, std::set<std::string>> emitted;
    std::map<fs::path, unsigned> ordinals;
    auto core_number = [&](const std::string& track, const std::string& label) {
        auto& taken = reserved[ascii_lower(track)];
        auto& numbers = emitted[ascii_lower(track)];
        const auto alias = animation_alias(label);
        if (alias && numbers.insert(*alias).second)
            return label;
        unsigned i = 1;
        while (i <= 6000 && taken.contains(std::to_string(i)))
            ++i;
        if (i > 6000)
            throw std::runtime_error("finish.label");
        auto delivered = std::to_string(i);
        taken.insert(delivered);
        numbers.insert(delivered);
        ++plan.nonstandard;
        return delivered;
    };
    for (const auto& d : project.drawings()) {
        if (project.draft_only(d.id))
            continue;
        const auto group = category(d);
        if (!group || !opts.selected[std::size_t(*group)])
            continue;
        const auto& selected = keys[std::size_t(*group)];
        auto directory = location(*group, d.track);
        if (plan.score && (*group == Group::Animation || *group == Group::Key)) {
            if (opts.enabled && !selected.enabled.contains(ascii_lower(d.track)))
                continue;
            if (!opts.skip_empty)
                plan.folders.insert(directory);
            if (opts.exposed && !selected.exposed.contains(d.id))
                continue;
        }
        const auto& doc = *d.document;
        if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_text_preview() ||
            doc.has_floating_transform() || doc.has_vanishing_point_move())
            throw std::runtime_error("finish.active_tool");
        if (d.ink_mismatch)
            throw std::runtime_error("brush.stale");
        const auto index = ++ordinals[directory];
        auto label = d.number.empty() ? std::to_string(index) : d.number;
        auto delivered = label;
        if (plan.core_score && *group == Group::Animation) {
            // TSF only has an integer and two suffix bytes. Give an
            // unrepresentable label a free number solely in the delivered
            // TSF and matching filename. CF06 and SXF retain the real label.
            delivered = core_number(d.track, label);
            if (auto it = selected.cells.find(d.id); it != selected.cells.end())
                for (auto [r, f] : it->second) {
                    auto& row = plan.core_score->derived_layers[r];
                    if (ascii_lower(decode_native_preference_text(row.name, plan.encoding)) != ascii_lower(d.track)) {
                        ++plan.unmatched;
                        continue;
                    }
                    row.cells[f].marker = 1;
                    replace_label(row.cells[f], delivered);
                }
        }
        auto name = filename(*group, d.track, delivered, opts.format);
        auto relative = directory / cut_io::component(name);
        if (!used.insert(ascii_lower(utf8(relative))).second)
            throw std::invalid_argument("finish.duplicate");
        plan.folders.insert(directory);
        auto& film = plan.films.emplace_back();
        film.relative = std::move(relative);
        film.number = std::move(label);
        film.group = *group;
        if (!paths_only) {
            film.data = doc.data;
            if (plan.core_score && *group == Group::Animation)
                if (auto it = selected.cells.find(d.id); it != selected.cells.end())
                    for (auto [r, f] : it->second)
                        if (plan.core_score->derived_layers[r].cells[f].marker == 1)
                            film.starts.emplace_back(r, f);
        }
    }
    for (const auto& [key, copy] : mapped) {
        const auto& [track, label] = key;
        const auto& source = *project.drawing(copy.source).document;
        if (source.has_floating_selection() || source.has_frame_move() || source.has_text_preview() ||
            source.has_floating_transform() || source.has_vanishing_point_move())
            throw std::runtime_error("finish.active_tool");
        const auto delivered = plan.core_score ? core_number(track, label) : label;
        auto directory = location(Group::Animation, track);
        auto relative = directory / cut_io::component(filename(Group::Animation, track, delivered, opts.format));
        if (!used.insert(ascii_lower(utf8(relative))).second)
            throw std::invalid_argument("finish.duplicate");
        if (plan.core_score)
            for (auto [r, f] : copy.starts) {
                auto& cell = plan.core_score->derived_layers[r].cells[f];
                cell.marker = 1;
                replace_label(cell, delivered);
            }
        plan.folders.insert(directory);
        auto& film = plan.films.emplace_back();
        film.relative = std::move(relative);
        film.number = label;
        film.group = Group::Animation;
        if (!paths_only) {
            film.data = source.data;
            if (plan.core_score)
                film.starts = copy.starts;
        }
    }
    if (plan.films.empty())
        throw std::invalid_argument("finish.no_drawings");
    return plan;
}
static std::vector<fs::path> collect_paths(const Plan& plan, std::set<fs::path>& core) {
    std::vector<fs::path> paths;
    for (const auto& film : plan.films) {
        paths.push_back(film.relative);
        if (plan.core_score && film.group == Group::Animation)
            core.insert(film.relative);
    }
    return paths;
}
std::vector<fs::path> Plan::output_paths(const Project& project, const Options& opts, std::set<fs::path>& core) {
    core.clear();
    return collect_paths(build_plan(project, opts, true), core);
}
Plan Plan::capture(const Project& project, const Options& opts, const ExportNames& names) {
    auto plan = build_plan(project, opts, false);
    if (names.empty())
        return plan;
    std::set<fs::path> core;
    const auto originals = collect_paths(plan, core);
    auto paths = names.resolve(originals, plan.encoding, core);
    for (std::size_t i = 0; i < paths.size(); ++i) {
        auto& film = plan.films[i];
        film.relative = std::move(paths[i]);
        // Core looks up the last number in each basename. Keep CF06 and SXF
        // labels intact, and retarget only the rendered TSF exposure starts.
        if (!film.starts.empty()) {
            auto label = ExportNames::core_number(film.relative);
            for (auto [r, f] : film.starts)
                replace_label(plan.core_score->derived_layers[r].cells[f], label);
        }
    }
    return plan;
}
Result Plan::write(const fs::path& target, Progress& progress) && {
    auto stop = progress.stop.get_token();
    poll(stop);
    const auto parent = fs::canonical(fs::absolute(target).parent_path());
    const auto dest = parent / cut_io::component(utf8(target.filename()));
    if (fs::symlink_status(dest).type() != fs::file_type::not_found)
        throw std::invalid_argument("finish.exists");
    cut_io::DirectoryStage stage(parent);
    Result result{dest, 0, 0, unmatched, nonstandard};
    auto& root = stage.root();
    for (auto& dir : folders)
        fs::create_directories(root / dir);
    std::map<fs::path, OutputGroup> groups;
    std::optional<BaseInfo> paper;
    bool animation_paper = false;
    for (auto& film : films) {
        poll(stop);
        try {
            auto art =
                prepare(std::move(film.data), options.style[std::size_t(film.group)], options.margins, encoding, stop);
            if (!paper || (!animation_paper && film.group == Group::Animation)) {
                paper = art.base;
                animation_paper = film.group == Group::Animation;
            }
            auto bytes = encode_art(art, options, stop);
            poll(stop);
            put(root / film.relative, bytes);
            auto& group = groups[film.relative.parent_path()];
            group.group = film.group;
            auto entry = cut_io::registered(utf8(film.relative.filename()), film.number,
                                            int(group.index.entries.size() + 1), encoding);
            TsfChild child;
            child.name = Bytes(entry.filename.begin(), entry.filename.end());
            child.words0 = {unsigned(art.base.width()), unsigned(art.base.height())};
            if (options.format == Format::Yuv)
                child.words0 = {720, options.pal ? 576u : 486u};
            child.bits = std::bit_cast<std::uint64_t>(art.base.dpi);
            group.children.push_back(std::move(child));
            group.index.entries.push_back(std::move(entry));
            ++result.pictures;
            ++progress.done;
        } catch (const std::exception& e) {
            poll(stop);
            throw std::runtime_error(utf8(film.relative) + " · " + e.what());
        }
    }
    for (auto& [dir, group] : groups)
        put(root / dir / "cfinfo.cf6", save_native_cel_folder_index(group.index, stop, encoding));
    if (score && paper) {
        poll(stop);
        put(root / path_of(stem + ".sxf"), encode_score(*score));
        put(root / path_of(stem + ".mn6"), cut_io::new_root(*paper, score->general, encoding, 0));
        if (metadata)
            metadata->write(root / path_of(stem + ".sxf.retas.msgpack"), metadata->color());
        if (core_score) {
            if (!core_order.empty()) {
                auto native = std::move(core_score->derived_layers);
                core_score->derived_layers.clear();
                for (auto row : core_order)
                    core_score->derived_layers.push_back(std::move(native.at(row)));
            }
            put(root / path_of(stem + ".tsf"), timing(*core_score, *paper, groups, encoding));
            result.core = true;
        }
        if (options.sheet_images)
            sheets(*this, root, result, stop);
    }
    poll(stop);
    progress.publishing = true;
    poll(stop);
    if (options.zip) {
        auto archive = StarPackage::create(dest);
        archive->publish(stage.root());
    } else
        stage.commit(dest);
    return result;
}
}  // namespace retas::studio::finish
