#include "retas/brush/archive.hpp"
#include "retas/studio/project.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/cel_folder.hpp"
#include "retas/mn6_archive.hpp"
#include "retas/png.hpp"
#include "retas/retas_resources.hpp"
#include "retas/raster_stroke_session.hpp"
#include "../../canvas/raster/project_bytes.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include "../render/lettering.hpp"
#include "../drawing_planes.hpp"
#include "../media/image_types.hpp"
#include "../media/psd_preview.hpp"
#include "../media/clip.hpp"
#include "../media/spider.hpp"
#include "../paths.hpp"
#include "labels.hpp"
#include "package.hpp"
#include "cut_io.hpp"
#include "plugin_objects.hpp"
#include <algorithm>
#include <bit>
#include <map>
#include <set>
#include <thread>
#include <mutex>
#include <tuple>

namespace retas::studio {
namespace {
std::string ext(const fs::path& p) {
    return ascii_lower(utf8(p.extension()));
}
bool ats(const fs::path& p) {
    return ascii_lower(utf8(p.filename())).ends_with(".ats.json");
}
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Cancelled project open");
}
std::optional<ScoreBank> category(const fs::path& directory) {
    auto bank = ascii_lower(utf8(directory.filename()));
    if (bank == "-key" || bank == "key animation" || bank == "原画" || bank == "原畫" || bank == "原")
        return ScoreBank::Primary;
    if (bank == "inbetween" || bank == "动画" || bank == "動畫" || bank == "動画" || bank == "中割")
        return ScoreBank::Derived;
    return {};
}
bool common_bank(const fs::path& directory) {
    const auto name = ascii_lower(utf8(directory.filename()));
    return name == "bg" || name == "-bg" || name == "_bg" || name == "background" || name == "背景";
}
bool layout_bank(const fs::path& directory) {
    const auto name = ascii_lower(utf8(directory.filename()));
    return name == "layout" || name == "-lo" || name == "_lo" || name == "lo" || name == "レイアウト";
}
// Native cuts often keep the paper Xsheet next to SXF, outside CF06.
// Use whole tokens to avoid turning unrelated images such as "worksheet"
// or a character named "SheetMetal" into timing pages.
bool sheet_folder(std::string_view key) {
    return key == "ts" || key == "sheet" || key == "sheets" || key == "xsheet" || key == "x-sheet" ||
           key == "timesheet" || key == "time sheet" || key == "律表" || key == "摄影表" || key == "攝影表" ||
           key == "撮影表" || key == "タイムシート";
}
constexpr std::string_view page_separators = " _-.()";
bool page_folder(std::string_view folder) {
    return sheet_folder(folder) || sheet_folder(folder.substr(folder.find_last_of(page_separators) + 1));
}
std::string_view page_digits(std::string_view stem) {
    const auto last = stem.find_last_not_of(page_separators);
    if (last == stem.npos)
        return {};
    stem = stem.substr(0, last + 1);
    return stem.substr(stem.find_last_not_of("0123456789") + 1);
}
std::optional<SheetImage> sheet_image(const fs::path& root, const fs::path& file) {
    const auto stem = ascii_lower(utf8(file.stem()));
    if (file.parent_path() == root && (stem == "cut" || stem == "_cut" || stem == "传票" || stem == "伝票"))
        return SheetImage{file, true};
    if (file.parent_path() != root) {
        auto folder = ascii_lower(utf8(file.parent_path().filename()));
        if (folder == "ts" && (stem == "ct" || stem == "cut"))
            return SheetImage{file, true};
        if (page_folder(folder))
            return SheetImage{file};
    }
    auto name = std::string_view(stem);
    name = name.substr(0, name.find_last_not_of(page_separators) + 1);
    name.remove_suffix(page_digits(name).size());
    name = name.substr(0, name.find_last_not_of(page_separators) + 1);
    // A short TS suffix also labels scanned sheets next to the cut.
    if (file.parent_path() == root && name.substr(name.find_last_of(page_separators) + 1) == "ts")
        return SheetImage{file};
    if (page_folder(name))
        return SheetImage{file};
    return {};
}
bool page_before(const SheetImage& a, const SheetImage& b) {
    if (a.slip != b.slip)
        return !a.slip;
    const auto left = utf8(a.file.stem()), right = utf8(b.file.stem());
    const auto significant = [](std::string_view digits) {
        auto start = digits.find_first_not_of('0');
        return start == digits.npos ? std::string_view{} : digits.substr(start);
    };
    auto i = significant(page_digits(left)), j = significant(page_digits(right));
    if (i.size() != j.size())
        return i.size() < j.size();
    return i != j ? i < j : a.file < b.file;
}
void check_target(const fs::path& dest, const fs::path& original, const Bytes* expected) {
    if (dest.empty())
        throw std::invalid_argument("Choose a destination");
    if (fs::is_symlink(dest))
        throw std::invalid_argument("Select the actual file instead of a link");
    if (fs::exists(dest)) {
        if (!expected || original.empty() ||
            fs::absolute(dest).lexically_normal() != fs::absolute(original).lexically_normal())
            throw std::invalid_argument("Choose a new filename to keep existing files intact");
        if (read_file(dest) != *expected)
            throw std::runtime_error("Another editor changed this file. Save a separate copy.");
    } else if (!original.empty() && fs::absolute(dest).lexically_normal() == fs::absolute(original).lexically_normal())
        throw std::runtime_error("The original file has moved. Save a separate copy.");
}
}  // namespace
std::optional<ScoreBank> cut_io::drawing_bank(const fs::path& folder) {
    return category(folder.parent_path());
}
bool cut_io::drawing_file(const fs::path& file) {
    const auto type = ext(file);
    return type == ".dga" || type == ".cel" || type == ".jpg" || type == ".jpeg" || type == ".tga" || type == ".png" ||
           type == ".bmp" || type == ".tif" || type == ".tiff";
}
bool cut_io::bank_folder(const fs::path& folder) {
    const auto name = ascii_lower(utf8(folder.filename()));
    return category(folder) || common_bank(folder) || layout_bank(folder) || name == "_pool" || page_folder(name);
}
bool cut_io::reference_bank(const fs::path& folder) {
    return common_bank(folder) || common_bank(folder.parent_path()) || layout_bank(folder) ||
           layout_bank(folder.parent_path());
}
void Project::note_file(const fs::path& path) {
    if (!media::image_extension(path))
        return;
    if (std::ranges::find(image_files_, path) == image_files_.end()) {
        image_files_.push_back(path);
        std::ranges::sort(image_files_);
    }
    if (auto page = sheet_image(root_, path);
        page && std::ranges::find(sheet_images_, path, &SheetImage::file) == sheet_images_.end()) {
        sheet_images_.push_back(std::move(*page));
        std::ranges::sort(sheet_images_, page_before);
    }
}
void cut_io::load_ink(Drawing& drawing, NativePreferenceEncoding enc) {
    auto& doc = *drawing.document;
    const auto file = brush::ink_path(doc.path);
    if (!fs::exists(file))
        return;
    try {
        if (!fs::is_regular_file(fs::symlink_status(file)))
            throw std::invalid_argument("brush.stale");
        auto bytes = std::make_shared<const Bytes>(read_file(file));
        if (!brush::attach_ink(doc.data, *bytes))
            throw std::invalid_argument("brush.stale");
        drawing.ink_source = std::move(bytes);
    } catch (const std::exception&) {
        drawing.ink_mismatch = true;
    }
    // An appearance attachment can change the layout of a native text
    // plane. Regenerate invalidated glyphs before this drawing is visible.
    if (!drawing.ink_mismatch)
        lettering::prepare(doc.data, enc);
}
void cut_io::publish_native(WrittenDrawing& snapshot, const Bytes* original, const Bytes* previous) {
    const auto& output = *snapshot.baseline->original;
    const auto file = brush::ink_path(snapshot.path);
    if (previous && !snapshot.ink)
        snapshot.ink = std::make_shared<const Bytes>(brush::encode_ink(*snapshot.baseline, true));
    if (!snapshot.ink) {
        storage_detail::write_matching(snapshot.path, output, original);
        return;
    }
    if (fs::is_symlink(file))
        throw std::runtime_error("brush.stale");
    auto verify = [&] {
        if (previous) {
            if (!fs::is_regular_file(fs::symlink_status(file)) || read_file(file) != *previous)
                throw std::runtime_error("brush.stale");
        } else if (fs::exists(file))
            throw std::runtime_error("brush.stale");
    };
    bool wrote_native = false;
    try {
        // Stage the editable side first. Validate both original byte streams
        // before publication. A reader only adopts a replay matching the CEL.
        storage_detail::write_matching(file, *snapshot.ink, previous, [&] {
            verify();
            storage_detail::write_matching(snapshot.path, output, original);
            wrote_native = true;
        });
    } catch (...) {
        // Never roll back over an edit made by another process.
        if (wrote_native && original)
            storage_detail::write_matching(snapshot.path, *original, &output);
        throw;
    }
}
Project Project::open(const fs::path& selected, OpenOptions options, std::stop_token stop) {
    return read_input(selected, options, stop, InputKind::Document);
}
Project Project::open_archive(std::shared_ptr<StarPackage> archive, OpenOptions options, std::stop_token stop) {
    options.allow_empty_folder = false;
    auto out = Project::open(archive->root(), options, stop);
    if (!out.sheet_path_.empty() && out.sheet_path_.parent_path() != archive->root())
        throw std::invalid_argument("star.missing");
    if (out.sheet_path_.empty())
        out.cut_name_ = utf8(archive->title());
    out.source_ = archive->path();
    out.package_ = std::move(archive);
    out.working_cut_ = true;
    return out;
}
Project Project::read_input(const fs::path& selected, OpenOptions options, std::stop_token stop, InputKind kind) {
    Project out;
    out.options_ = options;
    auto input = fs::canonical(selected);
    if (kind == InputKind::Document && ext(input) == ".spider" && fs::is_regular_file(input)) {
        auto saved = media::read_spider(input, stop);
        options.encoding = saved.info.encoding;
        ImportedAnimation book;
        book.name = utf8(input.stem());
        book.color = std::move(saved.info.profile);
        book.expression = saved.info.expression;
        book.paper = std::move(saved.info.paper);
        book.work_time_ms = saved.info.work_time_ms;
        book.frames_on_paper = std::move(saved.info.frames);
        book.light_table = std::move(saved.info.light);
        book.still = std::move(saved.drawing);
        out = from_animation(std::move(book), options);
        for (auto& d : out.drawings_)
            d.document->mark_saved({}, {}, {});
        for (auto& d : out.drawings_)
            if (!d.pinned)
                d.name = utf8(input.filename());
        out.spider_ = std::make_shared<const media::SpiderFile>(std::move(saved.file));
        out.source_ = input;
        return out;
    }
    if (kind == InputKind::Document && ext(input) == ".clip" && fs::is_regular_file(input)) {
        poll(stop);
        if (auto clip = open_clip(input, options)) {
            poll(stop);
            return std::move(*clip);
        }
    }
    // Files copied into a track keep the encoded source and the original
    // extension. Only an explicit document open creates an editable copy.
    if (kind == InputKind::Document && media::editable_image(input) && fs::is_regular_file(input)) {
        poll(stop);
        bool simplified = false;
        DocumentData image;
        const bool psd = ext(input) == ".psd" || ext(input) == ".psb";
        auto psd_source = psd ? std::make_shared<const Bytes>(read_file(input)) : nullptr;
        if (psd_source) {
            try {
                image = media::psd_drawing(*psd_source, options.encoding, simplified);
            } catch (const FormatError&) {
                if (!options.decode_picture)
                    throw;
                image = options.decode_picture(input, options.encoding, simplified);
                simplified = true;
            }
        } else if (options.decode_picture)
            image = options.decode_picture(input, options.encoding, simplified);
        else if (options.decode_reference)
            image = options.decode_reference(input);
        else {
            const auto format = ext(input).substr(1);
            const auto codecs = default_batch_image_codecs();
            const auto* decoder = codecs.find(format);
            if (!decoder || !decoder->decode)
                throw std::invalid_argument("reference.unsupported");
            image = decoder->decode(format, read_file(input), stop).data;
        }
        poll(stop);
        auto single = Project::picture(std::move(image), utf8(input.stem()), false, options);
        single.imported_from_ = input;
        single.simplified_picture_ = simplified;
        if (psd_source && !simplified)
            single.psd_bytes_ = std::move(psd_source);
        return single;
    }
    if (cut_io::project_archive(input) && fs::is_regular_file(input))
        return open_archive(StarPackage::open(input, stop, options.encoding), options, stop);
    if (ext(input) == ".mn6" && fs::is_regular_file(input))
        input = input.parent_path();
    out.source_ = input;
    const bool directory = fs::is_directory(input);
    out.root_ = directory ? input : input.parent_path();
    std::vector<fs::path> drawings, sheets, exchanges, images, extra_images, sidecars;
    const bool associated_root = !directory && (ext(input) == ".sxf" || ext(input) == ".xdts") &&
                                 fs::is_regular_file(out.root_ / path_of(utf8(input.stem()) + ".mn6"));
    const bool single_sheet = !directory && (ext(input) == ".sxf" || ext(input) == ".xdts" || ats(input));
    // An explicitly selected loose sheet can live in Downloads. Only a known
    // cut root grants the same media scope as opening the folder itself.
    const bool cut_images =
        directory ||
        (single_sheet && (associated_root || fs::is_directory(fs::symlink_status(out.root_ / "Inbetween")) ||
                          fs::is_directory(fs::symlink_status(out.root_ / "Key Animation"))));
    std::map<fs::path, CelFolderIndex> folders;
    std::map<fs::path, std::string> display_names;
    auto collect = [&](const fs::path& file) {
        const auto type = ext(file);
        if (media::image_extension(file)) {
            out.image_files_.push_back(file);
            if (directory || single_sheet)
                if (auto page = sheet_image(out.root_, file))
                    out.sheet_images_.push_back(*page);
        }
        if (type == ".dga" || type == ".cel")
            drawings.push_back(file);
        else if (cut_io::drawing_file(file))
            images.push_back(file);
        else if (type == ".spider" || (options.decode_reference && media::image_extension(file)))
            extra_images.push_back(file);
        else if (type == ".sxf")
            sheets.push_back(file);
        else if (type == ".xdts")
            exchanges.push_back(file);
        else if (ats(file))
            sidecars.push_back(file);
        else if (ascii_lower(utf8(file.filename())) == "cfinfo.cf6") {
            if (!out.catalogs_.try_emplace(file.parent_path(), read_file(file)).second)
                throw std::invalid_argument("files.catalog_conflict");
        }
    };
    auto has_sheet = [](const fs::path& dir) {
        return std::ranges::any_of(fs::directory_iterator(dir), [](auto& child) {
            auto type = ext(child.path());
            return !child.is_symlink() && child.is_regular_file() && !utf8(child.path().filename()).starts_with('.') &&
                   (type == ".sxf" || type == ".xdts" || type == ".mn6" || ats(child.path()));
        });
    };
    if (directory || ext(input) == ".sxf" || ext(input) == ".xdts" || ats(input)) {
        // A directly selected sheet only discovers adjacent native banks.
        // Never treat a download folder containing unrelated cuts as one cut.
        std::vector<fs::path> pending{out.root_};
        while (!pending.empty()) {
            auto dir = std::move(pending.back());
            pending.pop_back();
            for (const auto& entry : fs::directory_iterator(dir)) {
                poll(stop);
                auto leaf = utf8(entry.path().filename());
                if (entry.is_symlink() || leaf == "__MACOSX" ||
                    (leaf.starts_with('.') && !(entry.is_regular_file() && cut_io::dot_artwork(leaf))))
                    continue;
                if (entry.is_directory()) {
                    if (!cut_images && dir == out.root_ && !category(entry.path()) && !common_bank(entry.path()) &&
                        !layout_bank(entry.path()) && !sheet_folder(ascii_lower(leaf))) {
                        if (!associated_root || !fs::is_regular_file(entry.path() / "cfinfo.cf6"))
                            continue;
                    }
                    if (!has_sheet(entry.path()))
                        pending.push_back(entry.path());
                } else if (entry.is_regular_file() &&
                           (directory || dir != out.root_ || entry.path() == input ||
                            (media::image_extension(entry.path()) &&
                             (cut_images || (single_sheet && sheet_image(out.root_, entry.path()))))))
                    collect(entry.path());
            }
        }
    } else
        collect(input);
    if (!directory && (ext(input) == ".sxf" || ext(input) == ".xdts" || ats(input)))
        out.sheet_path_ = input;
    else if (sheets.size() == 1)
        out.sheet_path_ = sheets.front();
    else if (sheets.empty() && exchanges.size() == 1)
        out.sheet_path_ = exchanges.front();
    else if (!sheets.empty() || !exchanges.empty())
        throw std::invalid_argument("Multiple sheets. Open the intended SXF or XDTS file.");
    else if (sidecars.size() == 1)
        out.sheet_path_ = sidecars.front();
    else if (!sidecars.empty())
        throw std::invalid_argument("Select the intended .ats.json file.");
    // Directory iteration order cannot select the code page of a CF06.
    // Only consider the associated MN6 after the intended sheet is known.
    if (options.encoding.code_page == 65001 && (!out.sheet_path_.empty() || directory)) {
        auto metadata = out.sheet_path_.empty() ? input / input.filename() : out.sheet_path_;
        metadata.replace_extension(".mn6");
        if (fs::is_regular_file(fs::symlink_status(metadata))) {
            out.native_root_ = std::make_shared<const Bytes>(read_file(metadata));
            if (auto hint = cut_io::catalog_language(*out.native_root_))
                out.options_.encoding = options.encoding = *hint;
        }
    }
    for (const auto& [dir, catalog] : out.catalogs_) {
        auto index = load_native_cel_folder_index(catalog, stop, options.encoding);
        for (auto& row : index.entries) {
            auto name = cut_io::catalog_name(row.filename, dir, options.encoding);
            row.filename = std::move(name.file);
            if (row.filename != name.display)
                display_names.emplace(dir / path_of(row.filename), std::move(name.display));
            row.number = cut_io::catalog_text(row.number, options.encoding);
        }
        folders.emplace(dir, std::move(index));
    }
    if (!out.sheet_path_.empty()) {
        out.original_sheet_ = read_file(out.sheet_path_);
        if (ats(out.sheet_path_)) {
            out.production_ = Production::read(out.original_sheet_);
            out.production_path_ = out.sheet_path_;
            out.set_sheet(out.production_->make_sheet(options.encoding));
        } else if (ext(out.sheet_path_) == ".xdts") {
            out.set_sheet(import_xdts({std::move(out.original_sheet_), options.xdts_table}, options.encoding));
        } else
            out.set_sheet(ScoreDocument::open_bytes(out.sheet_path_, out.original_sheet_));
        if (!out.production_) {
            auto sidecar = out.sheet_path_;
            sidecar.replace_extension(".ats.json");
            try {
                if (!fs::is_symlink(sidecar) && fs::is_regular_file(sidecar))
                    out.attach_production(sidecar);
            } catch (const std::exception& e) {
                out.production_notice_ = e.what();
            }
        }
        if (options.history_depth)
            out.sheet()->set_history_limit(*options.history_depth);
    }
    std::ranges::sort(out.image_files_);
    std::ranges::sort(out.sheet_images_, page_before);
    auto metadata = directory && out.sheet_path_.empty() ? input / "retas-studio.msgpack"
                                                         : (out.sheet_path_.empty() ? input : out.sheet_path_);
    if (!directory || !out.sheet_path_.empty())
        metadata += ".retas.msgpack";
    out.metadata_ = ProjectMetadata::read(metadata);
    out.work_time_ms_ = out.metadata_.work_time_ms_;
    // Only associate files already admitted by this cut's discovery walk.
    // A relative path in metadata must never grant access outside the cut.
    std::map<fs::path, fs::path> edits;
    std::set<fs::path> linked;
    for (const auto& [from, to] : out.metadata_.picture_edits_) {
        auto src = out.root_ / path_of(from), dest = out.root_ / path_of(to);
        if (!media::editable_image(src) || (ext(dest) != ".clip" && ext(dest) != ".spider") ||
            !std::ranges::binary_search(out.image_files_, src) || !std::ranges::binary_search(out.image_files_, dest) ||
            !linked.insert(dest).second)
            continue;
        edits.emplace(src, dest);
    }
    const auto codecs = default_batch_image_codecs();
    // A CF06 cut can arrive with scans but no electronic timing. Loose
    // placement guides beside the banks still belong in the image browser.
    const bool film_catalog = std::ranges::any_of(folders, [&](const auto& item) {
        return !item.second.entries.empty() &&
               (item.first == out.root_ || !page_folder(ascii_lower(utf8(item.first.filename())))) &&
               !cut_io::reference_bank(item.first);
    });
    for (const auto& file : images) {
        auto it = folders.find(file.parent_path());
        // Permit newly added images inside a drawing bank. A loose image next
        // to an SXF is not part of a track unless its catalog registers it.
        auto filename = ascii_lower(utf8(file.filename()));
        const auto folder = file.parent_path();
        const bool in_bank = folder != out.root_ && (category(folder.parent_path()) || common_bank(folder) ||
                                                     common_bank(folder.parent_path()) || layout_bank(folder) ||
                                                     layout_bank(folder.parent_path()));
        if ((out.sheet_path_.empty() && (!directory || !film_catalog)) || in_bank ||
            (it != folders.end() &&
             std::ranges::any_of(it->second.entries, [&](auto& r) { return ascii_lower(r.filename) == filename; })))
            drawings.push_back(file);
    }
    // Layered supervisor drawings inside a film folder follow the same
    // discovery rules as PNGs. Loose illustrations stay in the browser.
    for (const auto& file : extra_images) {
        if (linked.contains(file))
            continue;
        auto index = folders.find(file.parent_path());
        const auto& folder = file.parent_path();
        const auto type = ext(file);
        // A detached Spider companion can remain in an exposure directory
        // after the scanned original is unlinked. Only a catalog entry or
        // the explicit mapping above may attach it to the timeline.
        const bool layered = type == ".clip" || type == ".psd" || type == ".psb";
        const bool in_bank = folder != out.root_ && (category(folder.parent_path()) || common_bank(folder) ||
                                                     common_bank(folder.parent_path()) || layout_bank(folder) ||
                                                     layout_bank(folder.parent_path()));
        if ((layered && in_bank) || (!directory && input == file) ||
            (index != folders.end() && std::ranges::any_of(index->second.entries, [&](const auto& entry) {
                 return ascii_lower(entry.filename) == ascii_lower(utf8(file.filename()));
             })))
            drawings.push_back(file);
    }
    if (directory && !out.sheet_images_.empty()) {
        std::set<fs::path> paper;
        for (const auto& page : out.sheet_images_)
            paper.insert(page.file);
        if (std::ranges::any_of(drawings, [&](const auto& path) { return !paper.contains(path); }))
            std::erase_if(drawings, [&](const auto& path) { return paper.contains(path); });
        else if (drawings.empty())
            for (const auto& page : out.sheet_images_)
                if (cut_io::drawing_file(page.file))
                    drawings.push_back(page.file);
    }
    std::sort(drawings.begin(), drawings.end());
    // Decode independent files concurrently. Publish documents in the original
    // sorted order so CF06 tie-breaking never depends on worker completion.
    struct Loaded {
        DocumentData data;
        ContentId revision{};
        std::shared_ptr<const Bytes> source;
        std::shared_ptr<const PictureEdit> picture;
    };
    std::vector<Loaded> loaded(drawings.size());
    std::atomic_size_t next{};
    std::stop_source cancel;
    std::stop_callback stop_load(stop, [&] { cancel.request_stop(); });
    std::mutex failure_mutex;
    std::exception_ptr failure;
    auto run = [&] {
        try {
            while (!cancel.stop_requested()) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= drawings.size())
                    return;
                const auto& file = drawings[index];
                const auto type = ext(file);
                auto& slot = loaded[index];
                if (type == ".cel" || type == ".dga") {
                    [[maybe_unused]] storage_detail::ProjectReadScope reading;
                    slot.data = decode_cel(read_file(file));
                } else {
                    const auto format = type.substr(1);
                    const auto* codec = codecs.find(format);
                    slot.source = std::make_shared<const Bytes>(read_file(file));
                    if (auto edit = edits.find(file); edit != edits.end()) {
                        auto bytes = std::make_shared<const Bytes>(read_file(edit->second));
                        if (ext(edit->second) == ".spider") {
                            auto saved = media::decode_spider(bytes, cancel.get_token());
                            slot.data = std::move(saved.drawing);
                            slot.picture = std::make_shared<const PictureEdit>(
                                PictureEdit{edit->second,
                                            std::move(bytes),
                                            {},
                                            {},
                                            std::make_shared<const media::SpiderFile>(std::move(saved.file))});
                        } else {
                            auto book = media::read_clip_still(edit->second, options.encoding);
                            if (!book || !book->still || book->requires_copy)
                                throw std::runtime_error("picture.invalidEdit");
                            slot.data = std::move(*book->still);
                            slot.picture = std::make_shared<const PictureEdit>(
                                PictureEdit{edit->second, std::move(bytes), std::move(book->source_layout)});
                        }
                    } else if (type == ".spider") {
                        slot.data = media::decode_spider(slot.source, cancel.get_token()).drawing;
                    } else if (codec && codec->decode) {
                        auto decoded = codec->decode(format, *slot.source, cancel.get_token());
                        slot.data = std::move(decoded.data);
                    } else if (options.decode_reference) {
                        slot.data = options.decode_reference(file);
                    } else
                        throw std::invalid_argument("Missing image decoder: " + format);
                    // Keep each imported JPEG/PNG only once. The worker decodes
                    // this immutable stream, including its RETAS resource
                    // directory, on a cache miss. Leave multi-plane assets alone.
                    if (!slot.picture && (format == "jpg" || format == "jpeg" || format == "png") &&
                        slot.data.layers.size() == 1 && slot.data.layers.front().planes.size() == 1 &&
                        slot.data.active_plane() && slot.data.active_plane()->raster) {
                        slot.data.encoded_reference = std::make_shared<const EncodedReference>(format, slot.source);
                        slot.data.active_plane()->raster->tiles.clear();
                    }
                }
                slot.revision = content_id(slot.picture  ? *slot.picture->bytes
                                           : slot.source ? *slot.source
                                                         : *slot.data.original);
            }
        } catch (...) {
            {
                std::lock_guard lock(failure_mutex);
                if (!failure)
                    failure = std::current_exception();
            }
            cancel.request_stop();
        }
    };
    {
        const auto hardware = std::max(1u, std::thread::hardware_concurrency());
        const auto parallelism = options.load_threads ? std::min(hardware, options.load_threads) : hardware;
        const auto count = std::min<std::size_t>(drawings.size(), parallelism);
        std::vector<std::jthread> pool;
        for (std::size_t n = 1; n < count; ++n) {
            try {
                pool.emplace_back(run);
            } catch (const std::system_error&) {
                break;
            }
        }
        run();
    }
    if (failure)
        std::rethrow_exception(failure);
    poll(stop);
    out.drawings_.reserve(drawings.size());
    for (std::size_t index = 0; index < drawings.size(); ++index) {
        poll(stop);
        const auto& file = drawings[index];
        auto& slot = loaded[index];
        out.append(std::move(slot.data), file, utf8(file.filename()));
        auto& item = out.drawings_.back();
        if (slot.source) {
            item.reference_only = !slot.picture;
            item.picture = std::move(slot.picture);
            item.source_image = std::move(slot.source);
        } else {
            cut_io::load_ink(item, out.encoding());
        }
        if (!item.ink_mismatch) {
            if (item.ink_source) {
                Writer revision;
                revision.raw(slot.revision);
                revision.raw(content_id(*item.ink_source));
                item.source_id = content_id(revision.data);
            } else
                item.source_id = slot.revision;
        }
        const auto folder = file.parent_path();
        item.track = folder == out.root_ ? "A" : utf8(folder.filename());
        if (folder != out.root_)
            item.bank = category(folder.parent_path());
        if (auto it = folders.find(folder); it != folders.end()) {
            for (const auto& record : it->second.entries)
                if (ascii_lower(record.filename) == ascii_lower(item.name)) {
                    if (item.registration)
                        throw std::invalid_argument("Ambiguous CF06 filename");
                    item.registration = std::size_t(&record - it->second.entries.data());
                    item.position = record.position;
                    item.number = record.number;
                }
        }
        if (!item.registration)
            item.number = cel_folder_number(item.name, {65001});
        if (auto it = display_names.find(file); it != display_names.end())
            item.name = it->second;
    }
    std::stable_sort(out.drawings_.begin(), out.drawings_.end(), [](const Drawing& a, const Drawing& b) {
        const auto dir = a.document->path.parent_path(), other = b.document->path.parent_path();
        if (dir != other)
            return dir < other;
        if (bool(a.registration) != bool(b.registration))
            return bool(a.registration);
        if (a.registration)
            return std::tie(a.position, a.registration) < std::tie(b.position, b.registration);
        const auto prefix = [](std::string_view label) {
            return drawing_number(label.substr(0, label.find_first_not_of("0123456789")));
        };
        auto x = prefix(a.number), y = prefix(b.number);
        if (bool(x) != bool(y))
            return bool(x);
        return std::tie(x, a.number) < std::tie(y, b.number);
    });
    if (!out.drawings_.empty()) {
        out.active_ = out.drawings_.front().id;
        // In flat RETAS deliveries the registered A/, B/, ... folders are
        // the animation bank when _pool/-Key/ holds the matching originals.
        std::set<std::string> originals;
        for (const auto& item : out.drawings_)
            if (item.bank == ScoreBank::Primary)
                originals.insert(ascii_lower(item.track));
        for (auto& item : out.drawings_)
            if (!item.bank && item.registration && item.document->path.parent_path().parent_path() == out.root_ &&
                originals.contains(ascii_lower(item.track)))
                item.bank = ScoreBank::Derived;
    }
    const bool standalone = !directory && (ext(input) == ".cel" || ext(input) == ".dga") && out.drawings_.size() == 1;
    if (!out.sheet() && !standalone && out.sheet_images_.empty())
        out.build_sequence_sheet();
    if (out.drawings_.empty() && !out.sheet() && !(directory && options.allow_empty_folder))
        throw std::invalid_argument("No readable CEL, DGA, SXF, ATS or XDTS in the selection");
    out.media_ = MediaTimeline::read(out.sheet_path_);
    if (out.sheet())
        out.restore_timelines(out.metadata_.timelines_);
    if (!out.sheet_path_.empty()) {
        out.cut_name_ = utf8(out.sheet_path_.stem());
        out.working_cut_ = ext(out.sheet_path_) == ".sxf" &&
                           fs::is_regular_file(out.root_ / path_of(out.cut_name_ + ".mn6")) &&
                           fs::is_directory(out.root_ / "Inbetween");
    } else if (directory)
        out.cut_name_ = utf8(input.filename());
    if (!out.cut_name_.empty()) {
        auto root_file = out.root_ / path_of(out.cut_name_ + ".mn6");
        if (!out.native_root_ && !fs::is_symlink(root_file) && fs::is_regular_file(root_file))
            out.native_root_ = std::make_shared<const Bytes>(read_file(root_file));
    }
    if (out.sheet() && out.drawings_.empty() && out.native_root_) {
        // Empty native cuts still carry their page size in the MN6 root.
        // Read only the size and dpi needed to create the first drawing.
        try {
            const auto& paper = decode_mn6_archive(*out.native_root_, stop).info.base;
            BaseInfo size;
            size.dpi = std::bit_cast<double>(paper.dpi_bits);
            for (int i = 0; i < 2; ++i) {
                const auto& dim = paper.lengths[i];
                size.lengths[i] = {std::bit_cast<double>(dim.value_bits), std::int32_t(dim.unit),
                                   std::bit_cast<double>(dim.dpi_bits)};
            }
            out.empty_canvas_ = make_document(size.width(), size.height(), 32, size.dpi).base;
            out.blank_ = true;
        } catch (const std::exception&) {
            // A sheet with unreadable paper metadata still opens as timing only.
            poll(stop);
        }
    }
    out.restore_mappings();
    out.load_light();
    return out;
}
std::optional<RootPicture> Project::root_picture(const fs::path& file) const {
    if (root_.empty() || file.parent_path() != root_ || !media::image_extension(file) ||
        ext(file) == ".cel" || ext(file) == ".dga" || !std::ranges::binary_search(image_files_, file))
        return {};
    // Consult the same in-project association as a registered scan. Resolve
    // both directions, so opening the companion never creates a second tab.
    for (const auto& [from, to] : metadata_.picture_edits_) {
        const auto source = root_ / path_of(from), target = root_ / path_of(to);
        if ((source != file && target != file) || source.parent_path() != root_ || target.parent_path() != root_ ||
            !media::editable_image(source) || (ext(target) != ".spider" && ext(target) != ".clip") ||
            !std::ranges::binary_search(image_files_, source) || !std::ranges::binary_search(image_files_, target))
            continue;
        return RootPicture{source, target};
    }
    return RootPicture{file, file};
}

Project Project::read_root_picture(const RootPicture& paths, OpenOptions options, std::stop_token stop) {
    if (paths.source.parent_path() != paths.working.parent_path() ||
        !fs::is_regular_file(fs::symlink_status(paths.source)) ||
        !fs::is_regular_file(fs::symlink_status(paths.working)))
        throw std::invalid_argument("files.changed");
    auto result = open(paths.working, options, stop);
    if (result.sheet()) {
        if (paths.source != paths.working)
            throw std::invalid_argument("picture.invalidEdit");
        return result;
    }
    if (!result.editable())
        throw std::invalid_argument("picture.invalidEdit");
    auto& drawing = *std::ranges::find(result.drawings_, result.active_id(), &Drawing::id);
    auto& doc = *drawing.document;
    PictureEdit edit;
    edit.file = paths.working;
    auto properties = std::make_shared<ImportedAnimation>();
    if (result.clip_file() || result.spider_file()) {
        *properties = result.clip_book(ScoreBank::Derived);
        properties->still.reset();
        edit.layout = result.clip_layout_;
        edit.spider = result.spider_;
        edit.bytes = result.spider_ ? result.spider_->bytes : result.clip_bytes_;
    } else if (result.psd_bytes_)
        edit.bytes = result.psd_bytes_;
    else if (!media::editable_image(paths.working))
        throw std::invalid_argument("picture.invalidEdit");
    drawing.source_image = paths.source == paths.working && edit.bytes
                               ? edit.bytes
                               : std::make_shared<const Bytes>(read_file(paths.source));
    if (result.clip_copy_required_) {
        edit.bytes.reset();
        edit.layout.reset();
        result.simplified_picture_ = true;
    }
    if (!edit.bytes)
        edit.file.replace_extension(".spider");
    edit.still_properties = std::move(properties);
    doc.path = paths.source;
    drawing.name = utf8(paths.source.filename());
    drawing.picture = std::make_shared<const PictureEdit>(std::move(edit));
    drawing.track.clear();
    drawing.number.clear();
    drawing.bank.reset();
    drawing.position = 0;
    drawing.registration.reset();
    drawing.pending_registration = false;
    return result;
}

DrawingId Project::attach_root_picture(Project&& single) {
    if (single.sheet() || !single.active_id() || !single.active().root_picture())
        throw std::invalid_argument("picture.invalidEdit");
    auto& item = *std::ranges::find(single.drawings_, single.active_id(), &Drawing::id);
    const auto& path = item.document->path;
    const auto location = root_picture(path);
    if (!location || location->source != path || item.picture->file.parent_path() != root_)
        throw std::invalid_argument("files.changed");
    auto known = std::ranges::find_if(drawings_, [&](const auto& d) { return d.document->path == path; });
    if (known != drawings_.end() && !known->reference_only)
        return known->id;
    if (!item.picture->bytes) {
        auto working = std::make_shared<PictureEdit>(*item.picture);
        // A same-stem file belongs to this scan only when explicitly linked.
        for (unsigned n = 2; std::ranges::binary_search(image_files_, working->file) ||
                             std::ranges::any_of(drawings_, [&](const Drawing& d) {
                                 return d.picture && d.picture->file == working->file;
                             }); ++n)
            working->file = root_ / path_of(utf8(path.stem()) + "-" + std::to_string(n) + ".spider");
        item.picture = std::move(working);
    }
    if (known != drawings_.end()) {
        if (known->bank || known->registration || known->pinned || known->document->modified())
            throw std::invalid_argument("files.changed");
        item.id = known->id;
        *known = std::move(item);
        return known->id;
    }
    drawings_.push_back(std::move(item));
    return drawings_.back().id;
}
bool Project::edit_picture(DrawingId id) {
    auto it = std::ranges::find(drawings_, id, &Drawing::id);
    if (it == drawings_.end() || !it->reference_only || !it->source_image || it->pinned || root_.empty())
        return false;
    auto& doc = *it->document;
    auto type = ext(doc.path);
    if (!media::editable_image(doc.path) || type == ".psd" || type == ".psb" ||
        std::ranges::find(sheet_images_, doc.path, &SheetImage::file) != sheet_images_.end())
        return false;
    auto data = doc.data.materialize_reference();
    if (!data.active_plane() || !data.active_plane()->raster || !data.active_plane()->raster->can_edit())
        return false;
    auto working = doc.path;
    working.replace_extension(".spider");
    // A pre-existing same-stem Spider file is a different document unless it was
    // explicitly linked by the cut. Never silently claim or replace it.
    for (std::size_t n = 2;
         std::ranges::find(image_files_, working) != image_files_.end() ||
         std::ranges::any_of(drawings_,
                             [&](const auto& other) { return other.picture && other.picture->file == working; });
         ++n)
        working = doc.path.parent_path() / path_of(utf8(doc.path.stem()) + "-" + std::to_string(n) + ".spider");
    auto picture =
        std::make_shared<const PictureEdit>(PictureEdit{std::move(working), {}, {}, doc.data.encoded_reference});
    data.original.reset();
    data.original_content.reset();
    doc.data = std::move(data);
    it->picture = std::move(picture);
    it->reference_only = false;
    return true;
}
bool Project::edited_pictures() const {
    return std::ranges::any_of(drawings_, [](const Drawing& d) { return d.picture && d.document->modified(); });
}
void Project::bind_member(std::shared_ptr<StarPackage> package) {
    const auto& file = source_.empty() ? imported_from_ : source_;
    if (!package || !package->contains(file) || (!clip_file() && !spider_file() && !media::editable_image(file)))
        throw std::invalid_argument("star.name");
    member_package_ = std::move(package);
}
fs::path Project::picture_target() const {
    if (imported_from_.empty() || sheet() || !editable() || !active().document->path.empty() ||
        !media::editable_image(imported_from_))
        return {};
    if (psd_bytes_)
        return imported_from_;
    auto path = imported_from_;
    return path.replace_extension(".spider");
}
std::future<CutDelivery> Project::publish_psd() const {
    if (!psd_bytes_ || picture_target() != imported_from_)
        throw std::invalid_argument("save.invalidTarget");
    const auto& doc = *active().document;
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_floating_transform() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        throw std::logic_error("session.finish_tool");
    return std::async(std::launch::async, [key = key(active_id()), path = imported_from_, data = doc.data,
                                           original = psd_bytes_, member = member_package_, code = encoding()] {
        CutDelivery result;
        result.working = true;
        result.project_file = path;
        result.saved.emplace_back().key = key;
        result.psd_bytes = std::make_shared<const Bytes>(media::write_psd(data, *original, code));
        if (member)
            member->put_matching(path, *result.psd_bytes, original.get());
        else
            storage_detail::write_matching(path, *result.psd_bytes, original.get());
        return result;
    });
}
ProjectMetadata Project::timed_metadata() const {
    auto copy = metadata_;
    copy.work_time_ms_ = work_time_ms_;
    return copy;
}
std::shared_ptr<ProjectMetadata> Project::member_time(const fs::path& target) const {
    if (work_time_ms_ <= metadata_.work_time_ms_ || metadata_.path_.empty() || root_.empty() ||
        (!folder_project() && sheet_path_.empty()) || clip_file() || spider_file())
        return {};
    const auto relative = target.lexically_relative(root_);
    if (relative.empty() || relative.has_root_path() || *relative.begin() == "..")
        return {};
    return std::make_shared<ProjectMetadata>(timed_metadata());
}
void Project::accept_time(std::shared_ptr<ProjectMetadata> saved) {
    if (saved && saved->path_ == metadata_.path_ && saved->work_time_ms_ > metadata_.work_time_ms_) {
        metadata_.original_ = std::move(saved->original_);
        metadata_.work_time_ms_ = saved->work_time_ms_;
        work_time_ms_ = std::max(work_time_ms_, saved->work_time_ms_);
    }
}
void Project::save_profile(const fs::path& file, const ColorProfile& settings) {
    if (ext(file) != ".msgpack")
        throw std::invalid_argument("Choose a .msgpack project metadata file");
    auto next = timed_metadata();
    if (package_ && package_->contains(file))
        package_->write_profile(file, next, settings);
    else
        next.write(file, settings);
    metadata_ = std::move(next);
}
WrittenDrawing cut_io::native_snapshot(DrawingKey key, DocumentData data, fs::path path,
                                       std::optional<NativePreviewOptions> cached,
                                       std::optional<bool> minimum_line_width) {
    const auto expected = data.original;
    NativePreviewOptions preview{};
    if (data.dga) {
        if (cached)
            preview = *cached;
        else if (const auto& source = data.original_content; source && source->original == expected) {
            preview.v5_compatible = source->preview.size() >= 2 && Reader(source->preview).u16() == 8;
            if (!minimum_line_width) {
                if (auto match = match_dga_preview(*source))
                    preview = *match;
            }
        }
        if (minimum_line_width)
            preview.minimum_line_width = *minimum_line_width;
        preview.drawing_plane_inks = true;
    }
    data.original.reset();
    data.original_content.reset();
    storage_detail::optimize(data);
    data.original = std::make_shared<const Bytes>(encode_cel(data, SavePolicy::LegacyCanonical, false, {}, preview));
    auto snapshot = std::make_shared<const DocumentData>(std::move(data));
    auto name = utf8(path.filename());
    std::shared_ptr<const Bytes> ink;
    auto record = brush::encode_ink(*snapshot);
    if (!record.empty())
        ink = std::make_shared<const Bytes>(std::move(record));
    return {key, std::move(path), std::move(name), std::move(snapshot), std::move(ink), preview};
}
void Project::save(DrawingId id, const fs::path& file) {
    finish_save(save_async(id, file).get());
}
std::future<WrittenDrawing> Project::save_async(DrawingId id, const fs::path& file,
                                                std::optional<bool> minimum_line_width, bool replace_current) {
    if (drawing(id).reference_only)
        throw std::invalid_argument("Reference images are read-only");
    const auto& doc = *drawing(id).document;
    check_flattened_target(std::span(&drawing(id), 1));
    if (ext(file) != (doc.data.dga ? ".dga" : ".cel"))
        throw std::invalid_argument("Save the drawing in its native format");
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_vanishing_point_move() ||
        doc.has_floating_transform() || doc.has_text_preview())
        throw std::logic_error("Finish the active tool before saving");
    auto dest = fs::absolute(file).lexically_normal();
    return std::async(std::launch::async, [key = key(id), clock = member_time(dest), path = std::move(dest),
                                           prior = doc.path, data = doc.data, package = package_,
                                           old_ink = drawing(id).ink_source, cached = drawing(id).saved_preview,
                                           minimum_line_width, replace_current]() mutable {
        auto expected = data.original;
        const bool replacing = !prior.empty() && path == fs::absolute(prior).lexically_normal();
        if (replace_current) {
            if (!replacing || package || fs::is_symlink(fs::symlink_status(path)))
                throw std::invalid_argument("save.invalidTarget");
            expected = fs::exists(path) ? std::make_shared<const Bytes>(read_file(path)) : nullptr;
        } else
            check_target(path, prior, expected.get());
        auto result = cut_io::native_snapshot(key, std::move(data), path, cached, minimum_line_width);
        result.clock_metadata = std::move(clock);
        if (package && package->contains(path)) {
            package->write_drawing(result, replacing ? old_ink.get() : nullptr);
            return result;
        }
        if (result.clock_metadata)
            result.clock_metadata->write_time(result.clock_metadata->path());
        cut_io::publish_native(result, replacing ? expected.get() : nullptr, replacing ? old_ink.get() : nullptr);
        return result;
    });
}
bool Project::finish_save(WrittenDrawing result) {
    accept_time(std::move(result.clock_metadata));
    auto it = std::ranges::find(drawings_, result.key.id, &Drawing::id);
    if (it == drawings_.end())
        return false;
    if (result.picture) {
        const auto path = it->document->path;
        const bool clean = it->document->accept_saved_snapshot(result.key.generation, {}, {});
        it->document->path = path;
        it->picture = std::move(result.picture);
        if (it->picture->file == path)
            it->source_image = it->picture->bytes;
        note_file(it->picture->file);
        return clean;
    }
    if (it->picture)
        return current(result.key);
    // An explicit DGA/CEL export from a package must never redirect later
    // drawing saves to a path outside the package.
    if (clip_file() || spider_file() || (package_ && !package_->contains(result.path)))
        return current(result.key);
    if (drawings_.size() == 1 && sheet_path_.empty() && (source_.empty() || source_ == it->document->path))
        source_ = result.path;
    const bool clean =
        it->document->accept_saved_snapshot(result.key.generation, std::move(result.path), std::move(result.baseline));
    it->ink_source = std::move(result.ink);
    it->ink_mismatch = false;
    it->saved_preview = result.preview;
    it->name.swap(result.name);
    if (it->pending_registration &&
        (!working_cut_ || it->document->path.parent_path() != root_ / native_directory(*it)))
        it->pending_registration = false;
    return clean;
}
std::future<void> Project::export_png(DrawingId id, const fs::path& file) const {
    if (ext(file) != ".png")
        throw std::invalid_argument("Choose a new PNG filename");
    const auto& doc = *drawing(id).document;
    if (doc.has_floating_selection() || doc.has_frame_move() || doc.has_vanishing_point_move() ||
        doc.has_floating_transform() || doc.has_text_preview())
        throw std::logic_error("Finish the tool before exporting");
    return std::async(std::launch::async,
                      [target = fs::absolute(file), data = doc.data, icc = metadata_.color().working]() mutable {
                          check_target(target, {}, nullptr);
                          for (auto& layer : data.layers)
                              resolve_drawing_inks(layer);
                          auto rendered = render_retas_image_base(data, 32);
                          PngSettings settings;
                          settings.icc = icc;
                          auto bytes = encode_png(rendered, settings);
                          storage_detail::write_new_checked(target, bytes, {});
                      });
}
std::future<WrittenSheet> Project::save_sheet_async(const fs::path& path, bool replace_current) const {
    if (!sheet() || ext(path) != ".sxf")
        throw std::invalid_argument("Select an SXF path");
    auto target = fs::absolute(path).lexically_normal();
    return std::async(std::launch::async,
                      [clock = member_time(target), target = std::move(target), package = package_,
                       production = production_, encoding = encoding(), prior = sheet_path_, expected = original_sheet_,
                       replace_current, doc = std::make_unique<ScoreDocument>(sheet()->snapshot_for_save())]() mutable {
                          if (replace_current) {
                              if (target != prior || package || !fs::is_regular_file(fs::symlink_status(target)))
                                  throw std::invalid_argument("save.invalidTarget");
                              expected = read_file(target);
                          } else
                              check_target(target, prior, &expected);
                          if (package && package->contains(target)) {
                              auto bytes = encode_score(doc->data());
                              doc->accept_saved_copy(doc->content_revision(), target);
                              package->put(target, bytes, clock.get());
                              return WrittenSheet{std::move(target), std::move(doc), std::move(bytes),
                                                  std::move(clock)};
                          }
                          if (production)
                              production->check_native_write(doc->data(), encoding);
                          if (clock)
                              clock->write_time(clock->path());
                          auto bytes = doc->save_matching(target, target == prior ? &expected : nullptr);
                          return WrittenSheet{std::move(target), std::move(doc), std::move(bytes), std::move(clock)};
                      });
}
bool Project::finish_sheet(WrittenSheet result) {
    accept_time(std::move(result.clock_metadata));
    if (!sheet() || !result.snapshot)
        throw std::logic_error("No matching sheet");
    if (clip_file() || (timeline_count() > 1 && result.path != sheet_path_) ||
        (package_ && !package_->contains(result.path)))
        return sheet()->content_revision() == result.snapshot->content_revision();
    auto clean = sheet()->accept_saved_snapshot(*result.snapshot);
    original_sheet_ = std::move(result.bytes);
    sheet_path_ = std::move(result.path);
    return clean;
}
void Project::save_sheet(const fs::path& path) {
    if (sheet() && path == sheet_path_ && (!track_folders_.empty() || published_production_)) {
        finish_cut(publish_cut(source_, timeline_info(current_timeline()).bank, true).get());
        return;
    }
    finish_sheet(save_sheet_async(path).get());
}
void Project::export_sheet(const fs::path& path, ScoreBank bank, bool preserve_template) const {
    if (!sheet() || ext(path) != ".xdts")
        throw std::invalid_argument("Select an XDTS path");
    check_target(path, {}, nullptr);
    storage_detail::write_new_checked(path,
                                      export_xdts(*sheet(), bank, encoding(),
                                                  preserve_template ? sheet()->exchange_source(bank) : nullptr,
                                                  utf8(path.stem())),
                                      {});
}
bool Project::import_sheet(const XdtsSource& source, ScoreBank bank) {
    if (!sheet())
        throw std::logic_error("No active sheet");
    return apply_xdts(*sheet(), bank, source, encoding());
}
std::future<WrittenProduction> Project::save_production_async(WorkEdits changes, fs::path copy) const {
    if (!sheet())
        throw std::logic_error("work.need_sheet");
    const bool replace = copy.empty() && production_.has_value();
    auto path = replace ? production_path_ : std::move(copy);
    if (path.empty() && !production_ && !sheet_path_.empty()) {
        path = sheet_path_;
        path.replace_extension(".ats.json");
    } else if (path.empty() && !production_ && clip_file()) {
        path = source_;
        path.replace_extension(".ats.json");
    }
    if (path.empty() || !ats(path))
        throw std::invalid_argument("work.need_path");
    path = fs::absolute(path).lexically_normal();
    if (production_ && (!changes.drawings.empty() || !changes.changes.empty())) {
        auto unmatched = changes.drawings;
        for (const auto& [id, _] : changes.changes)
            unmatched.insert(id);
        for (auto& t : production_->tasks(sheet()->data(), encoding()))
            if (t.matched)
                unmatched.erase(t.drawing.id);
        if (!unmatched.empty())
            throw std::logic_error("work.stale");
    }
    std::optional<ScoreData> sheet;
    if (!production_)
        sheet = this->sheet()->data();
    auto title = cut_name_.empty() ? utf8(path.stem().stem()) : cut_name_;
    return std::async(std::launch::async, [package = package_ ? package_ : member_package_, prior = production_,
                                           edits = std::move(changes), sheet = std::move(sheet), enc = encoding(),
                                           replace, published = published_production_, title = std::move(title),
                                           path = std::move(path)]() mutable {
        auto source = replace && published ? *published
                      : prior              ? *prior
                                           : Production::from_sheet(*sheet, enc, std::move(title));
        if (!edits.new_sheet_cells.empty()) {
            if (!sheet || prior || !edits.complete)
                throw std::logic_error("work.stale");
            const auto grid = source.progress(*sheet, enc);
            for (const auto& [t, f] : edits.new_sheet_cells) {
                const auto* task = grid.at(t, f);
                if (!task)
                    throw std::logic_error("work.stale");
                edits.drawings.insert(task->id);
            }
        }
        auto bytes = source.apply(edits);
        auto updated = Production::read(bytes);
        if (replace) {
            if (!fs::is_regular_file(fs::symlink_status(path)) || read_file(path) != source.original())
                throw std::runtime_error("work.conflict");
            if (package && package->contains(path))
                package->put(path, bytes);
            else
                storage_detail::write_matching(path, bytes, &source.original());
        } else {
            if (fs::symlink_status(path).type() != fs::file_type::not_found)
                throw std::runtime_error("work.exists");
            if (package && package->contains(path))
                package->put(path, bytes);
            else
                storage_detail::write_new_checked(path, bytes, {});
        }
        return WrittenProduction{std::move(path), std::move(prior), std::move(updated)};
    });
}
void Project::finish_production(WrittenProduction result) {
    if (production_.has_value() != result.previous.has_value() ||
        (production_ && !production_->same_source(*result.previous)))
        throw std::logic_error("work.changed");
    if (result.path == sheet_path_)
        original_sheet_ = result.updated.original();
    if (published_production_ && production_path_ == result.path) {
        auto updated = result.updated.with_tracks(published_production_->track_names(), production_->track_names());
        published_production_ = std::move(result.updated);
        production_ = std::move(updated);
    } else {
        published_production_.reset();
        production_ = std::move(result.updated);
    }
    production_path_ = std::move(result.path);
    production_notice_.clear();
}
void Project::attach_production(const fs::path& source, std::string_view expected_project) {
    if (!sheet() || !ats(source))
        throw std::invalid_argument("Choose a .ats.json sidecar for an open sheet");
    auto parsed = Production::read(read_file(source));
    if (!expected_project.empty() && parsed.project_id() != expected_project)
        throw std::invalid_argument("ATS project ID differs from the attached project");
    auto path = fs::absolute(source).lexically_normal();
    if (published_production_ && path == production_path_ && !parsed.fits(sheet()->data(), encoding())) {
        if (parsed.original() == published_production_->original())
            return;
        auto next = parsed.merge_tracks(*published_production_, *production_);
        if (!next.fits(sheet()->data(), encoding()))
            throw std::invalid_argument("work.conflict");
        published_production_ = std::move(parsed);
        production_ = std::move(next);
        production_notice_.clear();
        return;
    }
    if (!parsed.fits(sheet()->data(), encoding()))
        throw std::invalid_argument("ATS layer order, duration or fps differs from the sheet");
    published_production_.reset();
    if (production_ && path == production_path_ && parsed.original() == production_->original()) {
        // A companion also observes STAR's own writes on disk. Keep the
        // immutable source so a verified echo cannot issue another revision.
        production_notice_.clear();
        return;
    }
    production_path_ = std::move(path);
    production_ = std::move(parsed);
    production_notice_.clear();
}
void Project::export_assignment(const fs::path& target, std::size_t track, std::size_t frame, std::string_view id,
                                const std::optional<std::string>& assignee, bool complete) {
    if (!production_ || !sheet() || !ats(target))
        throw std::invalid_argument("Choose a new .ats.json file");
    auto current = production_->assignment(sheet()->data(), encoding(), track, frame);
    if (!current || current->id != id)
        throw std::invalid_argument("The exposure no longer matches this ATS drawing");
    check_target(target, {}, nullptr);
    auto data = production_->edited(id, assignee, complete);
    auto next = Production::read(data);
    storage_detail::write_new_checked(target, data, {});
    production_path_ = fs::absolute(target).lexically_normal();
    production_ = std::move(next);
}
}  // namespace retas::studio
