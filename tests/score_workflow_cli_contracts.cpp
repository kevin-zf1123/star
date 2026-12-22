#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/score_motion_check.hpp"
#include "retas/png.hpp"
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, why);
}
CutFolderNewSettings settings(std::string name) {
    CutFolderNewSettings s;
    s.kind = 1;
    s.name = std::move(name);
    s.layout.layer_count = 2;
    for (std::size_t i = 0; i < 9; ++i)
        s.category_names[i] = ascii("Category" + std::to_string(i));
    s.metadata.text_1c = ascii("007ab");
    s.metadata.text_28 = ascii("12c");
    for (int i : {0, 1, 4, 5})
        s.metadata.paper.lengths[std::size_t(i)] = {std::bit_cast<std::uint64_t>(4.0), 0,
                                                    std::bit_cast<std::uint64_t>(144.0)};
    return s;
}
void cel(const std::filesystem::path& path, Pixel c) {
    auto data = make_document(4, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            data.active_plane()->raster->set_pixel(x, y, c);
    write_file_atomic(path, encode_cel(data));
}
void ownership(const std::filesystem::path& parent) {
    const auto parsed = score_cut_number(ascii("0007ab"));
    check(parsed == ScoreNumber{0, 0, 0, 7, 'A', 'B', 0, 0},
          "RCNumber positive decimal and three-letter suffix projection");
    for (const auto text : {"", "0", "10000", "-1", "A7", "7A9", "7ABCD", "7+"})
        check(score_cut_number(ascii(text)) == ScoreNumber{}, "invalid native RCNumber becomes zero");
    rejects([] { score_cut_number(ascii("2147483648")); }, "unsafe atol overflow rejects");
    CutFolderScoreOptions accepted;
    accepted.frame_count = 6;
    accepted.add_background = true;
    const auto made = create_score_cut_folder(parent, settings("Made"), accepted);
    check(made.created && made.score_created && made.score_error.empty(),
          "New Cut publishes root then corresponding SXF");
    auto score = ScoreDocument::open(made.score_path);
    check(score.data().general.frame_count == 6 && score.data().general.layer_count == 2 &&
              score.data().general.fps == 24 && score.data().general.frame_display == 8 &&
              score.data().general.guide_line == 6 && score.data().general.page == 144,
          "Cut Score uses accepted geometry and native General defaults");
    check(score.data().general.scene == ScoreNumber{0, 0, 0, 7, 'A', 'B', 0, 0} &&
              score.data().general.cut == ScoreNumber{0, 0, 0, 12, 'C', 0, 0, 0},
          "Cut metadata scene/cut parse into SXF numbers");
    check(score.data().primary_layers[0].name == ascii("-BG") && score.data().primary_layers[1].name == ascii("A"),
          "accepted background flag reaches actual Score creation");
    check(!create_score_cut_folder(parent, settings("Made"), accepted).created,
          "existing root skips whole New workflow");
    accepted.frame_count = 0;
    const auto failed = create_score_cut_folder(parent, settings("BadScore"), accepted);
    check(failed.created && !failed.score_created && !failed.score_error.empty() &&
              std::filesystem::exists(failed.metadata_path) && !std::filesystem::exists(failed.score_path),
          "Score failure retains committed CutFolder, atomic SXF avoids native empty precreate");
    accepted.create_score = false;
    const auto disabled = create_score_cut_folder(parent, settings("Disabled"), accepted);
    check(disabled.created && !disabled.score_created && disabled.score_path.empty(),
          "explicit CreateScore false skips SXF");
    const auto a = made.directory / "Key Animation/A";
    cel(a / "a1.cel", Pixel::rgba8(20, 40, 60));
    auto workflow = ScoreWorkflow::open(made.score_path);
    check(workflow.cut_folder() && workflow.cut_folder()->directory() == made.directory,
          "Open associates admitted metadata in Score parent");
    const auto* initial = workflow.cut_folder();
    const auto index_count = initial->child_folders(4)[0].owner.index().entries.size();
    cel(a / "a2.cel", Pixel::rgba8(60, 40, 20));
    workflow.save(made.score_path);
    check(workflow.cut_folder() == initial &&
              workflow.cut_folder()->child_folders(4)[0].owner.index().entries.size() == index_count,
          "same-path ordinary Save retains association and child cache");
    workflow.save_as(made.score_path);
    check(workflow.cut_folder()->child_folders(4)[0].owner.index().entries.size() == index_count + 1,
          "explicit same-path Save As releases and rebuilds file-backed cache");
    cel(a / "a3.cel", Pixel::rgba8(0, 0, 0));
    workflow.save_interchange(parent / "context.csv");
    check(workflow.document().path() == made.score_path &&
              workflow.cut_folder()->child_folders(4)[0].owner.index().entries.size() == index_count + 2 &&
              std::filesystem::exists(parent / "context.csv"),
          "CSV Save As retains SXF path and refreshes original CutFolder");
    auto another = CutFolderRoot::create(parent, settings("Another"));
    const auto otherpath = another->directory() / "saved.sxf";
    another->close();
    workflow.save(otherpath);
    check(workflow.cut_folder() && workflow.cut_folder()->directory() == otherpath.parent_path() &&
              workflow.document().path() == otherpath,
          "Save As recomputes parent context after successful SXF publication");
    workflow.close();
    check(!workflow.cut_folder(), "explicit Close releases owner");
    workflow.close();
    std::filesystem::create_directory(parent / "Plain");
    score.save(parent / "Plain/plain.sxf");
    auto plain = ScoreWorkflow::open(parent / "Plain/plain.sxf");
    check(!plain.cut_folder() && !plain.document().modified(), "ordinary parent is not a CutFolder, Score still opens");
    write_file_atomic(parent / "Plain/bad.mn6", Bytes{0, 1, 2});
    auto bad = ScoreWorkflow::open(parent / "Plain/plain.sxf");
    check(!bad.cut_folder() && !bad.association_error().empty(),
          "bad context is best effort and diagnostic, not failed Score Open");
    // Existing CF06 with a newly discovered source stays pending until Close.
    const auto cf = a / "cfinfo.cf6";
    const auto before = read_file(cf);
    cel(a / "a4.cel", Pixel::rgba8(0, 0, 0));
    {
        auto dropped = ScoreWorkflow::open(made.score_path);
        check(dropped.cut_folder() != nullptr, "temporary workflow associated");
    }
    check(read_file(cf) == before, "workflow destruction does not publish pending CF06");
    auto retry = ScoreWorkflow::open(made.score_path);
    std::filesystem::remove(cf);
    std::filesystem::create_directory(cf);
    rejects([&] { retry.close(); }, "failed final release reports publication error");
    check(retry.cut_folder() != nullptr, "failed release retains context for retry");
    std::filesystem::remove(cf);
    write_file_atomic(cf, before);
    retry.close();
    check(load_native_cel_folder_index(read_file(cf)).entries.size() == 4,
          "retry Close publishes retained four-entry index");
}
nlohmann::json run(const std::string& exe, const test_cli::Arguments& args, bool success = true) {
    const auto process = test_cli::invoke(exe, args);
    if ((process.code == 0) != success)
        throw std::runtime_error(process.error);
    check(true, "production CLI status");
    const auto output = process.out;
    if (!success)
        return {};
    auto doc = nlohmann::json::parse(output);
    check(doc.is_object(), "production CLI returns JSON");
    return doc;
}
void cli(const std::string& exe, const std::filesystem::path& parent) {
    const auto p = std::string(parent.string());
    test_cli::Arguments create{"-", p, "score-cut-create", "--root-name", "CLI", "--root-layers", "1", "--frames", "4"};
    for (int i = 0; i < 9; ++i)
        create << "--mn6-label-hex" << "41";
    auto result = run(exe, create);
    check(result["created"].get<bool>() && result["score_created"].get<bool>(),
          "production New Cut creates SXF by default");
    const auto scorepath = parent / "CLI/CLI.sxf", a = parent / "CLI/Key Animation/A";
    auto doc = ScoreDocument::open(scorepath);
    doc.set_exposure(ScoreBank::Primary, 0, 0, 1, ascii("1"));
    doc.set_exposure(ScoreBank::Derived, 0, 0, 1, ascii("1"));
    doc.save(scorepath);
    cel(a / "A1.cel", Pixel::rgba8(20, 40, 60));
    const auto s = std::string(scorepath.string());
    result = run(exe, {s, "-", "score-context"});
    check(result["associated"].get<bool>(), "production Score context resolves CutFolder");
    result = run(exe, {s, std::string((parent / "context.tsf").string()), "score-context"});
    check(result["associated"].get<bool>() && std::filesystem::exists(parent / "context.tsf"),
          "production TSF Save As retains original Score context");
    MotionCheckSettings prefs;
    prefs.show_score_layer = 1;
    prefs.show_all = 1;
    prefs.scale = 100;
    prefs.fps_index = 99;
    const auto prefpath = parent / "motion.pff";
    const auto prefbytes = encode_preference_archive(store_motion_check_preferences(prefs));
    write_file_atomic(prefpath, prefbytes);
    const auto sourcebytes = read_file(scorepath);
    const auto png = parent / "frame.png";
    result = run(exe, {s, std::string(png.string()), "score-motion-check", "--prefs", std::string(prefpath.string()),
                       "--steps", "2", "--tick-ms", "41"});
    check(result["frame"].get<int>() == 1 && result["cached_frames"].get<int>() == 1 && result["fps"].get<int>() == 24,
          "production Score clock and exposure cache use Score FPS");
    check(read_file(scorepath) == sourcebytes && read_file(prefpath) == prefbytes,
          "production playback does not rewrite SXF or preferences");
    const auto decoded = default_batch_image_codecs().find("png")->decode("png", read_file(png), {});
    check(decoded.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(20, 40, 60),
          "production Score playback publishes expected PNG pixel");
    result = run(exe, {s, "-", "score-motion-check", "--selected", "3", "1", "--steps", "1"});
    check(result["frame"].get<int>() == 1, "selected range normalizes boundaries and includes end");
    run(exe, {s, "-", "score-motion-check", "--selected", "2", "2"}, false);
    const auto outpref = parent / "saved.pff";
    write_file_atomic(outpref, ascii("keep"));
    result = run(exe, {s, std::string(outpref.string()), "score-motion-settings", "--prefs",
                       std::string(prefpath.string()), "--result", "2"});
    check(!result["preferences_saved"].get<bool>() && read_file(outpref) == ascii("keep"),
          "settings Cancel leaves destination byte-identical");
    result = run(exe, {s, std::string(outpref.string()), "score-motion-settings", "--prefs",
                       std::string(prefpath.string()), "--result", "1219"});
    check(result["preferences_saved"].get<bool>() && result["play_requested"].get<bool>() &&
              result["cached_frames"].get<int>() == 1,
          "settings1219 saves and actually starts whole playback");
    std::filesystem::create_directory(parent / "Outside");
    const auto outside = parent / "Outside/moved.sxf";
    result = run(exe, {s, std::string(outside.string()), "score-context"});
    check(!result["associated"].get<bool>() && std::filesystem::exists(outside),
          "production Save As publishes SXF then drops unavailable association");
    run(exe, {s, "-", "score-motion-check", "--steps", "0"}, false);
    run(exe, {s, "-", "score-motion-check", "--refresh"}, false);
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const std::filesystem::path parent(temp.path());
        ownership(parent);
        if (argc > 1)
            cli(test_cli::executable(argv[1]), parent);
        std::cout << checks << " Score workflow/CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "After " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
