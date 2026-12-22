#include "retas/capacity.hpp"
#include "retas/score_swf_export.hpp"
#include "retas/cut_folder_swf_export.hpp"
#include "retas/cut_folder_model_path.hpp"
#include "retas/management_file.hpp"
#include "retas/tsf.hpp"
#include "../io/swf_movie.hpp"
#include "../io/project/cut_folder_export_storage.hpp"
#include "../io/native_ascii_string.hpp"
#include "batch_path.hpp"
#include "../document/modal_document_guard.hpp"
#include "../canvas/raster/native_storage.hpp"
#include <fstream>
#include <map>
#include <set>
#include <bit>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace retas {
namespace {
constexpr auto max_bytes = retas::capacity::bytes;
struct Ledger {
    swf_detail::Budget swf;
    std::uint64_t bytes{};
    void visit(std::uint64_t n) { swf.step(n); }
    void allocate(std::uint64_t n) {
        modal_detail::charge(bytes, n, max_bytes, "Score SWF cumulative storage overflow");
    }
};
std::string prefix(std::string_view s) {
    return std::string(s.substr(0, s.find('\0')));
}
std::string label(const ScoreCell& cell) {
    return {cell.label.begin(), std::find(cell.label.begin(), cell.label.end(), 0)};
}
std::string fold(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
void component(std::string_view s) {
    if (s.empty() || s == "." || s == ".." || s.size() > 255 || s.find_first_of("/\\:") != s.npos ||
        std::ranges::any_of(s, [](unsigned char c) { return c < 32 || c >= 127; }))
        throw std::invalid_argument("Unsafe Score SWF path component");
}
// 4C5910: rightmost decimal run, followed by up to two suffix slots. A
// label is not a filename: do not strip its last extension before parsing.
std::optional<std::uint32_t> number(std::string text) {
    text = prefix(text);
    if (text.size() > 255)
        throw std::length_error("Score source number exceeds255 bytes");
    for (auto& c : text) {
        if (static_cast<unsigned char>(c) >= 128)
            throw std::invalid_argument("Score source number requires ASCII");
        if (c >= 'a' && c <= 'z')
            c -= 32;
    }
    auto end = text.size();
    while (end && (text[end - 1] < '0' || text[end - 1] > '9'))
        --end;
    if (!end)
        return {};
    auto begin = end;
    while (begin && text[begin - 1] >= '0' && text[begin - 1] <= '9')
        --begin;
    std::uint32_t n{};
    for (auto i = begin; i < end; ++i) {
        const auto digit = unsigned(text[i] - '0');
        if (n > (2147483647u - digit) / 10)
            throw std::out_of_range("Score source number exceeds int32");
        n = n * 10 + digit;
    }
    if (!n)
        return {};
    n = std::min(n, 6000u);
    const auto valid = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '-'; };
    const unsigned a = end < text.size() && valid(text[end]) ? unsigned(text[end]) : 0,
                   b = a && end + 1 < text.size() && valid(text[end + 1]) ? unsigned(text[end + 1]) : 0;
    return a ? (n << 16) | (b << 8) | a : n;
}
struct Group {
    std::filesystem::path path;
    std::string name;
    bool numeric{};
    std::vector<std::filesystem::path> entries;
    std::map<std::string, std::filesystem::path> exact;
    std::map<std::uint32_t, std::filesystem::path> numbers;
    std::vector<std::string> entry_numbers;
};
struct Column {
    ScoreSwfColumnResult result;
    std::optional<std::size_t> group;
    std::vector<ScoreCell> cells;
};
std::optional<DocumentData> load(const std::filesystem::path& requested, const BatchImageCodecs& codecs, Ledger& b) {
    b.visit(1);
    const auto path = batch_path_detail::safe_path(requested);
    const auto state = std::filesystem::symlink_status(path);
    if (state.type() == std::filesystem::file_type::not_found)
        return {};
    if (!std::filesystem::is_regular_file(state))
        throw std::invalid_argument("Score SWF source must be a direct regular file");
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        throw std::runtime_error("Cannot open Score SWF source");
    const auto size = in.tellg();
    if (size < 0 || size > std::streamoff(max_bytes))
        throw std::length_error("Score SWF source size overflow");
    b.allocate(std::uint64_t(size));
    b.visit(std::uint64_t(size));
    Bytes bytes(static_cast<std::size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("Short Score SWF source read");
    auto ext = fold(path.extension().string());
    if (!ext.empty())
        ext.erase(ext.begin());
    const auto* codec = codecs.find(ext);
    if (!codec || !codec->decode)
        throw std::invalid_argument("No Score SWF source decoder");
    auto image = codec->decode(ext, bytes, b.swf.stop);
    b.visit(1);
    modal_detail::data_charge(image.data, b.bytes);
    return std::move(image.data);
}
struct Sources {
    Ledger& budget;
    std::filesystem::path destination;
    std::string cut_name;
    std::vector<std::filesystem::path> protected_paths;
    std::vector<Group> groups;
    std::map<std::filesystem::path, std::size_t> group_ids;
    void protect(const std::filesystem::path& p) {
        if (p.empty())
            return;
        budget.visit(1);
        budget.allocate(sizeof(std::filesystem::path) * 2 +
                        p.native().size() * sizeof(std::filesystem::path::value_type) + 64);
        protected_paths.push_back(batch_path_detail::safe_path(p));
    }
    Sources(const CutFolderRoot& root, const std::filesystem::path& output, Ledger& b, bool numbers) : budget(b) {
        destination = batch_path_detail::safe_path(output);
        const auto path = batch_path_detail::safe_path(root.directory());
        cut_name = path.filename().string();
        component(cut_name);
        const auto kind = root.archive().info.kind;
        if (kind != 1 && kind != 2)
            throw std::invalid_argument("SWF requires a kind1/2 CutFolder");
        protect(root.archive_path());
        protect(root.management_path());
        for (const auto& m : root.model_bindings())
            protect(m.host_path);
        // Protect all expanded inputs, including channels not selected for output.
        budget.allocate(root.child_count() * sizeof(CutFolderChildView));
        for (const auto& view : root.child_folders()) {
            budget.visit(1);
            const auto group_path = batch_path_detail::safe_path(view.path);
            const auto name = group_path.filename().string();
            component(name);
            protect(group_path / "cfinfo.cf6");
            budget.allocate(sizeof(Group) * 2 +
                            group_path.native().size() * sizeof(std::filesystem::path::value_type) * 2 + name.size() +
                            256);
            Group group{group_path, name, bool(view.flags & 8), {}, {}, {}, {}};
            for (const auto& entry : view.owner.index().entries) {
                budget.visit(entry.filename.size() + entry.number.size() + 1);
                const auto filename = prefix(entry.filename);
                component(filename);
                const auto source = group_path / filename;
                protect(source);
                budget.allocate(source.native().size() * sizeof(std::filesystem::path::value_type) * 2 +
                                sizeof(std::filesystem::path) * 2 + filename.size() * 4 + entry.number.size() * 2 +
                                512);
                group.entries.push_back(source);
                group.entry_numbers.push_back(prefix(entry.number));
                if (numbers) {
                    const auto text = prefix(entry.number);
                    if (group.numeric) {
                        if (const auto n = number(text))
                            group.numbers.try_emplace(*n, source);
                    } else {
                        native_ascii_detail::ascii_only(
                            std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                        group.exact.try_emplace(text, source);
                    }
                }
            }
            group_ids.emplace(group_path, groups.size());
            groups.push_back(std::move(group));
        }
    }
    std::vector<std::size_t> channel(const CutFolderRoot& root, std::uint32_t mask) {
        std::vector<std::size_t> ids;
        budget.allocate(root.child_count(mask) * (sizeof(CutFolderChildView) + sizeof(std::size_t) * 2));
        for (const auto& view : root.child_folders(mask)) {
            budget.visit(1);
            ids.push_back(group_ids.at(batch_path_detail::safe_path(view.path)));
        }
        return ids;
    }
    std::map<std::string, std::size_t> bank_groups(const CutFolderRoot& root, ScoreBank bank) {
        std::map<std::string, std::size_t> names;
        const auto append = [&](std::uint32_t mask) {
            for (auto id : channel(root, mask)) {
                budget.allocate(groups[id].name.size() + 128);
                names.try_emplace(fold(groups[id].name), id);
            }
        };
        if (root.archive().info.kind == 1) {
            append(2);
            append(bank == ScoreBank::Primary ? 4 : 8);
        } else if (bank == ScoreBank::Derived)
            append(8);
        return names;
    }
    void check_output(const std::filesystem::path& path) {
        budget.visit(1);
        if (batch_path_detail::safe_path(path) != path)
            throw std::invalid_argument("SWF output identity changed");
        const auto state = std::filesystem::symlink_status(path);
        const bool exists = state.type() != std::filesystem::file_type::not_found;
        if (exists && !std::filesystem::is_regular_file(state))
            throw std::invalid_argument("SWF output must be a direct file or new path");
        for (const auto& input : protected_paths) {
            budget.visit(1);
            if (path == input || (exists && std::filesystem::exists(input) && std::filesystem::equivalent(path, input)))
                throw std::invalid_argument("SWF cannot replace a source file");
        }
    }
    void publish(const std::filesystem::path& path, const Bytes& bytes) {
        check_output(path);
        std::filesystem::create_directories(path.parent_path());
        check_output(path);
        storage_detail::write_checked(path, bytes, [&] { check_output(path); });
    }
};
struct CutJob {
    CutFolderSwfResult result;
    std::size_t group;
};
struct ScoreWhiteList {
    struct Row {
        bool enabled{};
        std::set<std::string> labels;
    };
    std::map<std::pair<std::uint32_t, std::string>, Row> rows;
    bool active{};
    void prepare(const std::vector<CutJob>& jobs, const Sources& sources, Ledger& budget) {
        for (const auto& job : jobs)
            if (job.result.channel == 4 || job.result.channel == 8) {
                const auto& name = sources.groups[job.group].name;
                budget.visit(name.size() + 1);
                budget.allocate(name.size() * 2 + sizeof(Row) + 256);
                rows.try_emplace(std::pair{job.result.channel, fold(name)});
            }
    }
    void add(const ScoreData& score, const CutFolderSwfPackageOptions& options, Ledger& budget) {
        active = true;
        for (const auto channel : {4u, 8u}) {
            const auto first = rows.lower_bound({channel, {}});
            if (first == rows.end() || first->first.first != channel)
                continue;
            const auto& bank = channel == 4 ? score.primary_layers : score.derived_layers;
            std::set<std::string> seen;
            for (const auto& row : bank) {
                budget.allocate(row.name.size() * 3 + 256);
                const auto bytes = native_ascii_detail::decode_string(row.name, budget);
                const auto name = fold(std::string(bytes.begin(), bytes.end()));
                const auto at = rows.find({channel, name});
                if (at == rows.end())
                    continue;
                if (seen.insert(name).second && row.field)
                    at->second.enabled = true;
                // RegistedScore scans every same-name row, disabled or not,
                // and every raw8 label, independent of marker/hold semantics.
                if (options.registed_score)
                    for (const auto& cell : row.cells) {
                        budget.visit(9);
                        const auto text = label(cell);
                        native_ascii_detail::ascii_only(
                            std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                        const auto key = fold(text);
                        if (!key.empty() && !at->second.labels.contains(key)) {
                            budget.allocate(key.size() * 3 + 128);
                            at->second.labels.insert(key);
                        }
                    }
            }
        }
    }
    const Row* find(const CutJob& job, const Sources& sources) const {
        if (!active || (job.result.channel != 4 && job.result.channel != 8))
            return nullptr;
        return &rows.at({job.result.channel, fold(sources.groups[job.group].name)});
    }
};
std::vector<CutJob> cut_jobs(const CutFolderRoot& root, Sources& sources, std::uint32_t channels) {
    if (channels & ~15u)
        throw std::invalid_argument("SWF channel mask requires bits1/2/4/8");
    if (root.archive().info.kind == 2)
        channels = 8;
    std::vector<CutJob> jobs;
    for (auto channel : {1u, 2u, 4u, 8u})
        if (channels & channel)
            for (auto id : sources.channel(root, channel)) {
                sources.budget.visit(1);
                const auto& group = sources.groups[id];
                auto path = sources.destination / sources.cut_name;
                if (channel == 1)
                    path /= "-LO";
                else if (channel == 2)
                    path /= "-BG";
                else if (channel == 4)
                    path /= "-Key";
                if (channel == 4 || channel == 8)
                    path /= group.name;
                path /= group.name + ".swf";
                sources.budget.allocate(sizeof(CutJob) * 2 +
                                        (path.native().size() + group.path.native().size()) *
                                            sizeof(std::filesystem::path::value_type) +
                                        128);
                jobs.push_back({{channel, group.path, batch_path_detail::safe_path(path), 0, 0, false}, id});
            }
    return jobs;
}
bool hidden_score(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        throw std::runtime_error("Cannot query Score attributes");
    return bool(attributes & FILE_ATTRIBUTE_HIDDEN);
#else
#ifdef __APPLE__
    struct stat state{};
    if (::lstat(path.c_str(), &state))
        throw std::runtime_error("Cannot query Score flags");
    if (state.st_flags & UF_HIDDEN)
        return true;
#endif
    return path.filename().string().starts_with('.');
#endif
}
// Charge the runtime archive and serializer copies before taking an owning
// snapshot. Runtime loaders have already discarded opaque transport suffixes.
void charge_archive(const Mn6Archive& a, Ledger& b) {
    b.allocate(sizeof(Mn6Archive) * 4);
    const auto text = [&](const Bytes& s) {
        b.visit(s.size() + 1);
        b.allocate(s.size() * 4 + 32);
    };
    const auto& i = a.info;
    for (const auto* s : {&i.text_04, &i.text_10, &i.text_1c, &i.text_28, &i.text_48, &i.paper_name})
        text(*s);
    for (const auto& bank : a.categories)
        for (const auto& c : bank) {
            b.visit(1);
            b.allocate(sizeof(Mn6Category) * 4);
            text(c.name);
            text(c.second_text);
            for (const auto& child : c.children) {
                b.visit(1);
                b.allocate(sizeof(Mn6CategoryChild) * 4);
                text(child.first_text);
                text(child.second_text);
            }
        }
    for (const auto& m : a.models) {
        b.visit(1);
        b.allocate(sizeof(Mn6Model) * 4);
        for (const auto* s : {&m.text_54, &m.text_60, &m.text_6c, &m.image_path})
            text(*s);
    }
    for (const auto& group : a.pencil_groups) {
        b.visit(1);
        b.allocate(sizeof(Mn6PencilGroup) * 4);
        for (const auto& stroke : group.strokes) {
            b.visit(stroke.points.size() + 1);
            b.allocate(sizeof(Mn6Stroke) * 4 + stroke.points.size() * sizeof(Mn6Point) * 4);
        }
    }
}
Bytes read_score(const std::filesystem::path& path, Ledger& b) {
    b.visit(1);
    if (batch_path_detail::safe_path(path) != path ||
        !std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
        throw std::invalid_argument("SXF source must be a direct regular file");
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        throw std::runtime_error("Cannot open SXF source");
    const auto n = in.tellg();
    if (n < 0 || n > std::streamoff(score_max_file_bytes))
        throw std::length_error("SXF copy size overflow");
    b.allocate(std::uint64_t(n));
    b.visit(std::uint64_t(n));
    Bytes out(static_cast<std::size_t>(n));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(out.data()), n))
        throw std::runtime_error("Short SXF source read");
    return out;
}
void score_decode_budget(const Bytes& bytes, Ledger& b) {
    // Read only fixed General dimensions. The codec validates the complete
    // file later; no untrusted count causes a bank allocation before this gate.
    b.allocate(bytes.size() * 4 + sizeof(ScoreData));
    b.visit(bytes.size());
    try {
        Reader r(bytes);
        r.take(8);
        if (r.u16() != 0xff01)
            return;
        auto general = r.section();
        general.u16();
        const auto f = general.i32(), l = general.i32();
        if (f < 4 || f > 6000 || l < 1 || l > 100)
            return;
        b.allocate(std::uint64_t(f) * l * sizeof(ScoreCell) * 3 + std::uint64_t(f) * sizeof(Bytes) * 2 +
                   std::uint64_t(l) * sizeof(ScoreLayer) * 3);
        b.visit(std::uint64_t(f) * l * 3);
    } catch (const FormatError&) {
    }
}
struct PackageFile {
    std::filesystem::path path;
    Bytes bytes;
};
// Native aliases are case insensitive even on the portable host. Register
// directories as well as files, so a later output cannot shadow an earlier one.
struct PackageNames {
    Ledger& budget;
    std::map<std::string, std::pair<std::filesystem::path, bool>> entries;
    void add(const std::filesystem::path& path, bool directory) {
        budget.visit(path.native().size() + 1);
        budget.allocate(path.native().size() * 4 + 256);
        const auto key = fold(path.generic_string());
        const auto [at, inserted] = entries.emplace(key, std::pair{path, directory});
        if (!inserted && (!directory || !at->second.second || at->second.first != path))
            throw std::invalid_argument("SWF package output name collision");
        const auto parent = path.parent_path();
        if (parent != path && !parent.empty()) {
            const auto found = entries.find(fold(parent.generic_string()));
            if (found == entries.end())
                add(parent, true);
            else if (!found->second.second || found->second.first != parent)
                throw std::invalid_argument("SWF package file/directory alias");
        }
    }
};
std::string native_text(std::span<const std::uint8_t> value) {
    return {value.begin(), value.end()};
}
// Compose the existing native substring/MakeRelativePath and RemakePath rules.
// Only remapped candidates under the new root or unchanged external bindings
// have a portable host identity. The rest reject instead of guessing a drive.
void rebind_models(Mn6Archive& archive, std::string_view source_native, std::string_view target_native,
                   const std::filesystem::path& target, const std::vector<CutFolderModelBinding>& bindings,
                   const std::set<std::string>& existing, Ledger& b) {
    for (std::size_t i = 0; i < archive.models.size(); ++i) {
        b.visit(1);
        auto& m = archive.models[i];
        const auto old = native_text(m.image_path);
        if (old.empty())
            continue;
        const auto relative = save_cut_folder_model_path(source_native, old, b.swf.stop);
        if (!relative.relative_path_flag)
            continue;
        const auto candidate = relative.image_path.empty()
                                   ? std::string(target_native)
                                   : load_cut_folder_model_path(target_native, relative.image_path,
                                                                relative.relative_path_flag, b.swf.stop);
        const auto key = fold(candidate), base = fold(std::string(target_native));
        bool present{};
        if (key == base || key.starts_with(base + "\\")) {
            auto host = target;
            std::size_t at = target_native.size();
            while (at < candidate.size()) {
                if (candidate[at] == '\\') {
                    ++at;
                    continue;
                }
                const auto end = candidate.find('\\', at);
                const auto part = candidate.substr(at, end == candidate.npos ? candidate.size() - at : end - at);
                component(part);
                host /= part;
                if (end == candidate.npos)
                    break;
                at = end;
            }
            present = existing.contains(fold(host.generic_string()));
        } else if (key == fold(old) && i < bindings.size() && !bindings[i].host_path.empty()) {
            const auto path = batch_path_detail::safe_path(bindings[i].host_path);
            present = std::filesystem::exists(path);
        } else
            throw std::invalid_argument("Remapped model has no portable host identity");
        m.image_path = present ? ascii(candidate) : Bytes{};
        m.relative_path_flag = 0;
    }
}
}  // namespace
std::vector<ScoreSwfColumnResult> export_score_swf(const ScoreDocument& document, const CutFolderRoot& root,
                                                   const std::filesystem::path& output_root, ScoreSwfOptions options,
                                                   BatchImageCodecs codecs, std::stop_token stop) {
    Ledger budget{{stop}};
    budget.visit(1);
    const auto& score = document.data();
    validate_score(score);
    if (!score.general.fps || score.general.fps > 255)
        throw std::invalid_argument("Score SWF requires1..255 FPS");
    const auto fps = score.general.fps;
    if (root.archive().info.kind == 2)
        options = {false, true};
    budget.allocate(codecs.storage());
    Sources sources(root, output_root, budget, true);
    sources.protect(document.path());
    std::vector<Column> columns;
    const auto snapshot = [&](ScoreBank bank, bool enabled) {
        if (!enabled)
            return;
        const auto names = sources.bank_groups(root, bank);
        const auto& layers = bank == ScoreBank::Primary ? score.primary_layers : score.derived_layers;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            budget.visit(1);
            budget.allocate(sizeof(Column) * 2 + layers[i].cells.size() * sizeof(ScoreCell) +
                            layers[i].name.size() * 2 + 1024);
            Column column;
            column.result.bank = bank;
            column.result.column = i;
            if (layers[i].field) {
                const auto projected = native_ascii_detail::decode_string(layers[i].name, budget);
                const std::string name(projected.begin(), projected.end());
                const auto found = names.find(fold(name));
                if (found != names.end()) {
                    column.group = found->second;
                    const auto& group = sources.groups[*column.group];
                    auto path = sources.destination / sources.cut_name;
                    if (bank == ScoreBank::Primary)
                        path /= "-Key";
                    path /= group.name;
                    path /= group.name + ".swf";
                    budget.allocate(path.native().size() * sizeof(std::filesystem::path::value_type) + 128);
                    column.result.path = batch_path_detail::safe_path(path);
                    column.cells.reserve(layers[i].cells.size());
                    for (const auto& cell : layers[i].cells) {
                        budget.visit(1);
                        column.cells.push_back({cell.marker, cell.label, {}});
                    }
                }
            }
            columns.push_back(std::move(column));
        }
    };
    snapshot(ScoreBank::Primary, options.key);
    snapshot(ScoreBank::Derived, options.inbetween);
    for (const auto& column : columns)
        if (column.group)
            sources.check_output(column.result.path);
    std::vector<ScoreSwfColumnResult> results;
    results.reserve(columns.size());
    for (auto& column : columns) {
        budget.visit(1);
        if (column.group) {
            const auto& group = sources.groups[*column.group];
            const auto loader = [&](std::size_t at) -> std::optional<DocumentData> {
                budget.visit(1);
                const auto text = label(column.cells[at]);
                std::optional<std::filesystem::path> path;
                if (group.numeric) {
                    if (const auto n = number(text)) {
                        const auto i = group.numbers.find(*n);
                        if (i != group.numbers.end())
                            path = i->second;
                    }
                } else {
                    native_ascii_detail::ascii_only(
                        std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                    const auto i = group.exact.find(text);
                    if (i != group.exact.end())
                        path = i->second;
                }
                return path ? load(*path, codecs, budget) : std::nullopt;
            };
            auto bytes = swf_detail::encode_column(column.cells, fps, loader, budget.swf);
            if (!bytes.empty()) {
                sources.publish(column.result.path, bytes);
                column.result.generated = true;
                column.result.bytes = bytes.size();
            }
        }
        results.push_back(std::move(column.result));
    }
    return results;
}
std::vector<CutFolderSwfResult> export_cut_folder_swf(const CutFolderRoot& root,
                                                      const std::filesystem::path& output_root, std::uint32_t channels,
                                                      BatchImageCodecs codecs, std::stop_token stop) {
    Ledger budget{{stop}};
    budget.visit(1);
    budget.allocate(codecs.storage());
    Sources sources(root, output_root, budget, false);
    auto jobs = cut_jobs(root, sources, channels);
    for (const auto& job : jobs)
        sources.check_output(job.result.path);
    std::vector<CutFolderSwfResult> results;
    results.reserve(jobs.size());
    for (auto& job : jobs) {
        budget.visit(1);
        const auto& entries = sources.groups[job.group].entries;
        auto movie = swf_detail::encode_sequence(
            entries.size(), [&](auto at) { return load(entries[at], codecs, budget); }, budget.swf);
        if (!movie.bytes.empty()) {
            sources.publish(job.result.path, movie.bytes);
            job.result.generated = true;
            job.result.bytes = movie.bytes.size();
            job.result.frames = movie.frames;
        }
        results.push_back(std::move(job.result));
    }
    return results;
}
CutFolderSwfPackageResult export_cut_folder_swf_package(const CutFolderRoot& root,
                                                        const std::filesystem::path& output_root,
                                                        const CutFolderSwfPackageOptions& requested,
                                                        BatchImageCodecs codecs, std::stop_token stop) {
    Ledger budget{{stop}};
    budget.visit(1);
    if (requested.output_model_root.size() > 65535)
        throw std::length_error("SWF output model root exceeds65535 input bytes");
    const auto native_view =
        std::string_view(requested.output_model_root).substr(0, requested.output_model_root.find('\0'));
    if (native_view.size() > 259)
        throw std::length_error("SWF output model root exceeds259 bytes");
    budget.allocate(native_view.size() + sizeof(CutFolderSwfPackageOptions));
    const CutFolderSwfPackageOptions options{requested.channels,          requested.export_whole,
                                             requested.core_retas_score,  requested.no_create_no_image_folder,
                                             std::string(native_view),    requested.registed_score,
                                             requested.enable_score_layer};
    budget.allocate(codecs.storage());
    Sources sources(root, output_root, budget, false);
    auto jobs = cut_jobs(root, sources, options.channels);
    CutFolderSwfPackageResult result;
    result.directory = sources.destination / sources.cut_name;
    result.archive_path = result.directory / (sources.cut_name + ".mn6");
    result.management_path = result.directory / (sources.cut_name + ".mng");
    const auto fresh = [&] {
        budget.visit(1);
        if (batch_path_detail::safe_path(result.directory) != result.directory ||
            std::filesystem::symlink_status(result.directory).type() != std::filesystem::file_type::not_found)
            throw std::invalid_argument("SWF package requires a fresh output CutFolder");
    };
    fresh();
    // Validate/freeze all borrowed root state and native paths before codecs.
    const auto source_directory = batch_path_detail::safe_path(root.directory());
    const auto source_native = std::string(root.native_model_root());
    const auto target_native = prefix(options.output_model_root);
    if (source_native.empty() || target_native.empty() || target_native.back() == '\\')
        throw std::invalid_argument("SWF package requires source/output native model roots without trailing backslash");
    (void)save_cut_folder_model_path(source_native, source_native, stop);
    (void)save_cut_folder_model_path(target_native, target_native, stop);
    charge_archive(root.archive(), budget);
    auto archive = root.archive();
    budget.allocate(root.model_bindings().size() * sizeof(CutFolderModelBinding) * 2);
    std::vector<CutFolderModelBinding> bindings;
    for (const auto& binding : root.model_bindings()) {
        budget.allocate(binding.native_path.size() * 2 +
                        binding.host_path.native().size() * sizeof(std::filesystem::path::value_type) * 2);
        CutFolderModelBinding copy;
        copy.native_path = binding.native_path;
        copy.host_path = binding.host_path;
        bindings.push_back(std::move(copy));
    }
    archive.version = 0x100;
    archive.info.kind = 2;
    archive.info.field_54 = 1;
    archive.selected_model = 0;
    if (!options.export_whole)
        for (std::size_t i = 6; i < 10; ++i) {
            archive.info.base.lengths[i].value_bits = 0;
            archive.info.base.lengths[i].unit = 1;
        }
    struct ScoreSource {
        std::size_t result_index;
        Bytes raw;
        std::optional<ScoreData> score;
    };
    std::vector<ScoreSource> scores;
    std::size_t visited{};
    for (const auto& entry : std::filesystem::directory_iterator(source_directory)) {
        budget.visit(entry.path().native().size() + 1);
        if (++visited > retas::capacity::count)
            throw std::length_error("SWF package Score discovery count overflow");
        if (!std::filesystem::is_regular_file(entry.symlink_status()) || hidden_score(entry.path()) ||
            fold(entry.path().extension().string()) != ".sxf")
            continue;
        const auto path = batch_path_detail::safe_path(entry.path());
        component(path.filename().string());
        sources.protect(path);
        budget.allocate(sizeof(ScoreSource) * 2 + sizeof(CutFolderSwfScoreResult) * 2 + path.native().size() * 8 +
                        1024);
        scores.push_back({result.scores.size(), {}, {}});
        result.scores.push_back({path, result.directory / path.filename(), {}, {}});
    }
    PackageNames names{budget, {}};
    names.add(result.directory, true);
    names.add(result.archive_path, false);
    names.add(result.management_path, false);
    std::vector<std::filesystem::path> directories;
    std::set<std::filesystem::path> explicit_directories;
    const auto add_directory = [&](const std::filesystem::path& p) {
        names.add(p, true);
        budget.visit((p.native().size() + 1) * std::bit_width(explicit_directories.size() + 1));
        if (explicit_directories.insert(p).second) {
            budget.allocate(p.native().size() * 8 + 256);
            directories.push_back(p);
        }
    };
    const bool need_scores = options.core_retas_score || options.registed_score || options.enable_score_layer;
    for (auto& score : scores) {
        auto& r = result.scores[score.result_index];
        names.add(r.path, false);
        if (options.core_retas_score) {
            r.tsf_path = r.path;
            r.tsf_path.replace_extension(".tsf");
            names.add(r.tsf_path, false);
        }
        score.raw = read_score(r.source, budget);
        if (need_scores) {
            score_decode_budget(score.raw, budget);
            try {
                score.score = decode_score(score.raw);
            } catch (const FormatError& error) {
                r.load_error = error.what();
                r.tsf_path.clear();
            }
        }
    }
    ScoreWhiteList white_list;
    if (options.registed_score || options.enable_score_layer) {
        white_list.prepare(jobs, sources, budget);
        for (const auto& score : scores)
            if (score.score)
                white_list.add(*score.score, options, budget);
    }
    for (auto& job : jobs) {
        const auto* row = white_list.find(job, sources);
        if (row && options.enable_score_layer && !row->enabled) {
            job.result.filtered = true;
            continue;
        }
        names.add(job.result.path, false);
        if (!options.no_create_no_image_folder || !sources.groups[job.group].entries.empty())
            add_directory(job.result.path.parent_path());
    }
    // Movie generation is private until the entire package has been prepared.
    // This also freezes the candidate-existence time for native model cloning.
    std::vector<PackageFile> movies;
    std::set<std::string> model_existing{fold(result.directory.generic_string())};
    for (const auto& dir : directories) {
        auto p = dir;
        while (p != result.directory && p != p.parent_path()) {
            model_existing.insert(fold(p.generic_string()));
            p = p.parent_path();
        }
    }
    for (auto& job : jobs) {
        if (job.result.filtered) {
            result.movies.push_back(std::move(job.result));
            continue;
        }
        sources.check_output(job.result.path);
        const auto& group = sources.groups[job.group];
        const auto* row = white_list.find(job, sources);
        auto movie = swf_detail::encode_sequence(
            group.entries.size(),
            [&](auto at) -> std::optional<DocumentData> {
                if (row && options.registed_score) {
                    const auto number = fold(group.entry_numbers[at]);
                    budget.visit(number.size() + 1);
                    native_ascii_detail::ascii_only(
                        std::span(reinterpret_cast<const std::uint8_t*>(number.data()), number.size()));
                    if (number.empty() || !row->labels.contains(number))
                        return {};
                }
                return load(group.entries[at], codecs, budget);
            },
            budget.swf);
        if (!movie.bytes.empty()) {
            budget.allocate(movie.bytes.size() + sizeof(PackageFile));
            job.result.generated = true;
            job.result.bytes = movie.bytes.size();
            job.result.frames = movie.frames;
            movies.push_back({job.result.path, std::move(movie.bytes)});
            model_existing.insert(fold(job.result.path.generic_string()));
            add_directory(job.result.path.parent_path());
        }
        result.movies.push_back(std::move(job.result));
    }
    rebind_models(archive, source_native, target_native, result.directory, bindings, model_existing, budget);
    auto mn6 = cut_folder_detail::encode_runtime_mn6(archive, target_native, root.metadata_encoding(), stop);
    auto mng = cut_folder_detail::encode_runtime_mng(archive.info, stop);
    budget.allocate(mn6.size() + mng.size());
    std::vector<PackageFile> sidecars;
    const bool has_scores = std::ranges::any_of(scores, [](const auto& s) { return bool(s.score); });
    if (options.core_retas_score && has_scores) {
        TsfSwfSidecarContext context;
        std::int32_t width{}, height{}, dpi{};
        management_integer(mng, 1, width, stop);
        management_integer(mng, 2, height, stop);
        management_integer(mng, 3, dpi, stop);
        context.width = std::uint32_t(width);
        context.height = std::uint32_t(height);
        context.dpi = std::uint32_t(dpi);
        // Native association reopens the newly saved MN6, so runtime edits
        // pass through its archive string writer/reader before TSF copying.
        context.title =
            native_ascii_detail::decode_string(native_ascii_detail::encode_string(archive.info.text_04), budget);
        context.episode =
            native_ascii_detail::decode_string(native_ascii_detail::encode_string(archive.info.text_10), budget);
        std::vector<std::filesystem::path> groups;
        for (const auto& dir : directories)
            if (dir.parent_path() == result.directory && dir.filename() != "-Key")
                groups.push_back(dir);
        // Every generated leaf contains only SWF; it has an empty CF06. No
        // Flash metadata reader is installed in the native readable registry.
        const auto rank = [](const std::string& n) {
            return n == "Layout" || n == "-LO" ? -4
                   : n == "BG" || n == "-BG"   ? -3
                   : n == "Key Animation"      ? -2
                   : n == "Inbetween"          ? -1
                                               : 0;
        };
        std::stable_sort(groups.begin(), groups.end(), [&](const auto& a, const auto& b) {
            budget.visit(a.native().size() + b.native().size() + 1);
            const auto x = a.filename().string(), y = b.filename().string();
            return rank(x) != rank(y) ? rank(x) < rank(y) : fold(x) < fold(y);
        });
        for (const auto& group : groups) {
            const auto name = group.filename().string();
            budget.allocate(name.size() + sizeof(Bytes) + 256);
            context.groups.push_back(ascii(name));
            const auto path = group / "cfinfo.cf6";
            names.add(path, false);
            sidecars.push_back({path, save_native_cel_folder_index({})});
        }
        for (const auto& score : scores)
            if (score.score) {
                const auto& g = score.score->general;
                budget.allocate(std::uint64_t(g.frame_count) * (std::uint64_t(g.layer_count) * 2 + 3) * 256 +
                                context.groups.size() * sizeof(TsfItem) * 2 + 4096);
                auto bytes = encode_tsf(make_tsf_swf_sidecar(*score.score, context));
                budget.allocate(bytes.size());
                sidecars.push_back({result.scores[score.result_index].tsf_path, std::move(bytes)});
            }
    }
    for (const auto& [name, is_directory] : names.entries) {
        (void)is_directory;
        budget.visit(name.size() + 1);
    }
    for (const auto& r : result.scores) {
        sources.check_output(r.path);
        if (!r.tsf_path.empty())
            sources.check_output(r.tsf_path);
    }
    sources.check_output(result.archive_path);
    sources.check_output(result.management_path);
    for (const auto& s : sidecars)
        sources.check_output(s.path);
    fresh();
    // No rollback/delete: complete-file atomic publication and a retained
    // prefix on later I/O failure, including metadata before SXF/TSF.
    std::filesystem::create_directories(result.directory);
    for (const auto& dir : directories) {
        budget.visit(1);
        batch_path_detail::safe_path(dir);
        std::filesystem::create_directories(dir);
    }
    for (const auto& movie : movies)
        sources.publish(movie.path, movie.bytes);
    sources.publish(result.archive_path, mn6);
    sources.publish(result.management_path, mng);
    for (const auto& score : scores)
        sources.publish(result.scores[score.result_index].path, score.raw);
    for (const auto& sidecar : sidecars)
        sources.publish(sidecar.path, sidecar.bytes);
    return result;
}
}  // namespace retas
