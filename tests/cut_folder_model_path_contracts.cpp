#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_model_path.hpp"
#include "retas/mn6_archive.hpp"
#include "retas/document.hpp"
#include <iostream>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class E = std::exception, class F> void rejects(F action, const char* message) {
    bool rejected{};
    try {
        action();
    } catch (const E&) {
        rejected = true;
    }
    check(rejected, message);
}
void load_paths() {
    struct Case {
        const char* wire;
        std::int32_t flag;
        const char* expected;
    };
    // Literal results follow ConvertMacToWinSubPath + RemakePath, not a host
    // filesystem canonicalizer. In particular internal dot segments survive.
    for (const auto& c : std::initializer_list<Case>{{"", 1, ""},
                                                     {"C::foo", 0, "C::foo"},
                                                     {"C::foo", 1, "C:\\foo"},
                                                     {"C:foo", 1, "C:\\CUT\\sub\\C\\foo"},
                                                     {"a:b.bmp", -7, "C:\\CUT\\sub\\a\\b.bmp"},
                                                     {"..:leaf", 1, "C:\\CUT\\leaf"},
                                                     {"..:..:leaf", 1, "C:\\leaf"},
                                                     {"..:..:..:leaf", 1, "C:\\leaf"},
                                                     {"a:..:b", 1, "C:\\CUT\\sub\\a\\..\\b"},
                                                     {":a::b:", 1, "C:\\CUT\\sub\\a\\b"},
                                                     {"Volume:Folder:Cell", 1, "C:\\CUT\\sub\\Volume\\Folder\\Cell"},
                                                     {"D:leaf", 0, "D:leaf"},
                                                     {"::server:share:x", 1, "\\\\server\\share\\x"},
                                                     {"C::CUT:a.bmp", 1, "C:\\CUT\\a.bmp"}})
        check(load_cut_folder_model_path("C:\\CUT\\sub", ascii(c.wire), c.flag) == c.expected,
              "independent native model load path literal");
    check(load_cut_folder_model_path("C:\\CUT\\", Bytes{'a', 0, 0xff}, 1) == "C:\\CUT\\a",
          "wire C-prefix ignores unreachable non-ASCII suffix");
    check(load_cut_folder_model_path("unused", ascii("C:\\CUT\\"), 0) == "C:\\CUT\\",
          "absolute flag0 copies trailing delimiter without qualification");
    check(load_cut_folder_model_path("C:\\CUT\\", ascii(":"), 1) == "C:\\CUT\\",
          "delimiter-only remake retains the original working root");
    check(load_cut_folder_model_path("C:\\CUT\\\\", ascii(":"), 1) == "C:\\CUT\\\\",
          "empty component appends retain multiple trailing delimiters");
    check(load_cut_folder_model_path("C:\\CUT\\\\", ascii("a"), 1) == "C:\\CUT\\a",
          "a nonempty append removes all trailing base delimiters");
    rejects<std::invalid_argument>([] { load_cut_folder_model_path("C:\\CUT", ascii("A\rB"), 1); },
                                   "native CR reader runs before ordinary path admission");
    rejects<std::invalid_argument>([] { load_cut_folder_model_path("C:\\CUT", Bytes{0x81}, 1); },
                                   "reached non-ASCII path rejects");
    rejects<std::length_error>([] { load_cut_folder_model_path("C:\\CUT", Bytes(65536, 'a'), 1); },
                               "wire string bound rejects before projection");
    rejects<std::length_error>([] { load_cut_folder_model_path("C:\\CUT", ascii(std::string(260, 'a')), 0); },
                               "legacy fixed path width is bounded");
    rejects<std::length_error>([] { load_cut_folder_model_path("C:\\CUT", ascii(std::string(256, 'a')), 1); },
                               "legacy component scratch width is bounded");
    rejects<std::invalid_argument>([] { load_cut_folder_model_path("C:/CUT", ascii("a"), 1); },
                                   "host slash syntax does not stand in for Win32 arithmetic");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { load_cut_folder_model_path("C:\\CUT", {}, 0, stop.get_token()); },
            "cancelled load rejects even for an empty reference");
}
void save_paths() {
    struct Case {
        const char* root;
        const char* binding;
        const char* expected;
        std::int32_t flag;
    };
    for (const auto& c : std::initializer_list<Case>{
             {"C:\\Root", "", "", 0},
             {"C:\\Root", "C:\\Root", "", 1},
             {"C:\\Root", "C:\\Root\\a.bmp", "a.bmp", 1},
             {"C:\\Root\\", "C:\\Root\\sub\\a.bmp\\\\", "sub:a.bmp", 1},
             {"C:\\Root", "C:\\Rooted\\a.bmp", "..:Rooted:a.bmp", 1},
             {"C:\\Root", "C:\\Root\\a\\..\\b.bmp", "a:..:b.bmp", 1},
             {"C:\\Root", "c:\\root\\a.bmp", "c::root:a.bmp", 1},
             {"C:\\Root", "D:\\Else\\C:\\Rooted", "D::Else:C::Rooted", 1},
             {"C:\\Root", "D:\\Other\\a.bmp", "D:\\Other\\a.bmp", 0},
             {"C:\\Root\\sub", "C:\\Root\\subling\\C:\\Root\\sub\\x", "..:subling:C::Root:sub:x", 1},
             {"\\\\server\\share\\Root", "\\\\SERVER\\share\\Root\\a.bmp", "a.bmp", 1}})
        check(save_cut_folder_model_path(c.root, c.binding) == CutFolderModelPath{ascii(c.expected), c.flag},
              "independent native model save path literal");
    const std::string root("C:\\Root\0ignored", 15), bound("C:\\Root\\a.bmp\0ignored", 21);
    check(save_cut_folder_model_path(root, bound) == CutFolderModelPath{ascii("a.bmp"), 1},
          "bound/root paths take first-NUL prefixes");
    // The anywhere substring gate can expand a valid250-byte spelling to a
    // 256-byte reference. Colons delimit that wire reference's components.
    const std::string long_target = "C:\\" + std::string(230, 'x') + "\\C:\\one\\two\\three";
    const auto long_wire = ascii("..:..:..:" + std::string(230, 'x') + ":C::one:two:three");
    check(long_target.size() == 250 && long_wire.size() == 256 &&
              save_cut_folder_model_path("C:\\one\\two\\three", long_target) == CutFolderModelPath{long_wire, 1},
          "colon wire separators retain admitted long path components");
    rejects<std::invalid_argument>([] { save_cut_folder_model_path("C:\\", "C:\\a.bmp"); },
                                   "drive-root relative helper's uninitialized index3 domain rejects");
    rejects<std::invalid_argument>(
        [] { save_cut_folder_model_path("\\\\server\\share\\", "\\\\server\\share\\a.bmp"); },
        "trailing UNC legacy root status remains explicit");
    rejects<std::invalid_argument>([] { save_cut_folder_model_path("", "C:\\a.bmp"); },
                                   "nonempty binding requires a native root");
    rejects<std::invalid_argument>([] { save_cut_folder_model_path("C:\\Root", "C:\\bad\npath"); },
                                   "control characters are outside ordinary model path profile");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { save_cut_folder_model_path("C:\\Root", "", stop.get_token()); },
            "cancelled save rejects before empty binding shortcut");
}
void cli(const std::string& executable, const Path& parent) {
    auto archive = make_mn6_archive(2, {});
    archive.selected_model = -9;
    archive.tail = {0xde, 0xad};
    Mn6Model m;
    m.image_path = ascii("a:b.bmp");
    m.relative_path_flag = -7;
    m.suffix = {1, 2};
    m.text_54 = {0xff};
    archive.models = {m, m};
    archive.models[1].image_path = ascii("D:\\outside.bmp");
    archive.models[1].relative_path_flag = 0;
    const auto source = parent / "source.mn6", output = parent / "out.mn6";
    write_file_atomic(source, encode_mn6_archive(archive));
    const auto original = read_file(source);
    const auto q = [](const Path& p) { return std::string(p.string()); };
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto p = test_cli::invoke(executable, args);
        check((p.code == 0) == success, p.error.c_str());
        const auto bytes = p.out;
        if (!success) {
            check(bytes.empty(), "failed path operations do not publish partial JSON");
            return nlohmann::json{};
        }
        const auto result = nlohmann::json::parse(bytes);
        check(result.is_object(), "path CLI emits complete JSON");
        return result;
    };
    const auto info = run({q(source), "-", "mn6-model-paths", "--model-root", "C:\\Root"});
    const auto models = info.at("models");
    check(models.size() == 2 && models[0].at("path") == "C:\\Root\\a\\b.bmp" &&
              models[1].at("path") == "D:\\outside.bmp",
          "CLI consumes actual CT06 model references without projecting unrelated fields");
    check(read_file(source) == original, "model path inspection leaves archive unchanged");
    run({q(source), q(output), "mn6-model-repath", "--model-root", "C:\\Root", "--model-bound-path", "0",
         "C:\\Root\\first.bmp", "--model-bound-path", "0", "c:\\root\\last.bmp", "--model-bound-path", "1", ""});
    auto expected = archive;
    expected.models[0].image_path = ascii("c::root:last.bmp");
    expected.models[0].relative_path_flag = 1;
    expected.models[1].image_path.clear();
    expected.models[1].relative_path_flag = 0;
    check(decode_mn6_archive(read_file(output)) == expected,
          "CLI repath changes only selected path fields, last action wins and empty binding clears");
    const auto before = read_file(output);
    run({q(source), q(output), "mn6-model-repath", "--model-root", "C:\\Root", "--model-bound-path", "0",
         "C:\\Root\\valid.bmp", "--model-bound-path", "2", ""},
        false);
    check(read_file(output) == before, "late invalid model index preserves the prior output");
    run({q(source), "-", "mn6-model-paths"}, false);
    run({q(source), "-", "mn6-model-paths", "--model-root", "C:\\Root", "--mn6-kind", "2"}, false);
    run({q(source), q(output), "mn6-model-repath", "--model-root", "C:\\Root"}, false);
    run({q(source), q(output), "mn6-model-paths", "--model-root", "C:\\Root"}, false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        load_paths();
        save_paths();
        test_cli::TemporaryDirectory temp;
        if (argc > 1)
            cli(test_cli::executable(argv[1]), temp.path());
        std::cout << checks << " CutFolder model path checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
