#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/cut_folder_root.hpp"
#include "retas/cut_folder.hpp"
#include "retas/document.hpp"
#include <algorithm>
#include <iostream>
#include <set>

namespace {
using namespace retas;
using Path = std::filesystem::path;
int checks{};
void check(bool ok, const char* reason) {
    ++checks;
    if (!ok)
        throw std::runtime_error(reason);
}
template <class E = std::exception, class F> void rejects(F action, const char* reason) {
    bool failed{};
    try {
        action();
    } catch (const E&) {
        failed = true;
    }
    check(failed, reason);
}
std::uint64_t bits(double value) {
    return std::bit_cast<std::uint64_t>(value);
}
CutFolderNewSettings settings(std::uint16_t kind, std::string name) {
    CutFolderNewSettings out;
    out.kind = kind;
    out.name = std::move(name);
    for (std::size_t i = 0; i < 9; ++i)
        out.category_names[i] = ascii("Stage" + std::to_string(i));
    return out;
}
std::set<std::string> directories(const Path& root) {
    std::set<std::string> out;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
        if (entry.is_directory())
            out.insert(entry.path().lexically_relative(root).generic_string());
    return out;
}
void naming() {
    CutFolderNewMetadata m;
    m.text_04 = ascii("Project");
    m.text_10 = ascii("3");
    m.text_1c = ascii("7");
    m.text_28 = ascii("12");
    const std::array<std::string, 4> expected{"C-007-0012", "007-0012", "003-007-0012", "Project-003-007-0012"};
    for (int i = 0; i < 4; ++i)
        check(cut_folder_name(i, m) == expected[std::size_t(i)],
              "native name kinds use independent static literal oracles");
    check(cut_folder_name(-1, m).empty() && cut_folder_name(4, m).empty(),
          "unrecognized name kind clears generated name");
    m.text_10 = ascii("12");
    m.text_1c = ascii("x");
    m.text_28 = ascii("3");
    check(cut_folder_name(2, m) == "012-x-0003", "nondigit-start field is preserved without zero padding");
    m.text_1c.clear();
    m.text_28.clear();
    check(cut_folder_name(0, m) == "C-000-0000", "empty numeric fields pad decimal zero");
    m.text_1c = {'7', 0, '9'};
    check(cut_folder_name(0, m) == "C-007-0000", "name helper uses source C-prefix");
    m.text_10 = ascii("2147483648");
    rejects<std::out_of_range>([&] { cut_folder_name(0, m); },
                               "numeric overflow rejects even when that field is not used in final kind");
    for (const auto& [n, want] : std::array<std::pair<int, const char*>, 11>{{{0, "-BG"},
                                                                              {1, "A"},
                                                                              {26, "Z"},
                                                                              {27, "AA"},
                                                                              {52, "AZ"},
                                                                              {53, "BA"},
                                                                              {677, "ZA"},
                                                                              {702, "ZZ"},
                                                                              {703, "[A"},
                                                                              {729, "\\A"},
                                                                              {4993, "A"}}})
        check(cut_folder_layer_name(n) == want, "layer name follows native two-byte algorithm and wrapping prefix");
}
void projection() {
    Mn6RootInfo wire;
    wire.paper_name = ascii("A\rB");
    wire.text_04 = {'X', 0, 0xff};
    wire.text_10 = ascii("1");
    wire.field_38 = -7;
    wire.field_54 = -9;
    wire.base.dpi_bits = bits(300);
    wire.base.dialog_dpi_bits = bits(-2);
    wire.base.scale_bits = bits(-4);
    wire.base.frame_mode = -1;
    wire.base.flags = -3;
    for (auto& l : wire.base.lengths) {
        l.value_bits = bits(5);
        l.unit = 0xfffffffeu;
        l.dpi_bits = 0x7ff8000000000001ull;
    }
    const auto m = project_cut_folder_new_metadata(wire);
    check(m.paper_name == ascii("A\r\n") && m.text_04 == ascii("X") && m.field_38 == -7 && m.field_54 == -9,
          "new metadata projection uses recovered C-prefix and CR edge behavior");
    for (std::size_t i = 0; i < 16; ++i)
        check(m.paper.lengths[i] == Mn6Length{bits(5), std::uint32_t(i >= 4 && i < 14 ? 1 : 0), bits(144)},
              "length sentinel and unordered DPI retain constructor values before main DPI is loaded");
    check(m.paper.dpi_bits == bits(300) && m.paper.dialog_dpi_bits == bits(-2) && m.paper.scale_bits == bits(-4) &&
              m.paper.frame_mode == -1 && m.paper.flags == -3,
          "paper scalar fields copy without length's positive-DPI filter");
    wire.text_04 = {0xff};
    rejects<std::invalid_argument>([&] { project_cut_folder_new_metadata(wire); }, "non-ASCII reached text rejects");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { project_cut_folder_new_metadata({}, stop.get_token()); }, "cancelled projection rejects");
}
void creation(const Path& parent) {
    auto one = settings(1, "One");
    one.layout.layer_count = 2;
    auto owner = CutFolderRoot::create(parent, one);
    check(bool(owner), "kind1 creates a new owner");
    check(directories(owner->directory()) == std::set<std::string>{"Layout", "Key Animation", "Inbetween", "BG",
                                                                   "Key Animation/A", "Key Animation/B", "Inbetween/A",
                                                                   "Inbetween/B"},
          "kind1 creates four fixed directories plus paired animation labels");
    auto raw = decode_mn6_archive(read_file(owner->archive_path()));
    check(raw.info.kind == 1 && raw.info.field_34 == 24 && raw.categories[0][0].name == ascii("Stage0") &&
              raw.categories[2][2].kind == 8 && raw.pencil_groups.size() == 1 && raw.models.empty() && !owner->dirty(),
          "new root immediately writes metadata,3x3 stages and one empty group");
    check(owner->management_path().empty() && !std::filesystem::exists(owner->directory() / "One.mng") &&
              !std::filesystem::exists(owner->directory() / "Layout/cfinfo.cf6"),
          "new kind1 does not expand child CF06 or create companion MNG");
    auto two = settings(2, "Two");
    two.layout.layer_count = 2;
    two.layout.key = {1, 0, -7};
    two.layout.inbetween = {0, 2, -1};
    two.metadata.field_38 = 30;
    two.metadata.field_54 = -5;
    two.metadata.text_04 = ascii("Title");
    two.metadata.text_10 = ascii("2");
    two.metadata.text_1c = ascii("4");
    two.metadata.text_28 = ascii("P");
    two.metadata.text_48 = ascii("Comment");
    two.metadata.paper_name = ascii("Paper\r\nNote");
    auto root = CutFolderRoot::create(parent, two);
    check(bool(root), "kind2 creates a new owner");
    check(directories(root->directory()) == std::set<std::string>{"-BG", "-BG/-BG", "-BG/-BG+", "A", "A/A", "A/A-", "B",
                                                                  "B/B", "B/B+", "B/B-", "-LO"},
          "kind2 honors independent key/inbetween flags and fixed-LO");
    const auto mng = decode_mng_cut_folder_info(read_file(root->management_path()));
    check(mng.width == 1280 && mng.height == 960 && mng.dpi == 144 && mng.rate == 30 && mng.field_0c == "Title" &&
              mng.field_18 == "2" && mng.field_24 == "4" && mng.field_30 == "P",
          "MNG uses TV frame L4/5, main DPI, field38 and tag5/6/8/7 metadata");
    raw = decode_mn6_archive(read_file(root->archive_path()));
    check(raw.info.base.lengths[0].value_bits == bits(720) && raw.info.base.lengths[1].value_bits == bits(540) &&
              raw.info.field_34 == 24 && raw.info.field_38 == 30 && raw.info.field_54 == -5 &&
              raw.info.paper_name == ascii("Paper\rNote"),
          "native save compresses paper CRLF and preserves distinct page and frame dimensions");
    const auto before = read_file(root->archive_path());
    auto invalid = two;
    invalid.category_names[0].resize(65536);
    invalid.layout.layer_count = INT32_MAX;
    check(!CutFolderRoot::create(parent, invalid) && read_file(root->archive_path()) == before,
          "existing directory is a no-op before metadata/layout validation");
    write_file_atomic(parent / "File", ascii("keep"));
    invalid.name = "File";
    check(!CutFolderRoot::create(parent, invalid) && read_file(parent / "File") == ascii("keep"),
          "existing ordinary file also blocks creation without being loaded");
    auto omit = settings(2, "Omit");
    omit.layout.layer_count = 1;
    omit.layout.omit_background = -1;
    auto omitted = CutFolderRoot::create(parent, omit);
    check(directories(omitted->directory()) == std::set<std::string>{"-BG", "-LO"},
          "kind2 nonzero omit flag reduces loop count without changing its starting label0");
    omit = settings(1, "NoLayers");
    omit.layout.layer_count = 0;
    omit.layout.omit_background = 1;
    auto empty = CutFolderRoot::create(parent, omit);
    check(directories(empty->directory()) == std::set<std::string>{"Layout", "Key Animation", "Inbetween", "BG"},
          "nonpositive animation count still creates the four kind1 folders");
    auto automatic = settings(1, "");
    automatic.name_kind = 3;
    automatic.metadata.text_04 = ascii("Project");
    automatic.metadata.text_10 = ascii("3");
    automatic.metadata.text_1c = ascii("7");
    automatic.metadata.text_28 = ascii("12");
    auto named = CutFolderRoot::create(parent, automatic);
    check(named->directory().filename() == "Project-003-007-0012" &&
              decode_mn6_archive(read_file(named->archive_path())).info.text_10 == ascii("3"),
          "automatic directory naming leaves metadata unpadded");
    auto unsafe = settings(1, "Unsafe");
    unsafe.layout.layer_count = 729;
    rejects([&] { CutFolderRoot::create(parent, unsafe); }, "unsafe generated backslash label rejects before creation");
    check(!std::filesystem::exists(parent / "Unsafe"), "preflight failure creates no root");
    unsafe.kind = 2;
    unsafe.layout.layer_count = INT32_MAX;
    rejects<std::length_error>([&] { CutFolderRoot::create(parent, unsafe); },
                               "background plus layer count exceeds signed layout count");
    unsafe.name = std::string(252, 'A');
    unsafe.layout.layer_count = 0;
    rejects([&] { CutFolderRoot::create(parent, unsafe); }, "metadata filename suffix contributes to component size");
    auto bad = settings(2, "Failed");
    bad.metadata.paper.dpi_bits = bits(std::numeric_limits<double>::quiet_NaN());
    rejects([&] { CutFolderRoot::create(parent, bad); }, "late management numeric failure propagates");
    check(!std::filesystem::exists(parent / "Failed"), "failed new creation removes its newly created root and MN6");
    std::stop_source stop;
    stop.request_stop();
    bad.name = "Cancelled";
    rejects([&] { CutFolderRoot::create(parent, bad, stop.get_token()); }, "pre-cancelled creation rejects");
    check(!std::filesystem::exists(parent / "Cancelled"), "cancelled creation does not create a root");
}
void lifecycle(const Path& parent) {
    auto s = settings(2, "Save");
    s.metadata.field_38 = 24;
    auto root = CutFolderRoot::create(parent, s);
    const auto archive = root->archive_path(), management = root->management_path();
    const auto original_mn6 = read_file(archive), original_mng = read_file(management);
    auto changed = s.metadata;
    changed.field_38 = 25;
    changed.paper.lengths[4] = {bits(250), 0, bits(72)};
    changed.paper.lengths[5] = {bits(100), 0, bits(72)};
    changed.paper.dpi_bits = bits(144.9);
    root->set_metadata(changed);
    check(root->dirty() && read_file(archive) == original_mn6,
          "metadata changes remain pending until explicit save/close");
    root->save();
    const auto m = decode_mng_cut_folder_info(read_file(management));
    check(!root->dirty() && m.width == 503 && m.height == 201 && m.dpi == 144 && m.rate == 25,
          "MNG unit0 rescales via reference DPI, rounds dimensions and truncates scalar DPI");
    changed.field_38 = 26;
    root->set_metadata(changed);
    const auto prior = read_file(management);
    std::filesystem::remove(management);
    std::filesystem::create_directory(management);
    rejects([&] { root->save(); }, "management target failure occurs after MN6 publication");
    check(root->dirty() && decode_mn6_archive(read_file(archive)).info.field_38 == 26 &&
              std::filesystem::is_directory(management),
          "late MNG failure retains updated MN6, dirty and special target");
    rejects([&] { root->close(); }, "failed close remains retryable");
    std::filesystem::remove(management);
    root->close();
    check(!root->dirty() && decode_mng_cut_folder_info(read_file(management)).rate == 26,
          "retry closes and publishes the management companion");
    root->close();
    rejects<std::logic_error>([&] { root->save(); }, "closed owner rejects further writes");
    auto ro = CutFolderRoot::create(parent, settings(2, "ReadOnly"));
    const auto a = ro->archive_path(), b = ro->management_path();
    const auto olda = read_file(a), oldb = read_file(b);
    std::filesystem::permissions(a, std::filesystem::perms::owner_read, std::filesystem::perm_options::replace);
    changed.field_38 = 99;
    ro->set_metadata(changed);
    ro->save();
    check(!ro->dirty() && ro->write_suppressed() && read_file(a) == olda && read_file(b) == oldb,
          "primary readonly suppresses both files and clears dirty");
    std::filesystem::permissions(a, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace);
    ro->save();
    check(!ro->write_suppressed() && decode_mn6_archive(read_file(a)).info.field_38 == 99,
          "explicit save publishes current metadata even after suppressed save cleared dirty");
    auto length = s.metadata;
    length.paper.lengths[4] = {bits(3), 0xfffffffeu, 0x7ff8000000000001ull};
    ro->set_metadata(length);
    check(ro->archive().info.base.lengths[4].unit == 0 && ro->archive().info.base.lengths[4].dpi_bits == bits(72),
          "metadata update applies conditional Length unit/DPI against current values");
    const auto destroy = parent / "Destroy/Destroy.mn6";
    {
        auto dropped = CutFolderRoot::create(parent, settings(1, "Destroy"));
        changed.field_38 = 77;
        dropped->set_metadata(changed);
    }
    check(decode_mn6_archive(read_file(destroy)).info.field_38 == 0, "destructor has no implicit I/O");
    auto from = CutFolderRoot::create(parent, settings(1, "Move"));
    changed.field_38 = 88;
    from->set_metadata(changed);
    auto moved = std::move(*from);
    from->close();
    moved.close();
    check(decode_mn6_archive(read_file(moved.archive_path())).info.field_38 == 88,
          "move transfers pending ownership and makes moved-from close inert");
}
void cli(const std::string& executable, const Path& parent) {
    const auto run = [&](test_cli::Arguments args, bool success = true) {
        const auto child = test_cli::invoke(executable, args);
        check((child.code == 0) == success, child.error.c_str());
        if (!success) {
            check(!child.error.empty(), "rejected command reports a diagnostic");
            return nlohmann::json{};
        }
        return nlohmann::json::parse(child.out);
    };
    const auto p = std::string(parent.string());
    test_cli::Arguments args{
        "-", p,   "cut-root-create",  "--root-name", "CLI", "--mn6-kind",     "2", "--root-layers", "2", "--root-key",
        "0", "1", "--root-inbetween", "1",           "-1",  "--root-field38", "24"};
    for (int i = 0; i < 9; ++i)
        args << "--mn6-label-hex" << "41";
    const auto made = run(args);
    check(made.at("created").get<bool>() && std::filesystem::exists(parent / "CLI/-BG/-BG+") &&
              std::filesystem::exists(parent / "CLI/A/A-") &&
              decode_mng_cut_folder_info(read_file(parent / "CLI/CLI.mng")).rate == 24,
          "actual CLI creates directories and both native metadata files");
    check(!run(args).at("created").get<bool>(), "actual CLI preserves existing roots");
    auto source = make_mn6_archive(1, {});
    source.info.text_04 = ascii("Project");
    source.info.text_10 = ascii("3");
    source.info.text_1c = ascii("7");
    source.info.text_28 = ascii("12");
    source.info.field_34 = 999;
    source.info.field_38 = 30;
    source.info.base.dpi_bits = bits(72);
    source.info.base.lengths[4] = {bits(125), 0, bits(72)};
    source.info.base.lengths[5] = {bits(126), 0, bits(72)};
    const auto input = parent / "source.mn6";
    write_file_atomic(input, encode_mn6_archive(source));
    test_cli::Arguments automatic{
        std::string(input.string()), p, "cut-root-create", "--root-name-kind", "3", "--mn6-kind", "2"};
    for (int i = 0; i < 9; ++i)
        automatic << "--mn6-label-hex" << "41";
    check(run(automatic).at("created").get<bool>(), "CLI source metadata creates a fresh automatic target");
    const auto root = parent / "Project-003-007-0012";
    const auto a = decode_mn6_archive(read_file(root / "Project-003-007-0012.mn6"));
    check(a.info.field_34 == 24 && a.info.field_38 == 30 &&
              decode_mng_cut_folder_info(read_file(root / "Project-003-007-0012.mng")).width == 125,
          "CLI projects only New metadata fields and retains native constructor field34");
    run(args + test_cli::Arguments{"--mng-tag", "1"}, false);
    run({"-", p, "cut-root-create"}, false);
    auto invalid = args;
    invalid[4] = "../escape";
    run(invalid, false);
    invalid = args;
    invalid[4] = "BadFlags";
    run(invalid + test_cli::Arguments{"--root-key", "3", "1"}, false);
    check(!std::filesystem::exists(parent / "BadFlags"), "invalid CLI flags fail before creating a root");
}
}  // namespace
int main(int argc, char** argv) {
    try {
        test_cli::TemporaryDirectory temp;
        const Path parent(temp.path());
        naming();
        projection();
        creation(parent);
        lifecycle(parent);
        if (argc > 1) {
            std::filesystem::create_directory(parent / "CliCases");
            cli(test_cli::executable(argv[1]), parent / "CliCases");
        }
        std::cout << checks << " CutFolder root checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
