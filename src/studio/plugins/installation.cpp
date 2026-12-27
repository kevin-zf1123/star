#include "installation.hpp"
#include "directory_lock.hpp"
#include "preferences.hpp"
#include "../project/publish_directory.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <algorithm>

namespace retas::studio::sdk {
namespace {
constexpr size_t max_profile = 32ull * 1024 * 1024;
struct ProfileFile {
    Json record = Json::object();
    std::optional<Bytes> original;
    explicit ProfileFile(const fs::path& path) {
        if (path.empty() || fs::symlink_status(path).type() == fs::file_type::not_found)
            return;
        require(fs::is_regular_file(fs::symlink_status(path)), "Invalid STAR profile");
        auto file = read_packet_file(path, max_profile);
        record = parse({reinterpret_cast<const char*>(file.data()), file.size()}, max_profile);
        require(record.at("application") == "STAR" || record.at("application") == "RETAS Studio",
                "Expected a STAR profile");
        original.emplace(file.begin(), file.end());
    }
    Profile read() const {
        Profile p;
        if (record.contains("pluginSettings"))
            p.settings = preference_records(record.at("pluginSettings"));
        if (!record.contains("pluginManager"))
            return p;
        const auto& state = record.at("pluginManager");
        p.revision = state.dump();
        try {
            require(number(state.at("version")) == 1, "Unsupported plugin manager profile");
            auto folder = string(state.at("directory"), 16384, true);
            if (!folder.empty()) {
                p.directory = path_of(folder);
                require(p.directory.is_absolute(), "Plugin location must be absolute");
            }
            if (state.contains("tags")) {
                auto& labels = state.at("tags");
                require(labels.is_object() && labels.size() <= 1024, "Invalid plugin labels");
                for (auto& [id, tags] : labels.items())
                    p.tags[identifier(id)] = read_tags(tags);
            }
            const auto& enabled = state.at("enabled");
            require(enabled.is_object() && enabled.size() <= 1024, "Invalid plugin preferences");
            for (const auto& [id, row] : enabled.items()) {
                auto mode = identifier(row.at("mode"));
                require(mode == "trusted" || mode == "isolated", "Invalid plugin trust");
                p.enabled[identifier(id)] = {
                    string(row.at("fingerprint"), 64), unsigned(number(row.at("grants"), UINT32_MAX)),
                    mode == "trusted" ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess};
            }
        } catch (const std::exception& ex) {
            p.enabled.clear();
            p.tags.clear();
            p.directory.clear();
            p.issue = ex.what();
        }
        return p;
    }
    void publish(const fs::path& path) const {
        if (path.empty())
            return;
        auto text = record.dump(2) + "\n";
        require(text.size() <= max_profile, "Settings file too large", STAR_LIMIT);
        if (path.has_parent_path())
            fs::create_directories(path.parent_path());
        storage_detail::write_matching(path, {reinterpret_cast<const uint8_t*>(text.data()), text.size()},
                                       original ? &*original : nullptr);
    }
};
bool replace_files(const Change& change) {
    // Reinstalling also repairs modified modules and missing cached archives.
    // The managed directory name alone cannot attest to its current contents.
    return change.incoming && !change.skip && !change.use_local && change.incoming->package && !change.removed;
}
struct InstallTransaction {
    std::unique_ptr<cut_io::DirectoryStage> stage;
    std::vector<std::pair<fs::path, fs::path>> moved;
    bool committed{};
    void move_file(const fs::path& source, const fs::path& destination) {
        moved.emplace_back(source, destination);
        try {
            cut_io::move_new(source, destination);
        } catch (...) {
            moved.pop_back();
            throw;
        }
    }
    void rollback() {
        bool complete = true;
        while (!moved.empty()) {
            auto& [from, to] = moved.back();
            try {
                cut_io::move_new(to, from);
            } catch (...) {
                complete = false;
            }
            moved.pop_back();
        }
        if (!complete) {
            auto path = stage->root();
            stage->retain();
            throw Error(STAR_CONFLICT, "Files changed during rollback. Original files retained at " + utf8(path));
        }
    }
    ~InstallTransaction() {
        if (!committed && !moved.empty())
            try {
                rollback();
            } catch (...) {
            }
    }
    void stage_files(const Plan& plan) {
        if (!std::ranges::any_of(plan.rows,
                                 [](const auto& pair) { return pair.second.removed || replace_files(pair.second); }))
            return;
        stage = std::make_unique<cut_io::DirectoryStage>(plan.directory);
        std::set<fs::path> keep, retire;
        for (auto& [id, c] : plan.rows) {
            if (replace_files(c)) {
                auto& package = *c.incoming->package;
                extract_package(package, stage->root() / (package.info.archive_id + ".star-plugin"));
            }
            if (!c.local)
                continue;
            auto& info = *c.local;
            if (!c.removed && !replace_files(c)) {
                keep.insert(info.library);
                keep.insert(info.manifest_file);
                continue;
            }
            if (info.archive_id.empty()) {
                // Loose manifests can point to a shared or unrelated file.
                // Only package-owned directories include removable libraries.
                retire.insert(info.manifest_file);
            } else {
                const auto root = info.library.parent_path();
                require(root.parent_path() == plan.directory && root.filename() == info.archive_id + ".star-plugin",
                        "Unexpected managed package path");
                for (const auto& entry : fs::directory_iterator(root))
                    require(fs::is_regular_file(entry.symlink_status()) &&
                                (entry.path() == info.manifest_file || entry.path() == info.library ||
                                 entry.path().filename() == ".star-original.zip"),
                            "Unmanaged files inside package. Move them before replacing it.");
                retire.insert(root);
            }
        }
        size_t index = 0;
        for (const auto& path : retire)
            if (!keep.contains(path)) {
                require(path.parent_path() == plan.directory && !fs::is_symlink(path),
                        "Plugin changed outside the manager", RETAS_STALE);
                move_file(path, stage->root() / ("prior-" + std::to_string(++index)));
            }
        for (auto& [id, c] : plan.rows)
            if (replace_files(c)) {
                auto file = c.incoming->package->info.archive_id + ".star-plugin";
                move_file(stage->root() / file, plan.directory / file);
            }
    }
};
void verify_catalog(const Plan& plan, Plugins& manager) {
    auto installed = manager.entries();
    std::map<std::string, uint64_t> expected;
    for (auto& [key, change] : plan.rows)
        if (change.local)
            expected[key] = change.local->activation;
    if (!plan.relocating) {
        require(installed.size() == expected.size(), "Plugin catalog changed", RETAS_STALE);
        for (auto& p : installed)
            require(expected.contains(p.id) && expected.at(p.id) == p.activation, "Plugin activation changed",
                    RETAS_STALE);
    }
    Plugins disk({});
    disk.scan(plan.directory);
    auto all = disk.entries();
    require(all.size() == expected.size(), "Plugin directory changed. Rescan.", RETAS_STALE);
    for (auto& info : all) {
        auto found = plan.rows.find(info.id);
        require(found != plan.rows.end() && found->second.local && found->second.local->library == info.library &&
                    found->second.local->manifest_file == info.manifest_file &&
                    found->second.local->fingerprint == info.fingerprint,
                "Plugin changed since review. Rescan.", RETAS_STALE);
    }
}
}  // namespace
Profile read_profile(const fs::path& file) {
    return ProfileFile(file).read();
}
std::string restore_enabled(Plugins& plugins, const Profile& profile, bool automatic) {
    if (profile.enabled.empty() || !profile.matches(plugins.directory(), automatic))
        return {};
    Plan plan(plugins, profile, plugins.directory(), automatic);
    std::string skipped;
    auto issue = [&](const std::string& id) {
        if (!skipped.empty())
            skipped += ", ";
        skipped += id;
    };
    for (auto& [id, saved] : profile.enabled) {
        auto it = plan.rows.find(id);
        if (it == plan.rows.end() || !saved.accepts(*it->second.plugin(), saved.mode)) {
            issue(id);
            continue;
        }
        it->second.enabled = true;
        it->second.mode = saved.mode;
    }
    auto evaluation = plan.evaluate();
    for (auto& [key, _] : evaluation.issues)
        issue(key);
    for (auto& item : evaluation.order) {
        if (evaluation.issues.contains(item.id))
            continue;
        try {
            plugins.enable(item.id, item.capabilities, item.mode);
        } catch (...) {
            issue(item.id);
        }
    }
    return skipped;
}
void Plan::apply(Plugins& manager, PluginPreferences& live, const fs::path& path) {
    auto evaluated = evaluate();
    if (!evaluated.issues.empty())
        throw Error(STAR_CONFLICT, evaluated.issues.begin()->second);
    for (const auto& item : evaluated.order)
        require(approved(item), "Review required: " + item.id, RETAS_DENIED);
    require(!directory.empty(), "Select a plugin directory");
    if (path.empty()) {
        for (auto& [_, change] : rows)
            require(!change.removed && !replace_files(change),
                    "Select a local STAR profile before installing or removing plugins", RETAS_DENIED);
    }
    if (!fs::exists(directory))
        fs::create_directories(directory);
    require(fs::is_directory(fs::symlink_status(directory)), "Invalid plugin directory");
    directory = fs::canonical(directory);
    DirectoryLock transaction_lock(directory);
    verify_catalog(*this, manager);
    ProfileFile profile(path);
    auto current = path.empty() ? previous : profile.read();
    require(current.issue.empty(),
            "Cannot replace an invalid or incompatible plugin manager profile. Correct the settings file and retry.",
            RETAS_DENIED);
    require(current.revision == previous.revision, "Another manager changed this profile", RETAS_STALE);
    auto next = live;
    Json permissions = Json::object();
    for (auto& info : evaluated.order)
        permissions[info.id] = {{"mode", info.mode == PluginMode::TrustedInProcess ? "trusted" : "isolated"},
                                {"fingerprint", info.fingerprint},
                                {"grants", info.capabilities}};
    auto& root = profile.record;
    root["application"] = "STAR";
    // A personal label is presentation data. Keep the original manifest
    // and its approval fingerprint unchanged, even across reinstalls.
    auto tags = current.tags;
    for (auto& [id, change] : rows)
        if (change.plugin() && change.tags != change.saved_tags) {
            if (change.tags)
                tags[id] = read_tags(*change.tags);
            else
                tags.erase(id);
        }
    require(tags.size() <= 1024, "Too many plugin labels", STAR_LIMIT);
    root["pluginManager"] = {{"version", 1},
                             {"directory", relative ? "" : utf8(directory)},
                             {"enabled", std::move(permissions)},
                             {"tags", tags}};
    if (!root.contains("pluginSettings"))
        root["pluginSettings"] = Json::object();
    for (auto& [id, c] : rows) {
        if (!c.restore_settings || !c.incoming || !c.incoming->restore || c.skip || c.use_local || c.removed)
            continue;
        const auto before = previous.settings.find(id), now = current.settings.find(id);
        require(
            (before == previous.settings.end() && now == current.settings.end()) ||
                (before != previous.settings.end() && now != current.settings.end() && before->second == now->second),
            "Plugin settings changed since review", RETAS_STALE);
        if (c.incoming->settings) {
            auto& schema = c.plugin()->preferences;
            auto canonical = schema->encode(schema->resolve(*c.incoming->settings));
            next[id] = canonical;
            root["pluginSettings"][id] = parse(canonical, preference_limit);
        } else {
            next.erase(id);
            root["pluginSettings"].erase(id);
        }
    }
    InstallTransaction transaction;
    try {
        transaction.stage_files(*this);
        manager.apply(directory, evaluated.order, [&] {
            // Disabled modules have no load callback. Verify their committed
            // identities too, before making any changes to the user profile.
            auto installed = manager.entries();
            const auto count = std::ranges::count_if(rows, [](auto& item) { return item.second.plugin() != nullptr; });
            require(installed.size() == size_t(count), "Installed plugin set changed", RETAS_STALE);
            for (const auto& info : installed) {
                auto found = rows.find(info.id);
                auto expected = found == rows.end() ? nullptr : found->second.plugin();
                require(expected && expected->fingerprint == info.fingerprint &&
                            expected->archive_id == info.archive_id,
                        "Installed plugin differs from review", RETAS_STALE);
            }
            profile.publish(path);
        });
        transaction.committed = true;
    } catch (...) {
        transaction.rollback();
        throw;
    }
    previous.tags.swap(tags);
    live.swap(next);
    manager.configure(live);
}
}  // namespace retas::studio::sdk
