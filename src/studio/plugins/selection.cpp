#include "installation.hpp"
#include "preferences.hpp"
#include <algorithm>
#include <tuple>
#include <SDL3/SDL_stdinc.h>
#include <utility>

namespace retas::studio::sdk {
namespace {
Change installed(const PluginInfo& info, const Profile& profile) {
    Change c;
    c.local = info;
    c.mode = info.mode;
    c.enabled = info.active;
    if (auto it = profile.tags.find(info.id); it != profile.tags.end())
        c.tags = c.saved_tags = it->second;
    return c;
}
const PluginInfo* summary(const Change& change) {
    if (auto item = change.plugin())
        return item;
    return change.local ? &*change.local : nullptr;
}
}  // namespace
bool LabelOrder::operator()(const std::string& a, const std::string& b) const {
    return SDL_strcasecmp(a.c_str(), b.c_str()) < 0;
}
const std::vector<std::string>& Change::labels() const {
    static const std::vector<std::string> empty;
    if (tags)
        return *tags;
    auto item = summary(*this);
    return item ? item->details->tags : empty;
}
void Change::restore_values(bool enable) {
    restore_settings = enable;
    if (incoming && incoming->includes_tags)
        tags = enable ? incoming->tags : saved_tags;
}
bool Conditions::matches(const Change& change) const {
    auto item = summary(change);
    if (!item)
        return false;
    auto match = [&](const LabelSet& wanted, const std::vector<std::string>& available) {
        auto present = [&](auto& name) {
            return std::ranges::any_of(available,
                                       [&](auto& entry) { return SDL_strcasecmp(name.c_str(), entry.c_str()) == 0; });
        };
        return all ? std::ranges::all_of(wanted, present) : std::ranges::any_of(wanted, present);
    };
    bool t = match(tags, change.labels()), a = match(authors, item->details->authors);
    return all ? t && a : t || a;
}
bool Consent::accepts(const PluginInfo& p, PluginMode requested) const {
    return !fingerprint.empty() && fingerprint == p.fingerprint && grants == p.capabilities && mode == requested;
}
const PluginInfo* Change::plugin() const {
    if (removed)
        return nullptr;
    if (incoming && incoming->package && !skip && !use_local)
        return &incoming->package->info;
    return local ? &*local : nullptr;
}
bool Change::editable() const {
    return plugin() && !skip && !use_local && !choose_version && (!incoming || incoming->error.empty());
}
bool Change::changed() const {
    if (removed)
        return local.has_value();
    if (incoming && !skip && !use_local)
        return true;
    return local && (tags != saved_tags || enabled != local->active || (enabled && mode != local->mode));
}
std::string Change::operation() const {
    if (removed)
        return "remove";
    if (skip)
        return "skip";
    if (use_local)
        return "keep_off";
    if (choose_version)
        return "choose";
    if (incoming && !use_local) {
        if (!incoming->error.empty())
            return "invalid";
        if (incoming->configuration)
            return "settings";
        if (!local)
            return "install";
        if (incoming->package) {
            auto a = local->details->version, b = incoming->package->info.details->version;
            if (a < b)
                return "upgrade";
            if (a > b)
                return "downgrade";
            if (local->fingerprint != incoming->package->info.fingerprint)
                return "replace";
        }
        return incoming->restore ? "restore" : "reinstall";
    }
    if (local && enabled == local->active && (!enabled || mode == local->mode) && tags != saved_tags)
        return "tags";
    if (changed())
        return enabled ? "enable" : "disable";
    return "none";
}
Plan::Plan(const Plugins& plugins, Profile profile, fs::path folder, bool automatic)
    : previous(std::move(profile)), directory(std::move(folder)), relative(automatic) {
    for (auto& item : plugins.entries())
        rows.emplace(item.id, installed(item, previous));
    std::error_code ec;
    if (directory.empty() || (!plugins.directory().empty() && fs::equivalent(directory, plugins.directory(), ec)))
        directory = plugins.directory();
}
bool Plan::changed() const {
    return std::ranges::any_of(rows, [](const auto& pair) { return pair.second.changed(); });
}
void Plan::add(ImportItem item) {
    require(rows.size() < 1024 || rows.contains(item.id), "Too many plugins", STAR_LIMIT);
    auto key = item.id;
    if (key.empty() || (rows.contains(key) && rows.at(key).incoming)) {
        if (item.error.empty())
            item.error = "Duplicate selection. Import one version per plugin ID";
        key = "@" + std::to_string(rows.size());
        while (rows.contains(key))
            key += ".";
    }
    auto& row = rows[key];
    if (!row.local)
        if (auto saved = previous.tags.find(key); saved != previous.tags.end())
            row.tags = row.saved_tags = saved->second;
    row.removed = false;
    row.incoming = std::move(item);
    auto& input = *row.incoming;
    if (input.configuration && !row.local && input.error.empty())
        input.error = "Plugin is not installed";
    if (!input.error.empty())
        return;
    row.skip = false;
    row.use_local = false;
    if (input.restore) {
        row.enabled = input.enabled;
        row.mode = input.trusted ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess;
        row.restore_values(true);
        if (row.local && input.package && row.local->fingerprint != input.package->info.fingerprint)
            row.choose_version = true;
    } else if (!row.local) {
        // Importing a ZIP stages files only. Starting a module is a separate decision.
        row.enabled = false;
        row.mode = PluginMode::SeparateProcess;
    }
}
void Plan::import_files(std::span<const fs::path> files) {
    require(!files.empty() && files.size() <= 256, "Select up to 256 files");
    auto draft = *this;
    size_t retained = archive_limit, expanded = archive_limit;
    ImportBudget budget;
    auto account = [&](const Package& p) {
        budget.charge(retained, p.original->size());
        budget.charge(expanded, p.expanded);
    };
    for (auto& [_, row] : rows)
        if (row.incoming && row.incoming->package)
            account(*row.incoming->package);
    for (auto& file : files) {
        std::vector<ImportItem> items;
        try {
            items = inspect_import(file, budget);
        } catch (const ImportLimit&) {
            throw;
        } catch (const std::exception& e) {
            ImportItem bad;
            bad.source = utf8(file.filename());
            bad.error = e.what();
            items.emplace_back(std::move(bad));
        }
        for (auto& item : items) {
            if (item.source.empty())
                item.source = utf8(file.filename());
            if (item.package)
                account(*item.package);
            draft.add(std::move(item));
        }
    }
    *this = std::move(draft);
}
void Plan::choose(const std::string& id, Replacement decision) {
    auto& row = rows.at(id);
    require(bool(row.incoming), "No pending package");
    if (decision == Replacement::Skip) {
        auto saved = row.incoming;
        auto labels = row.saved_tags;
        row = row.local ? installed(*row.local, previous) : Change{};
        row.tags = row.saved_tags = std::move(labels);
        row.incoming = std::move(saved);
        row.skip = true;
        return;
    }
    row.choose_version = false;
    row.skip = false;
    row.removed = false;
    if (decision == Replacement::KeepDisabled) {
        require(row.local.has_value(), "No installed copy");
        row.use_local = false;
        row.restore_values(false);
        auto held = std::exchange(row.incoming, {});
        toggle(id, false);
        row.incoming = std::move(held);
        row.use_local = true;
    } else {
        require(row.incoming->error.empty(), "Damaged package must be skipped");
        row.use_local = false;
        row.restore_values(row.incoming->restore);
        if (row.incoming->restore) {
            row.enabled = row.incoming->enabled;
            row.mode = row.incoming->trusted ? PluginMode::TrustedInProcess : PluginMode::SeparateProcess;
        }
    }
}
std::vector<std::string> Plan::dependents(const std::string& id, bool transitive) const {
    std::set<std::string> seen{id};
    std::vector<std::string> queue{id};
    for (size_t i = 0; i < queue.size() && (i == 0 || transitive); ++i) {
        for (auto& [key, row] : rows) {
            const auto* info = summary(row);
            if (!info || seen.contains(key))
                continue;
            if (std::ranges::any_of(info->details->requirements, [&](auto& d) { return d.plugin == queue[i]; })) {
                seen.insert(key);
                queue.push_back(key);
            }
        }
    }
    queue.erase(queue.begin());
    return queue;
}
void Plan::toggle(const std::string& id, bool value) {
    std::set<std::string> seen;
    std::vector<std::string> queue{id};
    while (!queue.empty()) {
        auto key = std::move(queue.back());
        queue.pop_back();
        if (!seen.insert(key).second)
            continue;
        auto at = rows.find(key);
        if (at == rows.end())
            continue;
        auto& row = at->second;
        if (!row.editable())
            continue;
        row.enabled = value;
        if (value) {
            for (auto& dep : row.plugin()->details->requirements)
                if (!dep.optional) {
                    auto target = rows.find(dep.plugin);
                    if (target != rows.end() && target->second.plugin() && dep.accepts(*target->second.plugin()))
                        queue.push_back(dep.plugin);
                }
        } else {
            for (auto& [other, entry] : rows)
                if (entry.enabled && entry.plugin() &&
                    std::ranges::any_of(entry.plugin()->details->requirements,
                                        [&](auto& d) { return !d.optional && d.plugin == key; }))
                    queue.push_back(other);
        }
    }
}
void Plan::remove(const std::string& id) {
    auto& row = rows.at(id);
    require(row.local && !row.incoming, "Only installed plugins without a pending import can be removed");
    toggle(id, false);
    row.removed = true;
    row.restore_settings = false;
    row.choose_version = false;
}
void Plan::cancel_change(const std::string& id) {
    auto& row = rows.at(id);
    if (row.local)
        row = installed(*row.local, previous);
    else
        rows.erase(id);
}
Evaluation Plan::evaluate() const {
    Evaluation out;
    std::map<std::string, int> visits;
    std::function<bool(const std::string&)> visit = [&](const std::string& key) {
        auto& row = rows.at(key);
        auto* item = row.plugin();
        if (!item || !row.enabled)
            return false;
        auto& mark = visits[key];
        if (mark == 2)
            return !out.issues.contains(key);
        if (mark == 1) {
            out.issues[key] = "Dependency cycle: " + key;
            return false;
        }
        mark = 1;
        if (!item->details->compatible())
            out.issues[key] = "Unsupported platform: " + platform();
        for (auto& d : item->details->requirements)
            if (!d.optional) {
                auto it = rows.find(d.plugin);
                if (it == rows.end() || !it->second.plugin() || !it->second.enabled ||
                    !d.accepts(*it->second.plugin()) || !visit(d.plugin))
                    out.issues.try_emplace(key, "Requires " + d.label());
            }
        for (const auto& other : out.order)
            if (conflicts(*item, other)) {
                out.issues[key] = "Conflicts with " + other.id;
                out.issues[other.id] = "Conflicts with " + key;
            }
        mark = 2;
        if (out.issues.contains(key))
            return false;
        auto active = *item;
        active.mode = row.mode;
        active.active = true;
        out.order.push_back(std::move(active));
        return true;
    };
    for (const auto& [id, row] : rows) {
        if (!row.removed && row.incoming && !row.skip && !row.use_local) {
            const auto& incoming = *row.incoming;
            if (!incoming.error.empty())
                out.issues[id] = incoming.error;
            else if (row.choose_version)
                out.issues[id] = "Select which version to keep";
            else if (row.restore_settings && incoming.settings && row.plugin()) {
                auto settings = parse(*incoming.settings, preference_limit);
                const auto& schema = row.plugin()->preferences;
                if (!schema || settings.at("version") != schema->version)
                    out.issues[id] = "Incompatible settings version";
                else {
                    for (auto& [name, value] : settings.at("values").items()) {
                        try {
                            require(schema->items.contains(name), "Unknown setting");
                            validate_preference(schema->items.at(name), value);
                        } catch (...) {
                            out.issues[id] = "Invalid setting: " + name;
                            break;
                        }
                    }
                }
            }
        }
    }
    for (auto& [id, row] : rows)
        if (row.enabled && row.plugin())
            visit(id);
    return out;
}
bool Plan::approved(const PluginInfo& info) const {
    for (auto* approvals_map : {&previous.enabled, &approvals}) {
        if (approvals_map == &previous.enabled && !previous.matches(directory, relative))
            continue;
        auto it = approvals_map->find(info.id);
        if (it != approvals_map->end() && it->second.accepts(info, info.mode))
            return true;
    }
    return false;
}
void Plan::approve(const PluginInfo& info) {
    approvals[info.id] = {info.fingerprint, info.capabilities, info.mode};
}
std::vector<std::string> Plan::list(const Filter& filter) const {
    std::vector<std::string> visible;
    std::set<std::string> related;
    if (!filter.dependency.empty() && rows.contains(filter.dependency)) {
        auto children = dependents(filter.dependency, true);
        if (!children.empty()) {
            related.insert(filter.dependency);
            related.insert(children.begin(), children.end());
        }
    }
    auto text_matches = [&](const std::string& value) {
        return SDL_strcasestr(value.c_str(), filter.search.c_str()) != nullptr;
    };
    for (auto& [key, row] : rows) {
        if (!related.empty() && !related.contains(key))
            continue;
        if (!related.empty() && key == filter.dependency) {
            visible.push_back(key);
            continue;
        }
        if (filter.pending_only && !row.changed())
            continue;
        if (filter.state == 1 && (!row.local || !row.local->active))
            continue;
        if (filter.state == 2 && (!row.local || row.local->active))
            continue;
        if (filter.state == 3 && row.local)
            continue;
        if ((!filter.include.empty() && !filter.include.matches(row)) ||
            (!filter.exclude.empty() && filter.exclude.matches(row)))
            continue;
        if (filter.search.empty() || text_matches(key)) {
            visible.push_back(key);
            continue;
        }
        if (auto* item = summary(row)) {
            auto& d = *item->details;
            if (text_matches(item->title) || text_matches(d.release) || text_matches(d.description) ||
                std::ranges::any_of(d.authors, text_matches) || std::ranges::any_of(row.labels(), text_matches) ||
                std::ranges::any_of(d.requirements, [&](auto& dep) { return text_matches(dep.label()); }))
                visible.push_back(key);
        } else if (row.incoming && (text_matches(row.incoming->source) || text_matches(row.incoming->error)))
            visible.push_back(key);
    }
    auto dependencies = [&](const PackageDetails& details) {
        std::string names;
        for (auto& dep : details.requirements) {
            auto it = rows.find(dep.plugin);
            auto peer = it == rows.end() ? nullptr : summary(it->second);
            names += (peer ? peer->title : dep.plugin) + "\n";
        }
        return names;
    };
    auto less = [&](const auto& key, const auto& other) {
        const auto& a = rows.at(key);
        const auto& b = rows.at(other);
        if (filter.sort == SortColumn::Pending && a.changed() != b.changed())
            return !a.changed();
        auto x = summary(a), y = summary(b);
        if (bool(x) != bool(y))
            return !x;
        if (!x)
            return key < other;
        auto& l = *x->details;
        auto& r = *y->details;
        auto compare = [](const auto& x, const auto& y) {
            return std::lexicographical_compare_three_way(x.begin(), x.end(), y.begin(), y.end(), [](auto& i, auto& j) {
                return SDL_strcasecmp(i.c_str(), j.c_str()) <=> 0;
            });
        };
        switch (filter.sort) {
        case SortColumn::Version:
            if (bool(a.local) != bool(b.local))
                return !a.local;
            if (a.local && a.local->details->version != b.local->details->version)
                return a.local->details->version < b.local->details->version;
            if (!a.local && l.version != r.version)
                return l.version < r.version;
            break;
        case SortColumn::State: {
            auto state = [](auto& entry) { return !entry.local ? 2 : entry.local->active ? 1 : 0; };
            if (state(a) != state(b))
                return state(a) < state(b);
            break;
        }
        case SortColumn::Pending:
            break;
        case SortColumn::Author:
            if (auto c = compare(l.authors, r.authors); c != 0)
                return c < 0;
            break;
        case SortColumn::Tags:
            if (auto c = compare(a.labels(), b.labels()); c != 0)
                return c < 0;
            break;
        case SortColumn::Dependencies:
            if (auto c = SDL_strcasecmp(dependencies(l).c_str(), dependencies(r).c_str()))
                return c < 0;
            break;
        case SortColumn::Name:
            break;
        }
        if (auto c = SDL_strcasecmp(x->title.c_str(), y->title.c_str()))
            return c < 0;
        return key < other;
    };
    std::ranges::sort(visible, [&](auto& a, auto& b) { return filter.reverse ? less(b, a) : less(a, b); });
    return visible;
}
}  // namespace retas::studio::sdk
