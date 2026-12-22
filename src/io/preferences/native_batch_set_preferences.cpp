#include "retas/batch_set_archive.hpp"
#include "retas/native_preference_host.hpp"
#include "../project/cut_folder_internal.hpp"
#include "../../workflow/batch_path.hpp"
#include "../../workflow/batch_text.hpp"
#include "native_preference_encoding.hpp"
#include <algorithm>

namespace retas {
namespace {
using Path = std::filesystem::path;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Native BatchSet operation cancelled");
}
struct Ledger {
    std::size_t bytes{}, nodes{}, records{};
    std::uint64_t work{};
    void charge(std::size_t n) {
        if (n > batch_set_max_bytes - bytes)
            throw std::length_error("Native BatchSet size overflow");
        bytes += n;
    }
    void record_count(std::size_t n, std::size_t size) {
        if (n > INT32_MAX)
            throw std::length_error("BatchSet count exceeds i32");
        count(static_cast<std::int32_t>(n), size);
    }
    std::size_t count(std::int32_t value, std::size_t size) {
        const auto n = value > 0 ? std::size_t(value) : 0;
        if (n > batch_set_max_nodes - nodes)
            throw std::length_error("Native BatchSet count overflow");
        nodes += n;
        charge(n * size);
        return n;
    }
};
struct Load {
    const Path& root;
    const NativeBatchSetDefaults& defaults;
    std::stop_token stop;
    Ledger ledger;
    NativePreferenceEncoding encoding;
    const NativeBatchSetEnvironment* environment{};
    CelFolderBudget catalog_budget;
    std::vector<NativeBatchOutputCatalog> output_catalogs;
    Load(const Path& r, const NativeBatchSetDefaults& d, std::stop_token s, NativePreferenceEncoding e)
        : root(r), defaults(d), stop(s), encoding(e) {
        native_preference_detail::validate_encoding(e);
    }
    std::optional<NativePreferenceHost> open(const std::string& key) {
        poll(stop);
        auto host = NativePreferenceHost::open(root, key, 1, encoding);
        if (host && std::filesystem::exists(host->path())) {
            const auto size = std::filesystem::file_size(host->path());
            if (size > preference_archive_max_bytes)
                throw std::length_error("Native BatchSet leaf size overflow");
            // Reserve file storage plus conservative decoded/copied text space.
            ledger.charge(std::size_t(size) * 3);
        }
        return host;
    }
    std::int32_t integer(NativePreferenceHost& h, std::string_view key, std::int32_t fallback = 0) {
        poll(stop);
        const auto value = h.lookup(ascii(key), 4, ledger.work);
        return value.status == PrefLookupStatus::Found ? read_pref_i32(value.payload) : fallback;
    }
    std::optional<std::string> text(NativePreferenceHost& h, std::string_view key) {
        poll(stop);
        auto value = h.string_value(ascii(key), ledger.work);
        if (!value)
            return {};
        ledger.charge(value->size());
        return std::string(value->begin(), value->end());
    }
    std::optional<std::string> fallback(const std::optional<std::string>& value) {
        if (!value)
            return {};
        const auto end = value->find('\0');
        const auto size = end == std::string::npos ? value->size() : end;
        if (size > 131070)
            throw std::length_error("Native BatchSet default text exceeds decoded string limit");
        if (encoding.code_page == 20127 && std::any_of(value->begin(), value->begin() + std::ptrdiff_t(size),
                                                       [](unsigned char c) { return c >= 128; }))
            throw std::invalid_argument("Native BatchSet default requires ASCII");
        ledger.charge(size * 2);
        return value->substr(0, size);
    }
    BatchItemCommon common(NativePreferenceHost& h) {
        BatchItemCommon c;
        c.selected = integer(h, "BatchItemSelect", c.selected);
        c.focused = integer(h, "BatchItemFocus", c.focused);
        c.show_dialog = integer(h, "BatchItemShowDialog", c.show_dialog) == 1 ? 1 : 0;
        c.own_setting = integer(h, "BatchItemOwnSetting", c.own_setting);
        for (std::size_t i = 0; i < c.layers.size(); ++i) {
            const auto n = std::to_string(i + 1);
            c.layers[i] = {integer(h, "BatchItemMatLayerSelect" + n), integer(h, "BatchItemMatLayerCheck" + n)};
        }
        c.make_adjust = integer(h, "BatchItemMakeAdjust", c.make_adjust);
        return c;
    }
    BatchInputItem input(NativePreferenceHost& h, std::int32_t kind) {
        BatchInputItem p;
        p.common = common(h);
        p.source_kind = integer(h, "SourceKind", kind == 0 ? 3 : 2);
        p.focus_file = integer(h, "FocusFile");
        p.focus_folder = integer(h, "FocusFolder");
        p.focus_file_top = integer(h, "FocusFileTop");
        p.focus_folder_top = integer(h, "FocusFolderTop");
        p.adf_flag = integer(h, "ADFFlag");
        std::string carry;
        const auto paths = [&](const char* count_key, const char* key, std::vector<std::string>& values,
                               std::int32_t& focus) {
            const auto n = ledger.count(integer(h, count_key), sizeof(std::string));
            values.reserve(n);
            for (std::size_t i = 0; i < n; ++i) {
                if (auto value = text(h, std::string(key) + std::to_string(i + 1)))
                    carry = std::move(*value);
                ledger.charge(carry.size());
                values.push_back(carry);
                focus = std::int32_t(i);
            }
        };
        paths("FileCount", "FilePath", p.files, p.focus_file);
        paths("FolderCount", "FolderPath", p.folders, p.focus_folder);
        return p;
    }
    BatchOutputItem output(NativePreferenceHost& h, std::int32_t kind, std::size_t list_index, std::size_t item_index) {
        BatchOutputItem p;
        p.common = common(h);
        p.source_kind = integer(h, "SourceKind", 2);
        p.divide_flag = integer(h, "DivideFlag");
        p.wait_time = integer(h, "WaitTime");
        p.layer_name = fallback(defaults.layer_name);
        p.path = fallback(defaults.output_path);
        p.number_kind = defaults.number_kind;
        p.number = defaults.number;
        p.extension = "cel";
        p.cut_folder_name = "";
        p.warn = (kind == 1 || kind == 2 || kind == 3 || kind == 5) ? 1 : 0;
        bool stored_path{};
        for (auto field : {std::pair{"LayerName", &p.layer_name}, std::pair{"Path", &p.path},
                           std::pair{"Extension", &p.extension}, std::pair{"CutFolderName", &p.cut_folder_name}})
            if (auto value = text(h, field.first)) {
                if (std::string_view(field.first) == "Path")
                    stored_path = true;
                *field.second = std::move(*value);
            }
        for (auto field :
             {std::pair{"NumberKind", &p.number_kind}, std::pair{"WARN", &p.warn}, std::pair{"Number", &p.number}}) {
            const auto value = h.lookup(ascii(field.first), 4, ledger.work);
            if (value.status == PrefLookupStatus::Found)
                *field.second = read_pref_i32(value.payload);
        }
        if (environment) {
            if (!stored_path)
                p.path = "";
            NativeBatchOutputCatalog state;
            state.list = list_index;
            state.item = item_index;
            const auto requested = batch_text_detail::host_path(*p.path, encoding);
            if (requested.empty() || !std::filesystem::exists(requested)) {
                const auto& documents = environment->documents_directory;
                if (documents.empty() || !documents.is_absolute() ||
                    std::ranges::find(documents.native(), Path::value_type{}) != documents.native().end())
                    throw std::invalid_argument("Native BatchSet requires an explicit absolute Documents directory");
                p.path = batch_text_detail::native_path(documents, encoding);
                state.used_documents = true;
            } else {
                const auto scan_path = std::filesystem::is_directory(requested)
                                           ? batch_path_detail::safe_path(requested, true)
                                           : requested;
                state.catalog = scan_mng_output_catalog(scan_path, environment->catalog, catalog_budget, stop);
                if (!state.catalog.folders.empty())
                    p.cut_folder_name =
                        batch_text_detail::native_path(state.catalog.folders.front().filename(), encoding);
            }
            ledger.charge(sizeof(NativeBatchOutputCatalog) + p.path->size() + p.cut_folder_name->size());
            output_catalogs.push_back(std::move(state));
        }
        return p;
    }
    BatchSet load() {
        BatchSet set;
        set.open_folder = fallback(defaults.open_folder);
        auto host = open("BatchSet");
        if (!host)
            return set;
        const auto n = ledger.count(integer(*host, "BatchSetCount"), sizeof(BatchListSlot));
        set.lists.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto ordinal = std::to_string(i + 1), key = "BatchSet\\BatchList" + ordinal;
            const auto kind = integer(*host, "BatchListKind" + ordinal);
            auto list_host = open(key);
            if (!list_host)
                continue;
            BatchList list;
            const auto m = ledger.count(integer(*list_host, "BatchListCount"), sizeof(BatchItemSlot));
            list.name = text(*list_host, "BatchListName").value_or("");
            list.focus = integer(*list_host, "BatchListFocus", -1);
            list.items.reserve(m);
            for (std::size_t j = 0; j < m; ++j) {
                const auto child = std::to_string(j + 1);
                const auto item_kind = integer(*list_host, "BatchItemKind" + child);
                auto item_host = open(key + "\\BatchItem" + child);
                if (!item_host)
                    continue;
                BatchItemSlot item;
                item.kind = item_kind;
                if (item_kind == 1)
                    item.value = input(*item_host, kind);
                else if (item_kind == 2)
                    item.value = output(*item_host, kind, set.lists.size(), list.items.size());
                else if (item_kind == 23) {
                    auto fill = load_consecutive_fill_preferences(*item_host, {}, ledger.work);
                    ledger.charge(fill.rows.size() * sizeof(ConsecutiveFillRow));
                    item.value = std::move(fill);
                } else if (batch_operation_kind(item_kind)) {
                    std::optional<PrefArchive> inherited;
                    const auto global = batch_operation_global_key(item_kind);
                    if (!global.empty() && !integer(*item_host, "BatchItemOwnSetting", 1)) {
                        inherited.emplace();  // Explicitly resolved missing provider keeps ctor state.
                        if (auto provider = open(std::string(global))) {
                            inherited = load_batch_operation_global_preferences(item_kind, *provider, ledger.work);
                            provider->close();
                        }
                    }
                    auto operation = load_batch_operation_preferences(item_kind, *item_host, ledger.work, inherited);
                    ledger.charge(batch_operation_storage(item_kind, operation));
                    item.value = std::move(operation);
                } else
                    throw std::invalid_argument("Native BatchSet item kind is unsupported: " +
                                                std::to_string(item_kind));
                item_host->close();
                list.items.push_back(std::move(item));
                list.focus = std::int32_t(list.items.size() - 1);
            }
            list_host->close();
            set.lists.push_back({kind, std::move(list)});
        }
        if (auto folder = text(*host, "OpenFolder"))
            set.open_folder = std::move(folder);
        host->close();
        return set;
    }
};
std::string_view prefix(std::string_view text) {
    return text.substr(0, text.find('\0'));
}
std::string_view full_path(std::string_view text, NativePreferenceEncoding encoding) {
    text = prefix(text);
    std::size_t tail = text.size(), separators{};
    for (std::size_t i = 0; i < text.size();) {
        if (native_preference_detail::double_byte(text, i, encoding)) {
            i += 2;
            tail = text.size();
        } else {
            if (text[i] == '\\') {
                ++separators;
                if (tail == text.size())
                    tail = i;
            } else
                tail = text.size();
            ++i;
        }
    }
    if (tail == text.size() || text == "\\" ||
        (text.size() == 3 && text[1] == ':' &&
         ((text[0] >= 'A' && text[0] <= 'Z') || (text[0] >= 'a' && text[0] <= 'z'))))
        return text;
    // Keep the existing explicit boundary for legacy UNC/share/device roots.
    if (text.starts_with("\\\\")) {
        const auto server = text.substr(2, tail - 2);
        if (tail > 2 && separators == 3 && server != "?" && server != ".")
            return text.substr(0, tail);
        throw std::invalid_argument("Native BatchSet trailing UNC/device separator requires legacy PathIsRootA");
    }
    return text.substr(0, tail);
}
struct Field {
    std::string label;
    Bytes payload;
    bool string{};
};
struct Node {
    std::string key;
    std::vector<Field> fields;
    std::vector<Node> children;
    std::size_t wire_bytes{};
};
struct Prepare {
    Ledger ledger;
    std::stop_token stop;
    NativePreferenceEncoding encoding;
    void record(Node& node, std::string label, Bytes payload, bool text = false, std::size_t encoded_size = 0) {
        poll(stop);
        if (ledger.records++ == preference_archive_max_records)
            throw std::length_error("Native BatchSet count overflow");
        const auto wire = 4 + label.size() + (text ? std::max<std::size_t>(1, encoded_size) : payload.size());
        if (wire > preference_archive_max_bytes - node.wire_bytes)
            throw std::length_error("Native BatchSet pending leaf size overflow");
        node.wire_bytes += wire;
        ledger.charge(3 * sizeof(Field) + 2 * (label.size() + payload.size()));
        node.fields.push_back({std::move(label), std::move(payload), text});
    }
    void integer(Node& node, std::string label, std::int32_t value) {
        record(node, std::move(label), pref_i32_payload(value));
    }
    void text(Node& node, std::string label, std::string_view value, bool path = false) {
        value = prefix(value);
        if (value.size() > 65535)
            throw std::length_error("Native BatchSet text C prefix exceeds65535");
        value = path ? full_path(value, encoding) : value;
        if (value.size() > 65535)
            throw std::length_error("Native BatchSet text C prefix exceeds65535");
        std::size_t encoded{};
        for (std::size_t i = 0; i < value.size(); ++i) {
            const auto c = static_cast<unsigned char>(value[i]);
            if (encoding.code_page == 20127 && c >= 128)
                throw std::invalid_argument("Native BatchSet text requires ASCII");
            ++encoded;
            if (c == '\r') {
                if (++i == value.size())
                    throw std::invalid_argument("Native BatchSet text has unsafe trailing CR");
                if (encoding.code_page == 20127 && static_cast<unsigned char>(value[i]) >= 128)
                    throw std::invalid_argument("Native BatchSet text requires ASCII");
            }
        }
        if (encoded > 32767)
            throw std::length_error("Native BatchSet encoded text exceeds32767");
        // Admission precedes copying a potentially large supplied string.
        if (2 * (value.size() + label.size()) + 3 * sizeof(Field) > batch_set_max_bytes - ledger.bytes)
            throw std::length_error("Native BatchSet text exceeds aggregate budget");
        record(node, std::move(label), Bytes(value.begin(), value.end()), true, encoded);
    }
    void common(Node& node, const BatchItemCommon& c) {
        integer(node, "BatchItemSelect", c.selected);
        integer(node, "BatchItemFocus", c.focused);
        integer(node, "BatchItemShowDialog", c.show_dialog);
        integer(node, "BatchItemOwnSetting", c.own_setting);
        for (std::size_t i = 0; i < c.layers.size(); ++i) {
            const auto n = std::to_string(i + 1);
            integer(node, "BatchItemMatLayerSelect" + n, c.layers[i].select);
            integer(node, "BatchItemMatLayerCheck" + n, c.layers[i].check);
        }
        integer(node, "BatchItemMakeAdjust", c.make_adjust);
    }
    Node item(const BatchItemSlot& item, std::string key) {
        Node node{std::move(key), {}, {}};
        if (item.kind == 1) {
            const auto* p = std::get_if<BatchInputItem>(&item.value);
            if (!p)
                throw std::invalid_argument("Native Batch Input kind/value mismatch");
            ledger.record_count(p->files.size(), sizeof(std::string));
            ledger.record_count(p->folders.size(), sizeof(std::string));
            common(node, p->common);
            integer(node, "SourceKind", p->source_kind);
            integer(node, "FocusFile", p->focus_file);
            integer(node, "FocusFolder", p->focus_folder);
            integer(node, "FocusFileTop", p->focus_file_top);
            integer(node, "FocusFolderTop", p->focus_folder_top);
            integer(node, "ADFFlag", p->adf_flag);
            integer(node, "FileCount", std::int32_t(p->files.size()));
            for (std::size_t i = 0; i < p->files.size(); ++i)
                text(node, "FilePath" + std::to_string(i + 1), p->files[i], true);
            integer(node, "FolderCount", std::int32_t(p->folders.size()));
            for (std::size_t i = 0; i < p->folders.size(); ++i)
                text(node, "FolderPath" + std::to_string(i + 1), p->folders[i], true);
        } else if (item.kind == 2) {
            const auto* p = std::get_if<BatchOutputItem>(&item.value);
            if (!p)
                throw std::invalid_argument("Native Batch Output kind/value mismatch");
            if (!p->layer_name || !p->path || !p->number_kind || !p->warn || !p->number || !p->extension ||
                !p->cut_folder_name)
                throw std::invalid_argument("Native Batch Output save requires resolved constructor fields");
            common(node, p->common);
            integer(node, "SourceKind", p->source_kind);
            if (p->layer_name)
                text(node, "LayerName", *p->layer_name);
            integer(node, "DivideFlag", p->divide_flag);
            if (p->path)
                text(node, "Path", *p->path, true);
            if (p->number_kind)
                integer(node, "NumberKind", *p->number_kind);
            if (p->warn)
                integer(node, "WARN", *p->warn);
            if (p->number)
                integer(node, "Number", *p->number);
            if (p->extension)
                text(node, "Extension", *p->extension);
            if (p->cut_folder_name)
                text(node, "CutFolderName", *p->cut_folder_name);
            integer(node, "WaitTime", p->wait_time);
        } else if (item.kind == 23) {
            const auto* p = std::get_if<ConsecutiveFillItem>(&item.value);
            if (!p)
                throw std::invalid_argument("Native BFIL kind/value mismatch");
            if (p->rows.size() > consecutive_fill_max_rows)
                throw std::length_error("Native BFIL rows exceed limit");
            ledger.charge(p->rows.size() * sizeof(ConsecutiveFillRow));
            const auto records = store_consecutive_fill_preferences(*p);
            for (const auto& r : records)
                record(node, std::string(r.label.begin(), r.label.end()), r.payload);
        } else if (batch_operation_kind(item.kind)) {
            const auto* p = std::get_if<BatchOperationItem>(&item.value);
            if (!p)
                throw std::invalid_argument("Native Batch operation kind/value mismatch");
            ledger.charge(batch_operation_storage(item.kind, *p));
            const auto records = store_batch_operation_preferences(item.kind, *p, {}, true);
            for (const auto& r : records)
                record(node, std::string(r.label.begin(), r.label.end()), r.payload);
        } else
            throw std::invalid_argument("Native BatchSet item kind is unsupported: " + std::to_string(item.kind));
        return node;
    }
    Node prepare(const BatchSet& set) {
        if (!set.open_folder)
            throw std::invalid_argument("Native BatchSet save requires an explicit OpenFolder");
        ledger.record_count(set.lists.size(), 2 * sizeof(Node));
        Node root{"BatchSet", {}, {}};
        integer(root, "BatchSetCount", std::int32_t(set.lists.size()));
        root.children.reserve(set.lists.size());
        for (std::size_t i = 0; i < set.lists.size(); ++i) {
            const auto& slot = set.lists[i];
            if (!slot.list)
                continue;
            const auto& list = *slot.list;
            ledger.record_count(list.items.size(), 2 * sizeof(Node));
            const auto ordinal = std::to_string(i + 1);
            integer(root, "BatchListKind" + ordinal, slot.kind);
            Node node{"BatchSet\\BatchList" + ordinal, {}, {}};
            integer(node, "BatchListCount", std::int32_t(list.items.size()));
            text(node, "BatchListName", list.name);
            integer(node, "BatchListFocus", list.focus);
            node.children.reserve(list.items.size());
            for (std::size_t j = 0; j < list.items.size(); ++j) {
                const auto& entry = list.items[j];
                if (!entry.present)
                    continue;
                const auto child = std::to_string(j + 1);
                integer(node, "BatchItemKind" + child, entry.kind);
                node.children.push_back(item(entry, node.key + "\\BatchItem" + child));
            }
            root.children.push_back(std::move(node));
        }
        if (set.open_folder)
            text(root, "OpenFolder", *set.open_folder, true);
        return root;
    }
};
void publish(const Path& root, const Node& node, std::stop_token stop, NativePreferenceEncoding encoding) {
    poll(stop);
    auto writer = NativePreferenceHost::open(root, node.key, 2, encoding);
    for (const auto& field : node.fields) {
        poll(stop);
        if (field.string)
            writer->append_string(ascii(field.label), field.payload);
        else
            writer->append({ascii(field.label), field.payload});
    }
    for (const auto& child : node.children)
        publish(root, child, stop, encoding);
    poll(stop);
    writer->close();
}
}  // namespace
BatchSet load_native_batch_set_preferences(const Path& root, const NativeBatchSetDefaults& defaults,
                                           std::stop_token stop) {
    return load_native_batch_set_preferences(root, defaults, stop, {});
}
BatchSet load_native_batch_set_preferences(const Path& root, const NativeBatchSetDefaults& defaults,
                                           std::stop_token stop, NativePreferenceEncoding encoding) {
    poll(stop);
    Load reader{root, defaults, stop, encoding};
    return reader.load();
}
NativeBatchSetResolved load_native_batch_set_environment(const Path& root, const NativeBatchSetEnvironment& environment,
                                                         const NativeBatchSetDefaults& defaults, std::stop_token stop) {
    return load_native_batch_set_environment(root, environment, defaults, stop, {});
}
NativeBatchSetResolved load_native_batch_set_environment(const Path& root, const NativeBatchSetEnvironment& environment,
                                                         const NativeBatchSetDefaults& defaults, std::stop_token stop,
                                                         NativePreferenceEncoding encoding) {
    poll(stop);
    if (std::ranges::find(root.native(), Path::value_type{}) != root.native().end())
        throw std::invalid_argument("Invalid native BatchSet root path");
    const Path frozen_root = root;
    NativeBatchSetDefaults frozen_defaults;
    Load reader{frozen_root, frozen_defaults, stop, encoding};
    frozen_defaults.open_folder = reader.fallback(defaults.open_folder);
    frozen_defaults.layer_name = reader.fallback(defaults.layer_name);
    frozen_defaults.output_path = reader.fallback(defaults.output_path);
    frozen_defaults.number = defaults.number;
    frozen_defaults.number_kind = defaults.number_kind;
    const auto& documents = environment.documents_directory;
    if (std::ranges::find(documents.native(), Path::value_type{}) != documents.native().end())
        throw std::invalid_argument("Invalid native BatchSet Documents path");
    NativeBatchSetEnvironment frozen_environment;
    frozen_environment.documents_directory = documents;
    frozen_environment.catalog = cut_folder_detail::snapshot(environment.catalog, reader.catalog_budget);
    frozen_environment.catalog.text_encoding = encoding;
    reader.environment = &frozen_environment;
    auto set = reader.load();
    return {std::move(set), std::move(reader.output_catalogs)};
}
void save_native_batch_set_preferences(const Path& root, const BatchSet& set, std::stop_token stop) {
    save_native_batch_set_preferences(root, set, stop, {});
}
void save_native_batch_set_preferences(const Path& root, const BatchSet& set, std::stop_token stop,
                                       NativePreferenceEncoding encoding) {
    poll(stop);
    native_preference_detail::validate_encoding(encoding);
    Prepare preparation{{}, stop, encoding};
    const auto plan = preparation.prepare(set);
    publish(root, plan, stop, encoding);
}
}  // namespace retas
