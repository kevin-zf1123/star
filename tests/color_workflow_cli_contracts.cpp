#include <nlohmann/json.hpp>
#include "command_support.hpp"
#include "retas/color_preferences.hpp"
#include <iostream>

using namespace retas;
namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
std::filesystem::path path(const std::string& value) {
    return test_cli::path(value);
}
struct Result {
    int code;
    std::string output, error;
};
Result run(const std::string& program, const test_cli::Arguments& args) {
    const auto child = test_cli::invoke(program, args);
    const auto error = child.error;
    return {child.code, child.out, error};
}
nlohmann::json object(const Result& result) {
    check(result.code == 0, "CLI operation succeeds");
    const auto json = nlohmann::json::parse(result.output);
    check(json.is_object(), "CLI emits valid JSON object");
    return json;
}
std::string bits(Pixel p) {
    return std::format("{:016x}", color_state_word(p));
}
}  // namespace
int main(int argc, char** argv) {
    try {
        check(argc == 2, "process path supplied");
        test_cli::TemporaryDirectory temporary;
        const auto program = test_cli::executable(argv[1]);
        const auto root = temporary.path() + "/prefs";
        const auto scs = temporary.path() + "/palette.scs", cpf = temporary.path() + "/palette.cpf",
                   rcc = temporary.path() + "/chart.rcc", ccf = temporary.path() + "/chart.ccf",
                   chart_out = temporary.path() + "/chart-out.rcc";
        const Pixel precise{0x1234, 0x5678, 0x9abc, 0xdef0}, red = Pixel::rgba8(255, 0, 0),
                                                             blue = Pixel::rgba8(0, 0, 255);
        ColorChartDocument chart;
        chart.data.at({0, 3}).name = ascii("sample");
        chart.data.at({0, 3}).color = precise;
        chart.save(path(rcc), ColorChartFormat::Rcc);
        auto info = object(run(program, {"-",
                                         root,
                                         "color-prefs-native",
                                         "--use-alpha",
                                         "1",
                                         "--foreground64",
                                         bits(precise),
                                         "--current-sample",
                                         "5",
                                         "--color-mode",
                                         "4660",
                                         "--assign-palette",
                                         "79",
                                         "foreground",
                                         "--chart-ref",
                                         "A",
                                         rcc,
                                         "7",
                                         "--palette-out",
                                         scs,
                                         "--save-policy",
                                         "native"}));
        check(info["foreground64"] == bits(precise) && info["messages"] == nlohmann::json{4, 3},
              "CLI profile service observes option-order events and precise alpha");
        const auto prefs = load_color_preferences(path(root));
        check(prefs.palette.entries[79] == precise && prefs.palette.current_sample == 5 &&
                  prefs.palette.color_mode == 4660 && prefs.charts[0].visible == 7,
              "CLI publishes all typed native owners");
        check(decode_palette(read_file(path(scs)), PaletteFormat::Scs).palette.entries[79] == precise,
              "native PFF to SCS path preserves RGBA16");
        const auto before_scs = read_file(path(scs));
        object(run(program, {scs, scs, "palette-convert", "--save-policy", "exact"}));
        check(read_file(path(scs)) == before_scs, "exact Palette file conversion retains original bytes");
        check(run(program, {scs, cpf, "palette-convert"}).code != 0 && !std::filesystem::exists(path(cpf)),
              "safe CPF conversion rejects precision/alpha loss before creating output");
        object(run(program, {scs, cpf, "palette-convert", "--save-policy", "native"}));
        const auto imported = decode_palette(read_file(path(cpf)), PaletteFormat::Cpf).palette.entries[79];
        info = object(run(program, {root, root, "color-prefs-native", "--palette-in", cpf}));
        const auto after_import = load_color_preferences(path(root));
        check(after_import.palette.entries[79] == imported && after_import.palette.current_sample == 5 &&
                  after_import.palette.color_mode == 4660 && after_import.current == prefs.current,
              "Palette import changes entries only, retaining profile sample/mode/current colors");
        info = object(run(program, {root, "-", "color-prefs-native", "--pick-chart", rcc, "0", "3", "background",
                                    "--assign-palette", "1", "background", "--pick-palette", "1", "foreground"}));
        check(info["foreground64"] == bits(precise) && info["background64"] == bits(precise) &&
                  info["swatches"][1] == bits(precise),
              "production Chart to service to Palette copies precise values");
        const auto before_prefs = read_file(path(root) / "Data/AppColor/pref.pff");
        check(run(program, {root, root, "color-prefs-native", "--bogus"}).code != 0 &&
                  read_file(path(root) / "Data/AppColor/pref.pff") == before_prefs,
              "invalid option cannot partially save profiles");
        info = object(run(program, {root, "-", "color-chart-palette-restore", "--slot", "A"}));
        check(info["visible"].get<int>() == 7 && !info["path_hex"].get<std::string>().empty(),
              "production native Chart owner restoration");
        object(
            run(program, {root, temporary.path() + "/restored-profile", "color-chart-palette-restore", "--slot", "A"}));
        check(load_color_preferences(path(temporary.path() + "/restored-profile")).charts[0] == prefs.charts[0],
              "production Chart owner writer persists attached document reference and visibility");
        object(run(program, {rcc, ccf, "color-chart-convert", "--save-policy", "native"}));
        check(load_color_chart(path(ccf)).data.at({0, 3}).name == ascii("sample"),
              "production RCC to CCF retains raw item name");
        object(run(program, {ccf, chart_out, "color-chart-convert", "--save-policy", "native"}));
        check(load_color_chart(path(chart_out)).data.at({0, 3}).color.a == 65535,
              "legacy CCF import alpha loss is explicit native conversion");
        auto tail = read_file(path(rcc));
        tail.push_back(0xa5);
        tail.push_back(0x5a);
        write_file_atomic(path(rcc), tail);
        object(run(program, {rcc, chart_out, "color-chart-convert", "--save-policy", "exact"}));
        check(read_file(path(chart_out)) == tail,
              "Chart exact conversion uses Document baseline and preserves unknown tail");
        const auto ccf_before = read_file(path(ccf));
        check(run(program, {rcc, ccf, "color-chart-convert", "--save-policy", "exact"}).code != 0 &&
                  read_file(path(ccf)) == ccf_before,
              "cross-format exact rejects before output replacement");
        info = object(run(program, {rcc, chart_out, "color-chart-current", "--color64", bits(precise), "--use-alpha",
                                    "1", "--item", "0", "3", "--save-policy", "exact"}));
        check(info["accepted"].get<bool>() && info["modified_count"].get<int>() == 1 &&
                  read_file(path(chart_out)) == tail,
              "same-color native assignment creates history while exact serialized content remains eligible");
        check(run(program, {rcc, chart_out, "color-chart-current", "--color64", bits(red), "--item", "0", "3",
                            "--save-policy", "exact"})
                          .code != 0 &&
                  read_file(path(chart_out)) == tail,
              "modified Chart exact rejects without replacing prior output");
        info = object(run(program, {rcc, chart_out, "color-chart-current", "--color64", bits(red), "--item", "0", "3",
                                    "--save-policy", "native"}));
        check(load_color_chart(path(chart_out)).data.at({0, 3}) == ColorChartItem{ascii("sample"), red},
              "production current-color copy changes only item color");
        const auto cel = temporary.path() + "/source.cel", reference = temporary.path() + "/reference.cel",
                   out = temporary.path() + "/out.cel", out2 = temporary.path() + "/out2.cel";
        auto d = make_document(2, 1);
        d.active_plane()->raster->set_pixel(0, 0, red);
        const auto source_bytes = encode_cel(d);
        write_file_atomic(path(cel), source_bytes);
        d.active_plane()->raster->set_pixel(0, 0, blue);
        write_file_atomic(path(reference), encode_cel(d));
        const auto rules = temporary.path() + "/rules.src", crf = temporary.path() + "/rules.crf",
                   from_prefs = temporary.path() + "/prefs.src";
        object(run(program, {cel, rules, "color-replace-generate", "--reference", reference}));
        const auto generated = decode_color_replace(read_file(path(rules)));
        check(generated[0] == ColorReplaceRule{red, blue, 1}, "two-CEL native generator produces expected mapping");
        object(run(program, {rules, crf, "color-replace-rules"}));
        check(decode_color_replace(read_file(path(crf)))[0].destination == Pixel{0, 0, 0xff00, 65535},
              "native CRF explicitly quantizes to high-byte RGB");
        const std::string subkey = "BatchSet\\BatchList0\\BatchItem0";
        object(run(program, {"-", root, "color-replace-prefs-native", "--pref-subkey", subkey, "--rules-in", rules,
                             "--rules-out", from_prefs, "--add-columns", "-9", "--del-columns", "88"}));
        check(decode_color_replace(read_file(path(from_prefs)))[0] == generated[0],
              "rule file to explicit native BatchItem projection roundtrip");
        auto host = NativePreferenceHost::open(path(root), subkey, 1);
        const auto rp = load_color_replace_preferences(*host);
        check(rp.add_columns == -9 && rp.del_columns == 88, "column counts are raw list preferences");
        info = object(run(program, {cel, out, "color-replace", "--rules", rules, "--target", reference, out2}));
        check(info["targets"].get<int>() == 2 && info["modified"].get<int>() == 1 &&
                  decode_cel(read_file(path(out))).active_plane()->raster->pixel(0, 0) == blue,
              "public multi-target CLI consumes typed transaction");
        check(read_file(path(cel)) == source_bytes && read_file(path(out2)) == read_file(path(reference)),
              "input bytes unchanged and no-op target output copied exactly");
        info = object(run(program, {cel, out, "color-replace", "--rules-from-prefs", root, "--pref-subkey", subkey}));
        check(info["changed_pixels"].get<int>() == 1,
              "native BatchItem rules actually drive replacement; column counts do not alter matching");
        const auto prior = read_file(path(out)), prior2 = read_file(path(out2));
        const auto malformed = temporary.path() + "/bad.cel";
        write_file_atomic(path(malformed), Bytes{1, 2, 3});
        check(run(program, {cel, out, "color-replace", "--rules", rules, "--target", malformed, out2}).code != 0 &&
                  read_file(path(out)) == prior && read_file(path(out2)) == prior2,
              "later malformed target causes no file publication");
        check(run(program, {cel, out, "color-replace", "--rules", rules, "--target", reference, out}).code != 0 &&
                  read_file(path(out)) == prior,
              "duplicate output alias rejects before first write");
        const auto upper = temporary.path() + "/Alias.cel", lower = temporary.path() + "/alias.cel";
        check(run(program, {cel, upper, "color-replace", "--rules", rules, "--target", reference, lower}).code != 0 &&
                  !std::filesystem::exists(path(upper)) && !std::filesystem::exists(path(lower)),
              "new ASCII case-alias outputs reject before either file is created");
        check(run(program, {cel, out, "color-replace", "--rules", rules, "--target", reference,
                            temporary.path() + "/missing/out.cel"})
                          .code != 0 &&
                  read_file(path(out)) == prior,
              "later invalid output parent rejects before first write");
        info = object(run(program, {cel, chart_out, "color-chart-extract"}));
        check(info["created"].get<bool>() && load_color_chart(path(chart_out)).data.at({0, 0}).color == red,
              "public CEL extraction emits sorted nontransparent chart colors");
        const auto extracted = read_file(path(chart_out));
        write_file_atomic(path(reference), encode_cel(make_document(2, 1)));
        info = object(run(program, {reference, chart_out, "color-chart-extract"}));
        check(!info["created"].get<bool>() && read_file(path(chart_out)) == extracted,
              "empty extraction creates no chart and preserves existing destination");
        const auto noop_rules = temporary.path() + "/noop.src";
        object(run(program, {"-", noop_rules, "color-replace-rules", "--replace-row", bits(blue), bits(red), "0"}));
        info = object(run(program, {cel, out, "color-replace", "--rules", noop_rules}));
        check(info["modified"].get<int>() == 0 && read_file(path(out)) == source_bytes,
              "disabled rules produce byte-exact no-op output");
        const auto dga = temporary.path() + "/converted.dga";
        info = object(run(program, {cel, dga, "color-replace", "--rules", noop_rules}));
        check(info["modified"].get<int>() == 0 && info["format_converted"].get<int>() == 1 &&
                  decode_cel(read_file(path(dga))).dga,
              "no-op CEL to DGA changes output magic according to extension");
        info = object(run(program, {cel, dga, "color-replace", "--rules", rules}));
        auto changed_dga = decode_cel(read_file(path(dga)));
        check(info["format_converted"].get<int>() == 1 && changed_dga.dga &&
                  changed_dga.active_plane()->raster->pixel(0, 0) == blue,
              "modified CEL to DGA changes magic and pixels");
        object(run(program, {dga, out, "color-replace", "--rules", noop_rules}));
        check(!decode_cel(read_file(path(out))).dga, "DGA to CEL saves CEL magic even for disabled rules");
        for (const auto cp : {932u, 936u}) {
            const NativePreferenceEncoding encoding{cp};
            const auto number = test_cli::number(cp);
            const auto word = cp == 932 ? std::string("ソ") : std::string("中文");
            const auto localized = temporary.path() + "/" + word + ".rcc",
                       localroot = temporary.path() + "/prefs-" + word;
            write_file_atomic(path(localized), read_file(path(rcc)));
            const auto raw = encode_native_preference_text(localized, encoding);
            const auto hex = test_cli::hex(std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size()));
            info =
                object(run(program, {"-", localroot, "color-prefs-native", "--use-alpha", "1", "--foreground64",
                                     bits(precise), "--chart-ref", "A", localized, "-8", "--pref-code-page", number}));
            check(info["messages"] == nlohmann::json{4, 3} && info["charts"][0]["path_hex"] == hex,
                  "late code-page option preserves color action order and stores ACP bytes");
            check(load_color_preferences(path(localroot), encoding).charts[0] == ColorChartReference{raw, -8},
                  "real CLI writes ACP reference to actual PFF");
            info = object(run(program, {localroot, "-", "color-prefs-native", "--pref-code-page", number,
                                        "--pick-chart", localized, "0", "3", "background"}));
            check(info["charts"][0]["path_hex"] == hex && info["background64"] == bits(precise),
                  "early encoding selection applies before input load and Unicode Chart pick");
            const auto dest = temporary.path() + "/restore-" + word;
            info = object(run(
                program, {localroot, dest, "color-chart-palette-restore", "--pref-code-page", number, "--slot", "A"}));
            check(info["path_hex"] == hex &&
                      load_color_preferences(path(dest), encoding).charts[0] == ColorChartReference{raw, -8},
                  "restore CLI carries same encoding to destination owner");
            const auto old = read_file(path(localroot) / "Data/AppColor/pref.pff");
            check(run(program, {localroot, localroot, "color-prefs-native", "--use-alpha", "0"}).code != 0 &&
                      read_file(path(localroot) / "Data/AppColor/pref.pff") == old,
                  "default ASCII CLI rejects ACP input without publication");
            check(run(program, {localroot, localroot, "color-prefs-native", "--pref-code-page", number,
                                "--pref-code-page", number})
                              .code != 0 &&
                      read_file(path(localroot) / "Data/AppColor/pref.pff") == old,
                  "duplicate encoding option rejects before publication");
            const auto key = "BatchSet\\" + word + "\\BatchItem1";
            object(run(program, {"-", localroot, "color-replace-prefs-native", "--pref-subkey", key, "--rules-in",
                                 rules, "--pref-code-page", number}));
            info = object(run(program, {cel, out, "color-replace", "--rules-from-prefs", localroot, "--pref-subkey",
                                        key, "--pref-code-page", number}));
            check(info["changed_pixels"].get<int>() == 1 &&
                      decode_cel(read_file(path(out))).active_plane()->raster->pixel(0, 0) == blue,
                  "ACP nonASCII BatchItem subkey supplies real replacement rules");
            const auto exported = temporary.path() + "/export-" + word + ".src";
            object(run(program, {localroot, "-", "color-replace-prefs-native", "--pref-subkey", key, "--rules-out",
                                 exported, "--pref-code-page", number}));
            check(decode_color_replace(read_file(path(exported)))[0] == generated[0],
                  "nonASCII leaf reader and UTF8 output path preserve rules");
        }
        info = object(run(program, {"-", "-", "color-prefs-native", "--chart-ref", "A", "--pref-code-page", "7",
                                    "--pref-code-page", "932"}));
        check(info["charts"][0]["path_hex"] == test_cli::hex("--pref-code-page"),
              "option-looking chart path value is not removed by encoding preparse");
        const auto old_out = read_file(path(out));
        check(run(program, {cel, out, "color-replace", "--rules", rules, "--pref-code-page", "932"}).code != 0 &&
                  read_file(path(out)) == old_out,
              "PFF encoding option requires PFF rules source");
        check(run(program, {"-", "-", "color-prefs-native", "--pref-code-page", "0"}).code != 0,
              "code page zero rejects even without input or output roots");
        auto large = make_document(2048, 5120);
        auto& raster = *large.active_plane()->raster;
        auto repeated = std::make_shared<Bytes>(raster.tile_bytes(), 255);
        (*repeated)[0] = 0;
        (*repeated)[1] = 0;
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 8; ++x)
                raster.tiles[{x, y}] = repeated;
        const auto compressed = encode_cel(large);
        test_cli::Arguments bounded;
        for (int i = 0; i < 9; ++i) {
            const auto from = temporary.path() + "/compressed-" + test_cli::number(i) + ".cel",
                       to = temporary.path() + "/bounded-" + test_cli::number(i) + ".cel";
            write_file_atomic(path(from), compressed);
            write_file_atomic(path(to), Bytes{9, 8, 7});
            if (!i)
                bounded << from << to << "color-replace" << "--rules" << noop_rules;
            else
                bounded << "--target" << from << to;
        }
        auto missing = bounded;
        missing << "--target" << temporary.path() + "/unread.cel" << temporary.path() + "/unread-out.cel";
        check(run(program, missing).code != 0, "late missing input should reject the batch");
        for (int i = 0; i < 9; ++i)
            check(read_file(path(temporary.path() + "/bounded-" + test_cli::number(i) + ".cel")) == Bytes{9, 8, 7},
                  "late input failure preserves every existing output");
        info = object(run(program, bounded));
        check(info["targets"].get<int>() == 9 && info["modified"].get<int>() == 0,
              "all compressed inputs reach the no-op operation");
        for (int i = 0; i < 9; ++i)
            check(read_file(path(temporary.path() + "/bounded-" + test_cli::number(i) + ".cel")) == compressed,
                  "no-op batch retains compressed source bytes");
        std::cout << checks << " color workflow CLI checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
