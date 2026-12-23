#include "stage_catalog.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <mutex>
#include <set>

namespace retas::studio::media {
namespace {
using Json = nlohmann::ordered_json;
std::mutex writer;
void check(bool ok) {
    if (!ok)
        throw std::runtime_error("versions.badLibrary");
}
fs::path index_file(const fs::path& folder) {
    auto path = folder / "stage-references.msgpack";
    check(!fs::is_symlink(path));
    return path;
}
std::string cut_key(const fs::path& cut) {
    auto path = fs::absolute(cut).lexically_normal();
#ifdef RETAS_MOBILE
    if (auto* home = std::getenv("HOME")) {
        auto local = path.lexically_relative(home);
        if (!local.empty() && *local.begin() != "..")
            return "~/" + utf8(local);
    }
#endif
    return utf8(path);
}
Json read_index(const fs::path& file, Bytes& original) {
    if (!fs::exists(file))
        return {{"version", 1}, {"projects", Json::object()}};
    original = read_file(file);
    auto root = Json::from_msgpack(original);
    check(root.at("version") == 1 && root.at("projects").is_object());
    return root;
}
std::vector<fs::path> source_files(const fs::path& path, std::error_code& ec) {
    std::vector<fs::path> files;
    const auto type = fs::symlink_status(path);
    if (fs::is_directory(type)) {
        for (fs::recursive_directory_iterator entry(path, fs::directory_options::skip_permission_denied, ec), end;
             !ec && entry != end; entry.increment(ec)) {
            const auto& file = entry->path();
            const bool hidden = utf8(file.filename()).starts_with('.');
            if (hidden || entry.depth() >= 8)
                entry.disable_recursion_pending();
            if (!hidden && image_extension(file) && fs::is_regular_file(entry->symlink_status()))
                files.push_back(file);
        }
        std::ranges::sort(files);
    } else if (image_extension(path) && fs::is_regular_file(type)) {
        files.push_back(path);
    }
    return files;
}
bool one_of(std::string_view text, std::string_view suffixes) {
    while (!suffixes.empty()) {
        const auto last = suffixes.find_first_of(",; \t");
        auto token = suffixes.substr(0, last);
        if (!token.empty() && text == ascii_lower(std::string(token)))
            return true;
        if (last == suffixes.npos)
            break;
        suffixes.remove_prefix(last + 1);
    }
    return false;
}
}  // namespace
std::vector<StageLink> StageCatalog::read_links(const fs::path& folder, const fs::path& cut) {
    if (cut.empty() || folder.empty())
        return {};
    std::lock_guard guard(writer);
    Bytes original;
    auto root = read_index(index_file(folder), original);
    const auto& cuts = root.at("projects");
    auto found = cuts.find(cut_key(cut));
    if (found == cuts.end())
        return {};
    check(found->is_array());
    std::vector<StageLink> result;
    for (const auto& row : *found) {
        const auto path = row.at("source").get<std::string>();
        StageLink link{path_of(path)};
        check(path.find('\0') == path.npos && link.file.is_absolute() && link.file == link.file.lexically_normal());
        if (row.contains("bookmark")) {
            const auto& locator = row.at("bookmark").get_binary();
            link.bookmark.assign(locator.begin(), locator.end());
        }
        if (row.contains("role")) {
            auto role = row.at("role").get<std::int64_t>();
            check(role >= 0 && role < int(film_stage_count));
            link.role = FilmStage(role);
        }
        result.push_back(std::move(link));
    }
    return result;
}
void StageCatalog::save_links(const fs::path& folder, const fs::path& cut, std::span<const StageLink> links) {
    if (cut.empty() || folder.empty())
        return;
    std::lock_guard guard(writer);
    fs::create_directories(folder);
    auto file = index_file(folder);
    Bytes original;
    auto root = read_index(file, original);
    auto rows = Json::array();
    for (const auto& link : links) {
        check(link.file.is_absolute() && link.file == link.file.lexically_normal());
        Json row{{"source", utf8(link.file)}};
        if (!link.bookmark.empty())
            row["bookmark"] = Json::binary({link.bookmark.begin(), link.bookmark.end()});
        if (link.role)
            row["role"] = int(*link.role);
        rows.push_back(std::move(row));
    }
    if (links.empty())
        root["projects"].erase(cut_key(cut));
    else
        root["projects"][cut_key(cut)] = std::move(rows);
    auto next = Json::to_msgpack(root);
    storage_detail::write_matching(file, Bytes(next.begin(), next.end()), original.empty() ? nullptr : &original);
}
FilmStage StageCatalog::classify(const fs::path& path, const std::array<std::string, 3>& suffixes) {
    auto stem = ascii_lower(utf8(path.stem()));
    auto last = stem.find_last_of("0123456789");
    auto token = last == stem.npos ? stem : stem.substr(last + 1);
    const auto pos = token.find_first_not_of("_-. ");
    if (pos != token.npos)
        token.erase(0, pos);
    for (int pass = 0; pass < 2; ++pass) {
        if (token == "lo" || token == "layout")
            return FilmStage::Layout;
        for (unsigned i = 0; i < suffixes.size(); ++i)
            if (one_of(token, suffixes[i]))
                return FilmStage(unsigned(FilmStage::Supervisor) + i);
        if (pass || !token.ends_with('r'))
            break;
        token.pop_back();
        while (!token.empty() && std::string_view("_.- ").find(token.back()) != std::string_view::npos)
            token.pop_back();
    }
    auto folder = ascii_lower(utf8(path.parent_path().filename()));
    if (folder == "lo" || folder == "layout")
        return FilmStage::Layout;
    if (folder == "inbetween" || ascii_lower(utf8(path.parent_path().parent_path().filename())) == "inbetween")
        return FilmStage::Animation;
    return FilmStage::Key;
}
fs::path StageCatalog::keep_source(const fs::path& source, const fs::path& destination) {
    const auto name = source.filename();
    if (name.empty() || name == "." || name == "..")
        throw std::invalid_argument("reference.unsupported");
    // Pick exactly the same visible images as the indexer. Folder structure
    // matters for role detection, including folders named LO and Inbetween.
    std::error_code ec;
    const auto files = source_files(source, ec);
    if (ec)
        throw std::system_error(ec);
    if (files.empty())
        throw std::invalid_argument("browser.no_files");
    fs::create_directories(destination.parent_path());
    if (!fs::create_directory(destination))
        throw std::runtime_error("picture.noAccess");
    try {
        const auto stored = destination / name;
        for (const auto& input : files) {
            const auto path = input == source ? stored : stored / input.lexically_relative(source);
            fs::create_directories(path.parent_path());
            fs::copy_file(input, path);
        }
        return stored;
    } catch (...) {
        fs::remove_all(destination, ec);
        throw;
    }
}
StageCatalog StageCatalog::scan(std::vector<StageLink> links, const std::array<std::string, 3>& suffixes) {
    StageCatalog out;
    out.links = std::move(links);
    std::set<fs::path> existing;
    for (std::size_t i = 0; i < out.links.size(); ++i) {
        const auto& item = out.links[i];
        try {
            auto access = resolve(item.file, item.bookmark);
            const auto& path = access.file;
            std::error_code ec;
            auto files = source_files(path, ec);
            if (ec || files.empty())
                out.unavailable.push_back(utf8(path.filename()));
            for (const auto& file : files) {
                if (!existing.insert(file).second)
                    continue;
                auto title = utf8(file == path ? file.filename() : file.lexically_relative(path));
                StageFile next{i, {file, access.scope}, title, item.role.value_or(classify(file, suffixes))};
                try {
                    next.layers = layer_catalog(file);
                } catch (const std::bad_alloc&) {
                    throw;
                } catch (const std::exception&) {
                    out.unavailable.push_back(title);
                }
                out.files.push_back(std::move(next));
            }
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception&) {
            out.unavailable.push_back(utf8(item.file.filename()));
        }
    }
    return out;
}
std::optional<StagePage> StageCatalog::exposure(std::size_t file, std::size_t lane, std::size_t frame,
                                                unsigned fps) const {
    const auto& book = files.at(file).layers;
    if (lane >= book.timeline.size())
        return {};
    if (!fps)
        fps = book.fps;
    if (!fps || !book.fps || frame >= std::uint64_t(book.frames) * fps)
        return {};
    auto at = std::uint64_t(frame) * book.fps / fps;
    if (at >= book.frames)
        return {};
    const auto* held = book.timeline[lane].at(unsigned(at));
    if (!held || !held->image)
        return {};
    return StagePage{file, held->image};
}
spiderui::Picture StageCatalog::load(const Access& access, std::int64_t layer) {
    if (!fs::is_regular_file(fs::symlink_status(access.file)))
        throw std::runtime_error("reference.missing");
    if (layer)
        return reference_layer(access.file, layer);
    return decode_image(access.file).picture;
}
}  // namespace retas::studio::media
