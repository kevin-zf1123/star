#include "support.hpp"
#include "../../src/studio/plugins/directory_lock.hpp"
#include "../../src/studio/process/channel.hpp"
#include "../../src/studio/plugins/installation.hpp"
#include "../../src/studio/plugins/preferences.hpp"
#include "retas/document.hpp"
#include <iostream>
#include <ranges>

using namespace retas;
using namespace retas::studio;
using Json = nlohmann::json;
namespace {
constexpr auto lab = "studio.sample.workbench";
constexpr auto pipeline = "studio.sample.pipeline";
sdk::Payload payload(std::string_view text) {
    return std::make_shared<sdk::Data>(text.begin(), text.end());
}
sdk::Payload zip(sdk::ArchiveMembers members) {
    return std::make_shared<sdk::Data>(sdk::zip_members(members));
}
void store(const fs::path& path, const sdk::Data& bytes) {
    write_file_atomic(path, bytes);
}
sdk::ImportItem item(const sdk::Payload& bytes) {
    auto rows = sdk::inspect_import(bytes, "module.zip");
    if (rows.size() != 1 || !rows.front().error.empty())
        throw std::runtime_error(rows.empty() ? "No module" : rows.front().error);
    return rows.front();
}
struct Source {
    Json manifest;
    sdk::Payload library;
    Source(const fs::path& folder, const std::string& name) {
        manifest = Json::parse(read_file(folder / (name + ".retas-plugin.json")));
        auto bytes = read_file(folder / manifest.at("library").get<std::string>());
        library = std::make_shared<sdk::Data>(bytes.begin(), bytes.end());
    }
    sdk::Payload pack() const {
        return zip({{"sample.retas-plugin.json", payload(manifest.dump())},
                    {manifest.at("library").get<std::string>(), library}});
    }
};
struct Repository {
    fs::path directory, profile, host;
    Plugins plugins;
    PluginPreferences prefs;
    Repository(const fs::path& root, const fs::path& helper)
        : directory(root / "plugins"), profile(root / "settings.json"), host(helper), plugins({}, host) {
        fs::create_directories(directory);
        plugins.scan(directory);
    }
    sdk::Plan plan() { return sdk::Plan(plugins, sdk::read_profile(profile), directory); }
    void apply(sdk::Plan& plan) { plan.apply(plugins, prefs, profile); }
    void approve(sdk::Plan& plan) {
        auto check = plan.evaluate();
        if (!check.issues.empty())
            throw std::runtime_error(check.issues.begin()->second);
        for (auto& request : check.order)
            plan.approve(request);
    }
    PluginInfo get(std::string_view id) {
        for (auto& row : plugins.entries())
            if (row.id == id)
                return row;
        throw std::runtime_error("Missing plugin");
    }
};
void catalog(const fs::path& source, const fs::path& host) {
    Temporary temp;
    Repository repo(temp.path, host);
    Source provider(source, "workbench"), consumer(source, "pipeline");
    provider.manifest["version"] = "2.10.1";
    provider.manifest["author"] = "Studio B";
    provider.manifest["tags"] = {"ink", "brush"};
    consumer.manifest["version"] = "2.9";
    consumer.manifest["authors"] = {"Artist A", "Studio B"};
    consumer.manifest["requires"][0]["ranges"] = Json::array({{{"minimum", "2.10"}, {"maximum", "3.0"}}});
    auto a = provider.pack(), b = consumer.pack();
    auto collection = zip({{"packages/a.zip", a}, {"packages/b.zip", b}, {"README.md", payload("A collection")}});
    auto path = temp.path / "collection.zip";
    store(path, *collection);
    auto plan = repo.plan();
    plan.import_files(std::array{path});
    require(plan.rows.size() == 2 && repo.plugins.entries().empty(), "preview installed a package");
    plan.toggle(pipeline, true);
    auto evaluated = plan.evaluate();
    require(evaluated.issues.empty() && evaluated.order.size() == 2 && evaluated.order.front().id == lab,
            "linked dependency order");
    sdk::Filter f;
    f.sort = sdk::SortColumn::Version;
    require(plan.list(f).front() == pipeline, "numeric version sorting");
    f.reverse = true;
    require(plan.list(f).front() == lab, "descending sort");
    f.dependency = lab;
    require(plan.list(f).size() == 2, "dependent filter");
    f.include.tags = {"ink", "brush"};
    f.include.all = true;
    require(plan.list(f) == std::vector<std::string>{lab}, "all tags filter");
    f.exclude.authors = {"Studio B"};
    require(plan.list(f) == std::vector<std::string>{lab}, "dependency root must survive secondary filters");
    f.dependency.clear();
    require(plan.list(f).empty(), "author exclusion");
    f.include.tags.clear();
    f.exclude.authors.insert("Artist A");
    f.exclude.all = true;
    require(plan.list(f) == std::vector<std::string>{lab}, "exclude all authors");
    refused([&] { repo.apply(plan); }, "unreviewed package code activated");
    repo.approve(plan);
    repo.apply(plan);
    require(repo.get(lab).active && repo.get(pipeline).active, "linked activation");
    {
        auto draft = repo.plan();
        auto unrelated = provider;
        unrelated.manifest["id"] = "studio.example.unrelated";
        unrelated.manifest["tags"] = {"Mixed Case / 作画, A+B", "Équipe"};
        draft.add(item(unrelated.pack()));
        draft.remove(pipeline);
        sdk::Filter family;
        family.dependency = lab;
        family.pending_only = true;
        auto group = draft.list(family);
        require(group.size() == 2 && std::ranges::find(group, pipeline) != group.end() &&
                    std::ranges::find(group, lab) != group.end(),
                "a pending removal leaked unrelated plugins into a dependency family");
        family.clear();
        family.include.tags = {"mixed CASE / 作画, a+b", "équipe"};
        require(draft.list(family) == std::vector<std::string>{"studio.example.unrelated"},
                "tag comparison lost Unicode or punctuation");
        family.clear();
        family.sort = sdk::SortColumn::Pending;
        sdk::ImportItem invalid;
        invalid.source = "bad.zip";
        invalid.error = "damaged";
        draft.add(invalid);
        auto order = draft.list(family);
        require(
            !draft.rows.at(order.front()).changed() &&
                std::ranges::all_of(order | std::views::drop(1), [&](auto& id) { return draft.rows.at(id).changed(); }),
            "the pending column split changed rows around a damaged item");
    }
    auto original = repo.get(lab);
    require(original.archive_id == sdk::digest(*a) && *sdk::installed_package(original).original == *a,
            "original ZIP bytes lost");
    auto stored = sdk::read_profile(repo.profile);
    require(stored.enabled.size() == 2, "activation not persisted");
    {
        Plugins next({}, host);
        next.scan(repo.directory);
        require(sdk::restore_enabled(next, stored).empty() && next.contributions("service").size() >= 2,
                "restart did not restore dependencies");
        auto legacy = stored;
        legacy.enabled.at(lab).grants = RETAS_UI;
        Plugins denied({}, host);
        denied.scan(repo.directory);
        require(!sdk::restore_enabled(denied, legacy).empty() && denied.contributions().empty(),
                "additional grants silently accepted");
    }
    auto denied = repo.plan();
    denied.rows.at(lab).mode = PluginMode::TrustedInProcess;
    refused([&] { repo.apply(denied); }, "trust change inherited isolation review");
    require(repo.get(lab).activation == original.activation, "denied review disturbed live module");
    auto downgrade = repo.plan();
    auto older = provider;
    older.manifest["version"] = "2.9.9";
    downgrade.add(item(older.pack()));
    require(downgrade.rows.at(lab).operation() == "downgrade" && downgrade.evaluate().issues.contains(pipeline),
            "out-of-range downgrade allowed");
    downgrade.toggle(pipeline, false);
    repo.approve(downgrade);
    repo.apply(downgrade);
    require(!repo.get(pipeline).active && repo.get(lab).details->release == "2.9.9", "downgrade");
    auto upgrade = repo.plan();
    upgrade.add(item(a));
    require(upgrade.rows.at(lab).operation() == "upgrade", "upgrade not recognized");
    upgrade.toggle(pipeline, true);
    repo.approve(upgrade);
    repo.apply(upgrade);
    auto before = repo.get(lab);
    auto conflict = repo.plan();
    auto incompatible = consumer;
    incompatible.manifest["conflicts"] = {lab};
    conflict.add(item(incompatible.pack()));
    require(conflict.evaluate().issues.contains(pipeline), "enabled conflict missed");
    auto corrupt = provider;
    corrupt.library = payload("not a library");
    require(!sdk::inspect_import(corrupt.pack(), "corrupt.zip").front().error.empty(),
            "non-library accepted for installation");
    auto broken = consumer;
    broken.manifest["abi"] = 1;
    broken.manifest["capabilities"] = {"ui"};  // Valid native library without the requested entry point.
    auto failed = repo.plan();
    failed.add(item(broken.pack()));
    repo.approve(failed);
    auto disk = read_file(repo.profile);
    refused([&] { repo.apply(failed); }, "invalid library committed");
    require(repo.get(lab).activation == before.activation && repo.get(pipeline).active &&
                read_file(repo.profile) == disk && *sdk::installed_package(repo.get(lab)).original == *a,
            "failed activation damaged installation");
    Plugins verify({}, host);
    verify.scan(repo.directory);
    require(verify.entries().size() == 2, "failed activation left extra folders");
    auto change = repo.plan();
    change.toggle(lab, false);
    require(!change.rows.at(pipeline).enabled, "dependent stayed enabled");
    auto stale = repo.plan();
    repo.apply(change);
    require(!repo.get(lab).active && !repo.get(pipeline).active, "disable failed");
    stale.remove(lab);
    refused([&] { repo.apply(stale); }, "stale plan removed package");
    auto remove = repo.plan();
    remove.remove(lab);
    repo.apply(remove);
    require(repo.plugins.entries().size() == 1 && !fs::exists(before.library), "uninstall left module");
    auto optional = repo.plan();
    auto independent = consumer;
    independent.manifest["requires"][0]["optional"] = true;
    optional.add(item(independent.pack()));
    optional.toggle(pipeline, true);
    repo.approve(optional);
    repo.apply(optional);
    require(repo.get(pipeline).active, "missing optional dependency blocked plugin");
    auto cycleA = provider, cycleB = consumer;
    cycleA.manifest["requires"] = Json::array({{{"plugin", pipeline}}});
    auto cycle = repo.plan();
    cycle.add(item(cycleA.pack()));
    cycle.add(item(cycleB.pack()));
    cycle.toggle(pipeline, true);
    require(!cycle.evaluate().issues.empty(), "dependency cycle accepted");
}
void backups(const fs::path& source, const fs::path& helper) {
    Temporary home, second;
    Repository a(home.path, helper), b(second.path, helper);
    Source lab_source(source, "workbench"), flow_source(source, "pipeline");
    flow_source.manifest["title"] = lab_source.manifest["title"];
    auto pack = lab_source.pack(), flow = flow_source.pack();
    auto add = a.plan();
    add.add(item(pack));
    add.add(item(flow));
    add.toggle(pipeline, true);
    a.approve(add);
    a.apply(add);
    auto raw = Json{{"version", 1}, {"values", {{"inkWidth", 13}}}}.dump();
    a.prefs[lab] = raw;
    auto full = home.path / "all.zip", one = home.path / "single.zip", settings = home.path / "prefs.json";
    auto entries = a.plugins.entries();
    sdk::backup_plugins(entries, a.prefs, full, false);
    sdk::backup_plugins(std::array{a.get(lab)}, a.prefs, one, false);
    sdk::backup_plugins(std::array{a.get(lab)}, a.prefs, settings, true);
    refused([&] { sdk::backup_plugins(entries, a.prefs, full, false); }, "backup overwritten");
    auto config = sdk::inspect_import(settings);
    require(config.size() == 1 && config[0].configuration && !config[0].package && config[0].settings == raw,
            "configuration backup contains code or lost settings");
    auto missing = b.plan();
    missing.import_files(std::array{settings});
    require(!missing.evaluate().issues.empty(), "missing plugin silently accepted configuration");
    auto rows = sdk::inspect_import(full);
    require(rows.size() == 2 && rows[0].package && rows[1].package, "full restore read");
    auto single = sdk::inspect_import(one);
    require(single.size() == 1 && *single.front().package->original == *pack, "single backup lost original ZIP");
    auto restore = b.plan();
    restore.import_files(std::array{full});
    refused([&] { b.apply(restore); }, "restore imported executable consent");
    b.approve(restore);
    b.apply(restore);
    require(b.get(lab).active && b.get(pipeline).active &&
                Json::parse(b.get(lab).settings).at("values").at("inkWidth") == 13,
            "full restore lost settings or enablement");
    auto old = lab_source;
    old.manifest["version"] = "0.9";
    auto down = b.plan();
    down.add(item(old.pack()));
    b.approve(down);
    b.apply(down);
    auto keep = b.plan();
    keep.import_files(std::array{one});
    require(keep.rows.at(lab).choose_version && !keep.evaluate().issues.empty(), "same ID ambiguity not reported");
    keep.choose(lab, sdk::Replacement::KeepDisabled);
    b.apply(keep);
    require(!b.get(lab).active && !b.get(pipeline).active && b.get(lab).details->release == "0.9",
            "keep local disabled did not preserve existing version");
    auto use = b.plan();
    use.import_files(std::array{one});
    use.choose(lab, sdk::Replacement::UsePackage);
    b.approve(use);
    b.apply(use);
    require(b.get(lab).details->release == "1" && b.get(lab).active, "explicit replacement");
    auto no_dep = b.plan();
    no_dep.remove(lab);
    no_dep.remove(pipeline);
    b.apply(no_dep);
    auto only = second.path / "missing.zip";
    sdk::backup_plugins(std::array{a.get(pipeline)}, a.prefs, only, false);
    auto disabled = b.plan();
    disabled.import_files(std::array{only});
    require(disabled.evaluate().issues.contains(pipeline), "missing dependency in backup");
    disabled.toggle(pipeline, false);
    b.apply(disabled);
    require(!b.get(pipeline).active, "disabled restore activated code");
    auto damaged = zip({{"good.zip", pack}, {"bad.zip", payload("bad")}});
    auto both = sdk::inspect_import(damaged, "mixed.zip");
    require(both.size() == 2, "missing corrupt package");
    auto split = b.plan();
    for (auto& row : both)
        split.add(row);
    require(split.evaluate().issues.size() == 1, "corruption should require an explicit choice");
    split.choose(split.evaluate().issues.begin()->first, sdk::Replacement::Skip);
    b.apply(split);
    require(!b.get(lab).active, "collection unexpectedly enabled a package");
    auto other = lab_source;
    other.manifest["platforms"] = {"incompatible"};
    require(!sdk::inspect_import(other.pack(), "other.zip").front().error.empty(), "incompatible package accepted");
    auto invalid =
        zip({{"sample.retas-plugin.json",
              payload(R"({"id":"abc","abi":2,"title":"x","library":"../bad.so","capabilities":[],"contributes":[]})")},
             {"bad.so", payload("bad")}});
    require(!sdk::inspect_import(invalid, "unsafe.zip").front().error.empty(), "unsafe library path");
}
int hold_directory() {
    auto channel = transport::inherited();
    std::array<uint8_t, 4096> name{};
    require(channel.read(name), "missing directory name");
    auto root = path_of(reinterpret_cast<const char*>(name.data()));
    std::array<uint8_t, 1> ack{1};
    {
        sdk::DirectoryLock lock(root);
        channel.write(ack);
        require(channel.read(ack), "missing release");
    }
    channel.write(ack);
    return 0;
}
void transaction_boundaries(const fs::path& source, const fs::path& host, const fs::path& self) {
    Temporary tmp;
    Repository repo(tmp.path, host);
    Source provider(source, "workbench");
    auto packet = provider.pack();
    auto plan = repo.plan();
    plan.add(item(packet));
    plan.toggle(lab, true);
    repo.approve(plan);
    refused([&] { plan.apply(repo.plugins, repo.prefs, {}); }, "a fresh profile installed a module");
    require(fs::is_empty(repo.directory), "session-only install changed files");
    {
        transport::Process other(fs::absolute(self), transport::Role::Plugin);
        auto channel = other.endpoint();
        std::array<uint8_t, 4096> name{};
        auto path = utf8(repo.directory);
        require(path.size() < name.size(), "installation test path too long");
        std::ranges::copy(path, name.begin());
        channel.write(name);
        std::array<uint8_t, 1> signal{};
        require(channel.read(signal), "second process failed to hold directory");
        bool busy = false;
        try {
            repo.apply(plan);
        } catch (const sdk::Error& e) {
            busy = e.status == STAR_BUSY;
        }
        require(busy && fs::is_empty(repo.directory) && !fs::exists(repo.profile),
                "another process's lease did not protect installation");
        channel.write(signal);
        require(channel.read(signal), "directory lease release failed");
    }
    repo.apply(plan);
    auto old = repo.get(lab);
    auto enabled = sdk::read_profile(repo.profile);
    auto other = tmp.path / "other";
    fs::copy(repo.directory, other, fs::copy_options::recursive);
    Plugins alternate({}, host);
    alternate.scan(other);
    require(sdk::restore_enabled(alternate, enabled).empty() && !alternate.entries().front().active,
            "custom folder reused authorization from another location");
    sdk::Plan changed(alternate, enabled, fs::canonical(other));
    changed.toggle(lab, true);
    require(!changed.approved(changed.evaluate().order.front()), "review in a new directory inherited consent");
    enabled.directory.clear();
    require(sdk::restore_enabled(alternate, enabled, true).empty() && alternate.entries().front().active,
            "relocated sibling failed to restore");
    alternate.disable(lab);
    auto file = alternate.entries().front();
    auto original = read_file(file.library);
    store(file.library, *payload("changed after scan"));
    for (auto mode : {PluginMode::SeparateProcess, PluginMode::TrustedInProcess})
        refused([&] { alternate.enable(lab, ~0u, mode); }, "changed native image retained its approval");
    refused([&] { (void)sdk::installed_package(file); }, "backup accepted modified module bytes");
    write_file_atomic(file.library, original);
    auto reserved = repo.plan();
    reserved.remove(lab);
    refused([&] { reserved.apply(repo.plugins, repo.prefs, {}); }, "fresh profile removed installed package");
    require(repo.get(lab).active && repo.get(lab).activation == old.activation, "failed removal lost activation");
    auto before = read_file(repo.profile);
    auto disabled = repo.plan();
    disabled.toggle(lab, false);
    disabled.apply(repo.plugins, repo.prefs, {});
    require(!repo.get(lab).active && read_file(repo.profile) == before, "session enable state persisted");
    auto start = repo.plan();
    start.toggle(lab, true);
    repo.apply(start);
    auto copy = repo.get(lab);
    // Fail the profile publication after staging. The already-running module
    // must remain usable with the same activation identity.
    refused([&] { repo.plugins.apply(repo.directory, {}, [] { throw std::runtime_error("refused publication"); }); },
            "profile refusal accepted");
    require(repo.get(lab).activation == copy.activation && repo.get(lab).active,
            "publication failure unloaded original module");
    auto record = Json::parse(read_file(repo.profile));
    record["pluginManager"]["enabled"][lab]["mode"] = "invalid";
    store(repo.profile, *payload(record.dump()));
    auto malformed = sdk::read_profile(repo.profile);
    require(!malformed.issue.empty() && malformed.enabled.empty(), "bad profile kept authorizations");
    auto invalid = repo.plan();
    invalid.remove(lab);
    refused([&] { repo.apply(invalid); }, "malformed profile was overwritten");
    require(fs::exists(old.library), "bad profile allowed removal");
}
void repair_installation(const fs::path& source, const fs::path& host) {
    Temporary temp;
    Repository repo(temp.path, host);
    Source provider(source, "workbench");
    auto packet = provider.pack();
    auto install = repo.plan();
    install.add(item(packet));
    repo.apply(install);
    auto info = repo.get(lab);
    require(!info.active, "install unexpectedly activated code");
    auto archive = temp.path / "plugins.zip";
    sdk::backup_plugins(std::array{info}, {}, archive, false);
    store(info.library, *payload("modified library"));
    repo.plugins.scan(repo.directory);
    auto replace = repo.plan();
    replace.add(item(packet));
    repo.apply(replace);
    auto fresh = repo.get(lab);
    require(fresh.fingerprint == info.fingerprint && !fresh.active &&
                *sdk::installed_package(fresh).original == *packet,
            "reinstall did not repair a disabled library");
    auto original = fresh.library.parent_path() / ".star-original.zip";
    fs::remove(original);
    refused([&] { (void)sdk::installed_package(fresh); }, "missing original package was ignored");
    auto restore = repo.plan();
    restore.import_files(std::array{archive});
    repo.apply(restore);
    require(*sdk::installed_package(repo.get(lab)).original == *packet, "restore did not repair package cache");
    auto custom = repo.plan();
    custom.rows.at(lab).tags = std::vector<std::string>{"temporary"};
    repo.apply(custom);
    auto erase = repo.plan();
    erase.remove(lab);
    repo.apply(erase);
    auto again = repo.plan();
    again.import_files(std::array{archive});
    again.choose(lab, sdk::Replacement::Skip);
    again.choose(lab, sdk::Replacement::UsePackage);
    require(!again.rows.at(lab).tags && again.rows.at(lab).saved_tags, "skip lost the previous tag baseline");
    repo.apply(again);
    require(!repo.plan().rows.at(lab).tags, "backup defaults did not replace retained local labels");
}
void loose_manifests(const fs::path& source, const fs::path& host) {
    Temporary temp;
    Repository repo(temp.path, host);
    Source lab_source(source, "workbench");
    auto data = lab_source.manifest;
    data["library"] = "notes.txt";
    auto unrelated = repo.directory / "notes.txt";
    auto notes = payload("Personal notes, not a plugin");
    store(unrelated, *notes);
    auto descriptor = repo.directory / "notes.retas-plugin.json";
    store(descriptor, *payload(data.dump()));
    data["id"] = "second.id";
    store(repo.directory / "shared.retas-plugin.json", *payload(data.dump()));
    repo.plugins.scan(repo.directory);
    auto remove = repo.plan();
    remove.remove(lab);
    repo.apply(remove);
    require(std::ranges::equal(read_file(unrelated), *notes) && !fs::exists(descriptor) &&
                repo.plugins.entries().size() == 1,
            "uninstall removed shared file");
    auto final = repo.plan();
    final.remove("second.id");
    repo.apply(final);
    require(std::ranges::equal(read_file(unrelated), *notes), "uninstall removed unrelated file");
}
void bounded_archives(const fs::path& source) {
    Temporary temp;
    Source provider(source, "workbench");
    auto descriptor = payload(provider.manifest.dump());
    sdk::ArchiveMembers members{{"one.retas-plugin.json", descriptor},
                                {"two.retas-plugin.json", descriptor},
                                {provider.manifest.at("library").get<std::string>(), provider.library}};
    auto path = temp.path / "many.zip";
    store(path, *zip(members));
    auto exceeds = [&](sdk::ImportBudget& budget) {
        try {
            (void)sdk::inspect_import(path, budget);
        } catch (const sdk::Error& e) {
            return e.status == STAR_LIMIT;
        }
        return false;
    };
    sdk::ImportBudget budget;
    budget.expanded = provider.library->size() + descriptor->size() * 2;
    require(exceeds(budget), "shared library reads bypassed the cumulative budget");
    auto packet = provider.pack();
    store(path, *zip({{"a.zip", packet}, {"b.zip", packet}}));
    budget = {};
    budget.expanded = packet->size() * 2 + provider.library->size() + descriptor->size() * 2;
    require(exceeds(budget), "nested ZIPs did not share the expansion budget");
    store(path, *packet);
    budget = {};
    budget.compressed = packet->size();
    require(sdk::inspect_import(path, budget).size() == 1 && exceeds(budget), "multi-select reset the input budget");
    for (size_t i = 0; i < 255; ++i)
        members[std::to_string(i) + ".retas-plugin.json"] = descriptor;
    store(path, *zip(members));
    budget = {};
    auto initial = budget.expanded;
    require(exceeds(budget) && budget.expanded == initial,
            "excessive manifest count was not rejected before reading members");
    Json bad = {{"format", "star.plugins/1"},
                {"plugins", Json::array({{{"id", lab},
                                          {"title", "Drawing lab"},
                                          {"version", "1"},
                                          {"mode", "trusted"},
                                          {"enabled", true},
                                          {"file", "packages/workbench.zip"},
                                          {"sha256", std::string(64, '0')},
                                          {"settings", nullptr}}})}};
    auto receipt = zip({{"star-plugins.json", payload(bad.dump())}, {"packages/workbench.zip", packet}});
    auto input = sdk::inspect_import(receipt, "backup.zip");
    require(input.size() == 1 && !input.front().package && !input.front().error.empty(), "damaged backup accepted");
    auto folders = zip({{"a/workbench.retas-plugin.json", descriptor},
                        {"a/" + provider.manifest.at("library").get<std::string>(), provider.library},
                        {"b/workbench.retas-plugin.json", descriptor},
                        {"b/" + provider.manifest.at("library").get<std::string>(), provider.library}});
    auto pairs = sdk::inspect_import(folders, "pairs.zip");
    require(pairs.size() == 2 && pairs.front().package && pairs.back().package, "collection of manifest pairs");
}
void schema_cases(const fs::path& source) {
    Source provider(source, "workbench");
    auto raw = provider.manifest.at("settings");
    auto schema = sdk::preference_schema(raw, RETAS_UI);
    auto values =
        schema->resolve(R"({"version":1,"values":{"inkWidth":9,"exponent":0,"squareSize":"8","inkColor":"#fffffe"}})");
    require(values.at("inkWidth") == 9 && values.at("squareSize") == 8 && values.at("exponent") == 2 &&
                values.at("inkColor") == "#fffffe",
            "a stale field damaged a valid preference");
    require(schema->resolve(R"({"version":2,"values":{"inkWidth":9}})") == schema->defaults,
            "schema mismatch loaded a snapshot");
    require(sdk::preference_text(raw.at("title"), "it") == "Drawing lab", "label fallback");
    refused([&] { (void)sdk::preference_schema(raw, 0); }, "settings without UI authority");
    auto invalid = [&](auto edit) {
        auto d = raw;
        auto& sections = d.at("panels")[0].at("sections");
        edit(sections[0].at("items"), sections[1].at("items"));
        refused([&] { (void)sdk::preference_schema(d, RETAS_UI); }, "invalid preference declaration accepted");
    };
    invalid([](auto& a, auto& b) { a[0]["key"] = b[0].at("key"); });
    invalid([](auto& a, auto&) { a[0]["ux"]["visibleWhen"] = {{"key", "pressureEnabled"}, {"equals", true}}; });
    invalid([](auto& a, auto& b) {
        a[0]["ux"]["enabledWhen"] = {{"key", "inkMode"}, {"equals", "fixed"}};
        b[1]["ux"]["enabledWhen"] = {{"key", "pressureEnabled"}, {"equals", true}};
    });
    invalid([](auto& a, auto&) { a[1]["step"] = 0.7; });
    invalid([](auto&, auto& b) { b[1]["choices"][1]["value"] = "current"; });
    invalid([](auto&, auto& b) { b[2]["default"] = "#F0"; });
    invalid([](auto&, auto& b) { b[2]["ux"]["control"] = "file"; });
    invalid([](auto&, auto& b) { b[0]["default"] = "1"; });
    invalid([](auto&, auto& b) { b[0]["ux"]["control"] = "toggle"; });
    auto bad = provider.manifest;
    for (auto& item : bad.at("contributes"))
        if (item.contains("settingsPanel"))
            item["settingsPanel"] = "unknown";
    refused(
        [&] {
            PluginInfo info;
            sdk::manifest(info, bad);
        },
        "link to an unknown settings panel");
    auto ask = provider.manifest;
    ask["requires"] =
        Json::array({{{"plugin", "upstream"}, {"ranges", Json::array({{{"minimum", "2"}, {"maximum", "1.9"}}})}}});
    refused([&] { (void)sdk::package_details(ask); }, "empty dependency interval");
    ask["requires"][0]["ranges"][0] = {{"minimum", "2"}, {"maximum", "2.0.0"}, {"includeMaximum", true}};
    auto ranges = sdk::package_details(ask)->requirements.front().ranges;
    require(ranges.front().accepts({2, 0, 0}) && !ranges.front().accepts({2, 0, 1}), "inclusive bounds ignored");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--plugin-channel")
            return hold_directory();
        require(argc == 3, "Expected providers and extension host");
        schema_cases(argv[1]);
        bounded_archives(argv[1]);
        transaction_boundaries(argv[1], argv[2], argv[0]);
        loose_manifests(argv[1], argv[2]);
        repair_installation(argv[1], argv[2]);
        catalog(argv[1], argv[2]);
        backups(argv[1], argv[2]);
        std::cout << "Plugin package transactions, version ranges, restart, rollback and recovery passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
