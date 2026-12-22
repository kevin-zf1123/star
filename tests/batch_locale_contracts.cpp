#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "../src/io/project/catalog_compare.hpp"
#include "retas/batch_set_archive.hpp"
#include "../src/io/preferences/native_preference_encoding.hpp"
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> void rejects(F action, const char* why) {
    bool caught{};
    try {
        action();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, why);
}
std::string utf8(const Path& p) {
    const auto t = p.generic_u8string();
    return {reinterpret_cast<const char*>(t.data()), t.size()};
}
std::string encode(std::string_view s, NativePreferenceEncoding e) {
    const auto b = encode_native_preference_text(s, e);
    return {b.begin(), b.end()};
}
std::string raw(const Path& p, NativePreferenceEncoding e) {
    return encode(utf8(p), e);
}
std::string q(const Path& p) {
    return std::string(utf8(p));
}
void put(const Path& p, const Bytes& bytes) {
    std::filesystem::create_directories(p.parent_path());
    write_file_atomic(p, bytes);
}
void cel(const Path& p) {
    auto d = make_document(2, 2);
    d.trailing = {17, 34};
    put(p, encode_cel(d));
}
BatchInputItem& in(BatchSet& s) {
    return std::get<BatchInputItem>(s.lists[0].list->items.front().value);
}
BatchOutputItem& out(BatchSet& s) {
    return std::get<BatchOutputItem>(s.lists[0].list->items.back().value);
}
BatchSet recipe(const Path& file, const Path& dest, const Path& word, NativePreferenceEncoding e, int output = 0) {
    BatchSet s;
    s.open_folder = raw(file.parent_path(), e);
    BatchList l;
    l.name = raw(word, e);
    BatchInputItem i;
    i.source_kind = 0;
    i.files = {raw(file, e)};
    BatchOutputItem o;
    o.source_kind = output;
    o.path = raw(dest, e);
    o.layer_name = raw(word, e);
    o.extension = "cel";
    o.cut_folder_name = raw(word, e);
    o.number = 7;
    o.number_kind = 0;
    o.warn = 0;
    l.items = {{1, true, 1, 0, i}, {2, true, 1, 0, o}};
    s.lists = {{6, l}};
    return s;
}
Path named(const Path& word, std::string_view suffix) {
    return Path(std::u8string(word.u8string()) + std::u8string(suffix.begin(), suffix.end()));
}
void management(const Path& p) {
    auto b = make_management_file();
    for (unsigned t = 1; t <= 4; ++t)
        set_management_integer(b, t, 24);
    for (unsigned t = 5; t <= 8; ++t)
        set_management_string(b, t, "");
    put(p, b);
}
void profiles(const Path& root, const Path& word, NativePreferenceEncoding e) {
    auto s = recipe(root / "missing.cel", root / "missing", word, e);
    const auto text = raw(word, e);
    s.open_folder = text + "\\";
    in(s).files = {text, text + "\\"};
    in(s).folders = {text + "\\"};
    out(s).path = text + "\\";
    out(s).layer_name = text + "\\";
    out(s).cut_folder_name = text + "\\";
    save_native_batch_set_preferences(root, s, {}, e);
    auto loaded = load_native_batch_set_preferences(root, {}, {}, e);
    check(loaded.open_folder == text && in(loaded).files == std::vector<std::string>{text, text} &&
              in(loaded).folders[0] == text && out(loaded).path == text,
          "DBCS trail backslash survives RCFilePath trimming in every path field");
    check(out(loaded).layer_name == text + "\\" && out(loaded).cut_folder_name == text + "\\" &&
              loaded.lists[0].list->name == text,
          "ordinary ACP strings retain terminal separators");
    for (const std::string key :
         {"BatchSet", "BatchSet\\BatchList1", "BatchSet\\BatchList1\\BatchItem1", "BatchSet\\BatchList1\\BatchItem2"}) {
        auto h = NativePreferenceHost::open(root, key, 2, e);
        h->append({ascii(text), {0xab}});
        h->close();
    }
    save_native_batch_set_preferences(root, loaded, {}, e);
    for (const std::string key :
         {"BatchSet", "BatchSet\\BatchList1", "BatchSet\\BatchList1\\BatchItem1", "BatchSet\\BatchList1\\BatchItem2"}) {
        auto h = NativePreferenceHost::open(root, key, 1, e);
        check(h->lookup(ascii(text), 1).status == PrefLookupStatus::Found,
              "root/list/item Close uses same encoding for unknown labels");
    }
    rejects([&] { load_native_batch_set_preferences(root); }, "legacy loader retains strict ASCII profile");
    s.open_folder = std::string(1, char(0x81));
    save_native_batch_set_preferences(root, s, {}, e);
    check(load_native_batch_set_preferences(root, {}, {}, e).open_folder == s.open_folder,
          "pure raw preference transport preserves incomplete ACP bytes without filesystem use");
    rejects([&] { save_native_batch_set_preferences(root / "invalid", s, {}, {0}); },
            "code page zero rejects before write");
    check(!std::filesystem::exists(root / "invalid"), "invalid policy creates no tree");
}
void runners(const Path& root, const Path& word, NativePreferenceEncoding e) {
    for (int source = 0; source < 2; ++source)
        for (int output = 0; output < 3; ++output) {
            const auto base = root / (std::to_string(source) + std::to_string(output)), dir = base / word,
                       child = dir / word, file = child / named(word, "01.cel"), dest = base / named(word, "-out");
            cel(file);
            std::filesystem::create_directories(dest);
            auto s = recipe(file, dest, word, e, output);
            if (source) {
                in(s).source_kind = 1;
                in(s).files.clear();
                in(s).folders = {raw(dir, e)};
            }
            const auto before = s;
            BatchSetRuntime runtime;
            runtime.text_encoding = e;
            auto result = execute_batch_set_files(s, 0, runtime);
            check(result.completed && result.files.size() == 1 && result.files[0].saved, result.error.c_str());
            const auto expected = output == 2   ? file
                                  : output == 0 ? dest / named(word, "0007.cel")
                                  : source      ? dest / word / file.filename()
                                                : dest / file.filename();
            check(result.files[0].output_path == expected &&
                      decode_cel(read_file(expected)).trailing == Bytes({17, 34}) && s == before,
                  "Source0/1 and Output0/1/2 reach Unicode files without recipe mutation");
        }
    const auto file = root / named(word, "-repeat.cel"), dest = root / "frozen";
    cel(file);
    std::filesystem::create_directory(dest);
    auto s = recipe(file, dest, word, e);
    in(s).files.push_back(raw(file, e));
    BatchSetRuntime rt;
    rt.text_encoding = e;
    rt.file_completed = [&](auto, const auto&) { rt.text_encoding = {20127}; };
    auto r = execute_batch_set_files(s, 0, rt);
    check(r.completed && r.files.size() == 2 && std::filesystem::exists(dest / named(word, "0008.cel")),
          "callback encoding mutation cannot change frozen runner policy");
    out(s).source_kind = 2;
    out(s).path = std::string(1, char(0x81));
    out(s).layer_name = out(s).path;
    out(s).cut_folder_name = out(s).path;
    out(s).extension = out(s).path;
    rt.text_encoding = e;
    rt.file_completed = {};
    check(execute_batch_set_files(s, 0, rt).completed, "Output2 does not decode unused output strings");
    in(s).source_kind = 3;
    in(s).files = {std::string(1, char(0x81))};
    check(execute_batch_set_files(s, 0, rt).completed, "Source3 does not consume dormant raw paths");
    in(s).source_kind = 0;
    auto bad = execute_batch_set_files(s, 0, rt);
    check(!bad.completed && bad.files.empty(), "invalid consumed ACP input rejects before publication");
    std::vector<Path> paths{file, root / named(word, "-second.cel")};
    cel(paths[1]);
    CelSequenceProviders providers;
    providers.load = [](const Path& p, std::stop_token) -> std::optional<BatchDecodedImage> {
        return BatchDecodedImage{decode_cel(read_file(p)), {}};
    };
    providers.save = [](const Path& p, const DocumentData& d, const auto&, std::stop_token) -> std::optional<Bytes> {
        auto b = encode_cel(d);
        write_file_atomic(p, b);
        return b;
    };
    CelSequence seq(paths, 0, {decode_cel(read_file(file)), {}}, providers);
    in(s).source_kind = 2;
    rt.sequence = &seq;
    r = execute_batch_set_files(s, 0, rt);
    check(r.completed && r.files.size() == 2 && r.sequence_restore_attempted,
          "Source2 bridges host sequence paths through frozen ACP and restores sequence");
}
void catalog(const Path& root, const Path& word, NativePreferenceEncoding e) {
    const auto dest = root / word, child = dest / word, file = root / named(word, "-in.cel"),
               image = child / named(word, "12b.cel");
    cel(file);
    cel(image);
    management(dest / named(word, ".mng"));
    auto s = recipe(file, dest, word, e);
    const auto prefs = root / "prefs";
    save_native_batch_set_preferences(prefs, s, {}, e);
    NativeBatchSetEnvironment env;
    auto resolved = load_native_batch_set_environment(prefs, env, {}, {}, e);
    check(resolved.outputs.size() == 1 && resolved.outputs[0].catalog.folders == std::vector<Path>{child} &&
              out(resolved.set).cut_folder_name == raw(word, e),
          "ACP MNG basename and child normalize into raw Output name");
    const auto metadata = child / "cfinfo.cf6";
    auto wire = decode_cel_folder_metadata(read_file(metadata));
    check(wire.records.size() == 1 && wire.records[0].filename == ascii(raw(image.filename(), e)) &&
              wire.records[0].number == ascii("12B"),
          "automatic CF06 stores raw ACP filename and native numeric label");
    CelFolderBudget budget;
    auto owner = CelFolder::open(child, {}, budget, {}, e);
    check(!owner.dirty(), "existing ACP CF06 rows resolve to real files and remain clean");
    owner.close();
    const auto more = child / named(word, "13.cel");
    cel(more);
    auto changed = CelFolder::open(child, {}, budget, {}, e);
    check(changed.dirty() && read_file(metadata) == encode_cel_folder_metadata(wire),
          "existing ACP index refresh defers publication to Close");
    auto moved = std::move(changed);
    moved.close();
    check(decode_cel_folder_metadata(read_file(metadata)).records.size() == 2,
          "moved CF06 owner retains encoding at Close");
    BatchSetRuntime rt;
    rt.text_encoding = e;
    rt.output_catalog = resolved.outputs[0].catalog;
    auto result = execute_batch_set_files(resolved.set, 0, rt);
    check(result.completed && std::filesystem::exists(child / named(word, "0007.cel")),
          "native catalog raw-name match routes real numbered output");
    const auto second = dest / named(word, "-other");
    std::filesystem::create_directory(second);
    CelSequenceProviders providers;
    providers.load = [](const Path& p, std::stop_token) -> std::optional<BatchDecodedImage> {
        return BatchDecodedImage{decode_cel(read_file(p)), {}};
    };
    CelSequence seq({file}, 0, {decode_cel(read_file(file)), {}}, providers);
    in(s).source_kind = 2;
    rt.sequence = &seq;
    out(s).number = 8;
    rt.output_catalog->folders.push_back(second);
    result = execute_batch_set_files(s, 0, rt);
    check(result.completed && std::filesystem::exists(child / named(word, "0008.cel")),
          "Source2 dispatch retains supplied catalog instead of rescanning nonASCII folders");
    rt.output_catalog.reset();
    rt.catalog_options.compare_paths = [](const Path& a, const Path& b) -> std::optional<int> {
        return a == b ? 0 : a < b ? -1 : 1;
    };
    out(s).number = 9;
    result = execute_batch_set_files(s, 0, rt);
    check(result.completed && std::filesystem::exists(child / named(word, "0009.cel")),
          "Source2 dispatch retains explicit nonASCII comparison provider");
    out(s).path = raw(root / named(word, "-missing"), e);
    save_native_batch_set_preferences(prefs, s, {}, e);
    env.documents_directory = root / named(word, "-Documents");
    resolved = load_native_batch_set_environment(prefs, env, {}, {}, e);
    check(out(resolved.set).path == raw(env.documents_directory, e) && resolved.outputs[0].used_documents &&
              !std::filesystem::exists(env.documents_directory),
          "Documents fallback encodes host Unicode without scanning or creating it");
#ifndef _WIN32
    out(s).path = "C:\\unmapped";
    save_native_batch_set_preferences(prefs, s, {}, e);
    const auto before = read_file(prefs / "BatchSet/BatchList1/BatchItem2/pref.pff");
    rejects([&] { load_native_batch_set_environment(prefs, env, {}, {}, e); },
            "unmapped Windows path rejects rather than using Documents");
    check(read_file(prefs / "BatchSet/BatchList1/BatchItem2/pref.pff") == before,
          "mapping failure leaves stored ACP profile intact");
#endif
}
void cli(const Path& root, const Path& word, NativePreferenceEncoding e, const std::string& executable) {
    const auto run = [&](test_cli::Arguments args, bool ok = true) {
        const auto p = test_cli::invoke(executable, args);
        check((p.code == 0) == ok, p.error.c_str());
        if (!ok) {
            check(!p.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(p.out);
    };
    const auto file = root / named(word, ".cel"), dest = root / named(word, "-out"), prefs = root / "prefs",
               copy = root / "copy";
    cel(file);
    std::filesystem::create_directory(dest);
    const auto cp = test_cli::number(e.code_page);
    run({"-",
         q(prefs),
         "batch-set-prefs-native",
         "--pref-code-page",
         cp,
         "--batch-input",
         q(file),
         "--batch-output",
         q(dest),
         "--batch-prefix",
         q(word),
         "--batch-number",
         "7",
         "--batch-number-kind",
         "0",
         "--name",
         q(word),
         "--fill-family",
         "1",
         "--fill-row",
         "ffff00000000ffff",
         "0",
         "0",
         "1"});
    run({q(prefs), q(copy), "batch-set-copy-native", "--pref-code-page", cp});
    auto loaded = load_native_batch_set_preferences(copy, {}, {}, e);
    check(in(loaded).files[0] == raw(file, e) && loaded.lists[0].list->name == raw(word, e),
          "native CLI create/copy converts UTF8 arguments to ACP raw tree");
    auto normalized =
        run({q(copy), "-", "batch-set-resolve-native", "--pref-code-page", cp, "--batch-documents", q(root)});
    check(normalized["lists"].get<int>() == 1, "native resolve accepts selected encoding");
    const auto status = run({q(copy), "-", "batch-set-run-native", "--pref-code-page", cp});
    check(status["completed"].get<bool>() && status["changed_pixels"].get<int>() == 4 &&
              decode_cel(read_file(dest / named(word, "0007.cel"))).active_plane()->raster->pixel(0, 0) ==
                  Pixel::rgba8(255, 0, 0),
          "native ACP CLI reaches BFIL pixels and actual numbered save");
    run({q(copy), "-", "batch-current", "--native", "--pref-code-page", cp, "--document", q(file)});
    out(loaded).source_kind = 2;
    save_native_batch_set_preferences(copy, loaded, {}, e);
    run({q(copy), "-", "batch-files", "--native", "--pref-code-page", cp});
    in(loaded).source_kind = 2;
    save_native_batch_set_preferences(copy, loaded, {}, e);
    run({q(copy), "-", "batch-sequence", "--native", "--pref-code-page", cp, "--frame", q(file)});
    out(loaded).cut_folder_name = std::string(1, char(0x81));
    save_native_batch_set_preferences(copy, loaded, {}, e);
    run({q(copy), q(root / "reject-json"), "batch-set-resolve-native", "--pref-code-page", cp, "--batch-documents",
         q(root)},
        false);
    check(!std::filesystem::exists(root / "reject-json"),
          "resolve validates JSON text before any preference tree publication");
    run({q(copy), q(root / "reject"), "batch-set-copy-native"}, false);
    check(!std::filesystem::exists(root / "reject"), "default ASCII CLI does not rewrite an ACP tree");
    run({q(copy), "-", "batch-set-run", "--pref-code-page", cp}, false);
}
void standalone_cli(const Path& root, const Path& word, NativePreferenceEncoding e, const std::string& executable) {
    const auto run = [&](test_cli::Arguments args, bool ok = true, std::string expected_error = {}) {
        const auto p = test_cli::invoke(executable, args);
        const auto error_bytes = p.error;
        check((p.code == 0) == ok, error_bytes.c_str());
        if (!expected_error.empty())
            check(error_bytes.contains(expected_error), "specific CLI admission failure");
        const auto bytes = p.out;
        if (!ok)
            return nlohmann::json{};
        const auto json = nlohmann::json::parse(bytes);
        check(json.is_object(), "standalone CLI emits valid UTF8 JSON");
        return json;
    };
    std::filesystem::create_directories(root);
    const auto cp = test_cli::number(e.code_page), name = q(named(word, "12b.cel")), label = q(word);
    const auto p = root / "cfinfo.cf6", other = root / "other.cf6";
    const auto literal = e.code_page == 932 ? Bytes{0x83, 0x5c} : Bytes{0xd6, 0xd0, 0xce, 0xc4};
    auto filename = literal;
    const auto tail = ascii("12b.cel");
    filename.insert(filename.end(), tail.begin(), tail.end());
    run({"-", q(p), "cf6-write", "--cf6-entry", name, label, "-3", "--pref-code-page", cp});
    run({"-", q(other), "cf6-write", "--pref-code-page", cp, "--cf6-entry", name, label, "-3"});
    const auto first = read_file(p);
    auto metadata = decode_cel_folder_metadata(first);
    check(first == read_file(other) && metadata.records.size() == 1 && metadata.records[0].filename == filename &&
              metadata.records[0].number == literal && metadata.records[0].position == -3,
          "CF06 option order preserves independent ACP literals including trail5C");
    run({q(p), q(p), "cf6-write", "--cf6-field70", "71", "--pref-code-page", cp});
    metadata = decode_cel_folder_metadata(read_file(p));
    check(metadata.field_70 == 71 && metadata.records[0].filename == filename && metadata.records[0].number == literal,
          "native field-only edit preserves loaded raw ACP without double encoding");
    const auto before = read_file(p);
    run({"-", q(p), "cf6-write", "--cf6-entry", name, label, "0"}, false);
    check(read_file(p) == before, "default ASCII rejects Unicode arguments without replacing destination");
    run({"-", q(p), "cf6-write", "--cf6-entry", name, std::string("😀"), "0", "--pref-code-page", cp}, false);
    check(read_file(p) == before, "unrepresentable CLI text preserves destination");
    run({"-", q(root / "zero.cf6"), "cf6-write", "--pref-code-page", "0"}, false);
    check(!std::filesystem::exists(root / "zero.cf6"), "unsupported code page rejects empty create before write");
    cel(root / named(word, "12b.cel"));
    auto info = run({q(root), "-", "cf6-refresh", "--pref-code-page", cp});
    const auto row = info["entries"][0];
    check(!info["created"].get<bool>() && row["filename"] == name && row["number"] == label && read_file(p) == before,
          "refresh JSON decodes existing ACP strings while clean Close retains bytes");
    const auto fresh = root / "fresh";
    cel(fresh / named(word, "12b.cel"));
    info = run({q(fresh), "-", "cf6-refresh", "--pref-code-page", cp});
    check(info["created"].get<bool>() && info["entries"][0]["filename"] == name &&
              info["entries"][0]["number"] == "12B" &&
              decode_cel_folder_metadata(read_file(fresh / "cfinfo.cf6")).records[0].filename == filename,
          "fresh CLI refresh writes raw ACP metadata and Unicode JSON numeric projection");
    const auto dirty = root / "dirty", index = dirty / "cfinfo.cf6";
    put(dirty / "keep.bin", {});
    cel(dirty / named(word, "12b.cel"));
    CelFolderMetadata invalid;
    invalid.version = 0x1fe;
    invalid.records = {{ascii("keep.bin"), Bytes{0x81}, 7, {0xa5}}};
    invalid.body_suffix = {0xb6};
    invalid.file_suffix = {0xc7};
    const auto original = encode_cel_folder_metadata(invalid);
    put(index, original);
    run({q(dirty), "-", "cf6-refresh", "--pref-code-page", cp}, false);
    check(read_file(index) == original,
          "invalid retained number JSON rejects before dirty Close, preserving version and suffixes");
    const auto copied = root / "raw.cf6";
    run({q(index), q(copied), "cf6-copy"});
    info = run({q(copied), "-", "cf6-info"});
    check(read_file(copied) == original && info["entries"][0]["number_hex"] == "81",
          "raw copy/info transport opaque ACP and all suffixes independently");
    run({q(index), q(copied), "cf6-copy", "--pref-code-page", cp}, false);
    run({q(index), "-", "cf6-info", "--pref-code-page", cp}, false);
    check(read_file(copied) == original, "raw routes reject encoding options without writing");
    std::filesystem::remove(dirty / "keep.bin");
    info = run({q(dirty), "-", "cf6-refresh", "--pref-code-page", cp});
    check(info["pending_write_before_close"].get<bool>() && info["entries"].size() == 1 &&
              info["entries"][0]["number"] == "12B",
          "pruned invalid raw number is not decoded or exposed");
    const auto catalog = root / "catalog", child = catalog / word;
    cel(child / named(word, "12b.cel"));
    management(catalog / named(word, ".mng"));
    info = run({q(catalog), "-", "mng-catalog", "--pref-code-page", cp});
    check(info["management_found"].get<bool>() && info["folders"] == nlohmann::json{q(child)} &&
              decode_cel_folder_metadata(read_file(child / "cfinfo.cf6")).records[0].filename == filename,
          "standalone MNG propagates code page to CF06 and emits Unicode host paths");
    const auto existing = read_file(child / "cfinfo.cf6");
    run({q(catalog), "-", "mng-catalog"}, false);
    check(read_file(child / "cfinfo.cf6") == existing,
          "legacy MNG CLI remains ASCII and preserves existing ACP metadata");
    const auto zero = root / "zero";
    std::filesystem::create_directory(zero);
    run({q(zero), "-", "cf6-refresh", "--pref-code-page", "0"}, false);
    check(!std::filesystem::exists(zero / "cfinfo.cf6"), "invalid refresh encoding rejects before fresh CF06 creation");
    run({q(zero), "-", "mng-catalog", "--pref-code-page", "0"}, false);
    const auto second = catalog / named(word, "-second");
    std::filesystem::create_directory(second);
    const auto ordered = run({q(catalog), "-", "mng-catalog", "--pref-code-page", cp});
    check(ordered["folders"] == nlohmann::json{q(child), q(second)} && std::filesystem::exists(second / "cfinfo.cf6"),
          "production CLI sorts both ACP folders and publishes CF06");
    if (e.code_page == 932) {
#ifndef _WIN32
        const auto large = root / "large.cf6";
        const auto text = test_cli::repeated("ソ", 32767) + "X";
        run({"-", q(large), "cf6-write", "--cf6-entry", text, "", "0", "--pref-code-page", cp});
        const auto saved = read_file(large);
        check(decode_cel_folder_metadata(saved).records[0].filename.size() == 65535,
              "CF06 CLI limit counts encoded bytes rather than longer UTF8 arguments");
        run({"-", q(large), "cf6-write", "--pref-code-page", cp, "--cf6-entry", text + "X", "", "0"}, false);
        check(read_file(large) == saved, "one encoded byte beyond u16 string limit preserves output");
#else
        // CreateProcessW cannot transport a 32768-character argument. Exercise
        // the same native u16 width through a file, keeping argv short.
        const auto large = root / "large.cf6";
        CelFolderMetadata maximum;
        Bytes bytes;
        bytes.reserve(65535);
        for (int i = 0; i < 32767; ++i) {
            bytes.push_back(0x83);
            bytes.push_back(0x5c);
        }
        bytes.push_back('X');
        maximum.records.push_back({bytes, {}, 0, {}});
        put(large, encode_cel_folder_metadata(maximum));
        run({q(large), q(large), "cf6-write", "--cf6-field70", "72", "--pref-code-page", cp});
        const auto kept = decode_cel_folder_metadata(read_file(large));
        check(kept.field_70 == 72 && kept.records[0].filename == bytes,
              "CF06 file input preserves full u16 encoded width without oversized Windows argv");
#endif
        const auto bounded = root / "bounded", target = bounded / "cfinfo.cf6";
        put(bounded / "keep.bin", {});
        cel(bounded / "A001.cel");
        CelFolderMetadata many;
        many.records.resize(350, {ascii("keep.bin"), Bytes(65535, 1), 0, {}});
        const auto unchanged = encode_cel_folder_metadata(many);
        put(target, unchanged);
        const auto refreshed = run({q(bounded), "-", "cf6-refresh", "--pref-code-page", cp});
        const auto many_saved = decode_cel_folder_metadata(read_file(target));
        check(refreshed["entries"].size() == 351 && many_saved.records.size() == 351 &&
                  many_saved.records[0].number == many.records[0].number,
              "a large escaped JSON result preserves the complete native index and the new drawing");
    }
}
void sbcs_comparison(const Path& root, const std::string& executable) {
    using native_preference_detail::compare_c_locale;
    const auto byte = [](unsigned c) { return std::string(1, char(c)); };
    check(compare_c_locale("ABC", "abc") == 0 && compare_c_locale(std::string("A\0\xff", 3), "a") == 0,
          "C-locale comparator folds ASCII and stops at embedded NUL");
    check(compare_c_locale("Z", byte(0x80)) == -1 && compare_c_locale(byte(0x80), "Z") == 1,
          "native ordering uses unsigned bytes across ASCII/high-byte boundary");
    check(compare_c_locale(byte(0x80), byte(0xc6)) == -1 && compare_c_locale(byte(0xc6), byte(0xe6)) == -1,
          "CP1252 Euro precedes AE and high-byte upper/lower remain distinct");
    check(compare_c_locale(byte(0x80) + "A", byte(0x80) + "a") == 0 &&
              compare_c_locale("x", std::string("x\0Y", 3)) == 0,
          "ASCII folding continues after high bytes and ignores suffix after NUL");
    check(compare_c_locale("JOHN_HENRY", "JOHNSTON") == -1 && compare_c_locale("", byte(0xff)) == -1,
          "C-locale punctuation and empty prefix follow native lowercase byte order");
    const NativePreferenceEncoding encoding{1252};
    const auto scan = root / "catalog";
    management(scan / "catalog.mng");
    const std::vector<Path> order{Path("Layout"), Path("_under"), Path("alpha"), Path("Zed"),
                                  Path(u8"€"),    Path(u8"Æ2"),   Path(u8"æ1")};
    // Reverse creation order makes discovery order an unsuitable ordering oracle.
    for (auto i = order.rbegin(); i != order.rend(); ++i)
        std::filesystem::create_directory(scan / *i);
    MngCatalogOptions options;
    options.text_encoding = encoding;
    options.compare_paths = [](const auto&, const auto&) -> std::optional<int> { return {}; };
    auto catalog = scan_mng_output_catalog(scan, options);
    std::vector<Path> expected;
    for (const auto& name : order)
        expected.push_back(scan / name);
    check(catalog.folders == expected,
          "MNG default CP1252 fallback combines role ranks, unsigned byte order and ASCII-only case folding");
    int calls{};
    options.compare_paths = [&](const Path&, const Path&) -> std::optional<int> {
        ++calls;
        options.text_encoding = {932};
        return {};
    };
    catalog = scan_mng_output_catalog(scan, options);
    check(calls && catalog.folders == expected,
          "nullopt Shell result uses frozen CP1252 fallback despite caller policy mutation");
    options.text_encoding = encoding;
    options.compare_paths = [&](const Path& a, const Path& b) -> std::optional<int> {
        const auto ai = std::find(expected.begin(), expected.end(), a),
                   bi = std::find(expected.begin(), expected.end(), b);
        return ai == bi ? 0 : ai < bi ? 1 : -1;
    };
    auto reverse = std::vector<Path>{expected.front()};
    reverse.insert(reverse.end(), expected.rbegin(), expected.rend() - 1);
    check(scan_mng_output_catalog(scan, options).folders == reverse,
          "explicit Shell result overrides byte fallback while reserved roles keep precedence");
    std::vector<Path> tied{scan / Path("Layout")};
    for (const auto& entry : std::filesystem::directory_iterator(scan))
        if (entry.is_directory() && entry.path().filename() != "Layout")
            tied.push_back(entry.path());
    options.compare_paths = [](const Path&, const Path&) -> std::optional<int> { return 0; };
    check(scan_mng_output_catalog(scan, options).folders == tied,
          "explicit zero comparison keeps stable discovery ties rather than invoking fallback");
    for (std::size_t i = 0; i < 4; ++i)
        std::filesystem::remove_all(scan / order[i]);
    options.compare_paths = {};
    options.text_encoding = {65001};
    options.compare_paths = [](const auto&, const auto&) -> std::optional<int> { return {}; };
    check(scan_mng_output_catalog(scan, options).folders ==
              std::vector<Path>{scan / Path(u8"Æ2"), scan / Path(u8"æ1"), scan / Path(u8"€")},
          "UTF8 portable fallback follows encoded units");
    options.text_encoding = encoding;
    catalog = scan_mng_output_catalog(scan, options);
    check(catalog.folders == std::vector<Path>{scan / Path(u8"€"), scan / Path(u8"Æ2"), scan / Path(u8"æ1")},
          "nonASCII-only CP1252 catalog differs from Unicode lexical/casefold sorting");
    const auto source = root / "input.cel", prefs = root / "prefs";
    cel(source);
    auto set = recipe(source, scan, Path(u8"Æ2"), encoding);
    save_native_batch_set_preferences(prefs, set, {}, encoding);
    NativeBatchSetEnvironment environment;
    environment.catalog.compare_paths = options.compare_paths;
    auto resolved = load_native_batch_set_environment(prefs, environment, {}, {}, encoding);
    check(out(resolved.set).cut_folder_name == byte(0x80) &&
              resolved.outputs[0].catalog.folders.front() == scan / Path(u8"€"),
          "native Output load stores first CP1252-sorted basename as raw Euro byte80");
    BatchSetRuntime runtime;
    runtime.text_encoding = encoding;
    runtime.output_catalog = resolved.outputs[0].catalog;
    const auto result = execute_batch_set_files(resolved.set, 0, runtime);
    check(result.completed && std::filesystem::exists(scan / Path(u8"€") / Path(u8"€0007.cel")),
          "CP1252 fallback order reaches actual BatchSet directory and numbered file publication");
    if (!executable.empty()) {
        const auto run = [&](test_cli::Arguments args) {
            const auto p = test_cli::invoke(executable, args);
            const auto error = p.error;
            check(p.code == 0, error.c_str());
            const auto json = nlohmann::json::parse(p.out);
            check(json.is_object(), "CP1252 production CLI JSON");
            return json;
        };
        const auto info = run({q(scan), "-", "mng-catalog", "--pref-code-page", "1252"});
        const auto paths = info["folders"];
        const auto native_catalog = scan_mng_output_catalog(scan, MngCatalogOptions{{}, {}, encoding});
        nlohmann::json native_order;
        for (const auto& folder : native_catalog.folders)
            native_order.push_back(q(folder));
        check(paths == native_order && paths.size() == 3, "real MNG CLI uses the host catalog ordering");
        const auto first = native_catalog.folders.front();
        out(set).number = 8;
        save_native_batch_set_preferences(prefs, set, {}, encoding);
        const auto normalized =
            run({q(prefs), "-", "batch-set-resolve-native", "--pref-code-page", "1252", "--batch-documents", q(root)});
        check(normalized["outputs"][0]["cut_folder_name"] == q(first.filename()),
              "resolve CLI exposes the native first-basename choice as Unicode");
        const auto completed = run({q(prefs), "-", "batch-set-run-native", "--pref-code-page", "1252"});
        check(completed["completed"].get<bool>() &&
                  std::filesystem::exists(first / named(first.filename(), "0008.cel")),
              "native Batch CLI consumes CP1252 comparator through load, routing and save");
    }
}
void ordering(const Path& root) {
    using cut_folder_detail::comparison_key;
    for (const auto cp : {932u, 936u, 949u, 950u, 1361u}) {
        NativePreferenceEncoding e{cp};
        const auto upper = encode_native_preference_text("Ａ", e), lower = encode_native_preference_text("ａ", e);
        check(comparison_key(std::string(upper.begin(), upper.end()), e) ==
                  comparison_key(std::string(lower.begin(), lower.end()), e),
              "DBCS uppercase maps packed fullwidth Latin pairs");
    }
    management(root / ".mng");
    const auto dot = open_mng_cut_folder(root / ".mng");
    check(dot.archive_path == root / ".mn6", "native MNG last-dot companion rule includes pure dotfile name");
    // Windows uses the hidden file attribute. A leading dot alone won't
    // prevent a second catalog from contributing the same two folders.
    std::filesystem::remove(root / ".mng");
    const NativePreferenceEncoding e{932};
    const auto half = root / Path(u8"ｱ"), full = root / Path(u8"あ");
    std::filesystem::create_directories(half);
    std::filesystem::create_directories(full);
    management(root / "catalog.mng");
    MngCatalogOptions options;
    options.text_encoding = e;
    options.compare_paths = [](const auto&, const auto&) -> std::optional<int> { return {}; };
    check(scan_mng_output_catalog(root, options).folders == std::vector<Path>{half, full},
          "CP932 packed-unit order places single-byte halfwidth kana first");
    int calls{};
    options.compare_paths = [&](const Path& a, const Path& b) -> std::optional<int> {
        ++calls;
        options.text_encoding = {20127};
        return a.filename() == b.filename() ? 0 : a.filename() == Path(u8"ｱ") ? -1 : 1;
    };
    const auto sorted = scan_mng_output_catalog(root, options);
    check(calls && sorted.folders == std::vector<Path>{half, full},
          "explicit comparison supplies native CP932 halfwidth-before-doublebyte order with frozen encoding");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const auto root = std::filesystem::canonical(Path(temp.path()));
        check(cel_folder_number(std::string("A12") + char(0x83) + char(0x5c) + "b.cel", {932}) == "12B",
              "DBCS suffix skip does not consume either native suffix slot");
        check(cel_folder_number("A12!b.cel", {932}) == "12",
              "invalid single byte consumes first suffix slot and terminates exposed C-prefix");
        for (const auto cp : {932u, 936u}) {
            const NativePreferenceEncoding e{cp};
            const auto word = cp == 932 ? Path(u8"ソ") : Path(u8"中文");
            const auto base = root / std::to_string(cp);
            profiles(base / "prefs", word, e);
            runners(base / "run", word, e);
            catalog(base / "catalog", word, e);
            if (argc > 1) {
                cli(base / "cli", word, e, test_cli::executable(argv[1]));
                standalone_cli(base / "standalone", word, e, test_cli::executable(argv[1]));
            }
        }
        sbcs_comparison(root / "sbcs", argc > 1 ? test_cli::executable(argv[1]) : std::string{});
        ordering(root / "sort");
        std::cout << checks << " Batch locale checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
