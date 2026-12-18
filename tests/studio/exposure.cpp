#include "support.hpp"
#include "retas/studio/project.hpp"
#include "retas/document.hpp"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace retas;
using namespace retas::studio;
using Json = nlohmann::json;
namespace {
XdtsSource file(std::string_view json) {
    auto data = ascii("exchangeDigitalTimeSheet Save Data\r\n");
    data.insert(data.end(), json.begin(), json.end());
    return {std::move(data)};
}
Json content(const Bytes& data) {
    return Json::parse(std::find(data.begin(), data.end(), 10), data.end());
}
void numbering() {
    using enum NumberingOrder;
    using enum Mark;
    const auto enc = NativePreferenceEncoding{65001};
    const auto key = [](std::string label) { return Exposure{Mark::Drawing, std::move(label)}; };
    const Exposure between{Inbetween, {}}, tick{Reverse, {}}, blank{Blank, {}}, hold{};
    CutSpec spec;
    spec.tracks = 2;
    spec.frames = 16;
    spec.width = 40;
    spec.height = 32;
    auto p = Project::create_cut(spec);
    auto& s = *p.sheet();
    auto reset = [&](std::vector<Exposure> row) {
        row.resize(spec.frames);
        write_exposures(s, ScoreBank::Primary, 0, 0, {row}, enc);
    };
    auto check = [&](NumberingOrder order, std::initializer_list<const char*> expected) {
        auto plan = preview_transcription(s.data(), 0, 1, enc, order);
        std::size_t f{};
        for (auto label : expected) {
            auto& actual = plan.animation.at(0).at(f++);
            Exposure wanted = std::string_view(label) == "-"   ? hold
                              : std::string_view(label) == "x" ? blank
                                                               : key(label);
            if (actual != wanted)
                throw std::runtime_error("transfer frame " + std::to_string(f) + " expected " + label + " got " +
                                         actual.label);
        }
    };
    reset({key("1"), between, between, key("4"), key("3"), key("2")});
    auto before = s.data();
    check(Appearance, {"1", "2", "3", "4", "5", "6"});
    check(KeyNumber, {"1", "2", "3", "6", "5", "4"});
    require(s.data() == before, "preview changed exposure data");
    require(transcribe_exposures(s, 0, 0, 1, spec.frames, enc, KeyNumber), "unchanged transfer");
    auto stored = decode_score(encode_score(s.data()));
    auto out = read_exposures(stored, ScoreBank::Derived, 0, 0, 1, 6, enc);
    require(out[0] == std::vector<Exposure>({key("1"), key("2"), key("3"), key("6"), key("5"), key("4")}),
            "native key-number order");
    s.undo();
    require(s.data() == before, "one undo should restore the entire transfer");
    s.redo();
    require(s.data() == stored, "redo changed the result");
    reset({key("10"), hold, between, hold, key("2"), key("1"), blank, hold, key("2")});
    check(KeyNumber, {"3", "-", "4", "-", "2", "1", "x", "-", "2"});
    check(Appearance, {"1", "-", "2", "-", "3", "4", "x", "-", "3"});
    reset({key("3"), between, between, key("1"), between, between, key("2"), between, between, key("3")});
    check(Appearance, {"7", "8", "9", "1", "2", "3", "4", "5", "6", "7"});
    reset({key("4"), key("3"), key("2"), key("1")});
    check(Appearance, {"1", "2", "3", "4"});
    check(KeyNumber, {"4", "3", "2", "1"});
    reset({key("1"), between, key("2"), tick, key("1"), hold, tick, key("2")});
    check(Appearance, {"1", "2", "3", "4", "1", "-", "2", "3"});
    reset({key("2A"), key("2"), key("2'"), key("10"), key("1")});
    check(KeyNumber, {"4", "2", "3", "5", "1"});
    reset({key("1"), between, between, key("4"), key("3"), key("2")});
    write_exposures(s, ScoreBank::Derived, 0, 0, {{key("88"), hold, hold, hold, hold, hold, hold, key("77")}}, enc);
    before = s.data();
    require(transcribe_exposures(s, 0, 3, 1, 2, enc, KeyNumber), "selected range unchanged");
    require(held_label(s.data(), ScoreBank::Derived, 0, 2, enc) == "88" &&
                held_label(s.data(), ScoreBank::Derived, 0, 3, enc) == "6" &&
                held_label(s.data(), ScoreBank::Derived, 0, 4, enc) == "5" &&
                held_label(s.data(), ScoreBank::Derived, 0, 5, enc) == "88",
            "partial transfer leaked into following hold");
    s.undo();
    require(s.data() == before, "range boundary lost on undo");
    set_exposure(s, ScoreBank::Primary, 1, 7, key("?"), enc);
    before = s.data();
    try {
        transcribe_exposures(s, 0, 0, 2, 16, enc, KeyNumber);
        throw std::runtime_error("bad token transferred");
    } catch (const TransferError& error) {
        require(error.track == 1 && error.frame == 7 && error.symbol == "?" && s.data() == before,
                "invalid key mislocated or partial transfer");
    }
    std::cout << "1 / / 4 3 2 -> film 123456, key order 123654; holds, cycles, ranges, replay passed\n";
}
void independent_sources() {
    Temporary output;
    const auto base = Json::parse(R"({"version":10,"header":{"scene":"SP","cut":"7B"},
        "timeTables":[{"duration":4,"name":"A","timeTableHeaders":[{"fieldId":0,"names":["A"]}],
            "fields":[{"fieldId":0,"tracks":[{"trackNo":0,"frames":[{"frame":0,"data":[{"id":0,"values":["1"]}]}]}]},
                {"fieldId":3,"speaker":"original","tracks":[]}]}]})");
    auto a = file(base.dump());
    const auto source = output.path / "original.xdts";
    write_file_atomic(source, a.bytes);
    auto project = Project::open(source);
    auto* doc = project.sheet();
    auto spoken = [&](ScoreBank bank, const char* path) {
        project.export_sheet(output.path / path, bank);
        return content(read_file(output.path / path))
            .at("timeTables")[0]["fields"][1]["speaker"]
            .get<std::string>();
    };
    auto updated = base;
    updated["timeTables"][0]["fields"][1]["speaker"] = "other";
    require(!project.import_sheet(file(updated.dump()), ScoreBank::Derived) && !doc->can_undo(),
            "unchanged import");
    require(spoken(ScoreBank::Derived, "same.xdts") == "original", "no-op import keeps original source");
    updated["timeTables"][0]["fields"][0]["tracks"][0]["frames"][0]["data"][0]["values"][0] = "2";
    require(project.import_sheet(file(updated.dump()), ScoreBank::Derived), "new bank import");
    require(spoken(ScoreBank::Derived, "derived.xdts") == "other" &&
                spoken(ScoreBank::Primary, "primary.xdts") == "original",
            "other bank must keep its own dialogue");
    doc->undo();
    require(spoken(ScoreBank::Derived, "undo.xdts") == "original", "undo restores source template");
    doc->redo();
    require(spoken(ScoreBank::Derived, "redo.xdts") == "other", "redo restores new template");
    const auto keep = doc->data();
    auto shortened = updated;
    shortened["timeTables"][0]["duration"] = 1;
    refused([&] { project.import_sheet(file(shortened.dump()), ScoreBank::Primary); },
            "truncated bank was accepted");
    auto absent = base;
    absent["timeTables"][0].erase("fields");
    refused([&] { project.import_sheet(file(absent.dump()), ScoreBank::Primary); },
            "missing exposure field cleared native data");
    require(keep == doc->data() && spoken(ScoreBank::Primary, "kept.xdts") == "original",
            "failure changed existing sheet or source");
    auto collision = base;
    collision["timeTables"][0]["timeTableHeaders"][0]["names"].push_back("a");
    refused([&] { import_xdts(file(collision.dump()), project.encoding()); }, "case-aliased names");
    auto empty = keep;
    empty.primary_layers[0].name.clear();
    refused([&] { export_xdts(ScoreDocument(empty), ScoreBank::Primary, project.encoding()); },
            "blank native track name");
    require(content(read_file(output.path / "kept.xdts"))["header"] == base["header"],
            "non-numeric source identity");
}
} // namespace
int main() {
    try {
        numbering();
        independent_sources();
        const auto raw = R"({"version":10,"header":{"scene":"02","cut":"31"},"timeTables":[
        {"duration":6,"name":"A","timeTableHeaders":[{"fieldId":0,"names":["A","色"]}],
        "fields":[{"fieldId":0,"tracks":[{"trackNo":1,"frames":[
            {"frame":0,"data":[{"id":0,"values":["8"]},{"id":1,"values":["CEL_MARK_1"]}],"note":"hi"},
            {"frame":2,"data":[{"id":0,"values":["SYMBOL_TICK_1"]}]},
            {"frame":3,"data":[{"id":0,"values":["SYMBOL_TICK_2"]}]},
            {"frame":4,"data":[{"id":0,"values":["SYMBOL_NULL_CELL"]}]},
            {"frame":5,"data":[{"id":0,"values":["SYMBOL_HYPHEN"]}]},
            {"frame":6,"data":[{"id":0,"values":["SYMBOL_NULL_CELL"]}]}
        ]}]},{"fieldId":3,"tracks":[],"speaker":"voice"},{"fieldId":5,"tracks":[],"lens":45}]},
        {"name":"other","duration":1,"timeTableHeaders":[{"fieldId":0,"names":["X"]}]}]})";
        auto src = file(raw);
        const auto original = Json::parse(raw);
        auto enc = NativePreferenceEncoding{65001};
        auto with_identifier = [&](std::string_view token) {
            return file(std::string("{\"foreignId\":") + std::string(token) + "," + std::string(raw + 1));
        };
        for (auto token : {"-9223372036854775809", "18446744073709551616"}) {
            refused([&] { import_xdts(with_identifier(token), enc); }, "foreign integer silently rounded");
        }
        for (auto token : {"-9223372036854775808",
                           "18446744073709551615",
                           R"("A\"18446744073709551616")",
                           "1.000000000000000000000004e-3"}) {
            auto wrapped = with_identifier(token);
            auto parsed = import_xdts(wrapped, enc);
            auto result = content(export_xdts(parsed, ScoreBank::Derived, enc, &wrapped));
            require(result["foreignId"] == Json::parse(token), "changed supported foreign value");
        }
        auto sheet = import_xdts(src, enc);
        auto& data = sheet.data();
        require(data.general.scene[3] == 2 && data.general.cut[3] == 31 && data.general.frame_count == 6,
                "scene and cut");
        for (auto bank : {ScoreBank::Primary, ScoreBank::Derived}) {
            require(!held_label(data, bank, 0, 1, enc), "empty track");
            for (int i = 0; i < 4; ++i)
                require(held_label(data, bank, 1, i, enc) == "8", "held drawing");
            require(!held_label(data, bank, 1, 5, enc), "explicit empty");
        }
        const auto prior = data.primary_layers;
        set_exposure(sheet, ScoreBank::Derived, 1, 0, {Mark::Drawing, "12"}, enc);
        set_exposure(sheet, ScoreBank::Derived, 0, 1, {Mark::Drawing, "A3"}, enc);
        auto merged = export_xdts(sheet, ScoreBank::Derived, enc, &src);
        auto result = content(merged);
        auto& t = result["timeTables"][0];
        const auto& originalFields = original.at("timeTables")[0].at("fields");
        require(result["timeTables"][1] == original["timeTables"][1] && t["fields"][1] == originalFields[1] &&
                    t["fields"][2] == originalFields[2],
                "unrelated sheet, dialog and camera");
        auto& f = t["fields"][0]["tracks"][0]["frames"][0];
        require(f["note"] == "hi" && f["data"][1]["values"][0] == "CEL_MARK_1" && f["data"][0]["values"][0] == "12",
                "preserve annotation and update number");
        auto roundtrip = import_xdts({merged}, enc);
        require(held_label(roundtrip.data(), ScoreBank::Primary, 0, 1, enc) == "A3", "sparse new track");
        require(apply_xdts(sheet, ScoreBank::Derived, src, enc) && sheet.data().primary_layers == prior,
                "one bank merge");
        sheet.undo();
        require(held_label(sheet.data(), ScoreBank::Derived, 1, 1, enc) == "12", "single undo");
        const auto native = encode_score(sheet.data());
        require(decode_score(native) == sheet.data(), "SXF round trip");
        auto flat = export_xdts(sheet, ScoreBank::Derived, enc);
        require(import_xdts({flat}, enc).data().primary_layers == roundtrip.data().primary_layers,
                "standalone projection");
        src.table = 1;
        auto short_sheet = import_xdts(src, enc);
        require(short_sheet.data().general.frame_count == 4 &&
                    short_sheet.data().primary_layers[0].cells[1].marker == 8,
                "native empty padding");
        require(content(export_xdts(short_sheet, ScoreBank::Primary, enc, &src))["timeTables"][1]["duration"] == 1,
                "keep source duration");
        set_exposure(short_sheet, ScoreBank::Primary, 0, 2, {Mark::Drawing, "3"}, enc);
        refused([&] { export_xdts(short_sheet, ScoreBank::Primary, enc, &src); }, "lost padding edit");
        refused([&] { apply_xdts(sheet, ScoreBank::Primary, src, enc); }, "incompatible merge");
        refused([&] { set_exposure(sheet, ScoreBank::Primary, 0, 0, {Mark::Drawing, "ABC123456"}, enc); },
                "SXF label overflow");
        refused([&] { import_xdts(file(R"({"version":1,"version":2})"), enc); }, "duplicate key");
        auto duplicate = original;
        auto& frames = duplicate["timeTables"][0]["fields"][0]["tracks"][0]["frames"];
        auto first = frames[0];
        frames.push_back(first);
        refused([&] { import_xdts(file(duplicate.dump()), enc); }, "duplicate frame");
        std::cout << "XDTS, holds, marks, table selection, merge, opaque fields and SXF checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
