#include "app.hpp"
#include "../../canvas/raster/native_storage.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <sys/stat.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#ifdef __ANDROID__
#include <dlfcn.h>
#endif
#endif

namespace retas::studio {
namespace {
using Json = nlohmann::json;
bool natural_less(std::string_view a, std::string_view b) {
    while (!a.empty() && !b.empty()) {
        auto digit = [](char c) { return '0' <= c && c <= '9'; };
        if (digit(a.front()) && digit(b.front())) {
            auto count = [](std::string_view s) { return std::min(s.size(), s.find_first_not_of("0123456789")); };
            const auto na = count(a), nb = count(b);
            auto x = a.substr(0, na), y = b.substr(0, nb);
            while (x.starts_with('0'))
                x.remove_prefix(1);
            while (y.starts_with('0'))
                y.remove_prefix(1);
            if (x.size() != y.size())
                return x.size() < y.size();
            if (x != y)
                return x < y;
            if (na != nb)
                return na < nb;
            a.remove_prefix(na);
            b.remove_prefix(nb);
        } else {
            if (a.front() != b.front())
                return static_cast<unsigned char>(a.front()) < static_cast<unsigned char>(b.front());
            a.remove_prefix(1);
            b.remove_prefix(1);
        }
    }
    return a.size() < b.size();
}

std::string lower(std::string_view text) {
    std::string s(text);
    for (auto& c : s)
        if ('A' <= c && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
#ifndef _WIN32
// Distinguish files downloaded together within the same second.
std::int64_t time_key(auto t) {
    auto seconds = std::clamp<std::int64_t>(t.tv_sec, -9000000000000LL, 9000000000000LL);
    return seconds * 1000000 + t.tv_nsec / 1000;
}
#endif
std::pair<std::int64_t, std::int64_t> timestamps(const fs::path& path) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrs)) {
        auto key = [](FILETIME time) {
            auto ticks = (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            return std::int64_t(ticks / 10) - 11644473600000000LL;
        };
        return {key(attrs.ftCreationTime), key(attrs.ftLastWriteTime)};
    }
#elif defined(__APPLE__) || defined(__FreeBSD__)
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0) {
#ifdef __APPLE__
        return {time_key(st.st_birthtimespec), time_key(st.st_mtimespec)};
#else
        return {time_key(st.st_birthtim), time_key(st.st_mtim)};
#endif
    }
#elif defined(__linux__) && defined(STATX_BTIME)
    struct statx st{};
#if defined(__ANDROID__) && __ANDROID_API__ < 30
    // Use the public Bionic entry point where it exists. Android 10 may
    // forbid this syscall, even when the underlying kernel supports it.
    using Statx = int (*)(int, const char*, int, unsigned, struct statx*);
    static auto query = reinterpret_cast<Statx>(dlsym(RTLD_DEFAULT, "statx"));
    auto rc = query ? query(AT_FDCWD, path.c_str(), 0, STATX_BTIME | STATX_MTIME, &st) : -1;
#else
    auto rc = ::statx(AT_FDCWD, path.c_str(), 0, STATX_BTIME | STATX_MTIME, &st);
#endif
    if (rc == 0 && (st.stx_mask & STATX_MTIME)) {
        auto modified = time_key(st.stx_mtime);
        return {st.stx_mask & STATX_BTIME ? time_key(st.stx_btime) : modified, modified};
    }
    struct stat fallback{};
    if (::stat(path.c_str(), &fallback) == 0) {
        auto modified = time_key(fallback.st_mtim);
        return {modified, modified};
    }
#endif
    std::error_code ec;
    auto t = fs::last_write_time(path, ec);
    const auto n = ec ? 0 : std::chrono::duration_cast<std::chrono::microseconds>(t.time_since_epoch()).count();
    return {n, n};
}
}  // namespace
bool BrowserRule::matches(std::string_view name) const {
    auto full = lower(name);
    auto stem = full.substr(0, full.find_last_of('.'));
    return full.starts_with(lower(prefix)) && (stem.ends_with(lower(suffix)) || full.ends_with(lower(suffix))) &&
           full.find(lower(contains)) != std::string::npos;
}
std::string BrowserRules::identity(const BrowserItem& item) {
    return item.record ? "library/" + std::to_string(item.record) : item.group + "/" + item.name;
}
std::string BrowserRules::number(std::string_view name) {
    const auto last = name.find_last_of("0123456789");
    if (last == name.npos)
        return {};
    auto first = last;
    while (first && name[first - 1] >= '0' && name[first - 1] <= '9')
        --first;
    while (first < last && name[first] == '0')
        ++first;
    return std::string(name.substr(first, last - first + 1));
}
BrowserRule BrowserRules::lookup(std::string scope) const {
    for (;;) {
        if (auto it = entries.find(scope); it != entries.end())
            return it->second;
        if (scope.empty())
            return {};
        auto slash = scope.rfind('/');
        scope.resize(slash == scope.npos ? 0 : slash);
    }
}
void BrowserRules::load(const fs::path& settings) {
    file = fs::absolute(settings);
    file.replace_extension(".gallery.msgpack");
    if (!fs::is_regular_file(fs::symlink_status(file)))
        return;
    original = read_file(file);
    auto doc = Json::from_msgpack(original);
    if (!doc.is_object())
        throw std::runtime_error("reference.library_error");
    decltype(entries) loaded;
    for (auto& [scope, row] : doc.items()) {
        auto& rule = loaded[scope];
        rule.order = PictureOrder(std::clamp(row.value("order", 0), 0, int(PictureOrder::Custom)));
        rule.descending = row.value("descending", false);
        rule.follow = row.value("follow", false);
        rule.prefix = row.value("prefix", "");
        rule.suffix = row.value("suffix", "");
        rule.contains = row.value("contains", "");
        rule.manual = row.value("manual", std::vector<std::string>{});
    }
    entries = std::move(loaded);
}
void BrowserRules::save() {
    if (file.empty())
        return;
    Json doc = Json::object();
    for (auto& [scope, r] : entries)
        doc[scope] = {{"order", int(r.order)}, {"descending", r.descending}, {"follow", r.follow}, {"prefix", r.prefix},
                      {"suffix", r.suffix},    {"contains", r.contains},     {"manual", r.manual}};
    const auto bytes = Json::to_msgpack(doc);
    Bytes data(bytes.begin(), bytes.end());
    if (data == original)
        return;
    fs::create_directories(file.parent_path());
    storage_detail::write_matching(file, data, original.empty() ? nullptr : &original);
    original = std::move(data);
}
void BrowserRules::sort(std::vector<BrowserItem>& items, const BrowserRule& rule) {
    std::erase_if(items, [&](const auto& item) { return !rule.matches(item.name); });
    struct Key {
        std::string name, group;
        std::int64_t stamp{};
        std::size_t rank{};
    };
    std::map<std::string, std::size_t> order;
    if (rule.order == PictureOrder::Custom)
        for (auto& id : rule.manual)
            order.try_emplace(id, order.size());
    std::vector<Key> keys;
    std::vector<std::size_t> indices;
    keys.reserve(items.size());
    for (const auto& item : items) {
        Key key{lower(item.name), lower(item.group)};
        if (rule.order == PictureOrder::Created || rule.order == PictureOrder::Modified) {
            auto [it, added] = dates.try_emplace(item.file);
            if (added)
                it->second = timestamps(item.file);
            key.stamp = rule.order == PictureOrder::Created ? it->second.first : it->second.second;
        }
        if (!order.empty()) {
            auto it = order.find(identity(item));
            key.rank = it == order.end() ? order.size() : it->second;
        }
        indices.push_back(keys.size());
        keys.push_back(std::move(key));
    }
    std::stable_sort(indices.begin(), indices.end(), [&](std::size_t i, std::size_t j) {
        if (rule.descending && rule.order != PictureOrder::Custom)
            std::swap(i, j);
        auto& a = keys[i];
        auto& b = keys[j];
        if (a.rank != b.rank)
            return a.rank < b.rank;
        if (a.stamp != b.stamp)
            return a.stamp < b.stamp;
        if (a.name != b.name)
            return rule.order == PictureOrder::Name ? a.name < b.name : natural_less(a.name, b.name);
        return natural_less(a.group, b.group);
    });
    std::vector<BrowserItem> result;
    result.reserve(items.size());
    for (auto i : indices)
        result.push_back(std::move(items[i]));
    items.swap(result);
}
void BrowserRules::reorder(const std::string& scope, const std::vector<BrowserItem>& items, std::size_t from,
                           std::size_t to) {
    if (from >= items.size() || to >= items.size() || from == to)
        return;
    auto rule = lookup(scope);
    rule.order = PictureOrder::Custom;
    rule.descending = false;
    auto& list = rule.manual;
    std::vector<std::string> visible;
    std::set<std::string> present;
    for (const auto& item : items) {
        visible.push_back(identity(item));
        present.insert(visible.back());
    }
    auto moved = visible.at(from);
    visible.erase(visible.begin() + from);
    visible.insert(visible.begin() + to, std::move(moved));
    auto cursor = visible.begin();
    for (auto& id : list)
        if (present.erase(id) && cursor != visible.end())
            id = *cursor++;
    list.insert(list.end(), cursor, visible.end());
    entries[scope] = std::move(rule);
    save();
}
std::string App::browser_scope(const BrowserView& state) const {
    if (state.group.starts_with("album/"))
        return "library/" + state.group.substr(6);
    if (state.group.starts_with("external")) {
        auto root = utf8(state.directory);
        std::ranges::replace(root, '/', '|');
        return "external/" + root + state.group.substr(8);
    }
    if (state.group.starts_with("project")) {
        auto root = utf8(project.source_path().empty() ? project.root() : project.source_path());
        std::ranges::replace(root, '/', '|');
        return "project/" + root + state.group.substr(7);
    }
    return state.group;
}
void App::open_browser_settings(ui::Id view) {
    const auto scope = browser_scope(browsers.at(view));
    const auto& panel = panels.layout.panels.at(view);
    browser_editor = BrowserEditor{view,
                                   scope,
                                   picture_rules.lookup(scope),
                                   !scope.empty() && !picture_rules.entries.contains(scope),
                                   panel.include_subfolders,
                                   panel.all_projects};
    rebuild = true;
}
void App::browser_settings(ui::Rect viewport) {
    if (!browser_editor || !browsers.contains(browser_editor->view)) {
        browser_editor.reset();
        return;
    }
    auto& draft = *browser_editor;
    const float w = std::min(viewport.w - 18, 464.f), h = std::min(viewport.h - 18, 514.f);
    ui::Widget dialog{Dlg, 0, ui::Kind::Modal, {(viewport.w - w) / 2, (viewport.h - h) / 2, w, h}, 32};
    dialog.radius = ui::design::radius.dialog;
    auto close = [this] {
        browser_editor.reset();
        rebuild = true;
    };
    settings_modal(std::move(dialog), BrowserRuleCancel, close);
    label(dynamic_id++, Dlg, {15, 7, w - 65, 32}, tr("browser.options"), 16);
    put({BrowserRuleBody, Dlg, ui::Kind::Group, {13, 46, w - 18, h - 101}});
    const float width = w - 41, left = std::min(width * .34f, 115.f);
    float y = 0;
    switch_row(BrowserRuleProjects, BrowserRuleBody, {0, y, width, 32},
               {{BrowserRuleCurrent, tr("browser.currentProject"),
                 [this] {
                     browser_editor->all_projects = false;
                     rebuild = true;
                 }},
                {BrowserRuleAll, tr("browser.openProjects"),
                 [this] {
                     browser_editor->all_projects = true;
                     rebuild = true;
                 }}},
               draft.all_projects);
    y += 39;
    label(dynamic_id++, BrowserRuleBody, {0, y, width - 63, 30}, tr("browser.nested"), 13);
    glass_toggle(
        BrowserRuleNested, BrowserRuleBody, {width - 58, y, 56, 30}, "", draft.nested,
        [this] {
            browser_editor->nested = !browser_editor->nested;
            rebuild = true;
        },
        true, tr("browser.nested"));
    y += 37;
    auto changed = [this] {
        browser_editor->inherit = false;
        rebuild = true;
    };
    if (!draft.scope.empty()) {
        button(
            BrowserRuleInherit, BrowserRuleBody, {0, y, width, 30}, tr("browser.inherit"),
            [this] {
                auto& d = *browser_editor;
                d.inherit = !d.inherit;
                if (d.inherit) {
                    auto scope = d.scope;
                    auto pos = scope.rfind('/');
                    d.value = picture_rules.lookup(pos == scope.npos ? std::string{} : scope.substr(0, pos));
                }
                rebuild = true;
            },
            draft.inherit);
        y += 36;
    } else {
        label(dynamic_id++, BrowserRuleBody, {0, y, width, 26}, tr("browser.global"), 13);
        y += 32;
    }
    label(dynamic_id++, BrowserRuleBody, {0, y, left, 31}, tr("browser.sort"), 13);
    dropdown(BrowserRuleOrder, BrowserRuleBody, {left, y, width - left, 31},
             {tr("browser.numeric"), tr("browser.name"), tr("browser.created"), tr("browser.modified"),
              tr("browser.manual")},
             std::size_t(draft.value.order), [this, changed](auto i) {
                 browser_editor->value.order = PictureOrder(i);
                 changed();
             });
    y += 37;
    const bool manual = draft.value.order == PictureOrder::Custom;
    button(
        BrowserRuleReverse, BrowserRuleBody, {0, y, width, 30}, tr(manual ? "browser.dragOrder" : "browser.reverse"),
        [this, changed] {
            auto& r = browser_editor->value;
            r.descending = !r.descending;
            changed();
        },
        !manual && draft.value.descending, !manual);
    y += 38;
    auto field = [&](ui::Id id, const char* name, std::string BrowserRule::* member) {
        label(dynamic_id++, BrowserRuleBody, {0, y, left, 31}, tr(name), 13);
        ui::Widget entry{id, BrowserRuleBody, ui::Kind::TextField, {left, y, width - left, 31}, 0, draft.value.*member};
        entry.accessible_name = tr(name);
        entry.on_event = [this, member](auto& s, ui::Id id, const ui::Event& e) {
            if (e.type == ui::Input::Change && browser_editor) {
                browser_editor->value.*member = s.get(id).text;
                browser_editor->inherit = false;
                if (s.contains(BrowserRuleInherit))
                    s.set_selected(BrowserRuleInherit, false);
            }
        };
        put(std::move(entry));
        y += 37;
    };
    field(BrowserRulePrefix, "browser.prefix", &BrowserRule::prefix);
    field(BrowserRuleSuffix, "browser.suffix", &BrowserRule::suffix);
    field(BrowserRuleContains, "browser.contains", &BrowserRule::contains);
    button(
        BrowserRuleFollow, BrowserRuleBody, {0, y, width, 31}, tr("browser.follow"),
        [this, changed] {
            auto& flag = browser_editor->value.follow;
            flag = !flag;
            changed();
        },
        draft.value.follow);
    y += 37;
    button(BrowserRuleClear, BrowserRuleBody, {0, y, width, 30}, tr("browser.clearFilter"), [this, changed] {
        auto& r = browser_editor->value;
        r.prefix.clear();
        r.suffix.clear();
        r.contains.clear();
        changed();
    });
    y += 38;
    scene().set_vertical_scroll(BrowserRuleBody, y, 0, 35);
    const auto side = (w - 32) / 3;
    button(BrowserRuleReset, Dlg, {11, h - 44, side, 32}, tr("dialogs.reset"), [this, changed] {
        browser_editor->value = {};
        changed();
    });
    auto apply = [this, close](bool global) {
        auto d = *browser_editor;
        auto old = picture_rules.entries;
        if (global)
            picture_rules.entries[""] = d.value;
        if (!d.scope.empty() && (d.inherit || global))
            picture_rules.entries.erase(d.scope);
        else
            picture_rules.entries[d.scope] = d.value;
        try {
            picture_rules.save();
        } catch (const std::exception& e) {
            picture_rules.entries = std::move(old);
            message(tr(e.what()));
            return;
        }
        gallery_scope(d.view, d.nested, d.all_projects);
        picture_rules.dates.clear();
        for (auto& [id, state] : browsers) {
            state.followed = 0;
            state.follow_label.clear();
            state.scroll = 0;
        }
        browser_images.grids.clear();
        close();
    };
    button(
        BrowserRuleGlobal, Dlg, {16 + side, h - 44, side, 32}, tr("browser.setGlobal"), [apply] { apply(true); }, false,
        !draft.scope.empty());
    button(
        BrowserRuleApply, Dlg, {21 + side * 2, h - 44, side, 32}, tr("dialogs.done"), [apply] { apply(false); }, true);
}
}  // namespace retas::studio
