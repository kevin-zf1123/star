#include "sut_catalog.hpp"
#ifdef __ANDROID__
#include "../../platform/android.hpp"
#endif
#include "sut_material.hpp"
#include "../../studio/paths.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <numeric>
#include <string>

namespace retas::brush::sut {
namespace {
namespace fs = std::filesystem;
void require(bool value) {
    if (!value)
        throw MissingMaterial();
}
void append_member(Bytes& tar, std::string_view path, View bytes) {
    require(path.size() < 100 && !path.empty());
    std::array<std::uint8_t, 512> header{};
    std::copy(path.begin(), path.end(), header.begin());
    auto octal = [&](int start, int length, std::uint64_t value) {
        char tmp[32]{};
        auto [end, status] = std::to_chars(tmp, tmp + sizeof(tmp), value, 8);
        require(status == std::errc{} && end - tmp <= length);
        auto target = header.begin() + start;
        std::fill_n(target, length, '0');
        std::copy(tmp, end, target + length - (end - tmp));
    };
    octal(100, 7, 0644);
    octal(108, 7, 0);
    octal(116, 7, 0);
    octal(124, 11, bytes.size());
    octal(136, 11, 0);
    std::fill_n(header.begin() + 148, 8, ' ');
    header[156] = '0';
    constexpr std::string_view tag = "ustar";
    std::copy(tag.begin(), tag.end(), header.begin() + 257);
    header[263] = header[264] = '0';
    octal(148, 6, std::accumulate(header.begin(), header.end(), 0u));
    header[154] = 0;
    tar.insert(tar.end(), header.begin(), header.end());
    tar.insert(tar.end(), bytes.begin(), bytes.end());
    tar.insert(tar.end(), (512 - bytes.size() % 512) % 512, 0);
}
bool missing(const Style& style) {
    return (style.paper && !style.paper->material) ||
           std::ranges::any_of(style.tip_list(), [](const auto& img) { return img && !img->material; }) ||
           (style.dual && missing(*style.dual));
}
bool equivalent(const Image& a, const Image& b) {
    return a && b && a->width == b->width && a->height == b->height && a->pixels == b->pixels && a->tones == b->tones;
}
std::shared_ptr<const Style> attach(const std::shared_ptr<const Style>& current, const Style& native) {
    if (!current || !missing(*current))
        return current;
    auto result = std::make_shared<Style>(*current);
    for (auto& tip : (result->tips.empty() ? result->parked_tips : result->tips))
        if (tip && !tip->material)
            for (const auto& source : native.tip_list())
                if (equivalent(tip, source)) {
                    tip = source;
                    break;
                }
    if (result->paper && !result->paper->material && equivalent(result->paper, native.paper))
        result->paper = native.paper;
    if (result->dual)
        result->dual = attach(result->dual, native.dual ? *native.dual : native);
    return result;
}
}  // namespace
std::optional<Catalog> installed_catalog(const fs::path& tools, const fs::path& materials, std::string_view language) {
    std::vector<fs::path> roots;
    std::vector<fs::path> shared;
#if defined(__APPLE__) && !defined(RETAS_MOBILE)
    if (auto* home = std::getenv("HOME"); home && *home)
        roots.push_back(studio::path_of(home) / "Library/CELSYS");
    shared.emplace_back("/Library/Application Support/CELSYS/CLIPStudio/Common/Material");
#elif defined(RETAS_MOBILE)
    if (auto* home = std::getenv("HOME"); home && *home)
        roots.push_back(studio::path_of(home) / "Documents/CELSYS");
#elif defined(_WIN32)
    if (auto* path = _wgetenv(L"APPDATA"); path && *path)
        roots.push_back(fs::path(path) / "CELSYSUserData/CELSYS");
    if (auto* home = _wgetenv(L"USERPROFILE"); home && *home)
        roots.push_back(fs::path(home) / "Documents/CELSYS");
    if (auto* common = _wgetenv(L"PROGRAMDATA"); common && *common)
        shared.push_back(fs::path(common) / "CELSYS/CLIPStudio/Common/Material");
#endif
    auto folder = [](const fs::path& path) {
        std::error_code ec;
        return fs::is_directory(path, ec);
    };
    Catalog catalog;
    auto add_materials = [&](const fs::path& path) {
        if (folder(path) && std::ranges::find(catalog.roots, path) == catalog.roots.end())
            catalog.roots.push_back(path);
    };
    if (!materials.empty()) {
        if (!folder(materials))
            return {};
        auto source = materials;
        for (auto dir : {"CLIPStudioCommon/Material", "CLIPStudio/Common/Material", "Common/Material", "Material"})
            if (folder(materials / dir)) {
                source = materials / dir;
                break;
            }
        if (source.filename() == "Install" || source.filename() == "Install2")
            source = source.parent_path();
        add_materials(source);
        if (source.parent_path().filename() == "CLIPStudioCommon")
            roots.insert(roots.begin(), source.parent_path().parent_path());
    }
    auto probe = [&](const fs::path& dir) {
        if (!catalog.database.empty())
            return;
        std::error_code ec;
        auto path = dir / "EditImageTool.todb";
        if (fs::is_regular_file(fs::symlink_status(path, ec)))
            catalog.database = path;
    };
    if (!tools.empty()) {
        if (!folder(tools))
            return {};
        auto base = tools;
        if (base.extension() == ".app")
            base = base.parent_path();
        for (auto child : {"", "Tool", "CLIPStudioPaintVer1_5_0/Tool", "CELSYS/CLIPStudioPaintVer1_5_0/Tool",
                           "CELSYSUserData/CELSYS/CLIPStudioPaintVer1_5_0/Tool"})
            probe(base / child);
        const auto locale = language == "ja" ? "japanese" : language == "zh-Hans" ? "chinese_sc" : "english";
        for (auto child : {"App/Settings/PAINT/Tool", "Settings/PAINT/Tool", "CLIP STUDIO PAINT/Settings/PAINT/Tool",
                           "CLIP STUDIO 1.5/App/Settings/PAINT/Tool", "PAINT/Tool", "Tool", ""}) {
            auto dir = base / child;
            if (!catalog.database.empty())
                break;
            if (folder(dir))
                for (auto name : {locale, "english", "japanese", "chinese_sc", "chinese_tc", "other"})
                    probe(dir / name);
        }
        if (catalog.database.empty())
            return {};
        auto parent = catalog.database.parent_path();
        if (parent.filename() == "Tool")
            parent = parent.parent_path();
        if (parent.filename() == "CLIPStudioPaintVer1_5_0")
            parent = parent.parent_path();
        add_materials(parent / "CLIPStudioCommon/Material");
        add_materials(parent / "Material");
        add_materials(base / "CLIPStudio/Common/Material");
        add_materials(base / "Common/Material");
    }
    for (const auto& root : roots) {
        probe(root / "CLIPStudioPaintVer1_5_0/Tool");
        add_materials(root / "CLIPStudioCommon/Material");
    }
    for (const auto& path : shared)
        add_materials(path);
    if (catalog.database.empty())
        return {};
    return catalog;
}
MaterialFile material_file(const Catalog& catalog, std::string_view name) {
    // Only one known data member plus the four public catalog members can
    // enter an export. No recursive traversal or private sync files.
    if (name.starts_with(".:"))
        name.remove_prefix(2);
    std::vector<std::string> parts;
    while (!name.empty()) {
        auto pos = name.find(':');
        auto part = name.substr(0, pos);
        require(!part.empty() && part.size() < 100 && part != ".." && part != "." &&
                part.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-. _") ==
                    part.npos);
        parts.emplace_back(part);
        if (pos == name.npos)
            break;
        name.remove_prefix(pos + 1);
    }
    if (!parts.empty() && (parts[0] == "Install" || parts[0] == "Install2"))
        parts.erase(parts.begin());
    if (!parts.empty() && parts.front().starts_with("Paint"))
        parts.insert(parts.begin(), "Install");
    require(parts.size() == 5 && parts[3] == "data" && parts.back().starts_with("material") &&
            parts.back().ends_with(".layer"));
    require(parts[2].size() >= 16 && parts[2].find_first_not_of("0123456789abcdefABCDEF-") == std::string::npos);
    const auto relative = parts[0] + "/" + parts[1] + "/" + parts[2];
    const std::string art = "data/" + parts.back();
    const std::array<std::string, 5> members{"catalog.zip", "info.zip", art, "thumbnail/thumbnail.png",
                                             "icedata/layerData.xml"};
    for (const auto& root : catalog.roots) {
        MaterialFile file;
        file.catalog = ".:" + parts[0] + ":" + parts[1] + ":" + parts[2];
        file.path = file.catalog + ":data:" + parts.back();
#ifdef __ANDROID__
        // Scoped storage grants a tree URI, not a file system path. Resolve
        // just the validated material being imported on the worker thread.
        const auto provider = studio::utf8(root);
        if (provider.ends_with("/CSP/Material") || provider.ends_with("/CSP/Catalog/Material")) {
            auto data = android::csp_material(provider, relative + "/" + art);
            if (!data)
                continue;
            for (const auto& member : members) {
                if (member == art)
                    append_member(file.data, member, *data);
                else if (auto body = android::csp_material(provider, relative + "/" + member))
                    append_member(file.data, member, *body);
            }
            file.data.insert(file.data.end(), 1024, 0);
            return file;
        }
#endif
        auto base = root / parts[0] / parts[1] / parts[2];
        const auto layer = base / "data" / parts.back();
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(layer, ec)))
            continue;
        auto parent = fs::canonical(root);
        for (unsigned i = 0; i < 3; ++i) {
            parent /= parts[i];
            require(fs::is_directory(fs::symlink_status(parent)));
        }
        require(fs::canonical(base) == parent);
        for (const auto& member : members) {
            auto path = base / member;
            const auto folder = path.parent_path();
            const auto kind = fs::symlink_status(folder);
            if (folder != base && kind.type() == fs::file_type::not_found)
                continue;
            require(fs::is_directory(kind));
            if (member != art && !fs::exists(fs::symlink_status(path)))
                continue;
            require(fs::is_regular_file(fs::symlink_status(path)));
            append_member(file.data, member, read_file(path));
        }
        file.data.insert(file.data.end(), 1024, 0);
        return file;
    }
    throw MissingMaterial();
}
void recover_materials(RegisteredTool& tool, const Catalog& catalog, double dpi) {
    if (!tool.style || tool.source || !tool.id.starts_with("csp-") || tool.id.size() < 36)
        return;
    // The exact registered UUID matters even when the display name was edited.
    auto id = tool.id.substr(0, 36);
    if (id.find_first_not_of("0123456789abcdefABCDEF", 4) != std::string::npos)
        return;
    auto library = read_installed(catalog, id, false, dpi);
    if (library.brushes.size() != 1)
        return;
    const auto& original = library.brushes.front();
    tool.style = attach(tool.style, *original.style);
    tool.initial_style = attach(tool.initial_style, original.initial_style ? *original.initial_style : *original.style);
    if (!tool.initial_style)
        tool.initial_style = original.initial_style;
    tool.source = original.source;
}
}  // namespace retas::brush::sut
