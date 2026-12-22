#include "app.hpp"
#include "media_links.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>

namespace retas::studio {
namespace {
// A grant belongs to this installation and this named source. The read path
// is kept separate from the cross-platform link authored in the document.
std::string document_key(const fs::path& path) {
    auto name = utf8(path.lexically_normal());
    constexpr std::string_view cloud = "com~apple~CloudDocs/";
    constexpr std::string_view container = "/Library/Mobile Documents/";
    auto where = name.find(container);
    if (where != name.npos && name.substr(where + container.size()).starts_with(cloud))
        return name.substr(where + container.size());
#ifdef RETAS_MOBILE
    auto settings = Preferences::default_path();
    auto local = settings.empty()
                     ? fs::path{}
                     : path.lexically_relative(settings.parent_path().parent_path().parent_path().parent_path());
    if (!local.empty() && *local.begin() == "Documents")
        return "~/" + utf8(local);
#endif
    return name;
}
using Json = nlohmann::json;
struct LocalLinks {
    fs::path file;
    Bytes bytes;
    Json table = Json::object();
    explicit LocalLinks(const fs::path& settings) : file(settings) {
        file.replace_extension(".media-access.msgpack");
        if (fs::is_regular_file(fs::symlink_status(file))) {
            bytes = read_file(file);
            table = Json::from_msgpack(bytes);
            if (!table.is_object())
                throw std::runtime_error("media.invalid");
        }
    }
    void save() {
        const auto data = Json::to_msgpack(table);
        fs::create_directories(file.parent_path());
        storage_detail::write_matching(file, data, bytes.empty() ? nullptr : &bytes);
    }
};
}  // namespace

void carry_media_access(const fs::path& settings, const fs::path& source, const fs::path& destination,
                        const MediaTimeline& media) {
    if (settings.empty() || source.empty() || destination.empty() || source == destination)
        return;
    if (std::ranges::none_of(media.all_tracks(), [](auto& t) { return !t.embedded && t.local; }))
        return;
    LocalLinks links(settings);
    auto found = links.table.find(document_key(source));
    if (found == links.table.end())
        return;
    bool changed = false;
    for (auto& t : media.all_tracks())
        if (!t.embedded && t.local) {
            auto key = utf8(t.file);
            auto grant = found->find(key);
            if (grant != found->end()) {
                auto& location = links.table[document_key(destination)];
                if (!location.contains(key)) {
                    location[key] = *grant;
                    changed = true;
                }
            }
        }
    if (changed)
        links.save();
}
void App::restore_local_media(Project& target) {
    if (opts.settings.empty() || target.source_path().empty() || target.media().all_tracks().empty())
        return;
    try {
        LocalLinks links(opts.settings);
        auto found = links.table.find(document_key(target.source_path()));
        if (found == links.table.end())
            return;
        std::set<fs::path> loaded;
        for (const auto& clip : target.media().all_tracks()) {
            if (clip.embedded || !loaded.insert(clip.file).second)
                continue;
            const auto item = found->find(utf8(clip.file));
            if (item == found->end())
                continue;
            try {
                const auto& raw = item->at("bookmark").get_binary();
                auto where = path_of(item->at("path").get<std::string>());
                if (!where.is_absolute()) {
                    // An app-managed offline copy survives an iPadOS container
                    // UUID change. A portable project never supplies this path.
                    if (where.parent_path() != fs::path("Offline Media") || where.filename().empty() ||
                        !media_extension(where) || !raw.empty())
                        continue;
                    where = links.file.parent_path() / where;
                    if (!fs::is_directory(fs::symlink_status(where.parent_path())) ||
                        !fs::is_regular_file(fs::symlink_status(where)))
                        continue;
                }
                auto access = media::resolve(where, Bytes(raw.begin(), raw.end()));
                if (!access.file.is_absolute() || !media_extension(access.file) || !fs::is_regular_file(access.file))
                    continue;
                auto binding = std::make_shared<PlaybackFile>(PlaybackFile{access.file, std::move(access.scope)});
                target.media().bind_local(clip.file, std::move(binding));
            } catch (const std::exception&) {
                // A stale or revoked grant must not disable the other tracks.
            }
        }
    } catch (const std::exception&) {
        message(tr("media.accessError"));
    }
}
bool App::remember_local_media(MediaClip& item, const MediaClip* previous) {
#ifndef RETAS_MOBILE
    (void)item;
    (void)previous;
    return false;
#else
    if (opts.settings.empty() || project.source_path().empty() || item.embedded)
        return false;
    const auto chosen = item.file;
    const bool resolve = previous && project.clip_file() && !previous->embedded;
    const auto source = resolve ? previous->file : chosen;
    auto bookmark = media::bookmark(chosen);
    auto access = media::resolve(chosen, bookmark);
    if (!fs::is_regular_file(access.file))
        throw std::runtime_error("media.missing");
    auto binding = std::make_shared<PlaybackFile>(PlaybackFile{access.file, std::move(access.scope)});
    LocalLinks links(opts.settings);
    auto remembered = chosen;
    if (chosen.parent_path() == links.file.parent_path() / "Offline Media") {
        remembered = chosen.lexically_relative(links.file.parent_path());
        bookmark.clear();
    }
    links.table[document_key(project.source_path())][utf8(source)] = {
        {"path", utf8(remembered)}, {"bookmark", Json::binary({bookmark.begin(), bookmark.end()})}};
    links.save();
    if (resolve) {
        // All segments referring to the same external asset share the grant.
        // Do not turn a device-specific re-link into a retime or layer rename.
        item.file = previous->file;
        item.info = previous->info;
        item.name = previous->name;
    }
    item.local = binding;
    return project.media().bind_local(source, std::move(binding));
#endif
}
void App::toggle_media_lock(std::uint64_t id) {
    auto* source = project.media().find(id);
    if (!source || motion)
        return;
    auto next = *source;
    next.locked = !next.locked;
    if (project.media().update(std::move(next))) {
        media_drag.reset();
        media_change();
        rebuild = true;
    }
}
}  // namespace retas::studio
